// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/errorreportdialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>

#include <sync/syncman.h>
#include <wallet/walletmanager.h>
#include <version.h>
#include <util/logging.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSysInfo>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace gui {

ErrorReportDialog::ErrorReportDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Report an Issue"));
    setMinimumSize(700, 600);
    setupUI();
    updatePreview();
}

void ErrorReportDialog::setError(const QString& errorTitle, const QString& errorDetails)
{
    m_errorTitle = errorTitle;
    m_errorDetails = errorDetails;

    if (m_summaryEdit && !errorTitle.isEmpty()) {
        m_summaryEdit->setText(errorTitle);
    }
    if (m_descriptionEdit && !errorDetails.isEmpty()) {
        m_descriptionEdit->setPlainText(
            tr("An error occurred:\n\n%1\n\nPlease describe what you were doing when this happened:")
                .arg(errorDetails));
    }

    updatePreview();
}

void ErrorReportDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Instructions
    QLabel* instructionsLabel = new QLabel(
        tr("Please fill out this form to report a bug or issue. "
           "The generated report can be copied and pasted into a GitHub issue "
           "or sent to the developers."), this);
    instructionsLabel->setWordWrap(true);
    mainLayout->addWidget(instructionsLabel);

    // Create tabs
    QTabWidget* tabs = new QTabWidget(this);

    // === Report Tab ===
    QWidget* reportTab = new QWidget();
    QVBoxLayout* reportLayout = new QVBoxLayout(reportTab);

    // Issue details group
    QGroupBox* detailsGroup = new QGroupBox(tr("Issue Details"), reportTab);
    QFormLayout* detailsLayout = new QFormLayout(detailsGroup);

    m_summaryEdit = new QLineEdit(detailsGroup);
    m_summaryEdit->setPlaceholderText(tr("Brief description of the issue"));
    connect(m_summaryEdit, &QLineEdit::textChanged, this, &ErrorReportDialog::updatePreview);
    detailsLayout->addRow(tr("Summary:"), m_summaryEdit);

    m_descriptionEdit = new QPlainTextEdit(detailsGroup);
    m_descriptionEdit->setPlaceholderText(
        tr("Detailed description of what happened, what you expected, etc."));
    m_descriptionEdit->setMinimumHeight(100);
    connect(m_descriptionEdit, &QPlainTextEdit::textChanged, this, &ErrorReportDialog::updatePreview);
    detailsLayout->addRow(tr("Description:"), m_descriptionEdit);

    m_stepsEdit = new QLineEdit(detailsGroup);
    m_stepsEdit->setPlaceholderText(tr("Steps to reproduce (e.g., 'Click Send, enter address, click Confirm')"));
    connect(m_stepsEdit, &QLineEdit::textChanged, this, &ErrorReportDialog::updatePreview);
    detailsLayout->addRow(tr("Steps:"), m_stepsEdit);

    reportLayout->addWidget(detailsGroup);

    // Options group
    QGroupBox* optionsGroup = new QGroupBox(tr("Include Information"), reportTab);
    QVBoxLayout* optionsLayout = new QVBoxLayout(optionsGroup);

    m_includeDebugInfo = new QCheckBox(tr("Include system and node information"), optionsGroup);
    m_includeDebugInfo->setChecked(true);
    m_includeDebugInfo->setToolTip(tr("Includes OS version, INTcoin version, sync status, etc."));
    connect(m_includeDebugInfo, &QCheckBox::toggled, this, &ErrorReportDialog::updatePreview);
    optionsLayout->addWidget(m_includeDebugInfo);

    m_includeRecentLogs = new QCheckBox(tr("Include recent log entries"), optionsGroup);
    m_includeRecentLogs->setChecked(false);
    m_includeRecentLogs->setToolTip(tr("Includes the last 50 log entries (may contain sensitive info)"));
    connect(m_includeRecentLogs, &QCheckBox::toggled, this, &ErrorReportDialog::updatePreview);
    optionsLayout->addWidget(m_includeRecentLogs);

    QLabel* privacyNote = new QLabel(
        tr("<i>Note: Private keys and seed phrases are NEVER included.</i>"), optionsGroup);
    optionsLayout->addWidget(privacyNote);

    reportLayout->addWidget(optionsGroup);
    reportLayout->addStretch();

    tabs->addTab(reportTab, tr("Report"));

    // === Preview Tab ===
    QWidget* previewTab = new QWidget();
    QVBoxLayout* previewLayout = new QVBoxLayout(previewTab);

    QLabel* previewLabel = new QLabel(tr("This is what will be included in your report:"), previewTab);
    previewLayout->addWidget(previewLabel);

    m_previewText = new QPlainTextEdit(previewTab);
    m_previewText->setReadOnly(true);
    m_previewText->setFont(GetMonospaceFont());
    m_previewText->setLineWrapMode(QPlainTextEdit::NoWrap);
    previewLayout->addWidget(m_previewText);

    tabs->addTab(previewTab, tr("Preview"));

    mainLayout->addWidget(tabs);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    QPushButton* openGitHubBtn = new QPushButton(tr("Open GitHub Issues"), this);
    openGitHubBtn->setToolTip(tr("Opens the INTcoin GitHub issues page in your browser"));
    connect(openGitHubBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl("https://github.com/INT-devs/intcoin/issues"));
    });
    buttonLayout->addWidget(openGitHubBtn);

    QPushButton* copyBtn = new QPushButton(tr("Copy Report"), this);
    connect(copyBtn, &QPushButton::clicked, this, &ErrorReportDialog::onCopyReport);
    buttonLayout->addWidget(copyBtn);

    QPushButton* saveBtn = new QPushButton(tr("Save Report..."), this);
    connect(saveBtn, &QPushButton::clicked, this, &ErrorReportDialog::onSaveReport);
    buttonLayout->addWidget(saveBtn);

    buttonLayout->addStretch();

    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeBtn);

    mainLayout->addLayout(buttonLayout);
}

void ErrorReportDialog::onCopyReport()
{
    QApplication::clipboard()->setText(generateReport());
    QMessageBox::information(this, tr("Copied"),
        tr("Bug report copied to clipboard.\n\n"
           "You can now paste it into a GitHub issue or email."));
}

void ErrorReportDialog::onSaveReport()
{
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    QString defaultName = QString("intcoin-bugreport-%1.txt").arg(timestamp);

    QString path = QFileDialog::getSaveFileName(this,
        tr("Save Bug Report"),
        defaultName,
        tr("Text Files (*.txt);;All Files (*)"));

    if (path.isEmpty()) return;

    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        out << generateReport();
        file.close();
        QMessageBox::information(this, tr("Saved"),
            tr("Bug report saved to:\n%1").arg(path));
    } else {
        QMessageBox::critical(this, tr("Error"),
            tr("Could not save file."));
    }
}

void ErrorReportDialog::updatePreview()
{
    if (m_previewText) {
        m_previewText->setPlainText(generateReport());
    }
}

QString ErrorReportDialog::generateReport() const
{
    QString report;
    QString timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

    // Header
    report += "=== INTcoin Bug Report ===\n";
    report += QString("Generated: %1\n").arg(timestamp);
    report += "\n";

    // Summary
    QString summary = m_summaryEdit ? m_summaryEdit->text().trimmed() : QString();
    if (!summary.isEmpty()) {
        report += QString("## Summary\n%1\n\n").arg(summary);
    }

    // Pre-populated error info
    if (!m_errorTitle.isEmpty() || !m_errorDetails.isEmpty()) {
        report += "## Error Information\n";
        if (!m_errorTitle.isEmpty()) {
            report += QString("**Error:** %1\n").arg(m_errorTitle);
        }
        if (!m_errorDetails.isEmpty()) {
            report += QString("```\n%1\n```\n").arg(m_errorDetails);
        }
        report += "\n";
    }

    // Description
    QString description = m_descriptionEdit ? m_descriptionEdit->toPlainText().trimmed() : QString();
    if (!description.isEmpty()) {
        report += QString("## Description\n%1\n\n").arg(description);
    }

    // Steps to reproduce
    QString steps = m_stepsEdit ? m_stepsEdit->text().trimmed() : QString();
    if (!steps.isEmpty()) {
        report += QString("## Steps to Reproduce\n%1\n\n").arg(steps);
    }

    // Debug information
    if (m_includeDebugInfo && m_includeDebugInfo->isChecked()) {
        report += "## System Information\n";
        report += "```\n";
        report += getDebugInfo();
        report += "```\n\n";
    }

    // Recent logs from ring buffer
    if (m_includeRecentLogs && m_includeRecentLogs->isChecked()) {
        report += "## Recent Logs\n";
        report += "```\n";

        auto recentLogs = logging::GetLogger().GetRecentLogs(100);
        if (recentLogs.empty()) {
            report += "[No recent logs available]\n";
        } else {
            for (const auto& entry : recentLogs) {
                // Format timestamp
                auto time_t = std::chrono::system_clock::to_time_t(entry.timestamp);
                char timebuf[32];
                std::strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M:%S", std::localtime(&time_t));

                // Format level
                const char* levelStr = "INFO";
                switch (entry.level) {
                    case logging::Level::TRACE: levelStr = "TRACE"; break;
                    case logging::Level::DBG: levelStr = "DEBUG"; break;
                    case logging::Level::INFO: levelStr = "INFO"; break;
                    case logging::Level::WARNING: levelStr = "WARN"; break;
                    case logging::Level::ERR: levelStr = "ERROR"; break;
                    case logging::Level::CRITICAL: levelStr = "CRIT"; break;
                }

                report += QString("[%1] [%2] %3\n")
                    .arg(timebuf)
                    .arg(levelStr)
                    .arg(QString::fromStdString(entry.message));
            }
        }

        report += "```\n\n";
    }

    return report;
}

QString ErrorReportDialog::getDebugInfo() const
{
    QString info;

    // System info
    info += QString("OS: %1 %2\n").arg(QSysInfo::productType()).arg(QSysInfo::productVersion());
    info += QString("Kernel: %1\n").arg(QSysInfo::kernelVersion());
    info += QString("Architecture: %1\n").arg(QSysInfo::currentCpuArchitecture());
    info += QString("Qt Version: %1\n").arg(qVersion());
    info += QString("Application: %1 %2\n").arg(gui::APP_NAME).arg(QString::fromStdString(version::GetVersionString()));

    if (!m_nodeInterface) {
        info += "\nNode: Not available\n";
        return info;
    }

    // Node info
    auto blockchainInfo = m_nodeInterface->GetBlockchainInfo();
    auto networkInfo = m_nodeInterface->GetNetworkInfo();
    auto syncProgress = m_nodeInterface->GetSyncProgress();

    info += "\n";

    info += QString("Network: %1\n").arg(QString::fromStdString(blockchainInfo.chain));
    info += QString("Chain Height: %1\n").arg(blockchainInfo.blocks);
    info += QString("Connections: %1\n").arg(networkInfo.connections);
    info += QString("Syncing: %1\n").arg(blockchainInfo.initialBlockDownload ? "Yes" : "No");
    info += QString("Sync Progress: %1%\n").arg(static_cast<int>(syncProgress.progress * 100));

    // Wallet info
    if (m_nodeInterface->HasWallet()) {
        auto state = m_nodeInterface->GetWalletState();
        QString stateStr;
        switch (state) {
            case wallet::WalletState::UNINITIALIZED: stateStr = "Uninitialized"; break;
            case wallet::WalletState::UNENCRYPTED: stateStr = "Unencrypted"; break;
            case wallet::WalletState::LOCKED: stateStr = "Locked"; break;
            case wallet::WalletState::UNLOCKED: stateStr = "Unlocked"; break;
        }
        info += QString("Wallet State: %1\n").arg(stateStr);
    } else {
        info += "Wallet: Not loaded\n";
    }

    return info;
}

} // namespace gui
