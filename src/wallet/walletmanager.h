// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_WALLETMANAGER_H
#define INTCOIN_WALLET_WALLETMANAGER_H

#include <wallet/wallet.h>
#include <wallet/walletdb.h>
#include <wallet/hdchain.h>
#include <wallet/txbuilder.h>
#include <wallet/fees.h>
#include <consensus/amount.h>
#include <net/params.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace wallet {

/**
 * Wallet balance breakdown.
 */
struct Balance {
    CAmount confirmed{0};    // Spendable confirmed balance
    CAmount unconfirmed{0};  // Unconfirmed balance (pending)
    CAmount immature{0};     // Immature coinbase balance
    CAmount total{0};        // Total balance (confirmed + unconfirmed)

    Balance() = default;
    Balance(CAmount c, CAmount u, CAmount i)
        : confirmed(c), unconfirmed(u), immature(i), total(c + u) {}
};

/**
 * Address information.
 */
struct AddressInfo {
    std::string address;      // Bech32 encoded address
    std::string label;        // User-defined label
    std::string purpose;      // "receive" or "send"
    bool ismine{false};       // Do we own this address?
    bool iswatchonly{false};  // Watch-only address?
    HDPath hdPath;            // HD derivation path (if HD)
};

/**
 * Transaction type.
 */
enum class TxType {
    SEND,
    RECEIVE,
    COINBASE
};

/**
 * Wallet transaction information for display.
 */
struct WalletTransaction {
    uint256 txid;
    int64_t time{0};
    int confirmations{0};
    int64_t amount{0};        // Amount in base units
    std::string address;      // Primary address involved
    std::string label;        // Label for address
    TxType type{TxType::RECEIVE};
};

/**
 * Transaction information for display.
 */
struct TransactionInfo {
    uint256 txid;
    int64_t time{0};
    int confirmations{0};
    CAmount amount{0};        // Net amount change (positive = received)
    CAmount fee{0};           // Fee paid (if we sent)
    std::string address;      // Primary address involved
    std::string label;        // Label for address
    std::string category;     // "send", "receive", "generate", "immature"
    bool abandoned{false};
    bool bip125_replaceable{false};  // Signals Replace-By-Fee (BIP125)
};

/**
 * UTXO information for coin control.
 */
struct UTXOInfo {
    COutPoint outpoint;
    std::string address;
    std::string label;
    CAmount amount{0};
    int confirmations{0};
    bool spendable{true};
    bool solvable{true};
    bool safe{true};
    bool locked{false};  // For coin control - locked coins excluded from selection
};

/**
 * Send result.
 */
struct SendResult {
    bool success{false};
    uint256 txid;
    CAmount fee{0};
    std::string error;
    CTransactionRef tx;  // The created transaction (for relay)
};

/**
 * Wallet state.
 */
enum class WalletState {
    UNINITIALIZED,   // Not yet opened
    LOCKED,          // Encrypted and locked
    UNLOCKED,        // Encrypted and unlocked
    UNENCRYPTED      // Not encrypted
};

/**
 * Unified wallet manager.
 *
 * High-level interface for wallet operations. Manages:
 * - Key storage and derivation (HD wallet)
 * - Address generation and tracking
 * - UTXO tracking
 * - Transaction building and signing
 * - Balance calculation
 *
 * Thread Safety:
 *   All public methods are thread-safe.
 */
class WalletManager : public SigningProvider {
public:
    WalletManager();
    ~WalletManager();

    // Non-copyable
    WalletManager(const WalletManager&) = delete;
    WalletManager& operator=(const WalletManager&) = delete;

    // =========================================================================
    // Initialization
    // =========================================================================

    /**
     * Create a new wallet.
     *
     * @param path     Path to wallet directory
     * @param mnemonic Output: BIP39 mnemonic phrase (12-24 words)
     * @return WalletError::OK on success
     */
    WalletError Create(const std::string& path, std::string& mnemonic);

    /**
     * Create wallet from existing mnemonic.
     *
     * @param path      Path to wallet directory
     * @param mnemonic  BIP39 mnemonic phrase
     * @param passphrase Optional passphrase for mnemonic
     * @return WalletError::OK on success
     */
    WalletError CreateFromMnemonic(const std::string& path,
                                    const std::string& mnemonic,
                                    const std::string& passphrase = "");

    /**
     * Open an existing wallet.
     *
     * @param path Path to wallet directory
     * @return WalletError::OK on success
     */
    WalletError Open(const std::string& path);

    /**
     * Close the wallet.
     */
    void Close();

    /**
     * Check if wallet is open.
     */
    bool IsOpen() const;

    /**
     * Get wallet state.
     */
    WalletState GetState() const;

    /**
     * Get the wallet database path.
     */
    std::string GetPath() const;

    /**
     * Backup the wallet to a file.
     * @param destination Path to backup file
     * @return WalletError::OK on success
     */
    WalletError BackupWallet(const std::string& destination);

    // =========================================================================
    // Encryption
    // =========================================================================

    /**
     * Encrypt the wallet with a passphrase.
     */
    WalletError Encrypt(const std::string& passphrase);

    /**
     * Unlock an encrypted wallet.
     */
    WalletError Unlock(const std::string& passphrase);

    /**
     * Lock an encrypted wallet.
     */
    void Lock();

    /**
     * Check if wallet is locked.
     */
    bool IsLocked() const;

    /**
     * Check if wallet is encrypted.
     */
    bool IsEncrypted() const;

    /**
     * Change the wallet encryption passphrase.
     *
     * @param oldPassphrase Current passphrase
     * @param newPassphrase New passphrase
     * @return WalletError::OK on success
     */
    WalletError ChangePassphrase(const std::string& oldPassphrase,
                                  const std::string& newPassphrase);

    // =========================================================================
    // Address Management
    // =========================================================================

    /**
     * Generate a new receiving address.
     *
     * @param label Optional label for the address
     * @return New address string, or empty on error
     */
    std::string GetNewAddress(const std::string& label = "");

    /**
     * Generate a new change address (internal chain).
     */
    std::string GetNewChangeAddress();

    /**
     * Get address info.
     */
    std::optional<AddressInfo> GetAddressInfo(const std::string& address) const;

    /**
     * List all addresses.
     *
     * @param purpose Filter by purpose ("receive", "send", or empty for all)
     */
    std::vector<AddressInfo> ListAddresses(const std::string& purpose = "") const;

    /**
     * Set address label.
     */
    WalletError SetAddressLabel(const std::string& address, const std::string& label);

    /**
     * Get all addresses with a specific label.
     */
    std::vector<std::string> GetAddressesByLabel(const std::string& label) const;

    /**
     * Get all unique labels in the wallet.
     */
    std::vector<std::string> GetAllLabels() const;

    /**
     * Info about amounts received by an address.
     */
    struct ReceivedByAddressInfo {
        CAmount amount{0};
        int confirmations{0};
        std::string label;
        std::vector<std::string> txids;
        bool isWatchonly{false};
    };

    /**
     * Get received amounts per address.
     * @param minconf Minimum confirmations
     * @return Map of address -> received info
     */
    std::map<std::string, ReceivedByAddressInfo> GetReceivedByAddress(int minconf = 1) const;

    /**
     * Import a watch-only address.
     *
     * Watch-only addresses are tracked for balance/transactions but we cannot
     * spend from them (no private key).
     *
     * @param address Address to import
     * @param label Optional label
     * @return WalletError::OK on success
     */
    WalletError ImportWatchOnlyAddress(const std::string& address, const std::string& label = "");

    /**
     * Check if an address is watch-only.
     */
    bool IsWatchOnly(const std::string& address) const;

    /**
     * List watch-only addresses.
     */
    std::vector<AddressInfo> ListWatchOnlyAddresses() const;

    /**
     * Remove a watch-only address.
     */
    WalletError RemoveWatchOnlyAddress(const std::string& address);

    /**
     * Check if we own an address.
     */
    bool IsMine(const std::string& address) const;

    /**
     * Check if we own a destination.
     */
    bool IsMine(const CTxDestination& dest) const;

    // =========================================================================
    // Balance
    // =========================================================================

    /**
     * Get wallet balance.
     *
     * @param currentHeight Current blockchain height
     * @param minConf Minimum confirmations for confirmed balance
     */
    Balance GetBalance(int currentHeight, int minConf = 1) const;

    /**
     * Get total balance (confirmed + unconfirmed).
     */
    CAmount GetTotalBalance(int currentHeight) const;

    // =========================================================================
    // UTXOs
    // =========================================================================

    /**
     * List unspent outputs.
     *
     * @param currentHeight Current blockchain height
     * @param minConf Minimum confirmations
     * @param maxConf Maximum confirmations
     */
    std::vector<UTXOInfo> ListUnspent(int currentHeight,
                                       int minConf = 1,
                                       int maxConf = 9999999) const;

    /**
     * Add a coin to the UTXO set (when we receive).
     */
    void AddCoin(const COutPoint& outpoint, const CTxOut& txout,
                 int height, bool coinbase);

    /**
     * Mark a coin as spent.
     */
    void SpendCoin(const COutPoint& outpoint);

    /**
     * Clear and reload UTXOs from transaction history.
     */
    void ReloadUTXOs(int currentHeight);

    // =========================================================================
    // Coin Locking (for Coin Control)
    // =========================================================================

    /**
     * Lock a coin to prevent it from being spent.
     * Locked coins are excluded from automatic coin selection.
     *
     * @param outpoint The outpoint to lock
     */
    void LockCoin(const COutPoint& outpoint);

    /**
     * Unlock a previously locked coin.
     *
     * @param outpoint The outpoint to unlock
     */
    void UnlockCoin(const COutPoint& outpoint);

    /**
     * Unlock all locked coins.
     */
    void UnlockAllCoins();

    /**
     * Check if a coin is locked.
     *
     * @param outpoint The outpoint to check
     * @return true if the coin is locked
     */
    bool IsCoinLocked(const COutPoint& outpoint) const;

    /**
     * Get all locked coins.
     *
     * @return Set of locked outpoints
     */
    std::set<COutPoint> GetLockedCoins() const;

    // =========================================================================
    // Transactions
    // =========================================================================

    /**
     * Send to an address.
     *
     * @param address   Destination address
     * @param amount    Amount to send (in base units)
     * @param comment   Optional comment
     * @param subtractFee Subtract fee from amount
     * @param currentHeight Current blockchain height
     */
    SendResult SendToAddress(const std::string& address,
                             CAmount amount,
                             const std::string& comment,
                             bool subtractFee,
                             int currentHeight);

    /**
     * Create an unsigned transaction.
     */
    std::optional<CMutableTransaction> CreateTransaction(
        const std::vector<Recipient>& recipients,
        CAmount& fee,
        std::string& error,
        int currentHeight);

    /**
     * Sign a transaction.
     */
    bool SignTransaction(CMutableTransaction& mtx, std::string& error);

    /**
     * List transactions.
     *
     * @param count Maximum number to return
     * @param skip  Number to skip
     */
    std::vector<TransactionInfo> ListTransactions(int count = 10, int skip = 0) const;

    /**
     * Get transaction info.
     */
    std::optional<TransactionInfo> GetTransaction(const uint256& txid) const;

    /**
     * Get wallet transaction with full data.
     *
     * @param txid Transaction ID
     * @return WalletTx if found, nullopt otherwise
     */
    std::optional<WalletTx> GetWalletTx(const uint256& txid) const;

    /**
     * Add a transaction to the wallet.
     */
    WalletError AddTransaction(const CTransactionRef& tx,
                               const uint256& blockHash,
                               int blockHeight,
                               int blockIndex);

    /**
     * Mark transaction confirmed.
     */
    void UpdateTransactionConfirmation(const uint256& txid,
                                       const uint256& blockHash,
                                       int blockHeight,
                                       int blockIndex);

    /**
     * Abandon a transaction.
     *
     * Marks an unconfirmed transaction as abandoned, allowing its inputs
     * to be respent. Only unconfirmed transactions can be abandoned.
     *
     * @param txid Transaction to abandon
     * @return true if transaction was abandoned
     */
    bool AbandonTransaction(const uint256& txid);

    /**
     * Check if a transaction is abandoned.
     */
    bool IsAbandoned(const uint256& txid) const;

    /**
     * Set a label for a transaction.
     *
     * @param txid  Transaction ID
     * @param label Label to set (empty to clear)
     * @return true if label was set
     */
    bool SetTransactionLabel(const uint256& txid, const std::string& label);

    /**
     * Get the label for a transaction.
     *
     * @param txid Transaction ID
     * @return Label if exists, empty string otherwise
     */
    std::string GetTransactionLabel(const uint256& txid) const;

    /**
     * Get unconfirmed transactions eligible for rebroadcast.
     *
     * Returns transactions that are:
     * - Not yet confirmed (in mempool or pending)
     * - Not abandoned
     * - Originated from this wallet (fromMe = true)
     *
     * @return Vector of transactions for rebroadcast
     */
    std::vector<CTransactionRef> GetTransactionsForRebroadcast() const;

    // =========================================================================
    // Key Export
    // =========================================================================

    /**
     * Key-address pair for export.
     */
    struct ExportedKey {
        std::string address;
        std::string privateKeyHex;
        std::string label;
    };

    /**
     * Export all private keys.
     *
     * Returns all addresses with their private keys for backup purposes.
     * The private keys are returned as hex-encoded strings.
     *
     * @return Vector of key-address pairs
     */
    std::vector<ExportedKey> DumpPrivateKeys();

    // =========================================================================
    // Message Signing
    // =========================================================================

    /**
     * Sign a message with an address.
     *
     * @param address Address to sign with (must be ours)
     * @param message Message to sign
     * @param signature Output: base64 encoded signature
     */
    WalletError SignMessage(const std::string& address,
                            const std::string& message,
                            std::string& signature);

    /**
     * Verify a signed message.
     *
     * @param address   Address that signed
     * @param signature Base64 encoded signature
     * @param message   Original message
     * @return true if signature is valid
     */
    bool VerifyMessage(const std::string& address,
                       const std::string& signature,
                       const std::string& message);

    // =========================================================================
    // SigningProvider Implementation
    // =========================================================================

    std::optional<CKey> GetKey(const CKeyID& keyId) const override;
    std::optional<CPubKey> GetPubKey(const CKeyID& keyId) const override;
    bool HaveKey(const CTxDestination& dest) const override;

    // =========================================================================
    // Chain State Updates
    // =========================================================================

    /**
     * Notify wallet of new block.
     * Scans the block for transactions relevant to this wallet.
     */
    void BlockConnected(const CBlock& block, int height);

    /**
     * Notify wallet of block disconnection (reorg).
     */
    void BlockDisconnected(int height, const uint256& hash);

    /**
     * Rescan blockchain for wallet transactions.
     *
     * Scans historical blocks to find transactions relevant to this wallet.
     * Use this after restoring a wallet or when transactions may have been
     * missed during initial sync.
     *
     * @param getBlock Callback to retrieve block by height, returns false if height invalid
     * @param startHeight First block to scan (0 for genesis)
     * @param endHeight Last block to scan (-1 for chain tip)
     * @return Number of transactions found
     */
    using GetBlockCallback = std::function<bool(int height, CBlock& block)>;
    size_t RescanBlockchain(GetBlockCallback getBlock, int startHeight = 0, int endHeight = -1);

    /**
     * Notify wallet of transaction in mempool.
     */
    void TransactionAddedToMempool(const CTransactionRef& tx);

    /**
     * Notify wallet of transaction removed from mempool.
     */
    void TransactionRemovedFromMempool(const uint256& txid);

    // =========================================================================
    // Callbacks
    // =========================================================================

    using BalanceChangedCallback = std::function<void(const Balance&)>;
    using TransactionCallback = std::function<void(const TransactionInfo&)>;

    void SetBalanceChangedCallback(BalanceChangedCallback cb);
    void SetTransactionCallback(TransactionCallback cb);

    // =========================================================================
    // Utility
    // =========================================================================

    /**
     * Parse an address string to destination.
     */
    static std::optional<CTxDestination> ParseAddress(const std::string& address);

    /**
     * Encode a destination to address string.
     */
    /**
     * Set the network type for address encoding.
     * Must be called after construction and before generating addresses.
     */
    void SetNetwork(net::ChainType network) { m_network = network; }
    net::ChainType GetNetwork() const { return m_network; }

    /** Get the wallet's UTXO set. */
    WalletUTXOSet& GetUTXOSet() { return m_utxos; }

    static std::string EncodeAddress(const CTxDestination& dest, net::ChainType network = net::ChainType::MAINNET);

    /**
     * Get the wallet database (for advanced operations).
     */
    WalletDB* GetDatabase() { return m_db.get(); }

    /**
     * Derive an extended public key at the given HD path.
     *
     * This is used for BSMS multisig setup where signers need to export
     * their extended public keys at specific derivation paths.
     *
     * @param path HD derivation path (e.g., m/48'/2210'/0'/2')
     * @return Extended public key if successful, nullopt otherwise
     */
    std::optional<CExtPubKey> DeriveExtPubKey(const HDPath& path);

    /**
     * Get the master key fingerprint.
     *
     * The fingerprint is the first 4 bytes of the hash of the master public key.
     * Used in BSMS key records for key origin identification.
     *
     * @return Master fingerprint as 8 hex characters, or empty on error
     */
    std::string GetMasterFingerprint();

private:
    mutable std::mutex m_mutex;

    // Cached balance for non-blocking GUI access
    mutable Balance m_cachedBalance;
    mutable std::atomic<bool> m_balanceCacheValid{false};

    // State
    bool m_open{false};
    WalletState m_state{WalletState::UNINITIALIZED};
    std::string m_path;
    net::ChainType m_network{net::ChainType::MAINNET};

    // Components
    std::unique_ptr<WalletDB> m_db;
    std::unique_ptr<HDMasterKey> m_hdMaster;
    WalletUTXOSet m_utxos;
    WalletFeeSettings m_feeSettings;

    // Key cache (keyid -> key)
    mutable std::map<CKeyID, CKey> m_keys;
    mutable std::map<CKeyID, CPubKey> m_pubkeys;

    // Address tracking
    std::map<std::string, CKeyID> m_addressToKeyId;
    std::map<CKeyID, std::string> m_keyIdToAddress;

    // Watch-only addresses (addresses we track but don't have keys for)
    std::set<std::string> m_watchOnlyAddresses;

    // Locked coins (for coin control - excluded from automatic selection)
    std::set<COutPoint> m_lockedCoins;

    // Transaction cache
    std::map<uint256, WalletTx> m_transactions;

    // Transaction labels (BIP 329) - separate from address labels
    std::map<uint256, std::string> m_tx_labels;

    // HD path tracking
    uint32_t m_nextExternalIndex{0};  // m/44'/2210'/0'/0/N
    uint32_t m_nextInternalIndex{0};  // m/44'/2210'/0'/1/N

    // Best known block
    uint256 m_bestBlockHash;
    int m_bestBlockHeight{-1};

    // Callbacks
    BalanceChangedCallback m_balanceCallback;
    TransactionCallback m_txCallback;

    // Internal helpers (assume mutex is held)
    WalletError InitializeFromSeed(std::span<const uint8_t> seed);
    std::string DeriveAddress(uint32_t account, uint32_t change, uint32_t index);
    std::string GetNewAddressLocked(const std::string& label);
    std::string GetNewChangeAddressLocked();
    bool IsMineLocked(const std::string& address) const;
    bool IsMineLocked(const CTxDestination& dest) const;
    CKeyID GetKeyIdForAddress(const std::string& address) const;
    void LoadKeysFromDB();
    void LoadTransactionsFromDB();
    void NotifyBalanceChanged();
    bool IsMineOutput(const CTxOut& txout) const;
    std::vector<AddressInfo> ListAddressesLocked(const std::string& purpose = "") const;
    std::vector<UTXOInfo> ListUnspentLocked(int currentHeight, int minConf = 1, int maxConf = 9999999) const;
    bool SignTransactionLocked(CMutableTransaction& mtx, std::string& error);

    /** Internal: add transaction assuming m_mutex is already held. */
    WalletError AddTransactionLocked(const CTransactionRef& tx,
                                      const uint256& blockHash,
                                      int blockHeight,
                                      int blockIndex);
};

} // namespace wallet

#endif // INTCOIN_WALLET_WALLETMANAGER_H
