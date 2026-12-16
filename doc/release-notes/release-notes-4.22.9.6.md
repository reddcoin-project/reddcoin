4.22.9.6 Release Notes
==================

Reddcoin Core version 4.22.9.6 is now available from:

[https://download.reddcoin.com/bin/reddcoin-core-4.22.9.6/](https://download.reddcoin.com/bin/reddcoin-core-4.22.9.6/)

This release tightens the consensus rules. A proof-of-stake block could
create coins beyond the stake reward, and blocks that did so were
produced on mainnet in December 2026. Those blocks are no longer
accepted, a block's difficulty is checked again, and several script and
transaction checks that earlier 4.22 releases skipped are restored.
**Every node operator, staker, pool and exchange should upgrade.** The
new rules protect the network once more than half of the stake weight
runs them.

It also brings HD accounts for legacy HD wallets, warnings about forks,
deep reorgs and network upgrades, and fixes that keep the seed and
mnemonic phrase of an encrypted wallet encrypted on disk.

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

No reindex is required. The rules below were checked against the whole
mainnet chain by a re-validation from the genesis block with
`-assumevalid=0`, every script included: it accepts the chain, apart
from the blocks named under **Consensus changes**.

- On its first start, a node that holds block 6,728,799 leaves that
  block and every block built on it, and follows the chain without it.
  While the chain that contains the block has more work, the node warns
  that a chain with more work contains a block it considers invalid.
  This is expected.
- The first time this version opens a Berkeley DB wallet, it rewrites
  the wallet file once, and an encrypted wallet with a mnemonic seed is
  converted at its first unlock. See **Wallet**. Do not stop the program
  while either is running.
- A wallet converted by this version, or one holding HD accounts, cannot
  be opened by earlier versions.

Compatibility
==============

Reddcoin Core is supported and extensively tested on operating systems
using the Linux kernel, macOS 10.14+, and Windows 7 and newer.  Reddcoin
Core should also work on most other Unix-like systems but is not as
frequently tested on them.  It is not recommended to use Reddcoin Core on
unsupported systems.

From Reddcoin Core 4.22.0 onwards, macOS versions earlier than 10.14 are no longer supported.

This release adds native builds for Apple Silicon Macs
(`arm64-apple-darwin`), and the macOS release is notarized.

Notable changes
===============

Consensus changes
-----------------

These rules take effect when a node runs this version; there is no
activation period. A node running an earlier version still accepts the
blocks they reject, so a block that breaks them can be built on by
stakers that have not upgraded.

- **A proof-of-stake coinbase pays nothing.** A proof-of-stake block is
  paid through its coinstake, whose reward is checked against the stake
  reward. Only the first output of its coinbase had to be empty, and
  further outputs were not covered by any amount check, so a block could
  create any number of coins. Every output of a proof-of-stake coinbase
  must now carry zero value (`bad-cb-amount`).
  - Two mainnet blocks that paid a value before this rule, at heights
    6,725,272 and 6,727,354, stay valid, so that the chain can still be
    synced. They created 100,000,000 RDD each.
  - Block 6,728,799, which created 1,000,000,000 RDD, is not accepted.
    A node that holds it leaves it, with every block built on it, when it
    starts (see **How to Upgrade**).
  - This gap dates back to the original PoSV code and is in every earlier
    release.

- **A block's difficulty is checked.** A block's `nBits` must be the
  value the difficulty retarget gives for its parent (`bad-diffbits`).
  For a proof-of-stake block this is the target its stake kernel is
  checked against, so a block could otherwise choose its own difficulty.
  Reddcoin 3.x checked this; the check was lost in the move to 4.22.
  Every mainnet block carries the value the retarget gives.
  - The retarget is computed about 50 times faster, with the same
    results, so checking every header does not slow down initial sync.
  - `getblocktemplate` now fills in `nBits` for every template.

- **Scripts are verified during initial block download and reindex.**
  Earlier 4.22 releases verified transaction scripts only once a node
  had finished its initial sync, so a node syncing from scratch or
  reindexing did not verify them at all. Scripts are now verified for
  every block, except, as in Bitcoin Core, ancestors of the
  `-assumevalid` block. Witness rules apply once SegWit is active, not
  while its deployment is only defined; mainnet does not change, as
  SegWit is not active there.

- **A script that ends with false on the stack fails.** `VerifyScript`
  again rejects an input whose script leaves a false value on top of the
  stack (`SCRIPT_ERR_EVAL_FALSE`), as Bitcoin Core does. Earlier 4.22
  releases had this check commented out.

- **Output totals are range-checked before they are added.**
  `CheckTransaction` checks that each addition to a transaction's output
  total stays within `MAX_MONEY`. Reddcoin's `MAX_MONEY` is close to the
  largest 64-bit value, so outputs each within range could add up past
  it. `CFeeRate` arithmetic is also kept within 64-bit range.

- **A side chain's stake kernels are checked against that side chain.**
  A block's stake kernel was looked up in the transaction index, which
  describes the active chain, so a block on a longer side chain that
  staked a coin created on that side chain was rejected as `bad-pos`.
  The node could not move to that chain.

- **Floating-point consensus results are the same on every platform.**
  The build uses `-ffp-contract=off`, and 32-bit x86 builds use SSE2, so
  compilers cannot change the rounding of the stake reward and retarget
  calculations. Tests pin their results.

- Smaller consensus fixes:
  - `uint256` comparisons compare the full value, where they compared
    only the first 8 bytes.
  - A block's `nTimeMax` is set when it is added to the index.
  - After a reindex, the genesis block is not counted as having generated
    a stake modifier.
  - The inflation measurement is guarded against a chain shorter than its
    window.

Fork warnings
-------------

When this node knows of a chain with more work than its own (by more than 6
blocks' worth) that it does not follow, it now says so in the GUI, in the
`warnings` field of `getblockchaininfo` and `getnetworkinfo`, and through
`-alertnotify` (once per fork). The warning gives the height where the chain
branches off, both chains' heights, and why the other chain is not followed:
its blocks have not arrived or could not be verified, or it contains a block
this node considers invalid.

The first case was not reported before. In August 2024 side chain blocks that
failed the proof-of-stake check stayed as headers, and no node warned. It is
reported once the chain has gone unfollowed for 10 minutes, so an ordinary
reorg raises no warning. The invalid chain warning replaces "We do not appear
to fully agree with our peers", now also sees the whole chain behind a block
marked invalid with `invalidateblock`, and runs `-alertnotify`.

When a reorganisation replaces at least 10 blocks of this node's chain, the
node says so in the GUI, in the `warnings` field of `getblockchaininfo` and
`getnetworkinfo`, and through `-alertnotify`, and logs the old and new tips.
The warning gives the time, the number of blocks replaced, the height where the
chains branch off and both tips' heights, and advises checking recent payments.
It stays up for 24 hours or until a restart. Blocks disconnected with
`invalidateblock` don't count. The new option `-reorgwarndepth=<n>` sets the
depth (0 turns the warning off).

The new option `-forknotify=<cmd>` runs a command once for each of these
warnings, so operators can act on forks without parsing `-alertnotify` text.
In the command, `%t` is replaced by the type (`invalid-chain`, `heavier-chain`
or `deep-reorg`), `%h` by the height where the chains branch off, `%d` by the
other chain's extra work in blocks at our tip's difficulty (for a deep reorg,
the number of blocks replaced), `%o` by our tip's hash (for a deep reorg, the
replaced tip) and `%n` by the other chain's tip hash (for a deep reorg, the new
tip).

Proof of Stake staking fixes
----------------------------

- A locked coin (`lockunspent`, or coin control in the GUI) no longer
  stops a wallet staking. The wallet stakes every coin available to it.
- The transaction fees of a proof-of-stake block are collected into the
  coinstake, as the consensus rules allow. They were left out, and the
  money supply shrank by them.
- The staker brings its wallet up to the chain tip before it builds a
  block, so it no longer builds on a coin view behind the tip.
- The kernel search no longer holds the wallet lock, so the wallet and
  the GUI stay responsive while staking, and the stake weight is
  published from each search pass.
- A spend of an orphaned coinstake is waited out of the mempool before
  the coinstake is abandoned, which crashed the node after a reorg.
- `generatetoaddress` stakes from the wallet the request names.
- Proof-of-stake block templates give the coinstake its fee and sigops
  entries, which made `getblocktemplate` fail an assertion.

Policy
------

- Transactions with `nVersion` below 2 or an `nTime` of 0 are no longer
  relayed or mined in the proof-of-stake era.
- The fee estimator is set for 60-second blocks and Reddcoin's relay fee.
  Its longest horizon is a week (10080 blocks), and the send screen offers
  targets from 2 minutes to a week. Fee estimate files written by earlier
  versions are discarded, and estimates start empty.

P2P and network changes
-----------------------

- A block that arrives before its parent no longer stays requested after
  it has been connected. The node logged "Timeout downloading block" and
  disconnected the peer that had sent it, which stalled block download.

New and Updated RPCs
--------------------

- `getdeploymentinfo` reports each versionbits deployment with its state,
  the signalling in the current window and the last completed windows,
  and bits this release does not know.

- `getblocktemplate` reports `coinstakevalue` for proof-of-stake templates.

- `getblock` with verbosity 2 and `getblockstats` work on proof-of-stake
  blocks. `getblockstats` averages fees and sizes over the transactions it
  counts.

- `createwallet` can make and restore mnemonic wallets, which until now only
  the wallet creation wizard could. Its new arguments are `wallet_type`
  (`bip32`, the default, `bip39` or `bip44`), `mnemonic` (a phrase to
  restore; it implies `bip39` unless `bip44` is given), `mnemonic_passphrase`
  (the BIP39 passphrase, not the wallet passphrase), `language` and
  `entropy_bits` (for a new phrase: 128, 160, 192, 224 or 256 bits, 12 to 24
  words). Mnemonic wallets are legacy wallets only, and cannot be blank or
  have private keys disabled. The result gains `wallet_type`, and `mnemonic`
  for a new phrase, which is the time to write it down. A restored wallet is
  scanned from the start of the chain.

- `getwalletinfo` gains `hd_type`: `bip32`, `bip39`, `bip44`, or `none`.

Wallet
------

- The `-hdseed`, `-mnemonic` and `-mnemonicpassphrase` options are no longer
  read, and no longer appear in `-help`. `-hdseed` replaced the seed of the
  next Bip39 or Bip44 wallet created with the hex it was given. The value was
  not checked, and the wallet was left with no mnemonic phrase, while the
  wizard still showed one that does not restore it. The other two options
  were read and never used. A new mnemonic wallet now always gets its seed
  from its own phrase. A node that still has one of these options set
  starts as before and warns that the option is ignored: remove it from the
  command line or `reddcoin.conf`. Wallets created earlier with `-hdseed` are
  not changed. They have no mnemonic phrase, so back up the wallet file
  itself.

- BIP39 mnemonic phrases and mnemonic passphrases are now Unicode
  NFKD-normalised before they are checked and before the seed is derived, as
  the BIP39 specification requires and as other BIP39 wallets do. A French,
  Spanish, Japanese or Korean phrase typed in composed form, which is what
  macOS, iOS and most input methods produce, failed to validate, because the
  word lists are stored decomposed. It is now accepted and derives the same
  seed as other BIP39 wallets. A Japanese phrase may be typed with the
  ideographic space (U+3000) or an ordinary space, and a new Japanese phrase is
  written with the ideographic space. The same derivation is used by the
  develop line, so a phrase restores the same wallet on both.

  Phrases and passphrases in plain ASCII, which includes every English phrase,
  are not changed by NFKD: their wallets keep the same seed and addresses.
  Existing wallet files are not affected either, since they hold their seed.

  A wallet made with 4.22.9.5 or earlier with a mnemonic passphrase that is
  not plain ASCII can derive a different seed when its phrase is restored with
  this version. If such a restore shows an empty wallet, restore the phrase
  once with 4.22.9.5 to recover the funds, then send them to a new wallet
  made with this version. Wallets with no mnemonic passphrase, or a plain
  ASCII one, are not affected.

- `sethdseed` is refused on a wallet created from a mnemonic (`hd_type`
  `bip39` or `bip44` in `getwalletinfo`). All keys of such a wallet come from
  its mnemonic phrase, and setting a seed replaced the phrase with a plain HD
  seed: the wallet no longer held its phrase, and could not derive any further
  key of the addresses it had given out. To use another seed, create another
  wallet. Wallets with a plain HD seed, and blank wallets, are not affected.

- A wallet restored from its mnemonic phrase, in the wallet creation wizard
  or with `createwallet`, with a wallet passphrase set, now finds its transactions. It used to scan
  the chain before its seed was set up and then showed no transactions and no
  balance until a manual `rescanblockchain`. A wallet restored that way with an
  earlier version and still showing nothing needs `rescanblockchain` once. A
  restore whose scan is cut short, by a shutdown or a crash, now scans again
  from the start of the chain the next time the wallet is loaded.

- A wallet on which `sethdseed` was run by an earlier version, although it had
  been created from a mnemonic, can be used again. Such a wallet failed to load
  with "DeriveNewChildKey: seed not found" once one of its earlier addresses
  had been paid, a node started with it did not start, and a payment to one of
  those addresses while it was loaded stopped the node. It now loads, payments
  to the addresses it holds keys for are credited, and its coins can be spent.
  What it cannot do: it no longer has its mnemonic phrase, and it cannot derive
  any further address of that phrase, so a payment to an address of the phrase
  beyond the ones it already holds is not seen. `debug.log` says so when the
  wallet first meets one of the old keys. Move the funds to a new wallet. If
  the wallet failed to load before, run `rescanblockchain` once after loading
  it: the attempt that failed may have left the block it stopped at unread.

- **The seed and mnemonic phrase of an encrypted wallet are now encrypted.**
  In earlier versions, from v4.22.5 on, a wallet whose seed came from a
  mnemonic phrase kept that phrase, its mnemonic passphrase and its seed
  unencrypted in the wallet file, even when the wallet was encrypted with a
  passphrase. Anyone able to read the file, or a copy of it, could take all
  funds of the wallet without the passphrase.
  This version stores them encrypted. An existing wallet is converted the
  first time it is unlocked, and its file is rewritten.
  - **A wallet that was encrypted with v4.22.5 to v4.22.9.3 may be such a
    wallet without its owner knowing.** Because of a defect corrected in
    v4.22.9.4, encrypting a plain HD wallet with those versions could give it
    a new, generated mnemonic phrase that was never shown. This version says
    so when it loads such a wallet, and `getwalletinfo` reports
    `earlier_seed_keys`. For it, the phrase restores only the addresses
    created after that encryption; the earlier addresses are in the wallet
    file only. The safest course is to create a new wallet, write down its
    phrase, and send all the funds to it (moved coins start their coin age
    for staking again). Otherwise keep a backup of the wallet file, made after
    this version has converted it: it is the only backup that restores every
    address.
  - Wallets that are not encrypted are not changed.
  - In the GUI, opening a wallet that is still to be converted shows a notice
    with **Unlock now** and **Later**. The unlock says beforehand that the
    file will be rewritten, and why, and afterwards what to do. The notices
    about a wallet's seed are shown in that one box, each time the wallet is
    loaded. `reddcoind` and the RPC give them in the `warning` of
    `loadwallet`, under a line `Wallet <name>:`; they are also in `debug.log`.
  - The first unlock after upgrading rewrites the wallet file. On a large
    wallet this can take a while. Do not stop the program during it.
  - A converted wallet cannot be opened by earlier versions, nor read by an
    earlier `reddcoin-wallet` tool, and neither can what this version's
    `reddcoin-wallet salvage` recovers from one. They report "Wallet
    corrupted". The wallet is not damaged.
  - Backups and copies of the wallet file made with earlier versions still
    contain the seed unencrypted. Conversion does not reach them.
    `reddcoin-wallet salvage` leaves a `.bak` copy of the original beside the
    wallet; it is such a copy.
  - If the node stops during the rewrite of a Berkeley DB wallet and the
    wallet is missing afterwards, a file `wallet.dat.rewrite` in the wallet's
    directory is the complete new wallet.
  - `encryptwallet` no longer says that a new HD seed was generated for such
    a wallet. It keeps its seed and its keypool.
  - `getwalletinfo` has three new fields: `hd_secrets_encrypted`,
    `earlier_seed_keys` and, when there is something to say, `hd_warnings`.
    `gethdwalletinfo` has `earlier_seed_keys` and a `warning` with it.
  - A wallet created with a passphrase never has its phrase on disk in clear.
  - A phrase given with `-mnemonic` in a configuration file is still in that
    file.

- **Wallet files in Berkeley DB format no longer take up other memory of the
  program.** Berkeley DB writes whole pages, and the unused part of a page
  held whatever the program's memory had contained before: parts of RPC
  replies and requests, of any wallet the node had loaded. A wallet file, and
  the log files beside it, could contain another wallet's seed, private keys
  or mnemonic passphrase, where `gethdwalletinfo`, `dumpprivkey` or similar
  commands had been used. The memory given to Berkeley DB is now cleared,
  and when a wallet file is rewritten (by `encryptwallet`, and at the
  conversion above) the new file is written through memory of its own, so
  that it keeps nothing of the old file or of other wallets.
  In an encrypted wallet this could include a small number of the wallet's own
  private keys from before it was encrypted, which the passphrase does not
  protect.
  **The first time this version opens a Berkeley DB wallet it rewrites the
  file once**, which removes what earlier versions left, in the file and in
  the log files beside it. It says so at start-up, and once afterwards with
  the reason; the wallets opened at start-up are named together in one
  notice. For a wallet whose seed is still to be encrypted (above), that
  is left to the unlock that encrypts it, since a backup made before then
  would still hold the seed. On a
  large wallet this takes a while; do not stop the program during it. If it
  cannot be done (for example on a full disk), the wallet is used as before
  and the next start tries again. `rewritewallet` does it again on request.
  The rewritten file can still be opened by earlier versions. Wallets in the
  SQLite format are not changed.
  Copies and backups made with earlier versions are not changed and may
  contain such leftovers: make a new backup and destroy the old ones.

- **Changing the passphrase of a wallet left the master key, encrypted with
  the old passphrase, in the wallet file.** `walletpassphrasechange`, and the
  change of passphrase in the GUI, wrote the master key encrypted with the new
  passphrase over the old record, and the wallet file (SQLite) or its log
  files (Berkeley DB) could keep the old one.
  Anyone with the file and the old passphrase could decrypt every private key
  of the wallet. The wallet file is now rewritten after a change of
  passphrase. If that cannot be done, a Berkeley DB wallet is rewritten at its
  next load. Copies and backups made before the change still open with the
  old passphrase: if it was changed because the old one may be known, make a
  new backup, destroy the old ones, and if a copy of the file may have been
  taken, move the funds to a new wallet.

- When a rewrite of the wallet file and a change to the address book came at
  the same moment, both could wait for each other for ever. Fixed.

- **Wallets created with a passphrase by v4.22.7 to v4.22.9.3 have keys on two
  kinds of path.** A wallet created with a passphrase (`createwallet` with
  `passphrase`) by the official Linux builds of those versions derived all of
  its keys on BIP44 paths (`m/44'/coin'/0'/chain/index`), although it is an
  ordinary HD wallet. Later versions derive its new keys on the ordinary paths
  (`m/0'/chain'/index'`). All keys stay in the wallet and all funds stay
  spendable. **But the wallet's HD seed, restored into a new wallet, gives back
  only the keys on the ordinary paths.** For such a wallet the wallet file is
  the only complete backup: back it up, or create a new wallet and move the
  funds to it.
  This version says so when it loads such a wallet, and `getwalletinfo` shows
  `mixed_key_paths`. In the GUI the HD icon in the status bar becomes a
  warning, with the notice in its tooltip, and the Overview page of the wallet
  shows the notice with **Move funds to a new wallet...** and **Back up wallet
  file...**. The same is shown for a wallet with `earlier_seed_keys` (below).
  Moving the funds creates a new wallet, then opens the send page of the old
  one with all of its funds to an address of the new one, to be checked and
  sent. The notice can be hidden until the wallet is next loaded. To check on
  an earlier version: `getaddressinfo` of the
  first address the wallet gave out shows an `hdkeypath` beginning with
  `m/44'`, in a wallet that was not created from a mnemonic phrase.
  The Windows and macOS builds of those versions contain the same defect in the
  source. We have not tested them.

- A wallet whose HD chain record was older than its keys (one restored from
  an earlier copy) recorded over-long derivation paths for new keys, and from
  then on loaded with a warning that data might be missing, and the
  `reddcoin-wallet` tool refused to show or dump it. Fixed, and a wallet that
  already holds such paths has them put right when it is loaded.

- Encrypting a wallet in SQLite format (a descriptor wallet) while the node
  was writing its chain state to disk could stop the node. Fixed.

- **HD accounts.** A legacy HD wallet (`hd_type` `bip32`, `bip39` or `bip44`)
  can hold several accounts, each with its own addresses and balance, all
  from the wallet's one seed or mnemonic phrase. A payment spends the coins
  of one account and returns its change to that account: coins of two
  accounts are never spent in one transaction. Account 0 is the wallet as it
  was before; a wallet without accounts is not changed.
  - `newhdaccount ( "label" force )` creates the next account and returns its
    number and first address. As BIP44 has it, account k is created only once
    account k-1 has a confirmed payment, account 0 included, so that the
    phrase or seed restores every account. `force` creates it anyway, and a
    restore may then not find it (see `rescanhdaccounts` below). A restore
    finds accounts by number, not by label: note the number.
  - A `bip44` wallet derives account k at `m/44'/coin_type'/k'/chain/index`,
    where other BIP44 wallets look for it. A `bip32` or `bip39` wallet derives
    it at `m/k'/chain'/index'`.
  - `listhdaccounts ( hd_account )` lists account 0 and the wallet's accounts
    with their state and balances, and for one account the receive addresses
    it has handed out that are unpaid. `sethdaccount hd_account ( "label"
    retired )` changes the label of an account, or retires it (no new
    address; still watched and spendable) or brings it back.
  - `hd_account` is a new argument of `getnewaddress`, `getrawchangeaddress`,
    `getbalance` (the whole wallet when it is not given), `sendtoaddress` and
    `sendmany`, and an option of `fundrawtransaction`,
    `walletcreatefundedpsbt` and `send`. Without it a payment spends account
    0, or the account of the inputs given, which have to be of one account.
    `getaddressinfo` and `listunspent` give the `hd_account` of an address and
    a coin, `getbalances` the balances of each account (`hd_accounts`), and
    `getwalletinfo` the number of accounts (`hd_accounts`),
    `hd_accounts_inconsistent` and `hd_restore_scan_owed`.
  - `getnewaddress` and `getrawchangeaddress` hand out the next address of an
    account only while one of the last 20 they handed out has a confirmed
    payment, since a restore looks no further; `force` hands one out beyond that gap.
    A payment whose account has 20 unpaid change addresses takes the lowest
    of them again.
  - A fee bump spends the account of the original inputs and keeps the
    original change. Staking stakes the coins of every account, and a stake
    pays the account of its kernel.
  - While the wallet is locked, each account hands out up to 20 addresses
    derived ahead of use, `newhdaccount` hands out the one account kept
    ahead, and payments to them are seen. Beyond that, and for the first
    account, the wallet has to be unlocked.
  - **The first account marks the wallet, and that cannot be undone.**
    Versions without HD accounts, every earlier v4.22.9.x release and
    Reddcoin 3.x among them, and their `reddcoin-wallet` tool refuse to open it with
    "Error loading wallet.dat: Wallet requires newer version of Reddcoin
    Core". The wallet is not
    damaged: open it with this version. A wallet created from a mnemonic
    phrase is marked by a restore only when the restore finds an account above
    0 that was used.
  - A wallet that holds accounts keeps its seed: `sethdseed` is refused, and
    `encryptwallet` keeps the seed and the keypool, where it gives a plain HD
    wallet without accounts a new seed.
  - **Restoring.** `createwallet` with `mnemonic` looks for the accounts of
    the phrase, as BIP44's account discovery does, and reports in
    `hd_restore` the type the phrase was restored as, its first path, how
    many addresses of account 0 were found used, and the accounts found.
    `hd_accounts=false` restores account 0 alone. A `bip32` wallet has no
    phrase: create a blank wallet (`createwallet` with `blank=true`, and
    `passphrase` to encrypt it), unlock it, give it the `hdseed=1` key of a
    `dumpwallet` file with `sethdseed true "<key>" {"hd_accounts": true}`,
    then run `rescanhdaccounts`.
  - `rescanhdaccounts ( count )` scans the whole chain for the accounts of
    the wallet's seed and for every other transaction of the wallet. It looks
    at the account after the highest used one, and `count` (1 to 20) at more:
    an account created with `force` after an account that had no payment is
    found only if `count` reaches it. It also finds the accounts that a copy
    of the wallet made before its first account has not seen. It is refused
    while the wallet is locked or unlocked for staking only, and for a wallet
    holding keys of a seed that encryption or `sethdseed` replaced, which
    cannot reach the accounts of the earlier seed.
  - `importwallet` imports the keys of accounts as keys of their own, spent
    with account 0. To restore accounts, restore the phrase or the seed.
  - **Never salvage a wallet that holds HD accounts with the wallet tool of an
    earlier version.** It drops what marks the wallet, and an earlier version
    then opens the result as an ordinary wallet and spends the coins of its
    accounts together. This version's `reddcoin-wallet salvage` keeps them.
    This version also puts right a wallet that an earlier tool salvaged: it
    finds the account keys from the seed when the wallet is loaded, or at its
    next unlock if it is encrypted, and marks the wallet again; the labels of
    the accounts are lost. Until then `getwalletinfo` shows
    `hd_accounts_inconsistent` and the Overview page a notice.
  - Descriptor wallets keep account 0 only: `newhdaccount`, `sethdaccount` and
    an `hd_account` above 0 are refused. Use a separate wallet to keep funds
    apart.

- Wallet files are no longer written back whole every two seconds after
  a change, only the pages that changed.

- An encrypted wallet with a plain HD seed loads without losing its seed.

- The scrypt scratchpad is no longer on the stack, which crashed builds
  with a small thread stack (the Alpine Docker image).

GUI
---

- The debug window has a new **Network Upgrades** tab (Window > Network
  Upgrades, Ctrl+U). It lists every versionbits deployment this release
  knows, with its state and, while a deployment is being signalled, a bar
  showing how many blocks of the current window set its bit against the
  lock-in threshold. Bits this release doesn't know are listed in a separate
  section, in a warning colour, with a link to download a newer release. The
  tab shows the same numbers as the `getdeploymentinfo` RPC.

- The Network Upgrades tab also shows, for each deployment being signalled
  or locked in and each unknown bit, a small bar for each of the last 8
  completed windows: the share of that window's blocks that signalled,
  against the threshold, so you can see whether support is growing. The
  `getdeploymentinfo` RPC reports the same counts as a `history` array for
  each deployment and unknown bit, starting at `period.history_start`.

- A new icon in the status bar, beside the connection and sync icons, shows
  when a network upgrade is under way. It is hidden while there is nothing
  to report. An up arrow, in the theme's icon colour: a rule change this
  release knows is being signalled or is locked in. An amber warning sign:
  recent blocks signal a rule change this release does not know, use a block
  version it does not recognise, or a chain with more work than ours is
  invalid to this node or not being followed, or this node recently replaced
  many of its latest blocks in a reorganisation. A red warning sign: a rule change this release does
  not know is locked in or in effect, and this release must be upgraded. Its
  tooltip gives the reasons, and clicking it opens the Network Upgrades tab.

- HD accounts in the GUI (see Wallet above), for legacy HD wallets with
  private keys:
  - An **Accounts** tab, beside Receive, lists account 0 and the wallet's
    accounts with their label, state and balances; account 0 is shown as
    "Default". It creates the next account, renames, retires or brings back
    an account, lists the unpaid receive addresses of an account, and looks
    for accounts in the block chain (**Find accounts**, as
    `rescanhdaccounts`). While the account before the next one has no
    confirmed payment, New account explains that a restore may not find the
    new account, and creates it only when **Create anyway** is ticked (as
    `force`). The first account asks for confirmation, since it marks the
    wallet.
  - The Send page has a **Spend from** selector at the top. The balance,
    Use available balance, coin control and the payment follow the account
    chosen; changing it clears the coins chosen in coin control.
  - The Receive page has an account selector for a new address, and its
    list of requests an Account column.
  - The transaction list has an Account column and an account filter. A
    payment sent and a stake are in the account of the coins they spend.
  - The Overview page shows account 0's funds as Available, a line with
    what the other accounts hold, and the whole wallet in Total, and says
    when the wallet has to be unlocked to finish finding addresses of its
    accounts. Where an account needs the seed of an encrypted wallet, the
    passphrase is asked for.
  - **Move funds to a new wallet...** moves each account that holds funds in
    its own transaction, to an account of the new wallet numbered from 0,
    after showing the plan and the transactions with their fees. The new
    wallet has to be a legacy mnemonic wallet (`bip39` or `bip44`).

- After the wallet creation wizard restores a wallet from a mnemonic phrase,
  a report gives the type it was restored as, its first path, how many
  addresses of account 0 and which accounts were found, and warns when
  nothing was found: a wrong wallet type or mnemonic passphrase restores an
  empty wallet without an error.

- The transaction list and the minting table update only the rows a new
  block changes, so the GUI stays responsive while blocks arrive.

- Theme and icon colours follow the selected style, and the toolbar shows
  the ReddCoin wordmark, sharp at any display scaling.

Build and testing
-----------------

- The macOS release is notarized and its standalone binaries are signed,
  and Guix builds for `arm64-apple-darwin`.
- Every pull request into the release line is built and tested on GitHub
  Actions, with the unit, Qt and functional test suites.

4.22.9.6 change log
===============

A detailed list of changes in this version follows. To keep the list to a manageable length, small refactors and typo fixes are not included, and similar changes are sometimes condensed into one line.

### Reddcoin commit history 4.22.9.6
 - #e72ff455b qt: time the per-block transaction table refresh (John Nash)
 - #c71b8814f qt: refresh only the transaction rows a new block can change (John Nash)
 - #1986a7553 qt: answer address label lookups from the model's own index (John Nash)
 - #12b414b25 qt: skip the search strings when the transaction filter has no search (John Nash)
 - #199b355b0 staker: publish the stake weight from the search pass (John Nash)
 - #4dc5da5d2 test: cover the published stake weight's known and unknown states (John Nash)
 - #d79c64aab staker: publish the weight on passes that find a kernel too (John Nash)
 - #6713b87c7 wallet: stop asking the chain whether a confirmed transaction is final (John Nash)
 - #68106c470 test: pin trust and availability without the finality check (John Nash)
 - #5fa867fc3 crypto: keep the scrypt scratchpad off the stack (John Nash)
 - #e856ed169 test: hash a proof-of-work header on a small thread stack (John Nash)
 - #ebc757fbc test: round the small-stack guard up to a whole page (John Nash)
 - #812c67421 pos: split CreateCoinStake into collect, search and build (John Nash)
 - #3e1f2f087 staker: search for a kernel without holding the wallet lock (John Nash)
 - #1882cdb71 test: pin the stake candidate, search and build contract (John Nash)
 - #ded816711 staker: annotate BuildCoinStake's lock requirements (John Nash)
 - #0e52c183e qt: build the minting table from unspent outputs and update it by row (John Nash)
 - #707c21ce9 wallet: write only the changed pages in the periodic flush (John Nash)
 - #5cd3426eb macdeploy: notarize the app bundle when creating the detached signature (John Nash)
 - #e0eee7c93 guix: update signapple to 0.2.0, built on the pinned python 3.8 (John Nash)
 - #4ca5bae14 guix: codesign the standalone macOS binaries (John Nash)
 - #58301c88d guix: drop the packages only the old signapple used (John Nash)
 - #4b4bc5340 devtools: make security-check work on LIEF 0.13 and newer (John Nash)
 - #b61610e40 pos: take a side-chain kernel's stake modifier from its own chain (John Nash)
 - #7f3ea4226 pos: look up a side-chain kernel's coin on its own chain (John Nash)
 - #8763dfc00 guix: fetch the pinned Guix from Codeberg (John Nash)
 - #0d0d33b75 build: use macOS 11 SDK (Xcode 12.2) (John Nash)
 - #c21e6a316 depends: support the arm64-apple-darwin host (John Nash)
 - #1863bd19f contrib: support arm64 darwin in security checks (John Nash)
 - #eab4570ff guix: use autoconf 2.71 (John Nash)
 - #758e2410b guix: drop the darwin version from the x86_64 macOS host (John Nash)
 - #4581af493 guix: name the macOS outputs after the host (John Nash)
 - #74ff4deae node: look up the macOS release files by their new names (John Nash)
 - #5e08e599d doc: publish the signed macOS files under their old names too (John Nash)
 - #beb1cfb7f guix: add arm64-apple-darwin host (John Nash)
 - #66eafc7de macdeploy: keep the signatures of each architecture apart (John Nash)
 - #63c3b63d2 doc: sign and publish the arm64-apple-darwin build (John Nash)
 - #8e232c1e4 node: offer the arm64 macOS build to arm64 nodes (John Nash)
 - #370f30d05 depends: use latest config.guess and config.sub for cctools (fanquake)
 - #a0691fe8c build, qt, macOS: Don't pass -device-option when building natively (Hennadii Stepanov)
 - #a2edcf1ec pos: stake every available coin, so a locked coin no longer stops staking (John Nash)
 - #225de5163 pow: honor fPowNoRetargeting in GetNextWorkRequired on regtest (John Nash)
 - #3bd3a5286 wallet: wait for a spend to leave the mempool before abandoning its coinstake (John Nash)
 - #b4e469853 build: compile with -ffp-contract=off (John Nash)
 - #6845224c2 doc: Apple Silicon native build notes (John Nash)
 - #0c38f6fc1 test: pin the integer results of floating-point consensus code (John Nash)
 - #35ab742dc build: use SSE2 floating point on 32-bit x86 (John Nash)
 - #2e5ac05cf test: suppress the intended wraparound in fp_consensus_tests (John Nash)
 - #ea558620f fix getblock verbosity=2 for stake transactions (John Nash)
 - #b3fc414f1 fix: Skip coinstake in getblockstats fee calculations (John Nash)
 - #f80722685 fix: Add coinstake sigops entries to block template for PoS blocks (John Nash)
 - #f4fdffc39 fix: Prevent SetSeedFromSeedId crash on encrypted wallet load (John Nash)
 - #74a180ec8 test: an encrypted wallet keeps its HD seed when loaded (John Nash)
 - #675fd39f5 pos: collect block transaction fees into the coinstake (John Nash)
 - #6fe5ab1c7 rpc: stake from the requested wallet in generatetoaddress (John Nash)
 - #f2de582a1 wallet: stop reading -hdseed, -mnemonic and -mnemonicpassphrase (John Nash)
 - #5ac1f5714 wallet: drop a mask that does nothing from the BIP44 key path read (John Nash)
 - #174b00f77 rpc: refuse sethdseed on a wallet created from a mnemonic (John Nash)
 - #ded84b184 wallet: do not fail when a key of a seed that cannot be derived from is used (John Nash)
 - #87cbd92da wallet: release a wallet whose load failed after it was attached to the chain (John Nash)
 - #55c114443 wallet: give a derived key the path of its own index only (John Nash)
 - #5e724c4ad wallet: put right at load the over-long key paths earlier versions wrote (John Nash)
 - #6865b66b6 wallet: take the wallet lock before the batch when the best block is written (John Nash)
 - #80d410fc0 wallet: say when a plain wallet has keys of its seed on two kinds of path (John Nash)
 - #846da7034 doc: release notes for the key-path fix and the lock at chain-state writes (John Nash)
 - #50333664c test: run the wallet tool through the framework's command runner (John Nash)
 - #5454949ce test: take develop's functional test suite (John Nash)
 - #c7fdb9814 test: run nodes with develop's regtest deployment schedule (John Nash)
 - #7e717f9d5 test: refresh the coin list before the second large block (John Nash)
 - #96f62b188 test: wait for late walletnotify writes before clearing the directory (John Nash)
 - #9a7909793 test: lock us0 while the wallet funds its own txn in mempool_unbroadcast (John Nash)
 - #384c31190 test: check the dev fund share of coinstake fees exactly (John Nash)
 - #1f7524a30 test: take the tests that fail on this line out of the default run (John Nash)
 - #291a409f9 pos: do not count the genesis block as having generated a stake modifier (John Nash)
 - #05324ea6e test: run wallet_basic.py --legacy-wallet in the base list again (John Nash)
 - #3f583a259 ci: build every PR into the release line on GitHub Actions, tests off (John Nash)
 - #2ab252940 depends: silence GCC 12 array-bounds error in libxkbcommon (John Nash)
 - #bd81edb34 contrib: fix install_db4.sh config.guess/sub download from savannah (John Nash)
 - #9545a6c12 contrib: take config.guess and config.sub from the tree, not savannah (John Nash)
 - #67fc44d2a contrib: check the BDB tarball with shasum on macOS (John Nash)
 - #4fb21c33a build: stop asking for a Boost.System library (John Nash)
 - #af792b04e build: split the joined lines in the Qt test file lists (John Nash)
 - #d704527bc lint: let check-doc.py accept the ignored seed options (John Nash)
 - #ecb00a29f doc: keep the @par paragraph on the line after its title (John Nash)
 - #e8223148a net: fix thread-safety analysis error in ProcessMessage (John Nash)
 - #19fab632b rpc: drop the update check's unused response limit from server.cpp (John Nash)
 - #8c8664060 ci: install zlib in the TSan job (John Nash)
 - #c4a9f01bc upnp: accept the miniupnpc 2.2.8 API (John Nash)
 - #d8bfc51d1 ci: leave the no-wallet job out on the release line for now (John Nash)
 - #b555c3ef0 node: verify the update host with host_name_verification on Boost 1.73+ (John Nash)
 - #08af2300e wallet: drop the Boost.Filesystem names removed in 1.85 (John Nash)
 - #08ed307f2 lint: allow boost/version.hpp, and reword a comment codespell reads (John Nash)
 - #5139ca6db wallet: annotate GetEncryptionKey with the lock its reference needs (John Nash)
 - #c553a4f76 util: return the cached directory paths by value (John Nash)
 - #b52471419 test: name Boost.Process v1 in the system test too (John Nash)
 - #d19445b98 devtools: take develop's test-security-check.py (John Nash)
 - #1282de616 test: fix uint256 operator< bug and add comprehensive uint512 tests (John Nash)
 - #7e995cdf9 test: read the expected cheap hash with ReadLE64 (John Nash)
 - #a223361a4 validation: set nTimeMax during block index creation (John Nash)
 - #3cac3a4cc script: restore the final stack check in VerifyScript (John Nash)
 - #eeff5a716 consensus: range check the output total before each addition (John Nash)
 - #a7c7cf19b policy: keep CFeeRate arithmetic within int64_t (John Nash)
 - #14b498910 test: cover the CheckTransaction output total range check (John Nash)
 - #71a8a13af test: update bloom_create_insert_key test to use Reddcoin private key (John Nash)
 - #f3977014e test: convert Bitcoin WIF keys to Reddcoin format in descriptor_tests (John Nash)
 - #394708d1a test: fix key_io test vectors for Reddcoin (John Nash)
 - #ea3c52656 test: update message verification test vectors for Reddcoin addresses (John Nash)
 - #5c3de586b test: update Taproot address in script_standard_tests for Reddcoin (John Nash)
 - #ce2fd07f0 test: convert Bitcoin WIF keys to Reddcoin and fix CLI typo in rpc_tests (John Nash)
 - #98fd384ec test: convert Bitcoin WIF keys and addresses to Reddcoin in key_tests (John Nash)
 - #98d61bc9c test: add Reddcoin PoS fields to Coin serialization test data (John Nash)
 - #5a44d2c98 test: add vchBlockSig field to TestHeaderAndShortIDs class (John Nash)
 - #868d73b6b test: manually serialize transaction in SignatureHashOld to exclude nTime (John Nash)
 - #3b94986db test: ensure nTime is non-zero for PoS transactions in RandomTransaction (John Nash)
 - #dbccb14e5 test: regenerate sighash.json test vectors for Reddcoin (John Nash)
 - #bbf0662bb test: fix transaction_tests for Reddcoin PoS transaction format (John Nash)
 - #f757e9797 test: adjust stale_tip_peer_management for Reddcoin block timing (John Nash)
 - #26f29f678 test: reddcoin specific blocks and filters (John Nash)
 - #45c8e92fc test: fix txvalidation_tests for Reddcoin transaction format and regtest mode (John Nash)
 - #3bec023b1 test: drop signet_parse_tests and use the line's assumeutxo values (John Nash)
 - #59fa43a8b test: place hasBlocks heights relative to the 60-block fixture tip (John Nash)
 - #e48909f1d test: describe the placeholder nTime in txvalidation_tests (John Nash)
 - #ccfccf211 test: comprehensive rewrite of psbt_wallet_tests for Reddcoin (John Nash)
 - #a987b252d test: adapt wallet_tests to the 60-block fixture and Reddcoin rewards (John Nash)
 - #19b748959 test: fixed block chain building: (John Nash)
 - #197cd558c test: use GetBlockSubsidy for dynamic block reward in miner tests (John Nash)
 - #db838cb56 test: validate miner_tests templates directly on this line (John Nash)
 - #c77155c20 fix: adapt validation_block_tests for PoS consensus (John Nash)
 - #5dfba2af9 test: drop unused processed result in validation_block_tests (John Nash)
 - #1eaf5d510 test: screen BLOCK_FAILED_MASK in processnewblock_signals_ordering (John Nash)
 - #3092e3983 test: pay the subsidy for the block's real height in validation_block_tests (John Nash)
 - #bcbf704d6 test: keep Boost.Test checks off the worker threads in validation_block_tests (John Nash)
 - #75f50f62f test: build TestChain100Setup to height 100 with PoS blocks (John Nash)
 - #3f6a35992 test: use stakeBlocks in findCommonAncestor test (John Nash)
 - #335a4fdb2 fix: blockfilter index tests to use Scrypt PoW (John Nash)
 - #fd5c75972 test: update blockfilter_index_tests to use PoW-only chain (John Nash)
 - #94ca986ce test: use CreateAndProcessPoSBlock in coinstatsindex test (John Nash)
 - #1320f0b77 test: fix txindex_tests for Reddcoin PoS consensus (John Nash)
 - #043a32968 fix: adapt txvalidationcache_tests for PoS consensus (John Nash)
 - #e0020a457 test: adapt chainstatemanager snapshot test for PoS consensus (John Nash)
 - #ac84eea7a test: Find unspent coinbases for PoS-compatible test setup (John Nash)
 - #1c53af4fe test: take develop's index and chainstatemanager tests for the PoS fixture (John Nash)
 - #003754ca4 chainparams: set the regtest height-110 assumeutxo hash to the test chain's (John Nash)
 - #423c532fa test: fix importmulti_rescan deadlock by cleaning up m_wallet (John Nash)
 - #478a6667c test: clean up m_wallet in importwallet_rescan test (John Nash)
 - #9d1efc28a test: adapt wallet_tests to the PoS TestChain100Setup (John Nash)
 - #29d9f3151 test: keep the PoS fixture's staking wallet private and its blocks clean (John Nash)
 - #340b20442 test: adapt interfaces, sethdseed and txvalidationcache tests to the PoS fixture (John Nash)
 - #bbce8a16f qt/test: drop the extra PoW blocks from the wallet GUI test (John Nash)
 - #860551648 qt/test: take develop's wallet GUI tests (John Nash)
 - #ffc6f046e bench: set up chain params before reading Params() in AssembleBlock (John Nash)
 - #5218672df bench: fix out-of-range vector access in AssembleBlock (John Nash)
 - #f31f5ca24 bench: cap AssembleBlock mine loop at nLastPowHeight (RED-47) (John Nash)
 - #34ad7769f bench: replace Bitcoin sample block with real Reddcoin block 4953811 (John Nash)
 - #fbd08db56 bench: use a valid Reddcoin regtest address for the wallet balance benchmark (John Nash)
 - #3242183a3 bench: cap WalletBalance setup mining within the PoW range (John Nash)
 - #23a72b557 test: annotate the miner_tests template check with cs_main (John Nash)
 - #37fe421b1 net: Make p2p timeout mockable and type safe (John Nash)
 - #d6e90e0c0 index: don't rewind to a null tip on a stale genesis BlockConnected (John Nash)
 - #3ea65e764 ci: run the tests on the release line (John Nash)
 - #abd06ad4d ci: fetch Reddcoin's previous release, not Bitcoin's (John Nash)
 - #03a05c5dc ci: try more than one source for a previous release (John Nash)
 - #df22a61e0 test: adapt bitcoin-util-test for ReddCoin (binary name, addresses, tx format) (John Nash)
 - #e389f96ed test: pin the util test vectors to this line's version 2 transactions (John Nash)
 - #06d663176 test: add ConnmanTestMsg::SetPeerConnectTimeout (John Nash)
 - #ba8a35dcc test: Fix outbound_slow_chain_eviction with mocktime (John Nash)
 - #042220794 test: list the two develop-only compat tests as known failing (John Nash)
 - #ad266f714 ci: create the Wine prefix before the Win64 unit tests (John Nash)
 - #11539b775 test: keep RPCs covered only by known-failing tests out of the coverage gate (John Nash)
 - #93c495fed test: let the wallet catch up before staking a test block (John Nash)
 - #de2d358ac validation: warn about unknown rule changes earlier, and say what to do (John Nash)
 - #1d24b3785 test: cover the upgrade warnings at every stage (John Nash)
 - #16d84062d versionbits: count per-bit signalling for the current and previous period (John Nash)
 - #4aff1e804 miner: honour -blockversion on regtest again (John Nash)
 - #a927e9c9d rpc: add getdeploymentinfo with signalling for every bit (John Nash)
 - #44004d423 test: settle block relay before mocktime moves in rpc_getdeploymentinfo (John Nash)
 - #75cdf45a0 rpc: report coinstakevalue in getblocktemplate (John Nash)
 - #bfbd2090e validation: skip the PoS block signature only when fCheckPOW is unset (John Nash)
 - #080d96286 test: move the coinstake time with the block in mining_basic (John Nash)
 - #b2498dfcb test: carry the block signature in a hand-built compact block (John Nash)
 - #aa0ffc8b6 test: submitheader is covered by mining_basic again (John Nash)
 - #c151f12c0 node: report when a deployment's current state began (John Nash)
 - #33cef385a qt: add a Network Upgrades tab to the debug window (John Nash)
 - #c71a833f6 qt: fix theme/style coordination and icon re-colorization (John Nash)
 - #5d6301869 node: report which kinds of warning are up (John Nash)
 - #999fa2c0b qt: add a network upgrade indicator to the status bar (John Nash)
 - #2151a28ea rpc: report signalling for the last completed periods (John Nash)
 - #7d9c89399 qt: show each deployment's signalling history in the Network Upgrades tab (John Nash)
 - #9a380f6d3 validation: warn when a chain with more work isn't followed (John Nash)
 - #664734c87 qt: show the heavier chain warning in the status bar indicator (John Nash)
 - #8dd08b37e validation: warn on deep reorgs (John Nash)
 - #b64d4de8a qt: show the deep reorg warning in the status bar indicator (John Nash)
 - #ec27c39e0 validation: add -forknotify for fork and reorg warnings (John Nash)
 - #33d8f2bd7 policy: don't relay or mine v1 or nTime-0 transactions in the PoS era (John Nash)
 - #73fc6224b test: use v2 transactions in tx_mempool_block_doublespend (John Nash)
 - #a59a7b293 test: use a v2 transaction for the BIP68 case in mempool_accept (John Nash)
 - #ab326e040 test: return the tracked-separately tests to the default run (John Nash)
 - #3aa8db9e6 pos: guard the inflation measurement against a short chain (John Nash)
 - #3f1d7c835 rpc: honour the height argument on the inflation RPCs (John Nash)
 - #db528218f test: return rpc_inflation to the default run (John Nash)
 - #cbaf1bf95 test: run the BIP68/CSV tests with the v2 threshold (John Nash)
 - #30a31b0a0 validation: verify scripts during initial block download (John Nash)
 - #0ef24b418 consensus: apply witness rules once SegWit is active (John Nash)
 - #c05d01af8 test: make the new functional tests executable (John Nash)
 - #ebbaccc8b test: set mocktime before connecting nodes in feature_fee_estimation (John Nash)
 - #9e3f6582c test: advance the clock one second in p2p_invalid_block's future-time step (John Nash)
 - #d0cb3af31 pos: sync the wallet to the tip before building a stake block (John Nash)
 - #f10ad876b test: run feature_nulldummy, feature_reindex and rpc_getchaintips again (John Nash)
 - #6904259a3 net: close the request of a block that arrived before its parent (John Nash)
 - #4db8d5d4f rpc: average getblockstats over the transactions it counts (John Nash)
 - #58c654619 wallet: remove debug code that prints a mnemonic and its seed (John Nash)
 - #82a7159a7 rpc: say that a mnemonic wallet keeps its seed when it is encrypted (John Nash)
 - #b3662edf1 wallet: keep no copy of a seed key in a chain once the wallet is encrypted (John Nash)
 - #a7a5f3890 wallet: give Berkeley DB memory that is zeroed and cleansed (John Nash)
 - #6df9da868 test: no memory of the process in the files of a Berkeley DB wallet (John Nash)
 - #93f300e31 test: page gaps on this line, with a plain HD wallet as the source (John Nash)
 - #6a58f053a depends: BDB_UMRW, to build Berkeley DB with UMRW defined (John Nash)
 - #47d06152e wallet: a record and a flag for the encrypted secrets of an HD chain (John Nash)
 - #f88ce3f5c wallet: keep the seed of an encrypted wallet encrypted (John Nash)
 - #b6fd7d94d wallet: take the wallet lock before opening an address book batch (John Nash)
 - #a7ad87b4b wallet: finish a rewrite that is still owed, and let SQLite drop its journal (John Nash)
 - #68c150f2e wallettool: salvage keeps the encrypted secrets of an HD chain (John Nash)
 - #384e1b6e9 wallet: tell the owner where the seed of a wallet is kept (John Nash)
 - #a42af3091 test: every state a wallet's seed can be found in, and a move that fails (John Nash)
 - #d8386f88b wallet: owe the rewrite after encryptwallet as after a move at unlock (John Nash)
 - #f4b69c948 wallet: keep the kind of a wallet whose flag could not be put back (John Nash)
 - #b514ba927 wallet: flag a salvaged wallet that kept its secrets; info and dump write nothing (John Nash)
 - #e4cbaf0bc wallet: assert the wallet lock where the key manager asks the wallet (John Nash)
 - #c9ce6b6a0 test: the move and the creation when their transaction cannot begin or commit (John Nash)
 - #8cdaa8805 wallet: rewrite the file once when a mnemonic wallet is encrypted (John Nash)
 - #5dc1d6a34 test: no secret of one wallet in the files of another (John Nash)
 - #c11f35a31 test: a wallet whose seed cannot be read, and the wallets left alone (John Nash)
 - #2cd38ab5a test: the wallet tool shows a wallet without writing to it, and salvage flags (John Nash)
 - #e3d070f7b test: start the earlier version for real in the unreadable-seed test (John Nash)
 - #f3984a021 test: the storage tests on this line (John Nash)
 - #8d88c87ae test: run the wallet tool of the build under test (John Nash)
 - #042a7c720 test: a key record salvage skips is not a failure if no key is missing (John Nash)
 - #e5548f6f9 wallet: let go of a wallet whose creation failed (John Nash)
 - #0ca00a358 qt: tell the owner where the seed of a wallet is kept, and before a long unlock (John Nash)
 - #f9b8aaa96 wallet: write a rewritten Berkeley DB file through a cache of its own (John Nash)
 - #584bbb598 wallet: stop when Berkeley DB does not take the functions it allocates with (John Nash)
 - #7477ad2f9 wallet: a rewrite replaces a file left in its way, and fails on a key it already wrote (John Nash)
 - #dbad54394 test: name the file before opening it in the tests that search wallet files (John Nash)
 - #74e0033e1 wallet: say what is known of an earlier seed's keys, and from the move on (John Nash)
 - #ce74918eb doc: say in the release notes what the runs show (John Nash)
 - #290ce14d8 wallet: rewrite every Berkeley DB wallet once, at its first load (John Nash)
 - #92e63769e wallet: rewrite the file after a change of passphrase (John Nash)
 - #fe0ff6d03 wallet: the name of a wallet on a line of its own in its load notices (John Nash)
 - #aafa4d94b wallet: say why a wallet file is rewritten (John Nash)
 - #46f309c0f wallet: tell the owner of a wallet an earlier version reseeded what it means and what to do (John Nash)
 - #c69f15129 qt: show the notices about a wallet's seed once, in one box (John Nash)
 - #ae7582948 doc: say in the release notes what a wallet's notices say, and where (John Nash)
 - #044ea1b61 wallet: say at load what to do about keys of two kinds of path (John Nash)
 - #3043cec5a qt: keep the notice about keys the seed does not restore in view, with its actions (John Nash)
 - #96fd50b99 test: expect the first-load rewrite notice for release wallets in wallet_mixed_key_paths (John Nash)
 - #73a699ebe qt: fill the label of the payment that moves the funds to a new wallet (John Nash)
 - #d11671e35 qt: say that coins not mature yet stay behind when funds are moved (John Nash)
 - #2e9aebe88 wallet: scan a restored wallet after its seed is set up (John Nash)
 - #8e4d837d4 doc: release note for the scan of a wallet restored with a passphrase (John Nash)
 - #873c21b06 wallet: createwallet arguments for mnemonic wallets, getwalletinfo hd_type (John Nash)
 - #f3478ff03 doc: release note for the createwallet arguments of mnemonic wallets (John Nash)
 - #8512f676a util: vendor utf8proc v2.9.0 as a src/ subtree (John Nash)
 - #06a98c646 build: wire utf8proc into the autotools build (John Nash)
 - #3924ca81c bip39: normalize mnemonic and passphrase to NFKD (John Nash)
 - #9e192c24c bip39: NFKD test coverage and canonical Japanese generation (John Nash)
 - #09bf83ef0 bip39: normalize the whole salt string per BIP39 (John Nash)
 - #11bad083c lint: treat the utf8proc subtree as vendored, spaces in the bip39 test (John Nash)
 - #6946b6e3d doc: release note for BIP39 NFKD normalisation on 4.22.9 (John Nash)
 - #b504de547 wallet: count only account 0 when a chain is rebuilt from key paths (John Nash)
 - #704ae9a9b wallet: derive a key of any HD account (John Nash)
 - #7e5a1dd72 wallet: accept a key path with an account, add the account records and FEATURE_HD_ACCOUNTS (John Nash)
 - #c9e71b9e3 wallet: keep a look-ahead of HD accounts and mark the wallet (John Nash)
 - #f06314796 wallet: do not mix HD accounts in a transaction (John Nash)
 - #d2bdfae74 wallet: keep the seed of a wallet that holds HD accounts (John Nash)
 - #70e35b8ab rpc: add newhdaccount, listhdaccounts, sethdaccount, and hd_account on address, balance and send commands (John Nash)
 - #99f9607e1 qt: show what the wallet can spend when it holds HD accounts (John Nash)
 - #c6dba87d6 wallet: find HD accounts when restoring (John Nash)
 - #c713e4863 wallet: add rescanhdaccounts and sethdseed hd_accounts, repair accounts an earlier salvage hid (John Nash)
 - #1996399fb test: --otherline, to run a node of the other release line's build (John Nash)
 - #a486368dd test: move wallets with HD accounts between the develop and 4.22.9 builds (John Nash)
 - #3d75af40c doc: release note for HD accounts (John Nash)
 - #bc7f52d45 test: run wallet_hd_secrets_migration.py on the line without fixtures (John Nash)
 - #1c613acc7 wallet: give the GUI what it needs to show and manage HD accounts (John Nash)
 - #b934f769a qt: add an Accounts page for HD accounts (John Nash)
 - #2e53bc48e qt: choose the HD account in the send and receive pages (John Nash)
 - #a99de65f1 qt: show and filter the HD account of transactions (John Nash)
 - #adbbe84a8 qt: move funds an HD account at a time (John Nash)
 - #7c69c9e6c qt: report what a restore from a phrase found (John Nash)
 - #ca0dcecda doc: release note for the HD accounts GUI (John Nash)
 - #41d614b99 qt: follow HD account changes made outside the GUI (John Nash)
 - #3833a3bf3 qt: create an HD account before the one before it is paid (John Nash)
 - #028e2e5ef qt: keep the HD account columns narrow (John Nash)
 - #c61092b14 wallet: keep the restore scan owed in memory for the GUI (John Nash)
 - #d7d8f6536 test: Fix segfault in the psbt_wallet_tests/psbt_updater_test (Hennadii Stepanov)
 - #20799b392 qt: say why there is no fee estimate, without promising it comes (John Nash)
 - #2cf09c405 policy: discard fee_estimates.dat written with the old estimator parameters (John Nash)
 - #1f7b935b2 policy: set the fee estimator buckets from the minimum relay fee (John Nash)
 - #7f1ababa2 policy: scale the fee estimator's decay and sufficiency to 60-second blocks (John Nash)
 - #2d4484d1e policy: let fee estimates reach a week of 60-second blocks (John Nash)
 - #9123396e7 qt: draw the toolbar logo at the screen's pixel ratio (John Nash)
 - #cf9fb1e57 qt: render the icons and the wordmark from the ReddCoin SVG sources (John Nash)
 - #8ae9e243c qt: show ReddCoin on the toolbar in the brand colours (John Nash)
 - #59ebcf9c3 contrib: note why render-icons.py's browser call is safe (John Nash)
 - #5390e9a90 validation: a proof-of-stake coinbase pays nothing (John Nash)
 - #ba5211154 consensus: keep two mainnet blocks valid under the PoS coinbase rule (John Nash)
 - #f3aa14d9d pow: make the difficulty retarget fast without changing its results (John Nash)
 - #14af2be79 validation: check block nBits against the retarget rule (John Nash)
 - #e991d9a97 validation: leave the chain of a listed invalid block at startup (John Nash)

Credits
=======

Thanks to everyone who directly contributed to this release:

- fanquake
- Hennadii Stepanov
- John Nash

As well as to everyone that helped with translations on
[Transifex](https://www.transifex.com/reddcoin/reddcoin/).
