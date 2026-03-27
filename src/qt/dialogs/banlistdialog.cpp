// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/banlistdialog.h>
#include <qt/guiconstants.h>
#include <qt/nodeinterface.h>

#include <util/logging.h>

#include <QDateTime>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace gui {

BanListDialog::BanListDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Banned Peers"));
    setMinimumSize(600, 400);
    setupUI();
    refresh();
}

void BanListDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Info label
    QLabel* infoLabel = new QLabel(tr("Banned addresses cannot connect to your node."), this);
    infoLabel->setStyleSheet("color: gray;");
    mainLayout->addWidget(infoLabel);

    // Table
    m_table = new QTableWidget(this);
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels({tr("Address"), tr("Banned Until"), tr("Reason")});
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &BanListDialog::onSelectionChanged);
    mainLayout->addWidget(m_table);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    QPushButton* addBtn = new QPushButton(tr("Add Ban..."), this);
    connect(addBtn, &QPushButton::clicked, this, &BanListDialog::onAdd);
    buttonLayout->addWidget(addBtn);

    m_unbanBtn = new QPushButton(tr("Remove Ban"), this);
    m_unbanBtn->setEnabled(false);
    connect(m_unbanBtn, &QPushButton::clicked, this, &BanListDialog::onUnban);
    buttonLayout->addWidget(m_unbanBtn);

    m_clearAllBtn = new QPushButton(tr("Clear All Bans"), this);
    m_clearAllBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; }").arg(colors::WARNING_BG));
    connect(m_clearAllBtn, &QPushButton::clicked, this, &BanListDialog::onClearAll);
    buttonLayout->addWidget(m_clearAllBtn);

    buttonLayout->addStretch();

    QPushButton* refreshBtn = new QPushButton(tr("Refresh"), this);
    connect(refreshBtn, &QPushButton::clicked, this, &BanListDialog::refresh);
    buttonLayout->addWidget(refreshBtn);

    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeBtn);

    mainLayout->addLayout(buttonLayout);
}

void BanListDialog::refresh()
{
    if (!m_nodeInterface) return;

    m_table->setRowCount(0);

    try {
        auto bannedPeers = m_nodeInterface->GetBannedPeers();

        for (const auto& [address, bannedUntil] : bannedPeers) {
            int row = m_table->rowCount();
            m_table->insertRow(row);
            m_table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(address)));

            QString untilStr;
            if (bannedUntil == 0) {
                untilStr = tr("Permanent");
            } else {
                QDateTime until = QDateTime::fromSecsSinceEpoch(bannedUntil);
                untilStr = until.toString(Qt::ISODate);
            }
            m_table->setItem(row, 1, new QTableWidgetItem(untilStr));
            m_table->setItem(row, 2, new QTableWidgetItem(QString()));  // Reason not in interface
        }

        m_clearAllBtn->setEnabled(m_table->rowCount() > 0);

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to get ban list: %s", e.what()));
    }
}

void BanListDialog::onUnban()
{
    int row = m_table->currentRow();
    if (row < 0) return;

    QString address = m_table->item(row, 0)->text();

    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Remove Ban"),
        tr("Are you sure you want to unban %1?").arg(address),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) return;

    if (m_nodeInterface) {
        try {
            if (m_nodeInterface->UnbanPeer(address.toStdString())) {
                LOG_INFO(logging::Category::NET,
                    logging::FormatLogMessage("Peer unbanned by user: %s", address.toStdString().c_str()));
                refresh();
            } else {
                QMessageBox::critical(this, tr("Error"),
                    tr("Failed to unban peer."));
            }
        } catch (const std::exception& e) {
            QMessageBox::critical(this, tr("Error"),
                tr("Failed to unban peer: %1").arg(QString::fromStdString(e.what())));
        }
    }
}

void BanListDialog::onClearAll()
{
    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Clear All Bans"),
        tr("Are you sure you want to remove all bans?\n\nThis will allow all previously banned peers to reconnect."),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) return;

    if (m_nodeInterface) {
        try {
            // Clear all bans by getting and unbanning each one
            auto bannedPeers = m_nodeInterface->GetBannedPeers();
            for (const auto& [address, _] : bannedPeers) {
                m_nodeInterface->UnbanPeer(address);
            }
            LOG_INFO(logging::Category::NET, "All bans cleared by user");
            refresh();
        } catch (const std::exception& e) {
            QMessageBox::critical(this, tr("Error"),
                tr("Failed to clear bans: %1").arg(QString::fromStdString(e.what())));
        }
    }
}

void BanListDialog::onAdd()
{
    bool ok;
    QString address = QInputDialog::getText(this, tr("Add Ban"),
        tr("Enter IP address or subnet to ban (e.g., 192.168.1.1 or 192.168.0.0/16):"),
        QLineEdit::Normal, QString(), &ok);

    if (!ok || address.isEmpty()) return;

    // Ask for duration
    QStringList durations;
    durations << tr("1 hour") << tr("24 hours") << tr("1 week") << tr("Permanent");
    QString duration = QInputDialog::getItem(this, tr("Ban Duration"),
        tr("Select ban duration:"), durations, 1, false, &ok);

    if (!ok) return;

    int banTime = 0;  // 0 = permanent
    if (duration == tr("1 hour")) banTime = 3600;
    else if (duration == tr("24 hours")) banTime = 86400;
    else if (duration == tr("1 week")) banTime = 604800;

    if (m_nodeInterface) {
        try {
            if (m_nodeInterface->BanPeer(address.toStdString(), banTime)) {
                LOG_INFO(logging::Category::NET,
                    logging::FormatLogMessage("Peer banned by user: %s, duration=%ds",
                        address.toStdString().c_str(), banTime));
                refresh();
            } else {
                QMessageBox::critical(this, tr("Error"),
                    tr("Failed to ban address."));
            }
        } catch (const std::exception& e) {
            QMessageBox::critical(this, tr("Error"),
                tr("Failed to ban address: %1").arg(QString::fromStdString(e.what())));
        }
    }
}

void BanListDialog::onSelectionChanged()
{
    m_unbanBtn->setEnabled(m_table->currentRow() >= 0);
}

} // namespace gui
