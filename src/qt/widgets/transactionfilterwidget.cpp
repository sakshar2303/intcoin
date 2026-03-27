// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/widgets/transactionfilterwidget.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>

#include <util/logging.h>

#include <QComboBox>
#include <QDateEdit>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

TransactionFilterWidget::TransactionFilterWidget(QWidget* parent)
    : QWidget(parent)
{
    setupUI();
    LOG_DEBUG(logging::Category::WALLET, "TransactionFilterWidget initialized");
}

void TransactionFilterWidget::setupUI()
{
    QHBoxLayout* mainLayout = new QHBoxLayout(this);
    mainLayout->setContentsMargins(0, 8, 0, 8);
    mainLayout->setSpacing(16);

    // Date range filter
    QLabel* dateLabel = new QLabel(tr("Date:"), this);
    mainLayout->addWidget(dateLabel);

    m_dateRangeCombo = new QComboBox(this);
    m_dateRangeCombo->addItem(tr("All time"), "all");
    m_dateRangeCombo->addItem(tr("Today"), "today");
    m_dateRangeCombo->addItem(tr("This week"), "week");
    m_dateRangeCombo->addItem(tr("This month"), "month");
    m_dateRangeCombo->addItem(tr("This year"), "year");
    m_dateRangeCombo->addItem(tr("Custom range"), "custom");
    connect(m_dateRangeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &TransactionFilterWidget::onDateRangeChanged);
    mainLayout->addWidget(m_dateRangeCombo);

    m_dateFrom = new QDateEdit(this);
    m_dateFrom->setCalendarPopup(true);
    m_dateFrom->setDate(QDate::currentDate().addMonths(-1));
    m_dateFrom->setVisible(false);
    connect(m_dateFrom, &QDateEdit::dateChanged, this, &TransactionFilterWidget::onDateRangeChanged);
    mainLayout->addWidget(m_dateFrom);

    QLabel* toLabel = new QLabel(tr("to"), this);
    toLabel->setVisible(false);
    mainLayout->addWidget(toLabel);
    // Store for visibility toggle
    m_dateFrom->setProperty("toLabel", QVariant::fromValue(static_cast<QWidget*>(toLabel)));

    m_dateTo = new QDateEdit(this);
    m_dateTo->setCalendarPopup(true);
    m_dateTo->setDate(QDate::currentDate());
    m_dateTo->setVisible(false);
    connect(m_dateTo, &QDateEdit::dateChanged, this, &TransactionFilterWidget::onDateRangeChanged);
    mainLayout->addWidget(m_dateTo);

    mainLayout->addSpacing(8);

    // Type filter
    QLabel* typeLabel = new QLabel(tr("Type:"), this);
    mainLayout->addWidget(typeLabel);

    m_typeCombo = new QComboBox(this);
    m_typeCombo->addItem(tr("All"), "");
    m_typeCombo->addItem(tr("Received"), "receive");
    m_typeCombo->addItem(tr("Sent"), "send");
    m_typeCombo->addItem(tr("Mined"), "generate");
    m_typeCombo->addItem(tr("Immature"), "immature");
    connect(m_typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &TransactionFilterWidget::onTypeChanged);
    mainLayout->addWidget(m_typeCombo);

    mainLayout->addSpacing(8);

    // Amount filter
    QLabel* amountLabel = new QLabel(tr("Min Amount:"), this);
    mainLayout->addWidget(amountLabel);

    m_amountCombo = new QComboBox(this);
    m_amountCombo->addItem(tr("Any"), 0);
    m_amountCombo->addItem(tr("0.01+ INT"), 100);           // 0.01 * COIN
    m_amountCombo->addItem(tr("0.1+ INT"), 1000);           // 0.1 * COIN
    m_amountCombo->addItem(tr("1+ INT"), 10000);            // 1 * COIN
    m_amountCombo->addItem(tr("10+ INT"), 100000);          // 10 * COIN
    m_amountCombo->addItem(tr("100+ INT"), 1000000);        // 100 * COIN
    m_amountCombo->addItem(tr("1000+ INT"), 10000000);      // 1000 * COIN
    connect(m_amountCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &TransactionFilterWidget::onAmountChanged);
    mainLayout->addWidget(m_amountCombo);

    mainLayout->addSpacing(8);

    // Search filter
    QLabel* searchLabel = new QLabel(tr("Search:"), this);
    mainLayout->addWidget(searchLabel);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(tr("Address, label, or txid"));
    m_searchEdit->setMinimumWidth(200);
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::textChanged,
            this, &TransactionFilterWidget::onSearchChanged);
    mainLayout->addWidget(m_searchEdit);

    mainLayout->addStretch();

    // Clear button
    m_clearBtn = new QPushButton(tr("Clear Filters"), this);
    connect(m_clearBtn, &QPushButton::clicked, this, &TransactionFilterWidget::onClearClicked);
    mainLayout->addWidget(m_clearBtn);
}

QDateTime TransactionFilterWidget::dateFrom() const
{
    QString range = m_dateRangeCombo->currentData().toString();

    if (range == "all") {
        return QDateTime();
    }

    QDate today = QDate::currentDate();

    if (range == "today") {
        return QDateTime(today, QTime(0, 0, 0));
    }
    if (range == "week") {
        return QDateTime(today.addDays(-7), QTime(0, 0, 0));
    }
    if (range == "month") {
        return QDateTime(today.addMonths(-1), QTime(0, 0, 0));
    }
    if (range == "year") {
        return QDateTime(today.addYears(-1), QTime(0, 0, 0));
    }
    if (range == "custom") {
        return QDateTime(m_dateFrom->date(), QTime(0, 0, 0));
    }

    return QDateTime();
}

QDateTime TransactionFilterWidget::dateTo() const
{
    QString range = m_dateRangeCombo->currentData().toString();

    if (range == "all") {
        return QDateTime();
    }

    if (range == "custom") {
        return QDateTime(m_dateTo->date(), QTime(23, 59, 59));
    }

    // For preset ranges, use end of today
    return QDateTime(QDate::currentDate(), QTime(23, 59, 59));
}

QStringList TransactionFilterWidget::typeFilter() const
{
    QString type = m_typeCombo->currentData().toString();
    if (type.isEmpty()) {
        return QStringList();
    }
    return QStringList() << type;
}

CAmount TransactionFilterWidget::minAmount() const
{
    return m_amountCombo->currentData().toLongLong();
}

QString TransactionFilterWidget::searchText() const
{
    return m_searchEdit->text().trimmed();
}

void TransactionFilterWidget::clearFilters()
{
    m_dateRangeCombo->setCurrentIndex(0);
    m_typeCombo->setCurrentIndex(0);
    m_amountCombo->setCurrentIndex(0);
    m_searchEdit->clear();

    LOG_DEBUG(logging::Category::WALLET, "Transaction filters cleared");
    Q_EMIT filtersChanged();
}

void TransactionFilterWidget::onDateRangeChanged()
{
    QString range = m_dateRangeCombo->currentData().toString();
    bool showCustom = (range == "custom");

    m_dateFrom->setVisible(showCustom);
    m_dateTo->setVisible(showCustom);

    // Show/hide "to" label
    QWidget* toLabel = m_dateFrom->property("toLabel").value<QWidget*>();
    if (toLabel) {
        toLabel->setVisible(showCustom);
    }

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Date filter changed: %s", range.toStdString().c_str()));
    Q_EMIT filtersChanged();
}

void TransactionFilterWidget::onTypeChanged()
{
    QString type = m_typeCombo->currentData().toString();
    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Type filter changed: %s",
            type.isEmpty() ? "all" : type.toStdString().c_str()));
    Q_EMIT filtersChanged();
}

void TransactionFilterWidget::onAmountChanged()
{
    CAmount amount = m_amountCombo->currentData().toLongLong();
    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Amount filter changed: %lld", static_cast<long long>(amount)));
    Q_EMIT filtersChanged();
}

void TransactionFilterWidget::onSearchChanged()
{
    // Debounce is handled by caller if needed
    Q_EMIT filtersChanged();
}

void TransactionFilterWidget::onClearClicked()
{
    clearFilters();
}

} // namespace gui
