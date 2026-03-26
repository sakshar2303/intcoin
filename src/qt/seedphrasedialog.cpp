// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/seedphrasedialog.h>
#include <qt/guiconstants.h>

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

SeedPhraseDialog::SeedPhraseDialog(const QString& mnemonic, QWidget* parent)
    : QDialog(parent)
    , m_mnemonic(mnemonic)
{
    SetupUI(mnemonic);
}

void SeedPhraseDialog::SetupUI(const QString& mnemonic)
{
    setWindowTitle(tr("Wallet Recovery Phrase"));
    setMinimumWidth(550);
    setMinimumHeight(400);
    setModal(true);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(15);
    mainLayout->setContentsMargins(20, 20, 20, 20);

    // Title
    m_titleLabel = new QLabel(tr("Your Wallet Recovery Phrase"), this);
    QFont titleFont = m_titleLabel->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    m_titleLabel->setFont(titleFont);
    m_titleLabel->setAlignment(Qt::AlignCenter);
    mainLayout->addWidget(m_titleLabel);

    // Warning box
    m_warningLabel = new QLabel(this);
    m_warningLabel->setText(
        tr("<p><b>IMPORTANT - READ CAREFULLY:</b></p>"
           "<ul>"
           "<li>These 24 words are the ONLY way to recover your wallet</li>"
           "<li>Write them down on paper and store in a safe place</li>"
           "<li>Never share these words with anyone</li>"
           "<li>Never store them digitally (no photos, no cloud storage)</li>"
           "<li><b>This phrase will NOT be shown again</b></li>"
           "</ul>"));
    m_warningLabel->setWordWrap(true);
    m_warningLabel->setStyleSheet(QString(
        "background-color: %1; color: %2; padding: 15px; border-radius: 8px;")
        .arg(colors::WARNING_BG, colors::WARNING));
    mainLayout->addWidget(m_warningLabel);

    // Seed phrase display - show words in a grid format
    m_seedDisplay = new QTextEdit(this);
    m_seedDisplay->setReadOnly(true);
    m_seedDisplay->setMinimumHeight(120);
    
    // Format words in numbered grid (4 columns x 6 rows)
    QStringList words = mnemonic.split(' ');
    QString formattedText = "<table style='font-size: 14pt; font-family: monospace;' cellspacing='10'>";
    for (int row = 0; row < 6; ++row) {
        formattedText += "<tr>";
        for (int col = 0; col < 4; ++col) {
            int idx = row * 4 + col;
            if (idx < words.size()) {
                formattedText += QString("<td style='padding: 5px;'><b>%1.</b> %2</td>")
                    .arg(idx + 1, 2)
                    .arg(words[idx]);
            }
        }
        formattedText += "</tr>";
    }
    formattedText += "</table>";
    m_seedDisplay->setHtml(formattedText);
    m_seedDisplay->setStyleSheet(QString(
        "background-color: #1a1a2e; color: #ffffff; border: 2px solid %1; border-radius: 8px; padding: 10px;")
        .arg(colors::PURPLE));
    mainLayout->addWidget(m_seedDisplay);

    // Copy button
    QHBoxLayout* copyLayout = new QHBoxLayout();
    copyLayout->addStretch();
    m_copyButton = new QPushButton(tr("Copy to Clipboard"), this);
    m_copyButton->setToolTip(tr("Copy the recovery phrase (clear clipboard after writing down!)"));
    connect(m_copyButton, &QPushButton::clicked, this, &SeedPhraseDialog::OnCopyClicked);
    copyLayout->addWidget(m_copyButton);
    copyLayout->addStretch();
    mainLayout->addLayout(copyLayout);

    // Confirmation checkbox
    m_confirmCheck = new QCheckBox(
        tr("I have written down my recovery phrase and stored it safely"), this);
    m_confirmCheck->setStyleSheet("font-weight: bold;");
    connect(m_confirmCheck, &QCheckBox::toggled, this, &SeedPhraseDialog::OnConfirmToggled);
    mainLayout->addWidget(m_confirmCheck);

    mainLayout->addStretch();

    // OK button
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    m_okButton = new QPushButton(tr("I Understand, Continue"), this);
    m_okButton->setEnabled(false);  // Disabled until confirmation
    m_okButton->setMinimumWidth(200);
    m_okButton->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 4px; padding: 12px 24px; font-weight: bold; }"
        "QPushButton:hover { background: %2; }"
        "QPushButton:disabled { background: #666; }")
        .arg(colors::PURPLE, colors::CYAN));
    connect(m_okButton, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(m_okButton);
    buttonLayout->addStretch();
    mainLayout->addLayout(buttonLayout);
}

void SeedPhraseDialog::OnConfirmToggled(bool checked)
{
    m_okButton->setEnabled(checked);
}

void SeedPhraseDialog::OnCopyClicked()
{
    QApplication::clipboard()->setText(m_mnemonic);
    
    QMessageBox::information(this, tr("Copied"),
        tr("Recovery phrase copied to clipboard.\n\n"
           "IMPORTANT: Clear your clipboard after writing down the phrase!"));
}

} // namespace gui
