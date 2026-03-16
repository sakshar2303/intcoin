// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/util.h>
#include <rpc/request.h>
#include <consensus/amount.h>

#include <boost/test/unit_test.hpp>

#include <string>
#include <vector>

BOOST_AUTO_TEST_SUITE(rpc_util_tests)

// ============================================================================
// Hash Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(parse_hash_valid)
{
    // Valid 64-character hex hash
    std::string hashHex = "00001931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b";
    rpc::JSONValue v{hashHex};

    uint256 hash = rpc::ParseHashV(v, "test");
    BOOST_CHECK_EQUAL(hash.ToString(), hashHex);
}

BOOST_AUTO_TEST_CASE(parse_hash_from_string)
{
    std::string hashHex = "abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890";
    uint256 hash = rpc::ParseHashStr(hashHex, "test");
    BOOST_CHECK_EQUAL(hash.ToString(), hashHex);
}

BOOST_AUTO_TEST_CASE(parse_hash_invalid_length)
{
    // Too short
    rpc::JSONValue v{"abcd1234"};
    BOOST_CHECK_THROW(rpc::ParseHashV(v, "test"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(parse_hash_invalid_chars)
{
    // Invalid hex characters
    std::string badHex = "gggg1931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b";
    rpc::JSONValue v{badHex};
    BOOST_CHECK_THROW(rpc::ParseHashV(v, "test"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(parse_hash_not_string)
{
    // Not a string value
    rpc::JSONValue v{12345};
    BOOST_CHECK_THROW(rpc::ParseHashV(v, "test"), rpc::JSONRPCError);
}

// ============================================================================
// Hex Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(is_hex_valid)
{
    BOOST_CHECK(rpc::IsHex("abcd1234"));
    BOOST_CHECK(rpc::IsHex("ABCD1234"));
    BOOST_CHECK(rpc::IsHex("AbCd1234"));
    BOOST_CHECK(rpc::IsHex("00"));
    BOOST_CHECK(rpc::IsHex("ff"));
}

BOOST_AUTO_TEST_CASE(is_hex_invalid)
{
    BOOST_CHECK(!rpc::IsHex(""));
    BOOST_CHECK(!rpc::IsHex("ghij"));
    BOOST_CHECK(!rpc::IsHex("abc"));  // Odd length
    BOOST_CHECK(!rpc::IsHex("ab cd"));  // Space
    BOOST_CHECK(!rpc::IsHex("0x1234"));  // 0x prefix
}

BOOST_AUTO_TEST_CASE(parse_hex_valid)
{
    rpc::JSONValue v{"deadbeef"};
    auto bytes = rpc::ParseHexV(v, "test");

    BOOST_CHECK_EQUAL(bytes.size(), 4u);
    BOOST_CHECK_EQUAL(bytes[0], 0xde);
    BOOST_CHECK_EQUAL(bytes[1], 0xad);
    BOOST_CHECK_EQUAL(bytes[2], 0xbe);
    BOOST_CHECK_EQUAL(bytes[3], 0xef);
}

BOOST_AUTO_TEST_CASE(parse_hex_invalid)
{
    rpc::JSONValue v{"ghij"};
    BOOST_CHECK_THROW(rpc::ParseHexV(v, "test"), rpc::JSONRPCError);
}

// ============================================================================
// Amount Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(amount_from_integer)
{
    // Integer value treated as base units
    rpc::JSONValue v{10000};
    CAmount amount = rpc::AmountFromValue(v);
    BOOST_CHECK_EQUAL(amount, 10000);
}

BOOST_AUTO_TEST_CASE(amount_from_decimal)
{
    // Decimal value multiplied by COIN (10000)
    rpc::JSONValue v{1.5};
    CAmount amount = rpc::AmountFromValue(v);
    BOOST_CHECK_EQUAL(amount, 15000);  // 1.5 * COIN = 15000
}

BOOST_AUTO_TEST_CASE(amount_negative_rejected)
{
    rpc::JSONValue v{-100};
    BOOST_CHECK_THROW(rpc::AmountFromValue(v), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(value_from_amount)
{
    CAmount amount = 15000;  // 1.5 INT
    rpc::JSONValue val = rpc::ValueFromAmount(amount);

    BOOST_CHECK(val.isDouble() || val.isString());
    // The value should represent 1.5 INT
}

BOOST_AUTO_TEST_CASE(money_range_valid)
{
    BOOST_CHECK(rpc::MoneyRange(0));
    BOOST_CHECK(rpc::MoneyRange(COIN));
    BOOST_CHECK(rpc::MoneyRange(MAX_MONEY));
}

BOOST_AUTO_TEST_CASE(money_range_invalid)
{
    BOOST_CHECK(!rpc::MoneyRange(-1));
    BOOST_CHECK(!rpc::MoneyRange(MAX_MONEY + 1));
}

// ============================================================================
// Fee Rate Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(fee_rate_construction)
{
    // Constructor from sat/kB
    rpc::CFeeRate rate1(1000);  // 1000 sat/kB
    BOOST_CHECK_EQUAL(rate1.GetFeePerK(), 1000);

    // Constructor from fee and size
    rpc::CFeeRate rate2(500, 500);  // 500 sat for 500 bytes = 1000 sat/kB
    BOOST_CHECK_EQUAL(rate2.GetFeePerK(), 1000);
}

BOOST_AUTO_TEST_CASE(fee_rate_get_fee)
{
    rpc::CFeeRate rate(1000);  // 1000 sat/kB

    BOOST_CHECK_EQUAL(rate.GetFee(1000), 1000);  // 1 kB = 1000 sat
    BOOST_CHECK_EQUAL(rate.GetFee(500), 500);    // 0.5 kB = 500 sat
    BOOST_CHECK_EQUAL(rate.GetFee(100), 100);    // 0.1 kB = 100 sat
}

BOOST_AUTO_TEST_CASE(fee_rate_to_sat_per_vb)
{
    rpc::CFeeRate rate(1000);  // 1000 sat/kB = 1 sat/vB
    BOOST_CHECK_CLOSE(rate.ToSatPerVB(), 1.0, 0.001);
}

BOOST_AUTO_TEST_CASE(fee_rate_comparison)
{
    rpc::CFeeRate low(500);
    rpc::CFeeRate high(1000);

    BOOST_CHECK(low < high);
    BOOST_CHECK(high > low);
    BOOST_CHECK(!(low == high));

    rpc::CFeeRate same(500);
    BOOST_CHECK(low == same);
}

// ============================================================================
// Sighash Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sighash_all)
{
    uint8_t sighash = rpc::ParseSighashString("ALL");
    BOOST_CHECK_EQUAL(sighash, static_cast<uint8_t>(rpc::SigHashType::ALL));
}

BOOST_AUTO_TEST_CASE(sighash_none)
{
    uint8_t sighash = rpc::ParseSighashString("NONE");
    BOOST_CHECK_EQUAL(sighash, static_cast<uint8_t>(rpc::SigHashType::NONE));
}

BOOST_AUTO_TEST_CASE(sighash_single)
{
    uint8_t sighash = rpc::ParseSighashString("SINGLE");
    BOOST_CHECK_EQUAL(sighash, static_cast<uint8_t>(rpc::SigHashType::SINGLE));
}

BOOST_AUTO_TEST_CASE(sighash_anyonecanpay)
{
    uint8_t sighash = rpc::ParseSighashString("ALL|ANYONECANPAY");
    uint8_t expected = static_cast<uint8_t>(rpc::SigHashType::ALL) |
                       static_cast<uint8_t>(rpc::SigHashType::ANYONECANPAY);
    BOOST_CHECK_EQUAL(sighash, expected);
}

BOOST_AUTO_TEST_CASE(sighash_invalid)
{
    BOOST_CHECK_THROW(rpc::ParseSighashString("INVALID"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(sighash_to_string)
{
    std::string str = rpc::SighashToString(static_cast<uint8_t>(rpc::SigHashType::ALL));
    BOOST_CHECK_EQUAL(str, "ALL");

    str = rpc::SighashToString(static_cast<uint8_t>(rpc::SigHashType::ALL) |
                               static_cast<uint8_t>(rpc::SigHashType::ANYONECANPAY));
    BOOST_CHECK(str.find("ANYONECANPAY") != std::string::npos);
}

// ============================================================================
// Address Validation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(valid_mainnet_address)
{
    // Mainnet bech32 address starts with int1q
    std::string addr = "int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y";
    BOOST_CHECK(rpc::IsValidAddress(addr));
    BOOST_CHECK(rpc::IsValidAddressForNetwork(addr, "main"));
}

BOOST_AUTO_TEST_CASE(valid_testnet_address)
{
    // Testnet bech32 address starts with tint1q
    std::string addr = "tint1qsomething";
    BOOST_CHECK(rpc::IsValidAddress(addr));
    BOOST_CHECK(rpc::IsValidAddressForNetwork(addr, "test"));
}

BOOST_AUTO_TEST_CASE(invalid_address)
{
    BOOST_CHECK(!rpc::IsValidAddress(""));
    BOOST_CHECK(!rpc::IsValidAddress("invalid"));
    BOOST_CHECK(!rpc::IsValidAddress("bc1qnotintcoin"));  // Wrong prefix
}

// ============================================================================
// Dilithium Validation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(dilithium_pubkey_valid)
{
    std::vector<uint8_t> pk(rpc::DILITHIUM_PUBKEY_SIZE, 0x42);
    BOOST_CHECK_NO_THROW(rpc::ValidateDilithiumPubkey(pk, "test"));
}

BOOST_AUTO_TEST_CASE(dilithium_pubkey_invalid_size)
{
    std::vector<uint8_t> pk(100, 0x42);  // Wrong size
    BOOST_CHECK_THROW(rpc::ValidateDilithiumPubkey(pk, "test"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(dilithium_signature_valid)
{
    std::vector<uint8_t> sig(rpc::DILITHIUM_SIGNATURE_SIZE, 0x42);
    BOOST_CHECK_NO_THROW(rpc::ValidateDilithiumSignature(sig, "test"));
}

BOOST_AUTO_TEST_CASE(dilithium_signature_invalid_size)
{
    std::vector<uint8_t> sig(100, 0x42);  // Wrong size
    BOOST_CHECK_THROW(rpc::ValidateDilithiumSignature(sig, "test"), rpc::JSONRPCError);
}

// ============================================================================
// Confirmation Target Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(confirm_target_valid)
{
    rpc::JSONValue v{6};
    int target = rpc::ParseConfirmTarget(v);
    BOOST_CHECK_EQUAL(target, 6);
}

BOOST_AUTO_TEST_CASE(confirm_target_min)
{
    rpc::JSONValue v{1};
    int target = rpc::ParseConfirmTarget(v);
    BOOST_CHECK_EQUAL(target, 1);
}

BOOST_AUTO_TEST_CASE(confirm_target_max)
{
    rpc::JSONValue v{1008};
    int target = rpc::ParseConfirmTarget(v);
    BOOST_CHECK_EQUAL(target, 1008);
}

BOOST_AUTO_TEST_CASE(confirm_target_below_min)
{
    rpc::JSONValue v{0};
    BOOST_CHECK_THROW(rpc::ParseConfirmTarget(v), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(confirm_target_above_max)
{
    rpc::JSONValue v{2000};
    BOOST_CHECK_THROW(rpc::ParseConfirmTarget(v), rpc::JSONRPCError);
}

// ============================================================================
// JSON Object Builder Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(push_kv)
{
    rpc::JSONObject obj;
    rpc::PushKV(obj, "key1", rpc::JSONValue{42});
    rpc::PushKV(obj, "key2", rpc::JSONValue{"value"});

    BOOST_CHECK_EQUAL(obj.size(), 2u);
}

BOOST_AUTO_TEST_CASE(create_object)
{
    auto obj = rpc::CreateObject({
        {"name", rpc::JSONValue{"test"}},
        {"count", rpc::JSONValue{42}}
    });

    BOOST_CHECK_EQUAL(obj.size(), 2u);
}

BOOST_AUTO_TEST_CASE(create_array)
{
    auto arr = rpc::CreateArray(1, 2, 3);
    BOOST_CHECK_EQUAL(arr.size(), 3u);
}

// ============================================================================
// Deprecation Support Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(deprecated_feature_disabled_by_default)
{
    // Features should be disabled by default
    BOOST_CHECK(!rpc::IsDeprecatedRPCEnabled("some_feature"));
}

BOOST_AUTO_TEST_CASE(deprecated_feature_enable)
{
    rpc::EnableDeprecatedRPC("test_feature");
    BOOST_CHECK(rpc::IsDeprecatedRPCEnabled("test_feature"));
}

BOOST_AUTO_TEST_SUITE_END()
