// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/exportkeysdialog.h>
#include <qt/guiconstants.h>
#include <qt/nodeinterface.h>

#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QCheckBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextStream>
#include <QVBoxLayout>

namespace gui {

ExportKeysDialog::ExportKeysDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Export Private Keys"));
    setMinimumWidth(500);
    setupUI();
}

void ExportKeysDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Severe warning
    QLabel* warningLabel = new QLabel(
        tr("<b>DANGER:</b> This will export your private keys in PLAIN TEXT. "
           "Anyone who sees this file can steal ALL your coins!\n\n"
           "Only use this for secure backup or migration purposes."), this);
    warningLabel->setWordWrap(true);
    warningLabel->setStyleSheet(
        QString("background-color: %1; color: white; padding: 12px; border-radius: 6px;")
        .arg(colors::ERROR_BG));
    mainLayout->addWidget(warningLabel);

    mainLayout->addSpacing(12);

    // Description
    QLabel* descLabel = new QLabel(
        tr("Private keys will be exported as hex strings. "
           "Store this file securely and delete it after use."), this);
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    mainLayout->addSpacing(12);

    // Options
    m_includeLabels = new QCheckBox(tr("Include address labels"), this);
    m_includeLabels->setChecked(true);
    mainLayout->addWidget(m_includeLabels);

    mainLayout->addSpacing(12);

    // Path selection
    QLabel* pathLabel = new QLabel(tr("Export to:"), this);
    mainLayout->addWidget(pathLabel);

    QHBoxLayout* pathLayout = new QHBoxLayout();
    m_pathEdit = new QLineEdit(this);
    m_pathEdit->setPlaceholderText(tr("Select export location..."));

    // Default to documents folder
    QString defaultPath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    m_pathEdit->setText(QString("%1/intcoin-keys-%2.txt").arg(defaultPath, timestamp));

    pathLayout->addWidget(m_pathEdit);

    QPushButton* browseBtn = new QPushButton(tr("Browse..."), this);
    connect(browseBtn, &QPushButton::clicked, this, &ExportKeysDialog::onBrowse);
    pathLayout->addWidget(browseBtn);

    mainLayout->addLayout(pathLayout);

    mainLayout->addStretch();

    // Buttons
    QDialogButtonBox* buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Export Keys"));
    buttonBox->button(QDialogButtonBox::Ok)->setStyleSheet(
        QString("background-color: %1; color: white;").arg(colors::ERROR_BG));
    connect(buttonBox, &QDialogButtonBox::accepted, this, &ExportKeysDialog::onExport);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(buttonBox);
}

void ExportKeysDialog::onBrowse()
{
    QString path = QFileDialog::getSaveFileName(this,
        tr("Export Private Keys"),
        m_pathEdit->text(),
        tr("Text Files (*.txt);;All Files (*)"));

    if (!path.isEmpty()) {
        m_pathEdit->setText(path);
    }
}

void ExportKeysDialog::onExport()
{
    QString destPath = m_pathEdit->text().trimmed();
    if (destPath.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please select an export location."));
        return;
    }

    // Final confirmation
    QMessageBox::StandardButton reply = QMessageBox::warning(this,
        tr("Confirm Export"),
        tr("Are you ABSOLUTELY SURE you want to export your private keys?\n\n"
           "This file will contain everything needed to spend your coins. "
           "Anyone who obtains this file can steal your entire balance.\n\n"
           "Only proceed if you understand the risks."),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);

    if (reply != QMessageBox::Yes) {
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

    // Check if wallet is locked
    if (walletMgr->IsLocked()) {
        QMessageBox::warning(this, tr("Wallet Locked"),
            tr("Please unlock your wallet before exporting keys."));
        return;
    }

    LOG_WARNING(logging::Category::WALLET,
        "Private keys export initiated - security sensitive operation");

    try {
        QFile file(destPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QMessageBox::critical(this, tr("Error"),
                tr("Could not open file for writing."));
            return;
        }

        QTextStream out(&file);

        // Header
        out << "# INTcoin Private Key Export\n";
        out << "# Generated: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        out << "# WARNING: Keep this file secure! Delete after use.\n";
        out << "#\n";
        out << "# Format: ";
        if (m_includeLabels->isChecked()) {
            out << "Address, Label, Private Key (hex)\n";
        } else {
            out << "Address, Private Key (hex)\n";
        }
        out << "#\n\n";

        // Export keys
        auto addresses = walletMgr->ListAddresses();
        int exportedCount = 0;

        for (const auto& addrInfo : addresses) {
            std::string privKeyHex = walletMgr->DumpPrivKey(addrInfo.address);
            if (!privKeyHex.empty()) {
                out << QString::fromStdString(addrInfo.address);
                if (m_includeLabels->isChecked()) {
                    out << ", " << QString::fromStdString(addrInfo.label);
                }
                out << ", " << QString::fromStdString(privKeyHex) << "\n";
                exportedCount++;
            }
        }

        file.close();

        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Exported %d private keys to: %s",
                exportedCount, destPath.toStdString().c_str()));

        QMessageBox::information(this, tr("Export Complete"),
            tr("Exported %1 private key(s) to:\n%2\n\n"
               "IMPORTANT: Secure this file immediately and delete it after use!")
            .arg(exportedCount).arg(destPath));

        accept();

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Private key export failed: %s", e.what()));
        QMessageBox::critical(this, tr("Export Failed"),
            tr("Could not export keys:\n%1").arg(QString::fromStdString(e.what())));
    }
}

} // namespace gui
