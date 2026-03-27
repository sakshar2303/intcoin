// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/verifymessagedialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>

#include <util/logging.h>

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

VerifyMessageDialog::VerifyMessageDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Verify Message"));
    setMinimumSize(500, 450);
    setupUI();
}

void VerifyMessageDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Description
    QLabel* descLabel = new QLabel(
        tr("Verify a message signed with an INTcoin address. "
           "Enter the address, message, and signature to check validity."), this);
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    mainLayout->addSpacing(12);

    // Verify group
    QGroupBox* verifyGroup = new QGroupBox(tr("Verify Message"), this);
    QFormLayout* verifyLayout = new QFormLayout(verifyGroup);

    m_addressEdit = new QLineEdit(this);
    m_addressEdit->setPlaceholderText(tr("Enter the signer's INTcoin address..."));
    m_addressEdit->setMinimumWidth(350);
    verifyLayout->addRow(tr("Address:"), m_addressEdit);

    m_messageEdit = new QPlainTextEdit(this);
    m_messageEdit->setPlaceholderText(tr("Enter the original message..."));
    m_messageEdit->setMinimumHeight(100);
    verifyLayout->addRow(tr("Message:"), m_messageEdit);

    m_signatureEdit = new QLineEdit(this);
    m_signatureEdit->setFont(GetMonospaceFont());
    m_signatureEdit->setPlaceholderText(tr("Enter the signature..."));
    verifyLayout->addRow(tr("Signature:"), m_signatureEdit);

    mainLayout->addWidget(verifyGroup);

    // Verify button
    QHBoxLayout* verifyBtnLayout = new QHBoxLayout();
    verifyBtnLayout->addStretch();
    QPushButton* verifyBtn = new QPushButton(tr("Verify Message"), this);
    verifyBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 8px 24px; "
                "font-weight: bold; border-radius: 4px; }").arg(colors::PURPLE));
    connect(verifyBtn, &QPushButton::clicked, this, &VerifyMessageDialog::onVerify);
    verifyBtnLayout->addWidget(verifyBtn);
    verifyBtnLayout->addStretch();
    mainLayout->addLayout(verifyBtnLayout);

    mainLayout->addSpacing(12);

    // Result display
    m_resultLabel = new QLabel(this);
    m_resultLabel->setAlignment(Qt::AlignCenter);
    m_resultLabel->setMinimumHeight(50);
    m_resultLabel->setStyleSheet("padding: 12px; border-radius: 6px;");
    clearResult();
    mainLayout->addWidget(m_resultLabel);

    mainLayout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    QPushButton* clearBtn = new QPushButton(tr("Clear"), this);
    connect(clearBtn, &QPushButton::clicked, this, &VerifyMessageDialog::onClear);
    buttonLayout->addWidget(clearBtn);
    buttonLayout->addStretch();
    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeBtn);
    mainLayout->addLayout(buttonLayout);
}

void VerifyMessageDialog::onVerify()
{
    QString address = m_addressEdit->text().trimmed();
    QString message = m_messageEdit->toPlainText();
    QString signature = m_signatureEdit->text().trimmed();

    if (address.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please enter an address."));
        return;
    }

    if (message.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please enter a message."));
        return;
    }

    if (signature.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please enter a signature."));
        return;
    }

    if (!m_nodeInterface) {
        QMessageBox::critical(this, tr("Error"),
            tr("Node not available."));
        return;
    }

    try {
        // Use VerifyMessage interface method
        bool valid = m_nodeInterface->VerifyMessage(
            address.toStdString(),
            signature.toStdString(),
            message.toStdString());

        setResultStatus(valid);

        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Signature verification: %s",
                valid ? "valid" : "invalid"));

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Message verification failed: %s", e.what()));

        m_resultLabel->setText(tr("Error: %1").arg(QString::fromStdString(e.what())));
        m_resultLabel->setStyleSheet(
            QString("background-color: %1; color: %2; padding: 12px; border-radius: 6px; "
                    "font-weight: bold; font-size: 14px;")
            .arg(colors::ERROR_BG).arg("white"));
    }
}

void VerifyMessageDialog::setResultStatus(bool valid)
{
    if (valid) {
        m_resultLabel->setText(tr("SIGNATURE VALID"));
        m_resultLabel->setStyleSheet(
            QString("background-color: %1; color: white; padding: 12px; border-radius: 6px; "
                    "font-weight: bold; font-size: 16px;")
            .arg(colors::SUCCESS_BG));
    } else {
        m_resultLabel->setText(tr("SIGNATURE INVALID"));
        m_resultLabel->setStyleSheet(
            QString("background-color: %1; color: white; padding: 12px; border-radius: 6px; "
                    "font-weight: bold; font-size: 16px;")
            .arg(colors::ERROR_BG));
    }
}

void VerifyMessageDialog::clearResult()
{
    m_resultLabel->setText(tr("Enter details above and click Verify"));
    m_resultLabel->setStyleSheet(
        QString("background-color: %1; color: gray; padding: 12px; border-radius: 6px;")
        .arg(colors::BG_CARD_LIGHT));
}

void VerifyMessageDialog::onClear()
{
    m_addressEdit->clear();
    m_messageEdit->clear();
    m_signatureEdit->clear();
    clearResult();
}

} // namespace gui
