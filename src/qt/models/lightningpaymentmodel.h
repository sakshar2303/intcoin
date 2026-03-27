// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_LIGHTNINGPAYMENTMODEL_H
#define INTCOIN_QT_MODELS_LIGHTNINGPAYMENTMODEL_H

#include <qt/nodeinterface.h>

#include <QAbstractTableModel>
#include <QTimer>

#include <variant>
#include <vector>

namespace gui {

/**
 * Column indices for Lightning payment/invoice table.
 */
enum class PaymentColumn {
    Direction = 0,
    Status,
    Amount,
    Fee,
    Description,
    Date,
    PaymentHash,
    COUNT
};

/**
 * Direction of Lightning payment.
 */
enum class PaymentDirection {
    SENT,
    RECEIVED
};

/**
 * Combined payment/invoice record for unified display.
 */
struct PaymentRecord {
    PaymentDirection direction;
    std::string paymentHash;
    int64_t amount{0};
    int64_t fee{0};
    std::string description;
    int64_t timestamp{0};
    bool isPending{false};
    bool isFailed{false};

    // For invoices
    std::string paymentRequest;
    int64_t expiresAt{0};

    // For payments
    std::string destination;
    std::string preimage;
};

/**
 * Table model for Lightning payments and invoices.
 *
 * Displays combined view of sent payments and received invoices.
 */
class LightningPaymentModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    explicit LightningPaymentModel(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~LightningPaymentModel() override;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    /** Refresh payment data from node */
    void refresh();

    /** Get record at row */
    const PaymentRecord* getRecordAtRow(int row) const;

    /** Set auto-refresh interval in milliseconds (0 to disable) */
    void setAutoRefreshInterval(int msec);

    /** Filter by direction (nullopt = show all) */
    void setDirectionFilter(std::optional<PaymentDirection> direction);

    /** Include failed/incomplete payments */
    void setIncludeIncomplete(bool include);

Q_SIGNALS:
    /** Emitted when payment data changes */
    void paymentsUpdated();

private Q_SLOTS:
    void onAutoRefresh();

private:
    QString formatStatus(const PaymentRecord& record) const;
    QString formatDate(int64_t timestamp) const;
    QString formatAmount(int64_t amount) const;
    void applyFilters();

    INodeInterface* m_nodeInterface{nullptr};
    std::vector<PaymentRecord> m_allRecords;
    std::vector<PaymentRecord> m_filteredRecords;
    QTimer* m_refreshTimer{nullptr};

    std::optional<PaymentDirection> m_directionFilter;
    bool m_includeIncomplete{true};
};

} // namespace gui

#endif // INTCOIN_QT_MODELS_LIGHTNINGPAYMENTMODEL_H
