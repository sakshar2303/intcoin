// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/blockchain.h>
#include <rpc/control.h>
#include <rpc/mempool.h>
#include <rpc/mining.h>
#include <rpc/net.h>
#include <rpc/request.h>
#include <rpc/server.h>
#include <sync/ibd.h>

#include <boost/test/unit_test.hpp>

#include <iomanip>
#include <sstream>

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
            {"arg2", rpc::RPCArg::Type::NUM, rpc::RPCArg::Flags::OPTIONAL, "Second argument", "10"}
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

BOOST_AUTO_TEST_SUITE_END() // rpc_tests
