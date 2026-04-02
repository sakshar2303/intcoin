#!/usr/bin/env python3
# Copyright (c) 2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Fetch block hashes from an INTcoin RPC server.

Outputs one block hash per line (height 0 through max-height) to stdout,
suitable for piping into linearize-data.py.
"""

import argparse
import base64
import http.client
import json
import sys
import urllib.parse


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


def main():
    parser = argparse.ArgumentParser(
        description="Fetch block hashes from an INTcoin RPC server."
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
        "--max-height",
        type=int,
        default=None,
        help="Maximum block height to fetch (default: current chain tip)",
    )
    parser.add_argument(
        "--start-height",
        type=int,
        default=0,
        help="Starting block height (default: 0)",
    )
    parser.add_argument(
        "--timeout",
        type=int,
        default=30,
        help="RPC connection timeout in seconds (default: 30)",
    )
    args = parser.parse_args()

    # Validate RPC host/port (this is an admin tool that intentionally connects
    # to a user-specified RPC server for blockchain data export)
    if not args.rpcconnect or not args.rpcconnect.replace(".", "").replace(":", "").replace("-", "").replace("_", "").isalnum():
        print("Error: Invalid RPC host", file=sys.stderr)
        sys.exit(1)
    if not (1 <= args.rpcport <= 65535):
        print("Error: Invalid RPC port (must be 1-65535)", file=sys.stderr)
        sys.exit(1)

    rpc = RPCClient(
        args.rpcconnect,
        args.rpcport,
        args.rpcuser,
        args.rpcpassword,
        args.timeout,
    )

    # Determine chain height
    if args.max_height is not None:
        max_height = args.max_height
    else:
        try:
            info = rpc.call("getblockchaininfo")
            max_height = info["blocks"]
            print(f"Chain height: {max_height}", file=sys.stderr)
        except (RPCError, KeyError) as e:
            print(f"Error getting chain height: {e}", file=sys.stderr)
            sys.exit(1)

    if args.start_height > max_height:
        print(
            f"Error: start-height ({args.start_height}) > max-height ({max_height})",
            file=sys.stderr,
        )
        sys.exit(1)

    # Fetch hashes
    total = max_height - args.start_height + 1
    for height in range(args.start_height, max_height + 1):
        try:
            block_hash = rpc.call("getblockhash", [height])
            print(block_hash)
        except RPCError as e:
            print(f"Error at height {height}: {e}", file=sys.stderr)
            sys.exit(1)

        if height % 1000 == 0:
            progress = height - args.start_height
            print(
                f"Progress: {progress}/{total} ({100 * progress / total:.1f}%)",
                file=sys.stderr,
            )

    print(f"Done. Fetched {total} block hash(es).", file=sys.stderr)


if __name__ == "__main__":
    main()
