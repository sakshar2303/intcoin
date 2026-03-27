// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/walletdb.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <cstring>

namespace wallet {

// SECURITY FIX: Maximum label size to prevent DoS via large strings
static constexpr size_t MAX_LABEL_SIZE = 512;

// ============================================================================
// Key Construction Helpers
// ============================================================================

std::vector<uint8_t> WalletDB::MakeKey(const char* prefix, const uint160& id) {
    size_t prefixLen = std::strlen(prefix);
    std::vector<uint8_t> key(prefixLen + 20);
    std::memcpy(key.data(), prefix, prefixLen);
    std::memcpy(key.data() + prefixLen, id.begin(), 20);
    return key;
}

std::vector<uint8_t> WalletDB::MakeKey(const char* prefix, const uint256& id) {
    size_t prefixLen = std::strlen(prefix);
    std::vector<uint8_t> key(prefixLen + 32);
    std::memcpy(key.data(), prefix, prefixLen);
    std::memcpy(key.data() + prefixLen, id.begin(), 32);
    return key;
}

std::vector<uint8_t> WalletDB::MakeKey(const char* prefix, const std::string& suffix) {
    size_t prefixLen = std::strlen(prefix);
    std::vector<uint8_t> key(prefixLen + suffix.size());
    std::memcpy(key.data(), prefix, prefixLen);
    std::memcpy(key.data() + prefixLen, suffix.data(), suffix.size());
    return key;
}

std::vector<uint8_t> WalletDB::MakeKey(const char* prefix) {
    size_t prefixLen = std::strlen(prefix);
    std::vector<uint8_t> key(prefixLen);
    std::memcpy(key.data(), prefix, prefixLen);
    return key;
}

// ============================================================================
// WalletDB Implementation
// ============================================================================

WalletDB::WalletDB() = default;
WalletDB::~WalletDB() {
    Close();
}

WalletError WalletDB::Open(const std::string& path) {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
        "Opening wallet database: path=" + path);

    m_path = path;

    // Try LevelDB first, fall back to memory database
#ifdef USE_LEVELDB
    m_db = storage::CreateDatabase("leveldb");
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
        "Using LevelDB backend");
#else
    m_db = storage::CreateDatabase("memory");
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
        "Using memory database backend (LevelDB not available)");
#endif

    storage::DBOptions options;
    options.create_if_missing = true;

    auto err = m_db->Open(path, options);
    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
            "Failed to open database: error=" + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    // Check/write version
    int version = ReadVersion();
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
        "Database version: " + std::to_string(version) +
        " min=" + std::to_string(WALLET_DB_MIN_VERSION) +
        " current=" + std::to_string(WALLET_DB_VERSION));

    if (version == 0) {
        // New wallet - write version
        WriteVersion(WALLET_DB_VERSION);
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
            "New wallet created, version set to " + std::to_string(WALLET_DB_VERSION));
    } else if (version < WALLET_DB_MIN_VERSION) {
        // Too old to read
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
            "Database version too old: " + std::to_string(version) +
            " < " + std::to_string(WALLET_DB_MIN_VERSION));
        Close();
        return WalletError::DATABASE_ERROR;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::Open",
        "Wallet database opened successfully");
    return WalletError::OK;
}

void WalletDB::Close() {
    if (m_db) {
        m_db->Close();
        m_db.reset();
    }
}

bool WalletDB::IsOpen() const {
    return m_db && m_db->IsOpen();
}

// ============================================================================
// Key Management
// ============================================================================

WalletError WalletDB::WriteKey(const CKeyID& keyID, const std::vector<uint8_t>& key,
                                const CPubKey& pubkey) {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteKey",
        "Writing key to database: key_size=" + std::to_string(key.size()));

    if (!IsOpen()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteKey",
            "Database not open");
        return WalletError::DATABASE_ERROR;
    }

    // SECURITY FIX: Validate that keys should be encrypted when wallet password is set
    // Check if wallet has a master key (meaning encryption is enabled)
    std::vector<uint8_t> masterKey;
    auto masterKeyResult = ReadMasterKey(0, masterKey);
    if (masterKeyResult == WalletError::OK && !masterKey.empty()) {
        // Wallet has encryption enabled - unencrypted keys should not be written
        // This is a critical security violation
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteKey",
            "Rejected: wallet has encryption enabled but unencrypted key provided");
        return WalletError::ENCRYPTION_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::KEY, keyID);
    auto err = m_db->Put(dbKey, key);
    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteKey",
            "Database put failed: error=" + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteKey",
        "Key written successfully, writing public key");

    // Also write the public key
    return WritePubKey(keyID, pubkey);
}

WalletError WalletDB::WriteCryptedKey(const CKeyID& keyID,
                                       const std::vector<uint8_t>& cryptedKey,
                                       const CPubKey& pubkey) {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteCryptedKey",
        "Writing encrypted key: crypted_size=" + std::to_string(cryptedKey.size()));

    if (!IsOpen()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteCryptedKey",
            "Database not open");
        return WalletError::DATABASE_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::CKEY, keyID);
    auto err = m_db->Put(dbKey, cryptedKey);
    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteCryptedKey",
            "Database put failed: error=" + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteCryptedKey",
        "Encrypted key written, writing public key");

    return WritePubKey(keyID, pubkey);
}

WalletError WalletDB::ReadKey(const CKeyID& keyID, std::vector<uint8_t>& key) const {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadKey",
        "Reading key from database");

    if (!IsOpen()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadKey",
            "Database not open");
        return WalletError::DATABASE_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::KEY, keyID);
    auto err = m_db->Get(dbKey, key);
    if (err == storage::DBError::NOT_FOUND) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadKey",
            "Key not found in database");
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadKey",
            "Database read error: " + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadKey",
        "Key read successfully: size=" + std::to_string(key.size()));

    return WalletError::OK;
}

WalletError WalletDB::ReadCryptedKey(const CKeyID& keyID, std::vector<uint8_t>& cryptedKey) const {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadCryptedKey",
        "Reading encrypted key");

    if (!IsOpen()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadCryptedKey",
            "Database not open");
        return WalletError::DATABASE_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::CKEY, keyID);
    auto err = m_db->Get(dbKey, cryptedKey);
    if (err == storage::DBError::NOT_FOUND) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadCryptedKey",
            "Encrypted key not found");
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadCryptedKey",
            "Database read error: " + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadCryptedKey",
        "Encrypted key read: size=" + std::to_string(cryptedKey.size()));

    return WalletError::OK;
}

WalletError WalletDB::WritePubKey(const CKeyID& keyID, const CPubKey& pubkey) {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WritePubKey",
        "Writing public key: size=" + std::to_string(pubkey.size()));

    if (!IsOpen()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WritePubKey",
            "Database not open");
        return WalletError::DATABASE_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::PUBKEY, keyID);
    std::vector<uint8_t> value(pubkey.begin(), pubkey.end());
    auto err = m_db->Put(dbKey, value);

    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WritePubKey",
            "Database put failed: error=" + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WritePubKey",
        "Public key written successfully");
    return WalletError::OK;
}

WalletError WalletDB::ReadPubKey(const CKeyID& keyID, CPubKey& pubkey) const {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadPubKey",
        "Reading public key");

    if (!IsOpen()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadPubKey",
            "Database not open");
        return WalletError::DATABASE_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::PUBKEY, keyID);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);
    if (err == storage::DBError::NOT_FOUND) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadPubKey",
            "Public key not found");
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadPubKey",
            "Database read error: " + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    pubkey = CPubKey(value);
    if (!pubkey.IsValid()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadPubKey",
            "Public key invalid: size=" + std::to_string(value.size()));
        return WalletError::INVALID_KEY;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::ReadPubKey",
        "Public key read successfully: size=" + std::to_string(pubkey.size()));
    return WalletError::OK;
}

bool WalletDB::HaveKey(const CKeyID& keyID) const {
    if (!IsOpen()) return false;

    auto dbKey = MakeKey(DBKeys::KEY, keyID);
    if (m_db->Exists(dbKey)) return true;

    dbKey = MakeKey(DBKeys::CKEY, keyID);
    return m_db->Exists(dbKey);
}

std::vector<CKeyID> WalletDB::GetKeys() const {
    std::vector<CKeyID> result;
    if (!IsOpen()) return result;

    auto iter = m_db->NewIterator();
    auto prefix = MakeKey(DBKeys::PUBKEY);

    for (iter->Seek(prefix); iter->Valid(); iter->Next()) {
        auto key = iter->Key();
        if (key.size() < prefix.size()) break;
        if (std::memcmp(key.data(), prefix.data(), prefix.size()) != 0) break;

        if (key.size() == prefix.size() + 20) {
            CKeyID keyID;
            std::memcpy(keyID.begin(), key.data() + prefix.size(), 20);
            result.push_back(keyID);
        }
    }

    return result;
}

// ============================================================================
// Key Metadata
// ============================================================================

WalletError WalletDB::WriteKeyMetadata(const CKeyID& keyID, const HDKeyMetadata& meta) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    // Serialize metadata using DataStream
    DataStream ss;
    std::string pathStr = meta.path.ToString();
    ss << pathStr;
    ss << meta.masterFingerprint;

    std::vector<uint8_t> value(ss.begin(), ss.end());
    auto dbKey = MakeKey(DBKeys::KEYMETA, keyID);
    auto err = m_db->Put(dbKey, value);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadKeyMetadata(const CKeyID& keyID, HDKeyMetadata& meta) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::KEYMETA, keyID);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    // Deserialize metadata
    DataStream ss(value);
    std::string pathStr;
    ss >> pathStr;
    ss >> meta.masterFingerprint;

    auto pathOpt = HDPath::Parse(pathStr);
    if (pathOpt) {
        meta.path = *pathOpt;
    }

    return WalletError::OK;
}

// ============================================================================
// HD Wallet
// ============================================================================

WalletError WalletDB::WriteHDMasterSeed(const std::vector<uint8_t>& encryptedSeed) {
    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteHDMasterSeed",
        "Writing HD master seed: size=" + std::to_string(encryptedSeed.size()));

    if (!IsOpen()) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteHDMasterSeed",
            "Database not open");
        return WalletError::DATABASE_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::HDMASTER);
    auto err = m_db->Put(dbKey, encryptedSeed);

    if (err != storage::DBError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteHDMasterSeed",
            "Database put failed: error=" + std::to_string(static_cast<int>(err)));
        return WalletError::DATABASE_ERROR;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "walletdb.cpp:WalletDB::WriteHDMasterSeed",
        "HD master seed written successfully");
    return WalletError::OK;
}

WalletError WalletDB::ReadHDMasterSeed(std::vector<uint8_t>& encryptedSeed) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::HDMASTER);
    auto err = m_db->Get(dbKey, encryptedSeed);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::WriteHDPathIndex(uint32_t account, uint32_t change, uint32_t nextIndex) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    // Key format: hdpath<account><change>
    DataStream keyStream;
    keyStream << account;
    keyStream << change;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::HDPATH);
    key.reserve(prefixLen + keyStream.size());
    key.insert(key.end(), DBKeys::HDPATH, DBKeys::HDPATH + prefixLen);
    key.insert(key.end(), keyStream.begin(), keyStream.end());

    // Value is the next index
    DataStream valueStream;
    valueStream << nextIndex;
    std::vector<uint8_t> value(valueStream.begin(), valueStream.end());

    auto err = m_db->Put(key, value);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadHDPathIndex(uint32_t account, uint32_t change, uint32_t& nextIndex) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    DataStream keyStream;
    keyStream << account;
    keyStream << change;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::HDPATH);
    key.reserve(prefixLen + keyStream.size());
    key.insert(key.end(), DBKeys::HDPATH, DBKeys::HDPATH + prefixLen);
    key.insert(key.end(), keyStream.begin(), keyStream.end());

    std::vector<uint8_t> value;
    auto err = m_db->Get(key, value);
    if (err == storage::DBError::NOT_FOUND) {
        nextIndex = 0;
        return WalletError::OK;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    DataStream ss(value);
    ss >> nextIndex;

    return WalletError::OK;
}

// ============================================================================
// Address Book
// ============================================================================

// Helper to serialize CTxDestination
static std::vector<uint8_t> SerializeDestination(const CTxDestination& dest) {
    DataStream ss;

    if (auto* keyID = std::get_if<CKeyID>(&dest)) {
        ss << uint8_t(1);
        ss.write(reinterpret_cast<const char*>(keyID->begin()), 20);
    } else if (auto* scriptID = std::get_if<CScriptID>(&dest)) {
        ss << uint8_t(2);
        ss.write(reinterpret_cast<const char*>(scriptID->begin()), 20);
    } else {
        ss << uint8_t(0);
    }

    return std::vector<uint8_t>(ss.begin(), ss.end());
}

// Helper to deserialize CTxDestination from bytes
static bool DeserializeDestination(const uint8_t* data, size_t len, CTxDestination& dest) {
    if (len < 1) return false;

    uint8_t type = data[0];
    if (type == 1 && len >= 21) {
        // CKeyID
        CKeyID keyID;
        std::memcpy(keyID.begin(), data + 1, 20);
        dest = keyID;
        return true;
    } else if (type == 2 && len >= 21) {
        // CScriptID
        CScriptID scriptID;
        std::memcpy(scriptID.begin(), data + 1, 20);
        dest = scriptID;
        return true;
    }
    return false;
}

WalletError WalletDB::WriteAddressLabel(const CTxDestination& dest, const std::string& label) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    // SECURITY FIX: Sanitize label string to prevent DoS via large strings
    std::string sanitizedLabel = label;
    if (sanitizedLabel.size() > MAX_LABEL_SIZE) {
        sanitizedLabel.resize(MAX_LABEL_SIZE);
    }

    auto destBytes = SerializeDestination(dest);
    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::NAME);
    key.reserve(prefixLen + destBytes.size());
    key.insert(key.end(), DBKeys::NAME, DBKeys::NAME + prefixLen);
    key.insert(key.end(), destBytes.begin(), destBytes.end());

    std::vector<uint8_t> value(sanitizedLabel.begin(), sanitizedLabel.end());
    auto err = m_db->Put(key, value);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::WriteAddressPurpose(const CTxDestination& dest, const std::string& purpose) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    // SECURITY FIX: Sanitize purpose string to prevent DoS via large strings
    std::string sanitizedPurpose = purpose;
    if (sanitizedPurpose.size() > MAX_LABEL_SIZE) {
        sanitizedPurpose.resize(MAX_LABEL_SIZE);
    }

    auto destBytes = SerializeDestination(dest);
    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::PURPOSE);
    key.reserve(prefixLen + destBytes.size());
    key.insert(key.end(), DBKeys::PURPOSE, DBKeys::PURPOSE + prefixLen);
    key.insert(key.end(), destBytes.begin(), destBytes.end());

    std::vector<uint8_t> value(sanitizedPurpose.begin(), sanitizedPurpose.end());
    auto err = m_db->Put(key, value);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::EraseAddress(const CTxDestination& dest) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto destBytes = SerializeDestination(dest);

    // Delete label
    std::vector<uint8_t> nameKey;
    size_t namePrefixLen = std::strlen(DBKeys::NAME);
    nameKey.insert(nameKey.end(), DBKeys::NAME, DBKeys::NAME + namePrefixLen);
    nameKey.insert(nameKey.end(), destBytes.begin(), destBytes.end());
    m_db->Delete(nameKey);

    // Delete purpose
    std::vector<uint8_t> purposeKey;
    size_t purposePrefixLen = std::strlen(DBKeys::PURPOSE);
    purposeKey.insert(purposeKey.end(), DBKeys::PURPOSE, DBKeys::PURPOSE + purposePrefixLen);
    purposeKey.insert(purposeKey.end(), destBytes.begin(), destBytes.end());
    m_db->Delete(purposeKey);

    return WalletError::OK;
}

std::vector<AddressBookEntry> WalletDB::GetAddressBook() const {
    std::vector<AddressBookEntry> result;
    if (!IsOpen()) return result;

    // Scan all entries with NAME prefix
    auto iter = m_db->NewIterator();
    size_t namePrefixLen = std::strlen(DBKeys::NAME);
    std::vector<uint8_t> namePrefix(DBKeys::NAME, DBKeys::NAME + namePrefixLen);

    iter->Seek(namePrefix);
    while (iter->Valid()) {
        auto key = iter->Key();

        // Check if key still has NAME prefix
        if (key.size() < namePrefixLen ||
            std::memcmp(key.data(), DBKeys::NAME, namePrefixLen) != 0) {
            break;
        }

        // Extract destination bytes from key (after prefix)
        const uint8_t* destData = key.data() + namePrefixLen;
        size_t destLen = key.size() - namePrefixLen;

        CTxDestination dest;
        if (!DeserializeDestination(destData, destLen, dest)) {
            iter->Next();
            continue;
        }

        // Get label from value
        auto value = iter->Value();
        std::string label(value.begin(), value.end());

        // Look up purpose
        std::string purpose;
        size_t purposePrefixLen = std::strlen(DBKeys::PURPOSE);
        std::vector<uint8_t> purposeKey;
        purposeKey.reserve(purposePrefixLen + destLen);
        purposeKey.insert(purposeKey.end(), DBKeys::PURPOSE, DBKeys::PURPOSE + purposePrefixLen);
        purposeKey.insert(purposeKey.end(), destData, destData + destLen);

        std::vector<uint8_t> purposeValue;
        if (m_db->Get(purposeKey, purposeValue) == storage::DBError::OK) {
            purpose = std::string(purposeValue.begin(), purposeValue.end());
        }

        // Add entry
        AddressBookEntry entry;
        entry.dest = dest;
        entry.label = label;
        entry.purpose = purpose;
        result.push_back(entry);

        iter->Next();
    }

    return result;
}

// ============================================================================
// Transactions
// ============================================================================

WalletError WalletDB::WriteTx(const WalletTx& wtx) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::TX, wtx.tx->GetHash());

    DataStream ss;
    wtx.Serialize(ss);
    std::vector<uint8_t> value(ss.begin(), ss.end());

    auto err = m_db->Put(dbKey, value);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadTx(const uint256& txid, WalletTx& wtx) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::TX, txid);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    DataStream ss(value);
    wtx.Unserialize(ss);

    return WalletError::OK;
}

WalletError WalletDB::EraseTx(const uint256& txid) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::TX, txid);
    auto err = m_db->Delete(dbKey);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

std::vector<uint256> WalletDB::GetTxIds() const {
    std::vector<uint256> result;
    if (!IsOpen()) return result;

    auto iter = m_db->NewIterator();
    auto prefix = MakeKey(DBKeys::TX);

    for (iter->Seek(prefix); iter->Valid(); iter->Next()) {
        auto key = iter->Key();
        if (key.size() < prefix.size()) break;
        if (std::memcmp(key.data(), prefix.data(), prefix.size()) != 0) break;

        if (key.size() == prefix.size() + 32) {
            uint256 txid;
            std::memcpy(txid.begin(), key.data() + prefix.size(), 32);
            result.push_back(txid);
        }
    }

    return result;
}

// ============================================================================
// Transaction Labels (BIP 329)
// ============================================================================

WalletError WalletDB::WriteTxLabel(const uint256& txid, const std::string& label) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    // Enforce maximum label size to prevent DoS
    if (label.size() > MAX_LABEL_SIZE) {
        return WalletError::INTERNAL_ERROR;
    }

    auto dbKey = MakeKey(DBKeys::TXLABEL, txid);
    std::vector<uint8_t> value(label.begin(), label.end());

    auto err = m_db->Put(dbKey, value);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadTxLabel(const uint256& txid, std::string& label) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::TXLABEL, txid);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);

    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    label.assign(value.begin(), value.end());
    return WalletError::OK;
}

WalletError WalletDB::EraseTxLabel(const uint256& txid) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::TXLABEL, txid);
    auto err = m_db->Delete(dbKey);

    // Treat NOT_FOUND as success (idempotent delete)
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::OK;
    }
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

std::map<uint256, std::string> WalletDB::GetTxLabels() const {
    std::map<uint256, std::string> result;
    if (!IsOpen()) return result;

    auto iter = m_db->NewIterator();
    auto prefix = MakeKey(DBKeys::TXLABEL);

    for (iter->Seek(prefix); iter->Valid(); iter->Next()) {
        auto key = iter->Key();
        if (key.size() < prefix.size()) break;
        if (std::memcmp(key.data(), prefix.data(), prefix.size()) != 0) break;

        // Key format: prefix + 32-byte txid
        if (key.size() == prefix.size() + 32) {
            uint256 txid;
            std::memcpy(txid.begin(), key.data() + prefix.size(), 32);

            auto value = iter->Value();
            std::string label(value.begin(), value.end());
            result[txid] = std::move(label);
        }
    }

    return result;
}

// ============================================================================
// Block Tracking
// ============================================================================

WalletError WalletDB::WriteBestBlock(const uint256& hash, int height) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::BESTBLOCK);

    DataStream ss;
    ss << hash;
    ss << height;
    std::vector<uint8_t> value(ss.begin(), ss.end());

    auto err = m_db->Put(dbKey, value);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadBestBlock(uint256& hash, int& height) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::BESTBLOCK);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);
    if (err == storage::DBError::NOT_FOUND) {
        hash = uint256();
        height = -1;
        return WalletError::OK;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    DataStream ss(value);
    ss >> hash;
    ss >> height;

    return WalletError::OK;
}

// ============================================================================
// Settings
// ============================================================================

WalletError WalletDB::WriteSetting(const std::string& key, const std::string& value) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::SETTING, key);
    std::vector<uint8_t> dbValue(value.begin(), value.end());
    auto err = m_db->Put(dbKey, dbValue);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadSetting(const std::string& key, std::string& value) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::SETTING, key);
    std::vector<uint8_t> dbValue;
    auto err = m_db->Get(dbKey, dbValue);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    value = std::string(dbValue.begin(), dbValue.end());
    return WalletError::OK;
}

WalletError WalletDB::WriteVersion(int version) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::VERSION);
    DataStream ss;
    ss << version;
    std::vector<uint8_t> value(ss.begin(), ss.end());

    auto err = m_db->Put(dbKey, value);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

int WalletDB::ReadVersion() const {
    if (!IsOpen()) return 0;

    auto dbKey = MakeKey(DBKeys::VERSION);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);
    if (err != storage::DBError::OK) {
        return 0;
    }

    DataStream ss(value);
    int version;
    ss >> version;

    return version;
}

// ============================================================================
// Encryption
// ============================================================================

WalletError WalletDB::WriteMasterKey(uint32_t id, const std::vector<uint8_t>& encryptedKey) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    DataStream idStream;
    idStream << id;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::MKEY);
    key.reserve(prefixLen + idStream.size());
    key.insert(key.end(), DBKeys::MKEY, DBKeys::MKEY + prefixLen);
    key.insert(key.end(), idStream.begin(), idStream.end());

    auto err = m_db->Put(key, encryptedKey);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadMasterKey(uint32_t id, std::vector<uint8_t>& encryptedKey) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    DataStream idStream;
    idStream << id;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::MKEY);
    key.reserve(prefixLen + idStream.size());
    key.insert(key.end(), DBKeys::MKEY, DBKeys::MKEY + prefixLen);
    key.insert(key.end(), idStream.begin(), idStream.end());

    auto err = m_db->Get(key, encryptedKey);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::WriteCryptoParams(const CryptoParams& params) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    DataStream ss;
    params.Serialize(ss);

    auto dbKey = MakeKey(DBKeys::CRYPTO);
    std::vector<uint8_t> value(ss.begin(), ss.end());
    auto err = m_db->Put(dbKey, value);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadCryptoParams(CryptoParams& params) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::CRYPTO);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);

    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    DataStream ss(value);
    params.Unserialize(ss);

    return WalletError::OK;
}

bool WalletDB::IsEncrypted() const {
    CryptoParams params;
    if (ReadCryptoParams(params) != WalletError::OK) {
        return false;
    }
    return params.IsSet();
}

// ============================================================================
// Descriptors
// ============================================================================

WalletError WalletDB::WriteDescriptor(uint32_t id, const std::string& desc) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    DataStream idStream;
    idStream << id;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::DESC);
    key.reserve(prefixLen + idStream.size());
    key.insert(key.end(), DBKeys::DESC, DBKeys::DESC + prefixLen);
    key.insert(key.end(), idStream.begin(), idStream.end());

    std::vector<uint8_t> value(desc.begin(), desc.end());
    auto err = m_db->Put(key, value);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadDescriptor(uint32_t id, std::string& desc) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    DataStream idStream;
    idStream << id;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::DESC);
    key.reserve(prefixLen + idStream.size());
    key.insert(key.end(), DBKeys::DESC, DBKeys::DESC + prefixLen);
    key.insert(key.end(), idStream.begin(), idStream.end());

    std::vector<uint8_t> value;
    auto err = m_db->Get(key, value);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    desc = std::string(value.begin(), value.end());
    return WalletError::OK;
}

WalletError WalletDB::EraseDescriptor(uint32_t id) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    DataStream idStream;
    idStream << id;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::DESC);
    key.reserve(prefixLen + idStream.size());
    key.insert(key.end(), DBKeys::DESC, DBKeys::DESC + prefixLen);
    key.insert(key.end(), idStream.begin(), idStream.end());

    auto err = m_db->Delete(key);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

std::map<uint32_t, std::string> WalletDB::GetDescriptors() const {
    std::map<uint32_t, std::string> result;
    if (!IsOpen()) return result;

    std::vector<uint8_t> prefix(DBKeys::DESC, DBKeys::DESC + std::strlen(DBKeys::DESC));

    auto it = m_db->NewIterator();
    it->Seek(prefix);

    while (it->Valid()) {
        auto key = it->Key();

        // Check if still in the desc prefix
        if (key.size() < prefix.size() ||
            !std::equal(prefix.begin(), prefix.end(), key.begin())) {
            break;
        }

        // Extract ID from key
        if (key.size() >= prefix.size() + sizeof(uint32_t)) {
            DataStream idStream;
            idStream.write(reinterpret_cast<const char*>(key.data() + prefix.size()),
                          key.size() - prefix.size());
            uint32_t id;
            idStream >> id;

            auto value = it->Value();
            result[id] = std::string(value.begin(), value.end());
        }

        it->Next();
    }

    return result;
}

uint32_t WalletDB::GetNextDescriptorId() const {
    auto descriptors = GetDescriptors();
    if (descriptors.empty()) {
        return 0;
    }
    return descriptors.rbegin()->first + 1;
}

// ============================================================================
// Payment Codes (IIP-47)
// ============================================================================

WalletError WalletDB::WritePaymentCode(const std::vector<uint8_t>& data) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::PAYCODE);
    auto err = m_db->Put(dbKey, data);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadPaymentCode(std::vector<uint8_t>& data) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::PAYCODE);
    auto err = m_db->Get(dbKey, data);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

bool WalletDB::HasPaymentCode() const {
    if (!IsOpen()) return false;

    auto dbKey = MakeKey(DBKeys::PAYCODE);
    return m_db->Exists(dbKey);
}

WalletError WalletDB::WriteNotification(const std::array<uint8_t, 4>& identifier,
                                         const std::vector<uint8_t>& data) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    // Key: notif + 4-byte identifier
    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::NOTIFICATION);
    key.reserve(prefixLen + 4);
    key.insert(key.end(), DBKeys::NOTIFICATION, DBKeys::NOTIFICATION + prefixLen);
    key.insert(key.end(), identifier.begin(), identifier.end());

    auto err = m_db->Put(key, data);
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadNotification(const std::array<uint8_t, 4>& identifier,
                                        std::vector<uint8_t>& data) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    std::vector<uint8_t> key;
    size_t prefixLen = std::strlen(DBKeys::NOTIFICATION);
    key.reserve(prefixLen + 4);
    key.insert(key.end(), DBKeys::NOTIFICATION, DBKeys::NOTIFICATION + prefixLen);
    key.insert(key.end(), identifier.begin(), identifier.end());

    auto err = m_db->Get(key, data);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

std::vector<std::array<uint8_t, 4>> WalletDB::GetNotificationIdentifiers() const {
    std::vector<std::array<uint8_t, 4>> result;
    if (!IsOpen()) return result;

    auto iter = m_db->NewIterator();
    size_t prefixLen = std::strlen(DBKeys::NOTIFICATION);
    std::vector<uint8_t> prefix(DBKeys::NOTIFICATION, DBKeys::NOTIFICATION + prefixLen);

    for (iter->Seek(prefix); iter->Valid(); iter->Next()) {
        auto key = iter->Key();
        if (key.size() < prefixLen) break;
        if (std::memcmp(key.data(), prefix.data(), prefixLen) != 0) break;

        if (key.size() == prefixLen + 4) {
            std::array<uint8_t, 4> identifier;
            std::memcpy(identifier.data(), key.data() + prefixLen, 4);
            result.push_back(identifier);
        }
    }

    return result;
}

WalletError WalletDB::WritePaymentCodeTx(const uint256& txid,
                                          const std::array<uint8_t, 4>& identifier) {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::PAYCODE_TX, txid);
    std::vector<uint8_t> value(identifier.begin(), identifier.end());
    auto err = m_db->Put(dbKey, value);

    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

WalletError WalletDB::ReadPaymentCodeTx(const uint256& txid,
                                         std::array<uint8_t, 4>& identifier) const {
    if (!IsOpen()) return WalletError::DATABASE_ERROR;

    auto dbKey = MakeKey(DBKeys::PAYCODE_TX, txid);
    std::vector<uint8_t> value;
    auto err = m_db->Get(dbKey, value);
    if (err == storage::DBError::NOT_FOUND) {
        return WalletError::KEY_NOT_FOUND;
    }
    if (err != storage::DBError::OK) {
        return WalletError::DATABASE_ERROR;
    }

    if (value.size() >= 4) {
        std::memcpy(identifier.data(), value.data(), 4);
        return WalletError::OK;
    }

    return WalletError::DATABASE_ERROR;
}

// ============================================================================
// Batch Operations
// ============================================================================

std::unique_ptr<storage::DBBatch> WalletDB::BeginBatch() {
    if (!IsOpen()) return nullptr;
    return m_db->NewBatch();
}

WalletError WalletDB::CommitBatch(std::unique_ptr<storage::DBBatch> batch) {
    if (!IsOpen() || !batch) return WalletError::DATABASE_ERROR;

    auto err = m_db->Write(*batch, true);  // Sync write
    return err == storage::DBError::OK ? WalletError::OK : WalletError::DATABASE_ERROR;
}

} // namespace wallet
