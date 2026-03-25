// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/embeddednode.h>

#include <consensus/validation.h>
#include <util/logging.h>
#include <lightning/node.h>
#include <net/banman.h>
#include <net/connman.h>
#include <script/address.h>
#include <net/netbase.h>
#include <net/params.h>
#include <node/node.h>
#include <pow/pow.h>
#include <pst/pst.h>
#include <pst/pst_wallet.h>
#include <rpc/wallet.h>
#include <storage/blockstore.h>
#include <sync/ibd.h>
#include <wallet/labels.h>
#include <wallet/paymentcode.h>
#include <wallet/walletmanager.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QThread>
#include <QTimer>

#include <filesystem>
#include <sstream>

namespace {

// Hex encoding utilities
const char HEX_CHARS[] = "0123456789abcdef";

std::string HexStr(const std::vector<uint8_t>& data) {
    std::string result;
    result.reserve(data.size() * 2);
    for (uint8_t byte : data) {
        result += HEX_CHARS[(byte >> 4) & 0xF];
        result += HEX_CHARS[byte & 0xF];
    }
    return result;
}

std::string HexStr(const CScript& script) {
    return HexStr(std::vector<uint8_t>(script.begin(), script.end()));
}

std::vector<uint8_t> ParseHex(const std::string& str) {
    std::vector<uint8_t> result;
    result.reserve(str.size() / 2);

    for (size_t i = 0; i + 1 < str.size(); i += 2) {
        int hi = (str[i] >= '0' && str[i] <= '9') ? str[i] - '0' :
                 (str[i] >= 'a' && str[i] <= 'f') ? str[i] - 'a' + 10 :
                 (str[i] >= 'A' && str[i] <= 'F') ? str[i] - 'A' + 10 : -1;
        int lo = (str[i+1] >= '0' && str[i+1] <= '9') ? str[i+1] - '0' :
                 (str[i+1] >= 'a' && str[i+1] <= 'f') ? str[i+1] - 'a' + 10 :
                 (str[i+1] >= 'A' && str[i+1] <= 'F') ? str[i+1] - 'A' + 10 : -1;

        if (hi < 0 || lo < 0) {
            return {};  // Invalid hex
        }
        result.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return result;
}

} // anonymous namespace

namespace gui {

EmbeddedNode::EmbeddedNode(QObject* parent)
    : INodeInterface()
{
    setParent(parent);

    m_updateTimer = new QTimer(this);
    connect(m_updateTimer, &QTimer::timeout, this, &EmbeddedNode::OnUpdateTimer);
}

EmbeddedNode::~EmbeddedNode()
{
    Shutdown();
}

bool EmbeddedNode::Start(const EmbeddedNodeConfig& config)
{
    if (m_initialized.load() || m_nodeThread.joinable()) {
        return false;
    }

    m_config = config;
    m_shutdownRequested = false;
    m_initProgress = 0.0;

    // Start node in background thread
    m_nodeThread = std::thread(&EmbeddedNode::NodeThread, this);

    return true;
}

double EmbeddedNode::GetInitProgress() const
{
    return m_initProgress.load();
}

QString EmbeddedNode::GetStatusString() const
{
    if (!m_initialized.load()) {
        return tr("Initializing... %1%").arg(static_cast<int>(m_initProgress.load() * 100));
    }

    QString network;
    switch (m_config.network) {
        case NetworkType::MAINNET: network = "mainnet"; break;
        case NetworkType::TESTNET: network = "testnet"; break;
        case NetworkType::SIGNET: network = "signet"; break;
        case NetworkType::REGTEST: network = "regtest"; break;
    }

    return tr("Full node running (%1)").arg(network);
}

bool EmbeddedNode::IsInIBD() const
{
    if (!m_initialized.load() || !m_node) {
        return true;  // Assume IBD during initialization
    }

    return blocksync::IsInitialBlockDownload();
}

void EmbeddedNode::Shutdown()
{
    // Check if already shut down or never started
    bool wasInitialized = m_initialized.load();

    m_shutdownRequested = true;

    // Stop and disconnect timer first to prevent callbacks during shutdown
    if (m_updateTimer) {
        m_updateTimer->stop();
        m_updateTimer->disconnect();
    }

    // Emit connection state change before cleanup if we were initialized
    if (wasInitialized) {
        m_initialized = false;
        Q_EMIT connectionStateChanged(false);
        Q_EMIT logMessage(0, "Embedded node shutting down");
    }

    // Clear wallet context to avoid dangling pointer
    if (m_walletContext) {
        rpc::SetWalletContext(nullptr);
        m_walletContext.reset();
    }

    // Close all wallets (with mutex protection)
    {
        std::lock_guard<std::mutex> lock(m_walletMutex);
        m_wallet = nullptr;
        m_activeWalletName.clear();
        for (auto& [name, wallet] : m_wallets) {
            if (wallet) {
                wallet->Close();
            }
        }
        m_wallets.clear();
    }

    if (m_node) {
        m_node->Stop();
        m_node->Shutdown();
    }

    if (m_nodeThread.joinable()) {
        m_nodeThread.join();
    }

    m_node.reset();
}

void EmbeddedNode::NodeThread()
{
    try {
        if (!InitializeNode()) {
            return;  // InitializeNode already emitted initFailed
        }

        m_initialized = true;

        // Start update timer (will be processed in main thread via Qt event loop)
        QMetaObject::invokeMethod(m_updateTimer, "start", Qt::QueuedConnection,
                                   Q_ARG(int, 1000));

        Q_EMIT connectionStateChanged(true);
        Q_EMIT logMessage(0, "Embedded node started");

        // Wait for shutdown with health monitoring
        while (!m_shutdownRequested.load()) {
            // Check node health periodically
            if (m_node && !m_node->IsRunning()) {
                m_initialized = false;
                Q_EMIT connectionStateChanged(false);
                Q_EMIT logMessage(2, tr("Embedded node stopped unexpectedly"));
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    } catch (const std::exception& e) {
        m_initialized = false;
        Q_EMIT connectionStateChanged(false);
        Q_EMIT initFailed(tr("Node thread exception: %1").arg(e.what()));
    } catch (...) {
        m_initialized = false;
        Q_EMIT connectionStateChanged(false);
        Q_EMIT initFailed(tr("Unknown error in node thread"));
    }
}

bool EmbeddedNode::InitializeNode()
{
    m_initProgress = 0.1;
    Q_EMIT initProgress(0.1, tr("Creating node..."));

    // Create node
    m_node = std::make_unique<node::Node>();

    // Build configuration
    node::NodeConfig nodeConfig;
    nodeConfig.datadir = m_config.dataDir.isEmpty()
        ? node::GetDefaultDataDir(ToChainType(m_config.network))
        : std::filesystem::path(m_config.dataDir.toStdString());
    nodeConfig.network = ToChainType(m_config.network);
    nodeConfig.port = m_config.port;
    nodeConfig.maxConnections = m_config.maxConnections;
    nodeConfig.enableRpc = true;
    nodeConfig.rpcPort = m_config.rpcPort;

    // Configure proxy settings
    if (!m_config.proxy.isEmpty()) {
        nodeConfig.proxy = m_config.proxy.toStdString();
    }
    if (!m_config.onionProxy.isEmpty()) {
        nodeConfig.onionProxy = m_config.onionProxy.toStdString();
    }
    nodeConfig.randomizeCredentials = m_config.randomizeCredentials;

    m_initProgress = 0.2;
    Q_EMIT initProgress(0.2, tr("Initializing node..."));

    // Initialize
    if (!m_node->Initialize(nodeConfig)) {
        Q_EMIT initFailed(tr("Failed to initialize node"));
        return false;
    }

    m_initProgress = 0.5;
    Q_EMIT initProgress(0.5, tr("Loading blockchain..."));

    // Start node
    if (!m_node->Start()) {
        Q_EMIT initFailed(tr("Failed to start node"));
        return false;
    }

    m_initProgress = 0.7;
    Q_EMIT initProgress(0.7, tr("Starting network..."));

    // Register callbacks with QPointer safety for destruction
    QPointer<EmbeddedNode> safeThis = this;
    m_node->RegisterBlockConnected([safeThis, this](const CBlock& block, int height) {
        if (!safeThis) return;  // EmbeddedNode was destroyed

        QString hash = QString::fromStdString(block.GetHash().ToString());
        Q_EMIT blockConnected(height, hash);

        // Notify wallet of new block - pass full block for transaction scanning
        // Use mutex to protect against concurrent wallet unload
        {
            std::lock_guard<std::mutex> lock(m_walletMutex);
            if (m_wallet && m_wallet->IsOpen()) {
                m_wallet->BlockConnected(block, height);
            }
        }
    });

    // Initialize wallet if enabled
    if (m_config.walletEnabled) {
        m_initProgress = 0.85;
        Q_EMIT initProgress(0.85, tr("Loading wallet..."));

        auto walletPtr = std::make_unique<wallet::WalletManager>();

        // Determine wallet path and name
        std::filesystem::path walletPath = nodeConfig.datadir / "wallets" / "default";
        std::string walletName = "default";

        if (!m_config.walletFile.isEmpty()) {
            walletPath = std::filesystem::path(m_config.walletFile.toStdString());
            walletName = walletPath.filename().string();
        }

        // Ensure wallets directory exists
        std::error_code ec;
        std::filesystem::create_directories(walletPath.parent_path(), ec);
        if (ec) {
            Q_EMIT logMessage(1, tr("Failed to create wallet directory: %1")
                .arg(QString::fromStdString(ec.message())));
            return false;
        }

        // Try to open existing wallet, or create new one
        auto err = walletPtr->Open(walletPath.string());
        if (err != wallet::WalletError::OK) {
            // Create new wallet
            std::string mnemonic;
            err = walletPtr->Create(walletPath.string(), mnemonic);
            if (err == wallet::WalletError::OK) {
                Q_EMIT logMessage(0, tr("New wallet created successfully."));
                Q_EMIT walletCreated(QString::fromStdString(mnemonic));
            } else {
                Q_EMIT logMessage(1, tr("Failed to create wallet: %1")
                    .arg(QString::fromStdString(wallet::WalletErrorString(err))));
                walletPtr.reset();
            }
        }

        // Add to wallet map and set as active
        if (walletPtr) {
            m_wallet = walletPtr.get();
            m_activeWalletName = walletName;
            m_wallets[walletName] = std::move(walletPtr);
        }

        // Set up wallet callbacks with QPointer for safe destruction detection
        if (m_wallet) {
            QPointer<EmbeddedNode> safeThis = this;

            m_wallet->SetBalanceChangedCallback([safeThis](const wallet::Balance& balance) {
                if (!safeThis) return;  // Object destroyed, skip callback
                WalletBalance wb;
                wb.confirmed = balance.confirmed;
                wb.unconfirmed = balance.unconfirmed;
                wb.immature = balance.immature;
                wb.total = balance.total;
                Q_EMIT safeThis->balanceChanged(wb);
            });

            m_wallet->SetTransactionCallback([safeThis](const wallet::TransactionInfo& info) {
                if (!safeThis) return;  // Object destroyed, skip callback
                WalletTransaction tx;
                tx.txid = QString::fromStdString(info.txid.ToString());
                tx.time = info.time;
                tx.amount = info.amount;
                tx.fee = info.fee;
                tx.confirmations = info.confirmations;
                tx.address = QString::fromStdString(info.address);
                tx.label = QString::fromStdString(info.label);
                tx.category = QString::fromStdString(info.category);
                Q_EMIT safeThis->transactionReceived(tx);
            });

            // Rescan blockchain for wallet transactions
            // This catches transactions in blocks mined before wallet was opened
            int chainHeight = m_node->GetChainState().ActiveHeight();
            if (chainHeight > 0) {
                Q_EMIT logMessage(0, tr("Scanning blockchain for wallet transactions..."));
                size_t txCount = m_wallet->RescanBlockchain(
                    [this](int height, CBlock& block) {
                        return m_node->GetBlockByHeight(height, block);
                    },
                    0,  // Start from genesis
                    chainHeight
                );
                if (txCount > 0) {
                    Q_EMIT logMessage(0, tr("Found %1 wallet transactions").arg(txCount));
                }
            }

            // Set up WalletContext for RPC commands
            m_walletContext = std::make_unique<rpc::WalletContext>();
            m_walletContext->manager = m_wallet;
            m_walletContext->getChainHeight = [this]() {
                return m_node ? m_node->GetChainState().ActiveHeight() : 0;
            };
            rpc::SetWalletContext(m_walletContext.get());
        }
    }

    m_initProgress = 1.0;
    Q_EMIT initProgress(1.0, tr("Ready"));

    return true;
}

void EmbeddedNode::OnUpdateTimer()
{
    if (m_shutdownRequested.load()) return;
    if (!m_initialized.load() || !m_node) return;

    PollUpdates();
}

void EmbeddedNode::PollUpdates()
{
    if (m_shutdownRequested.load()) return;
    if (!m_node || !m_node->IsRunning()) return;

    auto stats = m_node->GetStats();

    // Debug logging for sync diagnostics
    static int debugCounter = 0;
    if (++debugCounter % 30 == 0) {  // Log every 30 seconds
        logging::GetLogger().Debug(logging::Category::NET, "embeddednode.cpp:PollUpdates",
            "height=" + std::to_string(stats.chainHeight) +
            " syncProgress=" + std::to_string(stats.syncProgress) +
            " isSyncing=" + std::to_string(stats.isSyncing) +
            " peers=" + std::to_string(stats.connectionCount));
    }

    // Check IBD state
    bool currentInIBD = blocksync::IsInitialBlockDownload();
    if (currentInIBD != m_lastInIBD) {
        m_lastInIBD = currentInIBD;
        Q_EMIT ibdStateChanged(currentInIBD);
        logging::GetLogger().Info(logging::Category::NET, "embeddednode.cpp:PollUpdates",
            "IBD state changed: " + std::string(currentInIBD ? "true" : "false"));
    }

    // Check for new blocks
    if (stats.chainHeight != m_lastBlockHeight) {
        logging::GetLogger().Debug(logging::Category::NET, "embeddednode.cpp:PollUpdates",
            "New block: height=" + std::to_string(stats.chainHeight) +
            " progress=" + std::to_string(stats.syncProgress));

        m_lastBlockHeight = stats.chainHeight;
        m_lastBlockHash = QString::fromStdString(stats.bestBlockHash.ToString());

        Q_EMIT blockConnected(stats.chainHeight, m_lastBlockHash);
        Q_EMIT syncProgressChanged(stats.syncProgress, stats.chainHeight, stats.chainHeight);
    }

    // Check peer count
    if (static_cast<int>(stats.connectionCount) != m_lastPeerCount) {
        m_lastPeerCount = static_cast<int>(stats.connectionCount);
        Q_EMIT peersChanged(m_lastPeerCount);
    }

    // Mining status
    if (m_mining.load()) {
        Q_EMIT miningStatusChanged(true, m_hashRate.load(), m_blocksFound.load());
    }

    // Check wallet balance changes (with mutex protection)
    {
        std::lock_guard<std::mutex> lock(m_walletMutex);
        if (m_wallet && m_wallet->IsOpen()) {
            int64_t currentBalance = m_wallet->GetTotalBalance(stats.chainHeight);
            if (currentBalance != m_lastBalance) {
                m_lastBalance = currentBalance;
                auto balance = m_wallet->GetBalance(stats.chainHeight, 1);
                WalletBalance wb;
                wb.confirmed = balance.confirmed;
                wb.unconfirmed = balance.unconfirmed;
                wb.immature = balance.immature;
                wb.total = balance.total;
                Q_EMIT balanceChanged(wb);
            }
        }
    }
}

net::ChainType EmbeddedNode::ToChainType(NetworkType network)
{
    switch (network) {
        case NetworkType::MAINNET: return net::ChainType::MAINNET;
        case NetworkType::TESTNET: return net::ChainType::TESTNET;
        case NetworkType::SIGNET: return net::ChainType::SIGNET;
        case NetworkType::REGTEST: return net::ChainType::REGTEST;
    }
    return net::ChainType::MAINNET;
}

// =========================================================================
// Blockchain Info - Delegated to node when available
// =========================================================================

util::Result<BlockchainInfo> EmbeddedNode::GetBlockchainInfo()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<BlockchainInfo>("Node not running");
    }

    auto stats = m_node->GetStats();

    BlockchainInfo info;
    info.chain = QString::fromStdString(
        m_config.network == NetworkType::MAINNET ? "main" :
        m_config.network == NetworkType::TESTNET ? "test" :
        m_config.network == NetworkType::SIGNET ? "signet" : "regtest");
    info.blocks = stats.chainHeight;
    info.headers = stats.chainHeight;
    info.bestBlockHash = QString::fromStdString(stats.bestBlockHash.ToString());
    info.verificationProgress = stats.syncProgress;
    info.initialBlockDownload = stats.isSyncing;

    return info;
}

util::Result<QString> EmbeddedNode::GetBestBlockHash()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QString>("Node not running");
    }

    auto stats = m_node->GetStats();
    return QString::fromStdString(stats.bestBlockHash.ToString());
}

util::Result<int> EmbeddedNode::GetBlockCount()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<int>("Node not running");
    }

    return m_node->GetStats().chainHeight;
}

util::Result<QString> EmbeddedNode::GetBlockHash(int height)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QString>("Node not running");
    }

    auto& chainState = m_node->GetChainState();
    auto* pindex = chainState.ActiveChain()[height];

    if (!pindex) {
        return util::Error<QString>("Block not found");
    }

    return QString::fromStdString(pindex->GetBlockHash().ToString());
}

util::Result<QJsonObject> EmbeddedNode::GetBlock(const QString& hash, int verbosity)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QJsonObject>("Node not running");
    }

    auto hashOpt = uint256::FromHex(hash.toStdString());
    if (!hashOpt) {
        return util::Error<QJsonObject>("Invalid block hash");
    }

    auto& chainState = m_node->GetChainState();
    auto* pindex = chainState.GetBlockIndex(*hashOpt);

    if (!pindex) {
        return util::Error<QJsonObject>("Block not found");
    }

    QJsonObject result;
    result["hash"] = hash;
    result["confirmations"] = chainState.ActiveHeight() - pindex->nHeight + 1;
    result["height"] = pindex->nHeight;
    result["version"] = pindex->nVersion;
    result["versionHex"] = QString::fromStdString(HexStr(std::vector<uint8_t>{
        static_cast<uint8_t>(pindex->nVersion),
        static_cast<uint8_t>(pindex->nVersion >> 8),
        static_cast<uint8_t>(pindex->nVersion >> 16),
        static_cast<uint8_t>(pindex->nVersion >> 24)}));
    result["merkleroot"] = QString::fromStdString(pindex->hashMerkleRoot.ToString());
    result["time"] = static_cast<qint64>(pindex->nTime);
    result["nonce"] = static_cast<qint64>(pindex->nNonce);
    result["bits"] = QString::fromStdString(HexStr(std::vector<uint8_t>{
        static_cast<uint8_t>(pindex->nBits),
        static_cast<uint8_t>(pindex->nBits >> 8),
        static_cast<uint8_t>(pindex->nBits >> 16),
        static_cast<uint8_t>(pindex->nBits >> 24)}));

    if (pindex->pprev) {
        result["previousblockhash"] = QString::fromStdString(pindex->pprev->GetBlockHash().ToString());
    }

    // For verbosity >= 1, include transaction list
    if (verbosity >= 1 && pindex->HasData()) {
        auto& blockStore = chainState.GetBlockStore();
        CBlock block;
        if (blockStore.ReadBlock(pindex->location, block)) {
            QJsonArray txArray;
            for (const auto& tx : block.vtx) {
                if (verbosity == 1) {
                    txArray.append(QString::fromStdString(tx->GetHash().ToString()));
                } else {
                    // verbosity == 2: include full transaction data
                    QJsonObject txObj;
                    txObj["txid"] = QString::fromStdString(tx->GetHash().ToString());
                    txObj["version"] = tx->nVersion;
                    txObj["locktime"] = static_cast<qint64>(tx->nLockTime);

                    QJsonArray vinArray;
                    for (const auto& vin : tx->vin) {
                        QJsonObject vinObj;
                        if (tx->IsCoinBase()) {
                            vinObj["coinbase"] = QString::fromStdString(HexStr(vin.scriptSig));
                        } else {
                            vinObj["txid"] = QString::fromStdString(vin.prevout.hash.ToString());
                            vinObj["vout"] = static_cast<int>(vin.prevout.n);
                        }
                        vinObj["sequence"] = static_cast<qint64>(vin.nSequence);
                        vinArray.append(vinObj);
                    }
                    txObj["vin"] = vinArray;

                    QJsonArray voutArray;
                    int n = 0;
                    for (const auto& vout : tx->vout) {
                        QJsonObject voutObj;
                        voutObj["value"] = static_cast<double>(vout.nValue) / COIN;
                        voutObj["n"] = n++;
                        QJsonObject scriptObj;
                        scriptObj["hex"] = QString::fromStdString(HexStr(vout.scriptPubKey));
                        voutObj["scriptPubKey"] = scriptObj;
                        voutArray.append(voutObj);
                    }
                    txObj["vout"] = voutArray;

                    txArray.append(txObj);
                }
            }
            result["tx"] = txArray;
            result["nTx"] = static_cast<int>(block.vtx.size());
        }
    }

    return result;
}

util::Result<QJsonObject> EmbeddedNode::GetBlockHeader(const QString& hash)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QJsonObject>("Node not running");
    }

    auto hashOpt = uint256::FromHex(hash.toStdString());
    if (!hashOpt) {
        return util::Error<QJsonObject>("Invalid block hash");
    }

    auto& chainState = m_node->GetChainState();
    auto* pindex = chainState.GetBlockIndex(*hashOpt);

    if (!pindex) {
        return util::Error<QJsonObject>("Block not found");
    }

    QJsonObject result;
    result["hash"] = hash;
    result["confirmations"] = chainState.ActiveHeight() - pindex->nHeight + 1;
    result["height"] = pindex->nHeight;
    result["version"] = pindex->nVersion;
    result["versionHex"] = QString::fromStdString(HexStr(std::vector<uint8_t>{
        static_cast<uint8_t>(pindex->nVersion),
        static_cast<uint8_t>(pindex->nVersion >> 8),
        static_cast<uint8_t>(pindex->nVersion >> 16),
        static_cast<uint8_t>(pindex->nVersion >> 24)}));
    result["merkleroot"] = QString::fromStdString(pindex->hashMerkleRoot.ToString());
    result["time"] = static_cast<qint64>(pindex->nTime);
    result["mediantime"] = static_cast<qint64>(pindex->GetMedianTimePast());
    result["nonce"] = static_cast<qint64>(pindex->nNonce);
    result["bits"] = QString::fromStdString(HexStr(std::vector<uint8_t>{
        static_cast<uint8_t>(pindex->nBits),
        static_cast<uint8_t>(pindex->nBits >> 8),
        static_cast<uint8_t>(pindex->nBits >> 16),
        static_cast<uint8_t>(pindex->nBits >> 24)}));
    result["chainwork"] = QString::fromStdString(std::to_string(pindex->nChainWork));
    result["nTx"] = static_cast<qint64>(pindex->nChainTx);

    if (pindex->pprev) {
        result["previousblockhash"] = QString::fromStdString(pindex->pprev->GetBlockHash().ToString());
    }

    // Get next block hash if exists in active chain
    auto* activeNext = chainState.ActiveChain()[pindex->nHeight + 1];
    if (activeNext && activeNext->pprev == pindex) {
        result["nextblockhash"] = QString::fromStdString(activeNext->GetBlockHash().ToString());
    }

    return result;
}

// =========================================================================
// Network Info
// =========================================================================

util::Result<NetworkInfo> EmbeddedNode::GetNetworkInfo()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<NetworkInfo>("Node not running");
    }

    auto stats = m_node->GetStats();

    NetworkInfo info;
    info.version = 1000000;
    info.subversion = "/INTcoin:1.0.0/";
    info.protocolVersion = 70016;
    info.connections = static_cast<int>(stats.connectionCount);
    info.connectionsIn = static_cast<int>(stats.inboundCount);
    info.connectionsOut = static_cast<int>(stats.outboundCount);
    info.networkActive = true;

    return info;
}

util::Result<std::vector<PeerInfo>> EmbeddedNode::GetPeerInfo()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<std::vector<PeerInfo>>("Node not running");
    }

    auto& connman = m_node->GetConnMan();
    std::vector<net::CNodeStats> vstats;
    connman.GetNodeStats(vstats);

    std::vector<PeerInfo> result;
    result.reserve(vstats.size());

    for (const auto& stats : vstats) {
        PeerInfo peer;
        peer.nodeId = stats.nodeid;
        peer.address = stats.addr.ToString();
        peer.addrLocal = stats.addrName;
        peer.network = net::GetNetworkName(stats.network);
        peer.version = stats.nVersion;
        peer.subVersion = stats.strSubVer;
        peer.isInbound = stats.fInbound;
        peer.connTime = stats.nTimeConnected;
        peer.lastSend = stats.nLastSend;
        peer.lastRecv = stats.nLastRecv;
        peer.bytesSent = stats.nSendBytes;
        peer.bytesRecv = stats.nRecvBytes;
        peer.pingTime = stats.dPingTime;
        peer.pingWait = stats.dPingWait;
        peer.startingHeight = stats.nStartingHeight;
        peer.currentHeight = stats.nSyncHeight;
        peer.banScore = stats.nMisbehavior;
        result.push_back(std::move(peer));
    }

    return result;
}

util::Result<int> EmbeddedNode::GetConnectionCount()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<int>("Node not running");
    }

    return static_cast<int>(m_node->GetStats().connectionCount);
}

util::Result<void> EmbeddedNode::AddNode(const QString& address)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<void>("Node not running");
    }

    auto& connman = m_node->GetConnMan();
    std::string addrStr = address.toStdString();

    // Add the node (connman handles address parsing)
    if (!connman.AddNode(addrStr)) {
        return util::Error<void>("Failed to add node (may already exist)");
    }

    return util::Ok();
}

util::Result<void> EmbeddedNode::DisconnectNode(const QString& address)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<void>("Node not running");
    }

    auto& connman = m_node->GetConnMan();

    // Try to find and disconnect the peer by address
    bool found = false;
    std::vector<net::PeerId> peerIds = connman.GetPeerIds();

    for (auto peerId : peerIds) {
        auto* peer = connman.GetPeer(peerId);
        if (peer && peer->GetAddress().ToString() == address.toStdString()) {
            connman.Disconnect(peerId, net::DisconnectReason::REQUESTED);
            found = true;
            break;
        }
    }

    if (!found) {
        return util::Error<void>("Node not found");
    }

    return util::Ok();
}

util::Result<void> EmbeddedNode::SetBan(const QString& subnet, bool add, int banTime)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<void>("Node not running");
    }

    auto* banman = m_node->GetConnMan().GetBanMan();
    if (!banman) {
        return util::Error<void>("Ban manager not available");
    }

    // Parse subnet/address
    net::CSubNet parsedSubnet;
    if (!parsedSubnet.SetFromString(subnet.toStdString())) {
        // Try parsing as single address
        net::CNetAddr addr;
        if (!addr.SetFromString(subnet.toStdString())) {
            return util::Error<void>("Invalid address or subnet format");
        }
        // Convert single address to /32 or /128 subnet
        parsedSubnet = net::CSubNet(addr, addr.IsIPv4() ? 32 : 128);
    }

    if (add) {
        // Add ban
        int64_t duration = banTime > 0 ? banTime : net::DEFAULT_MANUAL_BANTIME;
        banman->Ban(parsedSubnet, net::BanReason::MANUAL, duration);

        // Disconnect any connected peers from this subnet
        auto& connman = m_node->GetConnMan();
        connman.DisconnectNode(parsedSubnet);
    } else {
        // Remove ban
        if (!banman->Unban(parsedSubnet)) {
            return util::Error<void>("Address/subnet not found in ban list");
        }
    }

    return util::Ok();
}

std::vector<BanInfo> EmbeddedNode::GetBanList()
{
    std::vector<BanInfo> result;

    if (!m_node || !m_node->IsRunning()) {
        return result;
    }

    auto* banman = m_node->GetConnMan().GetBanMan();
    if (!banman) {
        return result;
    }

    // Sweep expired bans first
    banman->SweepBanned();

    // Get all banned subnets
    auto banned = banman->GetBanned();
    for (const auto& [subnet, entry] : banned) {
        BanInfo info;
        info.address = subnet.ToString();
        info.banTime = entry.nCreateTime;
        info.banUntil = entry.nBanUntil;
        result.push_back(info);
    }

    return result;
}

bool EmbeddedNode::ValidateAddress(const std::string& address)
{
    if (!m_node || !m_node->IsRunning()) {
        return false;
    }
    // Use full Bech32 address validation with checksum verification
    return script::IsValidAddress(address);
}

// =========================================================================
// Mempool
// =========================================================================

util::Result<MempoolInfo> EmbeddedNode::GetMempoolInfo()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<MempoolInfo>("Node not running");
    }

    auto stats = m_node->GetStats();

    MempoolInfo info;
    info.size = stats.mempoolSize;
    info.bytes = stats.mempoolBytes;
    info.usage = stats.mempoolBytes;

    return info;
}

util::Result<QStringList> EmbeddedNode::GetRawMempool()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QStringList>("Node not running");
    }

    auto& mempool = m_node->GetMempool();
    auto txids = mempool.GetAllTxIds();

    QStringList result;
    result.reserve(static_cast<int>(txids.size()));

    for (const auto& txid : txids) {
        result.append(QString::fromStdString(txid.ToString()));
    }

    return result;
}

util::Result<int64_t> EmbeddedNode::EstimateSmartFee(int confTarget, bool conservative)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<int64_t>("Node not running");
    }

    // Get mempool for fee estimation
    auto& mempool = m_node->GetMempool();

    // Use mempool fee estimator if available
    // For now, use a simplified estimation based on mempool state
    auto stats = mempool.GetStats();

    // Base minimum fee rate (0.0001 INT/KB = 10000 base units/KB)
    int64_t minFeeRate = 10000;

    if (stats.tx_count == 0) {
        // Empty mempool, use minimum fee
        return minFeeRate;
    }

    // Calculate average fee rate from mempool
    // This is a simplified estimator - a full implementation would use
    // historical confirmation data
    int64_t avgFeeRate = minFeeRate;
    if (stats.bytes > 0 && stats.total_fee > 0) {
        // fees are in base units, convert to per-KB rate
        avgFeeRate = (stats.total_fee * 1000) / static_cast<int64_t>(stats.bytes);
    }

    // Adjust based on confirmation target
    // Lower target = higher fee needed
    double multiplier = 1.0;
    if (confTarget <= 1) {
        multiplier = 2.0;
    } else if (confTarget <= 3) {
        multiplier = 1.5;
    } else if (confTarget <= 6) {
        multiplier = 1.2;
    } else if (confTarget <= 12) {
        multiplier = 1.0;
    } else {
        multiplier = 0.8;
    }

    // Apply conservative mode adjustment
    if (conservative) {
        multiplier *= 1.25;
    }

    int64_t estimatedFee = static_cast<int64_t>(avgFeeRate * multiplier);

    // Ensure minimum fee
    if (estimatedFee < minFeeRate) {
        estimatedFee = minFeeRate;
    }

    return estimatedFee;
}

// =========================================================================
// Wallet
// =========================================================================

bool EmbeddedNode::HasWallet() const
{
    std::lock_guard<std::mutex> lock(m_walletMutex);
    return m_wallet && m_wallet->IsOpen();
}

util::Result<WalletBalance> EmbeddedNode::GetBalance()
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<WalletBalance>("Wallet not available");
    }

    int currentHeight = m_node ? m_node->GetStats().chainHeight : 0;
    auto balance = m_wallet->GetBalance(currentHeight, 1);

    WalletBalance result;
    result.confirmed = balance.confirmed;
    result.unconfirmed = balance.unconfirmed;
    result.immature = balance.immature;
    result.total = balance.total;

    return result;
}

util::Result<QString> EmbeddedNode::GetNewAddress(const QString& label)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<QString>("Wallet not available");
    }

    std::string address = m_wallet->GetNewAddress(label.toStdString());
    if (address.empty()) {
        return util::Error<QString>("Failed to generate address");
    }

    return QString::fromStdString(address);
}

util::Result<QJsonArray> EmbeddedNode::ListAddresses()
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<QJsonArray>("Wallet not available");
    }

    auto addresses = m_wallet->ListAddresses();

    QJsonArray result;
    for (const auto& addr : addresses) {
        QJsonObject obj;
        obj["address"] = QString::fromStdString(addr.address);
        obj["label"] = QString::fromStdString(addr.label);
        obj["purpose"] = QString::fromStdString(addr.purpose);
        obj["ismine"] = addr.ismine;
        result.append(obj);
    }

    return result;
}

bool EmbeddedNode::SetAddressLabel(const QString& address, const QString& label)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return false;
    }

    auto err = m_wallet->SetAddressLabel(address.toStdString(), label.toStdString());
    return err == wallet::WalletError::OK;
}

util::Result<std::vector<UnspentOutput>> EmbeddedNode::ListUnspent(int minConf, int maxConf)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<std::vector<UnspentOutput>>("Wallet not available");
    }

    int currentHeight = m_node ? m_node->GetStats().chainHeight : 0;
    auto utxos = m_wallet->ListUnspent(currentHeight, minConf, maxConf);

    std::vector<UnspentOutput> result;
    result.reserve(utxos.size());

    for (const auto& utxo : utxos) {
        UnspentOutput out;
        out.txid = utxo.outpoint.hash.ToString();
        out.vout = utxo.outpoint.n;
        out.address = utxo.address;
        out.label = utxo.label;
        out.amount = utxo.amount;
        out.confirmations = utxo.confirmations;
        out.spendable = utxo.spendable;
        out.solvable = utxo.solvable;
        result.push_back(std::move(out));
    }

    return result;
}

util::Result<std::vector<WalletTransaction>> EmbeddedNode::ListTransactions(int count, int skip)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<std::vector<WalletTransaction>>("Wallet not available");
    }

    auto txList = m_wallet->ListTransactions(count, skip);

    std::vector<WalletTransaction> result;
    result.reserve(txList.size());

    for (const auto& tx : txList) {
        WalletTransaction wtx;
        wtx.txid = QString::fromStdString(tx.txid.ToString());
        wtx.time = tx.time;
        wtx.amount = tx.amount;
        wtx.fee = tx.fee;
        wtx.confirmations = tx.confirmations;
        wtx.address = QString::fromStdString(tx.address);
        wtx.label = QString::fromStdString(tx.label);
        wtx.category = QString::fromStdString(tx.category);
        result.push_back(std::move(wtx));
    }

    return result;
}

util::Result<QString> EmbeddedNode::SendToAddress(const QString& address, int64_t amount,
                                                   const QString& comment)
{
    if (IsInIBD()) {
        return util::Error<QString>("Cannot send during Initial Block Download");
    }

    // Create transaction with wallet mutex held
    wallet::SendResult result;
    std::shared_ptr<const CTransaction> txToRelay;
    {
        std::lock_guard<std::mutex> lock(m_walletMutex);

        if (!m_wallet || !m_wallet->IsOpen()) {
            return util::Error<QString>("Wallet not available");
        }

        int currentHeight = m_node ? m_node->GetStats().chainHeight : 0;
        result = m_wallet->SendToAddress(
            address.toStdString(),
            amount,
            comment.toStdString(),
            false,  // subtractFee
            currentHeight);

        if (!result.success) {
            return util::Error<QString>(result.error);
        }

        txToRelay = result.tx;
    }

    // Broadcast transaction to network (outside wallet lock)
    if (m_node && txToRelay) {
        std::string broadcastError;
        if (!m_node->AcceptAndRelayTransaction(txToRelay, broadcastError)) {
            // Transaction was created but broadcast failed
            // Still return success since tx is in wallet, but log the error
            qWarning() << "Transaction broadcast failed:" << QString::fromStdString(broadcastError);
        }
    }

    return QString::fromStdString(result.txid.ToString());
}

util::Result<QString> EmbeddedNode::SignMessage(const QString& address, const QString& message)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<QString>("Wallet not available");
    }

    std::string signature;
    auto err = m_wallet->SignMessage(address.toStdString(), message.toStdString(), signature);

    if (err != wallet::WalletError::OK) {
        return util::Error<QString>(wallet::WalletErrorString(err));
    }

    return QString::fromStdString(signature);
}

util::Result<bool> EmbeddedNode::VerifyMessage(const QString& address, const QString& signature,
                                                const QString& message)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<bool>("Wallet not available");
    }

    bool valid = m_wallet->VerifyMessage(
        address.toStdString(),
        signature.toStdString(),
        message.toStdString());

    return valid;
}

util::Result<bool> EmbeddedNode::AbandonTransaction(const QString& txid)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<bool>("Wallet not available");
    }

    auto hashOpt = uint256::FromHex(txid.toStdString());
    if (!hashOpt) {
        return util::Error<bool>("Invalid transaction ID");
    }

    bool success = m_wallet->AbandonTransaction(*hashOpt);
    if (!success) {
        return util::Error<bool>("Transaction not found or already confirmed");
    }

    return true;
}

util::Result<std::vector<INodeInterface::ExportedKeyInfo>> EmbeddedNode::DumpPrivateKeys()
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<std::vector<ExportedKeyInfo>>("Wallet not available");
    }

    auto walletKeys = m_wallet->DumpPrivateKeys();

    std::vector<ExportedKeyInfo> result;
    result.reserve(walletKeys.size());

    for (const auto& wk : walletKeys) {
        ExportedKeyInfo info;
        info.address = QString::fromStdString(wk.address);
        info.privateKeyHex = QString::fromStdString(wk.privateKeyHex);
        info.label = QString::fromStdString(wk.label);
        result.push_back(std::move(info));
    }

    return result;
}

util::Result<QString> EmbeddedNode::ExportLabels()
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<QString>("Wallet not available");
    }

    // Get all labels from wallet
    std::vector<wallet::labels::LabelRecord> records;
    wallet::labels::ExportStats stats;

    if (!wallet::labels::ExportLabels(*m_wallet, records, stats)) {
        return util::Error<QString>("Failed to export labels");
    }

    if (records.empty()) {
        return QString();  // No labels to export
    }

    // Convert to JSON Lines format
    std::string jsonLines = wallet::labels::ExportToJSONLines(records);
    return QString::fromStdString(jsonLines);
}

// =========================================================================
// Mining
// =========================================================================

util::Result<MiningInfo> EmbeddedNode::GetMiningInfo()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<MiningInfo>("Node not running");
    }

    MiningInfo info;
    info.blocks = m_node->GetStats().chainHeight;
    info.mining = m_mining.load();
    info.threads = m_miningThreads;
    info.currentAddress = m_miningAddress;

    return info;
}

util::Result<double> EmbeddedNode::GetNetworkHashPS(int nblocks)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<double>("Node not running");
    }

    auto& chainState = m_node->GetChainState();
    auto* tip = chainState.ActiveTip();

    if (!tip || tip->nHeight == 0) {
        return 0.0;
    }

    // Calculate network hash rate over nblocks
    int blocks = std::min(nblocks, tip->nHeight);
    if (blocks <= 0) {
        blocks = 120;  // Default
    }

    auto* startBlock = tip->GetAncestor(tip->nHeight - blocks);
    if (!startBlock) {
        return 0.0;
    }

    // Calculate time difference and work difference
    int64_t timeDiff = tip->GetBlockTime() - startBlock->GetBlockTime();
    if (timeDiff <= 0) {
        return 0.0;
    }

    // Work difference (approximate hash rate from difficulty)
    CAmount workDiff = tip->nChainWork - startBlock->nChainWork;

    // Hash rate = work / time
    double hashRate = static_cast<double>(workDiff) / static_cast<double>(timeDiff);

    return hashRate;
}

util::Result<BlockTemplate> EmbeddedNode::GetBlockTemplate()
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<BlockTemplate>("Node not running");
    }

    if (IsInIBD()) {
        return util::Error<BlockTemplate>("Cannot create block template during Initial Block Download");
    }

    auto& chainState = m_node->GetChainState();
    auto* tip = chainState.ActiveTip();

    if (!tip) {
        return util::Error<BlockTemplate>("No active chain");
    }

    BlockTemplate tmpl;
    tmpl.previousBlockHash = QString::fromStdString(tip->GetBlockHash().ToString());
    tmpl.height = tip->nHeight + 1;
    tmpl.curTime = std::time(nullptr);
    tmpl.bits = tip->nBits;  // Would need proper difficulty calculation
    tmpl.coinbaseValue = 5000 * COIN;  // Block subsidy (simplified)
    tmpl.valid = true;

    // Get transactions from mempool
    auto& mempool = m_node->GetMempool();
    auto txids = mempool.GetAllTxIds();

    for (const auto& txid : txids) {
        auto tx = mempool.Get(txid);
        if (tx) {
            // Serialize transaction to hex
            std::ostringstream ss;
            tx->Serialize(ss);
            std::string data = ss.str();
            std::string txHex = HexStr(std::vector<uint8_t>(data.begin(), data.end()));
            tmpl.transactions.push_back(QString::fromStdString(txHex));
        }
    }

    return tmpl;
}

util::Result<void> EmbeddedNode::SubmitBlock(const QString& hexData)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<void>("Node not running");
    }

    // Decode hex to block
    auto blockData = ParseHex(hexData.toStdString());
    if (blockData.empty()) {
        return util::Error<void>("Invalid hex data");
    }

    // Deserialize block
    CBlock block;
    try {
        std::string str(blockData.begin(), blockData.end());
        std::istringstream stream(str);
        block.Unserialize(stream);
    } catch (const std::exception& e) {
        return util::Error<void>(std::string("Failed to deserialize block: ") + e.what());
    }

    // Submit to node
    std::string error;
    auto blockPtr = std::make_shared<const CBlock>(block);
    if (!m_node->SubmitBlock(blockPtr, error)) {
        return util::Error<void>(error);
    }

    return util::Ok();
}

util::Result<void> EmbeddedNode::StartMining(const QString& address, int threads)
{
    // Prevent mining during IBD - would mine on outdated chain
    if (IsInIBD()) {
        return util::Error<void>("Cannot mine during Initial Block Download. "
                                  "Please wait until synchronization is complete.");
    }

    m_miningAddress = address;
    m_miningThreads = threads;
    m_mining = true;
    m_blocksFound = 0;

    Q_EMIT miningStatusChanged(true, 0.0, 0);

    // Note: Actual mining requires integration with the mining module
    // For now, this just sets the mining flag
    return util::Ok();
}

util::Result<void> EmbeddedNode::StopMining()
{
    m_mining = false;
    m_hashRate = 0.0;

    Q_EMIT miningStatusChanged(false, 0.0, m_blocksFound.load());

    return util::Ok();
}

// =========================================================================
// Raw Transactions
// =========================================================================

util::Result<QJsonObject> EmbeddedNode::GetRawTransaction(const QString& txid, bool verbose)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QJsonObject>("Node not running");
    }

    auto hashOpt = uint256::FromHex(txid.toStdString());
    if (!hashOpt) {
        return util::Error<QJsonObject>("Invalid transaction ID");
    }

    // First try mempool
    auto& mempool = m_node->GetMempool();
    CTransactionRef tx = mempool.Get(*hashOpt);

    // If not in mempool, we would need a transaction index to find it on chain
    // For now, return error if not in mempool
    if (!tx) {
        return util::Error<QJsonObject>("Transaction not found in mempool");
    }

    QJsonObject result;

    if (!verbose) {
        // Return just the hex
        std::ostringstream ss;
        tx->Serialize(ss);
        std::string data = ss.str();
        result["hex"] = QString::fromStdString(HexStr(
            std::vector<uint8_t>(data.begin(), data.end())));
        return result;
    }

    // Verbose output
    result["txid"] = QString::fromStdString(tx->GetHash().ToString());
    result["version"] = tx->nVersion;
    result["locktime"] = static_cast<qint64>(tx->nLockTime);

    QJsonArray vinArray;
    for (const auto& vin : tx->vin) {
        QJsonObject vinObj;
        if (tx->IsCoinBase()) {
            vinObj["coinbase"] = QString::fromStdString(HexStr(vin.scriptSig));
        } else {
            vinObj["txid"] = QString::fromStdString(vin.prevout.hash.ToString());
            vinObj["vout"] = static_cast<int>(vin.prevout.n);
            QJsonObject scriptSigObj;
            scriptSigObj["hex"] = QString::fromStdString(HexStr(vin.scriptSig));
            vinObj["scriptSig"] = scriptSigObj;
        }
        vinObj["sequence"] = static_cast<qint64>(vin.nSequence);
        vinArray.append(vinObj);
    }
    result["vin"] = vinArray;

    QJsonArray voutArray;
    int n = 0;
    for (const auto& vout : tx->vout) {
        QJsonObject voutObj;
        voutObj["value"] = static_cast<double>(vout.nValue) / COIN;
        voutObj["n"] = n++;
        QJsonObject scriptObj;
        scriptObj["hex"] = QString::fromStdString(HexStr(vout.scriptPubKey));
        voutObj["scriptPubKey"] = scriptObj;
        voutArray.append(voutObj);
    }
    result["vout"] = voutArray;

    return result;
}

util::Result<QJsonObject> EmbeddedNode::DecodeRawTransaction(const QString& hexTx)
{
    // Decode hex
    auto txData = ParseHex(hexTx.toStdString());
    if (txData.empty()) {
        return util::Error<QJsonObject>("Invalid hex data");
    }

    // Deserialize transaction
    CMutableTransaction mtx;
    try {
        std::string str(txData.begin(), txData.end());
        std::istringstream stream(str);
        mtx.Unserialize(stream);
    } catch (const std::exception& e) {
        return util::Error<QJsonObject>(std::string("Failed to deserialize transaction: ") + e.what());
    }

    // Construct CTransaction from CMutableTransaction components
    CTransaction tx(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);

    QJsonObject result;
    result["txid"] = QString::fromStdString(tx.GetHash().ToString());
    result["version"] = tx.nVersion;
    result["locktime"] = static_cast<qint64>(tx.nLockTime);

    QJsonArray vinArray;
    for (const auto& vin : tx.vin) {
        QJsonObject vinObj;
        if (tx.IsCoinBase()) {
            vinObj["coinbase"] = QString::fromStdString(HexStr(vin.scriptSig));
        } else {
            vinObj["txid"] = QString::fromStdString(vin.prevout.hash.ToString());
            vinObj["vout"] = static_cast<int>(vin.prevout.n);
            QJsonObject scriptSigObj;
            scriptSigObj["hex"] = QString::fromStdString(HexStr(vin.scriptSig));
            vinObj["scriptSig"] = scriptSigObj;
        }
        vinObj["sequence"] = static_cast<qint64>(vin.nSequence);
        vinArray.append(vinObj);
    }
    result["vin"] = vinArray;

    QJsonArray voutArray;
    int n = 0;
    for (const auto& vout : tx.vout) {
        QJsonObject voutObj;
        voutObj["value"] = static_cast<double>(vout.nValue) / COIN;
        voutObj["n"] = n++;
        QJsonObject scriptObj;
        scriptObj["hex"] = QString::fromStdString(HexStr(vout.scriptPubKey));
        voutObj["scriptPubKey"] = scriptObj;
        voutArray.append(voutObj);
    }
    result["vout"] = voutArray;

    return result;
}

util::Result<QString> EmbeddedNode::SendRawTransaction(const QString& hexTx)
{
    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QString>("Node not running");
    }

    if (IsInIBD()) {
        return util::Error<QString>("Cannot send transactions during Initial Block Download");
    }

    // Decode hex
    auto txData = ParseHex(hexTx.toStdString());
    if (txData.empty()) {
        return util::Error<QString>("Invalid hex data");
    }

    // Deserialize transaction
    CMutableTransaction mtx;
    try {
        std::string str(txData.begin(), txData.end());
        std::istringstream stream(str);
        mtx.Unserialize(stream);
    } catch (const std::exception& e) {
        return util::Error<QString>(std::string("Failed to deserialize transaction: ") + e.what());
    }

    CTransactionRef tx = MakeTransactionRef(std::move(mtx));

    // Accept and relay
    std::string error;
    if (!m_node->AcceptAndRelayTransaction(tx, error)) {
        return util::Error<QString>(error);
    }

    return QString::fromStdString(tx->GetHash().ToString());
}

// =========================================================================
// Utility
// =========================================================================

util::Result<QJsonValue> EmbeddedNode::ExecuteRpc(const QString& method, const QJsonArray& params)
{
    Q_UNUSED(params);

    // Map RPC methods to internal calls
    if (method == "getblockchaininfo") {
        auto result = GetBlockchainInfo();
        if (!result) return util::Error<QJsonValue>(ErrorString(result));
        QJsonObject obj;
        obj["chain"] = result->chain;
        obj["blocks"] = result->blocks;
        obj["headers"] = result->headers;
        obj["bestblockhash"] = result->bestBlockHash;
        obj["verificationprogress"] = result->verificationProgress;
        obj["initialblockdownload"] = result->initialBlockDownload;
        return QJsonValue(obj);
    }

    if (method == "getblockcount") {
        auto result = GetBlockCount();
        if (!result) return util::Error<QJsonValue>(ErrorString(result));
        return QJsonValue(*result);
    }

    if (method == "getbestblockhash") {
        auto result = GetBestBlockHash();
        if (!result) return util::Error<QJsonValue>(ErrorString(result));
        return QJsonValue(*result);
    }

    if (method == "getconnectioncount") {
        auto result = GetConnectionCount();
        if (!result) return util::Error<QJsonValue>(ErrorString(result));
        return QJsonValue(*result);
    }

    return util::Error<QJsonValue>("Unknown or unsupported RPC method: " + method.toStdString());
}

// ============================================================================
// PST (Partially Signed Transaction) Support
// ============================================================================

util::Result<QString> EmbeddedNode::CreateFundedPST(const QJsonArray& outputs, int64_t feeRate) {
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<QString>("Wallet not available");
    }

    // Parse outputs into recipients
    std::vector<wallet::Recipient> recipients;
    for (const auto& outputVal : outputs) {
        QJsonObject outputObj = outputVal.toObject();
        for (auto it = outputObj.begin(); it != outputObj.end(); ++it) {
            auto destOpt = wallet::WalletManager::ParseAddress(it.key().toStdString());
            if (!destOpt) {
                return util::Error<QString>("Invalid address: " + it.key().toStdString());
            }
            wallet::Recipient recipient;
            recipient.destination = *destOpt;
            recipient.amount = static_cast<CAmount>(it.value().toDouble() * COIN);
            recipients.push_back(std::move(recipient));
        }
    }

    // Create PST from wallet
    std::string error;
    auto pstOpt = pst::CreatePSTFromWallet(*m_wallet, recipients, {}, feeRate, &error);
    if (!pstOpt) {
        return util::Error<QString>(error.empty() ? "Failed to create PST" : error);
    }

    return QString::fromStdString(pstOpt->ToBase64());
}

util::Result<QJsonObject> EmbeddedNode::DecodePST(const QString& pstBase64) {
    pst::PSTError err;
    auto pstOpt = pst::PartiallySignedTransaction::FromBase64(pstBase64.toStdString(), &err);
    if (!pstOpt) {
        return util::Error<QJsonObject>(std::string("Failed to decode PST: ") + pst::PSTErrorString(err));
    }

    const auto& p = *pstOpt;

    QJsonObject result;
    result["version"] = static_cast<int>(p.version);

    if (p.tx) {
        QJsonObject txObj;
        // Create CTransaction from CMutableTransaction for hash computation
        CTransactionRef txRef = MakeTransactionRef(*p.tx);
        txObj["txid"] = QString::fromStdString(txRef->GetHash().ToString());
        txObj["version"] = p.tx->nVersion;
        txObj["locktime"] = static_cast<qint64>(p.tx->nLockTime);

        QJsonArray vinArray;
        for (size_t i = 0; i < p.tx->vin.size(); ++i) {
            const auto& vin = p.tx->vin[i];
            QJsonObject vinObj;
            vinObj["txid"] = QString::fromStdString(vin.prevout.hash.ToString());
            vinObj["vout"] = static_cast<int>(vin.prevout.n);
            vinObj["sequence"] = static_cast<qint64>(vin.nSequence);

            // Add PST input info
            if (i < p.inputs.size()) {
                const auto& input = p.inputs[i];
                vinObj["has_utxo"] = input.HasUTXO();
                vinObj["is_finalized"] = input.IsFinalized();
                vinObj["num_partial_sigs"] = static_cast<int>(input.partial_sigs.size());
            }
            vinArray.append(vinObj);
        }
        txObj["vin"] = vinArray;

        QJsonArray voutArray;
        for (size_t i = 0; i < p.tx->vout.size(); ++i) {
            const auto& vout = p.tx->vout[i];
            QJsonObject voutObj;
            voutObj["value"] = static_cast<double>(vout.nValue) / COIN;
            voutObj["n"] = static_cast<int>(i);
            QJsonObject scriptObj;
            scriptObj["hex"] = QString::fromStdString(HexStr(vout.scriptPubKey));
            voutObj["scriptPubKey"] = scriptObj;
            voutArray.append(voutObj);
        }
        txObj["vout"] = voutArray;

        result["tx"] = txObj;
    }

    result["inputs_count"] = static_cast<int>(p.inputs.size());
    result["outputs_count"] = static_cast<int>(p.outputs.size());

    auto fee = p.GetFee();
    if (fee) {
        result["fee"] = static_cast<qint64>(*fee);
    }

    return result;
}

util::Result<INodeInterface::PSTAnalysis> EmbeddedNode::AnalyzePST(const QString& pstBase64) {
    pst::PSTError err;
    auto pstOpt = pst::PartiallySignedTransaction::FromBase64(pstBase64.toStdString(), &err);
    if (!pstOpt) {
        return util::Error<PSTAnalysis>(std::string("Failed to decode PST: ") + pst::PSTErrorString(err));
    }

    pst::PSTAnalysis analysis = pst::AnalyzePST(*pstOpt);

    PSTAnalysis result;
    result.inputsTotal = analysis.inputs_total;
    result.inputsSigned = analysis.inputs_signed;
    result.inputsFinalized = analysis.inputs_finalized;
    result.isComplete = analysis.is_complete;
    result.isSignable = analysis.is_signable;
    result.missingUtxo = analysis.missing_utxo;
    result.missingSigs = analysis.missing_sigs;
    if (analysis.fee) {
        result.fee = *analysis.fee;
    }

    return result;
}

util::Result<QString> EmbeddedNode::SignPST(const QString& pstBase64) {
    pst::PSTError err;
    auto pstOpt = pst::PartiallySignedTransaction::FromBase64(pstBase64.toStdString(), &err);
    if (!pstOpt) {
        return util::Error<QString>(std::string("Failed to decode PST: ") + pst::PSTErrorString(err));
    }

    // Sign with wallet (mutex protected)
    {
        std::lock_guard<std::mutex> lock(m_walletMutex);

        if (!m_wallet || !m_wallet->IsOpen()) {
            return util::Error<QString>("Wallet not available");
        }

        size_t signed_count = pst::SignPSTWithWallet(*pstOpt, *m_wallet);
        if (signed_count == 0) {
            return util::Error<QString>("No inputs could be signed with wallet keys");
        }
    }

    return QString::fromStdString(pstOpt->ToBase64());
}

util::Result<QString> EmbeddedNode::CombinePSTs(const QStringList& psts) {
    std::vector<pst::PartiallySignedTransaction> pstList;
    pstList.reserve(psts.size());

    for (const auto& pstStr : psts) {
        pst::PSTError err;
        auto pstOpt = pst::PartiallySignedTransaction::FromBase64(pstStr.toStdString(), &err);
        if (!pstOpt) {
            return util::Error<QString>(std::string("Failed to decode PST: ") + pst::PSTErrorString(err));
        }
        pstList.push_back(std::move(*pstOpt));
    }

    pst::PSTError err;
    auto combined = pst::CombinePSTs(pstList, &err);
    if (!combined) {
        return util::Error<QString>(std::string("Failed to combine PSTs: ") + pst::PSTErrorString(err));
    }

    return QString::fromStdString(combined->ToBase64());
}

util::Result<QString> EmbeddedNode::FinalizePST(const QString& pstBase64) {
    pst::PSTError err;
    auto pstOpt = pst::PartiallySignedTransaction::FromBase64(pstBase64.toStdString(), &err);
    if (!pstOpt) {
        return util::Error<QString>(std::string("Failed to decode PST: ") + pst::PSTErrorString(err));
    }

    size_t finalized = pst::FinalizePST(*pstOpt);
    if (finalized == 0) {
        return util::Error<QString>("No inputs could be finalized");
    }

    return QString::fromStdString(pstOpt->ToBase64());
}

util::Result<QString> EmbeddedNode::ExtractPSTTransaction(const QString& pstBase64) {
    pst::PSTError err;
    auto pstOpt = pst::PartiallySignedTransaction::FromBase64(pstBase64.toStdString(), &err);
    if (!pstOpt) {
        return util::Error<QString>(std::string("Failed to decode PST: ") + pst::PSTErrorString(err));
    }

    auto txOpt = pst::ExtractTransaction(*pstOpt, &err);
    if (!txOpt) {
        return util::Error<QString>(std::string("Failed to extract transaction: ") + pst::PSTErrorString(err));
    }

    // Serialize to hex
    std::ostringstream ss;
    txOpt->Serialize(ss);
    std::string data = ss.str();

    return QString::fromStdString(HexStr(std::vector<uint8_t>(data.begin(), data.end())));
}

util::Result<QString> EmbeddedNode::ProcessAndSendPST(const QString& pstBase64) {
    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<QString>("Wallet not available");
    }

    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QString>("Node not running");
    }

    if (IsInIBD()) {
        return util::Error<QString>("Cannot send transactions during Initial Block Download");
    }

    pst::PSTError err;
    auto pstOpt = pst::PartiallySignedTransaction::FromBase64(pstBase64.toStdString(), &err);
    if (!pstOpt) {
        return util::Error<QString>(std::string("Failed to decode PST: ") + pst::PSTErrorString(err));
    }

    // Sign if not complete
    if (!pstOpt->IsComplete()) {
        pst::SignPSTWithWallet(*pstOpt, *m_wallet);
    }

    // Process (finalize and extract)
    std::string error;
    auto txOpt = pst::ProcessPST(*pstOpt, &error);
    if (!txOpt) {
        return util::Error<QString>(error.empty() ? "Failed to process PST" : error);
    }

    // Broadcast
    CTransactionRef txRef = MakeTransactionRef(std::move(*txOpt));
    if (!m_node->AcceptAndRelayTransaction(txRef, error)) {
        return util::Error<QString>(error);
    }

    return QString::fromStdString(txRef->GetHash().ToString());
}

// ============================================================================
// Payment Codes (IIP-47)
// ============================================================================

util::Result<INodeInterface::PaymentCodeResult> EmbeddedNode::GetPaymentCode() {
    if (!m_wallet) {
        return util::Error<PaymentCodeResult>("No wallet loaded");
    }

    std::vector<uint8_t> data;
    auto err = m_wallet->GetDatabase()->ReadPaymentCode(data);
    if (err != wallet::WalletError::OK) {
        return util::Error<PaymentCodeResult>("No payment code found");
    }

    wallet::PaymentCode paymentCode;
    if (!paymentCode.Deserialize(data)) {
        return util::Error<PaymentCodeResult>("Failed to deserialize payment code");
    }

    PaymentCodeResult result;
    result.paymentCode = paymentCode.Encode(true);
    result.notificationAddress = paymentCode.GetNotificationAddress(true);
    auto id = paymentCode.GetIdentifier();
    std::ostringstream ss;
    for (auto b : id) ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
    result.identifier = ss.str();

    return result;
}

util::Result<INodeInterface::PaymentCodeResult> EmbeddedNode::CreatePaymentCode() {
    if (!m_wallet) {
        return util::Error<PaymentCodeResult>("No wallet loaded");
    }

    // Check if already exists
    if (m_wallet->GetDatabase()->HasPaymentCode()) {
        return util::Error<PaymentCodeResult>("Payment code already exists");
    }

    // Get master seed
    std::vector<uint8_t> masterSeed;
    auto err = m_wallet->GetDatabase()->ReadHDMasterSeed(masterSeed);
    if (err != wallet::WalletError::OK) {
        return util::Error<PaymentCodeResult>("No HD master seed found");
    }

    // Generate payment code
    wallet::HDMasterKey master;
    master.SetSeed(masterSeed);

    wallet::PaymentCode paymentCode;
    if (!paymentCode.Generate(master)) {
        return util::Error<PaymentCodeResult>("Failed to generate payment code");
    }

    // Store it
    auto serialized = paymentCode.Serialize();
    err = m_wallet->GetDatabase()->WritePaymentCode(serialized);
    if (err != wallet::WalletError::OK) {
        return util::Error<PaymentCodeResult>("Failed to store payment code");
    }

    PaymentCodeResult result;
    result.paymentCode = paymentCode.Encode(true);
    result.notificationAddress = paymentCode.GetNotificationAddress(true);
    auto id = paymentCode.GetIdentifier();
    std::ostringstream ss;
    for (auto b : id) ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
    result.identifier = ss.str();

    return result;
}

util::Result<INodeInterface::DecodedPaymentCode> EmbeddedNode::DecodePaymentCode(const std::string& paymentCode) {
    auto decoded = wallet::PaymentCode::Decode(paymentCode);
    if (!decoded) {
        return util::Error<DecodedPaymentCode>("Invalid payment code");
    }

    bool mainnet = paymentCode.substr(0, 4) == "pay1";

    DecodedPaymentCode result;
    result.valid = true;
    result.version = decoded->GetVersion();
    result.features = decoded->GetFeatures();
    result.notificationAddress = decoded->GetNotificationAddress(mainnet);
    auto id = decoded->GetIdentifier();
    std::ostringstream ss;
    for (auto b : id) ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
    result.identifier = ss.str();

    return result;
}

util::Result<std::vector<INodeInterface::PaymentCodeNotification>> EmbeddedNode::ListPaymentCodeNotifications() {
    if (!m_wallet) {
        return util::Error<std::vector<PaymentCodeNotification>>("No wallet loaded");
    }

    std::vector<PaymentCodeNotification> notifications;
    auto identifiers = m_wallet->GetDatabase()->GetNotificationIdentifiers();

    // Stored data layout (identifier is the key, not in value):
    // 0-31: sharedSecret (32 bytes)
    // 32-63: chainCode (32 bytes)
    // 64-71: lastUsedIndex (8 bytes)
    // 72-79: timestamp (8 bytes)
    // Total: 80 bytes

    bool mainnet = (m_config.network == NetworkType::MAINNET);

    for (const auto& identifier : identifiers) {
        std::vector<uint8_t> data;
        if (m_wallet->GetDatabase()->ReadNotification(identifier, data) != wallet::WalletError::OK) {
            continue;
        }

        if (data.size() < 80) continue;  // Min size: 32 + 32 + 8 + 8

        PaymentCodeNotification notif;
        std::ostringstream ss;
        for (auto b : identifier) ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
        notif.identifier = ss.str();

        // Extract sharedSecret (bytes 0-31)
        crypto::SharedSecretBytes sharedSecret;
        std::memcpy(sharedSecret.data(), data.data(), 32);

        // Extract chainCode (bytes 32-63)
        std::array<uint8_t, 32> chainCode;
        std::memcpy(chainCode.data(), data.data() + 32, 32);

        // Extract lastUsedIndex (bytes 64-71)
        std::memcpy(&notif.lastIndex, data.data() + 64, 8);

        // Extract timestamp (bytes 72-79)
        std::memcpy(&notif.timestamp, data.data() + 72, 8);

        // Derive next address using lastUsedIndex + 1
        notif.nextAddress = wallet::PaymentCode::DerivePaymentAddress(
            sharedSecret, chainCode, notif.lastIndex + 1, mainnet);

        notifications.push_back(notif);
    }

    return notifications;
}

util::Result<QString> EmbeddedNode::SendPaymentCodeNotification(const QString& recipientCode,
                                                                  const QString& label)
{
    Q_UNUSED(label);

    if (!m_wallet) {
        return util::Error<QString>("Wallet not available");
    }

    if (!m_node || !m_node->IsRunning()) {
        return util::Error<QString>("Node not running");
    }

    // Decode and validate recipient's payment code
    auto recipientOpt = wallet::PaymentCode::Decode(recipientCode.toStdString());
    if (!recipientOpt) {
        return util::Error<QString>("Invalid payment code");
    }

    // Get our payment code
    auto ourCodeResult = GetPaymentCode();
    if (!ourCodeResult) {
        return util::Error<QString>("You must generate a payment code first");
    }

    // Decode our payment code for the transaction
    auto senderOpt = wallet::PaymentCode::Decode(ourCodeResult->paymentCode);
    if (!senderOpt) {
        return util::Error<QString>("Failed to decode our payment code");
    }

    // Get current chain height
    int currentHeight = m_node->GetStats().chainHeight;

    // Find a suitable UTXO (need enough for fee, ~1000 satoshis minimum)
    auto utxos = m_wallet->ListUnspent(currentHeight, 1, 9999999);

    wallet::UTXOInfo selectedUtxo;
    bool found = false;
    for (const auto& utxo : utxos) {
        // Need at least 2000 satoshis (fee + dust threshold)
        if (utxo.amount >= 2000 && utxo.spendable) {
            selectedUtxo = utxo;
            found = true;
            break;
        }
    }

    if (!found) {
        return util::Error<QString>("Insufficient funds for notification transaction (need at least 0.2 INT)");
    }

    // Parse the UTXO address to get scriptPubKey
    auto destOpt = wallet::WalletManager::ParseAddress(selectedUtxo.address);
    if (!destOpt) {
        return util::Error<QString>("Failed to parse UTXO address");
    }

    // Build CTxOut for the funding UTXO
    CScript fundingScript = wallet::GetScriptForDestination(*destOpt);
    CTxOut fundingTxOut;
    fundingTxOut.nValue = selectedUtxo.amount;
    fundingTxOut.scriptPubKey = std::vector<uint8_t>(fundingScript.begin(), fundingScript.end());

    // Get key for signing
    wallet::CKeyID keyId;
    if (std::holds_alternative<wallet::CKeyID>(*destOpt)) {
        keyId = std::get<wallet::CKeyID>(*destOpt);
    } else {
        return util::Error<QString>("Unsupported address type for payment code notification");
    }

    auto keyOpt = m_wallet->GetKey(keyId);
    if (!keyOpt) {
        return util::Error<QString>("Private key not found for UTXO");
    }

    // Get change address
    auto changeAddr = m_wallet->GetNewChangeAddress();
    if (changeAddr.empty()) {
        return util::Error<QString>("Failed to generate change address");
    }

    // Create the notification transaction
    crypto::SharedSecretBytes sharedSecret;
    auto txOpt = wallet::CreateNotificationTransaction(
        *recipientOpt,
        *senderOpt,
        selectedUtxo.outpoint,
        fundingTxOut,
        *keyOpt,
        changeAddr,
        sharedSecret
    );

    if (!txOpt) {
        return util::Error<QString>("Failed to create notification transaction");
    }

    // Convert to mutable transaction for signing
    CMutableTransaction mtx(*txOpt);

    // Sign the transaction
    std::string signError;
    if (!m_wallet->SignTransaction(mtx, signError)) {
        return util::Error<QString>("Failed to sign: " + signError);
    }

    // Create final transaction
    CTransactionRef signedTx = MakeTransactionRef(std::move(mtx));
    QString txid = QString::fromStdString(signedTx->GetHash().ToString());

    // Broadcast the transaction
    std::string broadcastError;
    if (!m_node->AcceptAndRelayTransaction(signedTx, broadcastError)) {
        return util::Error<QString>("Failed to broadcast: " + broadcastError);
    }

    // Add transaction to wallet
    m_wallet->AddTransaction(signedTx, uint256(), -1, currentHeight);

    return txid;
}

// ============================================================================
// Wallet Management
// ============================================================================

std::vector<std::string> EmbeddedNode::listWallets()
{
    std::vector<std::string> result;

    // Return currently loaded wallets
    for (const auto& [name, wallet] : m_wallets) {
        if (wallet && wallet->IsOpen()) {
            result.push_back(name);
        }
    }

    return result;
}

std::vector<std::string> EmbeddedNode::listWalletDir()
{
    std::vector<std::string> result;

    if (!m_node) return result;

    // Get wallets directory
    std::filesystem::path walletsDir = m_config.dataDir.toStdString();
    walletsDir /= "wallets";

    if (!std::filesystem::exists(walletsDir)) {
        return result;
    }

    // Scan for wallet directories
    try {
        for (const auto& entry : std::filesystem::directory_iterator(walletsDir)) {
            if (entry.is_directory()) {
                // Check if this looks like a wallet (has LevelDB files)
                std::filesystem::path walletPath = entry.path();
                if (std::filesystem::exists(walletPath / "CURRENT") ||
                    std::filesystem::exists(walletPath / "MANIFEST-000001")) {
                    result.push_back(entry.path().filename().string());
                }
            }
        }
    } catch (const std::exception&) {
        // Directory iteration failed
    }

    return result;
}

bool EmbeddedNode::createWallet(const std::string& name, const std::string& passphrase,
                                 const CreateWalletOptions& options, std::string& error)
{
    if (!m_node) {
        error = "Node not running";
        return false;
    }

    // Validate wallet name
    if (name.empty()) {
        error = "Wallet name cannot be empty";
        return false;
    }

    // Check for invalid characters in name
    for (char c : name) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            error = "Wallet name contains invalid characters";
            return false;
        }
    }

    // Check if wallet already loaded
    if (m_wallets.find(name) != m_wallets.end()) {
        error = "Wallet already loaded";
        return false;
    }

    // Determine wallet path
    std::filesystem::path walletPath = m_config.dataDir.toStdString();
    walletPath /= "wallets";
    walletPath /= name;

    // Check if wallet already exists on disk
    if (std::filesystem::exists(walletPath)) {
        error = "Wallet already exists";
        return false;
    }

    // Create wallets directory if needed
    std::filesystem::create_directories(walletPath.parent_path());

    // Create new wallet
    auto walletPtr = std::make_unique<wallet::WalletManager>();

    std::string mnemonic;
    auto err = walletPtr->Create(walletPath.string(), mnemonic);
    if (err != wallet::WalletError::OK) {
        error = wallet::WalletErrorString(err);
        return false;
    }

    // Encrypt if passphrase provided
    if (!passphrase.empty()) {
        err = walletPtr->Encrypt(passphrase);
        if (err != wallet::WalletError::OK) {
            error = std::string("Failed to encrypt wallet: ") + wallet::WalletErrorString(err);
            walletPtr->Close();
            // Clean up partial wallet
            std::filesystem::remove_all(walletPath);
            return false;
        }
    }

    // Add to loaded wallets
    m_wallets[name] = std::move(walletPtr);

    // Make newly created wallet active if no wallet is currently active
    if (!m_wallet) {
        m_wallet = m_wallets[name].get();
        m_activeWalletName = name;

        // Update wallet context
        if (m_walletContext) {
            m_walletContext->manager = m_wallet;
        }
    }

    Q_EMIT logMessage(0, tr("Wallet '%1' created successfully.")
        .arg(QString::fromStdString(name)));
    Q_EMIT walletCreated(QString::fromStdString(mnemonic));

    return true;
}

bool EmbeddedNode::loadWallet(const std::string& name, std::string& error)
{
    if (!m_node) {
        error = "Node not running";
        return false;
    }

    // Check if already loaded
    if (m_wallets.find(name) != m_wallets.end()) {
        error = "Wallet already loaded";
        return false;
    }

    // Determine wallet path
    std::filesystem::path walletPath = m_config.dataDir.toStdString();
    walletPath /= "wallets";
    walletPath /= name;

    // Check if wallet exists
    if (!std::filesystem::exists(walletPath)) {
        error = "Wallet not found";
        return false;
    }

    // Open wallet
    auto walletPtr = std::make_unique<wallet::WalletManager>();
    auto err = walletPtr->Open(walletPath.string());
    if (err != wallet::WalletError::OK) {
        error = wallet::WalletErrorString(err);
        return false;
    }

    // Set up wallet callbacks
    walletPtr->SetBalanceChangedCallback([this](const wallet::Balance& balance) {
        WalletBalance wb;
        wb.confirmed = balance.confirmed;
        wb.unconfirmed = balance.unconfirmed;
        wb.immature = balance.immature;
        wb.total = balance.total;
        Q_EMIT balanceChanged(wb);
    });

    walletPtr->SetTransactionCallback([this](const wallet::TransactionInfo& info) {
        WalletTransaction tx;
        tx.txid = QString::fromStdString(info.txid.ToString());
        tx.time = info.time;
        tx.amount = info.amount;
        tx.fee = info.fee;
        tx.confirmations = info.confirmations;
        tx.address = QString::fromStdString(info.address);
        tx.label = QString::fromStdString(info.label);
        tx.category = QString::fromStdString(info.category);
        Q_EMIT transactionReceived(tx);
    });

    // Add to loaded wallets
    m_wallets[name] = std::move(walletPtr);

    // If no active wallet, make this one active
    if (!m_wallet) {
        m_wallet = m_wallets[name].get();
        m_activeWalletName = name;

        if (m_walletContext) {
            m_walletContext->manager = m_wallet;
        }
    }

    Q_EMIT logMessage(0, tr("Wallet '%1' loaded successfully.")
        .arg(QString::fromStdString(name)));

    return true;
}

bool EmbeddedNode::unloadWallet(const std::string& name, std::string& error)
{
    if (!m_node) {
        error = "Node not running";
        return false;
    }

    // Find wallet
    auto it = m_wallets.find(name);
    if (it == m_wallets.end()) {
        error = "Wallet not loaded";
        return false;
    }

    // Close wallet
    if (it->second) {
        it->second->Close();
    }

    // Remove from map
    m_wallets.erase(it);

    // If this was the active wallet, switch to another or clear
    if (m_activeWalletName == name) {
        m_wallet = nullptr;
        m_activeWalletName.clear();

        // Try to activate another wallet
        if (!m_wallets.empty()) {
            auto& [newName, newWallet] = *m_wallets.begin();
            m_wallet = newWallet.get();
            m_activeWalletName = newName;
        }

        // Update wallet context
        if (m_walletContext) {
            m_walletContext->manager = m_wallet;
        }
    }

    Q_EMIT logMessage(0, tr("Wallet '%1' unloaded.")
        .arg(QString::fromStdString(name)));

    return true;
}

bool EmbeddedNode::backupWallet(const std::string& destination)
{
    if (!m_wallet) {
        return false;
    }

    // Lock wallet to ensure consistent state during backup
    m_wallet->Lock();

    // Get source wallet path
    std::filesystem::path srcPath = m_config.dataDir.toStdString();
    srcPath /= "wallet.dat";

    // Validate destination path (prevent path traversal)
    std::filesystem::path destPath(destination);
    try {
        destPath = std::filesystem::weakly_canonical(destPath);
    } catch (const std::exception&) {
        return false;
    }

    // Don't allow overwriting the source
    if (std::filesystem::equivalent(srcPath, destPath)) {
        return false;
    }

    // Copy wallet file
    try {
        std::filesystem::copy_file(srcPath, destPath,
            std::filesystem::copy_options::overwrite_existing);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool EmbeddedNode::EncryptWallet(const std::string& passphrase)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return false;
    }

    auto err = m_wallet->Encrypt(passphrase);
    return err == wallet::WalletError::OK;
}

bool EmbeddedNode::LockWallet()
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return false;
    }

    m_wallet->Lock();
    return true;
}

bool EmbeddedNode::UnlockWallet(const std::string& passphrase, int timeout)
{
    {
        std::lock_guard<std::mutex> lock(m_walletMutex);

        if (!m_wallet || !m_wallet->IsOpen()) {
            return false;
        }

        auto err = m_wallet->Unlock(passphrase);
        if (err != wallet::WalletError::OK) {
            return false;
        }
    }

    // If timeout specified, schedule re-lock with QPointer for safety
    if (timeout > 0) {
        QPointer<EmbeddedNode> safeThis = this;
        QTimer::singleShot(timeout * 1000, this, [safeThis]() {
            if (!safeThis) return;
            std::lock_guard<std::mutex> lock(safeThis->m_walletMutex);
            if (safeThis->m_wallet && safeThis->m_wallet->IsOpen()) {
                safeThis->m_wallet->Lock();
            }
        });
    }

    return true;
}

bool EmbeddedNode::ChangePassphrase(const std::string& oldPassphrase,
                                     const std::string& newPassphrase)
{
    std::lock_guard<std::mutex> lock(m_walletMutex);

    if (!m_wallet || !m_wallet->IsOpen()) {
        return false;
    }

    auto err = m_wallet->ChangePassphrase(oldPassphrase, newPassphrase);
    return err == wallet::WalletError::OK;
}

bool EmbeddedNode::IsWalletEncrypted() const
{
    if (!m_wallet) {
        return false;
    }

    auto state = m_wallet->GetState();
    return state == wallet::WalletState::LOCKED ||
           state == wallet::WalletState::UNLOCKED;
}

bool EmbeddedNode::IsWalletLocked() const
{
    if (!m_wallet) {
        return false;
    }

    return m_wallet->IsLocked();
}

// ============================================================================
// Lightning Network Operations
// ============================================================================

bool EmbeddedNode::HasLightning() const
{
    if (!m_node) {
        return false;
    }
    auto* ln = m_node->GetLightningNode();
    return ln && ln->IsRunning();
}

util::Result<INodeInterface::LightningInfo> EmbeddedNode::GetLightningInfo()
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<LightningInfo>("Lightning not available");
    }

    if (!ln->IsRunning()) {
        return util::Error<LightningInfo>("Lightning node not running");
    }

    auto stats = ln->GetStats();
    auto peers = ln->ListPeers();
    auto channels = ln->ListChannels();

    LightningInfo info;
    info.nodeId = QString::fromStdString(HexStr(ln->GetNodePubKey().GetVch()));
    info.alias = QString::fromStdString(ln->GetAlias());
    info.numPeers = static_cast<int>(peers.size());
    info.numActiveChannels = static_cast<int>(stats.num_active_channels);
    info.numPendingChannels = static_cast<int>(stats.num_pending_channels);
    info.numInactiveChannels = static_cast<int>(stats.num_inactive_channels);
    info.totalCapacity = stats.total_capacity;
    info.localBalance = stats.local_balance;
    info.remoteBalance = stats.remote_balance;
    info.syncedToChain = ln->IsSyncedToChain();
    info.chainHeight = stats.chain_height;

    return info;
}

util::Result<void> EmbeddedNode::ConnectLightningPeer(const QString& nodeId, const QString& address)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<void>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<void>("Lightning node not running");
    }

    // Parse node ID (public key)
    std::vector<uint8_t> pubkeyBytes = ParseHex(nodeId.toStdString());
    if (pubkeyBytes.size() != wallet::CPubKey::SIZE) {
        return util::Error<void>("Invalid node ID format");
    }

    wallet::CPubKey pubkey(pubkeyBytes);
    if (!pubkey.IsValid()) {
        return util::Error<void>("Invalid node public key");
    }

    if (!ln->ConnectPeer(pubkey, address.toStdString())) {
        return util::Error<void>("Failed to connect to peer");
    }

    return {};
}

util::Result<void> EmbeddedNode::DisconnectLightningPeer(const QString& nodeId)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<void>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<void>("Lightning node not running");
    }

    // Parse node ID
    std::vector<uint8_t> pubkeyBytes = ParseHex(nodeId.toStdString());
    if (pubkeyBytes.size() != wallet::CPubKey::SIZE) {
        return util::Error<void>("Invalid node ID format");
    }

    wallet::CPubKey pubkey(pubkeyBytes);

    ln->DisconnectPeer(pubkey);
    return {};
}

util::Result<std::vector<INodeInterface::LightningPeer>> EmbeddedNode::ListLightningPeers()
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<std::vector<LightningPeer>>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<std::vector<LightningPeer>>("Lightning node not running");
    }

    auto peers = ln->ListPeers();
    std::vector<LightningPeer> result;
    result.reserve(peers.size());

    for (const auto& peer : peers) {
        LightningPeer p;
        p.nodeId = QString::fromStdString(HexStr(peer.node_id.GetVch()));
        p.address = QString::fromStdString(peer.address);
        p.inbound = peer.inbound;
        p.numChannels = static_cast<int>(peer.channels.size());
        result.push_back(std::move(p));
    }

    return result;
}

util::Result<QString> EmbeddedNode::OpenLightningChannel(const QString& nodeId,
                                                          int64_t localFunding,
                                                          int64_t pushAmount,
                                                          bool isPrivate)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<QString>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<QString>("Lightning node not running");
    }

    // Parse node ID
    std::vector<uint8_t> pubkeyBytes = ParseHex(nodeId.toStdString());
    if (pubkeyBytes.size() != wallet::CPubKey::SIZE) {
        return util::Error<QString>("Invalid node ID format");
    }

    wallet::CPubKey pubkey(pubkeyBytes);

    lightning::OpenChannelRequest request;
    request.node_id = pubkey;
    request.funding_amount = localFunding;
    request.push_amount = pushAmount;
    request.private_channel = isPrivate;

    auto result = ln->OpenChannel(request);
    if (!result.success) {
        return util::Error<QString>(result.error);
    }

    return QString::fromStdString(result.channel_id.ToString());
}

util::Result<QString> EmbeddedNode::CloseLightningChannel(const QString& channelId, bool force)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<QString>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<QString>("Lightning node not running");
    }

    // Parse channel ID from hex string
    uint256 idHash;
    idHash.SetHex(channelId.toStdString());
    lightning::ChannelId chanId(idHash);

    lightning::CloseChannelRequest request;
    request.channel_id = chanId;
    request.force = force;

    auto result = ln->CloseChannel(request);
    if (!result.success) {
        return util::Error<QString>(result.error);
    }

    return QString::fromStdString(result.closing_txid.ToString());
}

util::Result<std::vector<INodeInterface::LightningChannel>> EmbeddedNode::ListLightningChannels(bool activeOnly)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<std::vector<LightningChannel>>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<std::vector<LightningChannel>>("Lightning node not running");
    }

    // Get channels from the Lightning node
    // Note: ListChannels returns router::ChannelInfo which has limited fields
    auto channels = ln->ListChannels();
    std::vector<LightningChannel> result;

    for (const auto& chan : channels) {
        LightningChannel c;
        c.channelId = QString::fromStdString(chan.short_channel_id.ToString());

        // Determine remote node (the one that isn't us)
        const auto& ourPubkey = ln->GetNodePubKey();
        if (chan.node1 == ourPubkey) {
            c.remoteNodeId = QString::fromStdString(HexStr(chan.node2.GetVch()));
        } else {
            c.remoteNodeId = QString::fromStdString(HexStr(chan.node1.GetVch()));
        }

        c.capacity = chan.capacity_mint;

        // For balance, use stats which have aggregated local/remote balance
        // Individual channel balance requires ChannelId not available from ChannelInfo
        auto stats = ln->GetStats();
        // Estimate per-channel balance (not accurate but shows something)
        if (stats.num_active_channels > 0) {
            c.localBalance = stats.local_balance / static_cast<int64_t>(stats.num_active_channels);
            c.remoteBalance = stats.remote_balance / static_cast<int64_t>(stats.num_active_channels);
        }

        // Active channels are from ListChannels (NORMAL state)
        c.state = "NORMAL";
        c.isActive = true;

        // If activeOnly, skip non-active channels (but ListChannels only returns NORMAL ones)
        if (activeOnly && !c.isActive) {
            continue;
        }

        result.push_back(std::move(c));
    }

    // Also add pending channels if not filtering for active only
    if (!activeOnly) {
        auto pendingChannels = ln->ListPendingChannels();
        for (const auto& chan : pendingChannels) {
            LightningChannel c;
            c.channelId = QString::fromStdString(chan.short_channel_id.ToString());

            const auto& ourPubkey = ln->GetNodePubKey();
            if (chan.node1 == ourPubkey) {
                c.remoteNodeId = QString::fromStdString(HexStr(chan.node2.GetVch()));
            } else {
                c.remoteNodeId = QString::fromStdString(HexStr(chan.node1.GetVch()));
            }

            c.capacity = chan.capacity_mint;
            c.state = "PENDING";
            c.isActive = false;
            result.push_back(std::move(c));
        }
    }

    return result;
}

util::Result<std::pair<QString, QString>> EmbeddedNode::CreateLightningInvoice(
    int64_t amount,
    const QString& description,
    int expirySecs)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<std::pair<QString, QString>>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<std::pair<QString, QString>>("Lightning node not running");
    }

    auto [invoice, paymentHash] = ln->CreateInvoice(amount, description.toStdString(), expirySecs);

    return std::make_pair(
        QString::fromStdString(invoice),
        QString::fromStdString(paymentHash.ToString())
    );
}

util::Result<INodeInterface::LightningInvoice> EmbeddedNode::DecodeLightningInvoice(const QString& paymentRequest)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<LightningInvoice>("Lightning not available");
    }

    auto invoiceOpt = ln->DecodeInvoice(paymentRequest.toStdString());
    if (!invoiceOpt) {
        return util::Error<LightningInvoice>("Failed to decode invoice");
    }

    const auto& inv = *invoiceOpt;

    LightningInvoice result;
    result.paymentRequest = paymentRequest;
    result.paymentHash = QString::fromStdString(inv.GetPaymentHash().ToString());
    // GetAmountMint returns optional<CAmount>, convert to base units
    auto amountOpt = inv.GetAmountMint();
    result.amount = amountOpt ? (*amountOpt / 1000) : 0;  // Convert from milli-INT to base
    result.description = QString::fromStdString(inv.GetDescription());
    result.creationTime = static_cast<int64_t>(inv.GetTimestamp());
    result.expiryTime = static_cast<int64_t>(inv.GetExpiryTime());
    result.state = inv.IsExpired() ? "EXPIRED" : "OPEN";
    result.isKeysend = false;

    return result;
}

util::Result<INodeInterface::LightningPayment> EmbeddedNode::PayLightningInvoice(
    const QString& paymentRequest,
    std::optional<int64_t> amount)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<LightningPayment>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<LightningPayment>("Lightning node not running");
    }

    std::optional<CAmount> amountOpt;
    if (amount) {
        amountOpt = *amount;
    }

    auto payResult = ln->SendPayment(paymentRequest.toStdString(), amountOpt);

    LightningPayment result;
    result.paymentHash = QString::fromStdString(payResult.payment_hash.ToString());
    result.preimage = QString::fromStdString(payResult.preimage.ToString());
    result.amount = payResult.amount_mint;
    result.fee = payResult.fee_mint;
    result.creationTime = payResult.creation_time;
    result.completionTime = payResult.completion_time;
    result.paymentRequest = paymentRequest;

    switch (payResult.status) {
        case lightning::PaymentStatus::PENDING:
            result.status = "PENDING";
            break;
        case lightning::PaymentStatus::SUCCEEDED:
            result.status = "SUCCEEDED";
            break;
        case lightning::PaymentStatus::FAILED:
            result.status = "FAILED";
            result.failureReason = QString::fromStdString(payResult.failure_reason);
            break;
    }

    if (payResult.status == lightning::PaymentStatus::FAILED) {
        return util::Error<LightningPayment>(result.failureReason.toStdString());
    }

    return result;
}

util::Result<INodeInterface::LightningPayment> EmbeddedNode::SendLightningKeysend(const QString& nodeId, int64_t amount)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<LightningPayment>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<LightningPayment>("Lightning node not running");
    }

    // Parse destination node ID
    std::vector<uint8_t> pubkeyBytes = ParseHex(nodeId.toStdString());
    if (pubkeyBytes.size() != wallet::CPubKey::SIZE) {
        return util::Error<LightningPayment>("Invalid node ID format");
    }

    wallet::CPubKey pubkey(pubkeyBytes);

    auto payResult = ln->SendKeysend(pubkey, amount);

    LightningPayment result;
    result.paymentHash = QString::fromStdString(payResult.payment_hash.ToString());
    result.preimage = QString::fromStdString(payResult.preimage.ToString());
    result.amount = payResult.amount_mint;
    result.fee = payResult.fee_mint;
    result.creationTime = payResult.creation_time;
    result.completionTime = payResult.completion_time;
    result.destination = nodeId;

    switch (payResult.status) {
        case lightning::PaymentStatus::PENDING:
            result.status = "PENDING";
            break;
        case lightning::PaymentStatus::SUCCEEDED:
            result.status = "SUCCEEDED";
            break;
        case lightning::PaymentStatus::FAILED:
            result.status = "FAILED";
            result.failureReason = QString::fromStdString(payResult.failure_reason);
            break;
    }

    if (payResult.status == lightning::PaymentStatus::FAILED) {
        return util::Error<LightningPayment>(result.failureReason.toStdString());
    }

    return result;
}

util::Result<std::vector<INodeInterface::LightningInvoice>> EmbeddedNode::ListLightningInvoices(bool pendingOnly)
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<std::vector<LightningInvoice>>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<std::vector<LightningInvoice>>("Lightning node not running");
    }

    auto invoices = ln->ListInvoices(pendingOnly);
    std::vector<LightningInvoice> result;
    result.reserve(invoices.size());

    for (const auto& inv : invoices) {
        LightningInvoice i;
        i.paymentHash = QString::fromStdString(inv.payment_hash.ToString());
        if (inv.preimage) {
            i.preimage = QString::fromStdString(inv.preimage->ToString());
        }
        i.amount = inv.amount_mint;
        i.description = QString::fromStdString(inv.description);
        i.creationTime = inv.created_time;
        i.expiryTime = inv.created_time + inv.expiry;
        i.settleTime = inv.settled_time;

        switch (inv.status) {
            case lightning::InvoiceData::Status::UNPAID:
                i.state = "OPEN";
                break;
            case lightning::InvoiceData::Status::PAID:
                i.state = "SETTLED";
                i.amountPaid = inv.amount_mint;
                break;
            case lightning::InvoiceData::Status::EXPIRED:
                i.state = "EXPIRED";
                break;
            case lightning::InvoiceData::Status::CANCELLED:
                i.state = "CANCELLED";
                break;
        }

        result.push_back(std::move(i));
    }

    return result;
}

util::Result<std::vector<INodeInterface::LightningPayment>> EmbeddedNode::ListLightningPayments()
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<std::vector<LightningPayment>>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<std::vector<LightningPayment>>("Lightning node not running");
    }

    auto payments = ln->ListPayments();
    std::vector<LightningPayment> result;
    result.reserve(payments.size());

    for (const auto& pay : payments) {
        LightningPayment p;
        p.paymentHash = QString::fromStdString(pay.payment_hash.ToString());
        if (!pay.preimage.IsNull()) {
            p.preimage = QString::fromStdString(pay.preimage.ToString());
        }
        p.amount = pay.amount_mint;
        p.fee = pay.fee_mint;
        p.creationTime = pay.creation_time;
        p.completionTime = pay.completion_time;
        p.failureReason = QString::fromStdString(pay.failure_reason);

        if (!pay.path.empty()) {
            p.destination = QString::fromStdString(HexStr(pay.path.back().GetVch()));
        }

        switch (pay.status) {
            case lightning::PaymentStatus::PENDING:
                p.status = "PENDING";
                break;
            case lightning::PaymentStatus::SUCCEEDED:
                p.status = "SUCCEEDED";
                break;
            case lightning::PaymentStatus::FAILED:
                p.status = "FAILED";
                break;
        }

        result.push_back(std::move(p));
    }

    return result;
}

util::Result<std::pair<int64_t, int64_t>> EmbeddedNode::GetLightningBalance()
{
    auto* ln = m_node ? m_node->GetLightningNode() : nullptr;
    if (!ln) {
        return util::Error<std::pair<int64_t, int64_t>>("Lightning not available");
    }
    if (!ln->IsRunning()) {
        return util::Error<std::pair<int64_t, int64_t>>("Lightning node not running");
    }

    auto stats = ln->GetStats();
    return std::make_pair(stats.local_balance, stats.remote_balance);
}

} // namespace gui
