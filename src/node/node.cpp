// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <node/node.h>
#include <consensus/validation.h>
#include <crypto/crypto.h>
#include <pow/pow.h>
#include <storage/blockstore.h>
#include <util/serialize.h>

#include <cstdlib>
#include <algorithm>

namespace node {

// ============================================================================
// Node Implementation
// ============================================================================

Node::Node() = default;

Node::~Node() {
    if (m_state != NodeState::SHUTDOWN) {
        Shutdown();
    }
}

bool Node::Initialize(const NodeConfig& config) {
    if (m_state != NodeState::UNINITIALIZED) {
        return false;
    }

    m_state = NodeState::INITIALIZING;
    m_config = config;

    // Initialize crypto subsystem
    crypto::Initialize();

    // Get network parameters
    m_params = node::GetConsensusParams(config.network);
    m_netParams = node::GetNetworkParams(config.network);

    // Initialize PoW
    std::string epochKey = mining::GetEpochKey(0);
    mining::InitializePoW(epochKey, false);  // Use SHA3 fallback

    // Initialize components
    if (!InitChainState()) {
        m_state = NodeState::SHUTDOWN;
        return false;
    }

    if (!InitMempool()) {
        m_state = NodeState::SHUTDOWN;
        return false;
    }

    if (!InitNetwork()) {
        m_state = NodeState::SHUTDOWN;
        return false;
    }

    if (!InitSync()) {
        m_state = NodeState::SHUTDOWN;
        return false;
    }

    if (!InitForkProtection()) {
        m_state = NodeState::SHUTDOWN;
        return false;
    }

    return true;
}

bool Node::InitChainState() {
    m_chainState = std::make_unique<storage::ChainStateManager>();
    return m_chainState->Init(m_config.datadir);
}

bool Node::InitMempool() {
    mempool::MempoolLimits limits;
    limits.max_size = m_config.maxMempoolSize;

    m_mempool = std::make_unique<mempool::Mempool>(limits);
    return true;
}

bool Node::InitNetwork() {
    net::ConnmanOptions options;
    options.chainType = m_config.network;
    options.nMaxInbound = m_config.maxConnections - m_config.maxOutbound;
    options.nMaxOutbound = m_config.maxOutbound;
    options.fListen = true;
    options.nListenPort = m_config.port;

    m_connman = std::make_unique<net::ConnectionManager>(options);
    return true;
}

bool Node::InitSync() {
    m_syncManager = std::make_unique<blocksync::SyncManager>();

    // Get genesis block
    CBlockHeader genesis = m_params.genesisBlock.GetBlockHeader();

    return m_syncManager->Initialize(m_params, genesis);
}

bool Node::InitForkProtection() {
    consensus::ForkProtectionConfig config;

    // Configure based on network
    switch (m_config.network) {
        case net::ChainType::MAINNET:
            config.max_reorg_depth = 100;
            config.warning_reorg_depth = 6;
            config.finality_depth = 100;
            config.enforce_finality = false;  // Soft enforcement
            config.enforce_checkpoints = true;
            config.add_automatic_checkpoints = true;
            config.automatic_checkpoint_depth = 2016;
            m_forkProtection.AddCheckpoints(consensus::GetMainnetCheckpoints());
            break;

        case net::ChainType::TESTNET:
            config.max_reorg_depth = 200;  // More permissive for testnet
            config.warning_reorg_depth = 10;
            config.finality_depth = 100;
            config.enforce_finality = false;
            config.enforce_checkpoints = true;
            config.add_automatic_checkpoints = false;
            m_forkProtection.AddCheckpoints(consensus::GetTestnetCheckpoints());
            break;

        case net::ChainType::REGTEST:
            config.max_reorg_depth = 1000;  // Very permissive for regtest
            config.warning_reorg_depth = 50;
            config.finality_depth = 100;
            config.enforce_finality = false;
            config.enforce_checkpoints = false;
            config.add_automatic_checkpoints = false;
            break;

        case net::ChainType::SIGNET:
            config.max_reorg_depth = 100;
            config.warning_reorg_depth = 6;
            config.finality_depth = 100;
            config.enforce_finality = false;
            config.enforce_checkpoints = true;
            config.add_automatic_checkpoints = false;
            break;
    }

    m_forkProtection.Initialize(config);
    return true;
}

bool Node::Start() {
    if (m_state != NodeState::INITIALIZING) {
        return false;
    }

    // Start connection manager
    if (!m_connman->Start()) {
        return false;
    }

    // Start message processing thread
    m_stopRequested = false;
    m_messageThread = std::thread(&Node::MessageProcessingLoop, this);

    m_state = NodeState::RUNNING;
    return true;
}

void Node::Stop() {
    if (m_state != NodeState::RUNNING) {
        return;
    }

    m_state = NodeState::SHUTTING_DOWN;
    m_stopRequested = true;

    // Stop connection manager
    if (m_connman) {
        m_connman->Stop();
    }

    // Wait for message thread
    if (m_messageThread.joinable()) {
        m_messageThread.join();
    }
}

void Node::Shutdown() {
    Stop();

    // Flush chain state
    if (m_chainState) {
        m_chainState->Flush();
        m_chainState->Shutdown();
    }

    // Shutdown PoW
    mining::ShutdownPoW();

    // Shutdown crypto
    crypto::Shutdown();

    m_chainState.reset();
    m_mempool.reset();
    m_connman.reset();
    m_syncManager.reset();

    m_state = NodeState::SHUTDOWN;
}

NodeStats Node::GetStats() const {
    NodeStats stats;

    if (m_chainState) {
        const auto* tip = m_chainState->ActiveTip();
        if (tip) {
            stats.chainHeight = tip->nHeight;
            stats.bestBlockHash = tip->GetBlockHash();
            stats.bestBlockTime = tip->GetBlockTime();
        }
    }

    if (m_connman) {
        stats.connectionCount = m_connman->GetPeerCount();
    }

    if (m_mempool) {
        stats.mempoolSize = m_mempool->Size();
        stats.mempoolBytes = m_mempool->Bytes();
    }

    if (m_syncManager) {
        auto progress = m_syncManager->GetProgress();
        stats.isSyncing = progress.state != blocksync::SyncState::COMPLETE &&
                          progress.state != blocksync::SyncState::IDLE;
        stats.syncProgress = progress.progress;
    }

    return stats;
}

bool Node::AcceptTransaction(const CTransactionRef& tx, std::string& error) {
    if (!m_mempool) {
        error = "Mempool not initialized";
        return false;
    }

    // Validate transaction
    TxValidationState state;
    if (!CheckTransaction(*tx, state)) {
        error = state.ToString();
        return false;
    }

    // Calculate fee from UTXO set: fee = sum(inputs) - sum(outputs)
    CAmount inputValue = 0;
    CAmount outputValue = 0;
    uint32_t height = m_chainState ? m_chainState->ActiveHeight() : 0;

    // Skip fee calculation for coinbase (no inputs to look up)
    if (!tx->IsCoinBase() && m_chainState) {
        const auto& utxoSet = m_chainState->GetUTXOSet();

        // Sum input values from UTXO set
        for (const auto& txin : tx->vin) {
            auto coin = utxoSet.GetCoin(txin.prevout);
            if (coin) {
                inputValue += coin->out.nValue;
            } else {
                // Input not found - might be in mempool, use 0 fee for now
                // In production, would check mempool for parent tx
                inputValue = 0;
                break;
            }
        }
    }

    // Sum output values
    for (const auto& txout : tx->vout) {
        outputValue += txout.nValue;
    }

    // Fee = inputs - outputs (if inputs are known)
    CAmount fee = (inputValue > outputValue) ? (inputValue - outputValue) : 0;

    // Add to mempool
    if (!m_mempool->AddTx(tx, fee, height)) {
        error = "Failed to add to mempool";
        return false;
    }

    // Notify callbacks
    OnTransactionAdded(tx);

    return true;
}

bool Node::SubmitBlock(const std::shared_ptr<const CBlock>& block, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    // Validate block
    BlockValidationState state;
    if (!CheckBlock(*block, state, m_params)) {
        error = state.ToString();
        return false;
    }

    // Accept block
    storage::CBlockIndex* pindex = nullptr;
    if (!m_chainState->AcceptBlock(block, &pindex)) {
        error = "Failed to accept block";
        return false;
    }

    // Activate best chain (using our new reorg-aware version)
    if (!ActivateBestChain(pindex)) {
        error = "Failed to activate best chain";
        return false;
    }

    return true;
}

// ============================================================================
// Reorg Handling Implementation
// ============================================================================

bool Node::DisconnectBlock(const CBlock& block, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    auto* tip = m_chainState->ActiveTip();
    if (!tip) {
        error = "No active tip";
        return false;
    }

    // Verify this is the current tip
    if (block.GetHash() != tip->GetBlockHash()) {
        error = "Block is not the current tip";
        return false;
    }

    // Can't disconnect genesis
    if (tip->nHeight == 0) {
        error = "Cannot disconnect genesis block";
        return false;
    }

    // Read undo data
    storage::BlockUndo undo;
    if (!m_chainState->GetBlockStore().ReadUndo(tip->GetBlockHash(), undo)) {
        error = "Failed to read undo data";
        return false;
    }

    // Undo the UTXO changes
    auto& utxoSet = m_chainState->GetUTXOSet();

    // Process transactions in reverse order
    for (int i = static_cast<int>(block.vtx.size()) - 1; i >= 0; --i) {
        const CTransaction& tx = *block.vtx[i];

        // Remove outputs added by this transaction
        for (uint32_t j = 0; j < tx.vout.size(); ++j) {
            COutPoint outpoint(tx.GetHash(), j);
            utxoSet.SpendCoin(outpoint);
        }

        // Restore inputs spent by this transaction (except coinbase)
        if (!tx.IsCoinBase() && i < static_cast<int>(undo.vtxundo.size())) {
            // Deserialize spent coins from undo data
            DataStream ss(undo.vtxundo[i]);
            for (size_t j = 0; j < tx.vin.size(); ++j) {
                storage::Coin coin;
                ss >> coin;
                utxoSet.AddCoin(tx.vin[j].prevout, std::move(coin), true);
            }
        }
    }

    // Update chain tip
    m_chainState->ActiveChain().SetTip(tip->pprev);
    utxoSet.SetBestBlock(tip->pprev ? tip->pprev->GetBlockHash() : uint256());

    // Return transactions to mempool
    ReturnTransactionsToMempool(block);

    // Update fork protection
    if (tip->pprev) {
        m_forkProtection.UpdateTip(tip->pprev->GetBlockHash(),
                                    tip->pprev->nHeight,
                                    tip->pprev->GetBlockTime());
    }

    // Notify callbacks
    OnBlockDisconnected(block, tip->nHeight);

    return true;
}

bool Node::ReconnectBlock(const CBlock& block, storage::CBlockIndex* pindex, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    if (!pindex) {
        error = "Null block index";
        return false;
    }

    auto* tip = m_chainState->ActiveTip();

    // Verify parent is current tip (or we're connecting to genesis)
    if (tip && pindex->pprev != tip) {
        error = "Block parent is not the current tip";
        return false;
    }

    // Validate block
    BlockValidationState state;
    if (!CheckBlock(block, state, m_params)) {
        error = state.ToString();
        return false;
    }

    auto& utxoSet = m_chainState->GetUTXOSet();

    // Build undo data and apply UTXO changes
    storage::BlockUndo undo;
    undo.vtxundo.resize(block.vtx.size());

    for (size_t i = 0; i < block.vtx.size(); ++i) {
        const CTransaction& tx = *block.vtx[i];

        // Spend inputs (except for coinbase)
        if (!tx.IsCoinBase()) {
            DataStream ss;
            for (const CTxIn& txin : tx.vin) {
                storage::Coin coin;
                if (!utxoSet.SpendCoin(txin.prevout, coin)) {
                    error = "Input not found in UTXO set";
                    return false;
                }
                ss << coin;
            }
            undo.vtxundo[i] = std::vector<uint8_t>(ss.begin(), ss.end());
        }

        // Add outputs
        utxoSet.AddCoins(tx, pindex->nHeight);
    }

    // Write undo data
    if (!m_chainState->GetBlockStore().WriteUndo(pindex->GetBlockHash(), undo)) {
        error = "Failed to write undo data";
        return false;
    }

    // Mark block as having undo data
    pindex->nStatus |= storage::BlockStatus::BLOCK_HAVE_UNDO;

    // Update chain tip
    m_chainState->ActiveChain().SetTip(pindex);
    utxoSet.SetBestBlock(pindex->GetBlockHash());

    // Remove transactions from mempool
    RemoveTransactionsFromMempool(block);

    // Update fork protection
    m_forkProtection.UpdateTip(pindex->GetBlockHash(),
                                pindex->nHeight,
                                pindex->GetBlockTime());

    // Notify callbacks
    OnBlockConnected(block, pindex->nHeight);

    return true;
}

storage::CBlockIndex* Node::FindBestTip() const {
    if (!m_chainState) {
        return nullptr;
    }

    storage::CBlockIndex* pindexBest = nullptr;

    for (auto* pindex : m_chainState->GetAllBlockIndexes()) {
        // Skip invalid blocks
        if (storage::HasFlag(pindex->nStatus, storage::BlockStatus::FAILED_VALID) ||
            storage::HasFlag(pindex->nStatus, storage::BlockStatus::FAILED_CHILD)) {
            continue;
        }

        // Skip explicitly invalidated blocks
        {
            std::lock_guard<std::mutex> lock(m_invalidatedMutex);
            if (m_invalidatedBlocks.count(pindex->GetBlockHash())) {
                continue;
            }
        }

        // Must have valid transactions and data
        if (!pindex->IsValid(storage::BlockStatus::VALID_TRANSACTIONS) ||
            !pindex->HasData()) {
            continue;
        }

        // Check checkpoints
        if (!m_forkProtection.CheckAgainstCheckpoints(pindex->GetBlockHash(),
                                                       pindex->nHeight)) {
            continue;
        }

        // Track best by chain work
        if (!pindexBest || pindex->nChainWork > pindexBest->nChainWork) {
            pindexBest = pindex;
        }
    }

    return pindexBest;
}

bool Node::ActivateBestChain(storage::CBlockIndex* pindexNewTip) {
    if (!m_chainState) {
        return false;
    }

    // Find best tip if not provided
    storage::CBlockIndex* pindexBest = pindexNewTip;
    if (!pindexBest) {
        pindexBest = FindBestTip();
    }

    if (!pindexBest) {
        return true;  // No valid tip found, stay at current
    }

    auto* currentTip = m_chainState->ActiveTip();

    // Already at best tip
    if (currentTip == pindexBest) {
        return true;
    }

    // Find fork point
    storage::CBlockIndex* pindexFork = m_chainState->ActiveChain().FindFork(pindexBest);

    // Calculate reorg depth
    int32_t currentHeight = currentTip ? currentTip->nHeight : -1;
    int32_t forkHeight = pindexFork ? pindexFork->nHeight : -1;
    int32_t reorgDepth = currentHeight - forkHeight;

    // Validate reorg with fork protection
    if (currentTip && reorgDepth > 0) {
        consensus::ForkResult result = m_forkProtection.ValidateReorg(
            currentTip->GetBlockHash(), currentHeight,
            pindexBest->GetBlockHash(), pindexBest->nHeight,
            forkHeight);

        if (result == consensus::ForkResult::DEEP_REORG_REJECTED ||
            result == consensus::ForkResult::CHECKPOINT_VIOLATION) {
            // Reorg rejected
            return false;
        }
    }

    // Collect blocks to disconnect (from tip down to fork)
    std::vector<storage::CBlockIndex*> toDisconnect;
    for (auto* pindex = currentTip; pindex && pindex != pindexFork; pindex = pindex->pprev) {
        toDisconnect.push_back(pindex);
    }

    // Collect blocks to connect (from fork up to new tip)
    std::vector<storage::CBlockIndex*> toConnect;
    for (auto* pindex = pindexBest; pindex && pindex != pindexFork; pindex = pindex->pprev) {
        toConnect.push_back(pindex);
    }
    std::reverse(toConnect.begin(), toConnect.end());

    // Disconnect blocks
    for (auto* pindex : toDisconnect) {
        CBlock block;
        if (!m_chainState->GetBlockStore().ReadBlock(pindex->location, block)) {
            return false;
        }

        std::string error;
        if (!DisconnectBlock(block, error)) {
            return false;
        }
    }

    // Connect blocks
    for (auto* pindex : toConnect) {
        CBlock block;
        if (!m_chainState->GetBlockStore().ReadBlock(pindex->location, block)) {
            return false;
        }

        std::string error;
        if (!ReconnectBlock(block, pindex, error)) {
            // Failed to connect - invalidate this block
            pindex->nStatus |= storage::BlockStatus::FAILED_VALID;
            return false;
        }
    }

    // Notify fork protection of completed reorg
    if (!toDisconnect.empty()) {
        m_forkProtection.NotifyReorg(
            toDisconnect.front()->GetBlockHash(),
            toDisconnect.front()->nHeight,
            pindexBest->GetBlockHash(),
            pindexBest->nHeight,
            forkHeight);
    }

    return true;
}

bool Node::InvalidateBlock(const uint256& hash, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    auto* pindex = m_chainState->GetBlockIndex(hash);
    if (!pindex) {
        error = "Block not found";
        return false;
    }

    // Can't invalidate genesis
    if (pindex->nHeight == 0) {
        error = "Cannot invalidate genesis block";
        return false;
    }

    // Mark as invalid
    {
        std::lock_guard<std::mutex> lock(m_invalidatedMutex);
        m_invalidatedBlocks.insert(hash);
    }

    // Mark status
    pindex->nStatus |= storage::BlockStatus::FAILED_VALID;

    // Mark all descendants as having failed parent
    for (auto* pdesc : m_chainState->GetAllBlockIndexes()) {
        // Check if pdesc is a descendant of pindex
        auto* pcheck = pdesc;
        while (pcheck && pcheck->nHeight > pindex->nHeight) {
            pcheck = pcheck->pprev;
        }
        if (pcheck == pindex) {
            pdesc->nStatus |= storage::BlockStatus::FAILED_CHILD;
        }
    }

    // If invalidated block is in active chain, we need to reorg
    if (m_chainState->ActiveChain().Contains(pindex)) {
        // Disconnect back to the invalidated block's parent
        while (m_chainState->ActiveTip() != pindex->pprev) {
            auto* tip = m_chainState->ActiveTip();
            if (!tip) break;

            CBlock block;
            if (!m_chainState->GetBlockStore().ReadBlock(tip->location, block)) {
                error = "Failed to read block for disconnect";
                return false;
            }

            if (!DisconnectBlock(block, error)) {
                return false;
            }
        }

        // Now activate the best remaining chain
        if (!ActivateBestChain()) {
            error = "Failed to activate best chain after invalidation";
            return false;
        }
    }

    return true;
}

bool Node::ReconsiderBlock(const uint256& hash, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    auto* pindex = m_chainState->GetBlockIndex(hash);
    if (!pindex) {
        error = "Block not found";
        return false;
    }

    // Remove from invalidated set
    {
        std::lock_guard<std::mutex> lock(m_invalidatedMutex);
        m_invalidatedBlocks.erase(hash);
    }

    // Clear invalid status flags from this block and descendants
    for (auto* pdesc : m_chainState->GetAllBlockIndexes()) {
        // Check if pdesc is this block or a descendant
        auto* pcheck = pdesc;
        while (pcheck && pcheck->nHeight >= pindex->nHeight) {
            if (pcheck == pindex) {
                // Clear failed flags
                uint32_t status = static_cast<uint32_t>(pdesc->nStatus);
                status &= ~static_cast<uint32_t>(storage::BlockStatus::FAILED_VALID);
                status &= ~static_cast<uint32_t>(storage::BlockStatus::FAILED_CHILD);
                pdesc->nStatus = static_cast<storage::BlockStatus>(status);
                break;
            }
            pcheck = pcheck->pprev;
        }
    }

    // Try to activate best chain (may include reconsidered block)
    if (!ActivateBestChain()) {
        error = "Failed to activate best chain after reconsideration";
        return false;
    }

    return true;
}

bool Node::DisconnectTip(std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    auto* tip = m_chainState->ActiveTip();
    if (!tip) {
        error = "No active tip";
        return false;
    }

    CBlock block;
    if (!m_chainState->GetBlockStore().ReadBlock(tip->location, block)) {
        error = "Failed to read block";
        return false;
    }

    return DisconnectBlock(block, error);
}

bool Node::ConnectTip(storage::CBlockIndex* pindexNew, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    if (!pindexNew) {
        error = "Null block index";
        return false;
    }

    CBlock block;
    if (!m_chainState->GetBlockStore().ReadBlock(pindexNew->location, block)) {
        error = "Failed to read block";
        return false;
    }

    return ReconnectBlock(block, pindexNew, error);
}

void Node::ReturnTransactionsToMempool(const CBlock& block) {
    if (!m_mempool) return;

    uint32_t currentHeight = m_chainState ? m_chainState->ActiveHeight() : 0;

    // Skip coinbase (index 0)
    for (size_t i = 1; i < block.vtx.size(); ++i) {
        // Add transaction back to mempool
        // We don't have the original fee, so use 0 (will be recalculated)
        m_mempool->AddTx(block.vtx[i], 0, currentHeight, true);  // bypass_limits
    }
}

void Node::RemoveTransactionsFromMempool(const CBlock& block) {
    if (!m_mempool) return;
    m_mempool->RemoveForBlock(block.vtx);
}

void Node::MessageProcessingLoop() {
    while (!m_stopRequested) {
        ProcessMessages();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void Node::ProcessMessages() {
    // Check sync state
    if (m_syncManager && m_syncManager->NeedsSync()) {
        m_syncManager->StartSync();
    }

    // Check for stalled downloads
    if (m_syncManager) {
        m_syncManager->CheckStalls();
    }
}

void Node::OnBlockConnected(const CBlock& block, int height) {
    // Remove transactions from mempool
    if (m_mempool) {
        m_mempool->RemoveForBlock(block.vtx);
    }

    // Notify callbacks
    for (const auto& cb : m_blockConnectedCallbacks) {
        cb(block, height);
    }
}

void Node::OnBlockDisconnected(const CBlock& block, int height) {
    // Re-add transactions to mempool
    if (m_mempool) {
        uint32_t currentHeight = m_chainState ? m_chainState->ActiveHeight() : 0;
        for (size_t i = 1; i < block.vtx.size(); i++) {  // Skip coinbase
            m_mempool->AddTx(block.vtx[i], 0, currentHeight);
        }
    }

    // Notify callbacks
    for (const auto& cb : m_blockDisconnectedCallbacks) {
        cb(block, height);
    }
}

void Node::OnTransactionAdded(const CTransactionRef& tx) {
    for (const auto& cb : m_txAddedCallbacks) {
        cb(tx);
    }
}

// ============================================================================
// Helper Functions
// ============================================================================

const net::ChainParams& GetNetworkParams(net::ChainType type) {
    return net::GetChainParams(type);
}

Consensus::Params GetConsensusParams(net::ChainType type) {
    switch (type) {
        case net::ChainType::MAINNET:
            return Consensus::MainnetParams();
        case net::ChainType::TESTNET:
            return Consensus::TestnetParams();
        case net::ChainType::REGTEST:
            return Consensus::RegtestParams();
        case net::ChainType::SIGNET:
            return Consensus::SignetParams();
    }
    return Consensus::MainnetParams();
}

std::filesystem::path GetDefaultDataDir(net::ChainType type) {
    std::filesystem::path datadir;

#ifdef _WIN32
    const char* appdata = std::getenv("APPDATA");
    if (appdata) {
        datadir = std::filesystem::path(appdata) / "INTcoin";
    }
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    if (home) {
        datadir = std::filesystem::path(home) / "Library" / "Application Support" / "INTcoin";
    }
#else
    const char* home = std::getenv("HOME");
    if (home) {
        datadir = std::filesystem::path(home) / ".intcoin";
    }
#endif

    // Append network subdirectory
    switch (type) {
        case net::ChainType::TESTNET:
            datadir /= "testnet";
            break;
        case net::ChainType::REGTEST:
            datadir /= "regtest";
            break;
        case net::ChainType::SIGNET:
            datadir /= "signet";
            break;
        default:
            break;
    }

    return datadir;
}

} // namespace node
