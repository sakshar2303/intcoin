#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Test wallet RPC commands.

Tests: getnewaddress, getbalance, getbalances, sendtoaddress,
       listtransactions, gettransaction, validateaddress,
       listunspent, signmessage, verifymessage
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
    satoshi_round,
)


class WalletRPCTest(INTcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1

    def run_test(self):
        node = self.nodes[0]

        self.test_getnewaddress()
        self.test_validateaddress()
        self.test_getbalance_empty()
        self.test_mining_reward()
        self.test_sendtoaddress()
        self.test_listtransactions()
        self.test_listunspent()
        self.test_signmessage()

    def test_getnewaddress(self):
        """Test address generation."""
        node = self.nodes[0]

        addr1 = node.rpc("getnewaddress")
        addr2 = node.rpc("getnewaddress")

        # Addresses should be non-empty strings
        assert isinstance(addr1, str)
        assert len(addr1) > 0

        # Each call should produce a unique address
        assert addr1 != addr2, "getnewaddress returned duplicate address"

        # INTcoin addresses start with 'int1' (bech32)
        assert addr1.startswith("int1"), f"Unexpected address prefix: {addr1}"

    def test_validateaddress(self):
        """Test address validation."""
        node = self.nodes[0]

        addr = node.rpc("getnewaddress")
        info = node.rpc("validateaddress", [addr])
        assert_equal(info["isvalid"], True)
        assert_equal(info["address"], addr)

        # Invalid address
        info = node.rpc("validateaddress", ["notanaddress"])
        assert_equal(info["isvalid"], False)

    def test_getbalance_empty(self):
        """Test balance is zero before mining."""
        node = self.nodes[0]
        balance = node.rpc("getbalance")
        assert_equal(balance, 0)

    def test_mining_reward(self):
        """Test that mining produces a balance."""
        node = self.nodes[0]

        address = node.rpc("getnewaddress")

        # Mine blocks - need enough for coinbase maturity
        node.rpc("generatetoaddress", [101, address])

        balance = node.rpc("getbalance")
        assert_greater_than(balance, 0)

        # Test getbalances provides breakdown
        balances = node.rpc("getbalances")
        assert "mine" in balances or "trusted" in balances

    def test_sendtoaddress(self):
        """Test sending INT between addresses."""
        node = self.nodes[0]

        # Ensure we have a balance (from previous test)
        balance = node.rpc("getbalance")
        if balance <= 0:
            addr = node.rpc("getnewaddress")
            node.rpc("generatetoaddress", [101, addr])
            balance = node.rpc("getbalance")

        # Generate a destination address
        dest_addr = node.rpc("getnewaddress")
        send_amount = 1.0

        # Send
        txid = node.rpc("sendtoaddress", [dest_addr, send_amount])
        assert_is_hash_string(txid)

        # Transaction should appear in wallet
        tx = node.rpc("gettransaction", [txid])
        assert_equal(tx["txid"], txid)
        assert_equal(tx["confirmations"], 0)

        # Mine a block to confirm
        mine_addr = node.rpc("getnewaddress")
        node.rpc("generatetoaddress", [1, mine_addr])

        # Check confirmed
        tx = node.rpc("gettransaction", [txid])
        assert_greater_than(tx["confirmations"], 0)

    def test_listtransactions(self):
        """Test transaction listing."""
        node = self.nodes[0]

        txs = node.rpc("listtransactions")
        assert isinstance(txs, list)
        # We should have transactions from mining and sending
        assert_greater_than(len(txs), 0)

        # Each transaction should have required fields
        for tx in txs[:5]:  # Check first 5
            assert "txid" in tx
            assert "amount" in tx
            assert "confirmations" in tx
            assert "category" in tx

    def test_listunspent(self):
        """Test UTXO listing."""
        node = self.nodes[0]

        utxos = node.rpc("listunspent")
        assert isinstance(utxos, list)
        assert_greater_than(len(utxos), 0)

        for utxo in utxos[:5]:
            assert "txid" in utxo
            assert "vout" in utxo
            assert "amount" in utxo
            assert "address" in utxo

    def test_signmessage(self):
        """Test message signing and verification."""
        node = self.nodes[0]

        addr = node.rpc("getnewaddress")
        message = "Hello INTcoin!"

        # Sign
        signature = node.rpc("signmessage", [addr, message])
        assert isinstance(signature, str)
        assert len(signature) > 0

        # Verify
        valid = node.rpc("verifymessage", [addr, signature, message])
        assert_equal(valid, True)

        # Wrong message should fail
        valid = node.rpc("verifymessage", [addr, signature, "wrong message"])
        assert_equal(valid, False)


if __name__ == "__main__":
    WalletRPCTest().main()
