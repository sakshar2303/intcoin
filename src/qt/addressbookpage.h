// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_ADDRESSBOOKPAGE_H
#define INTCOIN_QT_ADDRESSBOOKPAGE_H

#include <QDialog>
#include <QModelIndex>

namespace gui {
class AddressTableModel;
class PlatformStyle;
}
class WalletModel;

QT_BEGIN_NAMESPACE
class QItemSelection;
class QLabel;
class QLineEdit;
class QMenu;
class QModelIndex;
class QPushButton;
class QSortFilterProxyModel;
class QTableView;
QT_END_NAMESPACE

/**
 * Address book page - manages sending/receiving addresses.
 *
 * Shows a table of addresses with labels. Supports:
 * - Adding new addresses (receiving) or contacts (sending)
 * - Editing labels
 * - Copying addresses to clipboard
 * - Exporting to CSV
 * - QR code display
 */
class AddressBookPage : public QDialog
{
    Q_OBJECT

public:
    /**
     * Address book tabs.
     */
    enum Tabs {
        SendingTab = 0,
        ReceivingTab = 1
    };

    /**
     * Return mode for address selection dialogs.
     */
    enum Mode {
        ForSelection,  // Return selected address
        ForEditing     // Allow editing, no return value
    };

    explicit AddressBookPage(const gui::PlatformStyle* platformStyle, Mode mode,
                            Tabs tab, QWidget* parent = nullptr);
    ~AddressBookPage();

    /**
     * Set the wallet model.
     */
    void setModel(WalletModel* model);

    /**
     * Get the selected address.
     */
    const QString& getReturnValue() const { return m_returnValue; }

public Q_SLOTS:
    /**
     * Export address list to CSV.
     */
    void exportClicked();

Q_SIGNALS:
    /**
     * Emitted when sending to an address.
     */
    void sendCoins(const QString& address);

private Q_SLOTS:
    void on_newAddress_clicked();
    void on_copyAddress_clicked();
    void on_deleteAddress_clicked();
    void on_showQRCode_clicked();
    void on_exportButton_clicked();
    void onSelectionChanged(const QItemSelection& selected,
                           const QItemSelection& deselected);
    void onDoubleClicked(const QModelIndex& index);
    void contextualMenu(const QPoint& point);
    void selectNewAddress(const QModelIndex& parent, int start, int end);

private:
    Mode m_mode;
    Tabs m_tab;
    QString m_returnValue;

    WalletModel* m_model{nullptr};
    gui::AddressTableModel* m_addressModel{nullptr};
    QSortFilterProxyModel* m_proxyModel{nullptr};

    const gui::PlatformStyle* m_platformStyle;

    // UI elements
    QTableView* m_tableView{nullptr};
    QLineEdit* m_searchEdit{nullptr};
    QPushButton* m_newAddressButton{nullptr};
    QPushButton* m_copyAddressButton{nullptr};
    QPushButton* m_deleteAddressButton{nullptr};
    QPushButton* m_showQRCodeButton{nullptr};
    QPushButton* m_exportButton{nullptr};
    QPushButton* m_closeButton{nullptr};
    QLabel* m_labelExplanation{nullptr};
    QMenu* m_contextMenu{nullptr};

    void createUI();
    void createActions();
    void updateButtons();
    QModelIndexList getSelectedRows() const;
};

#endif // INTCOIN_QT_ADDRESSBOOKPAGE_H
