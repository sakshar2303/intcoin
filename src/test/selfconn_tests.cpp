// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <net/selfconn.h>
#include <net/netaddress.h>

#include <array>
#include <string>
#include <thread>
#include <vector>

using net::CNetAddr;
using net::CService;

namespace {

// Helper to create CNetAddr from string (CNetAddr lacks a string constructor)
CNetAddr MakeAddr(const std::string& str) {
    CService service(str, 0);  // CService has string constructor
    return static_cast<const CNetAddr&>(service);  // Slice to base class
}

} // namespace

// ============================================================================
// Self-Connection Detection Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(selfconn_tests)

// ============================================================================
// Loopback Detection
// ============================================================================

BOOST_AUTO_TEST_CASE(loopback_ipv4_detection) {
    // All 127.x.x.x addresses should be detected as loopback
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(MakeAddr("127.0.0.1")));
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(MakeAddr("127.0.0.2")));
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(MakeAddr("127.1.2.3")));
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(MakeAddr("127.255.255.255")));

    // Non-loopback addresses
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("192.168.1.1")));
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("10.0.0.1")));
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("8.8.8.8")));
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("0.0.0.0")));
}

BOOST_AUTO_TEST_CASE(loopback_ipv6_detection) {
    // ::1 is the IPv6 loopback
    BOOST_CHECK(net::SelfConnectionDetector::IsLoopback(MakeAddr("::1")));

    // Non-loopback IPv6 addresses
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("::")));
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("::2")));
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("fe80::1")));
    BOOST_CHECK(!net::SelfConnectionDetector::IsLoopback(MakeAddr("2001:db8::1")));
}

// ============================================================================
// Local Address Management
// ============================================================================

BOOST_AUTO_TEST_CASE(local_address_add_remove) {
    net::SelfConnectionDetector detector;

    CService addr1("192.168.1.100", 2210);
    CService addr2("10.0.0.50", 2210);

    // Initially empty
    BOOST_CHECK(detector.GetLocalAddresses().empty());

    // Add addresses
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

BOOST_AUTO_TEST_CASE(local_address_batch_add) {
    net::SelfConnectionDetector detector;

    std::vector<CService> addrs = {
        CService("192.168.1.100", 2210),
        CService("10.0.0.50", 2210),
        CService("172.16.0.1", 2210)
    };

    detector.AddLocalAddresses(addrs);
    BOOST_CHECK_EQUAL(detector.GetLocalAddresses().size(), 3u);
}

// ============================================================================
// IsSelfConnection Tests (port-aware)
// ============================================================================

BOOST_AUTO_TEST_CASE(self_connection_loopback_with_port) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));

    // Loopback with our port = self-connection
    BOOST_CHECK(detector.IsSelfConnection(CService("127.0.0.1", 2210)) ==
                net::SelfConnectReason::LOOPBACK_IPV4);

    // Loopback with different port = NOT self (different service)
    BOOST_CHECK(detector.IsSelfConnection(CService("127.0.0.1", 8080)) ==
                net::SelfConnectReason::NOT_SELF);

    // IPv6 loopback with our port
    BOOST_CHECK(detector.IsSelfConnection(CService("::1", 2210)) ==
                net::SelfConnectReason::LOOPBACK_IPV6);
}

BOOST_AUTO_TEST_CASE(self_connection_local_bind) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));
    detector.AddLocalAddress(CService("10.0.0.50", 2210));

    // Exact match = self-connection
    BOOST_CHECK(detector.IsSelfConnection(CService("192.168.1.100", 2210)) ==
                net::SelfConnectReason::LOCAL_BIND);

    // Same IP, different port = NOT self (we're not listening there)
    BOOST_CHECK(detector.IsSelfConnection(CService("192.168.1.100", 8080)) ==
                net::SelfConnectReason::NOT_SELF);

    // Different IP = NOT self
    BOOST_CHECK(detector.IsSelfConnection(CService("192.168.1.101", 2210)) ==
                net::SelfConnectReason::NOT_SELF);
}

BOOST_AUTO_TEST_CASE(self_connection_external_ip) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));

    // Add external IP (discovered via NAT-PMP/UPnP/peer consensus)
    detector.AddExternalAddress(MakeAddr("203.0.113.50"), net::ExternalIPSource::NAT_PMP);

    // External IP with our port = self-connection
    BOOST_CHECK(detector.IsSelfConnection(CService("203.0.113.50", 2210)) ==
                net::SelfConnectReason::EXTERNAL_IP);

    // External IP with different port = NOT self
    BOOST_CHECK(detector.IsSelfConnection(CService("203.0.113.50", 8080)) ==
                net::SelfConnectReason::NOT_SELF);
}

// ============================================================================
// IsLocal Tests (IP-only, ignores port)
// ============================================================================

BOOST_AUTO_TEST_CASE(is_local_loopback) {
    net::SelfConnectionDetector detector;

    // Loopback is always local, regardless of whether we've added addresses
    BOOST_CHECK(detector.IsLocal(MakeAddr("127.0.0.1")));
    BOOST_CHECK(detector.IsLocal(MakeAddr("127.255.255.255")));
    BOOST_CHECK(detector.IsLocal(MakeAddr("::1")));
}

BOOST_AUTO_TEST_CASE(is_local_bound_address) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));
    detector.AddLocalAddress(CService("10.0.0.50", 2210));

    // Our bound IP addresses are local (port ignored)
    BOOST_CHECK(detector.IsLocal(MakeAddr("192.168.1.100")));
    BOOST_CHECK(detector.IsLocal(MakeAddr("10.0.0.50")));

    // Different IPs are not local
    BOOST_CHECK(!detector.IsLocal(MakeAddr("192.168.1.101")));
    BOOST_CHECK(!detector.IsLocal(MakeAddr("8.8.8.8")));
}

BOOST_AUTO_TEST_CASE(is_local_external_ip) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));
    detector.AddExternalAddress(MakeAddr("203.0.113.50"), net::ExternalIPSource::NAT_PMP);

    // External IP is also local
    BOOST_CHECK(detector.IsLocal(MakeAddr("203.0.113.50")));

    // Other external IPs are not local
    BOOST_CHECK(!detector.IsLocal(MakeAddr("203.0.113.51")));
}

// ============================================================================
// ShouldRejectOutbound Tests (the key fix for external IP detection)
// ============================================================================

BOOST_AUTO_TEST_CASE(should_reject_outbound_external_ip) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));
    detector.AddExternalAddress(MakeAddr("203.0.113.50"), net::ExternalIPSource::NAT_PMP);

    // This is the key test: outbound connections to our external IP
    // should be rejected, even though we're connecting to THEIR port (e.g., 2210)
    // which doesn't match our local port check

    // For outbound, we check IP only - this catches external IP connections
    BOOST_CHECK(detector.ShouldRejectOutbound(MakeAddr("203.0.113.50")));

    // The old ShouldReject() wouldn't catch this because it requires port match
    // ShouldReject checks IP:port, and 203.0.113.50:2210 != our bound address
    // (because we're bound to 192.168.1.100:2210, not 203.0.113.50:2210)
    // This demonstrates why ShouldRejectOutbound is needed

    // Loopback should also be rejected for outbound
    BOOST_CHECK(detector.ShouldRejectOutbound(MakeAddr("127.0.0.1")));
    BOOST_CHECK(detector.ShouldRejectOutbound(MakeAddr("::1")));

    // Bound addresses should be rejected
    BOOST_CHECK(detector.ShouldRejectOutbound(MakeAddr("192.168.1.100")));

    // Other addresses should not be rejected
    BOOST_CHECK(!detector.ShouldRejectOutbound(MakeAddr("8.8.8.8")));
    BOOST_CHECK(!detector.ShouldRejectOutbound(MakeAddr("203.0.113.51")));
}

BOOST_AUTO_TEST_CASE(outbound_vs_inbound_detection) {
    // This test demonstrates the difference between outbound and inbound detection
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));
    detector.AddExternalAddress(MakeAddr("203.0.113.50"), net::ExternalIPSource::MANUAL);

    // Scenario: Node behind NAT with external IP 203.0.113.50
    // We're listening on 192.168.1.100:2210 (internal)
    // NAT maps external 203.0.113.50:2210 -> internal 192.168.1.100:2210

    // OUTBOUND: We try to connect to 203.0.113.50:2210
    // - We'd be connecting to our own public IP
    // - ShouldRejectOutbound checks IP only -> SHOULD REJECT
    BOOST_CHECK(detector.ShouldRejectOutbound(MakeAddr("203.0.113.50")));

    // INBOUND: Someone connects to us at 192.168.1.100:2210 (after NAT)
    // - IsSelfConnection checks IP:port exact match -> LOCAL_BIND
    BOOST_CHECK(detector.IsSelfConnection(CService("192.168.1.100", 2210)) ==
                net::SelfConnectReason::LOCAL_BIND);
}

// ============================================================================
// Nonce-Based Detection
// ============================================================================

BOOST_AUTO_TEST_CASE(nonce_generation) {
    net::SelfConnectionDetector detector1;
    net::SelfConnectionDetector detector2;

    // Each detector gets a unique nonce
    BOOST_CHECK(detector1.GetLocalNonce() != 0);
    BOOST_CHECK(detector2.GetLocalNonce() != 0);
    BOOST_CHECK(detector1.GetLocalNonce() != detector2.GetLocalNonce());
}

BOOST_AUTO_TEST_CASE(nonce_self_detection) {
    net::SelfConnectionDetector detector;
    uint64_t ourNonce = detector.GetLocalNonce();

    // Our own nonce should be detected
    BOOST_CHECK(detector.IsOurNonce(ourNonce));

    // Other nonces should not
    BOOST_CHECK(!detector.IsOurNonce(12345));
    BOOST_CHECK(!detector.IsOurNonce(0));
}

BOOST_AUTO_TEST_CASE(seen_nonces) {
    net::SelfConnectionDetector detector;

    // Record nonces from outgoing connections
    detector.RecordSeenNonce(111);
    detector.RecordSeenNonce(222);

    BOOST_CHECK(detector.HaveSeenNonce(111));
    BOOST_CHECK(detector.HaveSeenNonce(222));
    BOOST_CHECK(!detector.HaveSeenNonce(333));

    // Clear
    detector.ClearSeenNonces();
    BOOST_CHECK(!detector.HaveSeenNonce(111));
}

// ============================================================================
// External IP Discovery
// ============================================================================

BOOST_AUTO_TEST_CASE(external_address_management) {
    net::SelfConnectionDetector detector;

    // Add external addresses from different sources
    detector.AddExternalAddress(MakeAddr("203.0.113.50"), net::ExternalIPSource::NAT_PMP);
    detector.AddExternalAddress(MakeAddr("198.51.100.10"), net::ExternalIPSource::UPNP);

    BOOST_CHECK_EQUAL(detector.GetExternalAddresses().size(), 2u);
    BOOST_CHECK(detector.IsExternalAddress(MakeAddr("203.0.113.50")));
    BOOST_CHECK(detector.IsExternalAddress(MakeAddr("198.51.100.10")));
    BOOST_CHECK(!detector.IsExternalAddress(MakeAddr("8.8.8.8")));

    // Clear
    detector.ClearExternalAddresses();
    BOOST_CHECK(detector.GetExternalAddresses().empty());
}

BOOST_AUTO_TEST_CASE(peer_reported_consensus) {
    net::SelfConnectionDetector detector;

    CNetAddr externalIP = MakeAddr("203.0.113.50");

    // Need MIN_PEER_CONSENSUS (3) reports to accept
    BOOST_CHECK(!detector.RecordPeerReportedAddress(externalIP));  // 1
    BOOST_CHECK(!detector.IsExternalAddress(externalIP));

    BOOST_CHECK(!detector.RecordPeerReportedAddress(externalIP));  // 2
    BOOST_CHECK(!detector.IsExternalAddress(externalIP));

    BOOST_CHECK(detector.RecordPeerReportedAddress(externalIP));   // 3 - consensus!
    BOOST_CHECK(detector.IsExternalAddress(externalIP));

    // Further reports don't change anything
    BOOST_CHECK(!detector.RecordPeerReportedAddress(externalIP));  // already accepted
}

BOOST_AUTO_TEST_CASE(peer_reported_multiple_ips) {
    net::SelfConnectionDetector detector;

    CNetAddr ip1 = MakeAddr("203.0.113.50");
    CNetAddr ip2 = MakeAddr("198.51.100.10");

    // Different peers report different IPs (common behind load balancer)
    detector.RecordPeerReportedAddress(ip1);  // 1 for ip1
    detector.RecordPeerReportedAddress(ip2);  // 1 for ip2
    detector.RecordPeerReportedAddress(ip1);  // 2 for ip1
    detector.RecordPeerReportedAddress(ip2);  // 2 for ip2
    detector.RecordPeerReportedAddress(ip1);  // 3 for ip1 - consensus!

    BOOST_CHECK(detector.IsExternalAddress(ip1));
    BOOST_CHECK(!detector.IsExternalAddress(ip2));  // only 2 votes

    // Check vote counts
    auto votes = detector.GetPeerReportedAddresses();
    BOOST_CHECK_EQUAL(votes[ip2], 2);
}

// ============================================================================
// Statistics
// ============================================================================

BOOST_AUTO_TEST_CASE(statistics_tracking) {
    net::SelfConnectionDetector detector;
    detector.AddLocalAddress(CService("192.168.1.100", 2210));
    detector.AddExternalAddress(MakeAddr("203.0.113.50"), net::ExternalIPSource::MANUAL);

    // Trigger some rejections
    detector.IsSelfConnection(CService("127.0.0.1", 2210));      // loopback
    detector.IsSelfConnection(CService("192.168.1.100", 2210));  // local
    detector.IsSelfConnection(CService("203.0.113.50", 2210));   // external
    detector.IsOurNonce(detector.GetLocalNonce());                // nonce

    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.rejectedLoopback, 1u);
    BOOST_CHECK_EQUAL(stats.rejectedLocal, 1u);
    BOOST_CHECK_EQUAL(stats.rejectedExternal, 1u);
    BOOST_CHECK_EQUAL(stats.rejectedNonce, 1u);
    BOOST_CHECK_EQUAL(stats.localAddressCount, 1u);
    BOOST_CHECK_EQUAL(stats.externalAddressCount, 1u);

    // Reset
    detector.ResetStats();
    stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.rejectedLoopback, 0u);
}

// ============================================================================
// Reason Strings
// ============================================================================

BOOST_AUTO_TEST_CASE(reason_to_string) {
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::NOT_SELF), "not_self");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::LOOPBACK_IPV4), "loopback_ipv4");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::LOOPBACK_IPV6), "loopback_ipv6");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::LOCAL_BIND), "local_bind");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::EXTERNAL_IP), "external_ip");
    BOOST_CHECK_EQUAL(net::SelfConnectReasonToString(net::SelfConnectReason::SAME_NONCE), "same_nonce");
}

// ============================================================================
// Global Instance
// ============================================================================

BOOST_AUTO_TEST_CASE(global_instance) {
    // Global instance should be usable
    auto& detector = net::GetSelfConnectionDetector();

    uint64_t nonce = detector.GetLocalNonce();
    BOOST_CHECK(nonce != 0);

    // Should be the same instance
    BOOST_CHECK_EQUAL(&detector, &net::GetSelfConnectionDetector());
}

// ============================================================================
// Thread Safety (basic smoke test)
// ============================================================================

BOOST_AUTO_TEST_CASE(thread_safety_smoke_test) {
    net::SelfConnectionDetector detector;

    // Spawn threads that concurrently access the detector
    std::vector<std::thread> threads;

    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&detector, i]() {
            for (int j = 0; j < 100; ++j) {
                CService addr("192.168.1." + std::to_string(i), 2210);
                detector.AddLocalAddress(addr);
                detector.IsSelfConnection(addr);
                detector.IsLocal(static_cast<const CNetAddr&>(addr));
                detector.ShouldRejectOutbound(static_cast<const CNetAddr&>(addr));
                detector.RemoveLocalAddress(addr);

                detector.AddExternalAddress(MakeAddr("10.0.0." + std::to_string(i)),
                                           net::ExternalIPSource::PEER_REPORTED);
                detector.RecordPeerReportedAddress(MakeAddr("172.16.0." + std::to_string(i)));

                detector.RecordSeenNonce(static_cast<uint64_t>(i * 1000 + j));
                detector.HaveSeenNonce(static_cast<uint64_t>(i * 1000 + j));
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // If we got here without crashing, thread safety is working
    BOOST_CHECK(true);
}

BOOST_AUTO_TEST_SUITE_END()
