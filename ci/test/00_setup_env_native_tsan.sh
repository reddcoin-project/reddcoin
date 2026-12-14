#!/usr/bin/env bash
#
# Copyright (c) 2019-2020 The Bitcoin Core developers
# Copyright (c) 2019-2026 The Reddcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

export LC_ALL=C.UTF-8

export CONTAINER_NAME=ci_native_tsan
# clang 18, not the clang 14 that ubuntu:22.04 ships. clang 14's
# ThreadSanitizer runtime has two fd-tracking bugs that together killed the
# nodes in wallet_multiwallet.py without printing anything:
#
# - it reports races on open/close that do not exist (fixed in LLVM 15 by
#   66298e1c54fc, D121363);
# - after a close it forgets which thread created the fd, and opendir() never
#   registers one. A report raised at closedir() then looks up thread
#   kInvalidTid and dies on its own bounds check (fixed in LLVM 16 by
#   d848186a3bee, D132068):
#
#     CHECK failed: sanitizer_common.h:494 "((i)) < ((size_))" (0xffffffff, 0x10)
#       AddLocation <- ReportRace <- FdClose <- closedir <- __os_dirlist
#
# Berkeley DB lists the wallet directory on every environment open, verify and
# close, so wallet tests reach that path often. The race: suppressions could
# never help, because the crash happens before they are consulted. See RED-57.
export DOCKER_NAME_TAG=ubuntu:24.04
# zlib1g-dev: the depends SQLite in the shared cache was built where zlib was
# present, so its sqlite3.pc asks for -lz (Libs.private). The functional-test
# packages (python3-dev) pull zlib in by chance; name it, so the link does not
# depend on them ("cannot find -lz").
export PACKAGES="clang-18 llvm-18 llvm libc++-18-dev libc++abi-18-dev libclang-rt-18-dev python3-zmq zlib1g-dev"
# depends pins boost 1.71, whose headers need two allowances under clang 18
# with libc++:
# - container_hash uses std::unary_function, which C++17 removed. libc++ (16 to
#   20 at least) still provides it when this macro is defined.
# - clang 16 and later make -Wenum-constexpr-conversion an error by default,
#   and boost's MPL headers before 1.81 trigger it. clang 18 still lets it be
#   turned back into a warning.
# depends has no CPPFLAGS override, so both ride on CXX, as -stdlib does.
# Bumping boost (RED-81) makes both unnecessary.
export TSAN_CXX="clang++-18 -stdlib=libc++ -D_LIBCPP_ENABLE_CXX17_REMOVED_UNARY_BINARY_FUNCTION -Wno-error=enum-constexpr-conversion"
# NO_QT=1: this task builds --with-gui=no, so the Qt packages are dead weight.
# They also fail on ubuntu:24.04: xcb_proto 1.10's install byte-compiles with
# the imp module, which Python 3.12 removed.
export DEP_OPTS="NO_QT=1 CC=clang-18 CXX='${TSAN_CXX}'"
export GOAL="install"
# Don't build with -Werror. clang enables -Wsuggest-override, and the depends
# boost 1.71 headers reach the compile through the plain -I depends include
# rather than the -isystem BOOST_CPPFLAGS, so their unmarked virtual overrides
# (against libc++'s std::error_category) would otherwise fail the build with
# -Werror=suggest-override. TSan's coverage is the runtime thread sanitizer,
# not compile-time -Werror, which the 64-bit non-libc++ tasks still carry.
export NO_WERROR=1
# Run two functional test suites at a time rather than the default four. Every
# node this job starts carries ThreadSanitizer's shadow memory, so four suites
# at once, each with several nodes, has repeatedly exhausted the runner and had
# the job SIGKILLed (exit 137) partway through. Measured: one suite alone peaks
# well under a gigabyte of the runner's 16 GB, so the ceiling is the
# concurrency rather than any single test. The build still uses MAKEJOBS.
export TEST_RUNNER_JOBS="-j2"
export BITCOIN_CONFIG="--enable-zmq --with-gui=no CPPFLAGS='-DARENA_DEBUG -DDEBUG_LOCKORDER' CXXFLAGS='-g' --with-sanitizers=thread CC=clang-18 CXX='${TSAN_CXX}'"
