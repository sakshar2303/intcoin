// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/backupwalledialog.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>
#include <qt/walletmodel.h>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

BackupWalletDialog::BackupWalletDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Backup Wallet"));
    setMinimumWidth(500);

    createUI();
}

BackupWalletDialog::~BackupWalletDialog() = default;

void BackupWalletDialog::createUI()
{
    auto* mainLayout = new QVBoxLayout(this);

    // Backup type selection
    auto* typeGroup = new QGroupBox(tr("Backup Type"), this);
    auto* typeLayout = new QVBoxLayout(typeGroup);

    m_radioBackupFile = new QRadioButton(tr("Backup wallet file (wallet.dat)"), this);
    m_radioBackupFile->setChecked(true);
    m_radioBackupFile->setToolTip(
        tr("Creates a copy of your wallet file. This is the most complete backup "
           "and includes all addresses, labels, and transaction history."));
    typeLayout->addWidget(m_radioBackupFile);

    m_radioExportSeed = new QRadioButton(tr("Show recovery seed phrase (IIP-39)"), this);
    m_radioExportSeed->setToolTip(
        tr("Displays your 24-word recovery seed phrase. Write this down and store "
           "it in a safe place. Anyone with this phrase can recover your wallet."));
    typeLayout->addWidget(m_radioExportSeed);

    m_radioExportKeys = new QRadioButton(tr("Export all private keys"), this);
    m_radioExportKeys->setToolTip(
        tr("Exports all private keys to a text file. This is an advanced option "
           "for users who need to import keys into other wallets."));
    typeLayout->addWidget(m_radioExportKeys);

    m_radioExportLabels = new QRadioButton(tr("Export wallet labels (IIP-329)"), this);
    m_radioExportLabels->setToolTip(
        tr("Exports all wallet labels (addresses, transactions) to a JSON Lines file. "
           "This can be imported into other IIP-329/BIP-329 compatible wallets."));
    typeLayout->addWidget(m_radioExportLabels);

    mainLayout->addWidget(typeGroup);

    // File path selection
    auto* pathLayout = new QHBoxLayout();
    m_labelPath = new QLabel(tr("Backup file:"), this);
    m_editPath = new QLineEdit(this);
    m_editPath->setReadOnly(true);
    m_browseButton = new QPushButton(tr("Browse..."), this);

    pathLayout->addWidget(m_labelPath);
    pathLayout->addWidget(m_editPath, 1);
    pathLayout->addWidget(m_browseButton);
    mainLayout->addLayout(pathLayout);

    // Seed phrase display
    m_checkShowSeed = new QCheckBox(tr("I understand the risks. Show my seed phrase."), this);
    m_checkShowSeed->setVisible(false);
    mainLayout->addWidget(m_checkShowSeed);

    m_labelSeed = new QLabel(this);
    m_labelSeed->setWordWrap(true);
    m_labelSeed->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_labelSeed->setStyleSheet("QLabel { background-color: #f8f8f8; padding: 10px; "
                               "border: 1px solid #ccc; font-family: monospace; }");
    m_labelSeed->setVisible(false);
    mainLayout->addWidget(m_labelSeed);

    // Warning label
    m_labelWarning = new QLabel(this);
    m_labelWarning->setWordWrap(true);
    m_labelWarning->setStyleSheet("QLabel { color: #d00; }");
    mainLayout->addWidget(m_labelWarning);

    // Spacer
    mainLayout->addStretch();

    // Buttons
    m_buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    if (auto* okBtn = m_buttonBox->button(QDialogButtonBox::Ok)) {
        okBtn->setText(tr("Backup"));
    }
    mainLayout->addWidget(m_buttonBox);

    // Connections
    connect(m_browseButton, &QPushButton::clicked, this, &BackupWalletDialog::browseClicked);
    connect(m_buttonBox, &QDialogButtonBox::accepted, this, &BackupWalletDialog::accept);
    connect(m_buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    connect(m_radioBackupFile, &QRadioButton::toggled, this, &BackupWalletDialog::updateUI);
    connect(m_radioExportSeed, &QRadioButton::toggled, this, &BackupWalletDialog::updateUI);
    connect(m_radioExportKeys, &QRadioButton::toggled, this, &BackupWalletDialog::updateUI);
    connect(m_radioExportLabels, &QRadioButton::toggled, this, &BackupWalletDialog::updateUI);
    connect(m_checkShowSeed, &QCheckBox::toggled, this, &BackupWalletDialog::updateUI);

    updateUI();
}

void BackupWalletDialog::setModel(WalletModel* model)
{
    m_model = model;
}

void BackupWalletDialog::browseClicked()
{
    QString filter;
    QString defaultName;

    if (m_radioBackupFile->isChecked()) {
        filter = tr("Wallet Data (*.dat);;All Files (*)");
        defaultName = "wallet-backup.dat";
    } else if (m_radioExportKeys->isChecked()) {
        filter = tr("Text Files (*.txt);;All Files (*)");
        defaultName = "wallet-keys.txt";
    } else if (m_radioExportLabels->isChecked()) {
        filter = tr("JSON Lines Files (*.jsonl);;All Files (*)");
        defaultName = "wallet-labels.jsonl";
    } else {
        return;  // No file needed for seed phrase
    }

    QString filename = QFileDialog::getSaveFileName(
        this,
        tr("Backup Wallet"),
        QDir::homePath() + "/" + defaultName,
        filter);

    if (!filename.isEmpty()) {
        m_editPath->setText(filename);
    }
}

void BackupWalletDialog::updateUI()
{
    bool showPath = m_radioBackupFile->isChecked() || m_radioExportKeys->isChecked() || m_radioExportLabels->isChecked();
    bool showSeedOptions = m_radioExportSeed->isChecked();

    m_labelPath->setVisible(showPath);
    m_editPath->setVisible(showPath);
    m_browseButton->setVisible(showPath);

    m_checkShowSeed->setVisible(showSeedOptions);
    m_labelSeed->setVisible(showSeedOptions && m_checkShowSeed->isChecked());

    // Update warning text
    if (m_radioBackupFile->isChecked()) {
        m_labelWarning->setText(
            tr("Store the backup file in a secure location. Anyone with access to "
               "this file can access your funds."));
    } else if (m_radioExportSeed->isChecked()) {
        m_labelWarning->setText(
            tr("WARNING: Your seed phrase is the master key to your wallet. "
               "Write it down on paper and store it securely. Never share it with anyone. "
               "Never store it digitally (no photos, no cloud storage)."));

        // Show seed phrase message
        if (m_checkShowSeed->isChecked()) {
            // Note: The seed phrase is NOT stored in the wallet for security reasons.
            // It was only shown once during wallet creation.
            m_labelSeed->setText(
                tr("Your recovery seed phrase was displayed ONLY at wallet creation time.\n\n"
                   "For security reasons, the seed phrase is not stored in the wallet file. "
                   "If you did not write it down, you can still backup your wallet using:\n\n"
                   "1. 'Backup wallet file' - creates a complete backup of your wallet\n"
                   "2. 'Export all private keys' - exports keys that can be imported elsewhere\n\n"
                   "To get a new seed phrase, create a new wallet and transfer your funds."));
        }
    } else if (m_radioExportKeys->isChecked()) {
        m_labelWarning->setText(
            tr("WARNING: The exported file will contain all your private keys in plain text. "
               "Store it securely and delete it after use."));
    } else if (m_radioExportLabels->isChecked()) {
        m_labelWarning->setText(
            tr("Export your wallet labels in IIP-329 format (JSON Lines). This includes "
               "address labels and transaction labels that can be imported into compatible wallets."));
    }

    // Update OK button text
    if (auto* okBtn = m_buttonBox->button(QDialogButtonBox::Ok)) {
        if (m_radioExportSeed->isChecked()) {
            okBtn->setText(tr("Done"));
        } else {
            okBtn->setText(tr("Backup"));
        }
    }
}

void BackupWalletDialog::accept()
{
    bool success = false;

    if (m_radioBackupFile->isChecked()) {
        success = backupWalletFile();
    } else if (m_radioExportSeed->isChecked()) {
        // Just close for seed phrase view
        QDialog::accept();
        return;
    } else if (m_radioExportKeys->isChecked()) {
        success = exportPrivateKeys();
    } else if (m_radioExportLabels->isChecked()) {
        success = exportLabels();
    }

    if (success) {
        QMessageBox::information(this, tr("Backup Successful"),
            tr("Wallet backup has been saved successfully."));
        QDialog::accept();
    }
}

bool BackupWalletDialog::backupWalletFile()
{
    QString destPath = m_editPath->text();
    if (destPath.isEmpty()) {
        QMessageBox::warning(this, tr("Backup Failed"),
            tr("Please select a destination file."));
        return false;
    }

    // Get wallet path from data directory
    QString walletPath = gui::CombinePaths(gui::GetDataDir(), "wallet.dat");

    if (!QFile::exists(walletPath)) {
        QMessageBox::warning(this, tr("Backup Failed"),
            tr("Wallet file not found."));
        return false;
    }

    // Remove existing backup if present
    if (QFile::exists(destPath)) {
        QFile::remove(destPath);
    }

    if (!QFile::copy(walletPath, destPath)) {
        QMessageBox::critical(this, tr("Backup Failed"),
            tr("Failed to copy wallet file. Check that you have write permissions."));
        return false;
    }

    return true;
}

bool BackupWalletDialog::exportSeedPhrase()
{
    // This is handled by the UI update showing the seed phrase
    // No file export needed
    return true;
}

bool BackupWalletDialog::exportPrivateKeys()
{
    // Security warning before exporting sensitive data
    auto reply = QMessageBox::warning(this, tr("Security Warning"),
        tr("This will export ALL private keys to a plain text file!\n\n"
           "Anyone with access to this file can steal your funds.\n"
           "Make sure to:\n"
           "- Store the file in a secure, encrypted location\n"
           "- Delete the file after importing elsewhere\n"
           "- Never share this file with anyone\n\n"
           "Are you sure you want to continue?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

    if (reply != QMessageBox::Yes) {
        return false;
    }

    QString destPath = m_editPath->text();
    if (destPath.isEmpty()) {
        QMessageBox::warning(this, tr("Export Failed"),
            tr("Please select a destination file."));
        return false;
    }

    if (!m_model || !m_model->node()) {
        QMessageBox::warning(this, tr("Export Failed"),
            tr("No wallet available."));
        return false;
    }

    // Get all private keys from the wallet
    auto result = m_model->node()->DumpPrivateKeys();
    if (!result) {
        QMessageBox::critical(this, tr("Export Failed"),
            tr("Failed to export keys: %1").arg(QString::fromStdString(ErrorString(result))));
        return false;
    }

    const auto& keys = *result;
    if (keys.empty()) {
        QMessageBox::warning(this, tr("Export Failed"),
            tr("No keys found in wallet."));
        return false;
    }

    QFile file(destPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::critical(this, tr("Export Failed"),
            tr("Cannot open file for writing."));
        return false;
    }

    QTextStream out(&file);
    out << "# INTcoin Wallet Private Key Export\n";
    out << "# Generated: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
    out << "# WARNING: Keep this file secure! Delete after use!\n";
    out << "#\n";
    out << "# Format: address,label,private_key_hex\n";
    out << "# Keys: " << keys.size() << "\n";
    out << "#\n\n";

    for (const auto& key : keys) {
        out << key.address << "," << key.label << "," << key.privateKeyHex << "\n";
    }

    file.close();

    return true;
}

bool BackupWalletDialog::exportLabels()
{
    QString destPath = m_editPath->text();
    if (destPath.isEmpty()) {
        QMessageBox::warning(this, tr("Export Failed"),
            tr("Please select a destination file."));
        return false;
    }

    if (!m_model || !m_model->node()) {
        QMessageBox::warning(this, tr("Export Failed"),
            tr("No wallet available."));
        return false;
    }

    // Get labels from wallet via RPC-style call
    auto result = m_model->node()->ExportLabels();
    if (!result) {
        QMessageBox::critical(this, tr("Export Failed"),
            tr("Failed to export labels: %1").arg(QString::fromStdString(ErrorString(result))));
        return false;
    }

    const QString& jsonLines = *result;
    if (jsonLines.isEmpty()) {
        QMessageBox::information(this, tr("Export"),
            tr("No labels found in wallet to export."));
        return true;  // Not an error, just nothing to export
    }

    QFile file(destPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::critical(this, tr("Export Failed"),
            tr("Cannot open file for writing."));
        return false;
    }

    file.write(jsonLines.toUtf8());
    file.close();

    return true;
}
