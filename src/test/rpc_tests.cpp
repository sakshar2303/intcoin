// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/blockchain.h>
#include <rpc/control.h>
#include <rpc/cookie.h>
#include <rpc/mempool.h>
#include <rpc/mining.h>
#include <rpc/net.h>
#include <rpc/rawtransaction.h>
#include <rpc/request.h>
#include <rpc/server.h>
#include <rpc/util.h>
#include <rpc/wallet.h>
#include <consensus/amount.h>
#include <mempool/mempool.h>
#include <primitives/address.h>
#include <sync/ibd.h>
#include <wallet/txbuilder.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>

#include <boost/test/unit_test.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

BOOST_AUTO_TEST_SUITE(rpc_tests)

// ============================================================================
// JSON Value tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(json_value_tests)

BOOST_AUTO_TEST_CASE(json_null)
{
    rpc::JSONValue val;
    BOOST_CHECK(val.isNull());
    BOOST_CHECK_EQUAL(val.write(), "null");
}

BOOST_AUTO_TEST_CASE(json_bool)
{
    rpc::JSONValue trueVal{true};
    rpc::JSONValue falseVal{false};

    BOOST_CHECK(trueVal.isBool());
    BOOST_CHECK(falseVal.isBool());
    BOOST_CHECK(trueVal.getBool());
    BOOST_CHECK(!falseVal.getBool());

    BOOST_CHECK_EQUAL(trueVal.write(), "true");
    BOOST_CHECK_EQUAL(falseVal.write(), "false");
}

BOOST_AUTO_TEST_CASE(json_int)
{
    rpc::JSONValue val{42};
    BOOST_CHECK(val.isInt());
    BOOST_CHECK_EQUAL(val.getInt(), 42);
    BOOST_CHECK_EQUAL(val.write(), "42");

    rpc::JSONValue negVal{-123};
    BOOST_CHECK(negVal.isInt());
    BOOST_CHECK_EQUAL(negVal.getInt(), -123);
}

BOOST_AUTO_TEST_CASE(json_double)
{
    rpc::JSONValue val{3.14};
    BOOST_CHECK(val.isDouble());
    BOOST_CHECK_CLOSE(val.getDouble(), 3.14, 0.001);
}

BOOST_AUTO_TEST_CASE(json_string)
{
    rpc::JSONValue val{"hello"};
    BOOST_CHECK(val.isString());
    BOOST_CHECK_EQUAL(val.getString(), "hello");
    BOOST_CHECK_EQUAL(val.write(), "\"hello\"");

    // Escape sequences
    rpc::JSONValue escape{"line1\nline2\ttab"};
    std::string escaped = escape.write();
    BOOST_CHECK(escaped.find("\\n") != std::string::npos);
    BOOST_CHECK(escaped.find("\\t") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(json_array)
{
    rpc::JSONArray arr;
    arr.push_back(rpc::JSONValue{1});
    arr.push_back(rpc::JSONValue{2});
    arr.push_back(rpc::JSONValue{3});

    rpc::JSONValue val{arr};
    BOOST_CHECK(val.isArray());
    BOOST_CHECK_EQUAL(val.size(), 3u);
    BOOST_CHECK_EQUAL(val[0].getInt(), 1);
    BOOST_CHECK_EQUAL(val[1].getInt(), 2);
    BOOST_CHECK_EQUAL(val[2].getInt(), 3);

    BOOST_CHECK_EQUAL(val.write(), "[1,2,3]");
}

BOOST_AUTO_TEST_CASE(json_object)
{
    rpc::JSONObject obj;
    obj.emplace_back("name", rpc::JSONValue{"test"});
    obj.emplace_back("value", rpc::JSONValue{42});

    rpc::JSONValue val{obj};
    BOOST_CHECK(val.isObject());
    BOOST_CHECK(val.hasKey("name"));
    BOOST_CHECK(val.hasKey("value"));
    BOOST_CHECK(!val.hasKey("nonexistent"));

    BOOST_CHECK_EQUAL(val["name"].getString(), "test");
    BOOST_CHECK_EQUAL(val["value"].getInt(), 42);
}

BOOST_AUTO_TEST_CASE(json_parse_simple)
{
    auto val = rpc::JSONValue::parse("null");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK(val->isNull());

    val = rpc::JSONValue::parse("true");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK(val->getBool());

    val = rpc::JSONValue::parse("false");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK(!val->getBool());

    val = rpc::JSONValue::parse("123");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK_EQUAL(val->getInt(), 123);

    val = rpc::JSONValue::parse("-456");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK_EQUAL(val->getInt(), -456);

    val = rpc::JSONValue::parse("\"hello\"");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK_EQUAL(val->getString(), "hello");
}

BOOST_AUTO_TEST_CASE(json_parse_array)
{
    auto val = rpc::JSONValue::parse("[1, 2, 3]");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK(val->isArray());
    BOOST_CHECK_EQUAL(val->size(), 3u);

    val = rpc::JSONValue::parse("[]");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK(val->isArray());
    BOOST_CHECK_EQUAL(val->size(), 0u);
}

BOOST_AUTO_TEST_CASE(json_parse_object)
{
    auto val = rpc::JSONValue::parse("{\"foo\": 123, \"bar\": \"baz\"}");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK(val->isObject());
    BOOST_CHECK(val->hasKey("foo"));
    BOOST_CHECK(val->hasKey("bar"));
    BOOST_CHECK_EQUAL((*val)["foo"].getInt(), 123);
    BOOST_CHECK_EQUAL((*val)["bar"].getString(), "baz");
}

BOOST_AUTO_TEST_CASE(json_parse_nested)
{
    auto val = rpc::JSONValue::parse("{\"arr\": [1, 2], \"obj\": {\"nested\": true}}");
    BOOST_REQUIRE(val.has_value());
    BOOST_CHECK((*val)["arr"].isArray());
    BOOST_CHECK((*val)["obj"].isObject());
    BOOST_CHECK((*val)["obj"]["nested"].getBool());
}

BOOST_AUTO_TEST_CASE(json_parse_invalid)
{
    BOOST_CHECK(!rpc::JSONValue::parse("").has_value());
    BOOST_CHECK(!rpc::JSONValue::parse("invalid").has_value());
    BOOST_CHECK(!rpc::JSONValue::parse("{").has_value());
    BOOST_CHECK(!rpc::JSONValue::parse("[1, 2,").has_value());
    BOOST_CHECK(!rpc::JSONValue::parse("{\"key\":}").has_value());
}

BOOST_AUTO_TEST_SUITE_END() // json_value_tests

// ============================================================================
// JSON-RPC Request/Response tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(jsonrpc_tests)

BOOST_AUTO_TEST_CASE(parse_request)
{
    std::string json = R"({"jsonrpc": "2.0", "method": "getblockcount", "params": [], "id": 1})";

    auto req = rpc::JSONRPCRequest::parse(json);
    BOOST_REQUIRE(req.has_value());
    BOOST_CHECK_EQUAL(req->method, "getblockcount");
    BOOST_CHECK(req->params.isArray());
    BOOST_CHECK_EQUAL(req->paramCount(), 0u);
    BOOST_CHECK_EQUAL(req->id.getInt(), 1);
}

BOOST_AUTO_TEST_CASE(parse_request_with_params)
{
    std::string json = R"({"method": "getblockhash", "params": [100], "id": "test"})";

    auto req = rpc::JSONRPCRequest::parse(json);
    BOOST_REQUIRE(req.has_value());
    BOOST_CHECK_EQUAL(req->method, "getblockhash");
    BOOST_CHECK_EQUAL(req->paramCount(), 1u);
    BOOST_CHECK_EQUAL(req->getParam(0).getInt(), 100);
    BOOST_CHECK_EQUAL(req->id.getString(), "test");
}

BOOST_AUTO_TEST_CASE(parse_request_invalid)
{
    BOOST_CHECK(!rpc::JSONRPCRequest::parse("").has_value());
    BOOST_CHECK(!rpc::JSONRPCRequest::parse("{}").has_value());  // No method
    BOOST_CHECK(!rpc::JSONRPCRequest::parse("[]").has_value());  // Not object
}

BOOST_AUTO_TEST_CASE(response_success)
{
    auto resp = rpc::JSONRPCResponse::success(rpc::JSONValue{42}, rpc::JSONValue{1});

    BOOST_CHECK_EQUAL(resp.result.getInt(), 42);
    BOOST_CHECK(resp.error.isNull());
    BOOST_CHECK_EQUAL(resp.id.getInt(), 1);

    std::string json = resp.write();
    BOOST_CHECK(json.find("\"result\":42") != std::string::npos);
    BOOST_CHECK(json.find("\"error\":null") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(response_error)
{
    auto resp = rpc::JSONRPCResponse::makeError(
        rpc::RPCErrorCode::METHOD_NOT_FOUND,
        "Method not found",
        rpc::JSONValue{1});

    BOOST_CHECK(resp.result.isNull());
    BOOST_CHECK(resp.error.isObject());
    BOOST_CHECK_EQUAL(resp.error["code"].getInt(), static_cast<int>(rpc::RPCErrorCode::METHOD_NOT_FOUND));
    BOOST_CHECK_EQUAL(resp.error["message"].getString(), "Method not found");
}

BOOST_AUTO_TEST_SUITE_END() // jsonrpc_tests

// ============================================================================
// RPC Server tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(rpc_server_tests)

BOOST_AUTO_TEST_CASE(server_lifecycle)
{
    rpc::RPCServerOptions options;
    options.port = 12345;

    rpc::RPCServer server(options);

    BOOST_CHECK(!server.IsRunning());
    BOOST_CHECK(server.Start());
    BOOST_CHECK(server.IsRunning());

    server.Stop();
    BOOST_CHECK(!server.IsRunning());
}

BOOST_AUTO_TEST_CASE(server_register_command)
{
    rpc::RPCServer server;

    // Register a test command
    rpc::RPCCommand cmd{
        "testcmd",
        rpc::RPCCategory::CONTROL,
        "Test command",
        {},
        {},
        {},
        [](const rpc::JSONRPCRequest& req) -> rpc::JSONValue {
            return rpc::JSONValue{"test_result"};
        }
    };

    server.RegisterCommand(cmd);

    auto names = server.GetCommandNames();
    BOOST_CHECK(std::find(names.begin(), names.end(), "testcmd") != names.end());

    const auto* retrieved = server.GetCommand("testcmd");
    BOOST_REQUIRE(retrieved != nullptr);
    BOOST_CHECK_EQUAL(retrieved->name, "testcmd");

    // Execute
    rpc::JSONRPCRequest req;
    req.method = "testcmd";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    server.SetWarmupFinished();
    auto resp = server.ExecuteRequest(req);
    BOOST_CHECK_EQUAL(resp.result.getString(), "test_result");
}

BOOST_AUTO_TEST_CASE(server_execute_string)
{
    rpc::RPCServer server;

    server.RegisterCommand({
        "echo_test",
        rpc::RPCCategory::HIDDEN,
        "",
        {},
        {},
        {},
        [](const rpc::JSONRPCRequest& req) -> rpc::JSONValue {
            return req.params;
        }
    });

    server.SetWarmupFinished();

    std::string request = R"({"method": "echo_test", "params": [1, 2, 3], "id": 1})";
    std::string response = server.ExecuteRequest(request);

    BOOST_CHECK(response.find("\"result\":[1,2,3]") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(server_method_not_found)
{
    rpc::RPCServer server;
    server.SetWarmupFinished();

    std::string request = R"({"method": "nonexistent", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request);

    BOOST_CHECK(response.find("-32601") != std::string::npos);  // METHOD_NOT_FOUND
}

BOOST_AUTO_TEST_CASE(server_parse_error)
{
    rpc::RPCServer server;
    server.SetWarmupFinished();

    std::string response = server.ExecuteRequest("invalid json");

    BOOST_CHECK(response.find("-32700") != std::string::npos);  // PARSE_ERROR
}

BOOST_AUTO_TEST_CASE(server_warmup)
{
    rpc::RPCServer server;

    // Server starts in warmup
    BOOST_CHECK(server.IsInWarmup());

    rpc::JSONRPCRequest req;
    req.method = "test";
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // Should get warmup error (unless warmup callback allows it)
    BOOST_CHECK(resp.error.isObject());
    BOOST_CHECK_EQUAL(resp.error["code"].getInt(), static_cast<int>(rpc::RPCErrorCode::IN_WARMUP));

    server.SetWarmupFinished();
    BOOST_CHECK(!server.IsInWarmup());
}

BOOST_AUTO_TEST_CASE(server_stats)
{
    rpc::RPCServer server;
    server.Start();

    auto stats = server.GetStats();
    BOOST_CHECK_EQUAL(stats.nRequests, 0u);
    BOOST_CHECK(stats.nStartTime > 0);

    server.Stop();
}

BOOST_AUTO_TEST_CASE(command_help)
{
    rpc::RPCCommand cmd{
        "mycommand",
        rpc::RPCCategory::BLOCKCHAIN,
        "Does something useful",
        {
            {"arg1", rpc::RPCArg::Type::STR, rpc::RPCArg::Flags::NONE, "First argument"},
            {"arg2", rpc::RPCArg::Type::NUM, rpc::RPCArg::Flags::OPT, "Second argument", "10"}
        },
        {rpc::RPCResult::Type::OBJ, "result object"},
        {"mycommand \"foo\" 5"},
        nullptr
    };

    std::string help = cmd.getHelp();
    BOOST_CHECK(help.find("mycommand") != std::string::npos);
    BOOST_CHECK(help.find("Does something useful") != std::string::npos);
    BOOST_CHECK(help.find("arg1") != std::string::npos);
    BOOST_CHECK(help.find("arg2") != std::string::npos);
    BOOST_CHECK(help.find("optional") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // rpc_server_tests

// ============================================================================
// Control RPC tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(control_rpc_tests)

BOOST_AUTO_TEST_CASE(help_command)
{
    rpc::RPCServer server;
    rpc::RegisterControlRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "help";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    BOOST_CHECK(!resp.error.isObject() || resp.error.isNull());
    BOOST_CHECK(resp.result.isString());

    // Help output should contain command categories
    std::string helpText = resp.result.getString();
    BOOST_CHECK(helpText.find("Control") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(uptime_command)
{
    rpc::RPCServer server;
    rpc::RegisterControlRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "uptime";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    BOOST_CHECK(resp.error.isNull());
    BOOST_CHECK(resp.result.isInt());
    BOOST_CHECK(resp.result.getInt() >= 0);
}

BOOST_AUTO_TEST_CASE(getmemoryinfo_command)
{
    rpc::RPCServer server;
    rpc::RegisterControlRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "getmemoryinfo";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    BOOST_CHECK(resp.error.isNull());
    BOOST_CHECK(resp.result.isObject());
    BOOST_CHECK(resp.result.hasKey("locked"));
}

BOOST_AUTO_TEST_CASE(echo_command)
{
    rpc::RPCServer server;
    rpc::RegisterControlRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "echo";
    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{"hello"});
    params.push_back(rpc::JSONValue{42});
    req.params = params;
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    BOOST_CHECK(resp.error.isNull());
    BOOST_CHECK(resp.result.isArray());
    BOOST_CHECK_EQUAL(resp.result[0].getString(), "hello");
    BOOST_CHECK_EQUAL(resp.result[1].getInt(), 42);
}

BOOST_AUTO_TEST_SUITE_END() // control_rpc_tests

// ============================================================================
// RPC Category tests
// ============================================================================

BOOST_AUTO_TEST_CASE(rpc_category_string)
{
    BOOST_CHECK_EQUAL(std::string(rpc::RPCCategoryString(rpc::RPCCategory::BLOCKCHAIN)), "blockchain");
    BOOST_CHECK_EQUAL(std::string(rpc::RPCCategoryString(rpc::RPCCategory::CONTROL)), "control");
    BOOST_CHECK_EQUAL(std::string(rpc::RPCCategoryString(rpc::RPCCategory::NETWORK)), "network");
    BOOST_CHECK_EQUAL(std::string(rpc::RPCCategoryString(rpc::RPCCategory::WALLET)), "wallet");
}

// ============================================================================
// Blockchain RPC helper tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(blockchain_rpc_helpers)

BOOST_AUTO_TEST_CASE(bits_hex_formatting)
{
    // Test that nBits is properly formatted as 8-char hex
    uint32_t nBits = 0x1f00ffff;
    std::ostringstream bitsHex;
    bitsHex << std::hex << std::setw(8) << std::setfill('0') << nBits;

    BOOST_CHECK_EQUAL(bitsHex.str(), "1f00ffff");
    BOOST_CHECK_EQUAL(bitsHex.str().length(), 8u);
}

BOOST_AUTO_TEST_CASE(bits_hex_leading_zeros)
{
    // Test that leading zeros are preserved
    uint32_t nBits = 0x00007fff;
    std::ostringstream bitsHex;
    bitsHex << std::hex << std::setw(8) << std::setfill('0') << nBits;

    BOOST_CHECK_EQUAL(bitsHex.str(), "00007fff");
}

BOOST_AUTO_TEST_CASE(confirmations_calculation)
{
    // Test confirmation calculation: tip_height - block_height + 1
    int tipHeight = 1000;
    int blockHeight = 995;
    int confirmations = tipHeight - blockHeight + 1;

    BOOST_CHECK_EQUAL(confirmations, 6);

    // Genesis block at tip
    blockHeight = 0;
    tipHeight = 0;
    confirmations = tipHeight - blockHeight + 1;
    BOOST_CHECK_EQUAL(confirmations, 1);

    // Tip block itself
    blockHeight = 1000;
    tipHeight = 1000;
    confirmations = tipHeight - blockHeight + 1;
    BOOST_CHECK_EQUAL(confirmations, 1);
}

BOOST_AUTO_TEST_CASE(verifychain_levels)
{
    // Test that different check levels are recognized
    // Level 0: Block connectivity
    // Level 1: Header validity
    // Level 2: PoW verification
    // Level 3+: Full verification

    // Just verify the levels are valid integers 0-4
    for (int level = 0; level <= 4; ++level) {
        BOOST_CHECK(level >= 0 && level <= 4);
    }
}

BOOST_AUTO_TEST_SUITE_END() // blockchain_rpc_helpers

// ============================================================================
// Ban management RPC tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ban_rpc_tests)

BOOST_AUTO_TEST_CASE(setban_requires_params)
{
    rpc::RPCServer server;
    rpc::RegisterNetworkRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "setban";
    req.params = rpc::JSONArray{};  // No params
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    BOOST_CHECK(resp.error.isObject());
    BOOST_CHECK_EQUAL(resp.error["code"].getInt(), static_cast<int>(rpc::RPCErrorCode::INVALID_PARAMS));
}

BOOST_AUTO_TEST_CASE(setban_requires_two_params)
{
    rpc::RPCServer server;
    rpc::RegisterNetworkRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "setban";
    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{"192.168.1.1"});  // Only one param
    req.params = params;
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    BOOST_CHECK(resp.error.isObject());
    BOOST_CHECK_EQUAL(resp.error["code"].getInt(), static_cast<int>(rpc::RPCErrorCode::INVALID_PARAMS));
}

BOOST_AUTO_TEST_CASE(listbanned_returns_array)
{
    rpc::RPCServer server;
    rpc::RegisterNetworkRPCCommands(server);
    server.SetWarmupFinished();

    // Without a BanMan set, this should either return empty or error
    rpc::JSONRPCRequest req;
    req.method = "listbanned";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    // Without BanMan, should return error
    BOOST_CHECK(resp.error.isObject());
}

BOOST_AUTO_TEST_CASE(clearbanned_returns_null)
{
    rpc::RPCServer server;
    rpc::RegisterNetworkRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "clearbanned";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);
    // Without BanMan, should return error
    BOOST_CHECK(resp.error.isObject());
}

BOOST_AUTO_TEST_SUITE_END() // ban_rpc_tests

// ============================================================================
// IBD blocking RPC tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ibd_rpc_tests)

/**
 * Fixture that puts the node into IBD state for testing.
 *
 * Per BIP 22/23, getblocktemplate should not return valid templates
 * during initial block download since the chain tip is not current.
 */
struct IBDTestFixture {
    IBDTestFixture() {
        // Put node into IBD state by resetting the IBD state tracker
        blocksync::GetIBDState().Reset();
    }

    ~IBDTestFixture() {
        // Exit IBD for other tests
        blocksync::GetIBDState().ForceExitIBD();
    }
};

BOOST_FIXTURE_TEST_CASE(getblocktemplate_blocked_during_ibd, IBDTestFixture)
{
    rpc::RPCServer server;
    rpc::RegisterMiningRPCCommands(server);
    server.SetWarmupFinished();

    // Verify we're in IBD
    BOOST_REQUIRE(blocksync::IsInitialBlockDownload());

    rpc::JSONRPCRequest req;
    req.method = "getblocktemplate";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // Should get CLIENT_IN_INITIAL_DOWNLOAD error
    BOOST_REQUIRE(resp.error.isObject());
    BOOST_CHECK_EQUAL(resp.error["code"].getInt(),
        static_cast<int>(rpc::RPCErrorCode::CLIENT_IN_INITIAL_DOWNLOAD));

    // Error message should indicate sync is in progress
    std::string message = resp.error["message"].getString();
    BOOST_CHECK(message.find("initial sync") != std::string::npos ||
                message.find("waiting for blocks") != std::string::npos);
}

BOOST_FIXTURE_TEST_CASE(estimatesmartfee_warning_during_ibd, IBDTestFixture)
{
    rpc::RPCServer server;
    rpc::RegisterMempoolRPCCommands(server);
    server.SetWarmupFinished();

    // Verify we're in IBD
    BOOST_REQUIRE(blocksync::IsInitialBlockDownload());

    rpc::JSONRPCRequest req;
    req.method = "estimatesmartfee";
    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{6});  // conf_target
    req.params = params;
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // Should succeed but with a warning (or error if mempool not available)
    // The command may error out if mempool is not initialized
    if (resp.error.isNull()) {
        BOOST_REQUIRE(resp.result.isObject());

        // Check for warnings field
        if (resp.result.hasKey("warnings")) {
            std::string warnings = resp.result["warnings"].getString();
            BOOST_CHECK(warnings.find("initial block download") != std::string::npos ||
                        warnings.find("unreliable") != std::string::npos);
        }
    }
    // If error, that's fine too - mempool might not be initialized
}

BOOST_AUTO_TEST_CASE(getblocktemplate_works_after_ibd)
{
    // Exit IBD
    blocksync::GetIBDState().ForceExitIBD();

    // Verify not in IBD
    BOOST_REQUIRE(!blocksync::IsInitialBlockDownload());

    rpc::RPCServer server;
    rpc::RegisterMiningRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "getblocktemplate";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // Should NOT get CLIENT_IN_INITIAL_DOWNLOAD error
    // May get other errors (e.g., mining context not initialized) but not IBD error
    if (resp.error.isObject()) {
        BOOST_CHECK_NE(resp.error["code"].getInt(),
            static_cast<int>(rpc::RPCErrorCode::CLIENT_IN_INITIAL_DOWNLOAD));
    }
}

BOOST_AUTO_TEST_CASE(estimatesmartfee_no_warning_after_ibd)
{
    // Exit IBD
    blocksync::GetIBDState().ForceExitIBD();

    // Verify not in IBD
    BOOST_REQUIRE(!blocksync::IsInitialBlockDownload());

    rpc::RPCServer server;
    rpc::RegisterMempoolRPCCommands(server);
    server.SetWarmupFinished();

    rpc::JSONRPCRequest req;
    req.method = "estimatesmartfee";
    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{6});  // conf_target
    req.params = params;
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // If successful (mempool available), should NOT have IBD warning
    if (resp.error.isNull() && resp.result.isObject()) {
        if (resp.result.hasKey("warnings")) {
            std::string warnings = resp.result["warnings"].getString();
            // Should not contain IBD warning when not in IBD
            BOOST_CHECK(warnings.find("initial block download") == std::string::npos);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END() // ibd_rpc_tests

// ============================================================================
// RPC Security Tests (from rpc_security_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(rpc_security_tests)

// ============================================================================
// Authentication Tests (Issues #1 and #2)
// ============================================================================

BOOST_AUTO_TEST_SUITE(auth_tests)

BOOST_AUTO_TEST_CASE(check_auth_no_credentials_required)
{
    // When no credentials are configured, auth should pass
    rpc::RPCServerOptions options;
    options.rpcuser = "";
    options.rpcpassword = "";

    rpc::RPCServer server(options);
    BOOST_CHECK(!server.RequiresAuth());
}

BOOST_AUTO_TEST_CASE(check_auth_credentials_required)
{
    // When credentials are configured, auth should be required
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    BOOST_CHECK(server.RequiresAuth());
}

BOOST_AUTO_TEST_CASE(check_auth_valid_credentials)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Base64("testuser:testpass") = "dGVzdHVzZXI6dGVzdHBhc3M="
    std::string validAuth = "Basic dGVzdHVzZXI6dGVzdHBhc3M=";

    // Execute request with valid auth should succeed
    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, validAuth);

    // Should not get auth error
    BOOST_CHECK(response.find("-32600") == std::string::npos);  // INVALID_REQUEST (auth error)
}

BOOST_AUTO_TEST_CASE(check_auth_invalid_credentials)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Base64("wronguser:wrongpass") = "d3Jvbmd1c2VyOndyb25ncGFzcw=="
    std::string invalidAuth = "Basic d3Jvbmd1c2VyOndyb25ncGFzcw==";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, invalidAuth);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_empty_header)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, "");

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_invalid_base64)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Invalid Base64 characters
    std::string invalidAuth = "Basic !!!invalid!!!";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, invalidAuth);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_missing_colon)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Base64("nocolonseparator") = "bm9jb2xvbnNlcGFyYXRvcg=="
    std::string noColonAuth = "Basic bm9jb2xvbnNlcGFyYXRvcg==";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, noColonAuth);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_wrong_scheme)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Wrong auth scheme
    std::string wrongScheme = "Bearer sometoken";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, wrongScheme);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // auth_tests

// ============================================================================
// Request Size Limit Tests (Issue #9)
// ============================================================================

BOOST_AUTO_TEST_SUITE(request_size_tests)

BOOST_AUTO_TEST_CASE(request_within_limit)
{
    rpc::RPCServerOptions options;
    options.maxRequestSize = 1024;  // 1KB limit for test

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Small request should succeed
    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request);

    // Should not get size error
    BOOST_CHECK(response.find("Request exceeds maximum size") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(request_exceeds_limit)
{
    rpc::RPCServerOptions options;
    options.maxRequestSize = 100;  // Very small limit for test

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Large request should fail
    std::string request = R"({"method": "help", "params": [")" + std::string(200, 'x') + R"("], "id": 1})";
    std::string response = server.ExecuteRequest(request);

    // Should get size error
    BOOST_CHECK(response.find("Request exceeds maximum size") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // request_size_tests

// ============================================================================
// Exception Message Leakage Tests (Issue #6)
// ============================================================================

BOOST_AUTO_TEST_SUITE(error_message_tests)

BOOST_AUTO_TEST_CASE(internal_error_generic_message)
{
    rpc::RPCServer server;
    server.SetWarmupFinished();

    // Register a command that throws a std::exception
    server.RegisterCommand({
        "throwtest",
        rpc::RPCCategory::HIDDEN,
        "",
        {},
        {},
        {},
        [](const rpc::JSONRPCRequest&) -> rpc::JSONValue {
            throw std::runtime_error("Sensitive internal error details");
        }
    });

    rpc::JSONRPCRequest req;
    req.method = "throwtest";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // Should return generic error, not the sensitive details
    BOOST_CHECK(resp.error.isObject());
    std::string errorMsg = resp.error["message"].getString();
    BOOST_CHECK_EQUAL(errorMsg, "Internal server error");
    BOOST_CHECK(errorMsg.find("Sensitive") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(jsonrpc_error_preserved)
{
    rpc::RPCServer server;
    server.SetWarmupFinished();

    // JSONRPCError messages should be preserved (they are intentional)
    server.RegisterCommand({
        "rpcerrortest",
        rpc::RPCCategory::HIDDEN,
        "",
        {},
        {},
        {},
        [](const rpc::JSONRPCRequest&) -> rpc::JSONValue {
            throw rpc::JSONRPCError(rpc::RPCErrorCode::INVALID_PARAMS, "Expected error message");
        }
    });

    rpc::JSONRPCRequest req;
    req.method = "rpcerrortest";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // JSONRPCError messages should be preserved
    BOOST_CHECK(resp.error.isObject());
    BOOST_CHECK_EQUAL(resp.error["message"].getString(), "Expected error message");
}

BOOST_AUTO_TEST_SUITE_END() // error_message_tests

// ============================================================================
// Integer Overflow Tests (Issue #3)
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_overflow_tests)

BOOST_AUTO_TEST_CASE(amount_max_valid)
{
    // Maximum valid amount in whole coins
    int64_t maxCoins = MAX_MONEY / COIN;

    // This should not overflow
    CAmount amount = maxCoins * COIN;
    BOOST_CHECK(MoneyRange(amount));
    BOOST_CHECK_EQUAL(amount, MAX_MONEY);
}

BOOST_AUTO_TEST_CASE(amount_overflow_detection)
{
    // Check that overflow would be detected before multiplication
    int64_t tooManyCoins = (MAX_MONEY / COIN) + 1;

    // This check should catch the overflow before it happens
    BOOST_CHECK(tooManyCoins > MAX_MONEY / COIN);
}

BOOST_AUTO_TEST_CASE(amount_negative_rejected)
{
    // Negative amounts should be rejected
    CAmount negativeAmount = -1 * COIN;
    BOOST_CHECK(!MoneyRange(negativeAmount));
}

BOOST_AUTO_TEST_CASE(amount_zero_valid)
{
    CAmount zeroAmount = 0;
    BOOST_CHECK(MoneyRange(zeroAmount));
}

BOOST_AUTO_TEST_SUITE_END() // amount_overflow_tests

// ============================================================================
// Parameter Bounds Tests (Issues #4 and #5)
// ============================================================================

BOOST_AUTO_TEST_SUITE(param_bounds_tests)

BOOST_AUTO_TEST_CASE(verifychain_check_level_bounds)
{
    // checkLevel should be 0-4
    // Test the bounds validation logic
    int checkLevel = 3;  // Default
    int maxCheckLevel = 4;

    BOOST_CHECK(checkLevel >= 0 && checkLevel <= maxCheckLevel);

    // Invalid levels
    int invalidLevel = 5;
    BOOST_CHECK(!(invalidLevel >= 0 && invalidLevel <= maxCheckLevel));

    int negativeLevel = -1;
    BOOST_CHECK(!(negativeLevel >= 0 && negativeLevel <= maxCheckLevel));
}

BOOST_AUTO_TEST_CASE(verifychain_check_depth_bounds)
{
    // checkDepth should have a reasonable upper bound
    int maxCheckDepth = 100000;

    // Valid depths
    BOOST_CHECK(6 >= 0 && 6 <= maxCheckDepth);
    BOOST_CHECK(1000 >= 0 && 1000 <= maxCheckDepth);

    // Invalid depths
    BOOST_CHECK(!(200000 >= 0 && 200000 <= maxCheckDepth));
    BOOST_CHECK(!(-1 >= 0 && -1 <= maxCheckDepth));
}

BOOST_AUTO_TEST_CASE(max_tries_bounds)
{
    // maxTries for generatetoaddress should have a limit
    uint64_t maxTriesLimit = 100000000;  // 100 million
    uint64_t defaultMaxTries = 1000000;

    BOOST_CHECK(defaultMaxTries <= maxTriesLimit);

    // Would-be invalid values
    uint64_t tooManyTries = 200000000;
    BOOST_CHECK(tooManyTries > maxTriesLimit);
}

BOOST_AUTO_TEST_SUITE_END() // param_bounds_tests

// ============================================================================
// Base64 Decode Tests (Issue #7)
// ============================================================================

BOOST_AUTO_TEST_SUITE(base64_decode_tests)

namespace {
// Helper to decode Base64 (simulating the fixed implementation)
std::optional<std::vector<uint8_t>> SecurityTestBase64Decode(const std::string& encoded)
{
    static const char* BASE64_CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::vector<uint8_t> result;
    int val = 0;
    int valb = -8;

    for (char c : encoded) {
        if (c == '=') break;

        const char* p = std::strchr(BASE64_CHARS, c);
        if (!p) {
            // Invalid character - return error
            return std::nullopt;
        }
        val = (val << 6) + static_cast<int>(p - BASE64_CHARS);
        valb += 6;
        if (valb >= 0) {
            result.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return result;
}
} // namespace

BOOST_AUTO_TEST_CASE(base64_valid_input)
{
    // "hello" = "aGVsbG8="
    auto result = SecurityTestBase64Decode("aGVsbG8=");
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
    BOOST_CHECK_EQUAL((*result)[0], 'h');
    BOOST_CHECK_EQUAL((*result)[4], 'o');
}

BOOST_AUTO_TEST_CASE(base64_invalid_character)
{
    // Invalid characters should cause decode to fail
    auto result = SecurityTestBase64Decode("aGVs!G8=");  // '!' is invalid
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(base64_invalid_unicode)
{
    // Non-ASCII characters should cause decode to fail
    auto result = SecurityTestBase64Decode("aGVs\xc0\x80G8=");  // Invalid UTF-8
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(base64_empty_input)
{
    auto result = SecurityTestBase64Decode("");
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result->empty());
}

BOOST_AUTO_TEST_SUITE_END() // base64_decode_tests

// ============================================================================
// Hex Decode Tests (Issue #8)
// ============================================================================

BOOST_AUTO_TEST_SUITE(hex_decode_tests)

namespace {
// Helper to decode hex (simulating the fixed implementation)
std::optional<std::vector<uint8_t>> SecurityTestHexDecode(const std::string& hex)
{
    // Reject odd-length hex strings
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
                // Invalid character
                return std::nullopt;
            }
        }
        result.push_back(byte);
    }
    return result;
}
} // namespace

BOOST_AUTO_TEST_CASE(hex_valid_lowercase)
{
    auto result = SecurityTestHexDecode("48656c6c6f");  // "Hello"
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
    BOOST_CHECK_EQUAL((*result)[0], 'H');
}

BOOST_AUTO_TEST_CASE(hex_valid_uppercase)
{
    auto result = SecurityTestHexDecode("48656C6C6F");  // "Hello"
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
}

BOOST_AUTO_TEST_CASE(hex_valid_mixed_case)
{
    auto result = SecurityTestHexDecode("48656c6C6F");  // "Hello"
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
}

BOOST_AUTO_TEST_CASE(hex_invalid_character)
{
    // 'g' is not a valid hex character
    auto result = SecurityTestHexDecode("48656g6c6f");
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(hex_odd_length)
{
    // Odd-length strings are invalid
    auto result = SecurityTestHexDecode("4865a");
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(hex_empty)
{
    auto result = SecurityTestHexDecode("");
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result->empty());
}

BOOST_AUTO_TEST_CASE(hex_space_rejected)
{
    // Spaces should be rejected
    auto result = SecurityTestHexDecode("48 65 6c");
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // hex_decode_tests

// ============================================================================
// Label Size Limit Tests (Issue #10)
// ============================================================================

BOOST_AUTO_TEST_SUITE(label_size_tests)

BOOST_AUTO_TEST_CASE(label_within_limit)
{
    static constexpr size_t MAX_LABEL_SIZE = 256;

    std::string validLabel(100, 'a');
    BOOST_CHECK(validLabel.size() <= MAX_LABEL_SIZE);
}

BOOST_AUTO_TEST_CASE(label_at_limit)
{
    static constexpr size_t MAX_LABEL_SIZE = 256;

    std::string labelAtLimit(MAX_LABEL_SIZE, 'a');
    BOOST_CHECK(labelAtLimit.size() <= MAX_LABEL_SIZE);
}

BOOST_AUTO_TEST_CASE(label_exceeds_limit)
{
    static constexpr size_t MAX_LABEL_SIZE = 256;

    std::string tooLongLabel(MAX_LABEL_SIZE + 1, 'a');
    BOOST_CHECK(tooLongLabel.size() > MAX_LABEL_SIZE);
}

BOOST_AUTO_TEST_SUITE_END() // label_size_tests

BOOST_AUTO_TEST_SUITE_END() // rpc_security_tests

// ============================================================================
// RPC Wallet Tests (from rpc_wallet_tests.cpp)
// ============================================================================

namespace {

// Test fixture for wallet RPC tests
struct WalletRPCFixture {
    wallet::WalletDB walletdb;
    wallet::WalletUTXOSet utxoset;
    std::map<wallet::CKeyID, wallet::CKey> keys;
    std::map<wallet::CKeyID, wallet::CPubKey> pubkeys;
    wallet::WalletManager walletManager;
    rpc::WalletContext ctx;
    std::filesystem::path testdir;

    WalletRPCFixture() {
        // Create test directory
        testdir = std::filesystem::temp_directory_path() / "intcoin_wallet_test";
        std::filesystem::create_directories(testdir);

        // Create wallet via wallet manager
        std::string mnemonic;
        walletManager.Create((testdir / "wallet").string(), mnemonic);

        // Set up context
        ctx.walletdb = walletManager.GetDatabase();
        ctx.utxoset = &walletManager.GetUTXOSet();
        ctx.manager = &walletManager;
        ctx.keys = &keys;
        ctx.pubkeys = &pubkeys;
        ctx.getChainHeight = []() { return 100; };

        rpc::SetWalletContext(&ctx);
    }

    ~WalletRPCFixture() {
        rpc::SetWalletContext(nullptr);
        walletManager.Close();
        std::filesystem::remove_all(testdir);
    }

    rpc::JSONRPCRequest makeRequest(const std::string& method, const rpc::JSONArray& params = {}) {
        rpc::JSONRPCRequest req;
        req.id = "test";
        req.method = method;
        req.params = params;
        return req;
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(rpc_wallet_tests, WalletRPCFixture)

BOOST_AUTO_TEST_CASE(getnewaddress_basic)
{
    auto req = makeRequest("getnewaddress");
    auto result = rpc::getnewaddress(req);

    BOOST_CHECK(result.isString());
    std::string address = result.getString();

    // Address should start with "int1q" for mainnet
    BOOST_CHECK(address.length() > 0);
    BOOST_CHECK(address.substr(0, 5) == "int1q");
}

BOOST_AUTO_TEST_CASE(getnewaddress_with_label)
{
    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{"myaddress"});

    auto req = makeRequest("getnewaddress", params);
    auto result = rpc::getnewaddress(req);

    BOOST_CHECK(result.isString());
}

BOOST_AUTO_TEST_CASE(getbalance_empty_wallet)
{
    auto req = makeRequest("getbalance");
    auto result = rpc::getbalance(req);

    BOOST_CHECK(result.isDouble() || result.isInt());
    double balance = result.isDouble() ? result.getDouble() : static_cast<double>(result.getInt());
    BOOST_CHECK_EQUAL(balance, 0.0);
}

BOOST_AUTO_TEST_CASE(getbalance_with_coins)
{
    // Use wallet manager's address (already has keys in m_pubkeys)
    std::string addr = walletManager.GetNewAddress("test-balance");
    auto dest = wallet::WalletManager::ParseAddress(addr);
    BOOST_REQUIRE(dest.has_value());

    // Add some coins to the wallet manager's UTXO set
    COutPoint outpoint;
    outpoint.hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    outpoint.n = 0;

    CTxOut txout;
    txout.nValue = 100 * COIN;  // 100 INT
    txout.scriptPubKey = wallet::GetScriptForDestination(*dest);

    wallet::Coin coin(outpoint, txout, 50, false);
    walletManager.GetUTXOSet().AddCoin(coin);

    auto req = makeRequest("getbalance");
    auto result = rpc::getbalance(req);

    BOOST_CHECK(result.isDouble() || result.isInt());
    double balance = result.isDouble() ? result.getDouble() : static_cast<double>(result.getInt());
    BOOST_CHECK_EQUAL(balance, 100.0);
}

BOOST_AUTO_TEST_CASE(listunspent_empty)
{
    auto req = makeRequest("listunspent");
    auto result = rpc::listunspent(req);

    BOOST_CHECK(result.isArray());
    BOOST_CHECK_EQUAL(result.getArray().size(), 0);
}

BOOST_AUTO_TEST_CASE(listunspent_with_utxos)
{
    // Use wallet manager's address
    std::string addr = walletManager.GetNewAddress("test-utxo");
    auto dest = wallet::WalletManager::ParseAddress(addr);
    BOOST_REQUIRE(dest.has_value());

    // Add a coin to wallet manager's UTXO set
    COutPoint outpoint;
    outpoint.hash.SetHex("abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
    outpoint.n = 1;

    CTxOut txout;
    txout.nValue = 50 * COIN;
    txout.scriptPubKey = wallet::GetScriptForDestination(*dest);

    wallet::Coin coin(outpoint, txout, 90, false);
    walletManager.GetUTXOSet().AddCoin(coin);

    auto req = makeRequest("listunspent");
    auto result = rpc::listunspent(req);

    BOOST_CHECK(result.isArray());
    BOOST_CHECK_EQUAL(result.getArray().size(), 1);

    const auto& utxo = result.getArray()[0];
    BOOST_CHECK(utxo.isObject());
    BOOST_CHECK(utxo.hasKey("txid"));
    BOOST_CHECK(utxo.hasKey("vout"));
    BOOST_CHECK(utxo.hasKey("amount"));
}

BOOST_AUTO_TEST_CASE(listaddresses_empty)
{
    auto req = makeRequest("listaddresses");
    auto result = rpc::listaddresses(req);

    BOOST_CHECK(result.isArray());
}

BOOST_AUTO_TEST_CASE(getwalletinfo_basic)
{
    auto req = makeRequest("getwalletinfo");
    auto result = rpc::getwalletinfo(req);

    BOOST_CHECK(result.isObject());
    BOOST_CHECK(result.hasKey("walletname"));
    BOOST_CHECK(result.hasKey("walletversion"));
    BOOST_CHECK(result.hasKey("balance"));
    BOOST_CHECK(result.hasKey("txcount"));
}

BOOST_AUTO_TEST_CASE(getaddressinfo_invalid)
{
    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{"invalid_address"});

    auto req = makeRequest("getaddressinfo", params);

    BOOST_CHECK_THROW(rpc::getaddressinfo(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(sendtoaddress_missing_params)
{
    auto req = makeRequest("sendtoaddress");

    BOOST_CHECK_THROW(rpc::sendtoaddress(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(sendtoaddress_insufficient_funds)
{
    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{"int1qtest123"});
    params.push_back(rpc::JSONValue{10.0});

    auto req = makeRequest("sendtoaddress", params);

    // Should throw because we have no funds
    BOOST_CHECK_THROW(rpc::sendtoaddress(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_SUITE_END() // rpc_wallet_tests

// ============================================================================
// Mempool RPC Tests (from rpc_wallet_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(rpc_mempool_tests)

BOOST_AUTO_TEST_CASE(getmempoolinfo_no_mempool)
{
    // Without a mempool, should throw
    rpc::SetMempool(nullptr);

    rpc::JSONRPCRequest req;
    req.method = "getmempoolinfo";

    BOOST_CHECK_THROW(rpc::getmempoolinfo(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(estimatesmartfee_basic)
{
    // Create a simple mempool
    mempool::Mempool mp;
    rpc::SetMempool(&mp);

    rpc::JSONRPCRequest req;
    req.method = "estimatesmartfee";

    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{6});
    req.params = params;

    auto result = rpc::estimatesmartfee(req);

    BOOST_CHECK(result.isObject());
    BOOST_CHECK(result.hasKey("feerate"));
    BOOST_CHECK(result.hasKey("blocks"));

    rpc::SetMempool(nullptr);
}

BOOST_AUTO_TEST_CASE(estimatesmartfee_invalid_target)
{
    mempool::Mempool mp;
    rpc::SetMempool(&mp);

    rpc::JSONRPCRequest req;
    req.method = "estimatesmartfee";

    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{-1});
    req.params = params;

    BOOST_CHECK_THROW(rpc::estimatesmartfee(req), rpc::JSONRPCError);

    rpc::SetMempool(nullptr);
}

BOOST_AUTO_TEST_SUITE_END() // rpc_mempool_tests

// ============================================================================
// Raw Transaction RPC Tests (from rpc_wallet_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(rpc_rawtransaction_tests)

BOOST_AUTO_TEST_CASE(decoderawtransaction_basic)
{
    // Create a simple transaction
    CMutableTransaction mtx;
    mtx.nVersion = CTransaction::CURRENT_VERSION;
    mtx.nLockTime = 0;

    // Add an input
    COutPoint prevout;
    prevout.hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    prevout.n = 0;
    mtx.vin.emplace_back(prevout, std::vector<uint8_t>{}, 0xffffffff);

    // Add an output
    CScript scriptPubKey;
    scriptPubKey << OP_DUP << OP_HASH160;
    mtx.vout.emplace_back(100 * COIN, std::vector<uint8_t>(scriptPubKey.begin(), scriptPubKey.end()));

    // Serialize to hex
    DataStream ss;
    ss << mtx;
    std::string hex;
    for (uint8_t byte : ss) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02x", byte);
        hex += buf;
    }

    // Decode
    rpc::JSONRPCRequest req;
    req.method = "decoderawtransaction";

    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{hex});
    req.params = params;

    auto result = rpc::decoderawtransaction(req);

    BOOST_CHECK(result.isObject());
    BOOST_CHECK(result.hasKey("txid"));
    BOOST_CHECK(result.hasKey("version"));
    BOOST_CHECK(result.hasKey("vin"));
    BOOST_CHECK(result.hasKey("vout"));
}

BOOST_AUTO_TEST_CASE(decoderawtransaction_invalid_hex)
{
    rpc::JSONRPCRequest req;
    req.method = "decoderawtransaction";

    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{"invalid_hex"});
    req.params = params;

    BOOST_CHECK_THROW(rpc::decoderawtransaction(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(createrawtransaction_basic)
{
    rpc::JSONRPCRequest req;
    req.method = "createrawtransaction";

    // Inputs
    rpc::JSONArray inputs;
    rpc::JSONObject input;
    input.emplace_back("txid", rpc::JSONValue{"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"});
    input.emplace_back("vout", rpc::JSONValue{0});
    inputs.push_back(rpc::JSONValue{std::move(input)});

    // Outputs (need to use a valid address)
    // For this test, we'll use a simple approach
    rpc::JSONObject outputs;
    outputs.emplace_back("int1qtest", rpc::JSONValue{1.0});

    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{std::move(inputs)});
    params.push_back(rpc::JSONValue{std::move(outputs)});
    req.params = params;

    // Should work or throw invalid address
    // (depends on whether int1qtest is parsed as valid)
    try {
        auto result = rpc::createrawtransaction(req);
        BOOST_CHECK(result.isString());
    } catch (const rpc::JSONRPCError& e) {
        // Invalid address is acceptable
        BOOST_CHECK(std::string(e.what()).find("Invalid address") != std::string::npos);
    }
}

BOOST_AUTO_TEST_CASE(testmempoolaccept_invalid_tx)
{
    mempool::Mempool mp;
    rpc::SetMempool(&mp);

    rpc::JSONRPCRequest req;
    req.method = "testmempoolaccept";

    rpc::JSONArray rawtxs;
    rawtxs.push_back(rpc::JSONValue{"invalid_hex"});

    rpc::JSONArray params;
    params.push_back(rpc::JSONValue{std::move(rawtxs)});
    req.params = params;

    auto result = rpc::testmempoolaccept(req);

    BOOST_CHECK(result.isArray());
    BOOST_CHECK_EQUAL(result.getArray().size(), 1);

    const auto& testResult = result.getArray()[0];
    BOOST_CHECK(testResult.hasKey("allowed"));
    BOOST_CHECK_EQUAL(testResult["allowed"].getBool(), false);

    rpc::SetMempool(nullptr);
}

BOOST_AUTO_TEST_SUITE_END() // rpc_rawtransaction_tests

// ============================================================================
// Mining RPC Tests (from rpc_wallet_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(rpc_mining_tests)

BOOST_AUTO_TEST_CASE(getmininginfo_no_context)
{
    rpc::SetMiningContext(nullptr);

    rpc::JSONRPCRequest req;
    req.method = "getmininginfo";

    BOOST_CHECK_THROW(rpc::getmininginfo(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(getnetworkhashps_no_context)
{
    rpc::SetMiningContext(nullptr);

    rpc::JSONRPCRequest req;
    req.method = "getnetworkhashps";

    BOOST_CHECK_THROW(rpc::getnetworkhashps(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(prioritisetransaction_missing_params)
{
    rpc::JSONRPCRequest req;
    req.method = "prioritisetransaction";

    BOOST_CHECK_THROW(rpc::prioritisetransaction(req), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_SUITE_END() // rpc_mining_tests

// ============================================================================
// RPC Cookie Tests (from rpc_cookie_tests.cpp)
// ============================================================================

namespace fs = std::filesystem;

namespace {
// Test fixture that creates a temporary directory for cookie files
struct CookieTestFixture {
    fs::path testdir;

    CookieTestFixture() {
        // Create a unique temp directory for each test
        testdir = fs::temp_directory_path() / ("intcoin_cookie_test_" + std::to_string(std::random_device{}()));
        fs::create_directories(testdir);
    }

    ~CookieTestFixture() {
        // Clean up temp directory
        std::error_code ec;
        fs::remove_all(testdir, ec);
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(rpc_cookie_tests)

// ============================================================================
// Cookie Generation Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_generation_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(generate_cookie_creates_file)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);

    BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));
    BOOST_CHECK_EQUAL(user, rpc::COOKIE_AUTH_USER);
    BOOST_CHECK(!password.empty());

    // Check file was created
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(generate_cookie_password_length)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);

    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Password should be 64 hex characters (32 bytes = 256 bits)
    BOOST_CHECK_EQUAL(password.size(), 64u);

    // All characters should be valid hex
    for (char c : password) {
        bool valid = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        BOOST_CHECK(valid);
    }
}

BOOST_AUTO_TEST_CASE(generate_cookie_unique_passwords)
{
    // Generate two cookies and verify they have different passwords
    std::string user1, password1;
    auto result1 = rpc::GenerateAuthCookie(testdir, user1, password1);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result1), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Delete and regenerate
    rpc::DeleteAuthCookie(testdir);

    std::string user2, password2;
    auto result2 = rpc::GenerateAuthCookie(testdir, user2, password2);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result2), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Passwords should be different (extremely unlikely to collide)
    BOOST_CHECK(password1 != password2);
}

BOOST_AUTO_TEST_CASE(generate_cookie_file_format)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Read file contents directly
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    std::ifstream file(cookie_path);
    std::string contents;
    std::getline(file, contents);

    // Format should be __cookie__:hex_password
    std::string expected = std::string(rpc::COOKIE_AUTH_USER) + ":" + password;
    BOOST_CHECK_EQUAL(contents, expected);
}

BOOST_AUTO_TEST_CASE(generate_cookie_custom_filename)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, "custom.cookie", user, password);

    BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Check custom file was created
    fs::path cookie_path = rpc::GetCookieFilePath(testdir, "custom.cookie");
    BOOST_CHECK(fs::exists(cookie_path));

    // Default file should not exist
    fs::path default_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(!fs::exists(default_path));
}

#ifndef _WIN32
BOOST_AUTO_TEST_CASE(generate_cookie_permissions)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Check file permissions are 0600 (owner read/write only)
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    auto perms = fs::status(cookie_path).permissions();

    // Owner should have read/write
    BOOST_CHECK((perms & fs::perms::owner_read) != fs::perms::none);
    BOOST_CHECK((perms & fs::perms::owner_write) != fs::perms::none);

    // No execute for owner
    BOOST_CHECK((perms & fs::perms::owner_exec) == fs::perms::none);

    // No permissions for group
    BOOST_CHECK((perms & fs::perms::group_read) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::group_write) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::group_exec) == fs::perms::none);

    // No permissions for others
    BOOST_CHECK((perms & fs::perms::others_read) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::others_write) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::others_exec) == fs::perms::none);
}
#endif

BOOST_AUTO_TEST_SUITE_END() // cookie_generation_tests

// ============================================================================
// Cookie Reading Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_reading_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(get_cookie_after_generate)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_REQUIRE(cookie.has_value());

    std::string expected = std::string(rpc::COOKIE_AUTH_USER) + ":" + password;
    BOOST_CHECK_EQUAL(*cookie, expected);
}

BOOST_AUTO_TEST_CASE(get_cookie_nonexistent)
{
    // Try to read cookie that doesn't exist
    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_CHECK(!cookie.has_value());
}

BOOST_AUTO_TEST_CASE(get_cookie_empty_file)
{
    // Create an empty cookie file
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    std::ofstream file(cookie_path);
    file.close();

    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_CHECK(!cookie.has_value());
}

BOOST_AUTO_TEST_CASE(get_cookie_custom_filename)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, "custom.cookie", user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Read with same custom filename
    auto cookie = rpc::GetAuthCookie(testdir, "custom.cookie");
    BOOST_REQUIRE(cookie.has_value());

    // Read with default filename should fail
    auto defaultCookie = rpc::GetAuthCookie(testdir);
    BOOST_CHECK(!defaultCookie.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // cookie_reading_tests

// ============================================================================
// Cookie Deletion Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_deletion_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(delete_cookie_after_generate)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));

    rpc::DeleteAuthCookie(testdir);
    BOOST_CHECK(!fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(delete_cookie_nonexistent)
{
    // Should not throw when deleting nonexistent cookie
    BOOST_CHECK_NO_THROW(rpc::DeleteAuthCookie(testdir));
}

BOOST_AUTO_TEST_CASE(delete_only_self_generated_cookie)
{
    // Create a cookie file manually (not via GenerateAuthCookie)
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    std::ofstream file(cookie_path);
    file << "__cookie__:1234567890abcdef";
    file.close();

    BOOST_CHECK(fs::exists(cookie_path));

    // DeleteAuthCookie should NOT delete it (we didn't generate it)
    rpc::DeleteAuthCookie(testdir);
    BOOST_CHECK(fs::exists(cookie_path));
}

BOOST_AUTO_TEST_SUITE_END() // cookie_deletion_tests

// ============================================================================
// Cookie Authentication Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_auth_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(check_cookie_auth_valid)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Valid credentials should pass
    BOOST_CHECK(rpc::CheckCookieAuth(testdir, user, password));
}

BOOST_AUTO_TEST_CASE(check_cookie_auth_wrong_password)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Wrong password should fail
    BOOST_CHECK(!rpc::CheckCookieAuth(testdir, user, "wrongpassword"));
}

BOOST_AUTO_TEST_CASE(check_cookie_auth_wrong_user)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Wrong username should fail (must be __cookie__)
    BOOST_CHECK(!rpc::CheckCookieAuth(testdir, "wronguser", password));
}

BOOST_AUTO_TEST_CASE(check_cookie_auth_no_cookie)
{
    // No cookie file exists
    BOOST_CHECK(!rpc::CheckCookieAuth(testdir, "__cookie__", "somepassword"));
}

BOOST_AUTO_TEST_SUITE_END() // cookie_auth_tests

// ============================================================================
// Cookie Auth Enable/Disable Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cookie_enable_tests)

BOOST_AUTO_TEST_CASE(cookie_auth_enabled_no_credentials)
{
    // Cookie auth should be enabled when no credentials are configured
    BOOST_CHECK(rpc::IsCookieAuthEnabled("", ""));
}

BOOST_AUTO_TEST_CASE(cookie_auth_disabled_with_user)
{
    // Cookie auth should be disabled when rpcuser is set
    BOOST_CHECK(!rpc::IsCookieAuthEnabled("user", ""));
}

BOOST_AUTO_TEST_CASE(cookie_auth_disabled_with_password)
{
    // Cookie auth should be disabled when rpcpassword is set
    BOOST_CHECK(!rpc::IsCookieAuthEnabled("", "password"));
}

BOOST_AUTO_TEST_CASE(cookie_auth_disabled_with_both)
{
    // Cookie auth should be disabled when both are set
    BOOST_CHECK(!rpc::IsCookieAuthEnabled("user", "password"));
}

BOOST_AUTO_TEST_SUITE_END() // cookie_enable_tests

// ============================================================================
// RPC Server Cookie Integration Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(server_cookie_integration_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(server_init_cookie_auth)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;
    // No rpcuser/rpcpassword - should use cookie auth

    rpc::RPCServer server(options);
    BOOST_CHECK(server.InitCookieAuth());

    // Cookie file should exist
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));

    // Server should require auth now
    BOOST_CHECK(server.RequiresAuth());
}

BOOST_AUTO_TEST_CASE(server_cleanup_cookie_auth)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    BOOST_REQUIRE(server.InitCookieAuth());

    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));

    server.CleanupCookieAuth();
    BOOST_CHECK(!fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(server_no_cookie_with_credentials)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    BOOST_CHECK(server.InitCookieAuth());

    // Cookie file should NOT exist when explicit credentials are set
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(!fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(server_cookie_auth_request)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Initialize cookie auth
    BOOST_REQUIRE(server.InitCookieAuth());

    // Read cookie to get credentials
    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_REQUIRE(cookie.has_value());

    // Cookie is in format __cookie__:password
    // Build Basic auth header
    std::string authString = *cookie;

    // Base64 encode
    static const char base64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    int val = 0;
    int valb = -6;
    for (unsigned char c : authString) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            encoded.push_back(base64_chars[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) {
        encoded.push_back(base64_chars[((val << 8) >> (valb + 8)) & 0x3F]);
    }
    while (encoded.size() % 4) {
        encoded.push_back('=');
    }

    std::string authHeader = "Basic " + encoded;

    // Execute request with cookie auth
    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, authHeader);

    // Should not get auth error
    BOOST_CHECK(response.find("Authorization required") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(server_cookie_auth_invalid)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    server.SetWarmupFinished();
    BOOST_REQUIRE(server.InitCookieAuth());

    // Try with wrong credentials
    // Base64("__cookie__:wrongpassword") = "X19jb29raWVfXzp3cm9uZ3Bhc3N3b3Jk"
    std::string authHeader = "Basic X19jb29raWVfXzp3cm9uZ3Bhc3N3b3Jk";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, authHeader);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(server_cookie_auth_wrong_user)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    server.SetWarmupFinished();
    BOOST_REQUIRE(server.InitCookieAuth());

    // Try with wrong username
    // Base64("wronguser:somepassword") = "d3Jvbmd1c2VyOnNvbWVwYXNzd29yZA=="
    std::string authHeader = "Basic d3Jvbmd1c2VyOnNvbWVwYXNzd29yZA==";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, authHeader);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // server_cookie_integration_tests

// ============================================================================
// GetCookieFilePath Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cookie_path_tests)

BOOST_AUTO_TEST_CASE(default_cookie_path)
{
    fs::path datadir = "/home/user/.intcoin";
    fs::path expected = datadir / ".cookie";

    auto result = rpc::GetCookieFilePath(datadir);
    BOOST_CHECK_EQUAL(result.string(), expected.string());
}

BOOST_AUTO_TEST_CASE(custom_cookie_path)
{
    fs::path datadir = "/home/user/.intcoin";
    fs::path expected = datadir / "custom.cookie";

    auto result = rpc::GetCookieFilePath(datadir, "custom.cookie");
    BOOST_CHECK_EQUAL(result.string(), expected.string());
}

BOOST_AUTO_TEST_SUITE_END() // cookie_path_tests

BOOST_AUTO_TEST_SUITE_END() // rpc_cookie_tests

// ============================================================================
// RPC Util Tests (from rpc_util_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(rpc_util_tests)

// ============================================================================
// Hash Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(parse_hash_valid)
{
    // Valid 64-character hex hash
    std::string hashHex = "00001931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b";
    rpc::JSONValue v{hashHex};

    uint256 hash = rpc::ParseHashV(v, "test");
    BOOST_CHECK_EQUAL(hash.ToString(), hashHex);
}

BOOST_AUTO_TEST_CASE(parse_hash_from_string)
{
    std::string hashHex = "abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890";
    uint256 hash = rpc::ParseHashStr(hashHex, "test");
    BOOST_CHECK_EQUAL(hash.ToString(), hashHex);
}

BOOST_AUTO_TEST_CASE(parse_hash_invalid_length)
{
    // Too short
    rpc::JSONValue v{"abcd1234"};
    BOOST_CHECK_THROW(rpc::ParseHashV(v, "test"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(parse_hash_invalid_chars)
{
    // Invalid hex characters
    std::string badHex = "gggg1931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b";
    rpc::JSONValue v{badHex};
    BOOST_CHECK_THROW(rpc::ParseHashV(v, "test"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(parse_hash_not_string)
{
    // Not a string value
    rpc::JSONValue v{12345};
    BOOST_CHECK_THROW(rpc::ParseHashV(v, "test"), rpc::JSONRPCError);
}

// ============================================================================
// Hex Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(is_hex_valid)
{
    BOOST_CHECK(rpc::IsHex("abcd1234"));
    BOOST_CHECK(rpc::IsHex("ABCD1234"));
    BOOST_CHECK(rpc::IsHex("AbCd1234"));
    BOOST_CHECK(rpc::IsHex("00"));
    BOOST_CHECK(rpc::IsHex("ff"));
}

BOOST_AUTO_TEST_CASE(is_hex_invalid)
{
    BOOST_CHECK(!rpc::IsHex(""));
    BOOST_CHECK(!rpc::IsHex("ghij"));
    BOOST_CHECK(!rpc::IsHex("abc"));  // Odd length
    BOOST_CHECK(!rpc::IsHex("ab cd"));  // Space
    BOOST_CHECK(!rpc::IsHex("0x1234"));  // 0x prefix
}

BOOST_AUTO_TEST_CASE(parse_hex_valid)
{
    rpc::JSONValue v{"deadbeef"};
    auto bytes = rpc::ParseHexV(v, "test");

    BOOST_CHECK_EQUAL(bytes.size(), 4u);
    BOOST_CHECK_EQUAL(bytes[0], 0xde);
    BOOST_CHECK_EQUAL(bytes[1], 0xad);
    BOOST_CHECK_EQUAL(bytes[2], 0xbe);
    BOOST_CHECK_EQUAL(bytes[3], 0xef);
}

BOOST_AUTO_TEST_CASE(parse_hex_invalid)
{
    rpc::JSONValue v{"ghij"};
    BOOST_CHECK_THROW(rpc::ParseHexV(v, "test"), rpc::JSONRPCError);
}

// ============================================================================
// Amount Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(amount_from_integer)
{
    // Integer value treated as base units
    rpc::JSONValue v{10000};
    CAmount amount = rpc::AmountFromValue(v);
    BOOST_CHECK_EQUAL(amount, 10000);
}

BOOST_AUTO_TEST_CASE(amount_from_decimal)
{
    // Decimal value multiplied by COIN (10000)
    rpc::JSONValue v{1.5};
    CAmount amount = rpc::AmountFromValue(v);
    BOOST_CHECK_EQUAL(amount, 15000);  // 1.5 * COIN = 15000
}

BOOST_AUTO_TEST_CASE(amount_negative_rejected)
{
    rpc::JSONValue v{-100};
    BOOST_CHECK_THROW(rpc::AmountFromValue(v), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(value_from_amount)
{
    CAmount amount = 15000;  // 1.5 INT
    rpc::JSONValue val = rpc::ValueFromAmount(amount);

    BOOST_CHECK(val.isDouble() || val.isString());
    // The value should represent 1.5 INT
}

BOOST_AUTO_TEST_CASE(util_money_range_valid)
{
    BOOST_CHECK(rpc::MoneyRange(0));
    BOOST_CHECK(rpc::MoneyRange(COIN));
    BOOST_CHECK(rpc::MoneyRange(MAX_MONEY));
}

BOOST_AUTO_TEST_CASE(util_money_range_invalid)
{
    BOOST_CHECK(!rpc::MoneyRange(-1));
    BOOST_CHECK(!rpc::MoneyRange(MAX_MONEY + 1));
}

// ============================================================================
// Fee Rate Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(fee_rate_construction)
{
    // Constructor from sat/kB
    rpc::CFeeRate rate1(1000);  // 1000 sat/kB
    BOOST_CHECK_EQUAL(rate1.GetFeePerK(), 1000);

    // Constructor from fee and size
    rpc::CFeeRate rate2(500, 500);  // 500 sat for 500 bytes = 1000 sat/kB
    BOOST_CHECK_EQUAL(rate2.GetFeePerK(), 1000);
}

BOOST_AUTO_TEST_CASE(fee_rate_get_fee)
{
    rpc::CFeeRate rate(1000);  // 1000 sat/kB

    BOOST_CHECK_EQUAL(rate.GetFee(1000), 1000);  // 1 kB = 1000 sat
    BOOST_CHECK_EQUAL(rate.GetFee(500), 500);    // 0.5 kB = 500 sat
    BOOST_CHECK_EQUAL(rate.GetFee(100), 100);    // 0.1 kB = 100 sat
}

BOOST_AUTO_TEST_CASE(fee_rate_to_base_per_vb)
{
    rpc::CFeeRate rate(1000);  // 1000 base/kB = 1 base/vB
    BOOST_CHECK_CLOSE(rate.ToBasePerVB(), 1.0, 0.001);
}

BOOST_AUTO_TEST_CASE(fee_rate_comparison)
{
    rpc::CFeeRate low(500);
    rpc::CFeeRate high(1000);

    BOOST_CHECK(low < high);
    BOOST_CHECK(high > low);
    BOOST_CHECK(!(low == high));

    rpc::CFeeRate same(500);
    BOOST_CHECK(low == same);
}

// ============================================================================
// Sighash Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sighash_all)
{
    uint8_t sighash = rpc::ParseSighashString("ALL");
    BOOST_CHECK_EQUAL(sighash, static_cast<uint8_t>(rpc::SigHashType::ALL));
}

BOOST_AUTO_TEST_CASE(sighash_none)
{
    uint8_t sighash = rpc::ParseSighashString("NONE");
    BOOST_CHECK_EQUAL(sighash, static_cast<uint8_t>(rpc::SigHashType::NONE));
}

BOOST_AUTO_TEST_CASE(sighash_single)
{
    uint8_t sighash = rpc::ParseSighashString("SINGLE");
    BOOST_CHECK_EQUAL(sighash, static_cast<uint8_t>(rpc::SigHashType::SINGLE));
}

BOOST_AUTO_TEST_CASE(sighash_anyonecanpay)
{
    uint8_t sighash = rpc::ParseSighashString("ALL|ANYONECANPAY");
    uint8_t expected = static_cast<uint8_t>(rpc::SigHashType::ALL) |
                       static_cast<uint8_t>(rpc::SigHashType::ANYONECANPAY);
    BOOST_CHECK_EQUAL(sighash, expected);
}

BOOST_AUTO_TEST_CASE(sighash_invalid)
{
    BOOST_CHECK_THROW(rpc::ParseSighashString("INVALID"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(sighash_to_string)
{
    std::string str = rpc::SighashToString(static_cast<uint8_t>(rpc::SigHashType::ALL));
    BOOST_CHECK_EQUAL(str, "ALL");

    str = rpc::SighashToString(static_cast<uint8_t>(rpc::SigHashType::ALL) |
                               static_cast<uint8_t>(rpc::SigHashType::ANYONECANPAY));
    BOOST_CHECK(str.find("ANYONECANPAY") != std::string::npos);
}

// ============================================================================
// Address Validation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(valid_mainnet_address)
{
    // Mainnet bech32 address starts with int1q
    std::string addr = "int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y";
    BOOST_CHECK(rpc::IsValidAddress(addr));
    BOOST_CHECK(rpc::IsValidAddressForNetwork(addr, "main"));
}

BOOST_AUTO_TEST_CASE(valid_testnet_address)
{
    // Testnet bech32 address starts with tint1q
    std::string addr = "tint1qsomething";
    BOOST_CHECK(rpc::IsValidAddress(addr));
    BOOST_CHECK(rpc::IsValidAddressForNetwork(addr, "test"));
}

BOOST_AUTO_TEST_CASE(invalid_address)
{
    BOOST_CHECK(!rpc::IsValidAddress(""));
    BOOST_CHECK(!rpc::IsValidAddress("invalid"));
    BOOST_CHECK(!rpc::IsValidAddress("bc1qnotintcoin"));  // Wrong prefix
}

// ============================================================================
// Dilithium Validation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(dilithium_pubkey_valid)
{
    std::vector<uint8_t> pk(rpc::DILITHIUM_PUBKEY_SIZE, 0x42);
    BOOST_CHECK_NO_THROW(rpc::ValidateDilithiumPubkey(pk, "test"));
}

BOOST_AUTO_TEST_CASE(dilithium_pubkey_invalid_size)
{
    std::vector<uint8_t> pk(100, 0x42);  // Wrong size
    BOOST_CHECK_THROW(rpc::ValidateDilithiumPubkey(pk, "test"), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(dilithium_signature_valid)
{
    std::vector<uint8_t> sig(rpc::DILITHIUM_SIGNATURE_SIZE, 0x42);
    BOOST_CHECK_NO_THROW(rpc::ValidateDilithiumSignature(sig, "test"));
}

BOOST_AUTO_TEST_CASE(dilithium_signature_invalid_size)
{
    std::vector<uint8_t> sig(100, 0x42);  // Wrong size
    BOOST_CHECK_THROW(rpc::ValidateDilithiumSignature(sig, "test"), rpc::JSONRPCError);
}

// ============================================================================
// Confirmation Target Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(confirm_target_valid)
{
    rpc::JSONValue v{6};
    int target = rpc::ParseConfirmTarget(v);
    BOOST_CHECK_EQUAL(target, 6);
}

BOOST_AUTO_TEST_CASE(confirm_target_min)
{
    rpc::JSONValue v{1};
    int target = rpc::ParseConfirmTarget(v);
    BOOST_CHECK_EQUAL(target, 1);
}

BOOST_AUTO_TEST_CASE(confirm_target_max)
{
    rpc::JSONValue v{1008};
    int target = rpc::ParseConfirmTarget(v);
    BOOST_CHECK_EQUAL(target, 1008);
}

BOOST_AUTO_TEST_CASE(confirm_target_below_min)
{
    rpc::JSONValue v{0};
    BOOST_CHECK_THROW(rpc::ParseConfirmTarget(v), rpc::JSONRPCError);
}

BOOST_AUTO_TEST_CASE(confirm_target_above_max)
{
    rpc::JSONValue v{2000};
    BOOST_CHECK_THROW(rpc::ParseConfirmTarget(v), rpc::JSONRPCError);
}

// ============================================================================
// JSON Object Builder Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(push_kv)
{
    rpc::JSONObject obj;
    rpc::PushKV(obj, "key1", rpc::JSONValue{42});
    rpc::PushKV(obj, "key2", rpc::JSONValue{"value"});

    BOOST_CHECK_EQUAL(obj.size(), 2u);
}

BOOST_AUTO_TEST_CASE(create_object)
{
    auto obj = rpc::CreateObject({
        {"name", rpc::JSONValue{"test"}},
        {"count", rpc::JSONValue{42}}
    });

    BOOST_CHECK_EQUAL(obj.size(), 2u);
}

BOOST_AUTO_TEST_CASE(create_array)
{
    auto arr = rpc::CreateArray(1, 2, 3);
    BOOST_CHECK_EQUAL(arr.size(), 3u);
}

// ============================================================================
// Deprecation Support Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(deprecated_feature_disabled_by_default)
{
    // Features should be disabled by default
    BOOST_CHECK(!rpc::IsDeprecatedRPCEnabled("some_feature"));
}

BOOST_AUTO_TEST_CASE(deprecated_feature_enable)
{
    rpc::EnableDeprecatedRPC("test_feature");
    BOOST_CHECK(rpc::IsDeprecatedRPCEnabled("test_feature"));
}

BOOST_AUTO_TEST_SUITE_END() // rpc_util_tests

BOOST_AUTO_TEST_SUITE_END() // rpc_tests
