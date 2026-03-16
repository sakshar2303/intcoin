// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SCRIPT_ADDRESS_H
#define INTCOIN_SCRIPT_ADDRESS_H

#include <primitives/address.h>
#include <primitives/uint256.h>

#include <optional>
#include <string>
#include <variant>

namespace script {

// Local types to avoid circular dependency with wallet module
using CKeyID = uint160;
using CScriptID = uint160;
using CTxDestination = std::variant<std::monostate, CKeyID, CScriptID>;

/**
 * Encode a destination to a Bech32 address string.
 *
 * @param dest    The destination (CKeyID or CScriptID)
 * @param mainnet true for mainnet, false for testnet
 * @return Bech32-encoded address string, or empty if destination is invalid
 */
inline std::string EncodeAddress(const CTxDestination& dest, bool mainnet = true)
{
    if (std::holds_alternative<CKeyID>(dest)) {
        const auto& keyId = std::get<CKeyID>(dest);
        return EncodeHash160(keyId, mainnet ? "int1q" : "tint1q");
    }
    if (std::holds_alternative<CScriptID>(dest)) {
        const auto& scriptId = std::get<CScriptID>(dest);
        return EncodeHash160(scriptId, mainnet ? "int1s" : "tint1s");
    }
    return "";
}

/**
 * Decode a Bech32 address string to a destination.
 *
 * @param str Address string to decode
 * @return Decoded destination, or nullopt if decoding failed
 */
inline std::optional<CTxDestination> DecodeAddress(const std::string& str)
{
    uint160 hash;
    bool isPubkeyHash;

    if (!DecodeHash160(str, hash, isPubkeyHash)) {
        return std::nullopt;
    }

    if (isPubkeyHash) {
        return CKeyID(hash);
    } else {
        return CScriptID(hash);
    }
}

/**
 * Check if a string is a valid address.
 *
 * @param str Address string to validate
 * @return true if the string is a valid INTcoin address
 */
inline bool IsValidAddress(const std::string& str)
{
    return DecodeAddress(str).has_value();
}

/**
 * Check if an address is for a specific network.
 *
 * @param str     Address string
 * @param network Network name ("main", "test", "signet", "regtest")
 * @return true if address is valid for the specified network
 */
inline bool IsValidAddressForNetwork(const std::string& str, const std::string& network)
{
    // Check prefix
    if (network == "main" || network == "mainnet") {
        return str.substr(0, 4) == "int1";
    } else if (network == "test" || network == "testnet" ||
               network == "signet" || network == "regtest") {
        return str.substr(0, 5) == "tint1";
    }
    return false;
}

} // namespace script

#endif // INTCOIN_SCRIPT_ADDRESS_H
