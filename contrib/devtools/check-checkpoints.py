#!/usr/bin/env python3
# Copyright (c) 2026 The Reddcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Check the checkpoints and chain data in chainparams.cpp against running nodes.

Every node given with --cli is asked, read only, for the block hash at each
checkpoint height. A checkpoint passes only when every node returns the
hash in the map. The script also checks that defaultAssumeValid is on each
node's active chain and that nMinimumChainWork is not above its tip.

With --new, it prints new checkpoint entries ready to paste into
chainparams.cpp. Every node must agree on each hash, and each height must
be at least --min-depth blocks behind every node's tip.

With --chaindata, it prints nMinimumChainWork, defaultAssumeValid and
chainTxData for one block, again only when every node agrees.

Examples:

  # check the working tree's mainnet map against one node
  contrib/devtools/check-checkpoints.py --cli "src/reddcoin-cli -datadir=$HOME/.reddcoin"

  # check both release lines, testnet, against two nodes
  contrib/devtools/check-checkpoints.py --chain test \\
      --ref origin/develop --ref origin/v4.22.9-regtest \\
      --cli "src/reddcoin-cli -testnet" --cli "src/reddcoin-cli -testnet -datadir=/srv/node2"

  # new entries every 40320 blocks after the last checkpoint, plus chain data
  contrib/devtools/check-checkpoints.py --cli "..." --cli "..." \\
      --new spacing:40320 --new 6740000 --chaindata 6740000

The exit status is 0 when every check passes and 1 otherwise.
"""

import argparse
import json
import os
import re
import shlex
import subprocess  # nosec B404
import sys
from typing import Dict, List, Optional, Set, Tuple

CLASSES = {"main": "CMainParams", "test": "CTestNetParams"}
DEFAULT_MIN_DEPTH = 5000
ENTRY = re.compile(r'\{\s*(\d+)\s*,\s*(?:uint256S\(\s*"(?:0x)?([0-9a-fA-F]{64})"\s*\)|(genesis\.GetHash\(\)))\s*\}')
UINT256 = r'uint256S\(\s*"(?:0x)?([0-9a-fA-F]{64})"\s*\)'


class Node:
    def __init__(self, cli: str) -> None:
        self.cmd = shlex.split(cli)
        self.name = cli
        self.cache: Dict[int, Optional[str]] = {}

    def rpc(self, *args: str) -> str:
        r = subprocess.run(self.cmd + ["-rpcclienttimeout=60"] + list(args),  # nosec B603 # nosemgrep
                           capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            raise RuntimeError("%s: %s failed: %s" % (self.name, args[0], r.stderr.strip()[:200]))
        return r.stdout.strip()

    def rpc_json(self, *args: str) -> dict:
        return json.loads(self.rpc(*args))

    def hash_at(self, height: int) -> Optional[str]:
        if height not in self.cache:
            try:
                self.cache[height] = self.rpc("getblockhash", str(height))
            except RuntimeError:
                self.cache[height] = None
        return self.cache[height]


class Params:
    def __init__(self, label: str, text: str, chain: str) -> None:
        self.label = label
        start = text.index("class %s" % CLASSES[chain])
        end = text.find("\nclass ", start + 1)
        body = text[start:end if end != -1 else len(text)]
        i = body.index("checkpointData = {")
        j = body.index("};", i)
        self.checkpoints: List[Tuple[int, Optional[str]]] = []
        for height, hexhash, genesis in ENTRY.findall(body[i:j]):
            self.checkpoints.append((int(height), None if genesis else hexhash.lower()))
        work = re.search(r"nMinimumChainWork\s*=\s*uint256S\(\s*\"(?:0x)?([0-9a-fA-F]{64})\"", body)
        valid = re.search(r"defaultAssumeValid\s*=\s*" + UINT256, body)
        self.min_work = work.group(1).lower() if work else None
        self.assume_valid = valid.group(1).lower() if valid else None


def load(ref: Optional[str], chain: str) -> Params:
    path = "src/chainparams.cpp"
    if ref is None:
        root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
        with open(os.path.join(root, path), encoding="utf8") as f:
            return Params("working tree", f.read(), chain)
    text = subprocess.run(["git", "show", "%s:%s" % (ref, path)], capture_output=True,  # nosec B603 # nosemgrep
                          text=True, check=True).stdout
    return Params(ref, text, chain)


def check_params(params: Params, nodes: List[Node]) -> int:
    failures = 0
    heights = [h for h, _ in params.checkpoints]
    print("%s: %d checkpoints, heights %d .. %d" % (params.label, len(heights), heights[0], heights[-1]))
    if heights != sorted(set(heights)):
        print("  FAIL heights are not strictly ascending")
        failures += 1
    for height, expected in params.checkpoints:
        for node in nodes:
            got = node.hash_at(height)
            want = expected if expected is not None else nodes[0].hash_at(0)
            if got != want:
                print("  FAIL height %d: map %s, %s has %s" % (height, expected or "genesis", node.name, got))
                failures += 1
    for node in nodes:
        if params.assume_valid is not None:
            try:
                header = node.rpc_json("getblockheader", params.assume_valid)
                if header["confirmations"] < 1:
                    print("  FAIL defaultAssumeValid %s is not on %s's active chain" % (params.assume_valid, node.name))
                    failures += 1
                else:
                    print("  defaultAssumeValid is block %d on %s" % (header["height"], node.name))
            except RuntimeError:
                print("  FAIL defaultAssumeValid %s is unknown to %s" % (params.assume_valid, node.name))
                failures += 1
        if params.min_work is not None:
            tip = node.rpc_json("getblockheader", node.rpc("getbestblockhash"))
            if int(params.min_work, 16) > int(tip["chainwork"], 16):
                print("  FAIL nMinimumChainWork is above %s's tip work" % node.name)
                failures += 1
    if failures == 0:
        print("  ok: every checkpoint matches on %d node(s)" % len(nodes))
    return failures


def agreed_hash(height: int, nodes: List[Node], tips: Dict[str, int], min_depth: int) -> Optional[str]:
    hashes: Set[Optional[str]] = set()
    for node in nodes:
        depth = tips[node.name] - height
        if depth < min_depth:
            print("  REFUSED height %d is %d blocks behind %s's tip, less than %d" % (height, depth, node.name, min_depth))
            return None
        hashes.add(node.hash_at(height))
    if len(hashes) != 1 or None in hashes:
        print("  REFUSED height %d: nodes disagree: %s" % (height, sorted(str(h) for h in hashes)))
        return None
    return hashes.pop()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cli", action="append", required=True,
                        help="reddcoin-cli command line for one node; repeat for more nodes")
    parser.add_argument("--chain", choices=sorted(CLASSES), default="main")
    parser.add_argument("--ref", action="append",
                        help="git ref to read src/chainparams.cpp from; repeat for more (default: working tree)")
    parser.add_argument("--new", action="append", default=[],
                        help="height for a new checkpoint, or spacing:N for every N blocks after the last one")
    parser.add_argument("--chaindata", type=int, help="print chain data for the block at this height")
    parser.add_argument("--min-depth", type=int, default=DEFAULT_MIN_DEPTH,
                        help="blocks a new entry must be behind every tip (default: %(default)s)")
    args = parser.parse_args()

    nodes = [Node(c) for c in args.cli]
    tips: Dict[str, int] = {}
    for node in nodes:
        info = node.rpc_json("getblockchaininfo")
        if info["chain"] != args.chain:
            print("%s is on chain %s, not %s" % (node.name, info["chain"], args.chain))
            return 1
        tips[node.name] = info["blocks"]
        version = node.rpc_json("getnetworkinfo")["subversion"]
        print("node %s: %s, tip %d %s" % (node.name, version, info["blocks"], info["bestblockhash"]))

    failures = 0
    loaded = [load(ref, args.chain) for ref in (args.ref or [None])]
    for params in loaded:
        failures += check_params(params, nodes)

    last = max(p.checkpoints[-1][0] for p in loaded)
    heights: Set[int] = set()
    for item in args.new:
        if item.startswith("spacing:"):
            step = int(item.split(":", 1)[1])
            top = min(tips.values()) - args.min_depth
            heights.update(range(last + step, top + 1, step))
        else:
            heights.add(int(item))
    if heights:
        print("new checkpoints after %d:" % last)
        lines = []
        for height in sorted(heights):
            if height <= last:
                print("  REFUSED height %d is not above the last checkpoint %d" % (height, last))
                failures += 1
                continue
            block_hash = agreed_hash(height, nodes, tips, args.min_depth)
            if block_hash is None:
                failures += 1
                continue
            lines.append('                {%7d, uint256S("0x%s")},' % (height, block_hash))
        print("\n".join(lines))

    if args.chaindata is not None:
        height = args.chaindata
        block_hash = agreed_hash(height, nodes, tips, 0)
        if block_hash is None:
            failures += 1
        else:
            works = {node.rpc_json("getblockheader", block_hash)["chainwork"] for node in nodes}
            stats = [node.rpc_json("getchaintxstats", "4096", block_hash) for node in nodes]
            if len(works) != 1 or len({(s["time"], s["txcount"]) for s in stats}) != 1:
                print("  REFUSED chain data at %d: nodes disagree" % height)
                failures += 1
            else:
                s = stats[0]
                print("chain data at %d:" % height)
                print('        consensus.nMinimumChainWork = uint256S("0x%s");' % works.pop())
                print('        consensus.defaultAssumeValid = uint256S("0x%s"); // %d' % (block_hash, height))
                print("        chainTxData = ChainTxData{")
                print("            // Data from RPC: getchaintxstats 4096 %s" % block_hash)
                print("            /* nTime    */ %d," % s["time"])
                print("            /* nTxCount */ %d," % s["txcount"])
                print("            /* dTxRate  */ %s," % repr(s["txrate"]))
                print("        };")

    print("FAILED: %d problem(s)" % failures if failures else "all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
