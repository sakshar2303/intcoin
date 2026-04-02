#!/usr/bin/env python3
# Copyright (c) 2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Crawl the INTcoin network to discover reachable seed nodes.

Resolves DNS seeds, connects to discovered peers, and records
reachable nodes with their IP, port, and service flags.
Outputs a JSON file suitable for generate-seeds.py.
"""

import argparse
import json
import socket
import struct
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

# Network configuration
NETWORKS = {
    "mainnet": {
        "port": 2210,
        "dns_seeds": [
            "seed1.international-coin.org",
            "seed2.international-coin.org",
            "seed3.international-coin.org",
        ],
        "magic": b"\x49\x4e\x54\x01",
    },
    "testnet": {
        "port": 12210,
        "dns_seeds": [
            "test1.international-coin.org",
            "test2.international-coin.org",
            "test3.international-coin.org",
        ],
        "magic": b"\x49\x4e\x54\x02",
    },
    "signet": {
        "port": 22210,
        "dns_seeds": [
            "signet-seed1.international-coin.org",
        ],
        "magic": b"\x49\x4e\x54\x03",
    },
}

# Known seed nodes (always included as crawl starting points)
KNOWN_SEEDS = {
    "mainnet": [
        ("74.208.112.43", 2210),
        ("87.106.23.239", 2210),
        ("51.155.97.192", 2210),
    ],
    "testnet": [
        ("74.208.112.43", 12210),
        ("87.106.23.239", 12210),
        ("51.155.97.192", 12210),
    ],
    "signet": [
        ("74.208.112.43", 22210),
        ("87.106.23.239", 22210),
        ("51.155.97.192", 22210),
    ],
}


def resolve_dns_seeds(seeds):
    """Resolve DNS seed hostnames to IP addresses."""
    addresses = []
    for seed in seeds:
        try:
            results = socket.getaddrinfo(seed, None, socket.AF_UNSPEC, socket.SOCK_STREAM)
            for family, _, _, _, sockaddr in results:
                ip = sockaddr[0]
                if ip not in [a for a, _ in addresses]:
                    addresses.append((ip, family))
            print(f"  Resolved {seed}: {len(results)} address(es)", file=sys.stderr)
        except socket.gaierror as e:
            print(f"  Failed to resolve {seed}: {e}", file=sys.stderr)
    return addresses


def check_node(host, port, timeout):
    """
    Try to establish a TCP connection to a node.

    Returns a dict with node info if reachable, None otherwise.
    We only test TCP reachability here -- a full protocol handshake
    would require implementing the V2 post-quantum transport which
    is impractical in a Python script.
    """
    family = socket.AF_INET6 if ":" in host else socket.AF_INET
    try:
        sock = socket.socket(family, socket.SOCK_STREAM)
        sock.settimeout(timeout)
        sock.connect((host, port))
        sock.close()
        return {
            "ip": host,
            "port": port,
            "services": 1,  # NODE_NETWORK assumed
            "last_seen": int(time.time()),
        }
    except (socket.timeout, ConnectionRefusedError, OSError):
        return None


def load_node_list(path):
    """Load additional nodes from a text file (one ip:port or ip per line)."""
    nodes = []
    if not path.exists():
        return nodes
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if ":" in line and not line.startswith("["):
                # ip:port
                parts = line.rsplit(":", 1)
                nodes.append((parts[0], int(parts[1])))
            elif line.startswith("["):
                # [ipv6]:port
                bracket_end = line.index("]")
                ip = line[1:bracket_end]
                port_str = line[bracket_end + 1:]
                if port_str.startswith(":"):
                    nodes.append((ip, int(port_str[1:])))
                else:
                    nodes.append((ip, None))
            else:
                nodes.append((line, None))
    return nodes


def main():
    parser = argparse.ArgumentParser(
        description="Crawl the INTcoin network to discover reachable seed nodes."
    )
    parser.add_argument(
        "--network",
        choices=["mainnet", "testnet", "signet"],
        default="mainnet",
        help="Network to crawl (default: mainnet)",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=5.0,
        help="Connection timeout in seconds (default: 5)",
    )
    parser.add_argument(
        "--threads",
        type=int,
        default=32,
        help="Number of concurrent connection attempts (default: 32)",
    )
    parser.add_argument(
        "--output",
        type=str,
        default="nodes.json",
        help="Output JSON file (default: nodes.json)",
    )
    parser.add_argument(
        "--node-list",
        type=str,
        default=None,
        help="Additional node list file to include in crawl",
    )
    args = parser.parse_args()

    net_config = NETWORKS[args.network]
    default_port = net_config["port"]

    print(f"Crawling {args.network} network (port {default_port})...", file=sys.stderr)

    # Collect candidate addresses
    candidates = set()

    # 1. Known seeds
    for ip, port in KNOWN_SEEDS.get(args.network, []):
        candidates.add((ip, port))

    # 2. DNS seeds
    print("Resolving DNS seeds...", file=sys.stderr)
    dns_results = resolve_dns_seeds(net_config["dns_seeds"])
    for ip, _ in dns_results:
        candidates.add((ip, default_port))

    # 3. Node list file
    if args.node_list:
        node_list_path = Path(args.node_list)
    else:
        # Try default node list for this network
        suffix = {"mainnet": "main", "testnet": "test", "signet": "signet"}[args.network]
        node_list_path = Path(__file__).parent / f"nodes_{suffix}.txt"

    extra_nodes = load_node_list(node_list_path)
    for ip, port in extra_nodes:
        candidates.add((ip, port or default_port))

    print(f"Testing {len(candidates)} candidate node(s)...", file=sys.stderr)

    # Test reachability
    reachable = []
    with ThreadPoolExecutor(max_workers=args.threads) as executor:
        futures = {
            executor.submit(check_node, ip, port, args.timeout): (ip, port)
            for ip, port in candidates
        }
        for future in as_completed(futures):
            result = future.result()
            if result is not None:
                reachable.append(result)
                ip, port = futures[future]
                print(f"  Reachable: {ip}:{port}", file=sys.stderr)

    # Sort by IP for stable output
    reachable.sort(key=lambda n: (n["ip"], n["port"]))

    output = {
        "network": args.network,
        "timestamp": int(time.time()),
        "total_candidates": len(candidates),
        "total_reachable": len(reachable),
        "nodes": reachable,
    }

    output_path = Path(args.output).resolve()
    with open(output_path, "w") as f:
        json.dump(output, f, indent=2)

    print(
        f"\nDone. {len(reachable)}/{len(candidates)} nodes reachable. "
        f"Written to {output_path}",
        file=sys.stderr,
    )


if __name__ == "__main__":
    main()
