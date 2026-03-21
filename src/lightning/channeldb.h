// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_CHANNELDB_H
#define INTCOIN_LIGHTNING_CHANNELDB_H

#include <lightning/channel.h>
#include <lightning/keys.h>
#include <lightning/router.h>
#include <primitives/uint256.h>
#include <storage/db.h>

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace lightning {

/**
 * HTLC state for database persistence.
 */
enum class HTLCState : uint8_t {
    ADD_PENDING,        // Local add, waiting for commitment
    ADD_ACKED,          // Remote acknowledged our add
    REMOVE_PENDING,     // Local remove (settle/fail), waiting for commitment
    FULFILLED,          // Successfully settled
    FAILED              // Failed/timed out
};

/**
 * Database keys for Lightning data.
 */
namespace DBKeys {
    // Channel data
    constexpr char CHANNEL_PREFIX = 'C';
    constexpr char CHANNEL_STATE_PREFIX = 'S';
    constexpr char CHANNEL_HTLC_PREFIX = 'H';
    constexpr char CHANNEL_REVOCATION_PREFIX = 'R';

    // Peer data
    constexpr char PEER_PREFIX = 'P';

    // Network graph
    constexpr char GRAPH_NODE_PREFIX = 'N';
    constexpr char GRAPH_CHANNEL_PREFIX = 'G';
    constexpr char GRAPH_POLICY_PREFIX = 'Y';

    // Payment data
    constexpr char PAYMENT_PREFIX = 'M';
    constexpr char INVOICE_PREFIX = 'I';

    // Metadata
    constexpr char META_PREFIX = 'Z';
    constexpr char DB_VERSION_KEY[] = "version";
}

/**
 * Persisted channel data.
 *
 * Note: Keys are stored separately via the key manager. This struct
 * contains only serializable channel state.
 */
struct ChannelData {
    ChannelId channel_id;
    ChannelState state{ChannelState::CLOSED};

    // Funding info
    COutPoint funding_outpoint;
    CAmount funding_satoshis{0};
    CAmount push_mint{0};
    CAmount local_balance_mint{0};
    CAmount remote_balance_mint{0};

    // Commitment state
    uint64_t local_commitment_number{0};
    uint64_t remote_commitment_number{0};
    uint256 local_per_commitment_point;
    uint256 remote_per_commitment_point;

    // Fees
    uint32_t feerate_per_kw{0};
    CAmount local_reserve_satoshis{0};
    CAmount remote_reserve_satoshis{0};

    // Peer info
    wallet::CPubKey remote_node_id;

    // Timestamps
    int64_t created_time{0};
    int64_t last_update_time{0};

    // Short channel ID (after funding confirmed)
    std::optional<ShortChannelId> short_channel_id;
};

/**
 * Persisted HTLC data.
 */
struct HTLCData {
    uint64_t htlc_id;
    ChannelId channel_id;
    uint256 payment_hash;
    CAmount amount_mint;
    uint32_t cltv_expiry;
    bool incoming;
    HTLCState state{HTLCState::ADD_PENDING};

    // For forwarding
    std::optional<ChannelId> source_channel;
    std::optional<uint64_t> source_htlc_id;

    int64_t created_time{0};
    int64_t resolved_time{0};

    std::vector<uint8_t> Serialize() const;
    static std::optional<HTLCData> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Persisted payment data.
 */
struct PaymentData {
    uint256 payment_hash;
    uint256 payment_preimage;
    uint256 payment_secret;
    CAmount amount_mint{0};
    CAmount fees_mint{0};

    enum class Status {
        PENDING,
        IN_FLIGHT,
        SUCCEEDED,
        FAILED
    } status{Status::PENDING};

    std::string destination;  // Destination node ID (hex)
    std::string description;

    int64_t created_time{0};
    int64_t settled_time{0};

    // Route used (for debugging/analysis)
    std::vector<std::string> route_hops;

    std::vector<uint8_t> Serialize() const;
    static std::optional<PaymentData> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Persisted invoice data.
 */
struct InvoiceData {
    uint256 payment_hash;
    uint256 payment_secret;
    CAmount amount_mint{0};
    std::string description;
    int64_t created_time{0};
    int64_t expiry{0};

    enum class Status {
        UNPAID,
        PAID,
        EXPIRED,
        CANCELLED
    } status{Status::UNPAID};

    // If paid, the preimage
    std::optional<uint256> preimage;
    int64_t settled_time{0};

    std::vector<uint8_t> Serialize() const;
    static std::optional<InvoiceData> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Lightning channel database.
 *
 * Persists channel state, HTLCs, payments, and network graph to LevelDB.
 */
class ChannelDB {
public:
    static constexpr uint32_t DB_VERSION = 1;

    ChannelDB() = default;
    ~ChannelDB();

    // Prevent copying
    ChannelDB(const ChannelDB&) = delete;
    ChannelDB& operator=(const ChannelDB&) = delete;

    /**
     * Initialize the database.
     *
     * @param path Path to database directory
     * @return True on success
     */
    bool Initialize(const std::filesystem::path& path);

    /**
     * Close the database.
     */
    void Close();

    /**
     * Check if database is open.
     */
    bool IsOpen() const { return m_db != nullptr; }

    // ========================================================================
    // HTLC operations
    // ========================================================================

    /**
     * Save HTLC data.
     */
    bool SaveHTLC(const HTLCData& htlc);

    /**
     * Load HTLC data.
     */
    std::optional<HTLCData> LoadHTLC(const ChannelId& channel_id, uint64_t htlc_id);

    /**
     * Delete HTLC data.
     */
    bool DeleteHTLC(const ChannelId& channel_id, uint64_t htlc_id);

    /**
     * List HTLCs for a channel.
     */
    std::vector<HTLCData> ListHTLCs(const ChannelId& channel_id);

    /**
     * List pending HTLCs across all channels.
     */
    std::vector<HTLCData> ListPendingHTLCs();

    // ========================================================================
    // Payment operations
    // ========================================================================

    /**
     * Save payment data.
     */
    bool SavePayment(const PaymentData& payment);

    /**
     * Load payment data.
     */
    std::optional<PaymentData> LoadPayment(const uint256& payment_hash);

    /**
     * List all payments.
     */
    std::vector<PaymentData> ListPayments();

    /**
     * List payments by status.
     */
    std::vector<PaymentData> ListPaymentsByStatus(PaymentData::Status status);

    // ========================================================================
    // Invoice operations
    // ========================================================================

    /**
     * Save invoice data.
     */
    bool SaveInvoice(const InvoiceData& invoice);

    /**
     * Load invoice data.
     */
    std::optional<InvoiceData> LoadInvoice(const uint256& payment_hash);

    /**
     * Delete invoice data.
     */
    bool DeleteInvoice(const uint256& payment_hash);

    /**
     * List all invoices.
     */
    std::vector<InvoiceData> ListInvoices();

    /**
     * List invoices by status.
     */
    std::vector<InvoiceData> ListInvoicesByStatus(InvoiceData::Status status);

    // ========================================================================
    // Revocation storage
    // ========================================================================

    /**
     * Store a revealed per-commitment secret.
     */
    bool StoreRevocationSecret(const ChannelId& channel_id, uint64_t commitment_number,
                               const uint256& secret);

    /**
     * Load a revocation secret.
     */
    std::optional<uint256> LoadRevocationSecret(const ChannelId& channel_id,
                                                 uint64_t commitment_number);

    /**
     * Get all stored revocation secrets for a channel.
     */
    std::map<uint64_t, uint256> LoadAllRevocationSecrets(const ChannelId& channel_id);

    // ========================================================================
    // Network graph operations
    // ========================================================================

    /**
     * Save node info to graph.
     */
    bool SaveNodeInfo(const NodeInfo& node);

    /**
     * Load node info from graph.
     */
    std::optional<NodeInfo> LoadNodeInfo(const wallet::CPubKey& node_id);

    /**
     * Save channel info to graph.
     */
    bool SaveChannelInfo(const ChannelInfo& channel);

    /**
     * Load channel info from graph.
     */
    std::optional<ChannelInfo> LoadChannelInfo(ShortChannelId scid);

    /**
     * Save channel policy.
     */
    bool SaveChannelPolicy(const ChannelPolicy& policy);

    /**
     * Delete channel from graph.
     */
    bool DeleteChannelFromGraph(ShortChannelId scid);

    /**
     * Load entire network graph.
     */
    NetworkGraph LoadNetworkGraph();

    /**
     * Get network graph statistics.
     */
    struct GraphStats {
        size_t node_count{0};
        size_t channel_count{0};
        CAmount total_capacity_mint{0};
    };
    GraphStats GetGraphStats();

    // ========================================================================
    // Maintenance
    // ========================================================================

    /**
     * Compact the database.
     */
    void Compact();

    /**
     * Get database size on disk.
     */
    size_t GetDiskUsage() const;

    /**
     * Backup database to file.
     */
    bool Backup(const std::filesystem::path& backup_path);

private:
    std::unique_ptr<storage::IDatabase> m_db;
    std::filesystem::path m_path;
    mutable std::mutex m_mutex;

    // Key construction helpers
    std::string MakeChannelKey(const ChannelId& channel_id);
    std::string MakeHTLCKey(const ChannelId& channel_id, uint64_t htlc_id);
    std::string MakePaymentKey(const uint256& payment_hash);
    std::string MakeInvoiceKey(const uint256& payment_hash);
    std::string MakeRevocationKey(const ChannelId& channel_id, uint64_t commitment_number);
    std::string MakeNodeKey(const wallet::CPubKey& node_id);
    std::string MakeGraphChannelKey(ShortChannelId scid);
    std::string MakePolicyKey(ShortChannelId scid, const wallet::CPubKey& node_id);

    // Version management
    bool CheckVersion();
    bool WriteVersion();
};

/**
 * Channel backup for disaster recovery.
 *
 * Contains minimal data needed to recover funds in case of data loss.
 */
struct ChannelBackup {
    ChannelId channel_id;
    COutPoint funding_outpoint;
    wallet::CPubKey remote_node_id;

    // Commitment data
    uint64_t local_commitment_number{0};
    uint256 local_per_commitment_secret_seed;

    // Addresses for emergency close
    CScript local_shutdown_script;

    /**
     * Serialize backup.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize backup.
     */
    static std::optional<ChannelBackup> Deserialize(const std::vector<uint8_t>& data);

    /**
     * Encrypt backup with user password.
     */
    std::vector<uint8_t> Encrypt(const std::string& password) const;

    /**
     * Decrypt backup with user password.
     */
    static std::optional<ChannelBackup> Decrypt(const std::vector<uint8_t>& encrypted,
                                                 const std::string& password);
};

/**
 * Static Channel Backup (SCB) manager.
 *
 * Manages encrypted backups for all channels.
 */
class SCBManager {
public:
    SCBManager() = default;

    /**
     * Initialize with backup file path.
     */
    bool Initialize(const std::filesystem::path& path, const std::string& password);

    /**
     * Add a channel backup.
     */
    bool AddChannelBackup(const ChannelBackup& backup);

    /**
     * Remove a channel backup.
     */
    bool RemoveChannelBackup(const ChannelId& channel_id);

    /**
     * Load all backups.
     */
    std::vector<ChannelBackup> LoadAllBackups();

    /**
     * Export all backups to encrypted file.
     */
    bool ExportBackups(const std::filesystem::path& export_path);

    /**
     * Import backups from encrypted file.
     */
    bool ImportBackups(const std::filesystem::path& import_path);

private:
    std::filesystem::path m_path;
    std::string m_password;
    std::map<ChannelId, ChannelBackup> m_backups;
    mutable std::mutex m_mutex;

    bool SaveBackups();
    bool LoadBackups();
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_CHANNELDB_H
