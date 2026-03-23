// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/offers.h>
#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/hash.h>

#include <ctime>

#include <algorithm>

namespace lightning {

// Helper to hash data with SHA3-256
static void HashSHA3_256(const uint8_t* data, size_t len, uint8_t* out) {
    auto hasher = crypto::CreateSHA3_256();
    hasher->Hash(crypto::ByteSpan{data, len}, crypto::MutableByteSpan{out, 32});
}

// ============================================================================
// Blinded Path
// ============================================================================

BlindedPath BlindedPath::Create(
    const std::vector<wallet::CPubKey>& real_path,
    const std::vector<uint8_t>& session_key) {

    BlindedPath result;
    if (real_path.empty()) {
        return result;
    }

    result.introduction_node_id = real_path[0];

    // Generate blinding key from session key
    std::vector<uint8_t> blinding_seed(32);
    HashSHA3_256(session_key.data(), session_key.size(), blinding_seed.data());

    // Create ephemeral blinding key pair
    wallet::CKey blinding_key;
    blinding_key.MakeNewKey();
    result.blinding_key = blinding_key.GetPubKey();

    // Generate shared secrets and blind each hop
    uint256 prev_shared_secret;
    wallet::CPubKey current_blinding = result.blinding_key;

    for (size_t i = 0; i < real_path.size(); ++i) {
        BlindedHop hop;

        // Derive shared secret: SHA3(blinding_key || hop_pubkey)
        std::vector<uint8_t> ss_input;
        auto blinding_bytes = current_blinding.GetVch();
        auto hop_bytes = real_path[i].GetVch();
        ss_input.insert(ss_input.end(), blinding_bytes.begin(), blinding_bytes.end());
        ss_input.insert(ss_input.end(), hop_bytes.begin(), hop_bytes.end());

        uint256 shared_secret;
        HashSHA3_256(ss_input.data(), ss_input.size(), shared_secret.begin());

        // Blind the node ID
        // blinded_node_id = hop_pubkey + SHA3(shared_secret || "blinded_node_id")
        // For Dilithium5, we use a simpler approach: hash the pubkey with shared secret
        std::vector<uint8_t> blind_input;
        blind_input.insert(blind_input.end(), shared_secret.begin(), shared_secret.end());
        blind_input.insert(blind_input.end(), hop_bytes.begin(), hop_bytes.end());

        std::vector<uint8_t> blinded_id(32);
        HashSHA3_256(blind_input.data(), blind_input.size(), blinded_id.data());

        // Store blinded hop (simplified - real impl would properly blind Dilithium keys)
        hop.blinded_node_id = real_path[i];  // Placeholder

        // Encrypt recipient data
        BlindedRecipientData recipient_data;
        if (i < real_path.size() - 1) {
            recipient_data.next_node_id = real_path[i + 1];
        } else {
            recipient_data.path_id = 0;  // Final hop marker
        }

        hop.encrypted_recipient_data = EncryptRecipientData(recipient_data, shared_secret);
        result.hops.push_back(hop);

        prev_shared_secret = shared_secret;
    }

    return result;
}

std::vector<uint8_t> BlindedRecipientData::Serialize() const {
    std::vector<uint8_t> result;

    // TLV encoding
    if (short_channel_id) {
        result.push_back(2);  // Type
        result.push_back(8);  // Length
        uint64_t scid = short_channel_id->id;
        for (int i = 7; i >= 0; --i) {
            result.push_back((scid >> (i * 8)) & 0xFF);
        }
    }

    if (next_node_id) {
        auto pubkey_bytes = next_node_id->GetVch();
        result.push_back(4);  // Type
        result.push_back(static_cast<uint8_t>(pubkey_bytes.size() & 0xFF));
        result.insert(result.end(), pubkey_bytes.begin(), pubkey_bytes.end());
    }

    if (path_id) {
        result.push_back(6);  // Type
        result.push_back(8);  // Length
        uint64_t id = *path_id;
        for (int i = 7; i >= 0; --i) {
            result.push_back((id >> (i * 8)) & 0xFF);
        }
    }

    return result;
}

std::optional<BlindedRecipientData> BlindedRecipientData::Deserialize(
    const std::vector<uint8_t>& data) {

    BlindedRecipientData result;
    size_t offset = 0;

    while (offset < data.size()) {
        if (offset + 2 > data.size()) break;

        uint8_t type = data[offset++];
        uint8_t length = data[offset++];

        if (offset + length > data.size()) break;

        switch (type) {
            case 2:  // short_channel_id
                if (length == 8) {
                    uint64_t scid = 0;
                    for (int i = 0; i < 8; ++i) {
                        scid = (scid << 8) | data[offset + i];
                    }
                    result.short_channel_id = ShortChannelId(scid);
                }
                break;

            case 4:  // next_node_id
                {
                    std::vector<uint8_t> pubkey_bytes(
                        data.begin() + offset,
                        data.begin() + offset + length);
                    wallet::CPubKey pubkey(pubkey_bytes);
                    if (pubkey.IsValid()) {
                        result.next_node_id = pubkey;
                    }
                }
                break;

            case 6:  // path_id
                if (length == 8) {
                    uint64_t id = 0;
                    for (int i = 0; i < 8; ++i) {
                        id = (id << 8) | data[offset + i];
                    }
                    result.path_id = id;
                }
                break;
        }

        offset += length;
    }

    return result;
}

// ============================================================================
// Offer
// ============================================================================

Offer Offer::CreateSendInvoice(
    const wallet::CKey& node_key,
    const std::string& description,
    std::optional<CAmount> amount_mint,
    const std::string& currency) {

    Offer offer;
    offer.m_type = OfferType::SEND_INVOICE;
    offer.m_description = description;
    offer.m_amount_mint = amount_mint;
    offer.m_currency = currency;
    offer.m_node_id = node_key.GetPubKey();

    offer.ComputeOfferId();
    offer.Sign(node_key);

    return offer;
}

Offer Offer::CreateReceiveInvoice(
    const wallet::CKey& node_key,
    const std::string& description,
    CAmount amount_mint) {

    Offer offer;
    offer.m_type = OfferType::RECEIVE_INVOICE;
    offer.m_description = description;
    offer.m_amount_mint = amount_mint;
    offer.m_currency = "INT";
    offer.m_node_id = node_key.GetPubKey();

    offer.ComputeOfferId();
    offer.Sign(node_key);

    return offer;
}

std::string Offer::Encode() const {
    auto tlv = SerializeTLV();

    // Bech32m encode with "lno" prefix
    // For now, return hex encoding (proper bech32m would be added)
    std::string result = OFFER_HRP;
    result += "1";  // Separator

    static const char* hex = "0123456789abcdef";
    for (uint8_t byte : tlv) {
        result += hex[byte >> 4];
        result += hex[byte & 0xF];
    }

    return result;
}

std::optional<Offer> Offer::Decode(const std::string& encoded) {
    // Check prefix
    if (encoded.substr(0, 4) != "lno1") {
        return std::nullopt;
    }

    // Decode hex (simplified - real impl uses bech32m)
    std::string hex_data = encoded.substr(4);
    std::vector<uint8_t> tlv;

    for (size_t i = 0; i < hex_data.size(); i += 2) {
        if (i + 1 >= hex_data.size()) break;
        char high = hex_data[i];
        char low = hex_data[i + 1];

        auto hex_val = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + c - 'a';
            if (c >= 'A' && c <= 'F') return 10 + c - 'A';
            return -1;
        };

        int h = hex_val(high);
        int l = hex_val(low);
        if (h < 0 || l < 0) return std::nullopt;

        tlv.push_back(static_cast<uint8_t>((h << 4) | l));
    }

    // Parse TLV (simplified)
    Offer offer;
    size_t offset = 0;

    while (offset + 2 <= tlv.size()) {
        uint64_t type = tlv[offset++];
        uint64_t length = tlv[offset++];

        if (offset + length > tlv.size()) break;

        std::vector<uint8_t> value(tlv.begin() + offset, tlv.begin() + offset + length);
        offset += length;

        switch (type) {
            case Bolt12TLV::OFFER_DESCRIPTION:
                offer.m_description = std::string(value.begin(), value.end());
                break;

            case Bolt12TLV::OFFER_AMOUNT:
                if (value.size() >= 8) {
                    CAmount amount = 0;
                    for (size_t i = 0; i < 8; ++i) {
                        amount = (amount << 8) | value[i];
                    }
                    offer.m_amount_mint = amount;
                }
                break;

            case Bolt12TLV::OFFER_CURRENCY:
                offer.m_currency = std::string(value.begin(), value.end());
                break;

            case Bolt12TLV::OFFER_ABSOLUTE_EXPIRY:
                if (value.size() >= 8) {
                    uint64_t expiry = 0;
                    for (size_t i = 0; i < 8; ++i) {
                        expiry = (expiry << 8) | value[i];
                    }
                    offer.m_absolute_expiry = expiry;
                }
                break;

            case Bolt12TLV::OFFER_ISSUER:
                offer.m_issuer = std::string(value.begin(), value.end());
                break;

            case Bolt12TLV::SIGNATURE:
                offer.m_signature = value;
                break;
        }
    }

    offer.ComputeOfferId();
    return offer;
}

bool Offer::Sign(const wallet::CKey& signing_key) {
    auto tlv = SerializeTLV();

    // Compute signature hash
    uint256 sighash;
    HashSHA3_256(tlv.data(), tlv.size(), sighash.begin());

    // Sign
    return signing_key.Sign(sighash, m_signature);
}

bool Offer::Verify() const {
    if (m_signature.empty() || !m_node_id.IsValid()) {
        return false;
    }

    auto tlv = SerializeTLV();
    uint256 sighash;
    HashSHA3_256(tlv.data(), tlv.size(), sighash.begin());

    return m_node_id.Verify(sighash, m_signature);
}

bool Offer::IsExpired() const {
    if (!m_absolute_expiry) {
        return false;
    }
    return static_cast<uint64_t>(std::time(nullptr)) > *m_absolute_expiry;
}

void Offer::ComputeOfferId() {
    auto tlv = SerializeTLV();
    HashSHA3_256(tlv.data(), tlv.size(), m_offer_id.begin());
}

std::vector<uint8_t> Offer::SerializeTLV() const {
    std::vector<uint8_t> result;

    auto write_tlv = [&](uint64_t type, const std::vector<uint8_t>& value) {
        // BigSize encoding (simplified - assumes type/length < 253)
        result.push_back(static_cast<uint8_t>(type));
        result.push_back(static_cast<uint8_t>(value.size()));
        result.insert(result.end(), value.begin(), value.end());
    };

    // Description
    if (!m_description.empty()) {
        write_tlv(Bolt12TLV::OFFER_DESCRIPTION,
            std::vector<uint8_t>(m_description.begin(), m_description.end()));
    }

    // Amount
    if (m_amount_mint) {
        std::vector<uint8_t> amount_bytes(8);
        CAmount amount = *m_amount_mint;
        for (int i = 7; i >= 0; --i) {
            amount_bytes[7 - i] = (amount >> (i * 8)) & 0xFF;
        }
        write_tlv(Bolt12TLV::OFFER_AMOUNT, amount_bytes);
    }

    // Currency
    if (!m_currency.empty() && m_currency != "INT") {
        write_tlv(Bolt12TLV::OFFER_CURRENCY,
            std::vector<uint8_t>(m_currency.begin(), m_currency.end()));
    }

    // Absolute expiry
    if (m_absolute_expiry) {
        std::vector<uint8_t> expiry_bytes(8);
        uint64_t expiry = *m_absolute_expiry;
        for (int i = 7; i >= 0; --i) {
            expiry_bytes[7 - i] = (expiry >> (i * 8)) & 0xFF;
        }
        write_tlv(Bolt12TLV::OFFER_ABSOLUTE_EXPIRY, expiry_bytes);
    }

    // Issuer
    if (!m_issuer.empty()) {
        write_tlv(Bolt12TLV::OFFER_ISSUER,
            std::vector<uint8_t>(m_issuer.begin(), m_issuer.end()));
    }

    // Node ID
    if (m_node_id.IsValid()) {
        auto pubkey_bytes = m_node_id.GetVch();
        write_tlv(Bolt12TLV::OFFER_NODE_ID, pubkey_bytes);
    }

    // Features
    if (m_features != 0) {
        std::vector<uint8_t> feat_bytes(8);
        for (int i = 7; i >= 0; --i) {
            feat_bytes[7 - i] = (m_features >> (i * 8)) & 0xFF;
        }
        write_tlv(Bolt12TLV::OFFER_FEATURES, feat_bytes);
    }

    return result;
}

// ============================================================================
// Invoice Request
// ============================================================================

InvoiceRequest InvoiceRequest::Create(
    const Offer& offer,
    const wallet::CKey& payer_key,
    std::optional<CAmount> amount_mint,
    std::optional<uint64_t> quantity) {

    InvoiceRequest request;
    request.m_offer_id = offer.GetOfferId();
    request.m_payer_id = payer_key.GetPubKey();
    request.m_amount_mint = amount_mint ? amount_mint : offer.GetAmountMint();
    request.m_quantity = quantity;

    request.Sign(payer_key);
    return request;
}

InvoiceRequest InvoiceRequest::CreateRecurring(
    const Offer& offer,
    const wallet::CKey& payer_key,
    uint32_t recurrence_counter,
    uint64_t recurrence_start) {

    InvoiceRequest request;
    request.m_offer_id = offer.GetOfferId();
    request.m_payer_id = payer_key.GetPubKey();
    request.m_amount_mint = offer.GetAmountMint();
    request.m_recurrence_counter = recurrence_counter;
    request.m_recurrence_start = recurrence_start;

    request.Sign(payer_key);
    return request;
}

std::string InvoiceRequest::Encode() const {
    auto tlv = SerializeTLV();

    std::string result = INVOICE_REQUEST_HRP;
    result += "1";

    static const char* hex = "0123456789abcdef";
    for (uint8_t byte : tlv) {
        result += hex[byte >> 4];
        result += hex[byte & 0xF];
    }

    return result;
}

std::optional<InvoiceRequest> InvoiceRequest::Decode(const std::string& encoded) {
    if (encoded.substr(0, 4) != "lnr1") {
        return std::nullopt;
    }

    // Similar decoding logic as Offer
    InvoiceRequest request;
    // ... (TLV parsing would go here)

    return request;
}

bool InvoiceRequest::Sign(const wallet::CKey& payer_key) {
    auto tlv = SerializeTLV();
    uint256 sighash;
    HashSHA3_256(tlv.data(), tlv.size(), sighash.begin());
    return payer_key.Sign(sighash, m_signature);
}

bool InvoiceRequest::Verify() const {
    if (m_signature.empty() || !m_payer_id.IsValid()) {
        return false;
    }

    auto tlv = SerializeTLV();
    uint256 sighash;
    HashSHA3_256(tlv.data(), tlv.size(), sighash.begin());

    return m_payer_id.Verify(sighash, m_signature);
}

std::vector<uint8_t> InvoiceRequest::SerializeTLV() const {
    std::vector<uint8_t> result;

    auto write_tlv = [&](uint64_t type, const std::vector<uint8_t>& value) {
        result.push_back(static_cast<uint8_t>(type));
        result.push_back(static_cast<uint8_t>(value.size()));
        result.insert(result.end(), value.begin(), value.end());
    };

    // Offer ID
    write_tlv(Bolt12TLV::INVREQ_OFFER_ID,
        std::vector<uint8_t>(m_offer_id.begin(), m_offer_id.end()));

    // Amount
    if (m_amount_mint) {
        std::vector<uint8_t> amount_bytes(8);
        CAmount amount = *m_amount_mint;
        for (int i = 7; i >= 0; --i) {
            amount_bytes[7 - i] = (amount >> (i * 8)) & 0xFF;
        }
        write_tlv(Bolt12TLV::INVREQ_AMOUNT, amount_bytes);
    }

    // Payer ID
    auto pubkey_bytes = m_payer_id.GetVch();
    write_tlv(Bolt12TLV::INVREQ_PAYER_ID, pubkey_bytes);

    // Payer note
    if (!m_payer_note.empty()) {
        write_tlv(Bolt12TLV::INVREQ_PAYER_NOTE,
            std::vector<uint8_t>(m_payer_note.begin(), m_payer_note.end()));
    }

    return result;
}

// ============================================================================
// BOLT 12 Invoice
// ============================================================================

Bolt12Invoice Bolt12Invoice::Create(
    const InvoiceRequest& request,
    const wallet::CKey& payee_key,
    const uint256& payment_hash,
    uint64_t created_at) {

    Bolt12Invoice invoice;
    invoice.m_offer_id = request.GetOfferId();
    invoice.m_payment_hash = payment_hash;
    invoice.m_amount_mint = request.GetAmountMint().value_or(0);
    invoice.m_created_at = created_at;
    invoice.m_node_id = payee_key.GetPubKey();

    // Generate payment secret
    std::vector<uint8_t> secret_input;
    secret_input.insert(secret_input.end(),
        payment_hash.begin(), payment_hash.end());
    uint64_t time = created_at;
    for (int i = 7; i >= 0; --i) {
        secret_input.push_back((time >> (i * 8)) & 0xFF);
    }
    HashSHA3_256(secret_input.data(), secret_input.size(),
        invoice.m_payment_secret.begin());

    invoice.Sign(payee_key);
    return invoice;
}

Bolt12Invoice Bolt12Invoice::CreateFromOffer(
    const Offer& offer,
    const wallet::CKey& payee_key,
    const uint256& payment_hash,
    CAmount amount_mint,
    uint64_t created_at) {

    Bolt12Invoice invoice;
    invoice.m_offer_id = offer.GetOfferId();
    invoice.m_payment_hash = payment_hash;
    invoice.m_amount_mint = amount_mint;
    invoice.m_description = offer.GetDescription();
    invoice.m_created_at = created_at;
    invoice.m_node_id = payee_key.GetPubKey();
    invoice.m_paths = offer.GetPaths();

    // Generate payment secret
    std::vector<uint8_t> secret_input;
    secret_input.insert(secret_input.end(),
        payment_hash.begin(), payment_hash.end());
    uint64_t time = created_at;
    for (int i = 7; i >= 0; --i) {
        secret_input.push_back((time >> (i * 8)) & 0xFF);
    }
    HashSHA3_256(secret_input.data(), secret_input.size(),
        invoice.m_payment_secret.begin());

    invoice.Sign(payee_key);
    return invoice;
}

std::string Bolt12Invoice::Encode() const {
    auto tlv = SerializeTLV();

    std::string result = BOLT12_INVOICE_HRP;
    result += "1";

    static const char* hex = "0123456789abcdef";
    for (uint8_t byte : tlv) {
        result += hex[byte >> 4];
        result += hex[byte & 0xF];
    }

    return result;
}

std::optional<Bolt12Invoice> Bolt12Invoice::Decode(const std::string& encoded) {
    if (encoded.substr(0, 4) != "lni1") {
        return std::nullopt;
    }

    Bolt12Invoice invoice;
    // ... TLV parsing

    return invoice;
}

bool Bolt12Invoice::Sign(const wallet::CKey& payee_key) {
    auto tlv = SerializeTLV();
    uint256 sighash;
    HashSHA3_256(tlv.data(), tlv.size(), sighash.begin());
    return payee_key.Sign(sighash, m_signature);
}

bool Bolt12Invoice::Verify() const {
    if (m_signature.empty() || !m_node_id.IsValid()) {
        return false;
    }

    auto tlv = SerializeTLV();
    uint256 sighash;
    HashSHA3_256(tlv.data(), tlv.size(), sighash.begin());

    return m_node_id.Verify(sighash, m_signature);
}

bool Bolt12Invoice::IsExpired() const {
    return static_cast<uint64_t>(std::time(nullptr)) > m_created_at + m_relative_expiry;
}

std::vector<uint8_t> Bolt12Invoice::SerializeTLV() const {
    std::vector<uint8_t> result;

    auto write_tlv = [&](uint64_t type, const std::vector<uint8_t>& value) {
        result.push_back(static_cast<uint8_t>(type));
        result.push_back(static_cast<uint8_t>(value.size()));
        result.insert(result.end(), value.begin(), value.end());
    };

    // Created at
    {
        std::vector<uint8_t> time_bytes(8);
        for (int i = 7; i >= 0; --i) {
            time_bytes[7 - i] = (m_created_at >> (i * 8)) & 0xFF;
        }
        write_tlv(Bolt12TLV::INVOICE_CREATED_AT, time_bytes);
    }

    // Payment hash
    write_tlv(Bolt12TLV::INVOICE_PAYMENT_HASH,
        std::vector<uint8_t>(m_payment_hash.begin(), m_payment_hash.end()));

    // Amount
    {
        std::vector<uint8_t> amount_bytes(8);
        for (int i = 7; i >= 0; --i) {
            amount_bytes[7 - i] = (m_amount_mint >> (i * 8)) & 0xFF;
        }
        write_tlv(Bolt12TLV::INVOICE_AMOUNT, amount_bytes);
    }

    // Node ID
    auto pubkey_bytes = m_node_id.GetVch();
    write_tlv(Bolt12TLV::INVOICE_NODE_ID, pubkey_bytes);

    return result;
}

// ============================================================================
// Offer Manager
// ============================================================================

Offer OfferManager::CreateOffer(
    const std::string& description,
    std::optional<CAmount> amount_mint) {

    Offer offer = Offer::CreateSendInvoice(
        m_node_key, description, amount_mint);

    std::lock_guard<std::mutex> lock(m_mutex);
    m_offers[offer.GetOfferId()] = offer;

    return offer;
}

Offer OfferManager::CreateRecurringOffer(
    const std::string& description,
    CAmount amount_mint,
    const Recurrence& recurrence) {

    Offer offer = Offer::CreateSendInvoice(
        m_node_key, description, amount_mint);
    offer.SetRecurrence(recurrence);
    offer.Sign(m_node_key);

    std::lock_guard<std::mutex> lock(m_mutex);
    m_offers[offer.GetOfferId()] = offer;

    return offer;
}

void OfferManager::RegisterOffer(const Offer& offer) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_offers[offer.GetOfferId()] = offer;
}

const Offer* OfferManager::LookupOffer(const uint256& offer_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_offers.find(offer_id);
    if (it != m_offers.end()) {
        return &it->second;
    }
    return nullptr;
}

std::optional<Bolt12Invoice> OfferManager::HandleInvoiceRequest(
    const InvoiceRequest& request) {

    // Verify request
    if (!request.Verify()) {
        return std::nullopt;
    }

    // Find offer
    const Offer* offer = LookupOffer(request.GetOfferId());
    if (!offer) {
        return std::nullopt;
    }

    // Check offer validity
    if (offer->IsExpired()) {
        return std::nullopt;
    }

    // Use callback if set
    if (m_invoice_callback) {
        return m_invoice_callback(request);
    }

    // Generate invoice
    // Note: preimage should be stored for payment verification (TODO)
    auto [payment_hash, preimage] = GeneratePaymentCredentials();
    (void)preimage;  // Suppress unused warning - will be used for payment verification

    return Bolt12Invoice::Create(
        request, m_node_key, payment_hash, std::time(nullptr));
}

std::vector<const Offer*> OfferManager::GetAllOffers() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<const Offer*> result;

    for (const auto& [id, offer] : m_offers) {
        result.push_back(&offer);
    }

    return result;
}

void OfferManager::RemoveOffer(const uint256& offer_id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_offers.erase(offer_id);
}

void OfferManager::PruneExpired() {
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto it = m_offers.begin(); it != m_offers.end();) {
        if (it->second.IsExpired()) {
            it = m_offers.erase(it);
        } else {
            ++it;
        }
    }
}

std::pair<uint256, uint256> OfferManager::GeneratePaymentCredentials() {
    // Generate random preimage
    std::vector<uint8_t> preimage_bytes(32);
    crypto::GetRandomBytes(crypto::MutableByteSpan{preimage_bytes.data(), preimage_bytes.size()});
    uint256 preimage;
    std::copy(preimage_bytes.begin(), preimage_bytes.end(), preimage.begin());

    // Compute payment hash
    uint256 payment_hash;
    HashSHA3_256(preimage.begin(), 32, payment_hash.begin());

    return {payment_hash, preimage};
}

// ============================================================================
// Utility Functions
// ============================================================================

std::vector<BlindedPath> CreateReceivePaths(
    const wallet::CKey& node_key,
    const std::vector<wallet::CPubKey>& introduction_nodes) {

    std::vector<BlindedPath> paths;

    for (const auto& intro_node : introduction_nodes) {
        std::vector<wallet::CPubKey> real_path = {intro_node, node_key.GetPubKey()};

        std::vector<uint8_t> session_key(32);
        crypto::GetRandomBytes(crypto::MutableByteSpan{session_key.data(), session_key.size()});

        paths.push_back(BlindedPath::Create(real_path, session_key));
    }

    return paths;
}

std::vector<uint8_t> EncryptRecipientData(
    const BlindedRecipientData& data,
    const uint256& shared_secret) {

    auto plaintext = data.Serialize();

    // Derive encryption key from shared secret
    uint256 encryption_key;
    std::vector<uint8_t> key_input;
    key_input.insert(key_input.end(), shared_secret.begin(), shared_secret.end());
    std::string label = "blinded_path_encryption";
    key_input.insert(key_input.end(), label.begin(), label.end());
    HashSHA3_256(key_input.data(), key_input.size(), encryption_key.begin());

    // Encrypt with ChaCha20-Poly1305
    auto aead = crypto::CreateChaCha20Poly1305();
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    std::array<uint8_t, 12> nonce{};  // Zero nonce (single use key)

    aead->Encrypt(
        crypto::ByteSpan{encryption_key.begin(), 32},
        crypto::ByteSpan{nonce.data(), nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{plaintext.data(), plaintext.size()},
        crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    return ciphertext;
}

std::optional<BlindedRecipientData> DecryptRecipientData(
    const std::vector<uint8_t>& encrypted,
    const uint256& shared_secret) {

    auto aead = crypto::CreateChaCha20Poly1305();

    if (encrypted.size() < aead->TagSize()) {
        return std::nullopt;
    }

    // Derive decryption key
    uint256 decryption_key;
    std::vector<uint8_t> key_input;
    key_input.insert(key_input.end(), shared_secret.begin(), shared_secret.end());
    std::string label = "blinded_path_encryption";
    key_input.insert(key_input.end(), label.begin(), label.end());
    HashSHA3_256(key_input.data(), key_input.size(), decryption_key.begin());

    // Decrypt
    std::vector<uint8_t> plaintext(encrypted.size() - aead->TagSize());
    std::array<uint8_t, 12> nonce{};

    auto result = aead->Decrypt(
        crypto::ByteSpan{decryption_key.begin(), 32},
        crypto::ByteSpan{nonce.data(), nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{encrypted.data(), encrypted.size()},
        crypto::MutableByteSpan{plaintext.data(), plaintext.size()});

    if (result != crypto::CryptoError::OK) {
        return std::nullopt;
    }

    return BlindedRecipientData::Deserialize(plaintext);
}

// ============================================================================
// Recurrence
// ============================================================================

std::optional<uint64_t> Recurrence::GetNextPaymentTime(uint32_t current) const {
    if (limit && current >= *limit) {
        return std::nullopt;
    }

    uint64_t base_time = start.value_or(0);
    uint64_t interval_seconds = 0;

    switch (interval) {
        case RecurrenceInterval::SECONDS:
            interval_seconds = period;
            break;
        case RecurrenceInterval::DAYS:
            interval_seconds = period * 86400ULL;
            break;
        case RecurrenceInterval::WEEKS:
            interval_seconds = period * 604800ULL;
            break;
        case RecurrenceInterval::MONTHS:
            interval_seconds = period * 2629746ULL;  // Average month
            break;
        case RecurrenceInterval::YEARS:
            interval_seconds = period * 31556952ULL;  // Average year
            break;
    }

    return base_time + (current * interval_seconds);
}

bool Recurrence::IsInPaymentWindow(uint32_t payment_number, uint64_t current_time) const {
    auto payment_time = GetNextPaymentTime(payment_number);
    if (!payment_time) {
        return false;
    }

    uint64_t window_start = *payment_time - paywindow_start.value_or(0);
    uint64_t window_end = *payment_time + paywindow_end.value_or(86400);

    return current_time >= window_start && current_time <= window_end;
}

} // namespace lightning
