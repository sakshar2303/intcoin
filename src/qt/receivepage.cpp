// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/receivepage.h>
#include <qt/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/platformstyle.h>
#include <qt/qrcodedialog.h>
#include <qt/walletmodel.h>

#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace gui {

QString PaymentRequest::ToUri() const
{
    QUrl url;
    url.setScheme("intcoin");
    url.setPath(address);

    QUrlQuery query;
    if (amount > 0) {
        query.addQueryItem("amount", INTcoinAmount::Format(amount, UnitDisplayType::INT, false));
    }
    if (!label.isEmpty()) {
        query.addQueryItem("label", label);
    }
    if (!message.isEmpty()) {
        query.addQueryItem("message", message);
    }

    if (!query.isEmpty()) {
        url.setQuery(query);
    }

    return url.toString();
}

PaymentRequest PaymentRequest::FromUri(const QString& uriStr)
{
    PaymentRequest request;

    QUrl url(uriStr);
    if (url.scheme().toLower() != "intcoin") {
        return request;
    }

    request.address = url.path();

    QUrlQuery query(url);
    if (query.hasQueryItem("amount")) {
        auto amount = INTcoinAmount::Parse(query.queryItemValue("amount"));
        if (amount) {
            request.amount = *amount;
        }
    }
    if (query.hasQueryItem("label")) {
        request.label = query.queryItemValue("label");
    }
    if (query.hasQueryItem("message")) {
        request.message = query.queryItemValue("message");
    }

    return request;
}

ReceivePage::ReceivePage(QWidget* parent)
    : QWidget(parent)
{
    SetupUI();
}

void ReceivePage::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(style->Margin(), style->Margin(),
                                   style->Margin(), style->Margin());
    mainLayout->setSpacing(style->Spacing() * 2);

    // Title
    QLabel* titleLabel = new QLabel(tr("Receive Coins"), this);
    titleLabel->setObjectName("titleLabel");
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(fonts::SIZE_TITLE);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    mainLayout->addWidget(titleLabel);

    // Current receiving address section
    QGroupBox* addressGroup = new QGroupBox(tr("Current Receiving Address"), this);
    QVBoxLayout* addressLayout = new QVBoxLayout(addressGroup);

    currentAddressLabel_ = new QLabel(tr("Share this address to receive payments or use as your mining address:"), addressGroup);
    currentAddressLabel_->setObjectName("secondaryLabel");
    addressLayout->addWidget(currentAddressLabel_);

    QHBoxLayout* addressRow = new QHBoxLayout();
    addressDisplay_ = new QLineEdit(addressGroup);
    addressDisplay_->setReadOnly(true);
    addressDisplay_->setFont(GetMonospaceFont());
    addressDisplay_->setPlaceholderText(tr("No address generated"));
    addressRow->addWidget(addressDisplay_, 1);

    copyButton_ = new QPushButton(tr("Copy"), addressGroup);
    connect(copyButton_, &QPushButton::clicked, this, &ReceivePage::OnCopyAddressClicked);
    addressRow->addWidget(copyButton_);

    showQRButton_ = new QPushButton(tr("QR Code"), addressGroup);
    connect(showQRButton_, &QPushButton::clicked, this, &ReceivePage::OnShowQRClicked);
    addressRow->addWidget(showQRButton_);

    generateButton_ = new QPushButton(tr("Generate Receive Address"), addressGroup);
    generateButton_->setToolTip(tr("Generate a new one-time address for receiving payments or mining rewards.\n"
                                   "Each address is derived from your wallet and can only be spent by you."));
    connect(generateButton_, &QPushButton::clicked, this, &ReceivePage::OnGenerateAddressClicked);
    addressRow->addWidget(generateButton_);

    addressLayout->addLayout(addressRow);
    mainLayout->addWidget(addressGroup);

    // Payment request section
    QGroupBox* requestGroup = new QGroupBox(tr("Request Payment"), this);
    QGridLayout* requestLayout = new QGridLayout(requestGroup);
    requestLayout->setSpacing(style->Spacing());

    // Label
    QLabel* labelLabel = new QLabel(tr("Label:"), requestGroup);
    labelEdit_ = new QLineEdit(requestGroup);
    labelEdit_->setPlaceholderText(tr("Enter a label for the address"));
    requestLayout->addWidget(labelLabel, 0, 0);
    requestLayout->addWidget(labelEdit_, 0, 1);

    // Amount
    QLabel* amountLabel = new QLabel(tr("Amount:"), requestGroup);
    QHBoxLayout* amountLayout = new QHBoxLayout();
    amountSpinBox_ = new QDoubleSpinBox(requestGroup);
    amountSpinBox_->setDecimals(4);
    amountSpinBox_->setMinimum(0.0);
    amountSpinBox_->setMaximum(static_cast<double>(MAX_MONEY) / COIN);
    amountSpinBox_->setFont(GetMonospaceFont());
    amountLayout->addWidget(amountSpinBox_);

    QLabel* unitLabel = new QLabel(GetUnitName(displayUnit_), requestGroup);
    amountLayout->addWidget(unitLabel);
    amountLayout->addStretch();

    requestLayout->addWidget(amountLabel, 1, 0);
    requestLayout->addLayout(amountLayout, 1, 1);

    // Message
    QLabel* messageLabel = new QLabel(tr("Message:"), requestGroup);
    messageEdit_ = new QLineEdit(requestGroup);
    messageEdit_->setPlaceholderText(tr("Optional payment message"));
    requestLayout->addWidget(messageLabel, 2, 0);
    requestLayout->addWidget(messageEdit_, 2, 1);

    // Create button
    createRequestButton_ = new QPushButton(tr("Create Request"), requestGroup);
    createRequestButton_->setObjectName("primaryButton");
    connect(createRequestButton_, &QPushButton::clicked, this, &ReceivePage::OnCreateRequestClicked);
    requestLayout->addWidget(createRequestButton_, 3, 1, Qt::AlignRight);

    requestLayout->setColumnStretch(1, 1);
    mainLayout->addWidget(requestGroup);

    // Address list header with delete button
    QHBoxLayout* addressHeaderLayout = new QHBoxLayout();
    QLabel* historyLabel = new QLabel(tr("Your Receiving Addresses"), this);
    historyLabel->setObjectName("titleLabel");
    QFont histFont = historyLabel->font();
    histFont.setPointSize(fonts::SIZE_LARGE);
    historyLabel->setFont(histFont);
    addressHeaderLayout->addWidget(historyLabel);
    addressHeaderLayout->addStretch();

    deleteButton_ = new QPushButton(tr("Delete Selected"), this);
    deleteButton_->setEnabled(false);
    deleteButton_->setToolTip(tr("Remove the selected address from the list"));
    connect(deleteButton_, &QPushButton::clicked, this, &ReceivePage::OnDeleteAddressClicked);
    addressHeaderLayout->addWidget(deleteButton_);
    mainLayout->addLayout(addressHeaderLayout);

    addressTable_ = new QTableView(this);
    SetupTableView(addressTable_);
    addressTable_->setMinimumHeight(150);
    addressTable_->setContextMenuPolicy(Qt::CustomContextMenu);
    addressTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(addressTable_, &QTableView::clicked, this, &ReceivePage::OnAddressSelected);
    connect(addressTable_, &QWidget::customContextMenuRequested,
            this, &ReceivePage::OnAddressContextMenu);
    mainLayout->addWidget(addressTable_, 1);

    setLayout(mainLayout);
}

void ReceivePage::SetWalletModel(WalletModel* model)
{
    walletModel_ = model;

    // Try to initialize address if we have both models now
    if (walletModel_ && addressModel_ && currentAddress_.isEmpty()) {
        InitializeCurrentAddress();
    }
}

void ReceivePage::SetAddressTableModel(AddressTableModel* model)
{
    addressModel_ = model;
    addressTable_->setModel(model);

    if (model) {
        // Configure column widths
        addressTable_->horizontalHeader()->setSectionResizeMode(
            AddressTableModel::Label, QHeaderView::Stretch);
        addressTable_->horizontalHeader()->setSectionResizeMode(
            AddressTableModel::Address, QHeaderView::ResizeToContents);
        addressTable_->horizontalHeader()->setSectionResizeMode(
            AddressTableModel::Type, QHeaderView::ResizeToContents);

        // Connect selection model for delete button state
        connect(addressTable_->selectionModel(), &QItemSelectionModel::selectionChanged,
                this, [this]() {
                    deleteButton_->setEnabled(addressTable_->selectionModel()->hasSelection());
                });

        // Initialize current address display
        InitializeCurrentAddress();
    }
}

void ReceivePage::SetDisplayUnit(UnitDisplayType unit)
{
    displayUnit_ = unit;

    const auto& info = GetUnitInfo(unit);
    amountSpinBox_->setDecimals(info.decimals);
    amountSpinBox_->setMaximum(static_cast<double>(MAX_MONEY) / info.factor);
}

void ReceivePage::GenerateNewAddress()
{
    if (!walletModel_) {
        ShowWarning(this, tr("No Wallet"),
                   tr("No wallet available to generate address."));
        return;
    }

    QString label = labelEdit_ ? labelEdit_->text().trimmed() : QString();
    QString address = walletModel_->getNewAddress(label);

    if (address.isEmpty()) {
        ShowWarning(this, tr("Address Generation Failed"),
                   tr("Failed to generate a new address. Please try again."));
        return;
    }

    // Add new address to the address table model
    if (addressModel_) {
        addressModel_->AddAddress(label, address, AddressTableModel::AddressType::Receiving);
    }

    currentAddress_ = address;
    UpdateCurrentAddress();

    Q_EMIT newAddressGenerated(currentAddress_);
}

void ReceivePage::CreatePaymentRequest()
{
    if (currentAddress_.isEmpty()) {
        ShowWarning(this, tr("No Address"),
                   tr("Please generate an address first."));
        return;
    }

    PaymentRequest request;
    request.address = currentAddress_;
    request.label = labelEdit_->text().trimmed();
    request.message = messageEdit_->text().trimmed();

    const auto& info = GetUnitInfo(displayUnit_);
    request.amount = static_cast<CAmount>(amountSpinBox_->value() * info.factor);

    // Copy URI to clipboard
    QString uri = request.ToUri();
    CopyToClipboard(uri, this);

    ShowInfo(this, tr("Payment Request Created"),
            tr("Payment request URI copied to clipboard:\n\n%1").arg(uri));

    Q_EMIT paymentRequestCreated(request);

    // Add address to model if it has a label
    if (addressModel_ && !request.label.isEmpty()) {
        addressModel_->AddAddress(request.label, request.address,
                                 AddressTableModel::AddressType::Receiving);
    }

    // Clear the form
    labelEdit_->clear();
    messageEdit_->clear();
    amountSpinBox_->setValue(0.0);
}

void ReceivePage::ShowAddressDetails(const QString& address)
{
    currentAddress_ = address;
    UpdateCurrentAddress();

    // Look up label
    if (addressModel_) {
        QString label = addressModel_->GetLabel(address);
        if (!label.isEmpty()) {
            labelEdit_->setText(label);
        }
    }
}

void ReceivePage::OnGenerateAddressClicked()
{
    GenerateNewAddress();
}

void ReceivePage::OnCreateRequestClicked()
{
    CreatePaymentRequest();
}

void ReceivePage::OnCopyAddressClicked()
{
    if (!currentAddress_.isEmpty()) {
        CopyToClipboard(currentAddress_, this);
        ShowInfo(this, tr("Copied"),
                tr("Address copied to clipboard."));
    }
}

void ReceivePage::OnShowQRClicked()
{
    if (currentAddress_.isEmpty()) {
        ShowWarning(this, tr("No Address"),
                   tr("Please generate an address first."));
        return;
    }

    // Get payment details
    QString label = labelEdit_->text().trimmed();
    QString message = messageEdit_->text().trimmed();

    const auto& info = GetUnitInfo(displayUnit_);
    CAmount amount = static_cast<CAmount>(amountSpinBox_->value() * info.factor);

    // Show QR code dialog
    QRCodeDialog dlg(this);
    dlg.setInfo(currentAddress_, label, amount, message);
    dlg.exec();
}

void ReceivePage::OnAddressSelected(const QModelIndex& index)
{
    if (!index.isValid() || !addressModel_) {
        return;
    }

    QString address = addressModel_->GetAddress(index.row());
    if (!address.isEmpty()) {
        ShowAddressDetails(address);
    }
}

void ReceivePage::UpdateCurrentAddress()
{
    if (currentAddress_.isEmpty()) {
        addressDisplay_->clear();
        addressDisplay_->setPlaceholderText(tr("No address generated"));
    } else {
        addressDisplay_->setText(currentAddress_);
    }
}

void ReceivePage::InitializeCurrentAddress()
{
    // If we already have a current address, don't change it
    if (!currentAddress_.isEmpty()) {
        return;
    }

    // Try to get an existing receiving address from the model
    if (addressModel_) {
        QString existingAddress = addressModel_->GetFirstReceivingAddress();
        if (!existingAddress.isEmpty()) {
            currentAddress_ = existingAddress;
            UpdateCurrentAddress();
            return;
        }
    }

    // No existing addresses - auto-generate one if we have a wallet model
    if (walletModel_) {
        QString newAddress = walletModel_->getNewAddress(QString());
        if (!newAddress.isEmpty()) {
            currentAddress_ = newAddress;
            UpdateCurrentAddress();

            // Add to address table model
            if (addressModel_) {
                addressModel_->AddAddress(QString(), newAddress, AddressTableModel::AddressType::Receiving);
            }

            Q_EMIT newAddressGenerated(currentAddress_);
        }
    }
}

void ReceivePage::OnDeleteAddressClicked()
{
    if (!addressModel_ || !addressTable_->selectionModel()->hasSelection()) {
        return;
    }

    QModelIndexList selected = addressTable_->selectionModel()->selectedRows();
    if (selected.isEmpty()) {
        return;
    }

    // Get the address to delete
    int row = selected.first().row();
    QString address = addressModel_->GetAddress(row);
    QString label = addressModel_->GetLabel(row);

    // Confirm deletion
    QMessageBox::StandardButton reply = QMessageBox::question(
        this,
        tr("Delete Address"),
        tr("Are you sure you want to remove address \"%1\" (%2) from the list?\n\n"
           "Note: This only removes it from the display. The address remains valid "
           "and any funds sent to it are still yours.")
            .arg(label.isEmpty() ? tr("Unlabeled") : label)
            .arg(address),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);

    if (reply == QMessageBox::Yes) {
        addressModel_->RemoveAddress(address);

        // Clear current address display if it was the deleted one
        if (currentAddress_ == address) {
            currentAddress_.clear();
            UpdateCurrentAddress();
        }
    }
}

void ReceivePage::OnAddressContextMenu(const QPoint& pos)
{
    QModelIndex index = addressTable_->indexAt(pos);
    if (!index.isValid() || !addressModel_) {
        return;
    }

    QString address = addressModel_->GetAddress(index.row());

    QMenu menu(this);

    QAction* copyAction = menu.addAction(tr("Copy Address"));
    connect(copyAction, &QAction::triggered, this, [this, address]() {
        CopyToClipboard(address, this);
        ShowInfo(this, tr("Copied"), tr("Address copied to clipboard."));
    });

    QAction* copyLabelAction = menu.addAction(tr("Copy Label"));
    connect(copyLabelAction, &QAction::triggered, this, [this, index]() {
        QString label = addressModel_->GetLabel(index.row());
        CopyToClipboard(label, this);
        ShowInfo(this, tr("Copied"), tr("Label copied to clipboard."));
    });

    menu.addSeparator();

    QAction* deleteAction = menu.addAction(tr("Delete"));
    connect(deleteAction, &QAction::triggered, this, [this, index]() {
        addressTable_->selectRow(index.row());
        OnDeleteAddressClicked();
    });

    menu.exec(addressTable_->viewport()->mapToGlobal(pos));
}

} // namespace gui
