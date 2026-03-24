// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_RECENTREQUESTSTABLEMODEL_H
#define INTCOIN_QT_RECENTREQUESTSTABLEMODEL_H

#include <QAbstractTableModel>
#include <QDateTime>
#include <QStringList>

#include <vector>

class WalletModel;

namespace gui {

/**
 * Payment request entry for recent requests table.
 */
struct RecentRequestEntry
{
    int64_t id{0};              // Unique ID
    QDateTime date;             // Request creation date
    QString address;            // Receiving address
    QString label;              // Label/description
    int64_t amount{0};          // Requested amount (0 = any)
    QString message;            // Optional message

    // Serialization for persistence
    static const int CURRENT_VERSION = 1;
};

/**
 * Qt model for recent payment requests.
 *
 * Displays payment requests created by the user for receiving payments.
 * Supports creating new requests, displaying QR codes, and copying URIs.
 */
class RecentRequestsTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    /**
     * Column indices.
     */
    enum ColumnIndex {
        Date = 0,
        Label,
        Amount,
        Message,
        ColumnCount
    };

    /**
     * Custom roles.
     */
    enum Roles {
        IdRole = Qt::UserRole,
        AddressRole,
        LabelRole,
        AmountRole,
        MessageRole,
        DateRole
    };

    explicit RecentRequestsTableModel(WalletModel* parent);
    ~RecentRequestsTableModel();

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    /**
     * Add a new payment request.
     *
     * @param address Receiving address
     * @param label Label/description
     * @param amount Requested amount (0 = any)
     * @param message Optional message
     * @return Row index of new entry
     */
    int addNewRequest(const QString& address, const QString& label,
                      int64_t amount, const QString& message);

    /**
     * Remove a payment request.
     *
     * @param row Row index to remove
     * @return true if removed
     */
    bool removeRow(int row);

    /**
     * Remove multiple payment requests.
     */
    bool removeRows(int row, int count, const QModelIndex& parent = QModelIndex()) override;

    /**
     * Get entry at row.
     */
    const RecentRequestEntry* getEntryAt(int row) const;

    /**
     * Get entry by ID.
     */
    const RecentRequestEntry* getEntryById(int64_t id) const;

    /**
     * Clear all requests.
     */
    void clear();

    /**
     * Sort the model.
     */
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

public Q_SLOTS:
    /**
     * Load requests from persistent storage.
     */
    void loadFromSettings();

    /**
     * Save requests to persistent storage.
     */
    void saveToSettings();

private:
    WalletModel* m_walletModel{nullptr};
    std::vector<RecentRequestEntry> m_entries;
    QStringList m_columns;
    int64_t m_nextId{1};

    void updateDisplayUnit();
};

} // namespace gui

#endif // INTCOIN_QT_RECENTREQUESTSTABLEMODEL_H
