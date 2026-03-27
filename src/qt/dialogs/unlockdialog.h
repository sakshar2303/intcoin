// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_UNLOCKDIALOG_H
#define INTCOIN_QT_DIALOGS_UNLOCKDIALOG_H

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QCheckBox;
class QSpinBox;

namespace gui {

class INodeInterface;

/**
 * Dialog for unlocking an encrypted wallet.
 *
 * Prompts for passphrase with optional timeout setting.
 */
class UnlockDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * Create unlock dialog.
     *
     * @param nodeInterface The node interface
     * @param forSendingOnly If true, shows "unlock for sending only" message
     * @param parent Parent widget
     */
    explicit UnlockDialog(INodeInterface* nodeInterface, bool forSendingOnly = false, QWidget* parent = nullptr);
    ~UnlockDialog() override = default;

    /** Returns true if unlock was successful */
    bool wasSuccessful() const { return m_success; }

private Q_SLOTS:
    void onUnlockClicked();
    void onToggleShowPassphrase(bool show);
    void onPassphraseChanged();

private:
    void setupUI();

    INodeInterface* m_nodeInterface;
    bool m_forSendingOnly;
    bool m_success{false};

    // UI elements
    QLabel* m_messageLabel{nullptr};
    QLineEdit* m_passphraseEdit{nullptr};
    QCheckBox* m_showPassphraseCheck{nullptr};
    QSpinBox* m_timeoutSpinBox{nullptr};
    QCheckBox* m_stakingOnlyCheck{nullptr};
    QPushButton* m_unlockButton{nullptr};
    QPushButton* m_cancelButton{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_UNLOCKDIALOG_H
