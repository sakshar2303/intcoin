// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/localnodeinterface.h>

#include <node/node.h>
#include <mempool/mempool.h>
#include <net/connman.h>
#include <net/banman.h>
#include <primitives/block.h>
#include <rpc/server.h>
#include <storage/chainstate.h>
#include <sync/syncman.h>
#include <util/logging.h>
#include <version.h>
#include <wallet/walletmanager.h>
#include <wallet/walletdb.h>

#include <pow/difficulty.h>
#include <util/serialize.h>
#include <util/strencodings.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <filesystem>

namespace gui {

LocalNodeInterface::LocalNodeInterface(node::Node* node)
    : m_node(node)
{
    LOG_DEBUG(logging::Category::WALLET, "LocalNodeInterface created");
}

LocalNodeInterface::~LocalNodeInterface()
{
    LOG_DEBUG(logging::Category::WALLET, "LocalNodeInterface destroyed");
}

ConnectionState LocalNodeInterface::GetConnectionState() const
{
    if (!m_node) return ConnectionState::ERROR;
    return m_node->IsRunning() ? ConnectionState::CONNECTED : ConnectionState::DISCONNECTED;
}

std::string LocalNodeInterface::GetConnectionError() const
{
    if (!m_node) return "Node not available";
    return "";
}

BlockchainInfo LocalNodeInterface::GetBlockchainInfo()
{
    BlockchainInfo info;
    if (!m_node) return info;

    auto stats = m_node->GetStats();
    auto config = m_node->GetConfig();
    auto syncProgress = m_node->GetSyncProgress();

    switch (config.network) {
        case net::ChainType::MAINNET: info.chain = "main"; break;
        case net::ChainType::TESTNET: info.chain = "test"; break;
        case net::ChainType::SIGNET: info.chain = "signet"; break;
        case net::ChainType::REGTEST: info.chain = "regtest"; break;
    }

    info.blocks = stats.chainHeight;
    info.headers = syncProgress.headerHeight;
    info.bestBlockHash = stats.bestBlockHash;
    info.bestBlockTime = stats.bestBlockTime;
    info.verificationProgress = syncProgress.progress;
    info.initialBlockDownload = stats.isSyncing;

    return info;
}

int32_t LocalNodeInterface::GetBlockCount()
{
    if (!m_node) return 0;
    return m_node->GetStats().chainHeight;
}

uint256 LocalNodeInterface::GetBestBlockHash()
{
    if (!m_node) return uint256();
    return m_node->GetStats().bestBlockHash;
}

uint256 LocalNodeInterface::GetBlockHash(int32_t height)
{
    if (!m_node) return uint256();
    return m_node->GetBlockHash(height);
}

bool LocalNodeInterface::GetBlock(const uint256& hash, CBlock& block)
{
    if (!m_node) return false;
    return m_node->GetBlock(hash, block);
}

bool LocalNodeInterface::GetBlockByHeight(int32_t height, CBlock& block)
{
    if (!m_node) return false;
    return m_node->GetBlockByHeight(height, block);
}

blocksync::SyncProgress LocalNodeInterface::GetSyncProgress()
{
    if (!m_node) return blocksync::SyncProgress{};
    return m_node->GetSyncProgress();
}

NetworkInfo LocalNodeInterface::GetNetworkInfo()
{
    NetworkInfo info;
    if (!m_node) return info;

    auto stats = m_node->GetStats();

    info.version = version::MAJOR * 1000000 + version::MINOR * 10000 + version::REVISION;
    info.subversion = version::GetUserAgent();
    info.protocolVersion = version::PROTOCOL_VERSION;
    info.connections = static_cast<int32_t>(stats.connectionCount);
    info.connectionsIn = static_cast<int32_t>(stats.inboundCount);
    info.connectionsOut = static_cast<int32_t>(stats.outboundCount);
    info.networkActive = true;

    return info;
}

std::vector<PeerInfo> LocalNodeInterface::GetPeerInfo()
{
    std::vector<PeerInfo> peers;
    if (!m_node) return peers;

    auto& connman = m_node->GetConnMan();
    std::vector<net::CNodeStats> nodeStats;
    connman.GetNodeStats(nodeStats);

    for (const auto& p : nodeStats) {
        PeerInfo info;
        info.id = p.nodeid;
        info.addr = p.addrName;
        info.version = p.nVersion;
        info.subver = p.strSubVer;
        info.inbound = p.fInbound;
        info.startingHeight = p.nStartingHeight;
        info.syncedHeaders = p.nSyncHeight;
        info.syncedBlocks = p.nSyncHeight;
        info.lastSend = p.nLastSend;
        info.lastRecv = p.nLastRecv;
        info.bytesSent = static_cast<int64_t>(p.nSendBytes);
        info.bytesRecv = static_cast<int64_t>(p.nRecvBytes);
        info.connTime = p.nTimeConnected;
        info.pingTime = p.dPingTime;

        // Determine network type
        if (p.addrName.find(".onion") != std::string::npos) {
            info.network = "onion";
        } else if (p.addrName.find(".i2p") != std::string::npos) {
            info.network = "i2p";
        } else if (p.addrName.find(':') != std::string::npos) {
            info.network = "ipv6";
        } else {
            info.network = "ipv4";
        }

        peers.push_back(info);
    }

    return peers;
}

bool LocalNodeInterface::DisconnectPeer(int64_t peerId)
{
    if (!m_node) return false;

    auto& connman = m_node->GetConnMan();
    connman.Disconnect(static_cast<net::PeerId>(peerId));
    return true;
}

bool LocalNodeInterface::BanPeer(const std::string& address, int64_t banTimeSeconds)
{
    if (!m_node) return false;

    auto* banman = m_node->GetConnMan().GetBanMan();
    if (!banman) return false;

    net::CNetAddr netAddr;
    if (!netAddr.SetFromString(address)) {
        return false;
    }

    // Ban duration (0 = permanent = 1 year)
    int64_t banTime = banTimeSeconds > 0 ? banTimeSeconds : 31536000;
    banman->Ban(netAddr, net::BanReason::MANUAL, banTime);
    return true;
}

bool LocalNodeInterface::UnbanPeer(const std::string& address)
{
    if (!m_node) return false;

    auto* banman = m_node->GetConnMan().GetBanMan();
    if (!banman) return false;

    net::CNetAddr netAddr;
    if (!netAddr.SetFromString(address)) {
        return false;
    }

    banman->Unban(netAddr);
    return true;
}

std::vector<std::pair<std::string, int64_t>> LocalNodeInterface::GetBannedPeers()
{
    std::vector<std::pair<std::string, int64_t>> banned;
    if (!m_node) return banned;

    auto* banman = m_node->GetConnMan().GetBanMan();
    if (!banman) return banned;

    // Iterate all banned subnets
    auto banmap = banman->GetBanned();
    for (const auto& [subnet, entry] : banmap) {
        banned.emplace_back(subnet.ToString(), entry.nBanUntil);
    }
    return banned;
}

MempoolInfo LocalNodeInterface::GetMempoolInfo()
{
    MempoolInfo info;
    if (!m_node) return info;

    auto& mempool = m_node->GetMempool();
    auto stats = mempool.GetStats();

    info.size = static_cast<int64_t>(stats.tx_count);
    info.bytes = static_cast<int64_t>(stats.bytes);
    info.usage = static_cast<int64_t>(stats.usage);

    return info;
}

std::vector<uint256> LocalNodeInterface::GetRawMempool()
{
    std::vector<uint256> txids;
    if (!m_node) return txids;

    auto& mempool = m_node->GetMempool();
    txids = mempool.GetAllTxIds();

    return txids;
}

MiningInfo LocalNodeInterface::GetMiningInfo()
{
    MiningInfo info;
    if (!m_node) return info;

    auto config = m_node->GetConfig();
    info.mining = config.enableMining;
    info.threads = config.miningThreads;

    // Get difficulty and network hashrate from chain state
    const auto& chainState = m_node->GetChainState();
    auto* tip = chainState.ActiveTip();
    if (tip) {
        info.difficulty = mining::GetDifficulty(tip->nBits);

        // Estimate network hashrate: difficulty * 2^32 / block_time
        const auto& params = m_node->GetConsensusParams();
        double blockTime = static_cast<double>(params.nPowTargetSpacing);
        if (blockTime > 0) {
            info.networkHashrate = info.difficulty * 4294967296.0 / blockTime;
        }
    }

    // Local miner stats - currently not tracked persistently
    // Would need Miner instance exposed via Node to get actual values
    info.hashrate = 0.0;
    info.blocksFound = 0;

    return info;
}

bool LocalNodeInterface::StartMining(int threads, const std::string& address)
{
    if (!m_node) return false;

    // Execute via RPC
    std::string result = ExecuteRpc("startmining",
        {std::to_string(threads), address});
    return !result.empty() && result.find("error") == std::string::npos;
}

bool LocalNodeInterface::StopMining()
{
    if (!m_node) return false;

    std::string result = ExecuteRpc("stopmining", {});
    return !result.empty() && result.find("error") == std::string::npos;
}

bool LocalNodeInterface::HasWallet()
{
    return m_node && m_node->HasWallet();
}

WalletBalance LocalNodeInterface::GetWalletBalance()
{
    WalletBalance balance;
    if (!m_node || !m_node->HasWallet()) return balance;

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return balance;

    auto stats = m_node->GetStats();
    auto walletBalance = walletMgr->GetBalance(stats.chainHeight);

    balance.confirmed = walletBalance.confirmed;
    balance.unconfirmed = walletBalance.unconfirmed;
    balance.immature = walletBalance.immature;
    balance.total = walletBalance.confirmed + walletBalance.unconfirmed;

    return balance;
}

wallet::WalletState LocalNodeInterface::GetWalletState()
{
    if (!m_node || !m_node->HasWallet()) {
        return wallet::WalletState::UNINITIALIZED;
    }

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return wallet::WalletState::UNINITIALIZED;

    return walletMgr->GetState();
}

bool LocalNodeInterface::EncryptWallet(const std::string& passphrase)
{
    if (!m_node || !m_node->HasWallet()) return false;

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return false;

    return walletMgr->Encrypt(passphrase) == wallet::WalletError::OK;
}

bool LocalNodeInterface::UnlockWallet(const std::string& passphrase, int64_t /*timeoutSeconds*/)
{
    if (!m_node || !m_node->HasWallet()) return false;

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return false;

    // Note: WalletManager::Unlock doesn't support timeout; wallet stays unlocked until Lock()
    return walletMgr->Unlock(passphrase) == wallet::WalletError::OK;
}

bool LocalNodeInterface::LockWallet()
{
    if (!m_node || !m_node->HasWallet()) return false;

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return false;

    walletMgr->Lock();
    return true;
}

bool LocalNodeInterface::ChangePassphrase(const std::string& oldPass, const std::string& newPass)
{
    if (!m_node || !m_node->HasWallet()) return false;

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return false;

    return walletMgr->ChangePassphrase(oldPass, newPass) == wallet::WalletError::OK;
}

std::string LocalNodeInterface::GetNewAddress(const std::string& label)
{
    if (!m_node || !m_node->HasWallet()) return "";

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return "";

    return walletMgr->GetNewAddress(label);
}

std::vector<wallet::AddressInfo> LocalNodeInterface::ListAddresses()
{
    if (!m_node || !m_node->HasWallet()) return {};

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return {};

    return walletMgr->ListAddresses();
}

std::vector<wallet::WalletTransaction> LocalNodeInterface::ListTransactions(int count, int skip)
{
    if (!m_node || !m_node->HasWallet()) return {};

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return {};

    // Convert TransactionInfo to WalletTransaction
    auto txInfos = walletMgr->ListTransactions(count, skip);
    std::vector<wallet::WalletTransaction> result;
    result.reserve(txInfos.size());

    for (const auto& info : txInfos) {
        wallet::WalletTransaction wtx;
        wtx.txid = info.txid;
        wtx.time = info.time;
        wtx.confirmations = info.confirmations;
        wtx.amount = info.amount;
        wtx.address = info.address;
        wtx.label = info.label;

        // Map category to TxType
        if (info.category == "send") {
            wtx.type = wallet::TxType::SEND;
        } else if (info.category == "generate" || info.category == "immature") {
            wtx.type = wallet::TxType::COINBASE;
        } else {
            wtx.type = wallet::TxType::RECEIVE;
        }

        result.push_back(wtx);
    }

    return result;
}

std::string LocalNodeInterface::SendToAddress(const std::string& address, int64_t amount,
                                               const std::string& comment)
{
    if (!m_node || !m_node->HasWallet()) return "";

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return "";

    auto stats = m_node->GetStats();
    auto result = walletMgr->SendToAddress(address, amount, comment, false, stats.chainHeight);

    if (!result.success) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("SendToAddress failed: %s", result.error.c_str()));
        return "";
    }

    // Broadcast to network
    if (result.tx) {
        std::string error;
        if (!m_node->AcceptTransaction(result.tx, error)) {
            LOG_ERROR(logging::Category::WALLET,
                logging::FormatLogMessage("Broadcast failed: %s", error.c_str()));
            // Still return txid since transaction was created
        }
    }

    return result.txid.ToString();
}

std::string LocalNodeInterface::SignMessage(const std::string& address, const std::string& message)
{
    if (!m_node || !m_node->HasWallet()) return "";

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return "";

    std::string signature;
    if (walletMgr->SignMessage(address, message, signature) != wallet::WalletError::OK) {
        return "";
    }
    return signature;
}

bool LocalNodeInterface::VerifyMessage(const std::string& address, const std::string& signature,
                                        const std::string& message)
{
    if (!m_node || !m_node->HasWallet()) return false;

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return false;

    return walletMgr->VerifyMessage(address, signature, message);
}

int64_t LocalNodeInterface::RescanBlockchain(int32_t startHeight, int32_t stopHeight)
{
    if (!m_node || !m_node->HasWallet()) return 0;

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return 0;

    auto getBlockFn = [this](int height, CBlock& block) -> bool {
        return m_node->GetBlockByHeight(height, block);
    };

    return walletMgr->RescanBlockchain(getBlockFn, startHeight, stopHeight);
}

bool LocalNodeInterface::BackupWallet(const std::string& destination)
{
    if (!m_node || !m_node->HasWallet()) return false;

    try {
        // Get wallet directory
        const auto& config = m_node->GetConfig();
        std::filesystem::path walletDir = config.walletDir.empty()
            ? config.datadir / "wallets"
            : std::filesystem::path(config.walletDir);

        // Copy wallet directory to destination
        std::filesystem::copy(walletDir, destination,
            std::filesystem::copy_options::recursive |
            std::filesystem::copy_options::overwrite_existing);

        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Wallet backed up to: %s", destination.c_str()));
        return true;
    } catch (const std::filesystem::filesystem_error& e) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Wallet backup failed: %s", e.what()));
        return false;
    }
}

std::string LocalNodeInterface::GetRawTransactionHex(const uint256& txid)
{
    if (!m_node || !m_node->HasWallet()) return "";

    auto* walletMgr = m_node->GetWalletManager();
    if (!walletMgr) return "";

    // Get transaction from wallet
    auto txOpt = walletMgr->GetWalletTx(txid);
    if (!txOpt || !txOpt->tx) {
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("GetRawTransactionHex: Transaction %s not found",
                txid.ToString().c_str()));
        return "";
    }

    // Serialize transaction to hex
    DataStream ss;
    ss << *txOpt->tx;
    return util::HexStr(ss);
}

wallet::WalletManager* LocalNodeInterface::GetWalletManager()
{
    if (!m_node) return nullptr;
    return m_node->GetWalletManager();
}

std::string LocalNodeInterface::ExecuteRpc(const std::string& method,
                                            const std::vector<std::string>& params)
{
    if (!m_node) return "{\"error\": \"Node not available\"}";

    return m_node->ExecuteRPC(method, params);
}

void LocalNodeInterface::SetBlockCallback(BlockCallback callback)
{
    m_blockCallback = std::move(callback);

    // Register with node for block notifications
    if (m_node && m_blockCallback) {
        m_node->RegisterBlockConnected([this](const CBlock& block, int height) {
            if (m_blockCallback) {
                m_blockCallback(static_cast<int32_t>(height), block.GetHash());
            }
        });
    }
}

void LocalNodeInterface::SetTxCallback(TxCallback callback)
{
    m_txCallback = std::move(callback);

    // Register with node for transaction notifications
    if (m_node && m_txCallback) {
        m_node->RegisterTransactionAdded([this](const CTransactionRef& tx) {
            if (m_txCallback && tx) {
                m_txCallback(tx->GetHash());
            }
        });
    }
}

void LocalNodeInterface::SetConnectionCallback(ConnectionCallback callback)
{
    m_connectionCallback = std::move(callback);
}

// ============================================================================
// Lightning Network Implementation
// ============================================================================

bool LocalNodeInterface::IsLightningEnabled()
{
    if (!m_node) return false;

    // Check via RPC
    std::string result = ExecuteRpc("ln_getinfo", {});
    return !result.empty() && result.find("error") == std::string::npos;
}

LightningInfo LocalNodeInterface::GetLightningInfo()
{
    LightningInfo info;
    if (!m_node) return info;

    try {
        std::string result = ExecuteRpc("ln_getinfo", {});
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("error")) return info;

        info.enabled = true;
        info.synced = obj["synced_to_chain"].toBool(false);
        info.nodeId = obj["identity_pubkey"].toString().toStdString();
        info.alias = obj["alias"].toString().toStdString();
        info.numPeers = obj["num_peers"].toInt(0);
        info.numActiveChannels = obj["num_active_channels"].toInt(0);
        info.numPendingChannels = obj["num_pending_channels"].toInt(0);

        if (obj.contains("local_balance_mint")) {
            info.localBalance = static_cast<int64_t>(obj["local_balance_mint"].toDouble());
        }
        if (obj.contains("remote_balance_mint")) {
            info.remoteBalance = static_cast<int64_t>(obj["remote_balance_mint"].toDouble());
        }
        if (obj.contains("total_capacity_mint")) {
            info.totalCapacity = static_cast<int64_t>(obj["total_capacity_mint"].toDouble());
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "GetLightningInfo failed: " + std::string(e.what()));
    }

    return info;
}

std::vector<LightningPeer> LocalNodeInterface::GetLightningPeers()
{
    std::vector<LightningPeer> peers;
    if (!m_node) return peers;

    try {
        std::string result = ExecuteRpc("ln_listpeers", {});
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("peers") && obj["peers"].isArray()) {
            QJsonArray peersArray = obj["peers"].toArray();
            for (const auto& pVal : peersArray) {
                QJsonObject p = pVal.toObject();
                LightningPeer peer;
                peer.nodeId = p["pub_key"].toString().toStdString();
                peer.alias = p["alias"].toString().toStdString();
                peer.address = p["address"].toString().toStdString();
                peer.connected = p["connected"].toBool(false);
                peer.numChannels = p["num_channels"].toInt(0);
                peer.bytesSent = static_cast<int64_t>(p["bytes_sent"].toDouble());
                peer.bytesRecv = static_cast<int64_t>(p["bytes_recv"].toDouble());
                peers.push_back(peer);
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "GetLightningPeers failed: " + std::string(e.what()));
    }

    return peers;
}

bool LocalNodeInterface::ConnectLightningPeer(const std::string& nodeId, const std::string& address)
{
    if (!m_node) return false;

    std::string target = nodeId + "@" + address;
    std::string result = ExecuteRpc("ln_connect", {target});
    return !result.empty() && result.find("error") == std::string::npos;
}

bool LocalNodeInterface::DisconnectLightningPeer(const std::string& nodeId)
{
    if (!m_node) return false;

    std::string result = ExecuteRpc("ln_disconnect", {nodeId});
    return !result.empty() && result.find("error") == std::string::npos;
}

std::vector<LightningChannel> LocalNodeInterface::GetLightningChannels()
{
    std::vector<LightningChannel> channels;
    if (!m_node) return channels;

    try {
        std::string result = ExecuteRpc("ln_listchannels", {});
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("channels") && obj["channels"].isArray()) {
            QJsonArray channelsArray = obj["channels"].toArray();
            for (const auto& cVal : channelsArray) {
                QJsonObject c = cVal.toObject();
                LightningChannel ch;
                ch.channelId = c["channel_id"].toString().toStdString();
                ch.shortChannelId = c["short_channel_id"].toString().toStdString();
                ch.remotePubKey = c["remote_pubkey"].toString().toStdString();
                ch.remoteAlias = c["remote_alias"].toString().toStdString();
                ch.capacity = static_cast<int64_t>(c["capacity_mint"].toDouble());
                ch.localBalance = static_cast<int64_t>(c["local_balance_mint"].toDouble());
                ch.remoteBalance = static_cast<int64_t>(c["remote_balance_mint"].toDouble());
                ch.isPublic = c["public"].toBool(true);
                ch.isActive = c["active"].toBool(false);
                ch.confirmations = c["confirmations"].toInt(0);

                QString stateStr = c["state"].toString("open");
                if (stateStr == "pending_open") ch.state = ChannelState::PENDING_OPEN;
                else if (stateStr == "open") ch.state = ChannelState::OPEN;
                else if (stateStr == "pending_close") ch.state = ChannelState::PENDING_CLOSE;
                else if (stateStr == "force_closing") ch.state = ChannelState::FORCE_CLOSING;
                else if (stateStr == "closed") ch.state = ChannelState::CLOSED;

                channels.push_back(ch);
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "GetLightningChannels failed: " + std::string(e.what()));
    }

    return channels;
}

std::vector<LightningChannel> LocalNodeInterface::GetPendingLightningChannels()
{
    std::vector<LightningChannel> pending;
    if (!m_node) return pending;

    try {
        std::string result = ExecuteRpc("ln_pendingchannels", {});
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("pending_channels") && obj["pending_channels"].isArray()) {
            QJsonArray pendingArray = obj["pending_channels"].toArray();
            for (const auto& cVal : pendingArray) {
                QJsonObject c = cVal.toObject();
                LightningChannel ch;
                ch.channelId = c["channel_id"].toString().toStdString();
                ch.remotePubKey = c["remote_pubkey"].toString().toStdString();
                ch.capacity = static_cast<int64_t>(c["capacity_mint"].toDouble());
                ch.localBalance = static_cast<int64_t>(c["local_balance_mint"].toDouble());
                ch.state = ChannelState::PENDING_OPEN;
                pending.push_back(ch);
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "GetPendingLightningChannels failed: " + std::string(e.what()));
    }

    return pending;
}

std::string LocalNodeInterface::OpenLightningChannel(const std::string& nodeId,
                                                      int64_t amount,
                                                      int64_t pushAmount,
                                                      bool isPrivate)
{
    if (!m_node) return "";

    try {
        std::vector<std::string> params = {
            nodeId,
            std::to_string(amount)
        };
        if (pushAmount > 0) {
            params.push_back(std::to_string(pushAmount));
        }

        std::string result = ExecuteRpc("ln_openchannel", params);
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("channel_id")) {
            return obj["channel_id"].toString().toStdString();
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "OpenLightningChannel failed: " + std::string(e.what()));
    }

    return "";
}

std::string LocalNodeInterface::CloseLightningChannel(const std::string& channelId, bool force)
{
    if (!m_node) return "";

    try {
        std::vector<std::string> params = {channelId};
        if (force) {
            params.push_back("true");
        }

        std::string result = ExecuteRpc("ln_closechannel", params);
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("closing_txid")) {
            return obj["closing_txid"].toString().toStdString();
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "CloseLightningChannel failed: " + std::string(e.what()));
    }

    return "";
}

LightningInvoice LocalNodeInterface::CreateLightningInvoice(int64_t amount,
                                                             const std::string& description,
                                                             uint32_t expirySecs)
{
    LightningInvoice invoice;
    if (!m_node) return invoice;

    try {
        std::vector<std::string> params = {
            std::to_string(amount),
            description,
            std::to_string(expirySecs)
        };

        std::string result = ExecuteRpc("ln_createinvoice", params);
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("payment_request")) {
            invoice.paymentRequest = obj["payment_request"].toString().toStdString();
            invoice.paymentHash = obj["payment_hash"].toString().toStdString();
            invoice.amount = amount;
            invoice.description = description;
            invoice.createdAt = std::time(nullptr);
            invoice.expiresAt = invoice.createdAt + expirySecs;
            invoice.state = InvoiceState::UNPAID;
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "CreateLightningInvoice failed: " + std::string(e.what()));
    }

    return invoice;
}

std::optional<LightningInvoice> LocalNodeInterface::DecodeLightningInvoice(const std::string& paymentRequest)
{
    if (!m_node) return std::nullopt;

    try {
        std::string result = ExecuteRpc("ln_decodeinvoice", {paymentRequest});
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("error")) return std::nullopt;

        LightningInvoice invoice;
        invoice.paymentRequest = paymentRequest;
        invoice.paymentHash = obj["payment_hash"].toString().toStdString();
        invoice.amount = static_cast<int64_t>(obj["amount_mint"].toDouble());
        invoice.description = obj["description"].toString().toStdString();
        invoice.createdAt = static_cast<int64_t>(obj["timestamp"].toDouble());
        invoice.expiresAt = invoice.createdAt + obj["expiry"].toInt(3600);
        invoice.state = InvoiceState::UNPAID;

        return invoice;
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "DecodeLightningInvoice failed: " + std::string(e.what()));
    }

    return std::nullopt;
}

LightningPayment LocalNodeInterface::PayLightningInvoice(const std::string& paymentRequest,
                                                          int64_t amount,
                                                          uint32_t timeoutSecs)
{
    LightningPayment payment;
    if (!m_node) return payment;

    try {
        std::vector<std::string> params = {paymentRequest};
        if (amount > 0) {
            params.push_back(std::to_string(amount));
        }
        params.push_back(std::to_string(timeoutSecs));

        std::string result = ExecuteRpc("ln_sendpayment", params);
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        payment.paymentHash = obj["payment_hash"].toString().toStdString();

        QString status = obj["status"].toString();
        if (obj.contains("error") || status == "failed") {
            payment.state = PaymentState::FAILED;
            QString failReason = obj["failure_reason"].toString();
            if (failReason.isEmpty()) failReason = obj["error"].toString("Unknown error");
            payment.failureReason = failReason.toStdString();
        } else if (status == "succeeded") {
            payment.state = PaymentState::SUCCEEDED;
            payment.paymentPreimage = obj["payment_preimage"].toString().toStdString();
            payment.amount = static_cast<int64_t>(obj["amount_mint"].toDouble(static_cast<double>(amount)));
            payment.fee = static_cast<int64_t>(obj["fee_mint"].toDouble());
            payment.settledAt = std::time(nullptr);
        } else {
            payment.state = PaymentState::PENDING;
        }

        payment.createdAt = std::time(nullptr);
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "PayLightningInvoice failed: " + std::string(e.what()));
        payment.state = PaymentState::FAILED;
        payment.failureReason = e.what();
    }

    return payment;
}

LightningPayment LocalNodeInterface::SendKeysend(const std::string& destination,
                                                  int64_t amount,
                                                  uint32_t timeoutSecs)
{
    LightningPayment payment;
    if (!m_node) return payment;

    try {
        std::vector<std::string> params = {
            destination,
            std::to_string(amount),
            std::to_string(timeoutSecs)
        };

        std::string result = ExecuteRpc("ln_keysend", params);
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        payment.paymentHash = obj["payment_hash"].toString().toStdString();
        payment.destination = destination;
        payment.amount = amount;

        QString status = obj["status"].toString();
        if (obj.contains("error") || status == "failed") {
            payment.state = PaymentState::FAILED;
            QString failReason = obj["failure_reason"].toString();
            if (failReason.isEmpty()) failReason = obj["error"].toString("Unknown error");
            payment.failureReason = failReason.toStdString();
        } else if (status == "succeeded") {
            payment.state = PaymentState::SUCCEEDED;
            payment.paymentPreimage = obj["payment_preimage"].toString().toStdString();
            payment.fee = static_cast<int64_t>(obj["fee_mint"].toDouble());
            payment.settledAt = std::time(nullptr);
        } else {
            payment.state = PaymentState::PENDING;
        }

        payment.createdAt = std::time(nullptr);
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "SendKeysend failed: " + std::string(e.what()));
        payment.state = PaymentState::FAILED;
        payment.failureReason = e.what();
    }

    return payment;
}

std::vector<LightningInvoice> LocalNodeInterface::GetLightningInvoices(bool pendingOnly)
{
    std::vector<LightningInvoice> invoices;
    if (!m_node) return invoices;

    try {
        std::vector<std::string> params;
        if (pendingOnly) {
            params.push_back("true");
        }

        std::string result = ExecuteRpc("ln_listinvoices", params);
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("invoices") && obj["invoices"].isArray()) {
            QJsonArray invoicesArray = obj["invoices"].toArray();
            for (const auto& invVal : invoicesArray) {
                QJsonObject inv = invVal.toObject();
                LightningInvoice invoice;
                invoice.paymentHash = inv["payment_hash"].toString().toStdString();
                invoice.paymentRequest = inv["payment_request"].toString().toStdString();
                invoice.amount = static_cast<int64_t>(inv["amount_mint"].toDouble());
                invoice.description = inv["description"].toString().toStdString();
                invoice.createdAt = static_cast<int64_t>(inv["creation_date"].toDouble());
                invoice.expiresAt = static_cast<int64_t>(inv["expiry_date"].toDouble());

                QString stateStr = inv["state"].toString("unpaid");
                if (stateStr == "paid") {
                    invoice.state = InvoiceState::PAID;
                    invoice.preimage = inv["preimage"].toString().toStdString();
                    invoice.amountPaid = static_cast<int64_t>(inv["amount_paid_mint"].toDouble(static_cast<double>(invoice.amount)));
                } else if (stateStr == "expired") {
                    invoice.state = InvoiceState::EXPIRED;
                } else if (stateStr == "cancelled") {
                    invoice.state = InvoiceState::CANCELLED;
                } else {
                    invoice.state = InvoiceState::UNPAID;
                }

                invoices.push_back(invoice);
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "GetLightningInvoices failed: " + std::string(e.what()));
    }

    return invoices;
}

std::vector<LightningPayment> LocalNodeInterface::GetLightningPayments(bool includeIncomplete)
{
    std::vector<LightningPayment> payments;
    if (!m_node) return payments;

    try {
        std::vector<std::string> params;
        if (includeIncomplete) {
            params.push_back("true");
        }

        std::string result = ExecuteRpc("ln_listpayments", params);
        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject obj = doc.object();

        if (obj.contains("payments") && obj["payments"].isArray()) {
            QJsonArray paymentsArray = obj["payments"].toArray();
            for (const auto& payVal : paymentsArray) {
                QJsonObject pay = payVal.toObject();
                LightningPayment payment;
                payment.paymentHash = pay["payment_hash"].toString().toStdString();
                payment.paymentPreimage = pay["payment_preimage"].toString().toStdString();
                payment.amount = static_cast<int64_t>(pay["amount_mint"].toDouble());
                payment.fee = static_cast<int64_t>(pay["fee_mint"].toDouble());
                payment.destination = pay["destination"].toString().toStdString();
                payment.description = pay["description"].toString().toStdString();
                payment.createdAt = static_cast<int64_t>(pay["creation_date"].toDouble());
                payment.settledAt = static_cast<int64_t>(pay["settle_date"].toDouble());

                QString stateStr = pay["status"].toString("succeeded");
                if (stateStr == "succeeded") {
                    payment.state = PaymentState::SUCCEEDED;
                } else if (stateStr == "failed") {
                    payment.state = PaymentState::FAILED;
                    payment.failureReason = pay["failure_reason"].toString().toStdString();
                } else {
                    payment.state = PaymentState::PENDING;
                }

                payments.push_back(payment);
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            "GetLightningPayments failed: " + std::string(e.what()));
    }

    return payments;
}

bool LocalNodeInterface::CancelLightningInvoice(const std::string& paymentHash)
{
    if (!m_node) return false;

    std::string result = ExecuteRpc("ln_cancelinvoice", {paymentHash});
    return !result.empty() && result.find("error") == std::string::npos;
}

// Factory function
std::unique_ptr<INodeInterface> CreateLocalNodeInterface(node::Node* node)
{
    return std::make_unique<LocalNodeInterface>(node);
}

} // namespace gui
