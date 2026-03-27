// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/models/lightningpaymentmodel.h>
#include <qt/intcoinamount.h>

#include <util/logging.h>

#include <QBrush>
#include <QColor>
#include <QDateTime>
#include <QIcon>
#include <QWidget>

#include <algorithm>

namespace gui {

LightningPaymentModel::LightningPaymentModel(INodeInterface* nodeInterface, QWidget* parent)
    : QAbstractTableModel(parent)
    , m_nodeInterface(nodeInterface)
    , m_refreshTimer(new QTimer(this))
{
    connect(m_refreshTimer, &QTimer::timeout, this, &LightningPaymentModel::onAutoRefresh);
    LOG_DEBUG(logging::Category::NET, "LightningPaymentModel initialized");
}

LightningPaymentModel::~LightningPaymentModel()
{
    if (m_refreshTimer->isActive()) {
        m_refreshTimer->stop();
    }
}

int LightningPaymentModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_filteredRecords.size());
}

int LightningPaymentModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(PaymentColumn::COUNT);
}

QVariant LightningPaymentModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= static_cast<int>(m_filteredRecords.size())) {
        return QVariant();
    }

    const PaymentRecord& record = m_filteredRecords[index.row()];
    PaymentColumn col = static_cast<PaymentColumn>(index.column());

    if (role == Qt::DisplayRole) {
        switch (col) {
        case PaymentColumn::Direction:
            return record.direction == PaymentDirection::SENT ? tr("Sent") : tr("Received");
        case PaymentColumn::Status:
            return formatStatus(record);
        case PaymentColumn::Amount:
            return formatAmount(record.amount);
        case PaymentColumn::Fee:
            return record.fee > 0 ? formatAmount(record.fee) : QString("-");
        case PaymentColumn::Description:
            return QString::fromStdString(record.description);
        case PaymentColumn::Date:
            return formatDate(record.timestamp);
        case PaymentColumn::PaymentHash:
            return QString::fromStdString(record.paymentHash.substr(0, 16) + "...");
        default:
            break;
        }
    } else if (role == Qt::ToolTipRole) {
        switch (col) {
        case PaymentColumn::PaymentHash:
            return QString::fromStdString(record.paymentHash);
        case PaymentColumn::Description:
            return QString::fromStdString(record.description);
        default:
            break;
        }
    } else if (role == Qt::ForegroundRole) {
        if (col == PaymentColumn::Direction) {
            return record.direction == PaymentDirection::SENT
                ? QBrush(QColor(200, 0, 0))
                : QBrush(QColor(0, 180, 0));
        }
        if (col == PaymentColumn::Status) {
            if (record.isFailed) {
                return QBrush(QColor(200, 0, 0));
            }
            if (record.isPending) {
                return QBrush(QColor(200, 150, 0));
            }
            return QBrush(QColor(0, 180, 0));
        }
        if (col == PaymentColumn::Amount) {
            return record.direction == PaymentDirection::SENT
                ? QBrush(QColor(200, 0, 0))
                : QBrush(QColor(0, 180, 0));
        }
    } else if (role == Qt::TextAlignmentRole) {
        if (col == PaymentColumn::Amount || col == PaymentColumn::Fee) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
    }

    return QVariant();
}

QVariant LightningPaymentModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (static_cast<PaymentColumn>(section)) {
    case PaymentColumn::Direction:
        return tr("Direction");
    case PaymentColumn::Status:
        return tr("Status");
    case PaymentColumn::Amount:
        return tr("Amount");
    case PaymentColumn::Fee:
        return tr("Fee");
    case PaymentColumn::Description:
        return tr("Description");
    case PaymentColumn::Date:
        return tr("Date");
    case PaymentColumn::PaymentHash:
        return tr("Payment Hash");
    default:
        return QVariant();
    }
}

void LightningPaymentModel::refresh()
{
    if (!m_nodeInterface || !m_nodeInterface->IsLightningEnabled()) {
        if (!m_allRecords.empty()) {
            beginResetModel();
            m_allRecords.clear();
            m_filteredRecords.clear();
            endResetModel();
            Q_EMIT paymentsUpdated();
        }
        return;
    }

    std::vector<PaymentRecord> newRecords;

    try {
        // Get sent payments
        auto payments = m_nodeInterface->GetLightningPayments(m_includeIncomplete);
        for (const auto& payment : payments) {
            PaymentRecord rec;
            rec.direction = PaymentDirection::SENT;
            rec.paymentHash = payment.paymentHash;
            rec.amount = payment.amount;
            rec.fee = payment.fee;
            rec.description = payment.description;
            rec.timestamp = payment.settledAt > 0 ? payment.settledAt : payment.createdAt;
            rec.isPending = (payment.state == PaymentState::PENDING);
            rec.isFailed = (payment.state == PaymentState::FAILED);
            rec.destination = payment.destination;
            rec.preimage = payment.paymentPreimage;
            newRecords.push_back(std::move(rec));
        }

        // Get received invoices
        auto invoices = m_nodeInterface->GetLightningInvoices(false);
        for (const auto& invoice : invoices) {
            // Only include paid invoices in the payments list
            if (invoice.state != InvoiceState::PAID) {
                continue;
            }

            PaymentRecord rec;
            rec.direction = PaymentDirection::RECEIVED;
            rec.paymentHash = invoice.paymentHash;
            rec.amount = invoice.amountPaid > 0 ? invoice.amountPaid : invoice.amount;
            rec.fee = 0;  // No fee for received payments
            rec.description = invoice.description;
            rec.timestamp = invoice.createdAt;
            rec.isPending = false;
            rec.isFailed = false;
            rec.paymentRequest = invoice.paymentRequest;
            rec.expiresAt = invoice.expiresAt;
            rec.preimage = invoice.preimage;
            newRecords.push_back(std::move(rec));
        }

        // Sort by timestamp (newest first)
        std::sort(newRecords.begin(), newRecords.end(),
            [](const PaymentRecord& a, const PaymentRecord& b) {
                return a.timestamp > b.timestamp;
            });

        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Refreshed payments: %zu total", newRecords.size()));
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to refresh payments: %s", e.what()));
        return;
    }

    m_allRecords = std::move(newRecords);
    applyFilters();

    Q_EMIT paymentsUpdated();
}

const PaymentRecord* LightningPaymentModel::getRecordAtRow(int row) const
{
    if (row < 0 || row >= static_cast<int>(m_filteredRecords.size())) {
        return nullptr;
    }
    return &m_filteredRecords[row];
}

void LightningPaymentModel::setAutoRefreshInterval(int msec)
{
    if (msec <= 0) {
        m_refreshTimer->stop();
    } else {
        m_refreshTimer->start(msec);
    }
}

void LightningPaymentModel::setDirectionFilter(std::optional<PaymentDirection> direction)
{
    m_directionFilter = direction;
    applyFilters();
}

void LightningPaymentModel::setIncludeIncomplete(bool include)
{
    if (m_includeIncomplete != include) {
        m_includeIncomplete = include;
        refresh();  // Need to re-fetch from node
    }
}

void LightningPaymentModel::onAutoRefresh()
{
    refresh();
}

QString LightningPaymentModel::formatStatus(const PaymentRecord& record) const
{
    if (record.isFailed) {
        return tr("Failed");
    }
    if (record.isPending) {
        return tr("Pending");
    }
    return tr("Complete");
}

QString LightningPaymentModel::formatDate(int64_t timestamp) const
{
    if (timestamp <= 0) {
        return QString("-");
    }
    return QDateTime::fromSecsSinceEpoch(timestamp).toString("yyyy-MM-dd hh:mm");
}

QString LightningPaymentModel::formatAmount(int64_t amount) const
{
    return INTcoinAmount::Format(amount);
}

void LightningPaymentModel::applyFilters()
{
    beginResetModel();

    m_filteredRecords.clear();
    for (const auto& record : m_allRecords) {
        // Direction filter
        if (m_directionFilter.has_value() && record.direction != m_directionFilter.value()) {
            continue;
        }

        m_filteredRecords.push_back(record);
    }

    endResetModel();
}

} // namespace gui
