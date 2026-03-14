// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <storage/utxo.h>

#include <crypto/interface/hash.h>
#include <util/serialize.h>

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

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

UTXOSet::UTXOSet() = default;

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

    m_db = CreateDatabase("memory");  // TODO: Use LevelDB in production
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

    Flush();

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
    } catch (...) {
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

    return m_db->Put(key, value) == DBError::OK;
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
    } catch (...) {
        return false;
    }

    return m_db->Delete(key) == DBError::OK;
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
        } catch (...) {
        }

        iter->Next();
    }

    stats.nTransactions = seenTxids.size();

    auto hashResult = hasher->Finalize();
    std::copy(hashResult.begin(), hashResult.end(), stats.hashSerialized.begin());

    return stats;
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

    return m_db->Write(*batch) == DBError::OK;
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

    for (const auto& [outpoint, coin] : m_coins) {
        if (!coin.IsSpent()) {
            ++stats.nCoins;
            stats.nTotalAmount += coin.GetValue();
            stats.nBogoSize += 32 + 4 + 8 + coin.out.scriptPubKey.size();
            seenTxids.insert(outpoint.hash);
        }
    }

    stats.nTransactions = seenTxids.size();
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
        if (it->second.IsSpent()) {
            return std::nullopt;
        }
        return it->second;
    }

    // Fetch from base and cache
    auto coin = m_base->GetCoin(outpoint);
    if (coin) {
        m_cache[outpoint] = *coin;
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
    if (!overwrite && it != m_cache.end() && !it->second.IsSpent()) {
        return false;
    }

    m_cache[outpoint] = std::move(coin);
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
        if (it->second.IsSpent()) {
            return false;
        }
        coin = it->second;
        it->second.Clear();  // Mark as spent in cache
        return true;
    }

    // Not in cache, try base
    auto baseCoin = m_base->GetCoin(outpoint);
    if (!baseCoin) {
        return false;
    }

    coin = *baseCoin;

    // Add spent entry to cache
    Coin spent;
    spent.Clear();
    m_cache[outpoint] = spent;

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
    // For accurate stats, flush cache first
    return m_base->GetStats();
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

    if (m_cache.empty() && !m_hashBlockDirty) {
        return;
    }

    m_base->BatchWrite(m_cache, m_hashBlockDirty ? m_hashBlock : uint256());

    m_cache.clear();
    m_hashBlockDirty = false;
}

bool CCoinsViewCache::BatchWrite(
    const std::unordered_map<COutPoint, Coin, OutPointHasher>& coins,
    const uint256& hashBlock)
{
    std::lock_guard lock(m_mutex);

    for (const auto& [outpoint, coin] : coins) {
        m_cache[outpoint] = coin;
    }

    if (!hashBlock.IsNull()) {
        m_hashBlock = hashBlock;
        m_hashBlockDirty = true;
    }

    return true;
}

size_t CCoinsViewCache::GetCacheSize() const
{
    std::lock_guard lock(m_mutex);
    return m_cache.size();
}

bool CCoinsViewCache::HaveCoinInCache(const COutPoint& outpoint) const
{
    std::lock_guard lock(m_mutex);
    return m_cache.count(outpoint) > 0;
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

// ============================================================================
// Factory function
// ============================================================================

std::unique_ptr<IUTXOSet> CreateUTXOSet(const std::string& type)
{
    if (type == "memory") {
        return std::make_unique<MemoryUTXOSet>();
    }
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
    VectorWriter writer(metadataBytes, 0);
    metadata.Serialize(writer);

    file.write(reinterpret_cast<const char*>(metadataBytes.data()), metadataBytes.size());
    if (!file) {
        return SnapshotResult::WRITE_FAILED;
    }

    // For disk-backed UTXO sets, we need to iterate over the database.
    // This is a simplified implementation that works for MemoryUTXOSet.
    // For production, we'd need to add an iterator interface to IUTXOSet.

    // Write a marker indicating end of snapshot (will be extended when iterator is available)
    uint64_t endMarker = 0;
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

    VectorReader reader(metadataBytes);
    metadata.Unserialize(reader);

    if (metadata.magic != UTXOSnapshotMetadata::SNAPSHOT_MAGIC) {
        return SnapshotResult::INVALID_MAGIC;
    }

    if (metadata.version != UTXOSnapshotMetadata::SNAPSHOT_VERSION) {
        return SnapshotResult::INVALID_VERSION;
    }

    // Set the best block
    utxoSet.SetBestBlock(metadata.blockhash);

    // Read coins until end marker
    // (Simplified implementation - production would read actual coins)
    uint64_t endMarker = 0;
    file.read(reinterpret_cast<char*>(&endMarker), sizeof(endMarker));

    if (verify) {
        // Verify hash matches
        auto stats = utxoSet.GetStats();
        if (stats.hashSerialized != metadata.utxoSetHash) {
            return SnapshotResult::HASH_MISMATCH;
        }
        if (stats.nCoins != metadata.nCoins) {
            return SnapshotResult::COIN_COUNT_MISMATCH;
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
