// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <net/addrman.h>
#include <net/netaddress.h>

#include <cstring>

// ============================================================================
// AddrMan Fuzz Targets
// ============================================================================

/**
 * Fuzz AddAddress - feed random addresses into the address manager.
 */
FUZZ_TARGET(addrman_add) {
    try {
        net::AddrManConfig config;
        net::AddrMan addrman(config);

        while (fdp.RemainingBytes() >= 16) {
            // Build a random CAddress
            auto ipBytes = fdp.ConsumeBytes(4);
            uint16_t port = fdp.ConsumeIntegral<uint16_t>();
            uint64_t services = fdp.ConsumeIntegral<uint64_t>();
            int64_t time = fdp.ConsumeIntegral<int64_t>();

            std::array<uint8_t, 4> ipv4;
            std::memcpy(ipv4.data(), ipBytes.data(), 4);

            net::CNetAddr netAddr(ipv4);
            net::CService service(netAddr, port);
            net::CAddress addr;
            static_cast<net::CService&>(addr) = service;
            addr.nServices = services;
            addr.nTime = time;

            // Build a random source address
            auto srcBytes = fdp.ConsumeBytes(4);
            std::array<uint8_t, 4> srcIpv4;
            std::memcpy(srcIpv4.data(), srcBytes.data(), 4);
            net::CNetAddr source(srcIpv4);

            int64_t penalty = fdp.ConsumeIntegralInRange<int64_t>(0, 3600);

            // Should not crash regardless of input
            addrman.AddAddress(addr, source, penalty);
        }
    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz SelectAddress - exercise address selection with random state.
 */
FUZZ_TARGET(addrman_select) {
    try {
        net::AddrManConfig config;
        net::AddrMan addrman(config);

        // Add some addresses first
        int count = fdp.ConsumeIntegralInRange<int>(0, 50);
        for (int i = 0; i < count && fdp.RemainingBytes() >= 8; ++i) {
            auto ipBytes = fdp.ConsumeBytes(4);
            uint16_t port = fdp.ConsumeIntegralInRange<uint16_t>(1024, 65535);

            std::array<uint8_t, 4> ipv4;
            std::memcpy(ipv4.data(), ipBytes.data(), 4);

            net::CNetAddr netAddr(ipv4);
            net::CService service(netAddr, port);
            net::CAddress addr;
            static_cast<net::CService&>(addr) = service;
            addr.nServices = 1;
            addr.nTime = 1700000000;

            net::CNetAddr source;
            addrman.AddAddress(addr, source);
        }

        // Select with random bias
        int bias = fdp.ConsumeIntegralInRange<int>(0, 100);
        auto selected = addrman.SelectAddress(bias);
        (void)selected;

        // Mark some as good
        if (fdp.ConsumeBool()) {
            auto good = addrman.SelectAddress(50);
            if (good) {
                addrman.Good(*good);
            }
        }

        // Try selecting again after mutations
        auto selected2 = addrman.SelectAddress(fdp.ConsumeIntegralInRange<int>(0, 100));
        (void)selected2;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz the full AddrMan lifecycle - add, select, good, attempt.
 */
FUZZ_TARGET(addrman_lifecycle) {
    try {
        net::AddrManConfig config;
        net::AddrMan addrman(config);

        while (fdp.RemainingBytes() >= 4) {
            uint8_t action = fdp.ConsumeIntegral<uint8_t>() % 5;

            switch (action) {
            case 0: {
                // Add address
                if (fdp.RemainingBytes() < 10) break;
                auto ipBytes = fdp.ConsumeBytes(4);
                uint16_t port = fdp.ConsumeIntegralInRange<uint16_t>(1, 65535);
                std::array<uint8_t, 4> ipv4;
                std::memcpy(ipv4.data(), ipBytes.data(), 4);
                net::CService service(net::CNetAddr(ipv4), port);
                net::CAddress addr;
                static_cast<net::CService&>(addr) = service;
                addr.nServices = 1;
                addr.nTime = fdp.ConsumeIntegral<int64_t>();
                net::CNetAddr source;
                addrman.AddAddress(addr, source);
                break;
            }
            case 1: {
                // Select
                int bias = fdp.ConsumeIntegralInRange<int>(0, 100);
                auto addr = addrman.SelectAddress(bias);
                (void)addr;
                break;
            }
            case 2: {
                // Good
                auto addr = addrman.SelectAddress(50);
                if (addr) {
                    addrman.Good(*addr);
                }
                break;
            }
            case 3: {
                // Attempt
                auto addr = addrman.SelectAddress(50);
                if (addr) {
                    addrman.Attempt(*addr);
                }
                break;
            }
            case 4: {
                // GetAddresses
                auto addrs = addrman.GetAddresses(fdp.ConsumeIntegralInRange<size_t>(0, 1000));
                (void)addrs;
                break;
            }
            }
        }
    } catch (const std::exception&) {
        // Expected for some inputs
    }
}
