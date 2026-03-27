// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_KEYS_H
#define INTCOIN_LIGHTNING_KEYS_H

#include <crypto/crypto.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <array>
#include <cstdint>
#include <vector>

namespace lightning {

/**
 * Lightning channel key types per BOLT #3.
 *
 * Each channel uses multiple keypairs for different purposes:
 * - funding_pubkey: Used in the 2-of-2 multisig funding output
 * - revocation_basepoint: For generating revocation keys
 * - payment_basepoint: For to_local/to_remote outputs
 * - delayed_payment_basepoint: For CSV-delayed outputs
 * - htlc_basepoint: For HTLC outputs
 */
enum class ChannelKeyType {
    FUNDING,
    REVOCATION_BASEPOINT,
    PAYMENT_BASEPOINT,
    DELAYED_PAYMENT_BASEPOINT,
    HTLC_BASEPOINT,

    NUM_KEY_TYPES
};

/**
 * Per-commitment secret generator.
 *
 * Implements the shachain (hash chain) for generating per-commitment secrets
 * as specified in BOLT #3. This allows O(log n) storage of all commitment
 * secrets while maintaining constant-time derivation.
 *
 * The seed generates 2^48 secrets using a binary tree structure where each
 * node is derived by SHA256(parent || index_bit).
 */
class CommitmentSecretGenerator {
public:
    static constexpr size_t SEED_SIZE = 32;
    static constexpr uint64_t MAX_INDEX = (1ULL << 48) - 1;

    CommitmentSecretGenerator() = default;

    /**
     * Initialize with a seed.
     */
    explicit CommitmentSecretGenerator(const uint256& seed);

    /**
     * Generate a random seed.
     */
    void GenerateSeed();

    /**
     * Set seed from bytes.
     */
    void SetSeed(const uint256& seed);

    /**
     * Get the seed (for backup).
     */
    const uint256& GetSeed() const { return m_seed; }

    /**
     * Derive the per-commitment secret for a given index.
     *
     * Index counts down from MAX_INDEX (first commitment) to 0 (last).
     * This ensures that revealing a secret also reveals all prior secrets.
     *
     * @param index Commitment index (counts down)
     * @return 32-byte per-commitment secret
     */
    uint256 DeriveSecret(uint64_t index) const;

    /**
     * Derive the per-commitment point from a secret.
     *
     * per_commitment_point = secret * G
     *
     * For Dilithium5, this is computed as SHA3-256(secret) since there's
     * no elliptic curve multiplication.
     *
     * @param secret Per-commitment secret
     * @return Per-commitment point (public key derivation material)
     */
    static uint256 DerivePoint(const uint256& secret);

private:
    uint256 m_seed;
    bool m_initialized{false};
};

/**
 * Storage for revealed per-commitment secrets.
 *
 * Uses the compact shachain storage algorithm from BOLT #3 appendix.
 * Can store all revealed secrets in O(log n) space.
 */
class CommitmentSecretStorage {
public:
    static constexpr size_t MAX_SECRETS = 49;  // For 48-bit index

    struct StoredSecret {
        uint256 secret;
        uint64_t index{0};
        bool valid{false};
    };

    CommitmentSecretStorage() = default;

    /**
     * Insert a newly revealed secret.
     *
     * Verifies the secret is consistent with previously stored secrets.
     * Returns false if the secret is invalid or inconsistent.
     *
     * @param index Commitment index
     * @param secret The revealed secret
     * @return True if secret is valid and stored
     */
    bool InsertSecret(uint64_t index, const uint256& secret);

    /**
     * Derive a secret from stored secrets.
     *
     * Can derive any secret for index >= the minimum stored index.
     *
     * @param index Commitment index to derive
     * @param out Output secret
     * @return True if derivation succeeded
     */
    bool DeriveSecret(uint64_t index, uint256& out) const;

    /**
     * Get the minimum index we can derive from stored secrets.
     */
    uint64_t GetMinIndex() const;

    /**
     * Get the number of stored secrets.
     */
    size_t GetStoredCount() const;

private:
    std::array<StoredSecret, MAX_SECRETS> m_secrets;
    size_t m_count{0};

    // Find which stored secret can derive the given index
    int FindSecretIndex(uint64_t index) const;
};

/**
 * Channel basepoint keys.
 *
 * Stores all basepoint keys for one side of a channel.
 */
struct ChannelBasepoints {
    wallet::CPubKey funding;
    wallet::CPubKey revocation;
    wallet::CPubKey payment;
    wallet::CPubKey delayed_payment;
    wallet::CPubKey htlc;

    bool IsValid() const {
        return funding.IsValid() && revocation.IsValid() &&
               payment.IsValid() && delayed_payment.IsValid() &&
               htlc.IsValid();
    }

    bool operator==(const ChannelBasepoints& other) const {
        return funding == other.funding && revocation == other.revocation &&
               payment == other.payment && delayed_payment == other.delayed_payment &&
               htlc == other.htlc;
    }
};

/**
 * Channel secret keys (local side only).
 */
struct ChannelSecrets {
    wallet::CKey funding;
    wallet::CKey revocation;
    wallet::CKey payment;
    wallet::CKey delayed_payment;
    wallet::CKey htlc;

    bool IsValid() const {
        return funding.IsValid() && revocation.IsValid() &&
               payment.IsValid() && delayed_payment.IsValid() &&
               htlc.IsValid();
    }

    /**
     * Derive basepoints from secrets.
     */
    ChannelBasepoints GetBasepoints() const;
};

/**
 * Per-commitment keys derived for a specific commitment transaction.
 *
 * These are derived from basepoints and the per-commitment point.
 */
struct PerCommitmentKeys {
    uint64_t commitment_number{0};
    uint256 per_commitment_point;

    // Derived keys for this commitment
    wallet::CPubKey local_htlc_pubkey;
    wallet::CPubKey remote_htlc_pubkey;
    wallet::CPubKey local_delayed_pubkey;
    wallet::CPubKey revocation_pubkey;
};

/**
 * Lightning key derivation utilities.
 *
 * Implements key derivation as specified in BOLT #3, adapted for
 * Dilithium5 post-quantum signatures.
 */
class LightningKeyDerivation {
public:
    /**
     * Derive a pubkey from a basepoint and per-commitment point.
     *
     * For ECDSA: derived_key = basepoint + SHA256(per_commitment_point || basepoint) * G
     * For Dilithium5: We generate a deterministic keypair from a seed derived
     * from the inputs. Both parties can compute the same pubkey.
     *
     * @param basepoint The basepoint public key
     * @param per_commitment_point The per-commitment point
     * @return Derived public key
     */
    static wallet::CPubKey DerivePublicKey(
        const wallet::CPubKey& basepoint,
        const uint256& per_commitment_point);

    /**
     * Derive a full keypair from a basepoint secret and per-commitment point.
     *
     * This requires knowledge of the basepoint secret, which only the key owner has.
     *
     * @param basepoint_secret The basepoint secret key
     * @param per_commitment_point The per-commitment point
     * @return Derived keypair (or invalid key on failure)
     */
    static wallet::CKey DerivePrivateKey(
        const wallet::CKey& basepoint_secret,
        const uint256& per_commitment_point);

    /**
     * Derive the revocation public key.
     *
     * revocation_pubkey is constructed such that it can be spent by:
     * - The local party (knows revocation_basepoint_secret + per_commitment_secret)
     * - The remote party (only after receiving per_commitment_secret)
     *
     * For Dilithium5: We use a two-part seed construction that requires both
     * the revocation_basepoint and per_commitment_point to derive the pubkey,
     * but requires both secrets to derive the private key.
     *
     * @param revocation_basepoint Remote's revocation basepoint
     * @param per_commitment_point Local per-commitment point
     * @return Revocation public key
     */
    static wallet::CPubKey DeriveRevocationPubKey(
        const wallet::CPubKey& revocation_basepoint,
        const uint256& per_commitment_point);

    /**
     * Derive the revocation private key.
     *
     * This requires knowledge of BOTH:
     * - revocation_basepoint_secret (our secret)
     * - per_commitment_secret (revealed by counterparty on revocation)
     *
     * This maintains the security property: only the party with both secrets
     * can spend the revocation output.
     *
     * @param revocation_basepoint_secret Our revocation basepoint secret
     * @param per_commitment_secret The revealed per-commitment secret
     * @return Revocation keypair (or invalid key on failure)
     */
    static wallet::CKey DeriveRevocationPrivKey(
        const wallet::CKey& revocation_basepoint_secret,
        const uint256& per_commitment_secret);

    /**
     * Derive per-commitment keys for a commitment transaction.
     *
     * @param local_basepoints Local channel basepoints
     * @param remote_basepoints Remote channel basepoints
     * @param per_commitment_point The per-commitment point
     * @param commitment_number The commitment number
     * @return Derived keys for this commitment
     */
    static PerCommitmentKeys DerivePerCommitmentKeys(
        const ChannelBasepoints& local_basepoints,
        const ChannelBasepoints& remote_basepoints,
        const uint256& per_commitment_point,
        uint64_t commitment_number);

    /**
     * Derive the funding script pubkey (2-of-2 multisig).
     *
     * The funding output uses OP_CHECKMULTISIG with both parties'
     * funding pubkeys in lexicographic order.
     *
     * @param local_funding_pubkey Our funding pubkey
     * @param remote_funding_pubkey Their funding pubkey
     * @return 2-of-2 multisig script
     */
    static CScript DeriveFundingScript(
        const wallet::CPubKey& local_funding_pubkey,
        const wallet::CPubKey& remote_funding_pubkey);

    /**
     * Generate channel secrets from an HD seed and channel index.
     *
     * @param master_seed HD master seed
     * @param channel_index Unique channel index
     * @return Channel secret keys
     */
    static ChannelSecrets GenerateChannelSecrets(
        const std::vector<uint8_t>& master_seed,
        uint64_t channel_index);

    /**
     * Compute obscured commitment number.
     *
     * The commitment number in the locktime field is XORed with a value
     * derived from both parties' payment basepoints for privacy.
     *
     * @param local_payment_basepoint Local payment basepoint
     * @param remote_payment_basepoint Remote payment basepoint
     * @return 6-byte obscuring factor
     */
    static uint64_t ComputeCommitmentObscuringFactor(
        const wallet::CPubKey& local_payment_basepoint,
        const wallet::CPubKey& remote_payment_basepoint);

    /**
     * Obscure a commitment number.
     */
    static uint64_t ObscureCommitmentNumber(
        uint64_t commitment_number,
        uint64_t obscuring_factor);

    /**
     * Recover commitment number from obscured value.
     */
    static uint64_t UnobscureCommitmentNumber(
        uint64_t obscured,
        uint64_t obscuring_factor);

private:
    /**
     * SHA256 tagged hash for Lightning key derivation.
     */
    static uint256 TaggedHash(const std::string& tag, const std::vector<uint8_t>& data);
};

/**
 * Channel key manager.
 *
 * Manages key derivation and storage for a single channel.
 */
class ChannelKeyManager {
public:
    ChannelKeyManager() = default;

    /**
     * Initialize from HD seed and channel index.
     */
    bool Initialize(const std::vector<uint8_t>& master_seed, uint64_t channel_index);

    /**
     * Initialize from existing secrets (recovery).
     */
    bool InitializeFromSecrets(const ChannelSecrets& secrets,
                               const CommitmentSecretGenerator& secret_gen);

    /**
     * Get our basepoints.
     */
    const ChannelBasepoints& GetBasepoints() const { return m_basepoints; }

    /**
     * Get our secrets.
     */
    const ChannelSecrets& GetSecrets() const { return m_secrets; }

    /**
     * Get the commitment secret generator.
     */
    const CommitmentSecretGenerator& GetSecretGenerator() const { return m_secret_gen; }

    /**
     * Set remote basepoints.
     */
    void SetRemoteBasepoints(const ChannelBasepoints& remote);

    /**
     * Get remote basepoints.
     */
    const ChannelBasepoints& GetRemoteBasepoints() const { return m_remote_basepoints; }

    /**
     * Get the per-commitment secret for a commitment number.
     */
    uint256 GetPerCommitmentSecret(uint64_t commitment_number) const;

    /**
     * Get the per-commitment point for a commitment number.
     */
    uint256 GetPerCommitmentPoint(uint64_t commitment_number) const;

    /**
     * Derive keys for a local commitment transaction.
     */
    PerCommitmentKeys DeriveLocalCommitmentKeys(uint64_t commitment_number) const;

    /**
     * Derive keys for a remote commitment transaction.
     */
    PerCommitmentKeys DeriveRemoteCommitmentKeys(
        uint64_t commitment_number,
        const uint256& remote_per_commitment_point) const;

    /**
     * Store a revealed per-commitment secret from the remote party.
     */
    bool StoreRemoteSecret(uint64_t commitment_number, const uint256& secret);

    /**
     * Check if we can derive the revocation key for an old commitment.
     */
    bool CanRevoke(uint64_t commitment_number) const;

    /**
     * Get the remote party's per-commitment secret for an old commitment.
     * Returns the secret if we have it stored, otherwise returns null.
     */
    std::optional<uint256> GetRemoteSecret(uint64_t commitment_number) const;

    /**
     * Get the remote party's per-commitment point for a commitment.
     *
     * Per-commitment points are received during channel operation:
     * - First point (index 0) in accept_channel/open_channel
     * - Second point (index 1) in channel_ready
     * - Subsequent points in revoke_and_ack (next_per_commitment_point)
     *
     * @param commitment_number The commitment index
     * @return The per-commitment point, or nullopt if not stored
     */
    std::optional<uint256> GetRemotePerCommitmentPoint(uint64_t commitment_number) const;

    /**
     * Derive the revocation keypair for a revoked remote commitment.
     *
     * This requires us to have the per-commitment secret for that commitment.
     * We use our revocation basepoint secret + their revealed per-commitment secret.
     *
     * @param commitment_number The revoked commitment number
     * @return The full revocation keypair, or invalid key if we don't have the secret
     */
    wallet::CKey DeriveRevocationKey(uint64_t commitment_number) const;

    /**
     * Compute the revocation pubkey for a local commitment.
     *
     * For our own commitments, we know our per-commitment secret, so we can
     * compute the revocation pubkey that the counterparty will eventually use.
     * This pubkey is used in the commitment transaction output.
     *
     * @param commitment_number The commitment number
     * @return The revocation pubkey
     */
    wallet::CPubKey GetRevocationPubKey(uint64_t commitment_number) const;

    /**
     * Get the funding script for this channel.
     */
    CScript GetFundingScript() const;

    /**
     * Get the commitment obscuring factor.
     */
    uint64_t GetObscuringFactor() const { return m_obscuring_factor; }

private:
    ChannelSecrets m_secrets;
    ChannelBasepoints m_basepoints;
    ChannelBasepoints m_remote_basepoints;
    CommitmentSecretGenerator m_secret_gen;
    CommitmentSecretStorage m_remote_secrets;
    uint64_t m_obscuring_factor{0};
    bool m_initialized{false};
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_KEYS_H
