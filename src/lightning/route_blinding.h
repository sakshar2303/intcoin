// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_ROUTE_BLINDING_H
#define INTCOIN_LIGHTNING_ROUTE_BLINDING_H

#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace lightning {

/**
 * Route blinding cryptography for post-quantum Lightning Network.
 *
 * This module implements route blinding per BOLT #4 adapted for Dilithium5
 * public keys. Since Dilithium5 doesn't support point addition like EC curves,
 * we use a different approach:
 *
 * 1. Each hop has a "blinded identifier" derived from:
 *    blinded_id = SHA3-256(shared_secret || node_pubkey_hash)
 *
 * 2. The shared secret chain is derived using Kyber1024 or SHA3:
 *    ss_0 = Kyber.Decapsulate(ciphertext, node_0_sk)
 *    ss_i = SHA3-256(ss_{i-1} || "next_hop_ss")
 *
 * 3. Each hop can recover the shared secret and decrypt its payload,
 *    but cannot link the blinded_id to other hops.
 */
namespace RouteBlinding {

/**
 * Constants for route blinding.
 */
constexpr size_t BLINDED_ID_SIZE = 32;      // SHA3-256 output
constexpr size_t SHARED_SECRET_SIZE = 32;   // SHA3-256 output
constexpr size_t ENCRYPTION_KEY_SIZE = 32;  // ChaCha20-Poly1305 key
constexpr size_t NONCE_SIZE = 12;           // ChaCha20-Poly1305 nonce
constexpr size_t TAG_SIZE = 16;             // Poly1305 tag

/**
 * Blinded hop data for route blinding.
 */
struct BlindedHopData {
    std::array<uint8_t, BLINDED_ID_SIZE> blinded_id;  // Blinded node identifier
    std::vector<uint8_t> encrypted_data;               // Encrypted routing info

    bool IsValid() const {
        return !encrypted_data.empty();
    }
};

/**
 * Route blinding session for creating blinded paths.
 *
 * This is used by the recipient to create a blinded path to themselves.
 */
class BlindingSession {
public:
    /**
     * Initialize a blinding session with a random session key.
     */
    BlindingSession();

    /**
     * Initialize a blinding session with a specific session key.
     *
     * @param session_key 32-byte session key
     */
    explicit BlindingSession(const std::array<uint8_t, 32>& session_key);

    /**
     * Get the ephemeral blinding public key.
     *
     * This is included in the blinded path and used by the sender
     * to start the shared secret chain.
     */
    wallet::CPubKey GetBlindingPubKey() const { return m_blinding_pubkey; }

    /**
     * Blind a single hop in the route.
     *
     * @param node_pubkey The real public key of this hop
     * @param plaintext_data The routing data to encrypt for this hop
     * @return Blinded hop data
     */
    BlindedHopData BlindHop(
        const wallet::CPubKey& node_pubkey,
        const std::vector<uint8_t>& plaintext_data);

    /**
     * Advance to the next hop in the chain.
     *
     * Must be called between BlindHop calls for each hop.
     */
    void AdvanceHop();

    /**
     * Get current hop index.
     */
    size_t GetHopIndex() const { return m_hop_index; }

private:
    wallet::CKey m_session_key;
    wallet::CPubKey m_blinding_pubkey;
    uint256 m_current_shared_secret;
    size_t m_hop_index{0};

    // Derive the next shared secret in the chain
    void DeriveNextSharedSecret();

    // Derive encryption key from shared secret
    std::array<uint8_t, ENCRYPTION_KEY_SIZE> DeriveEncryptionKey(
        const uint256& shared_secret,
        size_t hop_index);
};

/**
 * Unblinding context for processing received blinded data.
 *
 * Used by each hop to decrypt its routing information.
 */
class UnblindingContext {
public:
    /**
     * Initialize unblinding context.
     *
     * @param blinding_pubkey The ephemeral blinding public key from path
     * @param node_key Our private key (for Kyber decapsulation or ECDH)
     */
    UnblindingContext(
        const wallet::CPubKey& blinding_pubkey,
        const wallet::CKey& node_key);

    /**
     * Check if context is valid.
     */
    bool IsValid() const { return m_valid; }

    /**
     * Get our shared secret.
     */
    const uint256& GetSharedSecret() const { return m_shared_secret; }

    /**
     * Decrypt encrypted routing data.
     *
     * @param encrypted_data The encrypted data from BlindedHopData
     * @return Decrypted plaintext or empty on failure
     */
    std::vector<uint8_t> DecryptData(const std::vector<uint8_t>& encrypted_data);

    /**
     * Get the blinding point to forward to next hop.
     *
     * This is derived: next_blinding = SHA3(shared_secret || "next_blinding")
     */
    wallet::CPubKey GetNextBlindingPoint() const { return m_next_blinding_point; }

    /**
     * Derive the next hop's shared secret (for creating onward onion).
     */
    uint256 DeriveNextSharedSecret() const;

private:
    uint256 m_shared_secret;
    wallet::CPubKey m_next_blinding_point;
    bool m_valid{false};
};

/**
 * Compute a blinded node identifier.
 *
 * @param shared_secret The shared secret for this hop
 * @param node_pubkey The real node public key
 * @return 32-byte blinded identifier
 */
std::array<uint8_t, BLINDED_ID_SIZE> ComputeBlindedId(
    const uint256& shared_secret,
    const wallet::CPubKey& node_pubkey);

/**
 * Derive a shared secret from session key and node pubkey.
 *
 * For post-quantum security, this uses SHA3-256(session_key || node_pubkey)
 * as a fallback when Kyber is not available.
 *
 * @param session_key The session/ephemeral key
 * @param node_pubkey The target node's public key
 * @return 32-byte shared secret
 */
uint256 DeriveSharedSecret(
    const wallet::CKey& session_key,
    const wallet::CPubKey& node_pubkey);

/**
 * Encrypt data for a blinded hop using ChaCha20-Poly1305.
 *
 * @param plaintext Data to encrypt
 * @param key Encryption key
 * @param hop_index Hop index (used to derive nonce)
 * @return Encrypted data with authentication tag
 */
std::vector<uint8_t> EncryptHopData(
    const std::vector<uint8_t>& plaintext,
    const std::array<uint8_t, ENCRYPTION_KEY_SIZE>& key,
    size_t hop_index);

/**
 * Decrypt data from a blinded hop using ChaCha20-Poly1305.
 *
 * @param ciphertext Encrypted data with authentication tag
 * @param key Encryption key
 * @param hop_index Hop index (used to derive nonce)
 * @return Decrypted plaintext or empty on failure
 */
std::vector<uint8_t> DecryptHopData(
    const std::vector<uint8_t>& ciphertext,
    const std::array<uint8_t, ENCRYPTION_KEY_SIZE>& key,
    size_t hop_index);

/**
 * Build a complete blinded path from a real path.
 *
 * @param real_path Sequence of real node public keys
 * @param payloads Routing data for each hop
 * @return Vector of blinded hops, or empty on error
 */
std::pair<wallet::CPubKey, std::vector<BlindedHopData>> CreateBlindedPath(
    const std::vector<wallet::CPubKey>& real_path,
    const std::vector<std::vector<uint8_t>>& payloads);

// ============================================================================
// Blinded Path Forwarding (BOLT #4 Route Blinding)
// ============================================================================

/**
 * Error codes for blinded route failures per BOLT #4.
 */
enum class BlindedRouteErrorCode : uint16_t {
    // Success (not an error)
    OK = 0,

    // Blinded route specific errors
    INVALID_BLINDING_POINT = 0x8019,       // Invalid ephemeral blinding point
    INVALID_BLINDED_PAYLOAD = 0x801A,      // Payload decryption failed
    INVALID_PAYLOAD_FORMAT = 0x801B,       // Payload TLV parsing failed
    MISSING_NEXT_BLINDING = 0x801C,        // No next blinding point for forward
    INTRODUCTION_NODE_ERROR = 0x801D,      // Error at introduction node

    // Standard onion errors that apply to blinded routes
    INVALID_ONION_HMAC = 0x8007,           // HMAC verification failed
    TEMPORARY_NODE_FAILURE = 0x2002,       // Temporary failure at this hop
    PERMANENT_NODE_FAILURE = 0x2003,       // Permanent failure at this hop
    UNKNOWN_NEXT_PEER = 0x100A,            // Cannot find next peer
    FEE_INSUFFICIENT = 0x100C,             // Fee below minimum
    INCORRECT_CLTV_EXPIRY = 0x100D,        // CLTV too low
};

/**
 * Decrypted blinded hop payload with routing information.
 */
struct BlindedHopPayload {
    // TLV type 2: Short channel ID for next hop (8 bytes)
    std::optional<uint64_t> short_channel_id;

    // TLV type 10: Next blinding point override (optional)
    std::optional<wallet::CPubKey> next_blinding_override;

    // TLV type 12: Path ID for receiver identification (variable)
    std::vector<uint8_t> path_id;

    // TLV type 14: Total amount in milli-INT (for final hop)
    std::optional<uint64_t> total_amount_mint;

    // Raw TLV data for extension fields
    std::vector<uint8_t> raw_tlv;

    /**
     * Check if this is an intermediate hop (has next channel).
     */
    bool IsIntermediateHop() const { return short_channel_id.has_value(); }

    /**
     * Check if this is the final hop (has path_id, no next channel).
     */
    bool IsFinalHop() const { return !short_channel_id.has_value(); }

    /**
     * Serialize to TLV format.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from TLV format.
     */
    static std::optional<BlindedHopPayload> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Result of processing a blinded hop.
 */
struct BlindedHopResult {
    // Whether processing succeeded
    bool success{false};

    // Error code if failed
    BlindedRouteErrorCode error_code{BlindedRouteErrorCode::OK};

    // Decrypted payload
    BlindedHopPayload payload;

    // Next blinding point to forward (derived or from payload)
    wallet::CPubKey next_blinding_point;

    // Next shared secret for downstream hops
    uint256 next_shared_secret;

    /**
     * Create a success result.
     */
    static BlindedHopResult Success(
        BlindedHopPayload&& payload,
        const wallet::CPubKey& next_blinding,
        const uint256& next_ss);

    /**
     * Create an error result.
     */
    static BlindedHopResult Error(BlindedRouteErrorCode code);
};

/**
 * Blinded route error for returning to sender.
 */
struct BlindedRouteError {
    BlindedRouteErrorCode code;
    std::vector<uint8_t> padding;  // Random padding to hide error position

    /**
     * Serialize the error.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Encrypt error for return path using shared secret.
     */
    std::vector<uint8_t> Encrypt(const uint256& shared_secret) const;
};

/**
 * Forward a blinded hop: decrypt payload and extract routing info.
 *
 * This is the main entry point for processing blinded route data at each hop.
 * The function:
 * 1. Derives the shared secret using our node key and the blinding point
 * 2. Decrypts the encrypted payload using ChaCha20-Poly1305
 * 3. Parses the TLV payload to extract routing information
 * 4. Computes the next blinding point for forwarding
 *
 * @param blinding_point Ephemeral blinding point from sender/previous hop
 * @param encrypted_data Encrypted payload data for this hop
 * @param node_key Our node's private key
 * @param hop_index Index of this hop (for nonce derivation)
 * @return BlindedHopResult with decrypted payload or error
 */
BlindedHopResult ForwardBlindedHop(
    const wallet::CPubKey& blinding_point,
    const std::vector<uint8_t>& encrypted_data,
    const wallet::CKey& node_key,
    size_t hop_index = 0);

/**
 * Decrypt and validate a blinded payload.
 *
 * Uses ChaCha20-Poly1305 authenticated encryption with:
 * - Key derived from shared secret
 * - Nonce derived from hop index
 * - No additional authenticated data
 *
 * @param encrypted_data Ciphertext with Poly1305 tag
 * @param shared_secret Shared secret for this hop
 * @param hop_index Index of this hop
 * @return Parsed payload or nullopt on failure
 */
std::optional<BlindedHopPayload> DecryptBlindedPayload(
    const std::vector<uint8_t>& encrypted_data,
    const uint256& shared_secret,
    size_t hop_index = 0);

/**
 * Create an encrypted error for blinded route failure.
 *
 * Per BOLT #4, blinded route errors must not reveal:
 * - Which hop failed
 * - The nature of the failure beyond generic codes
 * - Timing information
 *
 * The error is padded to fixed size and encrypted.
 *
 * @param code Error code
 * @param shared_secret Shared secret for encryption
 * @return Encrypted error blob
 */
std::vector<uint8_t> CreateBlindedRouteError(
    BlindedRouteErrorCode code,
    const uint256& shared_secret);

/**
 * Get human-readable name for error code.
 */
const char* BlindedRouteErrorCodeName(BlindedRouteErrorCode code);

}  // namespace RouteBlinding
}  // namespace lightning

#endif // INTCOIN_LIGHTNING_ROUTE_BLINDING_H
