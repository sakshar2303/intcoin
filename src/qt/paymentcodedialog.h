// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PAYMENTCODEDIALOG_H
#define INTCOIN_QT_PAYMENTCODEDIALOG_H

#include <QDialog>

namespace gui {
class QRImageWidget;
}

QT_BEGIN_NAMESPACE
class QLabel;
class QLineEdit;
class QPushButton;
class QTextEdit;
class QTabWidget;
class QTableWidget;
QT_END_NAMESPACE

class WalletModel;

/**
 * Dialog for managing IIP-47 Payment Codes.
 *
 * Provides functionality to:
 * - Display the wallet's payment code with QR
 * - Copy payment code to clipboard
 * - View received notifications/channels
 * - Add new payment codes (contacts)
 */
class PaymentCodeDialog : public QDialog
{
    Q_OBJECT

public:
    explicit PaymentCodeDialog(QWidget* parent = nullptr);
    ~PaymentCodeDialog();

    /**
     * Set the wallet model for payment code operations.
     */
    void setWalletModel(WalletModel* model);

    /**
     * Refresh the payment code display.
     */
    void refreshPaymentCode();

    /**
     * Refresh the notifications list.
     */
    void refreshNotifications();

private Q_SLOTS:
    void onCreatePaymentCode();
    void onCopyPaymentCode();
    void onShowQR();
    void onAddContact();
    void onNotificationSelected(int row, int column);

private:
    void createUI();
    void setupMyCodeTab(QWidget* tab);
    void setupNotificationsTab(QWidget* tab);
    void setupAddContactTab(QWidget* tab);
    void updatePaymentCodeDisplay();

    // Models
    WalletModel* m_walletModel{nullptr};

    // Tab widget
    QTabWidget* m_tabs{nullptr};

    // My Payment Code tab
    QLabel* m_statusLabel{nullptr};
    QTextEdit* m_paymentCodeDisplay{nullptr};
    QLabel* m_notificationAddressLabel{nullptr};
    QLineEdit* m_notificationAddress{nullptr};
    QPushButton* m_createButton{nullptr};
    QPushButton* m_copyButton{nullptr};
    QPushButton* m_qrButton{nullptr};

    // Notifications tab
    QTableWidget* m_notificationsTable{nullptr};
    QLabel* m_notificationsCount{nullptr};

    // Add Contact tab
    QTextEdit* m_contactCodeInput{nullptr};
    QLineEdit* m_contactLabel{nullptr};
    QPushButton* m_addContactButton{nullptr};
    QLabel* m_contactStatus{nullptr};

    // Payment code data
    QString m_paymentCode;
    QString m_notificationAddr;
    bool m_hasPaymentCode{false};
};

#endif // INTCOIN_QT_PAYMENTCODEDIALOG_H
