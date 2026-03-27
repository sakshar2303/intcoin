// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_BACKUPWALLETDIALOG_H
#define INTCOIN_QT_DIALOGS_BACKUPWALLETDIALOG_H

#include <QDialog>

class QLineEdit;

namespace gui {

class INodeInterface;

/**
 * Dialog for backing up wallet.dat to a secure location.
 */
class BackupWalletDialog : public QDialog {
    Q_OBJECT

public:
    explicit BackupWalletDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

private Q_SLOTS:
    void onBrowse();
    void onBackup();

private:
    void setupUI();

    INodeInterface* m_nodeInterface{nullptr};
    QLineEdit* m_pathEdit{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_BACKUPWALLETDIALOG_H
