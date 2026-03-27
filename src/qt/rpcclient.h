// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_RPCCLIENT_H
#define INTCOIN_QT_RPCCLIENT_H

#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <memory>
#include <string>
#include <vector>

class QNetworkReply;

namespace gui {

/**
 * RPC connection state.
 */
enum class RpcConnectionState {
    DISCONNECTED,
    CONNECTING,
    CONNECTED,
    AUTH_FAILED,
    ERROR
};

/**
 * RPC response structure.
 */
struct RpcResponse {
    bool success{false};
    QString result;
    QString error;
    int errorCode{0};
};

/**
 * JSON-RPC client for connecting to intcoind.
 *
 * Handles HTTP Basic authentication, automatic reconnection,
 * and request batching.
 */
class RpcClient : public QObject {
    Q_OBJECT

public:
    explicit RpcClient(QObject* parent = nullptr);
    ~RpcClient() override;

    /**
     * Configure connection parameters.
     */
    void SetConnection(const QString& host, uint16_t port,
                       const QString& user, const QString& password);

    /**
     * Load credentials from cookie file.
     */
    bool LoadCookie(const QString& cookiePath);

    /**
     * Test connection to the RPC server.
     */
    void TestConnection();

    /**
     * Execute RPC command synchronously.
     */
    RpcResponse Execute(const QString& method, const QStringList& params = {});

    /**
     * Execute RPC command asynchronously.
     */
    void ExecuteAsync(const QString& method, const QStringList& params,
                      std::function<void(const RpcResponse&)> callback);

    /**
     * Execute batch of RPC commands.
     */
    std::vector<RpcResponse> ExecuteBatch(
        const std::vector<std::pair<QString, QStringList>>& commands);

    /**
     * Get current connection state.
     */
    RpcConnectionState GetState() const { return m_state; }

    /**
     * Get last error message.
     */
    QString GetLastError() const { return m_lastError; }

    /**
     * Check if connected.
     */
    bool IsConnected() const { return m_state == RpcConnectionState::CONNECTED; }

    /**
     * Get connection URL.
     */
    QString GetUrl() const;

Q_SIGNALS:
    /**
     * Emitted when connection state changes.
     */
    void connectionStateChanged(RpcConnectionState state);

    /**
     * Emitted on connection error.
     */
    void connectionError(const QString& error);

    /**
     * Emitted when connection is established.
     */
    void connected();

    /**
     * Emitted when disconnected.
     */
    void disconnected();

private Q_SLOTS:
    void onNetworkReply(QNetworkReply* reply);
    void onReconnectTimer();

private:
    QString buildRequest(const QString& method, const QStringList& params, int id = 1);
    QString buildBatchRequest(const std::vector<std::pair<QString, QStringList>>& commands);
    RpcResponse parseResponse(const QByteArray& data);
    std::vector<RpcResponse> parseBatchResponse(const QByteArray& data);
    void setState(RpcConnectionState state);
    void scheduleReconnect();

    QNetworkAccessManager* m_networkManager{nullptr};
    QUrl m_url;
    QString m_user;
    QString m_password;
    QString m_lastError;
    RpcConnectionState m_state{RpcConnectionState::DISCONNECTED};

    // Reconnection
    QTimer* m_reconnectTimer{nullptr};
    int m_reconnectAttempts{0};
    static constexpr int MAX_RECONNECT_ATTEMPTS = 10;
    static constexpr int INITIAL_RECONNECT_DELAY_MS = 1000;

    // Request tracking
    int m_nextRequestId{1};
    QMap<int, std::function<void(const RpcResponse&)>> m_pendingCallbacks;
};

} // namespace gui

#endif // INTCOIN_QT_RPCCLIENT_H
