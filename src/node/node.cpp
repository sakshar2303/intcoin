// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <node/node.h>
#include <consensus/validation.h>
#include <crypto/crypto.h>
#include <pow/pow.h>

#include <cstdlib>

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

    // Calculate fee (simplified - in production would use UTXO set)
    CAmount fee = 0;  // TODO: Calculate actual fee
    uint32_t height = m_chainState ? m_chainState->ActiveHeight() : 0;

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

    // Activate best chain
    if (!m_chainState->ActivateBestChain()) {
        error = "Failed to activate best chain";
        return false;
    }

    // Notify callbacks
    if (pindex) {
        OnBlockConnected(*block, pindex->nHeight);
    }

    return true;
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
