#!/usr/bin/env python3
# Copyright (c) 2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Create a linearized blockchain file from block hashes.

Reads block hashes (one per line) from stdin, fetches full block data
via RPC, and writes them sequentially to an output file with the
standard magic-bytes + size prefix format.
"""

import argparse
import base64
import http.client
import json
import struct
import sys
from pathlib import Path


# Network magic bytes
MAGIC_MAINNET = b"\x49\x4e\x54\x01"
MAGIC_TESTNET = b"\x49\x4e\x54\x02"
MAGIC_SIGNET = b"\x49\x4e\x54\x03"
MAGIC_REGTEST = b"\x49\x4e\x54\x04"


class RPCError(Exception):
    """Error returned by the RPC server."""


class RPCClient:
    """Minimal JSON-RPC client for INTcoin."""

    def __init__(self, host, port, user, password, timeout=30):
        self.host = host
        self.port = port
        self.timeout = timeout
        self.auth = base64.b64encode(f"{user}:{password}".encode()).decode()
        self._id = 0

    def call(self, method, params=None):
        """Make an RPC call and return the result."""
        self._id += 1
        payload = json.dumps({
            "jsonrpc": "2.0",
            "id": self._id,
            "method": method,
            "params": params or [],
        })

        conn = http.client.HTTPConnection(self.host, self.port, timeout=self.timeout)
        headers = {
            "Content-Type": "application/json",
            "Authorization": f"Basic {self.auth}",
        }
        conn.request("POST", "/", payload, headers)
        response = conn.getresponse()
        data = json.loads(response.read().decode())
        conn.close()

        if data.get("error"):
            raise RPCError(f"RPC error: {data['error']}")
        return data.get("result")


def get_block_hex(rpc, block_hash):
    """Fetch a block as raw hex via RPC (verbosity=0)."""
    return rpc.call("getblock", [block_hash, 0])


def main():
    parser = argparse.ArgumentParser(
        description=(
            "Create a linearized blockchain file. "
            "Reads block hashes from stdin (one per line)."
        )
    )
    parser.add_argument(
        "--output",
        required=True,
        help="Output file path for the linearized blockchain",
    )
    parser.add_argument(
        "--rpcconnect",
        default="127.0.0.1",
        help="RPC server host (default: 127.0.0.1)",
    )
    parser.add_argument(
        "--rpcport",
        type=int,
        default=2211,
        help="RPC server port (default: 2211)",
    )
    parser.add_argument(
        "--rpcuser",
        default="intcoinrpc",
        help="RPC username (default: intcoinrpc)",
    )
    parser.add_argument(
        "--rpcpassword",
        required=True,
        help="RPC password",
    )
    parser.add_argument(
        "--testnet",
        action="store_true",
        help="Use testnet magic bytes (0x49 0x4e 0x54 0x02)",
    )
    parser.add_argument(
        "--signet",
        action="store_true",
        help="Use signet magic bytes (0x49 0x4e 0x54 0x03)",
    )
    parser.add_argument(
        "--regtest",
        action="store_true",
        help="Use regtest magic bytes (0x49 0x4e 0x54 0x04)",
    )
    parser.add_argument(
        "--timeout",
        type=int,
        default=30,
        help="RPC connection timeout in seconds (default: 30)",
    )
    args = parser.parse_args()

    # Determine magic bytes
    if args.testnet:
        magic = MAGIC_TESTNET
        network_name = "testnet"
    elif args.signet:
        magic = MAGIC_SIGNET
        network_name = "signet"
    elif args.regtest:
        magic = MAGIC_REGTEST
        network_name = "regtest"
    else:
        magic = MAGIC_MAINNET
        network_name = "mainnet"

    rpc = RPCClient(
        args.rpcconnect,
        args.rpcport,
        args.rpcuser,
        args.rpcpassword,
        args.timeout,
    )

    # Read block hashes from stdin
    hashes = []
    for line in sys.stdin:
        line = line.strip()
        if line and not line.startswith("#"):
            hashes.append(line)

    if not hashes:
        print("Error: No block hashes provided on stdin.", file=sys.stderr)
        sys.exit(1)

    print(
        f"Linearizing {len(hashes)} block(s) ({network_name})...",
        file=sys.stderr,
    )

    output_path = Path(args.output).resolve()
    total_bytes = 0

    with open(output_path, "wb") as outfile:
        for i, block_hash in enumerate(hashes):
            try:
                block_hex = get_block_hex(rpc, block_hash)
            except RPCError as e:
                print(
                    f"Error fetching block {block_hash} (index {i}): {e}",
                    file=sys.stderr,
                )
                sys.exit(1)

            block_data = bytes.fromhex(block_hex)
            block_size = len(block_data)

            # Write: magic (4 bytes) + size (4 bytes, little-endian) + block data
            outfile.write(magic)
            outfile.write(struct.pack("<I", block_size))
            outfile.write(block_data)

            total_bytes += 8 + block_size

            if (i + 1) % 1000 == 0 or i == len(hashes) - 1:
                print(
                    f"Progress: {i + 1}/{len(hashes)} blocks "
                    f"({total_bytes / (1024 * 1024):.1f} MB)",
                    file=sys.stderr,
                )

    print(
        f"Done. Wrote {len(hashes)} block(s), "
        f"{total_bytes / (1024 * 1024):.1f} MB to {output_path}",
        file=sys.stderr,
    )


if __name__ == "__main__":
    main()
