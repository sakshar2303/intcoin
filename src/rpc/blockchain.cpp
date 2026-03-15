// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/blockchain.h>

#include <consensus/amount.h>
#include <consensus/params.h>
#include <consensus/validation.h>
#include <pow/difficulty.h>
#include <util/serialize.h>

#include <iomanip>
#include <set>
#include <sstream>

namespace rpc {

// Global chain state manager pointer (set during init)
// Note: Not static so it can be accessed by rawtransaction.cpp via extern
storage::ChainStateManager* g_chainman = nullptr;

void SetChainStateManager(storage::ChainStateManager* chainman)
{
    g_chainman = chainman;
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
    result.emplace_back("chain", JSONValue{"main"});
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
    if (request.paramCount() < 1 || !request.getParam(0).isInt()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing or invalid height parameter");
    }

    int64_t height = request.getParam(0).getInt();

    auto& chainman = GetChainman();

    if (height < 0 || height > chainman.ActiveHeight()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Block height out of range");
    }

    const auto* pindex = chainman.ActiveChain()[static_cast<int32_t>(height)];
    if (!pindex) {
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
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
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

    auto& chainman = GetChainman();
    const auto* pindex = chainman.GetBlockIndex(hash);

    if (!pindex) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Block not found");
    }

    CBlock block;
    auto location = pindex->location;
    if (!chainman.GetBlockStore().ReadBlock(location, block)) {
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
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid and/or n parameters");
    }

    if (!request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid txid");
    }

    std::string txidStr = request.getParam(0).getString();
    uint256 txid;
    txid.SetHex(txidStr);

    if (!request.getParam(1).isInt()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid vout index");
    }
    uint32_t n = static_cast<uint32_t>(request.getParam(1).getInt());

    auto& chainman = GetChainman();
    COutPoint outpoint(txid, n);

    auto coin = chainman.GetUTXOSet().GetCoin(outpoint);
    if (!coin) {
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
        if (checkLevel >= 0) {
            if (pindex->pprev && pindex->nHeight > 0) {
                // Verify the chain is connected (previous pointer valid)
                if (pindex->pprev->nHeight != pindex->nHeight - 1) {
                    return JSONValue{false};
                }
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
// Registration
// ============================================================================

void RegisterBlockchainRPCCommands(RPCServer& server)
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
                {"verbosity", RPCArg::Type::NUM, RPCArg::Flags::OPTIONAL, "0=hex, 1=json, 2=json with tx", "1"}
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
                {"verbose", RPCArg::Type::BOOL, RPCArg::Flags::OPTIONAL, "Return JSON or hex", "true"}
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
                {"checklevel", RPCArg::Type::NUM, RPCArg::Flags::OPTIONAL, "Verification level (0-4)", "3"},
                {"nblocks", RPCArg::Type::NUM, RPCArg::Flags::OPTIONAL, "Number of blocks to check", "6"}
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
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
