// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/wallet.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>
#include <util/logging.h>

#include <cstring>

namespace wallet {

// ============================================================================
// CKey Implementation
// ============================================================================

CKey::CKey() = default;

CKey::~CKey() {
    // SecureArray handles zeroing automatically
}

CKey::CKey(CKey&& other) noexcept
    : m_keydata(std::move(other.m_keydata)),
      m_pubkey(other.m_pubkey),
      m_valid(other.m_valid),
      m_hasPubkey(other.m_hasPubkey) {
    other.m_valid = false;
    other.m_hasPubkey = false;
    other.m_pubkey.fill(0);
}

CKey& CKey::operator=(CKey&& other) noexcept {
    if (this != &other) {
        m_keydata = std::move(other.m_keydata);
        m_pubkey = other.m_pubkey;
        m_valid = other.m_valid;
        m_hasPubkey = other.m_hasPubkey;
        other.m_valid = false;
        other.m_hasPubkey = false;
        other.m_pubkey.fill(0);
    }
    return *this;
}

bool CKey::MakeNewKey() {
    logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::MakeNewKey",
        "Generating new Dilithium5 key pair");

    auto& sig = crypto::GetSignatureScheme();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;

    auto genResult = sig.GenerateKeyPair(sk, pk);
    if (genResult != crypto::CryptoError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::MakeNewKey",
            "Key generation failed: crypto error=" + std::to_string(static_cast<int>(genResult)));
        return false;
    }

    if (sk.size() != SIZE || pk.size() != crypto::DILITHIUM5_PUBKEY_SIZE) {
        logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::MakeNewKey",
            "Key size mismatch: sk_size=" + std::to_string(sk.size()) +
            " expected=" + std::to_string(SIZE) +
            " pk_size=" + std::to_string(pk.size()) +
            " expected=" + std::to_string(crypto::DILITHIUM5_PUBKEY_SIZE));
        return false;
    }

    std::memcpy(m_keydata.data(), sk.data(), SIZE);
    std::memcpy(m_pubkey.data(), pk.data(), crypto::DILITHIUM5_PUBKEY_SIZE);
    m_valid = true;
    m_hasPubkey = true;

    // Clear temporary buffer
    crypto::SecureZero(sk.data(), sk.size());

    logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::MakeNewKey",
        "Key pair generated successfully");

    return true;
}

bool CKey::Set(const uint8_t* data, size_t len) {
    if (len != SIZE) {
        m_valid = false;
        return false;
    }

    std::memcpy(m_keydata.data(), data, SIZE);
    m_valid = true;
    m_hasPubkey = false;
    return true;
}

bool CKey::Set(const uint8_t* sk, size_t skLen, const uint8_t* pk, size_t pkLen) {
    logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::Set",
        "Setting key from data: sk_len=" + std::to_string(skLen) + " pk_len=" + std::to_string(pkLen));

    if (skLen != SIZE || pkLen != crypto::DILITHIUM5_PUBKEY_SIZE) {
        logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::Set",
            "Invalid key sizes: expected sk=" + std::to_string(SIZE) +
            " pk=" + std::to_string(crypto::DILITHIUM5_PUBKEY_SIZE));
        m_valid = false;
        m_hasPubkey = false;
        return false;
    }

    std::memcpy(m_keydata.data(), sk, SIZE);
    std::memcpy(m_pubkey.data(), pk, crypto::DILITHIUM5_PUBKEY_SIZE);
    m_valid = true;
    m_hasPubkey = true;

    logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::Set",
        "Key set successfully");
    return true;
}

bool CKey::Sign(const uint256& hash, std::vector<uint8_t>& sig) const {
    logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::Sign",
        "Signing hash: hash=" + hash.ToString().substr(0, 16) + "...");
    return SignData(crypto::ByteSpan{hash.begin(), hash.size()}, sig);
}

bool CKey::SignData(std::span<const uint8_t> data, std::vector<uint8_t>& sig) const {
    logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::SignData",
        "Signing data: size=" + std::to_string(data.size()) + " key_valid=" + (m_valid ? "true" : "false"));

    if (!m_valid) {
        logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::SignData",
            "Cannot sign: key is not valid");
        return false;
    }

    auto& scheme = crypto::GetSignatureScheme();
    crypto::SignatureBytes signature;

    crypto::ByteSpan sk{m_keydata.data(), SIZE};
    auto result = scheme.Sign(sk, data, signature);

    if (result != crypto::CryptoError::OK) {
        logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::SignData",
            "Signing failed: crypto error=" + std::to_string(static_cast<int>(result)));
        return false;
    }

    sig = std::move(signature);
    logging::GetLogger().Debug(logging::Category::WALLET, "wallet.cpp:CKey::SignData",
        "Signature created: size=" + std::to_string(sig.size()));
    return true;
}

CPubKey CKey::GetPubKey() const {
    if (!m_valid || !m_hasPubkey) {
        return CPubKey();
    }

    return CPubKey(m_pubkey.data(), m_pubkey.size());
}

// ============================================================================
// CPubKey Implementation
// ============================================================================

CPubKey::CPubKey(const uint8_t* data, size_t len) {
    if (len == SIZE) {
        std::memcpy(m_keydata.data(), data, SIZE);
        // Validate the key format
        auto& scheme = crypto::GetSignatureScheme();
        m_valid = scheme.ValidatePublicKey(crypto::ByteSpan{m_keydata.data(), SIZE});
    } else {
        m_valid = false;
    }
}

bool CPubKey::Verify(const uint256& hash, std::span<const uint8_t> sig) const {
    return VerifyData(crypto::ByteSpan{hash.begin(), hash.size()}, sig);
}

bool CPubKey::VerifyData(std::span<const uint8_t> data, std::span<const uint8_t> sig) const {
    if (!m_valid) {
        return false;
    }

    auto& scheme = crypto::GetSignatureScheme();
    crypto::ByteSpan pk{m_keydata.data(), SIZE};

    auto result = scheme.Verify(pk, data, sig);
    return result == crypto::CryptoError::OK;
}

uint160 CPubKey::GetID() const {
    if (!m_valid) {
        return uint160();
    }

    // SHA3-256 hash of public key, truncated to 20 bytes
    auto hash = crypto::Hash160(crypto::ByteSpan{m_keydata.data(), SIZE});
    return uint160(std::span<const uint8_t>(hash.data(), hash.size()));
}

uint256 CPubKey::GetHash() const {
    if (!m_valid) {
        return uint256();
    }

    auto hash = crypto::Hash256(crypto::ByteSpan{m_keydata.data(), SIZE});
    return uint256(std::span<const uint8_t>(hash.data(), hash.size()));
}

bool CPubKey::operator==(const CPubKey& other) const {
    if (!m_valid || !other.m_valid) {
        return m_valid == other.m_valid;
    }
    return m_keydata == other.m_keydata;
}

bool CPubKey::operator<(const CPubKey& other) const {
    if (!m_valid && !other.m_valid) return false;
    if (!m_valid) return true;
    if (!other.m_valid) return false;
    return m_keydata < other.m_keydata;
}

// ============================================================================
// CScriptID Implementation
// ============================================================================

CScriptID::CScriptID(const CScript& script) {
    // Hash the script with SHA3-256, truncated to 20 bytes
    auto hash = crypto::Hash160(crypto::ByteSpan{script.data(), script.size()});
    std::memcpy(begin(), hash.data(), 20);
}

// ============================================================================
// Destination Functions
// ============================================================================

CScript GetScriptForDestination(const CTxDestination& dest) {
    struct Visitor {
        CScript operator()(std::monostate) const {
            return CScript();
        }

        CScript operator()(const CKeyID& keyID) const {
            // P2PKH: OP_DUP OP_HASH160 <20-byte keyID> OP_EQUALVERIFY OP_CHECKSIG_DILITHIUM
            CScript script;
            script << OP_DUP << OP_HASH160;
            script << std::vector<uint8_t>(keyID.begin(), keyID.end());
            script << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;
            return script;
        }

        CScript operator()(const CScriptID& scriptID) const {
            // P2SH: OP_HASH160 <20-byte scriptID> OP_EQUAL
            CScript script;
            script << OP_HASH160;
            script << std::vector<uint8_t>(scriptID.begin(), scriptID.end());
            script << OP_EQUAL;
            return script;
        }
    };

    return std::visit(Visitor{}, dest);
}

bool ExtractDestination(const CScript& script, CTxDestination& dest) {
    // Check for P2PKH: OP_DUP OP_HASH160 <push 20> <20 bytes> OP_EQUALVERIFY OP_CHECKSIG_DILITHIUM
    // Total: 1 + 1 + 1 + 20 + 1 + 1 = 25 bytes
    if (script.size() == 25 &&
        script[0] == OP_DUP &&
        script[1] == OP_HASH160 &&
        script[2] == 20 &&  // Push size
        script[23] == OP_EQUALVERIFY &&
        script[24] == OP_CHECKSIG_DILITHIUM) {
        uint160 keyID;
        std::memcpy(keyID.begin(), &script[3], 20);
        dest = CKeyID(keyID);
        return true;
    }

    // Check for P2SH: OP_HASH160 <push 20> <20 bytes> OP_EQUAL
    // Total: 1 + 1 + 20 + 1 = 23 bytes
    if (script.size() == 23 &&
        script[0] == OP_HASH160 &&
        script[1] == 20 &&  // Push size
        script[22] == OP_EQUAL) {
        uint160 scriptID;
        std::memcpy(scriptID.begin(), &script[2], 20);
        dest = CScriptID(scriptID);
        return true;
    }

    dest = std::monostate{};
    return false;
}

// ============================================================================
// Error Strings
// ============================================================================

const char* WalletErrorString(WalletError err) {
    switch (err) {
        case WalletError::OK: return "OK";
        case WalletError::INVALID_KEY: return "Invalid key";
        case WalletError::KEY_NOT_FOUND: return "Key not found";
        case WalletError::SIGNING_FAILED: return "Signing failed";
        case WalletError::VERIFICATION_FAILED: return "Verification failed";
        case WalletError::DATABASE_ERROR: return "Database error";
        case WalletError::ENCRYPTION_ERROR: return "Encryption error";
        case WalletError::LOCKED: return "Wallet is locked";
        case WalletError::ALREADY_EXISTS: return "Already exists";
        case WalletError::INSUFFICIENT_FUNDS: return "Insufficient funds";
        case WalletError::INVALID_ADDRESS: return "Invalid address";
        case WalletError::INTERNAL_ERROR: return "Internal error";
    }
    return "Unknown error";
}

} // namespace wallet
