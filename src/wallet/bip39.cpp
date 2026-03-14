// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/bip39.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/random.h>

#include <algorithm>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace wallet {
namespace bip39 {

// Wordlist will be added in a separate file
#include "bip39_wordlist.inc"

int GetWordIndex(std::string_view word) {
    for (size_t i = 0; i < WORDLIST.size(); ++i) {
        if (WORDLIST[i] == word) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::vector<uint8_t> GenerateEntropy(size_t bytes) {
    if (bytes != 16 && bytes != 20 && bytes != 24 && bytes != 28 && bytes != 32) {
        throw std::invalid_argument("Invalid entropy size");
    }
    std::vector<uint8_t> entropy(bytes);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{entropy.data(), entropy.size()});
    return entropy;
}

std::string EntropyToMnemonic(std::span<const uint8_t> entropy) {
    size_t entropyBits = entropy.size() * 8;
    if (entropyBits < 128 || entropyBits > 256 || entropyBits % 32 != 0) {
        throw std::invalid_argument("Invalid entropy size");
    }

    // Compute checksum using SHA3-256
    crypto::SHA3_256 hasher;
    auto hash = hasher.Hash(entropy);

    size_t checksumBits = entropyBits / 32;
    size_t totalBits = entropyBits + checksumBits;
    size_t wordCount = totalBits / 11;

    // Combine entropy and checksum into bit stream
    std::vector<uint8_t> data(entropy.begin(), entropy.end());
    data.push_back(hash[0]); // First byte has all checksum bits we need

    // Extract 11-bit indices
    std::ostringstream result;
    for (size_t i = 0; i < wordCount; ++i) {
        size_t bitPos = i * 11;
        size_t bytePos = bitPos / 8;
        size_t bitOffset = bitPos % 8;

        uint32_t bits = 0;
        bits |= static_cast<uint32_t>(data[bytePos]) << 16;
        if (bytePos + 1 < data.size()) bits |= static_cast<uint32_t>(data[bytePos + 1]) << 8;
        if (bytePos + 2 < data.size()) bits |= static_cast<uint32_t>(data[bytePos + 2]);

        uint16_t index = (bits >> (13 - bitOffset)) & 0x7FF;

        if (i > 0) result << " ";
        result << WORDLIST[index];
    }

    return result.str();
}

std::array<uint8_t, 64> MnemonicToSeed(const std::string& mnemonic, const std::string& passphrase) {
    // SHA3-based key derivation (INTcoin-specific, not standard BIP39)
    // Standard BIP39 uses PBKDF2-HMAC-SHA512 with 2048 iterations
    std::string salt = "mnemonic" + passphrase;

    crypto::SHA3_256 hasher;
    std::array<uint8_t, 64> seed;

    // First 32 bytes
    hasher.Init();
    hasher.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(mnemonic.data()), mnemonic.size()});
    hasher.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(salt.data()), salt.size()});
    auto h1 = hasher.Finalize();
    std::memcpy(seed.data(), h1.data(), 32);

    // Second 32 bytes
    hasher.Init();
    hasher.Update(crypto::ByteSpan{h1.data(), h1.size()});
    hasher.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(mnemonic.data()), mnemonic.size()});
    auto h2 = hasher.Finalize();
    std::memcpy(seed.data() + 32, h2.data(), 32);

    return seed;
}

bool ValidateMnemonic(const std::string& mnemonic) {
    std::istringstream ss(mnemonic);
    std::string word;
    std::vector<int> indices;

    while (ss >> word) {
        int idx = GetWordIndex(word);
        if (idx < 0) return false;
        indices.push_back(idx);
    }

    size_t wordCount = indices.size();
    if (wordCount != 12 && wordCount != 15 && wordCount != 18 && wordCount != 21 && wordCount != 24) {
        return false;
    }

    // Reconstruct entropy and verify checksum
    size_t totalBits = wordCount * 11;
    size_t checksumBits = wordCount / 3;
    size_t entropyBits = totalBits - checksumBits;
    size_t entropyBytes = entropyBits / 8;

    std::vector<uint8_t> bits((totalBits + 7) / 8, 0);
    for (size_t i = 0; i < indices.size(); ++i) {
        uint16_t idx = static_cast<uint16_t>(indices[i]);
        size_t bitPos = i * 11;
        for (int b = 0; b < 11; ++b) {
            if (idx & (1 << (10 - b))) {
                bits[(bitPos + b) / 8] |= (1 << (7 - ((bitPos + b) % 8)));
            }
        }
    }

    std::vector<uint8_t> entropy(bits.begin(), bits.begin() + entropyBytes);

    crypto::SHA3_256 hasher;
    auto hash = hasher.Hash(crypto::ByteSpan{entropy.data(), entropy.size()});

    uint8_t checksumMask = static_cast<uint8_t>(0xFF << (8 - checksumBits));
    uint8_t expectedChecksum = hash[0] & checksumMask;
    uint8_t actualChecksum = bits[entropyBytes] & checksumMask;

    return expectedChecksum == actualChecksum;
}

} // namespace bip39
} // namespace wallet
