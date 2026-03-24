// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_ONION_H
#define INTCOIN_LIGHTNING_ONION_H

#include <primitives/uint256.h>
#include <consensus/amount.h>
#include <wallet/wallet.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace lightning {

/**
 * Onion routing constants per BOLT #4 adapted for post-quantum cryptography.
 *
 * INTcoin uses Kyber1024 for ephemeral key exchange instead of secp256k1,
 * resulting in larger onion packets:
 *
 * Classic BOLT #4:  1 + 33 + 1300 + 32 = 1366 bytes
 * Post-quantum:     1 + 1568 + 2000 + 32 = 3601 bytes (rounded to 4096)
 *
 * The larger packet size accommodates:
 * - Kyber1024 ephemeral public keys (1568 bytes vs 33 bytes)
 * - Extended per-hop payloads for TLV extensions
 * - Future post-quantum signature requirements
 */
constexpr size_t ONION_VERSION = 0;
constexpr size_t MAX_HOPS = 20;
constexpr size_t HMAC_SIZE = 32;             // SHA3-256 HMAC
constexpr size_t SHARED_SECRET_SIZE = 32;    // ChaCha20-Poly1305 key size

// Post-quantum key sizes (Kyber1024 / ML-KEM-1024)
constexpr size_t EPHEMERAL_KEY_SIZE_CLASSIC = 33;    // secp256k1 compressed
constexpr size_t EPHEMERAL_KEY_SIZE_PQ = 1568;       // Kyber1024 public key

// Per-hop payload sizes
constexpr size_t HOP_PAYLOAD_SIZE_CLASSIC = 65;      // Classic per-hop payload
constexpr size_t HOP_PAYLOAD_SIZE = 100;             // Extended for TLV/metadata

// Encrypted payload section sizes
constexpr size_t HOP_DATA_SIZE_CLASSIC = 1300;       // 20 × 65 bytes
constexpr size_t HOP_DATA_SIZE = 2000;               // 20 × 100 bytes

// Total onion packet sizes
constexpr size_t ONION_PACKET_SIZE_CLASSIC = 1366;   // Classic BOLT #4 size
constexpr size_t ONION_PACKET_SIZE = 4096;           // Post-quantum size (aligned)

// Keysend TLV type (spontaneous payments)
// Using odd type so it can be skipped by receivers that don't support keysend
constexpr uint64_t TLV_KEYSEND_PREIMAGE = 5482373485;

// Trampoline routing constants
constexpr size_t MAX_TRAMPOLINE_HOPS = 4;

/**
 * Short channel ID encoding.
 *
 * 8-byte encoding: block_height (3) | tx_index (3) | output_index (2)
 */
struct ShortChannelId {
    uint64_t id{0};

    ShortChannelId() = default;
    explicit ShortChannelId(uint64_t id_) : id(id_) {}
    ShortChannelId(uint32_t block, uint32_t tx, uint16_t output);

    uint32_t GetBlockHeight() const;
    uint32_t GetTxIndex() const;
    uint16_t GetOutputIndex() const;

    bool operator==(const ShortChannelId& other) const { return id == other.id; }
    bool operator!=(const ShortChannelId& other) const { return id != other.id; }
    bool operator<(const ShortChannelId& other) const { return id < other.id; }

    std::string ToString() const;
    bool IsNull() const { return id == 0; }
};

/**
 * Per-hop payload for onion routing.
 *
 * Contains forwarding information for each hop in the route.
 */
struct HopPayload {
    // Required fields
    CAmount amt_to_forward{0};      // Amount to forward (in milli-INT)
    uint32_t outgoing_cltv_value{0}; // CLTV for outgoing HTLC

    // For intermediate hops
    std::optional<ShortChannelId> short_channel_id;

    // For final hop
    std::optional<uint256> payment_secret;
    std::optional<CAmount> total_mint;  // For MPP

    // TLV extension data
    std::vector<uint8_t> tlv_records;

    /**
     * Serialize to TLV format (BOLT #4).
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from TLV format.
     */
    static std::optional<HopPayload> Deserialize(const std::vector<uint8_t>& data);

    /**
     * Check if this is a final hop payload.
     */
    bool IsFinalHop() const { return !short_channel_id.has_value(); }

    /**
     * Add keysend preimage to TLV records.
     * Used for spontaneous payments (keysend).
     */
    void AddKeysendPreimage(const uint256& preimage);
};

/**
 * Hop data for route construction.
 */
struct RouteHop {
    wallet::CPubKey pubkey;         // Node public key
    ShortChannelId short_channel_id; // Channel to use
    CAmount fee_mint{0};            // Fee for this hop
    uint32_t cltv_expiry_delta{0};  // CLTV delta
};

/**
 * Complete payment route.
 */
struct PaymentRoute {
    std::vector<RouteHop> hops;
    CAmount total_amount_mint{0};   // Total payment amount
    uint32_t total_cltv_expiry{0};  // Final CLTV
    CAmount total_fees_mint{0};     // Total routing fees

    bool IsValid() const { return !hops.empty() && hops.size() <= MAX_HOPS; }
};

/**
 * Onion packet structure (BOLT #4 with post-quantum extensions).
 *
 * Total size: ONION_PACKET_SIZE (4096 bytes for post-quantum)
 * - version: 1 byte
 * - public_key: EPHEMERAL_KEY_SIZE_PQ bytes (1568 for Kyber1024)
 * - hop_payloads: HOP_DATA_SIZE bytes (2000 for extended payloads)
 * - hmac: HMAC_SIZE bytes (32)
 */
struct OnionPacket {
    uint8_t version{ONION_VERSION};
    std::vector<uint8_t> public_key;   // Ephemeral Kyber1024 public key (1568 bytes)
    std::vector<uint8_t> hop_payloads; // Encrypted payloads (2000 bytes)
    std::array<uint8_t, HMAC_SIZE> hmac;

    /**
     * Serialize to bytes.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from bytes.
     */
    static std::optional<OnionPacket> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Result of processing an onion packet.
 */
struct OnionProcessResult {
    enum class Type {
        FORWARD,    // Forward to next hop
        FINAL,      // We are the final destination
        PROCESS_ERROR  // Processing error (renamed to avoid Windows ERROR macro)
    };

    Type type{Type::PROCESS_ERROR};
    HopPayload payload;
    OnionPacket next_packet;  // For forwarding
    uint16_t error_code{0};
    std::string error_message;
};

/**
 * Onion error codes per BOLT #4.
 */
enum class OnionErrorCode : uint16_t {
    INVALID_REALM = 0x4001,
    TEMPORARY_NODE_FAILURE = 0x2002,
    PERMANENT_NODE_FAILURE = 0x2003,
    REQUIRED_NODE_FEATURE_MISSING = 0x2005,
    INVALID_ONION_VERSION = 0x8006,
    INVALID_ONION_HMAC = 0x8007,
    INVALID_ONION_KEY = 0x8008,
    AMOUNT_BELOW_MINIMUM = 0x100B,
    FEE_INSUFFICIENT = 0x100C,
    INCORRECT_CLTV_EXPIRY = 0x100D,
    EXPIRY_TOO_SOON = 0x100E,
    INCORRECT_OR_UNKNOWN_PAYMENT_DETAILS = 0x400F,
    FINAL_INCORRECT_CLTV_EXPIRY = 0x4012,
    FINAL_INCORRECT_HTLC_AMOUNT = 0x4013,
    CHANNEL_DISABLED = 0x1014,
    TEMPORARY_CHANNEL_FAILURE = 0x1007,
    PERMANENT_CHANNEL_FAILURE = 0x1008,
    REQUIRED_CHANNEL_FEATURE_MISSING = 0x1009,
    UNKNOWN_NEXT_PEER = 0x100A,
    MPP_TIMEOUT = 0x4017
};

/**
 * Onion error for payment failures.
 */
struct OnionError {
    OnionErrorCode code;
    std::vector<uint8_t> data;  // Additional error data
    std::vector<uint8_t> hmacs; // HMACs for error source identification

    /**
     * Serialize the error.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Encrypt error for return path.
     */
    std::vector<uint8_t> Encrypt(const std::vector<uint256>& shared_secrets) const;

    /**
     * Decrypt and identify error source.
     */
    static std::optional<std::pair<OnionError, size_t>> Decrypt(
        const std::vector<uint8_t>& encrypted,
        const std::vector<uint256>& shared_secrets);
};

/**
 * Onion packet builder.
 *
 * Constructs Sphinx-style onion packets for payment routing.
 */
class OnionBuilder {
public:
    /**
     * Build an onion packet for a payment route.
     *
     * @param route Payment route with hop information
     * @param payment_hash Payment hash for the HTLC
     * @param session_key Ephemeral session key (random)
     * @param keysend_preimage Optional preimage for keysend (added to final hop TLV)
     * @return Onion packet and shared secrets for error decryption
     */
    static std::pair<OnionPacket, std::vector<uint256>> BuildOnion(
        const PaymentRoute& route,
        const uint256& payment_hash,
        const std::vector<uint8_t>& session_key,
        const std::optional<uint256>& keysend_preimage = std::nullopt);

    /**
     * Generate a random session key.
     */
    static std::vector<uint8_t> GenerateSessionKey();

    /**
     * Derive shared secret with a hop.
     *
     * Uses SHA3-256(ephemeral_key || hop_pubkey) for simplified key derivation.
     * In production, this would use Kyber1024 key encapsulation.
     */
    static uint256 DeriveSharedSecret(
        const std::vector<uint8_t>& session_key,
        const wallet::CPubKey& hop_pubkey);

    /**
     * Generate stream cipher bytes for payload encryption.
     */
    static std::vector<uint8_t> GenerateStream(
        const uint256& shared_secret,
        size_t length);

    /**
     * Compute HMAC for packet authentication.
     */
    static std::array<uint8_t, HMAC_SIZE> ComputeHMAC(
        const uint256& shared_secret,
        const std::vector<uint8_t>& data);

    /**
     * Blind the ephemeral key for the next hop.
     */
    static std::vector<uint8_t> BlindKey(
        const std::vector<uint8_t>& ephemeral_key,
        const uint256& shared_secret);
};

/**
 * Onion packet processor.
 *
 * Processes incoming onion packets to extract routing information.
 */
class OnionProcessor {
public:
    /**
     * Initialize with our node's private key.
     */
    explicit OnionProcessor(const wallet::CKey& node_key);

    /**
     * Process an incoming onion packet.
     *
     * @param packet The onion packet to process
     * @param associated_data Additional authenticated data (payment hash)
     * @return Processing result (forward/final/error)
     */
    OnionProcessResult Process(
        const OnionPacket& packet,
        const uint256& associated_data);

    /**
     * Create an error reply.
     *
     * @param error_code Error code
     * @param shared_secret Shared secret for this hop
     * @return Encrypted error for return path
     */
    std::vector<uint8_t> CreateErrorReply(
        OnionErrorCode error_code,
        const uint256& shared_secret);

private:
    wallet::CPubKey m_node_pubkey;

    /**
     * Decrypt and verify the packet.
     */
    std::optional<std::pair<HopPayload, OnionPacket>> DecryptPacket(
        const OnionPacket& packet,
        const uint256& shared_secret);
};

/**
 * Payment path with onion construction.
 */
class PaymentPath {
public:
    PaymentPath() = default;

    /**
     * Build a payment path to destination.
     *
     * @param hops Route hops
     * @param payment_hash Payment hash
     * @param final_cltv Final CLTV expiry
     * @param payment_secret Payment secret for final hop
     * @param total_mint Total payment amount (for MPP)
     * @param keysend_preimage Optional preimage for keysend (spontaneous payment)
     */
    bool Build(
        const std::vector<RouteHop>& hops,
        const uint256& payment_hash,
        uint32_t final_cltv,
        const uint256& payment_secret,
        CAmount total_mint,
        const std::optional<uint256>& keysend_preimage = std::nullopt);

    /**
     * Get the onion packet.
     */
    const OnionPacket& GetOnionPacket() const { return m_onion; }

    /**
     * Get shared secrets for error decryption.
     */
    const std::vector<uint256>& GetSharedSecrets() const { return m_shared_secrets; }

    /**
     * Get the amount for the first HTLC.
     */
    CAmount GetFirstHopAmount() const;

    /**
     * Get the CLTV for the first HTLC.
     */
    uint32_t GetFirstHopCLTV() const;

    /**
     * Decode an error reply.
     *
     * @param error_reply Encrypted error
     * @return Error code and failing hop index
     */
    std::optional<std::pair<OnionErrorCode, size_t>> DecodeError(
        const std::vector<uint8_t>& error_reply) const;

private:
    PaymentRoute m_route;
    OnionPacket m_onion;
    std::vector<uint256> m_shared_secrets;
};

// ============================================================================
// Trampoline Routing (BOLT #4 Extension)
// ============================================================================

/**
 * Trampoline hop payload.
 *
 * Contains partial route information for a trampoline node to complete.
 */
struct TrampolineHopPayload {
    wallet::CPubKey next_trampoline;  // Next trampoline or final destination
    CAmount amount_mint{0};           // Amount for this hop
    uint32_t outgoing_cltv{0};        // Outgoing CLTV
    std::optional<uint256> payment_secret;  // For final destination
    std::optional<CAmount> total_mint;      // For MPP at final

    std::vector<uint8_t> Serialize() const;
    static std::optional<TrampolineHopPayload> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Trampoline onion packet.
 *
 * Smaller onion that fits inside regular onion's payload.
 * Contains instructions for trampoline nodes to route payment.
 */
struct TrampolineOnion {
    uint8_t version{0};
    std::vector<uint8_t> public_key;    // Ephemeral key (1568 bytes for Kyber)
    std::vector<uint8_t> hop_payloads;  // Encrypted trampoline payloads
    std::array<uint8_t, HMAC_SIZE> hmac;

    std::vector<uint8_t> Serialize() const;
    static std::optional<TrampolineOnion> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Trampoline hop information for building trampoline onions.
 */
struct TrampolineHop {
    wallet::CPubKey node_pubkey;       // Node public key
    CAmount amount_mint{0};            // Amount for this hop
    CAmount fee_mint{0};               // Fee to charge for this hop
    uint32_t cltv_expiry{0};           // CLTV expiry value
    uint32_t cltv_delta{0};            // CLTV delta to add
    std::optional<uint256> payment_secret;  // Payment secret (final hop only)
    std::optional<CAmount> total_mint;      // Total amount for MPP (final hop only)
};

/**
 * Trampoline routing builder.
 *
 * Constructs trampoline onions for nodes that can't compute full routes.
 */
class TrampolineBuilder {
public:
    /**
     * Build a trampoline onion (simple interface).
     *
     * @param trampoline_hops Trampoline nodes to use
     * @param final_destination Final payment destination
     * @param payment_hash Payment hash
     * @param amount_mint Payment amount
     * @param final_cltv Final CLTV expiry
     * @param payment_secret Payment secret for final
     * @return Trampoline onion and shared secrets
     */
    static std::pair<TrampolineOnion, std::vector<uint256>> BuildTrampolineOnion(
        const std::vector<wallet::CPubKey>& trampoline_hops,
        const wallet::CPubKey& final_destination,
        const uint256& payment_hash,
        CAmount amount_mint,
        uint32_t final_cltv,
        const uint256& payment_secret);

    /**
     * Build a trampoline onion (advanced interface with per-hop fees).
     *
     * @param hops Trampoline hop information including fees
     * @param payment_hash Payment hash
     * @param session_key Ephemeral session key
     * @return Trampoline onion and shared secrets
     */
    static std::pair<TrampolineOnion, std::vector<uint256>> BuildTrampolineOnion(
        const std::vector<TrampolineHop>& hops,
        const uint256& payment_hash,
        const std::vector<uint8_t>& session_key);

    /**
     * Embed trampoline onion in regular hop payload.
     *
     * @param trampoline_onion The trampoline onion to embed
     * @param regular_payload The payload to add it to
     */
    static void EmbedInPayload(
        const TrampolineOnion& trampoline_onion,
        HopPayload& regular_payload);

    /**
     * Extract trampoline onion from hop payload.
     *
     * @param payload Hop payload containing trampoline data
     * @return Trampoline onion if present
     */
    static std::optional<TrampolineOnion> ExtractFromPayload(
        const HopPayload& payload);
};

/**
 * Trampoline node processor.
 *
 * Processes trampoline onions and computes routes to next hop.
 */
class TrampolineProcessor {
public:
    explicit TrampolineProcessor(const wallet::CKey& node_key);

    /**
     * Process a trampoline onion.
     *
     * @param onion The trampoline onion
     * @param incoming_amount Amount received
     * @param incoming_cltv CLTV of incoming HTLC
     * @return Next hop info or error
     */
    struct ProcessResult {
        bool success{false};
        bool is_final{false};
        TrampolineHopPayload next_hop;
        TrampolineOnion next_onion;
        std::string error;
    };

    ProcessResult Process(
        const TrampolineOnion& onion,
        CAmount incoming_amount,
        uint32_t incoming_cltv);

    /**
     * Complete routing for trampoline hop.
     *
     * Uses local routing table to find path to next trampoline/destination.
     *
     * @param next_node Target node
     * @param amount Amount to route
     * @param cltv_delta CLTV delta required
     * @return Route to target or nullopt if no route
     */
    using RouteCallback = std::function<std::optional<PaymentRoute>(
        const wallet::CPubKey& next_node,
        CAmount amount,
        uint32_t cltv_delta)>;

    void SetRouteCallback(RouteCallback cb) { m_route_callback = std::move(cb); }

private:
    wallet::CPubKey m_node_pubkey;
    RouteCallback m_route_callback;
};

// Type alias for convenience
using TrampolineProcessResult = TrampolineProcessor::ProcessResult;

} // namespace lightning

#endif // INTCOIN_LIGHTNING_ONION_H
