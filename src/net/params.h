// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_PARAMS_H
#define INTCOIN_NET_PARAMS_H

#include <net/netaddress.h>
#include <primitives/uint256.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace net {

/**
 * Network identifiers.
 */
enum class ChainType {
    MAINNET,
    TESTNET,
    SIGNET,
    REGTEST,
};

/**
 * Network parameters for P2P connections.
 */
struct ChainParams {
    // Network identification
    ChainType chainType;
    std::string networkName;
    std::array<uint8_t, 4> pchMessageStart;  // Magic bytes

    // Ports
    uint16_t nDefaultPort;
    uint16_t nRPCPort;

    // DNS seeds
    std::vector<std::string> vSeeds;

    // Hardcoded seed nodes
    std::vector<CService> vFixedSeeds;

    // Bech32 HRP (Human Readable Part)
    std::string bech32_hrp;

    // Minimum chain work for IBD
    uint256 nMinimumChainWork;

    // Assume valid block hash
    uint256 hashAssumeValid;
};

/**
 * Get parameters for mainnet.
 */
ChainParams MainnetNetParams();

/**
 * Get parameters for testnet.
 */
ChainParams TestnetNetParams();

/**
 * Get parameters for signet.
 */
ChainParams SignetNetParams();

/**
 * Get parameters for regtest.
 */
ChainParams RegtestNetParams();

/**
 * Get parameters for a chain type.
 */
const ChainParams& GetChainParams(ChainType type);

/**
 * Get the currently selected chain type.
 */
ChainType GetSelectedChain();

/**
 * Select the active chain.
 */
void SelectChain(ChainType type);

/**
 * Get active chain parameters.
 */
const ChainParams& GetActiveChainParams();

/**
 * User agent string.
 */
std::string GetUserAgent();

/**
 * Format user agent with version info.
 */
constexpr const char* CLIENT_NAME = "INTcoin Core";
constexpr int CLIENT_VERSION_MAJOR = 1;
constexpr int CLIENT_VERSION_MINOR = 0;
constexpr int CLIENT_VERSION_REVISION = 0;

/**
 * Maximum number of outbound connections.
 */
constexpr int MAX_OUTBOUND_CONNECTIONS = 8;

/**
 * Maximum number of inbound connections.
 */
constexpr int MAX_INBOUND_CONNECTIONS = 125;

/**
 * Maximum total connections.
 */
constexpr int MAX_CONNECTIONS = MAX_OUTBOUND_CONNECTIONS + MAX_INBOUND_CONNECTIONS;

/**
 * Connection timeout (in seconds).
 */
constexpr int64_t CONNECTION_TIMEOUT = 60;

/**
 * Ping timeout (in seconds).
 */
constexpr int64_t PING_TIMEOUT = 20 * 60;  // 20 minutes

/**
 * Time between ping sends (in seconds).
 */
constexpr int64_t PING_INTERVAL = 2 * 60;  // 2 minutes

/**
 * Minimum time between addr sends (in seconds).
 */
constexpr int64_t ADDR_RELAY_INTERVAL = 30;

/**
 * Maximum addresses to accumulate before sending.
 */
constexpr size_t MAX_ADDR_TO_SEND = 1000;

/**
 * Maximum addresses to keep in memory per peer.
 */
constexpr size_t MAX_ADDR_KNOWN = 10000;

/**
 * Stale tip check interval (in seconds).
 */
constexpr int64_t STALE_CHECK_INTERVAL = 30 * 60;  // 30 minutes

/**
 * Block download timeout (in seconds per MB).
 */
constexpr int64_t BLOCK_DOWNLOAD_TIMEOUT_BASE = 60;
constexpr int64_t BLOCK_DOWNLOAD_TIMEOUT_PER_PEER = 5;

} // namespace net

#endif // INTCOIN_NET_PARAMS_H
