// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/rawtransaction.h>
#include <rpc/wallet.h>

#include <consensus/amount.h>
#include <mempool/mempool.h>
#include <policy/packages.h>
#include <primitives/address.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/sign.h>
#include <storage/chainstate.h>
#include <wallet/wallet.h>
#include <wallet/walletmanager.h>

#include <iomanip>
#include <optional>
#include <sstream>

namespace rpc {

// Global chain state manager (defined in blockchain.cpp)
extern storage::ChainStateManager* g_chainman;

// Global mempool pointer (shared with other RPC modules)
mempool::Mempool* g_mempool = nullptr;

void SetMempool(mempool::Mempool* mp)
{
    g_mempool = mp;
}

mempool::Mempool* GetMempool()
{
    return g_mempool;
}

// ============================================================================
// Helper functions
// ============================================================================

static std::string HexEncode(const uint8_t* data, size_t len)
{
    std::ostringstream ss;
    for (size_t i = 0; i < len; ++i) {
        ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(data[i]);
    }
    return ss.str();
}

static std::optional<std::vector<uint8_t>> HexDecode(const std::string& hex)
{
    // Security: Reject odd-length hex strings
    if (hex.length() % 2 != 0) {
        return std::nullopt;
    }

    std::vector<uint8_t> result;
    result.reserve(hex.length() / 2);

    for (size_t i = 0; i + 1 < hex.length(); i += 2) {
        uint8_t byte = 0;
        for (int j = 0; j < 2; ++j) {
            char c = hex[i + j];
            byte <<= 4;
            if (c >= '0' && c <= '9') {
                byte |= (c - '0');
            } else if (c >= 'a' && c <= 'f') {
                byte |= (c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                byte |= (c - 'A' + 10);
            } else {
                // Security: Invalid character - return error
                return std::nullopt;
            }
        }
        result.push_back(byte);
    }
    return result;
}

static std::string ScriptToAsm(const std::vector<uint8_t>& script)
{
    // Simplified - just return hex for now
    return HexEncode(script.data(), script.size());
}

static JSONValue TxToJSON(const CTransaction& tx, const uint256* blockHash = nullptr, int confirmations = 0)
{
    JSONObject result;

    result.emplace_back("txid", JSONValue{tx.GetHash().ToString()});
    result.emplace_back("hash", JSONValue{tx.GetHash().ToString()});
    result.emplace_back("version", JSONValue{tx.nVersion});
    result.emplace_back("size", JSONValue{static_cast<int64_t>(GetSerializeSize(tx))});
    result.emplace_back("locktime", JSONValue{static_cast<int64_t>(tx.nLockTime)});

    // Inputs
    JSONArray vins;
    for (size_t i = 0; i < tx.vin.size(); ++i) {
        const auto& input = tx.vin[i];
        JSONObject vinObj;

        if (tx.IsCoinBase()) {
            // Coinbase input
            vinObj.emplace_back("coinbase", JSONValue{HexEncode(
                input.scriptSig.data(), input.scriptSig.size())});
        } else {
            vinObj.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            vinObj.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});

            JSONObject scriptSig;
            scriptSig.emplace_back("asm", JSONValue{ScriptToAsm(input.scriptSig)});
            scriptSig.emplace_back("hex", JSONValue{HexEncode(
                input.scriptSig.data(), input.scriptSig.size())});
            vinObj.emplace_back("scriptSig", JSONValue{std::move(scriptSig)});
        }

        vinObj.emplace_back("sequence", JSONValue{static_cast<int64_t>(input.nSequence)});
        vins.push_back(JSONValue{std::move(vinObj)});
    }
    result.emplace_back("vin", JSONValue{std::move(vins)});

    // Outputs
    JSONArray vouts;
    for (size_t i = 0; i < tx.vout.size(); ++i) {
        const auto& output = tx.vout[i];
        JSONObject voutObj;

        voutObj.emplace_back("value", JSONValue{static_cast<double>(output.nValue) / COIN});
        voutObj.emplace_back("n", JSONValue{static_cast<int64_t>(i)});

        JSONObject scriptPubKey;
        scriptPubKey.emplace_back("asm", JSONValue{ScriptToAsm(output.scriptPubKey)});
        scriptPubKey.emplace_back("hex", JSONValue{HexEncode(
            output.scriptPubKey.data(), output.scriptPubKey.size())});

        // Try to extract address
        CScript script(output.scriptPubKey.begin(), output.scriptPubKey.end());
        wallet::CTxDestination dest;
        if (wallet::ExtractDestination(script, dest)) {
            if (std::holds_alternative<wallet::CKeyID>(dest)) {
                scriptPubKey.emplace_back("type", JSONValue{"pubkeyhash"});
                scriptPubKey.emplace_back("address", JSONValue{
                    EncodeHash160(std::get<wallet::CKeyID>(dest), "int1q")});
            } else if (std::holds_alternative<wallet::CScriptID>(dest)) {
                scriptPubKey.emplace_back("type", JSONValue{"scripthash"});
                scriptPubKey.emplace_back("address", JSONValue{
                    EncodeHash160(std::get<wallet::CScriptID>(dest), "int1s")});
            }
        } else if (script.IsUnspendable()) {
            scriptPubKey.emplace_back("type", JSONValue{"nulldata"});
        } else {
            scriptPubKey.emplace_back("type", JSONValue{"nonstandard"});
        }

        voutObj.emplace_back("scriptPubKey", JSONValue{std::move(scriptPubKey)});
        vouts.push_back(JSONValue{std::move(voutObj)});
    }
    result.emplace_back("vout", JSONValue{std::move(vouts)});

    if (blockHash) {
        result.emplace_back("blockhash", JSONValue{blockHash->ToString()});
        result.emplace_back("confirmations", JSONValue{confirmations});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getrawtransaction
// ============================================================================

JSONValue getrawtransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid");
    }

    uint256 txid;
    txid.SetHex(request.getParam(0).getString());

    bool verbose = false;
    if (request.paramCount() >= 2) {
        if (request.getParam(1).isBool()) {
            verbose = request.getParam(1).getBool();
        } else if (request.getParam(1).isInt()) {
            verbose = request.getParam(1).getInt() != 0;
        }
    }

    CTransactionRef tx;
    uint256 hashBlock;
    int confirmations = 0;

    // First check mempool
    if (g_mempool) {
        tx = g_mempool->Get(txid);
    }

    // Then check blockchain
    if (!tx && g_chainman) {
        // Search through blocks (simplified - in production would use txindex)
        // For now, just check if it's a coinbase from recent blocks
        const auto* tip = g_chainman->ActiveTip();
        int searchDepth = 100;

        for (const auto* pindex = tip; pindex && searchDepth > 0; pindex = pindex->pprev, --searchDepth) {
            CBlock block;
            auto location = pindex->location;
            if (g_chainman->GetBlockStore().ReadBlock(location, block)) {
                for (const auto& btx : block.vtx) {
                    if (btx->GetHash() == txid) {
                        tx = btx;
                        hashBlock = pindex->GetBlockHash();
                        confirmations = g_chainman->ActiveHeight() - pindex->nHeight + 1;
                        break;
                    }
                }
            }
            if (tx) break;
        }
    }

    if (!tx) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Transaction not found");
    }

    if (verbose) {
        return TxToJSON(*tx, hashBlock.IsNull() ? nullptr : &hashBlock, confirmations);
    } else {
        // Return hex
        DataStream ss;
        ss << *tx;
        return JSONValue{HexEncode(ss.data(), ss.size())};
    }
}

// ============================================================================
// decoderawtransaction
// ============================================================================

JSONValue decoderawtransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing hex string");
    }

    auto txDataOpt = HexDecode(request.getParam(0).getString());
    if (!txDataOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid hex encoding");
    }
    const std::vector<uint8_t>& txData = *txDataOpt;

    CMutableTransaction mtx;
    try {
        DataStream ss(txData);
        ss >> mtx;
    } catch (const std::exception& e) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR, "Failed to decode transaction");
    }

    // Convert to immutable transaction for JSON
    CTransaction tx(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);
    return TxToJSON(tx);
}

// ============================================================================
// decodescript
// ============================================================================

JSONValue decodescript(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing hex string");
    }

    auto scriptDataOpt = HexDecode(request.getParam(0).getString());
    if (!scriptDataOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid hex encoding");
    }
    const std::vector<uint8_t>& scriptData = *scriptDataOpt;
    CScript script(scriptData.begin(), scriptData.end());

    JSONObject result;
    result.emplace_back("asm", JSONValue{script.ToString()});

    // Try to determine script type
    wallet::CTxDestination dest;
    if (wallet::ExtractDestination(script, dest)) {
        if (std::holds_alternative<wallet::CKeyID>(dest)) {
            result.emplace_back("type", JSONValue{"pubkeyhash"});
            result.emplace_back("address", JSONValue{
                EncodeHash160(std::get<wallet::CKeyID>(dest), "int1q")});
        } else if (std::holds_alternative<wallet::CScriptID>(dest)) {
            result.emplace_back("type", JSONValue{"scripthash"});
            result.emplace_back("address", JSONValue{
                EncodeHash160(std::get<wallet::CScriptID>(dest), "int1s")});
        }
    } else if (script.IsPayToScriptHash()) {
        result.emplace_back("type", JSONValue{"scripthash"});
    } else {
        result.emplace_back("type", JSONValue{"nonstandard"});
    }

    // P2SH address (what this script would be if wrapped in P2SH)
    wallet::CScriptID scriptId(script);
    result.emplace_back("p2sh", JSONValue{EncodeHash160(scriptId, "int1s")});

    return JSONValue{std::move(result)};
}

// ============================================================================
// createrawtransaction
// ============================================================================

JSONValue createrawtransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing inputs or outputs");
    }

    if (!request.getParam(0).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Inputs must be an array");
    }

    if (!request.getParam(1).isObject()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Outputs must be an object");
    }

    CMutableTransaction mtx;
    mtx.nVersion = CTransaction::CURRENT_VERSION;
    mtx.nLockTime = 0;

    if (request.paramCount() >= 3 && request.getParam(2).isInt()) {
        mtx.nLockTime = static_cast<uint32_t>(request.getParam(2).getInt());
    }

    // Parse inputs
    const auto& inputs = request.getParam(0).getArray();
    for (const auto& input : inputs) {
        if (!input.isObject()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid input format");
        }

        const auto& inputObj = input.getObject();

        // Find txid
        std::string txidStr;
        uint32_t vout = 0;
        uint32_t sequence = CTxIn::SEQUENCE_FINAL;

        for (const auto& [key, value] : inputObj) {
            if (key == "txid" && value.isString()) {
                txidStr = value.getString();
            } else if (key == "vout" && value.isInt()) {
                vout = static_cast<uint32_t>(value.getInt());
            } else if (key == "sequence" && value.isInt()) {
                sequence = static_cast<uint32_t>(value.getInt());
            }
        }

        if (txidStr.empty()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid in input");
        }

        uint256 txid;
        txid.SetHex(txidStr);

        mtx.vin.emplace_back(COutPoint(txid, vout), std::vector<uint8_t>{}, sequence);
    }

    // Parse outputs
    const auto& outputs = request.getParam(1).getObject();
    for (const auto& [addrStr, value] : outputs) {
        CAmount amount = 0;
        if (value.isInt()) {
            amount = value.getInt() * COIN;
        } else if (value.isDouble()) {
            amount = static_cast<CAmount>(value.getDouble() * COIN);
        } else {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid amount for " + addrStr);
        }

        if (addrStr == "data") {
            // OP_RETURN output
            std::vector<uint8_t> script;
            script.push_back(OP_RETURN);
            mtx.vout.emplace_back(0, std::move(script));
        } else {
            // Regular address output - decode address
            uint160 hash;
            bool isPubkeyHash;
            if (!DecodeHash160(addrStr, hash, isPubkeyHash)) {
                throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address: " + addrStr);
            }

            wallet::CTxDestination dest;
            if (isPubkeyHash) {
                dest = wallet::CKeyID(hash);
            } else {
                dest = wallet::CScriptID(hash);
            }

            CScript script = wallet::GetScriptForDestination(dest);
            mtx.vout.emplace_back(amount, std::vector<uint8_t>(script.begin(), script.end()));
        }
    }

    // Serialize and return hex
    DataStream ss;
    ss << mtx;
    return JSONValue{HexEncode(ss.data(), ss.size())};
}

// ============================================================================
// signrawtransactionwithkey
// ============================================================================

JSONValue signrawtransactionwithkey(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing transaction or keys");
    }

    if (!request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid transaction hex");
    }

    if (!request.getParam(1).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Keys must be an array");
    }

    // Decode transaction
    auto txDataOpt = HexDecode(request.getParam(0).getString());
    if (!txDataOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid hex encoding in transaction");
    }
    const std::vector<uint8_t>& txData = *txDataOpt;
    CMutableTransaction mtx;

    try {
        DataStream ss(txData);
        ss >> mtx;
    } catch (const std::exception& e) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR, "Failed to decode transaction");
    }

    // Parse private keys
    std::map<wallet::CKeyID, std::pair<std::vector<uint8_t>, wallet::CPubKey>> keyMap;

    const auto& keys = request.getParam(1).getArray();
    for (const auto& keyVal : keys) {
        if (!keyVal.isString()) continue;

        std::string keyHex = keyVal.getString();
        // Key format: secretkey_hex:pubkey_hex (both needed for Dilithium5)
        size_t colonPos = keyHex.find(':');
        if (colonPos == std::string::npos) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Key must be in format 'secretkey_hex:pubkey_hex' for Dilithium5");
        }

        std::string skHex = keyHex.substr(0, colonPos);
        std::string pkHex = keyHex.substr(colonPos + 1);

        auto skDataOpt = HexDecode(skHex);
        auto pkDataOpt = HexDecode(pkHex);
        if (!skDataOpt || !pkDataOpt) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid hex encoding in key");
        }
        const std::vector<uint8_t>& skData = *skDataOpt;
        const std::vector<uint8_t>& pkData = *pkDataOpt;

        if (skData.size() != wallet::CKey::SIZE || pkData.size() != wallet::CPubKey::SIZE) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid key size");
        }

        wallet::CPubKey pubkey(pkData);
        wallet::CKeyID keyId(pubkey);
        keyMap[keyId] = {skData, pubkey};
    }

    // Parse previous outputs (for getting scriptPubKeys)
    std::map<COutPoint, CScript> prevScripts;
    if (request.paramCount() >= 3 && request.getParam(2).isArray()) {
        for (const auto& prev : request.getParam(2).getArray()) {
            if (!prev.isObject()) continue;

            const auto& prevObj = prev.getObject();
            std::string txidStr;
            uint32_t vout = 0;
            std::string scriptHex;

            for (const auto& [key, value] : prevObj) {
                if (key == "txid" && value.isString()) {
                    txidStr = value.getString();
                } else if (key == "vout" && value.isInt()) {
                    vout = static_cast<uint32_t>(value.getInt());
                } else if (key == "scriptPubKey" && value.isString()) {
                    scriptHex = value.getString();
                }
            }

            if (!txidStr.empty() && !scriptHex.empty()) {
                uint256 txid;
                txid.SetHex(txidStr);
                auto scriptDataOpt = HexDecode(scriptHex);
                if (!scriptDataOpt) {
                    throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid hex encoding in scriptPubKey");
                }
                const std::vector<uint8_t>& scriptData = *scriptDataOpt;
                prevScripts[COutPoint(txid, vout)] = CScript(scriptData.begin(), scriptData.end());
            }
        }
    }

    // Sign each input
    bool complete = true;
    JSONArray errors;

    for (size_t i = 0; i < mtx.vin.size(); ++i) {
        const auto& input = mtx.vin[i];

        // Get the script to sign
        CScript scriptPubKey;
        auto it = prevScripts.find(input.prevout);
        if (it != prevScripts.end()) {
            scriptPubKey = it->second;
        } else {
            // Try to get from UTXO set
            if (g_chainman) {
                auto coin = g_chainman->GetUTXOSet().GetCoin(input.prevout);
                if (coin) {
                    scriptPubKey = CScript(coin->out.scriptPubKey.begin(), coin->out.scriptPubKey.end());
                }
            }
        }

        if (scriptPubKey.empty()) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"Missing previous output"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }

        // Extract destination and find key
        wallet::CTxDestination dest;
        if (!wallet::ExtractDestination(scriptPubKey, dest)) {
            complete = false;
            continue;
        }

        if (!std::holds_alternative<wallet::CKeyID>(dest)) {
            complete = false;
            continue;
        }

        wallet::CKeyID keyId = std::get<wallet::CKeyID>(dest);

        auto keyIt = keyMap.find(keyId);
        if (keyIt == keyMap.end()) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"Key not found"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }

        // Sign
        wallet::CKey key;
        key.Set(keyIt->second.first.data(), keyIt->second.first.size(),
                keyIt->second.second.data(), keyIt->second.second.size());

        // Compute sighash (simplified - just hash the tx for now)
        DataStream ss;
        ss << mtx;
        auto hashBytes = crypto::Hash256(crypto::ByteSpan(ss.data(), ss.size()));
        uint256 sighash;
        std::copy(hashBytes.begin(), hashBytes.end(), sighash.begin());

        std::vector<uint8_t> sig;
        if (!key.Sign(sighash, sig)) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"Signing failed"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }

        // Create scriptSig: <sig> <pubkey>
        CScript scriptSig;
        scriptSig << sig << keyIt->second.second.GetVch();
        mtx.vin[i].scriptSig = std::vector<uint8_t>(scriptSig.begin(), scriptSig.end());
    }

    // Serialize result
    DataStream ss;
    ss << mtx;

    JSONObject result;
    result.emplace_back("hex", JSONValue{HexEncode(ss.data(), ss.size())});
    result.emplace_back("complete", JSONValue{complete});

    if (!errors.empty()) {
        result.emplace_back("errors", JSONValue{std::move(errors)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// sendrawtransaction
// ============================================================================

/**
 * Default maximum fee rate (INT/kvB).
 * Rejects transactions with fee rates > 0.1 INT/kvB (100 int/vB equivalent).
 * This protects against accidentally broadcasting with absurdly high fees.
 */
static constexpr double DEFAULT_MAX_RAW_TX_FEE_RATE = 0.1;  // INT/kvB

/**
 * Default maximum burn amount (INT).
 * Rejects transactions with unspendable outputs exceeding this value.
 * Protects against accidentally sending large amounts to OP_RETURN.
 */
static constexpr CAmount DEFAULT_MAX_BURN_AMOUNT = COIN / 100;  // 0.01 INT

JSONValue sendrawtransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing hex string");
    }

    // Parse maxfeerate parameter (int/vB)
    double maxFeeRate = DEFAULT_MAX_RAW_TX_FEE_RATE * COIN;  // Convert to int/kvB
    if (request.paramCount() >= 2 && !request.getParam(1).isNull()) {
        const auto& feeParam = request.getParam(1);
        if (feeParam.isDouble()) {
            maxFeeRate = feeParam.getDouble() * COIN;
        } else if (feeParam.isInt()) {
            maxFeeRate = static_cast<double>(feeParam.getInt()) * COIN;
        } else {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "maxfeerate must be a number");
        }
        if (maxFeeRate < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "maxfeerate cannot be negative");
        }
    }

    // Parse maxburnamount parameter (INT)
    CAmount maxBurnAmount = DEFAULT_MAX_BURN_AMOUNT;
    if (request.paramCount() >= 3 && !request.getParam(2).isNull()) {
        const auto& burnParam = request.getParam(2);
        if (burnParam.isDouble()) {
            maxBurnAmount = static_cast<CAmount>(burnParam.getDouble() * COIN);
        } else if (burnParam.isInt()) {
            maxBurnAmount = burnParam.getInt() * COIN;
        } else {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "maxburnamount must be a number");
        }
        if (maxBurnAmount < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "maxburnamount cannot be negative");
        }
    }

    auto txDataOpt = HexDecode(request.getParam(0).getString());
    if (!txDataOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid hex encoding");
    }
    const std::vector<uint8_t>& txData = *txDataOpt;

    CMutableTransaction mtx;
    try {
        DataStream ss(txData);
        ss >> mtx;
    } catch (const std::exception& e) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR, "Failed to decode transaction");
    }

    CTransactionRef tx = MakeTransactionRef(mtx);

    // Validate transaction
    if (tx->vin.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Transaction has no inputs");
    }

    if (tx->vout.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Transaction has no outputs");
    }

    // Check for unspendable (burn) outputs
    CAmount totalBurn = 0;
    for (const auto& out : tx->vout) {
        CScript script(out.scriptPubKey.begin(), out.scriptPubKey.end());
        if (script.IsUnspendable()) {
            totalBurn += out.nValue;
        }
    }
    if (totalBurn > maxBurnAmount) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Transaction has unspendable outputs totaling " +
            std::to_string(static_cast<double>(totalBurn) / COIN) +
            " INT, exceeding maxburnamount of " +
            std::to_string(static_cast<double>(maxBurnAmount) / COIN) + " INT");
    }

    // Check for duplicate in mempool
    if (g_mempool && g_mempool->Exists(tx->GetHash())) {
        throw JSONRPCError(RPCErrorCode::VERIFY_ALREADY_IN_CHAIN,
            "Transaction already in mempool");
    }

    // Add to mempool
    if (g_mempool) {
        // Calculate fee by looking up inputs from UTXO set or mempool
        CAmount inputValue = 0;
        CAmount outputValue = 0;

        // Sum outputs
        for (const auto& out : tx->vout) {
            outputValue += out.nValue;
        }

        // Look up input values from chainstate UTXO set
        if (g_chainman) {
            for (const auto& in : tx->vin) {
                auto coin = g_chainman->GetUTXOSet().GetCoin(in.prevout);
                if (coin) {
                    inputValue += coin->GetValue();
                }
                // Also check mempool for unconfirmed inputs
                else if (g_mempool) {
                    auto prevTx = g_mempool->Get(in.prevout.hash);
                    if (prevTx && in.prevout.n < prevTx->vout.size()) {
                        inputValue += prevTx->vout[in.prevout.n].nValue;
                    }
                }
            }
        }

        CAmount fee = (inputValue > outputValue) ? (inputValue - outputValue) : 0;

        // Check fee rate against maxfeerate
        size_t txSize = txData.size();
        if (txSize > 0 && fee > 0) {
            double feeRatePerKvB = (static_cast<double>(fee) * 1000.0) / static_cast<double>(txSize);
            if (feeRatePerKvB > maxFeeRate) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                    "Fee rate " + std::to_string(feeRatePerKvB / COIN) +
                    " INT/kvB exceeds maxfeerate " +
                    std::to_string(maxFeeRate / COIN) + " INT/kvB");
            }
        }

        uint32_t height = 0;
        if (g_chainman) {
            height = static_cast<uint32_t>(g_chainman->ActiveHeight());
        }

        if (!g_mempool->AddTx(tx, fee, height)) {
            throw JSONRPCError(RPCErrorCode::VERIFY_ERROR, "Transaction rejected");
        }
    }

    return JSONValue{tx->GetHash().ToString()};
}

// ============================================================================
// testmempoolaccept
// ============================================================================

/**
 * Decode a hex-encoded raw transaction into a CTransactionRef.
 *
 * @param[in]  hexStr   Hex-encoded raw transaction
 * @param[out] txRef    Decoded transaction reference
 * @param[out] error    Error string on failure
 * @return true if decoded successfully
 */
static bool DecodeRawTx(const std::string& hexStr, CTransactionRef& txRef, std::string& error)
{
    auto txDataOpt = HexDecode(hexStr);
    if (!txDataOpt) {
        error = "invalid-hex";
        return false;
    }

    CMutableTransaction mtx;
    try {
        DataStream ss(*txDataOpt);
        ss >> mtx;
    } catch (...) {
        error = "decode-failed";
        return false;
    }

    txRef = MakeTransactionRef(mtx);
    return true;
}

/**
 * Validate a single transaction for mempool acceptance (dry run).
 *
 * @param[in] tx  Transaction to validate
 * @return JSON object with txid, allowed, reject-reason, vsize, fees
 */
static JSONObject TestSingleTxAccept(const CTransactionRef& tx)
{
    JSONObject result;
    result.emplace_back("txid", JSONValue{tx->GetHash().ToString()});

    // Check if already in mempool
    if (g_mempool && g_mempool->Exists(tx->GetHash())) {
        result.emplace_back("allowed", JSONValue{false});
        result.emplace_back("reject-reason", JSONValue{"txn-already-in-mempool"});
        return result;
    }

    // Basic validation
    bool valid = !tx->vin.empty() && !tx->vout.empty();

    result.emplace_back("allowed", JSONValue{valid});
    if (!valid) {
        result.emplace_back("reject-reason", JSONValue{"invalid-tx"});
    } else {
        // Include vsize and fees info for accepted transactions
        size_t txSize = GetSerializeSize(*tx);
        result.emplace_back("vsize", JSONValue{static_cast<int64_t>(txSize)});

        // Calculate fee if possible
        if (g_chainman) {
            CAmount inputValue = 0;
            CAmount outputValue = 0;
            bool allInputsFound = true;

            for (const auto& out : tx->vout) {
                outputValue += out.nValue;
            }

            for (const auto& in : tx->vin) {
                auto coin = g_chainman->GetUTXOSet().GetCoin(in.prevout);
                if (coin) {
                    inputValue += coin->GetValue();
                } else if (g_mempool) {
                    auto prevTx = g_mempool->Get(in.prevout.hash);
                    if (prevTx && in.prevout.n < prevTx->vout.size()) {
                        inputValue += prevTx->vout[in.prevout.n].nValue;
                    } else {
                        allInputsFound = false;
                    }
                } else {
                    allInputsFound = false;
                }
            }

            if (allInputsFound && inputValue >= outputValue) {
                JSONObject fees;
                CAmount fee = inputValue - outputValue;
                fees.emplace_back("base", JSONValue{static_cast<double>(fee) / COIN});
                result.emplace_back("fees", JSONValue{std::move(fees)});
            }
        }
    }

    return result;
}

JSONValue testmempoolaccept(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing raw transactions array");
    }

    const auto& rawtxs = request.getParam(0).getArray();

    if (rawtxs.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Array must contain at least one raw transaction");
    }

    // Decode all transactions
    std::vector<CTransactionRef> txs;
    txs.reserve(rawtxs.size());

    for (const auto& rawtx : rawtxs) {
        if (!rawtx.isString()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Array element must be a hex string");
        }

        CTransactionRef txRef;
        std::string error;
        if (!DecodeRawTx(rawtx.getString(), txRef, error)) {
            // Return early with decode error
            JSONArray results;
            JSONObject result;
            result.emplace_back("txid", JSONValue{""});
            result.emplace_back("allowed", JSONValue{false});
            result.emplace_back("reject-reason", JSONValue{error});
            results.push_back(JSONValue{std::move(result)});
            return JSONValue{std::move(results)};
        }

        txs.push_back(std::move(txRef));
    }

    // For multiple transactions, validate as a package
    if (txs.size() > 1) {
        policy::PackageValidationState pkgState;
        policy::Package package(txs.begin(), txs.end());

        if (!policy::CheckPackage(package, pkgState)) {
            // Package-level validation failed
            JSONArray results;
            JSONObject result;
            result.emplace_back("package_msg", JSONValue{pkgState.GetRejectReason()});

            // Still return per-tx results
            for (const auto& tx : txs) {
                JSONObject txResult;
                txResult.emplace_back("txid", JSONValue{tx->GetHash().ToString()});
                txResult.emplace_back("allowed", JSONValue{false});
                txResult.emplace_back("reject-reason", JSONValue{"package-" + pkgState.GetRejectReason()});
                results.push_back(JSONValue{std::move(txResult)});
            }
            return JSONValue{std::move(results)};
        }
    }

    // Validate each transaction individually
    JSONArray results;
    for (const auto& tx : txs) {
        results.push_back(JSONValue{TestSingleTxAccept(tx)});
    }

    return JSONValue{std::move(results)};
}

// ============================================================================
// PSBT Commands (BIP-174 adapted for Dilithium signatures)
// ============================================================================

// Note: INTcoin PSBT differs from standard BIP-174:
// - Uses Dilithium5 signatures (4627 bytes) instead of ECDSA
// - Public keys are 2592 bytes instead of 33
// - No support for BIP32 derivation paths (Dilithium uses different HD scheme)

JSONValue createpsbt(const JSONRPCRequest& request)
{
    // PSBT format adapted for post-quantum signatures is under development
    // When implemented, this will create an unsigned PSBT from inputs/outputs
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development. "
        "Use createrawtransaction + signrawtransactionwithkey instead.");
}

JSONValue converttopsbt(const JSONRPCRequest& request)
{
    // Converts a fully signed transaction to PSBT format for analysis
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development. "
        "Use decoderawtransaction to analyze transactions.");
}

JSONValue decodepsbt(const JSONRPCRequest& request)
{
    // Decodes a PSBT to JSON for inspection
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development.");
}

JSONValue analyzepsbt(const JSONRPCRequest& request)
{
    // Analyzes a PSBT to determine signing requirements
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development.");
}

JSONValue finalizepsbt(const JSONRPCRequest& request)
{
    // Finalizes a signed PSBT into a complete transaction
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development. "
        "Use signrawtransactionwithkey to sign transactions.");
}

JSONValue combinepsbt(const JSONRPCRequest& request)
{
    // Combines multiple PSBTs into one
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development.");
}

JSONValue joinpsbts(const JSONRPCRequest& request)
{
    // Joins multiple PSBTs (for CoinJoin-style transactions)
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development.");
}

JSONValue utxoupdatepsbt(const JSONRPCRequest& request)
{
    // Updates a PSBT with UTXO information from the wallet/chain
    throw JSONRPCError(RPCErrorCode::MISC_ERROR,
        "PSBT support for Dilithium signatures is under development. "
        "Wallet integration required for automatic UTXO lookup.");
}

// ============================================================================
// Additional Raw Transaction Commands
// ============================================================================

// Forward declaration for wallet context

JSONValue combinerawtransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "hexstrings (array of hex) required");
    }

    const auto& txArray = request.getParam(0).getArray();
    if (txArray.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Array must contain at least one transaction");
    }

    // Decode and merge transactions
    // They must be spending the same inputs and creating the same outputs
    std::vector<CMutableTransaction> txs;

    for (size_t i = 0; i < txArray.size(); i++) {
        if (!txArray[i].isString()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Array elements must be hex strings");
        }

        auto hexOpt = HexDecode(txArray[i].getString());
        if (!hexOpt) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Invalid hex at index " + std::to_string(i));
        }

        CMutableTransaction mtx;
        DataStream ss(*hexOpt);
        try {
            ss >> mtx;
        } catch (const std::exception& e) {
            throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
                "Failed to decode transaction at index " + std::to_string(i));
        }

        if (i > 0) {
            // Verify same structure
            if (mtx.vin.size() != txs[0].vin.size() || mtx.vout.size() != txs[0].vout.size()) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                    "Transaction at index " + std::to_string(i) + " has different structure");
            }
        }
        txs.push_back(std::move(mtx));
    }

    // Combine signatures from all transactions
    CMutableTransaction result = txs[0];
    for (size_t i = 0; i < result.vin.size(); i++) {
        // Take the longest/most complete scriptSig from any transaction
        for (const auto& tx : txs) {
            if (tx.vin[i].scriptSig.size() > result.vin[i].scriptSig.size()) {
                result.vin[i].scriptSig = tx.vin[i].scriptSig;
            }
        }
    }

    // Serialize result
    DataStream ss;
    ss << result;
    return JSONValue{HexEncode(ss.data(), ss.size())};
}

JSONValue fundrawtransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "hexstring (transaction hex) required");
    }

    auto* walletCtx = rpc::GetWalletContext();
    if (!walletCtx || !walletCtx->manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not available");
    }

    // Decode the transaction
    auto hexOpt = HexDecode(request.getParam(0).getString());
    if (!hexOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid transaction hex");
    }

    CMutableTransaction mtx;
    DataStream ss(*hexOpt);
    try {
        ss >> mtx;
    } catch (const std::exception& e) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR, "Failed to decode transaction");
    }

    // Get current chain height
    int chainHeight = 0;
    if (g_chainman) {
        chainHeight = g_chainman->ActiveHeight();
    }

    // Calculate how much we need to fund
    CAmount outputTotal = 0;
    for (const auto& out : mtx.vout) {
        outputTotal += out.nValue;
    }

    // Estimate fee (use current size + estimated input size)
    CAmount feeRate = DEFAULT_FEE_PER_KB;
    size_t estimatedSize = GetSerializeSize(mtx) + 5000;  // Add space for inputs
    CAmount estimatedFee = (estimatedSize * feeRate) / 1000;

    CAmount needed = outputTotal + estimatedFee;

    // Get available UTXOs
    auto utxos = walletCtx->manager->ListUnspent(chainHeight);

    // Sort by value (largest first for fewer inputs)
    std::sort(utxos.begin(), utxos.end(), [](const wallet::UTXOInfo& a, const wallet::UTXOInfo& b) {
        return a.amount > b.amount;
    });

    // Select UTXOs
    CAmount inputTotal = 0;

    for (const auto& utxo : utxos) {
        if (utxo.locked) continue;  // Skip locked coins

        CTxIn vin;
        vin.prevout = utxo.outpoint;
        vin.nSequence = CTxIn::SEQUENCE_FINAL;
        mtx.vin.push_back(vin);

        inputTotal += utxo.amount;

        if (inputTotal >= needed) {
            break;
        }
    }

    if (inputTotal < needed) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS,
            "Insufficient funds. Have: " + std::to_string(inputTotal) +
            ", need: " + std::to_string(needed));
    }

    // Add change output if needed
    CAmount change = inputTotal - outputTotal - estimatedFee;
    int changePos = -1;
    if (change > 1000) {  // Minimum change to avoid dust
        std::string changeAddr = walletCtx->manager->GetNewChangeAddress();
        CTxOut changeOut;
        changeOut.nValue = change;
        // Set scriptPubKey for change address
        uint160 hash;
        bool isPubkeyHash;
        if (DecodeHash160(changeAddr, hash, isPubkeyHash)) {
            wallet::CTxDestination dest;
            if (isPubkeyHash) {
                dest = wallet::CKeyID(hash);
            } else {
                dest = wallet::CScriptID(hash);
            }
            changeOut.scriptPubKey = wallet::GetScriptForDestination(dest);
        }
        changePos = static_cast<int>(mtx.vout.size());
        mtx.vout.push_back(changeOut);
    }

    // Serialize
    DataStream outSs;
    outSs << mtx;

    JSONObject result;
    result.emplace_back("hex", JSONValue{HexEncode(outSs.data(), outSs.size())});
    result.emplace_back("fee", JSONValue{static_cast<double>(estimatedFee) / COIN});
    result.emplace_back("changepos", JSONValue{static_cast<int64_t>(changePos)});

    return JSONValue{std::move(result)};
}

JSONValue signrawtransactionwithwallet(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "hexstring (transaction hex) required");
    }

    auto* walletCtx = rpc::GetWalletContext();
    if (!walletCtx || !walletCtx->manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not available");
    }

    // Check if wallet is locked
    if (walletCtx->manager->IsLocked()) {
        throw JSONRPCError(RPCErrorCode::WALLET_UNLOCK_NEEDED,
            "Wallet is locked. Use walletpassphrase to unlock.");
    }

    // Decode the transaction
    auto hexOpt = HexDecode(request.getParam(0).getString());
    if (!hexOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid transaction hex");
    }

    CMutableTransaction mtx;
    DataStream ss(*hexOpt);
    try {
        ss >> mtx;
    } catch (const std::exception& e) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR, "Failed to decode transaction");
    }

    // Sign each input
    bool complete = true;
    JSONArray errors;

    for (size_t i = 0; i < mtx.vin.size(); i++) {
        const auto& input = mtx.vin[i];

        // Skip already signed inputs
        if (!input.scriptSig.empty()) {
            continue;
        }

        // Look up the UTXO to get the scriptPubKey
        CScript scriptPubKey;

        // Try to find in wallet transactions
        auto wtxOpt = walletCtx->manager->GetWalletTx(input.prevout.hash);
        if (wtxOpt && input.prevout.n < wtxOpt->tx->vout.size()) {
            const auto& prevOut = wtxOpt->tx->vout[input.prevout.n];
            scriptPubKey = CScript(prevOut.scriptPubKey.begin(), prevOut.scriptPubKey.end());
        } else {
            // Try UTXO set
            if (g_chainman) {
                auto coin = g_chainman->GetUTXOSet().GetCoin(input.prevout);
                if (coin) {
                    scriptPubKey = CScript(coin->out.scriptPubKey.begin(), coin->out.scriptPubKey.end());
                }
            }
        }

        if (scriptPubKey.empty()) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"Unable to find UTXO"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }

        // Extract destination and find key
        wallet::CTxDestination dest;
        if (!wallet::ExtractDestination(scriptPubKey, dest)) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"Unable to extract destination"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }

        // Get key from wallet - dest must be a CKeyID
        if (!std::holds_alternative<wallet::CKeyID>(dest)) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"Only P2PKH outputs supported"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }
        const auto& keyId = std::get<wallet::CKeyID>(dest);
        auto keyOpt = walletCtx->manager->GetKey(keyId);
        if (!keyOpt) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"No private key available"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }
        wallet::CKey key = std::move(*keyOpt);

        // Compute sighash (simplified - hash the transaction)
        DataStream sigss;
        sigss << mtx;
        auto hashBytes = crypto::Hash256(crypto::ByteSpan(sigss.data(), sigss.size()));
        uint256 sighash;
        std::copy(hashBytes.begin(), hashBytes.end(), sighash.begin());

        // Sign
        std::vector<uint8_t> sig;
        if (!key.Sign(sighash, sig)) {
            complete = false;
            JSONObject error;
            error.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
            error.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
            error.emplace_back("error", JSONValue{"Signing failed"});
            errors.push_back(JSONValue{std::move(error)});
            continue;
        }

        // Create scriptSig: <sig> <pubkey>
        CScript scriptSig;
        scriptSig << sig << key.GetPubKey().GetVch();
        mtx.vin[i].scriptSig = std::vector<uint8_t>(scriptSig.begin(), scriptSig.end());
    }

    // Serialize result
    DataStream outSs;
    outSs << mtx;

    JSONObject result;
    result.emplace_back("hex", JSONValue{HexEncode(outSs.data(), outSs.size())});
    result.emplace_back("complete", JSONValue{complete});

    if (!errors.empty()) {
        result.emplace_back("errors", JSONValue{std::move(errors)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// Registration
// ============================================================================

/**
 * Register raw transaction RPC commands with the server.
 * Commands include: getrawtransaction, decoderawtransaction, decodescript,
 * createrawtransaction, signrawtransactionwithkey, sendrawtransaction,
 * combinerawtransaction, fundrawtransaction, signrawtransactionwithwallet.
 */
void RegisterRawTransactionRPCCommands(RPCServer& server)  // lgtm[cpp/poorly-documented-function]
{
    std::vector<RPCCommand> commands = {
        {
            "getrawtransaction",
            RPCCategory::RAWTRANSACTIONS,
            "Get raw transaction data.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID"},
                {"verbose", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Return JSON", "false"},
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::OPT, "Block to search"},
            },
            {RPCResult::Type::ANY, "transaction data"},
            {"getrawtransaction \"txid\"", "getrawtransaction \"txid\" true"},
            getrawtransaction
        },
        {
            "decoderawtransaction",
            RPCCategory::RAWTRANSACTIONS,
            "Decode a raw transaction hex.",
            {{"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Raw transaction hex"}},
            {RPCResult::Type::OBJ, "decoded transaction"},
            {"decoderawtransaction \"hex\""},
            decoderawtransaction
        },
        {
            "decodescript",
            RPCCategory::RAWTRANSACTIONS,
            "Decode a script hex.",
            {{"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Script hex"}},
            {RPCResult::Type::OBJ, "decoded script"},
            {"decodescript \"hex\""},
            decodescript
        },
        {
            "createrawtransaction",
            RPCCategory::RAWTRANSACTIONS,
            "Create a raw transaction.",
            {
                {"inputs", RPCArg::Type::ARR, RPCArg::Flags::NONE, "[{\"txid\":\"id\",\"vout\":n}, ...]"},
                {"outputs", RPCArg::Type::OBJ, RPCArg::Flags::NONE, "{\"address\": amount, ...}"},
                {"locktime", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Lock time", "0"},
            },
            {RPCResult::Type::STR_HEX, "transaction hex"},
            {"createrawtransaction \"[{...}]\" \"{...}\""},
            createrawtransaction
        },
        {
            "signrawtransactionwithkey",
            RPCCategory::RAWTRANSACTIONS,
            "Sign a raw transaction with provided keys.",
            {
                {"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Raw transaction hex"},
                {"privkeys", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Private keys (sk_hex:pk_hex)"},
                {"prevtxs", RPCArg::Type::ARR, RPCArg::Flags::OPT, "Previous outputs"},
            },
            {RPCResult::Type::OBJ, "{hex, complete}"},
            {"signrawtransactionwithkey \"hex\" \"[...]\""},
            signrawtransactionwithkey
        },
        {
            "sendrawtransaction",
            RPCCategory::RAWTRANSACTIONS,
            "Submit a raw transaction to the network. "
            "Protects against accidental high-fee or burn transactions.",
            {
                {"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE,
                    "Raw transaction hex"},
                {"maxfeerate", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                    "Reject transactions exceeding this fee rate (INT/kvB). "
                    "Set to 0 to disable.", "0.10"},
                {"maxburnamount", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT,
                    "Reject transactions with unspendable (OP_RETURN) outputs "
                    "exceeding this amount (INT). Set to 0 to disable.", "0.01"},
            },
            {RPCResult::Type::STR_HEX, "txid"},
            {"sendrawtransaction \"hex\"",
             "sendrawtransaction \"hex\" 0.1 0.01"},
            sendrawtransaction
        },
        {
            "testmempoolaccept",
            RPCCategory::RAWTRANSACTIONS,
            "Test if raw transactions would be accepted.",
            {
                {"rawtxs", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Raw transaction hexes"},
                {"maxfeerate", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Max fee rate"},
            },
            {RPCResult::Type::ARR, "test results"},
            {"testmempoolaccept \"[...]\""},
            testmempoolaccept
        },
        {
            "createpsbt",
            RPCCategory::RAWTRANSACTIONS,
            "Create an unsigned PSBT (BIP-174) from inputs/outputs.",
            {
                {"inputs", RPCArg::Type::ARR, RPCArg::Flags::NONE, "[{\"txid\":\"id\",\"vout\":n}, ...]"},
                {"outputs", RPCArg::Type::ARR, RPCArg::Flags::NONE, "[{\"address\": amount}, ...]"},
                {"locktime", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Lock time", "0"},
                {"replaceable", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Allow RBF", "true"},
            },
            {RPCResult::Type::STR, "base64-encoded PSBT"},
            {"createpsbt \"[{...}]\" \"[{...}]\""},
            createpsbt
        },
        {
            "converttopsbt",
            RPCCategory::RAWTRANSACTIONS,
            "Convert a signed or unsigned raw transaction to PSBT format.",
            {
                {"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Raw transaction hex"},
                {"permitsigdata", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Keep existing signatures", "false"},
            },
            {RPCResult::Type::STR, "base64-encoded PSBT"},
            {"converttopsbt \"hex\""},
            converttopsbt
        },
        {
            "decodepsbt",
            RPCCategory::RAWTRANSACTIONS,
            "Decode a PSBT to JSON for inspection.",
            {{"psbt", RPCArg::Type::STR, RPCArg::Flags::NONE, "Base64-encoded PSBT"}},
            {RPCResult::Type::OBJ, "decoded PSBT"},
            {"decodepsbt \"psbt\""},
            decodepsbt
        },
        {
            "analyzepsbt",
            RPCCategory::RAWTRANSACTIONS,
            "Analyze a PSBT to determine what actions are needed to complete it.",
            {{"psbt", RPCArg::Type::STR, RPCArg::Flags::NONE, "Base64-encoded PSBT"}},
            {RPCResult::Type::OBJ, "analysis result"},
            {"analyzepsbt \"psbt\""},
            analyzepsbt
        },
        {
            "finalizepsbt",
            RPCCategory::RAWTRANSACTIONS,
            "Finalize a signed PSBT into a network-serializable transaction.",
            {
                {"psbt", RPCArg::Type::STR, RPCArg::Flags::NONE, "Base64-encoded PSBT"},
                {"extract", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Extract final tx hex", "true"},
            },
            {RPCResult::Type::OBJ, "{psbt, hex, complete}"},
            {"finalizepsbt \"psbt\""},
            finalizepsbt
        },
        {
            "combinepsbt",
            RPCCategory::RAWTRANSACTIONS,
            "Combine multiple PSBTs into one.",
            {{"psbts", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Base64-encoded PSBTs to combine"}},
            {RPCResult::Type::STR, "combined base64-encoded PSBT"},
            {"combinepsbt \"[...]\""},
            combinepsbt
        },
        {
            "joinpsbts",
            RPCCategory::RAWTRANSACTIONS,
            "Join multiple PSBTs into a single transaction (for CoinJoin).",
            {{"psbts", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Base64-encoded PSBTs to join"}},
            {RPCResult::Type::STR, "joined base64-encoded PSBT"},
            {"joinpsbts \"[...]\""},
            joinpsbts
        },
        {
            "utxoupdatepsbt",
            RPCCategory::RAWTRANSACTIONS,
            "Update a PSBT with UTXO information from wallet or chain.",
            {
                {"psbt", RPCArg::Type::STR, RPCArg::Flags::NONE, "Base64-encoded PSBT"},
                {"descriptors", RPCArg::Type::ARR, RPCArg::Flags::OPT, "Output descriptors"},
            },
            {RPCResult::Type::STR, "updated base64-encoded PSBT"},
            {"utxoupdatepsbt \"psbt\""},
            utxoupdatepsbt
        },
        {
            "combinerawtransaction",
            RPCCategory::RAWTRANSACTIONS,
            "Combine multiple partially signed transactions into one.",
            {{"txs", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Array of hex-encoded raw transactions"}},
            {RPCResult::Type::STR_HEX, "combined transaction hex"},
            {"combinerawtransaction \"[\\\"hex1\\\", \\\"hex2\\\"]\""},
            combinerawtransaction
        },
        {
            "fundrawtransaction",
            RPCCategory::RAWTRANSACTIONS,
            "Add inputs to a raw transaction to meet its output value.",
            {
                {"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Raw transaction hex"},
                {"options", RPCArg::Type::OBJ, RPCArg::Flags::OPT, "Funding options"},
            },
            {RPCResult::Type::OBJ, "{hex, fee, changepos}"},
            {"fundrawtransaction \"hex\"", "fundrawtransaction \"hex\" {\"changeAddress\":\"addr\"}"},
            fundrawtransaction
        },
        {
            "signrawtransactionwithwallet",
            RPCCategory::RAWTRANSACTIONS,
            "Sign a raw transaction with wallet keys.",
            {
                {"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Raw transaction hex"},
                {"prevtxs", RPCArg::Type::ARR, RPCArg::Flags::OPT, "Previous outputs"},
                {"sighashtype", RPCArg::Type::STR, RPCArg::Flags::OPT, "Signature hash type", "ALL"},
            },
            {RPCResult::Type::OBJ, "{hex, complete, errors}"},
            {"signrawtransactionwithwallet \"hex\""},
            signrawtransactionwithwallet
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
