#!/usr/bin/env python3
# Copyright (c) 2026 The Reddcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test that develop and the 4.22.9 line agree on CSV and SegWit, before and after activation.

The other line's build is named by --otherline (or OTHERLINE_BUILDDIR); without it
the test is skipped. Four nodes:

- node0: this build, upgraded: CSV and SegWit scheduled (start 0, no timeout).
- node1: the other line's build, upgraded with the same parameters.
- node2: this build, not upgraded: CSV and SegWit never active. It makes blocks
  that are valid under the old rules but not the new ones, with generateblock.
- node3: the other line's build, not upgraded: a follower, like a 4.22.9.x node
  on mainnet that has not upgraded.
- node4: a 4.22.9.x release, not upgraded: releases/v4.22.9/bin in the
  previous-releases directory, or the release named by --release; without one the
  test runs on four nodes. The stock v4.22.9.0 binary cannot run here: it leaves
  the regtest PoS start height unset, so it differs on every start. Use a v4.22.9
  build with the regtest heights fixed (the v4.22.9-regtest branch fixes them), or
  4.22.9.3 or later. It follows the chain and uses its wallet: it receives from
  develop and the line, and pays them, before and after activation.
  It stakes only in the last phase, with node0's buried coinbase coins.

Every node pins every deployment, because the regtest defaults differ between the
lines (develop schedules CSV, SegWit and Taproot from 0, the line has them never
active). CLTV is scheduled on all four and Taproot is never active, as on mainnet.

- Signalling: the upgraded nodes report the same state for CSV and SegWit at every
  step, and the same activation height. The others do not report them.
- Before activation: a witness spend gets the same mempool verdict on both upgraded
  nodes and is not mined. A block from node2 with a v2 transaction whose relative
  lock is not met and an empty-witness spend of a P2WPKH output is valid on all
  four nodes, because neither rule is active yet.
- CSV after activation: a v2 transaction with a met lock and an OP_CSV spend are
  relayed and mined, by the line and by develop, and accepted everywhere. A
  transaction with an unmet lock, and an OP_CSV spend whose nSequence is too
  small, are refused by both upgraded mempools. Blocks from node2 with either are
  rejected by both upgraded nodes and accepted by node3, which then follows the
  upgraded chain.
- SegWit after activation: the witness spend held since before activation is
  mined; native and P2SH-wrapped witness spends are mined by develop and by the
  line and accepted everywhere, node3 getting the blocks without witnesses. A
  block from node2 with an empty-witness spend is rejected by both upgraded nodes
  and accepted by node3, which then follows the upgraded chain.
- The release (node4), when present: payments from develop and the line reach its
  wallet, and its own payments, to legacy and bech32 addresses, are accepted by
  both upgraded mempools and mined by both lines, before and after activation. A
  spend of its own bech32 coins carries a witness, is accepted everywhere, waits
  for activation like node0's, and is mined by the line after it. It accepts each
  block node3 accepts and follows the upgraded chain the same way.
- The not-upgraded mempools refuse each rule-breaking transaction with the upgraded
  nodes' reason, so an unmodified old staker never mines a block they reject.
- An old staker after SegWit activation: the release stakes a block. It leaves the
  witness spends out and is valid, but develop and the line keep only its header, because the release does not
  advertise NODE_WITNESS. Stakers that do not upgrade have their blocks orphaned.
"""

import os

from decimal import Decimal

from test_framework.address import script_to_p2sh
from test_framework.messages import (
    COIN,
    COutPoint,
    CTransaction,
    CTxIn,
    CTxOut,
    tx_from_hex,
)
from test_framework.script import CScript, OP_CHECKSEQUENCEVERIFY
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    advance_time_for_pos,
    assert_equal,
)

COMMON_ARGS = [
    "-whitelist=noban@127.0.0.1",
    "-staking=0",
    "-acceptnonstdtxn=0",
    "-vbparams=cltv:0:999999999999",
    "-vbparams=taproot:-2:0",
]
UPGRADED = ["-vbparams=csv:0:999999999999", "-vbparams=segwit:0:999999999999"]
NOT_UPGRADED = ["-vbparams=csv:-2:0", "-vbparams=segwit:-2:0"]

# The relative lock (in blocks) used by the sequence-lock and OP_CSV cases.
LOCK = 10
CSV_SCRIPT = CScript([LOCK, OP_CHECKSEQUENCEVERIFY])
# The release run as node4 by default: a v4.22.9 build (see node4 above). --release picks
# another 4.22.9.x; the version is only used for the framework's feature checks.
RELEASE = 4220900
RELEASE_DIR = "v4.22.9"

# Under the default -maxfeerate (0.1 RDD/kvB) for the smallest spend here, about 85 vbytes.
FEE = Decimal("0.005")


class CrossLineCsvSegwitTest(BitcoinTestFramework):
    def add_options(self, parser):
        parser.add_argument("--release", dest="release",
                            help="Directory of the 4.22.9.x release to run as node4 (holding bin/reddcoind); "
                                 "default <previous releases>/%s" % RELEASE_DIR)

    def set_test_params(self):
        release = self.options.release or os.path.join(self.options.previous_releases_path, RELEASE_DIR)
        self.release_bin = os.path.join(release, "bin")
        self.with_release = os.path.isfile(os.path.join(self.release_bin, "reddcoind"))
        self.num_nodes = 5 if self.with_release else 4
        self.setup_clean_chain = True
        self.extra_args = [
            COMMON_ARGS + UPGRADED,
            COMMON_ARGS + UPGRADED,
            COMMON_ARGS + NOT_UPGRADED,
            COMMON_ARGS + NOT_UPGRADED,
            # v4.22.9 compares mock time with real time in its inactivity check and drops
            # its peers once -peertimeout has passed in real time (fixed since, RED-221).
            COMMON_ARGS + NOT_UPGRADED + ["-peertimeout=100000"],
        ][:self.num_nodes]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()
        self.skip_if_no_otherline()

    def setup_nodes(self):
        other_d = self.otherline_binary("reddcoind")
        other_cli = self.otherline_binary("reddcoin-cli")
        binary = [self.options.bitcoind, other_d, self.options.bitcoind, other_d]
        binary_cli = [self.options.bitcoincli, other_cli, self.options.bitcoincli, other_cli]
        versions = [None] * 4
        if self.with_release:
            binary.append(os.path.join(self.release_bin, "reddcoind"))
            binary_cli.append(os.path.join(self.release_bin, "reddcoin-cli"))
            versions.append(RELEASE)
        else:
            self.log.info("No release at %s: running without the release node", self.release_bin)
        self.add_nodes(self.num_nodes, self.extra_args, binary=binary, binary_cli=binary_cli, versions=versions)
        self.start_nodes()
        for n in self.nodes:
            n.time_sync_callback = self.sync_time
        self.import_deterministic_coinbase_privkeys()

    def setup_network(self):
        self.setup_nodes()
        self.connect_nodes(0, 1)
        self.connect_nodes(0, 2)
        self.connect_nodes(0, 3)
        self.connect_nodes(1, 3)
        if self.with_release:
            self.connect_nodes(4, 0)
            self.connect_nodes(4, 1)

    # ------------------------------------------------------------------
    # Helpers
    # ------------------------------------------------------------------

    @property
    def followers(self):
        """The nodes other than node2, which is cut off while it makes old-rule blocks."""
        return [self.nodes[i] for i in range(self.num_nodes) if i != 2]

    @property
    def not_upgraded_followers(self):
        """node3, and the release when present: they take old-rule blocks."""
        return [self.nodes[i] for i in range(3, self.num_nodes)]

    def deployment(self, node, name):
        """(status, activation height) of a deployment, or None when the node does not report it."""
        info = node.getblockchaininfo()["softforks"].get(name)
        if info is None:
            return None
        status = info["bip9"]["status"] if "bip9" in info else ("active" if info["active"] else "defined")
        return status, info.get("height")

    def check_deployments(self, expected_status):
        for name in ("csv", "segwit"):
            upgraded = [self.deployment(self.nodes[i], name) for i in (0, 1)]
            self.log.info("  %s: develop %s, line %s", name, upgraded[0], upgraded[1])
            assert_equal(upgraded[0], upgraded[1])
            assert_equal(upgraded[0][0], expected_status)
            for i in (2, 3):
                assert_equal(self.deployment(self.nodes[i], name), None)
            if self.with_release:
                # The release lists the deployment but never starts it.
                assert self.deployment(self.nodes[4], name) in (None, ("defined", None)), \
                    self.deployment(self.nodes[4], name)

    def mine(self, node, count=1):
        """Stake count blocks on node and wait for the connected nodes."""
        node.generate(count)
        self.sync_blocks(self.nodes if self.node2_connected else self.followers)

    def mine_to(self, height):
        node0 = self.nodes[0]
        while node0.getblockcount() < height:
            advance_time_for_pos(self.nodes, seconds=120)
            self.mine(node0, min(25, height - node0.getblockcount()))

    def fund(self, address, amount):
        """Pay amount to address from node0 and confirm it. Returns (txid, vout, value)."""
        node0 = self.nodes[0]
        txid = node0.sendtoaddress(address, amount)
        self.mine(node0)
        assert txid in node0.getblock(node0.getbestblockhash())["tx"], "funding transaction not mined"
        tx = node0.getrawtransaction(txid, True)
        for out in tx["vout"]:
            if out["scriptPubKey"].get("address") == address:
                # Keep node0's wallet from spending it: the test spends it by hand.
                node0.lockunspent(False, [{"txid": txid, "vout": out["n"]}])
                return txid, out["n"], out["value"]
        raise AssertionError("output to %s not found" % address)

    def spend(self, node, utxo, nsequence=0xffffffff, version=2, sign=True):
        """A transaction spending utxo to a legacy address of node, signed by node's wallet."""
        txid, vout, value = utxo
        tx = node.createrawtransaction(
            [{"txid": txid, "vout": vout, "sequence": nsequence}],
            [{node.getnewaddress("", "legacy"): value - FEE}])
        tx = tx_from_hex(tx)
        tx.nVersion = version
        tx.nTime = node.mocktime
        raw = tx.serialize().hex()
        if not sign:
            return raw
        signed = node.signrawtransactionwithwallet(raw)
        assert signed["complete"], signed
        return signed["hex"]

    def csv_spend(self, utxo, nsequence):
        """A v2 transaction spending a P2SH(<LOCK> OP_CSV) output with the given nSequence."""
        txid, vout, value = utxo
        tx = CTransaction()
        tx.nVersion = 2
        tx.nTime = self.nodes[0].mocktime
        tx.vin = [CTxIn(COutPoint(int(txid, 16), vout), CScript([bytes(CSV_SCRIPT)]), nsequence)]
        spk = bytes.fromhex(self.nodes[0].getaddressinfo(self.nodes[0].getnewaddress("", "legacy"))["scriptPubKey"])
        tx.vout = [CTxOut(int((value - FEE) * COIN), spk)]
        tx.rehash()
        return tx.serialize().hex()

    def strip_witness(self, raw):
        """raw with its witness removed: an empty-witness spend of a witness output."""
        return tx_from_hex(raw).serialize_without_witness().hex()

    def verdicts(self, raw, nodes):
        """testmempoolaccept on each node: the reject reason, or None when allowed."""
        out = []
        for node in nodes:
            res = node.testmempoolaccept([raw])[0]
            out.append(None if res["allowed"] else res["reject-reason"])
        return out

    def old_rule_block(self, raws):
        """node2 stakes a block with raws on the shared tip while cut off. Returns its hex.

        node2 is then put back on the shared tip and stays disconnected; reconnect_node2()
        joins it again."""
        node2 = self.nodes[2]
        self.disconnect_nodes(0, 2)
        self.node2_connected = False
        address = node2.getnewaddress("", "legacy")
        for attempt in range(10):
            try:
                block_hash = node2.generateblock(address, raws)["hash"]
                break
            except Exception as e:
                if "No valid coinstake" not in str(e) or attempt == 9:
                    raise
                advance_time_for_pos(self.nodes, seconds=300)
        block_hex = node2.getblock(block_hash, 0)
        node2.invalidateblock(block_hash)
        return block_hash, block_hex

    def reconnect_node2(self):
        self.connect_nodes(0, 2)
        self.node2_connected = True
        self.sync_blocks()

    def check_old_mempools(self, raw, reason, label):
        """The not-upgraded nodes refuse raw by policy, with the upgraded nodes' reason: an
        unmodified old staker never mines a block that the upgraded nodes reject."""
        assert_equal(self.verdicts(raw, self.not_upgraded_followers), [reason] * len(self.not_upgraded_followers))
        self.log.info("  the not-upgraded mempools (%s) refuse %s too",
                      "line, release" if self.with_release else "line", label)

    def check_soft_fork_rejection(self, raws, label):
        """A block from node2 with raws: rejected by both upgraded nodes, accepted by node3,
        which then follows the upgraded chain."""
        node0, node1 = self.nodes[0], self.nodes[1]
        tip = node0.getbestblockhash()
        block_hash, block_hex = self.old_rule_block(raws)
        # Cut the other links too, so that compact-block relay does not hand the block
        # to a node before submitblock does and each node reports its own reason.
        links = [(0, 1), (0, 3), (1, 3)] + ([(4, 0), (4, 1)] if self.with_release else [])
        for a, b in links:
            self.disconnect_nodes(a, b)
        develop_reason = node0.submitblock(block_hex)
        line_reason = node1.submitblock(block_hex)
        self.log.info("  %s: develop rejects with %s, line with %s", label, develop_reason, line_reason)
        assert develop_reason is not None, "develop accepted a block breaking %s" % label
        assert line_reason is not None, "the line accepted a block breaking %s" % label
        assert_equal(node0.getbestblockhash(), tip)
        assert_equal(node1.getbestblockhash(), tip)
        for node in self.not_upgraded_followers:
            assert_equal(node.submitblock(block_hex), None)
            assert_equal(node.getbestblockhash(), block_hash)
        for a, b in links:
            self.connect_nodes(a, b)
        self.log.info("  %s: the not-upgraded nodes (%s) accept it, then follow the upgraded chain", label,
                      "line, release" if self.with_release else "line")
        advance_time_for_pos(self.nodes, seconds=120)
        self.mine(node0, 2)
        for node in self.not_upgraded_followers:
            assert_equal(node.getbestblockhash(), node0.getbestblockhash())
        self.reconnect_node2()

    # ------------------------------------------------------------------
    # Phases
    # ------------------------------------------------------------------

    def bootstrap(self):
        self.log.info("Bootstrap: 89 PoW and 111 PoS blocks on develop")
        node0, node1, node2 = self.nodes[:3]
        self.node2_connected = True
        node0.generate(89)
        self.sync_blocks()
        advance_time_for_pos(self.nodes, seconds=600)
        self.mine_to(200)
        # The line node and node2 stake with node0's coinbase key: the PoW coinbases are
        # buried deep enough to stake, which freshly funded coins are not.
        key = node0.get_deterministic_priv_key().key
        for node in (node1, node2):
            node.importprivkey(key, "coinbase", True)
        advance_time_for_pos(self.nodes, seconds=600)

    def signalling(self):
        self.log.info("Signalling: the upgraded nodes agree on CSV and SegWit at each step")
        self.check_deployments("started")
        # The line node stakes too, and its blocks signal the same bits.
        advance_time_for_pos(self.nodes, seconds=600)
        self.mine(self.nodes[1], 3)
        self.mine_to(300)
        self.check_deployments("locked_in")

    def before_activation(self):
        self.log.info("Before activation")
        node0, node1 = self.nodes[:2]
        # Coins used now and after activation, confirmed while the rules are still off.
        self.wpkh = [self.fund(node0.getnewaddress("", "bech32"), 50) for _ in range(5)]
        self.sh_wpkh = [self.fund(node0.getnewaddress("", "p2sh-segwit"), 50) for _ in range(2)]
        csv_address = script_to_p2sh(CSV_SCRIPT)
        self.csv_outputs = [self.fund(csv_address, 50) for _ in range(3)]
        self.legacy = [self.fund(node0.getnewaddress("", "legacy"), 50) for _ in range(4)]

        held = self.spend(node0, self.wpkh.pop())
        verdicts = self.verdicts(held, [node0, node1])
        self.log.info("  witness spend before activation: develop %s, line %s",
                      verdicts[0] or "accepts", verdicts[1] or "accepts")
        assert_equal(verdicts[0], verdicts[1])
        self.held_witness = None
        if verdicts[0] is None:
            self.held_witness = node0.sendrawtransaction(held)
            self.mine(node0)
            self.mine(node1)
            for node in (node0, node1):
                block = node.getblock(node.getbestblockhash())
                assert self.held_witness not in block["tx"], "a witness spend was mined before activation"
            self.log.info("  it waits in the mempool: neither develop nor the line mines it")

        # Valid on every node while CSV and SegWit are not active.
        fresh = self.fund(node0.getnewaddress("", "legacy"), 50)
        unmet_lock = self.spend(node0, fresh, nsequence=LOCK)
        empty_witness = self.strip_witness(self.spend(node0, self.wpkh.pop()))
        block_hash, block_hex = self.old_rule_block([unmet_lock, empty_witness])
        for node in self.followers:
            # None, or "duplicate" once node0 has relayed it.
            assert node.submitblock(block_hex) in (None, "duplicate")
        self.sync_blocks(self.followers)
        assert_equal(self.nodes[0].getbestblockhash(), block_hash)
        self.log.info("  a block with an unmet relative lock and an empty-witness spend is valid on all %d",
                      self.num_nodes)
        node2 = self.nodes[2]
        node2.reconsiderblock(block_hash)
        self.reconnect_node2()

    def activation(self):
        self.log.info("Activation")
        self.mine_to(440)
        self.check_deployments("active")
        tip = self.nodes[0].getbestblockhash()
        for node in self.nodes:
            assert_equal(node.getbestblockhash(), tip)

    def csv_after_activation(self):
        self.log.info("CSV after activation")
        node0, node1, _, node3 = self.nodes[:4]
        # Give the coins funded before activation their LOCK confirmations.
        advance_time_for_pos(self.nodes, seconds=600)
        self.mine(node0, LOCK)

        met = self.spend(node0, self.legacy.pop(), nsequence=LOCK)
        assert_equal(self.verdicts(met, [node0, node1]), [None, None])
        txid = node0.sendrawtransaction(met)
        self.sync_mempools([node0, node1])
        self.mine(node1)
        assert txid in node0.getblock(node0.getbestblockhash())["tx"]
        self.log.info("  a v2 spend with a met relative lock is relayed, mined by the line and accepted by develop")

        csv_ok = self.csv_spend(self.csv_outputs.pop(), LOCK)
        assert_equal(self.verdicts(csv_ok, [node0, node1]), [None, None])
        txid = node1.sendrawtransaction(csv_ok)
        self.sync_mempools([node0, node1])
        self.mine(node0)
        assert txid in node1.getblock(node1.getbestblockhash())["tx"]
        self.log.info("  an OP_CSV spend is relayed, mined by develop and accepted by the line")

        fresh = self.fund(node0.getnewaddress("", "legacy"), 50)
        unmet = self.spend(node0, fresh, nsequence=LOCK)
        verdicts = self.verdicts(unmet, [node0, node1])
        self.log.info("  unmet relative lock: develop %s, line %s", *verdicts)
        assert_equal(verdicts, ["non-BIP68-final", "non-BIP68-final"])
        self.check_old_mempools(unmet, verdicts[0], "the unmet relative lock")
        self.check_soft_fork_rejection([unmet], "an unmet relative lock")

        csv_short = self.csv_spend(self.csv_outputs.pop(), LOCK // 2)
        verdicts = self.verdicts(csv_short, [node0, node1])
        self.log.info("  OP_CSV with nSequence below its argument: develop %s, line %s", *verdicts)
        assert verdicts[0] is not None and verdicts[1] is not None
        self.check_old_mempools(csv_short, verdicts[0], "the short OP_CSV spend")
        self.check_soft_fork_rejection([csv_short], "an OP_CSV spend with too small an nSequence")

    def segwit_after_activation(self):
        self.log.info("SegWit after activation")
        node0, node1, _, node3 = self.nodes[:4]
        if self.held_witness is not None:
            height = node0.gettransaction(self.held_witness)["blockheight"]
            activation_height = self.deployment(node0, "segwit")[1]
            self.log.info("  the witness spend held since before activation is mined at %d (activation %d)",
                          height, activation_height)
            assert height >= activation_height
            block = node0.getblockhash(height)
            assert self.held_witness in node1.getblock(block)["tx"]
            assert_equal(node3.getblockhash(height), block)

        if self.with_release:
            height = self.nodes[4].gettransaction(self.release_held)["blockheight"]
            self.log.info("  the release's witness spend held since before activation is mined at %d", height)
            assert height >= self.deployment(node0, "segwit")[1]

        native = self.spend(node0, self.wpkh.pop())
        assert_equal(self.verdicts(native, [node0, node1]), [None, None])
        txid = node0.sendrawtransaction(native)
        self.sync_mempools([node0, node1])
        self.mine(node1)
        tx = node0.getrawtransaction(txid, True, node0.getbestblockhash())
        assert "txinwitness" in tx["vin"][0], "develop has the line's block without the witness"
        assert_equal(node3.getbestblockhash(), node0.getbestblockhash())
        self.log.info("  a native witness spend is mined by the line; develop has its witness, node3 follows")

        wrapped = self.spend(node0, self.sh_wpkh.pop())
        assert_equal(self.verdicts(wrapped, [node0, node1]), [None, None])
        txid = node1.sendrawtransaction(wrapped)
        self.sync_mempools([node0, node1])
        self.mine(node0)
        tx = node1.getrawtransaction(txid, True, node1.getbestblockhash())
        assert "txinwitness" in tx["vin"][0], "the line has develop's block without the witness"
        assert_equal(node3.getbestblockhash(), node0.getbestblockhash())
        self.log.info("  a P2SH-wrapped witness spend is mined by develop; the line has its witness, node3 follows")

        empty = self.strip_witness(self.spend(node0, self.wpkh.pop()))
        verdicts = self.verdicts(empty, [node0, node1])
        self.log.info("  empty-witness spend: develop %s, line %s", *verdicts)
        assert verdicts[0] is not None and verdicts[1] is not None
        self.check_old_mempools(empty, verdicts[0], "the empty-witness spend")
        self.check_soft_fork_rejection([empty], "an empty-witness spend")

    def release_wallet(self, label):
        """The release receives from develop and the line, and pays both of them."""
        if not self.with_release:
            return
        self.log.info("Release wallet %s", label)
        node0, node1, node4 = self.nodes[0], self.nodes[1], self.nodes[4]
        self.sync_blocks(self.followers)
        before = node4.getbalance()
        # node1 holds node0's coinbase key too: let it see node0's payment before it picks
        # its own coins, or both may spend the same coinbase output.
        received = [node0.sendtoaddress(node4.getnewaddress("", "legacy"), 1000)]
        self.sync_mempools([node0, node1, node4])
        received.append(node1.sendtoaddress(node4.getnewaddress("", "legacy"), 1000))
        self.sync_mempools([node0, node1, node4])
        self.mine(node1)
        for txid in received:
            assert_equal(node4.gettransaction(txid)["confirmations"], 1)
        assert_equal(node4.getbalance(), before + 2000)
        self.log.info("  payments from develop and the line, mined by the line, reach the release wallet")

        versions = set()
        for miner, address_type in ((node1, "legacy"), (node0, "bech32")):
            payments = [(payee, node4.sendtoaddress(payee.getnewaddress("", address_type), 100))
                        for payee in (node0, node1)]
            versions |= {node4.getrawtransaction(txid, True)["version"] for _, txid in payments}
            self.sync_mempools([node0, node1, node4])
            self.mine(miner)
            block = miner.getblock(miner.getbestblockhash())["tx"]
            for payee, txid in payments:
                assert txid in block, "%s was not mined" % txid
                assert_equal(payee.gettransaction(txid)["confirmations"], 1)
                if address_type == "bech32":
                    # Keep the payee's wallet from funding later transactions with a witness
                    # coin: before activation those are not mined.
                    details = payee.gettransaction(txid)["details"]
                    payee.lockunspent(False, [{"txid": txid, "vout": d["vout"]}
                                              for d in details if d["category"] == "receive"])
            self.log.info("  its payments to %s addresses of develop and the line are mined by %s",
                          address_type, "the line" if miner is node1 else "develop")
        self.log.info("  the release wallet made version %s transactions", sorted(versions))
        assert_equal(node4.getrawmempool(), [])

        # Coins on the release wallet's own bech32 address, spent by the release: a
        # not-upgraded wallet holding SegWit coins.
        txid = node1.sendtoaddress(node4.getnewaddress("", "bech32"), 500)
        self.sync_mempools([node0, node1, node4])
        self.mine(node0)
        tx = node4.getrawtransaction(txid, True)
        vout = next(o["n"] for o in tx["vout"] if o["value"] == 500)
        raw = node4.createrawtransaction([{"txid": txid, "vout": vout}],
                                         [{node0.getnewaddress("", "legacy"): Decimal(500) - FEE}])
        signed = node4.signrawtransactionwithwallet(raw)
        assert signed["complete"], signed
        assert not tx_from_hex(signed["hex"]).wit.is_null(), "the release signed without a witness"
        assert_equal(self.verdicts(signed["hex"], [node4, node0, node1]), [None, None, None])
        txid = node4.sendrawtransaction(signed["hex"])
        self.sync_mempools([node0, node1, node4])
        self.mine(node1)
        mined = txid in node1.getblock(node1.getbestblockhash())["tx"]
        if self.deployment(node0, "segwit")[0] == "active":
            assert mined, "the release's witness spend was not mined after activation"
            spend = node0.getrawtransaction(txid, True, node0.getbestblockhash())
            assert "txinwitness" in spend["vin"][0]
            assert_equal(node4.gettransaction(txid)["confirmations"], 1)
            self.log.info("  its spend of its own bech32 coins is relayed with the witness and mined by the line")
        else:
            assert not mined, "a witness spend was mined before activation"
            self.release_held = txid
            self.log.info("  its spend of its own bech32 coins is accepted everywhere and waits for activation")

    def old_staker_after_segwit(self):
        """A block staked by the release after SegWit activation: valid under the new rules,
        but the upgraded nodes do not download it, because the release does not advertise
        NODE_WITNESS. Stakers that do not upgrade have their blocks orphaned."""
        if not self.with_release:
            return
        self.log.info("Old staker after SegWit activation")
        node0, node1, node4 = self.nodes[0], self.nodes[1], self.nodes[4]
        node4.importprivkey(node0.get_deterministic_priv_key().key, "coinbase", True)
        # Witness spends in every mempool: one from develop and one from the release wallet.
        txid = node1.sendtoaddress(node4.getnewaddress("", "bech32"), 300)
        self.sync_mempools([node0, node1, node4])
        self.mine(node0)
        tx = node4.getrawtransaction(txid, True)
        vout = next(o["n"] for o in tx["vout"] if o["value"] == 300)
        raw = node4.createrawtransaction([{"txid": txid, "vout": vout}],
                                         [{node0.getnewaddress("", "legacy"): Decimal(300) - FEE}])
        witness = [node4.sendrawtransaction(node4.signrawtransactionwithwallet(raw)["hex"]),
                   node0.sendrawtransaction(self.spend(node0, self.wpkh.pop()))]
        legacy = node0.sendrawtransaction(self.spend(node0, self.legacy.pop()))
        self.sync_mempools([node0, node1, node4])

        tip = node0.getbestblockhash()
        block_hash = None
        for _ in range(10):
            advance_time_for_pos(self.nodes, seconds=300)
            try:
                hashes = node4.generate(1)
            except Exception as e:
                self.log.debug("release staking attempt: %s", e)
                continue
            if hashes:
                block_hash = hashes[0]
                break
        if block_hash is None:
            raise AssertionError("the release did not stake a block in 10 attempts")
        block = node4.getblock(block_hash)
        assert legacy in block["tx"]
        for txid in witness:
            assert txid not in block["tx"], "the old staker included a witness spend"
        self.log.info("  the old staker's block has the legacy spend and leaves the witness spends out")

        def headers_only(node):
            return any(t["hash"] == block_hash and t["status"] == "headers-only" for t in node.getchaintips())
        for node in (node0, node1):
            self.wait_until(lambda: headers_only(node))
            assert_equal(node.getbestblockhash(), tip)
        self.log.info("  develop and the line have its header but do not download the block")

        # The block itself is valid under the new rules.
        assert_equal(node0.submitblock(node4.getblock(block_hash, 0)), None)
        assert_equal(node0.getbestblockhash(), block_hash)
        self.sync_blocks(self.followers)
        self.log.info("  submitted by hand, develop accepts it and the line gets it from develop")
        advance_time_for_pos(self.nodes, seconds=120)
        self.mine(node0)
        for txid in witness:
            assert txid in node0.getblock(node0.getbestblockhash())["tx"]

    def run_test(self):
        self.log.info("develop: %s, line: %s",
                      self.nodes[0].getnetworkinfo()["subversion"],
                      self.nodes[1].getnetworkinfo()["subversion"])
        if self.with_release:
            self.log.info("release: %s", self.nodes[4].getnetworkinfo()["subversion"])
        self.bootstrap()
        self.signalling()
        self.release_wallet("before activation")
        self.before_activation()
        self.activation()
        self.csv_after_activation()
        self.segwit_after_activation()
        self.release_wallet("after activation")
        self.old_staker_after_segwit()
        tip = self.nodes[0].getbestblockhash()
        for node in self.nodes:
            assert_equal(node.getbestblockhash(), tip)


if __name__ == "__main__":
    CrossLineCsvSegwitTest().main()
