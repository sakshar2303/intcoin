// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_ENCRYPTWALLETDIALOG_H
#define INTCOIN_QT_DIALOGS_ENCRYPTWALLETDIALOG_H

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QCheckBox;

namespace gui {

class INodeInterface;

/**
 * Dialog for encrypting an unencrypted wallet.
 *
 * Prompts the user to enter a passphrase twice for confirmation.
 * Shows warnings about the importance of remembering the passphrase.
 */
class EncryptWalletDialog : public QDialog
{
    Q_OBJECT

public:
    explicit EncryptWalletDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~EncryptWalletDialog() override = default;

    /** Returns true if encryption was successful */
    bool wasSuccessful() const { return m_success; }

private Q_SLOTS:
    void onPassphraseChanged();
    void onEncryptClicked();
    void onToggleShowPassphrase(bool show);

private:
    void setupUI();
    void updateEncryptButton();
    bool validatePassphrase();

    INodeInterface* m_nodeInterface;
    bool m_success{false};

    // UI elements
    QLineEdit* m_passphraseEdit{nullptr};
    QLineEdit* m_confirmEdit{nullptr};
    QCheckBox* m_showPassphraseCheck{nullptr};
    QLabel* m_strengthLabel{nullptr};
    QLabel* m_matchLabel{nullptr};
    QLabel* m_warningLabel{nullptr};
    QPushButton* m_encryptButton{nullptr};
    QPushButton* m_cancelButton{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_ENCRYPTWALLETDIALOG_H
