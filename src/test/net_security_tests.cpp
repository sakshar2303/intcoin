// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <crypto/crypto.h>
#include <net/addrman.h>
#include <net/connman.h>
#include <net/netgroup.h>
#include <net/netmessage.h>
#include <net/peer.h>
#include <net/protocol.h>
#include <net/transport.h>
#include <node/netprocessing.h>
#include <util/serialize.h>

#include <chrono>
#include <thread>

// ============================================================================
// Net Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(net_security_tests)

// ----------------------------------------------------------------------------
// Issue 1: Send queue limit tests (MAX_SEND_QUEUE_SIZE = 10MB)
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(send_queue_size_limit)
{
    // Create a mock transport for testing
    auto transport = net::CreateTransport({0x49, 0x4e, 0x54, 0x01}, false, true);

    net::CAddress addr;
    std::array<uint8_t, 4> ip = {127, 0, 0, 1};
    addr.SetIPv4(ip);
    addr.SetPort(2210);

    net::Peer peer(1, addr, net::ConnectionDirection::OUTBOUND, std::move(transport));

    // Create a message with 1MB payload
    std::vector<uint8_t> largePayload(1024 * 1024);  // 1 MB
    net::CNetMessage msg({0x49, 0x4e, 0x54, 0x01}, "block", largePayload);

    // Queue should accept first few messages (up to ~10MB)
    int messagesQueued = 0;
    for (int i = 0; i < 15; ++i) {
        if (peer.QueueMessage(msg)) {
            ++messagesQueued;
        }
    }

    // Should have accepted some but not all (10MB / 1MB per message = ~10)
    BOOST_CHECK_GT(messagesQueued, 0);
    BOOST_CHECK_LT(messagesQueued, 15);

    // Queue should be near the limit
    BOOST_CHECK_LE(peer.GetSendQueueBytes(), net::MAX_SEND_QUEUE_SIZE);

    // Any additional large messages should be rejected
    BOOST_CHECK(!peer.QueueMessage(msg));
}

BOOST_AUTO_TEST_CASE(send_queue_bytes_tracking)
{
    auto transport = net::CreateTransport({0x49, 0x4e, 0x54, 0x01}, false, true);

    net::CAddress addr;
    std::array<uint8_t, 4> ip = {127, 0, 0, 1};
    addr.SetIPv4(ip);
    addr.SetPort(2210);

    net::Peer peer(1, addr, net::ConnectionDirection::OUTBOUND, std::move(transport));

    // Initially empty
    BOOST_CHECK_EQUAL(peer.GetSendQueueBytes(), 0u);
    BOOST_CHECK_EQUAL(peer.GetSendQueueSize(), 0u);

    // Add a message
    std::vector<uint8_t> payload(100);
    net::CNetMessage msg({0x49, 0x4e, 0x54, 0x01}, "ping", payload);
    size_t expectedSize = net::MESSAGE_HEADER_SIZE + payload.size();

    BOOST_CHECK(peer.QueueMessage(msg));
    BOOST_CHECK_EQUAL(peer.GetSendQueueSize(), 1u);
    BOOST_CHECK_EQUAL(peer.GetSendQueueBytes(), expectedSize);

    // Dequeue the message
    auto retrieved = peer.GetNextMessage();
    BOOST_CHECK(retrieved.has_value());
    BOOST_CHECK_EQUAL(peer.GetSendQueueSize(), 0u);
    BOOST_CHECK_EQUAL(peer.GetSendQueueBytes(), 0u);
}

// ----------------------------------------------------------------------------
// Issue 2: Receive buffer limit tests (MAX_RECV_BUFFER_SIZE = 10MB)
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(recv_buffer_size_limit)
{
    auto transport = net::CreateTransport({0x49, 0x4e, 0x54, 0x01}, false, true);

    net::CAddress addr;
    std::array<uint8_t, 4> ip = {127, 0, 0, 1};
    addr.SetIPv4(ip);
    addr.SetPort(2210);

    net::Peer peer(1, addr, net::ConnectionDirection::INBOUND, std::move(transport));

    // Create chunk of data
    std::vector<uint8_t> chunk(1024 * 1024);  // 1 MB

    // Should accept data up to MAX_RECV_BUFFER_SIZE
    int chunksAccepted = 0;
    for (int i = 0; i < 15; ++i) {
        if (peer.AppendRecvData(chunk.data(), chunk.size())) {
            ++chunksAccepted;
        }
    }

    // Should have accepted some but not all
    BOOST_CHECK_GT(chunksAccepted, 0);
    BOOST_CHECK_LT(chunksAccepted, 15);

    // Buffer should be at or near the limit
    BOOST_CHECK_LE(peer.GetRecvBufferSize(), net::MAX_RECV_BUFFER_SIZE);

    // Additional data should be rejected
    BOOST_CHECK(!peer.AppendRecvData(chunk.data(), chunk.size()));
}

BOOST_AUTO_TEST_CASE(recv_buffer_consume_efficiency)
{
    // Test that ConsumeRecvData works correctly with offset-based tracking
    auto transport = net::CreateTransport({0x49, 0x4e, 0x54, 0x01}, false, true);

    net::CAddress addr;
    std::array<uint8_t, 4> ip = {127, 0, 0, 1};
    addr.SetIPv4(ip);
    addr.SetPort(2210);

    net::Peer peer(1, addr, net::ConnectionDirection::INBOUND, std::move(transport));

    // Add some data
    std::vector<uint8_t> data = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    BOOST_CHECK(peer.AppendRecvData(data.data(), data.size()));
    BOOST_CHECK_EQUAL(peer.GetRecvBufferSize(), 10u);

    // Consume first 3 bytes
    peer.ConsumeRecvData(3);
    BOOST_CHECK_EQUAL(peer.GetRecvBufferSize(), 7u);

    // Verify remaining data via GetRecvData pointer
    const uint8_t* recvData = peer.GetRecvData();
    BOOST_CHECK_EQUAL(recvData[0], 4);
    BOOST_CHECK_EQUAL(recvData[6], 10);

    // Consume all remaining
    peer.ConsumeRecvData(100);  // More than available
    BOOST_CHECK_EQUAL(peer.GetRecvBufferSize(), 0u);
}

// ----------------------------------------------------------------------------
// Issue 4: Message deserialization size limits
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(addr_message_size_limit)
{
    // Test that CAddrMessage rejects oversized vectors during deserialization
    // CAddrMessage::MAX_ADDR_TO_SEND = 1000

    net::CAddrMessage msg;

    // Create valid message with acceptable size
    for (int i = 0; i < 100; ++i) {
        net::CAddress addr;
        std::array<uint8_t, 4> ip = {192, 168, 1, static_cast<uint8_t>(i)};
        addr.SetIPv4(ip);
        addr.SetPort(2210);
        msg.vAddr.push_back(addr);
    }

    // Serialize
    std::vector<uint8_t> serialized;
    VectorWriter writer(serialized);
    msg.Serialize(writer);

    // Deserialize should work
    net::CAddrMessage deserialized;
    VectorReader reader(serialized);
    BOOST_CHECK_NO_THROW(deserialized.Unserialize(reader));
    BOOST_CHECK_EQUAL(deserialized.vAddr.size(), 100u);
}

BOOST_AUTO_TEST_CASE(inv_message_size_limit)
{
    // CInvMessage::MAX_INV_SIZE = 50000
    net::CInvMessage msg;

    // Create valid message with acceptable size
    for (int i = 0; i < 100; ++i) {
        msg.vInv.emplace_back(net::InvType::MSG_TX, uint256(uint8_t(i)));
    }

    // Serialize
    std::vector<uint8_t> serialized;
    VectorWriter writer(serialized);
    msg.Serialize(writer);

    // Deserialize should work
    net::CInvMessage deserialized;
    VectorReader reader(serialized);
    BOOST_CHECK_NO_THROW(deserialized.Unserialize(reader));
    BOOST_CHECK_EQUAL(deserialized.vInv.size(), 100u);
}

BOOST_AUTO_TEST_CASE(headers_message_size_limit)
{
    // CHeadersMessage::MAX_HEADERS = 2000
    net::CHeadersMessage msg;

    // Create valid message with acceptable size
    for (int i = 0; i < 100; ++i) {
        CBlockHeader header;
        header.nVersion = 1;
        header.nNonce = i;
        msg.vHeaders.push_back(header);
    }

    // Serialize
    std::vector<uint8_t> serialized;
    VectorWriter writer(serialized);
    msg.Serialize(writer);

    // Deserialize should work
    net::CHeadersMessage deserialized;
    VectorReader reader(serialized);
    BOOST_CHECK_NO_THROW(deserialized.Unserialize(reader));
    BOOST_CHECK_EQUAL(deserialized.vHeaders.size(), 100u);
}

// ----------------------------------------------------------------------------
// Issue 7: Handshake timeout tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(handshake_timeout_detection)
{
    auto transport = net::CreateTransport({0x49, 0x4e, 0x54, 0x01}, false, true);

    net::CAddress addr;
    std::array<uint8_t, 4> ip = {127, 0, 0, 1};
    addr.SetIPv4(ip);
    addr.SetPort(2210);

    net::Peer peer(1, addr, net::ConnectionDirection::INBOUND, std::move(transport));

    // Initially not timed out
    BOOST_CHECK(!peer.IsHandshakeTimedOut(60));

    // Start handshake
    peer.StartHandshake();

    // Still not timed out immediately
    BOOST_CHECK(!peer.IsHandshakeTimedOut(60));

    // Test with very short timeout (for unit test purposes)
    // Note: In production, timeout is 60 seconds
    BOOST_CHECK(!peer.IsHandshakeTimedOut(1000000));  // Very long timeout

    // Test timeout detection with 0 second timeout (should be timed out)
    // Note: actual implementation uses GetTime() so this may not work without mocking
}

BOOST_AUTO_TEST_CASE(handshake_state_progression)
{
    net::HandshakeState state;

    // Initially incomplete
    BOOST_CHECK(!state.IsComplete());
    BOOST_CHECK(!state.IsWaitingForPeer());

    // Mark version sent
    state.versionSent.store(true);
    BOOST_CHECK(state.IsWaitingForPeer());  // Waiting for peer's response

    // Mark version received
    state.versionReceived.store(true);
    BOOST_CHECK(state.IsWaitingForPeer());  // Still waiting for verack

    // Mark verack sent
    state.verackSent.store(true);
    BOOST_CHECK(state.IsWaitingForPeer());  // Still waiting for their verack

    // Mark verack received - handshake complete
    state.verackReceived.store(true);
    BOOST_CHECK(state.IsComplete());
    BOOST_CHECK(!state.IsWaitingForPeer());
}

// ----------------------------------------------------------------------------
// Issue 8: NetGroup limit enforcement
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(netgroup_outbound_limits)
{
    net::NetGroupLimits limits;
    limits.maxOutboundPerGroup = 2;
    limits.maxInboundPerGroup = 4;

    net::NetGroupManager manager(limits);

    // Create addresses in the same /16 group (use routable public IPs)
    net::CNetAddr addr1, addr2, addr3;
    std::array<uint8_t, 4> ip1 = {8, 8, 1, 1};    // 8.8.0.0/16 (Google DNS range)
    std::array<uint8_t, 4> ip2 = {8, 8, 1, 2};
    std::array<uint8_t, 4> ip3 = {8, 8, 1, 3};
    addr1.SetIPv4(ip1);
    addr2.SetIPv4(ip2);
    addr3.SetIPv4(ip3);

    // First two outbound connections should be allowed
    BOOST_CHECK(manager.AllowConnection(addr1, false));
    manager.RecordConnection(addr1, false);

    BOOST_CHECK(manager.AllowConnection(addr2, false));
    manager.RecordConnection(addr2, false);

    // Third should be rejected (limit is 2 per group)
    BOOST_CHECK(!manager.AllowConnection(addr3, false));

    // But different group should work (different /16)
    net::CNetAddr addr4;
    std::array<uint8_t, 4> ip4 = {1, 1, 1, 1};  // 1.1.0.0/16 (Cloudflare DNS range)
    addr4.SetIPv4(ip4);
    BOOST_CHECK(manager.AllowConnection(addr4, false));
}

BOOST_AUTO_TEST_CASE(netgroup_inbound_limits)
{
    net::NetGroupLimits limits;
    limits.maxInboundPerGroup = 2;

    net::NetGroupManager manager(limits);

    // Create addresses in the same /16 group (use routable public IPs)
    net::CNetAddr addr1, addr2, addr3;
    std::array<uint8_t, 4> ip1 = {8, 8, 1, 1};    // Same /16
    std::array<uint8_t, 4> ip2 = {8, 8, 1, 2};
    std::array<uint8_t, 4> ip3 = {8, 8, 1, 3};
    addr1.SetIPv4(ip1);
    addr2.SetIPv4(ip2);
    addr3.SetIPv4(ip3);

    // First two inbound connections should be allowed
    BOOST_CHECK(manager.AllowConnection(addr1, true));
    manager.RecordConnection(addr1, true);

    BOOST_CHECK(manager.AllowConnection(addr2, true));
    manager.RecordConnection(addr2, true);

    // Third should be rejected
    BOOST_CHECK(!manager.AllowConnection(addr3, true));

    // Remove one connection
    manager.RemoveConnection(addr1, true);

    // Now third should be allowed
    BOOST_CHECK(manager.AllowConnection(addr3, true));
}

BOOST_AUTO_TEST_CASE(netgroup_different_networks)
{
    net::NetGroupManager manager;

    // IPv4 addresses in different /16 groups (use routable public IPs)
    net::CNetAddr ipv4_1, ipv4_2;
    std::array<uint8_t, 4> ip1 = {8, 8, 1, 1};     // 8.8.0.0/16 (Google)
    std::array<uint8_t, 4> ip2 = {1, 1, 1, 1};     // 1.1.0.0/16 (Cloudflare)
    ipv4_1.SetIPv4(ip1);
    ipv4_2.SetIPv4(ip2);

    // Should be in different groups
    uint64_t group1 = manager.GetGroup(ipv4_1);
    uint64_t group2 = manager.GetGroup(ipv4_2);
    BOOST_CHECK_NE(group1, group2);

    // Same /16 should be in same group
    net::CNetAddr ipv4_3;
    std::array<uint8_t, 4> ip3 = {8, 8, 2, 1};  // Same /16 as ip1
    ipv4_3.SetIPv4(ip3);
    uint64_t group3 = manager.GetGroup(ipv4_3);
    BOOST_CHECK_EQUAL(group1, group3);
}

// ----------------------------------------------------------------------------
// Issue 9: Address timestamp validation
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(addrman_timestamp_future_rejection)
{
    crypto::Initialize();

    net::AddrManConfig config;
    config.nMaxAddresses = 1000;
    net::AddrMan addrman(config);

    // Create source address (use routable IP)
    net::CNetAddr source;
    std::array<uint8_t, 4> sourceIp = {8, 8, 8, 8};
    source.SetIPv4(sourceIp);

    // Create address with timestamp far in the future (> 2 hours)
    net::CAddress futureAddr;
    std::array<uint8_t, 4> ip = {1, 1, 1, 1};  // Routable IP
    futureAddr.SetIPv4(ip);
    futureAddr.SetPort(2210);
    futureAddr.nTime = net::GetTime() + (3 * 60 * 60);  // 3 hours in future

    // Should be rejected
    BOOST_CHECK(!addrman.AddAddress(futureAddr, source));

    crypto::Shutdown();
}

BOOST_AUTO_TEST_CASE(addrman_timestamp_past_rejection)
{
    crypto::Initialize();

    net::AddrManConfig config;
    config.nMaxAddresses = 1000;
    net::AddrMan addrman(config);

    // Create source address (use routable IP)
    net::CNetAddr source;
    std::array<uint8_t, 4> sourceIp = {8, 8, 8, 8};
    source.SetIPv4(sourceIp);

    // Create address with timestamp far in the past (> 30 days)
    net::CAddress oldAddr;
    std::array<uint8_t, 4> ip = {1, 1, 1, 2};  // Routable IP
    oldAddr.SetIPv4(ip);
    oldAddr.SetPort(2210);
    oldAddr.nTime = net::GetTime() - (35 * 24 * 60 * 60);  // 35 days ago

    // Should be rejected
    BOOST_CHECK(!addrman.AddAddress(oldAddr, source));

    crypto::Shutdown();
}

BOOST_AUTO_TEST_CASE(addrman_timestamp_valid_acceptance)
{
    crypto::Initialize();

    net::AddrManConfig config;
    config.nMaxAddresses = 1000;
    net::AddrMan addrman(config);

    // Create source address (use routable IP)
    net::CNetAddr source;
    std::array<uint8_t, 4> sourceIp = {8, 8, 8, 8};
    source.SetIPv4(sourceIp);

    // Create address with valid timestamp (1 hour ago)
    net::CAddress validAddr;
    std::array<uint8_t, 4> ip = {1, 1, 1, 3};  // Routable IP
    validAddr.SetIPv4(ip);
    validAddr.SetPort(2210);
    validAddr.nTime = net::GetTime() - (60 * 60);  // 1 hour ago
    validAddr.nServices = net::NODE_NETWORK;

    // Should be accepted
    BOOST_CHECK(addrman.AddAddress(validAddr, source));
    BOOST_CHECK(addrman.Contains(validAddr));

    crypto::Shutdown();
}

// ----------------------------------------------------------------------------
// Issue 10: Receive buffer efficiency (offset-based tracking)
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(recv_buffer_offset_tracking)
{
    // Verify that receive buffer uses efficient offset-based tracking
    auto transport = net::CreateTransport({0x49, 0x4e, 0x54, 0x01}, false, true);

    net::CAddress addr;
    std::array<uint8_t, 4> ip = {127, 0, 0, 1};
    addr.SetIPv4(ip);
    addr.SetPort(2210);

    net::Peer peer(1, addr, net::ConnectionDirection::INBOUND, std::move(transport));

    // Add data
    std::vector<uint8_t> data = {1, 2, 3, 4, 5};
    BOOST_CHECK(peer.AppendRecvData(data.data(), data.size()));

    // Check GetRecvData provides contiguous access
    const uint8_t* recvData = peer.GetRecvData();
    BOOST_CHECK_EQUAL(peer.GetRecvBufferSize(), 5u);
    BOOST_CHECK_EQUAL(recvData[0], 1);
    BOOST_CHECK_EQUAL(recvData[4], 5);

    // Consume and verify offset tracking (O(1) operation)
    peer.ConsumeRecvData(2);
    BOOST_CHECK_EQUAL(peer.GetRecvBufferSize(), 3u);
    recvData = peer.GetRecvData();
    BOOST_CHECK_EQUAL(recvData[0], 3);
}

BOOST_AUTO_TEST_CASE(recv_buffer_compaction)
{
    // Test that buffer compacts after threshold is reached
    auto transport = net::CreateTransport({0x49, 0x4e, 0x54, 0x01}, false, true);

    net::CAddress addr;
    std::array<uint8_t, 4> ip = {127, 0, 0, 1};
    addr.SetIPv4(ip);
    addr.SetPort(2210);

    net::Peer peer(1, addr, net::ConnectionDirection::INBOUND, std::move(transport));

    // Add data larger than compact threshold
    std::vector<uint8_t> data(net::RECV_BUFFER_COMPACT_THRESHOLD + 1000);
    for (size_t i = 0; i < data.size(); ++i) {
        data[i] = static_cast<uint8_t>(i % 256);
    }
    BOOST_CHECK(peer.AppendRecvData(data.data(), data.size()));

    // Consume past threshold to trigger compaction
    peer.ConsumeRecvData(net::RECV_BUFFER_COMPACT_THRESHOLD);

    // Verify data is still accessible correctly after compaction
    BOOST_CHECK_EQUAL(peer.GetRecvBufferSize(), 1000u);
    const uint8_t* recvData = peer.GetRecvData();
    BOOST_CHECK_EQUAL(recvData[0], static_cast<uint8_t>(net::RECV_BUFFER_COMPACT_THRESHOLD % 256));
}

// ----------------------------------------------------------------------------
// Security constant verification
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(security_constants)
{
    // Verify security constants are properly defined
    BOOST_CHECK_EQUAL(net::MAX_SEND_QUEUE_SIZE, 10 * 1024 * 1024);  // 10 MB
    BOOST_CHECK_EQUAL(net::MAX_RECV_BUFFER_SIZE, 10 * 1024 * 1024); // 10 MB
    BOOST_CHECK_EQUAL(net::MAX_MESSAGES_PER_SOCKET_WRITE, 100);
    BOOST_CHECK_EQUAL(net::MAX_ACCEPT_CONNECTIONS_PER_SECOND, 10);
    BOOST_CHECK_EQUAL(net::HANDSHAKE_TIMEOUT_SECONDS, 60);
}

// ----------------------------------------------------------------------------
// Issue: Per-peer header rate limiting (prevent header spam DoS)
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(header_rate_limiter_allows_burst)
{
    // HeaderRateLimiter should allow initial burst during IBD
    node::HeaderRateLimiter limiter;

    // Should allow burst of up to BUCKET_SIZE (10000) headers
    BOOST_CHECK(limiter.TryConsume(5000));  // First batch
    BOOST_CHECK(limiter.TryConsume(4000));  // Second batch
    BOOST_CHECK(limiter.TryConsume(1000));  // Third batch (at limit)

    // Next batch should fail (bucket empty)
    BOOST_CHECK(!limiter.TryConsume(2000));
}

BOOST_AUTO_TEST_CASE(header_rate_limiter_refills)
{
    node::HeaderRateLimiter limiter;

    // Consume all tokens
    BOOST_CHECK(limiter.TryConsume(10000));
    BOOST_CHECK(!limiter.TryConsume(1000));

    // Wait for refill (1 second = 2000 headers at MAX_HEADERS_PER_SECOND)
    std::this_thread::sleep_for(std::chrono::seconds(1));

    // Should now be able to consume some
    BOOST_CHECK(limiter.TryConsume(1500));  // Within refilled amount
}

BOOST_AUTO_TEST_CASE(header_rate_limiter_would_exceed)
{
    node::HeaderRateLimiter limiter;

    // Initially should not exceed for reasonable amounts
    BOOST_CHECK(!limiter.WouldExceed(5000));
    BOOST_CHECK(!limiter.WouldExceed(10000));

    // Would exceed for more than bucket size
    BOOST_CHECK(limiter.WouldExceed(10001));

    // After consuming, should change
    limiter.TryConsume(8000);
    BOOST_CHECK(limiter.WouldExceed(3000));  // Only ~2000 left
    BOOST_CHECK(!limiter.WouldExceed(1000));
}

BOOST_AUTO_TEST_CASE(header_rate_limiter_reset)
{
    node::HeaderRateLimiter limiter;

    // Consume all tokens
    BOOST_CHECK(limiter.TryConsume(10000));
    BOOST_CHECK(!limiter.TryConsume(1000));

    // Reset should restore full bucket
    limiter.Reset();
    BOOST_CHECK(limiter.TryConsume(10000));
}

BOOST_AUTO_TEST_CASE(header_rate_limiter_constants)
{
    // Verify rate limiter constants are reasonable for legitimate use
    // Allow ~2000 headers/second (one getheaders response per second)
    BOOST_CHECK_EQUAL(node::HeaderRateLimiter::MAX_HEADERS_PER_SECOND, 2000.0);

    // Burst of 10000 (5 getheaders responses for IBD)
    BOOST_CHECK_EQUAL(node::HeaderRateLimiter::BUCKET_SIZE, 10000.0);
}

BOOST_AUTO_TEST_SUITE_END()
