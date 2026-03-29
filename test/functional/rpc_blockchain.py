#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Test blockchain RPC commands.

Tests: getblockchaininfo, getblockcount, getblockhash, getblock,
       getbestblockhash, getblockheader, getdifficulty, getchaintips
"""

import sys
import os

sys.path.insert(0, os.path.join(os.path.dirname(__file__)))

from test_framework.test_framework import INTcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_greater_than_or_equal,
    assert_is_hash_string,
    assert_raises_rpc_error,
)


class BlockchainRPCTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1

    def run_test(self):
        node = self.nodes[0]

        self.test_getblockchaininfo()
        self.test_getblockcount()
        self.test_getbestblockhash()
        self.test_getblockhash()
        self.test_getblock()
        self.test_getblockheader()
        self.test_getdifficulty()
        self.test_getchaintips()
        self.test_block_generation()

    def test_getblockchaininfo(self):
        """Test getblockchaininfo returns expected fields."""
        info = self.nodes[0].rpc("getblockchaininfo")
        assert_equal(info["chain"], "regtest")
        assert "blocks" in info
        assert "headers" in info
        assert "bestblockhash" in info
        assert_greater_than_or_equal(info["blocks"], 0)

    def test_getblockcount(self):
        """Test getblockcount at genesis."""
        count = self.nodes[0].rpc("getblockcount")
        assert_equal(count, 0)

    def test_getbestblockhash(self):
        """Test getbestblockhash returns valid hash."""
        blockhash = self.nodes[0].rpc("getbestblockhash")
        assert_is_hash_string(blockhash)

    def test_getblockhash(self):
        """Test getblockhash for genesis block."""
        genesis_hash = self.nodes[0].rpc("getblockhash", [0])
        assert_is_hash_string(genesis_hash)

        # Best block hash should match hash at current height
        best = self.nodes[0].rpc("getbestblockhash")
        height = self.nodes[0].rpc("getblockcount")
        hash_at_height = self.nodes[0].rpc("getblockhash", [height])
        assert_equal(best, hash_at_height)

        # Invalid height should error
        assert_raises_rpc_error(
            None, None, self.nodes[0].rpc, "getblockhash", [-1]
        )

    def test_getblock(self):
        """Test getblock with different verbosity levels."""
        genesis_hash = self.nodes[0].rpc("getblockhash", [0])

        # Verbosity 0: hex-encoded block data
        block_hex = self.nodes[0].rpc("getblock", [genesis_hash, 0])
        assert isinstance(block_hex, str)

        # Verbosity 1 (default): JSON object
        block = self.nodes[0].rpc("getblock", [genesis_hash, 1])
        assert_equal(block["hash"], genesis_hash)
        assert_equal(block["height"], 0)
        assert "tx" in block
        assert "time" in block
        assert "nonce" in block
        assert "bits" in block
        assert "merkleroot" in block

        # Coinbase transaction should exist
        assert_greater_than(len(block["tx"]), 0)

    def test_getblockheader(self):
        """Test getblockheader returns header without tx data."""
        genesis_hash = self.nodes[0].rpc("getblockhash", [0])
        header = self.nodes[0].rpc("getblockheader", [genesis_hash])

        assert_equal(header["hash"], genesis_hash)
        assert_equal(header["height"], 0)
        assert "tx" not in header
        assert "merkleroot" in header
        assert "time" in header
        assert "bits" in header

    def test_getdifficulty(self):
        """Test getdifficulty returns a positive number."""
        difficulty = self.nodes[0].rpc("getdifficulty")
        assert_greater_than(difficulty, 0)

    def test_getchaintips(self):
        """Test getchaintips at genesis."""
        tips = self.nodes[0].rpc("getchaintips")
        assert_greater_than_or_equal(len(tips), 1)
        # Active tip should be present
        active_tips = [t for t in tips if t.get("status") == "active"]
        assert_equal(len(active_tips), 1)

    def test_block_generation(self):
        """Test that generatetoaddress creates blocks and updates chain state."""
        node = self.nodes[0]

        # Get initial state
        initial_count = node.rpc("getblockcount")
        initial_hash = node.rpc("getbestblockhash")

        # Generate an address and mine blocks
        address = node.rpc("getnewaddress")
        block_hashes = node.rpc("generatetoaddress", [10, address])
        assert_equal(len(block_hashes), 10)

        # Verify chain advanced
        new_count = node.rpc("getblockcount")
        assert_equal(new_count, initial_count + 10)

        # Best block should have changed
        new_hash = node.rpc("getbestblockhash")
        assert_equal(new_hash, block_hashes[-1])

        # Each block hash should be valid and at the right height
        for i, bhash in enumerate(block_hashes):
            assert_is_hash_string(bhash)
            block = node.rpc("getblock", [bhash, 1])
            assert_equal(block["height"], initial_count + i + 1)

        # Verify the chain links: each block's previousblockhash
        for i in range(1, len(block_hashes)):
            block = node.rpc("getblock", [block_hashes[i], 1])
            assert_equal(block["previousblockhash"], block_hashes[i - 1])


if __name__ == "__main__":
    BlockchainRPCTest().main()
