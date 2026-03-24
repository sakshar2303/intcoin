// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_SIGNMESSAGE_H
#define INTCOIN_WALLET_SIGNMESSAGE_H

/**
 * BIP 322: Generic Signed Message Format
 *
 * Provides a standard format for signing arbitrary messages with any
 * script type. The signature proves ownership of a scriptPubKey without
 * revealing the private key.
 *
 * INTcoin adaptation:
 * - Uses Dilithium5 signatures instead of ECDSA/Schnorr
 * - Same message hash format as BIP 322
 * - Signature is base64-encoded Dilithium signature
 *
 * Message hash: SHA3-256(SHA3-256("INTcoin Signed Message:\n") || message)
 *
 * Reference: https://github.com/bitcoin/bips/blob/master/bip-0322.mediawiki
 */

#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <optional>
#include <string>
#include <vector>

namespace wallet {

class WalletManager;

namespace signmessage {

/**
 * Message signature format types.
 */
enum class SignatureFormat {
    LEGACY,     // Legacy format (simple signature)
    FULL,       // BIP 322 full format (includes witness)
    SIMPLE      // BIP 322 simple format (just signature)
};

/**
 * Signed message result.
 */
struct SignedMessage {
    std::string address;      // Address that signed
    std::string message;      // Original message
    std::string signature;    // Base64-encoded signature
    SignatureFormat format;   // Signature format used

    /**
     * Get the message hash that was signed.
     */
    uint256 GetMessageHash() const;
};

/**
 * Message verification result.
 */
struct VerifyResult {
    bool valid{false};
    std::string error;
    std::string address;      // Recovered/verified address
};

/**
 * Compute the message hash per BIP 322.
 *
 * Hash = SHA3-256(SHA3-256("INTcoin Signed Message:\n") || message)
 *
 * @param message  Message to hash
 * @return 256-bit message hash
 */
uint256 MessageHash(const std::string& message);

/**
 * Compute the tagged hash for BIP 322.
 *
 * TaggedHash(tag, msg) = SHA3-256(SHA3-256(tag) || SHA3-256(tag) || msg)
 *
 * @param tag  Tag string
 * @param msg  Message bytes
 * @return Tagged hash
 */
uint256 TaggedHash(const std::string& tag, const std::vector<uint8_t>& msg);

/**
 * Sign a message with a wallet address.
 *
 * @param wallet   Wallet containing the signing key
 * @param address  Address to sign with
 * @param message  Message to sign
 * @param format   Signature format (default: SIMPLE)
 * @return Signed message, or nullopt on error
 */
std::optional<SignedMessage> SignMessage(
    WalletManager& wallet,
    const std::string& address,
    const std::string& message,
    SignatureFormat format = SignatureFormat::SIMPLE);

/**
 * Verify a signed message.
 *
 * @param address    Expected signer address
 * @param message    Original message
 * @param signature  Base64-encoded signature
 * @return Verification result
 */
VerifyResult VerifyMessage(
    const std::string& address,
    const std::string& message,
    const std::string& signature);

/**
 * Verify a signed message using wallet keys.
 *
 * This can recover the address from the signature for simple format.
 *
 * @param wallet     Wallet for key lookup
 * @param address    Expected signer address (optional for recovery)
 * @param message    Original message
 * @param signature  Base64-encoded signature
 * @return Verification result
 */
VerifyResult VerifyMessageWithWallet(
    WalletManager& wallet,
    const std::string& address,
    const std::string& message,
    const std::string& signature);

/**
 * Encode signature to base64.
 */
std::string EncodeSignature(const std::vector<uint8_t>& sig);

/**
 * Decode signature from base64.
 */
std::optional<std::vector<uint8_t>> DecodeSignature(const std::string& encoded);

/**
 * Get the magic bytes prefix for message signing.
 */
std::string GetMessageMagic();

} // namespace signmessage
} // namespace wallet

#endif // INTCOIN_WALLET_SIGNMESSAGE_H
