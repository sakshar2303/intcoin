// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <net/connman.h>
#include <net/protocol.h>
#include <net/netaddress.h>
#include <net/netmessage.h>
#include <net/params.h>
#include <net/banman.h>
#include <net/selfconn.h>

#include <chrono>
#include <filesystem>
#include <set>
#include <thread>

// ============================================================================
// Protocol Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(protocol_tests)

BOOST_AUTO_TEST_CASE(protocol_version) {
    BOOST_CHECK(net::PROTOCOL_VERSION >= net::MIN_PEER_PROTO_VERSION);
    BOOST_CHECK_EQUAL(net::PROTOCOL_VERSION, 70003);
}

BOOST_AUTO_TEST_CASE(service_flags) {
    uint64_t services = net::NODE_NETWORK | net::NODE_PQ;

    BOOST_CHECK(net::HasService(services, net::NODE_NETWORK));
    BOOST_CHECK(net::HasService(services, net::NODE_PQ));
    BOOST_CHECK(!net::HasService(services, net::NODE_BLOOM));
}

BOOST_AUTO_TEST_CASE(message_header_construction) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::CMessageHeader header(magic, "version", 100);

    BOOST_CHECK_EQUAL(header.GetCommand(), "version");
    BOOST_CHECK_EQUAL(header.nPayloadLength, 100u);
    BOOST_CHECK(header.pchMagic == magic);
}

BOOST_AUTO_TEST_CASE(message_header_validity) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::CMessageHeader header(magic, "ping", 8);

    BOOST_CHECK(header.IsValid(magic));
    BOOST_CHECK(!header.IsOversized());

    // Wrong magic
    std::array<uint8_t, 4> wrongMagic = {0x00, 0x00, 0x00, 0x00};
    BOOST_CHECK(!header.IsValid(wrongMagic));
}

BOOST_AUTO_TEST_CASE(message_header_oversized) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::CMessageHeader header(magic, "block", net::MAX_MESSAGE_SIZE + 1);

    BOOST_CHECK(header.IsOversized());
}

BOOST_AUTO_TEST_CASE(inventory_types) {
    net::CInv txInv(net::InvType::MSG_TX, uint256(uint8_t{1}));
    net::CInv blockInv(net::InvType::MSG_BLOCK, uint256(uint8_t{2}));

    BOOST_CHECK(txInv.IsKnownType());
    BOOST_CHECK(blockInv.IsKnownType());
    BOOST_CHECK_EQUAL(txInv.GetCommand(), "tx");
    BOOST_CHECK_EQUAL(blockInv.GetCommand(), "block");

    net::CInv errorInv(net::InvType::ERROR, uint256());
    BOOST_CHECK(!errorInv.IsKnownType());
}

BOOST_AUTO_TEST_CASE(inventory_comparison) {
    net::CInv inv1(net::InvType::MSG_TX, uint256(uint8_t{1}));
    net::CInv inv2(net::InvType::MSG_TX, uint256(uint8_t{1}));
    net::CInv inv3(net::InvType::MSG_TX, uint256(uint8_t{2}));

    BOOST_CHECK(inv1 == inv2);
    BOOST_CHECK(!(inv1 == inv3));
    BOOST_CHECK(inv1 < inv3);
}

BOOST_AUTO_TEST_CASE(reject_codes) {
    BOOST_CHECK_EQUAL(net::RejectCodeToString(net::RejectCode::INVALID), "INVALID");
    BOOST_CHECK_EQUAL(net::RejectCodeToString(net::RejectCode::DUST), "DUST");
}

BOOST_AUTO_TEST_CASE(checksum_computation) {
    std::vector<uint8_t> data = {0x01, 0x02, 0x03, 0x04};
    auto checksum = net::ComputeChecksum(data);

    BOOST_CHECK_EQUAL(checksum.size(), 4u);

    // Same data should give same checksum
    auto checksum2 = net::ComputeChecksum(data);
    BOOST_CHECK(checksum == checksum2);

    // Different data should give different checksum
    data[0] = 0xFF;
    auto checksum3 = net::ComputeChecksum(data);
    BOOST_CHECK(checksum != checksum3);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Network Address Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(netaddress_tests)

BOOST_AUTO_TEST_CASE(ipv4_parsing) {
    std::array<uint8_t, 4> addr;
    BOOST_CHECK(net::ParseIPv4("192.168.1.1", addr));
    BOOST_CHECK_EQUAL(addr[0], 192);
    BOOST_CHECK_EQUAL(addr[1], 168);
    BOOST_CHECK_EQUAL(addr[2], 1);
    BOOST_CHECK_EQUAL(addr[3], 1);

    BOOST_CHECK(net::ParseIPv4("0.0.0.0", addr));
    BOOST_CHECK(net::ParseIPv4("255.255.255.255", addr));

    // Invalid
    BOOST_CHECK(!net::ParseIPv4("256.0.0.0", addr));
    BOOST_CHECK(!net::ParseIPv4("192.168.1", addr));
    BOOST_CHECK(!net::ParseIPv4("192.168.1.1.1", addr));
    BOOST_CHECK(!net::ParseIPv4("abc.def.ghi.jkl", addr));
}

BOOST_AUTO_TEST_CASE(ipv4_formatting) {
    std::array<uint8_t, 4> addr = {192, 168, 1, 1};
    BOOST_CHECK_EQUAL(net::FormatIPv4(addr), "192.168.1.1");

    std::array<uint8_t, 4> zeros = {0, 0, 0, 0};
    BOOST_CHECK_EQUAL(net::FormatIPv4(zeros), "0.0.0.0");
}

BOOST_AUTO_TEST_CASE(ipv6_parsing) {
    std::array<uint8_t, 16> addr;

    BOOST_CHECK(net::ParseIPv6("::1", addr));
    for (int i = 0; i < 15; i++) {
        BOOST_CHECK_EQUAL(addr[i], 0);
    }
    BOOST_CHECK_EQUAL(addr[15], 1);

    BOOST_CHECK(net::ParseIPv6("::", addr));
    for (int i = 0; i < 16; i++) {
        BOOST_CHECK_EQUAL(addr[i], 0);
    }

    BOOST_CHECK(net::ParseIPv6("2001:db8::1", addr));
    BOOST_CHECK_EQUAL(addr[0], 0x20);
    BOOST_CHECK_EQUAL(addr[1], 0x01);
}

BOOST_AUTO_TEST_CASE(cnetaddr_ipv4) {
    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString("192.168.1.1"));
    BOOST_CHECK(addr.IsIPv4());
    BOOST_CHECK(!addr.IsIPv6());
    BOOST_CHECK(addr.IsValid());
    BOOST_CHECK_EQUAL(addr.ToString(), "192.168.1.1");
}

BOOST_AUTO_TEST_CASE(cnetaddr_ipv6) {
    net::CNetAddr addr;
    BOOST_CHECK(addr.SetFromString("::1"));
    BOOST_CHECK(!addr.IsIPv4());
    BOOST_CHECK(addr.IsIPv6());
    BOOST_CHECK(addr.IsValid());
}

BOOST_AUTO_TEST_CASE(cnetaddr_local) {
    net::CNetAddr loopback4;
    loopback4.SetFromString("127.0.0.1");
    BOOST_CHECK(loopback4.IsLocal());
    BOOST_CHECK(!loopback4.IsRoutable());

    net::CNetAddr loopback6;
    loopback6.SetFromString("::1");
    BOOST_CHECK(loopback6.IsLocal());
    BOOST_CHECK(!loopback6.IsRoutable());
}

BOOST_AUTO_TEST_CASE(cnetaddr_rfc1918) {
    net::CNetAddr addr10;
    addr10.SetFromString("10.0.0.1");
    BOOST_CHECK(addr10.IsRFC1918());

    net::CNetAddr addr172;
    addr172.SetFromString("172.16.0.1");
    BOOST_CHECK(addr172.IsRFC1918());

    net::CNetAddr addr192;
    addr192.SetFromString("192.168.0.1");
    BOOST_CHECK(addr192.IsRFC1918());

    net::CNetAddr addrPublic;
    addrPublic.SetFromString("8.8.8.8");
    BOOST_CHECK(!addrPublic.IsRFC1918());
}

BOOST_AUTO_TEST_CASE(cnetaddr_comparison) {
    net::CNetAddr addr1, addr2, addr3;
    addr1.SetFromString("192.168.1.1");
    addr2.SetFromString("192.168.1.1");
    addr3.SetFromString("192.168.1.2");

    BOOST_CHECK(addr1 == addr2);
    BOOST_CHECK(addr1 != addr3);
    BOOST_CHECK(addr1 < addr3);
}

BOOST_AUTO_TEST_CASE(cservice_construction) {
    net::CNetAddr addr;
    addr.SetFromString("192.168.1.1");
    net::CService service(addr, 2210);

    BOOST_CHECK_EQUAL(service.GetPort(), 2210);
    BOOST_CHECK(service.IsIPv4());
}

BOOST_AUTO_TEST_CASE(cservice_parsing) {
    net::CService service;
    BOOST_CHECK(service.SetFromString("192.168.1.1:2210"));
    BOOST_CHECK_EQUAL(service.GetPort(), 2210);

    net::CService serviceDefault;
    BOOST_CHECK(serviceDefault.SetFromString("192.168.1.1", 8080));
    BOOST_CHECK_EQUAL(serviceDefault.GetPort(), 8080);

    // IPv6 with port
    net::CService serviceV6;
    BOOST_CHECK(serviceV6.SetFromString("[::1]:2210"));
    BOOST_CHECK_EQUAL(serviceV6.GetPort(), 2210);
    BOOST_CHECK(serviceV6.IsIPv6());
}

BOOST_AUTO_TEST_CASE(cservice_tostring) {
    net::CService service("192.168.1.1:2210");
    BOOST_CHECK_EQUAL(service.ToString(), "192.168.1.1:2210");
}

BOOST_AUTO_TEST_CASE(csubnet_construction) {
    net::CNetAddr addr;
    addr.SetFromString("192.168.0.0");
    net::CSubNet subnet(addr, 24);

    BOOST_CHECK(subnet.IsValid());

    // Test matching
    net::CNetAddr match1, match2, noMatch;
    match1.SetFromString("192.168.0.1");
    match2.SetFromString("192.168.0.255");
    noMatch.SetFromString("192.168.1.1");

    BOOST_CHECK(subnet.Match(match1));
    BOOST_CHECK(subnet.Match(match2));
    BOOST_CHECK(!subnet.Match(noMatch));
}

BOOST_AUTO_TEST_CASE(csubnet_parsing) {
    net::CSubNet subnet;
    BOOST_CHECK(subnet.SetFromString("192.168.0.0/24"));
    BOOST_CHECK(subnet.IsValid());

    net::CNetAddr addr;
    addr.SetFromString("192.168.0.100");
    BOOST_CHECK(subnet.Match(addr));
}

BOOST_AUTO_TEST_CASE(network_type_strings) {
    BOOST_CHECK_EQUAL(net::NetworkToString(net::Network::IPV4), "ipv4");
    BOOST_CHECK_EQUAL(net::NetworkToString(net::Network::IPV6), "ipv6");
    BOOST_CHECK_EQUAL(net::NetworkToString(net::Network::ONION), "onion");
    BOOST_CHECK_EQUAL(net::NetworkToString(net::Network::I2P), "i2p");

    BOOST_CHECK(net::ParseNetwork("ipv4") == net::Network::IPV4);
    BOOST_CHECK(net::ParseNetwork("tor") == net::Network::ONION);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Network Message Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(netmessage_tests)

BOOST_AUTO_TEST_CASE(version_message) {
    net::CVersionMessage ver;
    ver.nVersion = net::PROTOCOL_VERSION;
    ver.nServices = net::NODE_NETWORK | net::NODE_PQ;
    ver.nTime = 1234567890;
    ver.strSubVer = "/INTcoin:1.0.0/";
    ver.nStartingHeight = 100;
    ver.fRelay = true;

    BOOST_CHECK_EQUAL(ver.nVersion, net::PROTOCOL_VERSION);
    BOOST_CHECK(net::HasService(ver.nServices, net::NODE_PQ));
}

BOOST_AUTO_TEST_CASE(ping_pong_messages) {
    net::CPingMessage ping(12345);
    BOOST_CHECK_EQUAL(ping.nNonce, 12345u);

    net::CPongMessage pong(12345);
    BOOST_CHECK_EQUAL(pong.nNonce, 12345u);
}

BOOST_AUTO_TEST_CASE(inv_message) {
    net::CInvMessage inv;
    inv.vInv.push_back(net::CInv(net::InvType::MSG_TX, uint256(uint8_t{1})));
    inv.vInv.push_back(net::CInv(net::InvType::MSG_BLOCK, uint256(uint8_t{2})));

    BOOST_CHECK_EQUAL(inv.vInv.size(), 2u);
}

BOOST_AUTO_TEST_CASE(block_locator) {
    net::CBlockLocator locator;
    BOOST_CHECK(locator.IsNull());

    locator.vHave.push_back(uint256(uint8_t{1}));
    BOOST_CHECK(!locator.IsNull());

    locator.SetNull();
    BOOST_CHECK(locator.IsNull());
}

BOOST_AUTO_TEST_CASE(reject_message) {
    net::CRejectMessage reject("tx", net::RejectCode::DUST, "output too small");

    BOOST_CHECK_EQUAL(reject.strMessage, "tx");
    BOOST_CHECK_EQUAL(reject.ccode, static_cast<uint8_t>(net::RejectCode::DUST));
    BOOST_CHECK_EQUAL(reject.strReason, "output too small");
}

BOOST_AUTO_TEST_CASE(fee_filter_message) {
    net::CFeeFilterMessage feeFilter(1000);
    BOOST_CHECK_EQUAL(feeFilter.nFeeRate, 1000);
}

BOOST_AUTO_TEST_CASE(net_message_construction) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    std::vector<uint8_t> payload = {0x01, 0x02, 0x03, 0x04};

    net::CNetMessage msg(magic, "ping", payload);

    BOOST_CHECK(msg.IsComplete());
    BOOST_CHECK(msg.VerifyChecksum());
    BOOST_CHECK_EQUAL(msg.GetCommand(), "ping");
}

BOOST_AUTO_TEST_CASE(net_message_serialization) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    std::vector<uint8_t> payload = {0x01, 0x02, 0x03, 0x04};

    net::CNetMessage msg(magic, "test", payload);
    auto serialized = msg.Serialize();

    // Should be header (24 bytes) + payload
    BOOST_CHECK_EQUAL(serialized.size(), net::MESSAGE_HEADER_SIZE + payload.size());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Network Parameters Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(netparams_tests)

BOOST_AUTO_TEST_CASE(mainnet_params) {
    auto params = net::MainnetNetParams();

    BOOST_CHECK(params.chainType == net::ChainType::MAINNET);
    BOOST_CHECK_EQUAL(params.networkName, "main");
    BOOST_CHECK_EQUAL(params.nDefaultPort, 2210);
    BOOST_CHECK_EQUAL(params.nRPCPort, 2211);
    BOOST_CHECK_EQUAL(params.bech32_hrp, "int");

    // Check magic bytes
    BOOST_CHECK_EQUAL(params.pchMessageStart[0], 0x49); // 'I'
    BOOST_CHECK_EQUAL(params.pchMessageStart[1], 0x4e); // 'N'
    BOOST_CHECK_EQUAL(params.pchMessageStart[2], 0x54); // 'T'
}

BOOST_AUTO_TEST_CASE(testnet_params) {
    auto params = net::TestnetNetParams();

    BOOST_CHECK(params.chainType == net::ChainType::TESTNET);
    BOOST_CHECK_EQUAL(params.nDefaultPort, 12210);
    BOOST_CHECK_EQUAL(params.nRPCPort, 12211);
    BOOST_CHECK_EQUAL(params.bech32_hrp, "tint");
}

BOOST_AUTO_TEST_CASE(regtest_params) {
    auto params = net::RegtestNetParams();

    BOOST_CHECK(params.chainType == net::ChainType::REGTEST);
    BOOST_CHECK_EQUAL(params.nDefaultPort, 32210);
    BOOST_CHECK(params.vSeeds.empty());
}

BOOST_AUTO_TEST_CASE(chain_selection) {
    net::SelectChain(net::ChainType::TESTNET);
    BOOST_CHECK(net::GetSelectedChain() == net::ChainType::TESTNET);

    const auto& active = net::GetActiveChainParams();
    BOOST_CHECK(active.chainType == net::ChainType::TESTNET);

    // Reset to mainnet
    net::SelectChain(net::ChainType::MAINNET);
}

BOOST_AUTO_TEST_CASE(user_agent) {
    std::string ua = net::GetUserAgent();
    BOOST_CHECK(!ua.empty());
    BOOST_CHECK(ua.find("INTcoin") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(connection_limits) {
    BOOST_CHECK_EQUAL(net::MAX_OUTBOUND_CONNECTIONS, 8);
    BOOST_CHECK_EQUAL(net::MAX_INBOUND_CONNECTIONS, 125);
    BOOST_CHECK_EQUAL(net::MAX_CONNECTIONS, 133);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Ban Manager Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(banman_tests)

BOOST_AUTO_TEST_CASE(ban_reason_strings) {
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::MANUAL), "manual");
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::NODE_MISBEHAVING), "misbehaving");

    BOOST_CHECK(net::ParseBanReason("manual") == net::BanReason::MANUAL);
    BOOST_CHECK(net::ParseBanReason("invalid") == net::BanReason::UNKNOWN);
}

BOOST_AUTO_TEST_CASE(ban_address) {
    net::BanMan banman;
    net::CNetAddr addr;
    addr.SetFromString("192.168.1.100");

    BOOST_CHECK(!banman.IsBanned(addr));
    BOOST_CHECK_EQUAL(banman.Size(), 0u);

    banman.Ban(addr, net::BanReason::MANUAL);

    BOOST_CHECK(banman.IsBanned(addr));
    BOOST_CHECK_EQUAL(banman.Size(), 1u);

    banman.Unban(addr);
    BOOST_CHECK(!banman.IsBanned(addr));
}

BOOST_AUTO_TEST_CASE(ban_subnet) {
    net::BanMan banman;
    net::CSubNet subnet;
    subnet.SetFromString("192.168.1.0/24");

    banman.Ban(subnet, net::BanReason::DOS_ATTACK);

    net::CNetAddr addr1, addr2;
    addr1.SetFromString("192.168.1.50");
    addr2.SetFromString("192.168.2.50");

    BOOST_CHECK(banman.IsBanned(addr1));
    BOOST_CHECK(!banman.IsBanned(addr2));
}

BOOST_AUTO_TEST_CASE(ban_entry) {
    net::BanMan banman;
    net::CNetAddr addr;
    addr.SetFromString("192.168.1.100");

    banman.Ban(addr, net::BanReason::INVALID_BLOCK);

    net::BanEntry entry;
    BOOST_CHECK(banman.GetBanEntry(addr, entry));
    BOOST_CHECK(entry.banReason == net::BanReason::INVALID_BLOCK);
    BOOST_CHECK(entry.nCreateTime > 0);
}

BOOST_AUTO_TEST_CASE(clear_banned) {
    net::BanMan banman;
    net::CNetAddr addr;
    addr.SetFromString("192.168.1.100");

    banman.Ban(addr, net::BanReason::MANUAL);
    BOOST_CHECK_EQUAL(banman.Size(), 1u);

    banman.ClearBanned();
    BOOST_CHECK_EQUAL(banman.Size(), 0u);
}

BOOST_AUTO_TEST_CASE(misbehavior_tracker) {
    net::MisbehaviorTracker tracker;
    net::CNetAddr addr;
    addr.SetFromString("192.168.1.100");

    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 0);

    // Add misbehavior below threshold
    BOOST_CHECK(!tracker.Misbehaving(addr, 50));
    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 50);

    // Add more to exceed threshold
    BOOST_CHECK(tracker.Misbehaving(addr, 60));
    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 110);

    tracker.ClearScore(addr);
    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 0);
}

BOOST_AUTO_TEST_CASE(dirty_flag) {
    net::BanMan banman;
    BOOST_CHECK(!banman.IsDirty());

    net::CNetAddr addr;
    addr.SetFromString("192.168.1.100");
    banman.Ban(addr, net::BanReason::MANUAL);

    BOOST_CHECK(banman.IsDirty());

    banman.ClearDirty();
    BOOST_CHECK(!banman.IsDirty());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Layer 6: Transport Tests
// ============================================================================

#include <net/transport.h>
#include <crypto/crypto.h>

BOOST_AUTO_TEST_SUITE(transport_tests)

BOOST_AUTO_TEST_CASE(v1_transport_creation) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, false /* v2 */, true /* initiator */);

    BOOST_CHECK(transport != nullptr);
    BOOST_CHECK(transport->Version() == net::TransportVersion::V1);
    BOOST_CHECK(transport->IsReady());  // V1 has no handshake
    BOOST_CHECK(transport->State() == net::TransportState::ESTABLISHED);
}

BOOST_AUTO_TEST_CASE(v2_transport_creation) {
    // Initialize crypto for V2
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, true /* v2 */, true /* initiator */);

    BOOST_CHECK(transport != nullptr);
    BOOST_CHECK(transport->Version() == net::TransportVersion::V2);
    BOOST_CHECK(!transport->IsReady());  // V2 needs handshake
    BOOST_CHECK(transport->State() == net::TransportState::AWAITING_KEY);
}

BOOST_AUTO_TEST_CASE(v1_transport_encrypt_decrypt) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V1Transport transport(magic);

    // Create a test message
    std::vector<uint8_t> payload = {0x01, 0x02, 0x03, 0x04};
    net::CNetMessage msg(magic, "ping", payload);

    // Encrypt (just serialize for V1)
    std::vector<uint8_t> encrypted;
    auto result = transport.EncryptMessage(msg, encrypted);
    BOOST_CHECK(result == net::TransportResult::SUCCESS);
    BOOST_CHECK(!encrypted.empty());

    // Decrypt
    net::CNetMessage decrypted;
    size_t consumed;
    result = transport.DecryptMessage(
        crypto::ByteSpan{encrypted.data(), encrypted.size()},
        consumed,
        decrypted);

    BOOST_CHECK(result == net::TransportResult::SUCCESS);
    BOOST_CHECK_EQUAL(consumed, encrypted.size());
    BOOST_CHECK_EQUAL(decrypted.GetCommand(), "ping");
    BOOST_CHECK(decrypted.payload == payload);
}

BOOST_AUTO_TEST_CASE(v1_transport_need_more_data) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V1Transport transport(magic);

    // Send incomplete data
    std::vector<uint8_t> partial = {0x49, 0x4e, 0x54, 0x01};  // Just magic bytes

    net::CNetMessage msg;
    size_t consumed;
    auto result = transport.DecryptMessage(
        crypto::ByteSpan{partial.data(), partial.size()},
        consumed,
        msg);

    BOOST_CHECK(result == net::TransportResult::NEED_MORE_DATA);
}

BOOST_AUTO_TEST_CASE(v2_handshake_initiator) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport initiator(magic, true /* initiator */);

    BOOST_CHECK(initiator.State() == net::TransportState::AWAITING_KEY);

    // Start handshake
    std::vector<uint8_t> handshakeData;
    auto result = initiator.InitiateHandshake(handshakeData);

    BOOST_CHECK(result == net::TransportResult::SUCCESS);
    BOOST_CHECK_EQUAL(handshakeData.size(), net::transport::V2_PUBKEY_SIZE);
    BOOST_CHECK(initiator.State() == net::TransportState::KEY_SENT);
}

BOOST_AUTO_TEST_CASE(v2_handshake_full) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport initiator(magic, true);
    net::V2Transport responder(magic, false);

    // Step 1: Initiator starts
    std::vector<uint8_t> initiatorPubKey;
    BOOST_CHECK(initiator.InitiateHandshake(initiatorPubKey) == net::TransportResult::SUCCESS);

    // Step 2: Responder receives initiator's public key, sends its own
    size_t consumed;
    std::vector<uint8_t> responderPubKey;
    BOOST_CHECK(responder.ProcessHandshake(
        crypto::ByteSpan{initiatorPubKey.data(), initiatorPubKey.size()},
        consumed,
        responderPubKey) == net::TransportResult::SUCCESS);
    BOOST_CHECK_EQUAL(consumed, net::transport::V2_PUBKEY_SIZE);
    BOOST_CHECK_EQUAL(responderPubKey.size(), net::transport::V2_PUBKEY_SIZE);

    // Step 3: Initiator receives responder's public key, sends ciphertext
    std::vector<uint8_t> initiatorCiphertext;
    BOOST_CHECK(initiator.ProcessHandshake(
        crypto::ByteSpan{responderPubKey.data(), responderPubKey.size()},
        consumed,
        initiatorCiphertext) == net::TransportResult::SUCCESS);
    BOOST_CHECK_EQUAL(initiatorCiphertext.size(), net::transport::V2_CIPHERTEXT_SIZE);

    // Step 4: Responder receives initiator's ciphertext, sends its own, completes
    std::vector<uint8_t> responderCiphertext;
    BOOST_CHECK(responder.ProcessHandshake(
        crypto::ByteSpan{initiatorCiphertext.data(), initiatorCiphertext.size()},
        consumed,
        responderCiphertext) == net::TransportResult::SUCCESS);
    BOOST_CHECK_EQUAL(responderCiphertext.size(), net::transport::V2_CIPHERTEXT_SIZE);
    BOOST_CHECK(responder.IsReady());

    // Step 5: Initiator receives responder's ciphertext, completes
    std::vector<uint8_t> empty;
    BOOST_CHECK(initiator.ProcessHandshake(
        crypto::ByteSpan{responderCiphertext.data(), responderCiphertext.size()},
        consumed,
        empty) == net::TransportResult::SUCCESS);
    BOOST_CHECK(initiator.IsReady());

    // Both should have the same session ID
    BOOST_CHECK(initiator.GetSessionId() == responder.GetSessionId());
}

BOOST_AUTO_TEST_CASE(v2_transport_encrypt_decrypt) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport initiator(magic, true);
    net::V2Transport responder(magic, false);

    // Complete handshake (abbreviated)
    std::vector<uint8_t> data;
    size_t consumed;

    initiator.InitiateHandshake(data);
    std::vector<uint8_t> response;
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);

    BOOST_CHECK(initiator.IsReady());
    BOOST_CHECK(responder.IsReady());

    // Send message from initiator to responder
    std::vector<uint8_t> payload = {0xDE, 0xAD, 0xBE, 0xEF};
    net::CNetMessage origMsg(magic, "test", payload);

    std::vector<uint8_t> encrypted;
    BOOST_CHECK(initiator.EncryptMessage(origMsg, encrypted) == net::TransportResult::SUCCESS);

    net::CNetMessage decrypted;
    BOOST_CHECK(responder.DecryptMessage(
        crypto::ByteSpan{encrypted.data(), encrypted.size()},
        consumed,
        decrypted) == net::TransportResult::SUCCESS);

    BOOST_CHECK_EQUAL(decrypted.GetCommand(), "test");
    BOOST_CHECK(decrypted.payload == payload);
}

BOOST_AUTO_TEST_CASE(transport_constants) {
    BOOST_CHECK_EQUAL(net::transport::V2_PUBKEY_SIZE, 1568u);
    BOOST_CHECK_EQUAL(net::transport::V2_CIPHERTEXT_SIZE, 1568u);
    BOOST_CHECK_EQUAL(net::transport::V2_TAG_SIZE, 16u);
}

BOOST_AUTO_TEST_CASE(v2_transport_short_pubkey) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport responder(magic, false);

    // Send truncated public key - should need more data
    std::vector<uint8_t> shortPubKey(100, 0x42);

    size_t consumed;
    std::vector<uint8_t> response;
    auto result = responder.ProcessHandshake(
        crypto::ByteSpan{shortPubKey.data(), shortPubKey.size()},
        consumed,
        response);

    // Should need more data
    BOOST_CHECK(result == net::TransportResult::NEED_MORE_DATA);
    BOOST_CHECK_EQUAL(consumed, 0u);
}

BOOST_AUTO_TEST_CASE(v2_transport_tampered_ciphertext) {
    // Kyber uses implicit rejection: tampered ciphertexts decapsulate to
    // random-looking shared secrets, causing session key mismatch.
    // This test verifies that tampered ciphertexts result in different
    // session IDs (different shared secrets).
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport initiator(magic, true);
    net::V2Transport responder(magic, false);

    // Complete handshake up to ciphertext exchange
    std::vector<uint8_t> initiatorPubKey;
    initiator.InitiateHandshake(initiatorPubKey);

    size_t consumed;
    std::vector<uint8_t> responderPubKey;
    responder.ProcessHandshake(
        crypto::ByteSpan{initiatorPubKey.data(), initiatorPubKey.size()},
        consumed, responderPubKey);

    std::vector<uint8_t> initiatorCT;
    initiator.ProcessHandshake(
        crypto::ByteSpan{responderPubKey.data(), responderPubKey.size()},
        consumed, initiatorCT);

    // Tamper with ciphertext
    std::vector<uint8_t> tamperedCT = initiatorCT;
    if (!tamperedCT.empty()) {
        tamperedCT[0] ^= 0xFF;
    }

    // Responder processes tampered ciphertext - Kyber implicit rejection
    // means this "succeeds" but produces wrong shared secret
    std::vector<uint8_t> responderCT;
    auto result = responder.ProcessHandshake(
        crypto::ByteSpan{tamperedCT.data(), tamperedCT.size()},
        consumed, responderCT);

    // With Kyber implicit rejection, handshake appears to complete
    BOOST_CHECK(result == net::TransportResult::SUCCESS);

    // Initiator completes with responder's ciphertext
    std::vector<uint8_t> empty;
    initiator.ProcessHandshake(
        crypto::ByteSpan{responderCT.data(), responderCT.size()},
        consumed, empty);

    // Both think they're ready
    BOOST_CHECK(initiator.IsReady());
    BOOST_CHECK(responder.IsReady());

    // But they have different session IDs due to tampered ciphertext
    // This is the security property: tampering causes key mismatch
    BOOST_CHECK(initiator.GetSessionId() != responder.GetSessionId());
}

BOOST_AUTO_TEST_CASE(v2_transport_message_tampering) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport initiator(magic, true);
    net::V2Transport responder(magic, false);

    // Complete handshake
    std::vector<uint8_t> data;
    size_t consumed;
    initiator.InitiateHandshake(data);
    std::vector<uint8_t> response;
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);

    BOOST_CHECK(initiator.IsReady());
    BOOST_CHECK(responder.IsReady());

    // Send encrypted message
    std::vector<uint8_t> payload = {0xDE, 0xAD, 0xBE, 0xEF};
    net::CNetMessage msg(magic, "test", payload);

    std::vector<uint8_t> encrypted;
    BOOST_CHECK(initiator.EncryptMessage(msg, encrypted) == net::TransportResult::SUCCESS);

    // Tamper with encrypted data (modify tag area)
    if (encrypted.size() > 10) {
        encrypted[encrypted.size() - 5] ^= 0xFF;
    }

    // Attempt to decrypt
    net::CNetMessage decrypted;
    auto result = responder.DecryptMessage(
        crypto::ByteSpan{encrypted.data(), encrypted.size()},
        consumed,
        decrypted);

    // Should fail authentication
    BOOST_CHECK(result == net::TransportResult::DECRYPTION_FAILED);
}

BOOST_AUTO_TEST_CASE(v2_transport_session_id_uniqueness) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};

    // Create two separate sessions
    net::V2Transport initiator1(magic, true);
    net::V2Transport responder1(magic, false);
    net::V2Transport initiator2(magic, true);
    net::V2Transport responder2(magic, false);

    // Complete first handshake
    std::vector<uint8_t> data;
    size_t consumed;
    initiator1.InitiateHandshake(data);
    std::vector<uint8_t> response;
    responder1.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator1.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);
    responder1.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator1.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);

    // Complete second handshake
    initiator2.InitiateHandshake(data);
    responder2.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator2.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);
    responder2.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator2.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);

    // Session IDs should be different
    BOOST_CHECK(initiator1.GetSessionId() != initiator2.GetSessionId());
    BOOST_CHECK(responder1.GetSessionId() != responder2.GetSessionId());
}

BOOST_AUTO_TEST_CASE(v2_transport_bidirectional) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport initiator(magic, true);
    net::V2Transport responder(magic, false);

    // Complete handshake
    std::vector<uint8_t> data;
    size_t consumed;
    initiator.InitiateHandshake(data);
    std::vector<uint8_t> response;
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);

    BOOST_CHECK(initiator.IsReady());
    BOOST_CHECK(responder.IsReady());

    // Test message in both directions

    // Initiator -> Responder
    std::vector<uint8_t> payload1 = {0x01, 0x02, 0x03};
    net::CNetMessage msg1(magic, "ping", payload1);
    std::vector<uint8_t> encrypted1;
    BOOST_CHECK(initiator.EncryptMessage(msg1, encrypted1) == net::TransportResult::SUCCESS);

    net::CNetMessage decrypted1;
    BOOST_CHECK(responder.DecryptMessage(
        crypto::ByteSpan{encrypted1.data(), encrypted1.size()},
        consumed, decrypted1) == net::TransportResult::SUCCESS);
    BOOST_CHECK_EQUAL(decrypted1.GetCommand(), "ping");
    BOOST_CHECK(decrypted1.payload == payload1);

    // Responder -> Initiator
    std::vector<uint8_t> payload2 = {0x04, 0x05, 0x06};
    net::CNetMessage msg2(magic, "pong", payload2);
    std::vector<uint8_t> encrypted2;
    BOOST_CHECK(responder.EncryptMessage(msg2, encrypted2) == net::TransportResult::SUCCESS);

    net::CNetMessage decrypted2;
    BOOST_CHECK(initiator.DecryptMessage(
        crypto::ByteSpan{encrypted2.data(), encrypted2.size()},
        consumed, decrypted2) == net::TransportResult::SUCCESS);
    BOOST_CHECK_EQUAL(decrypted2.GetCommand(), "pong");
    BOOST_CHECK(decrypted2.payload == payload2);
}

BOOST_AUTO_TEST_CASE(v2_transport_multiple_messages) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    net::V2Transport initiator(magic, true);
    net::V2Transport responder(magic, false);

    // Complete handshake
    std::vector<uint8_t> data;
    size_t consumed;
    initiator.InitiateHandshake(data);
    std::vector<uint8_t> response;
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);
    responder.ProcessHandshake(crypto::ByteSpan{data.data(), data.size()}, consumed, response);
    initiator.ProcessHandshake(crypto::ByteSpan{response.data(), response.size()}, consumed, data);

    // Send multiple messages to test key ratcheting
    for (int i = 0; i < 10; ++i) {
        std::vector<uint8_t> payload = {static_cast<uint8_t>(i)};
        net::CNetMessage msg(magic, "test", payload);

        std::vector<uint8_t> encrypted;
        BOOST_CHECK(initiator.EncryptMessage(msg, encrypted) == net::TransportResult::SUCCESS);

        net::CNetMessage decrypted;
        BOOST_CHECK(responder.DecryptMessage(
            crypto::ByteSpan{encrypted.data(), encrypted.size()},
            consumed, decrypted) == net::TransportResult::SUCCESS);

        BOOST_CHECK(decrypted.payload.size() == 1);
        BOOST_CHECK_EQUAL(decrypted.payload[0], static_cast<uint8_t>(i));
    }
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Layer 6: Peer Tests
// ============================================================================

#include <net/peer.h>

BOOST_AUTO_TEST_SUITE(peer_tests)

BOOST_AUTO_TEST_CASE(peer_creation) {
    crypto::Initialize();

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, false, true);

    net::CAddress addr(net::CService("192.168.1.100", 2210), net::NODE_NETWORK, net::GetTime());
    net::Peer peer(1, addr, net::ConnectionDirection::OUTBOUND, std::move(transport));

    BOOST_CHECK_EQUAL(peer.GetId(), 1);
    BOOST_CHECK(peer.IsOutbound());
    BOOST_CHECK(!peer.IsInbound());
    BOOST_CHECK(peer.GetState() == net::PeerState::DISCONNECTED);
}

BOOST_AUTO_TEST_CASE(peer_state_transitions) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, false, true);

    net::CAddress addr(net::CService("192.168.1.100", 2210), net::NODE_NETWORK);
    net::Peer peer(1, addr, net::ConnectionDirection::OUTBOUND, std::move(transport));

    peer.SetState(net::PeerState::CONNECTING);
    BOOST_CHECK(peer.GetState() == net::PeerState::CONNECTING);
    BOOST_CHECK(!peer.IsConnected());

    peer.SetState(net::PeerState::CONNECTED);
    BOOST_CHECK(peer.IsConnected());
    BOOST_CHECK(!peer.IsReady());

    peer.SetState(net::PeerState::READY);
    BOOST_CHECK(peer.IsReady());
}

BOOST_AUTO_TEST_CASE(peer_disconnect) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, false, false);

    net::CAddress addr(net::CService("192.168.1.100", 2210), net::NODE_NETWORK);
    net::Peer peer(1, addr, net::ConnectionDirection::INBOUND, std::move(transport));

    BOOST_CHECK(!peer.ShouldDisconnect());

    peer.RequestDisconnect(net::DisconnectReason::MISBEHAVING);

    BOOST_CHECK(peer.ShouldDisconnect());
    BOOST_CHECK(peer.GetDisconnectReason() == net::DisconnectReason::MISBEHAVING);
}

BOOST_AUTO_TEST_CASE(peer_message_queue) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, false, true);

    net::CAddress addr(net::CService("192.168.1.100", 2210), net::NODE_NETWORK);
    net::Peer peer(1, addr, net::ConnectionDirection::OUTBOUND, std::move(transport));

    BOOST_CHECK(!peer.HasMessagesToSend());
    BOOST_CHECK_EQUAL(peer.GetSendQueueSize(), 0u);

    // Queue a message
    std::vector<uint8_t> payload = {0x01, 0x02};
    net::CNetMessage msg(magic, "ping", payload);
    peer.QueueMessage(msg);

    BOOST_CHECK(peer.HasMessagesToSend());
    BOOST_CHECK_EQUAL(peer.GetSendQueueSize(), 1u);

    // Get message
    auto retrieved = peer.GetNextMessage();
    BOOST_CHECK(retrieved.has_value());
    BOOST_CHECK_EQUAL(retrieved->GetCommand(), "ping");

    BOOST_CHECK(!peer.HasMessagesToSend());
}

BOOST_AUTO_TEST_CASE(peer_version_info) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, false, true);

    net::CAddress addr(net::CService("192.168.1.100", 2210), net::NODE_NETWORK);
    net::Peer peer(1, addr, net::ConnectionDirection::OUTBOUND, std::move(transport));

    BOOST_CHECK(!peer.HasVersionInfo());

    peer.SetVersionInfo(70003, net::NODE_NETWORK | net::NODE_PQ, "/INTcoin:1.0.0/", 100000, true);

    BOOST_CHECK(peer.HasVersionInfo());
    BOOST_CHECK(peer.HasService(net::NODE_NETWORK));
    BOOST_CHECK(peer.HasService(net::NODE_PQ));
    BOOST_CHECK(peer.SupportsPostQuantum());

    const auto& stats = peer.GetStats();
    BOOST_CHECK_EQUAL(stats.nVersion, 70003);
    BOOST_CHECK_EQUAL(stats.strSubVer, "/INTcoin:1.0.0/");
    BOOST_CHECK_EQUAL(stats.nStartingHeight, 100000);
}

BOOST_AUTO_TEST_CASE(peer_ping_pong) {
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
    auto transport = net::CreateTransport(magic, false, true);

    net::CAddress addr(net::CService("192.168.1.100", 2210), net::NODE_NETWORK);
    net::Peer peer(1, addr, net::ConnectionDirection::OUTBOUND, std::move(transport));

    BOOST_CHECK(!peer.HasOutstandingPing());

    uint64_t nonce = 12345;
    peer.SendPing(nonce);

    BOOST_CHECK(peer.HasOutstandingPing());

    // Wrong nonce
    BOOST_CHECK(!peer.ProcessPong(99999));
    BOOST_CHECK(peer.HasOutstandingPing());

    // Correct nonce
    BOOST_CHECK(peer.ProcessPong(nonce));
    BOOST_CHECK(!peer.HasOutstandingPing());
    BOOST_CHECK(peer.GetPingTime() >= 0);  // Time can be 0 if processed instantly
}

BOOST_AUTO_TEST_CASE(peer_manager_basic) {
    net::PeerManager manager;

    BOOST_CHECK_EQUAL(manager.GetPeerCount(), 0u);

    // Add peers
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};

    auto transport1 = net::CreateTransport(magic, false, true);
    net::CAddress addr1(net::CService("192.168.1.100", 2210), net::NODE_NETWORK);
    auto peer1 = std::make_unique<net::Peer>(manager.GeneratePeerId(), addr1,
                                              net::ConnectionDirection::OUTBOUND, std::move(transport1));
    net::PeerId id1 = peer1->GetId();

    BOOST_CHECK(manager.AddPeer(std::move(peer1)));
    BOOST_CHECK_EQUAL(manager.GetPeerCount(), 1u);

    // Get peer
    auto* p = manager.GetPeer(id1);
    BOOST_CHECK(p != nullptr);
    BOOST_CHECK_EQUAL(p->GetId(), id1);

    // Remove peer
    auto removed = manager.RemovePeer(id1);
    BOOST_CHECK(removed != nullptr);
    BOOST_CHECK_EQUAL(manager.GetPeerCount(), 0u);
}

BOOST_AUTO_TEST_CASE(peer_manager_counts) {
    net::PeerManager manager;
    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};

    // Add outbound peer
    auto transport1 = net::CreateTransport(magic, false, true);
    net::CAddress addr1(net::CService("192.168.1.100", 2210), net::NODE_NETWORK);
    auto peer1 = std::make_unique<net::Peer>(manager.GeneratePeerId(), addr1,
                                              net::ConnectionDirection::OUTBOUND, std::move(transport1));
    peer1->SetState(net::PeerState::READY);
    manager.AddPeer(std::move(peer1));

    // Add inbound peer
    auto transport2 = net::CreateTransport(magic, false, false);
    net::CAddress addr2(net::CService("192.168.1.101", 2210), net::NODE_NETWORK);
    auto peer2 = std::make_unique<net::Peer>(manager.GeneratePeerId(), addr2,
                                              net::ConnectionDirection::INBOUND, std::move(transport2));
    peer2->SetState(net::PeerState::READY);
    manager.AddPeer(std::move(peer2));

    BOOST_CHECK_EQUAL(manager.GetPeerCount(), 2u);
    BOOST_CHECK_EQUAL(manager.GetOutboundCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetInboundCount(), 1u);
}

BOOST_AUTO_TEST_CASE(time_utilities) {
    int64_t now = net::GetTime();
    BOOST_CHECK(now > 0);

    int64_t micros = net::GetTimeMicros();
    BOOST_CHECK(micros > 0);

    uint64_t nonce = net::GetRandNonce();
    BOOST_CHECK(nonce != 0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Layer 6: Connection Manager Tests
// ============================================================================

#include <net/connman.h>

BOOST_AUTO_TEST_SUITE(connman_tests)

BOOST_AUTO_TEST_CASE(connman_creation) {
    crypto::Initialize();

    net::ConnmanOptions options;
    options.chainType = net::ChainType::REGTEST;
    options.fV2Transport = false;  // Use V1 for simpler testing

    net::ConnectionManager connman(options);

    BOOST_CHECK(!connman.IsRunning());
    BOOST_CHECK_EQUAL(connman.GetPeerCount(), 0u);
}

BOOST_AUTO_TEST_CASE(connman_start_stop) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::REGTEST;
    options.fV2Transport = false;
    options.fListen = false;

    net::ConnectionManager connman(options);

    BOOST_CHECK(connman.Start());
    BOOST_CHECK(connman.IsRunning());

    connman.Stop();
    BOOST_CHECK(!connman.IsRunning());
}

BOOST_AUTO_TEST_CASE(connman_stats) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::REGTEST;
    options.fV2Transport = false;

    net::ConnectionManager connman(options);
    connman.Start();

    auto stats = connman.GetStats();
    BOOST_CHECK_EQUAL(stats.nPeers, 0u);
    BOOST_CHECK_EQUAL(stats.nInbound, 0u);
    BOOST_CHECK_EQUAL(stats.nOutbound, 0u);
    BOOST_CHECK(stats.nStartTime > 0);

    connman.Stop();
}

BOOST_AUTO_TEST_CASE(connman_chain_params) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::MAINNET;

    net::ConnectionManager connman(options);

    const auto& params = connman.GetChainParams();
    BOOST_CHECK(params.chainType == net::ChainType::MAINNET);
    BOOST_CHECK_EQUAL(params.nDefaultPort, 2210);
}

BOOST_AUTO_TEST_CASE(connman_whitelist) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::REGTEST;

    net::CSubNet subnet;
    subnet.SetFromString("192.168.1.0/24");
    options.vWhitelist.push_back(subnet);

    net::ConnectionManager connman(options);

    net::CNetAddr addr1, addr2;
    addr1.SetFromString("192.168.1.50");
    addr2.SetFromString("192.168.2.50");

    BOOST_CHECK(connman.IsWhitelisted(addr1));
    BOOST_CHECK(!connman.IsWhitelisted(addr2));
}

BOOST_AUTO_TEST_CASE(connman_local_nonce) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::REGTEST;

    net::ConnectionManager connman1(options);
    net::ConnectionManager connman2(options);

    // Each connman should have a unique nonce
    BOOST_CHECK(connman1.GetLocalNonce() != 0);
    BOOST_CHECK(connman2.GetLocalNonce() != 0);
    BOOST_CHECK(connman1.GetLocalNonce() != connman2.GetLocalNonce());
}

BOOST_AUTO_TEST_CASE(connman_address_book) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::REGTEST;

    net::ConnectionManager connman(options);
    connman.Start();

    // Add addresses (use public IP addresses that are routable)
    net::CAddress addr1(net::CService("8.8.8.8", 2210), net::NODE_NETWORK, net::GetTime());
    net::CAddress addr2(net::CService("8.8.4.4", 2210), net::NODE_NETWORK, net::GetTime());

    connman.AddAddressToTry(addr1);
    connman.AddAddressToTry(addr2);

    auto addresses = connman.GetAddresses(10);
    BOOST_CHECK_EQUAL(addresses.size(), 2u);

    // Getting fewer
    addresses = connman.GetAddresses(1);
    BOOST_CHECK_EQUAL(addresses.size(), 1u);

    connman.Stop();
}

BOOST_AUTO_TEST_CASE(connman_callbacks) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::REGTEST;
    options.fV2Transport = false;

    net::ConnectionManager connman(options);

    int connectionCount = 0;
    int disconnectionCount = 0;
    int messageCount = 0;

    connman.SetConnectionCallback([&](net::PeerId, bool) {
        ++connectionCount;
    });

    connman.SetDisconnectionCallback([&](net::PeerId, net::DisconnectReason) {
        ++disconnectionCount;
    });

    connman.SetMessageCallback([&](net::PeerId, const net::CNetMessage&) {
        ++messageCount;
    });

    connman.Start();

    // Note: In a real test, we'd trigger connections/messages
    // For now, just verify callbacks are set without crashing

    connman.Stop();
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// NAT-PMP Tests
// ============================================================================

#include <net/natpmp.h>

BOOST_AUTO_TEST_SUITE(natpmp_tests)

BOOST_AUTO_TEST_CASE(natpmp_result_strings) {
    // Test that all result codes have string representations
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::SUCCESS)), "Success");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::NOT_INITIALIZED)), "Not initialized");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::GATEWAY_NOT_FOUND)), "Gateway not found");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::GATEWAY_UNREACHABLE)), "Gateway unreachable");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::UNSUPPORTED)), "NAT-PMP not supported");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::MAPPING_FAILED)), "Mapping failed");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::NETWORK_ERROR)), "Network error");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::TIMEOUT)), "Request timed out");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::INVALID_RESPONSE)), "Invalid response");
    BOOST_CHECK_EQUAL(std::string(net::NatPmpResultString(net::NatPmpResult::REFUSED)), "Request refused");
}

BOOST_AUTO_TEST_CASE(natpmp_config_defaults) {
    net::NatPmpConfig config;

    BOOST_CHECK(!config.enabled);
    BOOST_CHECK(config.gatewayAddress.empty());
    BOOST_CHECK_EQUAL(config.defaultLifetime, 3600u);
    BOOST_CHECK_EQUAL(config.renewalMargin, 120u);
    BOOST_CHECK_EQUAL(config.discoveryTimeout, 2000u);
    BOOST_CHECK_EQUAL(config.requestTimeout, 5000u);
    BOOST_CHECK_EQUAL(config.maxRetries, 3u);
}

BOOST_AUTO_TEST_CASE(natpmp_client_disabled) {
    net::NatPmpConfig config;
    config.enabled = false;

    net::NatPmpClient client(config);

    // Should fail when disabled
    auto result = client.Initialize();
    BOOST_CHECK(result == net::NatPmpResult::NOT_INITIALIZED);
    BOOST_CHECK(!client.IsInitialized());
    BOOST_CHECK(!client.IsSupported());
}

BOOST_AUTO_TEST_CASE(natpmp_client_no_gateway) {
    net::NatPmpConfig config;
    config.enabled = true;
    config.gatewayAddress = "192.0.2.1";  // TEST-NET-1, guaranteed unreachable
    config.requestTimeout = 100;           // Short timeout for test
    config.maxRetries = 0;

    net::NatPmpClient client(config);

    // Will timeout trying to reach non-existent gateway
    auto result = client.Initialize();
    BOOST_CHECK(result == net::NatPmpResult::TIMEOUT ||
                result == net::NatPmpResult::NETWORK_ERROR ||
                result == net::NatPmpResult::UNSUPPORTED);
}

BOOST_AUTO_TEST_CASE(port_mapping_struct) {
    net::PortMapping mapping;
    mapping.internalPort = 2210;
    mapping.externalPort = 2210;
    mapping.protocol = net::Protocol::TCP;
    mapping.lifetime = 3600;
    mapping.createdAt = std::chrono::steady_clock::now();
    mapping.expiresAt = mapping.createdAt + std::chrono::seconds(3600);

    // Should not be expired immediately
    BOOST_CHECK(!mapping.IsExpired());

    // Should not need renewal with default margin
    BOOST_CHECK(!mapping.NeedsRenewal(60));

    // Create an expired mapping
    net::PortMapping expired;
    expired.expiresAt = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    BOOST_CHECK(expired.IsExpired());
}

BOOST_AUTO_TEST_CASE(port_mapping_renewal_check) {
    net::PortMapping mapping;
    mapping.internalPort = 2210;
    mapping.externalPort = 2210;
    mapping.protocol = net::Protocol::TCP;
    mapping.lifetime = 60;  // 60 seconds
    mapping.createdAt = std::chrono::steady_clock::now();
    mapping.expiresAt = mapping.createdAt + std::chrono::seconds(60);

    // With 60 second margin (renew 60s before expiry), should need renewal immediately
    BOOST_CHECK(mapping.NeedsRenewal(60));

    // With 30 second margin, shouldn't need renewal yet (30 seconds before expiry)
    BOOST_CHECK(!mapping.NeedsRenewal(30));

    // With very small margin, definitely should not need renewal yet
    BOOST_CHECK(!mapping.NeedsRenewal(1));

    // Test mapping that expires soon
    net::PortMapping expiringSoon;
    expiringSoon.expiresAt = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    BOOST_CHECK(expiringSoon.NeedsRenewal(30));  // 30s margin, only 10s left -> needs renewal
}

BOOST_AUTO_TEST_CASE(natpmp_format_mapping) {
    net::PortMapping mapping;
    mapping.internalPort = 2210;
    mapping.externalPort = 12210;
    mapping.protocol = net::Protocol::TCP;
    mapping.lifetime = 3600;

    std::string formatted = net::FormatMapping(mapping);
    BOOST_CHECK(formatted.find("TCP") != std::string::npos);
    BOOST_CHECK(formatted.find("2210") != std::string::npos);
    BOOST_CHECK(formatted.find("12210") != std::string::npos);
    BOOST_CHECK(formatted.find("3600") != std::string::npos);

    // Test UDP
    mapping.protocol = net::Protocol::UDP;
    formatted = net::FormatMapping(mapping);
    BOOST_CHECK(formatted.find("UDP") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(natpmp_client_callbacks) {
    net::NatPmpConfig config;
    config.enabled = false;  // Keep disabled for unit test

    net::NatPmpClient client(config);

    int callbackCount = 0;
    client.SetCallback([&](const net::PortMapping&, net::NatPmpResult) {
        ++callbackCount;
    });

    // Callback is set but won't be invoked since client is disabled
    BOOST_CHECK_EQUAL(callbackCount, 0);
}

BOOST_AUTO_TEST_CASE(natpmp_client_renewal_thread) {
    net::NatPmpConfig config;
    config.enabled = false;

    net::NatPmpClient client(config);

    // Should be able to start/stop renewal thread even when disabled
    BOOST_CHECK(!client.IsRenewalThreadRunning());

    // Note: We don't actually start the thread since client isn't initialized
    // Just verify the state tracking works
}

BOOST_AUTO_TEST_CASE(natpmp_client_mappings_empty) {
    net::NatPmpConfig config;
    config.enabled = false;

    net::NatPmpClient client(config);

    // Should return empty list when not initialized
    auto mappings = client.GetMappings();
    BOOST_CHECK(mappings.empty());
}

BOOST_AUTO_TEST_CASE(protocol_enum_values) {
    // Verify protocol enum matches NAT-PMP spec
    BOOST_CHECK_EQUAL(static_cast<int>(net::Protocol::UDP), 0);
    BOOST_CHECK_EQUAL(static_cast<int>(net::Protocol::TCP), 1);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Peer Scoring Tests (Phase 3)
// ============================================================================

#include <net/peerscore.h>

BOOST_AUTO_TEST_SUITE(peerscore_tests)

BOOST_AUTO_TEST_CASE(score_category_strings) {
    BOOST_CHECK_EQUAL(net::ScoreCategoryToString(net::ScoreCategory::BLOCK_VALID), "block-valid");
    BOOST_CHECK_EQUAL(net::ScoreCategoryToString(net::ScoreCategory::INVALID_TX), "invalid-tx");
    BOOST_CHECK_EQUAL(net::ScoreCategoryToString(net::ScoreCategory::DOS_ATTEMPT), "dos-attempt");
}

BOOST_AUTO_TEST_CASE(category_score_values) {
    auto blockValid = net::GetCategoryScore(net::ScoreCategory::BLOCK_VALID);
    BOOST_CHECK_EQUAL(blockValid.delta, 5);
    BOOST_CHECK(!blockValid.autoBan);

    auto dosAttempt = net::GetCategoryScore(net::ScoreCategory::DOS_ATTEMPT);
    BOOST_CHECK_EQUAL(dosAttempt.delta, -50);
    BOOST_CHECK(dosAttempt.autoBan);
}

BOOST_AUTO_TEST_CASE(peer_scoring_basic) {
    net::PeerScoring scoring;
    net::PeerId peer1 = 1;

    // New peer starts with default score
    int score = scoring.GetScore(peer1);
    BOOST_CHECK_EQUAL(score, net::DEFAULT_PEER_SCORE);
    BOOST_CHECK(!scoring.ShouldDisconnect(peer1));
    BOOST_CHECK(!scoring.ShouldBan(peer1));
}

BOOST_AUTO_TEST_CASE(peer_scoring_success) {
    net::PeerScoring scoring;
    net::PeerId peer1 = 1;

    // Record successes
    scoring.RecordSuccess(peer1, net::ScoreCategory::BLOCK_VALID);
    BOOST_CHECK_EQUAL(scoring.GetScore(peer1), 55);  // 50 + 5

    scoring.RecordSuccess(peer1, net::ScoreCategory::TX_VALID);
    BOOST_CHECK_EQUAL(scoring.GetScore(peer1), 56);  // 55 + 1

    // Score capped at MAX
    for (int i = 0; i < 100; i++) {
        scoring.RecordSuccess(peer1, net::ScoreCategory::BLOCK_VALID);
    }
    BOOST_CHECK_EQUAL(scoring.GetScore(peer1), net::MAX_PEER_SCORE);
}

BOOST_AUTO_TEST_CASE(peer_scoring_failure) {
    net::PeerScoring scoring;
    net::PeerId peer1 = 1;

    // Record failures
    scoring.RecordFailure(peer1, net::ScoreCategory::INVALID_TX, 5);
    BOOST_CHECK_EQUAL(scoring.GetScore(peer1), 45);  // 50 - 5

    scoring.RecordFailure(peer1, net::ScoreCategory::INVALID_BLOCK, 20);
    BOOST_CHECK_EQUAL(scoring.GetScore(peer1), 25);  // 45 - 20
}

BOOST_AUTO_TEST_CASE(peer_scoring_disconnect_threshold) {
    net::PeerScoring scoring;
    net::PeerId peer1 = 1;

    // Bring score below disconnect threshold
    for (int i = 0; i < 10; i++) {
        scoring.RecordFailure(peer1, net::ScoreCategory::SLOW_RESPONSE, 5);
    }
    BOOST_CHECK(scoring.ShouldDisconnect(peer1));
}

BOOST_AUTO_TEST_CASE(peer_scoring_ban_threshold) {
    net::PeerScoring scoring;
    net::PeerId peer1 = 1;

    // DoS attempt triggers auto-ban
    scoring.RecordFailure(peer1, net::ScoreCategory::DOS_ATTEMPT, 50);
    BOOST_CHECK(scoring.ShouldBan(peer1));
}

BOOST_AUTO_TEST_CASE(peer_scoring_best_peers) {
    net::PeerScoring scoring;

    // Create peers with different scores
    scoring.RecordSuccess(1, net::ScoreCategory::BLOCK_VALID);
    scoring.RecordSuccess(1, net::ScoreCategory::BLOCK_VALID);  // peer 1: 60
    scoring.RecordSuccess(2, net::ScoreCategory::TX_VALID);      // peer 2: 51
    // peer 3: default 50
    scoring.GetScore(3);

    auto bestPeers = scoring.GetBestPeers(2);
    BOOST_CHECK_EQUAL(bestPeers.size(), 2u);
    BOOST_CHECK_EQUAL(bestPeers[0], 1u);  // Highest score first
    BOOST_CHECK_EQUAL(bestPeers[1], 2u);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// DNS Seeding Tests (Phase 3)
// ============================================================================

#include <net/dnsseeds.h>

BOOST_AUTO_TEST_SUITE(dnsseeds_tests)

BOOST_AUTO_TEST_CASE(dnsseeder_initialization) {
    net::DNSSeeder seeder;

    BOOST_CHECK(!seeder.IsInitialized());

    // Initialize for mainnet
    BOOST_CHECK(seeder.Initialize(net::ChainType::MAINNET));
    BOOST_CHECK(seeder.IsInitialized());
    BOOST_CHECK(seeder.GetChainType() == net::ChainType::MAINNET);
    BOOST_CHECK_EQUAL(seeder.GetDefaultPort(), 2210);
}

BOOST_AUTO_TEST_CASE(dnsseeder_testnet) {
    net::DNSSeeder seeder;

    BOOST_CHECK(seeder.Initialize(net::ChainType::TESTNET));
    BOOST_CHECK_EQUAL(seeder.GetDefaultPort(), 12210);
}

BOOST_AUTO_TEST_CASE(dnsseeder_seed_hostnames) {
    net::DNSSeeder seeder;
    seeder.Initialize(net::ChainType::MAINNET);

    auto hostnames = seeder.GetSeedHostnames();
    BOOST_CHECK(!hostnames.empty());
    BOOST_CHECK(hostnames.size() >= 3);  // At least 3 seeds

    // Check that hostnames contain expected domain
    bool foundExpected = false;
    for (const auto& h : hostnames) {
        if (h.find("international-coin.org") != std::string::npos) {
            foundExpected = true;
            break;
        }
    }
    BOOST_CHECK(foundExpected);
}

BOOST_AUTO_TEST_CASE(dnsseeder_regtest_no_seeds) {
    net::DNSSeeder seeder;

    BOOST_CHECK(seeder.Initialize(net::ChainType::REGTEST));

    auto hostnames = seeder.GetSeedHostnames();
    BOOST_CHECK(hostnames.empty());  // Regtest has no DNS seeds
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Network Group Tests (Phase 3)
// ============================================================================

#include <net/netgroup.h>

BOOST_AUTO_TEST_SUITE(netgroup_tests)

BOOST_AUTO_TEST_CASE(netgroup_manager_construction) {
    net::NetGroupManager manager;

    BOOST_CHECK_EQUAL(manager.GetGroupCount(), 0u);
}

BOOST_AUTO_TEST_CASE(netgroup_ipv4_grouping) {
    net::NetGroupManager manager;

    // Two IPs in same /16 should be in same group
    net::CNetAddr addr1, addr2, addr3;
    addr1.SetFromString("192.168.1.1");
    addr2.SetFromString("192.168.1.2");
    addr3.SetFromString("192.169.1.1");  // Different /16

    auto group1 = manager.GetGroup(addr1);
    auto group2 = manager.GetGroup(addr2);
    auto group3 = manager.GetGroup(addr3);

    BOOST_CHECK_EQUAL(group1, group2);  // Same /16
    BOOST_CHECK(group1 != group3);      // Different /16
}

BOOST_AUTO_TEST_CASE(netgroup_connection_limits) {
    net::NetGroupManager manager;

    net::CNetAddr addr1;
    addr1.SetFromString("10.0.0.1");

    // First 2 outbound connections should be allowed
    BOOST_CHECK(manager.AllowConnection(addr1, false));
    manager.RecordConnection(addr1, false);
    BOOST_CHECK(manager.AllowConnection(addr1, false));
    manager.RecordConnection(addr1, false);

    // Third should be rejected (max 2 outbound per group)
    BOOST_CHECK(!manager.AllowConnection(addr1, false));
}

BOOST_AUTO_TEST_CASE(netgroup_inbound_limits) {
    net::NetGroupManager manager;

    net::CNetAddr addr1;
    addr1.SetFromString("172.16.0.1");

    // First 4 inbound connections should be allowed
    for (int i = 0; i < 4; i++) {
        BOOST_CHECK(manager.AllowConnection(addr1, true));
        manager.RecordConnection(addr1, true);
    }

    // Fifth should be rejected (max 4 inbound per group)
    BOOST_CHECK(!manager.AllowConnection(addr1, true));
}

BOOST_AUTO_TEST_CASE(netgroup_remove_connection) {
    net::NetGroupManager manager;

    net::CNetAddr addr1;
    addr1.SetFromString("10.1.0.1");

    // Add 2 connections
    manager.RecordConnection(addr1, false);
    manager.RecordConnection(addr1, false);
    BOOST_CHECK(!manager.AllowConnection(addr1, false));

    // Remove one
    manager.RemoveConnection(addr1, false);
    BOOST_CHECK(manager.AllowConnection(addr1, false));
}

BOOST_AUTO_TEST_CASE(netgroup_group_stats) {
    net::NetGroupManager manager;

    // Use clearly different /16 prefixes
    net::CNetAddr addr1, addr2;
    addr1.SetFromString("8.8.0.1");      // 8.8.x.x
    addr2.SetFromString("1.1.0.1");      // 1.1.x.x

    manager.RecordConnection(addr1, false);
    manager.RecordConnection(addr2, false);

    BOOST_CHECK_EQUAL(manager.GetGroupCount(), 2u);

    auto stats = manager.GetGroupStats();
    BOOST_CHECK_EQUAL(stats.size(), 2u);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Address Manager Tests (Phase 3)
// ============================================================================

#include <net/addrman.h>

BOOST_AUTO_TEST_SUITE(addrman_tests)

BOOST_AUTO_TEST_CASE(addrman_construction) {
    net::AddrMan addrman;

    BOOST_CHECK_EQUAL(addrman.Size(), 0u);
}

BOOST_AUTO_TEST_CASE(addrman_add_address) {
    net::AddrMan addrman;

    // Use routable public IP (8.8.8.x range - Google DNS)
    net::CService service("8.8.8.1", 2210);
    net::CAddress addr(service, net::NODE_NETWORK, std::time(nullptr));

    net::CNetAddr source;
    source.SetFromString("8.8.4.1");

    BOOST_CHECK(addrman.AddAddress(addr, source));
    BOOST_CHECK_EQUAL(addrman.Size(), 1u);
}

BOOST_AUTO_TEST_CASE(addrman_add_duplicate) {
    net::AddrMan addrman;

    net::CService service("8.8.8.1", 2210);
    net::CAddress addr(service, net::NODE_NETWORK, std::time(nullptr));

    net::CNetAddr source;
    source.SetFromString("8.8.4.1");

    BOOST_CHECK(addrman.AddAddress(addr, source));
    BOOST_CHECK(!addrman.AddAddress(addr, source));  // Duplicate
    BOOST_CHECK_EQUAL(addrman.Size(), 1u);
}

BOOST_AUTO_TEST_CASE(addrman_good_marks_tried) {
    net::AddrMan addrman;

    net::CService service("8.8.8.1", 2210);
    net::CAddress addr(service, net::NODE_NETWORK, std::time(nullptr));

    net::CNetAddr source;
    source.SetFromString("8.8.4.1");

    addrman.AddAddress(addr, source);
    addrman.Good(service);

    // After Good(), address should be in tried table
    // We can verify by checking it's still selectable
    auto selected = addrman.SelectAddress(100);  // 100% bias toward tried
    BOOST_CHECK(selected.has_value());
}

BOOST_AUTO_TEST_CASE(addrman_attempt_tracking) {
    net::AddrMan addrman;

    net::CService service("8.8.8.1", 2210);
    net::CAddress addr(service, net::NODE_NETWORK, std::time(nullptr));

    net::CNetAddr source;
    source.SetFromString("8.8.4.1");

    addrman.AddAddress(addr, source);
    addrman.Attempt(service);
    addrman.Attempt(service);
    addrman.Attempt(service);

    // After 3 failed attempts, address may be deprioritized
    // but should still be in the manager
    BOOST_CHECK_EQUAL(addrman.Size(), 1u);
}

BOOST_AUTO_TEST_CASE(addrman_get_addresses) {
    net::AddrMan addrman;

    net::CNetAddr source;
    source.SetFromString("8.8.4.1");

    // Add multiple addresses using diverse routable IPs
    // Use different /16 subnets to avoid deduplication
    std::vector<std::string> ips = {
        "1.2.3.4", "2.3.4.5", "3.4.5.6", "4.5.6.7", "5.6.7.8",
        "6.7.8.9", "7.8.9.10", "8.9.10.11", "9.10.11.12", "11.12.13.14"
    };

    for (const auto& ip : ips) {
        net::CService service(ip, 2210);
        net::CAddress addr(service, net::NODE_NETWORK, std::time(nullptr));
        addrman.AddAddress(addr, source);
    }

    BOOST_CHECK_EQUAL(addrman.Size(), 10u);

    // GetAddresses with maxPct=100 to get all available
    auto addrs = addrman.GetAddresses(5, 100);
    BOOST_CHECK_EQUAL(addrs.size(), 5u);
}

BOOST_AUTO_TEST_CASE(addrman_clear) {
    net::AddrMan addrman;

    net::CService service("8.8.8.1", 2210);
    net::CAddress addr(service, net::NODE_NETWORK, std::time(nullptr));

    net::CNetAddr source;
    source.SetFromString("8.8.4.1");

    addrman.AddAddress(addr, source);
    BOOST_CHECK_EQUAL(addrman.Size(), 1u);

    addrman.Clear();
    BOOST_CHECK_EQUAL(addrman.Size(), 0u);
}

BOOST_AUTO_TEST_CASE(addr_source_strings) {
    BOOST_CHECK_EQUAL(net::AddrSourceToString(net::AddrSource::DNS), "dns");
    BOOST_CHECK_EQUAL(net::AddrSourceToString(net::AddrSource::ADDR), "addr");
    BOOST_CHECK_EQUAL(net::AddrSourceToString(net::AddrSource::MANUAL), "manual");
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Self-Connection Detection Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(selfconn_tests)

BOOST_AUTO_TEST_CASE(selfconn_nonce_generation) {
    // Each detector should have a unique nonce
    net::SelfConnectionDetector detector1;
    net::SelfConnectionDetector detector2;

    BOOST_CHECK(detector1.GetLocalNonce() != 0);
    BOOST_CHECK(detector2.GetLocalNonce() != 0);
    // Very unlikely to collide with 64-bit random
    BOOST_CHECK(detector1.GetLocalNonce() != detector2.GetLocalNonce());
}

BOOST_AUTO_TEST_CASE(selfconn_is_our_nonce) {
    net::SelfConnectionDetector detector;
    uint64_t ourNonce = detector.GetLocalNonce();

    BOOST_CHECK(detector.IsOurNonce(ourNonce));
    BOOST_CHECK(!detector.IsOurNonce(12345));
    BOOST_CHECK(!detector.IsOurNonce(0));
}

BOOST_AUTO_TEST_CASE(selfconn_loopback_ipv4_detection) {
    // Static loopback check
    net::CNetAddr loopback;
    loopback.SetFromString("127.0.0.1");
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(loopback));

    net::CNetAddr loopback2;
    loopback2.SetFromString("127.255.255.255");
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(loopback2));

    net::CNetAddr nonLoopback;
    nonLoopback.SetFromString("8.8.8.8");
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(nonLoopback));
}

BOOST_AUTO_TEST_CASE(selfconn_loopback_ipv6_detection) {
    net::CNetAddr loopback;
    loopback.SetFromString("::1");
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(loopback));

    net::CNetAddr nonLoopback;
    nonLoopback.SetFromString("2001:4860:4860::8888");
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(nonLoopback));
}

BOOST_AUTO_TEST_CASE(selfconn_local_address_management) {
    net::SelfConnectionDetector detector;

    // Initially empty
    BOOST_CHECK(detector.GetLocalAddresses().empty());

    // Add addresses
    net::CService addr1("192.168.1.1", 2210);
    net::CService addr2("192.168.1.2", 2210);

    detector.AddLocalAddress(addr1);
    BOOST_CHECK_EQUAL(detector.GetLocalAddresses().size(), 1u);

    detector.AddLocalAddress(addr2);
    BOOST_CHECK_EQUAL(detector.GetLocalAddresses().size(), 2u);

    // Remove one
    detector.RemoveLocalAddress(addr1);
    BOOST_CHECK_EQUAL(detector.GetLocalAddresses().size(), 1u);

    // Clear all
    detector.ClearLocalAddresses();
    BOOST_CHECK(detector.GetLocalAddresses().empty());
}

BOOST_AUTO_TEST_CASE(selfconn_add_multiple_addresses) {
    net::SelfConnectionDetector detector;

    std::vector<net::CService> addrs = {
        net::CService("192.168.1.1", 2210),
        net::CService("192.168.1.2", 2210),
        net::CService("192.168.1.3", 2211)
    };

    detector.AddLocalAddresses(addrs);
    BOOST_CHECK_EQUAL(detector.GetLocalAddresses().size(), 3u);
}

BOOST_AUTO_TEST_CASE(selfconn_reject_ipv4_loopback) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("0.0.0.0", 2210));

    // 127.0.0.1:2210 should be rejected
    net::CService loopbackAddr("127.0.0.1", 2210);
    auto reason = detector.IsSelfConnection(loopbackAddr);
    BOOST_CHECK(reason == net::SelfConnectReason::LOOPBACK_IPV4);
    BOOST_CHECK(detector.ShouldReject(loopbackAddr));

    // Different port should not be rejected
    net::CService loopbackOtherPort("127.0.0.1", 8080);
    BOOST_CHECK(detector.IsSelfConnection(loopbackOtherPort) == net::SelfConnectReason::NOT_SELF);
}

BOOST_AUTO_TEST_CASE(selfconn_reject_ipv6_loopback) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("::", 2210));

    // ::1:2210 should be rejected
    net::CService loopbackAddr("::1", 2210);
    auto reason = detector.IsSelfConnection(loopbackAddr);
    BOOST_CHECK(reason == net::SelfConnectReason::LOOPBACK_IPV6);
    BOOST_CHECK(detector.ShouldReject(loopbackAddr));
}

BOOST_AUTO_TEST_CASE(selfconn_reject_local_bind) {
    net::SelfConnectionDetector detector;
    net::CService boundAddr("192.168.1.100", 2210);
    detector.AddLocalAddress(boundAddr);

    // Connecting to our bound address should be rejected
    auto reason = detector.IsSelfConnection(boundAddr);
    BOOST_CHECK(reason == net::SelfConnectReason::LOCAL_BIND);
    BOOST_CHECK(detector.ShouldReject(boundAddr));

    // Different address should not be rejected
    net::CService otherAddr("192.168.1.101", 2210);
    BOOST_CHECK(detector.IsSelfConnection(otherAddr) == net::SelfConnectReason::NOT_SELF);
    BOOST_CHECK(!detector.ShouldReject(otherAddr));
}

BOOST_AUTO_TEST_CASE(selfconn_nonce_tracking) {
    net::SelfConnectionDetector detector;

    // Haven't seen any nonces yet
    BOOST_CHECK(!detector.HaveSeenNonce(12345));

    // Record a nonce
    detector.RecordSeenNonce(12345);
    BOOST_CHECK(detector.HaveSeenNonce(12345));
    BOOST_CHECK(!detector.HaveSeenNonce(99999));

    // Record another
    detector.RecordSeenNonce(99999);
    BOOST_CHECK(detector.HaveSeenNonce(99999));

    // Clear seen nonces
    detector.ClearSeenNonces();
    BOOST_CHECK(!detector.HaveSeenNonce(12345));
    BOOST_CHECK(!detector.HaveSeenNonce(99999));
}

BOOST_AUTO_TEST_CASE(selfconn_statistics) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("0.0.0.0", 2210));
    detector.AddLocalAddress(net::CService("192.168.1.100", 2210));

    // Trigger some rejections
    detector.IsSelfConnection(net::CService("127.0.0.1", 2210));  // loopback
    detector.IsSelfConnection(net::CService("192.168.1.100", 2210));  // local bind
    detector.IsOurNonce(detector.GetLocalNonce());  // nonce match

    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.rejectedLoopback, 1u);
    BOOST_CHECK_EQUAL(stats.rejectedLocal, 1u);
    BOOST_CHECK_EQUAL(stats.rejectedNonce, 1u);
    BOOST_CHECK_EQUAL(stats.localAddressCount, 2u);

    // Record some nonces
    detector.RecordSeenNonce(111);
    detector.RecordSeenNonce(222);
    stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.seenNonceCount, 2u);

    // Reset stats
    detector.ResetStats();
    stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.rejectedLoopback, 0u);
    BOOST_CHECK_EQUAL(stats.rejectedLocal, 0u);
    BOOST_CHECK_EQUAL(stats.rejectedNonce, 0u);
}

BOOST_AUTO_TEST_CASE(selfconn_reason_strings) {
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::NOT_SELF), "not_self");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::LOOPBACK_IPV4), "loopback_ipv4");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::LOOPBACK_IPV6), "loopback_ipv6");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::LOCAL_BIND), "local_bind");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::EXTERNAL_IP), "external_ip");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::SAME_NONCE), "same_nonce");
}

BOOST_AUTO_TEST_CASE(selfconn_global_instance) {
    // Global instance should work
    auto& detector = net::GetSelfConnectionDetector();

    // Should have a valid nonce
    BOOST_CHECK(detector.GetLocalNonce() != 0);

    // Can add addresses
    detector.AddLocalAddress(net::CService("10.0.0.1", 2210));

    // Clean up
    detector.ClearLocalAddresses();
    detector.ClearSeenNonces();
    detector.ResetStats();
}

BOOST_AUTO_TEST_CASE(selfconn_127_x_range) {
    // Test entire 127.0.0.0/8 range
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("0.0.0.0", 2210));

    // All 127.x.x.x addresses should be detected as loopback
    net::CService addr1("127.0.0.1", 2210);
    net::CService addr2("127.1.2.3", 2210);
    net::CService addr3("127.255.0.1", 2210);

    BOOST_CHECK(detector.IsSelfConnection(addr1) == net::SelfConnectReason::LOOPBACK_IPV4);
    BOOST_CHECK(detector.IsSelfConnection(addr2) == net::SelfConnectReason::LOOPBACK_IPV4);
    BOOST_CHECK(detector.IsSelfConnection(addr3) == net::SelfConnectReason::LOOPBACK_IPV4);
}

BOOST_AUTO_TEST_CASE(selfconn_thread_safety) {
    // Basic thread safety test - no crashes with concurrent access
    net::SelfConnectionDetector detector;

    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&detector, i]() {
            for (int j = 0; j < 100; ++j) {
                net::CService addr("192.168.1." + std::to_string((i * 100 + j) % 256), 2210);
                detector.AddLocalAddress(addr);
                detector.IsSelfConnection(addr);
                detector.ShouldReject(addr);
                detector.RecordSeenNonce(i * 1000 + j);
                detector.HaveSeenNonce(j);
                detector.GetStats();
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // Should not crash, just verify some state
    auto stats = detector.GetStats();
    BOOST_CHECK(stats.localAddressCount > 0);
    BOOST_CHECK(stats.seenNonceCount > 0);
}

BOOST_AUTO_TEST_CASE(selfconn_external_address_direct) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("0.0.0.0", 2210));

    // Add external IP (e.g., from NAT-PMP)
    net::CNetAddr externalIP;
    externalIP.SetFromString("203.0.113.50");
    detector.AddExternalAddress(externalIP, net::ExternalIPSource::NAT_PMP);

    // Check it's recorded
    BOOST_CHECK(detector.IsExternalAddress(externalIP));
    BOOST_CHECK_EQUAL(detector.GetExternalAddresses().size(), 1u);

    // Connecting to our external IP with our port should be rejected
    net::CService externalAddr("203.0.113.50", 2210);
    auto reason = detector.IsSelfConnection(externalAddr);
    BOOST_CHECK(reason == net::SelfConnectReason::EXTERNAL_IP);
    BOOST_CHECK(detector.ShouldReject(externalAddr));

    // Different port should not be rejected
    net::CService externalOtherPort("203.0.113.50", 8080);
    BOOST_CHECK(detector.IsSelfConnection(externalOtherPort) == net::SelfConnectReason::NOT_SELF);
}

BOOST_AUTO_TEST_CASE(selfconn_peer_reported_consensus) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("0.0.0.0", 2210));

    net::CNetAddr reportedIP;
    reportedIP.SetFromString("198.51.100.25");

    // First two reports - not enough for consensus
    BOOST_CHECK(!detector.RecordPeerReportedAddress(reportedIP));
    BOOST_CHECK(!detector.RecordPeerReportedAddress(reportedIP));
    BOOST_CHECK(!detector.IsExternalAddress(reportedIP));

    // Third report reaches consensus (MIN_PEER_CONSENSUS = 3)
    BOOST_CHECK(detector.RecordPeerReportedAddress(reportedIP));
    BOOST_CHECK(detector.IsExternalAddress(reportedIP));

    // Now connecting to this IP should be rejected
    net::CService reportedAddr("198.51.100.25", 2210);
    auto reason = detector.IsSelfConnection(reportedAddr);
    BOOST_CHECK(reason == net::SelfConnectReason::EXTERNAL_IP);
}

BOOST_AUTO_TEST_CASE(selfconn_multiple_external_ips) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("0.0.0.0", 2210));

    // Add multiple external IPs (e.g., dual WAN, IPv4 + IPv6)
    net::CNetAddr ip1, ip2;
    ip1.SetFromString("203.0.113.1");
    ip2.SetFromString("203.0.113.2");

    detector.AddExternalAddress(ip1, net::ExternalIPSource::NAT_PMP);
    detector.AddExternalAddress(ip2, net::ExternalIPSource::UPNP);

    BOOST_CHECK_EQUAL(detector.GetExternalAddresses().size(), 2u);
    BOOST_CHECK(detector.IsExternalAddress(ip1));
    BOOST_CHECK(detector.IsExternalAddress(ip2));

    // Both should be rejected
    BOOST_CHECK(detector.ShouldReject(net::CService("203.0.113.1", 2210)));
    BOOST_CHECK(detector.ShouldReject(net::CService("203.0.113.2", 2210)));
}

BOOST_AUTO_TEST_CASE(selfconn_clear_external) {
    net::SelfConnectionDetector detector;

    net::CNetAddr ip;
    ip.SetFromString("203.0.113.100");
    detector.AddExternalAddress(ip);

    // Record some peer reports
    net::CNetAddr reported;
    reported.SetFromString("198.51.100.50");
    detector.RecordPeerReportedAddress(reported);
    detector.RecordPeerReportedAddress(reported);

    BOOST_CHECK_EQUAL(detector.GetExternalAddresses().size(), 1u);
    BOOST_CHECK(!detector.GetPeerReportedAddresses().empty());

    // Clear everything
    detector.ClearExternalAddresses();

    BOOST_CHECK(detector.GetExternalAddresses().empty());
    BOOST_CHECK(detector.GetPeerReportedAddresses().empty());
}

BOOST_AUTO_TEST_CASE(selfconn_external_stats) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(net::CService("0.0.0.0", 2210));

    net::CNetAddr externalIP;
    externalIP.SetFromString("203.0.113.200");
    detector.AddExternalAddress(externalIP);

    // Trigger external IP rejection
    detector.IsSelfConnection(net::CService("203.0.113.200", 2210));
    detector.IsSelfConnection(net::CService("203.0.113.200", 2210));

    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.rejectedExternal, 2u);
    BOOST_CHECK_EQUAL(stats.externalAddressCount, 1u);

    detector.ResetStats();
    stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.rejectedExternal, 0u);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// AddNode Persistence Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(addnode_persistence_tests)

BOOST_AUTO_TEST_CASE(addnode_add_remove) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::MAINNET;
    net::ConnectionManager connman(options);

    // Add a node
    BOOST_CHECK(connman.AddNode("192.168.1.100:2210"));

    // Adding same node again should fail
    BOOST_CHECK(!connman.AddNode("192.168.1.100:2210"));

    // Verify it's in the list
    auto nodes = connman.GetAddedNodes();
    BOOST_CHECK_EQUAL(nodes.size(), 1u);
    BOOST_CHECK_EQUAL(nodes[0], "192.168.1.100:2210");

    // Remove the node
    BOOST_CHECK(connman.RemoveNode("192.168.1.100:2210"));

    // Removing again should fail
    BOOST_CHECK(!connman.RemoveNode("192.168.1.100:2210"));

    // Verify list is empty
    nodes = connman.GetAddedNodes();
    BOOST_CHECK(nodes.empty());
}

BOOST_AUTO_TEST_CASE(addnode_multiple_nodes) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::MAINNET;
    net::ConnectionManager connman(options);

    // Add multiple nodes
    BOOST_CHECK(connman.AddNode("192.168.1.100:2210"));
    BOOST_CHECK(connman.AddNode("192.168.1.101:2210"));
    BOOST_CHECK(connman.AddNode("192.168.1.102:2210"));

    auto nodes = connman.GetAddedNodes();
    BOOST_CHECK_EQUAL(nodes.size(), 3u);

    // Remove one in the middle
    BOOST_CHECK(connman.RemoveNode("192.168.1.101:2210"));

    nodes = connman.GetAddedNodes();
    BOOST_CHECK_EQUAL(nodes.size(), 2u);
}

BOOST_AUTO_TEST_CASE(addnode_save_load) {
    std::filesystem::path tempPath = std::filesystem::temp_directory_path() / "addednodes_test.txt";

    // Clean up any existing file
    std::filesystem::remove(tempPath);

    net::ConnmanOptions options;
    options.chainType = net::ChainType::MAINNET;

    {
        net::ConnectionManager connman(options);
        connman.AddNode("192.168.1.100:2210");
        connman.AddNode("10.0.0.50:2210");
        connman.AddNode("node.example.com:2210");

        BOOST_CHECK(connman.SaveAddedNodes(tempPath));
    }

    // Verify file exists
    BOOST_CHECK(std::filesystem::exists(tempPath));

    {
        net::ConnectionManager connman2(options);
        size_t loaded = connman2.LoadAddedNodes(tempPath);
        BOOST_CHECK_EQUAL(loaded, 3u);

        auto nodes = connman2.GetAddedNodes();
        BOOST_CHECK_EQUAL(nodes.size(), 3u);

        // Verify all nodes were loaded
        std::set<std::string> nodeSet(nodes.begin(), nodes.end());
        BOOST_CHECK(nodeSet.count("192.168.1.100:2210") > 0);
        BOOST_CHECK(nodeSet.count("10.0.0.50:2210") > 0);
        BOOST_CHECK(nodeSet.count("node.example.com:2210") > 0);
    }

    // Clean up
    std::filesystem::remove(tempPath);
}

BOOST_AUTO_TEST_CASE(addnode_load_nonexistent) {
    net::ConnmanOptions options;
    options.chainType = net::ChainType::MAINNET;
    net::ConnectionManager connman(options);
    std::filesystem::path badPath = "/nonexistent/path/addednodes.txt";

    // Should return 0, not throw
    size_t loaded = connman.LoadAddedNodes(badPath);
    BOOST_CHECK_EQUAL(loaded, 0u);
}

BOOST_AUTO_TEST_CASE(addnode_save_empty) {
    std::filesystem::path tempPath = std::filesystem::temp_directory_path() / "addednodes_empty.txt";
    std::filesystem::remove(tempPath);

    net::ConnmanOptions options;
    options.chainType = net::ChainType::MAINNET;
    net::ConnectionManager connman(options);
    // Save empty list
    BOOST_CHECK(connman.SaveAddedNodes(tempPath));

    // Load it back
    net::ConnectionManager connman2(options);
    size_t loaded = connman2.LoadAddedNodes(tempPath);
    BOOST_CHECK_EQUAL(loaded, 0u);
    BOOST_CHECK(connman2.GetAddedNodes().empty());

    std::filesystem::remove(tempPath);
}

BOOST_AUTO_TEST_SUITE_END() // addnode_persistence_tests
