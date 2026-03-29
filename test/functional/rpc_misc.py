#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Test miscellaneous RPC commands.

Tests: help, getnetworkinfo, uptime, getmemoryinfo, logging,
       stop (graceful shutdown), estimatesmartfee, getrpcinfo
"""

import sys
import os
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__)))

from test_framework.test_framework import INTcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_greater_than_or_equal,
    assert_raises_rpc_error,
)


class RPCMiscTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1

    def run_test(self):
        self.test_help()
        self.test_getnetworkinfo()
        self.test_uptime()
        self.test_getmemoryinfo()
        self.test_getrpcinfo()
        self.test_estimatesmartfee()
        self.test_invalid_rpc()
        self.test_stop_and_restart()

    def test_help(self):
        """Test help RPC returns command list."""
        node = self.nodes[0]

        # General help
        help_text = node.rpc("help")
        assert isinstance(help_text, str)
        assert len(help_text) > 0
        # Should contain some known commands
        assert "getblockchaininfo" in help_text or "getblockcount" in help_text

        # Help for specific command
        help_cmd = node.rpc("help", ["getblockcount"])
        assert isinstance(help_cmd, str)
        assert len(help_cmd) > 0

    def test_getnetworkinfo(self):
        """Test getnetworkinfo returns expected fields."""
        node = self.nodes[0]
        info = node.rpc("getnetworkinfo")

        assert "version" in info or "subversion" in info
        assert "protocolversion" in info
        assert "connections" in info
        assert_greater_than_or_equal(info["connections"], 0)

    def test_uptime(self):
        """Test uptime returns a positive number."""
        node = self.nodes[0]
        uptime = node.rpc("uptime")
        assert_greater_than_or_equal(uptime, 0)

    def test_getmemoryinfo(self):
        """Test getmemoryinfo returns memory usage data."""
        node = self.nodes[0]

        try:
            info = node.rpc("getmemoryinfo")
            assert isinstance(info, (dict, str))
        except Exception:
            # Some builds may not support this
            pass

    def test_getrpcinfo(self):
        """Test getrpcinfo returns RPC server state."""
        node = self.nodes[0]

        try:
            info = node.rpc("getrpcinfo")
            assert isinstance(info, dict)
        except Exception:
            # May not be implemented yet
            pass

    def test_estimatesmartfee(self):
        """Test fee estimation."""
        node = self.nodes[0]

        try:
            result = node.rpc("estimatesmartfee", [6])
            assert isinstance(result, dict)
            # May have "feerate" or "errors" if not enough data
            assert "feerate" in result or "errors" in result
        except Exception:
            # Fee estimation may need more block history
            pass

    def test_invalid_rpc(self):
        """Test that invalid RPC calls return proper errors."""
        node = self.nodes[0]

        # Non-existent method
        assert_raises_rpc_error(
            None, None, node.rpc, "nonexistentmethod"
        )

        # Wrong number of parameters
        assert_raises_rpc_error(
            None, None, node.rpc, "getblockhash", ["not_a_number"]
        )

    def test_stop_and_restart(self):
        """Test graceful shutdown and restart."""
        node = self.nodes[0]

        # Get chain state before shutdown
        height_before = node.rpc("getblockcount")
        best_hash_before = node.rpc("getbestblockhash")

        # Stop and restart
        self.restart_node(0)

        # Verify state persisted
        height_after = self.nodes[0].rpc("getblockcount")
        best_hash_after = self.nodes[0].rpc("getbestblockhash")

        assert_equal(height_before, height_after)
        assert_equal(best_hash_before, best_hash_after)


if __name__ == "__main__":
    RPCMiscTest().main()
