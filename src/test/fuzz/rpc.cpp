// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <rpc/request.h>

#include <string>

// ============================================================================
// RPC Command Parsing Fuzz Targets
// ============================================================================

/**
 * Fuzz JSON-RPC request parsing from raw strings.
 */
FUZZ_TARGET(rpc_parse_request) {
    auto data = fdp.ConsumeRemainingBytes();
    if (data.empty()) return;

    try {
        std::string jsonStr(data.begin(), data.end());

        // Parse should handle arbitrary input without crashing
        auto request = rpc::JSONRPCRequest::parse(jsonStr);

        if (request) {
            // Access fields - should not crash
            std::string method = request->method;
            (void)method;

            bool isNull = request->params.isNull();
            bool isArray = request->params.isArray();
            bool isObject = request->params.isObject();
            (void)isNull;
            (void)isArray;
            (void)isObject;

            // Check id type
            bool idIsNull = request->id.isNull();
            bool idIsInt = request->id.isInt();
            bool idIsString = request->id.isString();
            (void)idIsNull;
            (void)idIsInt;
            (void)idIsString;
        }

    } catch (const std::exception&) {
        // Expected for malformed JSON
    }
}

/**
 * Fuzz JSONValue construction and type checking.
 */
FUZZ_TARGET(rpc_json_value) {
    if (fdp.RemainingBytes() < 2) return;

    try {
        uint8_t typeSelector = fdp.ConsumeIntegral<uint8_t>() % 7;

        rpc::JSONValue value;

        switch (typeSelector) {
        case 0:
            value = rpc::JSONValue(nullptr);
            break;
        case 1:
            value = rpc::JSONValue(fdp.ConsumeBool());
            break;
        case 2:
            value = rpc::JSONValue(fdp.ConsumeIntegral<int64_t>());
            break;
        case 3: {
            // Double from raw bits
            uint64_t bits = fdp.ConsumeIntegral<uint64_t>();
            double d;
            std::memcpy(&d, &bits, sizeof(d));
            // Skip NaN/Inf to avoid JSON serialization issues
            if (std::isfinite(d)) {
                value = rpc::JSONValue(d);
            }
            break;
        }
        case 4:
            value = rpc::JSONValue(fdp.ConsumeString(256));
            break;
        case 5: {
            // Array
            rpc::JSONArray arr;
            int count = fdp.ConsumeIntegralInRange<int>(0, 20);
            for (int i = 0; i < count && fdp.RemainingBytes() >= 1; ++i) {
                arr.push_back(rpc::JSONValue(fdp.ConsumeIntegral<int64_t>()));
            }
            value = rpc::JSONValue(std::move(arr));
            break;
        }
        case 6: {
            // Object
            rpc::JSONObject obj;
            int count = fdp.ConsumeIntegralInRange<int>(0, 20);
            for (int i = 0; i < count && fdp.RemainingBytes() >= 4; ++i) {
                std::string key = fdp.ConsumeString(32);
                rpc::JSONValue val(fdp.ConsumeIntegral<int64_t>());
                obj.push_back({key, val});
            }
            value = rpc::JSONValue(std::move(obj));
            break;
        }
        }

        // Type checks should not crash
        (void)value.isNull();
        (void)value.isBool();
        (void)value.isInt();
        (void)value.isDouble();
        (void)value.isNumber();
        (void)value.isString();
        (void)value.isArray();
        (void)value.isObject();

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz various JSON-RPC method names with random params.
 */
FUZZ_TARGET(rpc_method_params) {
    if (fdp.RemainingBytes() < 8) return;

    try {
        // Known RPC methods to test parsing
        static const char* methods[] = {
            "getblockchaininfo", "getbestblockhash", "getblockcount",
            "getblockhash", "getblock", "getblockheader",
            "gettxout", "getmempoolinfo", "getrawmempool",
            "getnetworkinfo", "getpeerinfo", "getmininginfo",
            "getwalletinfo", "getnewaddress", "getbalance",
            "sendtoaddress", "validateaddress", "help", "stop",
            "estimatesmartfee", "signmessage", "verifymessage",
            "decoderawtransaction", "decodescript",
        };

        int methodIdx = fdp.ConsumeIntegralInRange<int>(0, 23);
        std::string method = methods[methodIdx];

        // Build a JSON-RPC request string
        std::string request = "{\"jsonrpc\":\"2.0\",\"method\":\"" + method + "\",\"params\":";

        // Random params
        uint8_t paramType = fdp.ConsumeIntegral<uint8_t>() % 3;
        if (paramType == 0) {
            request += "[]";
        } else if (paramType == 1) {
            request += "[";
            int count = fdp.ConsumeIntegralInRange<int>(0, 5);
            for (int i = 0; i < count; ++i) {
                if (i > 0) request += ",";
                request += "\"" + fdp.ConsumeString(64) + "\"";
            }
            request += "]";
        } else {
            request += "{}";
        }

        request += ",\"id\":" + std::to_string(fdp.ConsumeIntegral<int32_t>()) + "}";

        auto parsed = rpc::JSONRPCRequest::parse(request);
        if (parsed) {
            (void)parsed->method;
        }

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}
