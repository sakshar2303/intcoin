// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SIGNVERIFYMESSAGEDIALOG_H
#define INTCOIN_QT_SIGNVERIFYMESSAGEDIALOG_H

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTextEdit;
class WalletModel;

namespace gui {

class AddressTableModel;
class PlatformStyle;

/**
 * Dialog for signing and verifying messages with Dilithium5 signatures.
 */
class SignVerifyMessageDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SignVerifyMessageDialog(QWidget* parent = nullptr);
    ~SignVerifyMessageDialog() override;

    //! Set the address table model for address lookup
    void SetAddressTableModel(AddressTableModel* model);

    //! Set the wallet model for address book dialog
    void SetWalletModel(WalletModel* model);

    //! Set the address to sign with
    void SetSignAddress(const QString& address);

    //! Set the address to verify
    void SetVerifyAddress(const QString& address);

    //! Switch to the sign tab
    void ShowSignTab();

    //! Switch to the verify tab
    void ShowVerifyTab();

Q_SIGNALS:
    //! Request to sign a message (address, message)
    void signMessageRequested(const QString& address, const QString& message);

    //! Request to verify a message (address, message, signature)
    void verifyMessageRequested(const QString& address, const QString& message, const QString& signature);

public Q_SLOTS:
    //! Set the signature result
    void SetSignatureResult(const QString& signature, bool success, const QString& error);

    //! Set the verification result
    void SetVerificationResult(bool valid, const QString& error);

private Q_SLOTS:
    void OnSignButtonClicked();
    void OnVerifyButtonClicked();
    void OnClearSignClicked();
    void OnClearVerifyClicked();
    void OnCopySignatureClicked();
    void OnAddressBookSignClicked();
    void OnAddressBookVerifyClicked();

private:
    void SetupUI();
    void SetupSignTab();
    void SetupVerifyTab();
    void UpdateSignUI();
    void UpdateVerifyUI();

    AddressTableModel* m_addressModel;
    WalletModel* m_walletModel{nullptr};

    QTabWidget* m_tabWidget;

    // Sign tab
    QWidget* m_signTab;
    QLineEdit* m_signAddressEdit;
    QTextEdit* m_signMessageEdit;
    QTextEdit* m_signatureEdit;
    QPushButton* m_signButton;
    QPushButton* m_clearSignButton;
    QPushButton* m_copySignatureButton;
    QPushButton* m_addressBookSignButton;
    QLabel* m_signStatusLabel;

    // Verify tab
    QWidget* m_verifyTab;
    QLineEdit* m_verifyAddressEdit;
    QTextEdit* m_verifyMessageEdit;
    QTextEdit* m_verifySignatureEdit;
    QPushButton* m_verifyButton;
    QPushButton* m_clearVerifyButton;
    QPushButton* m_addressBookVerifyButton;
    QLabel* m_verifyStatusLabel;
};

} // namespace gui

#endif // INTCOIN_QT_SIGNVERIFYMESSAGEDIALOG_H
