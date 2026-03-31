// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/mining.h>

#include <consensus/amount.h>
#include <consensus/validation.h>
#include <pow/pow.h>
#include <primitives/address.h>
#include <primitives/block.h>
#include <rpc/util.h>
#include <sync/ibd.h>
#include <util/logging.h>
#include <wallet/wallet.h>
#include <wallet/walletmanager.h>

#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace rpc {

// Global mining context
static MiningContext* g_mining_ctx = nullptr;

// =============================================================================
// Rate Limiter for getblocktemplate
// =============================================================================

/**
 * Rate limiter for CPU-intensive RPC calls.
 *
 * getblocktemplate is expensive because it:
 * 1. Reads the entire mempool
 * 2. Sorts transactions by fee rate
 * 3. Serializes all transactions for hex encoding
 *
 * Without rate limiting, rapid requests could cause DoS.
 */
class RPCRateLimiter {
public:
    /**
     * @param requests_per_second Maximum requests per second
     * @param burst_size Maximum burst size
     */
    RPCRateLimiter(double requests_per_second, size_t burst_size)
        : m_rate(requests_per_second)
        , m_burst(burst_size)
        , m_tokens(static_cast<double>(burst_size))
        , m_lastRefill(std::chrono::steady_clock::now())
    {}

    /**
     * Try to acquire a token.
     * @return true if allowed, false if rate limited
     */
    bool TryAcquire() {
        std::lock_guard lock(m_mutex);

        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - m_lastRefill).count();

        // Refill tokens
        m_tokens = std::min(static_cast<double>(m_burst), m_tokens + elapsed * m_rate);
        m_lastRefill = now;

        if (m_tokens >= 1.0) {
            m_tokens -= 1.0;
            return true;
        }

        return false;
    }

    /**
     * Get estimated wait time in milliseconds.
     */
    int64_t GetWaitTimeMs() const {
        std::lock_guard lock(m_mutex);
        if (m_tokens >= 1.0) return 0;
        return static_cast<int64_t>((1.0 - m_tokens) / m_rate * 1000);
    }

private:
    double m_rate;
    size_t m_burst;
    double m_tokens;
    std::chrono::steady_clock::time_point m_lastRefill;
    mutable std::mutex m_mutex;
};

// Rate limiter: 10 requests/second, burst of 20
static RPCRateLimiter g_blocktemplate_limiter(10.0, 20);

// Default longpoll timeout in seconds
static constexpr int64_t GBT_LONGPOLL_TIMEOUT_DEFAULT = 30;
// Maximum longpoll timeout to prevent resource exhaustion
static constexpr int64_t GBT_LONGPOLL_TIMEOUT_MAX = 300;

// Sets the global mining context for RPC operations.
// Note: The context object must outlive all RPC calls (typically program lifetime).
void SetMiningContext(MiningContext* ctx)
{
    g_mining_ctx = ctx; // lgtm [cpp/stack-address-escape]
}

MiningContext* GetMiningContext()
{
    return g_mining_ctx;
}

static MiningContext& EnsureMiningContext()
{
    if (!g_mining_ctx || !g_mining_ctx->IsValid()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Mining context not initialized");
    }
    return *g_mining_ctx;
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

static std::vector<uint8_t> HexDecode(const std::string& hex)
{
    std::vector<uint8_t> result;
    result.reserve(hex.length() / 2);

    for (size_t i = 0; i + 1 < hex.length(); i += 2) {
        uint8_t byte = 0;
        for (int j = 0; j < 2; ++j) {
            char c = hex[i + j];
            byte <<= 4;
            if (c >= '0' && c <= '9') byte |= (c - '0');
            else if (c >= 'a' && c <= 'f') byte |= (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') byte |= (c - 'A' + 10);
        }
        result.push_back(byte);
    }
    return result;
}

static double GetDifficulty(uint32_t nBits)
{
    // Calculate difficulty from compact target representation
    int shift = (nBits >> 24) & 0xff;
    double diff = static_cast<double>(0x0000ffff) / static_cast<double>(nBits & 0x00ffffff);

    while (shift < 29) {
        diff *= 256.0;
        shift++;
    }
    while (shift > 29) {
        diff /= 256.0;
        shift--;
    }

    return diff;
}

// Convert compact target (nBits) to full 256-bit target
static uint256 CompactToTarget(uint32_t nBits)
{
    uint32_t size = nBits >> 24;
    uint32_t word = nBits & 0x007fffff;

    uint256 target;
    target.SetNull();

    if (size <= 3) {
        word >>= 8 * (3 - size);
        std::memcpy(target.begin(), &word, sizeof(word));
    } else {
        std::memcpy(target.begin() + size - 3, &word, sizeof(word));
    }

    return target;
}

// ============================================================================
// getmininginfo
// ============================================================================

JSONValue getmininginfo(const JSONRPCRequest& request)
{
    auto& ctx = EnsureMiningContext();
    auto* tip = ctx.chainman->ActiveTip();

    JSONObject result;
    result.emplace_back("blocks", JSONValue{ctx.chainman->ActiveHeight()});
    result.emplace_back("currentblockweight", JSONValue{0});
    result.emplace_back("currentblocktx", JSONValue{0});

    double difficulty = 1.0;
    if (tip) {
        difficulty = GetDifficulty(tip->nBits);
    }
    result.emplace_back("difficulty", JSONValue{difficulty});

    // Network hash rate estimate
    double networkhashps = 0.0;
    if (tip && tip->nHeight > 0) {
        // Simple estimate based on difficulty and block time
        double blockTime = ctx.consensusParams.nPowTargetSpacing;
        networkhashps = difficulty * 4294967296.0 / blockTime;
    }
    result.emplace_back("networkhashps", JSONValue{networkhashps});

    result.emplace_back("pooledtx", JSONValue{
        ctx.mempool ? static_cast<int64_t>(ctx.mempool->Size()) : 0});

    result.emplace_back("chain", JSONValue{net::GetChainParams(net::GetSelectedChain()).networkName});
    result.emplace_back("warnings", JSONValue{""});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getnetworkhashps
// ============================================================================

JSONValue getnetworkhashps(const JSONRPCRequest& request)
{
    auto& ctx = EnsureMiningContext();

    int nBlocks = 120;
    int nHeight = -1;

    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        nBlocks = static_cast<int>(request.getParam(0).getInt());
    }
    if (request.paramCount() >= 2 && request.getParam(1).isInt()) {
        nHeight = static_cast<int>(request.getParam(1).getInt());
    }

    if (nBlocks < 1) {
        nBlocks = 1;
    }

    const auto* tip = ctx.chainman->ActiveTip();
    if (!tip) {
        return JSONValue{0.0};
    }

    int endHeight = (nHeight < 0) ? tip->nHeight : nHeight;
    int startHeight = std::max(0, endHeight - nBlocks);

    if (startHeight >= endHeight) {
        return JSONValue{0.0};
    }

    // Get block times
    const auto* endBlock = ctx.chainman->ActiveChain()[endHeight];
    const auto* startBlock = ctx.chainman->ActiveChain()[startHeight];

    if (!endBlock || !startBlock) {
        return JSONValue{0.0};
    }

    int64_t timeDiff = endBlock->GetBlockTime() - startBlock->GetBlockTime();
    if (timeDiff <= 0) {
        return JSONValue{0.0};
    }

    // Calculate total work over this period
    double totalWork = 0.0;
    for (int h = startHeight + 1; h <= endHeight; ++h) {
        const auto* block = ctx.chainman->ActiveChain()[h];
        if (block) {
            totalWork += GetDifficulty(block->nBits);
        }
    }

    // Hashrate = work * 2^32 / time
    double hashrate = totalWork * 4294967296.0 / timeDiff;

    return JSONValue{hashrate};
}

// ============================================================================
// getblocktemplate
// ============================================================================

JSONValue getblocktemplate(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
        "Entering getblocktemplate");

    // Check IBD first - this is the most common rejection reason and doesn't
    // require mining context. Check before EnsureMiningContext() so IBD error
    // is returned even if mining context isn't set up yet.
    if (blocksync::IsInitialBlockDownload()) {
        // Allow mining at low heights for fresh chain launch
        bool freshChain = false;
        if (g_mining_ctx && g_mining_ctx->IsValid() && g_mining_ctx->chainman) {
            const auto* tip = g_mining_ctx->chainman->ActiveTip();
            freshChain = tip && tip->nHeight <= 10000;
        }
        if (!freshChain) {
            logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
                "Rejected: node is in initial block download");
            throw JSONRPCError(RPCErrorCode::CLIENT_IN_INITIAL_DOWNLOAD,
                "INTcoin is in initial sync and waiting for blocks...");
        }
    }

    auto& ctx = EnsureMiningContext();
    const auto* tip = ctx.chainman->ActiveTip();

    if (!tip) {
        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
            "Rejected: chain not initialized (no tip)");
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Chain not initialized");
    }

    // =========================================================================
    // Longpolling support
    // =========================================================================
    //
    // If the request contains a "longpollid" field, block until the chain tip
    // changes or the mempool sequence advances past the provided value.
    // The longpollid format is: <first 16 hex chars of tip hash><mempool sequence>
    //
    if (request.paramCount() >= 1 && request.getParam(0).isObject()) {
        const auto& tmplReq = request.getParam(0);

        if (tmplReq.hasKey("longpollid") && tmplReq["longpollid"].isString()) {
            std::string longpollid = tmplReq["longpollid"].getString();

            logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
                "Longpoll request: id=" + longpollid);

            // Parse longpollid: first 16 hex chars = tip hash prefix, rest = mempool sequence
            uint64_t lpMempoolSeq = 0;
            std::string lpTipPrefix;

            if (longpollid.size() > 16) {
                lpTipPrefix = longpollid.substr(0, 16);
                try {
                    lpMempoolSeq = std::stoull(longpollid.substr(16));
                } catch (...) {
                    // Invalid sequence - treat as immediate return
                    lpMempoolSeq = 0;
                }
            }

            // Check if tip already changed since the longpollid was issued
            std::string currentTipPrefix = tip->GetBlockHash().ToString().substr(0, 16);
            if (currentTipPrefix == lpTipPrefix) {
                // Tip hasn't changed - wait for tip change or mempool activity
                int64_t timeoutSecs = GBT_LONGPOLL_TIMEOUT_DEFAULT;

                // Allow custom timeout from template_request
                if (tmplReq.hasKey("longpolltimeout") && tmplReq["longpolltimeout"].isInt()) {
                    timeoutSecs = tmplReq["longpolltimeout"].getInt();
                    if (timeoutSecs <= 0) timeoutSecs = GBT_LONGPOLL_TIMEOUT_DEFAULT;
                    if (timeoutSecs > GBT_LONGPOLL_TIMEOUT_MAX) timeoutSecs = GBT_LONGPOLL_TIMEOUT_MAX;
                }

                auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::seconds(timeoutSecs);

                uint64_t tipSeqAtStart = ctx.GetTipSequence();

                logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
                    "Longpoll waiting: timeout=" + std::to_string(timeoutSecs) +
                    "s mempool_seq=" + std::to_string(lpMempoolSeq));

                // Poll in 1-second intervals checking both tip and mempool
                while (std::chrono::steady_clock::now() < deadline) {
                    // Check tip change
                    if (ctx.GetTipSequence() > tipSeqAtStart) {
                        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
                            "Longpoll woke: tip changed");
                        break;
                    }

                    // Check mempool change
                    if (ctx.mempool && ctx.mempool->GetSequence() > lpMempoolSeq) {
                        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
                            "Longpoll woke: mempool changed (seq=" +
                            std::to_string(ctx.mempool->GetSequence()) + ")");
                        break;
                    }

                    // Wait on either tip or mempool change with short timeout
                    if (ctx.mempool) {
                        ctx.mempool->WaitForSequenceChange(lpMempoolSeq,
                            std::chrono::milliseconds(1000));
                    } else {
                        ctx.WaitForTipChange(tipSeqAtStart,
                            std::chrono::milliseconds(1000));
                    }
                }

                logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
                    "Longpoll finished, generating template");
            }

            // Refresh tip after waiting
            tip = ctx.chainman->ActiveTip();
            if (!tip) {
                throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Chain not initialized");
            }
        }
    }

    // Rate limiting to prevent DoS via expensive template generation
    if (!g_blocktemplate_limiter.TryAcquire()) {
        int64_t waitMs = g_blocktemplate_limiter.GetWaitTimeMs();
        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
            "Rate limited: wait_ms=" + std::to_string(waitMs));
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Rate limited. Try again in " + std::to_string(waitMs) + " ms");
    }

    logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:getblocktemplate",
        "Building template: tip_height=" + std::to_string(tip->nHeight) +
        " tip_hash=" + tip->GetBlockHash().ToString().substr(0, 16) + "...");

    JSONObject result;

    // Version
    result.emplace_back("version", JSONValue{1});

    // Previous block
    result.emplace_back("previousblockhash", JSONValue{tip->GetBlockHash().ToString()});

    // Transactions from mempool
    JSONArray transactions;
    CAmount totalFees = 0;

    if (ctx.mempool) {
        auto txs = ctx.mempool->GetSortedTxs();

        for (const auto& tx : txs) {
            const auto* entry = ctx.mempool->GetEntry(tx->GetHash());
            if (!entry) continue;

            JSONObject txObj;

            // Serialize transaction
            DataStream ss;
            ss << *tx;
            txObj.emplace_back("data", JSONValue{HexEncode(ss.data(), ss.size())});
            txObj.emplace_back("txid", JSONValue{tx->GetHash().ToString()});
            txObj.emplace_back("hash", JSONValue{tx->GetHash().ToString()});
            txObj.emplace_back("fee", JSONValue{entry->GetFee()});
            txObj.emplace_back("sigops", JSONValue{1});
            txObj.emplace_back("weight", JSONValue{static_cast<int64_t>(entry->GetTxWeight())});

            JSONArray depends;
            txObj.emplace_back("depends", JSONValue{std::move(depends)});

            transactions.push_back(JSONValue{std::move(txObj)});
            totalFees += entry->GetFee();
        }
    }
    result.emplace_back("transactions", JSONValue{std::move(transactions)});

    // Coinbase value (subsidy + fees)
    CAmount subsidy = GetBlockSubsidy(tip->nHeight + 1, ctx.consensusParams);
    result.emplace_back("coinbasevalue", JSONValue{subsidy + totalFees});

    // Compute the NEXT block's required difficulty (not current tip's)
    uint32_t nextBits = GetNextWorkRequired(tip, ctx.consensusParams);

    // Target
    uint256 target = CompactToTarget(nextBits);
    result.emplace_back("target", JSONValue{target.ToString()});

    // Bits (compact target)
    std::ostringstream bitsHex;
    bitsHex << std::hex << std::setw(8) << std::setfill('0') << nextBits;
    result.emplace_back("bits", JSONValue{bitsHex.str()});

    // Height
    result.emplace_back("height", JSONValue{tip->nHeight + 1});

    // Current time
    int64_t curTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    result.emplace_back("curtime", JSONValue{curTime});

    // Minimum time
    result.emplace_back("mintime", JSONValue{tip->GetMedianTimePast() + 1});

    // Mutable fields
    JSONArray mutable_arr;
    mutable_arr.push_back(JSONValue{"time"});
    mutable_arr.push_back(JSONValue{"transactions"});
    mutable_arr.push_back(JSONValue{"prevblock"});
    result.emplace_back("mutable", JSONValue{std::move(mutable_arr)});

    // Nonce range
    result.emplace_back("noncerange", JSONValue{"00000000ffffffff"});

    // Limits
    result.emplace_back("sigoplimit", JSONValue{80000});
    result.emplace_back("sizelimit", JSONValue{4000000});
    result.emplace_back("weightlimit", JSONValue{4000000});

    // Longpoll ID: first 16 hex chars of tip hash + mempool sequence
    {
        uint64_t mempoolSeq = ctx.mempool ? ctx.mempool->GetSequence() : 0;
        std::string longpollid = tip->GetBlockHash().ToString().substr(0, 16) +
            std::to_string(mempoolSeq);
        result.emplace_back("longpollid", JSONValue{longpollid});
    }

    // Capabilities
    JSONArray capabilities;
    capabilities.push_back(JSONValue{"proposal"});
    capabilities.push_back(JSONValue{"longpoll"});
    result.emplace_back("capabilities", JSONValue{std::move(capabilities)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// submitblock
// ============================================================================

JSONValue submitblock(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:submitblock",
        "Entering submitblock");

    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:submitblock",
            "Invalid params: missing block hex");
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing block hex");
    }

    auto& ctx = EnsureMiningContext();

    std::vector<uint8_t> blockData = HexDecode(request.getParam(0).getString());
    logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:submitblock",
        "Decoded block data: size=" + std::to_string(blockData.size()));

    CBlock block;
    try {
        DataStream ss(blockData);
        ss >> block;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:submitblock",
            "Failed to deserialize block: " + std::string(e.what()));
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR, "Failed to decode block");
    }

    uint256 blockHash = block.GetHash();
    logging::GetLogger().Info(logging::Category::NET, "rpc/mining.cpp:submitblock",
        "Received block submission: hash=" + blockHash.ToString());

    // Accept block
    storage::CBlockIndex* pindex = nullptr;
    bool accepted = ctx.chainman->AcceptBlock(std::make_shared<CBlock>(block), &pindex);

    if (!accepted) {
        logging::GetLogger().Warning(logging::Category::NET, "rpc/mining.cpp:submitblock",
            "Block rejected: hash=" + blockHash.ToString());
        return JSONValue{"rejected"};
    }

    // Activate best chain
    ctx.chainman->ActivateBestChain();

    int newHeight = pindex ? pindex->nHeight : -1;
    logging::GetLogger().Info(logging::Category::NET, "rpc/mining.cpp:submitblock",
        "Block accepted: hash=" + blockHash.ToString() + " height=" + std::to_string(newHeight));

    // Update IBD state - critical for block relay!
    // Without this, IsInitialBlockDownload() stays true and blocks aren't relayed.
    if (pindex) {
        blocksync::GetIBDState().UpdateTip(pindex->nHeight, pindex->GetBlockTime(), uint256());
        blocksync::GetIBDState().SetHeadersSynced(true);
    }

    // Relay block to P2P network
    if (ctx.relayBlockCallback) {
        logging::GetLogger().Info(logging::Category::NET, "rpc/mining.cpp:submitblock",
            "Relaying block to P2P network: hash=" + blockHash.ToString());
        ctx.relayBlockCallback(blockHash);
    } else {
        logging::GetLogger().Warning(logging::Category::NET, "rpc/mining.cpp:submitblock",
            "No relay callback set - block NOT relayed to peers");
    }

    return JSONValue{nullptr};
}

// ============================================================================
// submitheader
// ============================================================================

JSONValue submitheader(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing header hex");
    }

    auto& ctx = EnsureMiningContext();

    std::vector<uint8_t> headerData = HexDecode(request.getParam(0).getString());

    CBlockHeader header;
    try {
        DataStream ss(headerData);
        ss >> header;
    } catch (const std::exception& e) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR, "Failed to decode header");
    }

    // Accept header
    storage::CBlockIndex* pindex = nullptr;
    bool accepted = ctx.chainman->AcceptBlockHeader(header, &pindex);

    if (!accepted) {
        return JSONValue{"rejected"};
    }

    return JSONValue{nullptr};
}

// ============================================================================
// generatetoaddress
// ============================================================================

JSONValue generatetoaddress(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:generatetoaddress",
        "Entering generatetoaddress");

    if (request.paramCount() < 2) {
        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:generatetoaddress",
            "Invalid params: param_count=" + std::to_string(request.paramCount()));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing nblocks or address");
    }

    auto& ctx = EnsureMiningContext();

    int nBlocks = 1;
    if (request.getParam(0).isInt()) {
        nBlocks = static_cast<int>(request.getParam(0).getInt());
    }

    if (nBlocks < 0 || nBlocks > 500) {
        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:generatetoaddress",
            "Invalid nblocks: " + std::to_string(nBlocks));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "nblocks must be 0-500");
    }

    std::string addrStr;
    if (request.getParam(1).isString()) {
        addrStr = request.getParam(1).getString();
    }

    logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:generatetoaddress",
        "Generating blocks: nblocks=" + std::to_string(nBlocks) + " address=" + addrStr);

    // Decode address
    uint160 hash;
    bool isPubkeyHash;
    if (!DecodeHash160(addrStr, hash, isPubkeyHash)) {
        logging::GetLogger().Debug(logging::Category::RPC, "mining.cpp:generatetoaddress",
            "Invalid address format: " + addrStr);
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    wallet::CTxDestination dest;
    if (isPubkeyHash) {
        dest = wallet::CKeyID(hash);
    } else {
        dest = wallet::CScriptID(hash);
    }

    // Security: Limit maxTries to prevent excessive CPU usage
    static constexpr uint64_t MAX_TRIES_LIMIT = 100000000;  // 100 million
    uint64_t maxTries = 1000000;
    if (request.paramCount() >= 3 && request.getParam(2).isInt()) {
        int64_t rawTries = request.getParam(2).getInt();
        if (rawTries < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "maxtries must be non-negative");
        }
        maxTries = static_cast<uint64_t>(rawTries);
        if (maxTries > MAX_TRIES_LIMIT) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "maxtries exceeds maximum of " + std::to_string(MAX_TRIES_LIMIT));
        }
    }

    // Generate blocks
    JSONArray blockHashes;
    CScript coinbaseScript = wallet::GetScriptForDestination(dest);

    for (int i = 0; i < nBlocks; ++i) {
        const auto* tip = ctx.chainman->ActiveTip();
        if (!tip) {
            throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Chain tip not available");
        }

        // Create coinbase transaction
        CMutableTransaction coinbase;
        coinbase.nVersion = CTransaction::CURRENT_VERSION;
        coinbase.vin.resize(1);
        coinbase.vin[0].prevout = COutPoint();  // Null outpoint for coinbase

        // Coinbase input: height in scriptSig
        CScript coinbaseSig;
        coinbaseSig << (tip->nHeight + 1);
        coinbase.vin[0].scriptSig = std::vector<uint8_t>(coinbaseSig.begin(), coinbaseSig.end());

        // Coinbase output
        CAmount subsidy = GetBlockSubsidy(tip->nHeight + 1, ctx.consensusParams);
        coinbase.vout.emplace_back(subsidy, std::vector<uint8_t>(coinbaseScript.begin(), coinbaseScript.end()));

        // Create block
        CBlock block;
        block.nVersion = 1;
        block.hashPrevBlock = tip->GetBlockHash();
        block.nTime = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
        block.nBits = tip->nBits;
        block.nNonce = 0;

        // Add coinbase
        block.vtx.push_back(MakeTransactionRef(coinbase));

        // Add mempool transactions
        if (ctx.mempool) {
            auto txs = ctx.mempool->GetSortedTxs();
            for (const auto& tx : txs) {
                block.vtx.push_back(tx);
            }
        }

        // Calculate merkle root
        block.hashMerkleRoot = BlockMerkleRoot(block);

        // Mine the block using RandomX (ASIC-resistant PoW)
        bool found = mining::GetPoW().Mine(block, 0, static_cast<uint32_t>(std::min(maxTries, static_cast<uint64_t>(UINT32_MAX))));

        if (!found) {
            throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Could not find valid nonce");
        }

        // Submit block
        storage::CBlockIndex* pindex = nullptr;
        bool accepted = ctx.chainman->AcceptBlock(std::make_shared<CBlock>(block), &pindex);

        if (!accepted) {
            throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Block rejected");
        }

        ctx.chainman->ActivateBestChain();

        // Notify node of block connection (wallet, fee estimator, etc.)
        if (ctx.blockConnectedCallback && pindex) {
            LOG_INFO(logging::Category::MINING,
                logging::FormatLogMessage("generatetoaddress: calling blockConnectedCallback height=%d", pindex->nHeight));
            ctx.blockConnectedCallback(block, pindex->nHeight);
        } else {
            LOG_INFO(logging::Category::MINING,
                logging::FormatLogMessage("generatetoaddress: NO callback! cb=%d pindex=%d",
                    (bool)ctx.blockConnectedCallback, pindex != nullptr));
        }

        // Remove mined transactions from mempool
        if (ctx.mempool) {
            ctx.mempool->RemoveForBlock(block.vtx);
        }

        blockHashes.push_back(JSONValue{block.GetHash().ToString()});
    }

    return JSONValue{std::move(blockHashes)};
}

// ============================================================================
// generateblock
// ============================================================================

/**
 * generateblock "output" ["rawtx",...]
 *
 * Mine a block with specific transactions.
 *
 * Arguments:
 * 1. output   (string, required) The address to send the newly generated coins to.
 * 2. transactions (array, required) Array of hex-encoded raw transactions to include.
 *
 * Returns: (object) Block hash and hex
 */
JSONValue generateblock(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "generateblock \"output\" [\"rawtx\",...]\n"
            "\nMine a block with specific transactions.\n"
            "\nArguments:\n"
            "1. output         (string, required) Address for coinbase reward\n"
            "2. transactions   (array, required) Array of hex-encoded raw transactions\n"
        );
    }

    auto& ctx = EnsureMiningContext();

    if (!ctx.chainman) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Chain manager not available");
    }

    // Parse output address
    if (!request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "output must be a string");
    }
    std::string addressStr = request.getParam(0).getString();

    auto destOpt = wallet::WalletManager::ParseAddress(addressStr);
    if (!destOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }
    wallet::CTxDestination dest = *destOpt;

    // Parse transactions array
    if (!request.getParam(1).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "transactions must be an array");
    }
    const auto& txArray = request.getParam(1).getArray();

    // Decode transactions
    std::vector<CTransactionRef> transactions;
    CAmount totalFees = 0;

    for (size_t i = 0; i < txArray.size(); ++i) {
        if (!txArray[i].isString()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Transaction " + std::to_string(i) + " must be a hex string");
        }

        std::string txHex = txArray[i].getString();

        // Decode hex using strtoul
        std::vector<uint8_t> txData;
        if (txHex.size() % 2 != 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Invalid hex for transaction " + std::to_string(i));
        }
        txData.reserve(txHex.size() / 2);
        for (size_t j = 0; j < txHex.size(); j += 2) {
            char hexByte[3] = {txHex[j], txHex[j + 1], '\0'};
            char* endptr;
            unsigned long byte = std::strtoul(hexByte, &endptr, 16);
            if (endptr != hexByte + 2 || byte > 255) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                    "Invalid hex character in transaction " + std::to_string(i));
            }
            txData.push_back(static_cast<uint8_t>(byte));
        }

        // Deserialize transaction
        try {
            DataStream ss(txData);
            CMutableTransaction mtx;
            ss >> mtx;
            transactions.push_back(MakeTransactionRef(std::move(mtx)));
        } catch (const std::exception& e) {
            throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
                "Failed to decode transaction " + std::to_string(i) + ": " + e.what());
        }
    }

    // Get chain tip
    const auto* tip = ctx.chainman->ActiveTip();
    if (!tip) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Chain tip not available");
    }

    // Calculate fees from transactions (need UTXOs)
    // For now, assume fees are included correctly by the caller
    // In production, we'd validate each tx's inputs exist and compute fees

    // Create coinbase transaction
    CScript coinbaseScript = wallet::GetScriptForDestination(dest);
    CMutableTransaction coinbase;
    coinbase.nVersion = CTransaction::CURRENT_VERSION;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout = COutPoint();  // Null outpoint for coinbase

    // Coinbase input: height in scriptSig
    CScript coinbaseSig;
    coinbaseSig << (tip->nHeight + 1);
    coinbase.vin[0].scriptSig = std::vector<uint8_t>(coinbaseSig.begin(), coinbaseSig.end());

    // Coinbase output (subsidy + fees)
    CAmount subsidy = GetBlockSubsidy(tip->nHeight + 1, ctx.consensusParams);
    coinbase.vout.emplace_back(subsidy + totalFees,
        std::vector<uint8_t>(coinbaseScript.begin(), coinbaseScript.end()));

    // Create block
    CBlock block;
    block.nVersion = 1;
    block.hashPrevBlock = tip->GetBlockHash();
    block.nTime = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
    block.nBits = tip->nBits;
    block.nNonce = 0;

    // Add coinbase first
    block.vtx.push_back(MakeTransactionRef(coinbase));

    // Add the specified transactions
    for (const auto& tx : transactions) {
        block.vtx.push_back(tx);
    }

    // Calculate merkle root
    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Mine the block (find valid nonce)
    // Mine the block using RandomX (ASIC-resistant PoW)
    static constexpr uint32_t MAX_TRIES = 1000000;
    bool found = mining::GetPoW().Mine(block, 0, MAX_TRIES);

    if (!found) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Could not find valid nonce within " + std::to_string(MAX_TRIES) + " tries");
    }

    // Submit block
    storage::CBlockIndex* pindex = nullptr;
    bool accepted = ctx.chainman->AcceptBlock(std::make_shared<CBlock>(block), &pindex);

    if (!accepted) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Block rejected");
    }

    ctx.chainman->ActivateBestChain();

    // Remove mined transactions from mempool if present
    if (ctx.mempool) {
        ctx.mempool->RemoveForBlock(block.vtx);
    }

    // Serialize block to hex
    DataStream ss;
    ss << block;
    std::string blockHex;
    blockHex.reserve(ss.size() * 2);
    for (uint8_t byte : ss) {
        char buf[3];
        std::snprintf(buf, sizeof(buf), "%02x", byte);
        blockHex += buf;
    }

    JSONObject result;
    result.emplace_back("hash", JSONValue{block.GetHash().ToString()});
    result.emplace_back("hex", JSONValue{blockHex});

    return JSONValue{std::move(result)};
}

// ============================================================================
// prioritisetransaction
// ============================================================================

JSONValue prioritisetransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 3) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "prioritisetransaction \"txid\" dummy fee_delta\n"
            "\nAccepts the transaction into mined blocks at a higher (or lower) priority.\n"
            "\nArguments:\n"
            "1. txid        (string, required) The transaction id.\n"
            "2. dummy       (numeric, optional) API-compatibility for priority. Ignored.\n"
            "3. fee_delta   (numeric, required) The fee value (in base units) to add (or subtract, if negative).\n"
            "                The fee is not actually paid, only the algorithm for selecting transactions into a block\n"
            "                considers the transaction as it would have paid a higher (or lower) fee.\n"
        );
    }

    auto& ctx = EnsureMiningContext();

    if (!ctx.mempool) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Mempool not available");
    }

    // Parse txid
    if (!request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "txid must be a string");
    }
    uint256 txid;
    txid.SetHex(request.getParam(0).getString());

    // Param 1 (dummy) is ignored for API compatibility with Bitcoin Core

    // Parse fee_delta
    CAmount fee_delta = 0;
    if (request.getParam(2).isInt()) {
        fee_delta = request.getParam(2).getInt();
    } else if (request.getParam(2).isDouble()) {
        // Round to nearest base unit
        fee_delta = static_cast<CAmount>(request.getParam(2).getDouble());
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "fee_delta must be a number");
    }

    // Apply the priority
    bool success = ctx.mempool->PrioritiseTx(txid, fee_delta);

    // Transaction might not be in mempool yet - that's okay per Bitcoin Core behavior.
    // The mempool stores pending priority deltas in m_fee_deltas and applies them
    // automatically when the transaction enters the mempool. These deltas are
    // cumulative across multiple calls and persisted across restarts.
    (void)success;

    return JSONValue{true};
}

// ============================================================================
// Registration
// ============================================================================

void RegisterMiningRPCCommands(RPCServer& server)
{
    std::vector<RPCCommand> commands = {
        {
            "getmininginfo",
            RPCCategory::MINING,
            "Returns mining-related information.",
            {},
            {RPCResult::Type::OBJ, "mining info"},
            {"getmininginfo"},
            getmininginfo
        },
        {
            "getnetworkhashps",
            RPCCategory::MINING,
            "Returns the estimated network hashes per second.",
            {
                {"nblocks", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Blocks to average", "120"},
                {"height", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Height to estimate at", "-1"},
            },
            {RPCResult::Type::NUM, "hashes per second"},
            {"getnetworkhashps", "getnetworkhashps 120 -1"},
            getnetworkhashps
        },
        {
            "getblocktemplate",
            RPCCategory::MINING,
            "Returns data needed to construct a block.",
            {
                {"template_request", RPCArg::Type::OBJ, RPCArg::Flags::OPT, "Template request"},
            },
            {RPCResult::Type::OBJ, "block template"},
            {"getblocktemplate"},
            getblocktemplate
        },
        {
            "submitblock",
            RPCCategory::MINING,
            "Attempts to submit new block to network.",
            {
                {"hexdata", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Block data in hex"},
                {"dummy", RPCArg::Type::STR, RPCArg::Flags::OPT, "Unused"},
            },
            {RPCResult::Type::ANY, "null or error string"},
            {"submitblock \"hex\""},
            submitblock
        },
        {
            "submitheader",
            RPCCategory::MINING,
            "Submits a raw block header.",
            {{"hexdata", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Header in hex"}},
            {RPCResult::Type::ANY, "null or error string"},
            {"submitheader \"hex\""},
            submitheader
        },
        {
            "generatetoaddress",
            RPCCategory::GENERATING,
            "Mine blocks immediately to a specified address (regtest only).",
            {
                {"nblocks", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Number of blocks"},
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Mining address"},
                {"maxtries", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Max attempts", "1000000"},
            },
            {RPCResult::Type::ARR, "block hashes"},
            {"generatetoaddress 1 \"int1q...\""},
            generatetoaddress
        },
        {
            "generateblock",
            RPCCategory::GENERATING,
            "Mine a block with specific transactions.",
            {
                {"output", RPCArg::Type::OBJ, RPCArg::Flags::NONE, "Coinbase output"},
                {"transactions", RPCArg::Type::ARR, RPCArg::Flags::NONE, "Transactions to include"},
            },
            {RPCResult::Type::OBJ, "block info"},
            {"generateblock \"{...}\" \"[...]\""},
            generateblock
        },
        {
            "prioritisetransaction",
            RPCCategory::MINING,
            "Accepts the transaction into mined blocks at a higher or lower priority.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID"},
                {"dummy", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Unused"},
                {"fee_delta", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Fee delta in base units"},
            },
            {RPCResult::Type::BOOL, "true"},
            {"prioritisetransaction \"txid\" 0 10000"},
            prioritisetransaction
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
