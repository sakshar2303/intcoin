// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/offers.h>
#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/hash.h>

#include <algorithm>
#include <cstring>
#include <ctime>

namespace lightning {

// Helper to hash data with SHA3-256
static void HashSHA3_256(const uint8_t* data, size_t len, uint8_t* out) {
    auto hasher = crypto::CreateSHA3_256();
    hasher->Hash(crypto::ByteSpan{data, len}, crypto::MutableByteSpan{out, 32});
}

// ============================================================================
// INTcoin Chain Hash (for cross-chain protection)
// ============================================================================

// INTcoin mainnet genesis block hash - used to identify the chain
// This prevents Bitcoin BOLT 12 offers from being confused with INTcoin offers
static const uint256 INTCOIN_CHAIN_HASH = []() {
    uint256 hash;
    // Genesis hash: 0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88
    static const char* hex = "0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88";
    for (int i = 0; i < 32; ++i) {
        auto hex_val = [](char c) -> uint8_t {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + c - 'a';
            return 0;
        };
        hash.begin()[i] = (hex_val(hex[i*2]) << 4) | hex_val(hex[i*2 + 1]);
    }
    return hash;
}();

// Bitcoin mainnet chain hash (for rejection)
static const uint256 BITCOIN_CHAIN_HASH = []() {
    uint256 hash;
    // Bitcoin genesis: 000000000019d6689c085ae165831e934ff763ae46a2a6c172b3f1b60a8ce26f
    static const char* hex = "000000000019d6689c085ae165831e934ff763ae46a2a6c172b3f1b60a8ce26f";
    for (int i = 0; i < 32; ++i) {
        auto hex_val = [](char c) -> uint8_t {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + c - 'a';
            return 0;
        };
        hash.begin()[i] = (hex_val(hex[i*2]) << 4) | hex_val(hex[i*2 + 1]);
    }
    return hash;
}();

// Check if a chain hash is valid for INTcoin
static bool IsValidChainHash(const uint256& hash) {
    // Accept INTcoin chain hash or empty (defaults to INTcoin)
    return hash == INTCOIN_CHAIN_HASH || hash.IsNull();
}

// Check if a chain hash is explicitly from another chain (reject)
static bool IsForeignChainHash(const uint256& hash) {
    // Reject known foreign chain hashes
    return hash == BITCOIN_CHAIN_HASH;
}

// ============================================================================
// Bech32m Encoding (BOLT #12, BIP-350)
// ============================================================================

// INTcoin-specific: We use Bech32m for BOLT 12 offers/invoices
// with prefixes: lno (offer), lnr (invoice request), lni (BOLT 12 invoice)

constexpr char BECH32M_CHARSET[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
constexpr uint32_t BECH32M_CONST = 0x2bc830a3;  // Bech32m magic constant

static uint32_t Bech32mPolymod(const std::vector<uint8_t>& values) {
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

static std::vector<uint8_t> Bech32mHrpExpand(const std::string& hrp) {
    std::vector<uint8_t> ret;
    for (char c : hrp) {
        ret.push_back(static_cast<uint8_t>(c) >> 5);
    }
    ret.push_back(0);
    for (char c : hrp) {
        ret.push_back(static_cast<uint8_t>(c) & 0x1f);
    }
    return ret;
}

static std::vector<uint8_t> Bech32mCreateChecksum(const std::string& hrp, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> values = Bech32mHrpExpand(hrp);
    values.insert(values.end(), data.begin(), data.end());
    values.insert(values.end(), 6, 0);

    uint32_t polymod = Bech32mPolymod(values) ^ BECH32M_CONST;

    std::vector<uint8_t> checksum(6);
    for (size_t i = 0; i < 6; ++i) {
        checksum[i] = (polymod >> (5 * (5 - i))) & 0x1f;
    }
    return checksum;
}

static bool Bech32mVerifyChecksum(const std::string& hrp, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> values = Bech32mHrpExpand(hrp);
    values.insert(values.end(), data.begin(), data.end());
    return Bech32mPolymod(values) == BECH32M_CONST;
}

static std::vector<uint8_t> ConvertTo5Bit(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> ret;
    int acc = 0;
    int bits = 0;
    for (uint8_t value : data) {
        acc = (acc << 8) | value;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            ret.push_back((acc >> bits) & 0x1f);
        }
    }
    if (bits > 0) {
        ret.push_back((acc << (5 - bits)) & 0x1f);
    }
    return ret;
}

static bool ConvertFrom5Bit(const std::vector<uint8_t>& data, std::vector<uint8_t>& out) {
    int acc = 0;
    int bits = 0;
    out.clear();
    for (uint8_t value : data) {
        if (value >= 32) return false;
        acc = (acc << 5) | value;
        bits += 5;
        while (bits >= 8) {
            bits -= 8;
            out.push_back((acc >> bits) & 0xff);
        }
    }
    return true;
}

// Encode bytes to Bech32m string
static std::string Bech32mEncode(const std::string& hrp, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> data5bit = ConvertTo5Bit(data);
    std::vector<uint8_t> checksum = Bech32mCreateChecksum(hrp, data5bit);

    std::string result = hrp + '1';
    for (uint8_t c : data5bit) {
        result += BECH32M_CHARSET[c];
    }
    for (uint8_t c : checksum) {
        result += BECH32M_CHARSET[c];
    }
    return result;
}

// Decode Bech32m string to bytes
static bool Bech32mDecode(const std::string& str, std::string& hrp, std::vector<uint8_t>& data) {
    // Find separator
    auto sep = str.rfind('1');
    if (sep == std::string::npos || sep == 0 || sep + 7 > str.size()) {
        return false;
    }

    hrp = str.substr(0, sep);

    // Decode data part
    std::vector<uint8_t> data5bit;
    for (size_t i = sep + 1; i < str.size(); ++i) {
        char c = str[i];
        const char* p = std::strchr(BECH32M_CHARSET, c);
        if (!p) {
            // Try lowercase
            if (c >= 'A' && c <= 'Z') {
                c = c - 'A' + 'a';
                p = std::strchr(BECH32M_CHARSET, c);
            }
            if (!p) return false;
        }
        data5bit.push_back(static_cast<uint8_t>(p - BECH32M_CHARSET));
    }

    // Verify checksum
    if (!Bech32mVerifyChecksum(hrp, data5bit)) {
        return false;
    }

    // Remove checksum (last 6 characters)
    data5bit.resize(data5bit.size() - 6);

    // Convert to 8-bit
    return ConvertFrom5Bit(data5bit, data);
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

        // Compute blinded node identifier
        // blinded_id = SHA3-256(shared_secret || SHA3-256(node_pubkey))
        // This creates a compact 32-byte identifier that:
        // 1. Is deterministic (same inputs produce same output)
        // 2. Is unlinkable to node_pubkey without shared_secret
        // 3. Can be verified by the receiving node

        // First, hash the pubkey to a fixed 32-byte value
        uint256 pubkey_hash;
        HashSHA3_256(hop_bytes.data(), hop_bytes.size(), pubkey_hash.begin());

        // Then combine with shared secret for the blinded ID
        std::vector<uint8_t> blind_input;
        blind_input.insert(blind_input.end(), shared_secret.begin(), shared_secret.end());
        blind_input.insert(blind_input.end(), pubkey_hash.begin(), pubkey_hash.end());

        // Compute the blinded node identifier
        HashSHA3_256(blind_input.data(), blind_input.size(), hop.blinded_node_id.data());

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

    // Bech32m encode with "lno" prefix (BOLT #12)
    return Bech32mEncode(OFFER_HRP, tlv);
}

std::optional<Offer> Offer::Decode(const std::string& encoded) {
    // Decode Bech32m
    std::string hrp;
    std::vector<uint8_t> tlv;

    if (!Bech32mDecode(encoded, hrp, tlv)) {
        return std::nullopt;
    }

    // Verify prefix
    if (hrp != OFFER_HRP) {
        return std::nullopt;
    }

    // BigSize decoding helper (BOLT TLV format)
    auto read_bigsize = [&tlv](size_t& offset) -> std::optional<uint64_t> {
        if (offset >= tlv.size()) return std::nullopt;
        uint8_t first = tlv[offset++];
        if (first < 253) {
            return first;
        } else if (first == 0xFD) {
            if (offset + 2 > tlv.size()) return std::nullopt;
            uint64_t val = (static_cast<uint64_t>(tlv[offset]) << 8) |
                            static_cast<uint64_t>(tlv[offset + 1]);
            offset += 2;
            return val;
        } else if (first == 0xFE) {
            if (offset + 4 > tlv.size()) return std::nullopt;
            uint64_t val = (static_cast<uint64_t>(tlv[offset]) << 24) |
                           (static_cast<uint64_t>(tlv[offset + 1]) << 16) |
                           (static_cast<uint64_t>(tlv[offset + 2]) << 8) |
                            static_cast<uint64_t>(tlv[offset + 3]);
            offset += 4;
            return val;
        } else {  // 0xFF
            if (offset + 8 > tlv.size()) return std::nullopt;
            uint64_t val = 0;
            for (int i = 0; i < 8; ++i) {
                val = (val << 8) | static_cast<uint64_t>(tlv[offset + i]);
            }
            offset += 8;
            return val;
        }
    };

    // Parse TLV
    Offer offer;
    size_t offset = 0;
    bool has_valid_chain = false;

    while (offset < tlv.size()) {
        auto type_opt = read_bigsize(offset);
        if (!type_opt) break;
        uint64_t type = *type_opt;

        auto length_opt = read_bigsize(offset);
        if (!length_opt) break;
        uint64_t length = *length_opt;

        if (offset + length > tlv.size()) break;

        std::vector<uint8_t> value(tlv.begin() + offset, tlv.begin() + offset + length);
        offset += length;

        switch (type) {
            case Bolt12TLV::OFFER_CHAINS:
                // Validate chain hash (cross-chain protection)
                if (value.size() == 32) {
                    uint256 chain_hash;
                    std::copy(value.begin(), value.end(), chain_hash.begin());

                    // Reject known foreign chains (e.g., Bitcoin)
                    if (IsForeignChainHash(chain_hash)) {
                        return std::nullopt;  // Reject Bitcoin offers
                    }

                    // Accept INTcoin chain hash
                    if (IsValidChainHash(chain_hash)) {
                        has_valid_chain = true;
                    }
                }
                break;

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

    // Require valid chain hash for safety
    // Offers without chain hash are rejected to prevent cross-chain confusion
    if (!has_valid_chain) {
        return std::nullopt;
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

    // BigSize encoding helper (BOLT TLV format)
    auto write_bigsize = [&](uint64_t value) {
        if (value < 253) {
            result.push_back(static_cast<uint8_t>(value));
        } else if (value <= 0xFFFF) {
            result.push_back(0xFD);
            result.push_back(static_cast<uint8_t>(value >> 8));
            result.push_back(static_cast<uint8_t>(value & 0xFF));
        } else if (value <= 0xFFFFFFFF) {
            result.push_back(0xFE);
            result.push_back(static_cast<uint8_t>(value >> 24));
            result.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
            result.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
            result.push_back(static_cast<uint8_t>(value & 0xFF));
        } else {
            result.push_back(0xFF);
            for (int i = 7; i >= 0; --i) {
                result.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
            }
        }
    };

    auto write_tlv = [&](uint64_t type, const std::vector<uint8_t>& value) {
        write_bigsize(type);
        write_bigsize(value.size());
        result.insert(result.end(), value.begin(), value.end());
    };

    // Chain hash (REQUIRED for cross-chain protection)
    // This ensures INTcoin offers cannot be confused with Bitcoin offers
    write_tlv(Bolt12TLV::OFFER_CHAINS,
        std::vector<uint8_t>(INTCOIN_CHAIN_HASH.begin(), INTCOIN_CHAIN_HASH.end()));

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

    // Bech32m encode with "lnr" prefix (BOLT #12)
    return Bech32mEncode(INVOICE_REQUEST_HRP, tlv);
}

std::optional<InvoiceRequest> InvoiceRequest::Decode(const std::string& encoded) {
    // Decode Bech32m
    std::string hrp;
    std::vector<uint8_t> tlv;

    if (!Bech32mDecode(encoded, hrp, tlv)) {
        return std::nullopt;
    }

    // Verify prefix
    if (hrp != INVOICE_REQUEST_HRP) {
        return std::nullopt;
    }

    // Parse TLV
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

    // BigSize encoding helper (BOLT TLV format)
    auto write_bigsize = [&](uint64_t value) {
        if (value < 253) {
            result.push_back(static_cast<uint8_t>(value));
        } else if (value <= 0xFFFF) {
            result.push_back(0xFD);
            result.push_back(static_cast<uint8_t>(value >> 8));
            result.push_back(static_cast<uint8_t>(value & 0xFF));
        } else if (value <= 0xFFFFFFFF) {
            result.push_back(0xFE);
            result.push_back(static_cast<uint8_t>(value >> 24));
            result.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
            result.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
            result.push_back(static_cast<uint8_t>(value & 0xFF));
        } else {
            result.push_back(0xFF);
            for (int i = 7; i >= 0; --i) {
                result.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
            }
        }
    };

    auto write_tlv = [&](uint64_t type, const std::vector<uint8_t>& value) {
        write_bigsize(type);
        write_bigsize(value.size());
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

    // Bech32m encode with "lni" prefix (BOLT #12)
    return Bech32mEncode(BOLT12_INVOICE_HRP, tlv);
}

std::optional<Bolt12Invoice> Bolt12Invoice::Decode(const std::string& encoded) {
    // Decode Bech32m
    std::string hrp;
    std::vector<uint8_t> tlv;

    if (!Bech32mDecode(encoded, hrp, tlv)) {
        return std::nullopt;
    }

    // Verify prefix
    if (hrp != BOLT12_INVOICE_HRP) {
        return std::nullopt;
    }

    Bolt12Invoice invoice;

    // BigSize decoding helper (BOLT TLV format)
    auto read_bigsize = [&tlv](size_t& offset) -> std::optional<uint64_t> {
        if (offset >= tlv.size()) return std::nullopt;
        uint8_t first = tlv[offset++];
        if (first < 253) {
            return first;
        } else if (first == 0xFD) {
            if (offset + 2 > tlv.size()) return std::nullopt;
            uint64_t val = (static_cast<uint64_t>(tlv[offset]) << 8) |
                            static_cast<uint64_t>(tlv[offset + 1]);
            offset += 2;
            return val;
        } else if (first == 0xFE) {
            if (offset + 4 > tlv.size()) return std::nullopt;
            uint64_t val = (static_cast<uint64_t>(tlv[offset]) << 24) |
                           (static_cast<uint64_t>(tlv[offset + 1]) << 16) |
                           (static_cast<uint64_t>(tlv[offset + 2]) << 8) |
                            static_cast<uint64_t>(tlv[offset + 3]);
            offset += 4;
            return val;
        } else {  // 0xFF
            if (offset + 8 > tlv.size()) return std::nullopt;
            uint64_t val = 0;
            for (int i = 0; i < 8; ++i) {
                val = (val << 8) | static_cast<uint64_t>(tlv[offset + i]);
            }
            offset += 8;
            return val;
        }
    };

    // Parse TLV
    size_t offset = 0;
    while (offset < tlv.size()) {
        auto type_opt = read_bigsize(offset);
        if (!type_opt) break;
        uint64_t type = *type_opt;

        auto length_opt = read_bigsize(offset);
        if (!length_opt) break;
        uint64_t length = *length_opt;

        if (offset + length > tlv.size()) break;

        std::vector<uint8_t> value(tlv.begin() + offset, tlv.begin() + offset + length);
        offset += length;

        switch (type) {
            case Bolt12TLV::INVOICE_PAYMENT_HASH:
                if (value.size() == 32) {
                    std::copy(value.begin(), value.end(), invoice.m_payment_hash.begin());
                }
                break;

            case Bolt12TLV::INVOICE_AMOUNT:
                if (value.size() >= 8) {
                    CAmount amount = 0;
                    for (size_t i = 0; i < 8; ++i) {
                        amount = (amount << 8) | value[i];
                    }
                    invoice.m_amount_mint = amount;
                }
                break;

            case Bolt12TLV::INVOICE_CREATED_AT:
                if (value.size() >= 8) {
                    uint64_t ts = 0;
                    for (size_t i = 0; i < 8; ++i) {
                        ts = (ts << 8) | value[i];
                    }
                    invoice.m_created_at = ts;
                }
                break;

            case Bolt12TLV::INVOICE_RELATIVE_EXPIRY:
                if (value.size() >= 8) {
                    uint64_t expiry = 0;
                    for (size_t i = 0; i < 8; ++i) {
                        expiry = (expiry << 8) | value[i];
                    }
                    invoice.m_relative_expiry = expiry;
                }
                break;

            case Bolt12TLV::SIGNATURE:
                invoice.m_signature = value;
                break;
        }
    }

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

    // BigSize encoding helper (BOLT TLV format)
    auto write_bigsize = [&](uint64_t value) {
        if (value < 253) {
            result.push_back(static_cast<uint8_t>(value));
        } else if (value <= 0xFFFF) {
            result.push_back(0xFD);
            result.push_back(static_cast<uint8_t>(value >> 8));
            result.push_back(static_cast<uint8_t>(value & 0xFF));
        } else if (value <= 0xFFFFFFFF) {
            result.push_back(0xFE);
            result.push_back(static_cast<uint8_t>(value >> 24));
            result.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
            result.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
            result.push_back(static_cast<uint8_t>(value & 0xFF));
        } else {
            result.push_back(0xFF);
            for (int i = 7; i >= 0; --i) {
                result.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
            }
        }
    };

    auto write_tlv = [&](uint64_t type, const std::vector<uint8_t>& value) {
        write_bigsize(type);
        write_bigsize(value.size());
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

    // Generate invoice credentials
    auto [payment_hash, preimage] = GeneratePaymentCredentials();

    // Store preimage for payment verification when HTLC arrives
    StorePreimage(payment_hash, preimage, request.GetOfferId());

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

void OfferManager::StorePreimage(const uint256& payment_hash, const uint256& preimage,
                                  const std::optional<uint256>& offer_id) {
    std::lock_guard<std::mutex> lock(m_preimages_mutex);

    PreimageEntry entry;
    entry.preimage = preimage;
    entry.offer_id = offer_id;
    entry.created_time = std::time(nullptr);

    m_preimages[payment_hash] = entry;
}

std::optional<uint256> OfferManager::LookupPreimage(const uint256& payment_hash) const {
    std::lock_guard<std::mutex> lock(m_preimages_mutex);

    auto it = m_preimages.find(payment_hash);
    if (it != m_preimages.end()) {
        return it->second.preimage;
    }
    return std::nullopt;
}

bool OfferManager::VerifyPreimage(const uint256& payment_hash, const uint256& preimage) {
    // Compute SHA3-256 of preimage
    uint256 computed_hash;
    HashSHA3_256(preimage.begin(), 32, computed_hash.begin());

    return computed_hash == payment_hash;
}

bool OfferManager::RemovePreimage(const uint256& payment_hash) {
    std::lock_guard<std::mutex> lock(m_preimages_mutex);
    return m_preimages.erase(payment_hash) > 0;
}

void OfferManager::PrunePreimages(int64_t max_age_seconds) {
    std::lock_guard<std::mutex> lock(m_preimages_mutex);

    int64_t now = std::time(nullptr);
    int64_t cutoff = now - max_age_seconds;

    for (auto it = m_preimages.begin(); it != m_preimages.end();) {
        if (it->second.created_time < cutoff) {
            it = m_preimages.erase(it);
        } else {
            ++it;
        }
    }
}

size_t OfferManager::GetPreimageCount() const {
    std::lock_guard<std::mutex> lock(m_preimages_mutex);
    return m_preimages.size();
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
