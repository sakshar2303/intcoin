// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <rpc/wallet.h>
#include <rpc/mempool.h>
#include <rpc/mining.h>
#include <rpc/rawtransaction.h>
#include <rpc/request.h>
#include <mempool/mempool.h>
#include <wallet/wallet.h>
#include <wallet/txbuilder.h>
#include <wallet/walletdb.h>
#include <primitives/address.h>

#include <filesystem>
#include <memory>

namespace {

// Test fixture for wallet RPC tests
struct WalletRPCFixture {
    wallet::WalletDB walletdb;
    wallet::WalletUTXOSet utxoset;
    std::map<wallet::CKeyID, wallet::CKey> keys;
    std::map<wallet::CKeyID, wallet::CPubKey> pubkeys;
    rpc::WalletContext ctx;
    std::filesystem::path testdir;

    WalletRPCFixture() {
        // Create test directory
        testdir = std::filesystem::temp_directory_path() / "intcoin_wallet_test";
        std::filesystem::create_directories(testdir);

        // Open wallet database
        walletdb.Open((testdir / "wallet").string());

        // Set up context
        ctx.walletdb = &walletdb;
        ctx.utxoset = &utxoset;
        ctx.keys = &keys;
        ctx.pubkeys = &pubkeys;
        ctx.getChainHeight = []() { return 100; };

        rpc::SetWalletContext(&ctx);
    }

    ~WalletRPCFixture() {
        rpc::SetWalletContext(nullptr);
        walletdb.Close();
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
    // Generate an address
    wallet::CKey key;
    key.MakeNewKey();
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyId(pubkey);

    // Add some coins
    COutPoint outpoint;
    outpoint.hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    outpoint.n = 0;

    CTxOut txout;
    txout.nValue = 100 * COIN;  // 100 INT
    txout.scriptPubKey = wallet::GetScriptForDestination(keyId);

    wallet::Coin coin(outpoint, txout, 50, false);
    utxoset.AddCoin(coin);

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
    // Add a coin
    COutPoint outpoint;
    outpoint.hash.SetHex("abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
    outpoint.n = 1;

    CTxOut txout;
    txout.nValue = 50 * COIN;

    wallet::Coin coin(outpoint, txout, 90, false);
    utxoset.AddCoin(coin);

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

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Mempool RPC Tests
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

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Raw Transaction RPC Tests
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

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Mining RPC Tests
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

BOOST_AUTO_TEST_SUITE_END()
