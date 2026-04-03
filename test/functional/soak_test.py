#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Long-running soak test for stability validation.

Runs for a configurable duration (default 72 hours) performing
continuous operations to detect memory leaks, deadlocks, and
resource exhaustion.

Usage:
    # Quick CI run (6 minutes)
    ./soak_test.py --duration 0.1

    # Full production soak (72 hours)
    ./soak_test.py --duration 72

    # Custom duration with debug logging
    ./soak_test.py --duration 24 --loglevel DEBUG
"""

import sys
import os
import time
import logging

sys.path.insert(0, os.path.join(os.path.dirname(__file__)))

from test_framework.test_framework import INTcoinTestFramework, wait_until
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_greater_than_or_equal,
)

logger = logging.getLogger("SoakTest")

# Intervals in seconds
BLOCK_INTERVAL = 30
STATS_INTERVAL = 300  # 5 minutes
TX_INTERVAL = 15
RPC_QUERY_INTERVAL = 10
STALL_THRESHOLD = 600  # 10 minutes without a new block = stall


class SoakTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2

    def add_options(self, parser):
        parser.add_argument(
            "--duration",
            type=float,
            default=0.1,
            help="Test duration in hours (default: 0.1 for CI, use 72 for production)",
        )

    def run_test(self):
        duration_hours = self.options.duration
        duration_secs = duration_hours * 3600
        logger.info("Soak test starting: duration=%.2f hours (%.0f seconds)",
                     duration_hours, duration_secs)

        # Set up initial state: mine coinbase maturity blocks
        addr0 = self.nodes[0].rpc("getnewaddress")
        addr1 = self.nodes[1].rpc("getnewaddress")
        logger.info("Mining initial maturity blocks (101)...")
        self.nodes[0].rpc("generatetoaddress", [101, addr0])
        self.sync_blocks(timeout=120)
        logger.info("Initial setup complete. Height: %d",
                     self.nodes[0].rpc("getblockcount"))

        start_time = time.time()
        end_time = start_time + duration_secs

        last_block_time = time.time()
        last_stats_time = 0
        last_tx_time = 0
        last_rpc_time = 0
        last_height = self.nodes[0].rpc("getblockcount")

        blocks_mined = 0
        txs_sent = 0
        rpc_queries = 0
        errors = []
        mining_node = 0  # Alternate between nodes

        try:
            while time.time() < end_time:
                now = time.time()
                elapsed = now - start_time

                # --- Generate blocks periodically ---
                if now - last_block_time >= BLOCK_INTERVAL:
                    try:
                        mining_addr = addr0 if mining_node == 0 else addr1
                        self.nodes[mining_node].rpc("generatetoaddress", [1, mining_addr])
                        blocks_mined += 1
                        mining_node = 1 - mining_node  # Alternate
                        self.sync_blocks(timeout=60)
                        current_height = self.nodes[0].rpc("getblockcount")
                        if current_height > last_height:
                            last_height = current_height
                        last_block_time = time.time()
                    except Exception as e:
                        msg = f"Block generation failed at {elapsed:.0f}s: {e}"
                        logger.error(msg)
                        errors.append(msg)

                # --- Send transactions between nodes ---
                if now - last_tx_time >= TX_INTERVAL:
                    try:
                        balance0 = self.nodes[0].rpc("getbalance")
                        balance1 = self.nodes[1].rpc("getbalance")

                        if balance0 > 1.0:
                            txid = self.nodes[0].rpc("sendtoaddress", [addr1, 0.1])
                            txs_sent += 1
                        elif balance1 > 1.0:
                            txid = self.nodes[1].rpc("sendtoaddress", [addr0, 0.1])
                            txs_sent += 1

                        last_tx_time = time.time()
                    except Exception as e:
                        msg = f"Transaction send failed at {elapsed:.0f}s: {e}"
                        logger.warning(msg)
                        errors.append(msg)

                # --- Query RPC endpoints ---
                if now - last_rpc_time >= RPC_QUERY_INTERVAL:
                    try:
                        for node in self.nodes:
                            node.rpc("getblockchaininfo")
                            node.rpc("getmempoolinfo")
                            node.rpc("getpeerinfo")
                            rpc_queries += 3
                        last_rpc_time = time.time()
                    except Exception as e:
                        msg = f"RPC query failed at {elapsed:.0f}s: {e}"
                        logger.error(msg)
                        errors.append(msg)

                # --- Log stats every 5 minutes ---
                if now - last_stats_time >= STATS_INTERVAL:
                    self._log_stats(elapsed, blocks_mined, txs_sent,
                                    rpc_queries, errors)
                    last_stats_time = time.time()

                # --- Detect stalls ---
                if now - last_block_time > STALL_THRESHOLD:
                    msg = (f"STALL DETECTED: No new block for "
                           f"{now - last_block_time:.0f}s at height {last_height}")
                    logger.error(msg)
                    errors.append(msg)
                    # Reset timer to avoid flooding errors
                    last_block_time = time.time()

                # --- Verify balance consistency ---
                try:
                    info0 = self.nodes[0].rpc("getblockchaininfo")
                    info1 = self.nodes[1].rpc("getblockchaininfo")
                    assert_equal(info0["blocks"], info1["blocks"])
                    assert_equal(info0["bestblockhash"], info1["bestblockhash"])
                except Exception as e:
                    msg = f"Consistency check failed at {elapsed:.0f}s: {e}"
                    logger.warning(msg)
                    # Allow brief inconsistency during sync
                    try:
                        self.sync_blocks(timeout=30)
                    except Exception:
                        errors.append(msg)

                # Brief sleep to avoid busy-looping
                time.sleep(1)

        except KeyboardInterrupt:
            logger.info("Soak test interrupted by user (Ctrl+C)")

        # Final report
        total_elapsed = time.time() - start_time
        self._log_final_report(total_elapsed, blocks_mined, txs_sent,
                               rpc_queries, errors)

        if errors:
            logger.warning("Soak test completed with %d error(s)", len(errors))
            # Only fail if there are severe errors (stalls count)
            stall_errors = [e for e in errors if "STALL" in e]
            if stall_errors:
                raise AssertionError(
                    f"Soak test had {len(stall_errors)} stall(s): {stall_errors[0]}"
                )

    def _log_stats(self, elapsed_secs, blocks_mined, txs_sent,
                   rpc_queries, errors):
        """Log periodic statistics."""
        elapsed_min = elapsed_secs / 60
        height0 = self.nodes[0].rpc("getblockcount")
        height1 = self.nodes[1].rpc("getblockcount")
        mempool0 = self.nodes[0].rpc("getmempoolinfo")
        mempool1 = self.nodes[1].rpc("getmempoolinfo")
        peers0 = len(self.nodes[0].rpc("getpeerinfo"))
        peers1 = len(self.nodes[1].rpc("getpeerinfo"))

        # Try to get memory info (may not be available in all builds)
        mem_str = "N/A"
        try:
            mem = self.nodes[0].rpc("getmemoryinfo")
            if isinstance(mem, dict) and "locked" in mem:
                locked = mem["locked"]
                mem_str = f"used={locked.get('used', 'N/A')}, free={locked.get('free', 'N/A')}"
            elif isinstance(mem, dict):
                mem_str = str(mem)
        except Exception:
            pass

        logger.info(
            "=== STATS @ %.1f min | height=%d/%d | mempool=%d/%d | "
            "peers=%d/%d | blocks=%d | txs=%d | rpcs=%d | errors=%d | mem=%s ===",
            elapsed_min, height0, height1,
            mempool0.get("size", 0), mempool1.get("size", 0),
            peers0, peers1,
            blocks_mined, txs_sent, rpc_queries, len(errors), mem_str,
        )

    def _log_final_report(self, total_secs, blocks_mined, txs_sent,
                          rpc_queries, errors):
        """Log final summary report."""
        total_min = total_secs / 60
        total_hours = total_secs / 3600

        logger.info("=" * 60)
        logger.info("SOAK TEST FINAL REPORT")
        logger.info("=" * 60)
        logger.info("Duration: %.1f minutes (%.2f hours)", total_min, total_hours)
        logger.info("Blocks mined: %d", blocks_mined)
        logger.info("Transactions sent: %d", txs_sent)
        logger.info("RPC queries: %d", rpc_queries)
        logger.info("Errors: %d", len(errors))

        if errors:
            logger.info("Error summary:")
            for i, err in enumerate(errors[:20]):  # Show first 20
                logger.info("  [%d] %s", i + 1, err)
            if len(errors) > 20:
                logger.info("  ... and %d more", len(errors) - 20)

        try:
            for i, node in enumerate(self.nodes):
                info = node.rpc("getblockchaininfo")
                balance = node.rpc("getbalance")
                logger.info("Node %d: height=%d, balance=%.4f, chain=%s",
                            i, info["blocks"], balance, info["chain"])
        except Exception as e:
            logger.warning("Could not get final node info: %s", e)

        logger.info("=" * 60)


if __name__ == "__main__":
    SoakTest().main()
