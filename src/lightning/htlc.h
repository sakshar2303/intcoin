// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_HTLC_H
#define INTCOIN_LIGHTNING_HTLC_H

#include <consensus/amount.h>
#include <primitives/uint256.h>
#include <script/script.h>
#include <wallet/wallet.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace lightning {

/**
 * HTLC direction from our perspective.
 */
enum class HtlcDirection {
    OFFERED,   // We are offering (sending)
    RECEIVED   // We are receiving
};

/**
 * HTLC state in the channel.
 */
enum class HtlcState {
    // Local states
    LOCAL_PROPOSED,      // We proposed, not yet committed
    LOCAL_COMMITTED,     // Committed in our commitment tx
    LOCAL_IRREVOCABLY_COMMITTED,  // Revocation received

    // Remote states
    REMOTE_PROPOSED,     // They proposed, not yet committed
    REMOTE_COMMITTED,    // Committed in their commitment tx
    REMOTE_IRREVOCABLY_COMMITTED,  // We sent revocation

    // Terminal states
    FULFILLED,           // Payment received (preimage revealed)
    FAILED,              // Payment failed (timeout or fail message)
    REMOVED              // Removed from commitment
};

/**
 * Hash Time-Locked Contract (HTLC) data.
 *
 * Represents a conditional payment in a Lightning channel.
 */
struct HTLC {
    uint64_t id{0};                  // Unique ID within the channel
    HtlcDirection direction;         // Offered or received
    CAmount amount_mint{0};          // Amount in milli-INT (mint)
    uint256 payment_hash;            // SHA256 hash of the preimage
    uint32_t cltv_expiry{0};         // Absolute timeout (block height)
    uint256 payment_preimage;        // Revealed when fulfilled
    HtlcState state{HtlcState::LOCAL_PROPOSED};

    // Onion routing data (for forwarding)
    std::vector<uint8_t> onion_blob;

    // Tracking
    uint64_t add_commitment_number{0};     // Commitment when added
    uint64_t remove_commitment_number{0};  // Commitment when removed

    /**
     * Check if HTLC is in a pending state.
     */
    bool IsPending() const {
        return state != HtlcState::FULFILLED &&
               state != HtlcState::FAILED &&
               state != HtlcState::REMOVED;
    }

    /**
     * Check if HTLC is irrevocably committed.
     */
    bool IsIrrevocablyCommitted() const {
        return state == HtlcState::LOCAL_IRREVOCABLY_COMMITTED ||
               state == HtlcState::REMOTE_IRREVOCABLY_COMMITTED;
    }

    /**
     * Get the amount in base units (rounded down from mint).
     */
    CAmount GetAmountBase() const {
        return amount_mint / 1000;
    }

    /**
     * Check if HTLC has timed out at given height.
     */
    bool IsExpired(uint32_t current_height) const {
        return current_height >= cltv_expiry;
    }
};

/**
 * HTLC output in a commitment transaction.
 */
struct HtlcOutput {
    uint64_t htlc_id{0};
    HtlcDirection direction;
    CAmount amount_base{0};
    uint256 payment_hash;
    uint32_t cltv_expiry{0};
    uint32_t output_index{0};  // Index in the commitment tx

    // The script for this HTLC output
    CScript witness_script;
};

/**
 * HTLC script builder.
 *
 * Creates the witness scripts for HTLC outputs per BOLT #3.
 */
class HtlcScriptBuilder {
public:
    /**
     * Build an offered HTLC script (we are sending).
     *
     * The output can be spent:
     * 1. By remote with preimage + their signature (payment success)
     * 2. By us after CLTV timeout + our signature (payment timeout)
     * 3. By anyone with revocation key (if we broadcast old state)
     *
     * @param revocation_pubkey Revocation pubkey for this commitment
     * @param local_htlc_pubkey Our HTLC pubkey
     * @param remote_htlc_pubkey Their HTLC pubkey
     * @param payment_hash The payment hash
     * @param cltv_expiry Absolute timeout
     * @return HTLC witness script
     */
    static CScript BuildOfferedHtlcScript(
        const wallet::CPubKey& revocation_pubkey,
        const wallet::CPubKey& local_htlc_pubkey,
        const wallet::CPubKey& remote_htlc_pubkey,
        const uint256& payment_hash,
        uint32_t cltv_expiry);

    /**
     * Build a received HTLC script (we are receiving).
     *
     * The output can be spent:
     * 1. By us with preimage + our signature (payment success)
     * 2. By remote after CLTV timeout + their signature (payment timeout)
     * 3. By anyone with revocation key (if we broadcast old state)
     *
     * @param revocation_pubkey Revocation pubkey for this commitment
     * @param local_htlc_pubkey Our HTLC pubkey
     * @param remote_htlc_pubkey Their HTLC pubkey
     * @param payment_hash The payment hash
     * @param cltv_expiry Absolute timeout
     * @return HTLC witness script
     */
    static CScript BuildReceivedHtlcScript(
        const wallet::CPubKey& revocation_pubkey,
        const wallet::CPubKey& local_htlc_pubkey,
        const wallet::CPubKey& remote_htlc_pubkey,
        const uint256& payment_hash,
        uint32_t cltv_expiry);

    /**
     * Build HTLC-success transaction script.
     *
     * When we successfully claim an HTLC (received direction),
     * we spend via a 2nd-stage transaction.
     *
     * @param revocation_pubkey Revocation pubkey
     * @param local_delayed_pubkey Our delayed payment pubkey
     * @param to_self_delay CSV delay in blocks
     * @return HTLC-success script
     */
    static CScript BuildHtlcSuccessScript(
        const wallet::CPubKey& revocation_pubkey,
        const wallet::CPubKey& local_delayed_pubkey,
        uint16_t to_self_delay);

    /**
     * Build HTLC-timeout transaction script.
     *
     * When an offered HTLC times out, we spend via a 2nd-stage transaction.
     *
     * @param revocation_pubkey Revocation pubkey
     * @param local_delayed_pubkey Our delayed payment pubkey
     * @param to_self_delay CSV delay in blocks
     * @return HTLC-timeout script
     */
    static CScript BuildHtlcTimeoutScript(
        const wallet::CPubKey& revocation_pubkey,
        const wallet::CPubKey& local_delayed_pubkey,
        uint16_t to_self_delay);

    /**
     * Build witness for spending an offered HTLC via timeout.
     *
     * @param local_sig Our signature
     * @param remote_sig Their signature
     * @param witness_script The HTLC witness script
     * @return Witness stack
     */
    static std::vector<std::vector<uint8_t>> BuildOfferedHtlcTimeoutWitness(
        const std::vector<uint8_t>& local_sig,
        const std::vector<uint8_t>& remote_sig,
        const CScript& witness_script);

    /**
     * Build witness for spending a received HTLC via preimage.
     *
     * @param local_sig Our signature
     * @param remote_sig Their signature
     * @param preimage The payment preimage
     * @param witness_script The HTLC witness script
     * @return Witness stack
     */
    static std::vector<std::vector<uint8_t>> BuildReceivedHtlcSuccessWitness(
        const std::vector<uint8_t>& local_sig,
        const std::vector<uint8_t>& remote_sig,
        const uint256& preimage,
        const CScript& witness_script);

    /**
     * Build witness for spending via revocation key.
     *
     * @param revocation_sig Signature with revocation key
     * @param witness_script The HTLC witness script
     * @return Witness stack
     */
    static std::vector<std::vector<uint8_t>> BuildRevocationWitness(
        const std::vector<uint8_t>& revocation_sig,
        const CScript& witness_script);

    /**
     * Compute the payment hash from a preimage.
     */
    static uint256 ComputePaymentHash(const uint256& preimage);

    /**
     * Generate a random preimage.
     */
    static uint256 GeneratePreimage();

    /**
     * Verify a preimage matches a payment hash.
     */
    static bool VerifyPreimage(const uint256& preimage, const uint256& payment_hash);
};

/**
 * HTLC manager for a channel.
 *
 * Tracks all HTLCs in the channel and their states.
 */
class HtlcManager {
public:
    static constexpr size_t MAX_ACCEPTED_HTLCS = 483;  // Per BOLT #2
    static constexpr CAmount MIN_HTLC_MINT = 1;        // 1 milli-INT (mint)
    static constexpr CAmount MAX_HTLC_VALUE_IN_FLIGHT_MINT = 100000000000;  // 1000 INT

    HtlcManager() = default;

    /**
     * Initialize with channel parameters.
     */
    void Initialize(CAmount max_htlc_value_in_flight_mint,
                    size_t max_accepted_htlcs,
                    CAmount htlc_minimum_mint);

    /**
     * Add a new outgoing HTLC (we are sending).
     *
     * @param amount_mint Amount in milli-INT (mint)
     * @param payment_hash Payment hash
     * @param cltv_expiry Absolute timeout
     * @param onion_blob Onion routing data
     * @return HTLC ID or nullopt if failed
     */
    std::optional<uint64_t> AddOutgoingHtlc(
        CAmount amount_mint,
        const uint256& payment_hash,
        uint32_t cltv_expiry,
        const std::vector<uint8_t>& onion_blob = {});

    /**
     * Add a new incoming HTLC (we are receiving).
     *
     * @param id HTLC ID from the remote
     * @param amount_mint Amount in milli-INT (mint)
     * @param payment_hash Payment hash
     * @param cltv_expiry Absolute timeout
     * @param onion_blob Onion routing data
     * @return True if accepted
     */
    bool AddIncomingHtlc(
        uint64_t id,
        CAmount amount_mint,
        const uint256& payment_hash,
        uint32_t cltv_expiry,
        const std::vector<uint8_t>& onion_blob = {});

    /**
     * Fulfill an HTLC with a preimage.
     *
     * @param id HTLC ID
     * @param preimage Payment preimage
     * @return True if fulfilled
     */
    bool FulfillHtlc(uint64_t id, const uint256& preimage);

    /**
     * Fail an HTLC.
     *
     * @param id HTLC ID
     * @param reason Failure reason (onion error)
     * @return True if failed
     */
    bool FailHtlc(uint64_t id, const std::vector<uint8_t>& reason = {});

    /**
     * Get an HTLC by ID.
     */
    const HTLC* GetHtlc(uint64_t id) const;

    /**
     * Get all pending HTLCs.
     */
    std::vector<const HTLC*> GetPendingHtlcs() const;

    /**
     * Get HTLCs for commitment transaction.
     *
     * Returns HTLCs that should be included in the commitment at
     * the given commitment number.
     */
    std::vector<const HTLC*> GetHtlcsForCommitment(
        uint64_t commitment_number,
        bool local_commitment) const;

    /**
     * Update HTLC states after commitment signed.
     */
    void OnCommitmentSigned(uint64_t commitment_number, bool local);

    /**
     * Update HTLC states after revocation.
     */
    void OnRevocationReceived(uint64_t commitment_number);

    /**
     * Get total value of pending HTLCs (offered + received).
     */
    CAmount GetTotalPendingMint() const;

    /**
     * Get total value of offered (outgoing) HTLCs.
     */
    CAmount GetTotalOfferedMint() const;

    /**
     * Get total value of received (incoming) HTLCs.
     */
    CAmount GetTotalReceivedMint() const;

    /**
     * Get number of pending HTLCs.
     */
    size_t GetPendingCount() const;

    /**
     * Check if we can add another HTLC.
     */
    bool CanAddHtlc(CAmount amount_mint) const;

    /**
     * Get HTLCs that have timed out at given height.
     */
    std::vector<const HTLC*> GetTimedOutHtlcs(uint32_t current_height) const;

    /**
     * Clean up removed HTLCs.
     */
    void PruneRemovedHtlcs();

private:
    std::vector<HTLC> m_htlcs;
    uint64_t m_next_htlc_id{0};

    // Channel limits
    CAmount m_max_htlc_value_in_flight_mint{MAX_HTLC_VALUE_IN_FLIGHT_MINT};
    size_t m_max_accepted_htlcs{MAX_ACCEPTED_HTLCS};
    CAmount m_htlc_minimum_mint{MIN_HTLC_MINT};
};

/**
 * Payment hash/preimage pair for invoice generation.
 */
struct PaymentSecret {
    uint256 preimage;
    uint256 payment_hash;

    PaymentSecret();
    explicit PaymentSecret(const uint256& preimage);

    bool IsValid() const { return !preimage.IsNull(); }
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_HTLC_H
