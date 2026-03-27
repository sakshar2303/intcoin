// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/rpcclient.h>

#include <util/logging.h>

#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

namespace gui {

RpcClient::RpcClient(QObject* parent)
    : QObject(parent)
    , m_networkManager(new QNetworkAccessManager(this))
    , m_reconnectTimer(new QTimer(this))
{
    connect(m_networkManager, &QNetworkAccessManager::finished,
            this, &RpcClient::onNetworkReply);
    connect(m_reconnectTimer, &QTimer::timeout,
            this, &RpcClient::onReconnectTimer);

    m_reconnectTimer->setSingleShot(true);
}

RpcClient::~RpcClient()
{
    m_reconnectTimer->stop();
}

void RpcClient::SetConnection(const QString& host, uint16_t port,
                               const QString& user, const QString& password)
{
    m_url.setScheme("http");
    m_url.setHost(host);
    m_url.setPort(port);
    m_url.setPath("/");
    m_user = user;
    m_password = password;

    LOG_INFO(logging::Category::NET,
        logging::FormatLogMessage("RPC client configured: %s:%d",
            host.toStdString().c_str(), port));
}

bool RpcClient::LoadCookie(const QString& cookiePath)
{
    QFile file(cookiePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        m_lastError = QString("Cannot read cookie file: %1").arg(cookiePath);
        LOG_WARNING(logging::Category::NET, m_lastError.toStdString());
        return false;
    }

    QString cookie = QString::fromUtf8(file.readAll()).trimmed();
    file.close();

    // Cookie format: user:password
    int colonPos = cookie.indexOf(':');
    if (colonPos == -1) {
        m_lastError = "Invalid cookie format";
        return false;
    }

    m_user = cookie.left(colonPos);
    m_password = cookie.mid(colonPos + 1);

    LOG_DEBUG(logging::Category::NET, "RPC cookie loaded successfully");
    return true;
}

void RpcClient::TestConnection()
{
    setState(RpcConnectionState::CONNECTING);

    ExecuteAsync("getblockchaininfo", {}, [this](const RpcResponse& response) {
        if (response.success) {
            setState(RpcConnectionState::CONNECTED);
            m_reconnectAttempts = 0;
            Q_EMIT connected();
            LOG_INFO(logging::Category::NET, "RPC connection established");
        } else {
            if (response.errorCode == 401) {
                setState(RpcConnectionState::AUTH_FAILED);
                m_lastError = "Authentication failed";
            } else {
                setState(RpcConnectionState::ERROR);
                m_lastError = response.error;
            }
            Q_EMIT connectionError(m_lastError);
            LOG_WARNING(logging::Category::NET,
                logging::FormatLogMessage("RPC connection failed: %s",
                    m_lastError.toStdString().c_str()));
        }
    });
}

RpcResponse RpcClient::Execute(const QString& method, const QStringList& params)
{
    QString requestBody = buildRequest(method, params);

    QNetworkRequest request(m_url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    // HTTP Basic Auth
    QString credentials = QString("%1:%2").arg(m_user, m_password);
    QByteArray authHeader = "Basic " + credentials.toUtf8().toBase64();
    request.setRawHeader("Authorization", authHeader);

    // Synchronous request using event loop
    QEventLoop loop;
    QNetworkReply* reply = m_networkManager->post(request, requestBody.toUtf8());

    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

    // Timeout
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(30000);  // 30 second timeout

    loop.exec();

    RpcResponse response;

    if (timeout.isActive()) {
        timeout.stop();

        if (reply->error() == QNetworkReply::NoError) {
            response = parseResponse(reply->readAll());
        } else {
            response.success = false;
            response.error = reply->errorString();
            response.errorCode = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
        }
    } else {
        response.success = false;
        response.error = "Request timed out";
        reply->abort();
    }

    reply->deleteLater();
    return response;
}

void RpcClient::ExecuteAsync(const QString& method, const QStringList& params,
                              std::function<void(const RpcResponse&)> callback)
{
    int requestId = m_nextRequestId++;
    QString requestBody = buildRequest(method, params, requestId);

    QNetworkRequest request(m_url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    // HTTP Basic Auth
    QString credentials = QString("%1:%2").arg(m_user, m_password);
    QByteArray authHeader = "Basic " + credentials.toUtf8().toBase64();
    request.setRawHeader("Authorization", authHeader);

    // Store callback
    m_pendingCallbacks[requestId] = callback;

    // Set request ID as property for matching response
    QNetworkReply* reply = m_networkManager->post(request, requestBody.toUtf8());
    reply->setProperty("requestId", requestId);
}

std::vector<RpcResponse> RpcClient::ExecuteBatch(
    const std::vector<std::pair<QString, QStringList>>& commands)
{
    QString requestBody = buildBatchRequest(commands);

    QNetworkRequest request(m_url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QString credentials = QString("%1:%2").arg(m_user, m_password);
    QByteArray authHeader = "Basic " + credentials.toUtf8().toBase64();
    request.setRawHeader("Authorization", authHeader);

    QEventLoop loop;
    QNetworkReply* reply = m_networkManager->post(request, requestBody.toUtf8());

    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(60000);  // 60 second timeout for batch

    loop.exec();

    std::vector<RpcResponse> responses;

    if (timeout.isActive()) {
        timeout.stop();

        if (reply->error() == QNetworkReply::NoError) {
            responses = parseBatchResponse(reply->readAll());
        } else {
            RpcResponse errorResponse;
            errorResponse.success = false;
            errorResponse.error = reply->errorString();
            responses.push_back(errorResponse);
        }
    } else {
        RpcResponse errorResponse;
        errorResponse.success = false;
        errorResponse.error = "Batch request timed out";
        responses.push_back(errorResponse);
        reply->abort();
    }

    reply->deleteLater();
    return responses;
}

QString RpcClient::GetUrl() const
{
    return m_url.toString();
}

void RpcClient::onNetworkReply(QNetworkReply* reply)
{
    int requestId = reply->property("requestId").toInt();

    if (m_pendingCallbacks.contains(requestId)) {
        RpcResponse response;

        if (reply->error() == QNetworkReply::NoError) {
            response = parseResponse(reply->readAll());
        } else {
            response.success = false;
            response.error = reply->errorString();
            response.errorCode = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
        }

        auto callback = m_pendingCallbacks.take(requestId);
        callback(response);
    }

    reply->deleteLater();
}

void RpcClient::onReconnectTimer()
{
    if (m_reconnectAttempts < MAX_RECONNECT_ATTEMPTS) {
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("RPC reconnect attempt %d/%d",
                m_reconnectAttempts + 1, MAX_RECONNECT_ATTEMPTS));
        TestConnection();
    } else {
        setState(RpcConnectionState::ERROR);
        m_lastError = "Maximum reconnection attempts reached";
        Q_EMIT connectionError(m_lastError);
    }
}

QString RpcClient::buildRequest(const QString& method, const QStringList& params, int id)
{
    QJsonObject request;
    request["jsonrpc"] = "1.0";
    request["id"] = id;
    request["method"] = method;

    QJsonArray paramsArray;
    for (const QString& param : params) {
        // Try to parse as JSON value first
        QJsonParseError error;
        QJsonDocument doc = QJsonDocument::fromJson(param.toUtf8(), &error);
        if (error.error == QJsonParseError::NoError) {
            if (doc.isArray()) {
                paramsArray.append(doc.array());
            } else if (doc.isObject()) {
                paramsArray.append(doc.object());
            } else {
                paramsArray.append(param);
            }
        } else {
            // Try as number
            bool ok;
            double num = param.toDouble(&ok);
            if (ok) {
                paramsArray.append(num);
            } else {
                paramsArray.append(param);
            }
        }
    }
    request["params"] = paramsArray;

    return QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact));
}

QString RpcClient::buildBatchRequest(
    const std::vector<std::pair<QString, QStringList>>& commands)
{
    QJsonArray batch;
    int id = 1;

    for (const auto& [method, params] : commands) {
        QJsonObject request;
        request["jsonrpc"] = "1.0";
        request["id"] = id++;
        request["method"] = method;

        QJsonArray paramsArray;
        for (const QString& param : params) {
            paramsArray.append(param);
        }
        request["params"] = paramsArray;

        batch.append(request);
    }

    return QString::fromUtf8(QJsonDocument(batch).toJson(QJsonDocument::Compact));
}

RpcResponse RpcClient::parseResponse(const QByteArray& data)
{
    RpcResponse response;

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        response.success = false;
        response.error = QString("JSON parse error: %1").arg(parseError.errorString());
        return response;
    }

    QJsonObject obj = doc.object();

    if (obj.contains("error") && !obj["error"].isNull()) {
        QJsonObject errorObj = obj["error"].toObject();
        response.success = false;
        response.error = errorObj["message"].toString();
        response.errorCode = errorObj["code"].toInt();
    } else {
        response.success = true;
        QJsonValue result = obj["result"];
        if (result.isString()) {
            response.result = result.toString();
        } else if (result.isDouble()) {
            response.result = QString::number(result.toDouble(), 'f', 8);
        } else if (result.isBool()) {
            response.result = result.toBool() ? "true" : "false";
        } else {
            response.result = QString::fromUtf8(
                QJsonDocument(result.toObject()).toJson(QJsonDocument::Indented));
        }
    }

    return response;
}

std::vector<RpcResponse> RpcClient::parseBatchResponse(const QByteArray& data)
{
    std::vector<RpcResponse> responses;

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        RpcResponse errorResponse;
        errorResponse.success = false;
        errorResponse.error = QString("JSON parse error: %1").arg(parseError.errorString());
        responses.push_back(errorResponse);
        return responses;
    }

    QJsonArray array = doc.array();
    for (const QJsonValue& value : array) {
        QByteArray itemData = QJsonDocument(value.toObject()).toJson();
        responses.push_back(parseResponse(itemData));
    }

    return responses;
}

void RpcClient::setState(RpcConnectionState state)
{
    if (m_state != state) {
        m_state = state;
        Q_EMIT connectionStateChanged(state);

        if (state == RpcConnectionState::DISCONNECTED) {
            Q_EMIT disconnected();
        }
    }
}

void RpcClient::scheduleReconnect()
{
    if (m_reconnectAttempts < MAX_RECONNECT_ATTEMPTS) {
        // Exponential backoff
        int delay = INITIAL_RECONNECT_DELAY_MS * (1 << m_reconnectAttempts);
        m_reconnectAttempts++;
        m_reconnectTimer->start(delay);

        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Scheduling reconnect in %d ms", delay));
    }
}

} // namespace gui
