// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_BIP39_H
#define INTCOIN_WALLET_BIP39_H

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <cstring>
#include <atomic>

namespace wallet {
namespace bip39 {

/**
 * SECURITY FIX: SecureString wrapper that zeros memory on destruction.
 *
 * This prevents mnemonic phrases from remaining in memory after use.
 * Use this class instead of std::string for sensitive string data.
 */
class SecureString {
    std::string m_data;

public:
    SecureString() = default;

    explicit SecureString(const std::string& str) : m_data(str) {}
    explicit SecureString(std::string&& str) : m_data(std::move(str)) {}
    SecureString(const char* str) : m_data(str) {}
    SecureString(const char* str, size_t len) : m_data(str, len) {}

    ~SecureString() {
        clear();
    }

    // Non-copyable to prevent accidental copies of sensitive data
    SecureString(const SecureString&) = delete;
    SecureString& operator=(const SecureString&) = delete;

    // Movable
    SecureString(SecureString&& other) noexcept : m_data(std::move(other.m_data)) {}
    SecureString& operator=(SecureString&& other) noexcept {
        if (this != &other) {
            clear();
            m_data = std::move(other.m_data);
        }
        return *this;
    }

    // Securely clear the string
    void clear() {
        if (!m_data.empty()) {
            // Use volatile to prevent optimization
            volatile char* p = &m_data[0];
            size_t len = m_data.size();
            while (len--) {
                *p++ = 0;
            }
            // Memory barrier
            std::atomic_thread_fence(std::memory_order_seq_cst);
            m_data.clear();
        }
    }

    // Accessors
    const std::string& str() const { return m_data; }
    const char* c_str() const { return m_data.c_str(); }
    const char* data() const { return m_data.data(); }
    size_t size() const { return m_data.size(); }
    size_t length() const { return m_data.length(); }
    bool empty() const { return m_data.empty(); }

    // Assignment from string
    SecureString& assign(const std::string& str) {
        clear();
        m_data = str;
        return *this;
    }

    // Conversion operator for convenience
    operator const std::string&() const { return m_data; }
};

/**
 * BIP39 English wordlist (2048 words).
 *
 * This is the standard BIP39 English wordlist used for mnemonic generation.
 * Each word is uniquely identifiable by its first 4 characters.
 */
extern const std::array<std::string_view, 2048> WORDLIST;

/**
 * Convert entropy bytes to BIP39 mnemonic words.
 *
 * @param entropy Raw entropy bytes (16, 20, 24, 28, or 32 bytes)
 * @return Space-separated mnemonic words
 * @throws std::invalid_argument if entropy size is invalid
 */
std::string EntropyToMnemonic(std::span<const uint8_t> entropy);

/**
 * Convert BIP39 mnemonic to seed bytes.
 *
 * Uses PBKDF2-HMAC-SHA3-256 with 2048 iterations.
 * INTcoin variant: Uses SHA3-256 instead of SHA512 for post-quantum alignment.
 *
 * @param mnemonic Space-separated mnemonic words
 * @param passphrase Optional passphrase (empty string if none)
 * @return 64-byte seed
 */
std::array<uint8_t, 64> MnemonicToSeed(const std::string& mnemonic,
                                        const std::string& passphrase = "");

/**
 * Validate a BIP39 mnemonic.
 *
 * Checks:
 * 1. Word count is valid (12, 15, 18, 21, or 24)
 * 2. Each word is in the wordlist
 * 3. Checksum is correct
 *
 * @param mnemonic Space-separated mnemonic words
 * @return true if mnemonic is valid
 */
bool ValidateMnemonic(const std::string& mnemonic);

/**
 * Get word index in the BIP39 wordlist.
 *
 * @param word Word to look up
 * @return Index (0-2047) or -1 if not found
 */
int GetWordIndex(std::string_view word);

/**
 * Generate random entropy suitable for mnemonic generation.
 *
 * @param bytes Number of entropy bytes (16, 20, 24, 28, or 32)
 * @return Random entropy
 */
std::vector<uint8_t> GenerateEntropy(size_t bytes = 32);

} // namespace bip39
} // namespace wallet

#endif // INTCOIN_WALLET_BIP39_H
