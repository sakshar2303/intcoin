// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/sendcoinspage.h>
#include <qt/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/walletmodel.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/platformstyle.h>

#include <QButtonGroup>
#include <QCheckBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

// Block target spacing in seconds (2 minutes for INTcoin)
static constexpr int BLOCK_TARGET_SPACING = 120;

// Confirmation target mapping for slider values 1-10
// Maps slider value to number of blocks for confirmation
static int GetConfTargetForSlider(int sliderValue)
{
    // Map 1-10 slider to confirmation targets:
    // 1 = 144 blocks (~4.8 hours, economy)
    // 5 = 6 blocks (~12 min, normal)
    // 10 = 2 blocks (~4 min, priority)
    static constexpr int targets[] = {144, 72, 36, 18, 6, 4, 3, 2, 2, 2};
    if (sliderValue < 1) return targets[0];
    if (sliderValue > 10) return targets[9];
    return targets[sliderValue - 1];
}

SendCoinsPage::SendCoinsPage(QWidget* parent)
    : QWidget(parent)
{
    SetupUI();
    AddEntry();  // Start with one recipient

    // Setup timer to periodically refresh smart fee estimates
    smartFeeTimer_ = new QTimer(this);
    smartFeeTimer_->setInterval(30000);  // Update every 30 seconds
    connect(smartFeeTimer_, &QTimer::timeout, this, &SendCoinsPage::OnSmartFeeUpdated);
    smartFeeTimer_->start();
}

void SendCoinsPage::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    mainLayout_ = new QVBoxLayout(this);
    mainLayout_->setContentsMargins(style->Margin(), style->Margin(),
                                    style->Margin(), style->Margin());
    mainLayout_->setSpacing(style->Spacing());

    // Title
    QLabel* titleLabel = new QLabel(tr("Send Coins"), this);
    titleLabel->setObjectName("titleLabel");
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(fonts::SIZE_TITLE);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    mainLayout_->addWidget(titleLabel);

    // Balance display
    QHBoxLayout* balanceLayout = new QHBoxLayout();
    QLabel* balanceTitle = new QLabel(tr("Available:"), this);
    balanceTitle->setObjectName("secondaryLabel");
    balanceLabel_ = new QLabel("0.0000 INT", this);
    balanceLabel_->setFont(GetMonospaceFont());
    balanceLayout->addWidget(balanceTitle);
    balanceLayout->addWidget(balanceLabel_);
    balanceLayout->addStretch();
    mainLayout_->addLayout(balanceLayout);

    // Scroll area for entries
    scrollArea_ = new QScrollArea(this);
    scrollArea_->setWidgetResizable(true);
    scrollArea_->setFrameShape(QFrame::NoFrame);

    entriesWidget_ = new QWidget(scrollArea_);
    entriesLayout_ = new QVBoxLayout(entriesWidget_);
    entriesLayout_->setContentsMargins(0, 0, 0, 0);
    entriesLayout_->setSpacing(style->Spacing() * 2);
    entriesLayout_->addStretch();

    scrollArea_->setWidget(entriesWidget_);
    mainLayout_->addWidget(scrollArea_, 1);

    // Add recipient button
    QHBoxLayout* addLayout = new QHBoxLayout();
    addRecipientButton_ = new QPushButton(tr("+ Add Recipient"), this);
    connect(addRecipientButton_, &QPushButton::clicked, this, &SendCoinsPage::OnAddRecipientClicked);
    addLayout->addWidget(addRecipientButton_);

    clearAllButton_ = new QPushButton(tr("Clear All"), this);
    connect(clearAllButton_, &QPushButton::clicked, this, &SendCoinsPage::OnClearAllClicked);
    addLayout->addWidget(clearAllButton_);
    addLayout->addStretch();
    mainLayout_->addLayout(addLayout);

    // Fee section
    QFrame* feeFrame = new QFrame(this);
    feeFrame->setFrameShape(QFrame::StyledPanel);
    QVBoxLayout* feeLayout = new QVBoxLayout(feeFrame);
    feeLayout->setContentsMargins(style->Padding(), style->Padding(),
                                  style->Padding(), style->Padding());

    QLabel* feeTitle = new QLabel(tr("Transaction Fee"), feeFrame);
    feeTitle->setObjectName("titleLabel");
    feeLayout->addWidget(feeTitle);

    // Use recommended fee checkbox
    useRecommendedFeeCheckbox_ = new QCheckBox(tr("Use recommended fee"), feeFrame);
    useRecommendedFeeCheckbox_->setChecked(true);
    useRecommendedFeeCheckbox_->setToolTip(tr("Automatically use the fee rate recommended by the network based on current conditions"));
    connect(useRecommendedFeeCheckbox_, &QCheckBox::toggled, this, &SendCoinsPage::OnUseRecommendedFeeToggled);
    feeLayout->addWidget(useRecommendedFeeCheckbox_);

    // Fee preset buttons
    QHBoxLayout* presetLayout = new QHBoxLayout();
    presetLayout->setSpacing(style->Spacing());

    feePresetGroup_ = new QButtonGroup(this);

    economyButton_ = new QPushButton(tr("Economy"), feeFrame);
    economyButton_->setToolTip(tr("~4-5 hours (144 blocks)"));
    economyButton_->setCheckable(true);
    feePresetGroup_->addButton(economyButton_, 1);
    presetLayout->addWidget(economyButton_);

    normalButton_ = new QPushButton(tr("Normal"), feeFrame);
    normalButton_->setToolTip(tr("~12 minutes (6 blocks)"));
    normalButton_->setCheckable(true);
    normalButton_->setChecked(true);
    feePresetGroup_->addButton(normalButton_, 5);
    presetLayout->addWidget(normalButton_);

    priorityButton_ = new QPushButton(tr("Priority"), feeFrame);
    priorityButton_->setToolTip(tr("~4 minutes (2 blocks)"));
    priorityButton_->setCheckable(true);
    feePresetGroup_->addButton(priorityButton_, 10);
    presetLayout->addWidget(priorityButton_);

    connect(feePresetGroup_, &QButtonGroup::idClicked, this, &SendCoinsPage::OnFeePresetClicked);
    feeLayout->addLayout(presetLayout);

    // Fee slider with labels
    QHBoxLayout* feeSliderLayout = new QHBoxLayout();
    QLabel* slowLabel = new QLabel(tr("Economy"), feeFrame);
    slowLabel->setObjectName("secondaryLabel");
    feeSliderLayout->addWidget(slowLabel);

    feeSlider_ = new QSlider(Qt::Horizontal, feeFrame);
    feeSlider_->setMinimum(1);
    feeSlider_->setMaximum(10);
    feeSlider_->setValue(feeLevel_);
    feeSlider_->setTickPosition(QSlider::TicksBelow);
    feeSlider_->setTickInterval(1);
    connect(feeSlider_, &QSlider::valueChanged, this, &SendCoinsPage::OnFeeSliderChanged);
    feeSliderLayout->addWidget(feeSlider_, 1);

    QLabel* fastLabel = new QLabel(tr("Priority"), feeFrame);
    fastLabel->setObjectName("secondaryLabel");
    feeSliderLayout->addWidget(fastLabel);
    feeLayout->addLayout(feeSliderLayout);

    // Confirmation time estimate
    confirmTimeLabel_ = new QLabel(feeFrame);
    confirmTimeLabel_->setObjectName("secondaryLabel");
    confirmTimeLabel_->setAlignment(Qt::AlignCenter);
    feeLayout->addWidget(confirmTimeLabel_);

    // Fee details grid
    QGridLayout* feeDetailsLayout = new QGridLayout();
    feeDetailsLayout->setSpacing(style->Spacing() / 2);

    // Fee rate label
    QLabel* feeRateTitle = new QLabel(tr("Fee rate:"), feeFrame);
    feeRateTitle->setObjectName("secondaryLabel");
    feeDetailsLayout->addWidget(feeRateTitle, 0, 0);

    feeRateLabel_ = new QLabel(tr("0.0001 INT/kB"), feeFrame);
    feeRateLabel_->setFont(GetMonospaceFont());
    feeRateLabel_->setAlignment(Qt::AlignRight);
    feeDetailsLayout->addWidget(feeRateLabel_, 0, 1);

    // Transaction size estimate
    QLabel* txSizeTitle = new QLabel(tr("Estimated size:"), feeFrame);
    txSizeTitle->setObjectName("secondaryLabel");
    feeDetailsLayout->addWidget(txSizeTitle, 1, 0);

    txSizeLabel_ = new QLabel(tr("~5,100 bytes"), feeFrame);
    txSizeLabel_->setFont(GetMonospaceFont());
    txSizeLabel_->setAlignment(Qt::AlignRight);
    feeDetailsLayout->addWidget(txSizeLabel_, 1, 1);

    // Estimated fee
    QLabel* estFeeTitle = new QLabel(tr("Estimated fee:"), feeFrame);
    estFeeTitle->setObjectName("secondaryLabel");
    feeDetailsLayout->addWidget(estFeeTitle, 2, 0);

    estimatedFeeLabel_ = new QLabel(tr("0.0001 INT"), feeFrame);
    estimatedFeeLabel_->setFont(GetMonospaceFont());
    estimatedFeeLabel_->setAlignment(Qt::AlignRight);
    feeDetailsLayout->addWidget(estimatedFeeLabel_, 2, 1);

    feeDetailsLayout->setColumnStretch(1, 1);
    feeLayout->addLayout(feeDetailsLayout);

    // Subtract fee checkbox
    subtractFeeCheckbox_ = new QCheckBox(tr("Subtract fee from amount"), feeFrame);
    feeLayout->addWidget(subtractFeeCheckbox_);

    mainLayout_->addWidget(feeFrame);

    // Initialize fee display
    UpdateFeeDisplay();

    // Summary section
    QFrame* summaryFrame = new QFrame(this);
    summaryFrame->setFrameShape(QFrame::StyledPanel);
    QGridLayout* summaryLayout = new QGridLayout(summaryFrame);
    summaryLayout->setContentsMargins(style->Padding(), style->Padding(),
                                      style->Padding(), style->Padding());

    QLabel* amountTitle = new QLabel(tr("Amount:"), summaryFrame);
    totalAmountLabel_ = new QLabel("0.0000 INT", summaryFrame);
    totalAmountLabel_->setFont(GetMonospaceFont());
    totalAmountLabel_->setAlignment(Qt::AlignRight);

    QLabel* feeLabelTitle = new QLabel(tr("Fee:"), summaryFrame);
    feeLabel_ = new QLabel("0.0000 INT", summaryFrame);
    feeLabel_->setFont(GetMonospaceFont());
    feeLabel_->setAlignment(Qt::AlignRight);

    QLabel* totalTitle = new QLabel(tr("Total:"), summaryFrame);
    totalTitle->setFont(GetMonospaceFont());
    QFont boldFont = totalTitle->font();
    boldFont.setBold(true);
    totalTitle->setFont(boldFont);

    totalWithFeeLabel_ = new QLabel("0.0000 INT", summaryFrame);
    totalWithFeeLabel_->setFont(GetMonospaceFont());
    totalWithFeeLabel_->setAlignment(Qt::AlignRight);
    QFont totalFont = totalWithFeeLabel_->font();
    totalFont.setBold(true);
    totalWithFeeLabel_->setFont(totalFont);

    summaryLayout->addWidget(amountTitle, 0, 0);
    summaryLayout->addWidget(totalAmountLabel_, 0, 1);
    summaryLayout->addWidget(feeLabelTitle, 1, 0);
    summaryLayout->addWidget(feeLabel_, 1, 1);
    summaryLayout->addWidget(totalTitle, 2, 0);
    summaryLayout->addWidget(totalWithFeeLabel_, 2, 1);
    summaryLayout->setColumnStretch(1, 1);

    mainLayout_->addWidget(summaryFrame);

    // Action buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    cancelButton_ = new QPushButton(tr("Cancel"), this);
    connect(cancelButton_, &QPushButton::clicked, this, &SendCoinsPage::OnCancelClicked);
    buttonLayout->addWidget(cancelButton_);

    sendButton_ = new QPushButton(tr("Send"), this);
    sendButton_->setObjectName("primaryButton");
    connect(sendButton_, &QPushButton::clicked, this, &SendCoinsPage::OnSendClicked);
    buttonLayout->addWidget(sendButton_);

    mainLayout_->addLayout(buttonLayout);

    setLayout(mainLayout_);
}

void SendCoinsPage::SetAddressTableModel(AddressTableModel* model)
{
    addressModel_ = model;
    for (auto* entry : entries_) {
        entry->SetAddressTableModel(model);
    }
}

void SendCoinsPage::SetWalletModel(::WalletModel* model)
{
    walletModel_ = model;
    for (auto* entry : entries_) {
        entry->SetWalletModel(model);
    }

    // Fetch initial smart fee estimate
    if (walletModel_ && walletModel_->node()) {
        OnSmartFeeUpdated();
    }
}

void SendCoinsPage::SetDisplayUnit(UnitDisplayType unit)
{
    displayUnit_ = unit;
    for (auto* entry : entries_) {
        entry->SetDisplayUnit(unit);
    }
    SetBalance(balance_);  // Refresh display
    UpdateTotalDisplay();
}

void SendCoinsPage::SetBalance(CAmount balance)
{
    balance_ = balance;
    balanceLabel_->setText(INTcoinAmount::FormatWithUnit(balance, displayUnit_));
}

QList<SendCoinsRecipient> SendCoinsPage::GetRecipients() const
{
    QList<SendCoinsRecipient> recipients;
    for (const auto* entry : entries_) {
        if (!entry->IsEmpty()) {
            recipients.append(entry->GetRecipient());
        }
    }
    return recipients;
}

void SendCoinsPage::Clear()
{
    // Remove all but one entry
    while (entries_.size() > 1) {
        SendCoinsEntry* entry = entries_.takeLast();
        entriesLayout_->removeWidget(entry);
        entry->deleteLater();
    }

    // Clear the remaining entry
    if (!entries_.isEmpty()) {
        entries_.first()->Clear();
    }

    UpdateTotalDisplay();
}

SendCoinsEntry* SendCoinsPage::AddEntry()
{
    SendCoinsEntry* entry = new SendCoinsEntry(entriesWidget_);
    entry->SetAddressTableModel(addressModel_);
    entry->SetWalletModel(walletModel_);
    entry->SetDisplayUnit(displayUnit_);

    connect(entry, &SendCoinsEntry::removeEntry, this, &SendCoinsPage::OnEntryRemoved);
    connect(entry, &SendCoinsEntry::amountChanged, this, &SendCoinsPage::OnAmountChanged);

    // Insert before the stretch
    int insertPos = entriesLayout_->count() - 1;
    entriesLayout_->insertWidget(insertPos, entry);
    entries_.append(entry);

    entry->SetFocus();

    // Update fee display (transaction size estimate may change)
    UpdateFeeDisplay();

    return entry;
}

bool SendCoinsPage::PrepareTransaction()
{
    // Validate all entries
    bool allValid = true;
    for (auto* entry : entries_) {
        if (!entry->IsEmpty() && !entry->Validate()) {
            allValid = false;
        }
    }

    if (!allValid) {
        ShowError(this, tr("Invalid Input"), tr("Please correct the highlighted fields."));
        return false;
    }

    // Check for dust outputs
    for (const auto* entry : entries_) {
        if (!entry->IsEmpty()) {
            CAmount amount = entry->GetRecipient().amount;
            if (amount > 0 && amount < gui::DUST_THRESHOLD) {
                ShowError(this, tr("Dust Output"),
                         tr("One or more outputs are too small to be economically spendable.\n"
                            "Minimum amount: %1")
                             .arg(INTcoinAmount::FormatWithUnit(gui::DUST_THRESHOLD, displayUnit_)));
                return false;
            }
        }
    }

    // Check fee is not excessive
    CAmount fee = CalculateFee();
    if (fee > gui::MAX_FEE) {
        ShowError(this, tr("Excessive Fee"),
                 tr("The transaction fee is unusually high (%1).\n"
                    "This may indicate an error. Maximum allowed: %2")
                     .arg(INTcoinAmount::FormatWithUnit(fee, displayUnit_))
                     .arg(INTcoinAmount::FormatWithUnit(gui::MAX_FEE, displayUnit_)));
        return false;
    }

    // Check total amount
    CAmount total = CalculateTotalAmount() + fee;
    if (total > balance_) {
        ShowError(this, tr("Insufficient Funds"),
                 tr("The total amount exceeds your available balance."));
        return false;
    }

    return true;
}

void SendCoinsPage::SetRecipient(const SendCoinsRecipient& recipient)
{
    // Clear existing entries and set the recipient
    Clear();
    SendCoinsEntry* entry = AddEntry();
    if (entry) {
        entry->SetRecipient(recipient);
    }
}

void SendCoinsPage::SetAddress(const QString& address)
{
    // Set address in first empty entry, or create new one
    for (auto* entry : entries_) {
        if (entry->IsEmpty()) {
            SendCoinsRecipient recipient;
            recipient.address = address;
            entry->SetRecipient(recipient);
            return;
        }
    }

    // No empty entry, create new one
    SendCoinsEntry* entry = AddEntry();
    SendCoinsRecipient recipient;
    recipient.address = address;
    entry->SetRecipient(recipient);
}

void SendCoinsPage::UpdateFee()
{
    UpdateFeeDisplay();
    UpdateTotalDisplay();
}

void SendCoinsPage::UpdateFeeDisplay()
{
    // Get current fee rate
    CAmount feeRate;
    if (useRecommendedFee_ && smartFeeRate_ > 0) {
        feeRate = smartFeeRate_;
    } else {
        // Fallback: scale by slider level
        feeRate = (feeLevel_ * DEFAULT_FEE_PER_KB) / 5;
    }

    // Update fee rate label
    feeRateLabel_->setText(tr("%1/kB").arg(INTcoinAmount::FormatWithUnit(feeRate, displayUnit_)));

    // Update confirmation time estimate
    UpdateConfirmationTimeLabel();

    // Update transaction size estimate
    int txSize = EstimateTransactionSize();
    if (txSize > 0) {
        txSizeLabel_->setText(tr("~%L1 bytes").arg(txSize));

        // Calculate and display estimated fee
        CAmount estimatedFee = (static_cast<int64_t>(txSize) * feeRate) / 1000;
        estimatedFeeLabel_->setText(INTcoinAmount::FormatWithUnit(estimatedFee, displayUnit_));
    } else {
        txSizeLabel_->setText(tr("--"));
        estimatedFeeLabel_->setText(tr("--"));
    }
}

void SendCoinsPage::UpdateSmartFeeEstimate()
{
    if (!walletModel_ || !walletModel_->node()) {
        return;
    }

    int confTarget = GetConfirmationTarget();
    auto result = walletModel_->node()->EstimateSmartFee(confTarget, true);

    if (result) {
        smartFeeRate_ = *result;
        UpdateFeeDisplay();
        UpdateTotalDisplay();
    }
}

void SendCoinsPage::UpdateConfirmationTimeLabel()
{
    int confTarget = GetConfirmationTarget();
    QString timeStr = FormatConfirmationTime(confTarget);
    confirmTimeLabel_->setText(tr("Estimated confirmation: %1 (%2 blocks)")
        .arg(timeStr)
        .arg(confTarget));
}

int SendCoinsPage::GetConfirmationTarget() const
{
    return GetConfTargetForSlider(feeLevel_);
}

int SendCoinsPage::EstimateTransactionSize() const
{
    // Count non-empty recipients
    int numRecipients = 0;
    for (const auto* entry : entries_) {
        if (!entry->IsEmpty()) {
            ++numRecipients;
        }
    }

    if (numRecipients == 0) {
        return 0;
    }

    // Estimate transaction size for Dilithium5:
    // - Each input: ~5000 bytes (4627 signature + overhead)
    // - Each output: ~2700 bytes (2592 pubkey hash + overhead)
    // - Transaction overhead: ~100 bytes
    // Rough estimate: 1 input + N outputs + 1 change output
    return 5000 + (numRecipients + 1) * 100;
}

QString SendCoinsPage::FormatConfirmationTime(int blocks) const
{
    // Each block is approximately BLOCK_TARGET_SPACING seconds
    int64_t seconds = static_cast<int64_t>(blocks) * BLOCK_TARGET_SPACING;

    if (seconds < 60) {
        return tr("< 1 min");
    } else if (seconds < 3600) {
        int mins = static_cast<int>(seconds / 60);
        return tr("~%1 min").arg(mins);
    } else if (seconds < 86400) {
        int hours = static_cast<int>(seconds / 3600);
        int mins = static_cast<int>((seconds % 3600) / 60);
        if (mins > 0) {
            return tr("~%1h %2m").arg(hours).arg(mins);
        }
        return tr("~%1 hour(s)").arg(hours);
    } else {
        int days = static_cast<int>(seconds / 86400);
        return tr("~%1 day(s)").arg(days);
    }
}

void SendCoinsPage::OnAddRecipientClicked()
{
    AddEntry();
}

void SendCoinsPage::OnClearAllClicked()
{
    if (AskConfirmation(this, tr("Clear All"),
                        tr("Are you sure you want to clear all recipients?"))) {
        Clear();
    }
}

void SendCoinsPage::OnSendClicked()
{
    // Prevent double-click during send
    if (isSending_) {
        return;
    }

    if (!PrepareTransaction()) {
        return;
    }

    QList<SendCoinsRecipient> recipients = GetRecipients();
    if (recipients.isEmpty()) {
        ShowError(this, tr("No Recipients"),
                 tr("Please add at least one recipient."));
        return;
    }

    CAmount fee = CalculateFee();

    // Build confirmation message
    QString message = tr("Send %1 to %2 recipient(s)?\n\nFee: %3")
        .arg(INTcoinAmount::FormatWithUnit(CalculateTotalAmount(), displayUnit_))
        .arg(recipients.size())
        .arg(INTcoinAmount::FormatWithUnit(fee, displayUnit_));

    if (AskConfirmation(this, tr("Confirm Send"), message)) {
        // Disable UI during send to prevent double-click
        isSending_ = true;
        sendButton_->setEnabled(false);
        sendButton_->setText(tr("Sending..."));
        addRecipientButton_->setEnabled(false);
        clearAllButton_->setEnabled(false);

        Q_EMIT sendCoins(recipients, fee);
    }
}

void SendCoinsPage::OnSendResult(bool success, const QString& message)
{
    // Re-enable UI
    isSending_ = false;
    sendButton_->setEnabled(true);
    sendButton_->setText(tr("Send"));
    addRecipientButton_->setEnabled(true);
    clearAllButton_->setEnabled(true);

    if (success) {
        // Clear form on successful send
        Clear();
        ShowInfo(this, tr("Transaction Sent"), message);
    } else {
        ShowError(this, tr("Send Failed"), message);
    }
}

void SendCoinsPage::OnCancelClicked()
{
    Q_EMIT cancelled();
}

void SendCoinsPage::OnEntryRemoved(SendCoinsEntry* entry)
{
    if (entries_.size() <= 1) {
        // Don't remove the last entry, just clear it
        entry->Clear();
        UpdateFeeDisplay();  // Refresh fee when entry is cleared
        return;
    }

    entries_.removeOne(entry);
    entriesLayout_->removeWidget(entry);
    entry->deleteLater();

    UpdateFeeDisplay();  // Transaction size changed
    UpdateTotalDisplay();
}

void SendCoinsPage::OnAmountChanged()
{
    UpdateFeeDisplay();  // Transaction size may have changed
    UpdateTotalDisplay();
}

void SendCoinsPage::OnFeeSliderChanged(int value)
{
    feeLevel_ = value;

    // Update preset button selection to match slider
    // Deselect all if not matching a preset exactly
    if (value == 1) {
        economyButton_->setChecked(true);
    } else if (value == 5) {
        normalButton_->setChecked(true);
    } else if (value == 10) {
        priorityButton_->setChecked(true);
    } else {
        // Uncheck all presets when using custom value
        feePresetGroup_->setExclusive(false);
        economyButton_->setChecked(false);
        normalButton_->setChecked(false);
        priorityButton_->setChecked(false);
        feePresetGroup_->setExclusive(true);
    }

    // Refresh smart fee for new target
    if (useRecommendedFee_) {
        UpdateSmartFeeEstimate();
    }

    UpdateFee();
}

void SendCoinsPage::OnFeePresetClicked(int presetId)
{
    // presetId matches the slider value for each preset
    feeSlider_->setValue(presetId);
    // OnFeeSliderChanged will be called automatically
}

void SendCoinsPage::OnUseRecommendedFeeToggled(bool checked)
{
    useRecommendedFee_ = checked;

    // Enable/disable manual fee controls based on checkbox
    feeSlider_->setEnabled(!checked || true);  // Always enable slider for target selection
    economyButton_->setEnabled(true);
    normalButton_->setEnabled(true);
    priorityButton_->setEnabled(true);

    if (checked) {
        UpdateSmartFeeEstimate();
    }

    UpdateFee();
}

void SendCoinsPage::OnSmartFeeUpdated()
{
    if (useRecommendedFee_) {
        UpdateSmartFeeEstimate();
    }
}

void SendCoinsPage::UpdateTotalDisplay()
{
    CAmount amount = CalculateTotalAmount();
    CAmount fee = CalculateFee();
    CAmount total = amount + fee;

    totalAmountLabel_->setText(INTcoinAmount::FormatWithUnit(amount, displayUnit_));
    feeLabel_->setText(INTcoinAmount::FormatWithUnit(fee, displayUnit_));
    totalWithFeeLabel_->setText(INTcoinAmount::FormatWithUnit(total, displayUnit_));

    // Highlight if exceeds balance
    if (total > balance_) {
        totalWithFeeLabel_->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
    } else {
        totalWithFeeLabel_->setStyleSheet("");
    }
}

CAmount SendCoinsPage::CalculateTotalAmount() const
{
    CAmount total = 0;
    for (const auto* entry : entries_) {
        if (!entry->IsEmpty()) {
            total += entry->GetRecipient().amount;
        }
    }
    return total;
}

CAmount SendCoinsPage::CalculateFee() const
{
    int estimatedSize = EstimateTransactionSize();
    if (estimatedSize == 0) {
        return 0;
    }

    // Use smart fee rate if available and enabled
    CAmount feeRate;
    if (useRecommendedFee_ && smartFeeRate_ > 0) {
        feeRate = smartFeeRate_;
    } else {
        // Fallback: scale by slider level
        feeRate = (feeLevel_ * DEFAULT_FEE_PER_KB) / 5;
    }

    // Ensure minimum relay fee
    if (feeRate < MIN_RELAY_FEE_PER_KB) {
        feeRate = MIN_RELAY_FEE_PER_KB;
    }

    return (static_cast<int64_t>(estimatedSize) * feeRate) / 1000;
}

} // namespace gui
