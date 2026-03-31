// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/blockchain.h>

#include <blockfilter/blockfilterindex.h>
#include <consensus/amount.h>
#include <consensus/fork.h>
#include <consensus/params.h>
#include <consensus/validation.h>
#include <net/params.h>
#include <node/node.h>
#include <pow/difficulty.h>
#include <script/script.h>
#include <storage/addrindex.h>
#include <storage/blockstore.h>
#include <storage/utxo.h>
#include <util/logging.h>
#include <util/serialize.h>
#include <util/strencodings.h>
#include <wallet/wallet.h>
#include <wallet/walletmanager.h>

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <set>
#include <sstream>
#include <thread>

namespace rpc {

// Global chain state manager pointer (set during init)
// Note: Not static so it can be accessed by rawtransaction.cpp via extern
storage::ChainStateManager* g_chainman = nullptr;

// Global node pointer for block invalidation/reconsideration
static node::Node* g_node = nullptr;

void SetChainStateManager(storage::ChainStateManager* chainman)
{
    g_chainman = chainman;
}

// Sets the global node pointer for RPC operations.
// Note: The node object must outlive all RPC calls (typically program lifetime).
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
void SetNode(node::Node* n)
{
    g_node = n; // lgtm [cpp/stack-address-escape]
}

static node::Node& GetNode()
{
    if (!g_node) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Node not initialized");
    }
    return *g_node;
}

static storage::ChainStateManager& GetChainman()
{
    if (!g_chainman) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Chain state not initialized");
    }
    return *g_chainman;
}

// ============================================================================
// getblockchaininfo
// ============================================================================

JSONValue getblockchaininfo(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();
    const auto* tip = chainman.ActiveTip();

    JSONObject result;
    result.emplace_back("chain", JSONValue{net::GetChainParams(net::GetSelectedChain()).networkName});
    result.emplace_back("blocks", JSONValue{chainman.ActiveHeight()});
    result.emplace_back("headers", JSONValue{chainman.ActiveHeight()});

    if (tip) {
        result.emplace_back("bestblockhash", JSONValue{tip->GetBlockHash().ToString()});
        result.emplace_back("difficulty", JSONValue{mining::GetDifficulty(tip->nBits)});
        result.emplace_back("time", JSONValue{tip->GetBlockTime()});
        result.emplace_back("mediantime", JSONValue{tip->GetMedianTimePast()});
        result.emplace_back("chainwork", JSONValue{tip->nChainWork});
    } else {
        result.emplace_back("bestblockhash", JSONValue{""});
        result.emplace_back("difficulty", JSONValue{0.0});
        result.emplace_back("time", JSONValue{0});
        result.emplace_back("mediantime", JSONValue{0});
        result.emplace_back("chainwork", JSONValue{0});
    }

    result.emplace_back("verificationprogress", JSONValue{1.0});
    result.emplace_back("initialblockdownload", JSONValue{false});
    result.emplace_back("pruned", JSONValue{false});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getbestblockhash
// ============================================================================

JSONValue getbestblockhash(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();
    const auto* tip = chainman.ActiveTip();

    if (!tip) {
        return JSONValue{""};
    }

    return JSONValue{tip->GetBlockHash().ToString()};
}

// ============================================================================
// getblockcount
// ============================================================================

JSONValue getblockcount(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();
    return JSONValue{static_cast<int64_t>(chainman.ActiveHeight())};
}

// ============================================================================
// getblockhash
// ============================================================================

JSONValue getblockhash(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblockhash",
        "Entering getblockhash");

    if (request.paramCount() < 1 || !request.getParam(0).isInt()) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblockhash",
            "Invalid params: param_count=" + std::to_string(request.paramCount()));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing or invalid height parameter");
    }

    int64_t height = request.getParam(0).getInt();

    auto& chainman = GetChainman();

    if (height < 0 || height > chainman.ActiveHeight()) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblockhash",
            "Height out of range: requested=" + std::to_string(height) +
            " chain_height=" + std::to_string(chainman.ActiveHeight()));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Block height out of range");
    }

    const auto* pindex = chainman.ActiveChain()[static_cast<int32_t>(height)];
    if (!pindex) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblockhash",
            "Block index not found at height=" + std::to_string(height));
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Block not found at height");
    }

    return JSONValue{pindex->GetBlockHash().ToString()};
}

// ============================================================================
// getblock
// ============================================================================

static JSONValue BlockToJSON(const CBlock& block, const storage::CBlockIndex* pindex, int verbosity)
{
    if (verbosity == 0) {
        // Return raw hex
        DataStream ss;
        ss << block;
        std::ostringstream hex;
        for (uint8_t byte : ss) {
            hex << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(byte);
        }
        return JSONValue{hex.str()};
    }

    JSONObject result;
    result.emplace_back("hash", JSONValue{block.GetHash().ToString()});

    // Calculate confirmations: tip_height - block_height + 1
    int confirmations = 1;
    if (pindex) {
        auto& chainman = GetChainman();
        int tipHeight = chainman.ActiveHeight();
        confirmations = tipHeight - pindex->nHeight + 1;
        if (confirmations < 1) confirmations = 1;
    }
    result.emplace_back("confirmations", JSONValue{confirmations});

    // Calculate serialized block size
    size_t blockSize = GetSerializeSize(block);
    result.emplace_back("size", JSONValue{static_cast<int64_t>(blockSize)});

    result.emplace_back("height", JSONValue{pindex ? pindex->nHeight : 0});
    result.emplace_back("version", JSONValue{block.nVersion});
    result.emplace_back("versionHex", JSONValue{""});
    result.emplace_back("merkleroot", JSONValue{block.hashMerkleRoot.ToString()});

    // Transactions
    JSONArray txs;
    for (const auto& tx : block.vtx) {
        if (verbosity >= 2) {
            // Full transaction details
            JSONObject txObj;
            txObj.emplace_back("txid", JSONValue{tx->GetHash().ToString()});
            txObj.emplace_back("version", JSONValue{tx->nVersion});
            txObj.emplace_back("locktime", JSONValue{static_cast<int64_t>(tx->nLockTime)});

            // Inputs
            JSONArray vins;
            for (const auto& input : tx->vin) {
                JSONObject vinObj;
                if (tx->IsCoinBase()) {
                    vinObj.emplace_back("coinbase", JSONValue{"..."});
                } else {
                    vinObj.emplace_back("txid", JSONValue{input.prevout.hash.ToString()});
                    vinObj.emplace_back("vout", JSONValue{static_cast<int64_t>(input.prevout.n)});
                }
                vinObj.emplace_back("sequence", JSONValue{static_cast<int64_t>(input.nSequence)});
                vins.push_back(JSONValue{std::move(vinObj)});
            }
            txObj.emplace_back("vin", JSONValue{std::move(vins)});

            // Outputs
            JSONArray vouts;
            for (size_t i = 0; i < tx->vout.size(); ++i) {
                const auto& output = tx->vout[i];
                JSONObject voutObj;
                voutObj.emplace_back("value", JSONValue{static_cast<double>(output.nValue) / COIN});
                voutObj.emplace_back("n", JSONValue{static_cast<int64_t>(i)});
                vouts.push_back(JSONValue{std::move(voutObj)});
            }
            txObj.emplace_back("vout", JSONValue{std::move(vouts)});

            txs.push_back(JSONValue{std::move(txObj)});
        } else {
            txs.push_back(JSONValue{tx->GetHash().ToString()});
        }
    }
    result.emplace_back("tx", JSONValue{std::move(txs)});

    result.emplace_back("time", JSONValue{static_cast<int64_t>(block.nTime)});
    result.emplace_back("mediantime", JSONValue{pindex ? pindex->GetMedianTimePast() : 0});
    result.emplace_back("nonce", JSONValue{static_cast<int64_t>(block.nNonce)});

    // Format nBits as 8-character hex string
    std::ostringstream bitsHex;
    bitsHex << std::hex << std::setw(8) << std::setfill('0') << block.nBits;
    result.emplace_back("bits", JSONValue{bitsHex.str()});

    // Calculate difficulty from nBits
    result.emplace_back("difficulty", JSONValue{mining::GetDifficulty(block.nBits)});

    result.emplace_back("chainwork", JSONValue{pindex ? pindex->nChainWork : 0});
    result.emplace_back("nTx", JSONValue{static_cast<int64_t>(block.vtx.size())});

    if (pindex && pindex->pprev) {
        result.emplace_back("previousblockhash", JSONValue{pindex->pprev->GetBlockHash().ToString()});
    }

    return JSONValue{std::move(result)};
}

JSONValue getblock(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblock",
        "Entering getblock");

    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblock",
            "Invalid params: param_count=" + std::to_string(request.paramCount()));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing or invalid blockhash parameter");
    }

    std::string hashStr = request.getParam(0).getString();
    uint256 hash;
    hash.SetHex(hashStr);

    int verbosity = 1;
    if (request.paramCount() >= 2) {
        if (request.getParam(1).isBool()) {
            verbosity = request.getParam(1).getBool() ? 1 : 0;
        } else if (request.getParam(1).isInt()) {
            verbosity = static_cast<int>(request.getParam(1).getInt());
        }
    }

    logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblock",
        "Looking up block: hash=" + hashStr + " verbosity=" + std::to_string(verbosity));

    auto& chainman = GetChainman();
    const auto* pindex = chainman.GetBlockIndex(hash);

    if (!pindex) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblock",
            "Block index not found: hash=" + hashStr);
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Block not found");
    }

    CBlock block;
    auto location = pindex->location;
    if (!chainman.GetBlockStore().ReadBlock(location, block)) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:getblock",
            "Block not found on disk: hash=" + hashStr + " height=" + std::to_string(pindex->nHeight));
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Block not found on disk");
    }

    return BlockToJSON(block, pindex, verbosity);
}

// ============================================================================
// getblockheader
// ============================================================================

JSONValue getblockheader(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing or invalid blockhash parameter");
    }

    std::string hashStr = request.getParam(0).getString();
    uint256 hash;
    hash.SetHex(hashStr);

    bool verbose = true;
    if (request.paramCount() >= 2 && request.getParam(1).isBool()) {
        verbose = request.getParam(1).getBool();
    }

    auto& chainman = GetChainman();
    const auto* pindex = chainman.GetBlockIndex(hash);

    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Block not found");
    }

    if (!verbose) {
        // Return raw hex
        CBlockHeader header = pindex->GetBlockHeader();
        DataStream ss;
        ss << header;
        std::ostringstream hex;
        for (uint8_t byte : ss) {
            hex << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(byte);
        }
        return JSONValue{hex.str()};
    }

    JSONObject result;
    result.emplace_back("hash", JSONValue{pindex->GetBlockHash().ToString()});
    result.emplace_back("confirmations", JSONValue{1});
    result.emplace_back("height", JSONValue{pindex->nHeight});
    result.emplace_back("version", JSONValue{pindex->nVersion});
    result.emplace_back("merkleroot", JSONValue{pindex->hashMerkleRoot.ToString()});
    result.emplace_back("time", JSONValue{pindex->GetBlockTime()});
    result.emplace_back("mediantime", JSONValue{pindex->GetMedianTimePast()});
    result.emplace_back("nonce", JSONValue{static_cast<int64_t>(pindex->nNonce)});
    result.emplace_back("bits", JSONValue{static_cast<int64_t>(pindex->nBits)});
    result.emplace_back("difficulty", JSONValue{1.0});
    result.emplace_back("chainwork", JSONValue{pindex->nChainWork});
    result.emplace_back("nTx", JSONValue{0});

    if (pindex->pprev) {
        result.emplace_back("previousblockhash", JSONValue{pindex->pprev->GetBlockHash().ToString()});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getchaintips
// ============================================================================

JSONValue getchaintips(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();

    // Find chain tips (blocks with no children)
    std::set<const storage::CBlockIndex*> setTips;
    std::set<const storage::CBlockIndex*> setOrphans;
    std::set<const storage::CBlockIndex*> setPrevs;

    for (const auto* pindex : chainman.GetAllBlockIndexes()) {
        if (!pindex->pprev) {
            setTips.insert(pindex);  // Genesis
        }
        setPrevs.insert(pindex->pprev);
    }

    for (const auto* pindex : chainman.GetAllBlockIndexes()) {
        if (setPrevs.count(pindex) == 0) {
            setTips.insert(pindex);
        }
    }

    JSONArray result;
    for (const auto* pindex : setTips) {
        JSONObject tip;
        tip.emplace_back("height", JSONValue{pindex->nHeight});
        tip.emplace_back("hash", JSONValue{pindex->GetBlockHash().ToString()});

        // Determine status
        std::string status;
        if (chainman.ActiveChain().Contains(pindex)) {
            status = "active";
        } else if (pindex->IsValid(storage::BlockStatus::VALID_SCRIPTS)) {
            status = "valid-fork";
        } else if (pindex->IsValid(storage::BlockStatus::VALID_TREE)) {
            status = "valid-headers";
        } else {
            status = "headers-only";
        }
        tip.emplace_back("status", JSONValue{status});

        result.push_back(JSONValue{std::move(tip)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getdifficulty
// ============================================================================

JSONValue getdifficulty(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();
    const auto* tip = chainman.ActiveTip();

    if (!tip) {
        return JSONValue{0.0};
    }

    return JSONValue{mining::GetDifficulty(tip->nBits)};
}

// ============================================================================
// gettxout
// ============================================================================

JSONValue gettxout(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:gettxout",
        "Entering gettxout");

    if (request.paramCount() < 2) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:gettxout",
            "Invalid params: param_count=" + std::to_string(request.paramCount()));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid and/or n parameters");
    }

    if (!request.getParam(0).isString()) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:gettxout",
            "Invalid txid parameter type");
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid txid");
    }

    std::string txidStr = request.getParam(0).getString();
    uint256 txid;
    txid.SetHex(txidStr);

    if (!request.getParam(1).isInt()) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:gettxout",
            "Invalid vout parameter type");
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid vout index");
    }
    uint32_t n = static_cast<uint32_t>(request.getParam(1).getInt());

    logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:gettxout",
        "Looking up UTXO: txid=" + txidStr + " n=" + std::to_string(n));

    auto& chainman = GetChainman();
    COutPoint outpoint(txid, n);

    auto coin = chainman.GetUTXOSet().GetCoin(outpoint);
    if (!coin) {
        logging::GetLogger().Debug(logging::Category::RPC, "blockchain.cpp:gettxout",
            "UTXO not found: txid=" + txidStr + " n=" + std::to_string(n));
        return JSONValue{nullptr};
    }

    JSONObject result;
    result.emplace_back("bestblock", JSONValue{chainman.GetUTXOSet().GetBestBlock().ToString()});
    result.emplace_back("confirmations", JSONValue{chainman.ActiveHeight() - coin->nHeight + 1});
    result.emplace_back("value", JSONValue{static_cast<double>(coin->GetValue()) / COIN});
    result.emplace_back("coinbase", JSONValue{coin->fCoinBase});

    return JSONValue{std::move(result)};
}

// ============================================================================
// gettxoutsetinfo
// ============================================================================

JSONValue gettxoutsetinfo(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();
    auto stats = chainman.GetUTXOSet().GetStats();

    JSONObject result;
    result.emplace_back("height", JSONValue{chainman.ActiveHeight()});
    result.emplace_back("bestblock", JSONValue{chainman.GetUTXOSet().GetBestBlock().ToString()});
    result.emplace_back("txouts", JSONValue{static_cast<int64_t>(stats.nCoins)});
    result.emplace_back("transactions", JSONValue{static_cast<int64_t>(stats.nTransactions)});
    result.emplace_back("bogosize", JSONValue{static_cast<int64_t>(stats.nBogoSize)});
    result.emplace_back("hash_serialized_2", JSONValue{stats.hashSerialized.ToString()});
    result.emplace_back("total_amount", JSONValue{static_cast<double>(stats.nTotalAmount) / COIN});

    return JSONValue{std::move(result)};
}

// ============================================================================
// verifychain
// ============================================================================

// Security: Bounds for verifychain parameters
static constexpr int MAX_CHECK_LEVEL = 4;
static constexpr int MAX_CHECK_DEPTH = 100000;  // Prevent excessive verification time

JSONValue verifychain(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();

    int checkLevel = 3;
    int checkDepth = 6;

    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        checkLevel = static_cast<int>(request.getParam(0).getInt());
        // Security: Validate checkLevel bounds
        if (checkLevel < 0 || checkLevel > MAX_CHECK_LEVEL) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "checklevel must be between 0 and " + std::to_string(MAX_CHECK_LEVEL));
        }
    }
    if (request.paramCount() >= 2 && request.getParam(1).isInt()) {
        checkDepth = static_cast<int>(request.getParam(1).getInt());
        // Security: Validate checkDepth bounds
        if (checkDepth < 0 || checkDepth > MAX_CHECK_DEPTH) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "nblocks must be between 0 and " + std::to_string(MAX_CHECK_DEPTH));
        }
    }

    // Get current tip
    const auto* pindex = chainman.ActiveTip();
    if (!pindex) {
        return JSONValue{true};  // Empty chain is valid
    }

    // Verify blocks from tip going back checkDepth blocks
    int nGoodBlocks = 0;
    int nBlocks = 0;

    while (pindex && nBlocks < checkDepth) {
        // Level 0: Just check block exists and is connected
        // Note: checkLevel is clamped to [0, MAX_CHECK_LEVEL] above, so always >= 0
        if (pindex->pprev && pindex->nHeight > 0) {
            // Verify the chain is connected (previous pointer valid)
            if (pindex->pprev->nHeight != pindex->nHeight - 1) {
                return JSONValue{false};
            }
        }

        // Level 1: Check header validity
        if (checkLevel >= 1) {
            // Verify timestamp is reasonable
            if (pindex->GetBlockTime() > std::time(nullptr) + 2 * 60 * 60) {
                return JSONValue{false};  // Block from future
            }
        }

        // Level 2: Verify PoW (check nBits)
        if (checkLevel >= 2) {
            if (pindex->nBits == 0) {
                return JSONValue{false};
            }
        }

        // Level 3+: Full block verification would require reading blocks from disk
        // For now, levels 3+ just verify header chain integrity
        if (checkLevel >= 3) {
            // Verify height continuity
            if (pindex->pprev && pindex->nHeight != pindex->pprev->nHeight + 1) {
                return JSONValue{false};
            }
        }

        ++nGoodBlocks;
        ++nBlocks;
        pindex = pindex->pprev;
    }

    return JSONValue{nGoodBlocks == nBlocks};
}

// ============================================================================
// dumputxoset (AssumeUTXO)
// ============================================================================

JSONValue dumptxoutset(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameter: path");
    }

    std::string path = request.getParam(0).getString();
    auto& chainman = GetChainman();

    storage::UTXOSnapshotMetadata metadata;
    if (!chainman.DumpUTXOSnapshot(path, metadata)) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Failed to dump UTXO snapshot");
    }

    JSONObject result;
    result.emplace_back("path", JSONValue{path});
    result.emplace_back("height", JSONValue{metadata.height});
    result.emplace_back("blockhash", JSONValue{metadata.blockhash.ToString()});
    result.emplace_back("utxo_hash", JSONValue{metadata.utxoSetHash.ToString()});
    result.emplace_back("coins", JSONValue{static_cast<int64_t>(metadata.nCoins)});
    result.emplace_back("txs", JSONValue{static_cast<int64_t>(metadata.nTxs)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// loadtxoutset (AssumeUTXO)
// ============================================================================

JSONValue loadtxoutset(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameter: path");
    }

    std::string path = request.getParam(0).getString();

    // First verify the snapshot
    storage::UTXOSnapshotMetadata metadata;
    auto verifyResult = storage::VerifyUTXOSnapshot(path, metadata);

    if (verifyResult != storage::SnapshotResult::SUCCESS) {
        throw JSONRPCError(
            RPCErrorCode::INVALID_PARAMS,
            "Invalid snapshot: " + storage::SnapshotResultToString(verifyResult));
    }

    JSONObject result;
    result.emplace_back("path", JSONValue{path});
    result.emplace_back("height", JSONValue{metadata.height});
    result.emplace_back("blockhash", JSONValue{metadata.blockhash.ToString()});
    result.emplace_back("utxo_hash", JSONValue{metadata.utxoSetHash.ToString()});
    result.emplace_back("coins", JSONValue{static_cast<int64_t>(metadata.nCoins)});
    result.emplace_back("txs", JSONValue{static_cast<int64_t>(metadata.nTxs)});
    result.emplace_back("status", JSONValue{"validated"});

    // Note: Actual loading would be done during node startup with -loadtxoutset
    result.emplace_back("note", JSONValue{
        "Snapshot validated. Use -loadtxoutset=<path> on next startup to load it."});

    return JSONValue{std::move(result)};
}

// ============================================================================
// waitfornewblock
// ============================================================================

/**
 * Block until a new block is received or timeout.
 *
 * This command is useful for applications that need to react to
 * new blocks without polling.
 */
JSONValue waitfornewblock(const JSONRPCRequest& request)
{
    // Default timeout: 5 minutes
    int64_t timeout = 300000;  // milliseconds

    if (request.paramCount() >= 1 && !request.getParam(0).isNull()) {
        if (!request.getParam(0).isInt()) {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "timeout must be an integer");
        }
        timeout = request.getParam(0).getInt();
        if (timeout < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "timeout must be non-negative");
        }
    }

    auto& chainman = GetChainman();
    int startHeight = chainman.ActiveHeight();
    uint256 startHash;
    if (auto* tip = chainman.ActiveTip()) {
        startHash = tip->GetBlockHash();
    }

    // Wait for a new block
    auto startTime = std::chrono::steady_clock::now();
    auto deadline = startTime + std::chrono::milliseconds(timeout);

    while (std::chrono::steady_clock::now() < deadline) {
        int currentHeight = chainman.ActiveHeight();
        if (currentHeight > startHeight) {
            // New block received
            JSONObject result;
            auto* tip = chainman.ActiveTip();
            if (tip) {
                result.emplace_back("hash", JSONValue{tip->GetBlockHash().ToString()});
                result.emplace_back("height", JSONValue{tip->nHeight});
            }
            return JSONValue{std::move(result)};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    // Timeout - return current state
    JSONObject result;
    auto* tip = chainman.ActiveTip();
    if (tip) {
        result.emplace_back("hash", JSONValue{tip->GetBlockHash().ToString()});
        result.emplace_back("height", JSONValue{tip->nHeight});
    }
    return JSONValue{std::move(result)};
}

// ============================================================================
// waitforblock
// ============================================================================

/**
 * Block until a specific block is received or timeout.
 */
JSONValue waitforblock(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing blockhash parameter");
    }

    std::string hashStr = request.getParam(0).getString();
    if (hashStr.length() != 64) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "blockhash must be a 64-character hexadecimal string");
    }

    uint256 targetHash;
    targetHash.SetHex(hashStr);

    // Default timeout: 5 minutes
    int64_t timeout = 300000;  // milliseconds
    if (request.paramCount() >= 2 && !request.getParam(1).isNull()) {
        if (!request.getParam(1).isInt()) {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "timeout must be an integer");
        }
        timeout = request.getParam(1).getInt();
        if (timeout < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "timeout must be non-negative");
        }
    }

    auto& chainman = GetChainman();

    // Check if we already have it
    auto* pindex = chainman.GetBlockIndex(targetHash);
    if (pindex && chainman.ActiveChain().Contains(pindex)) {
        JSONObject result;
        result.emplace_back("hash", JSONValue{pindex->GetBlockHash().ToString()});
        result.emplace_back("height", JSONValue{pindex->nHeight});
        return JSONValue{std::move(result)};
    }

    // Wait for the block
    auto startTime = std::chrono::steady_clock::now();
    auto deadline = startTime + std::chrono::milliseconds(timeout);

    while (std::chrono::steady_clock::now() < deadline) {
        pindex = chainman.GetBlockIndex(targetHash);
        if (pindex && chainman.ActiveChain().Contains(pindex)) {
            JSONObject result;
            result.emplace_back("hash", JSONValue{pindex->GetBlockHash().ToString()});
            result.emplace_back("height", JSONValue{pindex->nHeight});
            return JSONValue{std::move(result)};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    // Timeout - return current tip
    JSONObject result;
    auto* tip = chainman.ActiveTip();
    if (tip) {
        result.emplace_back("hash", JSONValue{tip->GetBlockHash().ToString()});
        result.emplace_back("height", JSONValue{tip->nHeight});
    }
    return JSONValue{std::move(result)};
}

// ============================================================================
// waitforblockheight
// ============================================================================

/**
 * Block until chain reaches a specific height or timeout.
 */
JSONValue waitforblockheight(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isInt()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing height parameter");
    }

    int64_t targetHeight = request.getParam(0).getInt();
    if (targetHeight < 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "height must be non-negative");
    }

    // Default timeout: 5 minutes
    int64_t timeout = 300000;  // milliseconds
    if (request.paramCount() >= 2 && !request.getParam(1).isNull()) {
        if (!request.getParam(1).isInt()) {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "timeout must be an integer");
        }
        timeout = request.getParam(1).getInt();
        if (timeout < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "timeout must be non-negative");
        }
    }

    auto& chainman = GetChainman();

    // Check if we already have it
    if (chainman.ActiveHeight() >= targetHeight) {
        auto* pindex = chainman.ActiveChain()[static_cast<int32_t>(targetHeight)];
        JSONObject result;
        if (pindex) {
            result.emplace_back("hash", JSONValue{pindex->GetBlockHash().ToString()});
            result.emplace_back("height", JSONValue{pindex->nHeight});
        }
        return JSONValue{std::move(result)};
    }

    // Wait for the height
    auto startTime = std::chrono::steady_clock::now();
    auto deadline = startTime + std::chrono::milliseconds(timeout);

    while (std::chrono::steady_clock::now() < deadline) {
        if (chainman.ActiveHeight() >= targetHeight) {
            auto* pindex = chainman.ActiveChain()[static_cast<int32_t>(targetHeight)];
            JSONObject result;
            if (pindex) {
                result.emplace_back("hash", JSONValue{pindex->GetBlockHash().ToString()});
                result.emplace_back("height", JSONValue{pindex->nHeight});
            }
            return JSONValue{std::move(result)};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    // Timeout - return current state
    JSONObject result;
    auto* tip = chainman.ActiveTip();
    if (tip) {
        result.emplace_back("hash", JSONValue{tip->GetBlockHash().ToString()});
        result.emplace_back("height", JSONValue{tip->nHeight});
    }
    return JSONValue{std::move(result)};
}

// ============================================================================
// invalidateblock
// ============================================================================

/**
 * Mark a block as invalid.
 *
 * This causes the node to reject the block and any descendants.
 * Useful for testing or handling chain splits.
 */
JSONValue invalidateblock(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing blockhash parameter");
    }

    std::string hashStr = request.getParam(0).getString();
    if (hashStr.length() != 64) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "blockhash must be a 64-character hexadecimal string");
    }

    uint256 hash;
    hash.SetHex(hashStr);

    auto& chainman = GetChainman();
    auto* pindex = chainman.GetBlockIndex(hash);

    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Block not found");
    }

    // Mark the block and descendants as invalid
    std::string error;
    if (!GetNode().InvalidateBlock(hash, error)) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, error);
    }

    return JSONValue{nullptr};
}

// ============================================================================
// reconsiderblock
// ============================================================================

/**
 * Remove invalid status from a block.
 *
 * This allows a previously invalidated block to be reconsidered.
 */
JSONValue reconsiderblock(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing blockhash parameter");
    }

    std::string hashStr = request.getParam(0).getString();
    if (hashStr.length() != 64) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "blockhash must be a 64-character hexadecimal string");
    }

    uint256 hash;
    hash.SetHex(hashStr);

    auto& chainman = GetChainman();
    auto* pindex = chainman.GetBlockIndex(hash);

    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Block not found");
    }

    // Remove invalid status and reconsider the block
    std::string error;
    if (!GetNode().ReconsiderBlock(hash, error)) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, error);
    }

    return JSONValue{nullptr};
}

// ============================================================================
// getchaintxstats
// ============================================================================

/**
 * Get statistics about the total transaction count and rate.
 */
JSONValue getchaintxstats(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();

    // Default: last 30 days of blocks (roughly)
    int nBlocks = 4320;  // ~30 days at 10 min blocks
    if (request.paramCount() >= 1 && !request.getParam(0).isNull()) {
        if (!request.getParam(0).isInt()) {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "nblocks must be an integer");
        }
        nBlocks = static_cast<int>(request.getParam(0).getInt());
        if (nBlocks < 1) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "nblocks must be >= 1");
        }
    }

    // Optional: specific block hash
    const storage::CBlockIndex* pindex = chainman.ActiveTip();
    if (request.paramCount() >= 2 && !request.getParam(1).isNull()) {
        if (!request.getParam(1).isString()) {
            throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "blockhash must be a string");
        }
        std::string hashStr = request.getParam(1).getString();
        uint256 hash;
        hash.SetHex(hashStr);
        pindex = chainman.GetBlockIndex(hash);
        if (!pindex) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Block not found");
        }
    }

    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Chain tip not available");
    }

    // Clamp nBlocks
    if (nBlocks > pindex->nHeight) {
        nBlocks = pindex->nHeight;
    }

    // Get stats for the window
    const storage::CBlockIndex* pindexPast = pindex;
    for (int i = 0; i < nBlocks && pindexPast->pprev; ++i) {
        pindexPast = pindexPast->pprev;
    }

    int64_t nTimeDiff = pindex->GetBlockTime() - pindexPast->GetBlockTime();
    int64_t nTxDiff = pindex->nChainTx - pindexPast->nChainTx;

    JSONObject result;
    result.emplace_back("time", JSONValue{pindex->GetBlockTime()});
    result.emplace_back("txcount", JSONValue{static_cast<int64_t>(pindex->nChainTx)});
    result.emplace_back("window_final_block_hash", JSONValue{pindex->GetBlockHash().ToString()});
    result.emplace_back("window_final_block_height", JSONValue{pindex->nHeight});
    result.emplace_back("window_block_count", JSONValue{nBlocks});

    if (nBlocks > 0 && nTimeDiff > 0) {
        result.emplace_back("window_tx_count", JSONValue{nTxDiff});
        result.emplace_back("window_interval", JSONValue{nTimeDiff});
        result.emplace_back("txrate", JSONValue{static_cast<double>(nTxDiff) / nTimeDiff});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getblockstats
// ============================================================================

/**
 * Get statistics about a specific block.
 */
JSONValue getblockstats(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing hash_or_height parameter");
    }

    auto& chainman = GetChainman();
    const storage::CBlockIndex* pindex = nullptr;

    // Parse hash or height
    const auto& param = request.getParam(0);
    if (param.isInt()) {
        int height = static_cast<int>(param.getInt());
        if (height < 0 || height > chainman.ActiveHeight()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Block height out of range");
        }
        pindex = chainman.ActiveChain()[height];
    } else if (param.isString()) {
        const std::string& str = param.getString();
        // Check if it's a hash or a height string
        if (str.length() == 64) {
            uint256 hash;
            hash.SetHex(str);
            pindex = chainman.GetBlockIndex(hash);
        } else {
            int height = std::stoi(str);
            if (height >= 0 && height <= chainman.ActiveHeight()) {
                pindex = chainman.ActiveChain()[height];
            }
        }
    } else {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "hash_or_height must be string or integer");
    }

    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Block not found");
    }

    // Read block from disk for full statistics
    CBlock block;
    auto location = pindex->location;
    if (!chainman.GetBlockStore().ReadBlock(location, block)) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Block not found on disk");
    }

    // Read undo data for fee calculation (contains spent input values)
    storage::BlockUndo undo;
    bool hasUndoData = chainman.GetBlockStore().ReadUndo(pindex->GetBlockHash(), undo);

    // Calculate block statistics
    int64_t totalSize = 0;
    int64_t totalIns = 0;
    int64_t totalOuts = 0;
    CAmount totalOutValue = 0;
    CAmount subsidy = 0;
    CAmount totalFee = 0;

    // Store per-transaction fee rates for percentile calculation
    std::vector<double> feerates;  // ints per vbyte

    size_t undoIdx = 0;  // Index into undo data

    for (size_t i = 0; i < block.vtx.size(); ++i) {
        const auto& tx = block.vtx[i];

        // Serialize to calculate size
        DataStream ss;
        ss << *tx;
        int64_t txSize = ss.size();
        totalSize += txSize;

        // Count outputs
        totalOuts += tx->vout.size();

        // Sum output values
        CAmount txOutValue = 0;
        for (const auto& out : tx->vout) {
            txOutValue += out.nValue;
            totalOutValue += out.nValue;
        }

        if (i == 0) {
            // Coinbase: calculate subsidy (first output typically contains full value)
            for (const auto& out : tx->vout) {
                subsidy += out.nValue;
            }
        } else {
            // Non-coinbase: count inputs and calculate fee
            totalIns += tx->vin.size();

            if (hasUndoData) {
                // Calculate input value from undo data
                CAmount txInValue = 0;
                for (size_t inIdx = 0; inIdx < tx->vin.size() && undoIdx < undo.vtxundo.size(); ++inIdx) {
                    const auto& undoData = undo.vtxundo[undoIdx++];
                    if (!undoData.empty()) {
                        try {
                            DataStream undoStream(undoData);
                            storage::Coin coin;
                            undoStream >> coin;
                            txInValue += coin.GetValue();
                        } catch (const std::exception&) {
                            // Skip corrupted undo data
                        }
                    }
                }

                // Fee = inputs - outputs
                CAmount txFee = txInValue - txOutValue;
                if (txFee >= 0) {
                    totalFee += txFee;

                    // Calculate feerate (ints per byte, or per vbyte if we had weight)
                    // INTcoin doesn't have SegWit witness discount, so size == vsize
                    if (txSize > 0) {
                        double feerate = static_cast<double>(txFee) / txSize;
                        feerates.push_back(feerate);
                    }
                }
            }
        }
    }

    // Adjust subsidy: subsidy = coinbase value - total fees
    // The coinbase includes both subsidy and fees
    if (totalFee > 0 && subsidy > totalFee) {
        subsidy -= totalFee;
    }

    JSONObject result;
    result.emplace_back("blockhash", JSONValue{pindex->GetBlockHash().ToString()});
    result.emplace_back("height", JSONValue{pindex->nHeight});
    result.emplace_back("time", JSONValue{pindex->GetBlockTime()});
    result.emplace_back("mediantime", JSONValue{pindex->GetMedianTimePast()});
    result.emplace_back("txs", JSONValue{static_cast<int64_t>(block.vtx.size())});
    result.emplace_back("total_txs_cumulative", JSONValue{static_cast<int64_t>(pindex->nChainTx)});
    result.emplace_back("total_size", JSONValue{totalSize});
    result.emplace_back("ins", JSONValue{totalIns});
    result.emplace_back("outs", JSONValue{totalOuts});
    result.emplace_back("totalout", JSONValue{totalOutValue});
    result.emplace_back("subsidy", JSONValue{subsidy});

    // Fee statistics
    result.emplace_back("total_fee", JSONValue{totalFee});

    // Average feerate
    double avgFeerate = 0.0;
    if (!feerates.empty()) {
        double sum = 0.0;
        for (double fr : feerates) {
            sum += fr;
        }
        avgFeerate = sum / feerates.size();
    }
    result.emplace_back("avgfeerate", JSONValue{avgFeerate});

    // Feerate percentiles (10th, 25th, 50th, 75th, 90th)
    JSONArray percentiles;
    if (!feerates.empty()) {
        std::sort(feerates.begin(), feerates.end());
        std::vector<double> pctiles = {0.10, 0.25, 0.50, 0.75, 0.90};
        for (double p : pctiles) {
            size_t idx = static_cast<size_t>(p * (feerates.size() - 1));
            percentiles.push_back(JSONValue{feerates[idx]});
        }
    }
    result.emplace_back("feerate_percentiles", JSONValue{std::move(percentiles)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Address Index RPCs
// ============================================================================

JSONValue getaddresstxids(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "address (string) required");
    }

    std::string address = request.getParam(0).getString();

    auto& addrIndex = storage::GetAddressIndex();
    if (!addrIndex.IsInitialized()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Address index not enabled. Start with -addressindex=1");
    }

    // Get optional limit parameter
    size_t limit = 0;
    if (request.paramCount() > 1 && request.getParam(1).isInt()) {
        limit = static_cast<size_t>(request.getParam(1).getInt());
    }

    auto history = addrIndex.GetAddressHistory(address, limit);

    JSONArray txids;
    std::set<std::string> seen;  // Deduplicate txids
    for (const auto& entry : history) {
        std::string txidStr = entry.txid.ToString();
        if (seen.insert(txidStr).second) {
            txids.push_back(JSONValue{txidStr});
        }
    }

    return JSONValue{std::move(txids)};
}

JSONValue getaddressbalance(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "address (string) required");
    }

    std::string address = request.getParam(0).getString();

    auto& addrIndex = storage::GetAddressIndex();
    if (!addrIndex.IsInitialized()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Address index not enabled. Start with -addressindex=1");
    }

    auto balance = addrIndex.GetAddressBalance(address);
    if (!balance) {
        // Return zero balance for addresses with no history
        JSONObject result;
        result.emplace_back("balance", JSONValue{int64_t{0}});
        result.emplace_back("received", JSONValue{int64_t{0}});
        result.emplace_back("sent", JSONValue{int64_t{0}});
        result.emplace_back("txcount", JSONValue{int64_t{0}});
        return JSONValue{std::move(result)};
    }

    JSONObject result;
    result.emplace_back("balance", JSONValue{balance->GetBalance()});
    result.emplace_back("received", JSONValue{balance->total_received});
    result.emplace_back("sent", JSONValue{balance->total_sent});
    result.emplace_back("txcount", JSONValue{static_cast<int64_t>(balance->tx_count)});

    return JSONValue{std::move(result)};
}

JSONValue getaddressutxos(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "address (string) required");
    }

    std::string address = request.getParam(0).getString();

    auto& addrIndex = storage::GetAddressIndex();
    if (!addrIndex.IsInitialized()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Address index not enabled. Start with -addressindex=1");
    }

    // Get all history entries for this address
    auto history = addrIndex.GetAddressHistory(address);

    // Build a map of outputs created
    std::map<std::pair<std::string, uint32_t>, storage::AddressHistoryEntry> outputs;

    for (const auto& entry : history) {
        std::string txidStr = entry.txid.ToString();
        if (!entry.is_input) {
            // Output created
            outputs[{txidStr, entry.vout_index}] = entry;
        }
    }

    // Filter to only unspent outputs by checking against the UTXO set
    auto& chainman = GetChainman();
    JSONArray utxos;

    for (const auto& [key, entry] : outputs) {
        const auto& [txidStr, vout] = key;
        uint256 txid;
        txid.SetHex(txidStr);

        // Check if this output is still in the UTXO set
        COutPoint outpoint(txid, vout);
        auto coin = chainman.GetUTXOSet().GetCoin(outpoint);
        if (coin && !coin->IsSpent()) {
            JSONObject utxo;
            utxo.emplace_back("txid", JSONValue{txidStr});
            utxo.emplace_back("vout", JSONValue{static_cast<int64_t>(vout)});
            utxo.emplace_back("amount", JSONValue{entry.value});
            utxo.emplace_back("height", JSONValue{static_cast<int64_t>(entry.block_height)});
            utxo.emplace_back("confirmations", JSONValue{chainman.ActiveHeight() - entry.block_height + 1});
            utxos.push_back(JSONValue{std::move(utxo)});
        }
    }

    return JSONValue{std::move(utxos)};
}

JSONValue getaddresshistory(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "address (string) required");
    }

    std::string address = request.getParam(0).getString();

    auto& addrIndex = storage::GetAddressIndex();
    if (!addrIndex.IsInitialized()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Address index not enabled. Start with -addressindex=1");
    }

    // Get optional parameters
    size_t limit = 100;
    size_t offset = 0;
    if (request.paramCount() > 1 && request.getParam(1).isInt()) {
        limit = static_cast<size_t>(request.getParam(1).getInt());
    }
    if (request.paramCount() > 2 && request.getParam(2).isInt()) {
        offset = static_cast<size_t>(request.getParam(2).getInt());
    }

    auto history = addrIndex.GetAddressHistory(address, limit, offset);

    JSONArray entries;
    for (const auto& entry : history) {
        JSONObject obj;
        obj.emplace_back("txid", JSONValue{entry.txid.ToString()});
        obj.emplace_back("height", JSONValue{static_cast<int64_t>(entry.block_height)});
        obj.emplace_back("timestamp", JSONValue{entry.timestamp});
        obj.emplace_back("type", JSONValue{entry.is_input ? "send" : "receive"});
        obj.emplace_back("amount", JSONValue{entry.value});
        if (!entry.is_input) {
            obj.emplace_back("vout", JSONValue{static_cast<int64_t>(entry.vout_index)});
        }
        entries.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(entries)};
}

// ============================================================================
// Merkle Proofs
// ============================================================================

JSONValue gettxoutproof(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "txids (array of txids) required");
    }

    if (!request.getParam(0).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "txids must be an array");
    }

    auto& chainman = GetChainman();
    const auto& txArray = request.getParam(0).getArray();

    std::set<uint256> txids;
    for (const auto& txVal : txArray) {
        if (!txVal.isString()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid txid");
        }
        auto hashOpt = uint256::FromHex(txVal.getString());
        if (!hashOpt) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid txid format");
        }
        txids.insert(*hashOpt);
    }

    // Optional blockhash parameter
    const storage::CBlockIndex* pindex = nullptr;
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        auto blockHashOpt = uint256::FromHex(request.getParam(1).getString());
        if (!blockHashOpt) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid blockhash");
        }
        pindex = chainman.GetBlockIndex(*blockHashOpt);
        if (!pindex) {
            throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Block not found");
        }
    } else {
        // Find the block containing all transactions
        // For now, require blockhash if multiple txids
        if (txids.size() > 1) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "blockhash required when proving multiple transactions");
        }

        // Try to find the block for the single txid
        // This requires a transaction index
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "blockhash parameter required (txindex not available)");
    }

    // Read the block
    CBlock block;
    auto location = pindex->location;
    if (!chainman.GetBlockStore().ReadBlock(location, block)) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Block not found on disk");
    }

    // Build merkle proof
    std::vector<uint256> leaves;
    std::vector<bool> matches;
    for (const auto& tx : block.vtx) {
        uint256 txhash = tx->GetHash();
        leaves.push_back(txhash);
        matches.push_back(txids.count(txhash) > 0);
    }

    // Simple merkle branch serialization
    // Format: block_header (80 bytes) + tx_count (varint) + matches (bitfield) + merkle_branch
    DataStream ss;
    ss << block.GetBlockHeader();
    ss << static_cast<uint32_t>(block.vtx.size());

    // Serialize which transactions matched
    size_t matchCount = 0;
    for (bool m : matches) {
        if (m) matchCount++;
    }
    ss << static_cast<uint32_t>(matchCount);
    for (size_t i = 0; i < matches.size(); i++) {
        if (matches[i]) {
            ss << static_cast<uint32_t>(i);
        }
    }

    // Serialize merkle hashes for proof
    // Simplified: just include the merkle root
    ss << block.hashMerkleRoot;

    return JSONValue{HexStr(ss.data(), ss.size())};
}

JSONValue verifytxoutproof(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "proof (hex string) required");
    }

    auto proofData = ParseHex(request.getParam(0).getString());
    if (proofData.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid proof hex");
    }

    auto& chainman = GetChainman();

    // Parse the proof
    DataStream ss(proofData);

    CBlockHeader header;
    ss >> header;

    uint256 blockHash = header.GetHash();
    const auto* pindex = chainman.GetBlockIndex(blockHash);
    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Block not in chain");
    }

    uint32_t txCount;
    ss >> txCount;

    uint32_t matchCount;
    ss >> matchCount;

    std::vector<uint32_t> matchedIndexes;
    for (uint32_t i = 0; i < matchCount; i++) {
        uint32_t idx;
        ss >> idx;
        matchedIndexes.push_back(idx);
    }

    uint256 proofMerkleRoot;
    ss >> proofMerkleRoot;

    // Verify merkle root matches
    if (proofMerkleRoot != header.hashMerkleRoot) {
        return JSONValue{JSONArray{}};  // Invalid proof
    }

    // Read the actual block to get txids
    CBlock block;
    auto location = pindex->location;
    if (!chainman.GetBlockStore().ReadBlock(location, block)) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Block not found");
    }

    JSONArray result;
    for (uint32_t idx : matchedIndexes) {
        if (idx < block.vtx.size()) {
            result.push_back(JSONValue{block.vtx[idx]->GetHash().ToString()});
        }
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// Chain Management
// ============================================================================

JSONValue pruneblockchain(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isNumber()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "height (number) required");
    }

    auto& chainman = GetChainman();
    int32_t targetHeight = static_cast<int32_t>(request.getParam(0).getInt());

    if (targetHeight < 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Height must be non-negative");
    }

    // Check if pruning is enabled
    auto& blockStore = chainman.GetBlockStore();

    // Keep minimum 288 blocks for reorg protection
    int32_t currentHeight = chainman.ActiveHeight();
    int32_t maxPruneHeight = currentHeight - 288;

    if (targetHeight > maxPruneHeight) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Cannot prune beyond " + std::to_string(maxPruneHeight) +
            " (288 blocks from tip required for reorg protection)");
    }

    // Perform pruning
    int32_t prunedCount = blockStore.PruneBlockFiles(targetHeight, 288);

    JSONObject result;
    result.emplace_back("pruned_to_height", JSONValue{static_cast<int64_t>(targetHeight)});
    result.emplace_back("pruned_files", JSONValue{static_cast<int64_t>(prunedCount)});

    return JSONValue{std::move(result)};
}

JSONValue preciousblock(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "blockhash (hex string) required");
    }

    auto hashOpt = uint256::FromHex(request.getParam(0).getString());
    if (!hashOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid blockhash");
    }

    auto& chainman = GetChainman();
    const auto* pindex = chainman.GetBlockIndex(*hashOpt);
    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Block not found");
    }

    // Block must be valid
    if (!pindex->IsValid(storage::BlockStatus::VALID_TRANSACTIONS)) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Block is invalid");
    }

    // Mark block as precious (tie-breaker for chains of equal work)
    auto& node = GetNode();
    node.GetForkProtection().SetPreciousBlock(*hashOpt);

    LOG_INFO(logging::Category::VALIDATION, "preciousblock: marked block " +
        pindex->GetBlockHash().ToString() + " at height " + std::to_string(pindex->nHeight) +
        " as precious");

    // Trigger best chain activation in case this changes the preferred tip
    chainman.ActivateBestChain();

    return JSONValue{JSONObject{}};
}

// ============================================================================
// scantxoutset - Scan UTXO set for outputs matching descriptors
// ============================================================================

JSONValue scantxoutset(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "scantxoutset requires action and scanobjects parameters");
    }

    if (!request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "action must be a string");
    }

    std::string action = request.getParam(0).getString();

    // Handle status/abort actions
    if (action == "status") {
        JSONObject result;
        result.emplace_back("progress", JSONValue{0.0});  // No scan in progress
        return JSONValue{std::move(result)};
    }

    if (action == "abort") {
        return JSONValue{false};  // No scan to abort
    }

    if (action != "start") {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid action: must be 'start', 'status', or 'abort'");
    }

    if (!request.getParam(1).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "scanobjects must be an array");
    }

    auto& chainman = GetChainman();
    auto& utxoSet = chainman.GetUTXOSet();

    // Parse scan objects (descriptors or addresses)
    std::vector<wallet::CTxDestination> destinations;
    const auto& scanObjects = request.getParam(1).getArray();

    for (const auto& obj : scanObjects) {
        if (obj.isString()) {
            // Try to parse as an address first
            auto destOpt = wallet::WalletManager::ParseAddress(obj.getString());
            if (destOpt) {
                destinations.push_back(*destOpt);
            }
            // Note: Descriptor parsing would require descriptor module integration
        } else if (obj.isObject()) {
            // Object with "desc" field
            const auto& objMap = obj.getObject();
            for (const auto& [key, val] : objMap) {
                if (key == "desc" && val.isString()) {
                    // For now, try as address - full descriptor support would need more work
                    auto destOpt = wallet::WalletManager::ParseAddress(val.getString());
                    if (destOpt) {
                        destinations.push_back(*destOpt);
                    }
                }
            }
        }
    }

    if (destinations.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "No valid addresses or descriptors");
    }

    // Scan UTXO set
    CAmount totalAmount = 0;
    JSONArray unspents;
    size_t utxoCount = 0;

    // Iterate over all UTXOs using ForEachCoin
    utxoSet.ForEachCoin([&](const COutPoint& outpoint, const storage::Coin& coin) {
        wallet::CTxDestination dest;
        CScript script(coin.out.scriptPubKey);
        if (wallet::ExtractDestination(script, dest)) {
            // Check if this destination matches any we're looking for
            for (const auto& targetDest : destinations) {
                if (dest == targetDest) {
                    totalAmount += coin.GetValue();
                    ++utxoCount;

                    JSONObject utxo;
                    utxo.emplace_back("txid", JSONValue{outpoint.hash.ToString()});
                    utxo.emplace_back("vout", JSONValue{static_cast<int64_t>(outpoint.n)});
                    utxo.emplace_back("scriptPubKey", JSONValue{HexStr(coin.out.scriptPubKey)});
                    utxo.emplace_back("amount", JSONValue{static_cast<double>(coin.GetValue()) / COIN});
                    utxo.emplace_back("height", JSONValue{static_cast<int64_t>(coin.nHeight)});
                    unspents.push_back(JSONValue{std::move(utxo)});
                    break;
                }
            }
        }
        return true;  // Continue iteration
    });

    const auto* tip = chainman.ActiveTip();
    JSONObject result;
    result.emplace_back("success", JSONValue{true});
    result.emplace_back("txouts", JSONValue{static_cast<int64_t>(utxoCount)});
    result.emplace_back("height", JSONValue{static_cast<int64_t>(chainman.ActiveHeight())});
    result.emplace_back("bestblock", JSONValue{tip ? tip->GetBlockHash().ToString() : ""});
    result.emplace_back("unspents", JSONValue{std::move(unspents)});
    result.emplace_back("total_amount", JSONValue{static_cast<double>(totalAmount) / COIN});

    return JSONValue{std::move(result)};
}

// ============================================================================
// scanblocks - Scan blocks for transactions matching descriptors
// ============================================================================

JSONValue scanblocks(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "scanblocks requires action and scanobjects parameters");
    }

    if (!request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "action must be a string");
    }

    std::string action = request.getParam(0).getString();

    // Handle status/abort actions
    if (action == "status") {
        JSONObject result;
        result.emplace_back("progress", JSONValue{0.0});  // No scan in progress
        return JSONValue{std::move(result)};
    }

    if (action == "abort") {
        return JSONValue{false};  // No scan to abort
    }

    if (action != "start") {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid action: must be 'start', 'status', or 'abort'");
    }

    if (!request.getParam(1).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "scanobjects must be an array");
    }

    auto& chainman = GetChainman();
    auto& blockStore = chainman.GetBlockStore();

    // Parse options
    int startHeight = 0;
    int stopHeight = chainman.ActiveHeight();
    std::string filtertype = "basic";

    if (request.paramCount() >= 3 && request.getParam(2).isInt()) {
        startHeight = static_cast<int>(request.getParam(2).getInt());
    }
    if (request.paramCount() >= 4 && request.getParam(3).isInt()) {
        stopHeight = static_cast<int>(request.getParam(3).getInt());
    }
    if (request.paramCount() >= 5 && request.getParam(4).isString()) {
        filtertype = request.getParam(4).getString();
    }

    if (startHeight < 0 || startHeight > chainman.ActiveHeight()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid start_height");
    }
    if (stopHeight < startHeight || stopHeight > chainman.ActiveHeight()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid stop_height");
    }

    // Parse scan objects (descriptors or addresses)
    std::set<wallet::CTxDestination> destinations;
    const auto& scanObjects = request.getParam(1).getArray();

    for (const auto& obj : scanObjects) {
        if (obj.isString()) {
            auto destOpt = wallet::WalletManager::ParseAddress(obj.getString());
            if (destOpt) {
                destinations.insert(*destOpt);
            }
        } else if (obj.isObject()) {
            const auto& objMap = obj.getObject();
            for (const auto& [key, val] : objMap) {
                if (key == "desc" && val.isString()) {
                    auto destOpt = wallet::WalletManager::ParseAddress(val.getString());
                    if (destOpt) {
                        destinations.insert(*destOpt);
                    }
                }
            }
        }
    }

    if (destinations.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "No valid addresses or descriptors");
    }

    // Scan blocks using block filters if available
    JSONArray relevantBlocks;
    bool useFilters = (filtertype == "basic") && blockfilter::IsBlockFilterIndexEnabled();

    if (useFilters) {
        auto& filterIndex = blockfilter::GetBasicBlockFilterIndex();
        for (int height = startHeight; height <= stopHeight; ++height) {
            auto filterOpt = filterIndex.GetFilter(height);
            if (!filterOpt) continue;

            // Build a set of scripts to match against filter
            std::set<std::vector<uint8_t>> scripts;
            for (const auto& dest : destinations) {
                CScript script = wallet::GetScriptForDestination(dest);
                scripts.insert(std::vector<uint8_t>(script.begin(), script.end()));
            }

            // Check if filter matches any of our scripts
            if (filterOpt->MatchAny(scripts)) {
                const auto* pindex = chainman.ActiveChain()[height];
                if (pindex) {
                    relevantBlocks.push_back(JSONValue{pindex->GetBlockHash().ToString()});
                }
            }
        }
    } else {
        // Full scan without filters - iterate through each block
        for (int height = startHeight; height <= stopHeight; ++height) {
            const auto* pindex = chainman.ActiveChain()[height];
            if (!pindex) continue;

            CBlock block;
            if (!blockStore.ReadBlock(pindex->location, block)) continue;

            bool found = false;
            for (const auto& tx : block.vtx) {
                for (const auto& txout : tx->vout) {
                    wallet::CTxDestination dest;
                    CScript script(txout.scriptPubKey);
                    if (wallet::ExtractDestination(script, dest)) {
                        if (destinations.count(dest)) {
                            found = true;
                            break;
                        }
                    }
                }
                if (found) break;
            }

            if (found) {
                relevantBlocks.push_back(JSONValue{block.GetHash().ToString()});
            }
        }
    }

    JSONObject result;
    result.emplace_back("from_height", JSONValue{static_cast<int64_t>(startHeight)});
    result.emplace_back("to_height", JSONValue{static_cast<int64_t>(stopHeight)});
    result.emplace_back("relevant_blocks", JSONValue{std::move(relevantBlocks)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getdeploymentinfo - Get softfork deployment information
// ============================================================================

JSONValue getdeploymentinfo(const JSONRPCRequest& request)
{
    auto& chainman = GetChainman();

    // Get blockhash if provided
    uint256 blockHash;
    int blockHeight = chainman.ActiveHeight();

    if (request.paramCount() >= 1 && request.getParam(0).isString()) {
        auto hashOpt = uint256::FromHex(request.getParam(0).getString());
        if (!hashOpt) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid blockhash");
        }
        blockHash = *hashOpt;
        const auto* pindex = chainman.GetBlockIndex(blockHash);
        if (!pindex) {
            throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Block not found");
        }
        blockHeight = pindex->nHeight;
    } else {
        const auto* tip = chainman.ActiveTip();
        if (tip) {
            blockHash = tip->GetBlockHash();
        }
    }

    JSONObject deployments;

    // Add standard INTcoin soft fork deployments
    // Since INTcoin launched with all features active, most deployments are active

    // Dilithium signatures (always active - core feature)
    {
        JSONObject dilithium;
        dilithium.emplace_back("type", JSONValue{std::string("buried")});
        dilithium.emplace_back("active", JSONValue{true});
        dilithium.emplace_back("height", JSONValue{static_cast<int64_t>(0)});
        deployments.emplace_back("dilithium", JSONValue{std::move(dilithium)});
    }

    // Post-quantum transport (always active)
    {
        JSONObject pqTransport;
        pqTransport.emplace_back("type", JSONValue{std::string("buried")});
        pqTransport.emplace_back("active", JSONValue{true});
        pqTransport.emplace_back("height", JSONValue{static_cast<int64_t>(0)});
        deployments.emplace_back("pq_transport", JSONValue{std::move(pqTransport)});
    }

    // BIP 157/158 compact block filters (if enabled)
    {
        JSONObject blockfilters;
        blockfilters.emplace_back("type", JSONValue{std::string("buried")});
        blockfilters.emplace_back("active", JSONValue{blockfilter::IsBlockFilterIndexEnabled()});
        blockfilters.emplace_back("height", JSONValue{static_cast<int64_t>(0)});
        deployments.emplace_back("blockfilters", JSONValue{std::move(blockfilters)});
    }

    // Add version bits deployments if any are configured
    // For now, INTcoin doesn't have any pending BIP9 deployments
    // This section would be populated from Consensus::Params if deployments exist

    JSONObject result;
    result.emplace_back("hash", JSONValue{blockHash.ToString()});
    result.emplace_back("height", JSONValue{static_cast<int64_t>(blockHeight)});
    result.emplace_back("deployments", JSONValue{std::move(deployments)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Fork Protection RPCs
// ============================================================================

JSONValue getforkstats(const JSONRPCRequest& request)
{
    auto& node = GetNode();
    auto& fp = node.GetForkProtection();
    auto stats = fp.GetStats();

    JSONObject result;
    result.emplace_back("total_reorgs", JSONValue{static_cast<int64_t>(stats.total_reorgs)});
    result.emplace_back("shallow_reorgs", JSONValue{static_cast<int64_t>(stats.shallow_reorgs)});
    result.emplace_back("deep_reorgs", JSONValue{static_cast<int64_t>(stats.deep_reorgs)});
    result.emplace_back("rejected_reorgs", JSONValue{static_cast<int64_t>(stats.rejected_reorgs)});
    result.emplace_back("checkpoint_violations", JSONValue{static_cast<int64_t>(stats.checkpoint_violations)});
    result.emplace_back("max_reorg_depth", JSONValue{static_cast<int64_t>(stats.max_reorg_seen)});
    result.emplace_back("current_height", JSONValue{static_cast<int64_t>(stats.current_height)});
    result.emplace_back("last_block_time", JSONValue{static_cast<int64_t>(stats.last_block_time)});
    result.emplace_back("chain_locked", JSONValue{fp.IsChainLocked()});
    result.emplace_back("finality_enforced", JSONValue{fp.IsFinalityEnforced()});
    result.emplace_back("finality_depth", JSONValue{static_cast<int64_t>(fp.GetFinalityDepth())});

    // Precious block info
    uint256 preciousBlock = fp.GetPreciousBlock();
    if (!preciousBlock.IsNull()) {
        result.emplace_back("precious_block", JSONValue{preciousBlock.ToString()});
    }

    return JSONValue{std::move(result)};
}

JSONValue getforkevents(const JSONRPCRequest& request)
{
    int count = 10;
    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        count = static_cast<int>(request.getParam(0).getInt());
        if (count < 1) count = 1;
        if (count > 1000) count = 1000;
    }

    auto& node = GetNode();
    auto events = node.GetForkProtection().GetRecentEvents(static_cast<size_t>(count));

    JSONArray result;
    for (const auto& event : events) {
        JSONObject obj;
        obj.emplace_back("type", JSONValue{std::string(consensus::ForkResultToString(event.type))});
        obj.emplace_back("height", JSONValue{static_cast<int64_t>(event.height)});
        obj.emplace_back("old_tip", JSONValue{event.old_tip.ToString()});
        obj.emplace_back("new_tip", JSONValue{event.new_tip.ToString()});
        obj.emplace_back("reorg_depth", JSONValue{static_cast<int64_t>(event.reorg_depth)});
        obj.emplace_back("timestamp", JSONValue{static_cast<int64_t>(event.timestamp)});
        if (!event.details.empty()) {
            obj.emplace_back("details", JSONValue{event.details});
        }
        result.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(result)};
}

JSONValue getcheckpoints(const JSONRPCRequest& request)
{
    auto& node = GetNode();
    auto checkpoints = node.GetForkProtection().GetCheckpoints();

    JSONArray result;
    for (const auto& cp : checkpoints) {
        JSONObject obj;
        obj.emplace_back("height", JSONValue{static_cast<int64_t>(cp.height)});
        obj.emplace_back("hash", JSONValue{cp.hash.ToString()});
        if (!cp.name.empty()) {
            obj.emplace_back("name", JSONValue{cp.name});
        }
        result.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(result)};
}

JSONValue addcheckpoint(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "addcheckpoint requires height and hash");
    }

    if (!request.getParam(0).isInt()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "height must be an integer");
    }
    if (!request.getParam(1).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "hash must be a hex string");
    }

    int32_t height = static_cast<int32_t>(request.getParam(0).getInt());
    if (height < 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "height must be non-negative");
    }

    auto hashOpt = uint256::FromHex(request.getParam(1).getString());
    if (!hashOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid hash");
    }

    std::string name;
    if (request.paramCount() >= 3 && request.getParam(2).isString()) {
        name = request.getParam(2).getString();
    }

    // Verify the block exists at this height
    auto& chainman = GetChainman();
    if (height > chainman.ActiveHeight()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Height exceeds current chain height");
    }

    const auto* pindex = chainman.ActiveChain()[height];
    if (!pindex || pindex->GetBlockHash() != *hashOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Block hash does not match block at specified height");
    }

    auto& node = GetNode();
    node.GetForkProtection().AddCheckpoint(consensus::Checkpoint(height, *hashOpt, name));

    LOG_INFO(logging::Category::VALIDATION, "Added checkpoint at height " +
        std::to_string(height) + ": " + hashOpt->ToString());

    return JSONValue{true};
}

JSONValue lockchain(const JSONRPCRequest& request)
{
    auto& node = GetNode();
    auto& fp = node.GetForkProtection();

    if (fp.IsChainLocked()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Chain is already locked");
    }

    fp.LockChain();
    LOG_INFO(logging::Category::VALIDATION, "Chain locked - no reorgs allowed");

    return JSONValue{true};
}

JSONValue unlockchain(const JSONRPCRequest& request)
{
    auto& node = GetNode();
    auto& fp = node.GetForkProtection();

    if (!fp.IsChainLocked()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Chain is not locked");
    }

    fp.UnlockChain();
    LOG_INFO(logging::Category::VALIDATION, "Chain unlocked - reorgs allowed");

    return JSONValue{true};
}

JSONValue getreorghistory(const JSONRPCRequest& request)
{
    int count = 10;
    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        count = static_cast<int>(request.getParam(0).getInt());
        if (count < 1) count = 1;
        if (count > 100) count = 100;
    }

    auto& node = GetNode();
    auto reorgs = node.GetForkProtection().GetRecentReorgs(static_cast<size_t>(count));

    JSONArray result;
    for (const auto& reorg : reorgs) {
        JSONObject obj;
        obj.emplace_back("from_tip", JSONValue{reorg.from_tip.ToString()});
        obj.emplace_back("to_tip", JSONValue{reorg.to_tip.ToString()});
        obj.emplace_back("fork_point", JSONValue{reorg.fork_point.ToString()});
        obj.emplace_back("from_height", JSONValue{static_cast<int64_t>(reorg.from_height)});
        obj.emplace_back("to_height", JSONValue{static_cast<int64_t>(reorg.to_height)});
        obj.emplace_back("fork_height", JSONValue{static_cast<int64_t>(reorg.fork_height)});
        obj.emplace_back("blocks_disconnected", JSONValue{static_cast<int64_t>(reorg.blocks_disconnected)});
        obj.emplace_back("blocks_connected", JSONValue{static_cast<int64_t>(reorg.blocks_connected)});
        obj.emplace_back("depth", JSONValue{static_cast<int64_t>(reorg.depth)});
        obj.emplace_back("timestamp", JSONValue{static_cast<int64_t>(reorg.timestamp)});
        obj.emplace_back("result", JSONValue{std::string(consensus::ForkResultToString(reorg.result))});
        result.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// Registration
// ============================================================================

/**
 * Register blockchain RPC commands with the server.
 * Commands include: getblockchaininfo, getbestblockhash, getblockcount,
 * getblockhash, getblock, getblockheader, getchaintips, getdifficulty,
 * gettxout, gettxoutsetinfo, getchaintxstats, getblockstats,
 * waitfornewblock, waitforblock, waitforblockheight, invalidateblock,
 * reconsiderblock, gettxoutproof, verifytxoutproof, pruneblockchain, preciousblock.
 */
void RegisterBlockchainRPCCommands(RPCServer& server)  // lgtm[cpp/poorly-documented-function]
{
    std::vector<RPCCommand> commands = {
        {
            "getblockchaininfo",
            RPCCategory::BLOCKCHAIN,
            "Returns an object containing various state info regarding blockchain processing.",
            {},
            {RPCResult::Type::OBJ, "blockchain info"},
            {"getblockchaininfo"},
            getblockchaininfo
        },
        {
            "getbestblockhash",
            RPCCategory::BLOCKCHAIN,
            "Returns the hash of the best (tip) block in the most-work fully-validated chain.",
            {},
            {RPCResult::Type::STR_HEX, "hash"},
            {"getbestblockhash"},
            getbestblockhash
        },
        {
            "getblockcount",
            RPCCategory::BLOCKCHAIN,
            "Returns the height of the most-work fully-validated chain.",
            {},
            {RPCResult::Type::NUM, "height"},
            {"getblockcount"},
            getblockcount
        },
        {
            "getblockhash",
            RPCCategory::BLOCKCHAIN,
            "Returns hash of block in best-block-chain at height provided.",
            {{"height", RPCArg::Type::NUM, RPCArg::Flags::NONE, "The height index"}},
            {RPCResult::Type::STR_HEX, "hash"},
            {"getblockhash 1000"},
            getblockhash
        },
        {
            "getblock",
            RPCCategory::BLOCKCHAIN,
            "Returns block data for the given block hash.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "The block hash"},
                {"verbosity", RPCArg::Type::NUM, RPCArg::Flags::OPT, "0=hex, 1=json, 2=json with tx", "1"}
            },
            {RPCResult::Type::OBJ, "block data"},
            {"getblock \"blockhash\"", "getblock \"blockhash\" 2"},
            getblock
        },
        {
            "getblockheader",
            RPCCategory::BLOCKCHAIN,
            "Returns block header data for the given block hash.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "The block hash"},
                {"verbose", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Return JSON or hex", "true"}
            },
            {RPCResult::Type::OBJ, "header data"},
            {"getblockheader \"blockhash\""},
            getblockheader
        },
        {
            "getchaintips",
            RPCCategory::BLOCKCHAIN,
            "Return information about all known tips in the block tree.",
            {},
            {RPCResult::Type::ARR, "array of tips"},
            {"getchaintips"},
            getchaintips
        },
        {
            "getdifficulty",
            RPCCategory::BLOCKCHAIN,
            "Returns the proof-of-work difficulty as a multiple of the minimum difficulty.",
            {},
            {RPCResult::Type::NUM, "difficulty"},
            {"getdifficulty"},
            getdifficulty
        },
        {
            "gettxout",
            RPCCategory::BLOCKCHAIN,
            "Returns details about an unspent transaction output.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "The transaction id"},
                {"n", RPCArg::Type::NUM, RPCArg::Flags::NONE, "The output index"}
            },
            {RPCResult::Type::OBJ, "utxo details"},
            {"gettxout \"txid\" 0"},
            gettxout
        },
        {
            "gettxoutsetinfo",
            RPCCategory::BLOCKCHAIN,
            "Returns statistics about the UTXO set.",
            {},
            {RPCResult::Type::OBJ, "utxo set stats"},
            {"gettxoutsetinfo"},
            gettxoutsetinfo
        },
        {
            "verifychain",
            RPCCategory::BLOCKCHAIN,
            "Verifies blockchain database.",
            {
                {"checklevel", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Verification level (0-4)", "3"},
                {"nblocks", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number of blocks to check", "6"}
            },
            {RPCResult::Type::BOOL, "verified"},
            {"verifychain"},
            verifychain
        },
        {
            "dumptxoutset",
            RPCCategory::BLOCKCHAIN,
            "Dump the UTXO set to a file for AssumeUTXO.\n"
            "This creates a snapshot of the current UTXO set that can be used for fast initial sync.",
            {
                {"path", RPCArg::Type::STR, RPCArg::Flags::NONE, "Path to output file"}
            },
            {RPCResult::Type::OBJ, "snapshot metadata"},
            {"dumptxoutset /path/to/utxo.dat"},
            dumptxoutset
        },
        {
            "loadtxoutset",
            RPCCategory::BLOCKCHAIN,
            "Validate a UTXO snapshot file.\n"
            "Returns snapshot metadata if valid. Use -loadtxoutset=<path> at startup to actually load.",
            {
                {"path", RPCArg::Type::STR, RPCArg::Flags::NONE, "Path to snapshot file"}
            },
            {RPCResult::Type::OBJ, "snapshot metadata"},
            {"loadtxoutset /path/to/utxo.dat"},
            loadtxoutset
        },
        {
            "waitfornewblock",
            RPCCategory::BLOCKCHAIN,
            "Block until a new block is received or timeout expires.\n"
            "Returns the current tip after waiting.",
            {
                {"timeout", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                    "Timeout in milliseconds (0 = no timeout)", "300000"}
            },
            {RPCResult::Type::OBJ, "block info (hash, height)"},
            {"waitfornewblock", "waitfornewblock 60000"},
            waitfornewblock
        },
        {
            "waitforblock",
            RPCCategory::BLOCKCHAIN,
            "Block until a specific block is received or timeout expires.\n"
            "Returns immediately if block is already in chain.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Target block hash"},
                {"timeout", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                    "Timeout in milliseconds (0 = no timeout)", "300000"}
            },
            {RPCResult::Type::OBJ, "block info (hash, height)"},
            {"waitforblock \"blockhash\""},
            waitforblock
        },
        {
            "waitforblockheight",
            RPCCategory::BLOCKCHAIN,
            "Block until chain reaches the specified height or timeout expires.\n"
            "Returns immediately if height is already reached.",
            {
                {"height", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Target block height"},
                {"timeout", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                    "Timeout in milliseconds (0 = no timeout)", "300000"}
            },
            {RPCResult::Type::OBJ, "block info (hash, height)"},
            {"waitforblockheight 100", "waitforblockheight 100 60000"},
            waitforblockheight
        },
        {
            "invalidateblock",
            RPCCategory::BLOCKCHAIN,
            "Mark a block as permanently invalid, as if it violated consensus rules.\n"
            "The block and all its descendants will be rejected.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Block hash to invalidate"}
            },
            {RPCResult::Type::NONE, ""},
            {"invalidateblock \"blockhash\""},
            invalidateblock
        },
        {
            "reconsiderblock",
            RPCCategory::BLOCKCHAIN,
            "Remove invalid status from a block.\n"
            "Allows a previously invalidated block to be reconsidered.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Block hash to reconsider"}
            },
            {RPCResult::Type::NONE, ""},
            {"reconsiderblock \"blockhash\""},
            reconsiderblock
        },
        {
            "getchaintxstats",
            RPCCategory::BLOCKCHAIN,
            "Compute statistics about transaction count and rate in the chain.",
            {
                {"nblocks", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                    "Window size in blocks (default: 30 days of blocks)", "4320"},
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::OPT,
                    "Ending block hash (default: chain tip)"}
            },
            {RPCResult::Type::OBJ, "statistics"},
            {"getchaintxstats", "getchaintxstats 1000"},
            getchaintxstats
        },
        {
            "getblockstats",
            RPCCategory::BLOCKCHAIN,
            "Compute statistics about a specific block.",
            {
                {"hash_or_height", RPCArg::Type::STR, RPCArg::Flags::NONE,
                    "Block hash or height"},
                {"stats", RPCArg::Type::ARR, RPCArg::Flags::OPT,
                    "Specific stats to return (omit for all)"}
            },
            {RPCResult::Type::OBJ, "block statistics"},
            {"getblockstats 1000", "getblockstats \"blockhash\""},
            getblockstats
        },
        // Address Index RPCs
        {
            "getaddresstxids",
            RPCCategory::BLOCKCHAIN,
            "Returns the transaction IDs for an address.\n"
            "Requires -addressindex=1 to be enabled.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "The address to query"},
                {"limit", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Maximum number of txids to return (0 = no limit)"}
            },
            {RPCResult::Type::ARR, "array of txids"},
            {"getaddresstxids \"int1q...\"", "getaddresstxids \"int1q...\" 100"},
            getaddresstxids
        },
        {
            "getaddressbalance",
            RPCCategory::BLOCKCHAIN,
            "Returns the balance for an address.\n"
            "Requires -addressindex=1 to be enabled.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "The address to query"}
            },
            {RPCResult::Type::OBJ, "balance info (balance, received, sent, txcount)"},
            {"getaddressbalance \"int1q...\""},
            getaddressbalance
        },
        {
            "getaddressutxos",
            RPCCategory::BLOCKCHAIN,
            "Returns the unspent outputs for an address.\n"
            "Requires -addressindex=1 to be enabled.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "The address to query"}
            },
            {RPCResult::Type::ARR, "array of UTXO objects (txid, vout, amount, height, confirmations)"},
            {"getaddressutxos \"int1q...\""},
            getaddressutxos
        },
        {
            "getaddresshistory",
            RPCCategory::BLOCKCHAIN,
            "Returns the transaction history for an address.\n"
            "Requires -addressindex=1 to be enabled.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "The address to query"},
                {"limit", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Maximum entries to return (default: 100)"},
                {"offset", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number of entries to skip (default: 0)"}
            },
            {RPCResult::Type::ARR, "array of history entries (txid, height, timestamp, type, amount)"},
            {"getaddresshistory \"int1q...\"", "getaddresshistory \"int1q...\" 50 0"},
            getaddresshistory
        },
        // Merkle Proofs
        {
            "gettxoutproof",
            RPCCategory::BLOCKCHAIN,
            "Get a merkle proof for transaction(s) in a block.\n"
            "Returns hex-encoded proof data that can be verified with verifytxoutproof.",
            {
                {"txids", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Array of txids to prove"},
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::OPT, "Block hash (required for multiple txids)"}
            },
            {RPCResult::Type::STR_HEX, "proof data"},
            {"gettxoutproof \"[\\\"txid\\\"]\" \"blockhash\""},
            gettxoutproof
        },
        {
            "verifytxoutproof",
            RPCCategory::BLOCKCHAIN,
            "Verify a merkle proof.\n"
            "Returns the txids proven by the proof, or empty array if invalid.",
            {
                {"proof", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Hex-encoded proof from gettxoutproof"}
            },
            {RPCResult::Type::ARR, "array of txids"},
            {"verifytxoutproof \"proof\""},
            verifytxoutproof
        },
        // Chain Management
        {
            "pruneblockchain",
            RPCCategory::BLOCKCHAIN,
            "Prune block data up to specified height.\n"
            "Keeps minimum 288 blocks from tip for reorg protection.",
            {
                {"height", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Prune blocks up to this height"}
            },
            {RPCResult::Type::OBJ, "prune result"},
            {"pruneblockchain 100000"},
            pruneblockchain
        },
        {
            "preciousblock",
            RPCCategory::BLOCKCHAIN,
            "Mark a block as precious.\n"
            "Used as a tie-breaker when comparing chains of equal work.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Block hash to mark as precious"}
            },
            {RPCResult::Type::NONE, ""},
            {"preciousblock \"blockhash\""},
            preciousblock
        },
        // UTXO/Block scanning
        {
            "scantxoutset",
            RPCCategory::BLOCKCHAIN,
            "Scan the UTXO set for entries matching given descriptors or addresses.\n"
            "Useful for discovering unspent outputs for wallet recovery.",
            {
                {"action", RPCArg::Type::STR, RPCArg::Flags::NONE, "'start' to begin scan, 'status' for progress, 'abort' to stop"},
                {"scanobjects", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Array of descriptors or addresses to scan for"}
            },
            {RPCResult::Type::OBJ, "scan results with unspents array"},
            {"scantxoutset \"start\" '[\"addr(int1q...)\"]'"},
            scantxoutset
        },
        {
            "scanblocks",
            RPCCategory::BLOCKCHAIN,
            "Scan blocks for transactions matching given descriptors or addresses.\n"
            "Uses block filters (BIP 157/158) if available for efficient scanning.",
            {
                {"action", RPCArg::Type::STR, RPCArg::Flags::NONE, "'start' to begin scan, 'status' for progress, 'abort' to stop"},
                {"scanobjects", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Array of descriptors or addresses to scan for"},
                {"start_height", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Height to start scanning from", "0"},
                {"stop_height", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Height to stop scanning at", "chain tip"},
                {"filtertype", RPCArg::Type::STR, RPCArg::Flags::OPT, "Filter type to use", "basic"}
            },
            {RPCResult::Type::OBJ, "scan results with relevant block hashes"},
            {"scanblocks \"start\" '[\"addr(int1q...)\"]' 0 1000"},
            scanblocks
        },
        {
            "getdeploymentinfo",
            RPCCategory::BLOCKCHAIN,
            "Returns information about softfork deployments.\n"
            "Shows status of consensus rule changes.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::OPT, "Block hash for deployment status (default: chain tip)"}
            },
            {RPCResult::Type::OBJ, "deployment information"},
            {"getdeploymentinfo", "getdeploymentinfo \"blockhash\""},
            getdeploymentinfo
        },
        // Fork Protection RPCs
        {
            "getforkstats",
            RPCCategory::BLOCKCHAIN,
            "Get fork protection statistics.\n"
            "Returns information about reorgs, checkpoint violations, and chain status.",
            {},
            {RPCResult::Type::OBJ, "fork statistics"},
            {"getforkstats"},
            getforkstats
        },
        {
            "getforkevents",
            RPCCategory::BLOCKCHAIN,
            "Get recent fork events.\n"
            "Returns a list of recent fork/reorg events for monitoring.",
            {
                {"count", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number of events to return (1-1000)", "10"}
            },
            {RPCResult::Type::ARR, "array of fork events"},
            {"getforkevents", "getforkevents 50"},
            getforkevents
        },
        {
            "getcheckpoints",
            RPCCategory::BLOCKCHAIN,
            "List all active checkpoints.\n"
            "Checkpoints are known-good block hashes that prevent deep reorgs past those points.",
            {},
            {RPCResult::Type::ARR, "array of checkpoints"},
            {"getcheckpoints"},
            getcheckpoints
        },
        {
            "addcheckpoint",
            RPCCategory::BLOCKCHAIN,
            "Add a custom checkpoint.\n"
            "The block must exist in the active chain at the specified height.",
            {
                {"height", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Block height"},
                {"hash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Block hash"},
                {"name", RPCArg::Type::STR, RPCArg::Flags::OPT, "Optional checkpoint name"}
            },
            {RPCResult::Type::BOOL, "success"},
            {"addcheckpoint 1000 \"blockhash\" \"milestone\""},
            addcheckpoint
        },
        {
            "lockchain",
            RPCCategory::BLOCKCHAIN,
            "Lock the chain to prevent all reorgs.\n"
            "WARNING: This prevents the node from following chain reorganizations.",
            {},
            {RPCResult::Type::BOOL, "success"},
            {"lockchain"},
            lockchain
        },
        {
            "unlockchain",
            RPCCategory::BLOCKCHAIN,
            "Unlock the chain to allow reorgs again.\n"
            "Reverses the effect of lockchain.",
            {},
            {RPCResult::Type::BOOL, "success"},
            {"unlockchain"},
            unlockchain
        },
        {
            "getreorghistory",
            RPCCategory::BLOCKCHAIN,
            "Get recent reorganization history.\n"
            "Returns detailed information about recent chain reorganizations.",
            {
                {"count", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number of entries to return (1-100)", "10"}
            },
            {RPCResult::Type::ARR, "array of reorg details"},
            {"getreorghistory", "getreorghistory 20"},
            getreorghistory
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
