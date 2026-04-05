// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/signmessage.h>
#include <wallet/walletmanager.h>
#include <crypto/impl/sha3/sha3.h>
#include <util/logging.h>

#include <array>
#include <cstring>

namespace wallet {
namespace signmessage {

// Message signing magic string
static const std::string MESSAGE_MAGIC = "INTcoin Signed Message:\n";

std::string GetMessageMagic() {
    return MESSAGE_MAGIC;
}

// Base64 encoding table
static const char* BASE64_CHARS =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string EncodeSignature(const std::vector<uint8_t>& sig) {
    std::string result;
    result.reserve((sig.size() + 2) / 3 * 4);

    size_t i = 0;
    while (i < sig.size()) {
        uint32_t octet_a = i < sig.size() ? sig[i++] : 0;
        uint32_t octet_b = i < sig.size() ? sig[i++] : 0;
        uint32_t octet_c = i < sig.size() ? sig[i++] : 0;

        uint32_t triple = (octet_a << 16) + (octet_b << 8) + octet_c;

        result += BASE64_CHARS[(triple >> 18) & 0x3F];
        result += BASE64_CHARS[(triple >> 12) & 0x3F];
        result += (i > sig.size() + 1) ? '=' : BASE64_CHARS[(triple >> 6) & 0x3F];
        result += (i > sig.size()) ? '=' : BASE64_CHARS[triple & 0x3F];
    }

    return result;
}

std::optional<std::vector<uint8_t>> DecodeSignature(const std::string& encoded) {
    // Build decode table (thread-safe via static local initialization)
    static const auto decode_table = []() {
        std::array<int, 256> table;
        table.fill(-1);
        for (int i = 0; i < 64; ++i) {
            table[static_cast<unsigned char>(BASE64_CHARS[i])] = i;
        }
        return table;
    }();

    std::vector<uint8_t> result;
    result.reserve(encoded.size() * 3 / 4);

    int val = 0;
    int valb = -8;

    for (char c : encoded) {
        if (c == '=') break;
        if (decode_table[static_cast<unsigned char>(c)] == -1) {
            if (std::isspace(c)) continue;
            return std::nullopt;  // Invalid character
        }

        val = (val << 6) + decode_table[static_cast<unsigned char>(c)];
        valb += 6;
        if (valb >= 0) {
            result.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }

    return result;
}

uint256 MessageHash(const std::string& message) {
    // Compute: SHA3-256(magic || message)
    std::vector<uint8_t> data;
    data.reserve(MESSAGE_MAGIC.size() + message.size());
    data.insert(data.end(), MESSAGE_MAGIC.begin(), MESSAGE_MAGIC.end());
    data.insert(data.end(), message.begin(), message.end());

    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{data.data(), data.size()});
    auto result = hasher.Finalize();

    uint256 hash;
    std::memcpy(hash.data(), result.data(), 32);
    return hash;
}

uint256 TaggedHash(const std::string& tag, const std::vector<uint8_t>& msg) {
    // TaggedHash(tag, msg) = SHA3-256(SHA3-256(tag) || SHA3-256(tag) || msg)

    // Hash the tag
    crypto::SHA3_256 tagHasher;
    tagHasher.Init();
    tagHasher.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(tag.data()), tag.size()});
    auto tagHash = tagHasher.Finalize();

    // Combine: tagHash || tagHash || msg
    std::vector<uint8_t> data;
    data.reserve(64 + msg.size());
    data.insert(data.end(), tagHash.begin(), tagHash.end());
    data.insert(data.end(), tagHash.begin(), tagHash.end());
    data.insert(data.end(), msg.begin(), msg.end());

    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{data.data(), data.size()});
    auto result = hasher.Finalize();

    uint256 hash;
    std::memcpy(hash.data(), result.data(), 32);
    return hash;
}

uint256 SignedMessage::GetMessageHash() const {
    return MessageHash(message);
}

std::optional<SignedMessage> SignMessage(
    WalletManager& wallet,
    const std::string& address,
    const std::string& message,
    SignatureFormat format)
{
    // Find the key for this address
    auto destOpt = WalletManager::ParseAddress(address);
    if (!destOpt) {
        logging::GetLogger().Debug(logging::Category::WALLET, "signmessage.cpp:SignMessage",
            "BIP322: Invalid address: " + address);
        return std::nullopt;
    }

    // Check if we own this address
    if (!wallet.IsMine(address)) {
        logging::GetLogger().Debug(logging::Category::WALLET, "signmessage.cpp:SignMessage",
            "BIP322: Address not in wallet: " + address);
        return std::nullopt;
    }

    // Get the private key - need to extract CKeyID from the variant
    if (!std::holds_alternative<CKeyID>(*destOpt)) {
        logging::GetLogger().Debug(logging::Category::WALLET, "signmessage.cpp:SignMessage",
            "BIP322: Address type not supported for signing: " + address);
        return std::nullopt;
    }

    const CKeyID& keyId = std::get<CKeyID>(*destOpt);
    auto keyOpt = wallet.GetKey(keyId);
    if (!keyOpt) {
        logging::GetLogger().Debug(logging::Category::WALLET, "signmessage.cpp:SignMessage",
            "BIP322: Failed to get key for address: " + address);
        return std::nullopt;
    }

    // Compute message hash
    uint256 msgHash = MessageHash(message);

    // Sign the hash
    std::vector<uint8_t> signature;
    if (!keyOpt->Sign(msgHash, signature)) {
        logging::GetLogger().Debug(logging::Category::WALLET, "signmessage.cpp:SignMessage",
            "BIP322: Failed to sign message");
        return std::nullopt;
    }

    // Get the public key for self-contained signature
    // For Dilithium5, we must include the pubkey since it cannot be recovered from signature
    auto pubkeyOpt = wallet.GetPubKey(keyId);
    if (!pubkeyOpt) {
        logging::GetLogger().Debug(logging::Category::WALLET, "signmessage.cpp:SignMessage",
            "BIP322: Failed to get public key for address: " + address);
        return std::nullopt;
    }

    // Build self-contained signature: <2-byte pubkey length> <pubkey> <signature>
    // This allows verification without wallet access
    std::vector<uint8_t> selfContainedSig;
    const auto pubkeyBytes = pubkeyOpt->GetVch();
    uint16_t pubkeyLen = static_cast<uint16_t>(pubkeyBytes.size());

    // Write pubkey length (big-endian)
    selfContainedSig.push_back(static_cast<uint8_t>(pubkeyLen >> 8));
    selfContainedSig.push_back(static_cast<uint8_t>(pubkeyLen & 0xFF));

    // Append pubkey
    selfContainedSig.insert(selfContainedSig.end(), pubkeyBytes.begin(), pubkeyBytes.end());

    // Append signature
    selfContainedSig.insert(selfContainedSig.end(), signature.begin(), signature.end());

    SignedMessage result;
    result.address = address;
    result.message = message;
    result.signature = EncodeSignature(selfContainedSig);
    result.format = format;

    return result;
}

VerifyResult VerifyMessage(
    const std::string& address,
    const std::string& message,
    const std::string& signature)
{
    VerifyResult result;
    result.address = address;

    // Decode signature
    auto sigBytes = DecodeSignature(signature);
    if (!sigBytes) {
        result.error = "Invalid base64 signature";
        return result;
    }

    // Parse address to get pubkey hash
    auto destOpt = WalletManager::ParseAddress(address);
    if (!destOpt) {
        result.error = "Invalid address";
        return result;
    }

    // Extract CKeyID from the variant for address verification
    if (!std::holds_alternative<CKeyID>(*destOpt)) {
        result.error = "Address type not supported for verification";
        return result;
    }
    const CKeyID& expectedKeyId = std::get<CKeyID>(*destOpt);

    // For Dilithium5, we use self-contained signatures that include the pubkey
    // Format: <2-byte pubkey length> <pubkey> <signature>
    const auto& sigData = *sigBytes;

    // Minimum size check: 2 bytes length + minimum pubkey + signature
    if (sigData.size() < 4) {
        result.error = "Signature too short";
        return result;
    }

    // Read pubkey length (big-endian)
    uint16_t pubkeyLen = (static_cast<uint16_t>(sigData[0]) << 8) |
                          static_cast<uint16_t>(sigData[1]);

    // Validate pubkey length (Dilithium5 pubkey is 2592 bytes)
    if (pubkeyLen == 0 || pubkeyLen > 4096) {
        result.error = "Invalid pubkey length in signature";
        return result;
    }

    if (sigData.size() < 2 + pubkeyLen) {
        result.error = "Signature truncated (missing pubkey data)";
        return result;
    }

    // Extract pubkey
    std::vector<uint8_t> pubkeyBytes(sigData.begin() + 2, sigData.begin() + 2 + pubkeyLen);
    CPubKey pubkey(pubkeyBytes);

    if (!pubkey.IsValid()) {
        result.error = "Invalid public key in signature";
        return result;
    }

    // Verify the pubkey matches the address
    CKeyID actualKeyId(pubkey.GetID());
    if (actualKeyId != expectedKeyId) {
        result.error = "Public key does not match address";
        return result;
    }

    // Extract the actual signature
    std::vector<uint8_t> actualSignature(sigData.begin() + 2 + pubkeyLen, sigData.end());

    if (actualSignature.empty()) {
        result.error = "Empty signature";
        return result;
    }

    // Compute message hash
    uint256 msgHash = MessageHash(message);

    // Verify the signature
    if (pubkey.Verify(msgHash, actualSignature)) {
        result.valid = true;
        result.address = address;
    } else {
        result.error = "Signature verification failed";
    }

    return result;
}

VerifyResult VerifyMessageWithWallet(
    WalletManager& wallet,
    const std::string& address,
    const std::string& message,
    const std::string& signature)
{
    VerifyResult result;
    result.address = address;

    // Decode signature
    auto sigBytes = DecodeSignature(signature);
    if (!sigBytes) {
        result.error = "Invalid base64 signature";
        return result;
    }

    // Parse address
    auto destOpt = WalletManager::ParseAddress(address);
    if (!destOpt) {
        result.error = "Invalid address";
        return result;
    }

    // Extract CKeyID from the variant
    if (!std::holds_alternative<CKeyID>(*destOpt)) {
        result.error = "Address type not supported for verification";
        return result;
    }

    const CKeyID& keyId = std::get<CKeyID>(*destOpt);

    // Get pubkey from wallet
    auto pubkeyOpt = wallet.GetPubKey(keyId);
    if (!pubkeyOpt) {
        result.error = "Public key not found in wallet";
        return result;
    }

    // Extract the raw signature from the self-contained format:
    // <2-byte pubkey length> <pubkey bytes> <signature bytes>
    if (sigBytes->size() < 2) {
        result.error = "Signature too short";
        return result;
    }
    uint16_t embeddedPubkeyLen = (static_cast<uint16_t>((*sigBytes)[0]) << 8) |
                                  static_cast<uint16_t>((*sigBytes)[1]);
    if (sigBytes->size() < 2 + embeddedPubkeyLen) {
        result.error = "Signature truncated";
        return result;
    }
    std::vector<uint8_t> rawSignature(sigBytes->begin() + 2 + embeddedPubkeyLen, sigBytes->end());

    // Compute message hash
    uint256 msgHash = MessageHash(message);

    // Verify signature
    if (!pubkeyOpt->Verify(msgHash, rawSignature)) {
        result.error = "Signature verification failed";
        return result;
    }

    result.valid = true;
    return result;
}

} // namespace signmessage
} // namespace wallet
