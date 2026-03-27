// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WIDGETS_TRANSACTIONFILTERWIDGET_H
#define INTCOIN_QT_WIDGETS_TRANSACTIONFILTERWIDGET_H

#include <consensus/amount.h>

#include <QWidget>
#include <QDateTime>
#include <QStringList>

class QComboBox;
class QDateEdit;
class QLineEdit;
class QPushButton;

namespace gui {

/**
 * Widget for filtering transaction history.
 *
 * Provides date range, type, amount, and search filters.
 */
class TransactionFilterWidget : public QWidget
{
    Q_OBJECT

public:
    explicit TransactionFilterWidget(QWidget* parent = nullptr);
    ~TransactionFilterWidget() override = default;

    /** Get current date range filter */
    QDateTime dateFrom() const;
    QDateTime dateTo() const;

    /** Get current type filter (empty = all types) */
    QStringList typeFilter() const;

    /** Get current minimum amount filter (0 = no filter) */
    CAmount minAmount() const;

    /** Get current search text */
    QString searchText() const;

    /** Clear all filters */
    void clearFilters();

Q_SIGNALS:
    /** Emitted when any filter changes */
    void filtersChanged();

private Q_SLOTS:
    void onDateRangeChanged();
    void onTypeChanged();
    void onAmountChanged();
    void onSearchChanged();
    void onClearClicked();

private:
    void setupUI();

    // Date range
    QComboBox* m_dateRangeCombo{nullptr};
    QDateEdit* m_dateFrom{nullptr};
    QDateEdit* m_dateTo{nullptr};

    // Type filter
    QComboBox* m_typeCombo{nullptr};

    // Amount filter
    QComboBox* m_amountCombo{nullptr};

    // Search
    QLineEdit* m_searchEdit{nullptr};

    // Clear button
    QPushButton* m_clearBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_WIDGETS_TRANSACTIONFILTERWIDGET_H
