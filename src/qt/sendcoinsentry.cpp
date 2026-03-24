// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/sendcoinsentry.h>
#include <qt/addressbookpage.h>
#include <qt/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/platformstyle.h>
#include <qt/walletmodel.h>

#include <QApplication>
#include <QClipboard>
#include <QDoubleSpinBox>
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
    SetupUI();
}

void SendCoinsEntry::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    QGridLayout* layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, style->Spacing());
    layout->setSpacing(style->Spacing());

    // Row 0: Address label and input
    QLabel* payToLabel = new QLabel(tr("Pay To:"), this);
    layout->addWidget(payToLabel, 0, 0);

    QHBoxLayout* addressLayout = new QHBoxLayout();
    addressLayout->setSpacing(style->Spacing());

    addressEdit_ = new QLineEdit(this);
    addressEdit_->setPlaceholderText(tr("Enter an INTcoin address (e.g., int1q...)"));
    addressEdit_->setFont(GetMonospaceFont());
    connect(addressEdit_, &QLineEdit::textChanged, this, &SendCoinsEntry::OnAddressChanged);
    addressLayout->addWidget(addressEdit_, 1);

    addressBookButton_ = new QPushButton(tr("..."), this);
    addressBookButton_->setToolTip(tr("Choose from address book"));
    addressBookButton_->setMaximumWidth(40);
    connect(addressBookButton_, &QPushButton::clicked, this, &SendCoinsEntry::OnAddressBookClicked);
    addressLayout->addWidget(addressBookButton_);

    pasteButton_ = new QPushButton(tr("Paste"), this);
    connect(pasteButton_, &QPushButton::clicked, this, &SendCoinsEntry::OnPasteClicked);
    addressLayout->addWidget(pasteButton_);

    removeButton_ = new QPushButton(tr("Remove"), this);
    connect(removeButton_, &QPushButton::clicked, this, &SendCoinsEntry::OnRemoveClicked);
    addressLayout->addWidget(removeButton_);

    layout->addLayout(addressLayout, 0, 1);

    // Row 1: Address label display
    addressLabel_ = new QLabel(this);
    addressLabel_->setObjectName("secondaryLabel");
    addressLabel_->setVisible(false);
    layout->addWidget(addressLabel_, 1, 1);

    // Row 2: Label
    QLabel* labelLabel = new QLabel(tr("Label:"), this);
    layout->addWidget(labelLabel, 2, 0);

    labelEdit_ = new QLineEdit(this);
    labelEdit_->setPlaceholderText(tr("Optional label for your address book"));
    layout->addWidget(labelEdit_, 2, 1);

    // Row 3: Amount
    QLabel* amountLabel = new QLabel(tr("Amount:"), this);
    layout->addWidget(amountLabel, 3, 0);

    QHBoxLayout* amountLayout = new QHBoxLayout();
    amountLayout->setSpacing(style->Spacing());

    amountSpinBox_ = new QDoubleSpinBox(this);
    amountSpinBox_->setDecimals(4);
    amountSpinBox_->setMinimum(0.0);
    amountSpinBox_->setMaximum(static_cast<double>(MAX_MONEY) / COIN);
    amountSpinBox_->setSingleStep(1.0);
    amountSpinBox_->setFont(GetMonospaceFont());
    connect(amountSpinBox_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &SendCoinsEntry::OnAmountChanged);
    amountLayout->addWidget(amountSpinBox_);

    unitLabel_ = new QLabel(GetUnitName(displayUnit_), this);
    amountLayout->addWidget(unitLabel_);
    amountLayout->addStretch();

    layout->addLayout(amountLayout, 3, 1);

    layout->setColumnStretch(1, 1);
    setLayout(layout);
}

void SendCoinsEntry::SetAddressTableModel(AddressTableModel* model)
{
    addressModel_ = model;
}

void SendCoinsEntry::SetWalletModel(::WalletModel* model)
{
    walletModel_ = model;
}

void SendCoinsEntry::SetDisplayUnit(UnitDisplayType unit)
{
    if (displayUnit_ != unit) {
        displayUnit_ = unit;
        unitLabel_->setText(GetUnitName(unit));

        // Update spinbox decimals based on unit
        const auto& info = GetUnitInfo(unit);
        amountSpinBox_->setDecimals(info.decimals);
        amountSpinBox_->setMaximum(static_cast<double>(MAX_MONEY) / info.factor);
    }
}

SendCoinsRecipient SendCoinsEntry::GetRecipient() const
{
    SendCoinsRecipient recipient;
    recipient.address = addressEdit_->text().trimmed();
    recipient.label = labelEdit_->text().trimmed();

    // Convert display amount to base units
    const auto& info = GetUnitInfo(displayUnit_);
    recipient.amount = static_cast<CAmount>(amountSpinBox_->value() * info.factor);

    return recipient;
}

void SendCoinsEntry::SetRecipient(const SendCoinsRecipient& recipient)
{
    addressEdit_->setText(recipient.address);
    labelEdit_->setText(recipient.label);

    // Convert base units to display amount
    const auto& info = GetUnitInfo(displayUnit_);
    amountSpinBox_->setValue(static_cast<double>(recipient.amount) / info.factor);

    UpdateAddressLabel();
}

void SendCoinsEntry::Clear()
{
    addressEdit_->clear();
    labelEdit_->clear();
    amountSpinBox_->setValue(0.0);
    addressLabel_->clear();
    addressLabel_->setVisible(false);
}

bool SendCoinsEntry::Validate()
{
    bool valid = true;

    // Validate address
    QString address = addressEdit_->text().trimmed();
    if (address.isEmpty()) {
        addressEdit_->setStyleSheet(QString("border-color: %1;").arg(colors::COLOR_ERROR));
        valid = false;
    } else if (!IsValidAddress(address)) {
        addressEdit_->setStyleSheet(QString("border-color: %1;").arg(colors::COLOR_ERROR));
        valid = false;
    } else {
        addressEdit_->setStyleSheet("");
    }

    // Validate amount
    if (amountSpinBox_->value() <= 0) {
        amountSpinBox_->setStyleSheet(QString("border-color: %1;").arg(colors::COLOR_ERROR));
        valid = false;
    } else {
        amountSpinBox_->setStyleSheet("");
    }

    return valid;
}

void SendCoinsEntry::SetFocus()
{
    addressEdit_->setFocus();
}

bool SendCoinsEntry::IsEmpty() const
{
    return addressEdit_->text().isEmpty() &&
           labelEdit_->text().isEmpty() &&
           amountSpinBox_->value() == 0.0;
}

void SendCoinsEntry::OnAddressChanged()
{
    UpdateAddressLabel();
    Q_EMIT addressChanged();
}

void SendCoinsEntry::OnAmountChanged()
{
    Q_EMIT amountChanged();
}

void SendCoinsEntry::OnRemoveClicked()
{
    Q_EMIT removeEntry(this);
}

void SendCoinsEntry::OnAddressBookClicked()
{
    if (!walletModel_) {
        return;
    }

    // Open address book dialog for selecting a sending address
    AddressBookPage dlg(
        PlatformStyle::Instance(),
        AddressBookPage::ForSelection,
        AddressBookPage::SendingTab,
        this);
    dlg.setModel(walletModel_);

    if (dlg.exec() == QDialog::Accepted) {
        QString selectedAddress = dlg.getReturnValue();
        if (!selectedAddress.isEmpty()) {
            addressEdit_->setText(selectedAddress);
        }
    }
}

void SendCoinsEntry::OnPasteClicked()
{
    QString text = GetClipboardText();
    if (!text.isEmpty()) {
        // Parse address from clipboard (handle URIs)
        QString address = ParseAddressInput(text);
        addressEdit_->setText(address);
    }
}

void SendCoinsEntry::UpdateAddressLabel()
{
    QString address = addressEdit_->text().trimmed();

    if (addressModel_ && !address.isEmpty()) {
        QString label = addressModel_->GetLabel(address);
        if (!label.isEmpty()) {
            addressLabel_->setText(tr("(%1)").arg(label));
            addressLabel_->setVisible(true);
            return;
        }
    }

    addressLabel_->setVisible(false);
}

} // namespace gui
