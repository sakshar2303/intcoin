// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/overviewpage.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/platformstyle.h>
#include <qt/transactionfilterproxy.h>
#include <qt/transactiontablemodel.h>

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QPushButton>
#include <QSpacerItem>
#include <QVBoxLayout>

namespace gui {

OverviewPage::OverviewPage(QWidget* parent)
    : QWidget(parent)
{
    SetupUI();
}

void OverviewPage::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    mainLayout_ = new QVBoxLayout(this);
    mainLayout_->setContentsMargins(style->Margin(), style->Margin(),
                                    style->Margin(), style->Margin());
    mainLayout_->setSpacing(style->Spacing() * 2);

    // Balance card
    QFrame* balanceCard = new QFrame(this);
    balanceCard->setObjectName("balanceCard");
    balanceCard->setFrameShape(QFrame::StyledPanel);

    QVBoxLayout* balanceLayout = new QVBoxLayout(balanceCard);
    balanceLayout->setContentsMargins(style->Padding() * 2, style->Padding() * 2,
                                      style->Padding() * 2, style->Padding() * 2);

    // Balance title
    balanceTitleLabel_ = new QLabel(tr("Available Balance"), balanceCard);
    balanceTitleLabel_->setObjectName("secondaryLabel");
    balanceLayout->addWidget(balanceTitleLabel_);

    // Main balance
    balanceLabel_ = new QLabel("0.0000 INT", balanceCard);
    balanceLabel_->setObjectName("balanceLabel");
    QFont balanceFont = balanceLabel_->font();
    balanceFont.setPointSize(fonts::SIZE_BALANCE);
    balanceFont.setBold(true);
    balanceLabel_->setFont(balanceFont);
    balanceLayout->addWidget(balanceLabel_);

    // Sub-balances grid
    QGridLayout* subBalanceLayout = new QGridLayout();
    subBalanceLayout->setSpacing(style->Spacing());

    QLabel* unconfirmedTitle = new QLabel(tr("Pending:"), balanceCard);
    unconfirmedTitle->setObjectName("secondaryLabel");
    unconfirmedLabel_ = new QLabel("0.0000 INT", balanceCard);

    QLabel* immatureTitle = new QLabel(tr("Immature:"), balanceCard);
    immatureTitle->setObjectName("secondaryLabel");
    immatureLabel_ = new QLabel("0.0000 INT", balanceCard);

    QLabel* totalTitle = new QLabel(tr("Total:"), balanceCard);
    totalTitle->setObjectName("secondaryLabel");
    totalLabel_ = new QLabel("0.0000 INT", balanceCard);
    QFont totalFont = totalLabel_->font();
    totalFont.setBold(true);
    totalLabel_->setFont(totalFont);

    subBalanceLayout->addWidget(unconfirmedTitle, 0, 0);
    subBalanceLayout->addWidget(unconfirmedLabel_, 0, 1);
    subBalanceLayout->addWidget(immatureTitle, 0, 2);
    subBalanceLayout->addWidget(immatureLabel_, 0, 3);
    subBalanceLayout->addWidget(totalTitle, 1, 0);
    subBalanceLayout->addWidget(totalLabel_, 1, 1);
    subBalanceLayout->setColumnStretch(4, 1);

    balanceLayout->addLayout(subBalanceLayout);

    // Action buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->setSpacing(style->Spacing());

    QPushButton* sendButton = new QPushButton(tr("Send"), balanceCard);
    sendButton->setObjectName("primaryButton");
    connect(sendButton, &QPushButton::clicked, this, &OverviewPage::sendCoinsClicked);

    QPushButton* receiveButton = new QPushButton(tr("Receive"), balanceCard);
    connect(receiveButton, &QPushButton::clicked, this, &OverviewPage::receiveCoinsClicked);

    buttonLayout->addWidget(sendButton);
    buttonLayout->addWidget(receiveButton);
    buttonLayout->addStretch();

    balanceLayout->addLayout(buttonLayout);
    mainLayout_->addWidget(balanceCard);

    // Recent transactions section
    recentTxLabel_ = new QLabel(tr("Recent Transactions"), this);
    recentTxLabel_->setObjectName("titleLabel");
    QFont titleFont = recentTxLabel_->font();
    titleFont.setPointSize(fonts::SIZE_TITLE);
    titleFont.setBold(true);
    recentTxLabel_->setFont(titleFont);
    mainLayout_->addWidget(recentTxLabel_);

    recentTxView_ = new QListView(this);
    recentTxView_->setAlternatingRowColors(true);
    recentTxView_->setSelectionMode(QAbstractItemView::SingleSelection);
    recentTxView_->setMinimumHeight(200);
    mainLayout_->addWidget(recentTxView_, 1);

    // Status bar at bottom
    QHBoxLayout* statusLayout = new QHBoxLayout();
    statusLayout->setSpacing(style->Spacing() * 3);

    syncStatusLabel_ = new QLabel(tr("Synchronizing..."), this);
    syncStatusLabel_->setObjectName("secondaryLabel");

    networkStatusLabel_ = new QLabel(tr("0 connections"), this);
    networkStatusLabel_->setObjectName("secondaryLabel");

    miningStatusLabel_ = new QLabel(this);
    miningStatusLabel_->setObjectName("secondaryLabel");
    miningStatusLabel_->setVisible(false);

    statusLayout->addWidget(syncStatusLabel_);
    statusLayout->addWidget(networkStatusLabel_);
    statusLayout->addWidget(miningStatusLabel_);
    statusLayout->addStretch();

    mainLayout_->addLayout(statusLayout);

    setLayout(mainLayout_);
}

void OverviewPage::SetTransactionModel(TransactionTableModel* model)
{
    txModel_ = model;
    if (model) {
        // Create filter proxy to limit displayed transactions
        if (!txFilterProxy_) {
            txFilterProxy_ = new TransactionFilterProxy(this);
        }
        txFilterProxy_->setSourceModel(model);
        txFilterProxy_->SetLimit(MAX_RECENT_TRANSACTIONS);
        txFilterProxy_->setDynamicSortFilter(true);
        txFilterProxy_->setSortRole(Qt::EditRole);
        txFilterProxy_->sort(TransactionTableModel::Date, Qt::DescendingOrder);

        recentTxView_->setModel(txFilterProxy_);
    }
}

void OverviewPage::SetDisplayUnit(UnitDisplayType unit)
{
    displayUnit_ = unit;
    UpdateBalanceDisplay();
}

void OverviewPage::SetPrivacyMode(bool enabled)
{
    if (privacyMode_ != enabled) {
        privacyMode_ = enabled;
        UpdateBalanceDisplay();
    }
}

void OverviewPage::SetBalance(CAmount balance, CAmount unconfirmedBalance,
                              CAmount immatureBalance, CAmount watchOnlyBalance)
{
    balance_ = balance;
    unconfirmedBalance_ = unconfirmedBalance;
    immatureBalance_ = immatureBalance;
    watchOnlyBalance_ = watchOnlyBalance;
    UpdateBalanceDisplay();
}

void OverviewPage::SetSyncProgress(int progress, int blocksRemaining)
{
    if (progress >= 100) {
        syncStatusLabel_->setText(tr("Synchronized"));
    } else {
        syncStatusLabel_->setText(
            tr("Synchronizing... %1% (%2 blocks remaining)")
                .arg(progress)
                .arg(blocksRemaining)
        );
    }
}

void OverviewPage::SetNetworkStatus(int connected, int inbound, int outbound)
{
    if (connected == 0) {
        networkStatusLabel_->setText(tr("No connections"));
        networkStatusLabel_->setStyleSheet(QString("color: %1;").arg(colors::WARNING));
    } else {
        networkStatusLabel_->setText(
            tr("%1 connections (%2 in, %3 out)")
                .arg(connected)
                .arg(inbound)
                .arg(outbound)
        );
        networkStatusLabel_->setStyleSheet("");
    }
}

void OverviewPage::SetMiningStatus(bool mining, double hashRate, int blocksMined)
{
    if (mining) {
        miningStatusLabel_->setText(
            tr("Mining: %1 | %2 blocks found")
                .arg(FormatHashRate(hashRate))
                .arg(blocksMined)
        );
        miningStatusLabel_->setVisible(true);
    } else {
        miningStatusLabel_->setVisible(false);
    }
}

void OverviewPage::Refresh()
{
    UpdateBalanceDisplay();
    if (txModel_) {
        txModel_->Refresh();
    }
}

void OverviewPage::UpdateBalanceDisplay()
{
    if (privacyMode_) {
        // Mask all balance values in privacy mode
        balanceLabel_->setText(MASKED_BALANCE);
        unconfirmedLabel_->setText(MASKED_BALANCE);
        immatureLabel_->setText(MASKED_BALANCE);
        totalLabel_->setText(MASKED_BALANCE);
    } else {
        balanceLabel_->setText(FormatBalance(balance_));
        unconfirmedLabel_->setText(FormatBalance(unconfirmedBalance_));
        immatureLabel_->setText(FormatBalance(immatureBalance_));

        CAmount total = balance_ + unconfirmedBalance_ + immatureBalance_;
        totalLabel_->setText(FormatBalance(total));
    }
}

QString OverviewPage::FormatBalance(CAmount amount) const
{
    return INTcoinAmount::FormatWithUnit(amount, displayUnit_);
}

} // namespace gui
