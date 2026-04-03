#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Stress tests for mempool flooding and rapid block production.

Tests: mempool flood, rapid block mining, large mempool eviction,
       block storm (competing miners), reorg stress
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

# INTcoin uses COIN = 10000
COIN = 10000


class StressTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2

    def run_test(self):
        # Mine initial maturity blocks on node 0
        self.addr0 = self.nodes[0].rpc("getnewaddress")
        self.addr1 = self.nodes[1].rpc("getnewaddress")
        self.log("Mining 110 maturity blocks...")
        self.nodes[0].rpc("generatetoaddress", [110, self.addr0])
        self.sync_blocks(timeout=120)
        self.log("Setup complete. Height: %d" % self.nodes[0].rpc("getblockcount"))

        self.test_mempool_flood()
        self.test_rapid_blocks()
        self.test_large_mempool()
        self.test_block_storm()
        self.test_reorg_stress()

    def test_mempool_flood(self):
        """Generate 100+ transactions rapidly, mine them, verify all confirmed."""
        self.log("test_mempool_flood")

        # Ensure we have spendable balance
        balance = self.nodes[0].rpc("getbalance")
        assert_greater_than(balance, 10.0)

        # Send 100 transactions as fast as possible
        txids = []
        target_addr = self.nodes[1].rpc("getnewaddress")
        for i in range(100):
            try:
                txid = self.nodes[0].rpc("sendtoaddress", [target_addr, 0.01])
                txids.append(txid)
            except Exception as e:
                self.log(f"  tx {i} failed: {e}")
                break

        sent_count = len(txids)
        self.log(f"  Sent {sent_count} transactions")
        assert_greater_than(sent_count, 50)  # At least 50 should succeed

        # Wait for mempool sync
        self.sync_mempools(timeout=120)

        # Verify transactions in mempool
        mempool0 = self.nodes[0].rpc("getrawmempool")
        for txid in txids:
            assert txid in mempool0, f"tx {txid} missing from node 0 mempool"

        # Mine blocks to confirm all transactions
        blocks_needed = (sent_count // 50) + 3  # Extra margin
        self.nodes[0].rpc("generatetoaddress", [blocks_needed, self.addr0])
        self.sync_blocks(timeout=120)

        # Verify mempool is empty (all confirmed)
        mempool_after = self.nodes[0].rpc("getrawmempool")
        remaining = [tx for tx in txids if tx in mempool_after]
        assert_equal(len(remaining), 0,
                     f"{len(remaining)} txs still unconfirmed")
        self.log(f"  All {sent_count} transactions confirmed")

    def test_rapid_blocks(self):
        """Mine 50 blocks in rapid succession, verify chain consistency."""
        self.log("test_rapid_blocks")

        height_before = self.nodes[0].rpc("getblockcount")

        # Mine 50 blocks as fast as possible
        hashes = self.nodes[0].rpc("generatetoaddress", [50, self.addr0])
        assert_equal(len(hashes), 50)

        # Sync and verify
        self.sync_blocks(timeout=120)

        height_after = self.nodes[0].rpc("getblockcount")
        assert_equal(height_after, height_before + 50)

        # Verify chain linkage for all 50 blocks
        prev_hash = None
        for block_hash in hashes:
            block = self.nodes[0].rpc("getblock", [block_hash, 1])
            if prev_hash is not None:
                assert_equal(block["previousblockhash"], prev_hash,
                             "Chain linkage broken")
            prev_hash = block_hash

        # Both nodes should agree
        assert_equal(
            self.nodes[0].rpc("getbestblockhash"),
            self.nodes[1].rpc("getbestblockhash"),
        )
        self.log("  50 blocks mined and verified")

    def test_large_mempool(self):
        """Fill mempool with transactions, verify it handles the load."""
        self.log("test_large_mempool")

        # Ensure sufficient balance
        balance = self.nodes[0].rpc("getbalance")
        if balance < 5.0:
            self.nodes[0].rpc("generatetoaddress", [20, self.addr0])
            self.sync_blocks(timeout=60)

        # Send many transactions to fill mempool
        target = self.nodes[1].rpc("getnewaddress")
        txids = []
        for i in range(200):
            try:
                txid = self.nodes[0].rpc("sendtoaddress", [target, 0.001])
                txids.append(txid)
            except Exception:
                break  # Stop if we run out of funds or hit limits

        sent = len(txids)
        self.log(f"  Sent {sent} transactions to fill mempool")

        # Check mempool info
        mempool_info = self.nodes[0].rpc("getmempoolinfo")
        self.log(f"  Mempool size: {mempool_info.get('size', 'N/A')}")
        assert_greater_than(mempool_info.get("size", 0), 0)

        # Mine everything to clean up
        blocks_needed = (sent // 50) + 5
        self.nodes[0].rpc("generatetoaddress", [blocks_needed, self.addr0])
        self.sync_blocks(timeout=120)

        # Mempool should be empty or near-empty
        mempool_after = self.nodes[0].rpc("getmempoolinfo")
        assert_greater_than_or_equal(5, mempool_after.get("size", 0))
        self.log("  Mempool cleared after mining")

    def test_block_storm(self):
        """Alternate mining between 2 nodes rapidly (simulate competing miners)."""
        self.log("test_block_storm")

        height_before = self.nodes[0].rpc("getblockcount")

        # Alternate mining between nodes: 20 rounds of 1 block each
        for round_num in range(20):
            node_idx = round_num % 2
            addr = self.addr0 if node_idx == 0 else self.addr1
            self.nodes[node_idx].rpc("generatetoaddress", [1, addr])

        # Sync everything
        self.sync_blocks(timeout=120)

        height_after = self.nodes[0].rpc("getblockcount")
        assert_equal(height_after, height_before + 20)

        # Both nodes should be on the same chain
        assert_equal(
            self.nodes[0].rpc("getbestblockhash"),
            self.nodes[1].rpc("getbestblockhash"),
        )
        self.log("  20 alternating blocks mined and synced")

    def test_reorg_stress(self):
        """Create and resolve 10 reorgs in succession."""
        self.log("test_reorg_stress")

        for reorg_num in range(10):
            # Sync before each round
            self.sync_blocks(timeout=60)
            height_before = self.nodes[0].rpc("getblockcount")

            # Disconnect nodes
            self.disconnect_nodes(0, 1)
            time.sleep(1)

            # Mine 1 block on node 0 (shorter)
            self.nodes[0].rpc("generatetoaddress", [1, self.addr0])

            # Mine 2 blocks on node 1 (longer, will win)
            self.nodes[1].rpc("generatetoaddress", [2, self.addr1])

            expected_tip = self.nodes[1].rpc("getbestblockhash")

            # Reconnect - node 0 should reorg to node 1's chain
            self.connect_nodes(0, 1)

            wait_until(
                lambda: self.nodes[0].rpc("getbestblockhash") == expected_tip,
                timeout=60,
                message=f"Reorg {reorg_num + 1}/10 failed",
            )

            assert_equal(self.nodes[0].rpc("getblockcount"), height_before + 2)
            assert_equal(
                self.nodes[0].rpc("getbestblockhash"),
                self.nodes[1].rpc("getbestblockhash"),
            )

        self.log("  10 reorgs completed successfully")

    def log(self, msg):
        """Simple test progress logging."""
        print(f"  >> {msg}")


if __name__ == "__main__":
    StressTest().main()
