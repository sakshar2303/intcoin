// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <storage/utxo.h>

#include <consensus/params.h>
#include <crypto/interface/hash.h>
#include <util/serialize.h>

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace storage {

// Key prefixes for UTXO database
static constexpr uint8_t DB_COIN = 'c';       // outpoint -> Coin
static constexpr uint8_t DB_BEST_BLOCK = 'B'; // -> best block hash

// ============================================================================
// UTXOStats
// ============================================================================

std::string UTXOStats::ToString() const
{
    std::ostringstream ss;
    ss << "coins=" << nCoins
       << " txs=" << nTransactions
       << " total=" << nTotalAmount
       << " size=" << nBogoSize;
    return ss.str();
}

// ============================================================================
// OutPointHasher
// ============================================================================

size_t OutPointHasher::operator()(const COutPoint& outpoint) const noexcept
{
    // Combine hash of txid with output index
    size_t h = 0;
    const uint8_t* data = outpoint.hash.begin();
    for (size_t i = 0; i < 32; i += sizeof(size_t)) {
        size_t chunk = 0;
        for (size_t j = 0; j < sizeof(size_t) && i + j < 32; ++j) {
            chunk |= static_cast<size_t>(data[i + j]) << (j * 8);
        }
        h ^= chunk + 0x9e3779b9 + (h << 6) + (h >> 2);
    }
    h ^= static_cast<size_t>(outpoint.n) + 0x9e3779b9 + (h << 6) + (h >> 2);
    return h;
}

// ============================================================================
// UTXOSet implementation
// ============================================================================

UTXOSet::UTXOSet(bool useMemoryDb) : m_useMemoryDb{useMemoryDb} {}

UTXOSet::~UTXOSet()
{
    Shutdown();
}

bool UTXOSet::Init(const std::filesystem::path& datadir)
{
    std::unique_lock lock(m_mutex);

    if (m_initialized) {
        return true;
    }

    auto utxoDir = datadir / "chainstate";

    std::error_code ec;
    std::filesystem::create_directories(utxoDir, ec);
    if (ec) {
        return false;
    }

    if (m_useMemoryDb) {
        m_db = CreateDatabase("memory");
    } else {
#ifdef USE_LEVELDB
        m_db = CreateDatabase("leveldb");
#else
        m_db = CreateDatabase("memory");
#endif
    }
    if (!m_db) {
        return false;
    }

    DBOptions options;
    options.create_if_missing = true;
    if (m_db->Open(utxoDir.string(), options) != DBError::OK) {
        return false;
    }

    // Load best block
    std::vector<uint8_t> key = {DB_BEST_BLOCK};
    std::vector<uint8_t> value;
    if (m_db->Get(key, value) == DBError::OK && value.size() == 32) {
        std::copy(value.begin(), value.end(), m_bestBlock.begin());
    }

    m_initialized = true;
    return true;
}

void UTXOSet::Shutdown()
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    // Compact directly instead of calling Flush() to avoid deadlock.
    // Flush() also acquires m_mutex which would deadlock since std::shared_mutex
    // is not recursive.
    if (m_db) {
        m_db->Compact();
    }

    if (m_db) {
        m_db->Close();
        m_db.reset();
    }

    m_initialized = false;
}

std::vector<uint8_t> UTXOSet::MakeKey(const COutPoint& outpoint) const
{
    std::vector<uint8_t> key;
    key.reserve(1 + 32 + 4);
    key.push_back(DB_COIN);
    key.insert(key.end(), outpoint.hash.begin(), outpoint.hash.end());
    key.push_back(static_cast<uint8_t>(outpoint.n & 0xFF));
    key.push_back(static_cast<uint8_t>((outpoint.n >> 8) & 0xFF));
    key.push_back(static_cast<uint8_t>((outpoint.n >> 16) & 0xFF));
    key.push_back(static_cast<uint8_t>((outpoint.n >> 24) & 0xFF));
    return key;
}

std::optional<Coin> UTXOSet::GetCoin(const COutPoint& outpoint) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized) {
        return std::nullopt;
    }

    std::vector<uint8_t> key = MakeKey(outpoint);
    std::vector<uint8_t> value;

    if (m_db->Get(key, value) != DBError::OK) {
        return std::nullopt;
    }

    try {
        DataStream ss(value);
        Coin coin;
        ss >> coin;
        return coin;
    } catch (const std::ios_base::failure&) {
        // Deserialization failed - corrupted or invalid data
        return std::nullopt;
    } catch (const std::exception&) {
        // Other standard exceptions (e.g., std::length_error, std::out_of_range)
        return std::nullopt;
    }
}

bool UTXOSet::HaveCoin(const COutPoint& outpoint) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    return m_db->Exists(MakeKey(outpoint));
}

bool UTXOSet::AddCoin(const COutPoint& outpoint, Coin coin, bool overwrite)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    std::vector<uint8_t> key = MakeKey(outpoint);

    if (!overwrite && m_db->Exists(key)) {
        return false;
    }

    DataStream ss;
    ss << coin;
    std::vector<uint8_t> value(ss.begin(), ss.end());

    if (m_db->Put(key, value) != DBError::OK) {
        return false;
    }

    // Update cached stats
    UpdateStatsOnAdd(coin);
    return true;
}

bool UTXOSet::SpendCoin(const COutPoint& outpoint)
{
    Coin unused;
    return SpendCoin(outpoint, unused);
}

bool UTXOSet::SpendCoin(const COutPoint& outpoint, Coin& coin)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    std::vector<uint8_t> key = MakeKey(outpoint);
    std::vector<uint8_t> value;

    if (m_db->Get(key, value) != DBError::OK) {
        return false;
    }

    try {
        DataStream ss(value);
        ss >> coin;
    } catch (const std::ios_base::failure&) {
        // Deserialization failed - corrupted coin data
        return false;
    } catch (const std::exception&) {
        // Other standard exceptions
        return false;
    }

    if (m_db->Delete(key) != DBError::OK) {
        return false;
    }

    // Update cached stats
    UpdateStatsOnSpend(coin);
    return true;
}

void UTXOSet::AddCoins(const CTransaction& tx, int32_t height)
{
    bool isCoinbase = tx.IsCoinBase();
    uint256 txid = tx.GetHash();

    for (uint32_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];

        // Skip OP_RETURN outputs (unspendable)
        if (!out.scriptPubKey.empty() && out.scriptPubKey[0] == 0x6a) {  // OP_RETURN
            continue;
        }

        COutPoint outpoint(txid, i);
        Coin coin(out, height, isCoinbase);
        AddCoin(outpoint, std::move(coin), false);
    }
}

uint256 UTXOSet::GetBestBlock() const
{
    std::shared_lock lock(m_mutex);
    return m_bestBlock;
}

void UTXOSet::SetBestBlock(const uint256& hash)
{
    std::unique_lock lock(m_mutex);

    m_bestBlock = hash;

    if (m_initialized && m_db) {
        std::vector<uint8_t> key = {DB_BEST_BLOCK};
        std::vector<uint8_t> value(hash.begin(), hash.end());
        m_db->Put(key, value);
    }
}

UTXOStats UTXOSet::GetStats() const
{
    std::shared_lock lock(m_mutex);

    // Return cached stats if valid
    if (m_statsValid) {
        return m_cachedStats;
    }

    // Recalculate stats (expensive for large UTXO sets)
    UTXOStats stats;

    if (!m_initialized || !m_db) {
        return stats;
    }

    auto iter = m_db->NewIterator();
    std::vector<uint8_t> prefix = {DB_COIN};
    iter->Seek(prefix);

    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();

    std::set<uint256> seenTxids;

    while (iter->Valid()) {
        auto key = iter->Key();
        if (key.empty() || key[0] != DB_COIN) {
            break;
        }

        auto value = iter->Value();
        try {
            DataStream ss(std::vector<uint8_t>(value.begin(), value.end()));
            Coin coin;
            ss >> coin;

            if (!coin.IsSpent()) {
                ++stats.nCoins;
                stats.nTotalAmount += coin.GetValue();
                stats.nBogoSize += 32 + 4 + value.size();  // outpoint + coin

                // Extract txid from key
                if (key.size() >= 33) {
                    uint256 txid;
                    std::copy(key.begin() + 1, key.begin() + 33, txid.begin());
                    seenTxids.insert(txid);
                }

                // Update hash
                hasher->Update(crypto::ByteSpan{key.data(), key.size()});
                hasher->Update(crypto::ByteSpan{value.data(), value.size()});
            }
        } catch (const std::ios_base::failure&) {
            // Skip malformed coin entries during stats calculation
        } catch (const std::exception&) {
            // Skip entries that cause other parsing errors
        }

        iter->Next();
    }

    stats.nTransactions = seenTxids.size();

    auto hashResult = hasher->Finalize();
    std::copy(hashResult.begin(), hashResult.end(), stats.hashSerialized.begin());

    // Cache the results
    m_cachedStats = stats;
    m_statsValid = true;

    return stats;
}

void UTXOSet::UpdateStatsOnAdd(const Coin& coin)
{
    // Note: Caller must hold unique lock
    if (m_statsValid) {
        m_cachedStats.nCoins++;
        m_cachedStats.nTotalAmount += coin.GetValue();
        m_cachedStats.nBogoSize += 32 + 4 + 8 + coin.out.scriptPubKey.size();
        // Hash is invalidated - would need more complex tracking to update incrementally
        m_cachedStats.hashSerialized.SetNull();
    }
}

void UTXOSet::UpdateStatsOnSpend(const Coin& coin)
{
    // Note: Caller must hold unique lock
    if (m_statsValid && m_cachedStats.nCoins > 0) {
        m_cachedStats.nCoins--;
        m_cachedStats.nTotalAmount -= coin.GetValue();
        if (m_cachedStats.nBogoSize >= 32 + 4 + 8 + coin.out.scriptPubKey.size()) {
            m_cachedStats.nBogoSize -= 32 + 4 + 8 + coin.out.scriptPubKey.size();
        }
        // Hash is invalidated
        m_cachedStats.hashSerialized.SetNull();
    }
}

void UTXOSet::InvalidateStatsCache()
{
    std::unique_lock lock(m_mutex);
    m_statsValid = false;
}

uint64_t UTXOSet::GetCoinCount() const
{
    return GetStats().nCoins;
}

CAmount UTXOSet::GetTotalValue() const
{
    return GetStats().nTotalAmount;
}

void UTXOSet::Flush()
{
    std::unique_lock lock(m_mutex);

    if (m_db) {
        m_db->Compact();
    }
}

bool UTXOSet::BatchWrite(
    const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
    const uint256& hashBlock)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized || !m_db) {
        return false;
    }

    auto batch = m_db->NewBatch();

    for (const auto& [outpoint, coin] : coins) {
        std::vector<uint8_t> key = MakeKey(outpoint);

        if (coin.IsSpent()) {
            batch->Delete(key);
        } else {
            DataStream ss;
            ss << coin;
            batch->Put(key, std::span<const uint8_t>(ss.data(), ss.size()));
        }
    }

    // Update best block
    if (!hashBlock.IsNull()) {
        std::vector<uint8_t> key = {DB_BEST_BLOCK};
        std::vector<uint8_t> value(hashBlock.begin(), hashBlock.end());
        batch->Put(key, value);
        m_bestBlock = hashBlock;
    }

    if (m_db->Write(*batch) != DBError::OK) {
        return false;
    }

    // Invalidate stats cache after bulk update
    m_statsValid = false;
    return true;
}

uint64_t UTXOSet::ForEachCoin(
    std::function<bool(const COutPoint&, const Coin&)> callback) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized || !m_db) {
        return 0;
    }

    uint64_t count = 0;
    auto iter = m_db->NewIterator();
    std::vector<uint8_t> prefix = {DB_COIN};
    iter->Seek(prefix);

    while (iter->Valid()) {
        auto key = iter->Key();
        if (key.empty() || key[0] != DB_COIN) {
            break;
        }

        // Extract outpoint from key (prefix + 32-byte txid + 4-byte index)
        if (key.size() >= 37) {
            COutPoint outpoint;
            std::copy(key.begin() + 1, key.begin() + 33, outpoint.hash.begin());
            outpoint.n = static_cast<uint32_t>(key[33]) |
                        (static_cast<uint32_t>(key[34]) << 8) |
                        (static_cast<uint32_t>(key[35]) << 16) |
                        (static_cast<uint32_t>(key[36]) << 24);

            auto value = iter->Value();
            try {
                DataStream ss(std::vector<uint8_t>(value.begin(), value.end()));
                Coin coin;
                ss >> coin;

                if (!coin.IsSpent()) {
                    ++count;
                    if (!callback(outpoint, coin)) {
                        break;  // Caller requested early termination
                    }
                }
            } catch (const std::ios_base::failure&) {
                // Skip invalid entries - corrupted coin data
            } catch (const std::exception&) {
                // Skip entries that cause other parsing errors
            }
        }

        iter->Next();
    }

    return count;
}

// ============================================================================
// MemoryUTXOSet implementation
// ============================================================================

bool MemoryUTXOSet::Init(const std::filesystem::path& /*datadir*/)
{
    std::lock_guard lock(m_mutex);
    m_initialized = true;
    return true;
}

void MemoryUTXOSet::Shutdown()
{
    std::lock_guard lock(m_mutex);
    m_coins.clear();
    m_initialized = false;
}

std::optional<Coin> MemoryUTXOSet::GetCoin(const COutPoint& outpoint) const
{
    std::lock_guard lock(m_mutex);

    auto it = m_coins.find(outpoint);
    if (it == m_coins.end() || it->second.IsSpent()) {
        return std::nullopt;
    }

    return it->second;
}

bool MemoryUTXOSet::HaveCoin(const COutPoint& outpoint) const
{
    std::lock_guard lock(m_mutex);

    auto it = m_coins.find(outpoint);
    return it != m_coins.end() && !it->second.IsSpent();
}

bool MemoryUTXOSet::AddCoin(const COutPoint& outpoint, Coin coin, bool overwrite)
{
    std::lock_guard lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    if (!overwrite && m_coins.count(outpoint) > 0 && !m_coins[outpoint].IsSpent()) {
        return false;
    }

    m_coins[outpoint] = std::move(coin);
    return true;
}

bool MemoryUTXOSet::SpendCoin(const COutPoint& outpoint)
{
    Coin unused;
    return SpendCoin(outpoint, unused);
}

bool MemoryUTXOSet::SpendCoin(const COutPoint& outpoint, Coin& coin)
{
    std::lock_guard lock(m_mutex);

    auto it = m_coins.find(outpoint);
    if (it == m_coins.end() || it->second.IsSpent()) {
        return false;
    }

    coin = it->second;
    m_coins.erase(it);
    return true;
}

void MemoryUTXOSet::AddCoins(const CTransaction& tx, int32_t height)
{
    bool isCoinbase = tx.IsCoinBase();
    uint256 txid = tx.GetHash();

    for (uint32_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];

        if (!out.scriptPubKey.empty() && out.scriptPubKey[0] == 0x6a) {
            continue;
        }

        COutPoint outpoint(txid, i);
        Coin coin(out, height, isCoinbase);
        AddCoin(outpoint, std::move(coin), false);
    }
}

uint256 MemoryUTXOSet::GetBestBlock() const
{
    std::lock_guard lock(m_mutex);
    return m_bestBlock;
}

void MemoryUTXOSet::SetBestBlock(const uint256& hash)
{
    std::lock_guard lock(m_mutex);
    m_bestBlock = hash;
}

UTXOStats MemoryUTXOSet::GetStats() const
{
    std::lock_guard lock(m_mutex);

    UTXOStats stats;
    std::set<uint256> seenTxids;

    // Create hasher for deterministic UTXO set hash
    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();

    // For deterministic hash, we need to process entries in sorted order.
    // Collect outpoints and sort them.
    std::vector<COutPoint> sortedOutpoints;
    sortedOutpoints.reserve(m_coins.size());
    for (const auto& [outpoint, coin] : m_coins) {
        if (!coin.IsSpent()) {
            sortedOutpoints.push_back(outpoint);
        }
    }

    // Sort by txid then output index for deterministic ordering
    std::sort(sortedOutpoints.begin(), sortedOutpoints.end(),
        [](const COutPoint& a, const COutPoint& b) {
            if (a.hash != b.hash) {
                return a.hash < b.hash;
            }
            return a.n < b.n;
        });

    // Process in sorted order
    for (const COutPoint& outpoint : sortedOutpoints) {
        auto it = m_coins.find(outpoint);
        if (it == m_coins.end()) continue;

        const Coin& coin = it->second;
        if (coin.IsSpent()) continue;

        ++stats.nCoins;
        stats.nTotalAmount += coin.GetValue();
        stats.nBogoSize += 32 + 4 + 8 + coin.out.scriptPubKey.size();
        seenTxids.insert(outpoint.hash);

        // Update hash with serialized outpoint and coin
        std::vector<uint8_t> keyData;
        VectorWriter keyWriter(keyData, 0);
        ::Serialize(keyWriter, outpoint);

        std::vector<uint8_t> coinData;
        VectorWriter coinWriter(coinData, 0);
        ::Serialize(coinWriter, coin);

        hasher->Update(crypto::ByteSpan{keyData.data(), keyData.size()});
        hasher->Update(crypto::ByteSpan{coinData.data(), coinData.size()});
    }

    stats.nTransactions = seenTxids.size();

    // Finalize hash
    auto hashResult = hasher->Finalize();
    std::copy(hashResult.begin(), hashResult.end(), stats.hashSerialized.begin());

    return stats;
}

uint64_t MemoryUTXOSet::GetCoinCount() const
{
    std::lock_guard lock(m_mutex);

    uint64_t count = 0;
    for (const auto& [outpoint, coin] : m_coins) {
        if (!coin.IsSpent()) {
            ++count;
        }
    }
    return count;
}

CAmount MemoryUTXOSet::GetTotalValue() const
{
    std::lock_guard lock(m_mutex);

    CAmount total = 0;
    for (const auto& [outpoint, coin] : m_coins) {
        if (!coin.IsSpent()) {
            total += coin.GetValue();
        }
    }
    return total;
}

bool MemoryUTXOSet::BatchWrite(
    const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
    const uint256& hashBlock)
{
    std::lock_guard lock(m_mutex);

    for (const auto& [outpoint, coin] : coins) {
        if (coin.IsSpent()) {
            m_coins.erase(outpoint);
        } else {
            m_coins[outpoint] = coin;
        }
    }

    if (!hashBlock.IsNull()) {
        m_bestBlock = hashBlock;
    }

    return true;
}

uint64_t MemoryUTXOSet::ForEachCoin(
    std::function<bool(const COutPoint&, const Coin&)> callback) const
{
    std::lock_guard lock(m_mutex);

    // For deterministic iteration, sort outpoints first
    std::vector<COutPoint> sortedOutpoints;
    sortedOutpoints.reserve(m_coins.size());
    for (const auto& [outpoint, coin] : m_coins) {
        if (!coin.IsSpent()) {
            sortedOutpoints.push_back(outpoint);
        }
    }

    std::sort(sortedOutpoints.begin(), sortedOutpoints.end(),
        [](const COutPoint& a, const COutPoint& b) {
            if (a.hash != b.hash) return a.hash < b.hash;
            return a.n < b.n;
        });

    uint64_t count = 0;
    for (const COutPoint& outpoint : sortedOutpoints) {
        auto it = m_coins.find(outpoint);
        if (it != m_coins.end() && !it->second.IsSpent()) {
            ++count;
            if (!callback(outpoint, it->second)) {
                break;  // Caller requested early termination
            }
        }
    }

    return count;
}

// ============================================================================
// CCoinsViewCache implementation
// ============================================================================

CCoinsViewCache::CCoinsViewCache(IUTXOSet* base)
    : m_base{base}
{
}

std::optional<Coin> CCoinsViewCache::GetCoin(const COutPoint& outpoint) const
{
    std::lock_guard lock(m_mutex);

    // Check cache first
    auto it = m_cache.find(outpoint);
    if (it != m_cache.end()) {
        if (it->second.coin.IsSpent()) {
            return std::nullopt;
        }
        return it->second.coin;
    }

    // Fetch from base and cache (not dirty - just caching for read)
    auto coin = m_base->GetCoin(outpoint);
    if (coin) {
        m_cache[outpoint] = CCoinsCacheEntry(*coin, false, false);
    }

    return coin;
}

bool CCoinsViewCache::HaveCoin(const COutPoint& outpoint) const
{
    auto coin = GetCoin(outpoint);
    return coin.has_value();
}

bool CCoinsViewCache::AddCoin(const COutPoint& outpoint, Coin coin, bool overwrite)
{
    std::lock_guard lock(m_mutex);

    auto it = m_cache.find(outpoint);
    if (!overwrite && it != m_cache.end() && !it->second.coin.IsSpent()) {
        return false;
    }

    // Check if this is a new entry (not in base)
    bool fresh = (it == m_cache.end() || it->second.fresh) && !m_base->HaveCoin(outpoint);

    // Mark as dirty (modified)
    m_cache[outpoint] = CCoinsCacheEntry(std::move(coin), true, fresh);
    return true;
}

bool CCoinsViewCache::SpendCoin(const COutPoint& outpoint)
{
    Coin unused;
    return SpendCoin(outpoint, unused);
}

bool CCoinsViewCache::SpendCoin(const COutPoint& outpoint, Coin& coin)
{
    std::lock_guard lock(m_mutex);

    auto it = m_cache.find(outpoint);
    if (it != m_cache.end()) {
        if (it->second.coin.IsSpent()) {
            return false;
        }
        coin = it->second.coin;

        // If entry is fresh (never in base), we can just remove it
        if (it->second.fresh) {
            m_cache.erase(it);
        } else {
            // Mark as spent and dirty
            it->second.coin.Clear();
            it->second.dirty = true;
        }
        return true;
    }

    // Not in cache, try base
    auto baseCoin = m_base->GetCoin(outpoint);
    if (!baseCoin) {
        return false;
    }

    coin = *baseCoin;

    // Add spent entry to cache (dirty, not fresh since it exists in base)
    Coin spent;
    spent.Clear();
    m_cache[outpoint] = CCoinsCacheEntry(std::move(spent), true, false);

    return true;
}

void CCoinsViewCache::AddCoins(const CTransaction& tx, int32_t height)
{
    bool isCoinbase = tx.IsCoinBase();
    uint256 txid = tx.GetHash();

    for (uint32_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];

        if (!out.scriptPubKey.empty() && out.scriptPubKey[0] == 0x6a) {
            continue;
        }

        COutPoint outpoint(txid, i);
        Coin coin(out, height, isCoinbase);
        AddCoin(outpoint, std::move(coin), false);
    }
}

uint256 CCoinsViewCache::GetBestBlock() const
{
    std::lock_guard lock(m_mutex);

    if (!m_hashBlock.IsNull()) {
        return m_hashBlock;
    }

    return m_base->GetBestBlock();
}

void CCoinsViewCache::SetBestBlock(const uint256& hash)
{
    std::lock_guard lock(m_mutex);
    m_hashBlock = hash;
    m_hashBlockDirty = true;
}

UTXOStats CCoinsViewCache::GetStats() const
{
    // Combine base stats with cached changes for accurate statistics.
    //
    // IMPORTANT: This provides a view of the UTXO set including unflushed
    // cache modifications. For consensus-critical operations, ensure the
    // cache is flushed first to get authoritative base statistics.

    std::lock_guard lock(m_mutex);

    // Start with base stats
    UTXOStats stats = m_base->GetStats();

    // Create hasher for combined hash
    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();

    // Include base hash in combined hash
    hasher->Update(crypto::ByteSpan{stats.hashSerialized.begin(), 32});

    // Track txids for transaction count adjustment
    std::set<uint256> cachedTxids;

    // Adjust stats for cached modifications
    for (const auto& [outpoint, entry] : m_cache) {
        // Check if this outpoint exists in base
        auto baseCoin = m_base->GetCoin(outpoint);

        if (entry.coin.IsSpent()) {
            // Coin is marked spent in cache
            if (baseCoin && !baseCoin->IsSpent()) {
                // Was in base, now spent - subtract from stats
                --stats.nCoins;
                stats.nTotalAmount -= baseCoin->GetValue();
                stats.nBogoSize -= 32 + 4 + 8 + baseCoin->out.scriptPubKey.size();
            }
        } else {
            // Coin is unspent in cache
            if (!baseCoin || baseCoin->IsSpent()) {
                // New coin not in base - add to stats
                ++stats.nCoins;
                stats.nTotalAmount += entry.coin.GetValue();
                stats.nBogoSize += 32 + 4 + 8 + entry.coin.out.scriptPubKey.size();
                cachedTxids.insert(outpoint.hash);
            } else if (baseCoin->GetValue() != entry.coin.GetValue()) {
                // Modified coin (different value) - adjust
                stats.nTotalAmount += entry.coin.GetValue() - baseCoin->GetValue();
            }
        }

        // Update hash with cached entry
        std::vector<uint8_t> keyData;
        VectorWriter keyWriter(keyData, 0);
        ::Serialize(keyWriter, outpoint);

        std::vector<uint8_t> coinData;
        VectorWriter coinWriter(coinData, 0);
        ::Serialize(coinWriter, entry.coin);

        hasher->Update(crypto::ByteSpan{keyData.data(), keyData.size()});
        hasher->Update(crypto::ByteSpan{coinData.data(), coinData.size()});
    }

    // Note: Transaction count adjustment is approximate - we add new txids
    // but don't subtract txids that may have had all outputs spent.
    // For precise transaction count, flush the cache first.
    stats.nTransactions += cachedTxids.size();

    // Update combined hash
    auto hashResult = hasher->Finalize();
    std::copy(hashResult.begin(), hashResult.end(), stats.hashSerialized.begin());

    return stats;
}

uint64_t CCoinsViewCache::GetCoinCount() const
{
    return m_base->GetCoinCount();
}

CAmount CCoinsViewCache::GetTotalValue() const
{
    return m_base->GetTotalValue();
}

void CCoinsViewCache::Flush()
{
    std::lock_guard lock(m_mutex);

    // Count dirty entries
    size_t dirtyCount = 0;
    for (const auto& [outpoint, entry] : m_cache) {
        if (entry.dirty) {
            ++dirtyCount;
        }
    }

    if (dirtyCount == 0 && !m_hashBlockDirty) {
        return;
    }

    // Build map of only dirty entries
    std::unordered_map<COutPoint, Coin, OutPointHasher> dirtyCoins;
    dirtyCoins.reserve(dirtyCount);

    for (const auto& [outpoint, entry] : m_cache) {
        if (entry.dirty) {
            dirtyCoins[outpoint] = entry.coin;
        }
    }

    // CRITICAL: Only clear dirty state if write succeeds.
    // If BatchWrite fails, we must retain the dirty data so that:
    // 1. Subsequent flush attempts can retry the write
    // 2. GetBestBlock() continues returning the pending value
    // 3. No data is silently lost
    //
    // Clearing dirty state on failure would cause:
    // - Silent data loss (coins and best block updates)
    // - Chain state corruption (UTXO set out of sync with chain)
    // - Unrecoverable state (dirty flag cleared, can't retry)
    if (!m_base->BatchWrite(dirtyCoins, m_hashBlockDirty ? m_hashBlock : uint256())) {
        // Write failed - retain dirty state for retry
        // In production, this should also be logged as a critical error
        return;
    }

    // Write succeeded - clear entire cache (frees memory)
    // Clean entries can be re-fetched from base if needed
    m_cache.clear();
    m_hashBlockDirty = false;
}

bool CCoinsViewCache::BatchWrite(
    const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
    const uint256& hashBlock)
{
    std::lock_guard lock(m_mutex);

    for (const auto& [outpoint, coin] : coins) {
        auto it = m_cache.find(outpoint);
        bool fresh = (it == m_cache.end() || it->second.fresh) && !m_base->HaveCoin(outpoint);
        m_cache[outpoint] = CCoinsCacheEntry(coin, true, fresh);
    }

    if (!hashBlock.IsNull()) {
        m_hashBlock = hashBlock;
        m_hashBlockDirty = true;
    }

    return true;
}

bool CCoinsViewCache::HasUnflushedData() const
{
    std::lock_guard lock(m_mutex);

    if (m_hashBlockDirty) {
        return true;
    }

    // Check for any dirty entries
    for (const auto& [outpoint, entry] : m_cache) {
        if (entry.dirty) {
            return true;
        }
    }

    return false;
}

size_t CCoinsViewCache::GetCacheSize() const
{
    std::lock_guard lock(m_mutex);
    return m_cache.size();
}

size_t CCoinsViewCache::GetDirtyCount() const
{
    std::lock_guard lock(m_mutex);
    size_t count = 0;
    for (const auto& [outpoint, entry] : m_cache) {
        if (entry.dirty) {
            ++count;
        }
    }
    return count;
}

bool CCoinsViewCache::HaveCoinInCache(const COutPoint& outpoint) const
{
    std::lock_guard lock(m_mutex);
    return m_cache.count(outpoint) > 0;
}

bool CCoinsViewCache::Uncache(const COutPoint& outpoint)
{
    std::lock_guard lock(m_mutex);
    auto it = m_cache.find(outpoint);
    if (it == m_cache.end()) {
        return false;  // Not in cache
    }
    if (it->second.dirty) {
        return false;  // Can't uncache dirty entries
    }
    m_cache.erase(it);
    return true;
}

CAmount CCoinsViewCache::GetValueIn(const CTransaction& tx) const
{
    if (tx.IsCoinBase()) {
        return 0;
    }

    CAmount total = 0;
    for (const CTxIn& input : tx.vin) {
        auto coin = GetCoin(input.prevout);
        if (coin) {
            total += coin->GetValue();
        }
    }

    return total;
}

bool CCoinsViewCache::HaveInputs(const CTransaction& tx) const
{
    if (tx.IsCoinBase()) {
        return true;
    }

    for (const CTxIn& input : tx.vin) {
        if (!HaveCoin(input.prevout)) {
            return false;
        }
    }

    return true;
}

uint64_t CCoinsViewCache::ForEachCoin(
    std::function<bool(const COutPoint&, const Coin&)> callback) const
{
    // For accurate iteration, we need to combine base and cache.
    // This is expensive for large UTXO sets; consider flushing first.

    std::lock_guard lock(m_mutex);

    // Track which outpoints we've seen from cache
    std::set<COutPoint> seenFromCache;

    uint64_t count = 0;

    // First, iterate through base (will include items not in cache)
    m_base->ForEachCoin([&](const COutPoint& outpoint, const Coin& baseCoin) {
        // Check if this outpoint is overridden in cache
        auto cacheIt = m_cache.find(outpoint);
        if (cacheIt != m_cache.end()) {
            // Use cached version
            if (!cacheIt->second.coin.IsSpent()) {
                ++count;
                if (!callback(outpoint, cacheIt->second.coin)) {
                    return false;
                }
            }
            seenFromCache.insert(outpoint);
        } else {
            // Use base version
            ++count;
            if (!callback(outpoint, baseCoin)) {
                return false;
            }
        }
        return true;
    });

    // Then add any cache entries not in base
    for (const auto& [outpoint, entry] : m_cache) {
        if (!entry.coin.IsSpent() && seenFromCache.find(outpoint) == seenFromCache.end()) {
            ++count;
            if (!callback(outpoint, entry.coin)) {
                break;
            }
        }
    }

    return count;
}

// ============================================================================
// Factory function
// ============================================================================

std::unique_ptr<IUTXOSet> CreateUTXOSet(const std::string& type)
{
    if (type == "memory") {
        // Use pure in-memory UTXO set (no database at all)
        return std::make_unique<MemoryUTXOSet>();
    }
    if (type == "leveldb") {
        // Use LevelDB-backed UTXO set (persists to disk)
        return std::make_unique<UTXOSet>(false);
    }
    // Default: use LevelDB if available, otherwise memory database
    return std::make_unique<UTXOSet>();
}

// ============================================================================
// AssumeUTXO Snapshot Support
// ============================================================================

std::string SnapshotResultToString(SnapshotResult result)
{
    switch (result) {
        case SnapshotResult::SUCCESS: return "success";
        case SnapshotResult::OPEN_FAILED: return "failed to open file";
        case SnapshotResult::WRITE_FAILED: return "write failed";
        case SnapshotResult::READ_FAILED: return "read failed";
        case SnapshotResult::INVALID_MAGIC: return "invalid magic bytes";
        case SnapshotResult::INVALID_VERSION: return "invalid version";
        case SnapshotResult::HASH_MISMATCH: return "hash mismatch";
        case SnapshotResult::COIN_COUNT_MISMATCH: return "coin count mismatch";
        default: return "unknown error";
    }
}

/**
 * Helper to serialize an outpoint+coin pair for hashing.
 */
static void SerializeOutpointCoin(
    std::vector<uint8_t>& out,
    const COutPoint& outpoint,
    const Coin& coin)
{
    VectorWriter writer(out, out.size());
    ::Serialize(writer, outpoint);
    ::Serialize(writer, coin);
}

uint256 CalculateUTXOSetHash(const IUTXOSet& utxoSet)
{
    // For a deterministic hash, we need to iterate in sorted order.
    // Since IUTXOSet doesn't expose an iterator, we use GetStats() which
    // already calculates hashSerialized in a deterministic way.
    return utxoSet.GetStats().hashSerialized;
}

SnapshotResult DumpUTXOSnapshot(
    const IUTXOSet& utxoSet,
    const std::filesystem::path& path,
    UTXOSnapshotMetadata& metadata)
{
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        return SnapshotResult::OPEN_FAILED;
    }

    // Get stats for metadata
    auto stats = utxoSet.GetStats();

    // Fill in metadata
    metadata.magic = UTXOSnapshotMetadata::SNAPSHOT_MAGIC;
    metadata.version = UTXOSnapshotMetadata::SNAPSHOT_VERSION;
    metadata.blockhash = utxoSet.GetBestBlock();
    metadata.utxoSetHash = stats.hashSerialized;
    metadata.nCoins = stats.nCoins;
    metadata.nTxs = stats.nTransactions;

    // Write metadata
    std::vector<uint8_t> metadataBytes;
    VectorWriter metaWriter(metadataBytes, 0);
    metadata.Serialize(metaWriter);

    file.write(reinterpret_cast<const char*>(metadataBytes.data()), metadataBytes.size());
    if (!file) {
        return SnapshotResult::WRITE_FAILED;
    }

    // Write number of coins
    uint64_t coinCount = stats.nCoins;
    file.write(reinterpret_cast<const char*>(&coinCount), sizeof(coinCount));
    if (!file) {
        return SnapshotResult::WRITE_FAILED;
    }

    // Iterate over all coins and serialize them
    uint64_t writtenCoins = 0;
    bool writeError = false;

    utxoSet.ForEachCoin([&](const COutPoint& outpoint, const Coin& coin) {
        if (writeError) return false;

        std::vector<uint8_t> coinData;
        VectorWriter coinWriter(coinData, 0);
        ::Serialize(coinWriter, outpoint);
        ::Serialize(coinWriter, coin);

        // Write length-prefixed coin data
        uint32_t dataLen = static_cast<uint32_t>(coinData.size());
        file.write(reinterpret_cast<const char*>(&dataLen), sizeof(dataLen));
        file.write(reinterpret_cast<const char*>(coinData.data()), coinData.size());

        if (!file) {
            writeError = true;
            return false;
        }

        ++writtenCoins;
        return true;
    });

    if (writeError) {
        return SnapshotResult::WRITE_FAILED;
    }

    // Write end marker (zero length)
    uint32_t endMarker = 0;
    file.write(reinterpret_cast<const char*>(&endMarker), sizeof(endMarker));

    if (!file) {
        return SnapshotResult::WRITE_FAILED;
    }

    file.close();
    return SnapshotResult::SUCCESS;
}

SnapshotResult LoadUTXOSnapshot(
    IUTXOSet& utxoSet,
    const std::filesystem::path& path,
    UTXOSnapshotMetadata& metadata,
    bool verify)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return SnapshotResult::OPEN_FAILED;
    }

    // Read metadata
    std::vector<uint8_t> metadataBytes(
        sizeof(uint32_t) * 2 +  // magic + version
        sizeof(int32_t) +       // height
        32 * 2 +                // blockhash + utxoSetHash
        sizeof(uint64_t) * 2);  // nCoins + nTxs

    file.read(reinterpret_cast<char*>(metadataBytes.data()), metadataBytes.size());
    if (!file) {
        return SnapshotResult::READ_FAILED;
    }

    VectorReader metaReader(metadataBytes);
    metadata.Unserialize(metaReader);

    if (metadata.magic != UTXOSnapshotMetadata::SNAPSHOT_MAGIC) {
        return SnapshotResult::INVALID_MAGIC;
    }

    if (metadata.version != UTXOSnapshotMetadata::SNAPSHOT_VERSION) {
        return SnapshotResult::INVALID_VERSION;
    }

    // Validate height is in valid range
    if (metadata.height < 0 || metadata.height > Consensus::MAX_BLOCK_HEIGHT) {
        return SnapshotResult::INVALID_VERSION;  // Re-use error code for invalid metadata
    }

    // Read expected coin count
    uint64_t expectedCoins = 0;
    file.read(reinterpret_cast<char*>(&expectedCoins), sizeof(expectedCoins));
    if (!file) {
        return SnapshotResult::READ_FAILED;
    }

    // Read coins
    uint64_t loadedCoins = 0;
    std::unordered_map<COutPoint, Coin, OutPointHasher> coinsToWrite;

    // SECURITY: Maximum reasonable size for a single serialized outpoint+coin entry.
    // Outpoint: 32 bytes (txid) + 4 bytes (index) = 36 bytes
    // Coin: 4 bytes (height+coinbase) + 8 bytes (value) + script (max ~10KB for P2SH)
    // Total: ~11KB max, use 64KB as generous upper bound
    constexpr uint32_t MAX_SNAPSHOT_COIN_SIZE = 64 * 1024;

    while (true) {
        // Read length prefix
        uint32_t dataLen = 0;
        file.read(reinterpret_cast<char*>(&dataLen), sizeof(dataLen));
        if (!file) {
            return SnapshotResult::READ_FAILED;
        }

        // End marker (zero length)
        if (dataLen == 0) {
            break;
        }

        // SECURITY: Validate data length to prevent OOM from malicious snapshots
        if (dataLen > MAX_SNAPSHOT_COIN_SIZE) {
            return SnapshotResult::READ_FAILED;
        }

        // Read coin data
        std::vector<uint8_t> coinData(dataLen);
        file.read(reinterpret_cast<char*>(coinData.data()), dataLen);
        if (!file) {
            return SnapshotResult::READ_FAILED;
        }

        // Deserialize outpoint and coin
        try {
            VectorReader coinReader(coinData);
            COutPoint outpoint;
            Coin coin;
            ::Unserialize(coinReader, outpoint);
            ::Unserialize(coinReader, coin);

            coinsToWrite[outpoint] = std::move(coin);
            ++loadedCoins;
        } catch (const std::ios_base::failure&) {
            // Snapshot contains malformed coin data
            return SnapshotResult::READ_FAILED;
        } catch (const std::exception&) {
            // Other deserialization errors
            return SnapshotResult::READ_FAILED;
        }
    }

    // Verify coin count matches
    if (loadedCoins != expectedCoins || loadedCoins != metadata.nCoins) {
        return SnapshotResult::COIN_COUNT_MISMATCH;
    }

    // Write all coins to UTXO set
    if (!utxoSet.BatchWrite(coinsToWrite, metadata.blockhash)) {
        return SnapshotResult::WRITE_FAILED;
    }

    if (verify) {
        // Verify hash matches
        auto stats = utxoSet.GetStats();
        if (stats.hashSerialized != metadata.utxoSetHash) {
            return SnapshotResult::HASH_MISMATCH;
        }
    }

    return SnapshotResult::SUCCESS;
}

SnapshotResult VerifyUTXOSnapshot(
    const std::filesystem::path& path,
    UTXOSnapshotMetadata& metadata)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return SnapshotResult::OPEN_FAILED;
    }

    // Read metadata only
    std::vector<uint8_t> metadataBytes(
        sizeof(uint32_t) * 2 +  // magic + version
        sizeof(int32_t) +       // height
        32 * 2 +                // blockhash + utxoSetHash
        sizeof(uint64_t) * 2);  // nCoins + nTxs

    file.read(reinterpret_cast<char*>(metadataBytes.data()), metadataBytes.size());
    if (!file) {
        return SnapshotResult::READ_FAILED;
    }

    VectorReader reader(metadataBytes);
    metadata.Unserialize(reader);

    if (metadata.magic != UTXOSnapshotMetadata::SNAPSHOT_MAGIC) {
        return SnapshotResult::INVALID_MAGIC;
    }

    if (metadata.version != UTXOSnapshotMetadata::SNAPSHOT_VERSION) {
        return SnapshotResult::INVALID_VERSION;
    }

    return SnapshotResult::SUCCESS;
}

} // namespace storage
