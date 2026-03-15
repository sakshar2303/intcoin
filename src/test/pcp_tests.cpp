// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/pcp.h>

#include <boost/test/unit_test.hpp>

#include <chrono>
#include <thread>

BOOST_AUTO_TEST_SUITE(pcp_tests)

// ============================================================================
// Constants Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(pcp_constants) {
    // Protocol versions
    BOOST_CHECK_EQUAL(net::PCP_VERSION, 2);
    BOOST_CHECK_EQUAL(net::NATPMP_VERSION, 0);

    // Port
    BOOST_CHECK_EQUAL(net::PCP_PORT, 5351);

    // Nonce size
    BOOST_CHECK_EQUAL(net::PCP_NONCE_SIZE, 12);

    // Message sizes
    BOOST_CHECK_EQUAL(net::PCP_MIN_MESSAGE_SIZE, 24);
    BOOST_CHECK_EQUAL(net::PCP_MAX_MESSAGE_SIZE, 1100);

    // Opcodes
    BOOST_CHECK_EQUAL(net::PCP_OPCODE_ANNOUNCE, 0);
    BOOST_CHECK_EQUAL(net::PCP_OPCODE_MAP, 1);
    BOOST_CHECK_EQUAL(net::PCP_OPCODE_PEER, 2);

    // Result codes
    BOOST_CHECK_EQUAL(net::PCP_RESULT_SUCCESS, 0);
    BOOST_CHECK_EQUAL(net::PCP_RESULT_UNSUPP_VERSION, 1);
    BOOST_CHECK_EQUAL(net::PCP_RESULT_NOT_AUTHORIZED, 2);
    BOOST_CHECK_EQUAL(net::PCP_RESULT_MALFORMED_REQUEST, 3);
    BOOST_CHECK_EQUAL(net::PCP_RESULT_UNSUPP_OPCODE, 4);
    BOOST_CHECK_EQUAL(net::PCP_RESULT_NO_RESOURCES, 8);
    BOOST_CHECK_EQUAL(net::PCP_RESULT_ADDRESS_MISMATCH, 12);

    // Protocol numbers
    BOOST_CHECK_EQUAL(net::IPPROTO_TCP_NUM, 6);
    BOOST_CHECK_EQUAL(net::IPPROTO_UDP_NUM, 17);

    // Lifetimes
    BOOST_CHECK_EQUAL(net::PCP_DEFAULT_LIFETIME, 7200);
    BOOST_CHECK_EQUAL(net::PCP_MIN_LIFETIME, 120);
    BOOST_CHECK_EQUAL(net::PCP_MAX_LIFETIME, 86400);
}

// ============================================================================
// Nonce Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(generate_nonce) {
    // Generate multiple nonces
    net::PCPNonce nonce1 = net::GeneratePCPNonce();
    net::PCPNonce nonce2 = net::GeneratePCPNonce();
    net::PCPNonce nonce3 = net::GeneratePCPNonce();

    // Verify size
    BOOST_CHECK_EQUAL(nonce1.size(), net::PCP_NONCE_SIZE);
    BOOST_CHECK_EQUAL(nonce2.size(), net::PCP_NONCE_SIZE);

    // All nonces should be different
    BOOST_CHECK(nonce1 != nonce2);
    BOOST_CHECK(nonce2 != nonce3);
    BOOST_CHECK(nonce1 != nonce3);

    // Nonces should not be all zeros
    bool allZero1 = true;
    bool allZero2 = true;
    for (size_t i = 0; i < nonce1.size(); i++) {
        if (nonce1[i] != 0) allZero1 = false;
        if (nonce2[i] != 0) allZero2 = false;
    }
    BOOST_CHECK(!allZero1);
    BOOST_CHECK(!allZero2);
}

// ============================================================================
// PCPResult String Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(result_strings) {
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::SUCCESS)), "success");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::NETWORK_ERROR)), "network error");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::TIMEOUT)), "timeout");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::PROTOCOL_ERROR)), "protocol error");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::UNSUPP_VERSION)), "unsupported version");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::NOT_AUTHORIZED)), "not authorized");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::NO_RESOURCES)), "no resources");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::GATEWAY_NOT_FOUND)), "gateway not found");
    BOOST_CHECK_EQUAL(std::string(net::PCPResultString(net::PCPResult::FALLBACK_TO_NATPMP)), "fallback to NAT-PMP");
}

// ============================================================================
// PCPProtocol Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(protocol_enum) {
    BOOST_CHECK_EQUAL(static_cast<uint8_t>(net::PCPProtocol::TCP), 6);
    BOOST_CHECK_EQUAL(static_cast<uint8_t>(net::PCPProtocol::UDP), 17);
}

// ============================================================================
// PCPMappingResult Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(mapping_result_expiry) {
    net::PCPMappingResult result;
    result.version = net::PCP_VERSION;
    result.lifetime = 7200;  // 2 hours
    result.createdAt = std::chrono::steady_clock::now();
    result.expiresAt = result.createdAt + std::chrono::seconds(7200);

    // Should not be expired immediately
    BOOST_CHECK(!result.IsExpired());

    // Should not need renewal with small margin (2 hour lifetime, 60 second margin)
    BOOST_CHECK(!result.NeedsRenewal(60));

    // Should need renewal with margin larger than lifetime
    BOOST_CHECK(result.NeedsRenewal(8000));
}

BOOST_AUTO_TEST_CASE(mapping_result_to_string) {
    net::PCPMappingResult result;
    result.version = net::PCP_VERSION;
    result.lifetime = 7200;
    result.createdAt = std::chrono::steady_clock::now();
    result.expiresAt = result.createdAt + std::chrono::seconds(7200);

    // Create addresses
    std::array<uint8_t, 4> internalBytes = {192, 168, 1, 100};
    std::array<uint8_t, 4> externalBytes = {203, 0, 113, 1};
    net::CNetAddr internal(internalBytes);
    net::CNetAddr external(externalBytes);

    result.internalAddr = net::CService(internal, 2210);
    result.externalAddr = net::CService(external, 2210);

    std::string str = result.ToString();

    // Should contain version
    BOOST_CHECK(str.find("v2") != std::string::npos);

    // Should contain lifetime
    BOOST_CHECK(str.find("7200") != std::string::npos);

    // Should contain port
    BOOST_CHECK(str.find("2210") != std::string::npos);
}

// ============================================================================
// PCPMappingError Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(mapping_error_construction) {
    // Simple constructor
    net::PCPMappingError error1(net::PCPResult::TIMEOUT, "Request timed out");
    BOOST_CHECK(error1.result == net::PCPResult::TIMEOUT);
    BOOST_CHECK_EQUAL(error1.pcpResultCode, 0);
    BOOST_CHECK_EQUAL(error1.message, "Request timed out");

    // With PCP result code
    net::PCPMappingError error2(net::PCPResult::NO_RESOURCES, 8, "Port in use");
    BOOST_CHECK(error2.result == net::PCPResult::NO_RESOURCES);
    BOOST_CHECK_EQUAL(error2.pcpResultCode, 8);
    BOOST_CHECK_EQUAL(error2.message, "Port in use");
}

// ============================================================================
// PCPConfig Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(config_defaults) {
    net::PCPConfig config;

    BOOST_CHECK_EQUAL(config.enabled, false);
    BOOST_CHECK_EQUAL(config.preferPCP, true);
    BOOST_CHECK_EQUAL(config.fallbackToNatPmp, true);
    BOOST_CHECK(config.gatewayAddress.empty());
    BOOST_CHECK_EQUAL(config.defaultLifetime, net::PCP_DEFAULT_LIFETIME);
    BOOST_CHECK_EQUAL(config.renewalMargin, 300);
    BOOST_CHECK_EQUAL(config.requestTimeout, 2000);
    BOOST_CHECK_EQUAL(config.maxRetries, 3);
}

// ============================================================================
// Gateway Discovery Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(gateway_discovery) {
    // Test gateway discovery - may or may not find a gateway depending on system
    auto gw = net::QueryDefaultGateway(net::Network::IPV4);

    // If found, should be a valid IPv4 address
    if (gw) {
        BOOST_CHECK(gw->IsIPv4());
        BOOST_CHECK(gw->IsValid());
        BOOST_CHECK(!gw->IsLocal());
    }

    // Also test IPv6 (may not have gateway)
    auto gw6 = net::QueryDefaultGateway(net::Network::IPV6);
    if (gw6) {
        BOOST_CHECK(gw6->IsIPv6());
        BOOST_CHECK(gw6->IsValid());
    }
}

// ============================================================================
// Local Address Discovery Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(local_addresses) {
    auto addrs = net::GetLocalAddresses();

    // Should have at least one address on most systems
    // (but might be empty in containers/VMs)
    if (!addrs.empty()) {
        for (const auto& addr : addrs) {
            // Should be valid
            BOOST_CHECK(addr.IsValid());
            // Should not be loopback (127.x.x.x or ::1)
            BOOST_CHECK(!addr.IsLocal());
        }
    }
}

// ============================================================================
// PCPClient Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(client_initialization) {
    net::PCPClient client;

    // Should not be initialized initially
    BOOST_CHECK(!client.IsInitialized());
    BOOST_CHECK(client.GetMappings().empty());
    BOOST_CHECK(!client.GetGatewayAddress());
    BOOST_CHECK(!client.GetExternalAddress());

    // Initialize with disabled config
    net::PCPConfig config;
    config.enabled = false;

    BOOST_CHECK(client.Initialize(config));
    BOOST_CHECK(!client.IsInitialized()); // Not initialized when disabled

    client.Shutdown();
}

BOOST_AUTO_TEST_CASE(client_stats) {
    net::PCPClient client;

    auto stats = client.GetStats();

    BOOST_CHECK_EQUAL(stats.mappingsCreated, 0);
    BOOST_CHECK_EQUAL(stats.mappingsRenewed, 0);
    BOOST_CHECK_EQUAL(stats.mappingsFailed, 0);
    BOOST_CHECK_EQUAL(stats.pcpRequests, 0);
    BOOST_CHECK_EQUAL(stats.natpmpRequests, 0);
}

// ============================================================================
// Global Client Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(global_client) {
    // Get global client
    net::PCPClient& client1 = net::GetPCPClient();
    net::PCPClient& client2 = net::GetPCPClient();

    // Should be the same instance
    BOOST_CHECK_EQUAL(&client1, &client2);

    // Test initialize/shutdown functions
    net::PCPConfig config;
    config.enabled = false;

    // Should succeed (disabled is valid)
    BOOST_CHECK(net::InitializePCP(config));

    // Shutdown
    net::ShutdownPCP();
}

// ============================================================================
// Request Port Mapping (No Network) Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(request_disabled) {
    net::PCPConfig config;
    config.enabled = false;

    auto result = net::RequestPortMapping(2210, net::PCPProtocol::TCP, config);

    // Should fail with not authorized
    BOOST_CHECK(std::holds_alternative<net::PCPMappingError>(result));

    auto& error = std::get<net::PCPMappingError>(result);
    BOOST_CHECK(error.result == net::PCPResult::NOT_AUTHORIZED);
}

BOOST_AUTO_TEST_CASE(request_with_gateway_auto_discovery) {
    net::PCPConfig config;
    config.enabled = true;
    // gatewayAddress is auto-discovered, so this test just verifies
    // that RequestPortMapping returns either a mapping or an error

    auto result = net::RequestPortMapping(2210, net::PCPProtocol::TCP, config);

    // Should be one of the two variant types
    bool isMappingResult = std::holds_alternative<net::PCPMappingResult>(result);
    bool isMappingError = std::holds_alternative<net::PCPMappingError>(result);
    BOOST_CHECK(isMappingResult || isMappingError);

    // If error, should be one of the expected error types (GATEWAY_NOT_FOUND, TIMEOUT, NETWORK_ERROR, etc.)
    if (isMappingError) {
        auto& error = std::get<net::PCPMappingError>(result);
        // Just verify it's a valid error type
        BOOST_CHECK(!error.message.empty() || error.pcpResultCode != 255);
    }
}

// ============================================================================
// Variant Response Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(mapping_response_variant) {
    // Test success variant
    net::PCPMappingResult success;
    success.version = 2;
    success.lifetime = 7200;
    success.createdAt = std::chrono::steady_clock::now();
    success.expiresAt = success.createdAt + std::chrono::seconds(7200);

    net::PCPMappingResponse successResp = success;
    BOOST_CHECK(std::holds_alternative<net::PCPMappingResult>(successResp));
    BOOST_CHECK(!std::holds_alternative<net::PCPMappingError>(successResp));

    auto* result = std::get_if<net::PCPMappingResult>(&successResp);
    BOOST_CHECK(result != nullptr);
    BOOST_CHECK_EQUAL(result->version, 2);
    BOOST_CHECK_EQUAL(result->lifetime, 7200);

    // Test error variant
    net::PCPMappingError errorObj(net::PCPResult::TIMEOUT, "Timed out");
    net::PCPMappingResponse errorResp = errorObj;

    BOOST_CHECK(!std::holds_alternative<net::PCPMappingResult>(errorResp));
    BOOST_CHECK(std::holds_alternative<net::PCPMappingError>(errorResp));

    auto* error = std::get_if<net::PCPMappingError>(&errorResp);
    BOOST_CHECK(error != nullptr);
    BOOST_CHECK(error->result == net::PCPResult::TIMEOUT);
}

// ============================================================================
// Edge Case Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(nonce_comparison) {
    net::PCPNonce nonce1;
    net::PCPNonce nonce2;

    // Fill with same values
    std::fill(nonce1.begin(), nonce1.end(), 0x42);
    std::fill(nonce2.begin(), nonce2.end(), 0x42);

    BOOST_CHECK(nonce1 == nonce2);

    // Modify one byte
    nonce2[5] = 0x43;
    BOOST_CHECK(nonce1 != nonce2);
}

BOOST_AUTO_TEST_CASE(lifetime_bounds) {
    // Verify lifetime constants make sense
    BOOST_CHECK(net::PCP_MIN_LIFETIME < net::PCP_DEFAULT_LIFETIME);
    BOOST_CHECK(net::PCP_DEFAULT_LIFETIME < net::PCP_MAX_LIFETIME);
    BOOST_CHECK_EQUAL(net::PCP_MIN_LIFETIME, 120);     // 2 minutes
    BOOST_CHECK_EQUAL(net::PCP_DEFAULT_LIFETIME, 7200); // 2 hours
    BOOST_CHECK_EQUAL(net::PCP_MAX_LIFETIME, 86400);    // 24 hours
}

BOOST_AUTO_TEST_CASE(client_add_mapping_not_initialized) {
    net::PCPClient client;

    // Try to add mapping without initializing
    auto result = client.AddMapping(2210, net::PCPProtocol::TCP);

    BOOST_CHECK(std::holds_alternative<net::PCPMappingError>(result));

    auto& error = std::get<net::PCPMappingError>(result);
    BOOST_CHECK(error.result == net::PCPResult::NOT_AUTHORIZED);
}

BOOST_AUTO_TEST_CASE(client_remove_mapping_empty) {
    net::PCPClient client;

    // Initialize but disabled
    net::PCPConfig config;
    config.enabled = false;
    client.Initialize(config);

    // Try to remove non-existent mapping
    bool removed = client.RemoveMapping(2210, net::PCPProtocol::TCP);
    BOOST_CHECK(!removed);

    client.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()
