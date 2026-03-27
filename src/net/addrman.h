// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_ADDRMAN_H
#define INTCOIN_NET_ADDRMAN_H

#include <net/netaddress.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace net {

/**
 * Address source types.
 */
enum class AddrSource {
    DNS,        // From DNS seed lookup
    ADDR,       // Received in ADDR/ADDRV2 message from peer
    MANUAL,     // Manually added by user
    SEED,       // Hardcoded seed node
    INCOMING,   // Connected to us (learned from inbound connection)
};

/**
 * Get string representation of address source.
 */
std::string AddrSourceToString(AddrSource source);

/**
 * Information about a known address.
 */
struct AddrInfo {
    CAddress addr;                  // The address with services and time

    // Source information
    CNetAddr source;                // Where we learned about this address
    AddrSource sourceType{AddrSource::ADDR};  // How we learned about it
    int64_t nLastSuccess{0};        // Last successful connection
    int64_t nLastTry{0};            // Last connection attempt
    int nAttempts{0};               // Number of failed connection attempts

    // Bucket assignment (deterministic based on addr + source)
    int nRefCount{0};               // Reference count in new table
    bool fInTried{false};           // Whether this is in the tried table

    // Position in bucket (set when added to a bucket)
    int nBucketPos{-1};             // Position within the bucket

    /**
     * Check if address should be considered "terrible" (avoid connecting).
     *
     * An address is terrible if:
     * - We've attempted many times without success
     * - Last attempt was recent (avoid rapid retry)
     * - Never succeeded and old
     */
    bool IsTerrible(int64_t now) const;

    /**
     * Calculate selection chance.
     *
     * Higher chance for:
     * - Recently seen addresses
     * - Successfully connected addresses
     * - Few failed attempts
     */
    double GetChance(int64_t now) const;

    /**
     * Serialization.
     */
    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, addr);
        ::Serialize(s, source);
        ::Serialize(s, static_cast<uint8_t>(sourceType));
        ::Serialize(s, nLastSuccess);
        ::Serialize(s, nLastTry);
        ::Serialize(s, nAttempts);
        ::Serialize(s, nRefCount);
        ::Serialize(s, fInTried);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        ::Unserialize(s, addr);
        ::Unserialize(s, source);
        uint8_t srcType;
        ::Unserialize(s, srcType);
        sourceType = static_cast<AddrSource>(srcType);
        ::Unserialize(s, nLastSuccess);
        ::Unserialize(s, nLastTry);
        ::Unserialize(s, nAttempts);
        ::Unserialize(s, nRefCount);
        ::Unserialize(s, fInTried);
    }
};

/**
 * Address manager configuration.
 */
struct AddrManConfig {
    // Table sizes
    static constexpr int TRIED_BUCKET_COUNT = 256;
    static constexpr int NEW_BUCKET_COUNT = 1024;
    static constexpr int BUCKET_SIZE = 64;

    // Limits
    size_t nMaxAddresses{65536};    // Maximum total addresses

    // Behavior
    int nMaxFailures{3};            // Max failures before deprioritizing
    int64_t nLastSeenPenalty{3600}; // Penalty for each hour since last seen

    // Persistence
    std::string dataDir;            // Directory for peers.dat
    bool fPersist{true};            // Enable persistence
};

/**
 * Address Manager - manages known peer addresses.
 *
 * The address manager maintains two tables:
 *
 * 1. NEW table: Addresses we've heard about but not successfully connected to.
 *    - Organized by source group (who told us about the address)
 *    - Up to 1024 buckets, 64 addresses each
 *
 * 2. TRIED table: Addresses we've successfully connected to.
 *    - Organized by address group (the address itself)
 *    - Up to 256 buckets, 64 addresses each
 *
 * Bucketing prevents eclipse attacks by ensuring addresses from diverse
 * sources and network groups are selected.
 *
 * Thread Safety: All public methods are thread-safe.
 */
class AddrMan {
public:
    /**
     * Create address manager.
     *
     * @param config  Configuration options
     */
    explicit AddrMan(const AddrManConfig& config = {});

    ~AddrMan();

    // Non-copyable
    AddrMan(const AddrMan&) = delete;
    AddrMan& operator=(const AddrMan&) = delete;

    /**
     * Add an address.
     *
     * @param addr  Address to add (with services and timestamp)
     * @param source  Address of the source peer
     * @param nTimePenalty  Penalty to apply to timestamp (seconds)
     * @return true if address was added or updated
     */
    bool AddAddress(const CAddress& addr, const CNetAddr& source, int64_t nTimePenalty = 0);

    /**
     * Add an address with explicit source type.
     */
    bool AddAddress(const CAddress& addr, const CNetAddr& source, AddrSource sourceType, int64_t nTimePenalty = 0);

    /**
     * Add multiple addresses.
     *
     * @param addrs  Addresses to add
     * @param source  Address of the source peer
     * @param nTimePenalty  Penalty to apply to timestamps
     * @return Number of addresses added
     */
    size_t AddAddresses(const std::vector<CAddress>& addrs, const CNetAddr& source, int64_t nTimePenalty = 0);

    /**
     * Select an address for connection.
     *
     * Uses deterministic selection with bias towards tried addresses.
     *
     * @param nUnkBias  Percent bias towards NEW (unknown) addresses (0-100)
     * @return Selected address, or nullopt if none available
     */
    std::optional<CAddress> SelectAddress(int nUnkBias = 50);

    /**
     * Mark an address as successfully connected.
     *
     * Moves address from NEW to TRIED table if not already there.
     *
     * @param addr  Address that was connected
     */
    void Good(const CService& addr);

    /**
     * Mark a connection attempt.
     *
     * Updates last try time and attempt counter.
     *
     * @param addr  Address that was attempted
     */
    void Attempt(const CService& addr);

    /**
     * Mark an address as connected (incoming connection).
     *
     * Updates timestamp without adding to tried table.
     *
     * @param addr  Address that connected to us
     */
    void Connected(const CService& addr);

    /**
     * Get addresses for ADDR relay.
     *
     * Returns a random selection of addresses to send to peers.
     *
     * @param maxAddresses  Maximum number to return
     * @param maxPct  Maximum percentage of total addresses
     * @return Vector of addresses
     */
    std::vector<CAddress> GetAddresses(size_t maxAddresses, size_t maxPct = 23) const;

    /**
     * Clear all addresses.
     */
    void Clear();

    /**
     * Get total number of addresses.
     */
    size_t Size() const;

    /**
     * Get number of addresses in NEW table.
     */
    size_t SizeNew() const;

    /**
     * Get number of addresses in TRIED table.
     */
    size_t SizeTried() const;

    /**
     * Check if an address is known.
     *
     * @param addr  Address to check
     * @return true if address is in any table
     */
    bool Contains(const CService& addr) const;

    /**
     * Get info about an address.
     *
     * @param addr  Address to look up
     * @return AddrInfo if found, nullopt otherwise
     */
    std::optional<AddrInfo> GetInfo(const CService& addr) const;

    /**
     * Remove an address.
     *
     * @param addr  Address to remove
     * @return true if address was removed
     */
    bool Remove(const CService& addr);

    /**
     * Save addresses to disk.
     *
     * @return true on success
     */
    bool Save() const;

    /**
     * Load addresses from disk.
     *
     * @return true on success, false on error (or if file doesn't exist)
     */
    bool Load();

    /**
     * Get configuration.
     */
    const AddrManConfig& GetConfig() const { return m_config; }

    /**
     * Set the random key (for deterministic bucketing).
     *
     * This should be set once at startup and persisted.
     *
     * @param key  256-bit random key
     */
    void SetKey(const std::array<uint8_t, 32>& key);

    /**
     * Get statistics.
     */
    struct Stats {
        size_t nNew{0};           // Addresses in NEW table
        size_t nTried{0};         // Addresses in TRIED table
        size_t nTotal{0};         // Total unique addresses
        size_t nNewBuckets{0};    // Non-empty NEW buckets
        size_t nTriedBuckets{0};  // Non-empty TRIED buckets
        bool asmapEnabled{false}; // Whether ASMAP is loaded
    };
    Stats GetStats() const;

    /**
     * Per-network address statistics.
     */
    struct NetworkStats {
        size_t nNew{0};           // Addresses in NEW table for this network
        size_t nTried{0};         // Addresses in TRIED table for this network
        size_t nTotal{0};         // Total addresses for this network
    };

    /**
     * Get per-network address statistics.
     *
     * Iterates through all addresses and counts by network type.
     *
     * @return Map of Network -> NetworkStats
     */
    std::map<Network, NetworkStats> GetNetworkStats() const;

    /**
     * Set the ASMAP for AS-aware peer selection.
     *
     * When ASMAP is set, GetGroup() returns AS-based groups instead of
     * IP prefix-based groups. This improves eclipse attack resistance
     * by ensuring peer diversity across autonomous systems.
     *
     * @param asmap  ASMAP data (bit vector from ASMap::GetData())
     */
    void SetASMap(std::vector<bool> asmap);

    /**
     * Check if ASMAP is enabled.
     */
    bool HasASMap() const;

    /**
     * Get the AS number for an address using the loaded ASMAP.
     *
     * @param addr  Address to look up
     * @return AS number (0 if no ASMAP or not found)
     */
    uint32_t GetMappedAS(const CNetAddr& addr) const;

private:
    AddrManConfig m_config;
    mutable std::mutex m_mutex;

    // Random key for deterministic bucketing (256 bits)
    std::array<uint8_t, 32> m_key;
    bool m_keySet{false};

    // Address storage: maps addr key (ip:port hash) to AddrInfo
    std::map<uint64_t, AddrInfo> m_mapAddr;

    // Bucket tables
    // Each bucket[i][j] contains an address key (0 if empty)
    std::array<std::array<uint64_t, AddrManConfig::BUCKET_SIZE>, AddrManConfig::NEW_BUCKET_COUNT> m_newBuckets;
    std::array<std::array<uint64_t, AddrManConfig::BUCKET_SIZE>, AddrManConfig::TRIED_BUCKET_COUNT> m_triedBuckets;

    // Counters
    size_t m_nNew{0};
    size_t m_nTried{0};

    // ASMAP for AS-aware grouping (optional)
    std::vector<bool> m_asmap;

    // Internal methods (must hold m_mutex)

    /**
     * Get unique key for an address.
     */
    uint64_t GetAddrKey(const CService& addr) const;

    /**
     * Get bucket for NEW table.
     *
     * Based on source group and address group.
     */
    int GetNewBucket(const CNetAddr& source, const CNetAddr& addr) const;

    /**
     * Get bucket for TRIED table.
     *
     * Based on address group only.
     */
    int GetTriedBucket(const CNetAddr& addr) const;

    /**
     * Get position within bucket.
     */
    int GetBucketPosition(int bucket, bool tried, const CNetAddr& addr) const;

    /**
     * Get group identifier for an address.
     *
     * When ASMAP is loaded:
     * - IPv4/IPv6: AS number
     *
     * When ASMAP is not loaded (fallback):
     * - IPv4: /16 network (first 2 bytes)
     * - IPv6: /32 network (first 4 bytes)
     * - Tor/I2P: First 4 bytes of hash
     */
    std::vector<uint8_t> GetGroup(const CNetAddr& addr) const;

    /**
     * Get group using ASMAP (internal).
     */
    std::vector<uint8_t> GetASMapGroup(const CNetAddr& addr) const;

    /**
     * Make room in a bucket by evicting an address.
     *
     * @param bucket  Bucket number
     * @param tried   true for TRIED table, false for NEW
     * @return true if room was made
     */
    bool MakeSpace(int bucket, bool tried);

    /**
     * Move an address from NEW to TRIED.
     */
    void MakeTried(uint64_t addrKey, int newBucket, int newPos);

    /**
     * Add to NEW table.
     *
     * @return true if added
     */
    bool AddToNew(uint64_t addrKey, int bucket, int pos);

    /**
     * Find address in its bucket.
     *
     * @param addrKey  Address key
     * @param tried    true to search TRIED, false for NEW
     * @param bucket   Output: bucket number
     * @param pos      Output: position in bucket
     * @return true if found
     */
    bool FindInBucket(uint64_t addrKey, bool tried, int& bucket, int& pos) const;

    /**
     * Remove from bucket.
     */
    void RemoveFromBucket(int bucket, int pos, bool tried);

    /**
     * Select from NEW table.
     */
    std::optional<uint64_t> SelectFromNew() const;

    /**
     * Select from TRIED table.
     */
    std::optional<uint64_t> SelectFromTried() const;

    /**
     * Initialize random key if not set.
     */
    void EnsureKey();
};

} // namespace net

#endif // INTCOIN_NET_ADDRMAN_H
