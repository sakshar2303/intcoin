// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_PAYMENTCODE_H
#define INTCOIN_WALLET_PAYMENTCODE_H

#include <crypto/interface/kem.h>
#include <crypto/interface/types.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <script/script.h>
#include <wallet/hdchain.h>
#include <wallet/wallet.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wallet {

// Payment code constants (IIP-47)
static constexpr uint8_t PAYMENT_CODE_VERSION = 0x01;
static constexpr size_t PAYMENT_CODE_PUBLIC_SIZE = 1602;  // 1 + 1 + 1568 + 32 (public portion only)
static constexpr size_t PAYMENT_CODE_SIZE = 1602;  // Alias for compatibility
static constexpr size_t PAYMENT_CODE_FULL_SIZE = 4770;  // 1 + 1 + 1568 + 32 + 3168 (with private key)
static constexpr size_t NOTIFICATION_PAYLOAD_SIZE = 1577;  // 4 + 1 + 1568 + 4

// Feature flags
static constexpr uint8_t FEATURE_NOTIFICATION_REQUIRED = 0x01;
static constexpr uint8_t FEATURE_BITMESSAGE_NOTIFICATION = 0x02;

// Notification magic bytes: "IPPC" (INTcoin Payment Protocol Code)
static constexpr uint32_t NOTIFICATION_MAGIC = 0x49505043;

/**
 * IIP-47 Reusable Payment Code.
 *
 * A payment code allows receiving unlimited payments without address reuse.
 * It contains a Kyber1024 public key for key encapsulation and a chain code
 * for deterministic address derivation.
 *
 * Format:
 *   - Version: 1 byte (0x01)
 *   - Features: 1 byte
 *   - Kyber Public Key: 1568 bytes
 *   - Chain Code: 32 bytes
 *
 * Encoded as Bech32m with prefix "pay1" (mainnet) or "tpay1" (testnet).
 */
class PaymentCode {
public:
    PaymentCode() = default;

    /**
     * Generate a new payment code from HD master key.
     *
     * Derives the Kyber keypair from the master key at path m/47'/2210'/0'.
     *
     * @param master HD master key
     * @return true on success
     */
    bool Generate(const HDMasterKey& master);

    /**
     * Initialize from components.
     */
    bool SetKeys(const crypto::PublicKeyBytes& kyberPubKey,
                 const crypto::SecretKeyBytes& kyberSecKey,
                 const std::array<uint8_t, 32>& chainCode);

    /**
     * Initialize from public components only (for decoding received codes).
     */
    bool SetPublic(const crypto::PublicKeyBytes& kyberPubKey,
                   const std::array<uint8_t, 32>& chainCode,
                   uint8_t features = 0);

    // Accessors
    bool IsValid() const { return m_valid; }
    bool HasPrivate() const { return m_hasPrivate; }
    uint8_t GetVersion() const { return m_version; }
    uint8_t GetFeatures() const { return m_features; }
    const crypto::PublicKeyBytes& GetKyberPubKey() const { return m_kyberPubKey; }
    const std::array<uint8_t, 32>& GetChainCode() const { return m_chainCode; }

    /**
     * Get the notification address for this payment code.
     *
     * Senders send a dust output to this address to notify the recipient.
     * Computed as Hash160(serialized_payment_code).
     */
    std::string GetNotificationAddress(bool mainnet = true) const;

    /**
     * Get the identifier (first 4 bytes of payment code hash).
     */
    std::array<uint8_t, 4> GetIdentifier() const;

    // Encoding
    std::string Encode(bool mainnet = true) const;
    static std::optional<PaymentCode> Decode(const std::string& str);

    // Binary serialization
    std::vector<uint8_t> Serialize() const;
    bool Deserialize(const std::vector<uint8_t>& data);

    /**
     * Create notification payload for sending to this payment code.
     *
     * Encapsulates a shared secret to the recipient's Kyber public key.
     *
     * @param senderIdentifier First 4 bytes of sender's payment code hash
     * @param ciphertext Output: Kyber ciphertext (1568 bytes)
     * @param sharedSecret Output: Shared secret for address derivation
     * @return Notification payload for OP_RETURN
     */
    std::vector<uint8_t> CreateNotificationPayload(
        const std::array<uint8_t, 4>& senderIdentifier,
        crypto::CiphertextBytes& ciphertext,
        crypto::SharedSecretBytes& sharedSecret) const;

    /**
     * Process a notification transaction sent to us.
     *
     * Decapsulates the shared secret using our private key.
     *
     * @param payload OP_RETURN data from notification transaction
     * @param senderIdentifier Output: sender's identifier
     * @param sharedSecret Output: shared secret for address derivation
     * @return true if valid notification
     */
    bool ProcessNotification(
        const std::vector<uint8_t>& payload,
        std::array<uint8_t, 4>& senderIdentifier,
        crypto::SharedSecretBytes& sharedSecret) const;

    /**
     * Derive payment address at given index.
     *
     * @param sharedSecret Shared secret from notification
     * @param index Payment index (0, 1, 2, ...)
     * @param mainnet Whether to use mainnet prefix
     * @return Payment address
     */
    static std::string DerivePaymentAddress(
        const crypto::SharedSecretBytes& sharedSecret,
        const std::array<uint8_t, 32>& chainCode,
        uint64_t index,
        bool mainnet = true);

    /**
     * Derive payment key at given index.
     *
     * @param sharedSecret Shared secret from notification
     * @param index Payment index
     * @param key Output: derived key
     * @return true on success
     */
    static bool DerivePaymentKey(
        const crypto::SharedSecretBytes& sharedSecret,
        const std::array<uint8_t, 32>& chainCode,
        uint64_t index,
        CKey& key);

private:
    uint8_t m_version{PAYMENT_CODE_VERSION};
    uint8_t m_features{FEATURE_NOTIFICATION_REQUIRED};
    crypto::PublicKeyBytes m_kyberPubKey;
    crypto::SecretKeyBytes m_kyberSecKey;
    std::array<uint8_t, 32> m_chainCode{};
    bool m_valid{false};
    bool m_hasPrivate{false};
};

/**
 * Stored notification data.
 *
 * When we receive a notification transaction, we store the shared secret
 * and sender identifier for deriving payment addresses.
 */
struct NotificationData {
    std::array<uint8_t, 4> senderIdentifier;
    crypto::SharedSecretBytes sharedSecret;
    std::array<uint8_t, 32> chainCode;
    uint64_t lastUsedIndex{0};
    int64_t timestamp{0};

    // Derive address at index
    std::string DeriveAddress(uint64_t index, bool mainnet = true) const {
        return PaymentCode::DerivePaymentAddress(sharedSecret, chainCode, index, mainnet);
    }
};

/**
 * Create a notification transaction.
 *
 * @param recipientCode Recipient's payment code
 * @param senderCode Sender's payment code (for identifier)
 * @param fundingUtxo UTXO to fund the transaction
 * @param fundingKey Key to sign the funding input
 * @param changeAddress Address for change output
 * @param sharedSecret Output: shared secret for address derivation
 * @return Signed notification transaction
 */
std::optional<CTransaction> CreateNotificationTransaction(
    const PaymentCode& recipientCode,
    const PaymentCode& senderCode,
    const COutPoint& fundingUtxo,
    const CTxOut& fundingTxOut,
    const CKey& fundingKey,
    const std::string& changeAddress,
    crypto::SharedSecretBytes& sharedSecret);

/**
 * Check if a transaction is a notification transaction.
 *
 * @param tx Transaction to check
 * @return true if contains valid notification payload in OP_RETURN
 */
bool IsNotificationTransaction(const CTransaction& tx);

/**
 * Extract notification payload from transaction.
 *
 * @param tx Transaction containing notification
 * @return Notification payload or empty if not found
 */
std::vector<uint8_t> ExtractNotificationPayload(const CTransaction& tx);

} // namespace wallet

#endif // INTCOIN_WALLET_PAYMENTCODE_H
