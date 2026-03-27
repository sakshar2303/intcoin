// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <storage/chainstate.h>

#include <blockfilter/blockfilterindex.h>
#include <pow/difficulty.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace storage {

// Key prefixes for block index database
static constexpr uint8_t DB_BLOCK_INDEX = 'b';  // hash -> CBlockIndex
[[maybe_unused]] static constexpr uint8_t DB_LAST_BLOCK = 'l';   // -> last block hash

// ============================================================================
// CBlockIndex implementation
// ============================================================================

int64_t CBlockIndex::GetMedianTimePast() const
{
    return storage::GetMedianTimePast(this);
}

std::string CBlockIndex::ToString() const
{
    std::ostringstream ss;
    ss << "CBlockIndex(hash=" << hash.ToString().substr(0, 16)
       << ", height=" << nHeight
       << ", time=" << nTime
       << ", bits=0x" << std::hex << nBits << std::dec
       << ", status=0x" << std::hex << static_cast<uint32_t>(nStatus) << std::dec
       << ")";
    return ss.str();
}

CBlockIndex* CBlockIndex::GetAncestor(int32_t height)
{
    if (height > nHeight || height < 0) {
        return nullptr;
    }

    CBlockIndex* pindex = this;
    while (pindex && pindex->nHeight != height) {
        pindex = pindex->pprev;
    }

    return pindex;
}

const CBlockIndex* CBlockIndex::GetAncestor(int32_t height) const
{
    return const_cast<CBlockIndex*>(this)->GetAncestor(height);
}

// ============================================================================
// CChain implementation
// ============================================================================

void CChain::SetTip(CBlockIndex* pindex)
{
    if (pindex == nullptr) {
        m_chain.clear();
        return;
    }

    // SAFETY: Validate height to prevent OOM from unreasonable chain sizes
    //
    // If pindex->nHeight is negative or exceeds MAX_BLOCK_HEIGHT, this indicates
    // a corrupted or malicious block index. Attempting to resize m_chain to such
    // a size could cause:
    // - OOM crash from allocating terabytes of memory
    // - Integer overflow in resize calculation (height + 1)
    //
    // Note: AddToBlockIndex already validates heights for new blocks, but SetTip
    // can be called with block indexes loaded from disk which may be corrupted.
    if (pindex->nHeight < 0 || pindex->nHeight > Consensus::MAX_BLOCK_HEIGHT) {
        // Log and refuse to set invalid tip
        // Clear chain to safe state rather than crashing
        m_chain.clear();
        return;
    }

    m_chain.resize(pindex->nHeight + 1);
    while (pindex && pindex->nHeight >= 0) {
        m_chain[pindex->nHeight] = pindex;
        pindex = pindex->pprev;
    }
}

CBlockIndex* CChain::FindFork(CBlockIndex* pindex) const
{
    if (pindex == nullptr) {
        return nullptr;
    }

    if (pindex->nHeight > Height()) {
        pindex = pindex->GetAncestor(Height());
    }

    while (pindex && !Contains(pindex)) {
        pindex = pindex->pprev;
    }

    return pindex;
}

std::vector<uint256> CChain::GetLocator() const
{
    std::vector<uint256> vHave;
    int nStep = 1;
    int nHeight = Height();

    while (nHeight >= 0) {
        CBlockIndex* pindex = (*this)[nHeight];
        if (pindex) {
            vHave.push_back(pindex->GetBlockHash());
        }

        // Exponentially larger steps back
        if (static_cast<int>(vHave.size()) > 10) {
            nStep *= 2;
        }
        nHeight -= nStep;
    }

    // Always include genesis
    if (Genesis()) {
        vHave.push_back(Genesis()->GetBlockHash());
    }

    return vHave;
}

// ============================================================================
// ChainStateManager implementation
// ============================================================================

ChainStateManager::ChainStateManager() = default;

ChainStateManager::~ChainStateManager()
{
    Shutdown();
}

bool ChainStateManager::Init(const std::filesystem::path& datadir)
{
    std::unique_lock lock(m_mutex);

    if (m_initialized) {
        return true;
    }

    m_datadir = datadir;

    // Create directories
    std::error_code ec;
    std::filesystem::create_directories(datadir, ec);
    if (ec) {
        return false;
    }

    // Initialize block index database
#ifdef USE_LEVELDB
    m_blockIndexDB = CreateDatabase("leveldb");
#else
    m_blockIndexDB = CreateDatabase("memory");
#endif
    if (!m_blockIndexDB) {
        return false;
    }

    DBOptions options;
    options.create_if_missing = true;
    // Use "chainstate/blockindex" to avoid conflict with BlockStore's "blocks/index"
    if (m_blockIndexDB->Open((datadir / "chainstate" / "blockindex").string(), options) != DBError::OK) {
        return false;
    }

    // Initialize block store
#ifdef USE_LEVELDB
    m_blockStore = CreateBlockStore("leveldb");
#else
    m_blockStore = CreateBlockStore("memory");
#endif
    if (!m_blockStore || !m_blockStore->Init(datadir)) {
        return false;
    }

    // Initialize UTXO set
#ifdef USE_LEVELDB
    m_utxoSet = CreateUTXOSet("leveldb");
#else
    m_utxoSet = CreateUTXOSet("memory");
#endif
    if (!m_utxoSet || !m_utxoSet->Init(datadir)) {
        return false;
    }

    // Load block index
    if (!LoadBlockIndex()) {
        return false;
    }

    m_initialized = true;
    return true;
}

void ChainStateManager::Shutdown()
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    FlushUnlocked();  // Don't call Flush() - we already hold the lock

    if (m_utxoSet) {
        m_utxoSet->Shutdown();
        m_utxoSet.reset();
    }

    if (m_blockStore) {
        m_blockStore->Shutdown();
        m_blockStore.reset();
    }

    if (m_blockIndexDB) {
        m_blockIndexDB->Close();
        m_blockIndexDB.reset();
    }

    m_blockIndex.clear();
    m_activeChain.SetTip(nullptr);
    m_initialized = false;
}

bool ChainStateManager::LoadBlockIndex()
{
    // Load all block indexes from database
    auto iter = m_blockIndexDB->NewIterator();
    std::vector<uint8_t> prefix = {DB_BLOCK_INDEX};
    iter->Seek(prefix);

    while (iter->Valid()) {
        auto key = iter->Key();
        if (key.empty() || key[0] != DB_BLOCK_INDEX) {
            break;
        }

        auto value = iter->Value();
        try {
            DataStream ss(std::vector<uint8_t>(value.begin(), value.end()));
            auto pindex = std::make_unique<CBlockIndex>();
            ss >> *pindex;

            // SECURITY: Validate deserialized height is in valid range
            // Corrupted database entries could have invalid heights that would
            // cause OOM in SetTip() or other undefined behavior.
            // AddToBlockIndex validates new blocks, but loaded entries need checking.
            if (pindex->nHeight < -1 || pindex->nHeight > Consensus::MAX_BLOCK_HEIGHT) {
                // Skip corrupted entry with invalid height
                iter->Next();
                continue;
            }

            m_blockIndex[pindex->hash] = std::move(pindex);
        } catch (const std::ios_base::failure&) {
            // Skip corrupted block index entries
        } catch (const std::exception&) {
            // Skip entries with other parsing errors
        }

        iter->Next();
    }

    // Link block indexes
    for (auto& [hash, pindex] : m_blockIndex) {
        if (!pindex->hashPrev.IsNull()) {
            auto it = m_blockIndex.find(pindex->hashPrev);
            if (it != m_blockIndex.end()) {
                pindex->pprev = it->second.get();
            }
        }
    }

    // Find best chain tip
    CBlockIndex* pindexBest = nullptr;
    for (auto& [hash, pindex] : m_blockIndex) {
        if (!pindexBest || pindex->nChainWork > pindexBest->nChainWork) {
            pindexBest = pindex.get();
        }
    }

    if (pindexBest) {
        m_activeChain.SetTip(pindexBest);
    }

    return true;
}

bool ChainStateManager::WriteBlockIndexToDB(const CBlockIndex& index)
{
    std::vector<uint8_t> key;
    key.push_back(DB_BLOCK_INDEX);
    key.insert(key.end(), index.hash.begin(), index.hash.end());

    DataStream ss;
    ss << index;
    std::vector<uint8_t> value(ss.begin(), ss.end());

    return m_blockIndexDB->Put(key, value) == DBError::OK;
}

CBlockIndex* ChainStateManager::GetBlockIndex(const uint256& hash)
{
    std::shared_lock lock(m_mutex);

    auto it = m_blockIndex.find(hash);
    if (it != m_blockIndex.end()) {
        return it->second.get();
    }

    return nullptr;
}

const CBlockIndex* ChainStateManager::GetBlockIndex(const uint256& hash) const
{
    std::shared_lock lock(m_mutex);

    auto it = m_blockIndex.find(hash);
    if (it != m_blockIndex.end()) {
        return it->second.get();
    }

    return nullptr;
}

CBlockIndex* ChainStateManager::AddToBlockIndex(const CBlockHeader& header)
{
    std::unique_lock lock(m_mutex);

    uint256 hash = header.GetHash();

    // Check if already exists
    auto it = m_blockIndex.find(hash);
    if (it != m_blockIndex.end()) {
        return it->second.get();
    }

    // Create new block index
    auto pindex = std::make_unique<CBlockIndex>(header);

    // Link to parent
    if (!header.hashPrevBlock.IsNull()) {
        auto parentIt = m_blockIndex.find(header.hashPrevBlock);
        if (parentIt != m_blockIndex.end()) {
            pindex->pprev = parentIt->second.get();

            // Safety: prevent height overflow
            // If parent height is at or near INT32_MAX, reject the block
            int32_t parentHeight = pindex->pprev->nHeight;
            if (parentHeight >= Consensus::MAX_BLOCK_HEIGHT) {
                // Height would overflow - reject this block
                // This is an extremely unlikely scenario (would require ~4085 years of blocks)
                return nullptr;
            }
            pindex->nHeight = parentHeight + 1;

            // Calculate chain work weighted by actual difficulty
            // Work = previous_chain_work + GetBlockProof(this_block)
            // This ensures fork selection prefers chains with more cumulative PoW
            pindex->nChainWork = pindex->pprev->nChainWork + mining::GetBlockProof(header.nBits);
        }
    } else {
        // Genesis block
        pindex->nHeight = 0;
        pindex->nChainWork = mining::GetBlockProof(header.nBits);
    }

    pindex->nStatus |= BlockStatus::VALID_HEADER;

    // Add to map
    CBlockIndex* pindexNew = pindex.get();
    m_blockIndex[hash] = std::move(pindex);

    // Write to database
    WriteBlockIndexToDB(*pindexNew);

    return pindexNew;
}

bool ChainStateManager::HaveBlock(const uint256& hash) const
{
    std::shared_lock lock(m_mutex);
    auto it = m_blockIndex.find(hash);
    if (it == m_blockIndex.end()) {
        return false;
    }
    // Must have actual block data, not just the header
    return it->second->HasData();
}

bool ChainStateManager::AcceptBlockHeader(const CBlockHeader& header, CBlockIndex** ppindex)
{
    CBlockIndex* pindex = AddToBlockIndex(header);
    if (ppindex) {
        *ppindex = pindex;
    }
    return pindex != nullptr;
}

bool ChainStateManager::AcceptBlock(const std::shared_ptr<const CBlock>& pblock, CBlockIndex** ppindex)
{
    const std::string hash_short = pblock->GetHash().ToString().substr(0, 16);

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:AcceptBlock",
        "Accepting block: hash=" + hash_short + "... tx_count=" + std::to_string(pblock->vtx.size()));

    // Thread-safety: This function uses double-checked locking pattern to ensure
    // safe concurrent block acceptance. The block index state must be checked under
    // lock to prevent race conditions where multiple threads attempt to store the
    // same block simultaneously.

    // Accept header first - this acquires/releases m_mutex internally
    CBlockIndex* pindex = nullptr;
    if (!AcceptBlockHeader(*pblock, &pindex)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:AcceptBlock",
            "REJECTED hash=" + hash_short + "... reason=header-acceptance-failed");
        return false;
    }

    if (ppindex) {
        *ppindex = pindex;
    }

    // Capture block height under lock for use during WriteBlock
    int32_t nHeight;
    {
        std::shared_lock lock(m_mutex);
        // Double-check: another thread may have stored this block while we waited
        if (pindex->HasData()) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:AcceptBlock",
                "Block already stored: hash=" + hash_short + "... height=" + std::to_string(pindex->nHeight));
            return true;
        }
        nHeight = pindex->nHeight;
    }

    logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:AcceptBlock",
        "Writing block to disk: hash=" + hash_short + "... height=" + std::to_string(nHeight));

    // Store the block - this is internally thread-safe in the block store
    // Note: If another thread races here, they'll both write the same data,
    // which is redundant but not incorrect. The index update below is atomic.
    BlockLocation location;
    if (!m_blockStore->WriteBlock(*pblock, nHeight, location)) {
        logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:AcceptBlock",
            "FAILED to write block: hash=" + hash_short + "... height=" + std::to_string(nHeight));
        return false;
    }

    // Update index under exclusive lock
    {
        std::unique_lock lock(m_mutex);
        // Final check: only update if not already set (handles race)
        if (!pindex->HasData()) {
            pindex->location = location;
            pindex->nStatus |= BlockStatus::BLOCK_HAVE_DATA | BlockStatus::VALID_TRANSACTIONS;
            WriteBlockIndexToDB(*pindex);
            logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:AcceptBlock",
                "Block index updated: hash=" + hash_short + "... height=" + std::to_string(nHeight) +
                " file=" + std::to_string(location.nFile) + " pos=" + std::to_string(location.nPos));
        }
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:AcceptBlock",
        "Block accepted: hash=" + hash_short + "... height=" + std::to_string(nHeight));
    return true;
}

bool ChainStateManager::DisconnectBlock(CBlockIndex* pindex, CCoinsViewCache& view)
{
    const std::string hash_short = pindex->hash.ToString().substr(0, 16);

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:DisconnectBlock",
        "Disconnecting block: hash=" + hash_short + "... height=" + std::to_string(pindex->nHeight));

    // Read the block
    CBlock block;
    if (!m_blockStore->ReadBlock(pindex->location, block)) {
        logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:DisconnectBlock",
            "FAILED to read block: hash=" + hash_short + "...");
        return false;
    }

    // Read undo data
    BlockUndo undo;
    if (!m_blockStore->ReadUndo(pindex->hash, undo)) {
        logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:DisconnectBlock",
            "FAILED to read undo data: hash=" + hash_short + "...");
        return false;
    }

    // Apply undo data in reverse order
    // Restore spent outputs (skip coinbase which has no undo data)
    size_t undoIdx = 0;
    size_t restoredCoins = 0;
    for (size_t txIdx = 1; txIdx < block.vtx.size(); ++txIdx) {
        const auto& tx = block.vtx[txIdx];

        // Restore inputs (they were spent, now unspend them)
        for (size_t inIdx = 0; inIdx < tx->vin.size() && undoIdx < undo.vtxundo.size(); ++inIdx) {
            const auto& undoData = undo.vtxundo[undoIdx++];
            if (!undoData.empty()) {
                try {
                    DataStream ss(undoData);
                    Coin coin;
                    ss >> coin;
                    view.AddCoin(tx->vin[inIdx].prevout, std::move(coin), true);
                    restoredCoins++;
                } catch (const std::ios_base::failure&) {
                    // Undo data is corrupted - disconnect failed
                    logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:DisconnectBlock",
                        "FAILED corrupted undo data: hash=" + hash_short + "... tx_index=" + std::to_string(txIdx) +
                        " input_index=" + std::to_string(inIdx));
                    return false;
                } catch (const std::exception&) {
                    // Other deserialization error - disconnect failed
                    logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:DisconnectBlock",
                        "FAILED undo deserialization: hash=" + hash_short + "... tx_index=" + std::to_string(txIdx));
                    return false;
                }
            }
        }
    }

    // Remove all outputs created by this block
    size_t removedCoins = 0;
    for (const auto& tx : block.vtx) {
        uint256 txid = tx->GetHash();
        for (uint32_t i = 0; i < tx->vout.size(); ++i) {
            view.SpendCoin(COutPoint(txid, i));
            removedCoins++;
        }
    }

    // Update BIP 157/158 block filter index (remove filter for disconnected block)
    if (blockfilter::IsBlockFilterIndexEnabled()) {
        if (!blockfilter::GetBasicBlockFilterIndex().RemoveBlock(pindex->nHeight)) {
            logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:DisconnectBlock",
                "WARNING: Failed to remove block filter: hash=" + hash_short + "...");
            // Non-fatal: block filter index is optional
        }
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:DisconnectBlock",
        "Block disconnected: hash=" + hash_short + "... height=" + std::to_string(pindex->nHeight) +
        " restored_coins=" + std::to_string(restoredCoins) + " removed_coins=" + std::to_string(removedCoins));
    return true;
}

bool ChainStateManager::ConnectBlock(CBlockIndex* pindex, CCoinsViewCache& view)
{
    const std::string hash_short = pindex->hash.ToString().substr(0, 16);

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ConnectBlock",
        "Connecting block: hash=" + hash_short + "... height=" + std::to_string(pindex->nHeight));

    // Read the block
    CBlock block;
    if (!m_blockStore->ReadBlock(pindex->location, block)) {
        logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:ConnectBlock",
            "FAILED to read block: hash=" + hash_short + "...");
        return false;
    }

    // Collect spent coins for undo data and block filter index
    BlockUndo undo;
    std::vector<CScript> spentScripts;  // For BIP 157/158 block filter index
    size_t spentCoins = 0;
    size_t addedCoins = 0;

    // Process transactions
    for (size_t txIdx = 0; txIdx < block.vtx.size(); ++txIdx) {
        const auto& tx = block.vtx[txIdx];

        // Spend inputs (skip coinbase)
        if (!tx->IsCoinBase()) {
            for (size_t inIdx = 0; inIdx < tx->vin.size(); ++inIdx) {
                const auto& txin = tx->vin[inIdx];
                Coin coin;
                if (view.SpendCoin(txin.prevout, coin)) {
                    // Collect spent scriptPubKey for block filter
                    spentScripts.emplace_back(coin.out.scriptPubKey.begin(), coin.out.scriptPubKey.end());

                    // Serialize coin for undo
                    DataStream ss;
                    ss << coin;
                    undo.vtxundo.push_back(std::vector<uint8_t>(ss.begin(), ss.end()));
                    spentCoins++;
                } else {
                    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ConnectBlock",
                        "FAILED input not found: hash=" + hash_short + "... tx_index=" + std::to_string(txIdx) +
                        " input_index=" + std::to_string(inIdx) + " prevout=" +
                        txin.prevout.hash.ToString().substr(0, 16) + ":" + std::to_string(txin.prevout.n));
                    return false;  // Input not found
                }
            }
        }

        // Add outputs
        view.AddCoins(*tx, pindex->nHeight);
        addedCoins += tx->vout.size();
    }

    // Write undo data
    if (!m_blockStore->WriteUndo(pindex->hash, undo)) {
        logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:ConnectBlock",
            "FAILED to write undo data: hash=" + hash_short + "...");
        return false;
    }

    // Mark block as having undo data
    pindex->nStatus |= BlockStatus::BLOCK_HAVE_UNDO;
    WriteBlockIndexToDB(*pindex);

    // Update BIP 157/158 block filter index
    if (blockfilter::IsBlockFilterIndexEnabled()) {
        if (!blockfilter::GetBasicBlockFilterIndex().AddBlock(block, pindex->nHeight, spentScripts)) {
            logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:ConnectBlock",
                "WARNING: Failed to update block filter index: hash=" + hash_short + "...");
            // Non-fatal: block filter index is optional
        }
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ConnectBlock",
        "Block connected: hash=" + hash_short + "... height=" + std::to_string(pindex->nHeight) +
        " tx_count=" + std::to_string(block.vtx.size()) + " spent_coins=" + std::to_string(spentCoins) +
        " added_coins=" + std::to_string(addedCoins));
    return true;
}

bool ChainStateManager::ActivateBestChain()
{
    std::unique_lock lock(m_mutex);

    // Find best chain tip (most work with valid data)
    CBlockIndex* pindexBest = nullptr;
    for (auto& [hash, pindex] : m_blockIndex) {
        if (pindex->IsValid(BlockStatus::VALID_TRANSACTIONS) && pindex->HasData()) {
            if (!pindexBest || pindex->nChainWork > pindexBest->nChainWork) {
                pindexBest = pindex.get();
            }
        }
    }

    if (!pindexBest) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
            "No valid blocks found");
        return true;  // No valid blocks
    }

    CBlockIndex* pindexOldTip = m_activeChain.Tip();

    if (pindexBest == pindexOldTip) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
            "Already at best tip: height=" + std::to_string(pindexBest->nHeight));
        return true;  // Already at best tip
    }

    const std::string newTipHash = pindexBest->hash.ToString().substr(0, 16);
    const std::string oldTipHash = pindexOldTip ? pindexOldTip->hash.ToString().substr(0, 16) : "none";

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
        "Activating best chain: new_tip=" + newTipHash + "... height=" + std::to_string(pindexBest->nHeight) +
        " old_tip=" + oldTipHash + "...");

    // Create a view cache for UTXO modifications
    CCoinsViewCache view(m_utxoSet.get());

    // Find the fork point
    CBlockIndex* pindexFork = m_activeChain.FindFork(pindexBest);
    int forkHeight = pindexFork ? pindexFork->nHeight : -1;

    // Disconnect blocks from old chain back to fork point
    size_t disconnectedBlocks = 0;
    if (pindexOldTip && pindexFork) {
        CBlockIndex* pindexDisconnect = pindexOldTip;
        while (pindexDisconnect != pindexFork) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
                "REORG: Disconnecting block: hash=" + pindexDisconnect->hash.ToString().substr(0, 16) +
                "... height=" + std::to_string(pindexDisconnect->nHeight));
            if (!DisconnectBlock(pindexDisconnect, view)) {
                // Disconnect failed - chain state may be corrupted
                logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
                    "REORG FAILED: Could not disconnect block at height " + std::to_string(pindexDisconnect->nHeight));
                return false;
            }
            pindexDisconnect = pindexDisconnect->pprev;
            disconnectedBlocks++;
        }
    }

    // Build list of blocks to connect (from fork to new tip)
    std::vector<CBlockIndex*> blocksToConnect;
    CBlockIndex* pindexConnect = pindexBest;
    while (pindexConnect != pindexFork) {
        blocksToConnect.push_back(pindexConnect);
        pindexConnect = pindexConnect->pprev;
    }
    // Reverse to connect from fork to tip
    std::reverse(blocksToConnect.begin(), blocksToConnect.end());

    if (disconnectedBlocks > 0 || blocksToConnect.size() > 1) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
            "REORG: fork_height=" + std::to_string(forkHeight) + " disconnect=" +
            std::to_string(disconnectedBlocks) + " connect=" + std::to_string(blocksToConnect.size()));
    }

    // Connect blocks
    for (CBlockIndex* pindex : blocksToConnect) {
        if (!ConnectBlock(pindex, view)) {
            // Connect failed - need to roll back
            // In production, would restore old chain here
            logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
                "FAILED to connect block: hash=" + pindex->hash.ToString().substr(0, 16) +
                "... height=" + std::to_string(pindex->nHeight));
            return false;
        }
    }

    // Flush UTXO changes
    view.SetBestBlock(pindexBest->hash);
    view.Flush();

    logging::GetLogger().Debug(logging::Category::DB, "chainstate.cpp:ActivateBestChain",
        "UTXO set flushed for new tip: hash=" + newTipHash + "... height=" + std::to_string(pindexBest->nHeight));

    // Update active chain
    m_activeChain.SetTip(pindexBest);

    logging::GetLogger().Debug(logging::Category::VALIDATION, "chainstate.cpp:ActivateBestChain",
        "Best chain activated: tip=" + newTipHash + "... height=" + std::to_string(pindexBest->nHeight) +
        " chain_work=" + std::to_string(pindexBest->nChainWork));
    return true;
}

std::vector<CBlockIndex*> ChainStateManager::GetAllBlockIndexes() const
{
    std::shared_lock lock(m_mutex);

    std::vector<CBlockIndex*> result;
    result.reserve(m_blockIndex.size());

    for (const auto& [hash, pindex] : m_blockIndex) {
        result.push_back(pindex.get());
    }

    return result;
}

size_t ChainStateManager::GetBlockCount() const
{
    std::shared_lock lock(m_mutex);
    return m_blockIndex.size();
}

void ChainStateManager::Flush()
{
    std::unique_lock lock(m_mutex);
    FlushUnlocked();
}

void ChainStateManager::FlushUnlocked()
{
    // Flush in lock order (see class documentation)
    // Caller must hold m_mutex
    if (m_blockStore) {
        m_blockStore->Flush();
    }

    if (m_utxoSet) {
        m_utxoSet->Flush();
    }

    if (m_blockIndexDB) {
        m_blockIndexDB->Compact();
    }
}

// ============================================================================
// AssumeUTXO Support
// ============================================================================

bool ChainStateManager::LoadUTXOSnapshot(
    const std::filesystem::path& snapshotPath,
    UTXOSnapshotMetadata& metadata)
{
    std::unique_lock lock(m_mutex);

    if (!m_utxoSet) {
        return false;
    }

    auto result = storage::LoadUTXOSnapshot(*m_utxoSet, snapshotPath, metadata, true);
    if (result != SnapshotResult::SUCCESS) {
        return false;
    }

    // Find the block index for this snapshot
    auto* pindex = GetBlockIndex(metadata.blockhash);
    if (pindex) {
        m_activeChain.SetTip(pindex);
    }

    return true;
}

bool ChainStateManager::DumpUTXOSnapshot(
    const std::filesystem::path& snapshotPath,
    UTXOSnapshotMetadata& metadata)
{
    std::shared_lock lock(m_mutex);

    if (!m_utxoSet) {
        return false;
    }

    // Set height from active chain
    metadata.height = ActiveHeight();

    auto result = storage::DumpUTXOSnapshot(*m_utxoSet, snapshotPath, metadata);
    return result == SnapshotResult::SUCCESS;
}

bool ChainStateManager::VerifyAssumeUTXO(int32_t height, const Consensus::Params::AssumeUTXOData& data) const
{
    std::shared_lock lock(m_mutex);

    if (!m_utxoSet) {
        return false;
    }

    // Check height matches active chain
    if (height != ActiveHeight()) {
        return false;
    }

    // Check block hash
    auto* tip = ActiveTip();
    if (!tip || tip->hash != data.blockhash) {
        return false;
    }

    // Calculate current UTXO set hash
    auto stats = m_utxoSet->GetStats();

    // Verify hash and coin count
    return stats.hashSerialized == data.utxoSetHash && stats.nCoins == data.nCoins;
}

// ============================================================================
// Free functions
// ============================================================================

int64_t GetMedianTimePast(const CBlockIndex* pindex)
{
    // SAFETY: Null check to prevent undefined behavior
    // If pindex is null, there's no timestamp to compute median from.
    // Return 0 (Unix epoch) as the minimum possible time, which will
    // cause any block timestamp to pass the MTP check (time > 0).
    if (pindex == nullptr) {
        return 0;
    }

    constexpr int nMedianTimeSpan = 11;

    std::vector<int64_t> pmedian;
    pmedian.reserve(nMedianTimeSpan);

    const CBlockIndex* piter = pindex;
    for (int i = 0; i < nMedianTimeSpan && piter; ++i, piter = piter->pprev) {
        pmedian.push_back(piter->GetBlockTime());
    }

    // SAFETY: Empty check to prevent undefined behavior
    // This should never happen since we check pindex != nullptr above,
    // but defensive programming in consensus code is critical.
    if (pmedian.empty()) {
        return 0;
    }

    std::sort(pmedian.begin(), pmedian.end());
    return pmedian[pmedian.size() / 2];
}

} // namespace storage
