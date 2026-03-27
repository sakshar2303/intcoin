// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_DEBUGINFODIALOG_H
#define INTCOIN_QT_DIALOGS_DEBUGINFODIALOG_H

#include <QDialog>

class QPlainTextEdit;

namespace gui {

class INodeInterface;

/**
 * Dialog displaying diagnostic/debug information for bug reports.
 *
 * Collects system, node, network, wallet, and configuration information
 * into a text report that can be copied or saved.
 */
class DebugInfoDialog : public QDialog {
    Q_OBJECT

public:
    explicit DebugInfoDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

private Q_SLOTS:
    void onCopyToClipboard();
    void onSaveToFile();
    void onRefresh();

private:
    void setupUI();
    QString generateReport() const;
    QString getSystemInfo() const;
    QString getNodeInfo() const;
    QString getNetworkInfo() const;
    QString getMempoolInfo() const;
    QString getWalletInfo() const;
    QString getConfigInfo() const;

    INodeInterface* m_nodeInterface{nullptr};
    QPlainTextEdit* m_reportText{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_DEBUGINFODIALOG_H
