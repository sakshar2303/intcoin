// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/paymentserver.h>
#include <qt/guiconstants.h>
#include <qt/optionsmodel.h>

#include <QApplication>
#include <QDataStream>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QUrlQuery>

// URI scheme for INTcoin (BIP21-style)
static const QString INTCOIN_URI_SCHEME = "intcoin";
static const QString IPC_SERVER_NAME = "INTcoin-Qt-IPC";

QStringList PaymentServer::s_savedPaymentRequests;

// ============================================================================
// Static methods
// ============================================================================

bool PaymentServer::ipcParseCommandLine(int argc, char* argv[])
{
    s_savedPaymentRequests.clear();

    for (int i = 1; i < argc; ++i) {
        QString arg = QString::fromLocal8Bit(argv[i]);

        if (arg.startsWith(INTCOIN_URI_SCHEME + ":", Qt::CaseInsensitive)) {
            s_savedPaymentRequests.append(arg);
        }
    }

    return !s_savedPaymentRequests.isEmpty();
}

bool PaymentServer::ipcSendCommandLine()
{
    if (s_savedPaymentRequests.isEmpty()) {
        return false;
    }

    // Try to connect to existing instance
    QLocalSocket socket;
    socket.connectToServer(IPC_SERVER_NAME, QIODevice::WriteOnly);

    if (!socket.waitForConnected(1000)) {
        return false;
    }

    // Send all URIs
    QByteArray block;
    QDataStream out(&block, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);

    for (const QString& uri : s_savedPaymentRequests) {
        out << uri;
    }

    socket.write(block);
    socket.waitForBytesWritten();
    socket.disconnectFromServer();

    return true;
}

bool PaymentServer::parseURI(const QString& uri, PaymentRequestData& out)
{
    return parseURI(QUrl(uri, QUrl::TolerantMode), out);
}

bool PaymentServer::parseURI(const QUrl& uri, PaymentRequestData& out)
{
    out = PaymentRequestData();

    // Check scheme
    if (uri.scheme().compare(INTCOIN_URI_SCHEME, Qt::CaseInsensitive) != 0) {
        return false;
    }

    // Get address from path (everything before ?)
    out.address = uri.path();

    // Parse query parameters
    QUrlQuery query(uri);

    // Amount (in INT, not base units - convert)
    if (query.hasQueryItem("amount")) {
        QString amountStr = query.queryItemValue("amount");
        bool ok;
        double amountFloat = amountStr.toDouble(&ok);
        if (ok && amountFloat >= 0) {
            // Convert to base units (COIN = 10000) with overflow protection
            double amountBase = amountFloat * static_cast<double>(gui::COIN);
            if (amountBase <= static_cast<double>(gui::MAX_MONEY)) {
                out.amount = static_cast<int64_t>(amountBase);
            }
            // Invalid amounts (negative or overflow) leave out.amount at default (0)
        }
    }

    // Label
    if (query.hasQueryItem("label")) {
        out.label = query.queryItemValue("label");
    }

    // Message
    if (query.hasQueryItem("message")) {
        out.message = query.queryItemValue("message");
    }

    return out.isValid();
}

QString PaymentServer::createURI(const QString& address,
                                 int64_t amount,
                                 const QString& label,
                                 const QString& message)
{
    QString uri = INTCOIN_URI_SCHEME + ":" + address;

    QUrlQuery query;

    if (amount > 0) {
        // Convert from base units to INT
        double amountFloat = static_cast<double>(amount) / 10000.0;
        query.addQueryItem("amount", QString::number(amountFloat, 'f', 4));
    }

    if (!label.isEmpty()) {
        query.addQueryItem("label", label);
    }

    if (!message.isEmpty()) {
        query.addQueryItem("message", message);
    }

    if (!query.isEmpty()) {
        uri += "?" + query.toString(QUrl::FullyEncoded);
    }

    return uri;
}

// ============================================================================
// PaymentServer
// ============================================================================

PaymentServer::PaymentServer(QObject* parent)
    : QObject(parent)
{
}

PaymentServer::~PaymentServer()
{
    if (m_localServer) {
        m_localServer->close();
        delete m_localServer;
    }
}

void PaymentServer::setOptionsModel(OptionsModel* model)
{
    m_optionsModel = model;
}

void PaymentServer::startLocalServer()
{
    // Clean up old server
    if (m_localServer) {
        m_localServer->close();
        delete m_localServer;
    }

    // Remove any stale server
    QLocalServer::removeServer(IPC_SERVER_NAME);

    m_localServer = new QLocalServer(this);

    if (!m_localServer->listen(IPC_SERVER_NAME)) {
        qWarning() << "PaymentServer: Unable to start local server:"
                   << m_localServer->errorString();
        Q_EMIT message(tr("Payment Server Error"),
                       tr("Cannot start payment server: %1\nPayment requests may not be handled.")
                           .arg(m_localServer->errorString()),
                       0x04);  // Warning style
        return;
    }

    connect(m_localServer, &QLocalServer::newConnection,
            this, &PaymentServer::handleURIConnection);

    // Process any saved requests from command line
    for (const QString& uri : s_savedPaymentRequests) {
        handleURIOrFile(uri);
    }
    s_savedPaymentRequests.clear();
}

void PaymentServer::handleURIOrFile(const QString& uri)
{
    if (uri.startsWith(INTCOIN_URI_SCHEME + ":", Qt::CaseInsensitive)) {
        PaymentRequestData request;
        if (parseURI(uri, request)) {
            processPaymentRequest(request);
        } else {
            Q_EMIT message(tr("Invalid Payment Request"),
                          tr("Cannot parse the payment URI: %1").arg(uri),
                          GUI_MBMASK);
        }
    }
}

void PaymentServer::handleURIConnection()
{
    QLocalSocket* socket = m_localServer->nextPendingConnection();
    if (!socket) return;

    connect(socket, &QLocalSocket::disconnected,
            socket, &QLocalSocket::deleteLater);

    // Wait for data with timeout
    if (!socket->waitForReadyRead(2000)) {
        socket->abort();  // Force close without waiting
        socket->deleteLater();  // Ensure cleanup even if disconnect signal doesn't fire
        return;
    }

    QByteArray data = socket->readAll();
    socket->disconnectFromServer();

    // Parse URIs from data
    QDataStream in(data);
    in.setVersion(QDataStream::Qt_6_0);

    while (!in.atEnd()) {
        QString uri;
        in >> uri;
        handleURIOrFile(uri);
    }
}

void PaymentServer::processPaymentRequest(const PaymentRequestData& request)
{
    if (!request.isValid()) {
        Q_EMIT message(tr("Invalid Payment Request"),
                      tr("The payment request is invalid."),
                      GUI_MBMASK);
        return;
    }

    // Create recipient
    SendCoinsRecipient recipient;
    recipient.address = request.address;
    recipient.amount = request.amount;
    recipient.label = request.label;
    recipient.message = request.message;

    Q_EMIT receivedPaymentRequest(recipient);
}
