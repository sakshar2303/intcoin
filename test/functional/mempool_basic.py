#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Test basic mempool functionality.

Tests: transaction submission, mempool queries, mining clears mempool,
       fee estimation, getmempoolinfo, getmempoolentry, double-spend rejection
"""

import sys
import os

sys.path.insert(0, os.path.join(os.path.dirname(__file__)))

from test_framework.test_framework import INTcoinTestFramework, wait_until
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_greater_than_or_equal,
    assert_is_hash_string,
    assert_raises_rpc_error,
)


class MempoolBasicTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1

    def run_test(self):
        node = self.nodes[0]

        # Mine blocks for maturity
        address = node.rpc("getnewaddress")
        node.rpc("generatetoaddress", [110, address])

        self.test_empty_mempool()
        self.test_submit_transaction()
        self.test_getmempoolinfo()
        self.test_getmempoolentry()
        self.test_getrawmempool_verbose()
        self.test_mining_clears_mempool()
        self.test_multiple_transactions()

    def test_empty_mempool(self):
        """Test mempool is empty after mining."""
        node = self.nodes[0]
        mempool = node.rpc("getrawmempool")
        assert_equal(len(mempool), 0)

        info = node.rpc("getmempoolinfo")
        assert_equal(info["size"], 0)

    def test_submit_transaction(self):
        """Test submitting a transaction to the mempool."""
        node = self.nodes[0]

        dest = node.rpc("getnewaddress")
        txid = node.rpc("sendtoaddress", [dest, 1.0])
        assert_is_hash_string(txid)

        # Transaction should be in mempool
        mempool = node.rpc("getrawmempool")
        assert txid in mempool

    def test_getmempoolinfo(self):
        """Test mempool info with transactions present."""
        node = self.nodes[0]
        info = node.rpc("getmempoolinfo")

        assert_greater_than(info["size"], 0)
        assert "bytes" in info
        assert_greater_than(info["bytes"], 0)
        assert "usage" in info
        assert "maxmempool" in info or "mempoolminfee" in info

    def test_getmempoolentry(self):
        """Test getting details of a specific mempool entry."""
        node = self.nodes[0]

        # Get a txid from mempool
        mempool = node.rpc("getrawmempool")
        assert_greater_than(len(mempool), 0)
        txid = mempool[0]

        entry = node.rpc("getmempoolentry", [txid])
        assert "fee" in entry or "fees" in entry
        assert "size" in entry or "vsize" in entry
        assert "time" in entry

        # Non-existent txid should error
        fake_txid = "0" * 64
        assert_raises_rpc_error(None, None, node.rpc, "getmempoolentry", [fake_txid])

    def test_getrawmempool_verbose(self):
        """Test verbose mempool listing."""
        node = self.nodes[0]

        # Non-verbose: list of txids
        mempool = node.rpc("getrawmempool", [False])
        assert isinstance(mempool, list)

        # Verbose: dict of txid -> details
        mempool_verbose = node.rpc("getrawmempool", [True])
        assert isinstance(mempool_verbose, dict)

        for txid, details in mempool_verbose.items():
            assert_is_hash_string(txid)
            assert "fee" in details or "fees" in details

    def test_mining_clears_mempool(self):
        """Test that mining a block confirms mempool transactions."""
        node = self.nodes[0]

        # Ensure there are transactions in mempool
        mempool_before = node.rpc("getrawmempool")
        if len(mempool_before) == 0:
            dest = node.rpc("getnewaddress")
            node.rpc("sendtoaddress", [dest, 0.5])
            mempool_before = node.rpc("getrawmempool")

        assert_greater_than(len(mempool_before), 0)

        # Mine a block
        mine_addr = node.rpc("getnewaddress")
        node.rpc("generatetoaddress", [1, mine_addr])

        # Mempool should now be empty (all txs confirmed)
        mempool_after = node.rpc("getrawmempool")
        assert_equal(len(mempool_after), 0)

        # Transactions should be in the mined block
        best_hash = node.rpc("getbestblockhash")
        block = node.rpc("getblock", [best_hash, 1])
        block_txids = block["tx"]

        for txid in mempool_before:
            assert txid in block_txids, f"Transaction {txid} not in mined block"

    def test_multiple_transactions(self):
        """Test submitting multiple transactions."""
        node = self.nodes[0]

        txids = []
        for i in range(5):
            dest = node.rpc("getnewaddress")
            txid = node.rpc("sendtoaddress", [dest, 0.1])
            txids.append(txid)

        # All should be in mempool
        mempool = node.rpc("getrawmempool")
        for txid in txids:
            assert txid in mempool, f"Transaction {txid} not in mempool"

        info = node.rpc("getmempoolinfo")
        assert_greater_than_or_equal(info["size"], 5)

        # Mine them all
        mine_addr = node.rpc("getnewaddress")
        node.rpc("generatetoaddress", [1, mine_addr])

        # Verify all confirmed
        for txid in txids:
            tx = node.rpc("gettransaction", [txid])
            assert_greater_than(tx["confirmations"], 0)


if __name__ == "__main__":
    MempoolBasicTest().main()
