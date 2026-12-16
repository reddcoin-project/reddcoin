4.22.9.7 Release Notes
==================

Reddcoin Core version 4.22.9.7 is now available from:

[https://download.reddcoin.com/bin/reddcoin-core-4.22.9.7/](https://download.reddcoin.com/bin/reddcoin-core-4.22.9.7/)

This release strengthens how a node finds and follows the main chain.
Checkpoints are now checked from a node's first header onwards, the
checkpoint list runs up to block 6,730,000, and the chain data that
initial sync relies on is up to date. A reorg now removes the coinbase
outputs of the proof-of-stake blocks it disconnects, and outputs that
earlier versions left behind are removed at startup, so every node holds
the same coin database. It also fixes a crash at startup with
`-reindex-chainstate` on slow machines. **Every node operator, pool and
exchange should upgrade. For stakers the upgrade is required.**

Please report bugs using the issue tracker at GitHub:

[Reddcoin Github Issues](https://github.com/reddcoin-project/reddcoin/issues)

To receive security and update notifications, please subscribe to:

[Reddcoin Discord Channel](https://discord.com/channels/314599721039691776/610562116688281611)

How to Upgrade
==============

Upgrading any wallet software carries the standing risk that an out-of-date
backup does not cover everything the wallet holds. **PLEASE CREATE BACKUPS**.

If you are running an older version, shut it down. Wait until it has completely
shut down (which might take a few minutes in some cases), then run the
installer (on Windows) or just copy over `/Applications/Reddcoin-Qt` (on Mac)
or `reddcoind`/`reddcoin-qt` (on Linux).

Upgrading directly from a version of Reddcoin Core that has reached its EOL is
possible, but it might take some time if the data directory needs to be migrated. Old
wallet versions of Reddcoin Core are generally supported.

No reindex is required.

- **Stakers must upgrade.** A node on 4.22.9.6 or earlier can hold coins
  that upgraded nodes have removed, so a staker on it can build blocks
  that upgraded nodes refuse. See **Coin database**.
- **`-reindex-chainstate` is no longer needed.** The restart with
  `-reindex-chainstate` asked for after 4.22.9.6 is not needed any more:
  at its first start the node removes the leftover outputs itself, in
  well under a second. A node that already ran it, or synced from
  scratch, has nothing to remove.
- **Remove `-checkpoints=0` first.** A mainnet node started with
  `-checkpoints=0`, or with `checkpoints=0` in `reddcoin.conf`, no longer
  starts. See **Checkpoints**.
- **A node upgrading from 4.22.9.5 or earlier** that still holds block
  6,728,799 leaves that block and every block built on it at its first
  start, as 4.22.9.6 does, and follows the main chain. With this release
  it can no longer be led back onto that chain, because the main chain is
  now fixed by a checkpoint at block 6,730,000.
- **A new node stays in initial sync until block 6,730,000.** Until its
  tip passes the last checkpoint, a syncing node reports that it is in
  initial block download, and does not stake.

Compatibility
==============

Reddcoin Core is supported and extensively tested on operating systems
using the Linux kernel, macOS 10.14+, and Windows 7 and newer.  Reddcoin
Core should also work on most other Unix-like systems but is not as
frequently tested on them.  It is not recommended to use Reddcoin Core on
unsupported systems.

From Reddcoin Core 4.22.0 onwards, macOS versions earlier than 10.14 are no longer supported.

Notable changes
===============

Checkpoints
-----------

- **Checkpoints are checked during header sync.** A header at a
  checkpoint height must now be the checkpointed block, from a node's
  first header onwards (`checkpoint-mismatch`). Before, a branch was
  refused only once the node already knew the checkpointed block, so a
  new node checked nothing until then. A block received in full at a
  checkpoint height is checked the same way.
- **Blocks are downloaded one checkpoint interval at a time** below the
  last checkpoint: a node downloads blocks only up to the highest
  checkpoint the peer's header chain has reached with a matching hash,
  while header sync carries on. Above the last checkpoint, download is
  unchanged.
- **Initial block download** lasts until the node's tip has passed the
  last checkpoint.
- **New checkpoints:** 25 mainnet checkpoints are added after block
  5,728,519: every 40,320 blocks from 5,768,839 to 6,696,199, and block
  6,730,000. A node refuses any branch that leaves the main chain below
  block 6,730,000. Each hash was checked on two separately synced nodes
  and against the public block explorer.
- **`-checkpoints=0` is no longer supported on mainnet.** A node started
  with it stops with "-checkpoints=0 is not supported on mainnet." Remove
  the setting before upgrading. It is still available on testnet and
  regtest. To have the node verify every signature from genesis, use
  `-assumevalid=0`, which is unaffected.
- On regtest, the checkpoint at height 0 is now the regtest genesis
  block.

These rules change nothing for a node that follows the main chain.

Coin database
-------------

- **A reorg removes the coinbase outputs of the proof-of-stake blocks it
  disconnects.** Before, disconnecting a proof-of-stake block skipped its
  coinbase, so the coinbase outputs stayed in the coin database after the
  block had left the chain. Which coins a node held then depended on
  which stale blocks it had connected. From block 5,558,400 on mainnet
  (491,904 on testnet), where every coinbase starts with its block height,
  the coinbase of a proof-of-stake block is undone like any other
  transaction. Below that height coinbase ids can repeat, and the
  coinbase is still left in place.
- **Leftover outputs are removed at startup.** The node reads the stale
  blocks it still holds from block 5,558,400 up and removes their
  coinbase outputs, keeping a coinbase that a stale block shares with the
  active block at the same height. This runs at every start and takes
  well under a second; after the first start it finds nothing to remove.
- **The coinbase of block 6,728,799 can't be spent.** A transaction that
  spends the coinbase of that block, which 4.22.9.6 already leaves at
  its first start, is invalid (`bad-txns-spends-invalid-coinbase`), so
  every node agrees on it whatever its coin database still holds.

Chain data
----------

`nMinimumChainWork`, `defaultAssumeValid` and the transaction statistics
used to estimate sync progress now refer to block 6,730,000.

Header sync
-----------

- A header whose total chain work would pass 2^256 is refused
  (`chainwork-overflow`) and is not stored. Before, the sum could wrap
  around, leaving the block index with a chain whose work goes down.
- When the block index is loaded at startup, a stored header-only entry
  whose chain work would wrap, and everything built on it, is left out.
  A block index written by an earlier version therefore loads cleanly.

No real chain comes anywhere near this limit: the mainnet chain's work is
around 2^62.

Bug fixes
---------

- **`-reindex-chainstate` no longer crashes on slow machines.** A check
  that runs every 45 seconds could run before the chain was loaded, and
  read a chain tip that did not exist yet. The node crashed with nothing
  in `debug.log`, and since the coin database stayed empty, every later
  start crashed the same way. The check now does nothing until there is
  a tip.
- **The ignored seed options are no longer written to `debug.log`.**
  `-hdseed`, `-mnemonic` and `-mnemonicpassphrase` are still accepted and
  ignored with a warning, but their values were logged in clear at
  startup, from the command line and from `reddcoin.conf`. They now show
  as `****`. If you ever set them, remove them and delete old
  `debug.log` files.

Build and testing
-----------------

- The ThreadSanitizer CI task runs on clang 18. The clang 14 runtime it
  used before aborted on its own internal check while reporting file
  descriptor races in Berkeley DB, which ended the task partway through
  the functional tests.
- The Intel macOS CI task, which built against Homebrew, is retired:
  Homebrew no longer supports Intel macOS and has dropped the Berkeley DB
  4.8 formula. The macOS build notes now build Berkeley DB 4.8 with
  `contrib/install_db4.sh`.
- New unit tests cover the checkpoint rules for headers and full blocks,
  the download target between checkpoints, initial block download, the
  chain-work limit, the removal of proof-of-stake coinbase outputs on
  disconnect and at startup, and the spend rule for block 6,728,799.
- `rpc_blockchain.py` now expects an empty coin database after
  invalidating back to the genesis block, and `wallet_seed_options_ignored.py`
  checks that the seed options' values stay out of the log.
- `wallet_basic.py` sets its wallet fee rate, so the fee estimator no
  longer learns from the test's own deliberately high fees.
- `doc/release-process.md` makes refreshing the checkpoints and chain
  data a step of every release.
- The Windows release tarball (`win-unsigned.tar.gz`) now carries the
  Redd Ink Technology code signing certificate and its Sectigo chain. It
  previously held Bitcoin Core's code signing certificate, inherited from
  upstream and expired since 2022. The detached signing script also
  timestamps against `timestamp.sectigo.com`, and its time server can be
  overridden with `TIMESERVER`.

4.22.9.7 change log
===============

A detailed list of changes in this version follows. To keep the list to a manageable length, small refactors and typo fixes are not included, and similar changes are sometimes condensed into one line.

### Reddcoin commit history 4.22.9.7
 - #3f471716c ci: retire the Intel macOS Homebrew job (John Nash)
 - #3b757fcfe doc: build Berkeley DB 4.8 with install_db4.sh on macOS (John Nash)
 - #cca7f4870 test: pin the wallet fee rate in wallet_basic.py (John Nash)
 - #7a0901743 chainparams: use the regtest genesis block as the regtest checkpoint (John Nash)
 - #9f4807bed validation: check checkpoint hashes during header sync (John Nash)
 - #c06efa7a5 net: don't dereference a missing tip in CanDirectFetch() (John Nash)
 - #87d440b15 test: initial block download lasts until the last checkpoint (John Nash)
 - #cca037e46 chainparams: add mainnet checkpoints up to block 6,696,199 (John Nash)
 - #541b45522 chainparams: add a mainnet checkpoint at block 6,730,000 and update chain data (John Nash)
 - #a165d5dd4 validation: refuse headers whose chain work would overflow (John Nash)
 - #9e026f029 test: avoid an unused structured binding in checkpoint_header_tests (John Nash)
 - #361d8cffa test: check full blocks against checkpoints like their headers (John Nash)
 - #387b2f694 ci: let pip install into PEP 668 images (John Nash)
 - #26814990a ci: run the TSan task on clang 18 (John Nash)
 - #3a91448a4 ci: don't build the Qt depends packages for the TSan task (John Nash)
 - #53cd69b03 doc: refresh the checkpoints and chain data in every release (John Nash)
 - #1589c1b17 windeploy: replace the inherited Bitcoin Core signing certificate (John Nash)
 - #6d4a503fd windeploy: timestamp against sectigo rather than the comodoca alias (John Nash)
 - #ca4ae2724 windeploy: allow TIMESERVER to be overridden from the environment (John Nash)
 - #9dcd14392 windeploy: renew the signing certificate for the YubiKey token (John Nash)
 - #8aef2d10e wallet: don't log the values of the ignored seed options (John Nash)
 - #d55185615 validation: remove proof-of-stake coinbase outputs on disconnect (John Nash)

Credits
=======

Thanks to everyone who directly contributed to this release:

- John Nash

As well as to everyone that helped with translations on
[Transifex](https://www.transifex.com/reddcoin/reddcoin/).
