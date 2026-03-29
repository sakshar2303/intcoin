// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <net/netaddress.h>

#include <cstring>
#include <string>

// ============================================================================
// Network Address Parsing Fuzz Targets
// ============================================================================

/**
 * Fuzz CNetAddr construction from raw bytes.
 */
FUZZ_TARGET(net_addr_bytes) {
    if (fdp.RemainingBytes() < 4) return;

    try {
        uint8_t addrType = fdp.ConsumeIntegral<uint8_t>() % 5;

        net::CNetAddr addr;

        switch (addrType) {
        case 0: {
            // IPv4
            auto bytes = fdp.ConsumeBytes(4);
            std::array<uint8_t, 4> ipv4;
            std::memcpy(ipv4.data(), bytes.data(), 4);
            addr.SetIPv4(ipv4);
            break;
        }
        case 1: {
            // IPv6
            auto bytes = fdp.ConsumeBytes(16);
            std::array<uint8_t, 16> ipv6;
            std::memcpy(ipv6.data(), bytes.data(), 16);
            addr.SetIPv6(ipv6);
            break;
        }
        case 2: {
            // Tor v3
            auto bytes = fdp.ConsumeBytes(32);
            std::array<uint8_t, 32> torv3;
            std::memcpy(torv3.data(), bytes.data(), 32);
            addr.SetTorV3(torv3);
            break;
        }
        case 3: {
            // I2P
            auto bytes = fdp.ConsumeBytes(32);
            std::array<uint8_t, 32> i2p;
            std::memcpy(i2p.data(), bytes.data(), 32);
            addr.SetI2P(i2p);
            break;
        }
        case 4: {
            // Internal
            auto name = fdp.ConsumeString(64);
            addr.SetInternal(name);
            break;
        }
        }

        // All property checks should be safe
        bool isIPv4 = addr.IsIPv4();
        bool isIPv6 = addr.IsIPv6();
        bool isRoutable = addr.IsRoutable();
        bool isLocal = addr.IsLocal();
        bool isValid = addr.IsValid();
        auto network = addr.GetNetwork();
        auto addrBytes = addr.GetAddrBytes();
        std::string str = addr.ToString();

        (void)isIPv4;
        (void)isIPv6;
        (void)isRoutable;
        (void)isLocal;
        (void)isValid;
        (void)network;
        (void)addrBytes;
        (void)str;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz CNetAddr::SetFromString with random strings.
 */
FUZZ_TARGET(net_addr_from_string) {
    auto str = fdp.ConsumeString(256);
    if (str.empty()) return;

    try {
        net::CNetAddr addr;
        bool result = addr.SetFromString(str);

        if (result) {
            // If parsing succeeded, all properties should be accessible
            (void)addr.IsIPv4();
            (void)addr.IsIPv6();
            (void)addr.IsRoutable();
            (void)addr.IsValid();
            (void)addr.ToString();
            (void)addr.GetNetwork();
        }

    } catch (const std::exception&) {
        // Expected for malformed addresses
    }
}

/**
 * Fuzz CService construction and string parsing.
 */
FUZZ_TARGET(net_service_from_string) {
    auto str = fdp.ConsumeString(256);
    uint16_t defaultPort = fdp.ConsumeIntegral<uint16_t>();

    try {
        net::CService service;
        bool result = service.SetFromString(str, defaultPort);

        if (result) {
            (void)service.GetPort();
            (void)service.ToString();
            (void)service.ToStringAddrPort();
            (void)service.IsValid();
        }

    } catch (const std::exception&) {
        // Expected for malformed addresses
    }
}

/**
 * Fuzz CSubNet parsing.
 */
FUZZ_TARGET(net_subnet_from_string) {
    auto str = fdp.ConsumeString(128);

    try {
        net::CSubNet subnet;
        bool result = subnet.SetFromString(str);

        if (result) {
            (void)subnet.ToString();
            (void)subnet.IsValid();

            // Test match against random address
            auto addrStr = fdp.ConsumeString(64);
            net::CNetAddr addr;
            if (addr.SetFromString(addrStr)) {
                bool matches = subnet.Match(addr);
                (void)matches;
            }
        }

    } catch (const std::exception&) {
        // Expected for malformed subnets
    }
}

/**
 * Fuzz CService comparison and hashing.
 */
FUZZ_TARGET(net_service_compare) {
    if (fdp.RemainingBytes() < 12) return;

    try {
        // Create two services from raw data
        net::CService s1, s2;

        auto bytes1 = fdp.ConsumeBytes(4);
        std::array<uint8_t, 4> ip1;
        std::memcpy(ip1.data(), bytes1.data(), 4);
        uint16_t port1 = fdp.ConsumeIntegral<uint16_t>();
        s1 = net::CService(net::CNetAddr(ip1), port1);

        auto bytes2 = fdp.ConsumeBytes(4);
        std::array<uint8_t, 4> ip2;
        std::memcpy(ip2.data(), bytes2.data(), 4);
        uint16_t port2 = fdp.ConsumeIntegral<uint16_t>();
        s2 = net::CService(net::CNetAddr(ip2), port2);

        // Comparison operators
        bool eq = (s1 == s2);
        bool lt = (s1 < s2);
        (void)eq;
        (void)lt;

        // Hashing
        net::CServiceHash hasher;
        size_t h1 = hasher(s1);
        size_t h2 = hasher(s2);
        (void)h1;
        (void)h2;

        // Equal services must have equal hashes
        if (eq && h1 != h2) {
            std::abort();  // Hash consistency bug
        }

    } catch (const std::exception&) {
        // Unexpected for service operations
    }
}

/**
 * Fuzz legacy IPv6 format parsing (ADDRv1 compatibility).
 */
FUZZ_TARGET(net_addr_legacy_ipv6) {
    auto bytes = fdp.ConsumeBytes(16);
    if (bytes.size() < 16) return;

    try {
        std::array<uint8_t, 16> ipv6;
        std::memcpy(ipv6.data(), bytes.data(), 16);

        net::CNetAddr addr;
        addr.SetLegacyIPv6(ipv6);

        // Check detected type
        (void)addr.IsIPv4();
        (void)addr.IsIPv6();
        (void)addr.GetNetwork();
        (void)addr.IsValid();
        (void)addr.ToString();

    } catch (const std::exception&) {
        // Expected for some byte patterns
    }
}
