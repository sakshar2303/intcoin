// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/seedphrasedialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/platformstyle.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>

namespace gui {

SeedPhraseDialog::SeedPhraseDialog(QWidget* parent)
    : QDialog(parent)
{
    setupUI();
}

void SeedPhraseDialog::setupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    setWindowTitle(tr("Recovery Seed Phrase"));
    setModal(true);
    setMinimumSize(550, 450);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(style->Margin() * 2, style->Margin() * 2,
                                   style->Margin() * 2, style->Margin() * 2);
    mainLayout->setSpacing(style->Spacing() * 2);

    // Title
    m_titleLabel = new QLabel(tr("Your Recovery Seed Phrase"), this);
    QFont titleFont = m_titleLabel->font();
    titleFont.setPointSize(fonts::SIZE_HEADER);
    titleFont.setBold(true);
    m_titleLabel->setFont(titleFont);
    mainLayout->addWidget(m_titleLabel);

    // Warning
    m_warningLabel = new QLabel(this);
    m_warningLabel->setWordWrap(true);
    m_warningLabel->setStyleSheet(
        QString("QLabel { background-color: %1; color: %2; padding: 12px; "
                "border-radius: 6px; font-weight: bold; }")
        .arg(colors::WARNING_BG, colors::WARNING));
    m_warningLabel->setText(
        tr("IMPORTANT: Write down these 24 words in order and store them safely.\n\n"
           "This is the ONLY time your seed phrase will be shown. If you lose it, "
           "you will NOT be able to recover your wallet.\n\n"
           "Never share your seed phrase with anyone. Never store it digitally."));
    mainLayout->addWidget(m_warningLabel);

    // Instructions
    m_instructionsLabel = new QLabel(
        tr("Write down each word in order (1-24). Verify you have written them correctly."),
        this);
    m_instructionsLabel->setObjectName("secondaryLabel");
    mainLayout->addWidget(m_instructionsLabel);

    // Seed phrase display
    m_seedPhraseDisplay = new QTextEdit(this);
    m_seedPhraseDisplay->setReadOnly(true);
    m_seedPhraseDisplay->setMinimumHeight(150);
    m_seedPhraseDisplay->setStyleSheet(
        QString("QTextEdit { background-color: %1; color: %2; padding: 16px; "
                "border: 2px solid %3; border-radius: 8px; "
                "font-family: 'Menlo', 'Monaco', 'Consolas', monospace; "
                "font-size: 14pt; line-height: 1.8; }")
        .arg("#f8f9fa", "#212529", colors::INFO));
    mainLayout->addWidget(m_seedPhraseDisplay);

    // Copy button
    QHBoxLayout* copyLayout = new QHBoxLayout();
    copyLayout->addStretch();
    m_copyButton = new QPushButton(tr("Copy to Clipboard (use with caution)"), this);
    m_copyButton->setToolTip(
        tr("Copies the seed phrase to clipboard. Clear clipboard after use!"));
    connect(m_copyButton, &QPushButton::clicked, this, &SeedPhraseDialog::onCopyClicked);
    copyLayout->addWidget(m_copyButton);
    copyLayout->addStretch();
    mainLayout->addLayout(copyLayout);

    mainLayout->addSpacing(style->Spacing());

    // Acknowledgment checkbox
    m_acknowledgeCheck = new QCheckBox(
        tr("I have written down my seed phrase and stored it securely"), this);
    m_acknowledgeCheck->setStyleSheet("QCheckBox { font-weight: bold; }");
    connect(m_acknowledgeCheck, &QCheckBox::toggled,
            this, &SeedPhraseDialog::onAcknowledgeToggled);
    mainLayout->addWidget(m_acknowledgeCheck);

    // Done button
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    m_doneButton = new QPushButton(tr("I Have Saved My Seed Phrase"), this);
    m_doneButton->setObjectName("primaryButton");
    m_doneButton->setEnabled(false);
    m_doneButton->setMinimumWidth(200);
    connect(m_doneButton, &QPushButton::clicked, this, &SeedPhraseDialog::accept);
    buttonLayout->addWidget(m_doneButton);
    mainLayout->addLayout(buttonLayout);
}

void SeedPhraseDialog::setSeedPhrase(const QString& mnemonic)
{
    m_seedPhrase = mnemonic;
    formatSeedPhrase(mnemonic);
}

void SeedPhraseDialog::setWalletName(const QString& name)
{
    m_walletName = name;
    if (!name.isEmpty()) {
        m_titleLabel->setText(tr("Recovery Seed Phrase for \"%1\"").arg(name));
    }
}

void SeedPhraseDialog::formatSeedPhrase(const QString& mnemonic)
{
    QStringList words = mnemonic.split(' ', Qt::SkipEmptyParts);

    QString formatted;
    for (int i = 0; i < words.size(); ++i) {
        // Format: "1. word   2. word   3. word" with 4 words per line
        formatted += QString("%1. %2").arg(i + 1, 2).arg(words[i]);

        if ((i + 1) % 4 == 0) {
            formatted += "\n";
        } else if (i < words.size() - 1) {
            formatted += "    ";
        }
    }

    m_seedPhraseDisplay->setPlainText(formatted);
}

void SeedPhraseDialog::onAcknowledgeToggled(bool checked)
{
    m_doneButton->setEnabled(checked);
}

void SeedPhraseDialog::onCopyClicked()
{
    QMessageBox::StandardButton response = QMessageBox::warning(
        this,
        tr("Security Warning"),
        tr("Copying your seed phrase to the clipboard is a security risk.\n\n"
           "Make sure to clear your clipboard after pasting, and never paste "
           "your seed phrase into any website or application.\n\n"
           "Do you want to continue?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);

    if (response == QMessageBox::Yes) {
        // Use auto-clear for sensitive data (clears after 60 seconds)
        CopyToClipboardWithAutoClear(m_seedPhrase, 60000, this);
        ShowInfo(this, tr("Copied"),
                tr("Seed phrase copied to clipboard. It will be automatically cleared in 60 seconds."));
    }
}

void SeedPhraseDialog::accept()
{
    if (!m_acknowledgeCheck->isChecked()) {
        QMessageBox::warning(this, tr("Confirmation Required"),
            tr("Please confirm that you have written down and safely stored "
               "your seed phrase before continuing."));
        return;
    }

    QDialog::accept();
}

} // namespace gui
