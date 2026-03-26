// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <storage/txindex.h>

#include <util/serialize.h>

#include <stdexcept>

namespace storage {

// ============================================================================
// TxIndex implementation
// ============================================================================

TxIndex::TxIndex(bool useMemoryDb) : m_useMemoryDb{useMemoryDb} {}

TxIndex::~TxIndex()
{
    Shutdown();
}

bool TxIndex::Initialize(const std::filesystem::path& datadir)
{
    std::unique_lock lock(m_mutex);

    if (m_initialized) {
        return true;
    }

    // Create indexes/txindex directory
    m_indexDir = datadir / "indexes" / "txindex";

    std::error_code ec;
    std::filesystem::create_directories(m_indexDir, ec);
    if (ec) {
        return false;
    }

    // Open database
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
    options.obfuscate = true;  // Enable obfuscation for privacy

    if (m_db->Open(m_indexDir.string(), options) != DBError::OK) {
        return false;
    }

    m_initialized = true;

    // Load cached state
    LoadBestBlock();

    return true;
}

void TxIndex::Shutdown()
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    if (m_db) {
        m_db->Compact();
        m_db->Close();
        m_db.reset();
    }

    m_initialized = false;
    m_bestHeight = -1;
    m_bestHash.SetNull();
    m_txCount = 0;
}

bool TxIndex::IsInitialized() const
{
    std::shared_lock lock(m_mutex);
    return m_initialized;
}

bool TxIndex::AddBlock(const CBlock& block, int32_t height)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    uint256 blockHash = block.GetHash();
    int64_t blockTime = block.GetBlockTime();

    // Create batch for atomic write
    auto batch = m_db->NewBatch();
    if (!batch) {
        return false;
    }

    // Index all transactions in the block
    uint32_t txIndex = 0;
    for (const auto& tx : block.vtx) {
        if (!tx) {
            ++txIndex;
            continue;
        }

        uint256 txid = tx->GetHash();

        // Create TxInfo
        TxInfo info(blockHash, height, txIndex, blockTime);

        // Serialize TxInfo
        DataStream ss;
        ss << info;

        // Create key: prefix + txid
        std::vector<uint8_t> key;
        key.push_back(DB_TX);
        key.insert(key.end(), txid.begin(), txid.end());

        // Add to batch
        std::vector<uint8_t> value(ss.begin(), ss.end());
        batch->Put(key, value);

        ++txIndex;
    }

    // Write batch
    if (m_db->Write(*batch, false) != DBError::OK) {
        return false;
    }

    // Update best block
    UpdateBestBlock(blockHash, height);

    // Update transaction count
    m_txCount += block.vtx.size();

    return true;
}

bool TxIndex::RemoveBlock(const CBlock& block, int32_t height)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    // Create batch for atomic delete
    auto batch = m_db->NewBatch();
    if (!batch) {
        return false;
    }

    // Remove all transactions in the block
    size_t removedCount = 0;
    for (const auto& tx : block.vtx) {
        if (!tx) {
            continue;
        }

        uint256 txid = tx->GetHash();

        // Create key: prefix + txid
        std::vector<uint8_t> key;
        key.push_back(DB_TX);
        key.insert(key.end(), txid.begin(), txid.end());

        // Add delete to batch
        batch->Delete(key);
        ++removedCount;
    }

    // Write batch
    if (m_db->Write(*batch, false) != DBError::OK) {
        return false;
    }

    // Update best block to previous block
    // Note: Caller should handle updating to the new tip after reorg
    if (height > 0) {
        // We don't know the previous block hash here, so just decrement height
        // The caller should call AddBlock for the new tip to update properly
        m_bestHeight = height - 1;
        m_bestHash = block.hashPrevBlock;
    } else {
        m_bestHeight = -1;
        m_bestHash.SetNull();
    }

    // Persist best block update
    {
        // Write best height
        std::vector<uint8_t> heightKey = {DB_BEST_HEIGHT};
        std::vector<uint8_t> heightValue;
        heightValue.push_back(static_cast<uint8_t>(m_bestHeight & 0xFF));
        heightValue.push_back(static_cast<uint8_t>((m_bestHeight >> 8) & 0xFF));
        heightValue.push_back(static_cast<uint8_t>((m_bestHeight >> 16) & 0xFF));
        heightValue.push_back(static_cast<uint8_t>((m_bestHeight >> 24) & 0xFF));
        m_db->Put(heightKey, heightValue);

        // Write best hash
        std::vector<uint8_t> hashKey = {DB_BEST_BLOCK};
        std::vector<uint8_t> hashValue(m_bestHash.begin(), m_bestHash.end());
        m_db->Put(hashKey, hashValue);
    }

    // Update transaction count
    if (m_txCount >= removedCount) {
        m_txCount -= removedCount;
    } else {
        m_txCount = 0;
    }

    return true;
}

std::optional<TxInfo> TxIndex::GetTxInfo(const uint256& txid) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized) {
        return std::nullopt;
    }

    // Create key: prefix + txid
    std::vector<uint8_t> key;
    key.push_back(DB_TX);
    key.insert(key.end(), txid.begin(), txid.end());

    std::vector<uint8_t> value;
    if (m_db->Get(key, value) != DBError::OK) {
        return std::nullopt;
    }

    try {
        DataStream ss(value);
        TxInfo info;
        ss >> info;
        return info;
    } catch (const std::ios_base::failure&) {
        // Corrupted data
        return std::nullopt;
    } catch (const std::exception&) {
        // Other deserialization errors
        return std::nullopt;
    }
}

bool TxIndex::HasTx(const uint256& txid) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    // Create key: prefix + txid
    std::vector<uint8_t> key;
    key.push_back(DB_TX);
    key.insert(key.end(), txid.begin(), txid.end());

    return m_db->Exists(key);
}

void TxIndex::Flush()
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized || !m_db) {
        return;
    }

    m_db->Compact();
}

size_t TxIndex::GetTxCount() const
{
    std::shared_lock lock(m_mutex);
    return m_txCount;
}

int32_t TxIndex::GetBestBlockHeight() const
{
    std::shared_lock lock(m_mutex);
    return m_bestHeight;
}

uint256 TxIndex::GetBestBlockHash() const
{
    std::shared_lock lock(m_mutex);
    return m_bestHash;
}

// ============================================================================
// Private helpers
// ============================================================================

bool TxIndex::WriteTxInfo(const uint256& txid, const TxInfo& info)
{
    // Note: Caller must hold unique lock
    if (!m_db) {
        return false;
    }

    // Create key: prefix + txid
    std::vector<uint8_t> key;
    key.push_back(DB_TX);
    key.insert(key.end(), txid.begin(), txid.end());

    // Serialize TxInfo
    DataStream ss;
    ss << info;
    std::vector<uint8_t> value(ss.begin(), ss.end());

    return m_db->Put(key, value) == DBError::OK;
}

bool TxIndex::DeleteTxInfo(const uint256& txid)
{
    // Note: Caller must hold unique lock
    if (!m_db) {
        return false;
    }

    // Create key: prefix + txid
    std::vector<uint8_t> key;
    key.push_back(DB_TX);
    key.insert(key.end(), txid.begin(), txid.end());

    return m_db->Delete(key) == DBError::OK;
}

void TxIndex::UpdateBestBlock(const uint256& hash, int32_t height)
{
    // Note: Caller must hold unique lock
    if (!m_db) {
        return;
    }

    m_bestHash = hash;
    m_bestHeight = height;

    // Write best height
    std::vector<uint8_t> heightKey = {DB_BEST_HEIGHT};
    std::vector<uint8_t> heightValue;
    heightValue.push_back(static_cast<uint8_t>(height & 0xFF));
    heightValue.push_back(static_cast<uint8_t>((height >> 8) & 0xFF));
    heightValue.push_back(static_cast<uint8_t>((height >> 16) & 0xFF));
    heightValue.push_back(static_cast<uint8_t>((height >> 24) & 0xFF));
    m_db->Put(heightKey, heightValue);

    // Write best hash
    std::vector<uint8_t> hashKey = {DB_BEST_BLOCK};
    std::vector<uint8_t> hashValue(hash.begin(), hash.end());
    m_db->Put(hashKey, hashValue);

    // Update transaction count in database periodically
    std::vector<uint8_t> countKey = {DB_TX_COUNT};
    std::vector<uint8_t> countValue;
    countValue.push_back(static_cast<uint8_t>(m_txCount & 0xFF));
    countValue.push_back(static_cast<uint8_t>((m_txCount >> 8) & 0xFF));
    countValue.push_back(static_cast<uint8_t>((m_txCount >> 16) & 0xFF));
    countValue.push_back(static_cast<uint8_t>((m_txCount >> 24) & 0xFF));
    countValue.push_back(static_cast<uint8_t>((m_txCount >> 32) & 0xFF));
    countValue.push_back(static_cast<uint8_t>((m_txCount >> 40) & 0xFF));
    countValue.push_back(static_cast<uint8_t>((m_txCount >> 48) & 0xFF));
    countValue.push_back(static_cast<uint8_t>((m_txCount >> 56) & 0xFF));
    m_db->Put(countKey, countValue);
}

void TxIndex::LoadBestBlock()
{
    // Note: Caller must hold lock
    if (!m_db) {
        return;
    }

    // Load best height
    std::vector<uint8_t> heightKey = {DB_BEST_HEIGHT};
    std::vector<uint8_t> heightValue;
    if (m_db->Get(heightKey, heightValue) == DBError::OK && heightValue.size() >= 4) {
        m_bestHeight = static_cast<int32_t>(heightValue[0]) |
                       (static_cast<int32_t>(heightValue[1]) << 8) |
                       (static_cast<int32_t>(heightValue[2]) << 16) |
                       (static_cast<int32_t>(heightValue[3]) << 24);
    }

    // Load best hash
    std::vector<uint8_t> hashKey = {DB_BEST_BLOCK};
    std::vector<uint8_t> hashValue;
    if (m_db->Get(hashKey, hashValue) == DBError::OK && hashValue.size() == 32) {
        std::copy(hashValue.begin(), hashValue.end(), m_bestHash.begin());
    }

    // Load transaction count
    std::vector<uint8_t> countKey = {DB_TX_COUNT};
    std::vector<uint8_t> countValue;
    if (m_db->Get(countKey, countValue) == DBError::OK && countValue.size() >= 8) {
        m_txCount = static_cast<size_t>(countValue[0]) |
                    (static_cast<size_t>(countValue[1]) << 8) |
                    (static_cast<size_t>(countValue[2]) << 16) |
                    (static_cast<size_t>(countValue[3]) << 24) |
                    (static_cast<size_t>(countValue[4]) << 32) |
                    (static_cast<size_t>(countValue[5]) << 40) |
                    (static_cast<size_t>(countValue[6]) << 48) |
                    (static_cast<size_t>(countValue[7]) << 56);
    }
}

// ============================================================================
// Factory function
// ============================================================================

std::unique_ptr<TxIndex> CreateTxIndex(bool useMemoryDb)
{
    return std::make_unique<TxIndex>(useMemoryDb);
}

// ============================================================================
// Global TxIndex instance
// ============================================================================

static std::unique_ptr<TxIndex> g_txIndex;
static std::mutex g_txIndexMutex;
static bool g_txIndexEnabled = false;

TxIndex& GetTxIndex()
{
    std::lock_guard<std::mutex> lock(g_txIndexMutex);
    if (!g_txIndex) {
        g_txIndex = std::make_unique<TxIndex>();
    }
    return *g_txIndex;
}

bool InitializeTxIndex(const std::filesystem::path& datadir, bool useMemoryDb)
{
    std::lock_guard<std::mutex> lock(g_txIndexMutex);

    if (g_txIndex && g_txIndex->IsInitialized()) {
        g_txIndexEnabled = true;
        return true;
    }

    g_txIndex = std::make_unique<TxIndex>(useMemoryDb);
    if (g_txIndex->Initialize(datadir)) {
        g_txIndexEnabled = true;
        return true;
    }
    return false;
}

void ShutdownTxIndex()
{
    std::lock_guard<std::mutex> lock(g_txIndexMutex);
    if (g_txIndex) {
        g_txIndex->Shutdown();
        g_txIndex.reset();
    }
    g_txIndexEnabled = false;
}

bool IsTxIndexEnabled()
{
    std::lock_guard<std::mutex> lock(g_txIndexMutex);
    return g_txIndexEnabled && g_txIndex && g_txIndex->IsInitialized();
}

} // namespace storage
