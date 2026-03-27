// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_VERIFYMESSAGEDIALOG_H
#define INTCOIN_QT_DIALOGS_VERIFYMESSAGEDIALOG_H

#include <QDialog>

class QLabel;
class QLineEdit;
class QPlainTextEdit;

namespace gui {

class INodeInterface;

/**
 * Dialog for verifying a message signed with an INTcoin address.
 */
class VerifyMessageDialog : public QDialog {
    Q_OBJECT

public:
    explicit VerifyMessageDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

private Q_SLOTS:
    void onVerify();
    void onClear();

private:
    void setupUI();
    void setResultStatus(bool valid);
    void clearResult();

    INodeInterface* m_nodeInterface{nullptr};
    QLineEdit* m_addressEdit{nullptr};
    QPlainTextEdit* m_messageEdit{nullptr};
    QLineEdit* m_signatureEdit{nullptr};
    QLabel* m_resultLabel{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_VERIFYMESSAGEDIALOG_H
