// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/walletmodel.h>
#include <qt/addresstablemodel.h>
#include <qt/recentrequeststablemodel.h>
#include <qt/transactiontablemodel.h>

#include <QJsonObject>
#include <QTimer>

// ============================================================================
// WalletModelUnlockContext
// ============================================================================

WalletModelUnlockContext::WalletModelUnlockContext(WalletModel* wallet, bool wasLocked, bool valid)
    : m_wallet(wallet), m_wasLocked(wasLocked), m_valid(valid)
{
}

WalletModelUnlockContext::~WalletModelUnlockContext()
{
    if (m_valid && m_wasLocked && m_wallet) {
        m_wallet->setWalletLocked(true);
    }
}

WalletModelUnlockContext::WalletModelUnlockContext(WalletModelUnlockContext&& other)
    : m_wallet(other.m_wallet), m_wasLocked(other.m_wasLocked), m_valid(other.m_valid)
{
    other.m_valid = false;
}

// ============================================================================
// WalletModel
// ============================================================================

WalletModel::WalletModel(gui::INodeInterface* node, OptionsModel* optionsModel, QObject* parent)
    : QObject(parent)
    , m_node(node)
    , m_optionsModel(optionsModel)
{
    // Initialize sub-models
    m_addressTableModel = new gui::AddressTableModel(this);
    m_transactionTableModel = new gui::TransactionTableModel(this);
    m_recentRequestsTableModel = new gui::RecentRequestsTableModel(this);

    // Subscribe to core signals
    subscribeToCoreSignals();

    // Initial balance fetch
    updateBalance();
}

WalletModel::~WalletModel()
{
    unsubscribeFromCoreSignals();
}

// ============================================================================
// Encryption
// ============================================================================

WalletModel::EncryptionStatus WalletModel::getEncryptionStatus() const
{
    return m_cachedEncryptionStatus;
}

bool WalletModel::isLocked() const
{
    return m_cachedEncryptionStatus == Locked;
}

bool WalletModel::setWalletEncrypted(const QString& passphrase)
{
    if (!m_node || !m_node->HasWallet()) {
        return false;
    }

    if (passphrase.isEmpty()) {
        return false;
    }

    // Encrypt the wallet (one-way operation - cannot unencrypt)
    bool success = m_node->EncryptWallet(passphrase.toStdString());
    if (!success) {
        return false;
    }

    // Update cached status - wallet is now encrypted and locked
    m_cachedEncryptionStatus = Locked;
    Q_EMIT encryptionStatusChanged();

    return true;
}

bool WalletModel::setWalletLocked(bool locked, const QString& passphrase)
{
    if (!m_node || !m_node->HasWallet()) {
        return false;
    }

    // Cannot lock an unencrypted wallet
    if (m_cachedEncryptionStatus == Unencrypted) {
        return !locked;  // Always "unlocked" if unencrypted
    }

    if (locked) {
        // Lock the wallet
        if (!m_node->LockWallet()) {
            return false;
        }
        m_cachedEncryptionStatus = Locked;
    } else {
        // Unlock the wallet with passphrase
        if (passphrase.isEmpty()) {
            return false;
        }
        if (!m_node->UnlockWallet(passphrase.toStdString())) {
            return false;
        }
        m_cachedEncryptionStatus = Unlocked;
    }

    Q_EMIT encryptionStatusChanged();
    return true;
}

bool WalletModel::changePassphrase(const QString& oldPass, const QString& newPass)
{
    if (!m_node || !m_node->HasWallet()) {
        return false;
    }

    // Cannot change passphrase on unencrypted wallet
    if (m_cachedEncryptionStatus == Unencrypted) {
        return false;
    }

    if (oldPass.isEmpty() || newPass.isEmpty()) {
        return false;
    }

    return m_node->ChangePassphrase(oldPass.toStdString(), newPass.toStdString());
}

WalletModelUnlockContext WalletModel::requestUnlock()
{
    bool wasLocked = isLocked();
    if (wasLocked) {
        // Emit signal to request passphrase from UI
        Q_EMIT requireUnlock();
    }
    // Return context - if wallet was locked and is now unlocked, context is valid
    return WalletModelUnlockContext(this, wasLocked, !isLocked());
}

// ============================================================================
// Address Operations
// ============================================================================

bool WalletModel::validateAddress(const QString& address) const
{
    if (!m_node) return false;
    return m_node->ValidateAddress(address.toStdString());
}

QString WalletModel::getNewAddress(const QString& label)
{
    if (!m_node || !m_node->HasWallet()) return QString();

    auto result = m_node->GetNewAddress(label);
    if (result) {
        Q_EMIT notifyAddressBookChanged(*result, label, true, "receive", 1);
        return *result;
    }
    return QString();
}

QString WalletModel::labelForAddress(const QString& address) const
{
    if (!m_node || !m_node->HasWallet()) return QString();

    auto result = m_node->ListAddresses();
    if (!result) return QString();

    for (const auto& val : *result) {
        QJsonObject info = val.toObject();
        if (info["address"].toString() == address) {
            return info["label"].toString();
        }
    }
    return QString();
}

bool WalletModel::setAddressLabel(const QString& address, const QString& label)
{
    if (!m_node || !m_node->HasWallet()) return false;
    return m_node->SetAddressLabel(address, label);
}

bool WalletModel::isMine(const QString& address) const
{
    if (!m_node || !m_node->HasWallet()) return false;

    auto result = m_node->ListAddresses();
    if (!result) return false;

    for (const auto& val : *result) {
        QJsonObject info = val.toObject();
        if (info["address"].toString() == address) {
            return true;
        }
    }
    return false;
}

// ============================================================================
// Send Operations
// ============================================================================

WalletModelStatus WalletModel::prepareTransaction(const QList<SendCoinsRecipient>& recipients,
                                                   int64_t& fee,
                                                   QString& outTx)
{
    if (!m_node || !m_node->HasWallet()) {
        return WalletModelStatus::WalletNotAvailable;
    }

    if (isLocked()) {
        return WalletModelStatus::WalletLocked;
    }

    // Validate all recipients
    int64_t totalAmount = 0;
    for (const auto& recipient : recipients) {
        if (!validateAddress(recipient.address)) {
            return WalletModelStatus::InvalidAddress;
        }
        if (recipient.amount <= 0) {
            return WalletModelStatus::InvalidAmount;
        }
        totalAmount += recipient.amount;
    }

    // Check balance
    if (totalAmount > m_cachedBalance.confirmed) {
        return WalletModelStatus::AmountExceedsBalance;
    }

    // Estimate fee (simplified - in real impl would use fee estimation)
    fee = 1000; // 0.0001 INT minimum fee

    if (totalAmount + fee > m_cachedBalance.confirmed) {
        return WalletModelStatus::AmountWithFeeExceedsBalance;
    }

    // Transaction hex would be generated here
    outTx = QString("(transaction prepared)");

    return WalletModelStatus::OK;
}

WalletModelStatus WalletModel::sendCoins(const QList<SendCoinsRecipient>& recipients)
{
    if (!m_node || !m_node->HasWallet()) {
        return WalletModelStatus::WalletNotAvailable;
    }

    if (isLocked()) {
        return WalletModelStatus::WalletLocked;
    }

    // Send to each recipient
    for (const auto& recipient : recipients) {
        auto result = m_node->SendToAddress(
            recipient.address,
            recipient.amount,
            recipient.message
        );

        if (!result) {
            return WalletModelStatus::TransactionCreationFailed;
        }
    }

    return WalletModelStatus::OK;
}

// ============================================================================
// Message Signing
// ============================================================================

bool WalletModel::signMessage(const QString& address, const QString& message, QString& signature)
{
    if (!m_node || !m_node->HasWallet()) return false;

    auto result = m_node->SignMessage(address, message);
    if (result) {
        signature = *result;
        return true;
    }
    return false;
}

bool WalletModel::verifyMessage(const QString& address, const QString& message, const QString& signature)
{
    if (!m_node) return false;
    auto result = m_node->VerifyMessage(address, signature, message);
    return result && *result;
}

bool WalletModel::abandonTransaction(const QString& txid, QString& error)
{
    if (!m_node) {
        error = tr("No node available");
        return false;
    }

    auto result = m_node->AbandonTransaction(txid);
    if (!result) {
        error = QString::fromStdString(ErrorString(result));
        return false;
    }

    // Notify that transaction list has changed
    Q_EMIT notifyTransactionChanged(txid, 0);

    return true;
}

// ============================================================================
// Payment Codes (IIP-47)
// ============================================================================

bool WalletModel::getPaymentCode(QString& paymentCode, QString& notificationAddress, QString& error)
{
    if (!m_node) {
        error = tr("No node available");
        return false;
    }

    auto result = m_node->GetPaymentCode();
    if (!result) {
        error = QString::fromStdString(ErrorString(result));
        return false;
    }

    paymentCode = QString::fromStdString(result->paymentCode);
    notificationAddress = QString::fromStdString(result->notificationAddress);
    return true;
}

bool WalletModel::createPaymentCode(QString& paymentCode, QString& notificationAddress, QString& error)
{
    if (!m_node) {
        error = tr("No node available");
        return false;
    }

    auto result = m_node->CreatePaymentCode();
    if (!result) {
        error = QString::fromStdString(ErrorString(result));
        return false;
    }

    paymentCode = QString::fromStdString(result->paymentCode);
    notificationAddress = QString::fromStdString(result->notificationAddress);
    return true;
}

bool WalletModel::validatePaymentCode(const QString& paymentCode, QString& error)
{
    if (!m_node) {
        error = tr("No node available");
        return false;
    }

    auto result = m_node->DecodePaymentCode(paymentCode.toStdString());
    if (!result) {
        error = QString::fromStdString(ErrorString(result));
        return false;
    }

    return result->valid;
}

bool WalletModel::sendPaymentCodeNotification(const QString& recipientCode, const QString& label,
                                               QString& txid, QString& error)
{
    if (!m_node) {
        error = tr("No node available");
        return false;
    }

    if (isLocked()) {
        error = tr("Wallet is locked");
        return false;
    }

    auto result = m_node->SendPaymentCodeNotification(recipientCode, label);
    if (!result) {
        error = QString::fromStdString(ErrorString(result));
        return false;
    }

    txid = *result;
    return true;
}

bool WalletModel::getPaymentCodeNotifications(QList<PaymentCodeNotification>& notifications)
{
    if (!m_node) {
        return false;
    }

    auto result = m_node->ListPaymentCodeNotifications();
    if (!result) {
        return false;
    }

    notifications.clear();
    for (const auto& notif : *result) {
        PaymentCodeNotification n;
        n.identifier = QString::fromStdString(notif.identifier);
        n.timestamp = QDateTime::fromSecsSinceEpoch(notif.timestamp);
        n.lastIndex = notif.lastIndex;
        n.nextAddress = QString::fromStdString(notif.nextAddress);
        notifications.append(n);
    }

    return true;
}

// ============================================================================
// Wallet Info
// ============================================================================

bool WalletModel::hasWallet() const
{
    return m_node && m_node->HasWallet();
}

QString WalletModel::getWalletName() const
{
    return m_walletName;
}

QString WalletModel::getDisplayName() const
{
    return m_walletName.isEmpty() ? tr("default") : m_walletName;
}

// ============================================================================
// Slots
// ============================================================================

void WalletModel::updateBalance()
{
    if (!m_node || !m_node->HasWallet()) return;

    auto result = m_node->GetBalance();
    if (!result) return;

    gui::WalletBalance balance = *result;
    if (balance.total != m_cachedBalance.total ||
        balance.confirmed != m_cachedBalance.confirmed ||
        balance.unconfirmed != m_cachedBalance.unconfirmed ||
        balance.immature != m_cachedBalance.immature) {
        m_cachedBalance = balance;
        Q_EMIT balanceChanged(m_cachedBalance);
    }
}

void WalletModel::onTransactionReceived(const gui::WalletTransaction& tx)
{
    // Notify transaction table model
    Q_EMIT notifyTransactionChanged(tx.txid, 1);

    // Update balance
    updateBalance();
}

void WalletModel::onBalanceChanged(const gui::WalletBalance& balance)
{
    m_cachedBalance = balance;
    Q_EMIT balanceChanged(m_cachedBalance);
}

// ============================================================================
// Core Signal Subscriptions
// ============================================================================

void WalletModel::subscribeToCoreSignals()
{
    if (!m_node) return;

    // Connect to node signals
    connect(m_node, &gui::INodeInterface::balanceChanged,
            this, &WalletModel::onBalanceChanged);
    connect(m_node, &gui::INodeInterface::transactionReceived,
            this, &WalletModel::onTransactionReceived);
}

void WalletModel::unsubscribeFromCoreSignals()
{
    if (!m_node) return;

    // Disconnect from node signals
    disconnect(m_node, &gui::INodeInterface::balanceChanged,
               this, &WalletModel::onBalanceChanged);
    disconnect(m_node, &gui::INodeInterface::transactionReceived,
               this, &WalletModel::onTransactionReceived);
}
