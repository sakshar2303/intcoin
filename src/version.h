// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_VERSION_H
#define INTCOIN_VERSION_H

/**
 * @file version.h
 * @brief Centralized version definitions for INTcoin Core
 *
 * This file is the single source of truth for all version numbers.
 * Update versions here rather than in individual component files.
 *
 * Version Naming Convention:
 * - Software versions use semantic versioning: MAJOR.MINOR.REVISION
 * - Protocol versions are integers incremented for breaking changes
 * - Database versions are incremented for format changes requiring migration
 */

#include <cstdint>
#include <string>

namespace version {

// =============================================================================
// SOFTWARE VERSION
// =============================================================================
// Semantic versioning: MAJOR.MINOR.REVISION
// - MAJOR: Incompatible API/consensus changes
// - MINOR: New features, backwards compatible
// - REVISION: Bug fixes, backwards compatible

constexpr int MAJOR = 1;
constexpr int MINOR = 0;
constexpr int REVISION = 0;

// Build metadata (optional, for CI/release tracking)
constexpr int BUILD = 0;

// Version as a single integer for comparison: MAJOR*10000 + MINOR*100 + REVISION
constexpr int VERSION_NUM = MAJOR * 10000 + MINOR * 100 + REVISION;

// Client identification
constexpr const char* CLIENT_NAME = "INTcoin Core";

// Version strings (computed at compile time where possible)
inline std::string GetVersionString() {
    return std::to_string(MAJOR) + "." +
           std::to_string(MINOR) + "." +
           std::to_string(REVISION);
}

inline std::string GetFullVersionString() {
    std::string ver = GetVersionString();
    if (BUILD > 0) {
        ver += "." + std::to_string(BUILD);
    }
    return ver;
}

inline std::string GetUserAgent() {
    return "/" + std::string(CLIENT_NAME) + ":" + GetVersionString() + "/";
}

// =============================================================================
// PROTOCOL VERSION
// =============================================================================
// P2P network protocol version history:
// - 70001: Initial INTcoin protocol
// - 70002: Post-quantum handshake (Kyber1024 + ChaCha20-Poly1305)
// - 70003: Compact blocks support

constexpr int32_t PROTOCOL_VERSION = 70003;

// Minimum protocol version we will connect to
constexpr int32_t MIN_PEER_PROTO_VERSION = 70001;

// Version that introduced post-quantum handshake (mandatory)
constexpr int32_t PQ_HANDSHAKE_VERSION = 70002;

// Version that introduced compact blocks
constexpr int32_t COMPACT_BLOCKS_VERSION = 70003;

// =============================================================================
// DATABASE FORMAT VERSIONS
// =============================================================================
// Increment these when making incompatible changes to storage formats.
// The node will refuse to start if it encounters a newer format version.

// Main blockchain database (blocks, chainstate)
constexpr uint32_t DB_FORMAT_VERSION = 1;

// Wallet database format
constexpr uint32_t WALLET_DB_VERSION = 1;
constexpr uint32_t WALLET_DB_MIN_VERSION = 1;

// Address database (peers.dat)
constexpr uint32_t ADDRDB_FORMAT_VERSION = 1;

// UTXO snapshot format
constexpr uint32_t UTXO_SNAPSHOT_VERSION = 2;

// =============================================================================
// TRANSACTION/BLOCK VERSIONS
// =============================================================================
// These are consensus-critical and rarely change

constexpr int32_t TX_CURRENT_VERSION = 2;
constexpr int32_t TX_MIN_VERSION = 1;

// =============================================================================
// FORMAT STRING VERSIONS
// =============================================================================
// Version strings for serialization formats

constexpr const char* BSMS_VERSION_STRING = "BSMS 1.0";
constexpr const char* TLR_VERSION_STRING = "TLR 1.0";
constexpr uint32_t PST_FORMAT_VERSION = 0;

// =============================================================================
// EXTERNAL PROTOCOL VERSIONS
// =============================================================================
// Versions for external protocols we implement

// PCP (Port Control Protocol) - RFC 6887
constexpr uint8_t PCP_PROTOCOL_VERSION = 2;

// NAT-PMP (NAT Port Mapping Protocol) - RFC 6886
constexpr uint8_t NATPMP_PROTOCOL_VERSION = 0;

// I2P SAM protocol
constexpr const char* I2P_SAM_VERSION_MIN = "3.1";
constexpr const char* I2P_SAM_VERSION_MAX = "3.1";

// Compact blocks
constexpr uint64_t CMPCTBLOCK_VERSION = 1;

// =============================================================================
// HELPER FUNCTIONS
// =============================================================================

// Check if a peer's protocol version is compatible
inline bool IsProtocolVersionCompatible(int32_t peerVersion) {
    return peerVersion >= MIN_PEER_PROTO_VERSION;
}

// Check if peer supports post-quantum handshake
inline bool SupportsPQHandshake(int32_t peerVersion) {
    return peerVersion >= PQ_HANDSHAKE_VERSION;
}

// Check if peer supports compact blocks
inline bool SupportsCompactBlocks(int32_t peerVersion) {
    return peerVersion >= COMPACT_BLOCKS_VERSION;
}

// Check database version compatibility
inline bool IsDatabaseVersionCompatible(uint32_t version) {
    return version <= DB_FORMAT_VERSION;
}

inline bool IsWalletVersionCompatible(uint32_t version) {
    return version >= WALLET_DB_MIN_VERSION && version <= WALLET_DB_VERSION;
}

} // namespace version

// =============================================================================
// BACKWARD COMPATIBILITY ALIASES
// =============================================================================
// These aliases maintain compatibility with existing code.
// New code should use the version:: namespace directly.

// Client version (for net/params.h compatibility)
constexpr int CLIENT_VERSION_MAJOR = version::MAJOR;
constexpr int CLIENT_VERSION_MINOR = version::MINOR;
constexpr int CLIENT_VERSION_REVISION = version::REVISION;

#endif // INTCOIN_VERSION_H
