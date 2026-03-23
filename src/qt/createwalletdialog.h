// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_CREATEWALLETDIALOG_H
#define INTCOIN_QT_CREATEWALLETDIALOG_H

#include <QDialog>
#include <QString>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTextEdit;

namespace gui {

/**
 * Dialog for creating a new wallet.
 *
 * Supports multiple wallet creation options:
 * - Wallet name
 * - Encryption with passphrase
 * - Disable private keys (watch-only)
 * - Create blank wallet (no keys)
 * - Descriptors (always enabled for INTcoin)
 */
class CreateWalletDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CreateWalletDialog(QWidget* parent = nullptr);
    ~CreateWalletDialog() override = default;

    /**
     * Get wallet name.
     */
    QString walletName() const;

    /**
     * Check if encryption is enabled.
     */
    bool isEncryptWalletChecked() const;

    /**
     * Check if private keys are disabled (watch-only).
     */
    bool isDisablePrivateKeysChecked() const;

    /**
     * Check if blank wallet is requested.
     */
    bool isMakeBlankWalletChecked() const;

    /**
     * Get the passphrase (if encryption enabled).
     */
    QString getPassphrase() const;

    /**
     * Set external signer availability.
     */
    void setSignersAvailable(bool available);

    /**
     * Check if external signer is selected.
     */
    bool isExternalSignerChecked() const;

public Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void OnEncryptWalletToggled(bool checked);
    void OnDisablePrivateKeysToggled(bool checked);
    void OnMakeBlankWalletToggled(bool checked);
    void OnExternalSignerToggled(bool checked);
    void CheckInputs();

private:
    void SetupUI();
    void UpdateCheckboxStates();
    bool ValidateInputs();

    // UI elements
    QLabel* m_titleLabel{nullptr};
    QLabel* m_descriptionLabel{nullptr};

    QLabel* m_nameLabel{nullptr};
    QLineEdit* m_nameEdit{nullptr};

    QCheckBox* m_encryptWalletCheck{nullptr};
    QLabel* m_passphraseLabel{nullptr};
    QLineEdit* m_passphraseEdit{nullptr};
    QLabel* m_confirmLabel{nullptr};
    QLineEdit* m_confirmEdit{nullptr};

    QCheckBox* m_disablePrivateKeysCheck{nullptr};
    QCheckBox* m_makeBlankWalletCheck{nullptr};
    QCheckBox* m_externalSignerCheck{nullptr};

    QLabel* m_warningLabel{nullptr};
    QTextEdit* m_seedPhraseDisplay{nullptr};

    QPushButton* m_createButton{nullptr};
    QPushButton* m_cancelButton{nullptr};

    bool m_signersAvailable{false};
};

} // namespace gui

#endif // INTCOIN_QT_CREATEWALLETDIALOG_H
