// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_UTIL_H
#define INTCOIN_RPC_UTIL_H

#include <rpc/request.h>
#include <consensus/amount.h>
#include <primitives/uint256.h>

#include <optional>
#include <string>
#include <vector>

namespace rpc {

/**
 * Fee rate in satoshis per virtual byte.
 */
struct CFeeRate {
    CAmount nSatoshisPerK{0};  // Fee per 1000 bytes

    CFeeRate() = default;
    explicit CFeeRate(CAmount satPerK) : nSatoshisPerK(satPerK) {}
    CFeeRate(CAmount fee, size_t bytes) {
        if (bytes > 0) {
            nSatoshisPerK = (fee * 1000) / bytes;
        }
    }

    CAmount GetFee(size_t bytes) const {
        return (nSatoshisPerK * bytes) / 1000;
    }

    CAmount GetFeePerK() const { return nSatoshisPerK; }

    double ToSatPerVB() const {
        return static_cast<double>(nSatoshisPerK) / 1000.0;
    }

    bool operator<(const CFeeRate& other) const {
        return nSatoshisPerK < other.nSatoshisPerK;
    }
    bool operator>(const CFeeRate& other) const {
        return nSatoshisPerK > other.nSatoshisPerK;
    }
    bool operator==(const CFeeRate& other) const {
        return nSatoshisPerK == other.nSatoshisPerK;
    }
};

// ============================================================================
// Hash Parsing
// ============================================================================

/**
 * Parse a hex-encoded 256-bit hash.
 *
 * @param v JSON value containing hex string
 * @param strName Parameter name for error messages
 * @return Parsed uint256
 * @throws JSONRPCError if parsing fails
 */
uint256 ParseHashV(const JSONValue& v, const std::string& strName);

/**
 * Parse a hex-encoded 256-bit hash from a string.
 *
 * @param strHex Hex string (64 characters)
 * @param strName Parameter name for error messages
 * @return Parsed uint256
 * @throws JSONRPCError if parsing fails
 */
uint256 ParseHashStr(const std::string& strHex, const std::string& strName);

/**
 * Parse a block hash or height.
 *
 * Accepts either:
 * - A 64-character hex hash
 * - An integer block height
 *
 * @param v JSON value (string or int)
 * @return Pair of (hash, height) - one will be set, other will be empty/negative
 * @throws JSONRPCError if parsing fails
 */
std::pair<std::optional<uint256>, int> ParseHashOrHeight(const JSONValue& v);

// ============================================================================
// Hex Parsing
// ============================================================================

/**
 * Parse a hex-encoded byte string.
 *
 * @param v JSON value containing hex string
 * @param strName Parameter name for error messages
 * @return Parsed bytes
 * @throws JSONRPCError if parsing fails
 */
std::vector<uint8_t> ParseHexV(const JSONValue& v, const std::string& strName);

/**
 * Parse a hex-encoded byte string.
 *
 * @param strHex Hex string
 * @param strName Parameter name for error messages
 * @return Parsed bytes
 * @throws JSONRPCError if parsing fails
 */
std::vector<uint8_t> ParseHexStr(const std::string& strHex, const std::string& strName);

/**
 * Check if a string is valid hex.
 *
 * @param str String to check
 * @return true if all characters are valid hex
 */
bool IsHex(const std::string& str);

// ============================================================================
// Amount Parsing
// ============================================================================

/**
 * Parse an amount from JSON.
 *
 * Accepts:
 * - Integer (in base units)
 * - Decimal number (will be multiplied by COIN)
 *
 * Note: INTcoin uses COIN=10000 (4 decimal places).
 *
 * @param value JSON value
 * @return Amount in base units
 * @throws JSONRPCError if parsing fails or amount is out of range
 */
CAmount AmountFromValue(const JSONValue& value);

/**
 * Convert amount to JSON value.
 *
 * @param amount Amount in base units
 * @return JSON number as decimal string representation
 */
JSONValue ValueFromAmount(CAmount amount);

/**
 * Check if amount is valid (within MoneyRange).
 *
 * @param amount Amount to check
 * @return true if 0 <= amount <= MAX_MONEY
 */
bool MoneyRange(CAmount amount);

// ============================================================================
// Fee Rate Parsing
// ============================================================================

/**
 * Maximum fee rate allowed (prevents accidental high fees).
 * Default: 1 INT per virtual byte (very high, ~10000 INT/kB).
 */
constexpr CAmount MAX_FEE_RATE = COIN;  // 1 INT/vB

/**
 * Parse a fee rate from JSON.
 *
 * @param v JSON value (sat/vB as number)
 * @param maxFeeRate Maximum allowed fee rate (default: MAX_FEE_RATE)
 * @return Parsed fee rate
 * @throws JSONRPCError if invalid or exceeds maximum
 */
CFeeRate ParseFeeRate(const JSONValue& v, CAmount maxFeeRate = MAX_FEE_RATE);

/**
 * Parse fee rate from string (e.g., "0.0001").
 *
 * @param strFeeRate String representation (INT/kB)
 * @return Parsed fee rate
 * @throws JSONRPCError if invalid
 */
CFeeRate ParseFeeRateString(const std::string& strFeeRate);

// ============================================================================
// Sighash Parsing
// ============================================================================

/**
 * Sighash types (per BIP-143).
 */
enum class SigHashType : uint8_t {
    ALL = 0x01,
    NONE = 0x02,
    SINGLE = 0x03,
    ANYONECANPAY = 0x80,
};

/**
 * Parse a sighash type string.
 *
 * @param strSigHash String like "ALL", "NONE", "SINGLE", "ALL|ANYONECANPAY"
 * @return Combined sighash type
 * @throws JSONRPCError if invalid
 */
uint8_t ParseSighashString(const std::string& strSigHash);

/**
 * Convert sighash type to string.
 *
 * @param sigHash Sighash type byte
 * @return String representation
 */
std::string SighashToString(uint8_t sigHash);

// ============================================================================
// Confirmation Target Parsing
// ============================================================================

/**
 * Parse confirmation target.
 *
 * @param v JSON value (integer blocks)
 * @param minTarget Minimum allowed (default: 1)
 * @param maxTarget Maximum allowed (default: 1008 = ~1 week)
 * @return Confirmation target in blocks
 * @throws JSONRPCError if out of range
 */
int ParseConfirmTarget(const JSONValue& v, int minTarget = 1, int maxTarget = 1008);

// ============================================================================
// Address Validation
// ============================================================================

/**
 * Validate an INTcoin address.
 *
 * Checks:
 * - Mainnet bech32: starts with "int1q"
 * - Testnet bech32: starts with "tint1q"
 * - Signet bech32: starts with "sint1q"
 * - Regtest bech32: starts with "rint1q"
 *
 * @param address Address string
 * @return true if address format is valid
 */
bool IsValidAddress(const std::string& address);

/**
 * Validate address for a specific network.
 *
 * @param address Address string
 * @param network Network name ("main", "test", "signet", "regtest")
 * @return true if valid for the network
 */
bool IsValidAddressForNetwork(const std::string& address, const std::string& network);

// ============================================================================
// Dilithium Signature/Key Validation
// ============================================================================

/**
 * ML-DSA-87 (Dilithium5) key/signature sizes.
 */
constexpr size_t DILITHIUM_PUBKEY_SIZE = 2592;
constexpr size_t DILITHIUM_SECRET_SIZE = 4896;
constexpr size_t DILITHIUM_SIGNATURE_SIZE = 4627;

/**
 * Validate a Dilithium public key.
 *
 * @param pk Public key bytes
 * @param strName Parameter name for error messages
 * @throws JSONRPCError if size is incorrect
 */
void ValidateDilithiumPubkey(const std::vector<uint8_t>& pk, const std::string& strName);

/**
 * Validate a Dilithium signature.
 *
 * @param sig Signature bytes
 * @param strName Parameter name for error messages
 * @throws JSONRPCError if size is incorrect
 */
void ValidateDilithiumSignature(const std::vector<uint8_t>& sig, const std::string& strName);

// ============================================================================
// RPC Utilities
// ============================================================================

/**
 * Check that we're not in Initial Block Download.
 *
 * @throws JSONRPCError if in IBD
 */
void EnsureNotInIBD();

/**
 * Check that a specific number of parameters are provided.
 *
 * @param request RPC request
 * @param required Required number of parameters
 * @param optional Number of optional parameters (default: 0)
 * @throws JSONRPCError if param count is invalid
 */
void EnsureParamCount(const JSONRPCRequest& request, size_t required, size_t optional = 0);

/**
 * Get a required string parameter.
 *
 * @param request RPC request
 * @param index Parameter index
 * @param strName Parameter name for error messages
 * @return Parameter value
 * @throws JSONRPCError if missing or wrong type
 */
std::string GetStringParam(const JSONRPCRequest& request, size_t index, const std::string& strName);

/**
 * Get an optional string parameter.
 *
 * @param request RPC request
 * @param index Parameter index
 * @param strDefault Default value if not provided
 * @return Parameter value or default
 */
std::string GetOptionalStringParam(const JSONRPCRequest& request, size_t index,
                                    const std::string& strDefault = "");

/**
 * Get a required integer parameter.
 *
 * @param request RPC request
 * @param index Parameter index
 * @param strName Parameter name for error messages
 * @return Parameter value
 * @throws JSONRPCError if missing or wrong type
 */
int64_t GetIntParam(const JSONRPCRequest& request, size_t index, const std::string& strName);

/**
 * Get an optional integer parameter.
 *
 * @param request RPC request
 * @param index Parameter index
 * @param nDefault Default value if not provided
 * @return Parameter value or default
 */
int64_t GetOptionalIntParam(const JSONRPCRequest& request, size_t index, int64_t nDefault = 0);

/**
 * Get a required boolean parameter.
 *
 * @param request RPC request
 * @param index Parameter index
 * @param strName Parameter name for error messages
 * @return Parameter value
 * @throws JSONRPCError if missing or wrong type
 */
bool GetBoolParam(const JSONRPCRequest& request, size_t index, const std::string& strName);

/**
 * Get an optional boolean parameter.
 *
 * @param request RPC request
 * @param index Parameter index
 * @param fDefault Default value if not provided
 * @return Parameter value or default
 */
bool GetOptionalBoolParam(const JSONRPCRequest& request, size_t index, bool fDefault = false);

// ============================================================================
// JSON Object Builders
// ============================================================================

/**
 * Push a key-value pair to a JSON object.
 *
 * Convenience wrapper for emplace_back.
 */
inline void PushKV(JSONObject& obj, const std::string& key, JSONValue value) {
    obj.emplace_back(key, std::move(value));
}

/**
 * Create a JSON object with key-value pairs.
 *
 * Usage: CreateObject({{"key1", val1}, {"key2", val2}})
 */
JSONObject CreateObject(std::initializer_list<std::pair<std::string, JSONValue>> pairs);

/**
 * Create a JSON array from values.
 */
template<typename... Args>
JSONArray CreateArray(Args&&... args) {
    JSONArray arr;
    (arr.push_back(JSONValue{std::forward<Args>(args)}), ...);
    return arr;
}

// ============================================================================
// Deprecation Support
// ============================================================================

/**
 * Check if a deprecated RPC feature is enabled.
 *
 * Deprecated features can be re-enabled via -deprecatedrpc=<feature>
 *
 * @param feature Feature name (e.g., "warnings")
 * @return true if the deprecated feature is enabled
 */
bool IsDeprecatedRPCEnabled(const std::string& feature);

/**
 * Add a deprecated feature to the enabled list.
 *
 * Called during startup from command line args.
 */
void EnableDeprecatedRPC(const std::string& feature);

} // namespace rpc

#endif // INTCOIN_RPC_UTIL_H
