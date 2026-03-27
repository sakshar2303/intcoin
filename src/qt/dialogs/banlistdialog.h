// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_BANLISTDIALOG_H
#define INTCOIN_QT_DIALOGS_BANLISTDIALOG_H

#include <QDialog>

class QTableWidget;
class QPushButton;

namespace gui {

class INodeInterface;

/**
 * Dialog for viewing and managing banned peers.
 */
class BanListDialog : public QDialog {
    Q_OBJECT

public:
    explicit BanListDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);

private Q_SLOTS:
    void refresh();
    void onUnban();
    void onClearAll();
    void onAdd();
    void onSelectionChanged();

private:
    void setupUI();

    INodeInterface* m_nodeInterface{nullptr};
    QTableWidget* m_table{nullptr};
    QPushButton* m_unbanBtn{nullptr};
    QPushButton* m_clearAllBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_BANLISTDIALOG_H
