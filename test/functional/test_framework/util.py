#!/usr/bin/env python3
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file LICENSE or http://opensource.org/licenses/MIT.

"""Utility functions for INTcoin functional tests."""

import decimal
import json
import os
import time

from .test_framework import RPCError, wait_until

# INTcoin uses 4 decimal places (COIN = 10000)
PRECISION = 4
COIN = 10000


def assert_equal(thing1, thing2, message=None):
    """Assert two values are equal, with a clear error message."""
    if thing1 != thing2:
        msg = f"not equal: {repr(thing1)} != {repr(thing2)}"
        if message:
            msg = f"{message}: {msg}"
        raise AssertionError(msg)


def assert_not_equal(thing1, thing2, message=None):
    """Assert two values are not equal."""
    if thing1 == thing2:
        msg = f"equal: {repr(thing1)} == {repr(thing2)}"
        if message:
            msg = f"{message}: {msg}"
        raise AssertionError(msg)


def assert_greater_than(thing1, thing2):
    """Assert thing1 > thing2."""
    if thing1 <= thing2:
        raise AssertionError(f"{repr(thing1)} <= {repr(thing2)}")


def assert_greater_than_or_equal(thing1, thing2):
    """Assert thing1 >= thing2."""
    if thing1 < thing2:
        raise AssertionError(f"{repr(thing1)} < {repr(thing2)}")


def assert_raises_rpc_error(code, message, fun, *args, **kwargs):
    """Assert that an RPC call raises an RPCError with the given code and message substring.

    Args:
        code: Expected RPC error code (int), or None to skip code check.
        message: Expected substring in error message, or None to skip.
        fun: Callable (usually node.rpc or a convenience method).
        *args, **kwargs: Arguments to pass to fun.
    """
    try:
        fun(*args, **kwargs)
    except RPCError as e:
        if code is not None and e.code != code:
            raise AssertionError(
                f"Expected RPC error code {code}, got {e.code}: {e.message}"
            )
        if message is not None and message not in e.message:
            raise AssertionError(
                f"Expected '{message}' in RPC error message, got: {e.message}"
            )
        return
    raise AssertionError("Expected RPCError was not raised")


def assert_is_hex_string(string):
    """Assert that a string is valid hexadecimal."""
    try:
        int(string, 16)
    except ValueError:
        raise AssertionError(f"Not a hex string: {repr(string)}")


def assert_is_hash_string(string, length=64):
    """Assert that a string is a hex-encoded hash of the expected length."""
    if not isinstance(string, str):
        raise AssertionError(f"Expected string, got {type(string)}")
    if len(string) != length:
        raise AssertionError(f"Expected length {length}, got {len(string)}")
    assert_is_hex_string(string)


def satoshi_round(amount):
    """Round to 4 decimal places (INTcoin precision)."""
    return decimal.Decimal(amount).quantize(
        decimal.Decimal(10) ** -PRECISION, rounding=decimal.ROUND_DOWN
    )


def coins_to_satoshi(coins):
    """Convert INT amount (float/Decimal) to base units."""
    return int(decimal.Decimal(str(coins)) * COIN)


def satoshi_to_coins(satoshi):
    """Convert base units to INT amount (Decimal)."""
    return decimal.Decimal(satoshi) / COIN


def count_bytes(hex_string):
    """Count the number of bytes in a hex-encoded string."""
    return len(hex_string) // 2


def hex_str_to_bytes(hex_str):
    """Convert a hex string to bytes."""
    return bytes.fromhex(hex_str)


def bytes_to_hex_str(byte_str):
    """Convert bytes to hex string."""
    return byte_str.hex()


def wait_until_helper(predicate, timeout=60, interval=0.25, message=None):
    """Wrapper around wait_until for backward compatibility."""
    wait_until(predicate, timeout=timeout, interval=interval,
               message=message or "Condition not met")


def get_datadir_path(dirname, n):
    """Return the datadir path for node n within dirname."""
    return os.path.join(dirname, f"node{n}")


def initialize_datadir(dirname, n):
    """Create datadir for node n and return the path."""
    datadir = get_datadir_path(dirname, n)
    os.makedirs(datadir, exist_ok=True)
    return datadir


def str_to_b64str(string):
    """Encode a string to base64."""
    import base64
    return base64.b64encode(string.encode()).decode()


def check_json_precision():
    """Make sure JSON can handle our precision."""
    n = decimal.Decimal("20000000.0000")
    assert json.loads(json.dumps(float(n))) == float(n), (
        "JSON encoding/decoding lacks sufficient precision"
    )
