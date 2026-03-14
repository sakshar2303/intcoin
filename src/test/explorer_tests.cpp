// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <explorer/explorer.h>

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(explorer_tests)

BOOST_AUTO_TEST_CASE(explorer_config_defaults) {
    explorer::ExplorerConfig config;

    BOOST_CHECK_EQUAL(config.http_port, 2280);
    BOOST_CHECK_EQUAL(config.ws_port, 2281);
    BOOST_CHECK_EQUAL(config.bind_address, "0.0.0.0");
    BOOST_CHECK(config.enable_websocket);
    BOOST_CHECK(config.enable_api);
    BOOST_CHECK(config.enable_rich_list);
    BOOST_CHECK_EQUAL(config.rich_list_size, 100);
    BOOST_CHECK_EQUAL(config.cache_ttl_seconds, 10);
}

BOOST_AUTO_TEST_CASE(explorer_not_initialized) {
    explorer::Explorer exp;

    // Should not be running
    BOOST_CHECK(!exp.IsRunning());

    // Start should fail without initialization
    BOOST_CHECK(!exp.Start());
}

BOOST_AUTO_TEST_CASE(block_summary_struct) {
    explorer::BlockSummary summary;

    BOOST_CHECK(summary.hash.IsNull());
    BOOST_CHECK_EQUAL(summary.height, 0);
    BOOST_CHECK_EQUAL(summary.timestamp, 0);
    BOOST_CHECK_EQUAL(summary.tx_count, 0);
    BOOST_CHECK_EQUAL(summary.size, 0);
    BOOST_CHECK_EQUAL(summary.total_fees, 0);
    BOOST_CHECK_EQUAL(summary.reward, 0);
}

BOOST_AUTO_TEST_CASE(transaction_summary_struct) {
    explorer::TransactionSummary summary;

    BOOST_CHECK(summary.txid.IsNull());
    BOOST_CHECK(summary.block_hash.IsNull());
    BOOST_CHECK_EQUAL(summary.block_height, -1);
    BOOST_CHECK_EQUAL(summary.timestamp, 0);
    BOOST_CHECK_EQUAL(summary.value, 0);
    BOOST_CHECK_EQUAL(summary.fee, 0);
    BOOST_CHECK_EQUAL(summary.confirmations, 0);
    BOOST_CHECK(!summary.is_coinbase);
}

BOOST_AUTO_TEST_CASE(address_stats_struct) {
    explorer::AddressStats stats;

    BOOST_CHECK(stats.address.empty());
    BOOST_CHECK_EQUAL(stats.balance, 0);
    BOOST_CHECK_EQUAL(stats.total_received, 0);
    BOOST_CHECK_EQUAL(stats.total_sent, 0);
    BOOST_CHECK_EQUAL(stats.tx_count, 0);
    BOOST_CHECK_EQUAL(stats.utxo_count, 0);
}

BOOST_AUTO_TEST_CASE(network_stats_struct) {
    explorer::NetworkStats stats;

    BOOST_CHECK_EQUAL(stats.block_height, 0);
    BOOST_CHECK(stats.best_block_hash.IsNull());
    BOOST_CHECK_EQUAL(stats.difficulty, 0.0);
    BOOST_CHECK_EQUAL(stats.mempool_size, 0);
    BOOST_CHECK_EQUAL(stats.total_supply, 0);
}

BOOST_AUTO_TEST_CASE(search_result_types) {
    explorer::SearchResult result;

    // Default is NONE
    BOOST_CHECK(result.type == explorer::SearchResultType::NONE);
    BOOST_CHECK(result.value.empty());
    BOOST_CHECK(result.display_name.empty());
}

BOOST_AUTO_TEST_CASE(rich_list_entry_struct) {
    explorer::RichListEntry entry;

    BOOST_CHECK(entry.address.empty());
    BOOST_CHECK_EQUAL(entry.balance, 0);
    BOOST_CHECK_EQUAL(entry.percentage, 0.0);
    BOOST_CHECK_EQUAL(entry.tx_count, 0);
}

BOOST_AUTO_TEST_CASE(ws_event_types) {
    // Test WebSocket event types exist
    BOOST_CHECK(explorer::WsEventType::NEW_BLOCK == explorer::WsEventType::NEW_BLOCK);
    BOOST_CHECK(explorer::WsEventType::NEW_TRANSACTION == explorer::WsEventType::NEW_TRANSACTION);
    BOOST_CHECK(explorer::WsEventType::PRICE_UPDATE == explorer::WsEventType::PRICE_UPDATE);
    BOOST_CHECK(explorer::WsEventType::NETWORK_STATS == explorer::WsEventType::NETWORK_STATS);
}

BOOST_AUTO_TEST_CASE(ws_message_struct) {
    explorer::WsMessage msg;
    msg.type = explorer::WsEventType::NEW_BLOCK;
    msg.payload = R"({"height": 100})";

    BOOST_CHECK(msg.type == explorer::WsEventType::NEW_BLOCK);
    BOOST_CHECK_EQUAL(msg.payload, R"({"height": 100})");
}

BOOST_AUTO_TEST_SUITE_END()
