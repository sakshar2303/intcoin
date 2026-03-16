// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/embeddednode.h>

#include <node/node.h>
#include <net/params.h>
#include <sync/ibd.h>
#include <wallet/walletmanager.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QThread>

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
    m_shutdownRequested = true;

    if (m_updateTimer) {
        m_updateTimer->stop();
    }

    // Close wallet first
    if (m_wallet) {
        m_wallet->Close();
        m_wallet.reset();
    }

    if (m_node) {
        m_node->Stop();
        m_node->Shutdown();
    }

    if (m_nodeThread.joinable()) {
        m_nodeThread.join();
    }

    m_node.reset();

    m_initialized = false;

    Q_EMIT connectionStateChanged(false);
    Q_EMIT logMessage(0, "Embedded node shut down");
}

void EmbeddedNode::NodeThread()
{
    if (InitializeNode()) {
        m_initialized = true;

        // Start update timer (will be processed in main thread via Qt event loop)
        QMetaObject::invokeMethod(m_updateTimer, "start", Qt::QueuedConnection,
                                   Q_ARG(int, 1000));

        Q_EMIT connectionStateChanged(true);
        Q_EMIT logMessage(0, "Embedded node started");

        // Wait for shutdown
        while (!m_shutdownRequested.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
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

    // Register callbacks
    m_node->RegisterBlockConnected([this](const CBlock& block, int height) {
        QString hash = QString::fromStdString(block.GetHash().ToString());
        Q_EMIT blockConnected(height, hash);

        // Notify wallet of new block
        if (m_wallet) {
            m_wallet->BlockConnected(height, block.GetHash());
        }
    });

    // Initialize wallet if enabled
    if (m_config.walletEnabled) {
        m_initProgress = 0.85;
        Q_EMIT initProgress(0.85, tr("Loading wallet..."));

        m_wallet = std::make_unique<wallet::WalletManager>();

        // Determine wallet path
        std::filesystem::path walletPath = nodeConfig.datadir / "wallet";
        if (!m_config.walletFile.isEmpty()) {
            walletPath = std::filesystem::path(m_config.walletFile.toStdString());
        }

        // Try to open existing wallet, or create new one
        auto err = m_wallet->Open(walletPath.string());
        if (err != wallet::WalletError::OK) {
            // Create new wallet
            std::string mnemonic;
            err = m_wallet->Create(walletPath.string(), mnemonic);
            if (err == wallet::WalletError::OK) {
                Q_EMIT logMessage(0, tr("New wallet created. Backup your mnemonic: %1")
                    .arg(QString::fromStdString(mnemonic)));
            } else {
                Q_EMIT logMessage(1, tr("Failed to create wallet: %1")
                    .arg(QString::fromStdString(wallet::WalletErrorString(err))));
                m_wallet.reset();
            }
        }

        // Set up wallet callbacks
        if (m_wallet) {
            m_wallet->SetBalanceChangedCallback([this](const wallet::Balance& balance) {
                WalletBalance wb;
                wb.confirmed = balance.confirmed;
                wb.unconfirmed = balance.unconfirmed;
                wb.immature = balance.immature;
                wb.total = balance.total;
                Q_EMIT balanceChanged(wb);
            });

            m_wallet->SetTransactionCallback([this](const wallet::TransactionInfo& info) {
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
        }
    }

    m_initProgress = 1.0;
    Q_EMIT initProgress(1.0, tr("Ready"));

    return true;
}

void EmbeddedNode::OnUpdateTimer()
{
    if (!m_initialized.load() || !m_node) return;

    PollUpdates();
}

void EmbeddedNode::PollUpdates()
{
    if (!m_node || !m_node->IsRunning()) return;

    auto stats = m_node->GetStats();

    // Check IBD state
    bool currentInIBD = blocksync::IsInitialBlockDownload();
    if (currentInIBD != m_lastInIBD) {
        m_lastInIBD = currentInIBD;
        Q_EMIT ibdStateChanged(currentInIBD);
    }

    // Check for new blocks
    if (stats.chainHeight != m_lastBlockHeight) {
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

    // Check wallet balance changes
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
    Q_UNUSED(hash);
    Q_UNUSED(verbosity);
    return util::Error<QJsonObject>("Not implemented - use RPC client mode");
}

util::Result<QJsonObject> EmbeddedNode::GetBlockHeader(const QString& hash)
{
    Q_UNUSED(hash);
    return util::Error<QJsonObject>("Not implemented - use RPC client mode");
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
    return util::Error<std::vector<PeerInfo>>("Not implemented - use RPC client mode");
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
    Q_UNUSED(address);
    return util::Error<void>("Not implemented");
}

util::Result<void> EmbeddedNode::DisconnectNode(const QString& address)
{
    Q_UNUSED(address);
    return util::Error<void>("Not implemented");
}

util::Result<void> EmbeddedNode::SetBan(const QString& subnet, bool add, int banTime)
{
    Q_UNUSED(subnet);
    Q_UNUSED(add);
    Q_UNUSED(banTime);
    return util::Error<void>("Not implemented");
}

std::vector<BanInfo> EmbeddedNode::GetBanList()
{
    // TODO: Implement when ban list is exposed through node interface
    return {};
}

bool EmbeddedNode::ValidateAddress(const std::string& address)
{
    if (!m_node || !m_node->IsRunning()) {
        return false;
    }
    // Basic validation - check address prefix and length
    // Full validation would require the address validation module
    if (address.empty() || address.length() < 10) {
        return false;
    }
    // INT addresses start with "int1q" for mainnet
    return address.substr(0, 5) == "int1q";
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
    return util::Error<QStringList>("Not implemented - use RPC client mode");
}

// =========================================================================
// Wallet
// =========================================================================

bool EmbeddedNode::HasWallet() const
{
    return m_wallet && m_wallet->IsOpen();
}

util::Result<WalletBalance> EmbeddedNode::GetBalance()
{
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

util::Result<std::vector<UnspentOutput>> EmbeddedNode::ListUnspent(int minConf, int maxConf)
{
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
    if (!m_wallet || !m_wallet->IsOpen()) {
        return util::Error<QString>("Wallet not available");
    }

    if (IsInIBD()) {
        return util::Error<QString>("Cannot send during Initial Block Download");
    }

    int currentHeight = m_node ? m_node->GetStats().chainHeight : 0;
    auto result = m_wallet->SendToAddress(
        address.toStdString(),
        amount,
        comment.toStdString(),
        false,  // subtractFee
        currentHeight);

    if (!result.success) {
        return util::Error<QString>(result.error);
    }

    // Broadcast transaction to network
    if (m_node && result.tx) {
        std::string broadcastError;
        if (!m_node->AcceptAndRelayTransaction(result.tx, broadcastError)) {
            // Transaction was created but broadcast failed
            // Still return success since tx is in wallet, but log the error
            qWarning() << "Transaction broadcast failed:" << QString::fromStdString(broadcastError);
        }
    }

    return QString::fromStdString(result.txid.ToString());
}

util::Result<QString> EmbeddedNode::SignMessage(const QString& address, const QString& message)
{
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
    Q_UNUSED(nblocks);
    return 0.0;
}

util::Result<BlockTemplate> EmbeddedNode::GetBlockTemplate()
{
    return util::Error<BlockTemplate>("Not implemented - use standalone miner");
}

util::Result<void> EmbeddedNode::SubmitBlock(const QString& hexData)
{
    Q_UNUSED(hexData);
    return util::Error<void>("Not implemented - use standalone miner");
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
    Q_UNUSED(txid);
    Q_UNUSED(verbose);
    return util::Error<QJsonObject>("Not implemented - use RPC client mode");
}

util::Result<QJsonObject> EmbeddedNode::DecodeRawTransaction(const QString& hexTx)
{
    Q_UNUSED(hexTx);
    return util::Error<QJsonObject>("Not implemented - use RPC client mode");
}

util::Result<QString> EmbeddedNode::SendRawTransaction(const QString& hexTx)
{
    Q_UNUSED(hexTx);
    return util::Error<QString>("Not implemented - use RPC client mode");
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

util::Result<QString> EmbeddedNode::CreateFundedPST(const QJsonArray& /*outputs*/, int64_t /*feeRate*/) {
    // TODO: Implement PST creation
    return util::Error<QString>("PST support not yet implemented in embedded node");
}

util::Result<QJsonObject> EmbeddedNode::DecodePST(const QString& /*pstBase64*/) {
    // TODO: Implement PST decoding
    return util::Error<QJsonObject>("PST support not yet implemented in embedded node");
}

util::Result<INodeInterface::PSTAnalysis> EmbeddedNode::AnalyzePST(const QString& /*pstBase64*/) {
    // TODO: Implement PST analysis
    return util::Error<INodeInterface::PSTAnalysis>("PST support not yet implemented in embedded node");
}

util::Result<QString> EmbeddedNode::SignPST(const QString& /*pstBase64*/) {
    // TODO: Implement PST signing
    return util::Error<QString>("PST support not yet implemented in embedded node");
}

util::Result<QString> EmbeddedNode::CombinePSTs(const QStringList& /*psts*/) {
    // TODO: Implement PST combining
    return util::Error<QString>("PST support not yet implemented in embedded node");
}

util::Result<QString> EmbeddedNode::FinalizePST(const QString& /*pstBase64*/) {
    // TODO: Implement PST finalization
    return util::Error<QString>("PST support not yet implemented in embedded node");
}

util::Result<QString> EmbeddedNode::ExtractPSTTransaction(const QString& /*pstBase64*/) {
    // TODO: Implement PST extraction
    return util::Error<QString>("PST support not yet implemented in embedded node");
}

util::Result<QString> EmbeddedNode::ProcessAndSendPST(const QString& /*pstBase64*/) {
    // TODO: Implement PST process and send
    return util::Error<QString>("PST support not yet implemented in embedded node");
}

} // namespace gui
