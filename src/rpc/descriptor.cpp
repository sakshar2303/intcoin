// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/descriptor.h>

#include <rpc/server.h>
#include <rpc/util.h>
#include <rpc/wallet.h>
#include <script/address.h>
#include <script/descriptor.h>
#include <wallet/hdchain.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>

#include <iomanip>
#include <sstream>

namespace rpc {

namespace {

// ============================================================================
// Hex Utilities (local)
// ============================================================================

constexpr char hexmap[] = "0123456789abcdef";

std::string HexStr(const std::vector<uint8_t>& data) {
    std::string result;
    result.reserve(data.size() * 2);
    for (uint8_t b : data) {
        result += hexmap[(b >> 4) & 0xF];
        result += hexmap[b & 0xF];
    }
    return result;
}

std::string HexStr(const uint8_t* data, size_t len) {
    std::string result;
    result.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        result += hexmap[(data[i] >> 4) & 0xF];
        result += hexmap[data[i] & 0xF];
    }
    return result;
}

template<size_t N>
std::string HexStr(const std::array<uint8_t, N>& data) {
    return HexStr(data.data(), data.size());
}

// ============================================================================
// Address Conversion Helpers
// ============================================================================

/**
 * Convert a public key to an address string.
 */
std::string PubKeyToAddress(const wallet::CPubKey& pubkey, bool mainnet = true) {
    if (!pubkey.IsValid()) {
        return "";
    }
    uint160 hash = pubkey.GetID();
    return EncodeHash160(hash, mainnet ? "int1q" : "tint1q");
}

/**
 * Convert a script to an address string.
 */
std::string ScriptToAddress(const CScript& script, bool mainnet = true) {
    // Try to extract the destination from the script
    // For P2PKH: OP_DUP OP_HASH160 <20 bytes> OP_EQUALVERIFY OP_CHECKSIG
    // For P2SH: OP_HASH160 <20 bytes> OP_EQUAL

    if (script.size() >= 25 && script[0] == OP_DUP && script[1] == OP_HASH160 &&
        script[2] == 0x14 && script[23] == OP_EQUALVERIFY && script[24] == OP_CHECKSIG) {
        // P2PKH
        uint160 hash;
        std::copy(script.begin() + 3, script.begin() + 23, hash.begin());
        return EncodeHash160(hash, mainnet ? "int1q" : "tint1q");
    }

    if (script.size() == 23 && script[0] == OP_HASH160 && script[1] == 0x14 &&
        script[22] == OP_EQUAL) {
        // P2SH
        uint160 hash;
        std::copy(script.begin() + 2, script.begin() + 22, hash.begin());
        return EncodeHash160(hash, mainnet ? "int1s" : "tint1s");
    }

    return "";
}

} // anonymous namespace

// ============================================================================
// BIP-380 Descriptor Commands
// ============================================================================

/**
 * getdescriptorinfo "descriptor"
 *
 * Analyze a descriptor per BIP-380.
 */
JSONValue getdescriptorinfo(const JSONRPCRequest& request)
{
    std::string descStr = GetStringParam(request, 0, "descriptor");

    // Verify checksum if present
    std::string checksumError;
    if (descStr.find('#') != std::string::npos) {
        if (!descriptor::VerifyChecksum(descStr, checksumError)) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Invalid descriptor checksum: " + checksumError);
        }
    }

    std::string parseError;
    auto desc = descriptor::ParseDescriptor(descStr, parseError);
    if (!desc) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Invalid descriptor: " + parseError);
    }

    // Get normalized descriptor string (without checksum)
    std::string normalized = (*desc)->ToString(false);

    JSONObject result;
    result.emplace_back("descriptor", (*desc)->ToString(true));
    result.emplace_back("checksum", descriptor::DescriptorChecksum(normalized));
    result.emplace_back("isrange", (*desc)->IsRange());
    result.emplace_back("issolvable", true);  // All INTcoin descriptors are solvable

    // Check for private keys by looking for ixprv in the descriptor
    bool hasPrivKeys = descStr.find("ixprv") != std::string::npos;
    result.emplace_back("hasprivatekeys", hasPrivKeys);

    return result;
}

/**
 * deriveaddresses "descriptor" ( range )
 *
 * Derive addresses from a descriptor per BIP-380.
 */
JSONValue deriveaddresses(const JSONRPCRequest& request)
{
    std::string descStr = GetStringParam(request, 0, "descriptor");

    // Verify checksum if present
    std::string checksumError;
    if (descStr.find('#') != std::string::npos) {
        if (!descriptor::VerifyChecksum(descStr, checksumError)) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Invalid descriptor checksum: " + checksumError);
        }
    }

    std::string parseError;
    auto desc = descriptor::ParseDescriptor(descStr, parseError);
    if (!desc) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Invalid descriptor: " + parseError);
    }

    JSONArray result;

    if ((*desc)->IsRange()) {
        // Get range
        uint32_t begin = 0, end = 1000;
        if (request.params.size() > 1) {
            const auto& rangeParam = request.params[1];
            if (rangeParam.isArray()) {
                const auto& rangeArr = rangeParam.getArray();
                if (rangeArr.size() != 2) {
                    throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                        "Range must be an array of [begin, end]");
                }
                begin = static_cast<uint32_t>(rangeArr[0].getInt());
                end = static_cast<uint32_t>(rangeArr[1].getInt());
            } else if (rangeParam.isInt()) {
                // Single value means derive that many addresses starting from 0
                end = static_cast<uint32_t>(rangeParam.getInt()) - 1;
            }
        }

        if (begin > end) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                "Range begin must be <= end");
        }

        if (end - begin > 10000) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                "Range too large (max 10000 addresses)");
        }

        for (uint32_t i = begin; i <= end; ++i) {
            auto script = (*desc)->GetScript(i);
            if (script) {
                std::string addr = ScriptToAddress(*script);
                if (!addr.empty()) {
                    result.push_back(addr);
                }
            }
        }
    } else {
        auto script = (*desc)->GetScript();
        if (script) {
            std::string addr = ScriptToAddress(*script);
            if (!addr.empty()) {
                result.push_back(addr);
            }
        }
    }

    if (result.empty()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Could not derive any addresses");
    }

    return result;
}

/**
 * createmultisig nrequired ["key",...] ( "address_type" )
 *
 * Creates a multi-signature address with n signature of m keys required.
 */
JSONValue createmultisig(const JSONRPCRequest& request)
{
    int nRequired = static_cast<int>(GetIntParam(request, 0, "nrequired"));

    if (request.params.size() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameter: keys");
    }
    if (!request.params[1].isArray()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "keys must be an array");
    }
    const auto& keysArray = request.params[1].getArray();

    if (keysArray.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "keys array is empty");
    }

    if (nRequired < 1 || nRequired > static_cast<int>(keysArray.size())) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "nrequired must be between 1 and " + std::to_string(keysArray.size()));
    }

    // Build descriptor string
    std::string descriptorStr = "multi(" + std::to_string(nRequired);

    for (const auto& keyVal : keysArray) {
        if (!keyVal.isString()) {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "key must be a string");
        }
        descriptorStr += "," + keyVal.getString();
    }
    descriptorStr += ")";

    // Parse the descriptor to validate and get the script
    std::string parseError;
    auto desc = descriptor::ParseDescriptor(descriptorStr, parseError);
    if (!desc) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Failed to create multisig descriptor: " + parseError);
    }

    auto script = (*desc)->GetScript();
    if (!script) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Failed to derive multisig script");
    }

    // Get P2SH address
    std::string address = ScriptToAddress(*script);

    JSONObject result;
    result.emplace_back("address", address);
    result.emplace_back("redeemScript", HexStr(std::vector<uint8_t>(script->begin(), script->end())));
    result.emplace_back("descriptor", (*desc)->ToString(true));

    return result;
}

// ============================================================================
// BIP-32 HD Key Commands
// ============================================================================

/**
 * derivekey "extkey" "path"
 *
 * Derive key at path per BIP-32.
 */
JSONValue derivekey(const JSONRPCRequest& request)
{
    std::string extKeyStr = GetStringParam(request, 0, "extkey");
    std::string pathStr = GetStringParam(request, 1, "path");

    // Parse path
    auto path = wallet::HDPath::Parse(pathStr);
    if (!path) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Invalid derivation path");
    }

    // Try to parse as extended private key first
    auto extPrvKey = wallet::CExtKey::Decode(extKeyStr);
    if (extPrvKey) {
        // Derive from private key using move semantics (CExtKey is not copyable)
        wallet::CExtKey current = std::move(*extPrvKey);

        for (const auto& component : path->GetPath()) {
            wallet::CExtKey child;
            if (!current.Derive(child, component.GetIndex())) {
                throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Derivation failed");
            }
            current = std::move(child);
        }

        wallet::CExtPubKey extPubKey = current.Neuter();
        wallet::CPubKey pubkey = current.key.GetPubKey();

        JSONObject result;
        result.emplace_back("extpubkey", extPubKey.Encode(true));
        result.emplace_back("extprivkey", current.Encode(true));
        result.emplace_back("pubkey", HexStr(std::vector<uint8_t>(pubkey.begin(), pubkey.end())));
        result.emplace_back("address", PubKeyToAddress(pubkey));
        result.emplace_back("path", path->ToString());

        return result;
    }

    // Try extended public key
    auto extPubKey = wallet::CExtPubKey::Decode(extKeyStr);
    if (extPubKey) {
        // Check that path doesn't contain hardened components
        for (const auto& component : path->GetPath()) {
            if (component.hardened) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                    "Cannot derive hardened keys from extended public key");
            }
        }

        // Derive from public key
        wallet::CExtPubKey current = *extPubKey;
        for (const auto& component : path->GetPath()) {
            wallet::CExtPubKey child;
            if (!current.Derive(child, component.GetIndex())) {
                throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Derivation failed");
            }
            current = child;
        }

        JSONObject result;
        result.emplace_back("extpubkey", current.Encode(true));
        result.emplace_back("pubkey", HexStr(std::vector<uint8_t>(current.pubkey.begin(), current.pubkey.end())));
        result.emplace_back("address", PubKeyToAddress(current.pubkey));
        result.emplace_back("path", path->ToString());

        return result;
    }

    throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
        "Invalid extended key (expected ixprv or ixpub)");
}

/**
 * getmasterxpub
 *
 * Get master extended public key from wallet.
 */
JSONValue getmasterxpub(const JSONRPCRequest& request)
{
    WalletContext* ctx = GetWalletContext();
    if (!ctx || !ctx->IsValid()) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not loaded");
    }

    // Get the master extended public key from wallet
    if (!ctx->walletdb) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet database not available");
    }

    // Try to get the HD master seed from wallet
    std::vector<uint8_t> encryptedSeed;
    wallet::WalletError err = ctx->walletdb->ReadHDMasterSeed(encryptedSeed);
    if (err != wallet::WalletError::OK || encryptedSeed.empty()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "No HD master seed in wallet (wallet may not be an HD wallet)");
    }

    // Derive master extended key from seed
    // Note: The seed is stored encrypted; for this RPC we need the decrypted version
    // For security, we only return the extended public key
    wallet::CExtKey masterKey;
    if (!masterKey.SetMaster(std::span<const uint8_t>(encryptedSeed))) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Failed to derive master key from seed");
    }

    wallet::CExtPubKey masterPubKey = masterKey.Neuter();

    JSONObject result;
    result.emplace_back("xpub", masterPubKey.Encode(true));
    result.emplace_back("fingerprint", HexStr(std::array<uint8_t, 4>{
        static_cast<uint8_t>((masterPubKey.nFingerprint >> 24) & 0xFF),
        static_cast<uint8_t>((masterPubKey.nFingerprint >> 16) & 0xFF),
        static_cast<uint8_t>((masterPubKey.nFingerprint >> 8) & 0xFF),
        static_cast<uint8_t>(masterPubKey.nFingerprint & 0xFF)
    }));
    result.emplace_back("depth", static_cast<int64_t>(masterPubKey.nDepth));

    return result;
}

/**
 * listdescriptors ( private )
 *
 * List all descriptors imported into the wallet.
 */
JSONValue listdescriptors(const JSONRPCRequest& request)
{
    WalletContext* ctx = GetWalletContext();
    if (!ctx || !ctx->IsValid()) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not loaded");
    }

    bool showPrivate = GetOptionalBoolParam(request, 0, false);

    JSONArray descriptors;

    // Get the master seed and derive standard BIP-44 descriptors
    if (ctx->walletdb) {
        std::vector<uint8_t> encryptedSeed;
        wallet::WalletError err = ctx->walletdb->ReadHDMasterSeed(encryptedSeed);
        if (err == wallet::WalletError::OK && !encryptedSeed.empty()) {
            // Derive master extended key from seed
            wallet::CExtKey masterKey;
            if (masterKey.SetMaster(std::span<const uint8_t>(encryptedSeed))) {
                wallet::CExtPubKey masterPubKey = masterKey.Neuter();

                std::string fingerprint = HexStr(std::array<uint8_t, 4>{
                    static_cast<uint8_t>((masterPubKey.nFingerprint >> 24) & 0xFF),
                    static_cast<uint8_t>((masterPubKey.nFingerprint >> 16) & 0xFF),
                    static_cast<uint8_t>((masterPubKey.nFingerprint >> 8) & 0xFF),
                    static_cast<uint8_t>(masterPubKey.nFingerprint & 0xFF)
                });

                // Get key encoding (ixprv if showPrivate, ixpub otherwise)
                std::string keyEncoding = showPrivate ?
                    masterKey.Encode(true) : masterPubKey.Encode(true);

                // External chain: m/44'/2210'/0'/0/*
                std::string externalDesc = "pkh([" + fingerprint + "/44'/2210'/0'/0]" +
                    keyEncoding + "/*)";

                JSONObject extObj;
                extObj.emplace_back("desc", descriptor::AddChecksum(externalDesc));
                extObj.emplace_back("timestamp", static_cast<int64_t>(0));
                extObj.emplace_back("active", true);
                extObj.emplace_back("internal", false);
                extObj.emplace_back("range", JSONArray{static_cast<int64_t>(0), static_cast<int64_t>(999)});
                descriptors.push_back(extObj);

                // Internal chain: m/44'/2210'/0'/1/*
                std::string internalDesc = "pkh([" + fingerprint + "/44'/2210'/0'/1]" +
                    keyEncoding + "/*)";

                JSONObject intObj;
                intObj.emplace_back("desc", descriptor::AddChecksum(internalDesc));
                intObj.emplace_back("timestamp", static_cast<int64_t>(0));
                intObj.emplace_back("active", true);
                intObj.emplace_back("internal", true);
                intObj.emplace_back("range", JSONArray{static_cast<int64_t>(0), static_cast<int64_t>(999)});
                descriptors.push_back(intObj);
            }
        }
    }

    JSONObject result;
    result.emplace_back("wallet_name", "default");
    result.emplace_back("descriptors", descriptors);

    return result;
}

/**
 * importdescriptors [{...}]
 *
 * Import descriptors to wallet.
 */
JSONValue importdescriptors(const JSONRPCRequest& request)
{
    WalletContext* ctx = GetWalletContext();
    if (!ctx || !ctx->IsValid()) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not loaded");
    }

    if (!request.params[0].isArray()) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "descriptors must be an array");
    }

    const auto& descriptorsArray = request.params[0].getArray();
    JSONArray results;

    for (const auto& descObj : descriptorsArray) {
        if (!descObj.isObject()) {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "Each descriptor must be an object");
        }

        const auto& obj = descObj.getObject();

        JSONObject resultItem;
        bool success = false;
        std::string error;

        try {
            // Get required descriptor field
            std::string descStr;
            for (const auto& [key, val] : obj) {
                if (key == "desc" && val.isString()) {
                    descStr = val.getString();
                    break;
                }
            }

            if (descStr.empty()) {
                throw std::runtime_error("Missing 'desc' field");
            }

            // Verify checksum if present
            std::string checksumError;
            if (descStr.find('#') != std::string::npos) {
                if (!descriptor::VerifyChecksum(descStr, checksumError)) {
                    throw std::runtime_error("Invalid descriptor checksum: " + checksumError);
                }
            }

            // Parse the descriptor
            std::string parseError;
            auto desc = descriptor::ParseDescriptor(descStr, parseError);
            if (!desc) {
                throw std::runtime_error("Failed to parse descriptor: " + parseError);
            }

            // Import the descriptor into the wallet database
            if (ctx->walletdb) {
                // Add checksum if not present
                std::string descWithChecksum = descStr;
                if (descStr.find('#') == std::string::npos) {
                    descWithChecksum = descriptor::AddChecksum(descStr);
                }

                uint32_t id = ctx->walletdb->GetNextDescriptorId();
                auto err = ctx->walletdb->WriteDescriptor(id, descWithChecksum);
                if (err != wallet::WalletError::OK) {
                    throw std::runtime_error("Failed to write descriptor to wallet database");
                }
            }

            success = true;

        } catch (const std::exception& e) {
            error = e.what();
        }

        resultItem.emplace_back("success", success);
        if (!success && !error.empty()) {
            JSONObject errorObj;
            errorObj.emplace_back("code", static_cast<int64_t>(-1));
            errorObj.emplace_back("message", error);
            resultItem.emplace_back("error", errorObj);
        }

        results.push_back(resultItem);
    }

    return results;
}

// ============================================================================
// Registration
// ============================================================================

std::vector<RPCCommand> GetDescriptorRPCCommands()
{
    return {
        // BIP-380 Descriptor commands
        {
            "getdescriptorinfo",
            RPCCategory::UTIL,
            "Analyze a descriptor per BIP-380.",
            {
                {"descriptor", RPCArg::Type::STR, RPCArg::Flags::NONE, "The descriptor string to analyze"},
            },
            {RPCResult::Type::OBJ, "descriptor info"},
            {"getdescriptorinfo \"pkh(ixpub...)\""},
            getdescriptorinfo
        },
        {
            "deriveaddresses",
            RPCCategory::UTIL,
            "Derive addresses from a descriptor per BIP-380.",
            {
                {"descriptor", RPCArg::Type::STR, RPCArg::Flags::NONE, "The descriptor string"},
                {"range", RPCArg::Type::ARR, RPCArg::Flags::OPT, "[begin, end] for range descriptors"},
            },
            {RPCResult::Type::ARR, "derived addresses"},
            {"deriveaddresses \"pkh(ixpub.../0/*)\" [0, 10]"},
            deriveaddresses
        },
        {
            "createmultisig",
            RPCCategory::UTIL,
            "Create a multi-signature address and descriptor.",
            {
                {"nrequired", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Number of required signatures"},
                {"keys", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Array of public keys"},
                {"address_type", RPCArg::Type::STR, RPCArg::Flags::OPT, "Address type (default: p2sh)", "p2sh"},
            },
            {RPCResult::Type::OBJ, "multisig details"},
            {"createmultisig 2 \"[\\\"pubkey1\\\", \\\"pubkey2\\\", \\\"pubkey3\\\"]\""},
            createmultisig
        },
        // BIP-32 HD Key commands
        {
            "derivekey",
            RPCCategory::UTIL,
            "Derive key at path per BIP-32.",
            {
                {"extkey", RPCArg::Type::STR, RPCArg::Flags::NONE, "Extended key (ixprv or ixpub)"},
                {"path", RPCArg::Type::STR, RPCArg::Flags::NONE, "Derivation path (e.g., m/44'/2210'/0')"},
            },
            {RPCResult::Type::OBJ, "derived key info"},
            {"derivekey \"ixpub...\" \"m/44'/2210'/0'/0/0\""},
            derivekey
        },
        // Wallet descriptor commands
        {
            "getmasterxpub",
            RPCCategory::WALLET,
            "Get master extended public key from wallet.",
            {},
            {RPCResult::Type::OBJ, "master extended public key info"},
            {"getmasterxpub"},
            getmasterxpub
        },
        {
            "listdescriptors",
            RPCCategory::WALLET,
            "List all descriptors in the wallet.",
            {
                {"private", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include private keys", "false"},
            },
            {RPCResult::Type::OBJ, "wallet descriptors"},
            {"listdescriptors", "listdescriptors true"},
            listdescriptors
        },
        {
            "importdescriptors",
            RPCCategory::WALLET,
            "Import descriptors to wallet.",
            {
                {"descriptors", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Array of descriptor objects"},
            },
            {RPCResult::Type::ARR, "import results"},
            {"importdescriptors \"[{\\\"desc\\\": \\\"pkh(...)\\\"}]\""},
            importdescriptors
        },
    };
}

void RegisterDescriptorRPCCommands(RPCServer& server)
{
    server.RegisterCommands(GetDescriptorRPCCommands());
}

} // namespace rpc
