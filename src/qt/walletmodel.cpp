// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/walletmodel.h>
#include <qt/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/optionsmodel.h>
#include <qt/recentrequeststablemodel.h>
#include <qt/transactiontablemodel.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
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

    // Initial data fetch (only if node is connected and has wallet)
    if (m_node && m_node->IsConnected() && m_node->HasWallet()) {
        updateBalance();
        loadAddresses();
    }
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

    // Estimate fee using smart fee estimation
    // Target 6 blocks for normal priority, conservative mode
    auto feeResult = m_node->EstimateSmartFee(6, true);
    int64_t feeRatePerKB = feeResult ? *feeResult : 10000;  // Fallback: 0.0001 INT/KB

    // Estimate transaction size (simplified)
    // Base size ~200 bytes + ~150 bytes per input + ~50 bytes per output
    // Dilithium5 signatures are large (~4627 bytes), so we estimate conservatively
    size_t estimatedInputs = 1;  // Simplified: assume 1 input for now
    size_t estimatedOutputs = recipients.size() + 1;  // +1 for change
    size_t estimatedSize = 200 + (estimatedInputs * 5000) + (estimatedOutputs * 2700);

    // Calculate fee based on size
    fee = (feeRatePerKB * static_cast<int64_t>(estimatedSize)) / 1000;

    // Ensure minimum fee (0.0001 INT = 1000 base units)
    if (fee < gui::MIN_RELAY_FEE_PER_KB / 10) {
        fee = gui::MIN_RELAY_FEE_PER_KB / 10;  // 1000 base units minimum
    }

    // Cap fee to prevent accidental fee bombs
    if (fee > gui::MAX_FEE) {
        return WalletModelStatus::AbsurdFee;
    }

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

WalletModelStatus WalletModel::abandonTransaction(const QString& txid, QString& error)
{
    if (!m_node) {
        error = tr("No node available");
        return WalletModelStatus::WalletNotAvailable;
    }

    // First check transaction status to provide detailed feedback
    QJsonArray params;
    params.append(txid);

    auto txResult = m_node->ExecuteRpc("gettransaction", params);
    if (!txResult) {
        error = tr("Transaction not found in wallet");
        return WalletModelStatus::TransactionNotFound;
    }

    QJsonObject tx = txResult->toObject();
    if (tx.isEmpty()) {
        error = tr("Transaction not found in wallet");
        return WalletModelStatus::TransactionNotFound;
    }

    int confirmations = tx.contains("confirmations") ? tx["confirmations"].toInt() : 0;

    // Check if already confirmed
    if (confirmations > 0) {
        error = tr("Transaction has %1 confirmations and cannot be abandoned").arg(confirmations);
        return WalletModelStatus::TransactionConfirmed;
    }

    // Check if already abandoned (typically shows category = "abandoned")
    QString category = tx.contains("category") ? tx["category"].toString() : QString();
    if (category == "abandoned") {
        error = tr("Transaction is already abandoned");
        return WalletModelStatus::TransactionAlreadyAbandoned;
    }

    // Try to abandon
    auto result = m_node->AbandonTransaction(txid);
    if (!result) {
        QString errorStr = QString::fromStdString(ErrorString(result));
        // Check if error indicates it's in mempool
        if (errorStr.contains("mempool", Qt::CaseInsensitive)) {
            error = tr("Transaction is still in the mempool. Wait for it to expire or get mined.");
            return WalletModelStatus::TransactionInMempool;
        }
        error = errorStr;
        return WalletModelStatus::TransactionCreationFailed;
    }

    // Notify that transaction list has changed
    Q_EMIT notifyTransactionChanged(txid, 0);

    return WalletModelStatus::OK;
}

// ============================================================================
// Fee Bumping (RBF)
// ============================================================================

bool WalletModel::canBumpFee(const QString& txid) const
{
    if (!m_node || !m_node->HasWallet()) {
        return false;
    }

    // Check if transaction is unconfirmed and bumpable
    // Use RPC to get transaction info
    QJsonArray params;
    params.append(txid);

    auto result = m_node->ExecuteRpc("gettransaction", params);
    if (!result) {
        return false;
    }

    // Robust JSON validation
    if (!result->isObject()) {
        return false;
    }

    QJsonObject tx = result->toObject();
    if (tx.isEmpty()) {
        return false;
    }

    // Safely extract confirmations with validation
    int confirmations = 0;
    if (tx.contains("confirmations")) {
        QJsonValue confVal = tx["confirmations"];
        if (confVal.isDouble()) {
            confirmations = confVal.toInt();
        }
    }

    // Can only bump unconfirmed transactions
    if (confirmations > 0) {
        return false;
    }

    // Check if it's a sent transaction (we can only bump our own sends)
    QString category;
    if (tx.contains("category")) {
        QJsonValue catVal = tx["category"];
        if (catVal.isString()) {
            category = catVal.toString();
        }
    }
    if (category != "send") {
        return false;
    }

    // Check if wallet is locked (need to sign replacement)
    if (isLocked()) {
        return false;
    }

    return true;
}

bool WalletModel::estimateBumpFee(const QString& txid, double newFeeRate, int64_t& estimatedFee)
{
    if (!m_node) {
        return false;
    }

    // Call bumpfee with estimate_only option
    QJsonArray params;
    params.append(txid);
    QJsonObject options;
    options["fee_rate"] = newFeeRate;
    options["estimate_only"] = true;
    params.append(options);

    auto result = m_node->ExecuteRpc("bumpfee", params);
    if (!result) {
        return false;
    }

    QJsonObject obj = result->toObject();
    estimatedFee = static_cast<int64_t>(obj["fee"].toDouble() * 10000);  // Convert to base units
    return true;
}

WalletModel::BumpFeeResult WalletModel::bumpFee(const QString& txid, double newFeeRate)
{
    BumpFeeResult result;

    if (!m_node) {
        result.error = tr("No node available");
        return result;
    }

    if (!m_node->HasWallet()) {
        result.error = tr("Wallet not available");
        return result;
    }

    if (isLocked()) {
        result.error = tr("Wallet is locked");
        return result;
    }

    // Build RPC call
    QJsonArray params;
    params.append(txid);

    QJsonObject options;
    if (newFeeRate > 0) {
        options["fee_rate"] = newFeeRate;
    }
    // Use default fee estimation if newFeeRate is 0

    if (!options.isEmpty()) {
        params.append(options);
    }

    auto rpcResult = m_node->ExecuteRpc("bumpfee", params);
    if (!rpcResult) {
        result.error = QString::fromStdString(ErrorString(rpcResult));
        return result;
    }

    QJsonObject obj = rpcResult->toObject();

    result.success = true;
    result.newTxid = obj["txid"].toString();
    result.originalFee = static_cast<int64_t>(obj["origfee"].toDouble() * 10000);
    result.newFee = static_cast<int64_t>(obj["fee"].toDouble() * 10000);

    // Notify about transaction changes
    Q_EMIT notifyTransactionChanged(txid, 0);  // Old tx updated
    Q_EMIT notifyTransactionChanged(result.newTxid, 1);  // New tx added

    // Update balance
    updateBalance();

    return result;
}

// ============================================================================
// External Signer Support
// ============================================================================

bool WalletModel::hasExternalSigner() const
{
    if (!m_optionsModel) {
        return false;
    }
    QString path = m_optionsModel->data(
        m_optionsModel->index(OptionsModel::ExternalSignerPath),
        Qt::EditRole
    ).toString();
    return !path.isEmpty();
}

QString WalletModel::getExternalSignerPath() const
{
    if (!m_optionsModel) {
        return QString();
    }
    return m_optionsModel->data(
        m_optionsModel->index(OptionsModel::ExternalSignerPath),
        Qt::EditRole
    ).toString();
}

bool WalletModel::listExternalSigners(QList<ExternalSignerInfo>& devices, QString& error)
{
    devices.clear();

    QString signerPath = getExternalSignerPath();
    if (signerPath.isEmpty()) {
        error = tr("External signer path not configured");
        return false;
    }

    // Note: Dilithium5 hardware wallets don't exist yet.
    // This is a framework for future hardware wallet support.
    // When they become available, this will call the external signer
    // executable (similar to HWI for Bitcoin).

    // Emit progress indication
    Q_EMIT showProgress(tr("Searching for hardware wallets..."), 0);

    // For now, attempt to enumerate devices via the signer
    // Expected format: JSON array of device objects
    QProcess process;
    process.setProgram(signerPath);
    process.setArguments({"enumerate"});
    process.start();

    // Check for process start errors
    if (!process.waitForStarted(3000)) {
        Q_EMIT showProgress(QString(), 100);  // Clear progress
        error = tr("Failed to start external signer: %1").arg(process.errorString());
        return false;
    }

    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(3000);  // Wait for process cleanup after kill
        Q_EMIT showProgress(QString(), 100);
        error = tr("External signer timed out");
        return false;
    }

    Q_EMIT showProgress(QString(), 100);  // Clear progress

    if (process.exitCode() != 0) {
        error = tr("External signer failed: %1").arg(
            QString::fromUtf8(process.readAllStandardError()));
        return false;
    }

    QByteArray output = process.readAllStandardOutput();

    // Check for empty output before parsing
    if (output.trimmed().isEmpty()) {
        error = tr("External signer returned no output");
        return false;
    }

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(output, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        error = tr("Invalid JSON from external signer: %1").arg(parseError.errorString());
        return false;
    }

    if (!doc.isArray()) {
        error = tr("Invalid response from external signer (expected array)");
        return false;
    }

    QJsonArray arr = doc.array();
    for (const auto& item : arr) {
        // Robust validation: check that item is an object
        if (!item.isObject()) {
            continue;
        }
        QJsonObject obj = item.toObject();

        ExternalSignerInfo info;
        // Safely extract fields with validation
        if (obj.contains("name") && obj["name"].isString()) {
            info.name = obj["name"].toString();
        }
        if (obj.contains("model") && obj["model"].isString()) {
            info.model = obj["model"].toString();
        }
        if (obj.contains("fingerprint") && obj["fingerprint"].isString()) {
            info.fingerprint = obj["fingerprint"].toString();
        }
        if (obj.contains("initialized") && obj["initialized"].isBool()) {
            info.initialized = obj["initialized"].toBool();
        }

        // Only add if we have at least a fingerprint
        if (!info.fingerprint.isEmpty()) {
            devices.append(info);
        }
    }

    return true;
}

bool WalletModel::signWithExternalSigner(const QString& pstBase64, const QString& fingerprint,
                                          QString& signedPst, QString& error)
{
    QString signerPath = getExternalSignerPath();
    if (signerPath.isEmpty()) {
        error = tr("External signer path not configured");
        return false;
    }

    // Note: This is a framework for future Dilithium5 hardware wallet support.
    // The actual command format will depend on the hardware wallet implementation.

    // Emit progress indication - signing can take a while
    Q_EMIT showProgress(tr("Please confirm transaction on your hardware wallet..."), 0);

    QStringList args;
    args << "--fingerprint" << fingerprint;
    args << "signtx" << pstBase64;

    QProcess process;
    process.setProgram(signerPath);
    process.setArguments(args);
    process.start();

    // Check for process start errors
    if (!process.waitForStarted(3000)) {
        Q_EMIT showProgress(QString(), 100);  // Clear progress
        error = tr("Failed to start external signer: %1").arg(process.errorString());
        return false;
    }

    if (!process.waitForFinished(60000)) {  // 60 second timeout for signing
        process.kill();
        process.waitForFinished(3000);  // Wait for process cleanup after kill
        Q_EMIT showProgress(QString(), 100);
        error = tr("External signer timed out during signing");
        return false;
    }

    Q_EMIT showProgress(QString(), 100);  // Clear progress

    if (process.exitCode() != 0) {
        error = tr("External signer signing failed: %1").arg(
            QString::fromUtf8(process.readAllStandardError()));
        return false;
    }

    QByteArray output = process.readAllStandardOutput();

    // Check for empty output before parsing
    if (output.trimmed().isEmpty()) {
        error = tr("External signer returned no output during signing");
        return false;
    }

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(output, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        error = tr("Invalid JSON from external signer: %1").arg(parseError.errorString());
        return false;
    }

    if (!doc.isObject()) {
        error = tr("Invalid signing response from external signer");
        return false;
    }

    QJsonObject obj = doc.object();

    // Robust extraction
    if (obj.contains("pst") && obj["pst"].isString()) {
        signedPst = obj["pst"].toString();
    }

    if (signedPst.isEmpty()) {
        error = tr("External signer returned empty PST");
        return false;
    }

    return true;
}

bool WalletModel::displayAddressOnExternalSigner(const QString& address, QString& error)
{
    QString signerPath = getExternalSignerPath();
    if (signerPath.isEmpty()) {
        error = tr("External signer path not configured");
        return false;
    }

    // Display address on device for verification
    QStringList args;
    args << "displayaddress" << address;

    QProcess process;
    process.setProgram(signerPath);
    process.setArguments(args);
    process.start();

    if (!process.waitForStarted(3000)) {
        error = tr("Failed to start external signer: %1").arg(process.errorString());
        return false;
    }

    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished(3000);  // Wait for process cleanup after kill
        error = tr("External signer timed out");
        return false;
    }

    if (process.exitCode() != 0) {
        error = tr("Failed to display address: %1").arg(
            QString::fromUtf8(process.readAllStandardError()));
        return false;
    }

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

    gui::WalletBalance newBalance = *result;
    gui::WalletBalance oldBalance = getBalance();  // Thread-safe getter

    if (newBalance.total != oldBalance.total ||
        newBalance.confirmed != oldBalance.confirmed ||
        newBalance.unconfirmed != oldBalance.unconfirmed ||
        newBalance.immature != oldBalance.immature) {
        setBalance(newBalance);  // Thread-safe setter
        Q_EMIT balanceChanged(newBalance);
    }
}

void WalletModel::loadAddresses()
{
    if (!m_node || !m_node->HasWallet() || !m_addressTableModel) return;

    auto result = m_node->ListAddresses();
    if (!result) return;

    for (const auto& val : *result) {
        QJsonObject info = val.toObject();
        QString address = info["address"].toString();
        QString label = info["label"].toString();
        QString purpose = info["purpose"].toString();

        // Determine address type based on purpose field
        gui::AddressTableModel::AddressType type =
            (purpose == "receive") ? gui::AddressTableModel::AddressType::Receiving
                                   : gui::AddressTableModel::AddressType::Sending;

        m_addressTableModel->AddAddress(label, address, type);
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
    setBalance(balance);  // Thread-safe setter
    Q_EMIT balanceChanged(balance);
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
