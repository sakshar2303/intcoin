// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/remotenodeinterface.h>
#include <qt/rpcclient.h>

#include <primitives/block.h>
#include <sync/syncman.h>
#include <util/logging.h>
#include <util/serialize.h>
#include <util/strencodings.h>
#include <wallet/walletmanager.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

namespace gui {

RemoteNodeInterface::RemoteNodeInterface(const std::string& host, uint16_t port,
                                          const std::string& user, const std::string& password,
                                          QObject* parent)
    : QObject(parent)
    , m_rpcClient(new RpcClient(this))
    , m_pollTimer(new QTimer(this))
    , m_host(host)
    , m_port(port)
    , m_user(user)
    , m_password(password)
{
    m_rpcClient->SetConnection(QString::fromStdString(host), port,
                                QString::fromStdString(user),
                                QString::fromStdString(password));

    connect(m_rpcClient, &RpcClient::connectionStateChanged,
            this, &RemoteNodeInterface::onRpcConnectionStateChanged);
    connect(m_rpcClient, &RpcClient::connectionError,
            this, &RemoteNodeInterface::onRpcConnectionError);
    connect(m_pollTimer, &QTimer::timeout,
            this, &RemoteNodeInterface::onPollTimer);

    LOG_INFO(logging::Category::NET,
        logging::FormatLogMessage("RemoteNodeInterface created: %s:%d",
            host.c_str(), port));
}

RemoteNodeInterface::~RemoteNodeInterface()
{
    stopPolling();
    LOG_DEBUG(logging::Category::NET, "RemoteNodeInterface destroyed");
}

void RemoteNodeInterface::Connect()
{
    m_state = ConnectionState::CONNECTING;
    if (m_connectionCallback) {
        m_connectionCallback(m_state);
    }

    m_rpcClient->TestConnection();
}

void RemoteNodeInterface::Disconnect()
{
    stopPolling();
    m_state = ConnectionState::DISCONNECTED;
    if (m_connectionCallback) {
        m_connectionCallback(m_state);
    }
    Q_EMIT disconnected();
}

ConnectionState RemoteNodeInterface::GetConnectionState() const
{
    return m_state;
}

std::string RemoteNodeInterface::GetConnectionError() const
{
    return m_lastError;
}

void RemoteNodeInterface::onRpcConnectionStateChanged(RpcConnectionState rpcState)
{
    switch (rpcState) {
        case RpcConnectionState::CONNECTED:
            m_state = ConnectionState::CONNECTED;
            startPolling();
            Q_EMIT connected();
            break;
        case RpcConnectionState::CONNECTING:
            m_state = ConnectionState::CONNECTING;
            break;
        case RpcConnectionState::AUTH_FAILED:
        case RpcConnectionState::ERROR:
            m_state = ConnectionState::ERROR;
            stopPolling();
            break;
        case RpcConnectionState::DISCONNECTED:
            m_state = ConnectionState::DISCONNECTED;
            stopPolling();
            Q_EMIT disconnected();
            break;
    }

    if (m_connectionCallback) {
        m_connectionCallback(m_state);
    }
    Q_EMIT connectionStateChanged(m_state);
}

void RemoteNodeInterface::onRpcConnectionError(const QString& error)
{
    m_lastError = error.toStdString();
    Q_EMIT connectionError(error);
}

void RemoteNodeInterface::startPolling()
{
    m_pollTimer->start(2000);  // Poll every 2 seconds
}

void RemoteNodeInterface::stopPolling()
{
    m_pollTimer->stop();
}

void RemoteNodeInterface::onPollTimer()
{
    // Check for new blocks
    auto info = GetBlockchainInfo();
    if (info.blocks > m_lastBlockHeight) {
        if (m_blockCallback && m_lastBlockHeight >= 0) {
            m_blockCallback(info.blocks, info.bestBlockHash);
        }
        m_lastBlockHeight = info.blocks;
    }
}

BlockchainInfo RemoteNodeInterface::GetBlockchainInfo()
{
    BlockchainInfo info;

    auto response = m_rpcClient->Execute("getblockchaininfo");
    if (!response.success) return info;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    info.chain = obj["chain"].toString().toStdString();
    info.blocks = obj["blocks"].toInt();
    info.headers = obj["headers"].toInt();
    info.bestBlockHash.SetHex(obj["bestblockhash"].toString().toStdString());
    info.bestBlockTime = obj["time"].toInteger();
    info.verificationProgress = obj["verificationprogress"].toDouble();
    info.initialBlockDownload = obj["initialblockdownload"].toBool();

    return info;
}

int32_t RemoteNodeInterface::GetBlockCount()
{
    auto response = m_rpcClient->Execute("getblockcount");
    if (!response.success) return 0;
    return response.result.toInt();
}

uint256 RemoteNodeInterface::GetBestBlockHash()
{
    auto response = m_rpcClient->Execute("getbestblockhash");
    if (!response.success) return uint256();

    uint256 hash;
    hash.SetHex(response.result.toStdString());
    return hash;
}

uint256 RemoteNodeInterface::GetBlockHash(int32_t height)
{
    auto response = m_rpcClient->Execute("getblockhash",
        {QString::number(height)});
    if (!response.success) return uint256();

    uint256 hash;
    hash.SetHex(response.result.toStdString());
    return hash;
}

bool RemoteNodeInterface::GetBlock(const uint256& hash, CBlock& block)
{
    // Request block in raw hex format (verbosity=0)
    auto response = m_rpcClient->Execute("getblock",
        {QString::fromStdString(hash.ToString()), "0"});
    if (!response.success) {
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("GetBlock RPC failed for %s: %s",
                hash.ToString().c_str(), response.error.toStdString().c_str()));
        return false;
    }

    // Parse hex string (may be quoted in JSON response)
    std::string hex = response.result.toStdString();
    if (hex.size() >= 2 && hex.front() == '"' && hex.back() == '"') {
        hex = hex.substr(1, hex.size() - 2);
    }

    // Decode hex to bytes
    std::vector<uint8_t> blockData = util::ParseHex(hex);
    if (blockData.empty()) {
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("GetBlock: Failed to decode hex for %s",
                hash.ToString().c_str()));
        return false;
    }

    // Deserialize block
    try {
        DataStream ss(blockData);
        ss >> block;
        return true;
    } catch (const std::exception& e) {
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("GetBlock: Deserialization failed for %s: %s",
                hash.ToString().c_str(), e.what()));
        return false;
    }
}

bool RemoteNodeInterface::GetBlockByHeight(int32_t height, CBlock& block)
{
    uint256 hash = GetBlockHash(height);
    if (hash.IsNull()) return false;
    return GetBlock(hash, block);
}

blocksync::SyncProgress RemoteNodeInterface::GetSyncProgress()
{
    blocksync::SyncProgress progress;

    auto info = GetBlockchainInfo();
    progress.headerHeight = info.headers;
    progress.blockHeight = info.blocks;
    progress.targetHeight = info.headers;
    progress.progress = info.verificationProgress;

    if (info.initialBlockDownload) {
        progress.state = blocksync::SyncState::BLOCKS_DOWNLOAD;
    } else if (info.verificationProgress >= 0.9999) {
        progress.state = blocksync::SyncState::COMPLETE;
    } else {
        progress.state = blocksync::SyncState::HEADERS_DOWNLOAD;
    }

    return progress;
}

NetworkInfo RemoteNodeInterface::GetNetworkInfo()
{
    NetworkInfo info;

    auto response = m_rpcClient->Execute("getnetworkinfo");
    if (!response.success) return info;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    info.version = obj["version"].toInt();
    info.subversion = obj["subversion"].toString().toStdString();
    info.protocolVersion = obj["protocolversion"].toInt();
    info.connections = obj["connections"].toInt();
    info.connectionsIn = obj["connections_in"].toInt();
    info.connectionsOut = obj["connections_out"].toInt();
    info.networkActive = obj["networkactive"].toBool(true);
    info.relayFee = obj["relayfee"].toDouble();

    return info;
}

std::vector<PeerInfo> RemoteNodeInterface::GetPeerInfo()
{
    std::vector<PeerInfo> peers;

    auto response = m_rpcClient->Execute("getpeerinfo");
    if (!response.success) return peers;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();

        PeerInfo info;
        info.id = obj["id"].toInteger();
        info.addr = obj["addr"].toString().toStdString();
        info.addrLocal = obj["addrlocal"].toString().toStdString();
        info.version = obj["version"].toInt();
        info.subver = obj["subver"].toString().toStdString();
        info.inbound = obj["inbound"].toBool();
        info.startingHeight = obj["startingheight"].toInt();
        info.syncedHeaders = obj["synced_headers"].toInt();
        info.syncedBlocks = obj["synced_blocks"].toInt();
        info.lastSend = obj["lastsend"].toInteger();
        info.lastRecv = obj["lastrecv"].toInteger();
        info.bytesSent = obj["bytessent"].toInteger();
        info.bytesRecv = obj["bytesrecv"].toInteger();
        info.connTime = obj["conntime"].toInteger();
        info.pingTime = obj["pingtime"].toDouble();
        info.network = obj["network"].toString().toStdString();

        peers.push_back(info);
    }

    return peers;
}

bool RemoteNodeInterface::DisconnectPeer(int64_t peerId)
{
    auto response = m_rpcClient->Execute("disconnectnode",
        {"", QString::number(peerId)});
    return response.success;
}

bool RemoteNodeInterface::BanPeer(const std::string& address, int64_t banTimeSeconds)
{
    auto response = m_rpcClient->Execute("setban",
        {QString::fromStdString(address), "add",
         QString::number(banTimeSeconds)});
    return response.success;
}

bool RemoteNodeInterface::UnbanPeer(const std::string& address)
{
    auto response = m_rpcClient->Execute("setban",
        {QString::fromStdString(address), "remove"});
    return response.success;
}

std::vector<std::pair<std::string, int64_t>> RemoteNodeInterface::GetBannedPeers()
{
    std::vector<std::pair<std::string, int64_t>> banned;

    auto response = m_rpcClient->Execute("listbanned");
    if (!response.success) return banned;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();
        std::string address = obj["address"].toString().toStdString();
        int64_t banUntil = obj["ban_until"].toInteger();
        banned.emplace_back(address, banUntil);
    }

    return banned;
}

MempoolInfo RemoteNodeInterface::GetMempoolInfo()
{
    MempoolInfo info;

    auto response = m_rpcClient->Execute("getmempoolinfo");
    if (!response.success) return info;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    info.size = obj["size"].toInteger();
    info.bytes = obj["bytes"].toInteger();
    info.usage = obj["usage"].toInteger();
    info.maxMempool = obj["maxmempool"].toInteger();
    info.mempoolMinFee = obj["mempoolminfee"].toDouble();

    return info;
}

std::vector<uint256> RemoteNodeInterface::GetRawMempool()
{
    std::vector<uint256> txids;

    auto response = m_rpcClient->Execute("getrawmempool");
    if (!response.success) return txids;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        uint256 txid;
        txid.SetHex(value.toString().toStdString());
        txids.push_back(txid);
    }

    return txids;
}

MiningInfo RemoteNodeInterface::GetMiningInfo()
{
    MiningInfo info;

    auto response = m_rpcClient->Execute("getmininginfo");
    if (!response.success) return info;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    info.difficulty = obj["difficulty"].toDouble();
    info.networkHashrate = obj["networkhashps"].toDouble();

    // Check mining status
    auto statusResponse = m_rpcClient->Execute("getminingstatus");
    if (statusResponse.success) {
        QJsonDocument statusDoc = QJsonDocument::fromJson(statusResponse.result.toUtf8());
        QJsonObject statusObj = statusDoc.object();
        info.mining = statusObj["mining"].toBool();
        info.threads = statusObj["threads"].toInt();
        info.hashrate = statusObj["hashrate"].toDouble();
        info.blocksFound = statusObj["blocks"].toInt();
    }

    return info;
}

bool RemoteNodeInterface::StartMining(int threads, const std::string& address)
{
    auto response = m_rpcClient->Execute("startmining",
        {QString::number(threads), QString::fromStdString(address)});
    return response.success;
}

bool RemoteNodeInterface::StopMining()
{
    auto response = m_rpcClient->Execute("stopmining");
    return response.success;
}

bool RemoteNodeInterface::HasWallet()
{
    auto response = m_rpcClient->Execute("getwalletinfo");
    m_hasWallet = response.success;
    return m_hasWallet;
}

WalletBalance RemoteNodeInterface::GetWalletBalance()
{
    WalletBalance balance;

    auto response = m_rpcClient->Execute("getbalance");
    if (response.success) {
        balance.confirmed = static_cast<int64_t>(response.result.toDouble() * 10000);
    }

    auto unconfirmedResponse = m_rpcClient->Execute("getunconfirmedbalance");
    if (unconfirmedResponse.success) {
        balance.unconfirmed = static_cast<int64_t>(unconfirmedResponse.result.toDouble() * 10000);
    }

    balance.total = balance.confirmed + balance.unconfirmed;

    return balance;
}

wallet::WalletState RemoteNodeInterface::GetWalletState()
{
    auto response = m_rpcClient->Execute("getwalletinfo");
    if (!response.success) return wallet::WalletState::UNINITIALIZED;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    bool encrypted = obj.contains("unlocked_until");
    if (!encrypted) {
        return wallet::WalletState::UNENCRYPTED;
    }

    int64_t unlockedUntil = obj["unlocked_until"].toInteger();
    if (unlockedUntil == 0) {
        return wallet::WalletState::LOCKED;
    }

    return wallet::WalletState::UNLOCKED;
}

bool RemoteNodeInterface::EncryptWallet(const std::string& passphrase)
{
    auto response = m_rpcClient->Execute("encryptwallet",
        {QString::fromStdString(passphrase)});
    return response.success;
}

bool RemoteNodeInterface::UnlockWallet(const std::string& passphrase, int64_t timeoutSeconds)
{
    auto response = m_rpcClient->Execute("walletpassphrase",
        {QString::fromStdString(passphrase),
         QString::number(timeoutSeconds > 0 ? timeoutSeconds : 3600)});
    return response.success;
}

bool RemoteNodeInterface::LockWallet()
{
    auto response = m_rpcClient->Execute("walletlock");
    return response.success;
}

bool RemoteNodeInterface::ChangePassphrase(const std::string& oldPass, const std::string& newPass)
{
    auto response = m_rpcClient->Execute("walletpassphrasechange",
        {QString::fromStdString(oldPass), QString::fromStdString(newPass)});
    return response.success;
}

std::string RemoteNodeInterface::GetNewAddress(const std::string& label)
{
    QStringList params;
    if (!label.empty()) {
        params << QString::fromStdString(label);
    }

    auto response = m_rpcClient->Execute("getnewaddress", params);
    if (!response.success) return "";
    return response.result.toStdString();
}

std::vector<wallet::AddressInfo> RemoteNodeInterface::ListAddresses()
{
    std::vector<wallet::AddressInfo> addresses;

    auto response = m_rpcClient->Execute("listaddresses");
    if (!response.success) return addresses;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();

        wallet::AddressInfo info;
        info.address = obj["address"].toString().toStdString();
        info.label = obj["label"].toString().toStdString();
        info.purpose = obj["purpose"].toString().toStdString();
        info.ismine = obj["ismine"].toBool(true);
        info.iswatchonly = obj["iswatchonly"].toBool();

        addresses.push_back(info);
    }

    return addresses;
}

std::vector<wallet::WalletTransaction> RemoteNodeInterface::ListTransactions(int count, int skip)
{
    std::vector<wallet::WalletTransaction> transactions;

    auto response = m_rpcClient->Execute("listtransactions",
        {"*", QString::number(count), QString::number(skip)});
    if (!response.success) return transactions;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();

        wallet::WalletTransaction tx;
        tx.txid.SetHex(obj["txid"].toString().toStdString());
        tx.amount = static_cast<int64_t>(obj["amount"].toDouble() * 10000);
        tx.confirmations = obj["confirmations"].toInt();
        tx.time = obj["time"].toInteger();
        tx.address = obj["address"].toString().toStdString();
        tx.label = obj["label"].toString().toStdString();

        std::string category = obj["category"].toString().toStdString();
        if (category == "send") {
            tx.type = wallet::TxType::SEND;
        } else if (category == "receive") {
            tx.type = wallet::TxType::RECEIVE;
        } else if (category == "generate" || category == "immature") {
            tx.type = wallet::TxType::COINBASE;
        }

        transactions.push_back(tx);
    }

    return transactions;
}

std::string RemoteNodeInterface::SendToAddress(const std::string& address, int64_t amount,
                                                const std::string& comment)
{
    double amountDbl = static_cast<double>(amount) / 10000.0;

    QStringList params;
    params << QString::fromStdString(address);
    params << QString::number(amountDbl, 'f', 4);
    if (!comment.empty()) {
        params << QString::fromStdString(comment);
    }

    auto response = m_rpcClient->Execute("sendtoaddress", params);
    if (!response.success) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("SendToAddress RPC failed: %s",
                response.error.toStdString().c_str()));
        return "";
    }

    return response.result.toStdString();
}

std::string RemoteNodeInterface::SignMessage(const std::string& address, const std::string& message)
{
    auto response = m_rpcClient->Execute("signmessage",
        {QString::fromStdString(address), QString::fromStdString(message)});
    if (!response.success) return "";
    return response.result.toStdString();
}

bool RemoteNodeInterface::VerifyMessage(const std::string& address, const std::string& signature,
                                         const std::string& message)
{
    auto response = m_rpcClient->Execute("verifymessage",
        {QString::fromStdString(address),
         QString::fromStdString(signature),
         QString::fromStdString(message)});
    return response.success && response.result == "true";
}

int64_t RemoteNodeInterface::RescanBlockchain(int32_t startHeight, int32_t stopHeight)
{
    QStringList params;
    params << QString::number(startHeight);
    if (stopHeight >= 0) {
        params << QString::number(stopHeight);
    }

    auto response = m_rpcClient->Execute("rescanblockchain", params);
    if (!response.success) return 0;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    return obj["stop_height"].toInt() - obj["start_height"].toInt();
}

bool RemoteNodeInterface::BackupWallet(const std::string& destination)
{
    auto response = m_rpcClient->Execute("backupwallet",
        {QString::fromStdString(destination)});
    return response.success;
}

std::string RemoteNodeInterface::GetRawTransactionHex(const uint256& txid)
{
    // Request raw transaction in hex format (verbosity=0)
    auto response = m_rpcClient->Execute("getrawtransaction",
        {QString::fromStdString(txid.ToString()), "false"});

    if (!response.success) {
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("GetRawTransactionHex RPC failed for %s: %s",
                txid.ToString().c_str(), response.error.toStdString().c_str()));
        return "";
    }

    // Response is the hex string (may be quoted in JSON)
    QString hex = response.result;
    if (hex.startsWith('"') && hex.endsWith('"')) {
        hex = hex.mid(1, hex.length() - 2);
    }
    return hex.toStdString();
}

std::string RemoteNodeInterface::ExecuteRpc(const std::string& method,
                                             const std::vector<std::string>& params)
{
    QStringList qParams;
    for (const auto& param : params) {
        qParams << QString::fromStdString(param);
    }

    auto response = m_rpcClient->Execute(QString::fromStdString(method), qParams);
    if (response.success) {
        return response.result.toStdString();
    }

    return "{\"error\": \"" + response.error.toStdString() + "\"}";
}

// === Lightning Network ===

bool RemoteNodeInterface::IsLightningEnabled()
{
    auto response = m_rpcClient->Execute("ln_getinfo");
    return response.success;
}

LightningInfo RemoteNodeInterface::GetLightningInfo()
{
    LightningInfo info;

    auto response = m_rpcClient->Execute("ln_getinfo");
    if (!response.success) return info;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    info.enabled = true;
    info.synced = obj["synced"].toBool();
    info.nodeId = obj["node_id"].toString().toStdString();
    info.alias = obj["alias"].toString().toStdString();
    info.numPeers = obj["num_peers"].toInt();
    info.numActiveChannels = obj["num_active_channels"].toInt();
    info.numPendingChannels = obj["num_pending_channels"].toInt();
    info.localBalance = static_cast<int64_t>(obj["local_balance"].toDouble());
    info.remoteBalance = static_cast<int64_t>(obj["remote_balance"].toDouble());
    info.totalCapacity = static_cast<int64_t>(obj["total_capacity"].toDouble());

    return info;
}

std::vector<LightningPeer> RemoteNodeInterface::GetLightningPeers()
{
    std::vector<LightningPeer> peers;

    auto response = m_rpcClient->Execute("ln_listpeers");
    if (!response.success) return peers;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();
        LightningPeer peer;
        peer.nodeId = obj["node_id"].toString().toStdString();
        peer.alias = obj["alias"].toString().toStdString();
        peer.address = obj["address"].toString().toStdString();
        peer.connected = obj["connected"].toBool();
        peer.numChannels = obj["num_channels"].toInt();
        peers.push_back(peer);
    }

    return peers;
}

bool RemoteNodeInterface::ConnectLightningPeer(const std::string& nodeId, const std::string& address)
{
    QString target = QString::fromStdString(nodeId + "@" + address);
    auto response = m_rpcClient->Execute("ln_connect", {target});
    return response.success;
}

bool RemoteNodeInterface::DisconnectLightningPeer(const std::string& nodeId)
{
    auto response = m_rpcClient->Execute("ln_disconnect",
        {QString::fromStdString(nodeId)});
    return response.success;
}

std::vector<LightningChannel> RemoteNodeInterface::GetLightningChannels()
{
    std::vector<LightningChannel> channels;

    auto response = m_rpcClient->Execute("ln_listchannels");
    if (!response.success) return channels;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();
        LightningChannel channel;
        channel.channelId = obj["channel_id"].toString().toStdString();
        channel.shortChannelId = obj["short_channel_id"].toString().toStdString();
        channel.remotePubKey = obj["remote_pubkey"].toString().toStdString();
        channel.remoteAlias = obj["remote_alias"].toString().toStdString();
        channel.capacity = static_cast<int64_t>(obj["capacity"].toDouble());
        channel.localBalance = static_cast<int64_t>(obj["local_balance"].toDouble());
        channel.remoteBalance = static_cast<int64_t>(obj["remote_balance"].toDouble());
        channel.state = ChannelState::OPEN;
        channel.isPublic = obj["public"].toBool(true);
        channel.isActive = obj["active"].toBool();
        channel.confirmations = obj["confirmations"].toInt();
        channels.push_back(channel);
    }

    return channels;
}

std::vector<LightningChannel> RemoteNodeInterface::GetPendingLightningChannels()
{
    std::vector<LightningChannel> channels;

    auto response = m_rpcClient->Execute("ln_pendingchannels");
    if (!response.success) return channels;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();
        LightningChannel channel;
        channel.channelId = obj["channel_id"].toString().toStdString();
        channel.remotePubKey = obj["remote_pubkey"].toString().toStdString();
        channel.remoteAlias = obj["remote_alias"].toString().toStdString();
        channel.capacity = static_cast<int64_t>(obj["capacity"].toDouble());
        channel.localBalance = static_cast<int64_t>(obj["local_balance"].toDouble());
        channel.remoteBalance = static_cast<int64_t>(obj["remote_balance"].toDouble());
        channel.state = ChannelState::PENDING_OPEN;
        channel.confirmations = obj["confirmations"].toInt();
        channels.push_back(channel);
    }

    return channels;
}

std::string RemoteNodeInterface::OpenLightningChannel(const std::string& nodeId, int64_t amount,
                                                        int64_t pushAmount, bool isPrivate)
{
    QStringList params;
    params << QString::fromStdString(nodeId);
    params << QString::number(amount);
    params << QString::number(pushAmount);
    params << (isPrivate ? "true" : "false");

    auto response = m_rpcClient->Execute("ln_openchannel", params);
    if (!response.success) {
        throw std::runtime_error(response.error.toStdString());
    }

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();
    return obj["channel_id"].toString().toStdString();
}

std::string RemoteNodeInterface::CloseLightningChannel(const std::string& channelId, bool force)
{
    auto response = m_rpcClient->Execute("ln_closechannel",
        {QString::fromStdString(channelId), force ? "true" : "false"});

    if (!response.success) {
        throw std::runtime_error(response.error.toStdString());
    }

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();
    return obj["closing_txid"].toString().toStdString();
}

LightningInvoice RemoteNodeInterface::CreateLightningInvoice(int64_t amount,
                                                               const std::string& description,
                                                               uint32_t expirySecs)
{
    QStringList params;
    params << QString::number(amount);
    params << QString::fromStdString(description);
    params << QString::number(expirySecs);

    auto response = m_rpcClient->Execute("ln_createinvoice", params);
    if (!response.success) {
        throw std::runtime_error(response.error.toStdString());
    }

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    LightningInvoice invoice;
    invoice.paymentHash = obj["payment_hash"].toString().toStdString();
    invoice.paymentRequest = obj["payment_request"].toString().toStdString();
    invoice.amount = amount;
    invoice.description = description;
    invoice.createdAt = obj["created_at"].toInteger();
    invoice.expiresAt = obj["expires_at"].toInteger();
    invoice.state = InvoiceState::UNPAID;

    return invoice;
}

std::optional<LightningInvoice> RemoteNodeInterface::DecodeLightningInvoice(const std::string& paymentRequest)
{
    auto response = m_rpcClient->Execute("ln_decodeinvoice",
        {QString::fromStdString(paymentRequest)});

    if (!response.success) {
        return std::nullopt;
    }

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    LightningInvoice invoice;
    invoice.paymentHash = obj["payment_hash"].toString().toStdString();
    invoice.paymentRequest = paymentRequest;
    invoice.amount = static_cast<int64_t>(obj["amount"].toDouble());
    invoice.description = obj["description"].toString().toStdString();
    invoice.createdAt = obj["created_at"].toInteger();
    invoice.expiresAt = obj["expiry"].toInteger();
    invoice.state = InvoiceState::UNPAID;

    return invoice;
}

LightningPayment RemoteNodeInterface::PayLightningInvoice(const std::string& paymentRequest,
                                                            int64_t amount, uint32_t timeoutSecs)
{
    QStringList params;
    params << QString::fromStdString(paymentRequest);
    params << QString::number(amount);
    params << QString::number(timeoutSecs);

    auto response = m_rpcClient->Execute("ln_sendpayment", params);

    LightningPayment payment;
    if (!response.success) {
        payment.state = PaymentState::FAILED;
        payment.failureReason = response.error.toStdString();
        return payment;
    }

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    payment.paymentHash = obj["payment_hash"].toString().toStdString();
    payment.paymentPreimage = obj["payment_preimage"].toString().toStdString();
    payment.amount = static_cast<int64_t>(obj["amount"].toDouble());
    payment.fee = static_cast<int64_t>(obj["fee"].toDouble());
    payment.state = PaymentState::SUCCEEDED;

    return payment;
}

LightningPayment RemoteNodeInterface::SendKeysend(const std::string& destination,
                                                    int64_t amount, uint32_t timeoutSecs)
{
    QStringList params;
    params << QString::fromStdString(destination);
    params << QString::number(amount);
    params << QString::number(timeoutSecs);

    auto response = m_rpcClient->Execute("ln_keysend", params);

    LightningPayment payment;
    if (!response.success) {
        payment.state = PaymentState::FAILED;
        payment.failureReason = response.error.toStdString();
        return payment;
    }

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonObject obj = doc.object();

    payment.paymentHash = obj["payment_hash"].toString().toStdString();
    payment.paymentPreimage = obj["payment_preimage"].toString().toStdString();
    payment.amount = static_cast<int64_t>(obj["amount"].toDouble());
    payment.fee = static_cast<int64_t>(obj["fee"].toDouble());
    payment.state = PaymentState::SUCCEEDED;
    payment.destination = destination;

    return payment;
}

std::vector<LightningInvoice> RemoteNodeInterface::GetLightningInvoices(bool pendingOnly)
{
    std::vector<LightningInvoice> invoices;

    auto response = m_rpcClient->Execute("ln_listinvoices",
        {pendingOnly ? "true" : "false"});
    if (!response.success) return invoices;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();
        LightningInvoice invoice;
        invoice.paymentHash = obj["payment_hash"].toString().toStdString();
        invoice.paymentRequest = obj["payment_request"].toString().toStdString();
        invoice.amount = static_cast<int64_t>(obj["amount"].toDouble());
        invoice.description = obj["description"].toString().toStdString();
        invoice.createdAt = obj["created_at"].toInteger();
        invoice.expiresAt = obj["expires_at"].toInteger();

        QString state = obj["state"].toString();
        if (state == "paid") invoice.state = InvoiceState::PAID;
        else if (state == "expired") invoice.state = InvoiceState::EXPIRED;
        else if (state == "cancelled") invoice.state = InvoiceState::CANCELLED;
        else invoice.state = InvoiceState::UNPAID;

        invoice.amountPaid = static_cast<int64_t>(obj["amount_paid"].toDouble());
        invoices.push_back(invoice);
    }

    return invoices;
}

std::vector<LightningPayment> RemoteNodeInterface::GetLightningPayments(bool includeIncomplete)
{
    std::vector<LightningPayment> payments;

    auto response = m_rpcClient->Execute("ln_listpayments",
        {includeIncomplete ? "true" : "false"});
    if (!response.success) return payments;

    QJsonDocument doc = QJsonDocument::fromJson(response.result.toUtf8());
    QJsonArray array = doc.array();

    for (const QJsonValue& value : array) {
        QJsonObject obj = value.toObject();
        LightningPayment payment;
        payment.paymentHash = obj["payment_hash"].toString().toStdString();
        payment.paymentPreimage = obj["payment_preimage"].toString().toStdString();
        payment.amount = static_cast<int64_t>(obj["amount"].toDouble());
        payment.fee = static_cast<int64_t>(obj["fee"].toDouble());
        payment.destination = obj["destination"].toString().toStdString();
        payment.description = obj["description"].toString().toStdString();
        payment.createdAt = obj["created_at"].toInteger();
        payment.settledAt = obj["settled_at"].toInteger();

        QString state = obj["state"].toString();
        if (state == "succeeded") payment.state = PaymentState::SUCCEEDED;
        else if (state == "failed") payment.state = PaymentState::FAILED;
        else payment.state = PaymentState::PENDING;

        payment.failureReason = obj["failure_reason"].toString().toStdString();
        payments.push_back(payment);
    }

    return payments;
}

bool RemoteNodeInterface::CancelLightningInvoice(const std::string& paymentHash)
{
    auto response = m_rpcClient->Execute("ln_cancelinvoice",
        {QString::fromStdString(paymentHash)});
    return response.success;
}

void RemoteNodeInterface::SetBlockCallback(BlockCallback callback)
{
    m_blockCallback = std::move(callback);
}

void RemoteNodeInterface::SetTxCallback(TxCallback callback)
{
    m_txCallback = std::move(callback);
}

void RemoteNodeInterface::SetConnectionCallback(ConnectionCallback callback)
{
    m_connectionCallback = std::move(callback);
}

// Factory function
std::unique_ptr<INodeInterface> CreateRemoteNodeInterface(
    const std::string& host, uint16_t port,
    const std::string& user, const std::string& password)
{
    return std::make_unique<RemoteNodeInterface>(host, port, user, password);
}

} // namespace gui
