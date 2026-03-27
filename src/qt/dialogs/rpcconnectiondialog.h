// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_RPCCONNECTIONDIALOG_H
#define INTCOIN_QT_DIALOGS_RPCCONNECTIONDIALOG_H

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace gui {

class RpcClient;

/**
 * Dialog for configuring RPC connection to external intcoind.
 */
class RpcConnectionDialog : public QDialog {
    Q_OBJECT

public:
    explicit RpcConnectionDialog(QWidget* parent = nullptr);
    ~RpcConnectionDialog() override;

    /**
     * Get connection parameters.
     */
    QString getHost() const;
    uint16_t getPort() const;
    QString getUser() const;
    QString getPassword() const;
    bool useCookie() const;
    QString getCookiePath() const;

    /**
     * Set connection parameters (for editing existing connection).
     */
    void setHost(const QString& host);
    void setPort(uint16_t port);
    void setUser(const QString& user);
    void setPassword(const QString& password);
    void setCookiePath(const QString& path);

    /**
     * Check if connection test was successful.
     */
    bool wasConnectionSuccessful() const { return m_connectionSuccessful; }

private Q_SLOTS:
    void onTestConnection();
    void onBrowseCookie();
    void onUseCookieChanged(bool checked);
    void updateConnectionStatus(bool success, const QString& message);

private:
    void setupUI();
    void loadSettings();
    void saveSettings();

    // Input fields
    QLineEdit* m_hostEdit{nullptr};
    QSpinBox* m_portSpin{nullptr};
    QLineEdit* m_userEdit{nullptr};
    QLineEdit* m_passwordEdit{nullptr};
    QCheckBox* m_useCookieCheck{nullptr};
    QLineEdit* m_cookiePathEdit{nullptr};
    QPushButton* m_browseCookieBtn{nullptr};

    // Status
    QLabel* m_statusLabel{nullptr};
    QPushButton* m_testBtn{nullptr};
    QPushButton* m_connectBtn{nullptr};

    // Test client
    RpcClient* m_testClient{nullptr};
    bool m_connectionSuccessful{false};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_RPCCONNECTIONDIALOG_H
