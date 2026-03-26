// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <storage/addrindex.h>

#include <primitives/address.h>
#include <script/script.h>
#include <util/serialize.h>

#include <algorithm>
#include <cstring>
#include <set>

namespace storage {

// ============================================================================
// AddressIndex Implementation
// ============================================================================

AddressIndex::AddressIndex(bool useMemoryDb)
    : m_useMemoryDb{useMemoryDb}
{
}

AddressIndex::~AddressIndex()
{
    Shutdown();
}

bool AddressIndex::Initialize(const std::filesystem::path& datadir)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return true;
    }

    // Create database
    m_db = CreateDatabase(m_useMemoryDb ? "memory" : "leveldb");
    if (!m_db) {
        return false;
    }

    // Open database
    std::filesystem::path dbPath = datadir / "addrindex";
    DBOptions options;
    options.create_if_missing = true;
    options.obfuscate = true;

    if (m_db->Open(dbPath.string(), options) != DBError::OK) {
        m_db.reset();
        return false;
    }

    // Load best block info
    LoadBestBlock();

    m_initialized = true;
    return true;
}

void AddressIndex::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    // Save state
    SaveBestBlock();

    // Close database
    if (m_db) {
        m_db->Close();
        m_db.reset();
    }

    m_initialized = false;
}

bool AddressIndex::IsInitialized() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_initialized;
}

bool AddressIndex::AddTransaction(const CTransaction& tx, int32_t block_height, int64_t timestamp,
                                  const std::function<std::optional<CTxOut>(const COutPoint&)>& getSpentOutput)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized || !m_db) {
        return false;
    }

    auto batch = m_db->NewBatch();
    if (!batch) {
        return false;
    }

    uint256 txid = tx.GetHash();

    // Index outputs (receiving)
    for (uint32_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];
        auto addrHash = ExtractAddressHash(out.scriptPubKey);
        if (!addrHash) {
            continue;
        }

        // Create history entry
        AddressHistoryEntry entry(txid, block_height, timestamp, false, out.nValue, i);

        // Serialize entry
        std::vector<uint8_t> data;
        VectorWriter stream(data);
        entry.Serialize(stream);

        // Store in database
        auto key = MakeHistoryKey(*addrHash, block_height, txid, false, i);
        batch->Put(key, data);

        // Update balance
        UpdateBalance(*addrHash, out.nValue, false);
    }

    // Index inputs (spending) - skip coinbase
    if (!tx.IsCoinBase()) {
        for (size_t i = 0; i < tx.vin.size(); ++i) {
            const CTxIn& in = tx.vin[i];

            // Get the spent output to determine address
            auto spentOutput = getSpentOutput(in.prevout);
            if (!spentOutput) {
                continue;
            }

            auto addrHash = ExtractAddressHash(spentOutput->scriptPubKey);
            if (!addrHash) {
                continue;
            }

            // Create history entry
            AddressHistoryEntry entry(txid, block_height, timestamp, true, spentOutput->nValue,
                                      static_cast<uint32_t>(i));

            // Serialize entry
            std::vector<uint8_t> data;
            VectorWriter stream(data);
            entry.Serialize(stream);

            // Store in database
            auto key = MakeHistoryKey(*addrHash, block_height, txid, true, static_cast<uint32_t>(i));
            batch->Put(key, data);

            // Update balance
            UpdateBalance(*addrHash, spentOutput->nValue, true);
        }
    }

    // Write batch
    if (m_db->Write(*batch, false) != DBError::OK) {
        return false;
    }

    return true;
}

bool AddressIndex::RemoveTransaction(const CTransaction& tx, int32_t block_height,
                                     const std::function<std::optional<CTxOut>(const COutPoint&)>& getSpentOutput)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized || !m_db) {
        return false;
    }

    auto batch = m_db->NewBatch();
    if (!batch) {
        return false;
    }

    uint256 txid = tx.GetHash();

    // Remove output entries
    for (uint32_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];
        auto addrHash = ExtractAddressHash(out.scriptPubKey);
        if (!addrHash) {
            continue;
        }

        auto key = MakeHistoryKey(*addrHash, block_height, txid, false, i);
        batch->Delete(key);

        // Revert balance
        UpdateBalance(*addrHash, -out.nValue, false);
    }

    // Remove input entries - skip coinbase
    if (!tx.IsCoinBase()) {
        for (size_t i = 0; i < tx.vin.size(); ++i) {
            const CTxIn& in = tx.vin[i];

            auto spentOutput = getSpentOutput(in.prevout);
            if (!spentOutput) {
                continue;
            }

            auto addrHash = ExtractAddressHash(spentOutput->scriptPubKey);
            if (!addrHash) {
                continue;
            }

            auto key = MakeHistoryKey(*addrHash, block_height, txid, true, static_cast<uint32_t>(i));
            batch->Delete(key);

            // Revert balance
            UpdateBalance(*addrHash, -spentOutput->nValue, true);
        }
    }

    // Write batch
    if (m_db->Write(*batch, false) != DBError::OK) {
        return false;
    }

    return true;
}

std::vector<AddressHistoryEntry> AddressIndex::GetAddressHistory(const std::string& address,
                                                                 size_t limit,
                                                                 size_t offset) const
{
    // Decode address
    uint160 hash;
    bool isPubkeyHash;
    if (!DecodeHash160(address, hash, isPubkeyHash)) {
        return {};
    }

    return GetAddressHistoryByHash(hash, limit, offset);
}

std::vector<AddressHistoryEntry> AddressIndex::GetAddressHistoryByHash(const uint160& hash160,
                                                                       size_t limit,
                                                                       size_t offset) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized || !m_db) {
        return {};
    }

    std::vector<AddressHistoryEntry> result;

    // Create iterator and seek to address prefix
    auto iter = m_db->NewIterator();
    if (!iter) {
        return {};
    }

    auto prefix = MakeAddressPrefix(hash160);
    iter->Seek(prefix);

    // Collect all entries for this address (we need to reverse sort by height)
    std::vector<AddressHistoryEntry> allEntries;

    while (iter->Valid()) {
        auto key = iter->Key();

        // Check if still within our prefix
        if (key.size() < prefix.size() ||
            std::memcmp(key.data(), prefix.data(), prefix.size()) != 0) {
            break;
        }

        // Deserialize value
        auto value = iter->Value();
        VectorReader stream(value);
        AddressHistoryEntry entry;
        entry.Unserialize(stream);

        allEntries.push_back(entry);
        iter->Next();
    }

    // Sort by height descending (most recent first)
    std::sort(allEntries.begin(), allEntries.end(),
              [](const AddressHistoryEntry& a, const AddressHistoryEntry& b) {
                  if (a.block_height != b.block_height) {
                      return a.block_height > b.block_height;
                  }
                  // Secondary sort by txid for determinism
                  return a.txid > b.txid;
              });

    // Apply offset and limit
    size_t start = std::min(offset, allEntries.size());
    size_t count = limit == 0 ? allEntries.size() - start :
                                std::min(limit, allEntries.size() - start);

    result.reserve(count);
    for (size_t i = start; i < start + count; ++i) {
        result.push_back(allEntries[i]);
    }

    return result;
}

std::optional<AddressBalance> AddressIndex::GetAddressBalance(const std::string& address) const
{
    // Decode address
    uint160 hash;
    bool isPubkeyHash;
    if (!DecodeHash160(address, hash, isPubkeyHash)) {
        return std::nullopt;
    }

    return GetAddressBalanceByHash(hash);
}

std::optional<AddressBalance> AddressIndex::GetAddressBalanceByHash(const uint160& hash160) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized || !m_db) {
        return std::nullopt;
    }

    // Check if we have a cached balance
    auto balanceKey = MakeBalanceKey(hash160);
    std::vector<uint8_t> value;
    if (m_db->Get(balanceKey, value) == DBError::OK) {
        VectorReader stream(value);
        AddressBalance balance;
        ::Unserialize(stream, balance.total_received);
        ::Unserialize(stream, balance.total_sent);
        ::Unserialize(stream, balance.tx_count);
        return balance;
    }

    // Calculate from history directly (inline to avoid recursive lock)
    auto iter = m_db->NewIterator();
    if (!iter) {
        return std::nullopt;
    }

    auto prefix = MakeAddressPrefix(hash160);
    iter->Seek(prefix);

    AddressBalance balance;
    std::set<uint256> seenTxids;

    while (iter->Valid()) {
        auto key = iter->Key();

        // Check if still within our prefix
        if (key.size() < prefix.size() ||
            std::memcmp(key.data(), prefix.data(), prefix.size()) != 0) {
            break;
        }

        // Deserialize entry
        auto entryValue = iter->Value();
        VectorReader stream(entryValue);
        AddressHistoryEntry entry;
        entry.Unserialize(stream);

        if (entry.is_input) {
            balance.total_sent += entry.value;
        } else {
            balance.total_received += entry.value;
        }
        seenTxids.insert(entry.txid);

        iter->Next();
    }

    if (seenTxids.empty()) {
        return std::nullopt;
    }

    balance.tx_count = seenTxids.size();
    return balance;
}

std::vector<AddressHistoryEntry> AddressIndex::GetAddressTransactionsAtHeight(const std::string& address,
                                                                              int32_t block_height) const
{
    auto history = GetAddressHistory(address, 0, 0);
    std::vector<AddressHistoryEntry> result;

    for (const auto& entry : history) {
        if (entry.block_height == block_height) {
            result.push_back(entry);
        }
    }

    return result;
}

void AddressIndex::SetBestBlock(const uint256& hash, int32_t height)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_bestBlock = hash;
    m_bestHeight = height;
    SaveBestBlock();
}

uint256 AddressIndex::GetBestBlock() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_bestBlock;
}

int32_t AddressIndex::GetBestHeight() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_bestHeight;
}

AddressIndexStats AddressIndex::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    AddressIndexStats stats;
    stats.best_height = m_bestHeight;
    stats.best_block = m_bestBlock;

    if (!m_initialized || !m_db) {
        return stats;
    }

    // Count entries and unique addresses
    auto iter = m_db->NewIterator();
    if (!iter) {
        return stats;
    }

    std::set<std::vector<uint8_t>> uniqueAddresses;

    iter->SeekToFirst();
    while (iter->Valid()) {
        auto key = iter->Key();
        if (!key.empty() && key[0] == DB_PREFIX_ADDR) {
            stats.entry_count++;

            // Extract address portion (first 21 bytes: prefix + 20-byte hash)
            if (key.size() >= 21) {
                std::vector<uint8_t> addrPortion(key.begin(), key.begin() + 21);
                uniqueAddresses.insert(addrPortion);
            }
        }
        iter->Next();
    }

    stats.address_count = uniqueAddresses.size();
    return stats;
}

void AddressIndex::Flush()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized && m_db) {
        SaveBestBlock();
        m_db->Compact();
    }
}

// ============================================================================
// Private Methods
// ============================================================================

std::vector<uint8_t> AddressIndex::MakeHistoryKey(const uint160& hash160, int32_t height,
                                                  const uint256& txid, bool is_input,
                                                  uint32_t vout_index) const
{
    // Key format: 'a' + <20-byte hash> + <4-byte height BE> + <32-byte txid> + <1-byte is_input> + <4-byte vout>
    // Using big-endian height allows lexicographic ordering by height
    std::vector<uint8_t> key;
    key.reserve(1 + 20 + 4 + 32 + 1 + 4);

    key.push_back(DB_PREFIX_ADDR);

    // Address hash
    key.insert(key.end(), hash160.begin(), hash160.end());

    // Height (big-endian for proper sorting)
    key.push_back(static_cast<uint8_t>((height >> 24) & 0xFF));
    key.push_back(static_cast<uint8_t>((height >> 16) & 0xFF));
    key.push_back(static_cast<uint8_t>((height >> 8) & 0xFF));
    key.push_back(static_cast<uint8_t>(height & 0xFF));

    // Transaction ID
    key.insert(key.end(), txid.begin(), txid.end());

    // Is input flag
    key.push_back(is_input ? 1 : 0);

    // Output index (big-endian)
    key.push_back(static_cast<uint8_t>((vout_index >> 24) & 0xFF));
    key.push_back(static_cast<uint8_t>((vout_index >> 16) & 0xFF));
    key.push_back(static_cast<uint8_t>((vout_index >> 8) & 0xFF));
    key.push_back(static_cast<uint8_t>(vout_index & 0xFF));

    return key;
}

std::vector<uint8_t> AddressIndex::MakeAddressPrefix(const uint160& hash160) const
{
    // Prefix: 'a' + <20-byte hash>
    std::vector<uint8_t> prefix;
    prefix.reserve(1 + 20);
    prefix.push_back(DB_PREFIX_ADDR);
    prefix.insert(prefix.end(), hash160.begin(), hash160.end());
    return prefix;
}

std::vector<uint8_t> AddressIndex::MakeBalanceKey(const uint160& hash160) const
{
    // Key: 'b' + <20-byte hash>
    std::vector<uint8_t> key;
    key.reserve(1 + 20);
    key.push_back(DB_PREFIX_BALANCE);
    key.insert(key.end(), hash160.begin(), hash160.end());
    return key;
}

std::optional<uint160> AddressIndex::ExtractAddressHash(const std::vector<uint8_t>& scriptPubKey) const
{
    // Check for P2PKH: OP_DUP OP_HASH160 <push 20> <20 bytes> OP_EQUALVERIFY OP_CHECKSIG_DILITHIUM
    // Total: 1 + 1 + 1 + 20 + 1 + 1 = 25 bytes
    if (scriptPubKey.size() == 25 &&
        scriptPubKey[0] == OP_DUP &&
        scriptPubKey[1] == OP_HASH160 &&
        scriptPubKey[2] == 20 &&
        scriptPubKey[23] == OP_EQUALVERIFY &&
        scriptPubKey[24] == OP_CHECKSIG_DILITHIUM) {

        uint160 hash;
        std::memcpy(hash.begin(), &scriptPubKey[3], 20);
        return hash;
    }

    // Check for P2SH: OP_HASH160 <push 20> <20 bytes> OP_EQUAL
    // Total: 1 + 1 + 20 + 1 = 23 bytes
    if (scriptPubKey.size() == 23 &&
        scriptPubKey[0] == OP_HASH160 &&
        scriptPubKey[1] == 20 &&
        scriptPubKey[22] == OP_EQUAL) {

        uint160 hash;
        std::memcpy(hash.begin(), &scriptPubKey[2], 20);
        return hash;
    }

    // Not a standard address type
    return std::nullopt;
}

void AddressIndex::UpdateBalance(const uint160& hash160, CAmount delta, bool is_input)
{
    // Note: This method is called with m_mutex already held

    auto balanceKey = MakeBalanceKey(hash160);
    AddressBalance balance;

    // Load existing balance
    std::vector<uint8_t> value;
    if (m_db->Get(balanceKey, value) == DBError::OK) {
        VectorReader stream(value);
        ::Unserialize(stream, balance.total_received);
        ::Unserialize(stream, balance.total_sent);
        ::Unserialize(stream, balance.tx_count);
    }

    // Update balance
    if (is_input) {
        balance.total_sent += delta;
    } else {
        balance.total_received += delta;
    }
    balance.tx_count++;

    // Save updated balance
    std::vector<uint8_t> balanceData;
    VectorWriter balanceStream(balanceData);
    ::Serialize(balanceStream, balance.total_received);
    ::Serialize(balanceStream, balance.total_sent);
    ::Serialize(balanceStream, balance.tx_count);

    m_db->Put(balanceKey, balanceData, false);
}

void AddressIndex::LoadBestBlock()
{
    // Note: Called with m_mutex held

    std::vector<uint8_t> key = {DB_PREFIX_BEST};
    std::vector<uint8_t> value;

    if (m_db->Get(key, value) == DBError::OK) {
        VectorReader stream(value);
        ::Unserialize(stream, m_bestBlock);
        ::Unserialize(stream, m_bestHeight);
    }
}

void AddressIndex::SaveBestBlock()
{
    // Note: Called with m_mutex held

    if (!m_db) {
        return;
    }

    std::vector<uint8_t> key = {DB_PREFIX_BEST};
    std::vector<uint8_t> bestBlockData;
    VectorWriter stream(bestBlockData);
    ::Serialize(stream, m_bestBlock);
    ::Serialize(stream, m_bestHeight);

    m_db->Put(key, bestBlockData, true);  // Sync write
}

// ============================================================================
// Global Instance
// ============================================================================

static std::unique_ptr<AddressIndex> g_addressIndex;
static std::mutex g_addressIndexMutex;

AddressIndex& GetAddressIndex()
{
    std::lock_guard<std::mutex> lock(g_addressIndexMutex);
    if (!g_addressIndex) {
        g_addressIndex = std::make_unique<AddressIndex>();
    }
    return *g_addressIndex;
}

bool InitializeAddressIndex(const std::filesystem::path& datadir, bool useMemoryDb)
{
    std::lock_guard<std::mutex> lock(g_addressIndexMutex);

    if (g_addressIndex && g_addressIndex->IsInitialized()) {
        return true;
    }

    g_addressIndex = std::make_unique<AddressIndex>(useMemoryDb);
    return g_addressIndex->Initialize(datadir);
}

void ShutdownAddressIndex()
{
    std::lock_guard<std::mutex> lock(g_addressIndexMutex);

    if (g_addressIndex) {
        g_addressIndex->Shutdown();
        g_addressIndex.reset();
    }
}

} // namespace storage
