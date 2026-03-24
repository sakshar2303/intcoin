// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/util.h>

#include <sync/ibd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>

namespace rpc {

// ============================================================================
// Deprecation Support
// ============================================================================

static std::mutex g_deprecation_mutex;
static std::set<std::string> g_deprecated_enabled;

bool IsDeprecatedRPCEnabled(const std::string& feature)
{
    std::lock_guard<std::mutex> lock(g_deprecation_mutex);
    return g_deprecated_enabled.count(feature) > 0;
}

void EnableDeprecatedRPC(const std::string& feature)
{
    std::lock_guard<std::mutex> lock(g_deprecation_mutex);
    g_deprecated_enabled.insert(feature);
}

// ============================================================================
// Hex Utilities
// ============================================================================

static int HexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool IsHex(const std::string& str)
{
    for (char c : str) {
        if (HexDigit(c) < 0) return false;
    }
    return !str.empty() && (str.size() % 2 == 0);
}

static std::vector<uint8_t> ParseHex(const std::string& str)
{
    std::vector<uint8_t> result;
    result.reserve(str.size() / 2);

    for (size_t i = 0; i + 1 < str.size(); i += 2) {
        int hi = HexDigit(str[i]);
        int lo = HexDigit(str[i + 1]);
        if (hi < 0 || lo < 0) {
            return {};
        }
        result.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }

    return result;
}

// ============================================================================
// Hash Parsing
// ============================================================================

uint256 ParseHashV(const JSONValue& v, const std::string& strName)
{
    if (!v.isString()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            strName + " must be a hexadecimal string");
    }
    return ParseHashStr(v.getString(), strName);
}

uint256 ParseHashStr(const std::string& strHex, const std::string& strName)
{
    if (strHex.length() != 64) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            strName + " must be a 64-character hexadecimal string (not " +
            std::to_string(strHex.length()) + " characters)");
    }

    if (!IsHex(strHex)) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            strName + " must be hexadecimal string (not '" + strHex + "')");
    }

    uint256 result;
    result.SetHex(strHex);
    return result;
}

std::pair<std::optional<uint256>, int> ParseHashOrHeight(const JSONValue& v)
{
    if (v.isInt()) {
        int64_t height = v.getInt();
        if (height < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                "Target block height must be non-negative");
        }
        return {std::nullopt, static_cast<int>(height)};
    }

    if (v.isString()) {
        const std::string& str = v.getString();

        // Check if it's a hex hash (64 chars)
        if (str.length() == 64 && IsHex(str)) {
            uint256 hash;
            hash.SetHex(str);
            return {hash, -1};
        }

        // Try parsing as integer
        try {
            int64_t height = std::stoll(str);
            if (height < 0) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                    "Target block height must be non-negative");
            }
            return {std::nullopt, static_cast<int>(height)};
        } catch (...) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                "Invalid block hash or height");
        }
    }

    throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
        "Expected block hash (hex string) or height (integer)");
}

// ============================================================================
// Hex Parsing
// ============================================================================

std::vector<uint8_t> ParseHexV(const JSONValue& v, const std::string& strName)
{
    if (!v.isString()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            strName + " must be a hexadecimal string");
    }
    return ParseHexStr(v.getString(), strName);
}

std::vector<uint8_t> ParseHexStr(const std::string& strHex, const std::string& strName)
{
    if (!IsHex(strHex)) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            strName + " must be a hexadecimal string");
    }
    return ParseHex(strHex);
}

// ============================================================================
// Amount Parsing
// ============================================================================

bool MoneyRange(CAmount amount)
{
    return amount >= 0 && amount <= MAX_MONEY;
}

CAmount AmountFromValue(const JSONValue& value)
{
    if (value.isNull()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "Amount is not a number or string");
    }

    CAmount amount;

    if (value.isInt()) {
        // Integer: already in base units
        amount = value.getInt();
    } else if (value.isDouble()) {
        // Double: multiply by COIN (10000 for 4 decimal places)
        double dAmount = value.getDouble();

        // Check for NaN/infinity
        if (!std::isfinite(dAmount)) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Amount is not finite");
        }

        // Check reasonable range before conversion
        if (dAmount < 0 || dAmount > static_cast<double>(MAX_MONEY) / COIN) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Amount out of range");
        }

        // Round to avoid floating point issues
        amount = static_cast<CAmount>(std::round(dAmount * COIN));
    } else if (value.isString()) {
        // String: parse as decimal
        const std::string& strAmount = value.getString();

        size_t dotPos = strAmount.find('.');
        if (dotPos == std::string::npos) {
            // No decimal point - parse as whole number and multiply
            try {
                double d = std::stod(strAmount);
                amount = static_cast<CAmount>(std::round(d * COIN));
            } catch (...) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                    "Invalid amount: " + strAmount);
            }
        } else {
            // Has decimal point
            std::string intPart = strAmount.substr(0, dotPos);
            std::string decPart = strAmount.substr(dotPos + 1);

            // Limit decimal places (4 for COIN=10000)
            if (decPart.length() > 4) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                    "Amount has too many decimal places (max 4)");
            }

            // Pad decimal part to 4 digits
            while (decPart.length() < 4) {
                decPart += '0';
            }

            try {
                int64_t intAmount = intPart.empty() ? 0 : std::stoll(intPart);
                int64_t decAmount = std::stoll(decPart);
                amount = intAmount * COIN + decAmount;
            } catch (...) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                    "Invalid amount: " + strAmount);
            }
        }
    } else {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            "Amount is not a number or string");
    }

    if (!MoneyRange(amount)) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Amount out of range");
    }

    return amount;
}

JSONValue ValueFromAmount(CAmount amount)
{
    // Return as string with 4 decimal places
    bool negative = amount < 0;
    if (negative) amount = -amount;

    int64_t quotient = amount / COIN;
    int64_t remainder = amount % COIN;

    std::ostringstream oss;
    if (negative) oss << '-';
    oss << quotient << '.'
        << std::setw(4) << std::setfill('0') << remainder;

    return JSONValue{oss.str()};
}

// ============================================================================
// Fee Rate Parsing
// ============================================================================

CFeeRate ParseFeeRate(const JSONValue& v, CAmount maxFeeRate)
{
    CAmount nFeePerK;

    if (v.isInt()) {
        nFeePerK = v.getInt() * 1000;  // Convert sat/vB to sat/kB
    } else if (v.isDouble()) {
        double dFeePerVB = v.getDouble();
        if (dFeePerVB < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                "Fee rate cannot be negative");
        }
        nFeePerK = static_cast<CAmount>(std::round(dFeePerVB * 1000));
    } else if (v.isString()) {
        return ParseFeeRateString(v.getString());
    } else {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            "Fee rate must be a number");
    }

    if (nFeePerK > maxFeeRate * 1000) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Fee rate too high (max: " + std::to_string(maxFeeRate) + " sat/vB)");
    }

    return CFeeRate(nFeePerK);
}

CFeeRate ParseFeeRateString(const std::string& strFeeRate)
{
    try {
        double dFeeRate = std::stod(strFeeRate);
        if (dFeeRate < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                "Fee rate cannot be negative");
        }
        // Assume string is INT/kB
        CAmount nFeePerK = static_cast<CAmount>(std::round(dFeeRate * COIN));
        return CFeeRate(nFeePerK);
    } catch (const JSONRPCError&) {
        throw;
    } catch (...) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Invalid fee rate string: " + strFeeRate);
    }
}

// ============================================================================
// Sighash Parsing
// ============================================================================

uint8_t ParseSighashString(const std::string& strSigHash)
{
    std::string str = strSigHash;
    std::transform(str.begin(), str.end(), str.begin(), ::toupper);

    uint8_t result = 0;

    // Check for ANYONECANPAY modifier
    size_t pipePos = str.find('|');
    std::string baseType;
    bool anyoneCanPay = false;

    if (pipePos != std::string::npos) {
        baseType = str.substr(0, pipePos);
        std::string modifier = str.substr(pipePos + 1);
        if (modifier == "ANYONECANPAY") {
            anyoneCanPay = true;
        } else {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                "Invalid sighash modifier: " + modifier);
        }
    } else {
        baseType = str;
    }

    if (baseType == "ALL" || baseType == "DEFAULT") {
        result = static_cast<uint8_t>(SigHashType::ALL);
    } else if (baseType == "NONE") {
        result = static_cast<uint8_t>(SigHashType::NONE);
    } else if (baseType == "SINGLE") {
        result = static_cast<uint8_t>(SigHashType::SINGLE);
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Invalid sighash type: " + baseType);
    }

    if (anyoneCanPay) {
        result |= static_cast<uint8_t>(SigHashType::ANYONECANPAY);
    }

    return result;
}

std::string SighashToString(uint8_t sigHash)
{
    std::string result;

    uint8_t baseType = sigHash & 0x1f;
    bool anyoneCanPay = (sigHash & 0x80) != 0;

    switch (baseType) {
        case 0x01: result = "ALL"; break;
        case 0x02: result = "NONE"; break;
        case 0x03: result = "SINGLE"; break;
        default: result = "UNKNOWN"; break;
    }

    if (anyoneCanPay) {
        result += "|ANYONECANPAY";
    }

    return result;
}

// ============================================================================
// Confirmation Target Parsing
// ============================================================================

int ParseConfirmTarget(const JSONValue& v, int minTarget, int maxTarget)
{
    if (!v.isInt()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            "Confirmation target must be an integer");
    }

    int64_t target = v.getInt();

    if (target < minTarget || target > maxTarget) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Confirmation target must be between " + std::to_string(minTarget) +
            " and " + std::to_string(maxTarget));
    }

    return static_cast<int>(target);
}

// ============================================================================
// Address Validation
// ============================================================================

bool IsValidAddress(const std::string& address)
{
    // Check prefix for known networks
    return address.starts_with("int1q") ||   // Mainnet
           address.starts_with("tint1q") ||  // Testnet
           address.starts_with("sint1q") ||  // Signet
           address.starts_with("rint1q");    // Regtest
}

bool IsValidAddressForNetwork(const std::string& address, const std::string& network)
{
    if (network == "main" || network == "mainnet") {
        return address.starts_with("int1q");
    } else if (network == "test" || network == "testnet") {
        return address.starts_with("tint1q");
    } else if (network == "signet") {
        return address.starts_with("sint1q");
    } else if (network == "regtest") {
        return address.starts_with("rint1q");
    }
    return false;
}

// ============================================================================
// Dilithium Validation
// ============================================================================

void ValidateDilithiumPubkey(const std::vector<uint8_t>& pk, const std::string& strName)
{
    if (pk.size() != DILITHIUM_PUBKEY_SIZE) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            strName + " must be " + std::to_string(DILITHIUM_PUBKEY_SIZE) +
            " bytes (ML-DSA-87 public key), got " + std::to_string(pk.size()));
    }
}

void ValidateDilithiumSignature(const std::vector<uint8_t>& sig, const std::string& strName)
{
    if (sig.size() != DILITHIUM_SIGNATURE_SIZE) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            strName + " must be " + std::to_string(DILITHIUM_SIGNATURE_SIZE) +
            " bytes (ML-DSA-87 signature), got " + std::to_string(sig.size()));
    }
}

// ============================================================================
// RPC Utilities
// ============================================================================

void EnsureNotInIBD()
{
    if (blocksync::IsInitialBlockDownload()) {
        throw JSONRPCError(RPCErrorCode::CLIENT_IN_INITIAL_DOWNLOAD,
            "INTcoin is downloading blocks...");
    }
}

void EnsureParamCount(const JSONRPCRequest& request, size_t required, size_t optional)
{
    size_t count = request.paramCount();
    if (count < required) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Missing required parameter(s). Expected " + std::to_string(required) +
            ", got " + std::to_string(count));
    }
    if (count > required + optional) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Too many parameters. Expected at most " +
            std::to_string(required + optional) + ", got " + std::to_string(count));
    }
}

std::string GetStringParam(const JSONRPCRequest& request, size_t index, const std::string& strName)
{
    if (index >= request.paramCount()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Missing required parameter: " + strName);
    }

    const JSONValue& v = request.getParam(index);
    if (!v.isString()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            strName + " must be a string");
    }

    return v.getString();
}

std::string GetOptionalStringParam(const JSONRPCRequest& request, size_t index,
                                    const std::string& strDefault)
{
    if (index >= request.paramCount()) {
        return strDefault;
    }

    const JSONValue& v = request.getParam(index);
    if (v.isNull()) {
        return strDefault;
    }
    if (!v.isString()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            "Parameter " + std::to_string(index) + " must be a string");
    }

    return v.getString();
}

int64_t GetIntParam(const JSONRPCRequest& request, size_t index, const std::string& strName)
{
    if (index >= request.paramCount()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Missing required parameter: " + strName);
    }

    const JSONValue& v = request.getParam(index);
    if (!v.isInt()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            strName + " must be an integer");
    }

    return v.getInt();
}

int64_t GetOptionalIntParam(const JSONRPCRequest& request, size_t index, int64_t nDefault)
{
    if (index >= request.paramCount()) {
        return nDefault;
    }

    const JSONValue& v = request.getParam(index);
    if (v.isNull()) {
        return nDefault;
    }
    if (!v.isInt()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            "Parameter " + std::to_string(index) + " must be an integer");
    }

    return v.getInt();
}

bool GetBoolParam(const JSONRPCRequest& request, size_t index, const std::string& strName)
{
    if (index >= request.paramCount()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Missing required parameter: " + strName);
    }

    const JSONValue& v = request.getParam(index);
    if (!v.isBool()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            strName + " must be a boolean");
    }

    return v.getBool();
}

bool GetOptionalBoolParam(const JSONRPCRequest& request, size_t index, bool fDefault)
{
    if (index >= request.paramCount()) {
        return fDefault;
    }

    const JSONValue& v = request.getParam(index);
    if (v.isNull()) {
        return fDefault;
    }
    if (!v.isBool()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR,
            "Parameter " + std::to_string(index) + " must be a boolean");
    }

    return v.getBool();
}

// ============================================================================
// JSON Builders
// ============================================================================

JSONObject CreateObject(std::initializer_list<std::pair<std::string, JSONValue>> pairs)
{
    JSONObject obj;
    for (const auto& pair : pairs) {
        obj.emplace_back(pair.first, pair.second);
    }
    return obj;
}

} // namespace rpc
