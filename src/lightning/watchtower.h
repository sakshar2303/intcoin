// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_WATCHTOWER_H
#define INTCOIN_LIGHTNING_WATCHTOWER_H

#include <lightning/channel.h>
#include <lightning/commitment.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <storage/db.h>

#include <atomic>
#include <filesystem>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace lightning {

/**
 * Watchtower state data for a single commitment.
 *
 * Contains the information needed to construct a penalty transaction
 * if this commitment is broadcast after being revoked.
 */
struct WatchtowerState {
    ChannelId channel_id;
    uint64_t commitment_number{0};

    // Revocation data
    uint256 per_commitment_secret;

    // Channel parameters needed to build penalty tx
    CAmount to_local_mint{0};
    CAmount to_remote_mint{0};
    std::vector<HTLC> htlcs;

    // Fee information
    uint32_t feerate_per_kw{0};

    // Penalty destination
    CScript penalty_script;

    // Timestamp when state was registered
    int64_t timestamp{0};

    // Hint for finding the commitment tx (first 16 bytes of txid)
    std::array<uint8_t, 16> txid_hint{};

    /**
     * Compute the txid hint from a commitment transaction.
     */
    static std::array<uint8_t, 16> ComputeTxidHint(const CTransaction& tx);

    /**
     * Check if a transaction matches our txid hint.
     */
    bool MatchesTxidHint(const CTransaction& tx) const;

    /**
     * Serialize to bytes.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from bytes.
     */
    static std::optional<WatchtowerState> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Result of penalty transaction creation.
 */
struct PenaltyResult {
    bool success{false};
    CTransactionRef penalty_tx;
    CAmount recovered_amount{0};
    std::string error;
};

/**
 * Watchtower callback types.
 */
using BreachCallback = std::function<void(const ChannelId&, const CTransaction& penalty_tx)>;
using BroadcastCallback = std::function<bool(const CTransaction& tx)>;

/**
 * Signing context for penalty transaction inputs.
 */
struct PenaltySigningContext {
    ChannelId channel_id;
    uint256 per_commitment_secret;
    size_t input_index;
    CAmount input_amount;           // Value of the output being spent
    CScript witness_script;         // Witness script for sighash computation
    bool is_htlc{false};            // True if this is an HTLC output
    std::optional<uint256> payment_hash;  // For HTLC outputs
};

/**
 * Signing callback for penalty transactions.
 * Takes: signing context, transaction to sign
 * Returns: signed transaction or nullopt on failure
 */
using SigningCallback = std::function<std::optional<CTransactionRef>(
    const PenaltySigningContext& context,
    const CMutableTransaction& mtx)>;

/**
 * Watchtower client configuration.
 */
struct WatchtowerClientConfig {
    // Maximum number of states to store per channel
    size_t max_states_per_channel{1000};

    // Whether to automatically broadcast penalty txs
    bool auto_broadcast{true};

    // Fee multiplier for penalty transactions
    double penalty_fee_multiplier{2.0};

    // Minimum penalty fee rate (int/vB)
    uint32_t min_penalty_feerate{10};
};

/**
 * Local watchtower client.
 *
 * Monitors the blockchain for revoked commitment broadcasts and
 * constructs penalty transactions to recover funds.
 *
 * This is a "local" watchtower that runs in the same process as
 * the Lightning node. For high-availability, users can also use
 * external watchtower services.
 */
class WatchtowerClient {
public:
    WatchtowerClient();
    ~WatchtowerClient();

    /**
     * Initialize the watchtower.
     *
     * @param config Configuration options
     * @param db_path Path to watchtower database
     * @return true on success
     */
    bool Initialize(const WatchtowerClientConfig& config,
                    const std::string& db_path = "");

    /**
     * Shutdown the watchtower.
     */
    void Shutdown();

    // ========================================================================
    // State Registration
    // ========================================================================

    /**
     * Register a revoked commitment state.
     *
     * Called when receiving revoke_and_ack from the counterparty.
     *
     * @param channel_id Channel identifier
     * @param commitment_number Revoked commitment number
     * @param per_commitment_secret The revealed per-commitment secret
     * @param state Additional state for building penalty tx
     * @return true on success
     */
    bool RegisterRevokedState(
        const ChannelId& channel_id,
        uint64_t commitment_number,
        const uint256& per_commitment_secret,
        const WatchtowerState& state);

    /**
     * Register a channel for monitoring.
     *
     * @param channel_id Channel identifier
     * @param local_basepoints Our basepoints
     * @param remote_basepoints Their basepoints
     * @param penalty_script Script for penalty outputs
     * @return true on success
     */
    bool RegisterChannel(
        const ChannelId& channel_id,
        const ChannelBasepoints& local_basepoints,
        const ChannelBasepoints& remote_basepoints,
        const CScript& penalty_script);

    /**
     * Unregister a channel (e.g., after cooperative close).
     *
     * @param channel_id Channel to unregister
     */
    void UnregisterChannel(const ChannelId& channel_id);

    // ========================================================================
    // Breach Detection
    // ========================================================================

    /**
     * Check if a transaction is a revoked commitment.
     *
     * @param tx Transaction to check
     * @return Optional state if this is a revoked commitment
     */
    std::optional<WatchtowerState> CheckForBreach(const CTransaction& tx);

    /**
     * Process a new block for breach detection.
     *
     * @param block_hash Block hash
     * @param transactions Transactions in the block
     * @return List of detected breaches
     */
    std::vector<WatchtowerState> ProcessBlock(
        const uint256& block_hash,
        const std::vector<CTransaction>& transactions);

    /**
     * Build a penalty transaction for a detected breach.
     *
     * @param state Revoked state
     * @param revoked_tx The broadcast revoked commitment
     * @return Penalty transaction result
     */
    PenaltyResult BuildPenaltyTransaction(
        const WatchtowerState& state,
        const CTransaction& revoked_tx);

    // ========================================================================
    // Callbacks
    // ========================================================================

    /**
     * Set callback for breach detection.
     */
    void SetBreachCallback(BreachCallback callback) {
        m_breach_callback = std::move(callback);
    }

    /**
     * Set callback for broadcasting transactions.
     */
    void SetBroadcastCallback(BroadcastCallback callback) {
        m_broadcast_callback = std::move(callback);
    }

    /**
     * Set callback for signing penalty transactions.
     */
    void SetSigningCallback(SigningCallback callback) {
        m_signing_callback = std::move(callback);
    }

    // ========================================================================
    // Statistics
    // ========================================================================

    /**
     * Get number of monitored channels.
     */
    size_t GetMonitoredChannelCount() const;

    /**
     * Get total number of stored states.
     */
    size_t GetTotalStateCount() const;

    /**
     * Get number of states for a channel.
     */
    size_t GetChannelStateCount(const ChannelId& channel_id) const;

    /**
     * Get storage size in bytes.
     */
    size_t GetStorageSize() const;

private:
    struct ChannelMonitor {
        ChannelId channel_id;
        ChannelBasepoints local_basepoints;
        ChannelBasepoints remote_basepoints;
        CScript penalty_script;

        // Map from txid_hint to revoked state
        std::map<std::array<uint8_t, 16>, WatchtowerState> revoked_states;
    };

    WatchtowerClientConfig m_config;
    std::map<ChannelId, ChannelMonitor> m_monitors;
    mutable std::mutex m_mutex;

    BreachCallback m_breach_callback;
    BroadcastCallback m_broadcast_callback;
    SigningCallback m_signing_callback;

    std::unique_ptr<storage::IDatabase> m_db;
    std::filesystem::path m_db_path;

    std::atomic<bool> m_initialized{false};

    // Build penalty for to_local output
    std::optional<CTxIn> BuildToLocalPenaltyInput(
        const WatchtowerState& state,
        const CTransaction& revoked_tx,
        const ChannelMonitor& monitor);

    // Build penalty for HTLC outputs
    std::vector<CTxIn> BuildHtlcPenaltyInputs(
        const WatchtowerState& state,
        const CTransaction& revoked_tx,
        const ChannelMonitor& monitor);

    // Derive revocation key from secret
    wallet::CPubKey DeriveRevocationPubKey(
        const uint256& per_commitment_secret,
        const ChannelBasepoints& basepoints);

    // Prune old states to stay within limits
    void PruneOldStates(ChannelMonitor& monitor);

    // Persistence methods
    bool LoadFromDatabase();
    bool SaveToDatabase();
    bool SaveChannelMonitor(const ChannelId& channel_id, const ChannelMonitor& monitor);
    bool LoadChannelMonitor(const std::vector<uint8_t>& key, ChannelMonitor& monitor);
};

/**
 * External watchtower server configuration.
 *
 * For running a watchtower service that monitors on behalf of
 * multiple clients.
 */
struct WatchtowerServerConfig {
    // Network bind address
    std::string bind_address{"127.0.0.1"};
    uint16_t port{9911};

    // Maximum clients
    size_t max_clients{1000};

    // Maximum states per client
    size_t max_states_per_client{10000};

    // Fee for watchtower service (percentage of recovered funds)
    double service_fee_percent{1.0};

    // Whether to require payment for registration
    bool require_payment{false};
};

/**
 * Encrypted state blob for external watchtower.
 *
 * The client encrypts the penalty transaction data so the
 * watchtower cannot learn channel details until a breach occurs.
 */
struct EncryptedBlob {
    // Encryption uses breach_hint as key derivation input
    std::array<uint8_t, 16> breach_hint;  // First 16 bytes of revoked tx hash
    std::vector<uint8_t> encrypted_data;  // Encrypted penalty tx data

    /**
     * Encrypt a watchtower state.
     *
     * @param state State to encrypt
     * @param revoked_txid The revoked commitment txid
     * @return Encrypted blob
     */
    static EncryptedBlob Encrypt(const WatchtowerState& state,
                                  const uint256& revoked_txid);

    /**
     * Decrypt using the breach transaction.
     *
     * @param breach_tx The detected breach transaction
     * @return Decrypted state or nullopt if decryption fails
     */
    std::optional<WatchtowerState> Decrypt(const CTransaction& breach_tx) const;
};

/**
 * External watchtower server.
 *
 * Accepts encrypted state blobs from clients and monitors the
 * blockchain for matching transactions.
 */
class WatchtowerServer {
public:
    WatchtowerServer();
    ~WatchtowerServer();

    /**
     * Initialize the server.
     */
    bool Initialize(const WatchtowerServerConfig& config,
                    const std::string& db_path);

    /**
     * Start accepting connections.
     */
    bool Start();

    /**
     * Stop the server.
     */
    void Stop();

    /**
     * Register an encrypted blob.
     *
     * @param client_id Client identifier
     * @param blob Encrypted state blob
     * @return true on success
     */
    bool RegisterBlob(const uint256& client_id, const EncryptedBlob& blob);

    /**
     * Check a transaction against all registered blobs.
     *
     * @param tx Transaction to check
     * @return Matched blobs that need penalty broadcast
     */
    std::vector<std::pair<uint256, EncryptedBlob>> CheckTransaction(
        const CTransaction& tx);

    /**
     * Get statistics.
     */
    struct Stats {
        size_t client_count{0};
        size_t blob_count{0};
        size_t breaches_detected{0};
        size_t penalties_broadcast{0};
        CAmount total_recovered{0};
    };
    Stats GetStats() const;

private:
    WatchtowerServerConfig m_config;

    // Map from breach_hint to (client_id, encrypted_blob)
    std::multimap<std::array<uint8_t, 16>,
                  std::pair<uint256, EncryptedBlob>> m_blobs;

    std::set<uint256> m_clients;
    Stats m_stats;

    std::unique_ptr<storage::IDatabase> m_db;
    std::filesystem::path m_db_path;

    mutable std::mutex m_mutex;
    std::atomic<bool> m_running{false};

    // Persistence methods
    bool LoadFromDatabase();
    bool SaveToDatabase();
    bool SaveBlob(const uint256& client_id, const EncryptedBlob& blob);
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_WATCHTOWER_H
