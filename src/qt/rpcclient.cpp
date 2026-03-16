// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/rpcclient.h>

#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

namespace gui {

RpcClient::RpcClient(QObject* parent)
    : INodeInterface()
    , m_networkManager(std::make_unique<QNetworkAccessManager>())
{
    setParent(parent);

    m_pollTimer = new QTimer(this);
    connect(m_pollTimer, &QTimer::timeout, this, &RpcClient::OnPollTimer);
}

RpcClient::~RpcClient()
{
    Disconnect();
}

bool RpcClient::Connect(const RpcClientConfig& config)
{
    m_config = config;

    // Test connection
    if (!CheckConnection()) {
        return false;
    }

    m_connected = true;

    // Check if wallet is available
    auto walletResult = ExecuteRpc("getwalletinfo");
    m_hasWallet = walletResult.has_value();

    // Start polling
    m_pollTimer->start(static_cast<int>(m_config.pollInterval.count()));

    Q_EMIT connectionStateChanged(true);
    Q_EMIT logMessage(0, QString("Connected to %1:%2").arg(m_config.host).arg(m_config.port));

    return true;
}

bool RpcClient::Connect(const DetectedNode& node)
{
    RpcClientConfig config;
    config.host = node.host;
    config.port = node.rpcPort;
    config.user = node.rpcUser;
    config.password = node.rpcPassword;
    config.network = node.network;

    return Connect(config);
}

void RpcClient::Disconnect()
{
    if (m_pollTimer) {
        m_pollTimer->stop();
    }

    if (m_connected) {
        m_connected = false;
        Q_EMIT connectionStateChanged(false);
        Q_EMIT logMessage(0, "Disconnected from RPC server");
    }
}

QString RpcClient::GetStatusString() const
{
    if (!m_connected) {
        return tr("Disconnected");
    }

    QString network;
    switch (m_config.network) {
        case NetworkType::MAINNET: network = "mainnet"; break;
        case NetworkType::TESTNET: network = "testnet"; break;
        case NetworkType::SIGNET: network = "signet"; break;
        case NetworkType::REGTEST: network = "regtest"; break;
    }

    return tr("Connected to %1:%2 (%3)")
        .arg(m_config.host)
        .arg(m_config.port)
        .arg(network);
}

void RpcClient::Shutdown()
{
    Disconnect();
}

util::Result<BlockchainInfo> RpcClient::GetBlockchainInfo()
{
    auto result = ExecuteRpc("getblockchaininfo");
    if (!result) {
        return util::Error<BlockchainInfo>(ErrorString(result));
    }

    return ParseBlockchainInfo(result->toObject());
}

util::Result<QString> RpcClient::GetBestBlockHash()
{
    auto result = ExecuteRpc("getbestblockhash");
    if (!result) {
        return util::Error<QString>(ErrorString(result));
    }

    return result->toString();
}

util::Result<int> RpcClient::GetBlockCount()
{
    auto result = ExecuteRpc("getblockcount");
    if (!result) {
        return util::Error<int>(ErrorString(result));
    }

    return result->toInt();
}

util::Result<QString> RpcClient::GetBlockHash(int height)
{
    QJsonArray params;
    params.append(height);

    auto result = ExecuteRpc("getblockhash", params);
    if (!result) {
        return util::Error<QString>(ErrorString(result));
    }

    return result->toString();
}

util::Result<QJsonObject> RpcClient::GetBlock(const QString& hash, int verbosity)
{
    QJsonArray params;
    params.append(hash);
    params.append(verbosity);

    auto result = ExecuteRpc("getblock", params);
    if (!result) {
        return util::Error<QJsonObject>(ErrorString(result));
    }

    return result->toObject();
}

util::Result<QJsonObject> RpcClient::GetBlockHeader(const QString& hash)
{
    QJsonArray params;
    params.append(hash);
    params.append(true);  // verbose

    auto result = ExecuteRpc("getblockheader", params);
    if (!result) {
        return util::Error<QJsonObject>(ErrorString(result));
    }

    return result->toObject();
}

util::Result<NetworkInfo> RpcClient::GetNetworkInfo()
{
    auto result = ExecuteRpc("getnetworkinfo");
    if (!result) {
        return util::Error<NetworkInfo>(ErrorString(result));
    }

    return ParseNetworkInfo(result->toObject());
}

util::Result<std::vector<PeerInfo>> RpcClient::GetPeerInfo()
{
    auto result = ExecuteRpc("getpeerinfo");
    if (!result) {
        return util::Error<std::vector<PeerInfo>>(ErrorString(result));
    }

    std::vector<PeerInfo> peers;
    QJsonArray arr = result->toArray();
    for (const auto& item : arr) {
        peers.push_back(ParsePeerInfo(item.toObject()));
    }

    return peers;
}

util::Result<int> RpcClient::GetConnectionCount()
{
    auto result = ExecuteRpc("getconnectioncount");
    if (!result) {
        return util::Error<int>(ErrorString(result));
    }

    return result->toInt();
}

util::Result<void> RpcClient::AddNode(const QString& address)
{
    QJsonArray params;
    params.append(address);
    params.append("add");

    auto result = ExecuteRpc("addnode", params);
    if (!result) {
        return util::Error<void>(ErrorString(result));
    }

    return util::Ok();
}

util::Result<void> RpcClient::DisconnectNode(const QString& address)
{
    QJsonArray params;
    params.append(address);

    auto result = ExecuteRpc("disconnectnode", params);
    if (!result) {
        return util::Error<void>(ErrorString(result));
    }

    return util::Ok();
}

util::Result<void> RpcClient::SetBan(const QString& subnet, bool add, int banTime)
{
    QJsonArray params;
    params.append(subnet);
    params.append(add ? "add" : "remove");
    params.append(banTime);

    auto result = ExecuteRpc("setban", params);
    if (!result) {
        return util::Error<void>(ErrorString(result));
    }

    return util::Ok();
}

util::Result<MempoolInfo> RpcClient::GetMempoolInfo()
{
    auto result = ExecuteRpc("getmempoolinfo");
    if (!result) {
        return util::Error<MempoolInfo>(ErrorString(result));
    }

    QJsonObject json = result->toObject();
    MempoolInfo info;
    info.size = json["size"].toInt();
    info.bytes = json["bytes"].toInt();
    info.usage = json["usage"].toInt();
    info.maxMempool = json["maxmempool"].toVariant().toLongLong();
    info.minFeeRate = json["mempoolminfee"].toDouble();

    return info;
}

util::Result<QStringList> RpcClient::GetRawMempool()
{
    QJsonArray params;
    params.append(false);  // Not verbose

    auto result = ExecuteRpc("getrawmempool", params);
    if (!result) {
        return util::Error<QStringList>(ErrorString(result));
    }

    QStringList txids;
    QJsonArray arr = result->toArray();
    for (const auto& item : arr) {
        txids.append(item.toString());
    }

    return txids;
}

util::Result<WalletBalance> RpcClient::GetBalance()
{
    if (!m_hasWallet) {
        return util::Error<WalletBalance>("No wallet available");
    }

    WalletBalance balance;

    // Get confirmed balance
    auto balResult = ExecuteRpc("getbalance");
    if (balResult) {
        balance.confirmed = static_cast<int64_t>(balResult->toDouble() * 10000);  // COIN = 10000
    }

    // Get unconfirmed balance
    auto unconfResult = ExecuteRpc("getunconfirmedbalance");
    if (unconfResult) {
        balance.unconfirmed = static_cast<int64_t>(unconfResult->toDouble() * 10000);
    }

    // Get wallet info for immature
    auto walletInfo = ExecuteRpc("getwalletinfo");
    if (walletInfo) {
        QJsonObject info = walletInfo->toObject();
        balance.immature = static_cast<int64_t>(info["immature_balance"].toDouble() * 10000);
    }

    balance.total = balance.confirmed + balance.unconfirmed + balance.immature;

    return balance;
}

util::Result<QString> RpcClient::GetNewAddress(const QString& label)
{
    if (!m_hasWallet) {
        return util::Error<QString>("No wallet available");
    }

    QJsonArray params;
    params.append(label);

    auto result = ExecuteRpc("getnewaddress", params);
    if (!result) {
        return util::Error<QString>(ErrorString(result));
    }

    return result->toString();
}

util::Result<QJsonArray> RpcClient::ListAddresses()
{
    if (!m_hasWallet) {
        return util::Error<QJsonArray>("No wallet available");
    }

    auto result = ExecuteRpc("listaddresses");
    if (!result) {
        return util::Error<QJsonArray>(ErrorString(result));
    }

    return result->toArray();
}

util::Result<std::vector<UnspentOutput>> RpcClient::ListUnspent(int minConf, int maxConf)
{
    if (!m_hasWallet) {
        return util::Error<std::vector<UnspentOutput>>("No wallet available");
    }

    QJsonArray params;
    params.append(minConf);
    params.append(maxConf);

    auto result = ExecuteRpc("listunspent", params);
    if (!result) {
        return util::Error<std::vector<UnspentOutput>>(ErrorString(result));
    }

    std::vector<UnspentOutput> utxos;
    QJsonArray arr = result->toArray();
    for (const auto& item : arr) {
        QJsonObject json = item.toObject();
        UnspentOutput utxo;
        utxo.txid = json["txid"].toString();
        utxo.vout = json["vout"].toInt();
        utxo.address = json["address"].toString();
        utxo.label = json["label"].toString();
        utxo.amount = static_cast<int64_t>(json["amount"].toDouble() * 10000);
        utxo.confirmations = json["confirmations"].toInt();
        utxo.spendable = json["spendable"].toBool(true);
        utxo.solvable = json["solvable"].toBool(true);
        utxos.push_back(utxo);
    }

    return utxos;
}

util::Result<std::vector<WalletTransaction>> RpcClient::ListTransactions(int count, int skip)
{
    if (!m_hasWallet) {
        return util::Error<std::vector<WalletTransaction>>("No wallet available");
    }

    QJsonArray params;
    params.append("*");  // All accounts
    params.append(count);
    params.append(skip);

    auto result = ExecuteRpc("listtransactions", params);
    if (!result) {
        return util::Error<std::vector<WalletTransaction>>(ErrorString(result));
    }

    std::vector<WalletTransaction> txs;
    QJsonArray arr = result->toArray();
    for (const auto& item : arr) {
        txs.push_back(ParseWalletTransaction(item.toObject()));
    }

    return txs;
}

util::Result<QString> RpcClient::SendToAddress(const QString& address, int64_t amount,
                                                const QString& comment)
{
    if (!m_hasWallet) {
        return util::Error<QString>("No wallet available");
    }

    QJsonArray params;
    params.append(address);
    params.append(static_cast<double>(amount) / 10000.0);  // Convert from base units
    params.append(comment);

    auto result = ExecuteRpc("sendtoaddress", params);
    if (!result) {
        return util::Error<QString>(ErrorString(result));
    }

    return result->toString();
}

util::Result<QString> RpcClient::SignMessage(const QString& address, const QString& message)
{
    if (!m_hasWallet) {
        return util::Error<QString>("No wallet available");
    }

    QJsonArray params;
    params.append(address);
    params.append(message);

    auto result = ExecuteRpc("signmessage", params);
    if (!result) {
        return util::Error<QString>(ErrorString(result));
    }

    return result->toString();
}

util::Result<bool> RpcClient::VerifyMessage(const QString& address, const QString& signature,
                                             const QString& message)
{
    QJsonArray params;
    params.append(address);
    params.append(signature);
    params.append(message);

    auto result = ExecuteRpc("verifymessage", params);
    if (!result) {
        return util::Error<bool>(ErrorString(result));
    }

    return result->toBool();
}

util::Result<MiningInfo> RpcClient::GetMiningInfo()
{
    auto result = ExecuteRpc("getmininginfo");
    if (!result) {
        return util::Error<MiningInfo>(ErrorString(result));
    }

    QJsonObject json = result->toObject();
    MiningInfo info;
    info.blocks = json["blocks"].toInt();
    info.difficulty = json["difficulty"].toDouble();
    info.networkHashRate = json["networkhashps"].toDouble();
    info.mining = json["generate"].toBool(false);
    info.threads = json["genproclimit"].toInt(0);

    return info;
}

util::Result<double> RpcClient::GetNetworkHashPS(int nblocks)
{
    QJsonArray params;
    params.append(nblocks);

    auto result = ExecuteRpc("getnetworkhashps", params);
    if (!result) {
        return util::Error<double>(ErrorString(result));
    }

    return result->toDouble();
}

util::Result<BlockTemplate> RpcClient::GetBlockTemplate()
{
    QJsonArray params;
    QJsonObject request;
    request["rules"] = QJsonArray({"segwit"});
    params.append(request);

    auto result = ExecuteRpc("getblocktemplate", params);
    if (!result) {
        return util::Error<BlockTemplate>(ErrorString(result));
    }

    QJsonObject json = result->toObject();
    BlockTemplate tmpl;
    tmpl.previousBlockHash = json["previousblockhash"].toString();
    tmpl.height = json["height"].toInt();
    tmpl.coinbaseValue = json["coinbasevalue"].toVariant().toLongLong();
    tmpl.bits = json["bits"].toString().toUInt(nullptr, 16);
    tmpl.curTime = json["curtime"].toVariant().toLongLong();
    tmpl.target = json["target"].toString();
    tmpl.valid = true;

    QJsonArray txs = json["transactions"].toArray();
    for (const auto& tx : txs) {
        tmpl.transactions.push_back(tx.toObject()["data"].toString());
    }

    return tmpl;
}

util::Result<void> RpcClient::SubmitBlock(const QString& hexData)
{
    QJsonArray params;
    params.append(hexData);

    auto result = ExecuteRpc("submitblock", params);
    if (!result) {
        return util::Error<void>(ErrorString(result));
    }

    // submitblock returns null on success
    if (!result->isNull() && !result->toString().isEmpty()) {
        return util::Error<void>(result->toString().toStdString());
    }

    return util::Ok();
}

util::Result<void> RpcClient::StartMining(const QString& address, int threads)
{
    // Remote node mining via generatetoaddress (for regtest) or setgenerate
    // Most production nodes don't support internal mining, so this is limited

    // Try setgenerate first
    QJsonArray params;
    params.append(true);
    params.append(threads);

    auto result = ExecuteRpc("setgenerate", params);
    if (!result) {
        return util::Error<void>("Remote node does not support internal mining. "
                                  "Use standalone miner with -rpcconnect instead.");
    }

    return util::Ok();
}

util::Result<void> RpcClient::StopMining()
{
    QJsonArray params;
    params.append(false);

    auto result = ExecuteRpc("setgenerate", params);
    if (!result) {
        return util::Error<void>(ErrorString(result));
    }

    return util::Ok();
}

util::Result<QJsonObject> RpcClient::GetRawTransaction(const QString& txid, bool verbose)
{
    QJsonArray params;
    params.append(txid);
    params.append(verbose);

    auto result = ExecuteRpc("getrawtransaction", params);
    if (!result) {
        return util::Error<QJsonObject>(ErrorString(result));
    }

    if (verbose) {
        return result->toObject();
    } else {
        QJsonObject wrapper;
        wrapper["hex"] = result->toString();
        return wrapper;
    }
}

util::Result<QJsonObject> RpcClient::DecodeRawTransaction(const QString& hexTx)
{
    QJsonArray params;
    params.append(hexTx);

    auto result = ExecuteRpc("decoderawtransaction", params);
    if (!result) {
        return util::Error<QJsonObject>(ErrorString(result));
    }

    return result->toObject();
}

util::Result<QString> RpcClient::SendRawTransaction(const QString& hexTx)
{
    QJsonArray params;
    params.append(hexTx);

    auto result = ExecuteRpc("sendrawtransaction", params);
    if (!result) {
        return util::Error<QString>(ErrorString(result));
    }

    return result->toString();
}

util::Result<QJsonValue> RpcClient::ExecuteRpc(const QString& method, const QJsonArray& params)
{
    return DoRpcCall(method, params);
}

void RpcClient::OnPollTimer()
{
    if (!m_connected) return;

    // Check connection is still alive
    if (!CheckConnection()) {
        Disconnect();
        return;
    }

    PollUpdates();
}

util::Result<QJsonValue> RpcClient::DoRpcCall(const QString& method, const QJsonArray& params)
{
    // Build JSON-RPC request
    QJsonObject request;
    request["jsonrpc"] = "1.0";
    request["id"] = method;
    request["method"] = method;
    request["params"] = params;

    QByteArray requestData = QJsonDocument(request).toJson(QJsonDocument::Compact);

    // Build URL
    QString scheme = m_config.useSsl ? "https" : "http";
    QUrl url(QString("%1://%2:%3/").arg(scheme, m_config.host).arg(m_config.port));

    QNetworkRequest netRequest(url);
    netRequest.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    // Add authentication
    if (!m_config.user.isEmpty()) {
        QByteArray authData = QString("%1:%2")
            .arg(m_config.user, m_config.password)
            .toUtf8().toBase64();
        netRequest.setRawHeader("Authorization", "Basic " + authData);
    }

    // Execute request synchronously
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);

    QNetworkReply* reply = m_networkManager->post(netRequest, requestData);

    connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

    timer.start(static_cast<int>(m_config.timeout.count()));
    loop.exec();

    if (!reply->isFinished()) {
        reply->abort();
        reply->deleteLater();
        return util::Error<QJsonValue>("Request timeout");
    }

    if (reply->error() != QNetworkReply::NoError) {
        QString error = reply->errorString();
        int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();

        if (statusCode == 401) {
            return util::Error<QJsonValue>("Authentication failed");
        }

        return util::Error<QJsonValue>(error.toStdString());
    }

    // Parse response
    QByteArray responseData = reply->readAll();
    reply->deleteLater();

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(responseData, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        return util::Error<QJsonValue>("Invalid JSON response");
    }

    QJsonObject response = doc.object();

    // Check for RPC error
    if (response.contains("error") && !response["error"].isNull()) {
        QJsonObject error = response["error"].toObject();
        QString message = error["message"].toString();
        return util::Error<QJsonValue>(message.toStdString());
    }

    return response["result"];
}

bool RpcClient::CheckConnection()
{
    auto result = ExecuteRpc("getblockchaininfo");
    return result.has_value();
}

void RpcClient::PollUpdates()
{
    // Check for new blocks
    auto blockInfo = GetBlockchainInfo();
    if (blockInfo) {
        // Update IBD state
        bool wasInIBD = m_inIBD;
        m_inIBD = blockInfo->initialBlockDownload;
        if (wasInIBD != m_inIBD) {
            Q_EMIT ibdStateChanged(m_inIBD);
        }

        if (blockInfo->blocks != m_lastBlockHeight) {
            m_lastBlockHeight = blockInfo->blocks;
            m_lastBlockHash = blockInfo->bestBlockHash;

            Q_EMIT blockConnected(blockInfo->blocks, blockInfo->bestBlockHash);
            Q_EMIT syncProgressChanged(blockInfo->verificationProgress,
                                        blockInfo->blocks, blockInfo->headers);
        }
    }

    // Check for balance changes
    if (m_hasWallet) {
        auto balance = GetBalance();
        if (balance && balance->total != m_lastBalance) {
            m_lastBalance = balance->total;
            Q_EMIT balanceChanged(*balance);
        }
    }

    // Check peer count
    auto connCount = GetConnectionCount();
    if (connCount && *connCount != m_lastPeerCount) {
        m_lastPeerCount = *connCount;
        Q_EMIT peersChanged(*connCount);
    }
}

BlockchainInfo RpcClient::ParseBlockchainInfo(const QJsonObject& json)
{
    BlockchainInfo info;
    info.chain = json["chain"].toString();
    info.blocks = json["blocks"].toInt();
    info.headers = json["headers"].toInt();
    info.bestBlockHash = json["bestblockhash"].toString();
    info.difficulty = json["difficulty"].toDouble();
    info.verificationProgress = json["verificationprogress"].toDouble();
    info.initialBlockDownload = json["initialblockdownload"].toBool();
    info.sizeOnDisk = json["size_on_disk"].toVariant().toLongLong();
    info.pruned = json["pruned"].toBool();
    return info;
}

NetworkInfo RpcClient::ParseNetworkInfo(const QJsonObject& json)
{
    NetworkInfo info;
    info.version = json["version"].toInt();
    info.subversion = json["subversion"].toString();
    info.protocolVersion = json["protocolversion"].toInt();
    info.connections = json["connections"].toInt();
    info.connectionsIn = json["connections_in"].toInt();
    info.connectionsOut = json["connections_out"].toInt();
    info.networkActive = json["networkactive"].toBool(true);

    QJsonArray networks = json["networks"].toArray();
    for (const auto& net : networks) {
        QJsonObject netObj = net.toObject();
        if (netObj["reachable"].toBool()) {
            info.networks.append(netObj["name"].toString());
        }
    }

    return info;
}

PeerInfo RpcClient::ParsePeerInfo(const QJsonObject& json)
{
    PeerInfo info;
    info.id = json["id"].toInt();
    info.addr = json["addr"].toString();
    info.addrLocal = json["addrlocal"].toString();
    info.network = json["network"].toString();
    info.version = json["version"].toInt();
    info.subver = json["subver"].toString();
    info.inbound = json["inbound"].toBool();
    info.connTime = json["conntime"].toVariant().toLongLong();
    info.lastSend = json["lastsend"].toVariant().toLongLong();
    info.lastRecv = json["lastrecv"].toVariant().toLongLong();
    info.bytesSent = json["bytessent"].toVariant().toLongLong();
    info.bytesRecv = json["bytesrecv"].toVariant().toLongLong();
    info.pingTime = json["pingtime"].toDouble() * 1000;  // Convert to ms
    info.startingHeight = json["startingheight"].toInt();
    info.banScore = json["banscore"].toInt();
    info.bip152HbMode = json["bip152_hb_to"].toBool() || json["bip152_hb_from"].toBool();
    return info;
}

WalletTransaction RpcClient::ParseWalletTransaction(const QJsonObject& json)
{
    WalletTransaction tx;
    tx.txid = json["txid"].toString();
    tx.time = json["time"].toVariant().toLongLong();
    tx.amount = static_cast<int64_t>(json["amount"].toDouble() * 10000);
    tx.fee = static_cast<int64_t>(json["fee"].toDouble() * 10000);
    tx.confirmations = json["confirmations"].toInt();
    tx.address = json["address"].toString();
    tx.label = json["label"].toString();
    tx.category = json["category"].toString();
    return tx;
}

} // namespace gui
