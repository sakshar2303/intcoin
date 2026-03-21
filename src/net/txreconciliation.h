// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_TXRECONCILIATION_H
#define INTCOIN_NET_TXRECONCILIATION_H

/**
 * BIP 330: Transaction Reconciliation (Erlay)
 *
 * Implements efficient transaction announcement using set reconciliation.
 * Instead of flooding the network with INV messages, nodes periodically
 * reconcile their transaction sets using Minisketch-based set difference.
 *
 * Benefits:
 * - ~84% bandwidth reduction for transaction relay
 * - Better scaling with increased connectivity
 * - Reduced fingerprinting through timing analysis
 *
 * Protocol flow:
 * 1. SENDTXRCNCL during handshake (signal support + parameters)
 * 2. Accumulate wtxids locally instead of sending INV immediately
 * 3. Periodically exchange SKETCH messages (Minisketch of wtxid short IDs)
 * 4. Decode set difference to find missing transactions
 * 5. Request missing transactions via GETDATA
 *
 * Reference: https://github.com/bitcoin/bips/blob/master/bip-0330.mediawiki
 */

#include <primitives/uint256.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

namespace net {

/**
 * Default reconciliation interval in seconds.
 */
static constexpr int64_t DEFAULT_RECON_INTERVAL_SECONDS = 2;

/**
 * Maximum number of transactions to reconcile at once.
 */
static constexpr size_t MAX_RECON_SET_SIZE = 1000;

/**
 * Short ID size in bytes (32-bit truncated wtxid).
 */
static constexpr size_t SHORT_ID_SIZE = 4;

/**
 * Erlay protocol version.
 */
static constexpr uint32_t ERLAY_VERSION = 1;

/**
 * Reconciliation role in a peer relationship.
 */
enum class ReconciliationRole {
    NONE,       // Not using reconciliation
    INITIATOR,  // We initiate reconciliation rounds
    RESPONDER   // Peer initiates reconciliation rounds
};

/**
 * Short transaction ID for sketch-based reconciliation.
 * Uses SipHash of wtxid with shared key.
 */
struct ShortTxId {
    uint32_t id;

    ShortTxId() : id(0) {}
    explicit ShortTxId(uint32_t id_in) : id(id_in) {}

    bool operator==(const ShortTxId& other) const { return id == other.id; }
    bool operator<(const ShortTxId& other) const { return id < other.id; }
};

/**
 * Compute short ID from wtxid using SipHash.
 */
ShortTxId ComputeShortId(const uint256& wtxid, uint64_t k0, uint64_t k1);

/**
 * Per-peer reconciliation state.
 */
class PeerReconciliationState {
public:
    uint64_t peerId{0};
    ReconciliationRole role{ReconciliationRole::NONE};

    // SipHash keys for short ID computation (shared with peer)
    uint64_t k0{0};
    uint64_t k1{0};

    // Transactions to announce via reconciliation
    std::set<uint256> m_local_set;

    // Set of wtxids we've received from this peer
    std::set<uint256> m_remote_set;

    // Last reconciliation time
    std::chrono::steady_clock::time_point m_last_recon_time;

    // Is reconciliation in progress?
    bool m_recon_in_progress{false};

    // Pending sketch data
    std::vector<uint8_t> m_pending_sketch;

    /**
     * Add a transaction to announce via reconciliation.
     */
    void AddToLocalSet(const uint256& wtxid);

    /**
     * Record that peer has this transaction.
     */
    void AddToRemoteSet(const uint256& wtxid);

    /**
     * Clear local set after successful reconciliation.
     */
    void ClearLocalSet();

    /**
     * Check if reconciliation is due.
     */
    bool IsReconciliationDue(int64_t interval_seconds) const;

    /**
     * Get transactions in local set but not remote set.
     */
    std::vector<uint256> GetDifference() const;
};

/**
 * Manages transaction reconciliation across all peers.
 */
class TxReconciliationTracker {
public:
    TxReconciliationTracker();
    ~TxReconciliationTracker();

    /**
     * Register a peer for reconciliation.
     *
     * @param peerId      Peer identifier
     * @param isOutbound  True if we initiated the connection
     * @param peerVersion Peer's reconciliation version
     * @param peerSalt    Peer's salt for key derivation
     * @return True if registered successfully
     */
    bool RegisterPeer(uint64_t peerId, bool isOutbound,
                      uint32_t peerVersion, uint64_t peerSalt);

    /**
     * Unregister a peer.
     */
    void UnregisterPeer(uint64_t peerId);

    /**
     * Check if peer supports reconciliation.
     */
    bool IsPeerRegistered(uint64_t peerId) const;

    /**
     * Add transaction to announce to a specific peer.
     */
    void AddToAnnounce(uint64_t peerId, const uint256& wtxid);

    /**
     * Add transaction to announce to all reconciliation peers.
     */
    void AddToAnnounceAll(const uint256& wtxid);

    /**
     * Record that a peer has a transaction.
     */
    void RecordPeerHas(uint64_t peerId, const uint256& wtxid);

    /**
     * Get peers that are due for reconciliation.
     */
    std::vector<uint64_t> GetPeersDueForReconciliation() const;

    /**
     * Initiate reconciliation with a peer.
     *
     * @param peerId  Target peer
     * @param sketch  Output: sketch data to send
     * @return True if reconciliation initiated
     */
    bool InitiateReconciliation(uint64_t peerId, std::vector<uint8_t>& sketch);

    /**
     * Process received sketch and compute missing wtxids.
     *
     * @param peerId       Source peer
     * @param sketch       Received sketch data
     * @param missing      Output: wtxids we're missing
     * @param toAnnounce   Output: wtxids peer is missing
     * @return True if successful
     */
    bool ProcessSketch(uint64_t peerId,
                       const std::vector<uint8_t>& sketch,
                       std::vector<uint256>& missing,
                       std::vector<uint256>& toAnnounce);

    /**
     * Complete reconciliation round.
     */
    void CompleteReconciliation(uint64_t peerId);

    /**
     * Get role for a peer.
     */
    ReconciliationRole GetRole(uint64_t peerId) const;

    /**
     * Get our salt for SENDTXRCNCL message.
     */
    uint64_t GetLocalSalt() const { return m_local_salt; }

    /**
     * Get supported version.
     */
    uint32_t GetVersion() const { return ERLAY_VERSION; }

    /**
     * Set reconciliation interval.
     */
    void SetInterval(int64_t seconds) { m_interval_seconds = seconds; }

private:
    mutable std::mutex m_mutex;

    // Per-peer reconciliation state
    std::map<uint64_t, std::unique_ptr<PeerReconciliationState>> m_states;

    // Our random salt for key derivation
    uint64_t m_local_salt;

    // Reconciliation interval
    int64_t m_interval_seconds{DEFAULT_RECON_INTERVAL_SECONDS};

    /**
     * Derive SipHash keys from salts.
     */
    void DeriveKeys(uint64_t salt1, uint64_t salt2, bool weAreInitiator,
                    uint64_t& k0, uint64_t& k1);

    /**
     * Create sketch from set of short IDs.
     * Note: Full implementation requires Minisketch library.
     */
    std::vector<uint8_t> CreateSketch(const std::set<ShortTxId>& shortIds);

    /**
     * Decode sketch difference.
     * Note: Full implementation requires Minisketch library.
     */
    bool DecodeSketch(const std::vector<uint8_t>& localSketch,
                      const std::vector<uint8_t>& remoteSketch,
                      std::set<ShortTxId>& localOnly,
                      std::set<ShortTxId>& remoteOnly);
};

/**
 * Global reconciliation tracker instance.
 */
TxReconciliationTracker& GetTxReconciliation();

/**
 * Check if Erlay is enabled.
 */
bool IsErlayEnabled();

/**
 * Enable/disable Erlay.
 */
void SetErlayEnabled(bool enabled);

} // namespace net

#endif // INTCOIN_NET_TXRECONCILIATION_H
