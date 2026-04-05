// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/walletmanager.h>

#include <crypto/interface/random.h>
#include <crypto/interface/hash.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/impl/chacha20poly1305/chacha20poly1305.h>
#include <primitives/address.h>
#include <script/script.h>
#include <util/base64.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace wallet {

// ============================================================================
// Construction / Destruction
// ============================================================================

WalletManager::WalletManager()
    : m_db(std::make_unique<WalletDB>())
    , m_hdMaster(std::make_unique<HDMasterKey>())
{
}

WalletManager::~WalletManager()
{
    Close();
}

// ============================================================================
// Initialization
// ============================================================================

WalletError WalletManager::Create(const std::string& path, std::string& mnemonic)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_open) {
        return WalletError::ALREADY_EXISTS;
    }

    // Generate random entropy for mnemonic (256 bits = 24 words)
    std::array<uint8_t, 32> entropy;
    crypto::GetStrongRandomBytes(entropy);

    // Convert entropy to mnemonic words
    mnemonic = EntropyToMnemonic(entropy);
    if (mnemonic.empty()) {
        return WalletError::INTERNAL_ERROR;
    }

    // Convert mnemonic to seed
    std::array<uint8_t, 64> seed;
    if (!MnemonicToSeed(mnemonic, "", seed)) {
        return WalletError::INTERNAL_ERROR;
    }

    // Open database
    auto err = m_db->Open(path);
    if (err != WalletError::OK) {
        return err;
    }

    // Initialize from seed
    err = InitializeFromSeed(std::span<const uint8_t>(seed.data(), MASTER_SEED_SIZE));
    if (err != WalletError::OK) {
        m_db->Close();
        return err;
    }

    // Store master seed (unencrypted initially; use Encrypt() to enable encryption)
    std::vector<uint8_t> seedVec(seed.begin(), seed.begin() + MASTER_SEED_SIZE);
    err = m_db->WriteHDMasterSeed(seedVec);
    if (err != WalletError::OK) {
        m_db->Close();
        return err;
    }

    // Write wallet version
    m_db->WriteVersion(WALLET_DB_VERSION);

    // Mark wallet as open before generating address
    m_path = path;
    m_open = true;
    m_state = WalletState::UNENCRYPTED;

    // Generate initial receiving address (use internal version - we already hold the lock)
    GetNewAddressLocked("Default");

    return WalletError::OK;
}

WalletError WalletManager::CreateFromMnemonic(const std::string& path,
                                               const std::string& mnemonic,
                                               const std::string& passphrase)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_open) {
        return WalletError::ALREADY_EXISTS;
    }

    // Validate mnemonic
    if (!ValidateMnemonic(mnemonic)) {
        return WalletError::INVALID_KEY;
    }

    // Convert mnemonic to seed
    std::array<uint8_t, 64> seed;
    if (!MnemonicToSeed(mnemonic, passphrase, seed)) {
        return WalletError::INTERNAL_ERROR;
    }

    // Open database
    auto err = m_db->Open(path);
    if (err != WalletError::OK) {
        return err;
    }

    // Initialize from seed
    err = InitializeFromSeed(std::span<const uint8_t>(seed.data(), MASTER_SEED_SIZE));
    if (err != WalletError::OK) {
        m_db->Close();
        return err;
    }

    // Store master seed
    std::vector<uint8_t> seedVec(seed.begin(), seed.begin() + MASTER_SEED_SIZE);
    err = m_db->WriteHDMasterSeed(seedVec);
    if (err != WalletError::OK) {
        m_db->Close();
        return err;
    }

    m_db->WriteVersion(WALLET_DB_VERSION);

    // Mark wallet as open before generating address
    m_path = path;
    m_open = true;
    m_state = WalletState::UNENCRYPTED;

    // Generate initial receiving address
    GetNewAddressLocked("Default");

    return WalletError::OK;
}

WalletError WalletManager::Open(const std::string& path)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_open) {
        return WalletError::ALREADY_EXISTS;
    }

    // Open database
    auto err = m_db->Open(path);
    if (err != WalletError::OK) {
        return err;
    }

    // Read and verify version
    int version = m_db->ReadVersion();
    if (version < WALLET_DB_MIN_VERSION) {
        m_db->Close();
        return WalletError::DATABASE_ERROR;
    }

    // Check if wallet is encrypted
    bool encrypted = m_db->IsEncrypted();

    // Load HD path indices (these are not encrypted)
    m_db->ReadHDPathIndex(0, 0, m_nextExternalIndex);
    m_db->ReadHDPathIndex(0, 1, m_nextInternalIndex);

    // Load best block
    m_db->ReadBestBlock(m_bestBlockHash, m_bestBlockHeight);

    if (encrypted) {
        // Wallet is encrypted - start in locked state
        // Cannot load keys until unlocked
        m_path = path;
        m_open = true;
        m_state = WalletState::LOCKED;
        return WalletError::OK;
    }

    // Wallet is not encrypted - load master seed directly
    std::vector<uint8_t> seedVec;
    err = m_db->ReadHDMasterSeed(seedVec);
    if (err != WalletError::OK) {
        m_db->Close();
        return err;
    }

    // Initialize HD master
    if (!m_hdMaster->SetSeed(seedVec)) {
        m_db->Close();
        return WalletError::INVALID_KEY;
    }

    // Load keys from database
    LoadKeysFromDB();

    // Load transactions
    LoadTransactionsFromDB();

    m_path = path;
    m_open = true;
    m_state = WalletState::UNENCRYPTED;

    return WalletError::OK;
}

void WalletManager::Close()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) return;

    // Persist state
    if (m_db && m_db->IsOpen()) {
        m_db->WriteHDPathIndex(0, 0, m_nextExternalIndex);
        m_db->WriteHDPathIndex(0, 1, m_nextInternalIndex);
        m_db->WriteBestBlock(m_bestBlockHash, m_bestBlockHeight);
        m_db->Close();
    }

    // Clear sensitive data
    m_keys.clear();
    m_pubkeys.clear();
    m_addressToKeyId.clear();
    m_keyIdToAddress.clear();
    m_transactions.clear();
    m_utxos.Clear();

    m_hdMaster = std::make_unique<HDMasterKey>();
    m_open = false;
    m_state = WalletState::UNINITIALIZED;
}

bool WalletManager::IsOpen() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_open;
}

WalletState WalletManager::GetState() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_state;
}

std::string WalletManager::GetPath() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_path;
}

WalletError WalletManager::BackupWallet(const std::string& destination)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open || m_path.empty()) {
        return WalletError::DATABASE_ERROR;
    }

    // Copy wallet file to destination
    std::ifstream src(m_path, std::ios::binary);
    if (!src) {
        return WalletError::DATABASE_ERROR;
    }

    std::ofstream dst(destination, std::ios::binary);
    if (!dst) {
        return WalletError::DATABASE_ERROR;
    }

    dst << src.rdbuf();

    if (!dst.good()) {
        return WalletError::DATABASE_ERROR;
    }

    return WalletError::OK;
}

// ============================================================================
// Encryption
// ============================================================================

namespace {

// Derive encryption key from passphrase using HKDF-SHA3-256
void DeriveEncryptionKey(
    const std::string& passphrase,
    const std::array<uint8_t, CryptoParams::SALT_SIZE>& salt,
    std::array<uint8_t, 32>& key)
{
    crypto::HKDF_SHA3_256 hkdf;

    // Use passphrase as IKM (input key material)
    std::vector<uint8_t> ikm(passphrase.begin(), passphrase.end());

    // Info for domain separation
    static const std::string info = "INTcoin Wallet Encryption v1";
    std::vector<uint8_t> infoVec(info.begin(), info.end());

    hkdf.DeriveKey(
        crypto::ByteSpan{salt.data(), salt.size()},
        crypto::ByteSpan{ikm.data(), ikm.size()},
        crypto::ByteSpan{infoVec.data(), infoVec.size()},
        crypto::MutableByteSpan{key.data(), key.size()});

    // Clear sensitive data
    std::fill(ikm.begin(), ikm.end(), 0);
}

} // namespace

WalletError WalletManager::Encrypt(const std::string& passphrase)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return WalletError::DATABASE_ERROR;
    }

    if (m_state == WalletState::LOCKED) {
        return WalletError::LOCKED;
    }

    // Check if already encrypted
    if (m_db->IsEncrypted()) {
        return WalletError::ENCRYPTION_ERROR;
    }

    if (passphrase.empty()) {
        return WalletError::INVALID_KEY;
    }

    // Read current unencrypted seed
    std::vector<uint8_t> plainSeed;
    auto err = m_db->ReadHDMasterSeed(plainSeed);
    if (err != WalletError::OK) {
        return err;
    }

    // Generate random salt and nonce
    CryptoParams params;
    crypto::GetStrongRandomBytes(
        crypto::MutableByteSpan{params.salt.data(), params.salt.size()});
    crypto::GetStrongRandomBytes(
        crypto::MutableByteSpan{params.nonce.data(), params.nonce.size()});

    // Derive encryption key
    std::array<uint8_t, 32> encKey;
    DeriveEncryptionKey(passphrase, params.salt, encKey);

    // Encrypt seed using ChaCha20-Poly1305
    crypto::ChaCha20Poly1305 aead;
    std::vector<uint8_t> ciphertext(plainSeed.size() + aead.TagSize());

    auto cryptoErr = aead.Encrypt(
        crypto::ByteSpan{encKey.data(), encKey.size()},
        crypto::ByteSpan{params.nonce.data(), params.nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{plainSeed.data(), plainSeed.size()},
        crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    // Clear sensitive data
    std::fill(encKey.begin(), encKey.end(), 0);
    std::fill(plainSeed.begin(), plainSeed.end(), 0);

    if (cryptoErr != crypto::CryptoError::OK) {
        return WalletError::ENCRYPTION_ERROR;
    }

    // Store crypto params
    err = m_db->WriteCryptoParams(params);
    if (err != WalletError::OK) {
        return err;
    }

    // Store encrypted seed (overwrites the unencrypted one)
    err = m_db->WriteHDMasterSeed(ciphertext);
    if (err != WalletError::OK) {
        return err;
    }

    // Update state - wallet is now unlocked but encrypted
    m_state = WalletState::UNLOCKED;

    return WalletError::OK;
}

WalletError WalletManager::Unlock(const std::string& passphrase)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return WalletError::DATABASE_ERROR;
    }

    if (m_state != WalletState::LOCKED) {
        // Already unlocked or not encrypted
        return WalletError::OK;
    }

    // Read crypto params
    CryptoParams params;
    auto err = m_db->ReadCryptoParams(params);
    if (err != WalletError::OK) {
        return WalletError::ENCRYPTION_ERROR;
    }

    // Read encrypted seed
    std::vector<uint8_t> encryptedSeed;
    err = m_db->ReadHDMasterSeed(encryptedSeed);
    if (err != WalletError::OK) {
        return err;
    }

    // Derive decryption key
    std::array<uint8_t, 32> decKey;
    DeriveEncryptionKey(passphrase, params.salt, decKey);

    // Decrypt seed using ChaCha20-Poly1305
    crypto::ChaCha20Poly1305 aead;
    if (encryptedSeed.size() <= aead.TagSize()) {
        std::fill(decKey.begin(), decKey.end(), 0);
        return WalletError::ENCRYPTION_ERROR;
    }

    std::vector<uint8_t> plainSeed(encryptedSeed.size() - aead.TagSize());

    auto cryptoErr = aead.Decrypt(
        crypto::ByteSpan{decKey.data(), decKey.size()},
        crypto::ByteSpan{params.nonce.data(), params.nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{encryptedSeed.data(), encryptedSeed.size()},
        crypto::MutableByteSpan{plainSeed.data(), plainSeed.size()});

    // Clear key immediately
    std::fill(decKey.begin(), decKey.end(), 0);

    if (cryptoErr != crypto::CryptoError::OK) {
        return WalletError::INVALID_KEY;
    }

    // Initialize HD master from decrypted seed
    err = InitializeFromSeed(std::span<const uint8_t>(plainSeed.data(), plainSeed.size()));

    // Clear plaintext seed
    std::fill(plainSeed.begin(), plainSeed.end(), 0);

    if (err != WalletError::OK) {
        return err;
    }

    // Load keys and transactions now that we have the master key
    LoadKeysFromDB();
    LoadTransactionsFromDB();

    m_state = WalletState::UNLOCKED;

    return WalletError::OK;
}

void WalletManager::Lock()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_state != WalletState::UNLOCKED) {
        return;
    }

    // Clear HD master key from memory
    m_hdMaster = std::make_unique<HDMasterKey>();

    // Clear key caches
    for (auto& [keyId, key] : m_keys) {
        // Securely clear the key material
        auto* keyData = const_cast<uint8_t*>(key.data());
        std::fill(keyData, keyData + key.size(), 0);
    }
    m_keys.clear();
    m_pubkeys.clear();

    m_state = WalletState::LOCKED;
}

bool WalletManager::IsLocked() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_state == WalletState::LOCKED;
}

bool WalletManager::IsEncrypted() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_db && m_db->IsEncrypted();
}

WalletError WalletManager::ChangePassphrase(const std::string& oldPassphrase,
                                             const std::string& newPassphrase)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return WalletError::DATABASE_ERROR;
    }

    // Wallet must be encrypted
    if (!m_db->IsEncrypted()) {
        return WalletError::ENCRYPTION_ERROR;
    }

    if (oldPassphrase.empty() || newPassphrase.empty()) {
        return WalletError::INVALID_KEY;
    }

    // Read existing crypto params
    CryptoParams oldParams;
    auto err = m_db->ReadCryptoParams(oldParams);
    if (err != WalletError::OK) {
        return WalletError::ENCRYPTION_ERROR;
    }

    // Read encrypted seed
    std::vector<uint8_t> encryptedSeed;
    err = m_db->ReadHDMasterSeed(encryptedSeed);
    if (err != WalletError::OK) {
        return err;
    }

    // Derive old decryption key
    std::array<uint8_t, 32> oldKey;
    DeriveEncryptionKey(oldPassphrase, oldParams.salt, oldKey);

    // Decrypt seed using old passphrase
    crypto::ChaCha20Poly1305 aead;
    if (encryptedSeed.size() <= aead.TagSize()) {
        std::fill(oldKey.begin(), oldKey.end(), 0);
        return WalletError::ENCRYPTION_ERROR;
    }

    std::vector<uint8_t> plainSeed(encryptedSeed.size() - aead.TagSize());

    auto cryptoErr = aead.Decrypt(
        crypto::ByteSpan{oldKey.data(), oldKey.size()},
        crypto::ByteSpan{oldParams.nonce.data(), oldParams.nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{encryptedSeed.data(), encryptedSeed.size()},
        crypto::MutableByteSpan{plainSeed.data(), plainSeed.size()});

    // Clear old key
    std::fill(oldKey.begin(), oldKey.end(), 0);

    if (cryptoErr != crypto::CryptoError::OK) {
        std::fill(plainSeed.begin(), plainSeed.end(), 0);
        return WalletError::INVALID_KEY;
    }

    // Generate new salt and nonce
    CryptoParams newParams;
    crypto::GetStrongRandomBytes(
        crypto::MutableByteSpan{newParams.salt.data(), newParams.salt.size()});
    crypto::GetStrongRandomBytes(
        crypto::MutableByteSpan{newParams.nonce.data(), newParams.nonce.size()});

    // Derive new encryption key
    std::array<uint8_t, 32> newKey;
    DeriveEncryptionKey(newPassphrase, newParams.salt, newKey);

    // Re-encrypt with new passphrase
    std::vector<uint8_t> newCiphertext(plainSeed.size() + aead.TagSize());

    cryptoErr = aead.Encrypt(
        crypto::ByteSpan{newKey.data(), newKey.size()},
        crypto::ByteSpan{newParams.nonce.data(), newParams.nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{plainSeed.data(), plainSeed.size()},
        crypto::MutableByteSpan{newCiphertext.data(), newCiphertext.size()});

    // Clear sensitive data
    std::fill(newKey.begin(), newKey.end(), 0);
    std::fill(plainSeed.begin(), plainSeed.end(), 0);

    if (cryptoErr != crypto::CryptoError::OK) {
        return WalletError::ENCRYPTION_ERROR;
    }

    // Store new crypto params
    err = m_db->WriteCryptoParams(newParams);
    if (err != WalletError::OK) {
        return err;
    }

    // Store newly encrypted seed
    err = m_db->WriteHDMasterSeed(newCiphertext);
    if (err != WalletError::OK) {
        return err;
    }

    return WalletError::OK;
}

// ============================================================================
// Address Management
// ============================================================================

std::string WalletManager::GetNewAddress(const std::string& label)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return GetNewAddressLocked(label);
}

std::string WalletManager::GetNewAddressLocked(const std::string& label)
{
    // Assumes m_mutex is already held by caller

    if (!m_open) return "";

    std::string address = DeriveAddress(0, 0, m_nextExternalIndex);
    if (address.empty()) return "";

    // Store label
    auto dest = ParseAddress(address);
    if (dest) {
        m_db->WriteAddressLabel(*dest, label);
        m_db->WriteAddressPurpose(*dest, "receive");
    }

    m_nextExternalIndex++;
    m_db->WriteHDPathIndex(0, 0, m_nextExternalIndex);

    return address;
}

std::string WalletManager::GetNewChangeAddress()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return GetNewChangeAddressLocked();
}

std::string WalletManager::GetNewChangeAddressLocked()
{
    // Assumes m_mutex is already held by caller

    if (!m_open) return "";

    std::string address = DeriveAddress(0, 1, m_nextInternalIndex);
    if (address.empty()) return "";

    auto dest = ParseAddress(address);
    if (dest) {
        m_db->WriteAddressPurpose(*dest, "receive");
    }

    m_nextInternalIndex++;
    m_db->WriteHDPathIndex(0, 1, m_nextInternalIndex);

    return address;
}

std::optional<AddressInfo> WalletManager::GetAddressInfo(const std::string& address) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_addressToKeyId.find(address);
    if (it == m_addressToKeyId.end()) {
        return std::nullopt;
    }

    AddressInfo info;
    info.address = address;
    info.ismine = true;

    // Get label from address book
    auto dest = ParseAddress(address);
    if (dest) {
        auto entries = m_db->GetAddressBook();
        for (const auto& entry : entries) {
            if (entry.dest == *dest) {
                info.label = entry.label;
                info.purpose = entry.purpose;
                break;
            }
        }
    }

    // Get HD path
    HDKeyMetadata meta;
    if (m_db->ReadKeyMetadata(it->second, meta) == WalletError::OK) {
        info.hdPath = meta.path;
    }

    return info;
}

std::vector<AddressInfo> WalletManager::ListAddressesLocked(const std::string& purpose) const
{
    // Caller must hold m_mutex
    std::vector<AddressInfo> result;

    auto entries = m_db->GetAddressBook();
    for (const auto& entry : entries) {
        if (!purpose.empty() && entry.purpose != purpose) {
            continue;
        }

        AddressInfo info;
        info.address = EncodeAddress(entry.dest, m_network);
        info.label = entry.label;
        info.purpose = entry.purpose;
        info.ismine = IsMineLocked(entry.dest);

        result.push_back(std::move(info));
    }

    return result;
}

std::vector<AddressInfo> WalletManager::ListAddresses(const std::string& purpose) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return ListAddressesLocked(purpose);
}

WalletError WalletManager::SetAddressLabel(const std::string& address, const std::string& label)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto dest = ParseAddress(address);
    if (!dest) {
        return WalletError::INVALID_ADDRESS;
    }

    return m_db->WriteAddressLabel(*dest, label);
}

std::vector<std::string> WalletManager::GetAddressesByLabel(const std::string& label) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> result;

    // Get all addresses and filter by label
    auto addresses = ListAddressesLocked();
    for (const auto& info : addresses) {
        if (info.label == label) {
            result.push_back(info.address);
        }
    }

    return result;
}

std::vector<std::string> WalletManager::GetAllLabels() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::set<std::string> labelSet;

    // Get all addresses and collect unique labels
    auto addresses = ListAddressesLocked();
    for (const auto& info : addresses) {
        if (!info.label.empty()) {
            labelSet.insert(info.label);
        }
    }

    return std::vector<std::string>(labelSet.begin(), labelSet.end());
}

std::map<std::string, WalletManager::ReceivedByAddressInfo> WalletManager::GetReceivedByAddress(int minconf) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::map<std::string, ReceivedByAddressInfo> result;

    // Initialize result with all addresses
    auto addresses = ListAddressesLocked();
    for (const auto& info : addresses) {
        ReceivedByAddressInfo recvInfo;
        recvInfo.label = info.label;
        recvInfo.confirmations = 0;
        recvInfo.isWatchonly = info.iswatchonly;
        result[info.address] = recvInfo;
    }

    // Iterate over all transactions in the cache
    for (const auto& [txid, wtx] : m_transactions) {
        int confirmations = wtx.GetDepthInMainChain(m_bestBlockHeight);
        if (confirmations < minconf) {
            continue;
        }

        // Sum outputs to our addresses
        if (wtx.tx) {
            for (size_t i = 0; i < wtx.tx->vout.size(); ++i) {
                CTxDestination dest;
                CScript scriptPubKey(wtx.tx->vout[i].scriptPubKey);
                if (ExtractDestination(scriptPubKey, dest)) {
                    std::string outAddr = EncodeAddress(dest, m_network);
                    auto it = result.find(outAddr);
                    if (it != result.end()) {
                        it->second.amount += wtx.tx->vout[i].nValue;
                        it->second.txids.push_back(txid.ToString());
                        if (confirmations > it->second.confirmations) {
                            it->second.confirmations = confirmations;
                        }
                    }
                }
            }
        }
    }

    return result;
}

WalletError WalletManager::ImportWatchOnlyAddress(const std::string& address, const std::string& label)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Validate address
    auto dest = ParseAddress(address);
    if (!dest) {
        return WalletError::INVALID_ADDRESS;
    }

    // Check if we already own this address
    if (m_addressToKeyId.find(address) != m_addressToKeyId.end()) {
        return WalletError::INVALID_ADDRESS;  // Already own with key
    }

    // Check if already watch-only
    if (m_watchOnlyAddresses.count(address) > 0) {
        // Already exists, just update label if provided
        if (!label.empty()) {
            m_db->WriteAddressLabel(*dest, label);
        }
        return WalletError::OK;
    }

    // Add to watch-only set
    m_watchOnlyAddresses.insert(address);

    // Store in database with label
    if (!label.empty()) {
        m_db->WriteAddressLabel(*dest, label);
    }

    // Write watch-only flag to database using settings storage
    std::string key = "watchonly:" + address;
    m_db->WriteSetting(key, "1");

    return WalletError::OK;
}

bool WalletManager::IsWatchOnly(const std::string& address) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_watchOnlyAddresses.count(address) > 0;
}

std::vector<AddressInfo> WalletManager::ListWatchOnlyAddresses() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<AddressInfo> result;
    for (const auto& addr : m_watchOnlyAddresses) {
        AddressInfo info;
        info.address = addr;
        info.ismine = false;
        info.iswatchonly = true;
        info.purpose = "receive";

        // Try to get label from address book
        auto dest = ParseAddress(addr);
        if (dest) {
            auto addressBook = m_db->GetAddressBook();
            for (const auto& entry : addressBook) {
                if (entry.dest == *dest) {
                    info.label = entry.label;
                    break;
                }
            }
        }

        result.push_back(info);
    }
    return result;
}

WalletError WalletManager::RemoveWatchOnlyAddress(const std::string& address)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_watchOnlyAddresses.find(address);
    if (it == m_watchOnlyAddresses.end()) {
        return WalletError::INVALID_ADDRESS;
    }

    m_watchOnlyAddresses.erase(it);

    // Remove from database by clearing the setting value
    std::string key = "watchonly:" + address;
    m_db->WriteSetting(key, "");

    return WalletError::OK;
}

bool WalletManager::IsMine(const std::string& address) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return IsMineLocked(address);
}

bool WalletManager::IsMineLocked(const std::string& address) const
{
    // Assumes mutex is already held
    return m_addressToKeyId.find(address) != m_addressToKeyId.end();
}

bool WalletManager::IsMine(const CTxDestination& dest) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return IsMineLocked(dest);
}

bool WalletManager::IsMineLocked(const CTxDestination& dest) const
{
    // Assumes mutex is already held
    std::string address = EncodeAddress(dest, m_network);
    return IsMineLocked(address);
}

// ============================================================================
// Balance
// ============================================================================

Balance WalletManager::GetBalance(int currentHeight, int minConf) const
{
    // Use try_lock to avoid blocking GUI thread during rescan
    std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);

    if (!lock.owns_lock()) {
        // Mutex is held (likely during rescan) - return cached balance
        if (m_balanceCacheValid.load()) {
            return m_cachedBalance;
        }
        // No cached balance yet, return empty
        return Balance{};
    }

    Balance balance;

    m_utxos.ForEachCoin([&](const Coin& coin) {
        if (!IsMineOutput(coin.txout)) return;

        int confs = currentHeight - coin.nHeight + 1;
        if (coin.nHeight < 0) confs = 0;

        if (coin.fCoinBase && confs < Coin::COINBASE_MATURITY) {
            balance.immature += coin.GetValue();
        } else if (confs >= minConf) {
            balance.confirmed += coin.GetValue();
        } else {
            balance.unconfirmed += coin.GetValue();
        }
    });

    balance.total = balance.confirmed + balance.unconfirmed;

    // Cache the balance for non-blocking access
    m_cachedBalance = balance;
    m_balanceCacheValid = true;

    return balance;
}

CAmount WalletManager::GetTotalBalance(int currentHeight) const
{
    auto balance = GetBalance(currentHeight, 0);
    return balance.total;
}

// ============================================================================
// UTXOs
// ============================================================================

std::vector<UTXOInfo> WalletManager::ListUnspent(int currentHeight,
                                                   int minConf,
                                                   int maxConf) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return ListUnspentLocked(currentHeight, minConf, maxConf);
}

std::vector<UTXOInfo> WalletManager::ListUnspentLocked(int currentHeight,
                                                        int minConf,
                                                        int maxConf) const
{
    std::vector<UTXOInfo> result;

    m_utxos.ForEachCoin([&](const Coin& coin) {
        if (!IsMineOutput(coin.txout)) return;

        int confs = (coin.nHeight >= 0) ? (currentHeight - coin.nHeight + 1) : 0;

        if (confs < minConf || confs > maxConf) return;

        // Skip immature coinbase
        if (coin.fCoinBase && confs < Coin::COINBASE_MATURITY) return;

        UTXOInfo info;
        info.outpoint = coin.outpoint;
        info.amount = coin.GetValue();
        info.confirmations = confs;
        info.spendable = true;
        info.solvable = true;
        info.safe = confs > 0;
        info.locked = m_lockedCoins.count(coin.outpoint) > 0;

        // Get address
        CTxDestination dest;
        CScript script(coin.txout.scriptPubKey.begin(), coin.txout.scriptPubKey.end());
        if (ExtractDestination(script, dest)) {
            info.address = EncodeAddress(dest, m_network);

            // Get label
            auto entries = m_db->GetAddressBook();
            for (const auto& entry : entries) {
                if (entry.dest == dest) {
                    info.label = entry.label;
                    break;
                }
            }
        }

        result.push_back(std::move(info));
    });

    return result;
}

void WalletManager::AddCoin(const COutPoint& outpoint, const CTxOut& txout,
                             int height, bool coinbase)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_utxos.AddCoin(Coin(outpoint, txout, height, coinbase));
}

void WalletManager::SpendCoin(const COutPoint& outpoint)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_utxos.SpendCoin(outpoint);
}

void WalletManager::ReloadUTXOs(int currentHeight)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    (void)currentHeight;

    m_utxos.Clear();

    // Rebuild from transaction history
    for (const auto& [txid, wtx] : m_transactions) {
        if (!wtx.tx) continue;

        // Add outputs that pay to us
        for (uint32_t i = 0; i < wtx.tx->vout.size(); ++i) {
            if (IsMineOutput(wtx.tx->vout[i])) {
                COutPoint outpoint(txid, i);
                m_utxos.AddCoin(Coin(outpoint, wtx.tx->vout[i],
                                     wtx.blockHeight, wtx.tx->IsCoinBase()));
            }
        }

        // Remove spent outputs
        for (const auto& in : wtx.tx->vin) {
            m_utxos.SpendCoin(in.prevout);
        }
    }
}

// ============================================================================
// Coin Locking (for Coin Control)
// ============================================================================

void WalletManager::LockCoin(const COutPoint& outpoint)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_lockedCoins.insert(outpoint);
    LOG_INFO(logging::Category::WALLET,
        "Locked coin: " + outpoint.hash.ToString().substr(0, 16) + ":" + std::to_string(outpoint.n));
}

void WalletManager::UnlockCoin(const COutPoint& outpoint)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_lockedCoins.erase(outpoint);
    LOG_INFO(logging::Category::WALLET,
        "Unlocked coin: " + outpoint.hash.ToString().substr(0, 16) + ":" + std::to_string(outpoint.n));
}

void WalletManager::UnlockAllCoins()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    size_t count = m_lockedCoins.size();
    m_lockedCoins.clear();
    LOG_INFO(logging::Category::WALLET, "Unlocked all coins: " + std::to_string(count) + " coins");
}

bool WalletManager::IsCoinLocked(const COutPoint& outpoint) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lockedCoins.count(outpoint) > 0;
}

std::set<COutPoint> WalletManager::GetLockedCoins() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lockedCoins;
}

// ============================================================================
// Transactions
// ============================================================================

SendResult WalletManager::SendToAddress(const std::string& address,
                                         CAmount amount,
                                         const std::string& comment,
                                         bool subtractFee,
                                         int currentHeight)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    SendResult result;

    auto dest = ParseAddress(address);
    if (!dest) {
        result.error = "Invalid address";
        return result;
    }

    if (!m_open) {
        result.error = "Wallet not open";
        return result;
    }

    // Build recipient list
    std::vector<Recipient> recipients;
    recipients.emplace_back(*dest, amount, subtractFee);

    // Validate amounts
    for (const auto& r : recipients) {
        if (r.amount <= 0) {
            result.error = "Invalid amount";
            return result;
        }
    }

    // Get available coins (using locked variant since we hold m_mutex)
    auto utxos = ListUnspentLocked(currentHeight, 1, 9999999);
    std::vector<Coin> coins;
    for (const auto& utxo : utxos) {
        auto coinOpt = m_utxos.GetCoin(utxo.outpoint);
        if (coinOpt) {
            coins.push_back(*coinOpt);
        }
    }

    // Build transaction
    TransactionBuildOptions opts;
    opts.feeRatePerKb = m_feeSettings.m_pay_tx_fee.GetFeePerK() > 0
                        ? m_feeSettings.m_pay_tx_fee.GetFeePerK()
                        : DEFAULT_FEE_PER_KB;
    opts.changeAddress = ParseAddress(GetNewChangeAddressLocked()).value_or(CTxDestination{});
    opts.sign = false;

    auto buildResult = TransactionBuilder::Build(recipients, coins, *this, opts);
    if (!buildResult.success) {
        result.error = buildResult.error;
        return result;
    }

    CAmount fee = buildResult.fee;
    CMutableTransaction mtx(*buildResult.tx);

    // Sign
    std::string signError;
    if (!SignTransactionLocked(mtx, signError)) {
        result.error = signError;
        return result;
    }

    // Create final transaction
    CTransactionRef tx = MakeTransactionRef(std::move(mtx));
    result.txid = tx->GetHash();
    result.fee = fee;
    result.tx = tx;
    result.success = true;

    // Add to wallet (using locked variant)
    AddTransactionLocked(tx, uint256(), -1, -1);

    // Store comment
    if (!comment.empty()) {
        m_db->WriteSetting("tx_comment_" + result.txid.ToString(), comment);
    }

    return result;
}

std::optional<CMutableTransaction> WalletManager::CreateTransaction(
    const std::vector<Recipient>& recipients,
    CAmount& fee,
    std::string& error,
    int currentHeight)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        error = "Wallet not open";
        return std::nullopt;
    }

    // Validate recipient amounts
    for (const auto& r : recipients) {
        if (r.amount <= 0) {
            error = "Invalid amount";
            return std::nullopt;
        }
    }

    // Get available coins
    auto utxos = ListUnspentLocked(currentHeight, 1, 9999999);
    std::vector<Coin> coins;
    for (const auto& utxo : utxos) {
        CTxOut txout;
        auto coinOpt = m_utxos.GetCoin(utxo.outpoint);
        if (coinOpt) {
            coins.push_back(*coinOpt);
        }
    }

    // Build transaction
    TransactionBuildOptions opts;
    opts.feeRatePerKb = m_feeSettings.m_pay_tx_fee.GetFeePerK() > 0
                        ? m_feeSettings.m_pay_tx_fee.GetFeePerK()
                        : DEFAULT_FEE_PER_KB;
    opts.changeAddress = ParseAddress(GetNewChangeAddressLocked()).value_or(CTxDestination{});
    opts.sign = false;  // We'll sign separately

    auto result = TransactionBuilder::Build(recipients, coins, *this, opts);
    if (!result.success) {
        error = result.error;
        return std::nullopt;
    }

    fee = result.fee;
    return CMutableTransaction(*result.tx);
}

bool WalletManager::SignTransaction(CMutableTransaction& mtx, std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return SignTransactionLocked(mtx, error);
}

bool WalletManager::SignTransactionLocked(CMutableTransaction& mtx, std::string& error)
{
    // For each input, find the coin and sign
    for (size_t i = 0; i < mtx.vin.size(); ++i) {
        auto coinOpt = m_utxos.GetCoin(mtx.vin[i].prevout);
        if (!coinOpt) {
            error = "Input not found in wallet";
            return false;
        }

        if (!TransactionBuilder::SignInput(mtx, i, *coinOpt, *this)) {
            error = "Signing failed";
            return false;
        }
    }

    return true;
}

std::vector<TransactionInfo> WalletManager::ListTransactions(int count, int skip) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Sort transactions by time (newest first)
    std::vector<std::pair<int64_t, const WalletTx*>> sorted;
    for (const auto& [txid, wtx] : m_transactions) {
        sorted.emplace_back(wtx.timeReceived, &wtx);
    }
    std::sort(sorted.begin(), sorted.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });

    std::vector<TransactionInfo> result;

    int skipped = 0;
    for (const auto& [time, wtx] : sorted) {
        if (skipped < skip) {
            skipped++;
            continue;
        }
        if (static_cast<int>(result.size()) >= count) break;

        TransactionInfo info;
        info.txid = wtx->tx->GetHash();
        info.time = wtx->timeReceived;
        info.confirmations = (wtx->blockHeight >= 0 && m_bestBlockHeight >= 0)
                            ? (m_bestBlockHeight - wtx->blockHeight + 1) : 0;
        info.fee = wtx->fee;

        // Calculate net amount
        info.amount = wtx->credit - wtx->debit;

        // Determine category
        if (wtx->abandoned) {
            info.category = "abandoned";
            info.abandoned = true;
        } else if (wtx->tx->IsCoinBase()) {
            info.category = (info.confirmations >= Coin::COINBASE_MATURITY)
                           ? "generate" : "immature";
        } else if (wtx->fromMe) {
            info.category = "send";
        } else {
            info.category = "receive";
        }

        result.push_back(std::move(info));
    }

    return result;
}

std::optional<TransactionInfo> WalletManager::GetTransaction(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_transactions.find(txid);
    if (it == m_transactions.end()) {
        return std::nullopt;
    }

    const auto& wtx = it->second;
    TransactionInfo info;
    info.txid = txid;
    info.time = wtx.timeReceived;
    info.confirmations = (wtx.blockHeight >= 0 && m_bestBlockHeight >= 0)
                        ? (m_bestBlockHeight - wtx.blockHeight + 1) : 0;
    info.amount = wtx.credit - wtx.debit;
    info.fee = wtx.fee;
    info.abandoned = wtx.abandoned;

    if (wtx.abandoned) {
        info.category = "abandoned";
    } else if (wtx.tx->IsCoinBase()) {
        info.category = (info.confirmations >= Coin::COINBASE_MATURITY)
                       ? "generate" : "immature";
    } else if (wtx.fromMe) {
        info.category = "send";
    } else {
        info.category = "receive";
    }

    // Check if transaction signals Replace-By-Fee (BIP125)
    // A transaction signals RBF if any input has nSequence < 0xffffffff - 1
    info.bip125_replaceable = false;
    if (wtx.tx && info.confirmations == 0) {
        for (const auto& vin : wtx.tx->vin) {
            if (vin.nSequence < 0xfffffffe) {
                info.bip125_replaceable = true;
                break;
            }
        }
    }

    return info;
}

std::optional<WalletTx> WalletManager::GetWalletTx(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_transactions.find(txid);
    if (it == m_transactions.end()) {
        return std::nullopt;
    }

    return it->second;
}

WalletError WalletManager::AddTransaction(const CTransactionRef& tx,
                                           const uint256& blockHash,
                                           int blockHeight,
                                           int blockIndex)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return AddTransactionLocked(tx, blockHash, blockHeight, blockIndex);
}

WalletError WalletManager::AddTransactionLocked(const CTransactionRef& tx,
                                                 const uint256& blockHash,
                                                 int blockHeight,
                                                 int blockIndex)
{
    // Assumes m_mutex is already held by caller
    uint256 txid = tx->GetHash();

    WalletTx wtx;
    wtx.tx = tx;
    wtx.blockHash = blockHash;
    wtx.blockHeight = blockHeight;
    wtx.blockIndex = blockIndex;
    wtx.timeReceived = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    // Calculate credit/debit
    for (const auto& out : tx->vout) {
        if (IsMineOutput(out)) {
            wtx.credit += out.nValue;
        }
    }

    for (const auto& in : tx->vin) {
        auto coinOpt = m_utxos.GetCoin(in.prevout);
        if (coinOpt && IsMineOutput(coinOpt->txout)) {
            wtx.debit += coinOpt->GetValue();
            wtx.fromMe = true;
        }
    }

    // Calculate fee if we sent
    if (wtx.fromMe && !tx->IsCoinBase()) {
        wtx.fee = wtx.debit - wtx.credit;
        // Adjust for change
        CAmount totalOut = 0;
        for (const auto& out : tx->vout) {
            totalOut += out.nValue;
        }
        wtx.fee = wtx.debit - totalOut;
    }

    m_transactions[txid] = wtx;
    m_db->WriteTx(wtx);

    // Update UTXOs
    for (uint32_t i = 0; i < tx->vout.size(); ++i) {
        if (IsMineOutput(tx->vout[i])) {
            COutPoint outpoint(txid, i);
            m_utxos.AddCoin(Coin(outpoint, tx->vout[i], blockHeight, tx->IsCoinBase()));
        }
    }

    for (const auto& in : tx->vin) {
        m_utxos.SpendCoin(in.prevout);
    }

    // Notify
    if (m_txCallback) {
        auto info = GetTransaction(txid);
        if (info) {
            m_txCallback(*info);
        }
    }

    NotifyBalanceChanged();

    return WalletError::OK;
}

void WalletManager::UpdateTransactionConfirmation(const uint256& txid,
                                                   const uint256& blockHash,
                                                   int blockHeight,
                                                   int blockIndex)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_transactions.find(txid);
    if (it == m_transactions.end()) return;

    it->second.blockHash = blockHash;
    it->second.blockHeight = blockHeight;
    it->second.blockIndex = blockIndex;

    m_db->WriteTx(it->second);
}

bool WalletManager::AbandonTransaction(const uint256& txid)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_transactions.find(txid);
    if (it == m_transactions.end()) {
        return false;  // Transaction not found
    }

    // Can only abandon unconfirmed transactions
    if (it->second.IsConfirmed()) {
        return false;
    }

    // Already abandoned?
    if (it->second.abandoned) {
        return true;
    }

    // Mark as abandoned
    it->second.abandoned = true;
    it->second.inMempool = false;

    // Return inputs to UTXO set so they can be respent
    // We need to mark the spent outputs as available again
    for (const auto& in : it->second.tx->vin) {
        // Find the previous output in our wallet
        auto prevIt = m_transactions.find(in.prevout.hash);
        if (prevIt != m_transactions.end() &&
            in.prevout.n < prevIt->second.tx->vout.size()) {
            const CTxOut& prevOut = prevIt->second.tx->vout[in.prevout.n];
            if (IsMineOutput(prevOut)) {
                // Re-add the coin to our UTXO set
                Coin coin(in.prevout, prevOut, prevIt->second.blockHeight,
                         prevIt->second.tx->IsCoinBase());
                m_utxos.AddCoin(coin);
            }
        }
    }

    // Persist the change
    m_db->WriteTx(it->second);

    // Notify about balance change
    NotifyBalanceChanged();

    return true;
}

bool WalletManager::IsAbandoned(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_transactions.find(txid);
    if (it == m_transactions.end()) {
        return false;
    }
    return it->second.abandoned;
}

bool WalletManager::SetTransactionLabel(const uint256& txid, const std::string& label)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Verify transaction exists in our wallet
    auto it = m_transactions.find(txid);
    if (it == m_transactions.end()) {
        return false;
    }

    // BIP 329: Store transaction labels separately from address labels
    // This allows labeling transactions independent of their addresses,
    // which is useful for transactions involving multiple addresses or
    // when the user wants to describe the transaction purpose.

    if (label.empty()) {
        // Empty label = remove the label
        m_tx_labels.erase(txid);
        if (m_db) {
            m_db->EraseTxLabel(txid);
        }
    } else {
        // Store the label in memory cache
        m_tx_labels[txid] = label;

        // Persist to database
        if (m_db) {
            auto err = m_db->WriteTxLabel(txid, label);
            if (err != WalletError::OK) {
                logging::GetLogger().Error(logging::Category::WALLET,
                    "walletmanager.cpp:SetTransactionLabel",
                    "Failed to persist transaction label for " + txid.GetHex());
                return false;
            }
        }
    }

    return true;
}

std::string WalletManager::GetTransactionLabel(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_tx_labels.find(txid);
    if (it != m_tx_labels.end()) {
        return it->second;
    }
    return "";
}

std::vector<CTransactionRef> WalletManager::GetTransactionsForRebroadcast() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<CTransactionRef> result;

    for (const auto& [txid, wtx] : m_transactions) {
        // Skip if no transaction data
        if (!wtx.tx) continue;

        // Skip confirmed transactions
        if (wtx.IsConfirmed()) continue;

        // Skip abandoned transactions
        if (wtx.abandoned) continue;

        // Only rebroadcast transactions we originated
        if (!wtx.fromMe) continue;

        // Skip coinbase transactions (cannot be rebroadcast)
        if (wtx.tx->IsCoinBase()) continue;

        result.push_back(wtx.tx);
    }

    return result;
}

// ============================================================================
// Key Export
// ============================================================================

std::vector<WalletManager::ExportedKey> WalletManager::DumpPrivateKeys()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<ExportedKey> result;

    // Iterate through all addresses and export their keys
    auto addresses = ListAddressesLocked();
    for (const auto& addrInfo : addresses) {
        if (!addrInfo.ismine) continue;

        auto keyId = GetKeyIdForAddress(addrInfo.address);
        if (keyId.IsNull()) continue;

        auto keyIt = m_keys.find(keyId);
        if (keyIt == m_keys.end()) continue;

        ExportedKey exported;
        exported.address = addrInfo.address;
        exported.label = addrInfo.label;

        // Convert private key to hex string
        const auto& key = keyIt->second;
        std::ostringstream oss;
        for (size_t i = 0; i < key.size(); ++i) {
            oss << std::hex << std::setfill('0') << std::setw(2)
                << static_cast<int>(key.data()[i]);
        }
        exported.privateKeyHex = oss.str();

        result.push_back(std::move(exported));
    }

    return result;
}

// ============================================================================
// Message Signing
// ============================================================================

WalletError WalletManager::SignMessage(const std::string& address,
                                        const std::string& message,
                                        std::string& signature)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto keyId = GetKeyIdForAddress(address);
    if (keyId.IsNull()) {
        return WalletError::KEY_NOT_FOUND;
    }

    auto keyIt = m_keys.find(keyId);
    if (keyIt == m_keys.end()) {
        return WalletError::KEY_NOT_FOUND;
    }

    // Create message hash: SHA3-256("INTcoin Signed Message:\n" + message)
    std::string prefix = "INTcoin Signed Message:\n";
    std::vector<uint8_t> data(prefix.begin(), prefix.end());
    data.insert(data.end(), message.begin(), message.end());

    auto hasher = crypto::CreateSHA3_256();
    auto hashBytes = hasher->Hash(crypto::ByteSpan(data.data(), data.size()));
    uint256 hash;
    std::copy_n(hashBytes.begin(), 32, hash.begin());

    // Sign
    std::vector<uint8_t> sig;
    if (!keyIt->second.Sign(hash, sig)) {
        return WalletError::SIGNING_FAILED;
    }

    // Base64 encode
    signature = util::EncodeBase64(sig);

    return WalletError::OK;
}

bool WalletManager::VerifyMessage(const std::string& address,
                                   const std::string& signature,
                                   const std::string& message)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Decode signature
    auto sigOpt = util::DecodeBase64(signature);
    if (!sigOpt) return false;

    // Get public key for address
    auto keyId = GetKeyIdForAddress(address);
    if (keyId.IsNull()) return false;

    auto pkIt = m_pubkeys.find(keyId);
    if (pkIt == m_pubkeys.end()) return false;

    // Create message hash
    std::string prefix = "INTcoin Signed Message:\n";
    std::vector<uint8_t> data(prefix.begin(), prefix.end());
    data.insert(data.end(), message.begin(), message.end());

    auto hasher = crypto::CreateSHA3_256();
    auto hashBytes = hasher->Hash(crypto::ByteSpan(data.data(), data.size()));
    uint256 hash;
    std::copy_n(hashBytes.begin(), 32, hash.begin());

    // Verify
    return pkIt->second.Verify(hash, *sigOpt);
}

// ============================================================================
// SigningProvider Implementation
// ============================================================================

std::optional<CKey> WalletManager::GetKey(const CKeyID& keyId) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_keys.find(keyId);
    if (it == m_keys.end()) {
        return std::nullopt;
    }

    // Create a copy of the key
    CKey keyCopy;
    keyCopy.Set(it->second.data(), it->second.size(),
                it->second.GetPubKey().data(), it->second.GetPubKey().size());
    return keyCopy;
}

std::optional<CPubKey> WalletManager::GetPubKey(const CKeyID& keyId) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_pubkeys.find(keyId);
    if (it == m_pubkeys.end()) {
        return std::nullopt;
    }

    return it->second;
}

bool WalletManager::HaveKey(const CTxDestination& dest) const
{
    return IsMine(dest);
}

// ============================================================================
// Chain State Updates
// ============================================================================

void WalletManager::BlockConnected(const CBlock& block, int height)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    uint256 blockHash = block.GetHash();
    m_bestBlockHeight = height;
    m_bestBlockHash = blockHash;

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("BlockConnected height=%d txs=%zu pubkeys=%zu open=%d",
            height, block.vtx.size(), m_pubkeys.size(), m_open));

    // Scan all transactions in the block for wallet activity
    int txIndex = 0;
    for (const auto& tx : block.vtx) {
        bool isRelevant = false;

        // Check if any output belongs to us
        for (size_t oi = 0; oi < tx->vout.size(); ++oi) {
            bool mine = IsMineOutput(tx->vout[oi]);
            if (oi == 0) {
                LOG_INFO(logging::Category::WALLET,
                    logging::FormatLogMessage("  tx %s out[0] scriptLen=%zu isMine=%d",
                        tx->GetHash().ToString().substr(0, 16).c_str(),
                        tx->vout[oi].scriptPubKey.size(), mine));
            }
            if (mine) {
                isRelevant = true;
                break;
            }
        }

        // Check if any input spends our coins
        if (!isRelevant && !tx->IsCoinBase()) {
            for (const auto& in : tx->vin) {
                auto coinOpt = m_utxos.GetCoin(in.prevout);
                if (coinOpt && IsMineOutput(coinOpt->txout)) {
                    isRelevant = true;
                    break;
                }
            }
        }

        // If this transaction is relevant, add it to the wallet
        if (isRelevant) {
            uint256 txid = tx->GetHash();

            // Skip if already processed
            if (m_transactions.find(txid) == m_transactions.end()) {
                WalletTx wtx;
                wtx.tx = tx;
                wtx.blockHash = blockHash;
                wtx.blockHeight = height;
                wtx.blockIndex = txIndex;
                wtx.timeReceived = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();

                // Calculate credit (outputs to us)
                for (const auto& out : tx->vout) {
                    if (IsMineOutput(out)) {
                        wtx.credit += out.nValue;
                    }
                }

                // Calculate debit (inputs from our UTXOs)
                for (const auto& in : tx->vin) {
                    auto coinOpt = m_utxos.GetCoin(in.prevout);
                    if (coinOpt && IsMineOutput(coinOpt->txout)) {
                        wtx.debit += coinOpt->GetValue();
                        wtx.fromMe = true;
                    }
                }

                // Calculate fee if we sent
                if (wtx.fromMe && !tx->IsCoinBase()) {
                    CAmount totalOut = 0;
                    for (const auto& out : tx->vout) {
                        totalOut += out.nValue;
                    }
                    wtx.fee = wtx.debit - totalOut;
                }

                m_transactions[txid] = wtx;
                if (m_db) {
                    m_db->WriteTx(wtx);
                }

                // Update UTXOs - add new coins from outputs
                for (uint32_t i = 0; i < tx->vout.size(); ++i) {
                    if (IsMineOutput(tx->vout[i])) {
                        COutPoint outpoint(txid, i);
                        m_utxos.AddCoin(Coin(outpoint, tx->vout[i], height, tx->IsCoinBase()));
                    }
                }

                // Mark spent coins
                for (const auto& in : tx->vin) {
                    auto coinOpt = m_utxos.GetCoin(in.prevout);
                    if (coinOpt && IsMineOutput(coinOpt->txout)) {
                        m_utxos.SpendCoin(in.prevout);
                    }
                }
            }
        }

        txIndex++;
    }

    if (m_db && m_db->IsOpen()) {
        m_db->WriteBestBlock(blockHash, height);
    }

    NotifyBalanceChanged();
}

size_t WalletManager::RescanBlockchain(GetBlockCallback getBlock, int startHeight, int endHeight)
{
    if (!getBlock) {
        return 0;
    }

    size_t txCount = 0;
    int height = startHeight;

    while (endHeight < 0 || height <= endHeight) {
        CBlock block;
        if (!getBlock(height, block)) {
            // No more blocks or invalid height
            break;
        }

        // Use BlockConnected to process each block
        BlockConnected(block, height);

        height++;
    }

    // Count total transactions after rescan
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        txCount = m_transactions.size();
    }

    return txCount;
}

void WalletManager::BlockDisconnected(int height, const uint256& hash)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    (void)hash;

    // Revert transactions in disconnected block
    for (auto& [txid, wtx] : m_transactions) {
        if (wtx.blockHeight == height) {
            wtx.blockHeight = -1;
            wtx.blockHash = uint256();
            wtx.blockIndex = -1;
            m_db->WriteTx(wtx);
        }
    }

    if (height > 0) {
        m_bestBlockHeight = height - 1;
    }

    NotifyBalanceChanged();
}

void WalletManager::TransactionAddedToMempool(const CTransactionRef& tx)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if any outputs are ours
    bool relevant = false;
    for (const auto& out : tx->vout) {
        if (IsMineOutput(out)) {
            relevant = true;
            break;
        }
    }

    // Check if any inputs spend ours
    for (const auto& in : tx->vin) {
        if (m_utxos.HaveCoin(in.prevout)) {
            relevant = true;
            break;
        }
    }

    if (relevant) {
        AddTransactionLocked(tx, uint256(), -1, -1);
    }
}

void WalletManager::TransactionRemovedFromMempool(const uint256& txid)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    (void)txid;
    // Could mark as abandoned, but we'll keep it for now
}

// ============================================================================
// Callbacks
// ============================================================================

void WalletManager::SetBalanceChangedCallback(BalanceChangedCallback cb)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_balanceCallback = std::move(cb);
}

void WalletManager::SetTransactionCallback(TransactionCallback cb)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_txCallback = std::move(cb);
}

// ============================================================================
// Utility
// ============================================================================

std::optional<CTxDestination> WalletManager::ParseAddress(const std::string& address)
{
    uint160 hash;
    bool isPubkeyHash;

    if (!DecodeHash160(address, hash, isPubkeyHash)) {
        return std::nullopt;
    }

    if (isPubkeyHash) {
        return CKeyID(hash);
    } else {
        return CScriptID(hash);
    }
}

std::string WalletManager::EncodeAddress(const CTxDestination& dest, net::ChainType network)
{
    const auto& params = net::GetChainParams(network);
    const std::string keyHrp = params.bech32_hrp + "1q";
    const std::string scriptHrp = params.bech32_hrp + "1s";

    if (std::holds_alternative<CKeyID>(dest)) {
        const auto& keyId = std::get<CKeyID>(dest);
        return EncodeHash160(keyId, keyHrp);
    }
    if (std::holds_alternative<CScriptID>(dest)) {
        const auto& scriptId = std::get<CScriptID>(dest);
        return EncodeHash160(scriptId, scriptHrp);
    }
    return "";
}

// ============================================================================
// Internal Helpers
// ============================================================================

WalletError WalletManager::InitializeFromSeed(std::span<const uint8_t> seed)
{
    if (!m_hdMaster->SetSeed(seed)) {
        return WalletError::INVALID_KEY;
    }
    return WalletError::OK;
}

std::string WalletManager::DeriveAddress(uint32_t account, uint32_t change, uint32_t index)
{
    HDPath path = HDPath::BIP44(account, change, index);

    CKey key;
    if (!m_hdMaster->DeriveKey(path, key)) {
        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("DeriveAddress: DeriveKey FAILED for index %u", index));
        return "";
    }

    CPubKey pubkey = key.GetPubKey();
    CKeyID keyId(pubkey.GetID());

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("DeriveAddress: index=%u keyId=%s pubkeys_before=%zu",
            index, keyId.ToString().substr(0, 16).c_str(), m_pubkeys.size()));

    // Store key
    m_keys[keyId] = std::move(key);
    m_pubkeys[keyId] = pubkey;

    // Persist
    std::vector<uint8_t> keyData(m_keys[keyId].begin(), m_keys[keyId].end());
    m_db->WriteKey(keyId, keyData, pubkey);

    HDKeyMetadata meta;
    meta.path = path;
    uint32_t fingerprint = GetKeyFingerprint(m_hdMaster->GetSeed().data() ? pubkey : CPubKey());
    meta.masterFingerprint.SetNull();
    std::memcpy(meta.masterFingerprint.begin(), &fingerprint, sizeof(fingerprint));
    m_db->WriteKeyMetadata(keyId, meta);

    // Generate address
    CTxDestination dest = keyId;
    std::string address = EncodeAddress(dest, m_network);

    m_addressToKeyId[address] = keyId;
    m_keyIdToAddress[keyId] = address;

    return address;
}

CKeyID WalletManager::GetKeyIdForAddress(const std::string& address) const
{
    auto it = m_addressToKeyId.find(address);
    if (it != m_addressToKeyId.end()) {
        return it->second;
    }
    return CKeyID();
}

void WalletManager::LoadKeysFromDB()
{
    auto keyIds = m_db->GetKeys();

    for (const auto& keyId : keyIds) {
        std::vector<uint8_t> keyData;
        if (m_db->ReadKey(keyId, keyData) != WalletError::OK) {
            continue;
        }

        CPubKey pubkey;
        if (m_db->ReadPubKey(keyId, pubkey) != WalletError::OK) {
            continue;
        }

        CKey key;
        if (!key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size())) {
            continue;
        }

        m_keys[keyId] = std::move(key);
        m_pubkeys[keyId] = pubkey;

        CTxDestination dest = keyId;
        std::string address = EncodeAddress(dest, m_network);
        m_addressToKeyId[address] = keyId;
        m_keyIdToAddress[keyId] = address;
    }
}

void WalletManager::LoadTransactionsFromDB()
{
    auto txIds = m_db->GetTxIds();

    for (const auto& txid : txIds) {
        WalletTx wtx;
        if (m_db->ReadTx(txid, wtx) == WalletError::OK) {
            m_transactions[txid] = std::move(wtx);
        }
    }

    // Rebuild UTXOs from transactions
    for (const auto& [txid, wtx] : m_transactions) {
        if (!wtx.tx) continue;

        for (uint32_t i = 0; i < wtx.tx->vout.size(); ++i) {
            if (IsMineOutput(wtx.tx->vout[i])) {
                COutPoint outpoint(txid, i);
                m_utxos.AddCoin(Coin(outpoint, wtx.tx->vout[i],
                                     wtx.blockHeight, wtx.tx->IsCoinBase()));
            }
        }
    }

    // Remove spent outputs
    for (const auto& [txid, wtx] : m_transactions) {
        if (!wtx.tx) continue;
        for (const auto& in : wtx.tx->vin) {
            m_utxos.SpendCoin(in.prevout);
        }
    }

    // Load transaction labels (BIP 329)
    m_tx_labels = m_db->GetTxLabels();
}

void WalletManager::NotifyBalanceChanged()
{
    if (m_balanceCallback && m_bestBlockHeight >= 0) {
        auto balance = GetBalance(m_bestBlockHeight, 1);
        m_balanceCallback(balance);
    }
}

bool WalletManager::IsMineOutput(const CTxOut& txout) const
{
    CScript script(txout.scriptPubKey.begin(), txout.scriptPubKey.end());
    CTxDestination dest;
    if (!ExtractDestination(script, dest)) {
        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("IsMineOutput: ExtractDestination failed scriptLen=%zu", txout.scriptPubKey.size()));
        return false;
    }

    if (auto* keyId = std::get_if<CKeyID>(&dest)) {
        bool found = m_pubkeys.find(*keyId) != m_pubkeys.end();
        if (!found) {
            LOG_INFO(logging::Category::WALLET,
                logging::FormatLogMessage("IsMineOutput: keyId %s NOT in m_pubkeys (size=%zu)",
                    keyId->ToString().substr(0, 16).c_str(), m_pubkeys.size()));
            // Log what keys we DO have
            for (const auto& [kid, _] : m_pubkeys) {
                LOG_INFO(logging::Category::WALLET,
                    logging::FormatLogMessage("  have key: %s", kid.ToString().substr(0, 16).c_str()));
            }
        }
        return found;
    }

    return false;
}

std::optional<CExtPubKey> WalletManager::DeriveExtPubKey(const HDPath& path)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open || !m_hdMaster || !m_hdMaster->IsValid()) {
        return std::nullopt;
    }

    if (m_state == WalletState::LOCKED) {
        return std::nullopt;  // Need unlocked wallet to derive keys
    }

    // Get seed from HDMasterKey (already decrypted in memory)
    auto seedSpan = m_hdMaster->GetSeed();
    if (seedSpan.empty()) {
        return std::nullopt;
    }

    // Create master extended key from seed
    CExtKey masterExtKey;
    if (!masterExtKey.SetMaster(seedSpan)) {
        return std::nullopt;
    }

    // Derive at the requested path
    CExtKey derivedExtKey;
    if (!masterExtKey.DerivePath(derivedExtKey, path)) {
        return std::nullopt;
    }

    // Return the extended public key
    return derivedExtKey.GetExtPubKey();
}

std::string WalletManager::GetMasterFingerprint()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open || !m_hdMaster || !m_hdMaster->IsValid()) {
        return "";
    }

    // Get the master public key by deriving an empty path
    // First derive key at m/0 to get a pubkey for fingerprint calculation
    HDPath masterPath;  // Empty path = master
    CKey masterKey;
    if (!m_hdMaster->DeriveKey(masterPath, masterKey)) {
        // Try with first receiving address path
        auto addresses = ListAddresses("receive");
        if (addresses.empty()) {
            return "";
        }
        auto info = GetAddressInfo(addresses[0].address);
        if (!info || !info->ismine) {
            return "";
        }
        auto keyOpt = GetPubKey(CKeyID(uint160()));
        if (!keyOpt) {
            return "";
        }
        uint32_t fp = GetKeyFingerprint(*keyOpt);
        char fpBuf[9];
        std::snprintf(fpBuf, sizeof(fpBuf), "%08x", fp);
        return fpBuf;
    }

    CPubKey pubkey = masterKey.GetPubKey();
    uint32_t fingerprint = GetKeyFingerprint(pubkey);

    char fpBuf[9];
    std::snprintf(fpBuf, sizeof(fpBuf), "%08x", fingerprint);
    return fpBuf;
}

} // namespace wallet
