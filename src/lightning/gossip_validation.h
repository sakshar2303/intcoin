// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_GOSSIP_VALIDATION_H
#define INTCOIN_LIGHTNING_GOSSIP_VALIDATION_H

#include <lightning/router.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <cstdint>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace lightning {

/**
 * Gossip message validation result.
 */
enum class GossipValidationResult {
    VALID,
    INVALID_SIGNATURE,
    INVALID_CHAIN_HASH,
    INVALID_TIMESTAMP,
    DUPLICATE_MESSAGE,
    INVALID_FORMAT,
    UNKNOWN_CHANNEL,
    STALE_UPDATE
};

/**
 * Convert validation result to string.
 */
const char* GossipValidationResultToString(GossipValidationResult result);

/**
 * Parsed channel announcement message (BOLT #7).
 */
struct ParsedChannelAnnouncement {
    std::vector<uint8_t> node_signature_1;   // Dilithium5 signature from node1
    std::vector<uint8_t> node_signature_2;   // Dilithium5 signature from node2
    std::vector<uint8_t> bitcoin_signature_1; // Dilithium5 signature for bitcoin key 1
    std::vector<uint8_t> bitcoin_signature_2; // Dilithium5 signature for bitcoin key 2
    uint64_t features{0};
    uint256 chain_hash;
    ShortChannelId short_channel_id;
    wallet::CPubKey node_id_1;
    wallet::CPubKey node_id_2;
    wallet::CPubKey bitcoin_key_1;
    wallet::CPubKey bitcoin_key_2;

    /**
     * Get the message hash for signature verification.
     */
    uint256 GetSignatureHash() const;

    /**
     * Convert to ChannelInfo structure.
     */
    ChannelInfo ToChannelInfo() const;
};

/**
 * Parsed node announcement message (BOLT #7).
 */
struct ParsedNodeAnnouncement {
    std::vector<uint8_t> signature;
    uint64_t features{0};
    uint32_t timestamp{0};
    wallet::CPubKey node_id;
    std::array<uint8_t, 3> rgb_color{};
    std::array<uint8_t, 32> alias{};
    std::vector<uint8_t> addresses;

    /**
     * Get the message hash for signature verification.
     */
    uint256 GetSignatureHash() const;

    /**
     * Convert to NodeInfo structure.
     */
    NodeInfo ToNodeInfo() const;

    /**
     * Get alias as string.
     */
    std::string GetAliasString() const;
};

/**
 * Parsed channel update message (BOLT #7).
 */
struct ParsedChannelUpdate {
    std::vector<uint8_t> signature;
    uint256 chain_hash;
    ShortChannelId short_channel_id;
    uint32_t timestamp{0};
    uint8_t message_flags{0};
    uint8_t channel_flags{0};
    uint16_t cltv_expiry_delta{0};
    CAmount htlc_minimum_mint{0};
    uint32_t fee_base_mint{0};
    uint32_t fee_proportional_millionths{0};
    CAmount htlc_maximum_mint{0};

    /**
     * Get the message hash for signature verification.
     */
    uint256 GetSignatureHash() const;

    /**
     * Convert to ChannelPolicy structure.
     */
    ChannelPolicy ToChannelPolicy() const;

    /**
     * Check if this is for the direction from node1 to node2.
     */
    bool IsNode1ToNode2() const { return (channel_flags & 0x01) == 0; }

    /**
     * Check if the channel is disabled.
     */
    bool IsDisabled() const { return (channel_flags & 0x02) != 0; }
};

/**
 * Gossip message validator.
 *
 * Validates gossip messages per BOLT #7 requirements:
 * - Signature verification
 * - Chain hash validation
 * - Timestamp reasonableness
 * - Duplicate detection
 */
class GossipValidator {
public:
    /**
     * Configuration for gossip validation.
     */
    struct Config {
        uint256 chain_hash;                   // Expected chain hash
        uint32_t max_timestamp_future{3600};  // Max seconds in future (1 hour)
        size_t seen_cache_size{100000};       // Size of seen message cache
        bool require_channel_utxo{true};      // Require UTXO verification
    };

    explicit GossipValidator(const Config& config);

    /**
     * Parse and validate a channel announcement.
     *
     * @param payload Raw message payload
     * @param out Parsed announcement (if valid)
     * @return Validation result
     */
    GossipValidationResult ValidateChannelAnnouncement(
        const std::vector<uint8_t>& payload,
        ParsedChannelAnnouncement& out);

    /**
     * Parse and validate a node announcement.
     *
     * @param payload Raw message payload
     * @param out Parsed announcement (if valid)
     * @return Validation result
     */
    GossipValidationResult ValidateNodeAnnouncement(
        const std::vector<uint8_t>& payload,
        ParsedNodeAnnouncement& out);

    /**
     * Parse and validate a channel update.
     *
     * @param payload Raw message payload
     * @param out Parsed update (if valid)
     * @return Validation result
     */
    GossipValidationResult ValidateChannelUpdate(
        const std::vector<uint8_t>& payload,
        ParsedChannelUpdate& out);

    /**
     * Check if a message has been seen before.
     */
    bool HasSeen(const uint256& msg_hash) const;

    /**
     * Mark a message as seen.
     */
    void MarkSeen(const uint256& msg_hash);

    /**
     * Clear the seen cache.
     */
    void ClearSeenCache();

    /**
     * Get statistics.
     */
    struct Stats {
        size_t announcements_validated{0};
        size_t updates_validated{0};
        size_t nodes_validated{0};
        size_t rejected_signature{0};
        size_t rejected_duplicate{0};
        size_t rejected_stale{0};
    };
    Stats GetStats() const { return m_stats; }

private:
    Config m_config;
    mutable Stats m_stats;

    // LRU cache for seen messages
    mutable std::list<uint256> m_seen_order;
    mutable std::unordered_set<uint256, std::hash<uint256>> m_seen_set;
    mutable std::mutex m_seen_mutex;

    /**
     * Verify a Dilithium5 signature.
     */
    bool VerifySignature(const wallet::CPubKey& pubkey,
                         const uint256& hash,
                         const std::vector<uint8_t>& signature) const;

    /**
     * Check if timestamp is reasonable.
     */
    bool IsTimestampReasonable(uint32_t timestamp) const;
};

/**
 * Serialize a channel announcement for broadcasting.
 *
 * @param info Channel info
 * @param node_key_1 Private key for node 1 signature
 * @param node_key_2 Private key for node 2 signature (for our channel)
 * @param bitcoin_key_1 Private key for bitcoin key 1
 * @param bitcoin_key_2 Private key for bitcoin key 2
 * @param chain_hash Network chain hash
 * @return Serialized message or empty on error
 */
std::vector<uint8_t> SerializeChannelAnnouncement(
    const ChannelInfo& info,
    const wallet::CKey& node_key_1,
    const wallet::CKey& node_key_2,
    const wallet::CKey& bitcoin_key_1,
    const wallet::CKey& bitcoin_key_2,
    const uint256& chain_hash);

/**
 * Serialize a channel update for broadcasting.
 *
 * @param policy Channel policy
 * @param chain_hash Network chain hash
 * @param direction 0 = node1->node2, 1 = node2->node1
 * @param disabled Whether channel is disabled
 * @param node_key Private key for signing
 * @return Serialized message or empty on error
 */
std::vector<uint8_t> SerializeChannelUpdate(
    const ChannelPolicy& policy,
    const uint256& chain_hash,
    uint8_t direction,
    bool disabled,
    const wallet::CKey& node_key);

/**
 * Serialize a node announcement for broadcasting.
 *
 * @param info Node info
 * @param node_key Private key for signing
 * @return Serialized message or empty on error
 */
std::vector<uint8_t> SerializeNodeAnnouncement(
    const NodeInfo& info,
    const wallet::CKey& node_key);

} // namespace lightning

#endif // INTCOIN_LIGHTNING_GOSSIP_VALIDATION_H
