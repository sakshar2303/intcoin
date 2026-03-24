// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_P2P_FEATURES_H
#define INTCOIN_NET_P2P_FEATURES_H

#include <blockfilter/blockfilter.h>
#include <net/netaddress.h>
#include <net/protocol.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <cstdint>
#include <string>
#include <vector>

namespace net {

// ============================================================================
// Compact Block Filter Messages (BIP 157/158)
// ============================================================================

/**
 * getcfilters - Request compact block filters.
 */
struct GetCFiltersMsg {
    uint8_t filterType{0};     // Filter type (0 = basic)
    uint32_t startHeight{0};   // Start block height
    uint256 stopHash;          // Stop block hash

    SERIALIZE_METHODS(GetCFiltersMsg, obj) {
        READWRITE(obj.filterType);
        READWRITE(obj.startHeight);
        READWRITE(obj.stopHash);
    }
};

/**
 * cfilter - Compact block filter response.
 */
struct CFilterMsg {
    uint8_t filterType{0};     // Filter type
    uint256 blockHash;         // Block hash
    std::vector<uint8_t> filterData;  // Encoded GCS filter

    SERIALIZE_METHODS(CFilterMsg, obj) {
        READWRITE(obj.filterType);
        READWRITE(obj.blockHash);
        READWRITE(obj.filterData);
    }
};

/**
 * getcfheaders - Request filter headers.
 */
struct GetCFHeadersMsg {
    uint8_t filterType{0};
    uint32_t startHeight{0};
    uint256 stopHash;

    SERIALIZE_METHODS(GetCFHeadersMsg, obj) {
        READWRITE(obj.filterType);
        READWRITE(obj.startHeight);
        READWRITE(obj.stopHash);
    }
};

/**
 * cfheaders - Filter headers response.
 */
struct CFHeadersMsg {
    uint8_t filterType{0};
    uint256 stopHash;
    uint256 previousFilterHeader;
    std::vector<uint256> filterHashes;

    SERIALIZE_METHODS(CFHeadersMsg, obj) {
        READWRITE(obj.filterType);
        READWRITE(obj.stopHash);
        READWRITE(obj.previousFilterHeader);
        READWRITE(obj.filterHashes);
    }
};

/**
 * getcfcheckpt - Request filter checkpoints.
 */
struct GetCFCheckptMsg {
    uint8_t filterType{0};
    uint256 stopHash;

    SERIALIZE_METHODS(GetCFCheckptMsg, obj) {
        READWRITE(obj.filterType);
        READWRITE(obj.stopHash);
    }
};

/**
 * cfcheckpt - Filter checkpoints response.
 */
struct CFCheckptMsg {
    uint8_t filterType{0};
    uint256 stopHash;
    std::vector<uint256> filterHeaders;  // Every 1000 blocks

    SERIALIZE_METHODS(CFCheckptMsg, obj) {
        READWRITE(obj.filterType);
        READWRITE(obj.stopHash);
        READWRITE(obj.filterHeaders);
    }
};

// ============================================================================
// Fee Filter Message (BIP 133)
// ============================================================================

/**
 * feefilter - Minimum fee rate filter.
 *
 * Tells peers not to send transactions with fee rate below this threshold.
 * Fee rate is in base units per 1000 bytes.
 */
struct FeeFilterMsg {
    int64_t minFeeRate{0};  // Minimum fee rate (base units/1000 bytes)

    SERIALIZE_METHODS(FeeFilterMsg, obj) {
        READWRITE(obj.minFeeRate);
    }
};

// ============================================================================
// Reject Message (BIP 61 - Deprecated but useful for debugging)
// ============================================================================

// Note: RejectCode enum is defined in protocol.h

/**
 * reject - Inform peer why a message was rejected.
 */
struct RejectMsg {
    std::string message;       // Type of message rejected (e.g., "tx", "block")
    uint8_t code{0};           // Rejection code
    std::string reason;        // Human-readable reason
    uint256 data;              // Optional: hash of rejected tx/block

    RejectMsg() = default;
    RejectMsg(const std::string& msg, RejectCode c, const std::string& r)
        : message(msg), code(static_cast<uint8_t>(c)), reason(r) {}
    RejectMsg(const std::string& msg, RejectCode c, const std::string& r, const uint256& h)
        : message(msg), code(static_cast<uint8_t>(c)), reason(r), data(h) {}

    SERIALIZE_METHODS(RejectMsg, obj) {
        READWRITE(obj.message);
        READWRITE(obj.code);
        READWRITE(obj.reason);
        // data is only included for tx/block rejections
        if (obj.message == "tx" || obj.message == "block") {
            READWRITE(obj.data);
        }
    }
};

// ============================================================================
// Peer Eviction Policy
// ============================================================================

/**
 * Peer eviction candidate for when we need to disconnect a peer.
 */
struct EvictionCandidate {
    uint64_t peerId;
    int64_t connectedTime;     // How long connected
    int64_t lastSendTime;      // Last message sent
    int64_t lastRecvTime;      // Last message received
    int64_t pingLatency;       // Ping latency (microseconds)
    int score;                 // Peer reputation score
    bool isInbound;
    bool isProtected;          // Protected from eviction
    bool hasRelevantServices;  // Provides useful services
    Network netGroup;          // Network type (for diversity)
};

/**
 * Eviction protection criteria.
 */
enum class EvictionProtection {
    NONE = 0,
    RECENT_BLOCK = 1,      // Recently provided block
    RECENT_TX = 2,         // Recently provided transaction
    LOW_LATENCY = 4,       // Low ping latency
    HIGH_SCORE = 8,        // High reputation score
    LONG_CONNECTION = 16,  // Long-standing connection
    NETWORK_DIVERSITY = 32 // Needed for network diversity
};

/**
 * Select a peer for eviction.
 *
 * @param candidates  List of eviction candidates
 * @return Index of peer to evict, or -1 if none should be evicted
 */
int SelectPeerForEviction(std::vector<EvictionCandidate>& candidates);

// ============================================================================
// Tor/I2P Address Utilities
// ============================================================================

/**
 * Tor v3 address format:
 * - 56 characters base32 encoded
 * - Contains: pubkey (32 bytes) + checksum (2 bytes) + version (1 byte)
 * - Suffix: .onion
 */
constexpr size_t TOR_V3_ADDR_LENGTH = 56;

/**
 * I2P address format:
 * - 52 characters base32 encoded
 * - Contains: hash of public key
 * - Suffix: .b32.i2p
 */
constexpr size_t I2P_ADDR_LENGTH = 52;

/**
 * Parse a Tor v3 address.
 *
 * @param addr  Address string (without .onion suffix)
 * @param pubkey  Output: 32-byte public key
 * @return true if valid Tor v3 address
 */
bool ParseTorV3Address(const std::string& addr, std::array<uint8_t, 32>& pubkey);

/**
 * Parse an I2P address.
 *
 * @param addr  Address string (without .b32.i2p suffix)
 * @param hash  Output: 32-byte hash
 * @return true if valid I2P address
 */
bool ParseI2PAddress(const std::string& addr, std::array<uint8_t, 32>& hash);

/**
 * Encode a Tor v3 public key to address string.
 *
 * @param pubkey  32-byte public key
 * @return Address string (without .onion suffix)
 */
std::string EncodeTorV3Address(const std::array<uint8_t, 32>& pubkey);

/**
 * Encode an I2P hash to address string.
 *
 * @param hash  32-byte hash
 * @return Address string (without .b32.i2p suffix)
 */
std::string EncodeI2PAddress(const std::array<uint8_t, 32>& hash);

// ============================================================================
// Base32 Encoding (for Tor/I2P)
// ============================================================================

/**
 * Base32 encode data (RFC 4648).
 */
std::string Base32Encode(const uint8_t* data, size_t len);

/**
 * Base32 decode data.
 *
 * @param str  Base32 string (lowercase)
 * @param out  Output buffer
 * @param maxLen  Maximum output length
 * @return Number of bytes decoded, or 0 on error
 */
size_t Base32Decode(const std::string& str, uint8_t* out, size_t maxLen);

} // namespace net

#endif // INTCOIN_NET_P2P_FEATURES_H
