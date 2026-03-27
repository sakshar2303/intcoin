// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_SIGNMESSAGEDIALOG_H
#define INTCOIN_QT_DIALOGS_SIGNMESSAGEDIALOG_H

#include <QDialog>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;

namespace gui {

class INodeInterface;

/**
 * Dialog for signing messages with a wallet address.
 */
class SignMessageDialog : public QDialog {
    Q_OBJECT

public:
    explicit SignMessageDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

    // Pre-fill with address
    void setAddress(const QString& address);

private Q_SLOTS:
    void onSign();
    void onCopySignature();
    void onClear();

private:
    void setupUI();
    void refreshAddresses();

    INodeInterface* m_nodeInterface{nullptr};
    QComboBox* m_addressCombo{nullptr};
    QPlainTextEdit* m_messageEdit{nullptr};
    QLineEdit* m_signatureEdit{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_SIGNMESSAGEDIALOG_H
