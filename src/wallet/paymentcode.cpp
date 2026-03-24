// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/paymentcode.h>

#include <consensus/amount.h>
#include <crypto/crypto.h>
#include <crypto/interface/kem.h>
#include <crypto/impl/sha3/sha3.h>
#include <primitives/address.h>
#include <script/sign.h>

#include <cstring>

namespace wallet {

// ============================================================================
// Bech32m Encoding for Payment Codes
// ============================================================================

namespace {

// Bech32m constant (different from Bech32)
constexpr uint32_t BECH32M_CONST = 0x2bc830a3;

uint32_t Bech32mPolymod(const std::vector<uint8_t>& values) {
    constexpr uint32_t GEN[5] = {
        0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3
    };

    uint32_t chk = 1;
    for (uint8_t v : values) {
        uint8_t top = chk >> 25;
        chk = ((chk & 0x1ffffff) << 5) ^ v;
        for (int i = 0; i < 5; ++i) {
            if ((top >> i) & 1) {
                chk ^= GEN[i];
            }
        }
    }
    return chk;
}

std::vector<uint8_t> HrpExpand(const std::string& hrp) {
    std::vector<uint8_t> ret;
    ret.reserve(hrp.size() * 2 + 1);
    for (char c : hrp) {
        ret.push_back(static_cast<uint8_t>(c) >> 5);
    }
    ret.push_back(0);
    for (char c : hrp) {
        ret.push_back(static_cast<uint8_t>(c) & 0x1f);
    }
    return ret;
}

std::vector<uint8_t> CreateBech32mChecksum(const std::string& hrp, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> values = HrpExpand(hrp);
    values.insert(values.end(), data.begin(), data.end());
    values.insert(values.end(), 6, 0);
    uint32_t polymod = Bech32mPolymod(values) ^ BECH32M_CONST;
    std::vector<uint8_t> checksum(6);
    for (int i = 0; i < 6; ++i) {
        checksum[i] = (polymod >> (5 * (5 - i))) & 31;
    }
    return checksum;
}

bool VerifyBech32mChecksum(const std::string& hrp, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> values = HrpExpand(hrp);
    values.insert(values.end(), data.begin(), data.end());
    return Bech32mPolymod(values) == BECH32M_CONST;
}

std::vector<uint8_t> ConvertTo5Bit(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> result;
    result.reserve((data.size() * 8 + 4) / 5);

    uint32_t acc = 0;
    int bits = 0;

    for (uint8_t byte : data) {
        acc = (acc << 8) | byte;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            result.push_back((acc >> bits) & 31);
        }
    }

    if (bits > 0) {
        result.push_back((acc << (5 - bits)) & 31);
    }

    return result;
}

std::vector<uint8_t> ConvertFrom5Bit(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> result;
    result.reserve((data.size() * 5) / 8);

    uint32_t acc = 0;
    int bits = 0;

    for (uint8_t v : data) {
        if (v > 31) return {};  // Invalid 5-bit value
        acc = (acc << 5) | v;
        bits += 5;
        while (bits >= 8) {
            bits -= 8;
            result.push_back((acc >> bits) & 0xff);
        }
    }

    return result;
}

std::string EncodeBech32m(const std::string& hrp, const std::vector<uint8_t>& data) {
    static const char* CHARSET = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

    std::vector<uint8_t> data5bit = ConvertTo5Bit(data);
    std::vector<uint8_t> checksum = CreateBech32mChecksum(hrp, data5bit);

    std::string result = hrp + '1';
    for (uint8_t v : data5bit) {
        result += CHARSET[v];
    }
    for (uint8_t v : checksum) {
        result += CHARSET[v];
    }

    return result;
}

std::optional<std::pair<std::string, std::vector<uint8_t>>> DecodeBech32m(const std::string& str) {
    static const int8_t CHARSET_REV[128] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        15, -1, 10, 17, 21, 20, 26, 30,  7,  5, -1, -1, -1, -1, -1, -1,
        -1, 29, -1, 24, 13, 25,  9,  8, 23, -1, 18, 22, 31, 27, 19, -1,
         1,  0,  3, 16, 11, 28, 12, 14,  6,  4,  2, -1, -1, -1, -1, -1,
        -1, 29, -1, 24, 13, 25,  9,  8, 23, -1, 18, 22, 31, 27, 19, -1,
         1,  0,  3, 16, 11, 28, 12, 14,  6,  4,  2, -1, -1, -1, -1, -1,
    };

    // Find separator
    size_t pos = str.rfind('1');
    if (pos == std::string::npos || pos == 0 || pos + 7 > str.length()) {
        return std::nullopt;
    }

    std::string hrp = str.substr(0, pos);
    std::string dataStr = str.substr(pos + 1);

    // Decode data part
    std::vector<uint8_t> data5bit;
    data5bit.reserve(dataStr.size());
    for (char c : dataStr) {
        if (static_cast<unsigned char>(c) >= 128) return std::nullopt;
        int8_t v = CHARSET_REV[static_cast<unsigned char>(c)];
        if (v < 0) return std::nullopt;
        data5bit.push_back(static_cast<uint8_t>(v));
    }

    // Verify checksum
    if (!VerifyBech32mChecksum(hrp, data5bit)) {
        return std::nullopt;
    }

    // Remove checksum
    if (data5bit.size() < 6) return std::nullopt;
    data5bit.resize(data5bit.size() - 6);

    // Convert from 5-bit to 8-bit
    std::vector<uint8_t> data = ConvertFrom5Bit(data5bit);

    return std::make_pair(hrp, data);
}

}  // namespace

// ============================================================================
// PaymentCode Implementation
// ============================================================================

bool PaymentCode::Generate(const HDMasterKey& master) {
    if (!master.IsValid()) {
        return false;
    }

    // Derive entropy at path m/47'/2210'/0' for Kyber keypair
    HDPath path;
    path.Push(47, true);      // 47' (IIP-47)
    path.Push(2210, true);    // 2210' (coin type)
    path.Push(0, true);       // 0' (default account)

    CKey derivedKey;
    if (!master.DeriveKey(path, derivedKey)) {
        return false;
    }

    // Use the derived key material as seed for Kyber keypair
    crypto::SHA3_256 hasher;
    hasher.Init();
    static const uint8_t domain[] = "IIP47 Kyber Keypair";
    hasher.Update(crypto::ByteSpan{domain, sizeof(domain) - 1});
    auto pubkey = derivedKey.GetPubKey();
    hasher.Update(crypto::ByteSpan{pubkey.data(), pubkey.size()});
    auto seed = hasher.Finalize();

    // Generate Kyber keypair deterministically from seed
    auto kem = crypto::CreateKyber1024();
    if (!kem) {
        return false;
    }

    auto err = kem->GenerateKeyPairFromSeed(
        crypto::ByteSpan{seed.data(), seed.size()},
        m_kyberSecKey, m_kyberPubKey);
    if (err != crypto::CryptoError::OK) {
        return false;
    }

    // Derive chain code
    crypto::SHA3_256 chainHasher;
    chainHasher.Init();
    static const uint8_t chainDomain[] = "IIP47 Chain Code";
    chainHasher.Update(crypto::ByteSpan{chainDomain, sizeof(chainDomain) - 1});
    chainHasher.Update(crypto::ByteSpan{seed.data(), seed.size()});
    auto chainHash = chainHasher.Finalize();
    std::memcpy(m_chainCode.data(), chainHash.data(), 32);

    m_version = PAYMENT_CODE_VERSION;
    m_features = FEATURE_NOTIFICATION_REQUIRED;
    m_valid = true;
    m_hasPrivate = true;

    return true;
}

bool PaymentCode::SetKeys(const crypto::PublicKeyBytes& kyberPubKey,
                          const crypto::SecretKeyBytes& kyberSecKey,
                          const std::array<uint8_t, 32>& chainCode) {
    if (kyberPubKey.size() != crypto::KYBER1024_PUBKEY_SIZE ||
        kyberSecKey.size() != crypto::KYBER1024_SECRETKEY_SIZE) {
        return false;
    }

    m_kyberPubKey = kyberPubKey;
    m_kyberSecKey = kyberSecKey;
    m_chainCode = chainCode;
    m_version = PAYMENT_CODE_VERSION;
    m_features = FEATURE_NOTIFICATION_REQUIRED;
    m_valid = true;
    m_hasPrivate = true;

    return true;
}

bool PaymentCode::SetPublic(const crypto::PublicKeyBytes& kyberPubKey,
                            const std::array<uint8_t, 32>& chainCode,
                            uint8_t features) {
    if (kyberPubKey.size() != crypto::KYBER1024_PUBKEY_SIZE) {
        return false;
    }

    m_kyberPubKey = kyberPubKey;
    m_kyberSecKey.clear();
    m_chainCode = chainCode;
    m_version = PAYMENT_CODE_VERSION;
    m_features = features;
    m_valid = true;
    m_hasPrivate = false;

    return true;
}

std::string PaymentCode::GetNotificationAddress(bool mainnet) const {
    if (!m_valid) return "";

    auto serialized = Serialize();
    auto hash = crypto::Hash160(crypto::ByteSpan{serialized.data(), serialized.size()});

    uint160 hash160;
    std::memcpy(hash160.begin(), hash.data(), 20);

    return EncodeHash160(hash160, mainnet ? "int1q" : "tint1q");
}

std::array<uint8_t, 4> PaymentCode::GetIdentifier() const {
    std::array<uint8_t, 4> id{};
    if (!m_valid) return id;

    auto serialized = Serialize();
    auto hash = crypto::Hash256(crypto::ByteSpan{serialized.data(), serialized.size()});
    std::memcpy(id.data(), hash.data(), 4);

    return id;
}

std::string PaymentCode::Encode(bool mainnet) const {
    if (!m_valid) return "";

    // Encode only the public portion (never expose private key)
    std::vector<uint8_t> data;
    data.reserve(PAYMENT_CODE_PUBLIC_SIZE);

    data.push_back(m_version);
    data.push_back(m_features);
    data.insert(data.end(), m_kyberPubKey.begin(), m_kyberPubKey.end());
    data.insert(data.end(), m_chainCode.begin(), m_chainCode.end());

    return EncodeBech32m(mainnet ? "pay" : "tpay", data);
}

std::optional<PaymentCode> PaymentCode::Decode(const std::string& str) {
    auto decoded = DecodeBech32m(str);
    if (!decoded) {
        return std::nullopt;
    }

    auto& [hrp, data] = *decoded;
    if (hrp != "pay" && hrp != "tpay") {
        return std::nullopt;
    }

    PaymentCode code;
    if (!code.Deserialize(data)) {
        return std::nullopt;
    }

    return code;
}

std::vector<uint8_t> PaymentCode::Serialize() const {
    std::vector<uint8_t> result;

    if (m_hasPrivate) {
        result.reserve(PAYMENT_CODE_FULL_SIZE);
    } else {
        result.reserve(PAYMENT_CODE_PUBLIC_SIZE);
    }

    result.push_back(m_version);
    result.push_back(m_features);
    result.insert(result.end(), m_kyberPubKey.begin(), m_kyberPubKey.end());
    result.insert(result.end(), m_chainCode.begin(), m_chainCode.end());

    // Include private key if present
    if (m_hasPrivate && !m_kyberSecKey.empty()) {
        result.insert(result.end(), m_kyberSecKey.begin(), m_kyberSecKey.end());
    }

    return result;
}

bool PaymentCode::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < PAYMENT_CODE_PUBLIC_SIZE) {
        return false;
    }

    m_version = data[0];
    if (m_version != PAYMENT_CODE_VERSION) {
        return false;
    }

    m_features = data[1];

    m_kyberPubKey.resize(crypto::KYBER1024_PUBKEY_SIZE);
    std::memcpy(m_kyberPubKey.data(), data.data() + 2, crypto::KYBER1024_PUBKEY_SIZE);

    std::memcpy(m_chainCode.data(), data.data() + 2 + crypto::KYBER1024_PUBKEY_SIZE, 32);

    // Check if private key is included
    if (data.size() >= PAYMENT_CODE_FULL_SIZE) {
        m_kyberSecKey.resize(crypto::KYBER1024_SECRETKEY_SIZE);
        std::memcpy(m_kyberSecKey.data(),
                    data.data() + 2 + crypto::KYBER1024_PUBKEY_SIZE + 32,
                    crypto::KYBER1024_SECRETKEY_SIZE);
        m_hasPrivate = true;
    } else {
        m_kyberSecKey.clear();
        m_hasPrivate = false;
    }

    m_valid = true;
    return true;
}

std::vector<uint8_t> PaymentCode::CreateNotificationPayload(
    const std::array<uint8_t, 4>& senderIdentifier,
    crypto::CiphertextBytes& ciphertext,
    crypto::SharedSecretBytes& sharedSecret) const {

    if (!m_valid) {
        return {};
    }

    // Encapsulate to recipient's public key
    auto kem = crypto::CreateKyber1024();
    if (!kem) {
        return {};
    }

    auto err = kem->Encapsulate(
        crypto::ByteSpan{m_kyberPubKey.data(), m_kyberPubKey.size()},
        ciphertext, sharedSecret);
    if (err != crypto::CryptoError::OK) {
        return {};
    }

    // Build notification payload
    std::vector<uint8_t> payload;
    payload.reserve(NOTIFICATION_PAYLOAD_SIZE);

    // Magic bytes (big-endian)
    payload.push_back((NOTIFICATION_MAGIC >> 24) & 0xFF);
    payload.push_back((NOTIFICATION_MAGIC >> 16) & 0xFF);
    payload.push_back((NOTIFICATION_MAGIC >> 8) & 0xFF);
    payload.push_back(NOTIFICATION_MAGIC & 0xFF);

    // Version
    payload.push_back(PAYMENT_CODE_VERSION);

    // Ciphertext
    payload.insert(payload.end(), ciphertext.begin(), ciphertext.end());

    // Sender identifier
    payload.insert(payload.end(), senderIdentifier.begin(), senderIdentifier.end());

    return payload;
}

bool PaymentCode::ProcessNotification(
    const std::vector<uint8_t>& payload,
    std::array<uint8_t, 4>& senderIdentifier,
    crypto::SharedSecretBytes& sharedSecret) const {

    if (!m_valid || !m_hasPrivate) {
        return false;
    }

    if (payload.size() < NOTIFICATION_PAYLOAD_SIZE) {
        return false;
    }

    // Check magic
    uint32_t magic = (static_cast<uint32_t>(payload[0]) << 24) |
                     (static_cast<uint32_t>(payload[1]) << 16) |
                     (static_cast<uint32_t>(payload[2]) << 8) |
                     static_cast<uint32_t>(payload[3]);
    if (magic != NOTIFICATION_MAGIC) {
        return false;
    }

    // Check version
    if (payload[4] != PAYMENT_CODE_VERSION) {
        return false;
    }

    // Extract ciphertext
    crypto::CiphertextBytes ciphertext(payload.begin() + 5,
                                        payload.begin() + 5 + crypto::KYBER1024_CIPHERTEXT_SIZE);

    // Extract sender identifier
    std::memcpy(senderIdentifier.data(),
                payload.data() + 5 + crypto::KYBER1024_CIPHERTEXT_SIZE, 4);

    // Decapsulate
    auto kem = crypto::CreateKyber1024();
    if (!kem) {
        return false;
    }

    auto err = kem->Decapsulate(
        crypto::ByteSpan{m_kyberSecKey.data(), m_kyberSecKey.size()},
        crypto::ByteSpan{ciphertext.data(), ciphertext.size()},
        sharedSecret);

    return err == crypto::CryptoError::OK;
}

std::string PaymentCode::DerivePaymentAddress(
    const crypto::SharedSecretBytes& sharedSecret,
    const std::array<uint8_t, 32>& chainCode,
    uint64_t index,
    bool mainnet) {

    CKey key;
    if (!DerivePaymentKey(sharedSecret, chainCode, index, key)) {
        return "";
    }

    // Get public key hash
    auto pubkey = key.GetPubKey();
    auto hash = crypto::Hash160(crypto::ByteSpan{pubkey.data(), pubkey.size()});

    uint160 hash160;
    std::memcpy(hash160.begin(), hash.data(), 20);

    return EncodeHash160(hash160, mainnet ? "int1q" : "tint1q");
}

bool PaymentCode::DerivePaymentKey(
    const crypto::SharedSecretBytes& sharedSecret,
    const std::array<uint8_t, 32>& chainCode,
    uint64_t index,
    CKey& key) {

    // Compute payment entropy
    crypto::SHA3_256 hasher;
    hasher.Init();
    static const uint8_t domain[] = "IIP47 Payment";
    hasher.Update(crypto::ByteSpan{domain, sizeof(domain) - 1});
    hasher.Update(crypto::ByteSpan{sharedSecret.data(), sharedSecret.size()});
    hasher.Update(crypto::ByteSpan{chainCode.data(), chainCode.size()});

    // Index as big-endian
    uint8_t indexBytes[8];
    for (int i = 7; i >= 0; --i) {
        indexBytes[i] = index & 0xFF;
        index >>= 8;
    }
    hasher.Update(crypto::ByteSpan{indexBytes, 8});

    auto paymentEntropy = hasher.Finalize();

    // Derive Dilithium5 keypair
    crypto::SHA3_256 seedHasher;
    seedHasher.Init();
    static const uint8_t seedDomain[] = "INTcoin Dilithium5 Key Generation";
    seedHasher.Update(crypto::ByteSpan{seedDomain, sizeof(seedDomain) - 1});
    seedHasher.Update(crypto::ByteSpan{paymentEntropy.data(), paymentEntropy.size()});
    auto seed = seedHasher.Finalize();

    // Generate deterministic keypair
    auto& sig = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;

    auto err = sig.GenerateKeyPairFromSeed(
        crypto::ByteSpan{seed.data(), seed.size()}, sk, pk);
    if (err != crypto::CryptoError::OK) {
        return false;
    }

    return key.Set(sk.data(), sk.size(), pk.data(), pk.size());
}

// ============================================================================
// Helper Functions
// ============================================================================

bool IsNotificationTransaction(const CTransaction& tx) {
    auto payload = ExtractNotificationPayload(tx);
    if (payload.empty()) {
        return false;
    }

    // Check magic bytes
    if (payload.size() < 4) {
        return false;
    }

    uint32_t magic = (static_cast<uint32_t>(payload[0]) << 24) |
                     (static_cast<uint32_t>(payload[1]) << 16) |
                     (static_cast<uint32_t>(payload[2]) << 8) |
                     static_cast<uint32_t>(payload[3]);

    return magic == NOTIFICATION_MAGIC;
}

std::vector<uint8_t> ExtractNotificationPayload(const CTransaction& tx) {
    for (const auto& txout : tx.vout) {
        CScript script(txout.scriptPubKey.begin(), txout.scriptPubKey.end());
        if (script.IsUnspendable() && txout.scriptPubKey.size() > 1) {
            // Skip OP_RETURN byte
            return std::vector<uint8_t>(txout.scriptPubKey.begin() + 1,
                                         txout.scriptPubKey.end());
        }
    }
    return {};
}

std::optional<CTransaction> CreateNotificationTransaction(
    const PaymentCode& recipientCode,
    const PaymentCode& senderCode,
    const COutPoint& fundingUtxo,
    const CTxOut& fundingTxOut,
    const CKey& fundingKey,
    const std::string& changeAddress,
    crypto::SharedSecretBytes& sharedSecret) {

    if (!recipientCode.IsValid() || !senderCode.IsValid()) {
        return std::nullopt;
    }

    // Create notification payload
    crypto::CiphertextBytes ciphertext;
    auto senderIdentifier = senderCode.GetIdentifier();
    auto payload = recipientCode.CreateNotificationPayload(senderIdentifier,
                                                            ciphertext, sharedSecret);
    if (payload.empty()) {
        return std::nullopt;
    }

    // Build transaction
    CMutableTransaction mtx;
    mtx.nVersion = CTransaction::CURRENT_VERSION;

    // Input
    mtx.vin.emplace_back(fundingUtxo);

    // OP_RETURN output with notification payload
    CScript opReturnScript;
    opReturnScript << OP_RETURN;
    opReturnScript.insert(opReturnScript.end(), payload.begin(), payload.end());
    mtx.vout.emplace_back(0, std::vector<uint8_t>(opReturnScript.begin(), opReturnScript.end()));

    // Calculate fee (estimate: ~500 bytes base + payload size)
    CAmount fee = (500 + payload.size()) * 10;  // 10 satoshis per byte

    // Change output
    CAmount change = fundingTxOut.nValue - fee;
    if (change > 0) {
        // Parse change address
        uint160 changeHash;
        bool isPubkeyHash;
        if (!DecodeHash160(changeAddress, changeHash, isPubkeyHash)) {
            return std::nullopt;
        }

        CScript changeScript;
        if (isPubkeyHash) {
            changeScript = GetP2PKHScript(std::vector<uint8_t>(changeHash.begin(), changeHash.end()));
        } else {
            changeScript = GetP2SHScript(std::vector<uint8_t>(changeHash.begin(), changeHash.end()));
        }
        mtx.vout.emplace_back(change, std::vector<uint8_t>(changeScript.begin(), changeScript.end()));
    }

    // Sign the input
    // (Simplified - in practice would use proper signing infrastructure)
    // For now, return the unsigned transaction
    // The caller should sign it using the wallet's signing infrastructure

    // Convert to immutable transaction
    std::vector<CTxIn> vins;
    for (const auto& in : mtx.vin) {
        vins.push_back(in);
    }
    std::vector<CTxOut> vouts;
    for (const auto& out : mtx.vout) {
        vouts.push_back(out);
    }

    return CTransaction(std::move(vins), std::move(vouts), mtx.nVersion, mtx.nLockTime);
}

} // namespace wallet
