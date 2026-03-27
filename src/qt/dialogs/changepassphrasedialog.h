// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_CHANGEPASSPHRASEDIALOG_H
#define INTCOIN_QT_DIALOGS_CHANGEPASSPHRASEDIALOG_H

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QCheckBox;

namespace gui {

class INodeInterface;

/**
 * Dialog for changing the wallet encryption passphrase.
 */
class ChangePassphraseDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ChangePassphraseDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~ChangePassphraseDialog() override = default;

    /** Returns true if passphrase was changed successfully */
    bool wasSuccessful() const { return m_success; }

private Q_SLOTS:
    void onPassphraseChanged();
    void onChangeClicked();
    void onToggleShowPassphrase(bool show);

private:
    void setupUI();
    void updateChangeButton();
    bool validateInput();

    INodeInterface* m_nodeInterface;
    bool m_success{false};

    // UI elements
    QLineEdit* m_currentPassphraseEdit{nullptr};
    QLineEdit* m_newPassphraseEdit{nullptr};
    QLineEdit* m_confirmPassphraseEdit{nullptr};
    QCheckBox* m_showPassphraseCheck{nullptr};
    QLabel* m_strengthLabel{nullptr};
    QLabel* m_matchLabel{nullptr};
    QPushButton* m_changeButton{nullptr};
    QPushButton* m_cancelButton{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_CHANGEPASSPHRASEDIALOG_H
