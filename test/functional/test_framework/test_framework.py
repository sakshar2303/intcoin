#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""INTcoin functional test framework.

Base class for INTcoin functional tests. Each test creates an isolated
regtest environment with one or more intcoind nodes, runs test logic
against them via RPC, and tears everything down on completion.
"""

import argparse
import base64
import http.client
import json
import logging
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

# COIN = 10000 (4 decimal places)
COIN = 10000

logger = logging.getLogger("TestFramework")


class INTcoinTestFramework:
    """Base class for INTcoin functional tests."""

    def __init__(self):
        self.nodes = []
        self.tmpdir = None
        self.options = None
        self.num_nodes = 1

    def main(self):
        """Entry point for test execution."""
        parser = argparse.ArgumentParser(
            description="INTcoin functional test"
        )
        parser.add_argument(
            "--intcoind",
            default=self._find_binary("intcoind"),
            help="Path to intcoind binary",
        )
        parser.add_argument(
            "--intcoincli",
            default=self._find_binary("intcoin-cli"),
            help="Path to intcoin-cli binary",
        )
        parser.add_argument("--tmpdir", default=None, help="Temporary directory")
        parser.add_argument(
            "--loglevel", default="INFO", help="Log level (DEBUG, INFO, WARNING, ERROR)"
        )
        parser.add_argument(
            "--keep-tmpdir",
            action="store_true",
            default=False,
            help="Keep tmpdir after test",
        )
        self.add_options(parser)
        self.options = parser.parse_args()

        # Configure logging
        numeric_level = getattr(logging, self.options.loglevel.upper(), logging.INFO)
        logging.basicConfig(
            level=numeric_level,
            format="%(asctime)s %(name)s %(levelname)s: %(message)s",
            datefmt="%H:%M:%S",
        )

        # Verify binary exists
        if not os.path.isfile(self.options.intcoind):
            print(
                f"SKIPPED: {self.__class__.__name__}: "
                f"intcoind not found at {self.options.intcoind}"
            )
            sys.exit(77)  # Standard skip exit code

        success = False
        try:
            self.setup()
            self.run_test()
            success = True
            print(f"PASSED: {self.__class__.__name__}")
        except SkipTest as e:
            print(f"SKIPPED: {self.__class__.__name__}: {e}")
            sys.exit(77)
        except Exception as e:
            print(f"FAILED: {self.__class__.__name__}: {e}")
            import traceback
            traceback.print_exc()
            sys.exit(1)
        finally:
            self.cleanup()
            if not success and self.tmpdir:
                print(f"  Test directory: {self.tmpdir}")

    def _find_binary(self, name):
        """Look for binary in standard build locations."""
        repo_root = Path(__file__).resolve().parents[3]
        candidates = [
            repo_root / "build" / "bin" / name,
            repo_root / "bin" / name,
            repo_root / "build" / "src" / name,
        ]
        for path in candidates:
            if path.is_file():
                return str(path)
        return str(repo_root / "build" / "bin" / name)

    def add_options(self, parser):
        """Override to add custom command-line options."""
        pass

    def set_test_params(self):
        """Override to set self.num_nodes and other test parameters.

        Called before setup_network(). Subclasses should set:
          - self.num_nodes (int): Number of nodes to create (default: 1)
          - self.extra_args (list[list[str]]): Per-node extra arguments
        """
        pass

    def setup(self):
        """Set up test environment."""
        self.tmpdir = os.path.realpath(
            self.options.tmpdir or tempfile.mkdtemp(prefix="intcoin_test_")
        )
        os.makedirs(self.tmpdir, exist_ok=True)
        logger.info("Test directory: %s", self.tmpdir)

        self.set_test_params()

        if not hasattr(self, "extra_args"):
            self.extra_args = [[] for _ in range(self.num_nodes)]

        self.setup_network()

    def setup_network(self):
        """Set up test network. Override for custom topologies."""
        self.setup_nodes()
        self.start_nodes()
        if self.num_nodes > 1:
            self.connect_all_nodes()

    def setup_nodes(self):
        """Create node data directories and TestNode objects."""
        for i in range(self.num_nodes):
            datadir = os.path.join(self.tmpdir, f"node{i}")
            os.makedirs(datadir, exist_ok=True)

            rpc_port = 18400 + i
            p2p_port = 18500 + i

            with open(os.path.join(datadir, "intcoin.conf"), "w") as f:
                f.write("regtest=1\n")
                f.write("server=1\n")
                f.write("[regtest]\n")
                f.write("rpcuser=test\n")
                f.write("rpcpassword=test\n")
                f.write(f"rpcport={rpc_port}\n")
                f.write(f"port={p2p_port}\n")
                f.write("listen=1\n")
                f.write("printtoconsole=0\n")
                f.write("debug=1\n")
                f.write("dnsseed=0\n")
                f.write("fixedseeds=0\n")
                f.write("listenonion=0\n")

            extra = self.extra_args[i] if i < len(self.extra_args) else []
            self.nodes.append(TestNode(i, datadir, rpc_port, p2p_port, self.options, extra))

    def start_nodes(self):
        """Start all nodes and wait for RPC readiness."""
        for node in self.nodes:
            node.start()
        for node in self.nodes:
            node.wait_for_rpc()

    def stop_nodes(self):
        """Stop all nodes gracefully."""
        for node in self.nodes:
            node.stop()

    def stop_node(self, i):
        """Stop a single node."""
        self.nodes[i].stop()

    def start_node(self, i, extra_args=None):
        """Start (or restart) a single node."""
        self.nodes[i].start(extra_args)
        self.nodes[i].wait_for_rpc()

    def restart_node(self, i, extra_args=None):
        """Stop and restart a node."""
        self.stop_node(i)
        self.start_node(i, extra_args)

    def connect_nodes(self, a, b):
        """Connect node a to node b via addnode."""
        self.nodes[a].rpc("addnode", [f"127.0.0.1:{self.nodes[b].p2p_port}", "onetry"])
        # Wait for connection
        wait_until(
            lambda: any(
                p.get("addr", "").endswith(str(self.nodes[b].p2p_port))
                for p in self.nodes[a].rpc("getpeerinfo")
            ),
            timeout=10,
            message=f"Node {a} failed to connect to node {b}",
        )

    def connect_all_nodes(self):
        """Connect all nodes in a chain: 0-1, 1-2, etc."""
        for i in range(self.num_nodes - 1):
            self.connect_nodes(i, i + 1)

    def disconnect_nodes(self, a, b):
        """Disconnect node a from node b."""
        peers = self.nodes[a].rpc("getpeerinfo")
        for peer in peers:
            if str(self.nodes[b].p2p_port) in peer.get("addr", ""):
                self.nodes[a].rpc("disconnectnode", [peer["addr"]])
                break

    def generate(self, node_index, nblocks, address=None):
        """Mine blocks on a node. Returns list of block hashes."""
        node = self.nodes[node_index]
        if address is None:
            address = node.rpc("getnewaddress")
        return node.rpc("generatetoaddress", [nblocks, address])

    def sync_blocks(self, nodes=None, timeout=60):
        """Wait for nodes to reach the same block height and tip."""
        if nodes is None:
            nodes = self.nodes
        if len(nodes) < 2:
            return

        def all_synced():
            heights = [n.rpc("getblockcount") for n in nodes]
            if len(set(heights)) != 1:
                return False
            hashes = [n.rpc("getbestblockhash") for n in nodes]
            return len(set(hashes)) == 1

        wait_until(all_synced, timeout=timeout, message="Nodes failed to sync blocks")

    def sync_mempools(self, nodes=None, timeout=60):
        """Wait for nodes to have the same mempool contents."""
        if nodes is None:
            nodes = self.nodes
        if len(nodes) < 2:
            return

        def mempools_match():
            pools = [set(n.rpc("getrawmempool")) for n in nodes]
            return all(p == pools[0] for p in pools)

        wait_until(
            mempools_match, timeout=timeout, message="Nodes failed to sync mempools"
        )

    def run_test(self):
        """Override with actual test logic."""
        raise NotImplementedError("Subclasses must implement run_test()")

    def cleanup(self):
        """Clean up test environment."""
        self.stop_nodes()
        keep = self.options.keep_tmpdir or os.environ.get("INTCOIN_TEST_KEEP_TMPDIR")
        if self.tmpdir and not keep:
            shutil.rmtree(self.tmpdir, ignore_errors=True)


class TestNode:
    """Represents a single intcoind node in the test environment."""

    def __init__(self, index, datadir, rpc_port, p2p_port, options, extra_args=None):
        self.index = index
        self.datadir = datadir
        self.rpc_port = rpc_port
        self.p2p_port = p2p_port
        self.options = options
        self.extra_args = extra_args or []
        self.process = None
        self._rpc_user = "test"
        self._rpc_password = "test"

    def start(self, extra_args=None):
        """Start the intcoind process."""
        if self.process is not None:
            raise RuntimeError(f"Node {self.index} already running")

        args = [
            self.options.intcoind,
            f"-datadir={self.datadir}",
        ]
        args.extend(self.extra_args)
        if extra_args:
            args.extend(extra_args)

        logger.info("Starting node %d: %s", self.index, " ".join(args))

        stdout_path = os.path.join(self.datadir, "stdout.log")
        stderr_path = os.path.join(self.datadir, "stderr.log")
        self._stdout_file = open(stdout_path, "a")
        self._stderr_file = open(stderr_path, "a")

        self.process = subprocess.Popen(
            args,
            stdout=self._stdout_file,
            stderr=self._stderr_file,
        )

    def stop(self):
        """Stop the node gracefully via RPC, falling back to SIGTERM."""
        if self.process is None:
            return
        try:
            self.rpc("stop")
            self.process.wait(timeout=30)
        except Exception:
            logger.warning("Node %d: graceful stop failed, killing", self.index)
            self.process.terminate()
            try:
                self.process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        self.process = None
        if hasattr(self, "_stdout_file"):
            self._stdout_file.close()
        if hasattr(self, "_stderr_file"):
            self._stderr_file.close()

    def is_running(self):
        """Check if the node process is still running."""
        return self.process is not None and self.process.poll() is None

    def wait_for_rpc(self, timeout=60):
        """Wait until the RPC interface is responsive."""
        deadline = time.time() + timeout
        while time.time() < deadline:
            if self.process and self.process.poll() is not None:
                raise RuntimeError(
                    f"Node {self.index} exited with code {self.process.returncode}"
                )
            try:
                self.rpc("getblockchaininfo")
                logger.info("Node %d RPC ready", self.index)
                return
            except (ConnectionRefusedError, OSError, http.client.HTTPException):
                time.sleep(0.25)
            except RPCError:
                # RPC is responding, even if with an error - it's ready
                logger.info("Node %d RPC ready (responded with error)", self.index)
                return
        raise TimeoutError(f"Node {self.index} RPC not ready after {timeout}s")

    def rpc(self, method, params=None):
        """Make a JSON-RPC call to this node."""
        if params is None:
            params = []
        body = json.dumps(
            {"jsonrpc": "2.0", "method": method, "params": params, "id": 1}
        )
        auth = base64.b64encode(
            f"{self._rpc_user}:{self._rpc_password}".encode()
        ).decode()
        conn = http.client.HTTPConnection("127.0.0.1", self.rpc_port, timeout=300)
        try:
            conn.request(
                "POST",
                "/",
                body,
                {
                    "Content-Type": "application/json",
                    "Authorization": f"Basic {auth}",
                },
            )
            resp = conn.getresponse()
            data = json.loads(resp.read().decode())
        finally:
            conn.close()

        if data.get("error") is not None:
            err = data["error"]
            raise RPCError(err.get("code", -1), err.get("message", "Unknown error"))
        return data.get("result")

    def getblockchaininfo(self):
        return self.rpc("getblockchaininfo")

    def getblockcount(self):
        return self.rpc("getblockcount")

    def getbestblockhash(self):
        return self.rpc("getbestblockhash")

    def getnewaddress(self, label=""):
        return self.rpc("getnewaddress", [label])

    def getbalance(self):
        return self.rpc("getbalance")

    def sendtoaddress(self, address, amount):
        return self.rpc("sendtoaddress", [address, amount])

    def generatetoaddress(self, nblocks, address):
        return self.rpc("generatetoaddress", [nblocks, address])


class RPCError(Exception):
    """Exception for RPC errors returned by intcoind."""

    def __init__(self, code, message):
        self.code = code
        self.message = message
        super().__init__(f"RPC error {code}: {message}")


class SkipTest(Exception):
    """Raised to skip a test with a reason."""
    pass


def wait_until(predicate, timeout=60, interval=0.25, message="Condition not met"):
    """Wait until predicate() returns True, or raise on timeout."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        if predicate():
            return
        time.sleep(interval)
    raise TimeoutError(f"{message} (after {timeout}s)")
