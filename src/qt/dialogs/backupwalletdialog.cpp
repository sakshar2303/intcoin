// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/backupwalletdialog.h>
#include <qt/guiconstants.h>
#include <qt/nodeinterface.h>

#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <filesystem>

namespace gui {

BackupWalletDialog::BackupWalletDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Backup Wallet"));
    setMinimumWidth(500);
    setupUI();
}

void BackupWalletDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Warning
    QLabel* warningLabel = new QLabel(
        tr("<b>Important:</b> This backup contains your private keys. "
           "Anyone with access to this file can spend your coins!"), this);
    warningLabel->setWordWrap(true);
    warningLabel->setStyleSheet(
        QString("background-color: %1; color: %2; padding: 12px; border-radius: 6px;")
        .arg(colors::WARNING_BG).arg(colors::WARNING_TEXT));
    mainLayout->addWidget(warningLabel);

    mainLayout->addSpacing(12);

    // Description
    QLabel* descLabel = new QLabel(
        tr("Select a destination for your wallet backup. "
           "Store this file securely, preferably on an encrypted drive or external storage."), this);
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    mainLayout->addSpacing(12);

    // Path selection
    QLabel* pathLabel = new QLabel(tr("Backup to:"), this);
    mainLayout->addWidget(pathLabel);

    QHBoxLayout* pathLayout = new QHBoxLayout();
    m_pathEdit = new QLineEdit(this);
    m_pathEdit->setPlaceholderText(tr("Select backup location..."));

    // Default to documents folder
    QString defaultPath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_pathEdit->setText(defaultPath + "/intcoin-wallet-backup.dat");

    pathLayout->addWidget(m_pathEdit);

    QPushButton* browseBtn = new QPushButton(tr("Browse..."), this);
    connect(browseBtn, &QPushButton::clicked, this, &BackupWalletDialog::onBrowse);
    pathLayout->addWidget(browseBtn);

    mainLayout->addLayout(pathLayout);

    mainLayout->addStretch();

    // Buttons
    QDialogButtonBox* buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Backup"));
    connect(buttonBox, &QDialogButtonBox::accepted, this, &BackupWalletDialog::onBackup);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(buttonBox);
}

void BackupWalletDialog::onBrowse()
{
    QString path = QFileDialog::getSaveFileName(this,
        tr("Backup Wallet"),
        m_pathEdit->text(),
        tr("Wallet Files (*.dat);;All Files (*)"));

    if (!path.isEmpty()) {
        m_pathEdit->setText(path);
    }
}

void BackupWalletDialog::onBackup()
{
    QString destPath = m_pathEdit->text().trimmed();
    if (destPath.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please select a backup location."));
        return;
    }

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        QMessageBox::critical(this, tr("Error"),
            tr("No wallet is loaded."));
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        QMessageBox::critical(this, tr("Error"),
            tr("Wallet manager not available."));
        return;
    }

    try {
        // Get wallet path and copy
        std::string srcPath = walletMgr->GetWalletPath();
        if (srcPath.empty()) {
            QMessageBox::critical(this, tr("Error"),
                tr("Could not determine wallet path."));
            return;
        }

        // Flush wallet to ensure backup is complete
        walletMgr->Flush();

        // Copy file
        std::filesystem::path src(srcPath);
        std::filesystem::path dst(destPath.toStdString());

        std::filesystem::copy_file(src, dst,
            std::filesystem::copy_options::overwrite_existing);

        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Wallet backup created: %s",
                destPath.toStdString().c_str()));

        QMessageBox::information(this, tr("Backup Complete"),
            tr("Wallet backed up successfully to:\n%1\n\n"
               "Remember to keep this file secure!").arg(destPath));

        accept();

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Wallet backup failed: %s", e.what()));
        QMessageBox::critical(this, tr("Backup Failed"),
            tr("Could not create backup:\n%1").arg(QString::fromStdString(e.what())));
    }
}

} // namespace gui
