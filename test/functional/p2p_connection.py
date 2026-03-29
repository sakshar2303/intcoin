#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Test basic P2P connectivity and block synchronization.

Tests: node connection, peer info, block relay, transaction relay,
       disconnect/reconnect, multi-node sync
"""

import sys
import os
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__)))

from test_framework.test_framework import INTcoinTestFramework, wait_until
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_greater_than_or_equal,
    assert_is_hash_string,
)


class P2PConnectionTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 3

    def run_test(self):
        self.test_peer_connection()
        self.test_getpeerinfo()
        self.test_block_relay()
        self.test_transaction_relay()
        self.test_disconnect_reconnect()

    def test_peer_connection(self):
        """Test that nodes successfully connect to each other."""
        # Nodes are already connected by setup_network (chain: 0-1, 1-2)
        for i, node in enumerate(self.nodes):
            peers = node.rpc("getpeerinfo")
            assert_greater_than(
                len(peers), 0, f"Node {i} has no peers"
            )

        # Check connection count
        for node in self.nodes:
            count = node.rpc("getconnectioncount")
            assert_greater_than(count, 0)

    def test_getpeerinfo(self):
        """Test peer info contains expected fields."""
        peers = self.nodes[0].rpc("getpeerinfo")
        assert_greater_than(len(peers), 0)

        peer = peers[0]
        # Required fields
        assert "addr" in peer
        assert "version" in peer or "subver" in peer
        assert "inbound" in peer

    def test_block_relay(self):
        """Test that blocks mined on one node propagate to others."""
        # Mine on node 0
        address = self.nodes[0].rpc("getnewaddress")
        block_hashes = self.nodes[0].rpc("generatetoaddress", [5, address])
        assert_equal(len(block_hashes), 5)

        # Wait for all nodes to sync
        self.sync_blocks(timeout=30)

        # Verify all nodes have the same tip
        for i, node in enumerate(self.nodes):
            count = node.rpc("getblockcount")
            assert_equal(count, 5, f"Node {i} block count mismatch")

            best = node.rpc("getbestblockhash")
            assert_equal(
                best, block_hashes[-1],
                f"Node {i} has different tip"
            )

    def test_transaction_relay(self):
        """Test that transactions relay across nodes."""
        # Mine enough for maturity on node 0
        addr0 = self.nodes[0].rpc("getnewaddress")
        self.nodes[0].rpc("generatetoaddress", [101, addr0])
        self.sync_blocks()

        # Send from node 0 to node 2
        addr2 = self.nodes[2].rpc("getnewaddress")
        txid = self.nodes[0].rpc("sendtoaddress", [addr2, 1.0])
        assert_is_hash_string(txid)

        # Wait for tx to propagate to node 2's mempool
        self.sync_mempools(timeout=30)

        # Verify tx is in all mempools
        for i, node in enumerate(self.nodes):
            mempool = node.rpc("getrawmempool")
            assert txid in mempool, f"Transaction not in node {i} mempool"

        # Mine it and verify confirmation
        self.nodes[0].rpc("generatetoaddress", [1, addr0])
        self.sync_blocks()

        # Transaction should no longer be in mempool
        for node in self.nodes:
            mempool = node.rpc("getrawmempool")
            assert txid not in mempool

    def test_disconnect_reconnect(self):
        """Test disconnect and reconnect behavior."""
        # Disconnect node 0 from node 1
        self.disconnect_nodes(0, 1)

        # Give time for disconnect to take effect
        time.sleep(1)

        # Mine on node 0 while disconnected
        addr0 = self.nodes[0].rpc("getnewaddress")
        self.nodes[0].rpc("generatetoaddress", [3, addr0])

        # Node 2 (connected to 1, not 0) should not have these blocks yet
        count0 = self.nodes[0].rpc("getblockcount")
        count2 = self.nodes[2].rpc("getblockcount")
        assert_greater_than(count0, count2)

        # Reconnect
        self.connect_nodes(0, 1)

        # After reconnect, blocks should sync
        self.sync_blocks(timeout=30)

        # Verify all nodes have the same height
        heights = [n.rpc("getblockcount") for n in self.nodes]
        assert_equal(len(set(heights)), 1)


if __name__ == "__main__":
    P2PConnectionTest().main()
