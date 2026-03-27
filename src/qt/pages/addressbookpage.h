// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PAGES_ADDRESSBOOKPAGE_H
#define INTCOIN_QT_PAGES_ADDRESSBOOKPAGE_H

#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;

namespace gui {

class AddressTableModel;
class INodeInterface;

/**
 * Address book page showing receiving and sending addresses.
 */
class AddressBookPage : public QWidget {
    Q_OBJECT

public:
    explicit AddressBookPage(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~AddressBookPage() override = default;

    // Get selected address (for use in send dialog)
    QString selectedAddress() const;

Q_SIGNALS:
    // Emitted when user double-clicks an address (for use in send)
    void addressSelected(const QString& address, const QString& label);

public Q_SLOTS:
    void refresh();

private Q_SLOTS:
    void onNewReceiving();
    void onNewSending();
    void onEdit();
    void onDelete();
    void onCopy();
    void onShowQR();
    void onSelectionChanged();
    void onDoubleClicked(const QModelIndex& index);
    void onTypeFilterChanged(int index);
    void onSearchChanged(const QString& text);
    void onContextMenu(const QPoint& pos);

private:
    void setupUI();
    void updateButtons();

    INodeInterface* m_nodeInterface{nullptr};
    AddressTableModel* m_model{nullptr};

    // Filter controls
    QComboBox* m_typeFilter{nullptr};
    QLineEdit* m_searchEdit{nullptr};

    // Table
    QTableView* m_tableView{nullptr};

    // Action buttons
    QPushButton* m_newReceivingBtn{nullptr};
    QPushButton* m_newSendingBtn{nullptr};
    QPushButton* m_editBtn{nullptr};
    QPushButton* m_deleteBtn{nullptr};
    QPushButton* m_copyBtn{nullptr};
    QPushButton* m_qrBtn{nullptr};

    // Status
    QLabel* m_countLabel{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_PAGES_ADDRESSBOOKPAGE_H
