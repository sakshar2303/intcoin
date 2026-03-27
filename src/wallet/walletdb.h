// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_WALLETDB_H
#define INTCOIN_WALLET_WALLETDB_H

#include <wallet/wallet.h>
#include <wallet/hdchain.h>
#include <consensus/amount.h>
#include <storage/db.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <version.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace wallet {

/**
 * Database key prefixes for wallet data.
 */
namespace DBKeys {
    // Key management
    constexpr char KEY[] = "key";           // Private keys: key<keyid> -> encrypted secret key
    constexpr char PUBKEY[] = "pubkey";     // Public keys: pubkey<keyid> -> public key bytes
    constexpr char KEYMETA[] = "keymeta";   // Key metadata: keymeta<keyid> -> HDKeyMetadata

    // HD wallet
    constexpr char HDMASTER[] = "hdmaster"; // Master key: hdmaster -> encrypted master seed
    constexpr char HDPATH[] = "hdpath";     // Path tracking: hdpath<account><change> -> next index

    // Address book
    constexpr char NAME[] = "name";         // Labels: name<dest> -> label string
    constexpr char PURPOSE[] = "purpose";   // Purpose: purpose<dest> -> "send" or "receive"

    // Transactions
    constexpr char TX[] = "tx";             // Transactions: tx<txid> -> serialized tx + metadata
    constexpr char TXLABEL[] = "txlabel";   // Transaction labels (BIP 329): txlabel<txid> -> label string
    constexpr char BESTBLOCK[] = "bestblock"; // Best known block hash

    // Settings
    constexpr char SETTING[] = "setting";   // Settings: setting<name> -> value
    constexpr char VERSION[] = "version";   // Wallet format version
    constexpr char MINVERSION[] = "minversion"; // Minimum version to open
    constexpr char FLAGS[] = "flags";       // Feature flags

    // Encryption
    constexpr char MKEY[] = "mkey";         // Master encryption key: mkey<id> -> encrypted key
    constexpr char CKEY[] = "ckey";         // Crypted keys: ckey<keyid> -> encrypted secret
    constexpr char CRYPTO[] = "crypto";     // Crypto params: crypto -> CryptoParams

    // Descriptor wallets (future)
    constexpr char DESC[] = "desc";         // Descriptors: desc<id> -> descriptor string

    // Payment codes (IIP-47)
    constexpr char PAYCODE[] = "paycode";       // Our payment code: paycode -> PaymentCodeData
    constexpr char NOTIFICATION[] = "notif";   // Notifications: notif<identifier> -> NotificationData
    constexpr char PAYCODE_TX[] = "pctx";      // Payment code txs: pctx<txid> -> sender identifier
}

/**
 * Encryption parameters for wallet encryption.
 *
 * Used with HKDF-SHA3-256 key derivation and ChaCha20-Poly1305 AEAD.
 */
struct CryptoParams {
    static constexpr size_t SALT_SIZE = 32;
    static constexpr size_t NONCE_SIZE = 12;
    static constexpr uint32_t DEFAULT_ITERATIONS = 100000;

    std::array<uint8_t, SALT_SIZE> salt{};      // Random salt for key derivation
    std::array<uint8_t, NONCE_SIZE> nonce{};    // Nonce for AEAD encryption
    uint32_t iterations{DEFAULT_ITERATIONS};     // KDF iterations (for future PBKDF2)
    uint8_t version{1};                          // Encryption scheme version

    bool IsSet() const {
        // Check if salt is non-zero (indicates encryption is configured)
        for (auto b : salt) {
            if (b != 0) return true;
        }
        return false;
    }

    // Serialization
    template<typename Stream>
    void Serialize(Stream& s) const {
        s.write(reinterpret_cast<const char*>(salt.data()), SALT_SIZE);
        s.write(reinterpret_cast<const char*>(nonce.data()), NONCE_SIZE);
        ::Serialize(s, iterations);
        ::Serialize(s, version);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        s.read(reinterpret_cast<char*>(salt.data()), SALT_SIZE);
        s.read(reinterpret_cast<char*>(nonce.data()), NONCE_SIZE);
        ::Unserialize(s, iterations);
        ::Unserialize(s, version);
    }
};

/**
 * Wallet transaction record.
 *
 * Contains transaction data plus wallet-specific metadata.
 */
struct WalletTx {
    CTransactionRef tx;
    uint256 blockHash;           // Block containing this tx (null if unconfirmed)
    int blockHeight{-1};         // Block height (-1 if unconfirmed)
    int blockIndex{-1};          // Index in block (-1 if unconfirmed)
    int64_t timeReceived{0};     // Time we received this tx
    bool fromMe{false};          // Did we create this tx?
    bool inMempool{false};       // Is tx in mempool?
    bool abandoned{false};       // User marked as abandoned

    // Amounts (cached for performance)
    CAmount debit{0};            // Total spent from our addresses
    CAmount credit{0};           // Total received to our addresses
    CAmount fee{0};              // Fee paid (if fromMe)

    bool IsConfirmed() const { return blockHeight >= 0; }
    bool IsAbandoned() const { return abandoned; }
    int GetDepthInMainChain(int currentHeight) const {
        if (blockHeight < 0) return 0;
        return currentHeight - blockHeight + 1;
    }

    // Serialization
    template<typename Stream>
    void Serialize(Stream& s) const {
        // Serialize the transaction content
        if (tx) {
            tx->Serialize(s);
        } else {
            // Empty transaction placeholder
            CMutableTransaction empty;
            empty.Serialize(s);
        }
        ::Serialize(s, blockHash);
        ::Serialize(s, blockHeight);
        ::Serialize(s, blockIndex);
        ::Serialize(s, timeReceived);
        ::Serialize(s, fromMe);
        ::Serialize(s, debit);
        ::Serialize(s, credit);
        ::Serialize(s, fee);
        ::Serialize(s, abandoned);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        // Deserialize into mutable transaction, then convert to CTransactionRef
        CMutableTransaction mtx;
        mtx.Unserialize(s);
        tx = MakeTransactionRef(mtx);
        ::Unserialize(s, blockHash);
        ::Unserialize(s, blockHeight);
        ::Unserialize(s, blockIndex);
        ::Unserialize(s, timeReceived);
        ::Unserialize(s, fromMe);
        ::Unserialize(s, debit);
        ::Unserialize(s, credit);
        ::Unserialize(s, fee);
        // Handle old wallets without abandoned field
        try {
            ::Unserialize(s, abandoned);
        } catch (...) {
            abandoned = false;
        }
    }
};

/**
 * Address book entry.
 */
struct AddressBookEntry {
    CTxDestination dest;
    std::string label;
    std::string purpose;  // "send" or "receive"

    bool IsSendAddress() const { return purpose == "send"; }
    bool IsReceiveAddress() const { return purpose == "receive"; }
};

/**
 * Wallet database interface.
 *
 * Provides persistence for wallet data including:
 * - Private keys (encrypted)
 * - Public keys and metadata
 * - HD master seed
 * - Address book
 * - Transactions
 */
class WalletDB {
public:
    WalletDB();
    ~WalletDB();

    /**
     * Open the wallet database.
     *
     * @param path  Path to wallet database directory
     * @return WalletError::OK on success
     */
    WalletError Open(const std::string& path);

    /**
     * Close the database.
     */
    void Close();

    /**
     * Check if database is open.
     */
    bool IsOpen() const;

    // ========================================================================
    // Key Management
    // ========================================================================

    /**
     * Write a private key.
     *
     * @param keyID  Key identifier (pubkey hash)
     * @param key    Private key bytes (should be encrypted if wallet is encrypted)
     * @param pubkey Public key
     */
    WalletError WriteKey(const CKeyID& keyID, const std::vector<uint8_t>& key,
                         const CPubKey& pubkey);

    /**
     * Write a crypted (encrypted) key.
     */
    WalletError WriteCryptedKey(const CKeyID& keyID,
                                const std::vector<uint8_t>& cryptedKey,
                                const CPubKey& pubkey);

    /**
     * Read a private key.
     */
    WalletError ReadKey(const CKeyID& keyID, std::vector<uint8_t>& key) const;

    /**
     * Read a crypted key.
     */
    WalletError ReadCryptedKey(const CKeyID& keyID, std::vector<uint8_t>& cryptedKey) const;

    /**
     * Write public key.
     */
    WalletError WritePubKey(const CKeyID& keyID, const CPubKey& pubkey);

    /**
     * Read public key.
     */
    WalletError ReadPubKey(const CKeyID& keyID, CPubKey& pubkey) const;

    /**
     * Check if we have a key.
     */
    bool HaveKey(const CKeyID& keyID) const;

    /**
     * Get all key IDs in the wallet.
     */
    std::vector<CKeyID> GetKeys() const;

    // ========================================================================
    // Key Metadata
    // ========================================================================

    /**
     * Write key metadata (HD path, etc.).
     */
    WalletError WriteKeyMetadata(const CKeyID& keyID, const HDKeyMetadata& meta);

    /**
     * Read key metadata.
     */
    WalletError ReadKeyMetadata(const CKeyID& keyID, HDKeyMetadata& meta) const;

    // ========================================================================
    // HD Wallet
    // ========================================================================

    /**
     * Write HD master seed (encrypted).
     */
    WalletError WriteHDMasterSeed(const std::vector<uint8_t>& encryptedSeed);

    /**
     * Read HD master seed.
     */
    WalletError ReadHDMasterSeed(std::vector<uint8_t>& encryptedSeed) const;

    /**
     * Write next derivation index for an account/change pair.
     */
    WalletError WriteHDPathIndex(uint32_t account, uint32_t change, uint32_t nextIndex);

    /**
     * Read next derivation index.
     */
    WalletError ReadHDPathIndex(uint32_t account, uint32_t change, uint32_t& nextIndex) const;

    // ========================================================================
    // Address Book
    // ========================================================================

    /**
     * Write address label.
     */
    WalletError WriteAddressLabel(const CTxDestination& dest, const std::string& label);

    /**
     * Write address purpose.
     */
    WalletError WriteAddressPurpose(const CTxDestination& dest, const std::string& purpose);

    /**
     * Delete address from address book.
     */
    WalletError EraseAddress(const CTxDestination& dest);

    /**
     * Get all address book entries.
     */
    std::vector<AddressBookEntry> GetAddressBook() const;

    // ========================================================================
    // Transactions
    // ========================================================================

    /**
     * Write a transaction.
     */
    WalletError WriteTx(const WalletTx& wtx);

    /**
     * Read a transaction.
     */
    WalletError ReadTx(const uint256& txid, WalletTx& wtx) const;

    /**
     * Erase a transaction.
     */
    WalletError EraseTx(const uint256& txid);

    /**
     * Get all transaction IDs.
     */
    std::vector<uint256> GetTxIds() const;

    // ========================================================================
    // Transaction Labels (BIP 329)
    // ========================================================================

    /**
     * Write a transaction label.
     *
     * @param txid  Transaction ID
     * @param label User-assigned label
     * @return WalletError::OK on success
     */
    WalletError WriteTxLabel(const uint256& txid, const std::string& label);

    /**
     * Read a transaction label.
     *
     * @param txid  Transaction ID
     * @param label Output: user-assigned label
     * @return WalletError::OK on success, NOT_FOUND if no label exists
     */
    WalletError ReadTxLabel(const uint256& txid, std::string& label) const;

    /**
     * Erase a transaction label.
     *
     * @param txid Transaction ID
     * @return WalletError::OK on success
     */
    WalletError EraseTxLabel(const uint256& txid);

    /**
     * Get all transaction labels.
     *
     * @return Map of txid to label
     */
    std::map<uint256, std::string> GetTxLabels() const;

    // ========================================================================
    // Block tracking
    // ========================================================================

    /**
     * Write best known block.
     */
    WalletError WriteBestBlock(const uint256& hash, int height);

    /**
     * Read best known block.
     */
    WalletError ReadBestBlock(uint256& hash, int& height) const;

    // ========================================================================
    // Settings
    // ========================================================================

    /**
     * Write a setting value.
     */
    WalletError WriteSetting(const std::string& key, const std::string& value);

    /**
     * Read a setting value.
     */
    WalletError ReadSetting(const std::string& key, std::string& value) const;

    /**
     * Write wallet version.
     */
    WalletError WriteVersion(int version);

    /**
     * Read wallet version.
     */
    int ReadVersion() const;

    // ========================================================================
    // Encryption
    // ========================================================================

    /**
     * Write master encryption key.
     */
    WalletError WriteMasterKey(uint32_t id, const std::vector<uint8_t>& encryptedKey);

    /**
     * Read master encryption key.
     */
    WalletError ReadMasterKey(uint32_t id, std::vector<uint8_t>& encryptedKey) const;

    /**
     * Write encryption parameters (salt, nonce, iterations).
     */
    WalletError WriteCryptoParams(const CryptoParams& params);

    /**
     * Read encryption parameters.
     */
    WalletError ReadCryptoParams(CryptoParams& params) const;

    /**
     * Check if wallet is encrypted.
     */
    bool IsEncrypted() const;

    // ========================================================================
    // Descriptors
    // ========================================================================

    /**
     * Write a descriptor.
     *
     * @param id   Unique descriptor ID (auto-incrementing recommended)
     * @param desc Descriptor string with checksum
     * @return WalletError::OK on success
     */
    WalletError WriteDescriptor(uint32_t id, const std::string& desc);

    /**
     * Read a descriptor.
     */
    WalletError ReadDescriptor(uint32_t id, std::string& desc) const;

    /**
     * Erase a descriptor.
     */
    WalletError EraseDescriptor(uint32_t id);

    /**
     * Get all descriptors.
     *
     * @return Map of descriptor ID to descriptor string
     */
    std::map<uint32_t, std::string> GetDescriptors() const;

    /**
     * Get next available descriptor ID.
     */
    uint32_t GetNextDescriptorId() const;

    // ========================================================================
    // Payment Codes (IIP-47)
    // ========================================================================

    /**
     * Write our payment code data.
     *
     * @param data Serialized payment code (includes private key material)
     * @return WalletError::OK on success
     */
    WalletError WritePaymentCode(const std::vector<uint8_t>& data);

    /**
     * Read our payment code data.
     */
    WalletError ReadPaymentCode(std::vector<uint8_t>& data) const;

    /**
     * Check if we have a payment code.
     */
    bool HasPaymentCode() const;

    /**
     * Write a notification from a sender.
     *
     * @param identifier 4-byte sender identifier
     * @param data Serialized notification data (shared secret, chain code, etc.)
     */
    WalletError WriteNotification(const std::array<uint8_t, 4>& identifier,
                                   const std::vector<uint8_t>& data);

    /**
     * Read a notification.
     */
    WalletError ReadNotification(const std::array<uint8_t, 4>& identifier,
                                  std::vector<uint8_t>& data) const;

    /**
     * Get all notification identifiers.
     */
    std::vector<std::array<uint8_t, 4>> GetNotificationIdentifiers() const;

    /**
     * Write payment code transaction mapping.
     *
     * @param txid Transaction ID of notification or payment tx
     * @param identifier Sender's identifier
     */
    WalletError WritePaymentCodeTx(const uint256& txid,
                                    const std::array<uint8_t, 4>& identifier);

    /**
     * Read payment code transaction mapping.
     */
    WalletError ReadPaymentCodeTx(const uint256& txid,
                                   std::array<uint8_t, 4>& identifier) const;

    // ========================================================================
    // Batch operations
    // ========================================================================

    /**
     * Begin a batch write.
     */
    std::unique_ptr<storage::DBBatch> BeginBatch();

    /**
     * Commit a batch.
     */
    WalletError CommitBatch(std::unique_ptr<storage::DBBatch> batch);

private:
    std::unique_ptr<storage::IDatabase> m_db;
    std::string m_path;

    // Key construction helpers
    static std::vector<uint8_t> MakeKey(const char* prefix, const uint160& id);
    static std::vector<uint8_t> MakeKey(const char* prefix, const uint256& id);
    static std::vector<uint8_t> MakeKey(const char* prefix, const std::string& suffix);
    static std::vector<uint8_t> MakeKey(const char* prefix);
};

// Wallet database versions are defined in version.h
constexpr int WALLET_DB_VERSION = version::WALLET_DB_VERSION;
constexpr int WALLET_DB_MIN_VERSION = version::WALLET_DB_MIN_VERSION;

} // namespace wallet

#endif // INTCOIN_WALLET_WALLETDB_H
