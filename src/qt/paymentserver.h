// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PAYMENTSERVER_H
#define INTCOIN_QT_PAYMENTSERVER_H

#include <qt/walletmodel.h>

#include <QObject>
#include <QString>
#include <QUrl>

QT_BEGIN_NAMESPACE
class QApplication;
class QLocalServer;
QT_END_NAMESPACE

class OptionsModel;

/**
 * Payment request data (BIP21-style URI).
 *
 * Parses intcoin: URIs of the form:
 * intcoin:<address>?amount=<amount>&label=<label>&message=<message>
 */
struct PaymentRequestData
{
    QString address;
    int64_t amount{0};
    QString label;
    QString message;

    bool isValid() const { return !address.isEmpty(); }
};

/**
 * Payment server for handling intcoin: URIs.
 *
 * Implements BIP21-style URI handling:
 * - Parses intcoin:<address>?amount=X&label=Y&message=Z
 * - Handles URIs passed on command line
 * - Listens for URIs from other processes (single instance)
 * - Emits signals when payment is requested
 *
 * Usage:
 * 1. Create PaymentServer early in main()
 * 2. Call ipcParseCommandLine() to handle startup URIs
 * 3. Call ipcSendCommandLine() if another instance is running
 * 4. Connect receivedPaymentRequest signal to handle payments
 */
class PaymentServer : public QObject
{
    Q_OBJECT

public:
    /**
     * Parse command line for payment URIs.
     *
     * Should be called early in main() before creating the PaymentServer.
     * Returns true if URIs were found.
     */
    static bool ipcParseCommandLine(int argc, char* argv[]);

    /**
     * Send command line URIs to existing instance.
     *
     * @return true if another instance received the URIs
     */
    static bool ipcSendCommandLine();

    /**
     * Parse an intcoin: URI string.
     *
     * @param uri URI string to parse
     * @param out Output payment request data
     * @return true if parsing succeeded
     */
    static bool parseURI(const QString& uri, PaymentRequestData& out);

    /**
     * Parse an intcoin: URI string (convenience overload).
     */
    static bool parseURI(const QUrl& uri, PaymentRequestData& out);

    /**
     * Create an intcoin: URI string.
     *
     * @param address Destination address
     * @param amount Amount in base units (optional)
     * @param label Label (optional)
     * @param message Message (optional)
     * @return URI string
     */
    static QString createURI(const QString& address,
                            int64_t amount = 0,
                            const QString& label = QString(),
                            const QString& message = QString());

    explicit PaymentServer(QObject* parent = nullptr);
    ~PaymentServer();

    /**
     * Set the options model for network validation.
     */
    void setOptionsModel(OptionsModel* model);

    /**
     * Start listening for IPC connections.
     */
    void startLocalServer();

    /**
     * Handle a URI string.
     *
     * Parses and emits receivedPaymentRequest if valid.
     */
    void handleURIOrFile(const QString& uri);

public Q_SLOTS:
    /**
     * Handle incoming IPC connection.
     */
    void handleURIConnection();

Q_SIGNALS:
    /**
     * Emitted when a valid payment request is received.
     */
    void receivedPaymentRequest(const SendCoinsRecipient& recipient);

    /**
     * Emitted when payment request processing fails.
     */
    void message(const QString& title, const QString& message, unsigned int style);

private:
    OptionsModel* m_optionsModel{nullptr};
    QLocalServer* m_localServer{nullptr};

    static QStringList s_savedPaymentRequests;

    void processPaymentRequest(const PaymentRequestData& request);
};

#endif // INTCOIN_QT_PAYMENTSERVER_H
