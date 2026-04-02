#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Test runner for INTcoin functional tests.

Discovers and runs all functional test scripts in parallel.

Usage:
    ./test/functional/test_runner.py
    ./test/functional/test_runner.py --jobs 8
    ./test/functional/test_runner.py --filter rpc
    ./test/functional/test_runner.py rpc_blockchain.py mempool_basic.py
"""

import argparse
import os
import subprocess
import sys
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

# Exit codes
PASSED = 0
FAILED = 1
SKIPPED = 77

# ANSI colors (disabled if not a tty)
USE_COLOR = sys.stdout.isatty()


def color(text, code):
    if USE_COLOR:
        return f"\033[{code}m{text}\033[0m"
    return text


def green(text):
    return color(text, "32")


def red(text):
    return color(text, "31")


def yellow(text):
    return color(text, "33")


def bold(text):
    return color(text, "1")


def discover_tests(test_dir, filter_pattern=None, specific_tests=None):
    """Find all test scripts in the functional test directory.

    Test files must:
      - Be in test_dir (not subdirectories)
      - Have a .py extension
      - Not start with underscore
      - Not be test_runner.py itself
    """
    tests = []
    for entry in sorted(os.listdir(test_dir)):
        if not entry.endswith(".py"):
            continue
        if entry.startswith("_"):
            continue
        if entry == "test_runner.py":
            continue
        if entry == "__init__.py":
            continue

        if specific_tests and entry not in specific_tests:
            continue
        if filter_pattern and filter_pattern not in entry:
            continue

        tests.append(os.path.join(test_dir, entry))
    return tests


def run_single_test(test_path, intcoind, intcoincli, tmpdir_root):
    """Run a single test script and return (name, status, duration, output)."""
    test_name = os.path.basename(test_path)
    test_tmpdir = os.path.join(tmpdir_root, test_name.replace(".py", ""))

    start = time.time()
    try:
        result = subprocess.run(
            [
                sys.executable,
                test_path,
                f"--intcoind={intcoind}",
                f"--intcoincli={intcoincli}",
                f"--tmpdir={test_tmpdir}",
            ],
            capture_output=True,
            text=True,
            timeout=300,  # 5 minute timeout per test
        )
        duration = time.time() - start
        output = result.stdout + result.stderr

        if result.returncode == 0:
            return test_name, "PASSED", duration, output
        elif result.returncode == 77:
            return test_name, "SKIPPED", duration, output
        else:
            return test_name, "FAILED", duration, output

    except subprocess.TimeoutExpired:
        duration = time.time() - start
        return test_name, "FAILED", duration, "TIMEOUT: Test exceeded 5 minutes"
    except Exception as e:
        duration = time.time() - start
        return test_name, "FAILED", duration, str(e)


def main():
    parser = argparse.ArgumentParser(description="INTcoin functional test runner")
    parser.add_argument(
        "--jobs", "-j", type=int, default=4, help="Number of parallel test jobs"
    )
    parser.add_argument(
        "--intcoind", default=None, help="Path to intcoind binary"
    )
    parser.add_argument(
        "--intcoincli", default=None, help="Path to intcoin-cli binary"
    )
    parser.add_argument(
        "--filter", "-f", default=None, help="Only run tests matching this substring"
    )
    parser.add_argument(
        "--tmpdir", default=None, help="Root temporary directory for test data"
    )
    parser.add_argument(
        "--verbose", "-v", action="store_true", help="Print test output on failure"
    )
    parser.add_argument(
        "tests", nargs="*", help="Specific test files to run (e.g., rpc_blockchain.py)"
    )
    args = parser.parse_args()

    # Find repository root
    test_dir = Path(__file__).resolve().parent
    repo_root = test_dir.parents[1]

    # Find binaries
    if args.intcoind is None:
        for candidate in [
            repo_root / "build" / "bin" / "intcoind",
            repo_root / "bin" / "intcoind",
        ]:
            if candidate.is_file():
                args.intcoind = str(candidate)
                break
        if args.intcoind is None:
            args.intcoind = str(repo_root / "build" / "bin" / "intcoind")

    if args.intcoincli is None:
        for candidate in [
            repo_root / "build" / "bin" / "intcoin-cli",
            repo_root / "bin" / "intcoin-cli",
        ]:
            if candidate.is_file():
                args.intcoincli = str(candidate)
                break
        if args.intcoincli is None:
            args.intcoincli = str(repo_root / "build" / "bin" / "intcoin-cli")

    # Discover tests
    specific = args.tests if args.tests else None
    tests = discover_tests(str(test_dir), args.filter, specific)

    if not tests:
        print("No tests found.")
        sys.exit(0)

    print(bold(f"INTcoin functional test runner"))
    print(f"  Binary:    {args.intcoind}")
    print(f"  Tests:     {len(tests)}")
    print(f"  Parallel:  {args.jobs}")
    print()

    # Create tmpdir root
    if args.tmpdir:
        tmpdir_root = os.path.realpath(args.tmpdir)
    else:
        import tempfile
        tmpdir_root = os.path.realpath(tempfile.mkdtemp(prefix="intcoin_test_runner_"))

    os.makedirs(tmpdir_root, exist_ok=True)

    # Run tests
    results = []
    start_time = time.time()

    with ProcessPoolExecutor(max_workers=args.jobs) as executor:
        futures = {}
        for test_path in tests:
            future = executor.submit(
                run_single_test, test_path, args.intcoind, args.intcoincli, tmpdir_root
            )
            futures[future] = test_path

        for future in as_completed(futures):
            name, status, duration, output = future.result()

            if status == "PASSED":
                status_str = green("PASSED")
            elif status == "SKIPPED":
                status_str = yellow("SKIPPED")
            else:
                status_str = red("FAILED")

            print(f"  {status_str}  {name:<40s} ({duration:.1f}s)")

            if status == "FAILED" and args.verbose:
                print(f"    Output:\n{output}")

            results.append((name, status, duration, output))

    total_time = time.time() - start_time

    # Summary
    passed = sum(1 for _, s, _, _ in results if s == "PASSED")
    failed = sum(1 for _, s, _, _ in results if s == "FAILED")
    skipped = sum(1 for _, s, _, _ in results if s == "SKIPPED")

    print()
    print(bold("Results:"))
    print(f"  {green(str(passed))} passed, {red(str(failed))} failed, "
          f"{yellow(str(skipped))} skipped")
    print(f"  Total time: {total_time:.1f}s")

    if failed > 0:
        print()
        print(red("Failed tests:"))
        for name, status, _, output in results:
            if status == "FAILED":
                print(f"  - {name}")
                if not args.verbose:
                    # Show last few lines of output
                    lines = output.strip().split("\n")
                    for line in lines[-5:]:
                        print(f"    {line}")
        print(f"\n  Test data preserved in: {tmpdir_root}")
        sys.exit(1)

    # Clean up tmpdir on success
    if not os.environ.get("INTCOIN_TEST_KEEP_TMPDIR"):
        import shutil
        shutil.rmtree(tmpdir_root, ignore_errors=True)

    sys.exit(0)


if __name__ == "__main__":
    main()
