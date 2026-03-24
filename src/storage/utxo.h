// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_STORAGE_UTXO_H
#define INTCOIN_STORAGE_UTXO_H

#include <consensus/amount.h>
#include <consensus/params.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <storage/db.h>
#include <util/serialize.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace storage {

/**
 * A UTXO entry - unspent transaction output.
 */
class Coin {
public:
    CTxOut out;           // The actual output
    int32_t nHeight;      // Block height where this coin was created
    bool fCoinBase;       // Whether this is a coinbase output

    Coin() : nHeight{-1}, fCoinBase{false} {}

    Coin(CTxOut outIn, int32_t nHeightIn, bool fCoinBaseIn)
        : out{std::move(outIn)}, nHeight{nHeightIn}, fCoinBase{fCoinBaseIn} {}

    bool IsSpent() const { return out.IsNull(); }
    bool IsAvailable() const { return !IsSpent(); }

    void Clear() {
        out = CTxOut();
        nHeight = -1;
        fCoinBase = false;
    }

    CAmount GetValue() const { return out.nValue; }

    template<typename Stream>
    void Serialize(Stream& s) const
    {
        // Encode height and coinbase flag in a single uint32_t.
        // Height uses bits 1-31, coinbase flag uses bit 0.
        //
        // Safety: Validate height is non-negative before serialization.
        // Negative heights indicate uninitialized state and should not be
        // serialized. If encountered, treat as height 0 to prevent
        // undefined behavior from casting negative int32 to uint32.
        int32_t safeHeight = (nHeight >= 0) ? nHeight : 0;

        // SECURITY: Check for height overflow before left shift.
        // Since we do (height << 1), the maximum safe height is INT32_MAX / 2
        // to prevent overflow. This still supports ~1 billion blocks (~2000 years).
        //
        // Previous code used INT32_MAX which would overflow on shift:
        //   INT32_MAX << 1 = 0xFFFFFFFE (wraps, loses high bit meaning)
        //
        // With INT32_MAX / 2:
        //   (INT32_MAX / 2) << 1 = 0x7FFFFFFE (correct, no overflow)
        constexpr int32_t MAX_SAFE_HEIGHT = static_cast<int32_t>(0x3FFFFFFF);  // ~1 billion
        if (safeHeight > MAX_SAFE_HEIGHT) {
            safeHeight = MAX_SAFE_HEIGHT;
        }

        uint32_t code = (static_cast<uint32_t>(safeHeight) << 1) | (fCoinBase ? 1 : 0);
        ::Serialize(s, code);
        ::Serialize(s, out);
    }

    template<typename Stream>
    void Unserialize(Stream& s)
    {
        uint32_t code;
        ::Unserialize(s, code);

        // Extract height from bits 1-31 (right shift removes coinbase flag)
        // The result fits in int32_t since we only use 31 bits for height
        nHeight = static_cast<int32_t>(code >> 1);

        // Safety: Validate deserialized height is in valid range
        // Corrupted data could produce invalid heights
        if (nHeight < 0) {
            throw std::runtime_error("Coin deserialization: negative height");
        }
        if (nHeight > Consensus::MAX_BLOCK_HEIGHT) {
            throw std::runtime_error("Coin deserialization: height exceeds maximum");
        }

        fCoinBase = (code & 1) != 0;
        ::Unserialize(s, out);
    }
};

/**
 * UTXO set statistics.
 */
struct UTXOStats {
    uint64_t nCoins{0};           // Total number of UTXOs
    uint64_t nTransactions{0};    // Number of transactions with UTXOs
    CAmount nTotalAmount{0};      // Total value of all UTXOs
    uint64_t nBogoSize{0};        // Approximate serialized size
    uint256 hashSerialized;       // Hash of serialized UTXO set

    std::string ToString() const;
};

/**
 * Outpoint hasher for unordered_map.
 */
struct OutPointHasher {
    size_t operator()(const COutPoint& outpoint) const noexcept;
};

/**
 * UTXO set interface.
 *
 * Maintains the set of all unspent transaction outputs.
 */
class IUTXOSet {
public:
    virtual ~IUTXOSet() = default;

    /**
     * Initialize UTXO set.
     *
     * @param datadir  Data directory path
     * @return true on success
     */
    virtual bool Init(const std::filesystem::path& datadir) = 0;

    /**
     * Shutdown UTXO set.
     */
    virtual void Shutdown() = 0;

    /**
     * Get a coin by outpoint.
     *
     * @param outpoint  The outpoint to look up
     * @return The coin if found, nullopt otherwise
     */
    virtual std::optional<Coin> GetCoin(const COutPoint& outpoint) const = 0;

    /**
     * Check if an outpoint has an unspent output.
     */
    virtual bool HaveCoin(const COutPoint& outpoint) const = 0;

    /**
     * Add a coin to the UTXO set.
     *
     * @param outpoint  The outpoint
     * @param coin  The coin to add
     * @param overwrite  Whether to overwrite existing entry
     * @return true on success
     */
    virtual bool AddCoin(const COutPoint& outpoint, Coin coin, bool overwrite = false) = 0;

    /**
     * Spend (remove) a coin from the UTXO set.
     *
     * @param outpoint  The outpoint to spend
     * @return true if coin was found and removed
     */
    virtual bool SpendCoin(const COutPoint& outpoint) = 0;

    /**
     * Spend a coin and return its value.
     *
     * @param outpoint  The outpoint to spend
     * @param coin  Output: the coin that was spent
     * @return true if coin was found and removed
     */
    virtual bool SpendCoin(const COutPoint& outpoint, Coin& coin) = 0;

    /**
     * Add all outputs of a transaction.
     *
     * @param tx  The transaction
     * @param height  Block height
     */
    virtual void AddCoins(const CTransaction& tx, int32_t height) = 0;

    /**
     * Get the best block hash that the UTXO set is synced to.
     */
    virtual uint256 GetBestBlock() const = 0;

    /**
     * Set the best block hash.
     */
    virtual void SetBestBlock(const uint256& hash) = 0;

    /**
     * Get UTXO set statistics.
     */
    virtual UTXOStats GetStats() const = 0;

    /**
     * Get total number of UTXOs.
     */
    virtual uint64_t GetCoinCount() const = 0;

    /**
     * Get total value of all UTXOs.
     */
    virtual CAmount GetTotalValue() const = 0;

    /**
     * Flush pending changes to disk.
     */
    virtual void Flush() = 0;

    /**
     * Batch write multiple coins.
     *
     * @param coins  Map of outpoints to coins (null coins are deletions)
     * @param hashBlock  New best block hash
     * @return true on success
     */
    virtual bool BatchWrite(
        const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
        const uint256& hashBlock) = 0;

    /**
     * Iterate over all coins in the UTXO set.
     *
     * @param callback  Function called for each coin (outpoint, coin)
     *                  Return false to stop iteration early
     * @return Number of coins iterated
     *
     * Used by snapshot serialization. Implementations must call the callback
     * for every unspent coin in the set. Order should be deterministic
     * (sorted by outpoint) for reproducible snapshots.
     */
    virtual uint64_t ForEachCoin(
        std::function<bool(const COutPoint&, const Coin&)> callback) const = 0;
};

/**
 * UTXO set backed by database.
 *
 * Thread Safety:
 *   All public methods are thread-safe. Uses a shared_mutex (m_mutex):
 *   - Read operations (Get*, Have*, GetStats) acquire shared locks
 *   - Write operations (Add*, Spend*, Set*, BatchWrite, Flush) acquire unique locks
 *
 * Lock Ordering:
 *   This class should be locked AFTER ChainStateManager::m_mutex and
 *   BlockStore::m_mutex. See ChainStateManager documentation for full ordering.
 *
 * Performance Note:
 *   GetStats() iterates the entire UTXO set while holding a shared lock.
 *   For large UTXO sets, consider caching stats and updating incrementally.
 */
class UTXOSet : public IUTXOSet {
public:
    /**
     * Construct a UTXO set.
     *
     * @param useMemoryDb  If true, use in-memory database (for testing).
     *                     If false, use LevelDB for persistent storage.
     */
    explicit UTXOSet(bool useMemoryDb = false);
    ~UTXOSet() override;

    bool Init(const std::filesystem::path& datadir) override;
    void Shutdown() override;

    std::optional<Coin> GetCoin(const COutPoint& outpoint) const override;
    bool HaveCoin(const COutPoint& outpoint) const override;
    bool AddCoin(const COutPoint& outpoint, Coin coin, bool overwrite = false) override;
    bool SpendCoin(const COutPoint& outpoint) override;
    bool SpendCoin(const COutPoint& outpoint, Coin& coin) override;
    void AddCoins(const CTransaction& tx, int32_t height) override;

    uint256 GetBestBlock() const override;
    void SetBestBlock(const uint256& hash) override;

    UTXOStats GetStats() const override;
    uint64_t GetCoinCount() const override;
    CAmount GetTotalValue() const override;

    void Flush() override;
    bool BatchWrite(
        const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
        const uint256& hashBlock) override;
    uint64_t ForEachCoin(
        std::function<bool(const COutPoint&, const Coin&)> callback) const override;

    /**
     * Invalidate cached statistics.
     *
     * Call after bulk operations that modify many coins.
     * Stats will be recalculated on next GetStats() call.
     */
    void InvalidateStatsCache();

private:
    std::vector<uint8_t> MakeKey(const COutPoint& outpoint) const;
    void UpdateStatsOnAdd(const Coin& coin);
    void UpdateStatsOnSpend(const Coin& coin);

    std::unique_ptr<IDatabase> m_db;
    mutable std::shared_mutex m_mutex;
    uint256 m_bestBlock;
    bool m_initialized{false};
    bool m_useMemoryDb{false};

    // Cached statistics
    mutable UTXOStats m_cachedStats;
    mutable bool m_statsValid{false};
};

/**
 * In-memory UTXO set (for testing).
 */
class MemoryUTXOSet : public IUTXOSet {
public:
    MemoryUTXOSet() = default;
    ~MemoryUTXOSet() override = default;

    bool Init(const std::filesystem::path& datadir) override;
    void Shutdown() override;

    std::optional<Coin> GetCoin(const COutPoint& outpoint) const override;
    bool HaveCoin(const COutPoint& outpoint) const override;
    bool AddCoin(const COutPoint& outpoint, Coin coin, bool overwrite = false) override;
    bool SpendCoin(const COutPoint& outpoint) override;
    bool SpendCoin(const COutPoint& outpoint, Coin& coin) override;
    void AddCoins(const CTransaction& tx, int32_t height) override;

    uint256 GetBestBlock() const override;
    void SetBestBlock(const uint256& hash) override;

    UTXOStats GetStats() const override;
    uint64_t GetCoinCount() const override;
    CAmount GetTotalValue() const override;

    void Flush() override {}
    bool BatchWrite(
        const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
        const uint256& hashBlock) override;
    uint64_t ForEachCoin(
        std::function<bool(const COutPoint&, const Coin&)> callback) const override;

private:
    mutable std::mutex m_mutex;
    std::unordered_map<COutPoint, Coin, OutPointHasher> m_coins;
    uint256 m_bestBlock;
    bool m_initialized{false};
};

/**
 * Cache entry with dirty tracking.
 *
 * Tracks whether a cached coin has been modified since last flush,
 * enabling efficient incremental flushes (30-50% faster).
 */
struct CCoinsCacheEntry {
    Coin coin;
    bool dirty{false};   // Modified since last flush
    bool fresh{false};   // Newly created (not in base)

    CCoinsCacheEntry() = default;
    explicit CCoinsCacheEntry(Coin coinIn, bool dirtyIn = false, bool freshIn = false)
        : coin(std::move(coinIn)), dirty(dirtyIn), fresh(freshIn) {}
};

/**
 * UTXO set view for caching.
 *
 * Provides a layer that caches modifications before flushing to backing store.
 * Uses dirty entry tracking for efficient incremental flushes.
 *
 * Thread Safety:
 *   All public methods are thread-safe. Uses a mutex (m_mutex) to protect
 *   the cache and dirty state.
 *
 *   IMPORTANT: When iterating with ForEachCoin(), the base UTXO set is
 *   accessed while holding m_mutex. Ensure the base's locking is compatible
 *   with being called while this mutex is held.
 *
 *   For best performance with concurrent access, consider flushing the cache
 *   before read-heavy operations to avoid cache+base iteration overhead.
 */
class CCoinsViewCache : public IUTXOSet {
public:
    explicit CCoinsViewCache(IUTXOSet* base);
    ~CCoinsViewCache() override = default;

    bool Init(const std::filesystem::path& datadir) override { return true; }
    void Shutdown() override { Flush(); }

    std::optional<Coin> GetCoin(const COutPoint& outpoint) const override;
    bool HaveCoin(const COutPoint& outpoint) const override;
    bool AddCoin(const COutPoint& outpoint, Coin coin, bool overwrite = false) override;
    bool SpendCoin(const COutPoint& outpoint) override;
    bool SpendCoin(const COutPoint& outpoint, Coin& coin) override;
    void AddCoins(const CTransaction& tx, int32_t height) override;

    uint256 GetBestBlock() const override;
    void SetBestBlock(const uint256& hash) override;

    UTXOStats GetStats() const override;
    uint64_t GetCoinCount() const override;
    CAmount GetTotalValue() const override;

    /**
     * Flush pending changes to base storage.
     *
     * Thread-safe: acquires internal mutex.
     *
     * IMPORTANT: Only clears dirty state if the underlying BatchWrite succeeds.
     * If BatchWrite fails, dirty data is retained so that:
     * 1. Subsequent flush attempts can retry the failed write
     * 2. GetBestBlock() continues returning the correct pending value
     * 3. No data is silently lost
     *
     * Uses dirty entry tracking to only write modified entries,
     * providing 30-50% faster flush times for large caches.
     *
     * Callers should check HasUnflushedData() after Flush() if they need
     * to verify the write succeeded.
     */
    void Flush() override;

    bool BatchWrite(
        const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
        const uint256& hashBlock) override;
    uint64_t ForEachCoin(
        std::function<bool(const COutPoint&, const Coin&)> callback) const override;

    /**
     * Check if cache has unflushed data.
     *
     * Returns true if there are cached coin modifications or a pending
     * best block update that hasn't been written to the base storage.
     *
     * Use this to verify Flush() succeeded or to check if shutdown is safe.
     */
    bool HasUnflushedData() const;

    /**
     * Get the size of the cache.
     */
    size_t GetCacheSize() const;

    /**
     * Get the number of dirty entries in the cache.
     */
    size_t GetDirtyCount() const;

    /**
     * Check if an entry is in the cache.
     */
    bool HaveCoinInCache(const COutPoint& outpoint) const;

    /**
     * Get value of outputs spent by this transaction (for fee calculation).
     */
    CAmount GetValueIn(const CTransaction& tx) const;

    /**
     * Check if all inputs are available.
     */
    bool HaveInputs(const CTransaction& tx) const;

    /**
     * Uncache an entry (useful for memory management).
     * Only removes clean entries; dirty entries must be flushed first.
     *
     * @return true if entry was removed, false if dirty or not found
     */
    bool Uncache(const COutPoint& outpoint);

private:
    IUTXOSet* m_base;
    mutable std::unordered_map<COutPoint, CCoinsCacheEntry, OutPointHasher> m_cache;
    mutable std::mutex m_mutex;
    uint256 m_hashBlock;
    mutable bool m_hashBlockDirty{false};
};

/**
 * Create a UTXO set.
 *
 * @param type  "disk" or "memory"
 */
std::unique_ptr<IUTXOSet> CreateUTXOSet(const std::string& type = "disk");

// ============================================================================
// AssumeUTXO Snapshot Support
// ============================================================================

/**
 * UTXO snapshot metadata.
 *
 * Stored at the beginning of a snapshot file to enable validation.
 */
struct UTXOSnapshotMetadata {
    static constexpr uint32_t SNAPSHOT_MAGIC = 0x494E5455;  // "INTU" in ASCII
    static constexpr uint32_t SNAPSHOT_VERSION = 1;

    uint32_t magic{SNAPSHOT_MAGIC};
    uint32_t version{SNAPSHOT_VERSION};
    int32_t height{0};              // Block height of snapshot
    uint256 blockhash;              // Block hash at that height
    uint256 utxoSetHash;            // Hash of serialized UTXO set
    uint64_t nCoins{0};             // Number of UTXOs in snapshot
    uint64_t nTxs{0};               // Cumulative transaction count

    template<typename Stream>
    void Serialize(Stream& s) const
    {
        ::Serialize(s, magic);
        ::Serialize(s, version);
        ::Serialize(s, height);
        ::Serialize(s, blockhash);
        ::Serialize(s, utxoSetHash);
        ::Serialize(s, nCoins);
        ::Serialize(s, nTxs);
    }

    template<typename Stream>
    void Unserialize(Stream& s)
    {
        ::Unserialize(s, magic);
        ::Unserialize(s, version);
        ::Unserialize(s, height);
        ::Unserialize(s, blockhash);
        ::Unserialize(s, utxoSetHash);
        ::Unserialize(s, nCoins);
        ::Unserialize(s, nTxs);
    }

    /**
     * Validate metadata fields.
     */
    bool IsValid() const {
        return magic == SNAPSHOT_MAGIC && version == SNAPSHOT_VERSION && height >= 0;
    }
};

/**
 * Result of a snapshot operation.
 */
enum class SnapshotResult {
    SUCCESS,
    OPEN_FAILED,
    WRITE_FAILED,
    READ_FAILED,
    INVALID_MAGIC,
    INVALID_VERSION,
    HASH_MISMATCH,
    COIN_COUNT_MISMATCH,
};

/**
 * Convert snapshot result to string.
 */
std::string SnapshotResultToString(SnapshotResult result);

/**
 * Dump UTXO set to snapshot file.
 *
 * @param utxoSet  The UTXO set to dump
 * @param path     Output file path
 * @param metadata Output metadata (filled in with hash/count info)
 * @return SnapshotResult indicating success or failure
 */
SnapshotResult DumpUTXOSnapshot(
    const IUTXOSet& utxoSet,
    const std::filesystem::path& path,
    UTXOSnapshotMetadata& metadata);

/**
 * Load UTXO set from snapshot file.
 *
 * @param utxoSet   The UTXO set to load into (should be empty)
 * @param path      Input file path
 * @param metadata  Output: the metadata from the snapshot
 * @param verify    Whether to verify the hash after loading
 * @return SnapshotResult indicating success or failure
 */
SnapshotResult LoadUTXOSnapshot(
    IUTXOSet& utxoSet,
    const std::filesystem::path& path,
    UTXOSnapshotMetadata& metadata,
    bool verify = true);

/**
 * Verify a snapshot file without loading.
 *
 * @param path      Input file path
 * @param metadata  Output: the metadata from the snapshot
 * @return SnapshotResult indicating success or failure
 */
SnapshotResult VerifyUTXOSnapshot(
    const std::filesystem::path& path,
    UTXOSnapshotMetadata& metadata);

/**
 * Calculate hash of UTXO set for comparison.
 *
 * Uses deterministic ordering (sorted by outpoint).
 *
 * @param utxoSet  The UTXO set to hash
 * @return SHA256 hash of serialized UTXO set
 */
uint256 CalculateUTXOSetHash(const IUTXOSet& utxoSet);

} // namespace storage

#endif // INTCOIN_STORAGE_UTXO_H
