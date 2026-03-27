// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/debuginfodialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/nodeinterface.h>

#include <sync/syncman.h>
#include <wallet/walletmanager.h>
#include <version.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSysInfo>
#include <QVBoxLayout>

namespace gui {

DebugInfoDialog::DebugInfoDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Debug Information"));
    setMinimumSize(600, 500);
    setupUI();
    onRefresh();
}

void DebugInfoDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Description
    QLabel* descLabel = new QLabel(
        tr("This information can be helpful when reporting issues. "
           "Sensitive data (private keys, seeds) is NOT included."), this);
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    // Report text
    m_reportText = new QPlainTextEdit(this);
    m_reportText->setReadOnly(true);
    m_reportText->setFont(GetMonospaceFont());
    m_reportText->setLineWrapMode(QPlainTextEdit::NoWrap);
    mainLayout->addWidget(m_reportText);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    QPushButton* copyBtn = new QPushButton(tr("Copy to Clipboard"), this);
    connect(copyBtn, &QPushButton::clicked, this, &DebugInfoDialog::onCopyToClipboard);
    buttonLayout->addWidget(copyBtn);

    QPushButton* saveBtn = new QPushButton(tr("Save to File..."), this);
    connect(saveBtn, &QPushButton::clicked, this, &DebugInfoDialog::onSaveToFile);
    buttonLayout->addWidget(saveBtn);

    QPushButton* refreshBtn = new QPushButton(tr("Refresh"), this);
    connect(refreshBtn, &QPushButton::clicked, this, &DebugInfoDialog::onRefresh);
    buttonLayout->addWidget(refreshBtn);

    buttonLayout->addStretch();

    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeBtn);

    mainLayout->addLayout(buttonLayout);
}

void DebugInfoDialog::onCopyToClipboard()
{
    QApplication::clipboard()->setText(m_reportText->toPlainText());
    QMessageBox::information(this, tr("Copied"),
        tr("Debug information copied to clipboard."));
}

void DebugInfoDialog::onSaveToFile()
{
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    QString defaultName = QString("intcoin-debug-%1.txt").arg(timestamp);

    QString path = QFileDialog::getSaveFileName(this,
        tr("Save Debug Information"),
        defaultName,
        tr("Text Files (*.txt);;All Files (*)"));

    if (path.isEmpty()) return;

    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        out << m_reportText->toPlainText();
        file.close();
        QMessageBox::information(this, tr("Saved"),
            tr("Debug information saved to:\n%1").arg(path));
    } else {
        QMessageBox::critical(this, tr("Error"),
            tr("Could not save file."));
    }
}

void DebugInfoDialog::onRefresh()
{
    m_reportText->setPlainText(generateReport());
}

QString DebugInfoDialog::generateReport() const
{
    QString report;
    QString timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

    report += "=== INTcoin Debug Information ===\n";
    report += QString("Generated: %1\n").arg(timestamp);
    report += "\n";

    report += getSystemInfo();
    report += "\n";

    report += getNodeInfo();
    report += "\n";

    report += getNetworkInfo();
    report += "\n";

    report += getMempoolInfo();
    report += "\n";

    report += getWalletInfo();
    report += "\n";

    report += getConfigInfo();

    return report;
}

QString DebugInfoDialog::getSystemInfo() const
{
    QString info;
    info += "[System]\n";
    info += QString("OS: %1 %2\n").arg(QSysInfo::productType()).arg(QSysInfo::productVersion());
    info += QString("Kernel: %1\n").arg(QSysInfo::kernelVersion());
    info += QString("CPU Architecture: %1\n").arg(QSysInfo::currentCpuArchitecture());
    info += QString("Qt Version: %1\n").arg(qVersion());
    info += QString("Application: %1 %2\n").arg(gui::APP_NAME).arg(QString::fromStdString(version::GetVersionString()));
    return info;
}

QString DebugInfoDialog::getNodeInfo() const
{
    QString info;
    info += "[Node]\n";

    if (!m_nodeInterface) {
        info += "Node: Not available\n";
        return info;
    }

    auto blockchainInfo = m_nodeInterface->GetBlockchainInfo();
    auto syncProgress = m_nodeInterface->GetSyncProgress();

    info += QString("Mode: %1\n").arg(m_nodeInterface->IsLocal() ? "Embedded" : "Remote");
    info += QString("Network: %1\n").arg(QString::fromStdString(blockchainInfo.chain));
    info += QString("Chain Height: %1\n").arg(blockchainInfo.blocks);
    info += QString("Headers: %1\n").arg(blockchainInfo.headers);
    info += QString("Target Height: %1\n").arg(syncProgress.targetHeight);
    info += QString("Sync Progress: %1%\n").arg(static_cast<int>(syncProgress.progress * 100));
    info += QString("Best Block: %1\n").arg(QString::fromStdString(blockchainInfo.bestBlockHash.ToString()));

    if (blockchainInfo.bestBlockTime > 0) {
        QDateTime blockTime = QDateTime::fromSecsSinceEpoch(blockchainInfo.bestBlockTime);
        info += QString("Best Block Time: %1\n").arg(blockTime.toString(Qt::ISODate));
    }

    QString stateStr;
    switch (syncProgress.state) {
        case blocksync::SyncState::IDLE: stateStr = "IDLE"; break;
        case blocksync::SyncState::HEADERS_DOWNLOAD: stateStr = "HEADERS_DOWNLOAD"; break;
        case blocksync::SyncState::BLOCKS_DOWNLOAD: stateStr = "BLOCKS_DOWNLOAD"; break;
        case blocksync::SyncState::COMPLETE: stateStr = "COMPLETE"; break;
    }
    info += QString("Sync State: %1\n").arg(stateStr);

    return info;
}

QString DebugInfoDialog::getNetworkInfo() const
{
    QString info;
    info += "[Network]\n";

    if (!m_nodeInterface) {
        info += "Network: Not available\n";
        return info;
    }

    auto networkInfo = m_nodeInterface->GetNetworkInfo();

    info += QString("Connections: %1 (In: %2, Out: %3)\n")
        .arg(networkInfo.connections)
        .arg(networkInfo.connectionsIn)
        .arg(networkInfo.connectionsOut);
    info += QString("Protocol Version: %1\n").arg(networkInfo.protocolVersion);

    return info;
}

QString DebugInfoDialog::getMempoolInfo() const
{
    QString info;
    info += "[Mempool]\n";

    if (!m_nodeInterface) {
        info += "Mempool: Not available\n";
        return info;
    }

    auto mempoolInfo = m_nodeInterface->GetMempoolInfo();

    info += QString("Size: %1 transactions\n").arg(mempoolInfo.size);
    info += QString("Bytes: %1\n").arg(FormatBytes(mempoolInfo.bytes));

    return info;
}

QString DebugInfoDialog::getWalletInfo() const
{
    QString info;
    info += "[Wallet]\n";

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        info += "Wallet: Not loaded\n";
        return info;
    }

    auto state = m_nodeInterface->GetWalletState();
    QString stateStr;
    switch (state) {
        case wallet::WalletState::UNINITIALIZED: stateStr = "Uninitialized"; break;
        case wallet::WalletState::UNENCRYPTED: stateStr = "Unencrypted"; break;
        case wallet::WalletState::LOCKED: stateStr = "Locked"; break;
        case wallet::WalletState::UNLOCKED: stateStr = "Unlocked"; break;
    }

    info += QString("Encrypted: %1\n").arg(state != wallet::WalletState::UNENCRYPTED ? "Yes" : "No");
    info += QString("State: %1\n").arg(stateStr);

    auto addresses = m_nodeInterface->ListAddresses();
    info += QString("Addresses: %1\n").arg(addresses.size());

    // UTXOs not directly available via INodeInterface, use wallet manager if local
    if (m_nodeInterface->IsLocal()) {
        auto* walletMgr = m_nodeInterface->GetWalletManager();
        if (walletMgr) {
            int currentHeight = m_nodeInterface->GetBlockCount();
            auto utxos = walletMgr->ListUnspent(currentHeight);
            info += QString("UTXOs: %1\n").arg(utxos.size());
        }
    }

    auto balance = m_nodeInterface->GetWalletBalance();
    info += QString("Balance: %1 INT\n").arg(INTcoinAmount::Format(balance.confirmed));
    if (balance.unconfirmed > 0) {
        info += QString("Pending: %1 INT\n").arg(INTcoinAmount::Format(balance.unconfirmed));
    }

    return info;
}

QString DebugInfoDialog::getConfigInfo() const
{
    QString info;
    info += "[Configuration]\n";

    if (!m_nodeInterface) {
        info += "Configuration: Not available\n";
        return info;
    }

    // Config details are only available for local nodes
    if (m_nodeInterface->IsLocal()) {
        // Basic info is available via network info
        auto networkInfo = m_nodeInterface->GetNetworkInfo();
        info += QString("Subversion: %1\n").arg(QString::fromStdString(networkInfo.subversion));
        info += QString("Protocol Version: %1\n").arg(networkInfo.protocolVersion);
    } else {
        info += QString("Mode: Remote RPC\n");
        auto networkInfo = m_nodeInterface->GetNetworkInfo();
        info += QString("Subversion: %1\n").arg(QString::fromStdString(networkInfo.subversion));
    }

    return info;
}

} // namespace gui
