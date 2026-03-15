// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <net/netbase.h>
#include <net/net_permissions.h>
#include <net/addrdb.h>
#include <net/banman.h>
#include <net/protocol.h>

#include <filesystem>

namespace fs = std::filesystem;

// ============================================================================
// NetBase Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(netbase_tests)

// ----------------------------------------------------------------------------
// Connection Direction Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(connection_direction_operators) {
    using net::ConnectionDirection;

    // Test bitwise OR assignment
    ConnectionDirection dir = ConnectionDirection::None;
    dir |= ConnectionDirection::In;
    BOOST_CHECK(dir & ConnectionDirection::In);
    BOOST_CHECK(!(dir & ConnectionDirection::Out));

    dir |= ConnectionDirection::Out;
    BOOST_CHECK(dir & ConnectionDirection::In);
    BOOST_CHECK(dir & ConnectionDirection::Out);

    // Test Both
    ConnectionDirection both = ConnectionDirection::Both;
    BOOST_CHECK(both & ConnectionDirection::In);
    BOOST_CHECK(both & ConnectionDirection::Out);
}

// ----------------------------------------------------------------------------
// DNS Lookup Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(lookup_host_numeric) {
    // Test numeric IPv4
    auto result = net::LookupHost("127.0.0.1", 1, false);
    BOOST_REQUIRE(!result.empty());
    BOOST_CHECK(result[0].IsIPv4());
    BOOST_CHECK_EQUAL(result[0].ToString(), "127.0.0.1");

    // Test single result version
    auto single = net::LookupHost("192.168.1.1", false);
    BOOST_REQUIRE(single.has_value());
    BOOST_CHECK_EQUAL(single->ToString(), "192.168.1.1");
}

BOOST_AUTO_TEST_CASE(lookup_host_ipv6) {
    // Test numeric IPv6 with brackets
    auto result = net::LookupHost("[::1]", 1, false);
    BOOST_REQUIRE(!result.empty());
    BOOST_CHECK(result[0].IsIPv6());
    // Check that it's loopback (format may vary)
    BOOST_CHECK(result[0].IsLocal());

    // Without brackets
    auto result2 = net::LookupHost("::1", 1, false);
    BOOST_REQUIRE(!result2.empty());
    BOOST_CHECK(result2[0].IsLocal());
}

BOOST_AUTO_TEST_CASE(lookup_service_with_port) {
    auto result = net::Lookup("192.168.1.1:8080", 2210, false);
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetPort(), 8080);
    BOOST_CHECK(result->IsIPv4());

    // With default port
    auto result2 = net::Lookup("192.168.1.1", 2210, false);
    BOOST_REQUIRE(result2.has_value());
    BOOST_CHECK_EQUAL(result2->GetPort(), 2210);
}

BOOST_AUTO_TEST_CASE(lookup_numeric_fallback) {
    auto result = net::LookupNumeric("10.0.0.1:1234");
    BOOST_CHECK(result.IsValid());
    BOOST_CHECK_EQUAL(result.GetPort(), 1234);

    // Invalid address returns empty service
    auto invalid = net::LookupNumeric("notanip:1234");
    BOOST_CHECK(!invalid.IsValid());
}

// ----------------------------------------------------------------------------
// Split Host Port Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(split_host_port_basic) {
    uint16_t port = 2210;
    std::string host;

    // host:port format
    net::SplitHostPort("example.com:8080", port, host);
    BOOST_CHECK_EQUAL(host, "example.com");
    BOOST_CHECK_EQUAL(port, 8080);

    // Just host (no port)
    port = 2210;
    net::SplitHostPort("example.com", port, host);
    BOOST_CHECK_EQUAL(host, "example.com");
    BOOST_CHECK_EQUAL(port, 2210);  // Unchanged
}

BOOST_AUTO_TEST_CASE(split_host_port_ipv6) {
    uint16_t port = 2210;
    std::string host;

    // [IPv6]:port format
    net::SplitHostPort("[2001:db8::1]:8333", port, host);
    BOOST_CHECK_EQUAL(host, "2001:db8::1");
    BOOST_CHECK_EQUAL(port, 8333);

    // [IPv6] without port
    port = 2210;
    net::SplitHostPort("[::1]", port, host);
    BOOST_CHECK_EQUAL(host, "::1");
    BOOST_CHECK_EQUAL(port, 2210);  // Unchanged
}

// ----------------------------------------------------------------------------
// Bad Port Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(bad_ports) {
    // Common bad ports
    BOOST_CHECK(net::IsBadPort(22));   // SSH
    BOOST_CHECK(net::IsBadPort(25));   // SMTP
    BOOST_CHECK(net::IsBadPort(53));   // DNS
    BOOST_CHECK(net::IsBadPort(6667)); // IRC

    // Good ports (HTTP/HTTPS are not blocked - legitimate services)
    BOOST_CHECK(!net::IsBadPort(80));    // HTTP - allowed
    BOOST_CHECK(!net::IsBadPort(443));   // HTTPS - allowed
    BOOST_CHECK(!net::IsBadPort(2210));  // INTcoin
    BOOST_CHECK(!net::IsBadPort(8333));  // Typical cryptocurrency port
    BOOST_CHECK(!net::IsBadPort(9999));
}

// ----------------------------------------------------------------------------
// Network Name Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(parse_network_string) {
    BOOST_CHECK(net::ParseNetworkString("ipv4") == net::Network::IPV4);
    BOOST_CHECK(net::ParseNetworkString("IPV4") == net::Network::IPV4);
    BOOST_CHECK(net::ParseNetworkString("ipv6") == net::Network::IPV6);
    BOOST_CHECK(net::ParseNetworkString("onion") == net::Network::ONION);
    BOOST_CHECK(net::ParseNetworkString("tor") == net::Network::ONION);
    BOOST_CHECK(net::ParseNetworkString("i2p") == net::Network::I2P);
    BOOST_CHECK(net::ParseNetworkString("cjdns") == net::Network::CJDNS);
    BOOST_CHECK(net::ParseNetworkString("unknown") == net::Network::UNROUTABLE);
}

BOOST_AUTO_TEST_CASE(get_network_name) {
    BOOST_CHECK_EQUAL(net::GetNetworkName(net::Network::IPV4), "ipv4");
    BOOST_CHECK_EQUAL(net::GetNetworkName(net::Network::IPV6), "ipv6");
    BOOST_CHECK_EQUAL(net::GetNetworkName(net::Network::ONION), "onion");
    BOOST_CHECK_EQUAL(net::GetNetworkName(net::Network::I2P), "i2p");
    BOOST_CHECK_EQUAL(net::GetNetworkName(net::Network::CJDNS), "cjdns");
    BOOST_CHECK_EQUAL(net::GetNetworkName(net::Network::INTERNAL), "internal");
}

BOOST_AUTO_TEST_CASE(get_network_names) {
    auto names = net::GetNetworkNames(false);
    BOOST_CHECK_EQUAL(names.size(), 5);  // ipv4, ipv6, onion, i2p, cjdns

    auto namesWithUnroutable = net::GetNetworkNames(true);
    BOOST_CHECK_EQUAL(namesWithUnroutable.size(), 6);
}

// ----------------------------------------------------------------------------
// Reachable Networks Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(reachable_nets_default) {
    net::ReachableNets nets;

    // All networks reachable by default
    BOOST_CHECK(nets.Contains(net::Network::IPV4));
    BOOST_CHECK(nets.Contains(net::Network::IPV6));
    BOOST_CHECK(nets.Contains(net::Network::ONION));
    BOOST_CHECK(nets.Contains(net::Network::I2P));
    BOOST_CHECK(nets.Contains(net::Network::CJDNS));
}

BOOST_AUTO_TEST_CASE(reachable_nets_remove) {
    net::ReachableNets nets;

    nets.Remove(net::Network::ONION);
    BOOST_CHECK(!nets.Contains(net::Network::ONION));
    BOOST_CHECK(nets.Contains(net::Network::IPV4));
}

BOOST_AUTO_TEST_CASE(reachable_nets_remove_all) {
    net::ReachableNets nets;

    nets.RemoveAll();
    BOOST_CHECK(!nets.Contains(net::Network::IPV4));
    BOOST_CHECK(!nets.Contains(net::Network::IPV6));

    auto all = nets.All();
    BOOST_CHECK(all.empty());
}

BOOST_AUTO_TEST_CASE(reachable_nets_reset) {
    net::ReachableNets nets;

    nets.RemoveAll();
    BOOST_CHECK(!nets.Contains(net::Network::IPV4));

    nets.Reset();
    BOOST_CHECK(nets.Contains(net::Network::IPV4));
    BOOST_CHECK(nets.Contains(net::Network::IPV6));
}

BOOST_AUTO_TEST_CASE(reachable_nets_add) {
    net::ReachableNets nets;

    nets.RemoveAll();
    nets.Add(net::Network::IPV4);

    BOOST_CHECK(nets.Contains(net::Network::IPV4));
    BOOST_CHECK(!nets.Contains(net::Network::IPV6));
}

// ----------------------------------------------------------------------------
// Utility Function Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(contains_no_nul) {
    BOOST_CHECK(net::ContainsNoNUL("hello"));
    BOOST_CHECK(net::ContainsNoNUL(""));

    std::string withNul = "hel\0lo";
    withNul.resize(6);  // Ensure the NUL is included
    BOOST_CHECK(!net::ContainsNoNUL(withNul));
}

BOOST_AUTO_TEST_CASE(to_lower) {
    BOOST_CHECK_EQUAL(net::ToLower("HELLO"), "hello");
    BOOST_CHECK_EQUAL(net::ToLower("Hello World"), "hello world");
    BOOST_CHECK_EQUAL(net::ToLower("already lower"), "already lower");
    BOOST_CHECK_EQUAL(net::ToLower("MiXeD123"), "mixed123");
}

// ----------------------------------------------------------------------------
// Proxy Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(proxy_construction) {
    // Default constructor
    net::Proxy proxy;
    BOOST_CHECK(!proxy.IsValid());

    // TCP proxy
    net::CService service("127.0.0.1", 9050);
    net::Proxy tcpProxy(service);
    BOOST_CHECK(tcpProxy.IsValid());
    BOOST_CHECK(!tcpProxy.m_is_unix_socket);
    BOOST_CHECK_EQUAL(tcpProxy.GetFamily(), AF_INET);

    // TCP proxy with Tor stream isolation
    net::Proxy torProxy(service, true);
    BOOST_CHECK(torProxy.m_tor_stream_isolation);
}

BOOST_AUTO_TEST_CASE(proxy_to_string) {
    net::CService service("127.0.0.1", 9050);
    net::Proxy proxy(service);
    BOOST_CHECK_EQUAL(proxy.ToString(), "127.0.0.1:9050");
}

// ----------------------------------------------------------------------------
// Proxy Management Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(proxy_set_get) {
    net::CService service("127.0.0.1", 9050);
    net::Proxy proxy(service);

    // Set proxy for IPV4
    BOOST_CHECK(net::SetProxy(net::Network::IPV4, proxy));

    // Get proxy
    net::Proxy retrieved;
    BOOST_CHECK(net::GetProxy(net::Network::IPV4, retrieved));
    BOOST_CHECK_EQUAL(retrieved.ToString(), "127.0.0.1:9050");

    // Network without proxy
    net::Proxy notSet;
    BOOST_CHECK(!net::GetProxy(net::Network::I2P, notSet));
}

BOOST_AUTO_TEST_CASE(name_proxy) {
    net::CService service("127.0.0.1", 9050);
    net::Proxy proxy(service);

    BOOST_CHECK(!net::HaveNameProxy());

    BOOST_CHECK(net::SetNameProxy(proxy));
    BOOST_CHECK(net::HaveNameProxy());

    net::Proxy retrieved;
    BOOST_CHECK(net::GetNameProxy(retrieved));
    BOOST_CHECK_EQUAL(retrieved.ToString(), "127.0.0.1:9050");
}

BOOST_AUTO_TEST_SUITE_END()  // netbase_tests


// ============================================================================
// Net Permissions Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(net_permissions_tests)

BOOST_AUTO_TEST_CASE(permission_flags_basic) {
    using net::NetPermissionFlags;
    using net::NetPermissions;

    // None has no flags
    BOOST_CHECK(!NetPermissions::HasFlag(NetPermissionFlags::None, NetPermissionFlags::BloomFilter));

    // Single flag
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::BloomFilter, NetPermissionFlags::BloomFilter));
    BOOST_CHECK(!NetPermissions::HasFlag(NetPermissionFlags::BloomFilter, NetPermissionFlags::Relay));

    // Combined flags
    NetPermissionFlags flags = NetPermissionFlags::None;
    NetPermissions::AddFlag(flags, NetPermissionFlags::BloomFilter);
    NetPermissions::AddFlag(flags, NetPermissionFlags::Relay);

    BOOST_CHECK(NetPermissions::HasFlag(flags, NetPermissionFlags::BloomFilter));
    BOOST_CHECK(NetPermissions::HasFlag(flags, NetPermissionFlags::Relay));
    BOOST_CHECK(!NetPermissions::HasFlag(flags, NetPermissionFlags::NoBan));
}

BOOST_AUTO_TEST_CASE(permission_flags_implies) {
    using net::NetPermissionFlags;
    using net::NetPermissions;

    // ForceRelay implies Relay
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::ForceRelay, NetPermissionFlags::Relay));

    // NoBan implies Download
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::NoBan, NetPermissionFlags::Download));
}

BOOST_AUTO_TEST_CASE(permission_flags_all) {
    using net::NetPermissionFlags;
    using net::NetPermissions;

    // All includes all permission types
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::BloomFilter));
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::Relay));
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::ForceRelay));
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::NoBan));
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::Mempool));
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::Download));
    BOOST_CHECK(NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::Addr));

    // But not Implicit
    BOOST_CHECK(!NetPermissions::HasFlag(NetPermissionFlags::All, NetPermissionFlags::Implicit));
}

BOOST_AUTO_TEST_CASE(permission_flags_clear) {
    using net::NetPermissionFlags;
    using net::NetPermissions;

    NetPermissionFlags flags = NetPermissionFlags::Implicit | NetPermissionFlags::BloomFilter;
    BOOST_CHECK(NetPermissions::HasFlag(flags, NetPermissionFlags::Implicit));

    NetPermissions::ClearFlag(flags, NetPermissionFlags::Implicit);
    BOOST_CHECK(!NetPermissions::HasFlag(flags, NetPermissionFlags::Implicit));
    BOOST_CHECK(NetPermissions::HasFlag(flags, NetPermissionFlags::BloomFilter));
}

BOOST_AUTO_TEST_CASE(permission_to_strings) {
    using net::NetPermissionFlags;
    using net::NetPermissions;

    auto strings = NetPermissions::ToStrings(NetPermissionFlags::BloomFilter | NetPermissionFlags::Relay);
    BOOST_CHECK_EQUAL(strings.size(), 2);

    // Check that expected strings are present
    bool hasBloom = false, hasRelay = false;
    for (const auto& s : strings) {
        if (s == "bloomfilter") hasBloom = true;
        if (s == "relay") hasRelay = true;
    }
    BOOST_CHECK(hasBloom);
    BOOST_CHECK(hasRelay);
}

BOOST_AUTO_TEST_CASE(whitebind_parse_with_permissions) {
    net::NetWhitebindPermissions result;
    std::string error;

    // Parse with explicit permissions
    BOOST_CHECK(net::NetWhitebindPermissions::TryParse("bloomfilter,relay@127.0.0.1:2210", result, error));
    BOOST_CHECK(net::NetPermissions::HasFlag(result.m_flags, net::NetPermissionFlags::BloomFilter));
    BOOST_CHECK(net::NetPermissions::HasFlag(result.m_flags, net::NetPermissionFlags::Relay));
    BOOST_CHECK_EQUAL(result.m_service.GetPort(), 2210);
}

BOOST_AUTO_TEST_CASE(whitebind_parse_implicit) {
    net::NetWhitebindPermissions result;
    std::string error;

    // Parse without permissions (implicit)
    BOOST_CHECK(net::NetWhitebindPermissions::TryParse("127.0.0.1:2210", result, error));
    BOOST_CHECK(net::NetPermissions::HasFlag(result.m_flags, net::NetPermissionFlags::Implicit));
    BOOST_CHECK_EQUAL(result.m_service.GetPort(), 2210);
}

BOOST_AUTO_TEST_CASE(whitebind_parse_no_port_fails) {
    net::NetWhitebindPermissions result;
    std::string error;

    // Should fail without port
    BOOST_CHECK(!net::NetWhitebindPermissions::TryParse("127.0.0.1", result, error));
    BOOST_CHECK(!error.empty());
}

BOOST_AUTO_TEST_CASE(whitelist_parse_subnet) {
    net::NetWhitelistPermissions result;
    net::ConnectionDirection direction;
    std::string error;

    // Parse subnet
    BOOST_CHECK(net::NetWhitelistPermissions::TryParse("noban@192.168.0.0/16", result, direction, error));
    BOOST_CHECK(net::NetPermissions::HasFlag(result.m_flags, net::NetPermissionFlags::NoBan));
    BOOST_CHECK(result.m_subnet.IsValid());
}

BOOST_AUTO_TEST_CASE(whitelist_parse_single_ip) {
    net::NetWhitelistPermissions result;
    net::ConnectionDirection direction;
    std::string error;

    // Parse single IP (becomes /32 subnet)
    BOOST_CHECK(net::NetWhitelistPermissions::TryParse("relay@192.168.1.1", result, direction, error));
    BOOST_CHECK(net::NetPermissions::HasFlag(result.m_flags, net::NetPermissionFlags::Relay));
}

BOOST_AUTO_TEST_CASE(whitelist_parse_direction) {
    net::NetWhitelistPermissions result;
    net::ConnectionDirection direction;
    std::string error;

    // Outbound connections
    BOOST_CHECK(net::NetWhitelistPermissions::TryParse("out,relay@192.168.1.0/24", result, direction, error));
    BOOST_CHECK(direction == net::ConnectionDirection::Out);

    // Both directions
    BOOST_CHECK(net::NetWhitelistPermissions::TryParse("in,out,noban@10.0.0.0/8", result, direction, error));
    BOOST_CHECK(direction == net::ConnectionDirection::Both);

    // Default is inbound
    BOOST_CHECK(net::NetWhitelistPermissions::TryParse("relay@192.168.1.0/24", result, direction, error));
    BOOST_CHECK(direction == net::ConnectionDirection::In);
}

BOOST_AUTO_TEST_CASE(whitelist_parse_all_permissions) {
    net::NetWhitelistPermissions result;
    net::ConnectionDirection direction;
    std::string error;

    BOOST_CHECK(net::NetWhitelistPermissions::TryParse("all@10.0.0.0/8", result, direction, error));
    BOOST_CHECK(net::NetPermissions::HasFlag(result.m_flags, net::NetPermissionFlags::All));
}

BOOST_AUTO_TEST_CASE(permissions_doc_not_empty) {
    BOOST_CHECK(!net::NET_PERMISSIONS_DOC.empty());
    BOOST_CHECK_GE(net::NET_PERMISSIONS_DOC.size(), 5);
}

BOOST_AUTO_TEST_SUITE_END()  // net_permissions_tests


// ============================================================================
// Address Database Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(addrdb_tests)

struct AddrDbTestFixture {
    fs::path testDir;

    AddrDbTestFixture() {
        testDir = fs::temp_directory_path() / "intcoin_addrdb_test";
        fs::create_directories(testDir);
    }

    ~AddrDbTestFixture() {
        std::error_code ec;
        fs::remove_all(testDir, ec);
    }
};

BOOST_FIXTURE_TEST_CASE(bandb_write_read, AddrDbTestFixture) {
    fs::path banPath = testDir / "banlist";
    net::CBanDB bandb(banPath);

    // Create some ban entries
    net::banmap_t bans;
    net::CSubNet subnet1;
    subnet1.SetFromString("192.168.1.0/24");
    net::BanEntry entry1;
    entry1.nCreateTime = 1000000;
    entry1.nBanUntil = 2000000;
    entry1.banReason = net::BanReason::MANUAL;
    bans[subnet1] = entry1;

    net::CSubNet subnet2;
    subnet2.SetFromString("10.0.0.1/32");
    net::BanEntry entry2;
    entry2.nCreateTime = 1500000;
    entry2.nBanUntil = 0;  // Permanent ban
    entry2.banReason = net::BanReason::NODE_MISBEHAVING;
    bans[subnet2] = entry2;

    // Write
    BOOST_CHECK(bandb.Write(bans));

    // Read back
    net::banmap_t loadedBans;
    BOOST_CHECK(bandb.Read(loadedBans));
    BOOST_CHECK_EQUAL(loadedBans.size(), 2);

    // Verify entries
    BOOST_CHECK(loadedBans.count(subnet1) > 0);
    BOOST_CHECK_EQUAL(loadedBans[subnet1].nBanUntil, 2000000);

    BOOST_CHECK(loadedBans.count(subnet2) > 0);
    BOOST_CHECK_EQUAL(loadedBans[subnet2].nBanUntil, 0);  // Permanent
}

BOOST_FIXTURE_TEST_CASE(bandb_missing_file, AddrDbTestFixture) {
    fs::path banPath = testDir / "nonexistent";
    net::CBanDB bandb(banPath);

    net::banmap_t bans;
    BOOST_CHECK(!bandb.Read(bans));
}

BOOST_FIXTURE_TEST_CASE(anchors_roundtrip, AddrDbTestFixture) {
    fs::path anchorsPath = testDir / "anchors.dat";

    // Create anchor addresses
    std::vector<net::CAddress> anchors;
    anchors.emplace_back(net::CAddress(net::CService("192.168.1.1", 2210), static_cast<uint64_t>(net::NODE_NETWORK)));
    anchors.emplace_back(net::CAddress(net::CService("10.0.0.1", 2210), static_cast<uint64_t>(net::NODE_NETWORK)));

    // Write
    net::DumpAnchors(anchorsPath, anchors);
    BOOST_CHECK(fs::exists(anchorsPath));

    // Read (file is deleted after reading)
    auto loaded = net::ReadAnchors(anchorsPath);
    BOOST_CHECK(!fs::exists(anchorsPath));  // File should be deleted
    BOOST_CHECK_EQUAL(loaded.size(), anchors.size());
}

BOOST_FIXTURE_TEST_CASE(anchors_missing_file, AddrDbTestFixture) {
    fs::path anchorsPath = testDir / "nonexistent_anchors.dat";

    auto loaded = net::ReadAnchors(anchorsPath);
    BOOST_CHECK(loaded.empty());
}

BOOST_AUTO_TEST_CASE(addrdb_format_version) {
    BOOST_CHECK_EQUAL(net::ADDRDB_FORMAT_VERSION, 1);
    BOOST_CHECK_GT(net::MAX_ADDRDB_SIZE, 0);
}

BOOST_AUTO_TEST_SUITE_END()  // addrdb_tests
