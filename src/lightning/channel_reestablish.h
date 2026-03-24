// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_CHANNEL_REESTABLISH_H
#define INTCOIN_LIGHTNING_CHANNEL_REESTABLISH_H

#include <lightning/channel.h>
#include <lightning/commitment.h>
#include <primitives/uint256.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lightning {

/**
 * Result of channel reestablishment.
 */
enum class ReestablishResult {
    OK,                         // Successfully reestablished
    NEED_RETRANSMIT_COMMITMENT, // Must retransmit commitment_signed
    NEED_RETRANSMIT_REVOKE,     // Must retransmit revoke_and_ack
    DATA_LOSS_DETECTED,         // Remote is ahead - we lost data
    REMOTE_DATA_LOSS,           // We are ahead - they lost data
    INVALID_SECRET,             // Invalid per-commitment secret
    COMMITMENT_MISMATCH,        // Commitment numbers don't match expected
    INVALID_STATE,              // Channel not in valid state for reestablish
    STALE_COMMITMENT_POINT      // Per-commitment point doesn't match
};

/**
 * Data required for channel reestablishment per BOLT #2.
 */
struct ReestablishData {
    ChannelId channel_id;
    uint64_t next_commitment_number{0};      // Next commitment we expect to receive
    uint64_t next_revocation_number{0};      // Next revocation we expect to receive
    uint256 your_last_per_commitment_secret; // Last secret we received (or zeros)
    uint256 my_current_per_commitment_point; // Our current per-commitment point

    // Optional: next_funding_txid for splicing
    std::optional<uint256> next_funding_txid;
};

/**
 * Actions to take after reestablishment.
 */
struct ReestablishActions {
    bool retransmit_commitment_signed{false};
    bool retransmit_revoke_and_ack{false};
    bool retransmit_channel_ready{false};
    bool force_close{false};
    bool wait_for_remote{false};

    std::vector<std::vector<uint8_t>> pending_htlc_updates;
    std::optional<std::vector<uint8_t>> commitment_signature;
    std::optional<uint256> revocation_secret;
    std::optional<uint256> next_per_commitment_point;

    std::string error_message;
};

/**
 * Channel reestablishment handler per BOLT #2.
 *
 * Handles the channel_reestablish message exchange after reconnection
 * to synchronize channel state between peers.
 */
class ChannelReestablisher {
public:
    ChannelReestablisher() = default;

    /**
     * Generate our reestablish data to send to peer.
     *
     * @param channel The channel to reestablish
     * @return ReestablishData to send
     */
    static ReestablishData GenerateReestablishData(const Channel& channel);

    /**
     * Process received reestablish data from peer.
     *
     * Compares local and remote commitment numbers to determine
     * what retransmissions are needed.
     *
     * @param channel The channel being reestablished
     * @param remote_data Data received from peer
     * @param actions Output actions to take
     * @return Result of reestablishment
     */
    static ReestablishResult ProcessReestablish(
        Channel& channel,
        const ReestablishData& remote_data,
        ReestablishActions& actions);

    /**
     * Validate the per-commitment secret from remote.
     *
     * Per BOLT #2, if your_last_per_commitment_secret is not all zeros,
     * we must verify it matches the expected secret.
     *
     * @param channel The channel
     * @param secret The secret to validate
     * @param expected_index The commitment index for this secret
     * @return True if valid
     */
    static bool ValidatePerCommitmentSecret(
        const Channel& channel,
        const uint256& secret,
        uint64_t expected_index);

    /**
     * Check if we have data loss (remote is ahead).
     *
     * @param local_next_commitment Our next commitment number
     * @param remote_next_revocation Their next revocation number
     * @return True if we appear to have lost data
     */
    static bool DetectDataLoss(
        uint64_t local_next_commitment,
        uint64_t remote_next_revocation);

    /**
     * Check if remote has data loss (we are ahead).
     *
     * @param local_next_revocation Our next revocation number
     * @param remote_next_commitment Their next commitment number
     * @return True if remote appears to have lost data
     */
    static bool DetectRemoteDataLoss(
        uint64_t local_next_revocation,
        uint64_t remote_next_commitment);

    /**
     * Generate warning for data loss scenario.
     *
     * Per BOLT #2, if data loss is detected, we should warn the peer
     * before closing the channel.
     *
     * @param data_loss_detected Whether we lost data
     * @param remote_data_loss Whether remote lost data
     * @return Warning message
     */
    static std::string GenerateDataLossWarning(
        bool data_loss_detected,
        bool remote_data_loss);
};

/**
 * Data loss protection state per BOLT #2.
 *
 * Stores information needed to recover from data loss scenarios.
 */
struct DataLossProtection {
    // The per-commitment point from our first commitment
    uint256 first_per_commitment_point;

    // Per-commitment secret storage (shachain)
    CommitmentSecretStore secret_store;

    // Last known commitment number (for detecting data loss)
    uint64_t last_known_commitment{0};

    // Whether option_data_loss_protect was negotiated
    bool negotiated{false};

    /**
     * Store commitment point at channel open for data loss recovery.
     */
    void StoreFirstCommitmentPoint(const uint256& point) {
        first_per_commitment_point = point;
    }

    /**
     * Update after each successful revocation.
     */
    void OnRevocationReceived(uint64_t commitment_number, const uint256& secret) {
        secret_store.InsertSecret(secret, commitment_number);
        last_known_commitment = commitment_number + 1;
    }

    /**
     * Get secret for a given commitment number (if we have it).
     */
    std::optional<uint256> GetSecret(uint64_t commitment_number) const {
        return secret_store.GetSecret(commitment_number);
    }
};

/**
 * Commitment secret store using shachain per BOLT #3.
 *
 * Stores up to 2^48 secrets using only O(48) storage via
 * the shachain derivation mechanism.
 */
class CommitmentSecretStore {
public:
    CommitmentSecretStore() = default;

    /**
     * Insert a new secret at the given index.
     *
     * @param secret The per-commitment secret
     * @param index The commitment number (index in sequence)
     * @return True if successfully inserted
     */
    bool InsertSecret(const uint256& secret, uint64_t index);

    /**
     * Get a previously stored secret.
     *
     * @param index The commitment number
     * @return The secret if available
     */
    std::optional<uint256> GetSecret(uint64_t index) const;

    /**
     * Derive a secret from stored state.
     *
     * Uses shachain derivation to compute any secret from
     * the minimal stored state.
     *
     * @param index The commitment number to derive
     * @return The derived secret
     */
    uint256 DeriveSecret(uint64_t index) const;

    /**
     * Verify that a secret matches the expected derivation.
     *
     * @param secret The secret to verify
     * @param index The expected index
     * @return True if secret is valid for index
     */
    bool VerifySecret(const uint256& secret, uint64_t index) const;

    /**
     * Get the number of stored secrets.
     */
    size_t GetSecretCount() const { return m_secret_count; }

    /**
     * Get the lowest index we have a secret for.
     */
    uint64_t GetLowestIndex() const { return m_lowest_index; }

private:
    // Shachain storage: O(48) secrets for 2^48 possible indices
    static constexpr size_t MAX_STORED = 49;
    std::array<uint256, MAX_STORED> m_secrets;
    std::array<uint64_t, MAX_STORED> m_indices;
    std::array<bool, MAX_STORED> m_valid;
    size_t m_secret_count{0};
    uint64_t m_lowest_index{UINT64_MAX};

    // Shachain derivation helper
    static uint256 DeriveFromSeed(const uint256& seed, uint64_t index);
    static int CountTrailingZeros(uint64_t index);
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_CHANNEL_REESTABLISH_H
