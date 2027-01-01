#!/usr/bin/env python3
# Copyright (c) 2027 The Reddcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test gethdaccountxpub, which gives the public key of an HD account alone.

The addresses of the account derive from the key and nothing else, here with
a BIP32 derivation of the test's own. No secret of the wallet is in the reply.
Wallets whose addresses cannot be derived from a public key are refused, and
so is a wallet that is locked, or unlocked for staking only.

Software that has the key does not tell the wallet of the addresses it makes:
the wallet sees payments to them -keypool addresses ahead in every account,
also while it is locked, and when it is restored from its phrase.
"""

import hashlib
import hmac
import json
import os
import re

from test_framework.address import base58_to_byte, key_to_p2pkh
from test_framework.key import ECPubKey, SECP256K1, SECP256K1_G, SECP256K1_ORDER
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
)

PASSPHRASE = "the passphrase of the wallet"
LOCKED = "Please enter the wallet passphrase with walletpassphrase first"
NOT_BIP44 = "Only a bip44 wallet has an account public key that its addresses derive from. To connect software that needs one, such as a payment gateway, create a bip44 wallet for it"


def child(pubkey, chain_code, index):
    """Public derivation of a child that is not hardened, as BIP32 has it."""
    digest = hmac.new(chain_code, pubkey + index.to_bytes(4, "big"), hashlib.sha512).digest()
    tweak = int.from_bytes(digest[:32], "big")
    assert tweak < SECP256K1_ORDER
    parent = ECPubKey()
    parent.set(pubkey)
    key = ECPubKey()
    key.p = SECP256K1.add(SECP256K1.mul([(SECP256K1_G, tweak)]), parent.p)
    key.valid = True
    key.compressed = True
    return key.get_bytes(), digest[32:]


def receive_keys(xpub, indexes):
    payload, version = base58_to_byte(xpub)
    # The version is four bytes: base58_to_byte takes the first of them off.
    assert_equal(bytes([version]) + payload[:3], bytes.fromhex("043587cf"))
    depth, chain_code, pubkey = payload[3], payload[12:44], payload[44:]
    assert_equal((depth, len(pubkey)), (3, 33))
    pubkey, chain_code = child(pubkey, chain_code, 0)
    return [child(pubkey, chain_code, index)[0].hex() for index in indexes]


class WalletHDAccountXpubTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.extra_args = [["-staking=0", "-keypool=30"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()
        self.skip_if_no_bdb()

    def create(self, name, **kwargs):
        kwargs.setdefault("descriptors", False)
        self.nodes[0]._base_rpc.createwallet(wallet_name=name, **kwargs)
        return self.nodes[0].get_wallet_rpc(name)

    def check_account(self, wallet, account, result):
        assert_equal(sorted(result), ["hd_account", "hdkeypath", "xpub"])
        assert_equal(result["hd_account"], account)
        assert_equal(result["hdkeypath"], "m/44'/1'/%d'" % account)
        args = [account] if account else []
        derived = receive_keys(result["xpub"], range(20))
        for index, pubkey in enumerate(derived):
            if account and index == 0:
                address = wallet.listhdaccounts(account)["unpaid_addresses"][0]
            else:
                address = wallet.getnewaddress("", "legacy", *args)
            info = wallet.getaddressinfo(address)
            assert_equal(info["hdkeypath"], "m/44'/1'/%d'/0/%d" % (account, index))
            assert_equal(info["pubkey"], pubkey)

    def check_no_secrets(self, wallet, result):
        hd = wallet.gethdwalletinfo()
        reply = json.dumps(result)
        secrets = [hd[name] for name in ("hdseed", "mnemonic", "mnemonicpassphrase", "rootprivkey", "accountextendedprivkey", "extendedprivkey")]
        assert all(secrets)
        for secret in secrets:
            assert secret not in reply
        assert "prv" not in reply

    def test_watched_ahead(self):
        self.log.info("Payments are seen as far ahead as -keypool says, in every account")
        self.restart_node(0, ["-staking=0", "-keypool=1000"])
        node = self.nodes[0]
        node._base_rpc = node.rpc
        if self.default_wallet_name not in node.listwallets():
            node._base_rpc.loadwallet(self.default_wallet_name)
        funder = node.get_wallet_rpc(self.default_wallet_name)
        # Blocks are made by the wallet of calls that name none.
        node.rpc = funder
        made = node._base_rpc.createwallet(wallet_name="shop", descriptors=False, wallet_type="bip44", passphrase=PASSPHRASE)
        wallet = node.get_wallet_rpc("shop")
        wallet.walletpassphrase(PASSPHRASE, 600)
        # Account 0 is paid, for a restore to look for account 1.
        funder.sendtoaddress(wallet.getnewaddress(), 1)
        self.generate(1)
        wallet.newhdaccount("shop")
        xpub = wallet.gethdaccountxpub(1)["xpub"]
        wallet.walletlock()
        # Index 0 is handed out: 1000 addresses are watched from index 1 on.
        middle, last, beyond = [key_to_p2pkh(key) for key in receive_keys(xpub, (500, 1000, 1001))]
        assert_equal([wallet.getaddressinfo(address)["ismine"] for address in (middle, last, beyond)], [True, True, False])
        funder.sendtoaddress(middle, 2)
        self.generate(1)
        assert_equal(wallet.getbalance(hd_account=1), 2)
        # What the wallet hands out itself stays within what other wallets find.
        wallet.walletpassphrase(PASSPHRASE, 600)
        self.wait_until(lambda: wallet.getaddressinfo(beyond)["ismine"])
        for _ in range(20):
            wallet.getnewaddress("", "legacy", 1)
        assert_raises_rpc_error(-12, "The last 20 addresses of this account have not been paid", wallet.getnewaddress, "", "legacy", 1)

        self.log.info("A restore sees them too")
        restored = self.create("restored", wallet_type="bip44", mnemonic=made["mnemonic"])
        self.wait_until(lambda: restored.getwalletinfo()["hd_accounts"] == 1)
        assert_equal(restored.getbalance(hd_account=1), 2)

        for kind in ("bip32", "bip39"):
            self.test_watched_ahead_hardened(funder, kind)

    def test_watched_ahead_hardened(self, funder, kind):
        self.log.info("A %s wallet watches as far ahead in its accounts" % kind)
        node = self.nodes[0]
        made = node._base_rpc.createwallet(wallet_name="ahead_" + kind, descriptors=False, wallet_type=kind, passphrase=PASSPHRASE)
        wallet = node.get_wallet_rpc("ahead_" + kind)
        wallet.walletpassphrase(PASSPHRASE, 600)
        funder.sendtoaddress(wallet.getnewaddress(), 1)
        self.generate(1)
        wallet.newhdaccount("savings")
        # No public key gives these addresses: they are read from the keys
        # the wallet holds.
        dump = os.path.join(self.options.tmpdir, kind + ".dump")
        wallet.dumpwallet(dump)
        with open(dump, encoding="utf8") as f:
            keys = {int(index): key for key, index in re.findall(r"^(\S+) .*hdkeypath=m/1'/0'/(\d+)'", f.read(), re.MULTILINE)}
        assert_equal(sorted(keys), list(range(1001)))
        wallet.walletlock()
        node._base_rpc.createwallet(wallet_name="last_" + kind, descriptors=False, blank=True)
        last = node.get_wallet_rpc("last_" + kind)
        last.importprivkey(keys[999], "last", False)
        address = [a for a in last.getaddressesbylabel("last") if last.validateaddress(a)["isscript"] is False and not last.validateaddress(a)["iswitness"]][0]
        assert_equal(wallet.getaddressinfo(address)["hdkeypath"], "m/1'/0'/999'")
        funder.sendtoaddress(address, 2)
        self.generate(1)
        assert_equal(wallet.getbalance(hd_account=1), 2)
        if "mnemonic" in made:
            restored = self.create("restored_" + kind, wallet_type=kind, mnemonic=made["mnemonic"])
            self.wait_until(lambda: restored.getwalletinfo()["hd_accounts"] == 1)
            assert_equal(restored.getbalance(hd_account=1), 2)

    def run_test(self):
        node = self.nodes[0]

        self.log.info("The key of account 0, and the addresses that derive from it")
        wallet = self.create("bip44", wallet_type="bip44", mnemonic_passphrase="extension")
        result = wallet.gethdaccountxpub()
        assert_equal(wallet.gethdaccountxpub(0), result)
        assert_equal(result["xpub"], wallet.gethdwalletinfo()["accountextendedpubkey"])
        self.check_account(wallet, 0, result)
        self.check_no_secrets(wallet, result)

        self.log.info("The key of an account above 0")
        assert_raises_rpc_error(-4, "This wallet has no HD account 1", wallet.gethdaccountxpub, 1)
        assert_raises_rpc_error(-8, "hd_account must be between", wallet.gethdaccountxpub, -1)
        wallet.newhdaccount("shop", True)
        other = wallet.gethdaccountxpub(1)
        assert other["xpub"] != result["xpub"]
        self.check_account(wallet, 1, other)
        self.check_no_secrets(wallet, other)
        # The account kept ahead is not one the wallet has created.
        assert_raises_rpc_error(-4, "This wallet has no HD account 2", wallet.gethdaccountxpub, 2)

        self.log.info("It needs the wallet unlocked, and not for staking only")
        wallet.encryptwallet(PASSPHRASE)
        assert_raises_rpc_error(-13, LOCKED, wallet.gethdaccountxpub)
        wallet.walletpassphrase(PASSPHRASE, 600, True)
        assert_raises_rpc_error(-13, "Wallet is unlocked for staking only", wallet.gethdaccountxpub)
        wallet.walletlock()
        wallet.walletpassphrase(PASSPHRASE, 600)
        assert_equal(wallet.gethdaccountxpub(), result)
        assert_equal(wallet.gethdaccountxpub(1), other)
        wallet.walletlock()

        self.log.info("Wallets without such a key are refused")
        for kind in ("bip32", "bip39"):
            assert_raises_rpc_error(-4, NOT_BIP44, self.create(kind, wallet_type=kind).gethdaccountxpub)
        # Said before the passphrase is asked for, which would not help.
        locked = self.create("locked", wallet_type="bip32", passphrase=PASSPHRASE)
        assert_raises_rpc_error(-4, NOT_BIP44, locked.gethdaccountxpub)
        assert_raises_rpc_error(-4, NOT_BIP44, self.create("blank", blank=True).gethdaccountxpub)
        assert_raises_rpc_error(-4, NOT_BIP44, self.create("watch", disable_private_keys=True).gethdaccountxpub)
        if self.is_sqlite_compiled():
            descriptors = self.create("descriptors", descriptors=True)
            assert_raises_rpc_error(-4, "This type of wallet does not support this command", descriptors.gethdaccountxpub)

        self.test_watched_ahead()


if __name__ == '__main__':
    WalletHDAccountXpubTest().main()
