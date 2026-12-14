#!/usr/bin/env bash
#
# Copyright (c) 2018-2020 The Bitcoin Core developers
# Copyright (c) 2018-2026 The Reddcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

export LC_ALL=C.UTF-8

if [[ $QEMU_USER_CMD == qemu-s390* ]]; then
  export LC_ALL=C
fi

# pip installs go to the user site on Linux. On macOS the runner's Python is
# Homebrew's, which is externally managed (PEP 668) and refuses any install
# into it, --user included, so the packages go into a venv under the scratch
# dir instead. The CI scripts are sourced into one shell, so putting the venv
# first on PATH here is enough for the functional tests to run with it.
PIP_USER_FLAG="--user"
if [ "$CI_OS_NAME" == "macos" ]; then
  mkdir -p "${BASE_SCRATCH_DIR}"
  python3 -m venv "${BASE_SCRATCH_DIR}/venv"
  export PATH="${BASE_SCRATCH_DIR}/venv/bin:${PATH}"
  PIP_USER_FLAG=""
  # The retry wrapper needs GNU getopt and macOS ships the BSD one. Export
  # Homebrew's for every retry in this run, not only the first. Homebrew's
  # prefix is /usr/local on Intel and /opt/homebrew on Apple Silicon.
  IN_GETOPT_BIN="$(brew --prefix gnu-getopt)/bin/getopt"
  export IN_GETOPT_BIN
  ${CI_RETRY_EXE} pip3 install $PIP_PACKAGES
fi

# Create folders that are mounted into the docker
mkdir -p "${CCACHE_DIR}"
mkdir -p "${PREVIOUS_RELEASES_DIR}"

export ASAN_OPTIONS="detect_stack_use_after_return=1:check_initialization_order=1:strict_init_order=1"
export LSAN_OPTIONS="suppressions=${BASE_ROOT_DIR}/test/sanitizer_suppressions/lsan"
export TSAN_OPTIONS="suppressions=${BASE_ROOT_DIR}/test/sanitizer_suppressions/tsan:halt_on_error=1:log_path=${BASE_SCRATCH_DIR}/sanitizer-output/tsan"
export UBSAN_OPTIONS="suppressions=${BASE_ROOT_DIR}/test/sanitizer_suppressions/ubsan:print_stacktrace=1:halt_on_error=1:report_error_type=1"
env | grep -E '^(BITCOIN_CONFIG|BASE_|QEMU_|CCACHE_|LC_ALL|BOOST_TEST_RANDOM|DEBIAN_FRONTEND|CONFIG_SHELL|(ASAN|LSAN|TSAN|UBSAN)_OPTIONS|PREVIOUS_RELEASES_DIR)' | tee /tmp/env
if [[ $BITCOIN_CONFIG = *--with-sanitizers=*address* ]]; then # If ran with (ASan + LSan), Docker needs access to ptrace (https://github.com/google/sanitizers/issues/764)
  DOCKER_ADMIN="--cap-add SYS_PTRACE"
fi

export P_CI_DIR="$PWD"

if [ -z "$DANGER_RUN_CI_ON_HOST" ]; then
  echo "Creating $DOCKER_NAME_TAG container to run in"
  ${CI_RETRY_EXE} docker pull "$DOCKER_NAME_TAG"

  if [ -n "${RESTART_CI_DOCKER_BEFORE_RUN}" ] ; then
    echo "Restart docker before run to stop and clear all containers started with --rm"
    systemctl restart docker
  fi

  DOCKER_ID=$(docker run $DOCKER_ADMIN --rm --interactive --detach --tty \
                  --mount type=bind,src=$BASE_ROOT_DIR,dst=/ro_base,readonly \
                  --mount type=bind,src=$CCACHE_DIR,dst=$CCACHE_DIR \
                  --mount type=bind,src=$DEPENDS_DIR,dst=$DEPENDS_DIR \
                  --mount type=bind,src=$PREVIOUS_RELEASES_DIR,dst=$PREVIOUS_RELEASES_DIR \
                  -w $BASE_ROOT_DIR \
                  --env-file /tmp/env \
                  --name $CONTAINER_NAME \
                  $DOCKER_NAME_TAG)
  export DOCKER_CI_CMD_PREFIX="docker exec $DOCKER_ID"
else
  echo "Running on host system without docker wrapper"
fi

DOCKER_EXEC () {
  $DOCKER_CI_CMD_PREFIX bash -c "export PATH=$BASE_SCRATCH_DIR/bins/:\$PATH && cd $P_CI_DIR && $*"
}
export -f DOCKER_EXEC

if [ -n "$DPKG_ADD_ARCH" ]; then
  DOCKER_EXEC dpkg --add-architecture "$DPKG_ADD_ARCH"
fi

if [[ $DOCKER_NAME_TAG == *centos* ]]; then
  ${CI_RETRY_EXE} DOCKER_EXEC dnf -y install epel-release
  ${CI_RETRY_EXE} DOCKER_EXEC dnf -y --allowerasing install $DOCKER_PACKAGES $PACKAGES
  if [ -n "$PIP_PACKAGES" ]; then
    ${CI_RETRY_EXE} DOCKER_EXEC pip3 install --user $PIP_PACKAGES
  fi
elif [ "$CI_USE_APT_INSTALL" != "no" ]; then
  ${CI_RETRY_EXE} DOCKER_EXEC apt-get update
  ${CI_RETRY_EXE} DOCKER_EXEC apt-get install --no-install-recommends --no-upgrade -y $PACKAGES $DOCKER_PACKAGES
  if [ -n "$PIP_PACKAGES" ]; then
    ${CI_RETRY_EXE} pip3 install --user $PIP_PACKAGES
  fi
fi

# ReddCoin uses scrypt for proof-of-work. The functional test framework mines
# blocks in Python (test/functional/test_framework/messages.py) and imports the
# `scrypt` module to compute valid solutions. Without it, CBlock.solve() falls
# back to SHA256d and every framework-mined block is rejected by the node with
# "CheckProofOfWork() : hash doesn't match nBits" (breaks feature_assumevalid.py,
# example_test.py, p2p_unrequested_blocks.py, ...). Install it wherever the
# functional tests run. The containers only ship python3, so pip and the headers
# needed to build the scrypt C extension (when no wheel matches) are pulled in
# here rather than added to every task's package list. DOCKER_EXEC targets the
# build container, or the host itself on the DANGER_RUN_CI_ON_HOST (macOS) path.
# The scrypt package ships no Linux wheels, so pip always builds the sdist,
# which needs setuptools + wheel plus the C-extension headers (python3-dev /
# openssl). Install the distro pip and headers, then get setuptools + wheel from
# pip (PyPI) rather than distro packages: the names diverge across apt/dnf (e.g.
# python3-wheel does not exist on centos:stream9), and the container's pip
# otherwise fails the sdist's `setup.py egg_info` with "No module named
# 'setuptools'".
if [ "$RUN_FUNCTIONAL_TESTS" = "true" ]; then
  if [[ $DOCKER_NAME_TAG == *centos* ]]; then
    ${CI_RETRY_EXE} DOCKER_EXEC dnf -y install python3-pip python3-devel openssl-devel
  elif [ "$CI_USE_APT_INSTALL" != "no" ]; then
    ${CI_RETRY_EXE} DOCKER_EXEC apt-get install --no-install-recommends --no-upgrade -y python3-pip python3-dev libssl-dev
  fi
  # On macOS pip uses a wheel when the venv's Python has one, and builds the
  # sdist otherwise (no scrypt wheel exists for Python 3.15, which Homebrew
  # moved to in November 2026). The build needs OpenSSL's headers, which
  # Homebrew keeps out of the compiler's default paths, so point it at them.
  # The flags are set on the pip command only: these scripts share one shell,
  # and exported CFLAGS/LDFLAGS would reach the node's configure.
  SCRYPT_BUILD_ENV=""
  if [ "$CI_OS_NAME" == "macos" ]; then
    OPENSSL_PREFIX="$(brew --prefix openssl@3)"
    SCRYPT_BUILD_ENV="CFLAGS=-I${OPENSSL_PREFIX}/include LDFLAGS=-L${OPENSSL_PREFIX}/lib"
  fi
  # PEP 668 images (ubuntu:24.04 onwards) mark the system Python externally
  # managed, and pip then refuses to install into it: "error:
  # externally-managed-environment". Pass the override only where pip offers
  # it: older images reject an option they do not know, and do not need it.
  # These containers are disposable and nothing in them depends on the distro
  # Python, which is what the marker protects. macOS installs into a venv, which
  # is not externally managed.
  if [ "$CI_OS_NAME" != "macos" ] && DOCKER_EXEC pip3 install --help 2>/dev/null | grep -q -- --break-system-packages; then
    PIP_USER_FLAG="${PIP_USER_FLAG} --break-system-packages"
  fi
  ${CI_RETRY_EXE} DOCKER_EXEC pip3 install ${PIP_USER_FLAG} setuptools wheel
  ${CI_RETRY_EXE} DOCKER_EXEC ${SCRYPT_BUILD_ENV} pip3 install ${PIP_USER_FLAG} scrypt
fi

if [ "$CI_OS_NAME" == "macos" ]; then
  top -l 1 -s 0 | awk ' /PhysMem/ {print}'
  echo "Number of CPUs: $(sysctl -n hw.logicalcpu)"
else
  DOCKER_EXEC free -m -h
  DOCKER_EXEC echo "Number of CPUs \(nproc\):" \$\(nproc\)
  DOCKER_EXEC echo $(lscpu | grep Endian)
fi
DOCKER_EXEC echo "Free disk space:"
DOCKER_EXEC df -h

if [ "$RUN_FUZZ_TESTS" = "true" ] || [ "$RUN_UNIT_TESTS" = "true" ] || [ "$RUN_UNIT_TESTS_SEQUENTIAL" = "true" ]; then
  if [ ! -d ${DIR_QA_ASSETS} ]; then
    # Reddcoin qa-assets: unit_test_data/script_assets_test.json is regenerated
    # for Reddcoin's nTime transaction format (the upstream Bitcoin vectors fail
    # to deserialize), and fuzz_seed_corpus is minimised against the Reddcoin
    # fuzz binary. See the repo README for how both are produced.
    #
    # Fetch the pinned commit rather than the branch tip. A shallow fetch of a
    # single revision keeps this as cheap as the previous --depth=1 clone while
    # making the run reproducible.
    DOCKER_EXEC mkdir -p ${DIR_QA_ASSETS}
    DOCKER_EXEC git -C ${DIR_QA_ASSETS} init -q
    DOCKER_EXEC git -C ${DIR_QA_ASSETS} remote add origin https://github.com/reddcoin-project/qa-assets
    DOCKER_EXEC git -C ${DIR_QA_ASSETS} fetch -q --depth=1 origin ${QA_ASSETS_COMMIT}
    DOCKER_EXEC git -C ${DIR_QA_ASSETS} checkout -q FETCH_HEAD
  fi
  # DOCKER_EXEC passes its arguments through "$*", which drops quoting, so a
  # format string containing spaces would reach git as separate arguments.
  DOCKER_EXEC echo "qa-assets pinned at:"
  DOCKER_EXEC git -C ${DIR_QA_ASSETS} log -1 --format=%H

  export DIR_FUZZ_IN=${DIR_QA_ASSETS}/fuzz_seed_corpus/
  export DIR_UNIT_TEST_DATA=${DIR_QA_ASSETS}/unit_test_data/
fi

DOCKER_EXEC mkdir -p "${BASE_SCRATCH_DIR}/sanitizer-output/"

if [[ ${USE_MEMORY_SANITIZER} == "true" ]]; then
  DOCKER_EXEC "update-alternatives --install /usr/bin/clang++ clang++ \$(which clang++-9) 100"
  DOCKER_EXEC "update-alternatives --install /usr/bin/clang clang \$(which clang-9) 100"
  DOCKER_EXEC "mkdir -p ${BASE_SCRATCH_DIR}/msan/build/"
  DOCKER_EXEC "git clone --depth=1 https://github.com/llvm/llvm-project -b llvmorg-12.0.0 ${BASE_SCRATCH_DIR}/msan/llvm-project"
  DOCKER_EXEC "cd ${BASE_SCRATCH_DIR}/msan/build/ && cmake -DLLVM_ENABLE_PROJECTS='libcxx;libcxxabi' -DCMAKE_BUILD_TYPE=Release -DLLVM_USE_SANITIZER=Memory -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DLLVM_TARGETS_TO_BUILD=X86 ../llvm-project/llvm/"
  DOCKER_EXEC "cd ${BASE_SCRATCH_DIR}/msan/build/ && make $MAKEJOBS cxx"
fi

if [ -z "$DANGER_RUN_CI_ON_HOST" ]; then
  echo "Create $BASE_ROOT_DIR"
  DOCKER_EXEC rsync -a /ro_base/ $BASE_ROOT_DIR
fi

if [ "$USE_BUSY_BOX" = "true" ]; then
  echo "Setup to use BusyBox utils"
  DOCKER_EXEC mkdir -p $BASE_SCRATCH_DIR/bins/
  # tar excluded for now because it requires passing in the exact archive type in ./depends (fixed in later BusyBox version)
  # find excluded for now because it does not recognize the -delete option in ./depends (fixed in later BusyBox version)
  # ar excluded for now because it does not recognize the -q option in ./depends (unknown if fixed)
  # shellcheck disable=SC1010
  DOCKER_EXEC for util in \$\(busybox --list \| grep -v "^ar$" \| grep -v "^tar$" \| grep -v "^find$"\)\; do ln -s \$\(command -v busybox\) $BASE_SCRATCH_DIR/bins/\$util\; done
  # Print BusyBox version
  DOCKER_EXEC patch --help
fi
