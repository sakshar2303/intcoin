// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/widgets/sendcoinsentry.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>

#include <util/logging.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

SendCoinsEntry::SendCoinsEntry(QWidget* parent)
    : QWidget(parent)
{
    setupUI();
}

void SendCoinsEntry::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(8);

    // Form grid
    QGridLayout* formLayout = new QGridLayout();
    formLayout->setSpacing(8);
    formLayout->setColumnStretch(1, 1);

    // Pay To row
    QLabel* payToLabel = new QLabel(tr("Pay To:"), this);
    formLayout->addWidget(payToLabel, 0, 0);

    QHBoxLayout* payToLayout = new QHBoxLayout();

    m_payToEdit = new QLineEdit(this);
    m_payToEdit->setPlaceholderText(tr("Enter INTcoin address (int1q...)"));
    m_payToEdit->setMinimumHeight(36);
    connect(m_payToEdit, &QLineEdit::textChanged, this, &SendCoinsEntry::onAddressChanged);
    payToLayout->addWidget(m_payToEdit, 1);

    m_validationIcon = new QLabel(this);
    m_validationIcon->setFixedSize(24, 24);
    payToLayout->addWidget(m_validationIcon);

    m_pasteBtn = new QPushButton(tr("Paste"), this);
    m_pasteBtn->setFixedWidth(60);
    connect(m_pasteBtn, &QPushButton::clicked, this, &SendCoinsEntry::onPasteClicked);
    payToLayout->addWidget(m_pasteBtn);

    m_clearBtn = new QPushButton(tr("Clear"), this);
    m_clearBtn->setFixedWidth(60);
    connect(m_clearBtn, &QPushButton::clicked, this, &SendCoinsEntry::onClearClicked);
    payToLayout->addWidget(m_clearBtn);

    formLayout->addLayout(payToLayout, 0, 1);

    // Label row
    QLabel* labelLabel = new QLabel(tr("Label:"), this);
    formLayout->addWidget(labelLabel, 1, 0);

    m_labelEdit = new QLineEdit(this);
    m_labelEdit->setPlaceholderText(tr("Optional label for your records"));
    m_labelEdit->setMinimumHeight(36);
    connect(m_labelEdit, &QLineEdit::textChanged, this, [this]() { Q_EMIT dataChanged(); });
    formLayout->addWidget(m_labelEdit, 1, 1);

    // Amount row
    QLabel* amountLabel = new QLabel(tr("Amount:"), this);
    formLayout->addWidget(amountLabel, 2, 0);

    QHBoxLayout* amountLayout = new QHBoxLayout();

    m_amountEdit = new QLineEdit(this);
    m_amountEdit->setPlaceholderText(tr("0.0000"));
    m_amountEdit->setMinimumHeight(36);
    m_amountEdit->setMaximumWidth(200);
    connect(m_amountEdit, &QLineEdit::textChanged, this, &SendCoinsEntry::onAmountChanged);
    amountLayout->addWidget(m_amountEdit);

    m_amountUnitLabel = new QLabel(tr("INT"), this);
    m_amountUnitLabel->setStyleSheet("font-weight: bold;");
    amountLayout->addWidget(m_amountUnitLabel);

    m_subtractFeeCheck = new QCheckBox(tr("Subtract fee from amount"), this);
    m_subtractFeeCheck->setToolTip(
        tr("The fee will be deducted from the amount being sent. "
           "The recipient will receive less INT than you enter."));
    connect(m_subtractFeeCheck, &QCheckBox::checkStateChanged, this, [this]() { Q_EMIT dataChanged(); });
    amountLayout->addWidget(m_subtractFeeCheck);

    amountLayout->addStretch();

    m_removeBtn = new QPushButton(tr("Remove"), this);
    m_removeBtn->setStyleSheet(
        QString("QPushButton { color: %1; } QPushButton:hover { color: %2; }")
        .arg(colors::COLOR_ERROR)
        .arg(colors::COLOR_ERROR));
    connect(m_removeBtn, &QPushButton::clicked, this, &SendCoinsEntry::onRemoveClicked);
    amountLayout->addWidget(m_removeBtn);

    formLayout->addLayout(amountLayout, 2, 1);

    mainLayout->addLayout(formLayout);

    // Add separator line
    QFrame* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setStyleSheet("background-color: #e5e7eb;");
    line->setFixedHeight(1);
    mainLayout->addWidget(line);

    updateValidationState();
}

SendCoinsRecipient SendCoinsEntry::getValue() const
{
    SendCoinsRecipient recipient;
    recipient.address = m_payToEdit->text().trimmed();
    recipient.label = m_labelEdit->text().trimmed();

    auto amount = INTcoinAmount::Parse(m_amountEdit->text());
    recipient.amount = amount.value_or(0);

    recipient.fSubtractFeeFromAmount = m_subtractFeeCheck->isChecked();

    return recipient;
}

void SendCoinsEntry::setValue(const SendCoinsRecipient& value)
{
    m_payToEdit->setText(value.address);
    m_labelEdit->setText(value.label);

    if (value.amount > 0) {
        m_amountEdit->setText(INTcoinAmount::Format(value.amount));
    } else {
        m_amountEdit->clear();
    }

    m_subtractFeeCheck->setChecked(value.fSubtractFeeFromAmount);

    updateValidationState();
}

void SendCoinsEntry::clear()
{
    m_payToEdit->clear();
    m_labelEdit->clear();
    m_amountEdit->clear();
    m_subtractFeeCheck->setChecked(false);
    m_validationError.clear();
    updateValidationState();
}

void SendCoinsEntry::setFocus()
{
    m_payToEdit->setFocus();
}

bool SendCoinsEntry::validate() const
{
    return validateAddress() && validateAmount();
}

QString SendCoinsEntry::getValidationError() const
{
    return m_validationError;
}

void SendCoinsEntry::setRemovable(bool removable)
{
    m_removeBtn->setVisible(removable);
}

bool SendCoinsEntry::getSubtractFeeFromAmount() const
{
    return m_subtractFeeCheck->isChecked();
}

void SendCoinsEntry::onRemoveClicked()
{
    LOG_DEBUG(logging::Category::WALLET, "Send entry remove requested");
    Q_EMIT removeEntry(this);
}

void SendCoinsEntry::onAddressChanged()
{
    updateValidationState();
    Q_EMIT addressChanged(m_payToEdit->text());
    Q_EMIT dataChanged();
}

void SendCoinsEntry::onAmountChanged()
{
    updateValidationState();
    Q_EMIT dataChanged();
}

void SendCoinsEntry::onPasteClicked()
{
    QString text = QApplication::clipboard()->text().trimmed();

    // Check if it's a URI
    if (text.startsWith("intcoin:", Qt::CaseInsensitive)) {
        SendCoinsRecipient recipient;
        if (ParseURIToRecipient(text, recipient)) {
            setValue(recipient);
            LOG_DEBUG(logging::Category::WALLET, "Pasted intcoin URI");
            return;
        }
    }

    // Otherwise treat as address
    m_payToEdit->setText(text);
    LOG_DEBUG(logging::Category::WALLET, "Pasted address from clipboard");
}

void SendCoinsEntry::onClearClicked()
{
    clear();
    m_payToEdit->setFocus();
}

void SendCoinsEntry::updateValidationState()
{
    m_validationError.clear();

    QString address = m_payToEdit->text().trimmed();
    QString amountText = m_amountEdit->text().trimmed();

    // Check address
    if (!address.isEmpty() && !IsValidAddress(address)) {
        m_validationError = tr("Invalid address");
        m_validationIcon->setText(QString::fromUtf8("\xE2\x9D\x8C")); // Cross mark
        m_validationIcon->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
        return;
    }

    // Check amount
    if (!amountText.isEmpty()) {
        auto amount = INTcoinAmount::Parse(amountText);
        if (!amount.has_value()) {
            m_validationError = tr("Invalid amount");
            m_validationIcon->setText(QString::fromUtf8("\xE2\x9D\x8C"));
            m_validationIcon->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
            return;
        }
        if (amount.value() <= 0) {
            m_validationError = tr("Amount must be greater than 0");
            m_validationIcon->setText(QString::fromUtf8("\xE2\x9D\x8C"));
            m_validationIcon->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
            return;
        }
        if (amount.value() > MAX_MONEY) {
            m_validationError = tr("Amount exceeds maximum");
            m_validationIcon->setText(QString::fromUtf8("\xE2\x9D\x8C"));
            m_validationIcon->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
            return;
        }
    }

    // Valid
    if (!address.isEmpty() && IsValidAddress(address)) {
        m_validationIcon->setText(QString::fromUtf8("\xE2\x9C\x93")); // Check mark
        m_validationIcon->setStyleSheet(QString("color: %1;").arg(colors::SUCCESS));
    } else {
        m_validationIcon->clear();
    }
}

bool SendCoinsEntry::validateAddress() const
{
    QString address = m_payToEdit->text().trimmed();
    return !address.isEmpty() && IsValidAddress(address);
}

bool SendCoinsEntry::validateAmount() const
{
    auto amount = INTcoinAmount::Parse(m_amountEdit->text());
    return amount.has_value() && amount.value() > 0 && amount.value() <= MAX_MONEY;
}

} // namespace gui
