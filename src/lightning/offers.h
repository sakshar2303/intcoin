// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_OFFERS_H
#define INTCOIN_LIGHTNING_OFFERS_H

#include <lightning/invoice.h>
#include <lightning/onion.h>
#include <consensus/amount.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace lightning {

/**
 * BOLT #12: Offers
 *
 * This module implements:
 * - Offers (reusable payment requests)
 * - Invoice requests
 * - Blinded paths for privacy
 * - Recurrence (subscription payments)
 */

// ============================================================================
// Blinded Paths (BOLT #12)
// ============================================================================

/** Size of blinded node identifier (SHA3-256 output) */
constexpr size_t OFFERS_BLINDED_ID_SIZE = 32;

/**
 * Blinded hop in a path.
 *
 * Contains encrypted data for a single hop in a blinded route.
 * For post-quantum security, we use a 32-byte blinded identifier derived
 * from SHA3-256(shared_secret || SHA3-256(node_pubkey)) rather than a
 * full Dilithium public key, which would be 2592 bytes.
 */
struct BlindedHop {
    std::array<uint8_t, OFFERS_BLINDED_ID_SIZE> blinded_node_id;  // Blinded node identifier
    std::vector<uint8_t> encrypted_recipient_data;
};

/**
 * Blinded path to a destination.
 *
 * Provides sender anonymity by hiding the final hops of a route.
 */
struct BlindedPath {
    wallet::CPubKey introduction_node_id;  // First node in blinded path
    wallet::CPubKey blinding_key;          // Ephemeral blinding key
    std::vector<BlindedHop> hops;          // Blinded hops to destination

    /**
     * Create a blinded path.
     *
     * @param real_path The actual path to hide
     * @param session_key Random session key for blinding
     * @return Blinded path
     */
    static BlindedPath Create(
        const std::vector<wallet::CPubKey>& real_path,
        const std::vector<uint8_t>& session_key);

    /**
     * Check if path is valid.
     */
    bool IsValid() const {
        return introduction_node_id.IsValid() && !hops.empty();
    }

    /**
     * Get total number of blinded hops.
     */
    size_t GetHopCount() const { return hops.size(); }
};

/**
 * Recipient data encrypted in blinded hop.
 */
struct BlindedRecipientData {
    std::optional<ShortChannelId> short_channel_id;
    std::optional<wallet::CPubKey> next_node_id;
    std::optional<uint64_t> path_id;  // For recipient to identify path

    std::vector<uint8_t> Serialize() const;
    static std::optional<BlindedRecipientData> Deserialize(
        const std::vector<uint8_t>& data);
};

// ============================================================================
// Offer (BOLT #12)
// ============================================================================

/**
 * Offer type.
 */
enum class OfferType {
    SEND_INVOICE,    // Merchant offers to receive payment
    RECEIVE_INVOICE  // User offers to pay (ATM/refund style)
};

/**
 * Recurrence interval for subscriptions.
 */
enum class RecurrenceInterval {
    SECONDS,
    DAYS,
    WEEKS,
    MONTHS,
    YEARS
};

/**
 * Recurrence configuration.
 */
struct Recurrence {
    RecurrenceInterval interval{RecurrenceInterval::MONTHS};
    uint32_t period{1};               // Every N intervals
    std::optional<uint32_t> limit;    // Max number of payments
    std::optional<uint64_t> start;    // Unix timestamp start
    std::optional<uint64_t> paywindow_start;  // Seconds before due
    std::optional<uint64_t> paywindow_end;    // Seconds after due

    /**
     * Get next payment time.
     *
     * @param current Current payment number (0-indexed)
     * @return Unix timestamp of next payment, or nullopt if complete
     */
    std::optional<uint64_t> GetNextPaymentTime(uint32_t current) const;

    /**
     * Check if payment is within window.
     */
    bool IsInPaymentWindow(uint32_t payment_number, uint64_t current_time) const;
};

/**
 * Offer for payment (BOLT #12).
 *
 * A reusable payment request that can generate multiple invoices.
 * Encoded with "lno" prefix in bech32m format.
 */
class Offer {
public:
    Offer() = default;

    /**
     * Create a new offer to receive payments.
     *
     * @param node_key Signing key
     * @param description Human-readable description
     * @param amount_mint Fixed amount (optional, 0 for any amount)
     * @param currency Currency code (e.g., "INT", "USD")
     * @return New offer
     */
    static Offer CreateSendInvoice(
        const wallet::CKey& node_key,
        const std::string& description,
        std::optional<CAmount> amount_mint = std::nullopt,
        const std::string& currency = "INT");

    /**
     * Create an offer to pay (receive invoice).
     */
    static Offer CreateReceiveInvoice(
        const wallet::CKey& node_key,
        const std::string& description,
        CAmount amount_mint);

    // ========================================================================
    // Encoding/Decoding
    // ========================================================================

    /**
     * Encode offer to bech32m string.
     * Format: lno1<data>
     */
    std::string Encode() const;

    /**
     * Decode offer from string.
     */
    static std::optional<Offer> Decode(const std::string& encoded);

    /**
     * Sign the offer.
     */
    bool Sign(const wallet::CKey& signing_key);

    /**
     * Verify the signature.
     */
    bool Verify() const;

    // ========================================================================
    // Accessors
    // ========================================================================

    const uint256& GetOfferId() const { return m_offer_id; }
    OfferType GetType() const { return m_type; }

    const std::string& GetDescription() const { return m_description; }
    std::optional<uint256> GetDescriptionHash() const { return m_description_hash; }

    std::optional<CAmount> GetAmountMint() const { return m_amount_mint; }
    const std::string& GetCurrency() const { return m_currency; }

    const wallet::CPubKey& GetNodeId() const { return m_node_id; }
    const std::vector<BlindedPath>& GetPaths() const { return m_paths; }

    std::optional<uint64_t> GetAbsoluteExpiry() const { return m_absolute_expiry; }
    bool IsExpired() const;

    const std::optional<Recurrence>& GetRecurrence() const { return m_recurrence; }
    bool IsRecurring() const { return m_recurrence.has_value(); }

    std::optional<uint64_t> GetQuantityMin() const { return m_quantity_min; }
    std::optional<uint64_t> GetQuantityMax() const { return m_quantity_max; }

    const std::string& GetIssuer() const { return m_issuer; }
    uint64_t GetFeatures() const { return m_features; }

    // ========================================================================
    // Setters
    // ========================================================================

    void SetDescription(const std::string& desc) { m_description = desc; }
    void SetAmount(CAmount amount_mint) { m_amount_mint = amount_mint; }
    void SetCurrency(const std::string& currency) { m_currency = currency; }
    void SetAbsoluteExpiry(uint64_t expiry) { m_absolute_expiry = expiry; }
    void SetRecurrence(const Recurrence& rec) { m_recurrence = rec; }
    void SetIssuer(const std::string& issuer) { m_issuer = issuer; }
    void SetQuantityRange(uint64_t min, uint64_t max) {
        m_quantity_min = min;
        m_quantity_max = max;
    }

    /**
     * Add a blinded path for reply.
     */
    void AddPath(const BlindedPath& path) { m_paths.push_back(path); }

    /**
     * Set feature bits.
     */
    void SetFeatures(uint64_t features) { m_features = features; }

private:
    uint256 m_offer_id;
    OfferType m_type{OfferType::SEND_INVOICE};

    std::string m_description;
    std::optional<uint256> m_description_hash;

    std::optional<CAmount> m_amount_mint;
    std::string m_currency{"INT"};

    wallet::CPubKey m_node_id;
    std::vector<BlindedPath> m_paths;

    std::optional<uint64_t> m_absolute_expiry;
    std::optional<Recurrence> m_recurrence;

    std::optional<uint64_t> m_quantity_min;
    std::optional<uint64_t> m_quantity_max;

    std::string m_issuer;
    uint64_t m_features{0};

    std::vector<uint8_t> m_signature;

    /**
     * Compute offer ID (merkle root of TLV fields).
     */
    void ComputeOfferId();

    /**
     * Serialize TLV fields.
     */
    std::vector<uint8_t> SerializeTLV() const;
};

// ============================================================================
// Invoice Request (BOLT #12)
// ============================================================================

/**
 * Invoice request sent in response to an offer.
 *
 * Encoded with "lnr" prefix in bech32m format.
 */
class InvoiceRequest {
public:
    InvoiceRequest() = default;

    /**
     * Create invoice request from offer.
     *
     * @param offer The offer to request invoice for
     * @param payer_key Payer's key for signing
     * @param amount_mint Amount (required if offer has no fixed amount)
     * @param quantity Quantity (for offers with quantity range)
     * @return Invoice request
     */
    static InvoiceRequest Create(
        const Offer& offer,
        const wallet::CKey& payer_key,
        std::optional<CAmount> amount_mint = std::nullopt,
        std::optional<uint64_t> quantity = std::nullopt);

    /**
     * Create invoice request for recurring payment.
     */
    static InvoiceRequest CreateRecurring(
        const Offer& offer,
        const wallet::CKey& payer_key,
        uint32_t recurrence_counter,
        uint64_t recurrence_start);

    // ========================================================================
    // Encoding/Decoding
    // ========================================================================

    std::string Encode() const;
    static std::optional<InvoiceRequest> Decode(const std::string& encoded);

    bool Sign(const wallet::CKey& payer_key);
    bool Verify() const;

    // ========================================================================
    // Accessors
    // ========================================================================

    const uint256& GetOfferId() const { return m_offer_id; }
    const wallet::CPubKey& GetPayerId() const { return m_payer_id; }
    std::optional<CAmount> GetAmountMint() const { return m_amount_mint; }
    std::optional<uint64_t> GetQuantity() const { return m_quantity; }

    const std::string& GetPayerNote() const { return m_payer_note; }
    void SetPayerNote(const std::string& note) { m_payer_note = note; }

    std::optional<uint32_t> GetRecurrenceCounter() const { return m_recurrence_counter; }
    std::optional<uint64_t> GetRecurrenceStart() const { return m_recurrence_start; }

    /**
     * Add blinded reply path for invoice delivery.
     */
    void AddReplyPath(const BlindedPath& path) { m_reply_paths.push_back(path); }
    const std::vector<BlindedPath>& GetReplyPaths() const { return m_reply_paths; }

private:
    uint256 m_offer_id;
    wallet::CPubKey m_payer_id;
    std::vector<BlindedPath> m_reply_paths;

    std::optional<CAmount> m_amount_mint;
    std::optional<uint64_t> m_quantity;
    std::string m_payer_note;

    std::optional<uint32_t> m_recurrence_counter;
    std::optional<uint64_t> m_recurrence_start;

    [[maybe_unused]] uint64_t m_features{0};  // Reserved for future BOLT 12 features
    std::vector<uint8_t> m_signature;

    std::vector<uint8_t> SerializeTLV() const;
};

// ============================================================================
// BOLT 12 Invoice
// ============================================================================

/**
 * BOLT 12 Invoice (different from BOLT 11).
 *
 * Generated in response to an invoice request.
 * Encoded with "lni" prefix in bech32m format.
 */
class Bolt12Invoice {
public:
    Bolt12Invoice() = default;

    /**
     * Create invoice from invoice request.
     *
     * @param request The invoice request
     * @param payee_key Payee's signing key
     * @param payment_hash Payment hash
     * @param created_at Creation timestamp
     * @return BOLT 12 invoice
     */
    static Bolt12Invoice Create(
        const InvoiceRequest& request,
        const wallet::CKey& payee_key,
        const uint256& payment_hash,
        uint64_t created_at);

    /**
     * Create invoice directly from offer (for static invoices).
     */
    static Bolt12Invoice CreateFromOffer(
        const Offer& offer,
        const wallet::CKey& payee_key,
        const uint256& payment_hash,
        CAmount amount_mint,
        uint64_t created_at);

    // ========================================================================
    // Encoding/Decoding
    // ========================================================================

    std::string Encode() const;
    static std::optional<Bolt12Invoice> Decode(const std::string& encoded);

    bool Sign(const wallet::CKey& payee_key);
    bool Verify() const;

    // ========================================================================
    // Accessors
    // ========================================================================

    const uint256& GetOfferId() const { return m_offer_id; }
    const uint256& GetPaymentHash() const { return m_payment_hash; }
    CAmount GetAmountMint() const { return m_amount_mint; }

    const std::string& GetDescription() const { return m_description; }
    const wallet::CPubKey& GetNodeId() const { return m_node_id; }

    uint64_t GetCreatedAt() const { return m_created_at; }
    uint64_t GetRelativeExpiry() const { return m_relative_expiry; }
    bool IsExpired() const;

    const std::vector<BlindedPath>& GetPaths() const { return m_paths; }
    const uint256& GetPaymentSecret() const { return m_payment_secret; }

    // For MPP
    CAmount GetMinFinalCltvExpiry() const { return m_min_final_cltv_expiry; }

    // Fallback addresses
    const std::vector<std::string>& GetFallbackAddresses() const {
        return m_fallback_addresses;
    }
    void AddFallbackAddress(const std::string& addr) {
        m_fallback_addresses.push_back(addr);
    }

private:
    uint256 m_offer_id;
    uint256 m_payment_hash;
    uint256 m_payment_secret;

    CAmount m_amount_mint{0};
    std::string m_description;

    wallet::CPubKey m_node_id;
    std::vector<BlindedPath> m_paths;

    uint64_t m_created_at{0};
    uint64_t m_relative_expiry{7200};  // 2 hours default
    uint32_t m_min_final_cltv_expiry{18};

    std::vector<std::string> m_fallback_addresses;

    [[maybe_unused]] uint64_t m_features{0};  // Reserved for future BOLT 12 features
    std::vector<uint8_t> m_signature;

    std::vector<uint8_t> SerializeTLV() const;
};

// ============================================================================
// Offer Manager
// ============================================================================

/**
 * Callback for invoice request handling.
 */
using InvoiceRequestCallback = std::function<
    std::optional<Bolt12Invoice>(const InvoiceRequest&)>;

/**
 * Offer manager for creating and tracking offers.
 */
class OfferManager {
public:
    OfferManager() = default;

    /**
     * Set the node key for signing.
     */
    void SetNodeKey(wallet::CKey&& key) { m_node_key = std::move(key); }

    /**
     * Create a new offer.
     */
    Offer CreateOffer(
        const std::string& description,
        std::optional<CAmount> amount_mint = std::nullopt);

    /**
     * Create a recurring offer.
     */
    Offer CreateRecurringOffer(
        const std::string& description,
        CAmount amount_mint,
        const Recurrence& recurrence);

    /**
     * Register an offer for invoice generation.
     */
    void RegisterOffer(const Offer& offer);

    /**
     * Lookup an offer by ID.
     */
    const Offer* LookupOffer(const uint256& offer_id) const;

    /**
     * Handle an invoice request.
     */
    std::optional<Bolt12Invoice> HandleInvoiceRequest(
        const InvoiceRequest& request);

    /**
     * Set callback for invoice request handling.
     */
    void SetInvoiceRequestCallback(InvoiceRequestCallback callback) {
        m_invoice_callback = std::move(callback);
    }

    /**
     * Get all offers.
     */
    std::vector<const Offer*> GetAllOffers() const;

    /**
     * Remove an offer.
     */
    void RemoveOffer(const uint256& offer_id);

    /**
     * Prune expired offers.
     */
    void PruneExpired();

    /**
     * Store a payment preimage for later verification.
     * @param payment_hash The payment hash (SHA3-256 of preimage)
     * @param preimage The preimage
     * @param offer_id Associated offer ID (optional)
     */
    void StorePreimage(const uint256& payment_hash, const uint256& preimage,
                       const std::optional<uint256>& offer_id = std::nullopt);

    /**
     * Lookup a preimage by payment hash.
     * @param payment_hash The payment hash to look up
     * @return The preimage if found, nullopt otherwise
     */
    std::optional<uint256> LookupPreimage(const uint256& payment_hash) const;

    /**
     * Verify a preimage matches a payment hash.
     * @param payment_hash The expected payment hash
     * @param preimage The preimage to verify
     * @return true if SHA3-256(preimage) == payment_hash
     */
    static bool VerifyPreimage(const uint256& payment_hash, const uint256& preimage);

    /**
     * Remove a preimage (e.g., after payment settled).
     * @param payment_hash The payment hash to remove
     * @return true if removed, false if not found
     */
    bool RemovePreimage(const uint256& payment_hash);

    /**
     * Prune old preimages.
     * @param max_age_seconds Maximum age in seconds (default: 7 days)
     */
    void PrunePreimages(int64_t max_age_seconds = 7 * 24 * 60 * 60);

    /**
     * Get count of stored preimages.
     */
    size_t GetPreimageCount() const;

private:
    wallet::CKey m_node_key;
    std::map<uint256, Offer> m_offers;
    mutable std::mutex m_mutex;

    InvoiceRequestCallback m_invoice_callback;

    /**
     * Stored preimage entry.
     */
    struct PreimageEntry {
        uint256 preimage;
        std::optional<uint256> offer_id;
        int64_t created_time;
    };

    /**
     * Preimage storage: payment_hash -> PreimageEntry.
     */
    std::map<uint256, PreimageEntry> m_preimages;
    mutable std::mutex m_preimages_mutex;

    /**
     * Generate payment hash and preimage.
     */
    std::pair<uint256, uint256> GeneratePaymentCredentials();
};

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * HRP (Human Readable Part) for offer types.
 */
constexpr const char* OFFER_HRP = "lno";
constexpr const char* INVOICE_REQUEST_HRP = "lnr";
constexpr const char* BOLT12_INVOICE_HRP = "lni";

/**
 * Create a blinded path to ourselves.
 *
 * @param node_key Our node key
 * @param introduction_nodes Nodes to use as introduction points
 * @return Blinded path(s) for receiving
 */
std::vector<BlindedPath> CreateReceivePaths(
    const wallet::CKey& node_key,
    const std::vector<wallet::CPubKey>& introduction_nodes);

/**
 * Encrypt recipient data for blinded hop.
 */
std::vector<uint8_t> EncryptRecipientData(
    const BlindedRecipientData& data,
    const uint256& shared_secret);

/**
 * Decrypt recipient data from blinded hop.
 */
std::optional<BlindedRecipientData> DecryptRecipientData(
    const std::vector<uint8_t>& encrypted,
    const uint256& shared_secret);

/**
 * TLV type numbers for BOLT #12.
 */
namespace Bolt12TLV {
    // Offer
    constexpr uint64_t OFFER_CHAINS = 2;
    constexpr uint64_t OFFER_METADATA = 4;
    constexpr uint64_t OFFER_CURRENCY = 6;
    constexpr uint64_t OFFER_AMOUNT = 8;
    constexpr uint64_t OFFER_DESCRIPTION = 10;
    constexpr uint64_t OFFER_FEATURES = 12;
    constexpr uint64_t OFFER_ABSOLUTE_EXPIRY = 14;
    constexpr uint64_t OFFER_PATHS = 16;
    constexpr uint64_t OFFER_ISSUER = 18;
    constexpr uint64_t OFFER_QUANTITY_MIN = 20;
    constexpr uint64_t OFFER_QUANTITY_MAX = 22;
    constexpr uint64_t OFFER_RECURRENCE = 26;
    constexpr uint64_t OFFER_NODE_ID = 30;

    // Invoice request
    constexpr uint64_t INVREQ_METADATA = 0;
    constexpr uint64_t INVREQ_OFFER_ID = 4;
    constexpr uint64_t INVREQ_AMOUNT = 8;
    constexpr uint64_t INVREQ_FEATURES = 12;
    constexpr uint64_t INVREQ_QUANTITY = 32;
    constexpr uint64_t INVREQ_PAYER_ID = 38;
    constexpr uint64_t INVREQ_PAYER_NOTE = 34;
    constexpr uint64_t INVREQ_PATHS = 36;

    // Invoice
    constexpr uint64_t INVOICE_PATHS = 16;
    constexpr uint64_t INVOICE_BLINDEDPAY = 18;
    constexpr uint64_t INVOICE_CREATED_AT = 40;
    constexpr uint64_t INVOICE_RELATIVE_EXPIRY = 42;
    constexpr uint64_t INVOICE_PAYMENT_HASH = 44;
    constexpr uint64_t INVOICE_AMOUNT = 46;
    constexpr uint64_t INVOICE_FALLBACKS = 48;
    constexpr uint64_t INVOICE_FEATURES = 50;
    constexpr uint64_t INVOICE_NODE_ID = 52;

    // Signature
    constexpr uint64_t SIGNATURE = 240;
}

} // namespace lightning

#endif // INTCOIN_LIGHTNING_OFFERS_H
