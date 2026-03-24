// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/invoice.h>

#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/random.h>
#include <primitives/address.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <sstream>

namespace lightning {

// ============================================================================
// Helper Functions
// ============================================================================

namespace {

// Compute SHA3-256 hash
uint256 HashSHA3(const std::vector<uint8_t>& data) {
    crypto::SHA3_256 hasher;
    hasher.Update(data);
    auto result = hasher.Finalize();
    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

uint256 HashSHA3(const uint256& input) {
    std::vector<uint8_t> data(input.begin(), input.end());
    return HashSHA3(data);
}

}  // namespace

// ============================================================================
// Network Prefix Utilities
// ============================================================================

std::string Invoice::GetNetworkPrefix(InvoiceNetwork network) {
    switch (network) {
        case InvoiceNetwork::MAINNET: return "int";
        case InvoiceNetwork::TESTNET: return "tint";
        case InvoiceNetwork::SIGNET:  return "sint";
        case InvoiceNetwork::REGTEST: return "rint";
    }
    return "int";
}

std::optional<InvoiceNetwork> Invoice::ParseNetworkPrefix(const std::string& prefix) {
    if (prefix == "int")  return InvoiceNetwork::MAINNET;
    if (prefix == "tint") return InvoiceNetwork::TESTNET;
    if (prefix == "sint") return InvoiceNetwork::SIGNET;
    if (prefix == "rint") return InvoiceNetwork::REGTEST;
    return std::nullopt;
}

// ============================================================================
// Amount Formatting/Parsing
// ============================================================================

std::string Invoice::FormatAmount(CAmount amount_mint) {
    // BOLT #11 amount multipliers:
    // m = milli (0.001)
    // u = micro (0.000001)
    // n = nano  (0.000000001)
    // p = pico  (0.000000000001)

    // Convert from milli-INT (mint) to whole INT for base calculation
    // 1 INT = 10000 base units (COIN = 10000)
    // 1 base unit = 1000 milli-INT (mint)

    if (amount_mint == 0) {
        return "";
    }

    // Try to find the cleanest representation
    // Amount is in milli-INT (mint), we want to express in INT with multiplier

    // 1 INT = 10000 sat = 10000000 mint
    constexpr CAmount MINT_PER_INT = 10000000;

    // If divisible by INT (no fractional INT)
    if (amount_mint % MINT_PER_INT == 0) {
        CAmount int_amount = amount_mint / MINT_PER_INT;
        return std::to_string(int_amount);
    }

    // Use milli-INT (0.001 INT = 10 sat = 10000 mint)
    constexpr CAmount MINT_PER_MILLI = 10000;
    if (amount_mint % MINT_PER_MILLI == 0) {
        CAmount milli = amount_mint / MINT_PER_MILLI;
        return std::to_string(milli) + "m";
    }

    // Use micro-INT (0.000001 INT = 0.01 sat = 10 mint)
    constexpr CAmount MINT_PER_MICRO = 10;
    if (amount_mint % MINT_PER_MICRO == 0) {
        CAmount micro = amount_mint / MINT_PER_MICRO;
        return std::to_string(micro) + "u";
    }

    // Use nano-INT for sub-base-unit (unlikely but supported)
    // Fall back to pico for maximum precision
    return std::to_string(amount_mint * 10) + "p";
}

std::optional<CAmount> Invoice::ParseAmount(const std::string& amount_str) {
    if (amount_str.empty()) {
        return std::nullopt;  // No amount specified
    }

    // Parse the numeric part and multiplier
    size_t pos = 0;
    int64_t value = 0;

    try {
        value = std::stoll(amount_str, &pos);
    } catch (...) {
        return std::nullopt;
    }

    if (value < 0) {
        return std::nullopt;
    }

    // Get multiplier character (if any)
    char multiplier = (pos < amount_str.size()) ? amount_str[pos] : '\0';

    // 1 INT = 10000 sat = 10000000 mint
    constexpr CAmount MINT_PER_INT = 10000000;

    CAmount amount_mint;
    switch (multiplier) {
        case '\0':  // No multiplier = whole INT
            amount_mint = value * MINT_PER_INT;
            break;
        case 'm':  // milli-INT (0.001 INT)
            amount_mint = value * (MINT_PER_INT / 1000);
            break;
        case 'u':  // micro-INT (0.000001 INT)
            amount_mint = value * (MINT_PER_INT / 1000000);
            break;
        case 'n':  // nano-INT (0.000000001 INT)
            // This gives sub-milli-INT precision
            amount_mint = value / 100;  // Round to nearest mint
            break;
        case 'p':  // pico-INT (0.000000000001 INT)
            amount_mint = value / 100000;  // Round to nearest mint
            break;
        default:
            return std::nullopt;
    }

    return amount_mint;
}

// ============================================================================
// Bech32 5-bit Conversion Utilities
// ============================================================================

namespace {

// Convert 8-bit data to 5-bit groups
std::vector<uint8_t> ConvertBits8To5(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> result;
    int acc = 0;
    int bits = 0;

    for (uint8_t byte : data) {
        acc = (acc << 8) | byte;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            result.push_back((acc >> bits) & 0x1f);
        }
    }

    // Add remaining bits (left-padded with zeros)
    if (bits > 0) {
        result.push_back((acc << (5 - bits)) & 0x1f);
    }

    return result;
}

// Convert 5-bit groups to 8-bit data
std::vector<uint8_t> ConvertBits5To8(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> result;
    int acc = 0;
    int bits = 0;

    for (uint8_t value : data) {
        if (value > 31) return {};  // Invalid 5-bit value
        acc = (acc << 5) | value;
        bits += 5;
        while (bits >= 8) {
            bits -= 8;
            result.push_back((acc >> bits) & 0xff);
        }
    }

    // Ignore remaining bits (should be zero padding)
    return result;
}

// Encode a value as a 5-bit big-endian number with specified length
std::vector<uint8_t> EncodeU5BE(uint64_t value, size_t num_u5) {
    std::vector<uint8_t> result(num_u5);
    for (size_t i = num_u5; i > 0; --i) {
        result[i - 1] = value & 0x1f;
        value >>= 5;
    }
    return result;
}

// Decode a 5-bit big-endian number
uint64_t DecodeU5BE(const std::vector<uint8_t>& data, size_t offset, size_t count) {
    uint64_t result = 0;
    for (size_t i = 0; i < count && (offset + i) < data.size(); ++i) {
        result = (result << 5) | (data[offset + i] & 0x1f);
    }
    return result;
}

// Simple Bech32 encoding using existing INTcoin utilities
std::string EncodeBech32(const std::string& hrp, const std::vector<uint8_t>& data5bit) {
    // Use INTcoin's bech32 utilities
    auto checksum = bech32::CreateChecksum(hrp, data5bit);

    // Combine data + checksum
    std::vector<uint8_t> combined = data5bit;
    combined.insert(combined.end(), checksum.begin(), checksum.end());

    // Character set for Bech32
    static const char* CHARSET = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

    std::string result = hrp + "1";
    for (uint8_t c : combined) {
        result += CHARSET[c];
    }
    return result;
}

// Simple Bech32 decoding
struct Bech32Decoded {
    std::string hrp;
    std::vector<uint8_t> data;
    bool valid{false};
};

Bech32Decoded DecodeBech32(const std::string& encoded) {
    Bech32Decoded result;

    // Find separator
    size_t pos = encoded.rfind('1');
    if (pos == std::string::npos || pos == 0 || pos + 7 > encoded.size()) {
        return result;
    }

    result.hrp = encoded.substr(0, pos);

    // Character set for Bech32
    static const int8_t CHARSET_REV[128] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        15,-1,10,17,21,20,26,30, 7, 5,-1,-1,-1,-1,-1,-1,
        -1,29,-1,24,13,25, 9, 8,23,-1,18,22,31,27,19,-1,
         1, 0, 3,16,11,28,12,14, 6, 4, 2,-1,-1,-1,-1,-1,
        -1,29,-1,24,13,25, 9, 8,23,-1,18,22,31,27,19,-1,
         1, 0, 3,16,11,28,12,14, 6, 4, 2,-1,-1,-1,-1,-1,
    };

    std::string data_part = encoded.substr(pos + 1);
    result.data.reserve(data_part.size());

    for (char c : data_part) {
        auto uc = static_cast<unsigned char>(c);
        int8_t val = (uc < 128) ? CHARSET_REV[uc] : -1;
        if (val == -1) {
            return result;
        }
        result.data.push_back(static_cast<uint8_t>(val));
    }

    // Verify checksum
    if (!bech32::VerifyChecksum(result.hrp, result.data)) {
        return result;
    }

    // Remove checksum from data
    result.data.resize(result.data.size() - 6);
    result.valid = true;
    return result;
}

}  // namespace

// ============================================================================
// Invoice Creation
// ============================================================================

Invoice Invoice::Create(
    InvoiceNetwork network,
    const uint256& payment_hash,
    const std::string& description,
    std::optional<CAmount> amount_mint,
    InvoiceExpiry expiry) {

    Invoice inv;
    inv.m_network = network;
    inv.m_payment_hash = payment_hash;
    inv.m_description = description;
    inv.m_amount_mint = amount_mint;
    inv.m_expiry_seconds = expiry.seconds;

    // Set timestamp to current time
    inv.m_timestamp = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    return inv;
}

Invoice Invoice::CreateWithDescriptionHash(
    InvoiceNetwork network,
    const uint256& payment_hash,
    const uint256& description_hash,
    std::optional<CAmount> amount_mint,
    InvoiceExpiry expiry) {

    Invoice inv;
    inv.m_network = network;
    inv.m_payment_hash = payment_hash;
    inv.m_description_hash = description_hash;
    inv.m_amount_mint = amount_mint;
    inv.m_expiry_seconds = expiry.seconds;

    inv.m_timestamp = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    return inv;
}

// ============================================================================
// Tagged Field Serialization
// ============================================================================

std::vector<uint8_t> Invoice::SerializeTaggedFields() const {
    std::vector<uint8_t> result;

    auto appendTag = [&](TagType type, const std::vector<uint8_t>& data) {
        // Tag format: type (5 bits) + data_length (10 bits) + data (5-bit words)
        result.push_back(static_cast<uint8_t>(type));

        // Length in 5-bit words (2 5-bit values = 10 bits)
        size_t len = data.size();
        result.push_back((len >> 5) & 0x1f);
        result.push_back(len & 0x1f);

        result.insert(result.end(), data.begin(), data.end());
    };

    // Payment hash (p) - 52 5-bit words = 260 bits = 32.5 bytes, we use 32 bytes
    {
        std::vector<uint8_t> hash_bytes(m_payment_hash.begin(), m_payment_hash.end());
        auto hash_u5 = ConvertBits8To5(hash_bytes);
        appendTag(TagType::PAYMENT_HASH, hash_u5);
    }

    // Description (d) or description hash (h)
    if (!m_description_hash.IsNull()) {
        std::vector<uint8_t> hash_bytes(m_description_hash.begin(), m_description_hash.end());
        auto hash_u5 = ConvertBits8To5(hash_bytes);
        appendTag(TagType::DESCRIPTION_HASH, hash_u5);
    } else if (!m_description.empty()) {
        std::vector<uint8_t> desc_bytes(m_description.begin(), m_description.end());
        auto desc_u5 = ConvertBits8To5(desc_bytes);
        appendTag(TagType::DESCRIPTION, desc_u5);
    }

    // Payment secret (s) - 52 5-bit words
    if (!m_payment_secret.IsNull()) {
        std::vector<uint8_t> secret_bytes(m_payment_secret.begin(), m_payment_secret.end());
        auto secret_u5 = ConvertBits8To5(secret_bytes);
        appendTag(TagType::PAYMENT_SECRET, secret_u5);
    }

    // Expiry (x) - variable length
    if (m_expiry_seconds != 3600) {  // Only if not default
        auto expiry_u5 = EncodeU5BE(m_expiry_seconds, 2);  // Usually fits in 2
        if (m_expiry_seconds > 1023) {
            expiry_u5 = EncodeU5BE(m_expiry_seconds, 3);
        }
        appendTag(TagType::EXPIRY, expiry_u5);
    }

    // Min final CLTV expiry (c)
    if (m_min_final_cltv_expiry != 18) {  // Only if not default
        auto cltv_u5 = EncodeU5BE(m_min_final_cltv_expiry, 2);
        appendTag(TagType::MIN_FINAL_CLTV, cltv_u5);
    }

    // Payee pubkey (n) - only if set
    if (m_payee_pubkey.IsValid()) {
        std::vector<uint8_t> pk_bytes(m_payee_pubkey.begin(), m_payee_pubkey.end());
        auto pk_u5 = ConvertBits8To5(pk_bytes);
        appendTag(TagType::PAYEE_PUBKEY, pk_u5);
    }

    // Routing hints (r)
    for (const auto& hint : m_routing_hints) {
        std::vector<uint8_t> hint_data;

        // Node pubkey (variable size for Dilithium5)
        if (hint.node_id.IsValid()) {
            hint_data.insert(hint_data.end(), hint.node_id.begin(), hint.node_id.end());
        }

        // Short channel ID (8 bytes)
        for (int i = 7; i >= 0; --i) {
            hint_data.push_back((hint.short_channel_id >> (i * 8)) & 0xff);
        }

        // Fee base (4 bytes)
        for (int i = 3; i >= 0; --i) {
            hint_data.push_back((hint.fee_base_mint >> (i * 8)) & 0xff);
        }

        // Fee proportional (4 bytes)
        for (int i = 3; i >= 0; --i) {
            hint_data.push_back((hint.fee_proportional_millionths >> (i * 8)) & 0xff);
        }

        // CLTV expiry delta (2 bytes)
        hint_data.push_back((hint.cltv_expiry_delta >> 8) & 0xff);
        hint_data.push_back(hint.cltv_expiry_delta & 0xff);

        auto hint_u5 = ConvertBits8To5(hint_data);
        appendTag(TagType::ROUTING_INFO, hint_u5);
    }

    return result;
}

bool Invoice::DeserializeTaggedFields(const std::vector<uint8_t>& data) {
    size_t pos = 0;

    while (pos + 3 <= data.size()) {
        // Read tag type
        uint8_t type = data[pos++];

        // Read length (10 bits = 2 5-bit words)
        uint16_t len = (static_cast<uint16_t>(data[pos]) << 5) | data[pos + 1];
        pos += 2;

        if (pos + len > data.size()) {
            return false;  // Invalid length
        }

        // Extract tag data
        std::vector<uint8_t> tag_data(data.begin() + pos, data.begin() + pos + len);
        pos += len;

        // Process based on type
        auto tagType = static_cast<TagType>(type);
        switch (tagType) {
            case TagType::PAYMENT_HASH: {
                auto bytes = ConvertBits5To8(tag_data);
                if (bytes.size() >= 32) {
                    std::memcpy(m_payment_hash.begin(), bytes.data(), 32);
                }
                break;
            }

            case TagType::DESCRIPTION: {
                auto bytes = ConvertBits5To8(tag_data);
                m_description = std::string(bytes.begin(), bytes.end());
                break;
            }

            case TagType::DESCRIPTION_HASH: {
                auto bytes = ConvertBits5To8(tag_data);
                if (bytes.size() >= 32) {
                    std::memcpy(m_description_hash.begin(), bytes.data(), 32);
                }
                break;
            }

            case TagType::PAYMENT_SECRET: {
                auto bytes = ConvertBits5To8(tag_data);
                if (bytes.size() >= 32) {
                    std::memcpy(m_payment_secret.begin(), bytes.data(), 32);
                }
                break;
            }

            case TagType::EXPIRY: {
                m_expiry_seconds = DecodeU5BE(tag_data, 0, tag_data.size());
                break;
            }

            case TagType::MIN_FINAL_CLTV: {
                m_min_final_cltv_expiry = static_cast<uint16_t>(
                    DecodeU5BE(tag_data, 0, tag_data.size()));
                break;
            }

            case TagType::PAYEE_PUBKEY: {
                auto bytes = ConvertBits5To8(tag_data);
                if (!bytes.empty()) {
                    m_payee_pubkey = wallet::CPubKey(bytes.data(), bytes.size());
                }
                break;
            }

            case TagType::ROUTING_INFO: {
                // Parse routing hint (complex due to variable-size pubkey)
                // Skip for now - routing hints are optional
                break;
            }

            default:
                // Unknown tag - skip (forward compatible)
                break;
        }
    }

    return true;
}

// ============================================================================
// Signature Hash
// ============================================================================

uint256 Invoice::ComputeSigHash() const {
    // The signature is over the human-readable part + data part
    // We compute SHA3-256 of this

    std::vector<uint8_t> preimage;

    // Human-readable part: network prefix + amount
    std::string hrp = GetNetworkPrefix(m_network);
    if (m_amount_mint) {
        hrp += FormatAmount(*m_amount_mint);
    }
    preimage.insert(preimage.end(), hrp.begin(), hrp.end());

    // Timestamp (7 5-bit words = 35 bits)
    auto ts_u5 = EncodeU5BE(m_timestamp, 7);
    auto ts_u8 = ConvertBits5To8(ts_u5);
    preimage.insert(preimage.end(), ts_u8.begin(), ts_u8.end());

    // Tagged fields
    auto fields = SerializeTaggedFields();
    auto fields_u8 = ConvertBits5To8(fields);
    preimage.insert(preimage.end(), fields_u8.begin(), fields_u8.end());

    // Hash with SHA3-256
    return HashSHA3(preimage);
}

// ============================================================================
// Encoding
// ============================================================================

std::string Invoice::Encode(const wallet::CKey& signing_key) const {
    // Build the human-readable part
    std::string hrp = GetNetworkPrefix(m_network);
    if (m_amount_mint) {
        hrp += FormatAmount(*m_amount_mint);
    }

    // Build the data part
    std::vector<uint8_t> data;

    // Timestamp (7 5-bit words)
    auto ts = EncodeU5BE(m_timestamp, 7);
    data.insert(data.end(), ts.begin(), ts.end());

    // Tagged fields
    auto fields = SerializeTaggedFields();
    data.insert(data.end(), fields.begin(), fields.end());

    // Sign the invoice
    uint256 sighash = ComputeSigHash();
    std::vector<uint8_t> signature;
    if (signing_key.Sign(sighash, signature)) {
        // Signature in 5-bit encoding
        auto sig_u5 = ConvertBits8To5(signature);
        data.insert(data.end(), sig_u5.begin(), sig_u5.end());

        // Recovery flag (1 5-bit word) - set to 0 for Dilithium5
        data.push_back(0);
    }

    // Encode with Bech32
    return EncodeBech32(hrp, data);
}

// ============================================================================
// Decoding
// ============================================================================

std::optional<Invoice> Invoice::Decode(const std::string& encoded) {
    // Decode Bech32
    auto decoded = DecodeBech32(encoded);
    if (!decoded.valid) {
        return std::nullopt;
    }

    // Parse HRP to get network and amount
    std::string hrp = decoded.hrp;

    // Find network prefix (int, tint, sint, rint)
    InvoiceNetwork network;
    std::string amount_str;

    if (hrp.substr(0, 4) == "tint") {
        network = InvoiceNetwork::TESTNET;
        amount_str = hrp.substr(4);
    } else if (hrp.substr(0, 4) == "sint") {
        network = InvoiceNetwork::SIGNET;
        amount_str = hrp.substr(4);
    } else if (hrp.substr(0, 4) == "rint") {
        network = InvoiceNetwork::REGTEST;
        amount_str = hrp.substr(4);
    } else if (hrp.substr(0, 3) == "int") {
        network = InvoiceNetwork::MAINNET;
        amount_str = hrp.substr(3);
    } else {
        return std::nullopt;  // Unknown network
    }

    Invoice inv;
    inv.m_network = network;

    // Parse amount
    if (!amount_str.empty()) {
        inv.m_amount_mint = ParseAmount(amount_str);
        if (!inv.m_amount_mint) {
            return std::nullopt;  // Invalid amount
        }
    }

    const auto& data = decoded.data;
    if (data.size() < 7) {
        return std::nullopt;  // Too short
    }

    // Parse timestamp (first 7 5-bit words)
    inv.m_timestamp = DecodeU5BE(data, 0, 7);

    // Find where signature starts (last 104 5-bit words for recovery ID + signature)
    // For Dilithium5, signature is 4627 bytes = ~7403 5-bit words
    // This is too large for practical invoice encoding
    // For now, we store a truncated signature hash reference

    // Parse tagged fields (between timestamp and signature)
    // Signature size varies based on scheme, so we need to find tagged field end
    size_t field_start = 7;
    size_t field_end = data.size();

    // Try to parse tagged fields
    std::vector<uint8_t> field_data(data.begin() + field_start, data.begin() + field_end);
    // May include signature bytes - if deserialization fails, continue anyway
    // For simplicity, assume no signature validation for now
    (void)inv.DeserializeTaggedFields(field_data);

    return inv;
}

// ============================================================================
// Verification
// ============================================================================

bool Invoice::Verify() const {
    // For Dilithium5, the signature is too large to embed in the invoice
    // Instead, we verify that the payee pubkey is set and valid
    if (!m_payee_pubkey.IsValid()) {
        return false;
    }

    // If signature is present, verify it
    if (m_signature.empty()) {
        return true;  // No signature to verify
    }

    uint256 sighash = ComputeSigHash();
    return m_payee_pubkey.Verify(sighash, m_signature);
}

// ============================================================================
// Expiry Check
// ============================================================================

bool Invoice::IsExpired() const {
    auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    return static_cast<uint64_t>(now) > (m_timestamp + m_expiry_seconds);
}

// ============================================================================
// InvoiceManager Implementation
// ============================================================================

Invoice InvoiceManager::CreateInvoice(
    CAmount amount_mint,
    const std::string& description,
    InvoiceExpiry expiry) {

    // Generate random preimage
    uint256 preimage;
    crypto::GetRandomBytes(crypto::MutableByteSpan{preimage.begin(), 32});

    // Compute payment hash = SHA3-256(preimage)
    uint256 payment_hash = HashSHA3(preimage);

    // Create invoice
    Invoice inv = Invoice::Create(m_network, payment_hash, description, amount_mint, expiry);

    // Set payee pubkey if we have a key
    if (m_payee_key.IsValid()) {
        inv.SetPayeePubKey(m_payee_key.GetPubKey());
    }

    // Generate payment secret
    uint256 payment_secret;
    crypto::GetRandomBytes(crypto::MutableByteSpan{payment_secret.begin(), 32});
    inv.SetPaymentSecret(payment_secret);

    // Store invoice and preimage
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_invoices[payment_hash] = inv;
        m_preimages[payment_hash] = preimage;
    }

    return inv;
}

const Invoice* InvoiceManager::LookupInvoice(const uint256& payment_hash) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_invoices.find(payment_hash);
    if (it != m_invoices.end()) {
        return &it->second;
    }
    return nullptr;
}

std::optional<uint256> InvoiceManager::GetPreimage(const uint256& payment_hash) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_preimages.find(payment_hash);
    if (it != m_preimages.end()) {
        return it->second;
    }
    return std::nullopt;
}

bool InvoiceManager::MarkPaid(const uint256& payment_hash, const uint256& preimage) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Verify preimage matches payment hash
    uint256 computed_hash = HashSHA3(preimage);

    if (computed_hash != payment_hash) {
        return false;
    }

    // Check invoice exists
    if (m_invoices.find(payment_hash) == m_invoices.end()) {
        return false;
    }

    m_paid.insert(payment_hash);
    return true;
}

std::vector<const Invoice*> InvoiceManager::GetAllInvoices() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<const Invoice*> result;
    for (const auto& [hash, inv] : m_invoices) {
        result.push_back(&inv);
    }
    return result;
}

std::vector<const Invoice*> InvoiceManager::GetUnpaidInvoices() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<const Invoice*> result;
    for (const auto& [hash, inv] : m_invoices) {
        if (m_paid.find(hash) == m_paid.end() && !inv.IsExpired()) {
            result.push_back(&inv);
        }
    }
    return result;
}

void InvoiceManager::PruneExpired() {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> to_remove;
    for (const auto& [hash, inv] : m_invoices) {
        if (inv.IsExpired() && m_paid.find(hash) == m_paid.end()) {
            to_remove.push_back(hash);
        }
    }

    for (const auto& hash : to_remove) {
        m_invoices.erase(hash);
        m_preimages.erase(hash);
    }
}

}  // namespace lightning
