// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <net/protocol.h>
#include <net/netaddress.h>
#include <primitives/transaction.h>
#include <primitives/block.h>
#include <util/memory_safety.h>

#include <cstring>
#include <sstream>
#include <string_view>
#include <vector>

// ============================================================================
// P2P Message Parsing Fuzz Targets
// ============================================================================

/**
 * Fuzz message header parsing.
 */
FUZZ_TARGET(p2p_message_header) {
    auto data = fdp.ConsumeBytes(net::CMessageHeader::HEADER_SIZE);
    if (data.size() < net::CMessageHeader::HEADER_SIZE) return;

    try {
        net::CMessageHeader header;
        std::memcpy(&header, data.data(), data.size());

        // Access fields - should not crash
        std::string command(header.pchCommand,
                           strnlen(header.pchCommand, net::CMessageHeader::COMMAND_SIZE));
        uint32_t size = header.nMessageSize;
        (void)command;
        (void)size;

        // Check for known commands
        bool isVersion = (command == net::msg::VERSION);
        bool isAddr = (command == net::msg::ADDR);
        bool isTx = (command == net::msg::TX);
        bool isBlock = (command == net::msg::BLOCK);
        (void)isVersion;
        (void)isAddr;
        (void)isTx;
        (void)isBlock;

    } catch (const std::exception&) {
        // Expected for malformed headers
    }
}

/**
 * Fuzz version message payload parsing.
 */
FUZZ_TARGET(p2p_version_msg) {
    if (fdp.RemainingBytes() < 20) return;

    try {
        // Parse version message fields manually
        int32_t version = fdp.ConsumeIntegral<int32_t>();
        uint64_t services = fdp.ConsumeIntegral<uint64_t>();
        int64_t timestamp = fdp.ConsumeIntegral<int64_t>();

        // Receiver address (26 bytes: services + ip + port)
        uint64_t recvServices = fdp.ConsumeIntegral<uint64_t>();
        auto recvAddr = fdp.ConsumeBytes(16);
        uint16_t recvPort = fdp.ConsumeIntegral<uint16_t>();

        // Sender address
        uint64_t sendServices = fdp.ConsumeIntegral<uint64_t>();
        auto sendAddr = fdp.ConsumeBytes(16);
        uint16_t sendPort = fdp.ConsumeIntegral<uint16_t>();

        // Nonce
        uint64_t nonce = fdp.ConsumeIntegral<uint64_t>();

        // User agent (length-prefixed string)
        auto userAgent = fdp.ConsumeString(256);

        // Start height
        int32_t startHeight = fdp.ConsumeIntegral<int32_t>();

        // Relay flag
        bool relay = fdp.ConsumeBool();

        // Validate ranges (as a node would)
        bool validVersion = (version >= 70001 && version <= 80000);
        bool validHeight = (startHeight >= 0);
        (void)validVersion;
        (void)validHeight;
        (void)services;
        (void)timestamp;
        (void)recvServices;
        (void)recvPort;
        (void)sendServices;
        (void)sendPort;
        (void)nonce;
        (void)userAgent;
        (void)relay;

    } catch (const std::exception&) {
        // Expected for truncated data
    }
}

/**
 * Fuzz addr/addrv2 message payload.
 */
FUZZ_TARGET(p2p_addr_msg) {
    if (fdp.RemainingBytes() < 4) return;

    try {
        // Parse address count
        uint32_t count = fdp.ConsumeIntegralInRange<uint32_t>(0, 1000);

        std::vector<net::CAddress> addresses;
        for (uint32_t i = 0; i < count && fdp.RemainingBytes() >= 30; ++i) {
            net::CAddress addr;

            // Time
            addr.nTime = fdp.ConsumeIntegral<int64_t>();

            // Services
            addr.nServices = fdp.ConsumeIntegral<uint64_t>();

            // Network type for ADDRv2
            uint8_t netType = fdp.ConsumeIntegralInRange<uint8_t>(0, 6);

            if (netType == 1) {
                // IPv4
                auto bytes = fdp.ConsumeBytes(4);
                std::array<uint8_t, 4> ipv4;
                std::memcpy(ipv4.data(), bytes.data(), 4);
                static_cast<net::CNetAddr&>(addr).SetIPv4(ipv4);
            } else if (netType == 2) {
                // IPv6
                auto bytes = fdp.ConsumeBytes(16);
                std::array<uint8_t, 16> ipv6;
                std::memcpy(ipv6.data(), bytes.data(), 16);
                static_cast<net::CNetAddr&>(addr).SetIPv6(ipv6);
            } else if (netType == 3) {
                // Tor v3
                auto bytes = fdp.ConsumeBytes(32);
                std::array<uint8_t, 32> torv3;
                std::memcpy(torv3.data(), bytes.data(), 32);
                static_cast<net::CNetAddr&>(addr).SetTorV3(torv3);
            } else if (netType == 4) {
                // I2P
                auto bytes = fdp.ConsumeBytes(32);
                std::array<uint8_t, 32> i2p;
                std::memcpy(i2p.data(), bytes.data(), 32);
                static_cast<net::CNetAddr&>(addr).SetI2P(i2p);
            }

            // Port
            uint16_t port = fdp.ConsumeIntegral<uint16_t>();
            (void)port;

            addresses.push_back(addr);
        }

        // Check address properties - should not crash
        for (const auto& addr : addresses) {
            bool isIPv4 = addr.IsIPv4();
            bool isIPv6 = addr.IsIPv6();
            bool isRoutable = addr.IsRoutable();
            (void)isIPv4;
            (void)isIPv6;
            (void)isRoutable;
        }

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}

/**
 * Fuzz inv message payload.
 */
FUZZ_TARGET(p2p_inv_msg) {
    if (fdp.RemainingBytes() < 4) return;

    try {
        uint32_t count = fdp.ConsumeIntegralInRange<uint32_t>(0, 50000);

        // Limit to prevent OOM
        if (count > memory_safety::DeserializationLimits::MAX_VECTOR_SIZE) {
            return;
        }

        // Parse inventory vectors
        for (uint32_t i = 0; i < count && fdp.RemainingBytes() >= 36; ++i) {
            uint32_t type = fdp.ConsumeIntegral<uint32_t>();
            auto hashBytes = fdp.ConsumeBytes(32);

            uint256 hash;
            std::memcpy(hash.begin(), hashBytes.data(), 32);

            // Validate type
            bool isTx = (type == 1);
            bool isBlock = (type == 2);
            bool isFilteredBlock = (type == 3);
            bool isCmpctBlock = (type == 4);
            (void)isTx;
            (void)isBlock;
            (void)isFilteredBlock;
            (void)isCmpctBlock;
        }

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}

/**
 * Fuzz headers message payload.
 */
FUZZ_TARGET(p2p_headers_msg) {
    if (fdp.RemainingBytes() < 4) return;

    try {
        uint32_t count = fdp.ConsumeIntegralInRange<uint32_t>(0, 2000);

        // Protocol limits headers to 2000
        if (count > 2000) return;

        std::vector<CBlockHeader> headers;
        for (uint32_t i = 0; i < count && fdp.RemainingBytes() >= 80; ++i) {
            CBlockHeader header;
            auto data = fdp.ConsumeBytes(80);

            size_t offset = 0;
            std::memcpy(&header.nVersion, data.data() + offset, 4);
            offset += 4;
            std::memcpy(header.hashPrevBlock.begin(), data.data() + offset, 32);
            offset += 32;
            std::memcpy(header.hashMerkleRoot.begin(), data.data() + offset, 32);
            offset += 32;
            std::memcpy(&header.nTime, data.data() + offset, 4);
            offset += 4;
            std::memcpy(&header.nBits, data.data() + offset, 4);
            offset += 4;
            std::memcpy(&header.nNonce, data.data() + offset, 4);

            headers.push_back(header);
        }

        // Validate chain linkage
        for (size_t i = 1; i < headers.size(); ++i) {
            bool linked = (headers[i].hashPrevBlock == headers[i-1].GetHash());
            (void)linked;
        }

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}
