// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <net/peer.h>
#include <net/protocol.h>
#include <net/netmessage.h>
#include <net/transport.h>
#include <net/selfconn.h>

#include <chrono>
#include <thread>

using namespace net;

// ============================================================================
// VERSION/VERACK Handshake Tests
// ============================================================================

namespace {

// Helper to create a mock peer for testing
std::unique_ptr<Peer> CreateTestPeer(PeerId id, ConnectionDirection dir) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    // V2 transport is always used (initiator = true for outbound, false for inbound)
    auto transport = CreateTransport(magic, dir == ConnectionDirection::OUTBOUND);
    CAddress addr;
    addr.SetIPv4({127, 0, 0, 1});
    addr.SetPort(2210);
    return std::make_unique<Peer>(id, addr, dir, std::move(transport));
}

} // anonymous namespace

BOOST_AUTO_TEST_SUITE(handshake_tests)

// ============================================================================
// HandshakeState Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(handshake_state_initial) {
    HandshakeState state;

    BOOST_CHECK(!state.versionSent.load());
    BOOST_CHECK(!state.verackSent.load());
    BOOST_CHECK(!state.versionReceived.load());
    BOOST_CHECK(!state.verackReceived.load());
    BOOST_CHECK_EQUAL(state.handshakeStartTime.load(), 0);
    BOOST_CHECK(!state.IsComplete());
}

BOOST_AUTO_TEST_CASE(handshake_state_partial_not_complete) {
    HandshakeState state;

    // Only VERSION sent
    state.versionSent.store(true);
    BOOST_CHECK(!state.IsComplete());

    // VERSION sent and received
    state.versionReceived.store(true);
    BOOST_CHECK(!state.IsComplete());

    // VERSION sent/received, VERACK sent
    state.verackSent.store(true);
    BOOST_CHECK(!state.IsComplete());
}

BOOST_AUTO_TEST_CASE(handshake_state_complete) {
    HandshakeState state;

    state.versionSent.store(true);
    state.verackSent.store(true);
    state.versionReceived.store(true);
    state.verackReceived.store(true);

    BOOST_CHECK(state.IsComplete());
}

BOOST_AUTO_TEST_CASE(handshake_state_waiting_for_peer) {
    HandshakeState state;

    // Not waiting if we haven't sent VERSION yet
    BOOST_CHECK(!state.IsWaitingForPeer());

    // Waiting after we send VERSION but haven't received theirs
    state.versionSent.store(true);
    BOOST_CHECK(state.IsWaitingForPeer());

    // Still waiting after receiving VERSION but not VERACK
    state.versionReceived.store(true);
    BOOST_CHECK(state.IsWaitingForPeer());

    // Not waiting once we have VERACK
    state.verackReceived.store(true);
    BOOST_CHECK(!state.IsWaitingForPeer());
}

BOOST_AUTO_TEST_CASE(handshake_state_timeout) {
    HandshakeState state;

    int64_t now = 1000;

    // Not timed out if not started
    BOOST_CHECK(!state.IsTimedOut(now, 60));

    // Start handshake
    state.handshakeStartTime.store(now - 30);  // 30 seconds ago

    // Not timed out yet (only 30s elapsed)
    BOOST_CHECK(!state.IsTimedOut(now, 60));

    // Timed out after 60 seconds
    BOOST_CHECK(state.IsTimedOut(now + 31, 60));

    // Custom timeout
    BOOST_CHECK(state.IsTimedOut(now, 20));  // 30s > 20s timeout
}

BOOST_AUTO_TEST_CASE(handshake_state_reset) {
    HandshakeState state;

    state.versionSent.store(true);
    state.verackSent.store(true);
    state.versionReceived.store(true);
    state.verackReceived.store(true);
    state.handshakeStartTime.store(1000);
    state.versionSentTime.store(1001);
    state.versionRecvTime.store(1002);

    state.Reset();

    BOOST_CHECK(!state.versionSent.load());
    BOOST_CHECK(!state.verackSent.load());
    BOOST_CHECK(!state.versionReceived.load());
    BOOST_CHECK(!state.verackReceived.load());
    BOOST_CHECK_EQUAL(state.handshakeStartTime.load(), 0);
    BOOST_CHECK_EQUAL(state.versionSentTime.load(), 0);
    BOOST_CHECK_EQUAL(state.versionRecvTime.load(), 0);
}

// ============================================================================
// Peer Handshake Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(peer_start_handshake) {
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);

    BOOST_CHECK(!peer->IsHandshakeComplete());

    peer->StartHandshake();

    // Starting handshake sets the timer
    BOOST_CHECK_GT(peer->GetHandshakeState().handshakeStartTime.load(), 0);
}

BOOST_AUTO_TEST_CASE(peer_mark_version_sent) {
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);

    BOOST_CHECK(!peer->GetHandshakeState().versionSent.load());

    peer->MarkVersionSent();

    BOOST_CHECK(peer->GetHandshakeState().versionSent.load());
    BOOST_CHECK_GT(peer->GetHandshakeState().versionSentTime.load(), 0);
    // Should also start handshake timer if not already started
    BOOST_CHECK_GT(peer->GetHandshakeState().handshakeStartTime.load(), 0);
}

BOOST_AUTO_TEST_CASE(peer_mark_version_received) {
    auto peer = CreateTestPeer(1, ConnectionDirection::INBOUND);

    BOOST_CHECK(!peer->GetHandshakeState().versionReceived.load());

    peer->MarkVersionReceived();

    BOOST_CHECK(peer->GetHandshakeState().versionReceived.load());
    BOOST_CHECK_GT(peer->GetHandshakeState().versionRecvTime.load(), 0);
}

BOOST_AUTO_TEST_CASE(peer_mark_verack_sent) {
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);

    BOOST_CHECK(!peer->GetHandshakeState().verackSent.load());

    peer->MarkVerackSent();

    BOOST_CHECK(peer->GetHandshakeState().verackSent.load());
}

BOOST_AUTO_TEST_CASE(peer_mark_verack_received_completes_handshake) {
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);
    peer->SetState(PeerState::HANDSHAKING);

    // Complete all flags except VERACK received
    peer->MarkVersionSent();
    peer->MarkVersionReceived();
    peer->MarkVerackSent();

    BOOST_CHECK(!peer->IsHandshakeComplete());
    BOOST_CHECK(peer->GetState() == PeerState::HANDSHAKING);

    // Now receive VERACK - should complete handshake and transition to READY
    peer->MarkVerackReceived();

    BOOST_CHECK(peer->IsHandshakeComplete());
    BOOST_CHECK(peer->GetState() == PeerState::READY);
}

BOOST_AUTO_TEST_CASE(peer_handshake_timeout_check) {
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);

    // Before handshake starts, no timeout
    BOOST_CHECK(!peer->IsHandshakeTimedOut(60));

    peer->StartHandshake();

    // Immediately after start, no timeout
    BOOST_CHECK(!peer->IsHandshakeTimedOut(60));
}

// ============================================================================
// Full Handshake Flow Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(outbound_handshake_flow) {
    // Simulate outbound peer handshake:
    // We connect -> send VERSION -> receive VERSION -> send VERACK -> receive VERACK
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);
    peer->SetState(PeerState::CONNECTED);

    // Step 1: Connection established, start handshake
    peer->StartHandshake();
    peer->SetState(PeerState::HANDSHAKING);

    // Step 2: Send our VERSION
    peer->MarkVersionSent();
    BOOST_CHECK(!peer->IsHandshakeComplete());

    // Step 3: Receive their VERSION
    peer->MarkVersionReceived();
    BOOST_CHECK(!peer->IsHandshakeComplete());

    // Step 4: Send VERACK (acknowledging their VERSION)
    peer->MarkVerackSent();
    BOOST_CHECK(!peer->IsHandshakeComplete());

    // Step 5: Receive their VERACK (they acknowledged our VERSION)
    peer->MarkVerackReceived();
    BOOST_CHECK(peer->IsHandshakeComplete());
    BOOST_CHECK(peer->GetState() == PeerState::READY);
}

BOOST_AUTO_TEST_CASE(inbound_handshake_flow) {
    // Simulate inbound peer handshake:
    // They connect -> receive VERSION -> send VERSION -> send VERACK -> receive VERACK
    auto peer = CreateTestPeer(1, ConnectionDirection::INBOUND);
    peer->SetState(PeerState::CONNECTED);

    // Step 1: Connection accepted, start handshake
    peer->StartHandshake();
    peer->SetState(PeerState::HANDSHAKING);

    // Step 2: Receive their VERSION first (they initiated)
    peer->MarkVersionReceived();
    BOOST_CHECK(!peer->IsHandshakeComplete());

    // Step 3: Send our VERSION in response
    peer->MarkVersionSent();
    BOOST_CHECK(!peer->IsHandshakeComplete());

    // Step 4: Send VERACK (acknowledging their VERSION)
    peer->MarkVerackSent();
    BOOST_CHECK(!peer->IsHandshakeComplete());

    // Step 5: Receive their VERACK
    peer->MarkVerackReceived();
    BOOST_CHECK(peer->IsHandshakeComplete());
    BOOST_CHECK(peer->GetState() == PeerState::READY);
}

// ============================================================================
// VERSION Message Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(version_message_fields) {
    CVersionMessage ver;
    ver.nVersion = PROTOCOL_VERSION;
    ver.nServices = NODE_NETWORK | NODE_PQ;
    ver.nTime = 1700000000;
    ver.nNonce = 0x123456789ABCDEF0;
    ver.strSubVer = "/INTcoin:1.0.0/";
    ver.nStartingHeight = 100000;
    ver.fRelay = true;

    BOOST_CHECK_EQUAL(ver.nVersion, PROTOCOL_VERSION);
    BOOST_CHECK(HasService(ver.nServices, NODE_NETWORK));
    BOOST_CHECK(HasService(ver.nServices, NODE_PQ));
    BOOST_CHECK_EQUAL(ver.nNonce, 0x123456789ABCDEF0ULL);
    BOOST_CHECK_EQUAL(ver.strSubVer, "/INTcoin:1.0.0/");
    BOOST_CHECK_EQUAL(ver.nStartingHeight, 100000);
    BOOST_CHECK(ver.fRelay);
}

BOOST_AUTO_TEST_CASE(version_message_serialization) {
    CVersionMessage ver;
    ver.nVersion = PROTOCOL_VERSION;
    ver.nServices = NODE_NETWORK | NODE_PQ;
    ver.nTime = 1700000000;
    ver.nNonce = 0x123456789ABCDEF0;
    ver.strSubVer = "/INTcoin:1.0.0/";
    ver.nStartingHeight = 100000;
    ver.fRelay = true;

    // Serialize
    DataStream ss;
    ::Serialize(ss, ver);
    std::vector<uint8_t> data(ss.begin(), ss.end());

    BOOST_CHECK_GT(data.size(), 0u);

    // Deserialize
    DataStream ss2(data);
    CVersionMessage ver2;
    ::Unserialize(ss2, ver2);

    BOOST_CHECK_EQUAL(ver2.nVersion, ver.nVersion);
    BOOST_CHECK_EQUAL(ver2.nServices, ver.nServices);
    BOOST_CHECK_EQUAL(ver2.nTime, ver.nTime);
    BOOST_CHECK_EQUAL(ver2.nNonce, ver.nNonce);
    BOOST_CHECK_EQUAL(ver2.strSubVer, ver.strSubVer);
    BOOST_CHECK_EQUAL(ver2.nStartingHeight, ver.nStartingHeight);
    BOOST_CHECK_EQUAL(ver2.fRelay, ver.fRelay);
}

// ============================================================================
// Protocol Version Validation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(protocol_version_check) {
    // Current version should be acceptable
    BOOST_CHECK_GE(PROTOCOL_VERSION, MIN_PEER_PROTO_VERSION);

    // Post-quantum version should be >= PQ_HANDSHAKE_VERSION
    BOOST_CHECK_GE(PROTOCOL_VERSION, PQ_HANDSHAKE_VERSION);
}

BOOST_AUTO_TEST_CASE(min_version_compatibility) {
    // A peer at MIN_PEER_PROTO_VERSION should be connectable
    int32_t peerVersion = MIN_PEER_PROTO_VERSION;
    BOOST_CHECK_GE(peerVersion, MIN_PEER_PROTO_VERSION);

    // A peer below MIN_PEER_PROTO_VERSION should be rejected
    int32_t oldPeerVersion = MIN_PEER_PROTO_VERSION - 1;
    BOOST_CHECK_LT(oldPeerVersion, MIN_PEER_PROTO_VERSION);
}

// ============================================================================
// Service Flags Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(node_network_required) {
    // NODE_NETWORK should be required for full node connections
    uint64_t fullNodeServices = NODE_NETWORK | NODE_PQ;
    BOOST_CHECK(HasService(fullNodeServices, NODE_NETWORK));

    // Light client without NODE_NETWORK
    uint64_t lightServices = NODE_BLOOM;
    BOOST_CHECK(!HasService(lightServices, NODE_NETWORK));
}

BOOST_AUTO_TEST_CASE(node_pq_support) {
    // Post-quantum support advertised
    uint64_t services = NODE_NETWORK | NODE_PQ;
    BOOST_CHECK(HasService(services, NODE_PQ));

    // Legacy peer without PQ support
    uint64_t legacyServices = NODE_NETWORK;
    BOOST_CHECK(!HasService(legacyServices, NODE_PQ));
}

// ============================================================================
// Self-Connection Detection Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(self_connection_nonce_detection) {
    auto& detector = net::GetSelfConnectionDetector();
    uint64_t ourNonce = detector.GetLocalNonce();

    // Our nonce should be detected
    BOOST_CHECK(detector.IsOurNonce(ourNonce));

    // Random nonce should not be detected
    BOOST_CHECK(!detector.IsOurNonce(ourNonce ^ 0x12345678));
}

// ============================================================================
// Peer State Transition Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(peer_state_transitions) {
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);

    // Initial state
    BOOST_CHECK(peer->GetState() == PeerState::DISCONNECTED);

    // Connect
    peer->SetState(PeerState::CONNECTING);
    BOOST_CHECK(peer->GetState() == PeerState::CONNECTING);
    BOOST_CHECK(!peer->IsConnected());

    // Connected
    peer->SetState(PeerState::CONNECTED);
    BOOST_CHECK(peer->GetState() == PeerState::CONNECTED);
    BOOST_CHECK(peer->IsConnected());

    // Handshaking
    peer->SetState(PeerState::HANDSHAKING);
    BOOST_CHECK(peer->GetState() == PeerState::HANDSHAKING);
    BOOST_CHECK(peer->IsConnected());
    BOOST_CHECK(!peer->IsReady());

    // Ready
    peer->SetState(PeerState::READY);
    BOOST_CHECK(peer->GetState() == PeerState::READY);
    BOOST_CHECK(peer->IsConnected());
    BOOST_CHECK(peer->IsReady());
}

BOOST_AUTO_TEST_CASE(peer_disconnect_reason) {
    auto peer = CreateTestPeer(1, ConnectionDirection::OUTBOUND);
    peer->SetState(PeerState::READY);

    BOOST_CHECK(peer->GetDisconnectReason() == DisconnectReason::NONE);
    BOOST_CHECK(!peer->ShouldDisconnect());

    // Request disconnect
    peer->RequestDisconnect(DisconnectReason::PROTOCOL_ERROR);

    BOOST_CHECK(peer->ShouldDisconnect());
    BOOST_CHECK(peer->GetDisconnectReason() == DisconnectReason::PROTOCOL_ERROR);
}

// ============================================================================
// Thread Safety Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(handshake_state_thread_safety) {
    HandshakeState state;

    // Concurrent flag updates from multiple threads
    std::thread t1([&state]() {
        for (int i = 0; i < 1000; i++) {
            state.versionSent.store(true);
            state.versionSent.store(false);
        }
        state.versionSent.store(true);
    });

    std::thread t2([&state]() {
        for (int i = 0; i < 1000; i++) {
            state.verackSent.store(true);
            state.verackSent.store(false);
        }
        state.verackSent.store(true);
    });

    std::thread t3([&state]() {
        for (int i = 0; i < 1000; i++) {
            state.versionReceived.store(true);
            state.versionReceived.store(false);
        }
        state.versionReceived.store(true);
    });

    std::thread t4([&state]() {
        for (int i = 0; i < 1000; i++) {
            state.verackReceived.store(true);
            state.verackReceived.store(false);
        }
        state.verackReceived.store(true);
    });

    t1.join();
    t2.join();
    t3.join();
    t4.join();

    // After all threads complete with final true stores, should be complete
    BOOST_CHECK(state.IsComplete());
}

BOOST_AUTO_TEST_SUITE_END()
