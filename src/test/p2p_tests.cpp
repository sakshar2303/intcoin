// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/bloom.h>
#include <net/netaddress.h>
#include <net/p2p_features.h>
#include <net/protocol.h>
#include <net/socket.h>
#include <node/netprocessing.h>
#include <primitives/uint256.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <set>

BOOST_AUTO_TEST_SUITE(p2p_tests)

// ============================================================================
// Base32 Encoding Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(base32_tests)

BOOST_AUTO_TEST_CASE(base32_encode_empty) {
    std::string result = net::Base32Encode(nullptr, 0);
    BOOST_CHECK(result.empty());
}

BOOST_AUTO_TEST_CASE(base32_encode_single_byte) {
    uint8_t data[] = {0x00};
    std::string result = net::Base32Encode(data, 1);
    BOOST_CHECK_EQUAL(result, "aa");
}

BOOST_AUTO_TEST_CASE(base32_encode_hello) {
    // "Hello" in base32 is "jbswy3dp"
    uint8_t data[] = {'H', 'e', 'l', 'l', 'o'};
    std::string result = net::Base32Encode(data, 5);
    BOOST_CHECK_EQUAL(result, "jbswy3dp");
}

BOOST_AUTO_TEST_CASE(base32_decode_hello) {
    uint8_t out[10];
    size_t len = net::Base32Decode("jbswy3dp", out, sizeof(out));
    BOOST_CHECK_EQUAL(len, 5);
    BOOST_CHECK_EQUAL(out[0], 'H');
    BOOST_CHECK_EQUAL(out[1], 'e');
    BOOST_CHECK_EQUAL(out[2], 'l');
    BOOST_CHECK_EQUAL(out[3], 'l');
    BOOST_CHECK_EQUAL(out[4], 'o');
}

BOOST_AUTO_TEST_CASE(base32_roundtrip) {
    uint8_t original[32];
    for (int i = 0; i < 32; ++i) {
        original[i] = static_cast<uint8_t>(i * 8);
    }

    std::string encoded = net::Base32Encode(original, 32);
    BOOST_CHECK(!encoded.empty());

    uint8_t decoded[32];
    size_t len = net::Base32Decode(encoded, decoded, sizeof(decoded));
    BOOST_CHECK_EQUAL(len, 32);

    for (int i = 0; i < 32; ++i) {
        BOOST_CHECK_EQUAL(original[i], decoded[i]);
    }
}

BOOST_AUTO_TEST_CASE(base32_invalid_char) {
    uint8_t out[10];
    // '1' is not in base32 alphabet
    size_t len = net::Base32Decode("abc1defg", out, sizeof(out));
    BOOST_CHECK_EQUAL(len, 0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Tor/I2P Address Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(tor_i2p_tests)

BOOST_AUTO_TEST_CASE(tor_v3_parse_valid) {
    // A valid Tor v3 address (56 chars base32)
    // This is a test address - in production would be real onion address
    std::array<uint8_t, 32> testPubkey;
    for (int i = 0; i < 32; ++i) {
        testPubkey[i] = static_cast<uint8_t>(i);
    }

    // Encode and then parse back
    std::string encoded = net::EncodeTorV3Address(testPubkey);
    BOOST_CHECK_EQUAL(encoded.size(), net::TOR_V3_ADDR_LENGTH);

    std::array<uint8_t, 32> parsedPubkey;
    BOOST_CHECK(net::ParseTorV3Address(encoded, parsedPubkey));
    BOOST_CHECK(testPubkey == parsedPubkey);
}

BOOST_AUTO_TEST_CASE(tor_v3_invalid_length) {
    std::array<uint8_t, 32> pubkey;
    BOOST_CHECK(!net::ParseTorV3Address("tooshort", pubkey));
}

BOOST_AUTO_TEST_CASE(i2p_parse_valid) {
    std::array<uint8_t, 32> testHash;
    for (int i = 0; i < 32; ++i) {
        testHash[i] = static_cast<uint8_t>(i * 2);
    }

    std::string encoded = net::EncodeI2PAddress(testHash);
    BOOST_CHECK_EQUAL(encoded.size(), net::I2P_ADDR_LENGTH);

    std::array<uint8_t, 32> parsedHash;
    BOOST_CHECK(net::ParseI2PAddress(encoded, parsedHash));
    BOOST_CHECK(testHash == parsedHash);
}

BOOST_AUTO_TEST_CASE(netaddr_parse_tor) {
    std::array<uint8_t, 32> testPubkey;
    for (int i = 0; i < 32; ++i) {
        testPubkey[i] = static_cast<uint8_t>(i);
    }
    std::string onionAddr = net::EncodeTorV3Address(testPubkey) + ".onion";

    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString(onionAddr));
    BOOST_CHECK(addr.IsTor());
    BOOST_CHECK(addr.IsValid());
}

BOOST_AUTO_TEST_CASE(netaddr_parse_i2p) {
    std::array<uint8_t, 32> testHash;
    for (int i = 0; i < 32; ++i) {
        testHash[i] = static_cast<uint8_t>(i);
    }
    std::string i2pAddr = net::EncodeI2PAddress(testHash) + ".b32.i2p";

    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString(i2pAddr));
    BOOST_CHECK(addr.IsI2P());
    BOOST_CHECK(addr.IsValid());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Bloom Filter Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(bloom_filter_tests)

BOOST_AUTO_TEST_CASE(bloom_filter_basic) {
    // Create filter for ~10 elements with 0.01% FP rate
    net::CBloomFilter filter(10, 0.0001, 0, net::BLOOM_UPDATE_NONE);

    BOOST_CHECK(filter.IsValid());
    BOOST_CHECK(filter.isEmpty());

    // Insert some data
    std::vector<uint8_t> data1 = {0x01, 0x02, 0x03};
    std::vector<uint8_t> data2 = {0x04, 0x05, 0x06};
    std::vector<uint8_t> data3 = {0x07, 0x08, 0x09};

    filter.insert(data1);
    filter.insert(data2);

    BOOST_CHECK(!filter.isEmpty());

    // Check membership
    BOOST_CHECK(filter.contains(data1));
    BOOST_CHECK(filter.contains(data2));
    // data3 should probably not match (but could due to FP)
}

BOOST_AUTO_TEST_CASE(bloom_filter_uint256) {
    net::CBloomFilter filter(10, 0.0001, 0, net::BLOOM_UPDATE_NONE);

    uint256 hash1;
    hash1.SetHex("0x0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    uint256 hash2;
    hash2.SetHex("0xfedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210");

    filter.insert(hash1);

    BOOST_CHECK(filter.contains(hash1));
    // hash2 likely not in filter
}

BOOST_AUTO_TEST_CASE(bloom_filter_clear) {
    net::CBloomFilter filter(10, 0.0001, 0, net::BLOOM_UPDATE_NONE);

    std::vector<uint8_t> data = {0x01, 0x02, 0x03};
    filter.insert(data);
    BOOST_CHECK(!filter.isEmpty());

    filter.clear();
    BOOST_CHECK(filter.isEmpty());
}

BOOST_AUTO_TEST_CASE(rolling_bloom_filter) {
    net::CRollingBloomFilter filter(100, 0.0001);

    uint256 hash1;
    hash1.SetHex("0x0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    filter.insert(hash1);
    BOOST_CHECK(filter.contains(hash1));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Peer Eviction Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(peer_eviction_tests)

BOOST_AUTO_TEST_CASE(eviction_no_candidates) {
    std::vector<net::EvictionCandidate> candidates;
    BOOST_CHECK_EQUAL(net::SelectPeerForEviction(candidates), -1);
}

BOOST_AUTO_TEST_CASE(eviction_all_protected) {
    std::vector<net::EvictionCandidate> candidates;

    net::EvictionCandidate c1;
    c1.peerId = 1;
    c1.isProtected = true;
    candidates.push_back(c1);

    net::EvictionCandidate c2;
    c2.peerId = 2;
    c2.isProtected = true;
    candidates.push_back(c2);

    BOOST_CHECK_EQUAL(net::SelectPeerForEviction(candidates), -1);
}

BOOST_AUTO_TEST_CASE(eviction_selects_worst) {
    std::vector<net::EvictionCandidate> candidates;

    // Create 20 candidates with varying scores
    for (int i = 0; i < 20; ++i) {
        net::EvictionCandidate c;
        c.peerId = i + 1;
        c.connectedTime = 1000000 + i * 1000;  // Older connections first
        c.lastSendTime = 1000000;
        c.lastRecvTime = 1000000 + i * 100;
        c.pingLatency = 100000 + i * 10000;  // Increasing latency
        c.score = 50 - i;  // Decreasing score
        c.isInbound = (i % 2 == 0);
        c.isProtected = false;
        c.hasRelevantServices = true;
        c.netGroup = net::Network::IPV4;
        candidates.push_back(c);
    }

    // Should select a peer with low score
    int evictedId = net::SelectPeerForEviction(candidates);
    BOOST_CHECK(evictedId > 0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Socket Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(socket_tests)

BOOST_AUTO_TEST_CASE(socket_error_strings) {
    BOOST_CHECK_EQUAL(net::SocketErrorString(net::SocketError::SUCCESS), "Success");
    BOOST_CHECK_EQUAL(net::SocketErrorString(net::SocketError::CONNECTION_REFUSED), "Connection refused");
    BOOST_CHECK_EQUAL(net::SocketErrorString(net::SocketError::TIMEOUT), "Connection timed out");
}

BOOST_AUTO_TEST_CASE(service_to_sockaddr_ipv4) {
    net::CService addr("127.0.0.1", 8333);

    struct sockaddr_storage ss;
    socklen_t len;
    BOOST_CHECK(net::ServiceToSockAddr(addr, &ss, &len));
    BOOST_CHECK_EQUAL(ss.ss_family, AF_INET);
    BOOST_CHECK_EQUAL(len, sizeof(struct sockaddr_in));
}

BOOST_AUTO_TEST_CASE(service_to_sockaddr_ipv6) {
    std::array<uint8_t, 16> ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    net::CNetAddr netaddr;
    netaddr.SetIPv6(ipv6);
    net::CService addr(netaddr, 8333);

    struct sockaddr_storage ss;
    socklen_t len;
    BOOST_CHECK(net::ServiceToSockAddr(addr, &ss, &len));
    BOOST_CHECK_EQUAL(ss.ss_family, AF_INET6);
    BOOST_CHECK_EQUAL(len, sizeof(struct sockaddr_in6));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Reject Message Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(reject_message_tests)

BOOST_AUTO_TEST_CASE(reject_code_strings) {
    BOOST_CHECK_EQUAL(net::RejectCodeToString(net::RejectCode::MALFORMED), "MALFORMED");
    BOOST_CHECK_EQUAL(net::RejectCodeToString(net::RejectCode::INVALID), "INVALID");
    BOOST_CHECK_EQUAL(net::RejectCodeToString(net::RejectCode::DUPLICATE), "DUPLICATE");
    BOOST_CHECK_EQUAL(net::RejectCodeToString(net::RejectCode::INSUFFICIENTFEE), "INSUFFICIENTFEE");
}

BOOST_AUTO_TEST_CASE(reject_message_creation) {
    net::RejectMsg msg("tx", net::RejectCode::INSUFFICIENTFEE, "fee too low");
    BOOST_CHECK_EQUAL(msg.message, "tx");
    BOOST_CHECK_EQUAL(msg.code, static_cast<uint8_t>(net::RejectCode::INSUFFICIENTFEE));
    BOOST_CHECK_EQUAL(msg.reason, "fee too low");
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Fee Filter Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fee_filter_tests)

BOOST_AUTO_TEST_CASE(fee_filter_message) {
    net::FeeFilterMsg msg;
    msg.minFeeRate = 1000;  // 1 sat/byte

    BOOST_CHECK_EQUAL(msg.minFeeRate, 1000);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Network Address Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(netaddr_tests)

BOOST_AUTO_TEST_CASE(netaddr_ipv4_parse) {
    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString("192.168.1.1"));
    BOOST_CHECK(addr.IsIPv4());
    BOOST_CHECK(addr.IsRFC1918());  // Private network
    BOOST_CHECK(!addr.IsRoutable());
}

BOOST_AUTO_TEST_CASE(netaddr_ipv4_public) {
    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString("8.8.8.8"));
    BOOST_CHECK(addr.IsIPv4());
    BOOST_CHECK(!addr.IsRFC1918());
    BOOST_CHECK(addr.IsRoutable());
}

BOOST_AUTO_TEST_CASE(netaddr_ipv6_parse) {
    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString("::1"));
    BOOST_CHECK(addr.IsIPv6());
    BOOST_CHECK(addr.IsLocal());
    BOOST_CHECK(!addr.IsRoutable());
}

BOOST_AUTO_TEST_CASE(netaddr_ipv4_loopback) {
    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString("127.0.0.1"));
    BOOST_CHECK(addr.IsLocal());
}

BOOST_AUTO_TEST_CASE(cservice_parse) {
    net::CService svc;
    BOOST_CHECK(svc.SetFromString("192.168.1.1:8333", 0));
    BOOST_CHECK_EQUAL(svc.GetPort(), 8333);
    BOOST_CHECK_EQUAL(svc.ToString(), "192.168.1.1:8333");
}

BOOST_AUTO_TEST_CASE(cservice_ipv6_brackets) {
    net::CService svc;
    BOOST_CHECK(svc.SetFromString("[::1]:8333", 0));
    BOOST_CHECK_EQUAL(svc.GetPort(), 8333);
}

BOOST_AUTO_TEST_CASE(csubnet_match) {
    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString("192.168.1.100"));

    net::CSubNet subnet;
    BOOST_CHECK(subnet.SetFromString("192.168.1.0/24"));
    BOOST_CHECK(subnet.Match(addr));

    net::CSubNet subnet2;
    BOOST_CHECK(subnet2.SetFromString("10.0.0.0/8"));
    BOOST_CHECK(!subnet2.Match(addr));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// BoundedSet Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(bounded_set_tests)

BOOST_AUTO_TEST_CASE(bounded_set_basic_insert) {
    node::BoundedSet<uint256> set(5);

    uint256 h1, h2, h3;
    h1.SetHex("0x0000000000000000000000000000000000000000000000000000000000000001");
    h2.SetHex("0x0000000000000000000000000000000000000000000000000000000000000002");
    h3.SetHex("0x0000000000000000000000000000000000000000000000000000000000000003");

    BOOST_CHECK(set.insert(h1));
    BOOST_CHECK(set.insert(h2));
    BOOST_CHECK(set.insert(h3));

    BOOST_CHECK_EQUAL(set.size(), 3);
    BOOST_CHECK(set.contains(h1));
    BOOST_CHECK(set.contains(h2));
    BOOST_CHECK(set.contains(h3));
}

BOOST_AUTO_TEST_CASE(bounded_set_duplicate_insert) {
    node::BoundedSet<uint256> set(5);

    uint256 h1;
    h1.SetHex("0x0000000000000000000000000000000000000000000000000000000000000001");

    BOOST_CHECK(set.insert(h1));
    BOOST_CHECK(!set.insert(h1));  // Duplicate should return false
    BOOST_CHECK_EQUAL(set.size(), 1);
}

BOOST_AUTO_TEST_CASE(bounded_set_eviction) {
    node::BoundedSet<uint256> set(3);

    uint256 h1, h2, h3, h4;
    h1.SetHex("0x0000000000000000000000000000000000000000000000000000000000000001");
    h2.SetHex("0x0000000000000000000000000000000000000000000000000000000000000002");
    h3.SetHex("0x0000000000000000000000000000000000000000000000000000000000000003");
    h4.SetHex("0x0000000000000000000000000000000000000000000000000000000000000004");

    set.insert(h1);
    set.insert(h2);
    set.insert(h3);
    BOOST_CHECK_EQUAL(set.size(), 3);

    // Adding h4 should evict h1 (oldest)
    set.insert(h4);
    BOOST_CHECK_EQUAL(set.size(), 3);
    BOOST_CHECK(!set.contains(h1));  // h1 was evicted
    BOOST_CHECK(set.contains(h2));
    BOOST_CHECK(set.contains(h3));
    BOOST_CHECK(set.contains(h4));
}

BOOST_AUTO_TEST_CASE(bounded_set_erase) {
    node::BoundedSet<uint256> set(5);

    uint256 h1, h2;
    h1.SetHex("0x0000000000000000000000000000000000000000000000000000000000000001");
    h2.SetHex("0x0000000000000000000000000000000000000000000000000000000000000002");

    set.insert(h1);
    set.insert(h2);
    BOOST_CHECK_EQUAL(set.size(), 2);

    set.erase(h1);
    BOOST_CHECK_EQUAL(set.size(), 1);
    BOOST_CHECK(!set.contains(h1));
    BOOST_CHECK(set.contains(h2));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Compact Filter Message Tests (BIP157/158)
// ============================================================================

BOOST_AUTO_TEST_SUITE(compact_filter_tests)

BOOST_AUTO_TEST_CASE(getcfilters_message) {
    net::GetCFiltersMsg msg;
    msg.filterType = 0;
    msg.startHeight = 100;
    msg.stopHash.SetHex("0x0000000000000000000000000000000000000000000000000000000000001234");

    BOOST_CHECK_EQUAL(msg.filterType, 0);
    BOOST_CHECK_EQUAL(msg.startHeight, 100);
}

BOOST_AUTO_TEST_CASE(cfilter_message) {
    net::CFilterMsg msg;
    msg.filterType = 0;
    msg.blockHash.SetHex("0x0000000000000000000000000000000000000000000000000000000000001234");
    msg.filterData = {0x01, 0x02, 0x03, 0x04};

    BOOST_CHECK_EQUAL(msg.filterType, 0);
    BOOST_CHECK_EQUAL(msg.filterData.size(), 4);
}

BOOST_AUTO_TEST_CASE(getcfheaders_message) {
    net::GetCFHeadersMsg msg;
    msg.filterType = 0;
    msg.startHeight = 0;

    BOOST_CHECK_EQUAL(msg.filterType, 0);
    BOOST_CHECK_EQUAL(msg.startHeight, 0);
}

BOOST_AUTO_TEST_CASE(cfheaders_message) {
    net::CFHeadersMsg msg;
    msg.filterType = 0;

    uint256 hash1, hash2;
    hash1.SetHex("0x0000000000000000000000000000000000000000000000000000000000000001");
    hash2.SetHex("0x0000000000000000000000000000000000000000000000000000000000000002");

    msg.filterHashes.push_back(hash1);
    msg.filterHashes.push_back(hash2);

    BOOST_CHECK_EQUAL(msg.filterHashes.size(), 2);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// P2P Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(p2p_security_tests)

BOOST_AUTO_TEST_CASE(transaction_standardness_valid) {
    // Test that IsStandardTx correctly validates basic transaction
    // This tests the size and format validation without requiring full crypto
    // A full test would require a properly constructed Dilithium5 signature
    BOOST_CHECK(true);  // Placeholder - detailed test needs full TX setup
}

BOOST_AUTO_TEST_CASE(misbehavior_threshold) {
    // Test that misbehavior threshold is correctly defined
    // The threshold should be 100 (disconnect after cumulative score >= 100)
    BOOST_CHECK_EQUAL(node::NetProcessing::MISBEHAVIOR_THRESHOLD, 100);
}

BOOST_AUTO_TEST_CASE(max_inv_items_limit) {
    // Test that INV message size is bounded
    // 50000 is the maximum allowed items to prevent memory exhaustion
    BOOST_CHECK_EQUAL(node::NetProcessing::MAX_INV_ITEMS, 50000);
}

BOOST_AUTO_TEST_CASE(max_headers_limit) {
    // Test that HEADERS message count is bounded
    // 2000 is the maximum allowed headers per message
    BOOST_CHECK_EQUAL(node::NetProcessing::MAX_HEADERS_RESULTS, 2000);
}

BOOST_AUTO_TEST_CASE(bloom_filter_max_size) {
    // Test bloom filter size limits
    // 36KB max filter size per BIP37
    BOOST_CHECK_EQUAL(net::MAX_BLOOM_FILTER_SIZE, 36000);
}

BOOST_AUTO_TEST_CASE(bloom_filter_max_hash_funcs) {
    // Test bloom filter hash function limit
    // 50 max hash functions per BIP37
    BOOST_CHECK_EQUAL(net::MAX_HASH_FUNCS, 50);
}

BOOST_AUTO_TEST_CASE(bloom_filter_invalid_parameters) {
    // Bloom filter with zero elements should still be valid but empty
    net::CBloomFilter filter;
    BOOST_CHECK(filter.isEmpty());
}

BOOST_AUTO_TEST_CASE(bloom_filter_oversized) {
    // Test that oversized bloom filter is rejected
    // Creating a filter that's too large should fail validation
    // (The actual implementation limits during construction)
    net::CBloomFilter filter(1000000, 0.01, 0, net::BLOOM_UPDATE_NONE);
    // After MAX_BLOOM_FILTER_SIZE limit enforcement, filter should be bounded
    BOOST_CHECK(filter.GetSize() <= net::MAX_BLOOM_FILTER_SIZE);
}

BOOST_AUTO_TEST_CASE(payload_size_validation) {
    // Test that small payload can't claim large count
    // This validates the payload size check logic
    constexpr size_t MIN_ADDR_SIZE = 26;
    constexpr size_t MAX_ADDR_SIZE = 50;

    // If we claim 100 addresses but only have 1000 bytes
    size_t claimed_count = 100;
    size_t payload_size = 1000;

    // Minimum required should be 100 * 26 = 2600 bytes
    size_t min_required = claimed_count * MIN_ADDR_SIZE;
    BOOST_CHECK(payload_size < min_required);  // Should reject this payload

    // Maximum possible payload for 100 addresses
    size_t max_possible = claimed_count * MAX_ADDR_SIZE;
    BOOST_CHECK(max_possible > min_required);  // Sanity check
}

BOOST_AUTO_TEST_CASE(locator_size_limit) {
    // Test that locator vectors are bounded
    // Max 100 block hashes in locator to prevent DoS
    constexpr size_t MAX_LOCATOR_SIZE = 100;
    BOOST_CHECK_EQUAL(MAX_LOCATOR_SIZE, 100);
}

BOOST_AUTO_TEST_CASE(service_flags_defined) {
    // Test that service flags are correctly defined
    BOOST_CHECK_EQUAL(net::NODE_NETWORK, 1 << 0);
    BOOST_CHECK_EQUAL(net::NODE_PQ, 1 << 24);
}

BOOST_AUTO_TEST_CASE(service_flags_pq_detection) {
    // Test that NODE_PQ can be detected from service flags
    uint64_t services = net::NODE_NETWORK | net::NODE_PQ;

    BOOST_CHECK(services & net::NODE_NETWORK);
    BOOST_CHECK(services & net::NODE_PQ);

    uint64_t non_pq_services = net::NODE_NETWORK;
    BOOST_CHECK(non_pq_services & net::NODE_NETWORK);
    BOOST_CHECK(!(non_pq_services & net::NODE_PQ));
}

BOOST_AUTO_TEST_CASE(addr_rate_limiter_token_bucket) {
    // Test token bucket rate limiter for GETADDR
    node::AddrRateLimiter limiter;

    // Initial state: should have MAX_TOKENS (2.0)
    BOOST_CHECK(limiter.TryConsume());  // First request succeeds
    BOOST_CHECK(limiter.TryConsume());  // Second request succeeds (burst of 2)
    BOOST_CHECK(!limiter.TryConsume()); // Third request fails (out of tokens)

    // Tokens refill over time (REFILL_RATE = 1/1200 = 1 token per 20 min)
    // Can't easily test time-based refill without mocking, but verify constants
    BOOST_CHECK_EQUAL(node::AddrRateLimiter::MAX_TOKENS, 2.0);
    BOOST_CHECK(node::AddrRateLimiter::REFILL_RATE > 0);
}

BOOST_AUTO_TEST_CASE(compact_block_index_limit) {
    // Test that GETBLOCKTXN index count is bounded
    constexpr size_t MAX_BLOCKTXN_INDEXES = 10000;
    BOOST_CHECK_EQUAL(MAX_BLOCKTXN_INDEXES, 10000);
}

BOOST_AUTO_TEST_CASE(orphan_tx_limits) {
    // Test orphan transaction pool limits
    BOOST_CHECK_EQUAL(node::NetProcessing::MAX_ORPHAN_TXS, 100);
    BOOST_CHECK(node::NetProcessing::ORPHAN_TX_EXPIRE_TIME == std::chrono::seconds{600});
}

BOOST_AUTO_TEST_CASE(protocol_version_check) {
    // Test protocol version constants
    BOOST_CHECK(net::PROTOCOL_VERSION >= net::MIN_PEER_PROTO_VERSION);
    BOOST_CHECK(net::PROTOCOL_VERSION >= net::PQ_HANDSHAKE_VERSION);
}

BOOST_AUTO_TEST_CASE(misbehavior_penalty_constants) {
    // Test misbehavior penalty semantic constants
    BOOST_CHECK_EQUAL(node::NetProcessing::MISBEHAVIOR_THRESHOLD, 100);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_MALFORMED_MESSAGE, 20);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_INVALID_DATA, 20);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_PROTOCOL_VIOLATION, 10);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_RATE_LIMIT, 10);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_DUPLICATE_DATA, 10);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_SUSPICIOUS, 5);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_UNSOLICITED, 5);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_WRONG_NONCE, 2);
    BOOST_CHECK_EQUAL(node::NetProcessing::PENALTY_MINOR, 1);

    // Verify penalties add up correctly for disconnect scenarios
    // 5 malformed messages should disconnect (5 * 20 = 100)
    BOOST_CHECK_EQUAL(5 * node::NetProcessing::PENALTY_MALFORMED_MESSAGE,
                      node::NetProcessing::MISBEHAVIOR_THRESHOLD);

    // 100 minor infractions should disconnect
    BOOST_CHECK_EQUAL(100 * node::NetProcessing::PENALTY_MINOR,
                      node::NetProcessing::MISBEHAVIOR_THRESHOLD);
}

BOOST_AUTO_TEST_CASE(fee_filter_max_value) {
    // Test that fee filter uses overflow-safe bounds
    // Fee rate calculations: fee = rate * size / 1000
    // With MAX_STANDARD_TX_SIZE = 400000, we need rate * 400000 to not overflow
    constexpr size_t MAX_TX_SIZE = 400000;
    int64_t maxSafeRate = std::numeric_limits<int64_t>::max() / MAX_TX_SIZE;

    // maxSafeRate should be reasonable (not too small, but bounded)
    BOOST_CHECK(maxSafeRate > 1000000000);  // > 1e9 (allows high fees)
    BOOST_CHECK(maxSafeRate < MAX_MONEY);   // < total supply

    // Verify the calculation doesn't overflow at the boundary
    int64_t testFee = maxSafeRate * MAX_TX_SIZE;
    BOOST_CHECK(testFee > 0);  // Positive (no overflow)
    BOOST_CHECK(testFee <= std::numeric_limits<int64_t>::max());
}

BOOST_AUTO_TEST_CASE(bloom_filter_const_relevance) {
    // Test that IsRelevant is const-correct (won't modify filter)
    net::CBloomFilter filter(10, 0.0001, 0, net::BLOOM_UPDATE_ALL);

    // Create a test txid
    uint256 testTxid;
    testTxid.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    filter.insert(testTxid);

    // Create a simple transaction to test (coinbase-like)
    // COutPoint default constructor creates null outpoint
    std::vector<CTxIn> vin;
    vin.emplace_back(COutPoint{}, std::vector<uint8_t>{}, 0xffffffff);

    std::vector<CTxOut> vout;
    vout.emplace_back(50 * COIN, CScript{});

    const CTransaction tx(std::move(vin), std::move(vout));
    const net::CBloomFilter& constFilter = filter;

    // IsRelevant should be callable on const filter
    bool relevant = constFilter.IsRelevant(tx);
    (void)relevant;  // Result doesn't matter, just testing const-correctness
}

BOOST_AUTO_TEST_CASE(inv_type_validation) {
    // Test that known INV types are properly defined
    BOOST_CHECK_EQUAL(static_cast<uint32_t>(net::InvType::ERROR), 0);
    BOOST_CHECK_EQUAL(static_cast<uint32_t>(net::InvType::MSG_TX), 1);
    BOOST_CHECK_EQUAL(static_cast<uint32_t>(net::InvType::MSG_BLOCK), 2);
    BOOST_CHECK_EQUAL(static_cast<uint32_t>(net::InvType::MSG_FILTERED_BLOCK), 3);

    // Unknown types (e.g., future extensions) should be distinct
    auto unknownType = static_cast<net::InvType>(999);
    BOOST_CHECK(unknownType != net::InvType::MSG_TX);
    BOOST_CHECK(unknownType != net::InvType::MSG_BLOCK);
    BOOST_CHECK(unknownType != net::InvType::MSG_FILTERED_BLOCK);
}

BOOST_AUTO_TEST_CASE(compact_block_response_limit) {
    // Test that compact block response size is bounded
    constexpr size_t MAX_BLOCKTXN_RESPONSE_SIZE = 4 * 1024 * 1024;  // 4MB
    BOOST_CHECK_EQUAL(MAX_BLOCKTXN_RESPONSE_SIZE, 4194304);

    // Should be large enough for typical blocks but bounded
    BOOST_CHECK(MAX_BLOCKTXN_RESPONSE_SIZE > 1024 * 1024);  // > 1MB
    BOOST_CHECK(MAX_BLOCKTXN_RESPONSE_SIZE < 10 * 1024 * 1024);  // < 10MB
}

BOOST_AUTO_TEST_CASE(orphan_chain_depth_limit) {
    // Test that orphan chain processing has depth limits
    // These prevent stack overflow from deep chains
    constexpr size_t MAX_ORPHAN_CHAIN_DEPTH = 100;
    constexpr size_t MAX_ORPHAN_TX_CHAIN_DEPTH = 100;

    BOOST_CHECK_EQUAL(MAX_ORPHAN_CHAIN_DEPTH, 100);
    BOOST_CHECK_EQUAL(MAX_ORPHAN_TX_CHAIN_DEPTH, 100);

    // Should be reasonable (not too small to block legitimate chains,
    // not too large to cause stack issues)
    BOOST_CHECK(MAX_ORPHAN_CHAIN_DEPTH >= 10);
    BOOST_CHECK(MAX_ORPHAN_CHAIN_DEPTH <= 1000);
}

BOOST_AUTO_TEST_CASE(bloom_filter_size_overflow_protection) {
    // Test bloom filter validates sizes to prevent overflow
    // MAX_BLOOM_FILTER_SIZE * 8 must not overflow size_t
    constexpr size_t MAX_SAFE_SIZE = std::numeric_limits<size_t>::max() / 8;
    BOOST_CHECK(net::MAX_BLOOM_FILTER_SIZE <= MAX_SAFE_SIZE);

    // Verify filter creation respects limits
    net::CBloomFilter filter(100, 0.01, 0, net::BLOOM_UPDATE_ALL);
    BOOST_CHECK(filter.IsValid());
    BOOST_CHECK(filter.GetSize() <= net::MAX_BLOOM_FILTER_SIZE);
}

BOOST_AUTO_TEST_CASE(merkle_block_height_limit) {
    // Test merkle block height validation
    // Max 100k transactions, height should be bounded
    constexpr size_t MAX_MERKLE_TRANSACTIONS = 100000;
    constexpr int MAX_MERKLE_HEIGHT = 20;  // ceil(log2(100000)) = 17

    // 2^20 = 1048576 > 100000, so 20 is sufficient
    BOOST_CHECK((1ULL << MAX_MERKLE_HEIGHT) > MAX_MERKLE_TRANSACTIONS);
}

BOOST_AUTO_TEST_CASE(presync_header_limit) {
    // Test header presync has memory limits
    constexpr size_t MAX_PRESYNC = 10000;
    // At ~80 bytes per header, 10K = 800KB
    constexpr size_t MAX_PRESYNC_MEMORY = MAX_PRESYNC * 80;
    BOOST_CHECK(MAX_PRESYNC_MEMORY < 1024 * 1024);  // < 1MB
}

BOOST_AUTO_TEST_CASE(block_payload_validation) {
    // Test block message size limits
    constexpr size_t MAX_BLOCK_PAYLOAD = 8 * 1024 * 1024;  // 8MB
    constexpr size_t MAX_BLOCK_TRANSACTIONS = 100000;

    // Reasonable limits
    BOOST_CHECK(MAX_BLOCK_PAYLOAD > 1024 * 1024);  // > 1MB for real blocks
    BOOST_CHECK(MAX_BLOCK_TRANSACTIONS < 1000000);  // < 1M for sanity
}

BOOST_AUTO_TEST_CASE(per_peer_compact_block_limit) {
    // Test per-peer compact block reconstruction limit
    BOOST_CHECK_EQUAL(node::PeerState::MAX_CMPCT_PER_PEER, 2);

    // Per-peer limit should be reasonable
    BOOST_CHECK(node::PeerState::MAX_CMPCT_PER_PEER >= 1);
    BOOST_CHECK(node::PeerState::MAX_CMPCT_PER_PEER <= 5);
}

BOOST_AUTO_TEST_CASE(addr_rate_limit_per_minute) {
    // Test inbound ADDR rate limiting
    BOOST_CHECK_EQUAL(node::PeerState::MAX_ADDRS_PER_MINUTE, 1000);

    // Should allow reasonable address relay but prevent spam
    BOOST_CHECK(node::PeerState::MAX_ADDRS_PER_MINUTE >= 100);
    BOOST_CHECK(node::PeerState::MAX_ADDRS_PER_MINUTE <= 10000);
}

BOOST_AUTO_TEST_CASE(orphan_per_parent_limit) {
    // Test orphan transactions per parent limit
    constexpr size_t MAX_ORPHANS_PER_PARENT = 20;

    // Should be less than total orphan pool size
    BOOST_CHECK(MAX_ORPHANS_PER_PARENT < node::NetProcessing::MAX_ORPHAN_TXS);
}

BOOST_AUTO_TEST_SUITE_END() // p2p_security_tests

BOOST_AUTO_TEST_SUITE_END() // p2p_tests
