// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WALLETMODEL_H
#define INTCOIN_QT_WALLETMODEL_H

#include <qt/nodeinterface.h>

#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QString>

#include <memory>
#include <vector>

// Forward declarations
namespace gui {
class AddressTableModel;
class TransactionTableModel;
class RecentRequestsTableModel;
}
class OptionsModel;
class ClientModel;
struct SendCoinsRecipient;

/**
 * Wallet status codes.
 */
enum class WalletModelStatus {
    OK,
    InvalidAddress,
    InvalidAmount,
    AmountExceedsBalance,
    AmountWithFeeExceedsBalance,
    DuplicateAddress,
    TransactionCreationFailed,
    AbsurdFee,
    PaymentRequestExpired,
    WalletLocked,
    WalletNotAvailable,
    // Abandonment-specific statuses
    TransactionNotFound,
    TransactionConfirmed,
    TransactionAlreadyAbandoned,
    TransactionInMempool
};

/**
 * Unlock context - manages wallet unlock for a scope.
 */
class WalletModelUnlockContext
{
public:
    WalletModelUnlockContext(class WalletModel* wallet, bool wasLocked, bool valid);
    ~WalletModelUnlockContext();

    bool isValid() const { return m_valid; }

    // Move-only
    WalletModelUnlockContext(const WalletModelUnlockContext&) = delete;
    WalletModelUnlockContext& operator=(const WalletModelUnlockContext&) = delete;
    WalletModelUnlockContext(WalletModelUnlockContext&& other);

private:
    WalletModel* m_wallet;
    bool m_wasLocked;
    bool m_valid;
};

/**
 * Coin recipient for sending.
 */
struct SendCoinsRecipient
{
    QString address;
    QString label;
    int64_t amount{0};
    QString message;
    bool subtractFeeFromAmount{false};

    // For payment requests (BIP-70 style, adapted)
    QString paymentRequestUrl;
    QString authenticatedMerchant;
};

/**
 * Model for wallet data.
 *
 * Provides a Qt model layer over the wallet interface. Contains:
 * - Balance information
 * - Transaction history (via TransactionTableModel)
 * - Address book (via AddressTableModel)
 * - Payment requests (via RecentRequestsTableModel)
 * - Send/receive operations
 * - Encryption status
 */
class WalletModel : public QObject
{
    Q_OBJECT

public:
    explicit WalletModel(gui::INodeInterface* node, OptionsModel* optionsModel,
                         QObject* parent = nullptr);
    ~WalletModel();

    /**
     * Encryption status enumeration.
     */
    enum EncryptionStatus {
        Unencrypted,    // Wallet is not encrypted
        Locked,         // Wallet is encrypted and locked
        Unlocked        // Wallet is encrypted and unlocked
    };

    // =========================================================================
    // Sub-models
    // =========================================================================

    gui::AddressTableModel* getAddressTableModel() const { return m_addressTableModel; }
    gui::TransactionTableModel* getTransactionTableModel() const { return m_transactionTableModel; }
    gui::RecentRequestsTableModel* getRecentRequestsTableModel() const { return m_recentRequestsTableModel; }
    OptionsModel* getOptionsModel() const { return m_optionsModel; }

    // =========================================================================
    // Balance (thread-safe access)
    // =========================================================================

    /**
     * Get cached balance (thread-safe).
     */
    gui::WalletBalance getBalance() const {
        QMutexLocker locker(&m_balanceMutex);
        return m_cachedBalance;
    }

    /**
     * Get confirmed balance (thread-safe).
     */
    int64_t getConfirmedBalance() const {
        QMutexLocker locker(&m_balanceMutex);
        return m_cachedBalance.confirmed;
    }

    /**
     * Get unconfirmed balance (thread-safe).
     */
    int64_t getUnconfirmedBalance() const {
        QMutexLocker locker(&m_balanceMutex);
        return m_cachedBalance.unconfirmed;
    }

    /**
     * Get immature balance (coinbase not yet mature, thread-safe).
     */
    int64_t getImmatureBalance() const {
        QMutexLocker locker(&m_balanceMutex);
        return m_cachedBalance.immature;
    }

    /**
     * Get total balance (thread-safe).
     */
    int64_t getTotalBalance() const {
        QMutexLocker locker(&m_balanceMutex);
        return m_cachedBalance.total;
    }

    // =========================================================================
    // Encryption
    // =========================================================================

    /**
     * Get current encryption status.
     */
    EncryptionStatus getEncryptionStatus() const;

    /**
     * Check if wallet is locked.
     */
    bool isLocked() const;

    /**
     * Encrypt the wallet.
     *
     * @param passphrase Encryption passphrase
     * @return true on success
     */
    bool setWalletEncrypted(const QString& passphrase);

    /**
     * Unlock the wallet.
     *
     * @param passphrase Passphrase to unlock
     * @return true on success
     */
    bool setWalletLocked(bool locked, const QString& passphrase = QString());

    /**
     * Change the wallet passphrase.
     *
     * @param oldPass Old passphrase
     * @param newPass New passphrase
     * @return true on success
     */
    bool changePassphrase(const QString& oldPass, const QString& newPass);

    /**
     * Request wallet unlock for an operation.
     *
     * Returns a context that automatically relocks when destroyed.
     */
    WalletModelUnlockContext requestUnlock();

    // =========================================================================
    // Address Operations
    // =========================================================================

    /**
     * Validate an address string.
     *
     * @param address Address to validate
     * @return true if valid
     */
    bool validateAddress(const QString& address) const;

    /**
     * Get a new receiving address.
     *
     * @param label Optional label
     * @return New address, or empty string on error
     */
    QString getNewAddress(const QString& label = QString());

    /**
     * Look up a label for an address.
     */
    QString labelForAddress(const QString& address) const;

    /**
     * Set label for an address.
     *
     * @param address The address to label
     * @param label The label to set (empty to remove)
     * @return true on success
     */
    bool setAddressLabel(const QString& address, const QString& label);

    /**
     * Check if we own an address.
     */
    bool isMine(const QString& address) const;

    // =========================================================================
    // Send Operations
    // =========================================================================

    /**
     * Prepare a transaction for sending.
     *
     * @param recipients List of recipients
     * @param fee Output: calculated fee
     * @param outTx Output: transaction hex (for display)
     * @return Status code
     */
    WalletModelStatus prepareTransaction(const QList<SendCoinsRecipient>& recipients,
                                          int64_t& fee,
                                          QString& outTx);

    /**
     * Send a prepared transaction.
     *
     * @param recipients Recipients that were prepared
     * @return Status code
     */
    WalletModelStatus sendCoins(const QList<SendCoinsRecipient>& recipients);

    // =========================================================================
    // Message Signing
    // =========================================================================

    /**
     * Sign a message with an address.
     *
     * @param address Address to sign with
     * @param message Message to sign
     * @param signature Output: base64 signature
     * @return true on success
     */
    bool signMessage(const QString& address, const QString& message, QString& signature);

    /**
     * Verify a signed message.
     *
     * @param address Address that signed
     * @param message Original message
     * @param signature Base64 signature
     * @return true if valid
     */
    bool verifyMessage(const QString& address, const QString& message, const QString& signature);

    /**
     * Abandon an unconfirmed transaction.
     *
     * @param txid Transaction ID to abandon
     * @param error Output: error message if failed
     * @return Status code indicating success or specific failure reason
     */
    WalletModelStatus abandonTransaction(const QString& txid, QString& error);

    // =========================================================================
    // Fee Bumping (RBF)
    // =========================================================================

    /**
     * Fee bump result structure.
     */
    struct BumpFeeResult {
        bool success{false};
        QString newTxid;
        int64_t originalFee{0};
        int64_t newFee{0};
        QString error;
    };

    /**
     * Check if a transaction can be fee-bumped.
     *
     * @param txid Transaction ID to check
     * @return true if transaction can be bumped
     */
    bool canBumpFee(const QString& txid) const;

    /**
     * Get estimated new fee for bumping a transaction.
     *
     * @param txid Transaction ID
     * @param newFeeRate New fee rate in sat/vB
     * @param estimatedFee Output: estimated new fee
     * @return true on success
     */
    bool estimateBumpFee(const QString& txid, double newFeeRate, int64_t& estimatedFee);

    /**
     * Bump the fee of an unconfirmed transaction.
     *
     * Creates a new transaction with higher fee, replacing the original.
     *
     * @param txid Original transaction ID
     * @param newFeeRate New fee rate in sat/vB (0 = auto)
     * @return BumpFeeResult with new txid on success
     */
    BumpFeeResult bumpFee(const QString& txid, double newFeeRate = 0.0);

    // =========================================================================
    // External Signer Support
    // =========================================================================

    /**
     * External signer device information.
     */
    struct ExternalSignerInfo {
        QString name;
        QString model;
        QString fingerprint;
        bool initialized{false};
    };

    /**
     * Check if external signer is configured.
     *
     * @return true if external signer path is set
     */
    bool hasExternalSigner() const;

    /**
     * Get external signer path.
     *
     * @return path to external signer executable (e.g., hwi)
     */
    QString getExternalSignerPath() const;

    /**
     * List connected external signers.
     *
     * @param devices Output: list of detected devices
     * @param error Output: error message if failed
     * @return true if enumeration succeeded (even if no devices found)
     */
    bool listExternalSigners(QList<ExternalSignerInfo>& devices, QString& error);

    /**
     * Sign a PST with external signer.
     *
     * @param pstBase64 Base64-encoded PST to sign
     * @param fingerprint Device fingerprint (empty = first device)
     * @param signedPst Output: signed PST
     * @param error Output: error message if failed
     * @return true on success
     */
    bool signWithExternalSigner(const QString& pstBase64, const QString& fingerprint,
                                 QString& signedPst, QString& error);

    /**
     * Display address on external signer for verification.
     *
     * @param address Address to display
     * @param error Output: error message if failed
     * @return true if displayed successfully
     */
    bool displayAddressOnExternalSigner(const QString& address, QString& error);

    // =========================================================================
    // Payment Codes (IIP-47)
    // =========================================================================

    /**
     * Payment code notification data.
     */
    struct PaymentCodeNotification {
        QString identifier;
        QDateTime timestamp;
        uint64_t lastIndex{0};
        QString nextAddress;
    };

    /**
     * Get the wallet's payment code.
     *
     * @param paymentCode Output: the payment code string
     * @param notificationAddress Output: notification address
     * @param error Output: error message if failed
     * @return true if payment code exists
     */
    bool getPaymentCode(QString& paymentCode, QString& notificationAddress, QString& error);

    /**
     * Create a new payment code.
     *
     * @param paymentCode Output: the created payment code
     * @param notificationAddress Output: notification address
     * @param error Output: error message if failed
     * @return true on success
     */
    bool createPaymentCode(QString& paymentCode, QString& notificationAddress, QString& error);

    /**
     * Validate a payment code string.
     *
     * @param paymentCode Payment code to validate
     * @param error Output: error message if invalid
     * @return true if valid
     */
    bool validatePaymentCode(const QString& paymentCode, QString& error);

    /**
     * Send a payment code notification to establish a payment channel.
     *
     * @param recipientCode The recipient's payment code
     * @param label Optional label for the contact
     * @param txid Output: transaction ID if successful
     * @param error Output: error message if failed
     * @return true on success
     */
    bool sendPaymentCodeNotification(const QString& recipientCode, const QString& label,
                                      QString& txid, QString& error);

    /**
     * Get list of payment code notifications received.
     *
     * @param notifications Output: list of notifications
     * @return true on success
     */
    bool getPaymentCodeNotifications(QList<PaymentCodeNotification>& notifications);

    // =========================================================================
    // Wallet Info
    // =========================================================================

    /**
     * Check if wallet is available.
     */
    bool hasWallet() const;

    /**
     * Get wallet name.
     */
    QString getWalletName() const;

    /**
     * Get display name (wallet name or "default").
     */
    QString getDisplayName() const;

    /**
     * Get the node interface.
     */
    gui::INodeInterface* node() const { return m_node; }

public Q_SLOTS:
    /**
     * Update balance from wallet.
     */
    void updateBalance();

    /**
     * Load addresses from wallet into address table model.
     */
    void loadAddresses();

    /**
     * Handle new transaction notification.
     */
    void onTransactionReceived(const gui::WalletTransaction& tx);

    /**
     * Handle balance change notification.
     */
    void onBalanceChanged(const gui::WalletBalance& balance);

Q_SIGNALS:
    /**
     * Emitted when balance changes.
     */
    void balanceChanged(const gui::WalletBalance& balance);

    /**
     * Emitted when encryption status changes.
     */
    void encryptionStatusChanged();

    /**
     * Emitted to request passphrase entry.
     */
    void requireUnlock();

    /**
     * Emitted when a new address is generated.
     */
    void notifyAddressBookChanged(const QString& address, const QString& label,
                                   bool isMine, const QString& purpose, int status);

    /**
     * Emitted when transaction list changes.
     */
    void notifyTransactionChanged(const QString& txid, int status);

    /**
     * Emitted when wallet needs attention.
     */
    void showProgress(const QString& title, int progress);

    /**
     * Emitted for status messages.
     */
    void message(const QString& title, const QString& message, unsigned int style);

private:
    gui::INodeInterface* m_node;
    OptionsModel* m_optionsModel;

    // Sub-models
    gui::AddressTableModel* m_addressTableModel{nullptr};
    gui::TransactionTableModel* m_transactionTableModel{nullptr};
    gui::RecentRequestsTableModel* m_recentRequestsTableModel{nullptr};

    // Cached state (protected by m_balanceMutex)
    gui::WalletBalance m_cachedBalance;
    mutable QMutex m_balanceMutex;

    EncryptionStatus m_cachedEncryptionStatus{Unencrypted};

    // Wallet name
    QString m_walletName;

    void subscribeToCoreSignals();
    void unsubscribeFromCoreSignals();

    // Helper to set balance thread-safely
    void setBalance(const gui::WalletBalance& balance) {
        QMutexLocker locker(&m_balanceMutex);
        m_cachedBalance = balance;
    }
};

#endif // INTCOIN_QT_WALLETMODEL_H
