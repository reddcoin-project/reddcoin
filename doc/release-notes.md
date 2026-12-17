4.22.9.8 Release Notes
==================

Reddcoin Core version 4.22.9.8 is now available from:

[https://download.reddcoin.com/bin/reddcoin-core-4.22.9.8/](https://download.reddcoin.com/bin/reddcoin-core-4.22.9.8/)

This release is 4.22.9.7 with one fix: a wallet that stopped at startup
with an assertion failure in `wallet/wallet.cpp` opens again, and tells
you how to correct the record that caused it. The
problem has been there since 4.22.9.6. **Install this release instead
of 4.22.9.7.** Coming from 4.22.9.6 or older, read the upgrade notes
below: everything 4.22.9.7 changed is included, and **for stakers the
upgrade is required.**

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

**From 4.22.9.7:** nothing else to do.

**From 4.22.9.6 or older**, the notes of 4.22.9.7 apply. In short:

- **Stakers must upgrade.** A node on 4.22.9.6 or earlier can hold coins
  that upgraded nodes have removed, so a staker on it can build blocks
  that upgraded nodes refuse.
- **`-reindex-chainstate` is no longer needed.** The restart with
  `-reindex-chainstate` asked for after 4.22.9.6 is not needed any more:
  at its first start the node removes the leftover outputs itself, in
  well under a second.
- **Remove `-checkpoints=0` first.** A mainnet node started with
  `-checkpoints=0`, or with `checkpoints=0` in `reddcoin.conf`, no longer
  starts. To have the node verify every signature from genesis, use
  `-assumevalid=0`, which is unaffected.
- **A node upgrading from 4.22.9.5 or earlier** that still holds block
  6,728,799 leaves that block and every block built on it at its first
  start, and follows the main chain.
- **A new node stays in initial sync until block 6,730,000**, and does not
  stake until then.

The full notes are in
[release-notes-4.22.9.7.md](release-notes/release-notes-4.22.9.7.md).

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

Wallet
------

- **A wallet no longer stops at startup** with "Assertion failed",
  file `wallet/wallet.cpp`, line 1303, expression `currentconfirm <= 0`.
  Since 4.22.9.6, a wallet looks at startup for its own staking rewards
  that are no longer in the chain, and releases their coins so that
  they can stake again. A wallet can hold an out-of-date record of a
  staking reward that is in the chain, but in a different block than the
  one the wallet recorded. The wallet then took that reward for one no
  longer in the chain, found a later confirmed transaction spending it,
  and stopped. It did so at every start, so the wallet could not be
  opened at all. No coins were affected.

  The wallet now checks a transaction and everything that spends it
  before releasing anything. If any of them is confirmed or in the
  mempool, it leaves them as they are and writes a line to `debug.log`
  naming the transaction. The `abandontransaction` RPC uses the same
  check, and refuses such a transaction instead of stopping the node.

- **The wallet tells you when its record is out of date.** At startup,
  or when the wallet is loaded, a wallet holding such a record shows a
  warning naming the wallet and the number of staking rewards affected,
  and asks you to restart with `-rescan`. In `reddcoin-qt` it is a
  dialog; `reddcoind` writes it to `debug.log`.

- **To correct the out-of-date record**, start once with `-rescan`, or
  add `rescan=1` to `reddcoin.conf` for one start and remove it
  afterwards. Until then the wallet shows that staking reward as
  unconfirmed, the warning repeats at every start, and if only part of
  the reward was spent since, the rest is missing from the balance and
  does not stake. The rescan restores it. It reads the chain from the
  wallet's first key, so it takes a while.

4.22.9.8 change log
===============

A detailed list of changes in this version follows. To keep the list to a manageable length, small refactors and typo fixes are not included, and similar changes are sometimes condensed into one line.

### Reddcoin commit history 4.22.9.8
 - #95693a730 wallet: do not abandon a coinstake whose spend is confirmed (John Nash)
 - #d3da19249 wallet: keep the abandon log format string on one line (John Nash)
 - #ca06796da wallet: test that a blocked abandon changes nothing, log abandons that happen (John Nash)
 - #ff06f95c3 wallet: tell the user to rescan when a coinstake record is out of date (John Nash)

Credits
=======

Thanks to everyone who directly contributed to this release:

- John Nash

As well as to everyone that helped with translations on
[Transifex](https://www.transifex.com/reddcoin/reddcoin/).
