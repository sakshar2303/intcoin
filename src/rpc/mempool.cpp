// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/mempool.h>

#include <consensus/amount.h>
#include <sync/ibd.h>
#include <util/config.h>

#include <algorithm>
#include <cmath>

namespace rpc {

// Get the mempool from rawtransaction.cpp
mempool::Mempool* GetMempool();

static mempool::Mempool& EnsureMempool()
{
    auto* mp = GetMempool();
    if (!mp) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Mempool not initialized");
    }
    return *mp;
}

// ============================================================================
// Helper functions
// ============================================================================

static JSONObject MempoolEntryToJSON(const mempool::MempoolEntry* entry)
{
    JSONObject result;

    result.emplace_back("vsize", JSONValue{static_cast<int64_t>(entry->GetTxSize())});
    result.emplace_back("weight", JSONValue{static_cast<int64_t>(entry->GetTxWeight())});
    result.emplace_back("fee", JSONValue{static_cast<double>(entry->GetFee()) / COIN});
    result.emplace_back("modifiedfee", JSONValue{static_cast<double>(entry->GetModifiedFee()) / COIN});
    result.emplace_back("time", JSONValue{entry->GetTime()});
    result.emplace_back("height", JSONValue{static_cast<int64_t>(entry->GetHeight())});

    // Fee rate in int/vB
    double feeRate = entry->GetFeeRate();
    result.emplace_back("feerate", JSONValue{feeRate / COIN});

    // Ancestor info
    result.emplace_back("ancestorcount", JSONValue{static_cast<int64_t>(entry->GetAncestorCount())});
    result.emplace_back("ancestorsize", JSONValue{static_cast<int64_t>(entry->GetAncestorSize())});
    result.emplace_back("ancestorfees", JSONValue{static_cast<double>(entry->GetAncestorFee()) / COIN});

    // Descendant info
    result.emplace_back("descendantcount", JSONValue{static_cast<int64_t>(entry->GetDescendantCount())});
    result.emplace_back("descendantsize", JSONValue{static_cast<int64_t>(entry->GetDescendantSize())});
    result.emplace_back("descendantfees", JSONValue{static_cast<double>(entry->GetDescendantFee()) / COIN});

    // Depends (parent txids)
    JSONArray depends;
    for (const auto* parent : entry->GetParents()) {
        depends.push_back(JSONValue{parent->GetTxId().ToString()});
    }
    result.emplace_back("depends", JSONValue{std::move(depends)});

    // Spentby (child txids)
    JSONArray spentby;
    for (const auto* child : entry->GetChildren()) {
        spentby.push_back(JSONValue{child->GetTxId().ToString()});
    }
    result.emplace_back("spentby", JSONValue{std::move(spentby)});

    return result;
}

// ============================================================================
// getmempoolinfo
// ============================================================================

JSONValue getmempoolinfo(const JSONRPCRequest& request)
{
    auto& mempool = EnsureMempool();
    auto stats = mempool.GetStats();
    auto limits = mempool.GetLimits();

    JSONObject result;
    result.emplace_back("loaded", JSONValue{true});
    result.emplace_back("size", JSONValue{static_cast<int64_t>(stats.tx_count)});
    result.emplace_back("bytes", JSONValue{static_cast<int64_t>(stats.bytes)});
    result.emplace_back("usage", JSONValue{static_cast<int64_t>(stats.usage)});
    result.emplace_back("total_fee", JSONValue{static_cast<double>(stats.total_fee) / COIN});
    result.emplace_back("maxmempool", JSONValue{static_cast<int64_t>(limits.max_size)});
    result.emplace_back("mempoolminfee", JSONValue{stats.min_fee_rate / COIN});
    result.emplace_back("minrelaytxfee", JSONValue{static_cast<double>(DUST_THRESHOLD) / COIN});
    result.emplace_back("incrementalrelayfee", JSONValue{0.00001});
    result.emplace_back("unbroadcastcount", JSONValue{0});
    result.emplace_back("fullrbf", JSONValue{true});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getrawmempool
// ============================================================================

JSONValue getrawmempool(const JSONRPCRequest& request)
{
    auto& mempool = EnsureMempool();

    bool verbose = false;
    bool mempool_sequence = false;

    if (request.paramCount() >= 1 && request.getParam(0).isBool()) {
        verbose = request.getParam(0).getBool();
    }
    if (request.paramCount() >= 2 && request.getParam(1).isBool()) {
        mempool_sequence = request.getParam(1).getBool();
    }

    if (mempool_sequence) {
        // Return with sequence info
        JSONObject result;
        JSONArray txids;
        auto txs = mempool.GetSortedTxs();
        for (const auto& tx : txs) {
            txids.push_back(JSONValue{tx->GetHash().ToString()});
        }
        result.emplace_back("txids", JSONValue{std::move(txids)});
        result.emplace_back("mempool_sequence", JSONValue{0});
        return JSONValue{std::move(result)};
    }

    if (verbose) {
        // Return object with details
        JSONObject result;
        auto txs = mempool.GetSortedTxs();

        for (const auto& tx : txs) {
            const auto* entry = mempool.GetEntry(tx->GetHash());
            if (entry) {
                result.emplace_back(tx->GetHash().ToString(),
                    JSONValue{MempoolEntryToJSON(entry)});
            }
        }

        return JSONValue{std::move(result)};
    } else {
        // Return array of txids
        JSONArray result;
        auto txs = mempool.GetSortedTxs();

        for (const auto& tx : txs) {
            result.push_back(JSONValue{tx->GetHash().ToString()});
        }

        return JSONValue{std::move(result)};
    }
}

// ============================================================================
// getmempoolentry
// ============================================================================

JSONValue getmempoolentry(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid");
    }

    auto& mempool = EnsureMempool();

    uint256 txid;
    txid.SetHex(request.getParam(0).getString());

    const auto* entry = mempool.GetEntry(txid);
    if (!entry) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Transaction not in mempool");
    }

    return JSONValue{MempoolEntryToJSON(entry)};
}

// ============================================================================
// getmempoolancestors
// ============================================================================

JSONValue getmempoolancestors(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid");
    }

    auto& mempool = EnsureMempool();

    uint256 txid;
    txid.SetHex(request.getParam(0).getString());

    bool verbose = false;
    if (request.paramCount() >= 2 && request.getParam(1).isBool()) {
        verbose = request.getParam(1).getBool();
    }

    const auto* entry = mempool.GetEntry(txid);
    if (!entry) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Transaction not in mempool");
    }

    // Collect ancestors recursively
    std::set<const mempool::MempoolEntry*> ancestors;
    std::function<void(const mempool::MempoolEntry*)> collectAncestors;
    collectAncestors = [&](const mempool::MempoolEntry* e) {
        for (const auto* parent : e->GetParents()) {
            if (ancestors.insert(parent).second) {
                collectAncestors(parent);
            }
        }
    };
    collectAncestors(entry);

    if (verbose) {
        JSONObject result;
        for (const auto* ancestor : ancestors) {
            result.emplace_back(ancestor->GetTxId().ToString(),
                JSONValue{MempoolEntryToJSON(ancestor)});
        }
        return JSONValue{std::move(result)};
    } else {
        JSONArray result;
        for (const auto* ancestor : ancestors) {
            result.push_back(JSONValue{ancestor->GetTxId().ToString()});
        }
        return JSONValue{std::move(result)};
    }
}

// ============================================================================
// getmempooldescendants
// ============================================================================

JSONValue getmempooldescendants(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid");
    }

    auto& mempool = EnsureMempool();

    uint256 txid;
    txid.SetHex(request.getParam(0).getString());

    bool verbose = false;
    if (request.paramCount() >= 2 && request.getParam(1).isBool()) {
        verbose = request.getParam(1).getBool();
    }

    const auto* entry = mempool.GetEntry(txid);
    if (!entry) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Transaction not in mempool");
    }

    // Collect descendants recursively
    std::set<const mempool::MempoolEntry*> descendants;
    std::function<void(const mempool::MempoolEntry*)> collectDescendants;
    collectDescendants = [&](const mempool::MempoolEntry* e) {
        for (const auto* child : e->GetChildren()) {
            if (descendants.insert(child).second) {
                collectDescendants(child);
            }
        }
    };
    collectDescendants(entry);

    if (verbose) {
        JSONObject result;
        for (const auto* descendant : descendants) {
            result.emplace_back(descendant->GetTxId().ToString(),
                JSONValue{MempoolEntryToJSON(descendant)});
        }
        return JSONValue{std::move(result)};
    } else {
        JSONArray result;
        for (const auto* descendant : descendants) {
            result.push_back(JSONValue{descendant->GetTxId().ToString()});
        }
        return JSONValue{std::move(result)};
    }
}

// ============================================================================
// estimatesmartfee
// ============================================================================

JSONValue estimatesmartfee(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing conf_target");
    }

    int confTarget = 1;
    if (request.getParam(0).isInt()) {
        confTarget = static_cast<int>(request.getParam(0).getInt());
    }

    if (confTarget < 1 || confTarget > 1008) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid conf_target (1-1008)");
    }

    std::string estimateMode = "CONSERVATIVE";
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        estimateMode = request.getParam(1).getString();
    }

    // Simple fee estimation based on mempool state
    // In production, this would use historical data
    auto& mempool = EnsureMempool();
    auto stats = mempool.GetStats();

    // Base fee rate estimation
    // Higher conf target = lower fee acceptable
    double baseFeeRate = 0.00001;  // 1 sat/byte baseline

    // Adjust based on mempool fullness
    double mempoolFactor = 1.0;
    if (stats.bytes > 0) {
        double usage = static_cast<double>(stats.bytes) / (300 * 1024 * 1024);  // vs 300MB limit
        mempoolFactor = 1.0 + usage * 2.0;  // Up to 3x when mempool is full
    }

    // Adjust based on confirmation target
    double targetFactor = std::max(1.0, 6.0 / confTarget);

    // Conservative mode adds 25% buffer
    double modeFactor = (estimateMode == "CONSERVATIVE") ? 1.25 : 1.0;

    double feeRate = baseFeeRate * mempoolFactor * targetFactor * modeFactor;

    JSONObject result;
    result.emplace_back("feerate", JSONValue{feeRate});
    result.emplace_back("blocks", JSONValue{confTarget});

    // Fee estimation is unreliable during IBD because we don't have accurate
    // mempool data or recent fee history
    if (blocksync::IsInitialBlockDownload()) {
        result.emplace_back("warnings", JSONValue{"Fee estimation unreliable during initial block download"});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// savemempool
// ============================================================================

JSONValue savemempool(const JSONRPCRequest& request)
{
    auto& mp = EnsureMempool();

    // Get data directory from config
    auto datadir = util::GetConfig().GetDataDir();
    auto mempoolPath = datadir / "mempool.dat";

    if (!mp.SaveToDisk(mempoolPath)) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR,
            "Failed to save mempool to " + mempoolPath.string());
    }

    JSONObject result;
    result.emplace_back("filename", JSONValue{mempoolPath.string()});
    return JSONValue{std::move(result)};
}

// ============================================================================
// gettxspendingprevout
// ============================================================================

JSONValue gettxspendingprevout(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Missing or invalid outputs array");
    }

    auto& mempool = EnsureMempool();
    const auto& outputs = request.getParam(0).getArray();

    JSONArray result;
    for (const auto& output : outputs) {
        if (!output.isObject()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Each output must be an object with txid and vout");
        }

        const auto& obj = output.getObject();
        std::string txidStr;
        int vout = -1;

        for (const auto& [key, val] : obj) {
            if (key == "txid" && val.isString()) {
                txidStr = val.getString();
            } else if (key == "vout" && val.isInt()) {
                vout = static_cast<int>(val.getInt());
            }
        }

        // Validate required fields (vout initialized to -1, set only if found and valid)
        // lgtm[cpp/constant-comparison]: vout < 0 checks if the field was missing
        if (txidStr.empty() || vout < 0) {  // NOLINT(readability-simplify-boolean-expr)
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Each output must have txid (string) and vout (number >= 0)");
        }

        uint256 txid;
        txid.SetHex(txidStr);
        COutPoint outpoint(txid, static_cast<uint32_t>(vout));

        JSONObject entry;
        entry.emplace_back("txid", JSONValue{txidStr});
        entry.emplace_back("vout", JSONValue{vout});

        // Check if this outpoint is being spent by a mempool transaction
        auto* spender = mempool.GetSpender(outpoint);
        if (spender) {
            entry.emplace_back("spendingtxid", JSONValue{spender->GetTxId().ToString()});
        }

        result.push_back(JSONValue{std::move(entry)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getmempoolcluster (cluster linearization per BIP-431)
// ============================================================================

JSONValue getmempoolcluster(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid");
    }

    auto& mempool = EnsureMempool();

    uint256 txid;
    txid.SetHex(request.getParam(0).getString());

    const auto* entry = mempool.GetEntry(txid);
    if (!entry) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY,
            "Transaction not in mempool");
    }

    // Collect the cluster: all ancestors and descendants form a connected component
    // that must be mined together for optimal CPFP evaluation
    std::set<const mempool::MempoolEntry*> cluster;

    // Recursive helper to collect all connected transactions
    std::function<void(const mempool::MempoolEntry*)> collectCluster;
    collectCluster = [&](const mempool::MempoolEntry* e) {
        if (!cluster.insert(e).second) {
            return;  // Already visited
        }
        // Add parents
        for (const auto* parent : e->GetParents()) {
            collectCluster(parent);
        }
        // Add children
        for (const auto* child : e->GetChildren()) {
            collectCluster(child);
        }
    };

    collectCluster(entry);

    // Sort cluster by ancestor feerate for linearization
    std::vector<const mempool::MempoolEntry*> linearized(cluster.begin(), cluster.end());
    std::sort(linearized.begin(), linearized.end(),
        [](const mempool::MempoolEntry* a, const mempool::MempoolEntry* b) {
            // Sort by ancestor fee rate (descending)
            double aRate = (a->GetAncestorSize() > 0)
                ? static_cast<double>(a->GetAncestorFee()) / a->GetAncestorSize()
                : 0.0;
            double bRate = (b->GetAncestorSize() > 0)
                ? static_cast<double>(b->GetAncestorFee()) / b->GetAncestorSize()
                : 0.0;
            return aRate > bRate;
        });

    // Calculate cluster totals
    CAmount totalFee = 0;
    size_t totalSize = 0;
    for (const auto* e : cluster) {
        totalFee += e->GetFee();
        totalSize += e->GetTxSize();
    }

    JSONObject result;
    result.emplace_back("cluster_size", JSONValue{static_cast<int64_t>(cluster.size())});
    result.emplace_back("cluster_fee", JSONValue{static_cast<double>(totalFee) / COIN});
    result.emplace_back("cluster_vsize", JSONValue{static_cast<int64_t>(totalSize)});

    if (totalSize > 0) {
        double clusterFeeRate = static_cast<double>(totalFee) / totalSize;
        result.emplace_back("cluster_feerate", JSONValue{clusterFeeRate / COIN});
    } else {
        result.emplace_back("cluster_feerate", JSONValue{0.0});
    }

    // Linearized txids in mining order
    JSONArray txids;
    for (const auto* e : linearized) {
        txids.push_back(JSONValue{e->GetTxId().ToString()});
    }
    result.emplace_back("txids", JSONValue{std::move(txids)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Registration
// ============================================================================

/**
 * Register mempool RPC commands with the server.
 * Commands include: getmempoolinfo, getrawmempool, getmempoolentry,
 * getmempoolancestors, getmempooldescendants, estimatesmartfee,
 * savemempool, testmempoolaccept, getmempoolcluster, gettxspendingprevout.
 */
void RegisterMempoolRPCCommands(RPCServer& server)  // lgtm[cpp/poorly-documented-function]
{
    std::vector<RPCCommand> commands = {
        {
            "getmempoolinfo",
            RPCCategory::BLOCKCHAIN,
            "Returns details on the active state of the TX memory pool.",
            {},
            {RPCResult::Type::OBJ, "mempool info"},
            {"getmempoolinfo"},
            getmempoolinfo
        },
        {
            "getrawmempool",
            RPCCategory::BLOCKCHAIN,
            "Returns all transaction ids in memory pool.",
            {
                {"verbose", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include details", "false"},
                {"mempool_sequence", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include sequence", "false"},
            },
            {RPCResult::Type::ANY, "txids or details"},
            {"getrawmempool", "getrawmempool true"},
            getrawmempool
        },
        {
            "getmempoolentry",
            RPCCategory::BLOCKCHAIN,
            "Returns mempool data for given transaction.",
            {{"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID"}},
            {RPCResult::Type::OBJ, "mempool entry"},
            {"getmempoolentry \"txid\""},
            getmempoolentry
        },
        {
            "getmempoolancestors",
            RPCCategory::BLOCKCHAIN,
            "Returns all in-mempool ancestors.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID"},
                {"verbose", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include details", "false"},
            },
            {RPCResult::Type::ANY, "ancestor txids or details"},
            {"getmempoolancestors \"txid\""},
            getmempoolancestors
        },
        {
            "getmempooldescendants",
            RPCCategory::BLOCKCHAIN,
            "Returns all in-mempool descendants.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID"},
                {"verbose", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include details", "false"},
            },
            {RPCResult::Type::ANY, "descendant txids or details"},
            {"getmempooldescendants \"txid\""},
            getmempooldescendants
        },
        {
            "estimatesmartfee",
            RPCCategory::UTIL,
            "Estimates the approximate fee per kilobyte needed for a transaction.",
            {
                {"conf_target", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Confirmation target in blocks"},
                {"estimate_mode", RPCArg::Type::STR, RPCArg::Flags::OPT, "ECONOMICAL or CONSERVATIVE", "CONSERVATIVE"},
            },
            {RPCResult::Type::OBJ, "fee estimate"},
            {"estimatesmartfee 6", "estimatesmartfee 2 \"ECONOMICAL\""},
            estimatesmartfee
        },
        {
            "savemempool",
            RPCCategory::BLOCKCHAIN,
            "Dumps the mempool to disk.",
            {},
            {RPCResult::Type::OBJ, "result"},
            {"savemempool"},
            savemempool
        },
        {
            "gettxspendingprevout",
            RPCCategory::BLOCKCHAIN,
            "Returns mempool transactions spending the given outputs.",
            {
                {"outputs", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                    "Array of {\"txid\":\"hex\",\"vout\":n} objects"},
            },
            {RPCResult::Type::ARR, "spending info"},
            {"gettxspendingprevout [{\"txid\":\"abc...\",\"vout\":0}]"},
            gettxspendingprevout
        },
        {
            "getmempoolcluster",
            RPCCategory::BLOCKCHAIN,
            "Returns cluster of related transactions for CPFP evaluation (BIP-431).",
            {{"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID"}},
            {RPCResult::Type::OBJ, "cluster info with linearized txids"},
            {"getmempoolcluster \"txid\""},
            getmempoolcluster
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
