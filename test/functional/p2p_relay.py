#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Test P2P block and transaction relay between multiple nodes.

Tests: multi-hop block relay, transaction relay, chain reorganization,
       competing blocks (stale tips), peer info validation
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
    assert_not_equal,
)


class P2PRelayTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 3

    def setup_network(self):
        """Set up a chain topology: 0 -- 1 -- 2 (not fully connected)."""
        self.setup_nodes()
        self.start_nodes()
        # Connect in a chain so relay must hop through node 1
        self.connect_nodes(0, 1)
        self.connect_nodes(1, 2)

    def run_test(self):
        self.test_block_relay()
        self.test_tx_relay()
        self.test_reorg()
        self.test_stale_block()
        self.test_getpeerinfo()

    def test_block_relay(self):
        """Mine on node0, verify blocks propagate through node1 to node2."""
        self.log("test_block_relay")
        addr0 = self.nodes[0].rpc("getnewaddress")

        # Mine 5 blocks on node 0
        hashes = self.nodes[0].rpc("generatetoaddress", [5, addr0])
        assert_equal(len(hashes), 5)

        # Wait for all nodes to sync
        self.sync_blocks(timeout=60)

        # All three nodes should have the same height and tip
        for i in range(3):
            assert_equal(self.nodes[i].rpc("getblockcount"), 5,
                         f"Node {i} height mismatch")
            assert_equal(self.nodes[i].rpc("getbestblockhash"), hashes[-1],
                         f"Node {i} tip mismatch")

    def test_tx_relay(self):
        """Send tx on node0, verify it appears in node1 and node2 mempool."""
        self.log("test_tx_relay")
        addr0 = self.nodes[0].rpc("getnewaddress")

        # Mine enough blocks for coinbase maturity
        self.nodes[0].rpc("generatetoaddress", [101, addr0])
        self.sync_blocks(timeout=120)

        # Send a transaction from node 0 to an address on node 2
        addr2 = self.nodes[2].rpc("getnewaddress")
        txid = self.nodes[0].rpc("sendtoaddress", [addr2, 1.0])
        assert_is_hash_string(txid)

        # Wait for tx to appear in all mempools
        self.sync_mempools(timeout=60)

        for i in range(3):
            mempool = self.nodes[i].rpc("getrawmempool")
            assert txid in mempool, f"tx {txid} not in node {i} mempool"

        # Mine the tx and verify it clears from mempool
        self.nodes[0].rpc("generatetoaddress", [1, addr0])
        self.sync_blocks(timeout=60)

        for i in range(3):
            mempool = self.nodes[i].rpc("getrawmempool")
            assert txid not in mempool, f"tx still in node {i} mempool after confirm"

    def test_reorg(self):
        """Disconnect node1, mine longer chain on node1, reconnect, verify reorg."""
        self.log("test_reorg")

        # Ensure all nodes are synced first
        self.sync_blocks(timeout=60)
        height_before = self.nodes[0].rpc("getblockcount")

        # Disconnect node 0 from node 1
        self.disconnect_nodes(0, 1)
        time.sleep(2)

        # Mine 5 blocks on node 0 (shorter chain)
        addr0 = self.nodes[0].rpc("getnewaddress")
        short_hashes = self.nodes[0].rpc("generatetoaddress", [5, addr0])
        short_tip = short_hashes[-1]

        # Mine 10 blocks on node 1 (longer chain)
        addr1 = self.nodes[1].rpc("getnewaddress")
        long_hashes = self.nodes[1].rpc("generatetoaddress", [10, addr1])
        long_tip = long_hashes[-1]

        # Verify nodes are on different chains
        assert_not_equal(short_tip, long_tip)
        assert_equal(self.nodes[0].rpc("getblockcount"), height_before + 5)
        assert_equal(self.nodes[1].rpc("getblockcount"), height_before + 10)

        # Reconnect node 0 to node 1
        self.connect_nodes(0, 1)

        # Node 0 should reorg to node 1's longer chain
        wait_until(
            lambda: self.nodes[0].rpc("getbestblockhash") == long_tip,
            timeout=60,
            message="Node 0 did not reorg to longer chain",
        )

        assert_equal(self.nodes[0].rpc("getblockcount"), height_before + 10)
        assert_equal(self.nodes[0].rpc("getbestblockhash"), long_tip)

    def test_stale_block(self):
        """Mine competing blocks at same height on disconnected nodes, verify resolution."""
        self.log("test_stale_block")

        # Sync all nodes first
        self.sync_blocks(timeout=60)
        height_before = self.nodes[0].rpc("getblockcount")

        # Disconnect node 0 from node 1
        self.disconnect_nodes(0, 1)
        time.sleep(2)

        # Mine 1 block on each disconnected side
        addr0 = self.nodes[0].rpc("getnewaddress")
        addr1 = self.nodes[1].rpc("getnewaddress")

        hash0 = self.nodes[0].rpc("generatetoaddress", [1, addr0])[0]
        hash1 = self.nodes[1].rpc("generatetoaddress", [1, addr1])[0]

        # Both at same height but different tips
        assert_equal(self.nodes[0].rpc("getblockcount"), height_before + 1)
        assert_equal(self.nodes[1].rpc("getblockcount"), height_before + 1)
        assert_not_equal(hash0, hash1)

        # Mine one more on node 1 so it has the longer chain
        hash1_extra = self.nodes[1].rpc("generatetoaddress", [1, addr1])[0]

        # Reconnect
        self.connect_nodes(0, 1)

        # Node 0 should switch to node 1's longer chain
        wait_until(
            lambda: self.nodes[0].rpc("getbestblockhash") == hash1_extra,
            timeout=60,
            message="Node 0 did not switch to longer chain",
        )

        assert_equal(self.nodes[0].rpc("getblockcount"), height_before + 2)

    def test_getpeerinfo(self):
        """Verify peer info shows correct connections."""
        self.log("test_getpeerinfo")

        # Node 1 (middle of chain) should have connections to both node 0 and node 2
        peers_1 = self.nodes[1].rpc("getpeerinfo")
        assert_greater_than_or_equal(len(peers_1), 2,
                                     "Node 1 should have at least 2 peers")

        # Verify connection count RPC
        for i in range(3):
            count = self.nodes[i].rpc("getconnectioncount")
            assert_greater_than(count, 0)

        # Node 0 should have at least 1 peer (node 1)
        peers_0 = self.nodes[0].rpc("getpeerinfo")
        assert_greater_than_or_equal(len(peers_0), 1)

        # Check that peer entries have expected fields
        peer = peers_0[0]
        assert "addr" in peer, "Peer info missing 'addr' field"
        assert "inbound" in peer, "Peer info missing 'inbound' field"

    def log(self, msg):
        """Simple test progress logging."""
        print(f"  >> {msg}")


if __name__ == "__main__":
    P2PRelayTest().main()
