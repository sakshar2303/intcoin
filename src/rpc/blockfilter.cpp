// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

/**
 * Block Filter RPC Commands (BIP 157/158)
 *
 * Provides RPC commands for querying compact block filters:
 * - getblockfilter: Get block filter for a specific block
 * - getblockfilterheaders: Get range of filter headers
 * - getblockfiltercheckpoints: Get filter checkpoints for sync
 */

#include <rpc/blockfilter.h>

#include <blockfilter/blockfilter.h>
#include <blockfilter/blockfilterindex.h>
#include <rpc/server.h>
#include <rpc/util.h>
#include <util/strencodings.h>

namespace rpc {

// ============================================================================
// getblockfilter
// ============================================================================

JSONValue getblockfilter(const JSONRPCRequest& request)
{
    if (!blockfilter::IsBlockFilterIndexEnabled()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Block filter index is not enabled. Start with -blockfilterindex=1");
    }

    // Parse block hash parameter
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Missing or invalid block hash parameter");
    }

    std::string hashStr = request.getParam(0).getString();
    if (hashStr.size() != 64) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid block hash length");
    }

    auto hashBytes = util::ParseHex(hashStr);
    if (hashBytes.size() != 32) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid block hash hex");
    }

    uint256 blockHash;
    std::copy(hashBytes.begin(), hashBytes.end(), blockHash.begin());

    // Parse optional filter type (default: basic)
    blockfilter::FilterType filterType = blockfilter::FilterType::BASIC;
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        auto type = blockfilter::ParseFilterType(request.getParam(1).getString());
        if (!type) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Unknown filter type. Supported types: basic");
        }
        filterType = *type;
    }

    // Only basic filter is currently supported
    if (filterType != blockfilter::FilterType::BASIC) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Only 'basic' filter type is currently supported");
    }

    auto& index = blockfilter::GetBasicBlockFilterIndex();

    // Get the filter (need height for efficient lookup)
    // For now, we require the caller to know the height or we search
    auto filter = index.GetFilter(blockHash);
    if (!filter) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Block filter not found. Block may not be indexed yet.");
    }

    // Build response
    JSONObject result;
    result.emplace_back("filter", JSONValue{util::HexStr(filter->Serialize())});
    result.emplace_back("header", JSONValue{filter->ComputeHeader(uint256()).ToString()});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getblockfilterheaders (getcfheaders equivalent)
// ============================================================================

JSONValue getblockfilterheaders(const JSONRPCRequest& request)
{
    if (!blockfilter::IsBlockFilterIndexEnabled()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Block filter index is not enabled. Start with -blockfilterindex=1");
    }

    // Parse filter type (optional, default: basic)
    blockfilter::FilterType filterType = blockfilter::FilterType::BASIC;
    if (request.paramCount() >= 1 && request.getParam(0).isString()) {
        auto type = blockfilter::ParseFilterType(request.getParam(0).getString());
        if (!type) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Unknown filter type. Supported types: basic");
        }
        filterType = *type;
    }

    // Parse start height
    int32_t startHeight = 0;
    if (request.paramCount() >= 2) {
        if (request.getParam(1).isInt()) {
            startHeight = static_cast<int32_t>(request.getParam(1).getInt());
        } else {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid start height");
        }
    }

    // Parse stop height (or count)
    int32_t stopHeight = startHeight + 1999;  // Default: 2000 headers
    if (request.paramCount() >= 3) {
        if (request.getParam(2).isInt()) {
            stopHeight = static_cast<int32_t>(request.getParam(2).getInt());
        } else {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid stop height");
        }
    }

    if (startHeight < 0 || stopHeight < startHeight) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid height range");
    }

    // Limit to 2000 headers per request (BIP 157 limit)
    if (stopHeight - startHeight > 1999) {
        stopHeight = startHeight + 1999;
    }

    auto& index = blockfilter::GetBasicBlockFilterIndex();

    // Get headers
    auto headers = index.GetFilterHeaders(startHeight, stopHeight);

    // Build response
    JSONObject result;
    result.emplace_back("filter_type", JSONValue{blockfilter::GetFilterTypeName(filterType)});
    result.emplace_back("start_height", JSONValue{static_cast<int64_t>(startHeight)});

    // Previous filter header (for chaining verification)
    if (startHeight > 0) {
        uint256 prevHeader = index.GetFilterHeader(startHeight - 1);
        result.emplace_back("previous_filter_header", JSONValue{prevHeader.ToString()});
    } else {
        result.emplace_back("previous_filter_header", JSONValue{uint256().ToString()});
    }

    // Filter hashes
    JSONArray filterHashes;
    for (const auto& [hash, header] : headers) {
        filterHashes.push_back(JSONValue{hash.ToString()});
    }
    result.emplace_back("filter_hashes", JSONValue{std::move(filterHashes)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getblockfiltercheckpoints (getcfcheckpt equivalent)
// ============================================================================

JSONValue getblockfiltercheckpoints(const JSONRPCRequest& request)
{
    if (!blockfilter::IsBlockFilterIndexEnabled()) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR,
            "Block filter index is not enabled. Start with -blockfilterindex=1");
    }

    // Parse filter type (optional, default: basic)
    blockfilter::FilterType filterType = blockfilter::FilterType::BASIC;
    if (request.paramCount() >= 1 && request.getParam(0).isString()) {
        auto type = blockfilter::ParseFilterType(request.getParam(0).getString());
        if (!type) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Unknown filter type. Supported types: basic");
        }
        filterType = *type;
    }

    // Checkpoint interval (BIP 157: every 1000 blocks)
    constexpr int32_t CHECKPOINT_INTERVAL = 1000;

    auto& index = blockfilter::GetBasicBlockFilterIndex();
    int32_t bestHeight = index.GetBestBlockHeight();

    // Build checkpoints
    JSONObject result;
    result.emplace_back("filter_type", JSONValue{blockfilter::GetFilterTypeName(filterType)});

    JSONArray checkpoints;
    for (int32_t height = CHECKPOINT_INTERVAL - 1;
         height <= bestHeight;
         height += CHECKPOINT_INTERVAL) {

        uint256 header = index.GetFilterHeader(height);
        if (!header.IsNull()) {
            JSONObject cp;
            cp.emplace_back("height", JSONValue{static_cast<int64_t>(height)});
            cp.emplace_back("filter_header", JSONValue{header.ToString()});
            checkpoints.push_back(JSONValue{std::move(cp)});
        }
    }
    result.emplace_back("checkpoints", JSONValue{std::move(checkpoints)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Registration
// ============================================================================

void RegisterBlockFilterRPCCommands(RPCServer& server)
{
    std::vector<RPCCommand> commands = {
        {
            "getblockfilter",
            RPCCategory::BLOCKCHAIN,
            "Returns the block filter for a given block hash.",
            {
                {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "The block hash"},
                {"filtertype", RPCArg::Type::STR, RPCArg::Flags::OPT, "The filter type (default: basic)"}
            },
            {RPCResult::Type::OBJ, "filter object"},
            {"getblockfilter \"00000000c937983...\"", "getblockfilter \"00000000c937983...\" \"basic\""},
            getblockfilter
        },
        {
            "getblockfilterheaders",
            RPCCategory::BLOCKCHAIN,
            "Returns filter headers for a range of blocks.",
            {
                {"filtertype", RPCArg::Type::STR, RPCArg::Flags::OPT, "The filter type (default: basic)"},
                {"start_height", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Start height (default: 0)"},
                {"stop_height", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Stop height (default: start + 1999)"}
            },
            {RPCResult::Type::OBJ, "headers object"},
            {"getblockfilterheaders", "getblockfilterheaders \"basic\" 0 1999"},
            getblockfilterheaders
        },
        {
            "getblockfiltercheckpoints",
            RPCCategory::BLOCKCHAIN,
            "Returns filter header checkpoints for efficient sync.",
            {
                {"filtertype", RPCArg::Type::STR, RPCArg::Flags::OPT, "The filter type (default: basic)"}
            },
            {RPCResult::Type::OBJ, "checkpoints object"},
            {"getblockfiltercheckpoints"},
            getblockfiltercheckpoints
        }
    };

    for (auto& cmd : commands) {
        server.RegisterCommand(std::move(cmd));
    }
}

} // namespace rpc
