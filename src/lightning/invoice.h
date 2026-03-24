// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_INVOICE_H
#define INTCOIN_LIGHTNING_INVOICE_H

#include <consensus/amount.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <cstdint>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace lightning {

/**
 * Invoice currency/network prefix.
 */
enum class InvoiceNetwork {
    MAINNET,    // "int"
    TESTNET,    // "tint"
    SIGNET,     // "sint"
    REGTEST     // "rint"
};

/**
 * Invoice expiry time.
 */
struct InvoiceExpiry {
    uint64_t seconds{3600};  // Default 1 hour

    static InvoiceExpiry Hours(int hours) {
        return InvoiceExpiry{static_cast<uint64_t>(hours * 3600)};
    }

    static InvoiceExpiry Days(int days) {
        return InvoiceExpiry{static_cast<uint64_t>(days * 86400)};
    }
};

/**
 * Routing hint for private channels.
 */
struct RoutingHint {
    wallet::CPubKey node_id;
    uint64_t short_channel_id{0};
    uint32_t fee_base_mint{0};
    uint32_t fee_proportional_millionths{0};
    uint16_t cltv_expiry_delta{0};
};

/**
 * BOLT #11 Invoice (Payment Request).
 *
 * Human-readable payment request format for Lightning payments.
 * Format: lnbc<amount><multiplier><separator><data><checksum>
 *
 * For INTcoin: int<amount><multiplier>1<data><checksum>
 */
class Invoice {
public:
    Invoice() = default;

    // ========================================================================
    // Creation
    // ========================================================================

    /**
     * Create a new invoice.
     *
     * @param network Network (mainnet/testnet/etc.)
     * @param payment_hash The payment hash
     * @param description Human-readable description
     * @param amount_mint Amount in milli-INT (mint) (optional)
     * @param expiry Expiry time
     * @return New invoice
     */
    static Invoice Create(
        InvoiceNetwork network,
        const uint256& payment_hash,
        const std::string& description,
        std::optional<CAmount> amount_mint = std::nullopt,
        InvoiceExpiry expiry = InvoiceExpiry{});

    /**
     * Create a new invoice with a description hash.
     *
     * For long descriptions, store SHA256(description) instead.
     */
    static Invoice CreateWithDescriptionHash(
        InvoiceNetwork network,
        const uint256& payment_hash,
        const uint256& description_hash,
        std::optional<CAmount> amount_mint = std::nullopt,
        InvoiceExpiry expiry = InvoiceExpiry{});

    // ========================================================================
    // Parsing
    // ========================================================================

    /**
     * Parse an invoice from its encoded string.
     *
     * @param encoded The Bech32 encoded invoice string
     * @return Parsed invoice or nullopt if invalid
     */
    static std::optional<Invoice> Decode(const std::string& encoded);

    /**
     * Encode the invoice to a Bech32 string.
     *
     * @param signing_key Key to sign the invoice
     * @return Encoded invoice string
     */
    std::string Encode(const wallet::CKey& signing_key) const;

    /**
     * Verify the invoice signature.
     *
     * @return True if signature is valid
     */
    bool Verify() const;

    // ========================================================================
    // Accessors
    // ========================================================================

    InvoiceNetwork GetNetwork() const { return m_network; }
    const uint256& GetPaymentHash() const { return m_payment_hash; }
    const std::string& GetDescription() const { return m_description; }
    const uint256& GetDescriptionHash() const { return m_description_hash; }
    bool HasDescriptionHash() const { return !m_description_hash.IsNull(); }

    std::optional<CAmount> GetAmountMint() const { return m_amount_mint; }
    CAmount GetAmountSat() const {
        return m_amount_mint ? (*m_amount_mint / 1000) : 0;
    }
    CAmount GetAmountInt() const {
        return m_amount_mint ? (*m_amount_mint / 10000000) : 0;  // 1 INT = 10000000 mint
    }

    uint64_t GetTimestamp() const { return m_timestamp; }
    uint64_t GetExpiry() const { return m_expiry_seconds; }
    bool IsExpired() const;
    uint64_t GetExpiryTime() const { return m_timestamp + m_expiry_seconds; }

    const wallet::CPubKey& GetPayeePubKey() const { return m_payee_pubkey; }
    const uint256& GetPaymentSecret() const { return m_payment_secret; }

    const std::vector<RoutingHint>& GetRoutingHints() const { return m_routing_hints; }
    uint16_t GetMinFinalCltvExpiry() const { return m_min_final_cltv_expiry; }

    const std::vector<uint8_t>& GetSignature() const { return m_signature; }

    // ========================================================================
    // Setters
    // ========================================================================

    void SetPaymentSecret(const uint256& secret) { m_payment_secret = secret; }
    void SetMinFinalCltvExpiry(uint16_t cltv) { m_min_final_cltv_expiry = cltv; }
    void SetPayeePubKey(const wallet::CPubKey& pubkey) { m_payee_pubkey = pubkey; }
    void AddRoutingHint(const RoutingHint& hint) { m_routing_hints.push_back(hint); }

    /**
     * Set payment metadata (IIP-419).
     * Arbitrary data delivered to the recipient with the payment.
     */
    void SetMetadata(const std::vector<uint8_t>& metadata) { m_metadata = metadata; }

    /**
     * Get payment metadata.
     */
    const std::vector<uint8_t>& GetMetadata() const { return m_metadata; }

    /**
     * Check if invoice has metadata.
     */
    bool HasMetadata() const { return !m_metadata.empty(); }

    // ========================================================================
    // Utility
    // ========================================================================

    /**
     * Get network prefix string.
     */
    static std::string GetNetworkPrefix(InvoiceNetwork network);

    /**
     * Parse network from prefix.
     */
    static std::optional<InvoiceNetwork> ParseNetworkPrefix(const std::string& prefix);

    /**
     * Convert amount to human-readable string with multiplier.
     */
    static std::string FormatAmount(CAmount amount_mint);

    /**
     * Parse amount from string with multiplier.
     */
    static std::optional<CAmount> ParseAmount(const std::string& amount_str);

private:
    InvoiceNetwork m_network{InvoiceNetwork::MAINNET};
    uint256 m_payment_hash;
    std::string m_description;
    uint256 m_description_hash;
    std::optional<CAmount> m_amount_mint;

    uint64_t m_timestamp{0};
    uint64_t m_expiry_seconds{3600};

    wallet::CPubKey m_payee_pubkey;
    uint256 m_payment_secret;
    uint16_t m_min_final_cltv_expiry{18};

    std::vector<RoutingHint> m_routing_hints;
    std::vector<uint8_t> m_signature;
    std::vector<uint8_t> m_metadata;  // Payment metadata (IIP-419)

    // BOLT #11 tagged field types
    enum class TagType : uint8_t {
        PAYMENT_HASH = 1,         // p: payment hash
        DESCRIPTION = 13,         // d: description
        PAYEE_PUBKEY = 19,       // n: payee node ID
        DESCRIPTION_HASH = 23,   // h: description hash
        EXPIRY = 6,              // x: expiry time
        MIN_FINAL_CLTV = 24,     // c: min final CLTV
        FALLBACK_ADDRESS = 9,    // f: fallback on-chain address
        ROUTING_INFO = 3,        // r: routing hints
        PAYMENT_SECRET = 16,     // s: payment secret
        FEATURES = 5,            // 9: feature bits
        METADATA = 27            // m: payment metadata
    };

    /**
     * Serialize tagged fields to 5-bit words.
     */
    std::vector<uint8_t> SerializeTaggedFields() const;

    /**
     * Deserialize tagged fields from 5-bit words.
     */
    bool DeserializeTaggedFields(const std::vector<uint8_t>& data);

    /**
     * Compute the signature hash.
     */
    uint256 ComputeSigHash() const;
};

/**
 * Invoice manager for tracking invoices.
 */
class InvoiceManager {
public:
    InvoiceManager() = default;

    /**
     * Create a new invoice.
     *
     * @param amount_mint Amount in milli-INT (mint)
     * @param description Human-readable description
     * @param expiry Expiry time
     * @return The created invoice
     */
    Invoice CreateInvoice(
        CAmount amount_mint,
        const std::string& description,
        InvoiceExpiry expiry = InvoiceExpiry{});

    /**
     * Look up an invoice by payment hash.
     */
    const Invoice* LookupInvoice(const uint256& payment_hash) const;

    /**
     * Check if a payment hash has a known preimage.
     */
    std::optional<uint256> GetPreimage(const uint256& payment_hash) const;

    /**
     * Mark an invoice as paid.
     */
    bool MarkPaid(const uint256& payment_hash, const uint256& preimage);

    /**
     * Get all invoices.
     */
    std::vector<const Invoice*> GetAllInvoices() const;

    /**
     * Get unpaid invoices.
     */
    std::vector<const Invoice*> GetUnpaidInvoices() const;

    /**
     * Remove expired invoices.
     */
    void PruneExpired();

    /**
     * Set the network for created invoices.
     */
    void SetNetwork(InvoiceNetwork network) { m_network = network; }

    /**
     * Set the payee key for signing invoices.
     */
    void SetPayeeKey(wallet::CKey&& key) { m_payee_key = std::move(key); }

private:
    InvoiceNetwork m_network{InvoiceNetwork::MAINNET};
    wallet::CKey m_payee_key;

    // Storage
    std::map<uint256, Invoice> m_invoices;  // payment_hash -> invoice
    std::map<uint256, uint256> m_preimages; // payment_hash -> preimage
    std::set<uint256> m_paid;               // paid payment hashes
    mutable std::mutex m_mutex;
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_INVOICE_H
