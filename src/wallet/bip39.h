// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_BIP39_H
#define INTCOIN_WALLET_BIP39_H

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace wallet {
namespace bip39 {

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
 * Uses PBKDF2-HMAC-SHA512 with 2048 iterations per BIP39 spec.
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
