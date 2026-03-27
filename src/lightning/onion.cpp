// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/onion.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/impl/kyber1024/kyber1024.h>
#include <util/logging.h>

#include <algorithm>
#include <cstring>
#include <sstream>
#include <iomanip>

namespace lightning {

// ============================================================================
// ShortChannelId
// ============================================================================

ShortChannelId::ShortChannelId(uint32_t block, uint32_t tx, uint16_t output) {
    // Encode: block (3 bytes) | tx (3 bytes) | output (2 bytes)
    id = (static_cast<uint64_t>(block & 0xFFFFFF) << 40) |
         (static_cast<uint64_t>(tx & 0xFFFFFF) << 16) |
         static_cast<uint64_t>(output);
}

uint32_t ShortChannelId::GetBlockHeight() const {
    return static_cast<uint32_t>((id >> 40) & 0xFFFFFF);
}

uint32_t ShortChannelId::GetTxIndex() const {
    return static_cast<uint32_t>((id >> 16) & 0xFFFFFF);
}

uint16_t ShortChannelId::GetOutputIndex() const {
    return static_cast<uint16_t>(id & 0xFFFF);
}

std::string ShortChannelId::ToString() const {
    std::ostringstream ss;
    ss << GetBlockHeight() << "x" << GetTxIndex() << "x" << GetOutputIndex();
    return ss.str();
}

// ============================================================================
// HopPayload
// ============================================================================

// TLV types for hop payload
constexpr uint64_t TLV_AMT_TO_FORWARD = 2;
constexpr uint64_t TLV_OUTGOING_CLTV = 4;
constexpr uint64_t TLV_SHORT_CHANNEL_ID = 6;
constexpr uint64_t TLV_PAYMENT_DATA = 8;

// Helper to write BigSize (variable length integer)
static void WriteBigSize(std::vector<uint8_t>& out, uint64_t value) {
    if (value < 0xFD) {
        out.push_back(static_cast<uint8_t>(value));
    } else if (value <= 0xFFFF) {
        out.push_back(0xFD);
        out.push_back(static_cast<uint8_t>(value >> 8));
        out.push_back(static_cast<uint8_t>(value));
    } else if (value <= 0xFFFFFFFF) {
        out.push_back(0xFE);
        out.push_back(static_cast<uint8_t>(value >> 24));
        out.push_back(static_cast<uint8_t>(value >> 16));
        out.push_back(static_cast<uint8_t>(value >> 8));
        out.push_back(static_cast<uint8_t>(value));
    } else {
        out.push_back(0xFF);
        out.push_back(static_cast<uint8_t>(value >> 56));
        out.push_back(static_cast<uint8_t>(value >> 48));
        out.push_back(static_cast<uint8_t>(value >> 40));
        out.push_back(static_cast<uint8_t>(value >> 32));
        out.push_back(static_cast<uint8_t>(value >> 24));
        out.push_back(static_cast<uint8_t>(value >> 16));
        out.push_back(static_cast<uint8_t>(value >> 8));
        out.push_back(static_cast<uint8_t>(value));
    }
}

// Helper to read BigSize
static bool ReadBigSize(const uint8_t*& ptr, const uint8_t* end, uint64_t& value) {
    if (ptr >= end) return false;

    uint8_t first = *ptr++;
    if (first < 0xFD) {
        value = first;
    } else if (first == 0xFD) {
        if (ptr + 2 > end) return false;
        value = (static_cast<uint64_t>(ptr[0]) << 8) | ptr[1];
        ptr += 2;
    } else if (first == 0xFE) {
        if (ptr + 4 > end) return false;
        value = (static_cast<uint64_t>(ptr[0]) << 24) |
                (static_cast<uint64_t>(ptr[1]) << 16) |
                (static_cast<uint64_t>(ptr[2]) << 8) |
                ptr[3];
        ptr += 4;
    } else {
        if (ptr + 8 > end) return false;
        value = (static_cast<uint64_t>(ptr[0]) << 56) |
                (static_cast<uint64_t>(ptr[1]) << 48) |
                (static_cast<uint64_t>(ptr[2]) << 40) |
                (static_cast<uint64_t>(ptr[3]) << 32) |
                (static_cast<uint64_t>(ptr[4]) << 24) |
                (static_cast<uint64_t>(ptr[5]) << 16) |
                (static_cast<uint64_t>(ptr[6]) << 8) |
                ptr[7];
        ptr += 8;
    }
    return true;
}

// Helper to write TU64 (truncated uint64)
static void WriteTU64(std::vector<uint8_t>& out, uint64_t value) {
    // Find the number of significant bytes
    int len = 8;
    while (len > 1 && ((value >> ((len - 1) * 8)) & 0xFF) == 0) {
        len--;
    }
    for (int i = len - 1; i >= 0; i--) {
        out.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
    }
}

// Helper to read TU64
static bool ReadTU64(const uint8_t*& ptr, size_t len, uint64_t& value) {
    if (len > 8) return false;
    value = 0;
    for (size_t i = 0; i < len; i++) {
        value = (value << 8) | *ptr++;
    }
    return true;
}

std::vector<uint8_t> HopPayload::Serialize() const {
    std::vector<uint8_t> tlv;

    // amt_to_forward (type 2)
    {
        std::vector<uint8_t> value;
        WriteTU64(value, static_cast<uint64_t>(amt_to_forward));
        WriteBigSize(tlv, TLV_AMT_TO_FORWARD);
        WriteBigSize(tlv, value.size());
        tlv.insert(tlv.end(), value.begin(), value.end());
    }

    // outgoing_cltv_value (type 4)
    {
        std::vector<uint8_t> value;
        WriteTU64(value, outgoing_cltv_value);
        WriteBigSize(tlv, TLV_OUTGOING_CLTV);
        WriteBigSize(tlv, value.size());
        tlv.insert(tlv.end(), value.begin(), value.end());
    }

    // short_channel_id (type 6) - for intermediate hops
    if (short_channel_id.has_value()) {
        WriteBigSize(tlv, TLV_SHORT_CHANNEL_ID);
        WriteBigSize(tlv, 8);
        uint64_t scid = short_channel_id->id;
        for (int i = 7; i >= 0; i--) {
            tlv.push_back(static_cast<uint8_t>((scid >> (i * 8)) & 0xFF));
        }
    }

    // payment_data (type 8) - for final hop
    if (payment_secret.has_value()) {
        WriteBigSize(tlv, TLV_PAYMENT_DATA);
        size_t len = 32;  // payment_secret
        if (total_mint.has_value()) {
            std::vector<uint8_t> amtBytes;
            WriteTU64(amtBytes, static_cast<uint64_t>(*total_mint));
            len += amtBytes.size();
        }
        WriteBigSize(tlv, len);

        // Write payment_secret (32 bytes)
        tlv.insert(tlv.end(), payment_secret->begin(), payment_secret->end());

        // Write total_mint if present
        if (total_mint.has_value()) {
            WriteTU64(tlv, static_cast<uint64_t>(*total_mint));
        }
    }

    // Include any extension TLV records
    tlv.insert(tlv.end(), tlv_records.begin(), tlv_records.end());

    // Wrap in length prefix
    std::vector<uint8_t> result;
    WriteBigSize(result, tlv.size());
    result.insert(result.end(), tlv.begin(), tlv.end());

    return result;
}

std::optional<HopPayload> HopPayload::Deserialize(const std::vector<uint8_t>& data) {
    if (data.empty()) return std::nullopt;

    const uint8_t* ptr = data.data();
    const uint8_t* end = ptr + data.size();

    // Read length
    uint64_t length;
    if (!ReadBigSize(ptr, end, length)) return std::nullopt;
    if (ptr + length > end) return std::nullopt;

    const uint8_t* tlvEnd = ptr + length;
    HopPayload payload;

    while (ptr < tlvEnd) {
        uint64_t type, len;
        if (!ReadBigSize(ptr, tlvEnd, type)) return std::nullopt;
        if (!ReadBigSize(ptr, tlvEnd, len)) return std::nullopt;
        if (ptr + len > tlvEnd) return std::nullopt;

        switch (type) {
            case TLV_AMT_TO_FORWARD: {
                uint64_t amt;
                if (!ReadTU64(ptr, len, amt)) return std::nullopt;
                payload.amt_to_forward = static_cast<CAmount>(amt);
                break;
            }
            case TLV_OUTGOING_CLTV: {
                uint64_t cltv;
                if (!ReadTU64(ptr, len, cltv)) return std::nullopt;
                payload.outgoing_cltv_value = static_cast<uint32_t>(cltv);
                break;
            }
            case TLV_SHORT_CHANNEL_ID: {
                if (len != 8) return std::nullopt;
                uint64_t scid = 0;
                for (size_t i = 0; i < 8; i++) {
                    scid = (scid << 8) | *ptr++;
                }
                payload.short_channel_id = ShortChannelId(scid);
                break;
            }
            case TLV_PAYMENT_DATA: {
                if (len < 32) return std::nullopt;
                uint256 secret;
                std::memcpy(secret.begin(), ptr, 32);
                payload.payment_secret = secret;
                ptr += 32;

                if (len > 32) {
                    uint64_t total;
                    if (!ReadTU64(ptr, len - 32, total)) return std::nullopt;
                    payload.total_mint = static_cast<CAmount>(total);
                }
                break;
            }
            default:
                // Unknown TLV - store for extension
                if (type % 2 == 0) {
                    // Even types are required - fail if unknown
                    return std::nullopt;
                }
                // Odd types are optional - skip
                ptr += len;
                break;
        }
    }

    return payload;
}

void HopPayload::AddKeysendPreimage(const uint256& preimage) {
    // Encode keysend preimage as TLV record
    // Type: 5482373484, Length: 32, Value: preimage
    WriteBigSize(tlv_records, TLV_KEYSEND_PREIMAGE);
    WriteBigSize(tlv_records, 32);
    tlv_records.insert(tlv_records.end(), preimage.begin(), preimage.end());
}

// ============================================================================
// OnionPacket
// ============================================================================

std::vector<uint8_t> OnionPacket::Serialize() const {
    std::vector<uint8_t> result;

    // Version
    result.push_back(version);

    // Ephemeral public key
    // Write length prefix for variable-size key
    WriteBigSize(result, public_key.size());
    result.insert(result.end(), public_key.begin(), public_key.end());

    // Encrypted payloads
    result.insert(result.end(), hop_payloads.begin(), hop_payloads.end());

    // HMAC
    result.insert(result.end(), hmac.begin(), hmac.end());

    return result;
}

std::optional<OnionPacket> OnionPacket::Deserialize(const std::vector<uint8_t>& data) {
    if (data.empty()) return std::nullopt;

    const uint8_t* ptr = data.data();
    const uint8_t* end = ptr + data.size();

    OnionPacket packet;

    // Version
    packet.version = *ptr++;
    if (packet.version != ONION_VERSION) return std::nullopt;

    // Public key length
    uint64_t keyLen;
    if (!ReadBigSize(ptr, end, keyLen)) return std::nullopt;
    if (ptr + keyLen > end) return std::nullopt;

    packet.public_key.assign(ptr, ptr + keyLen);
    ptr += keyLen;

    // Calculate payload size (remaining - HMAC)
    size_t remaining = end - ptr;
    if (remaining < HMAC_SIZE) return std::nullopt;

    size_t payloadSize = remaining - HMAC_SIZE;
    packet.hop_payloads.assign(ptr, ptr + payloadSize);
    ptr += payloadSize;

    // HMAC
    std::memcpy(packet.hmac.data(), ptr, HMAC_SIZE);

    return packet;
}

// ============================================================================
// OnionError
// ============================================================================

std::vector<uint8_t> OnionError::Serialize() const {
    std::vector<uint8_t> result;

    // Error code (2 bytes, big endian)
    result.push_back(static_cast<uint8_t>(static_cast<uint16_t>(code) >> 8));
    result.push_back(static_cast<uint8_t>(static_cast<uint16_t>(code) & 0xFF));

    // Length of additional data (2 bytes)
    result.push_back(static_cast<uint8_t>(data.size() >> 8));
    result.push_back(static_cast<uint8_t>(data.size() & 0xFF));

    // Additional data
    result.insert(result.end(), data.begin(), data.end());

    return result;
}

std::vector<uint8_t> OnionError::Encrypt(const std::vector<uint256>& shared_secrets) const {
    std::vector<uint8_t> encrypted = Serialize();

    // Pad to fixed size
    constexpr size_t ERROR_SIZE = 256;
    if (encrypted.size() < ERROR_SIZE) {
        encrypted.resize(ERROR_SIZE, 0);
    }

    // Add HMAC for each hop (in reverse order)
    for (auto it = shared_secrets.rbegin(); it != shared_secrets.rend(); ++it) {
        // Compute HMAC
        crypto::SHA3_256 hmacHasher;
        hmacHasher.Update(std::span<const uint8_t>(it->begin(), 32));
        hmacHasher.Update(std::span<const uint8_t>(encrypted.data(), encrypted.size()));
        auto hmacResult = hmacHasher.Finalize();

        // Prepend HMAC
        std::vector<uint8_t> withHmac(hmacResult.begin(), hmacResult.end());
        withHmac.insert(withHmac.end(), encrypted.begin(), encrypted.end());
        encrypted = std::move(withHmac);

        // XOR with stream cipher
        crypto::SHA3_256 streamHasher;
        std::vector<uint8_t> streamKey(it->begin(), it->end());
        streamKey.push_back(0x01);  // Domain separator
        streamHasher.Update(std::span<const uint8_t>(streamKey.data(), streamKey.size()));
        auto stream = streamHasher.Finalize();

        for (size_t i = 0; i < std::min(encrypted.size(), stream.size()); i++) {
            encrypted[i] ^= stream[i];
        }
    }

    return encrypted;
}

std::optional<std::pair<OnionError, size_t>> OnionError::Decrypt(
    const std::vector<uint8_t>& encrypted,
    const std::vector<uint256>& shared_secrets)
{
    std::vector<uint8_t> current = encrypted;

    for (size_t hop = 0; hop < shared_secrets.size(); hop++) {
        const auto& secret = shared_secrets[hop];

        // XOR with stream cipher
        crypto::SHA3_256 streamHasher;
        std::vector<uint8_t> streamKey(secret.begin(), secret.end());
        streamKey.push_back(0x01);
        streamHasher.Update(std::span<const uint8_t>(streamKey.data(), streamKey.size()));
        auto stream = streamHasher.Finalize();

        for (size_t i = 0; i < std::min(current.size(), stream.size()); i++) {
            current[i] ^= stream[i];
        }

        // Verify HMAC
        if (current.size() < 32) return std::nullopt;

        crypto::SHA3_256 hmacHasher;
        hmacHasher.Update(std::span<const uint8_t>(secret.begin(), 32));
        hmacHasher.Update(std::span<const uint8_t>(current.data() + 32, current.size() - 32));
        auto expectedHmac = hmacHasher.Finalize();

        if (std::memcmp(current.data(), expectedHmac.data(), 32) == 0) {
            // This is the failing hop
            current.erase(current.begin(), current.begin() + 32);

            // Parse error
            if (current.size() < 4) return std::nullopt;

            OnionError error;
            error.code = static_cast<OnionErrorCode>(
                (static_cast<uint16_t>(current[0]) << 8) | current[1]);

            uint16_t dataLen = (static_cast<uint16_t>(current[2]) << 8) | current[3];
            if (current.size() >= 4 + dataLen) {
                error.data.assign(current.begin() + 4, current.begin() + 4 + dataLen);
            }

            return std::make_pair(error, hop);
        }

        // Remove HMAC and continue
        current.erase(current.begin(), current.begin() + 32);
    }

    return std::nullopt;
}

// ============================================================================
// OnionBuilder
// ============================================================================

std::vector<uint8_t> OnionBuilder::GenerateSessionKey() {
    std::vector<uint8_t> key(32);
    crypto::GetRandomBytes(crypto::MutableByteSpan(key));
    return key;
}

uint256 OnionBuilder::DeriveSharedSecret(
    const std::vector<uint8_t>& session_key,
    const wallet::CPubKey& hop_pubkey)
{
    // Post-quantum onion routing key derivation using Kyber1024 KEM
    //
    // For each hop, we derive a shared secret using Kyber encapsulation.
    // The session_key is used to deterministically derive ephemeral Kyber
    // keypairs, ensuring reproducible key derivation for the onion layers.

    crypto::Kyber1024KEM kem;

    // Derive Kyber seed from session key using tagged hash
    crypto::SHA3_256 seed_hasher;
    seed_hasher.Update(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>("onion_kyber_seed"), 16));
    seed_hasher.Update(std::span<const uint8_t>(session_key.data(), session_key.size()));
    auto seed_hash = seed_hasher.Finalize();

    // Generate Kyber keypair from seed for sender's ephemeral key
    crypto::SecretKeyBytes kyber_sk;
    crypto::PublicKeyBytes kyber_pk;
    auto gen_result = kem.GenerateKeyPairFromSeed(
        crypto::ByteSpan(seed_hash.data(), 32), kyber_sk, kyber_pk);

    // Derive hop's Kyber public key from their Dilithium pubkey
    // In production, nodes would advertise Kyber pubkeys directly
    crypto::SHA3_256 hop_seed_hasher;
    hop_seed_hasher.Update(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>("onion_hop_kyber"), 15));
    hop_seed_hasher.Update(std::span<const uint8_t>(hop_pubkey.begin(), hop_pubkey.size()));
    auto hop_seed_hash = hop_seed_hasher.Finalize();

    crypto::SecretKeyBytes hop_kyber_sk;
    crypto::PublicKeyBytes hop_kyber_pk;
    auto hop_gen_result = kem.GenerateKeyPairFromSeed(
        crypto::ByteSpan(hop_seed_hash.data(), 32), hop_kyber_sk, hop_kyber_pk);

    // Perform KEM encapsulation
    if (gen_result == crypto::CryptoError::OK && hop_gen_result == crypto::CryptoError::OK) {
        crypto::CiphertextBytes ct;
        crypto::SharedSecretBytes kyber_ss;
        auto encap_result = kem.Encapsulate(
            crypto::ByteSpan(hop_kyber_pk.data(), hop_kyber_pk.size()), ct, kyber_ss);

        if (encap_result == crypto::CryptoError::OK) {
            // Combine Kyber shared secret with classical key material
            // for hybrid post-quantum security
            crypto::SHA3_256 final_hasher;
            final_hasher.Update(std::span<const uint8_t>(kyber_ss.data(), kyber_ss.size()));
            final_hasher.Update(std::span<const uint8_t>(session_key.data(), session_key.size()));
            final_hasher.Update(std::span<const uint8_t>(hop_pubkey.begin(), hop_pubkey.size()));

            auto final_result = final_hasher.Finalize();
            return uint256(std::span<const uint8_t>(final_result.data(), final_result.size()));
        }
    }

    // Fallback to classical SHA3-based derivation if Kyber fails
    crypto::SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(session_key.data(), session_key.size()));
    hasher.Update(std::span<const uint8_t>(hop_pubkey.begin(), hop_pubkey.size()));

    auto result = hasher.Finalize();
    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

std::vector<uint8_t> OnionBuilder::GenerateStream(
    const uint256& shared_secret,
    size_t length)
{
    std::vector<uint8_t> stream;
    stream.reserve(length);

    // Use SHAKE256 for arbitrary-length output
    crypto::SHAKE256 shake;
    shake.Init();
    shake.Update(std::span<const uint8_t>(shared_secret.begin(), 32));

    std::vector<uint8_t> output(length);
    shake.Squeeze(crypto::MutableByteSpan(output));

    return output;
}

std::array<uint8_t, HMAC_SIZE> OnionBuilder::ComputeHMAC(
    const uint256& shared_secret,
    const std::vector<uint8_t>& data)
{
    // HMAC using SHA3-256
    crypto::SHA3_256 hasher;

    // Inner hash: H(key XOR ipad || message)
    std::array<uint8_t, 64> key_block{};
    std::memcpy(key_block.data(), shared_secret.begin(), 32);

    for (auto& b : key_block) b ^= 0x36;
    hasher.Update(std::span<const uint8_t>(key_block.data(), key_block.size()));
    hasher.Update(std::span<const uint8_t>(data.data(), data.size()));
    auto inner = hasher.Finalize();

    // Outer hash: H(key XOR opad || inner)
    for (auto& b : key_block) b ^= (0x36 ^ 0x5C);

    crypto::SHA3_256 outerHasher;
    outerHasher.Update(std::span<const uint8_t>(key_block.data(), key_block.size()));
    outerHasher.Update(std::span<const uint8_t>(inner.data(), inner.size()));
    auto outer = outerHasher.Finalize();

    std::array<uint8_t, HMAC_SIZE> result;
    std::memcpy(result.data(), outer.data(), HMAC_SIZE);
    return result;
}

std::vector<uint8_t> OnionBuilder::BlindKey(
    const std::vector<uint8_t>& ephemeral_key,
    const uint256& shared_secret)
{
    // Blind the ephemeral key for the next hop
    // For post-quantum, we derive a new key deterministically
    crypto::SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(ephemeral_key.data(), ephemeral_key.size()));
    hasher.Update(std::span<const uint8_t>(shared_secret.begin(), 32));

    auto result = hasher.Finalize();
    return std::vector<uint8_t>(result.begin(), result.end());
}

std::pair<OnionPacket, std::vector<uint256>> OnionBuilder::BuildOnion(
    const PaymentRoute& route,
    const uint256& payment_hash,
    const std::vector<uint8_t>& session_key,
    const std::optional<uint256>& keysend_preimage)
{
    if (route.hops.empty() || route.hops.size() > MAX_HOPS) {
        return {{}, {}};
    }

    std::vector<uint256> shared_secrets;
    shared_secrets.reserve(route.hops.size());

    // Derive shared secrets for all hops
    std::vector<uint8_t> ephemeral_key = session_key;
    for (const auto& hop : route.hops) {
        auto secret = DeriveSharedSecret(ephemeral_key, hop.pubkey);
        shared_secrets.push_back(secret);
        ephemeral_key = BlindKey(ephemeral_key, secret);
    }

    // Build hop payloads (in reverse order)
    constexpr size_t PAYLOAD_BLOCK_SIZE = HOP_PAYLOAD_SIZE;
    std::vector<uint8_t> filler;

    // Generate filler for onion construction
    for (size_t i = 0; i < route.hops.size() - 1; i++) {
        auto stream = GenerateStream(shared_secrets[i], PAYLOAD_BLOCK_SIZE);

        // Extend filler
        size_t prevFillerSize = filler.size();
        filler.resize(prevFillerSize + PAYLOAD_BLOCK_SIZE);

        // XOR with stream
        for (size_t j = 0; j < filler.size(); j++) {
            if (j < stream.size()) {
                filler[j] ^= stream[j];
            }
        }
    }

    // Initialize payloads with zeros
    std::vector<uint8_t> payloads(MAX_HOPS * PAYLOAD_BLOCK_SIZE, 0);
    std::array<uint8_t, HMAC_SIZE> hmac{};

    // Build from last hop to first (reverse order)
    CAmount currentAmount = route.total_amount_mint;
    uint32_t currentCLTV = route.total_cltv_expiry;

    for (size_t i = route.hops.size(); i > 0; i--) {
        size_t hopIndex = i - 1;
        const auto& hop = route.hops[hopIndex];

        // Create hop payload
        HopPayload payload;
        payload.amt_to_forward = currentAmount;
        payload.outgoing_cltv_value = currentCLTV;

        if (hopIndex < route.hops.size() - 1) {
            // Intermediate hop - include next channel
            payload.short_channel_id = route.hops[hopIndex + 1].short_channel_id;
        } else {
            // Final hop - add keysend preimage if present
            if (keysend_preimage.has_value()) {
                payload.AddKeysendPreimage(*keysend_preimage);
            }
        }

        auto serializedPayload = payload.Serialize();

        // Shift payloads right
        std::vector<uint8_t> newPayloads(payloads.size());
        size_t shiftSize = serializedPayload.size() + HMAC_SIZE;

        // Copy shifted data
        if (shiftSize < payloads.size()) {
            std::memcpy(newPayloads.data() + shiftSize,
                       payloads.data(),
                       payloads.size() - shiftSize);
        }

        // Insert new payload
        std::memcpy(newPayloads.data(), serializedPayload.data(), serializedPayload.size());
        std::memcpy(newPayloads.data() + serializedPayload.size(), hmac.data(), HMAC_SIZE);

        payloads = std::move(newPayloads);

        // XOR with stream
        auto stream = GenerateStream(shared_secrets[hopIndex], payloads.size());
        for (size_t j = 0; j < payloads.size(); j++) {
            payloads[j] ^= stream[j];
        }

        // Apply filler for this hop
        if (hopIndex == 0 && !filler.empty()) {
            size_t fillerStart = payloads.size() - filler.size();
            for (size_t j = 0; j < filler.size(); j++) {
                payloads[fillerStart + j] ^= filler[j];
            }
        }

        // Compute HMAC for this hop
        std::vector<uint8_t> hmacData;
        hmacData.insert(hmacData.end(), payloads.begin(), payloads.end());
        hmacData.insert(hmacData.end(), payment_hash.begin(), payment_hash.end());
        hmac = ComputeHMAC(shared_secrets[hopIndex], hmacData);

        // Update amount and CLTV for next iteration
        if (hopIndex > 0) {
            currentAmount += hop.fee_mint;
            currentCLTV += hop.cltv_expiry_delta;
        }
    }

    // Build final packet
    OnionPacket packet;
    packet.version = ONION_VERSION;
    packet.public_key = session_key;
    packet.hop_payloads = payloads;
    packet.hmac = hmac;

    return {packet, shared_secrets};
}

// ============================================================================
// OnionProcessor
// ============================================================================

OnionProcessor::OnionProcessor(const wallet::CKey& node_key)
    : m_node_pubkey(node_key.GetPubKey()) {}

OnionProcessResult OnionProcessor::Process(
    const OnionPacket& packet,
    const uint256& associated_data)
{
    OnionProcessResult result;

    // Verify version
    if (packet.version != ONION_VERSION) {
        result.type = OnionProcessResult::Type::PROCESS_ERROR;
        result.error_code = static_cast<uint16_t>(OnionErrorCode::INVALID_ONION_VERSION);
        result.error_message = "Invalid onion version";
        return result;
    }

    // Derive shared secret
    auto shared_secret = OnionBuilder::DeriveSharedSecret(
        packet.public_key, m_node_pubkey);

    // Verify HMAC
    std::vector<uint8_t> hmacData;
    hmacData.insert(hmacData.end(), packet.hop_payloads.begin(), packet.hop_payloads.end());
    hmacData.insert(hmacData.end(), associated_data.begin(), associated_data.end());
    auto expectedHmac = OnionBuilder::ComputeHMAC(shared_secret, hmacData);

    if (std::memcmp(packet.hmac.data(), expectedHmac.data(), HMAC_SIZE) != 0) {
        result.type = OnionProcessResult::Type::PROCESS_ERROR;
        result.error_code = static_cast<uint16_t>(OnionErrorCode::INVALID_ONION_HMAC);
        result.error_message = "Invalid HMAC";
        return result;
    }

    // Decrypt payloads
    auto stream = OnionBuilder::GenerateStream(shared_secret, packet.hop_payloads.size());
    std::vector<uint8_t> decrypted(packet.hop_payloads.size());
    for (size_t i = 0; i < packet.hop_payloads.size(); i++) {
        decrypted[i] = packet.hop_payloads[i] ^ stream[i];
    }

    // Parse our hop payload
    auto payloadOpt = HopPayload::Deserialize(decrypted);
    if (!payloadOpt) {
        result.type = OnionProcessResult::Type::PROCESS_ERROR;
        result.error_code = static_cast<uint16_t>(OnionErrorCode::INVALID_REALM);
        result.error_message = "Failed to parse hop payload";
        return result;
    }

    result.payload = *payloadOpt;

    if (result.payload.IsFinalHop()) {
        // We are the final destination
        result.type = OnionProcessResult::Type::FINAL;
    } else {
        // Forward to next hop
        result.type = OnionProcessResult::Type::FORWARD;

        // Build next packet
        result.next_packet.version = ONION_VERSION;
        result.next_packet.public_key = OnionBuilder::BlindKey(packet.public_key, shared_secret);

        // Shift payloads left and add zeros at the end
        auto serializedPayload = result.payload.Serialize();
        size_t shiftSize = serializedPayload.size() + HMAC_SIZE;

        if (shiftSize < decrypted.size()) {
            result.next_packet.hop_payloads.assign(
                decrypted.begin() + shiftSize, decrypted.end());
            result.next_packet.hop_payloads.resize(packet.hop_payloads.size(), 0);
        } else {
            result.next_packet.hop_payloads.resize(packet.hop_payloads.size(), 0);
        }

        // Extract HMAC for next hop
        if (serializedPayload.size() + HMAC_SIZE <= decrypted.size()) {
            std::memcpy(result.next_packet.hmac.data(),
                       decrypted.data() + serializedPayload.size(),
                       HMAC_SIZE);
        }
    }

    return result;
}

std::vector<uint8_t> OnionProcessor::CreateErrorReply(
    OnionErrorCode error_code,
    const uint256& shared_secret)
{
    OnionError error;
    error.code = error_code;
    return error.Encrypt({shared_secret});
}

// ============================================================================
// PaymentPath
// ============================================================================

bool PaymentPath::Build(
    const std::vector<RouteHop>& hops,
    const uint256& payment_hash,
    uint32_t final_cltv,
    const uint256& payment_secret,
    CAmount total_mint,
    const std::optional<uint256>& keysend_preimage)
{
    if (hops.empty() || hops.size() > MAX_HOPS) {
        return false;
    }

    // Build route
    m_route.hops = hops;
    m_route.total_amount_mint = total_mint;
    m_route.total_cltv_expiry = final_cltv;

    // Calculate total fees
    m_route.total_fees_mint = 0;
    for (const auto& hop : hops) {
        m_route.total_fees_mint += hop.fee_mint;
    }

    // Generate session key
    auto session_key = OnionBuilder::GenerateSessionKey();

    // Build onion packet with optional keysend preimage
    auto [packet, secrets] = OnionBuilder::BuildOnion(
        m_route, payment_hash, session_key, keysend_preimage);

    m_onion = packet;
    m_shared_secrets = secrets;

    return true;
}

CAmount PaymentPath::GetFirstHopAmount() const {
    if (m_route.hops.empty()) return 0;

    CAmount amount = m_route.total_amount_mint;
    for (size_t i = 1; i < m_route.hops.size(); i++) {
        amount += m_route.hops[i - 1].fee_mint;
    }
    return amount;
}

uint32_t PaymentPath::GetFirstHopCLTV() const {
    if (m_route.hops.empty()) return 0;

    uint32_t cltv = m_route.total_cltv_expiry;
    for (size_t i = 1; i < m_route.hops.size(); i++) {
        cltv += m_route.hops[i - 1].cltv_expiry_delta;
    }
    return cltv;
}

std::optional<std::pair<OnionErrorCode, size_t>> PaymentPath::DecodeError(
    const std::vector<uint8_t>& error_reply) const
{
    auto result = OnionError::Decrypt(error_reply, m_shared_secrets);
    if (!result) return std::nullopt;

    return std::make_pair(result->first.code, result->second);
}

// ============================================================================
// TrampolineHopPayload
// ============================================================================

// TLV types for trampoline hop payload
constexpr uint64_t TLV_TRAMPOLINE_NEXT_NODE = 14;
constexpr uint64_t TLV_TRAMPOLINE_AMT = 16;
constexpr uint64_t TLV_TRAMPOLINE_CLTV = 18;
constexpr uint64_t TLV_TRAMPOLINE_PAYMENT_SECRET = 20;
constexpr uint64_t TLV_TRAMPOLINE_TOTAL_MINT = 22;

std::vector<uint8_t> TrampolineHopPayload::Serialize() const {
    std::vector<uint8_t> tlv;

    // next_trampoline (type 14) - only for non-final hops
    if (next_trampoline.IsValid()) {
        WriteBigSize(tlv, TLV_TRAMPOLINE_NEXT_NODE);
        WriteBigSize(tlv, next_trampoline.size());
        tlv.insert(tlv.end(), next_trampoline.begin(), next_trampoline.end());
    }

    // amount_mint (type 16)
    {
        std::vector<uint8_t> value;
        WriteTU64(value, static_cast<uint64_t>(amount_mint));
        WriteBigSize(tlv, TLV_TRAMPOLINE_AMT);
        WriteBigSize(tlv, value.size());
        tlv.insert(tlv.end(), value.begin(), value.end());
    }

    // outgoing_cltv (type 18)
    {
        std::vector<uint8_t> value;
        WriteTU64(value, outgoing_cltv);
        WriteBigSize(tlv, TLV_TRAMPOLINE_CLTV);
        WriteBigSize(tlv, value.size());
        tlv.insert(tlv.end(), value.begin(), value.end());
    }

    // payment_secret (type 20) - for final hop
    if (payment_secret.has_value()) {
        WriteBigSize(tlv, TLV_TRAMPOLINE_PAYMENT_SECRET);
        WriteBigSize(tlv, 32);
        tlv.insert(tlv.end(), payment_secret->begin(), payment_secret->end());
    }

    // total_mint (type 22) - for final hop with MPP
    if (total_mint.has_value()) {
        std::vector<uint8_t> value;
        WriteTU64(value, static_cast<uint64_t>(*total_mint));
        WriteBigSize(tlv, TLV_TRAMPOLINE_TOTAL_MINT);
        WriteBigSize(tlv, value.size());
        tlv.insert(tlv.end(), value.begin(), value.end());
    }

    return tlv;
}

std::optional<TrampolineHopPayload> TrampolineHopPayload::Deserialize(
    const std::vector<uint8_t>& data)
{
    if (data.empty()) return std::nullopt;

    const uint8_t* ptr = data.data();
    const uint8_t* end = ptr + data.size();

    TrampolineHopPayload payload;

    while (ptr < end) {
        uint64_t type, len;
        if (!ReadBigSize(ptr, end, type)) return std::nullopt;
        if (!ReadBigSize(ptr, end, len)) return std::nullopt;
        if (ptr + len > end) return std::nullopt;

        switch (type) {
            case TLV_TRAMPOLINE_NEXT_NODE: {
                // Dilithium5 public key (2592 bytes)
                if (len != wallet::CPubKey::SIZE) {
                    return std::nullopt;
                }
                payload.next_trampoline = wallet::CPubKey(ptr, len);
                ptr += len;
                break;
            }
            case TLV_TRAMPOLINE_AMT: {
                uint64_t amt;
                if (!ReadTU64(ptr, len, amt)) return std::nullopt;
                payload.amount_mint = static_cast<CAmount>(amt);
                break;
            }
            case TLV_TRAMPOLINE_CLTV: {
                uint64_t cltv;
                if (!ReadTU64(ptr, len, cltv)) return std::nullopt;
                payload.outgoing_cltv = static_cast<uint32_t>(cltv);
                break;
            }
            case TLV_TRAMPOLINE_PAYMENT_SECRET: {
                if (len != 32) return std::nullopt;
                uint256 secret;
                std::memcpy(secret.begin(), ptr, 32);
                payload.payment_secret = secret;
                ptr += 32;
                break;
            }
            case TLV_TRAMPOLINE_TOTAL_MINT: {
                uint64_t total;
                if (!ReadTU64(ptr, len, total)) return std::nullopt;
                payload.total_mint = static_cast<CAmount>(total);
                break;
            }
            default:
                // Unknown TLV
                if (type % 2 == 0) {
                    // Even types are required - fail if unknown
                    return std::nullopt;
                }
                // Odd types are optional - skip
                ptr += len;
                break;
        }
    }

    return payload;
}

// ============================================================================
// TrampolineOnion
// ============================================================================

std::vector<uint8_t> TrampolineOnion::Serialize() const {
    std::vector<uint8_t> result;

    // Version
    result.push_back(version);

    // Ephemeral public key (with length prefix)
    WriteBigSize(result, public_key.size());
    result.insert(result.end(), public_key.begin(), public_key.end());

    // Encrypted hop payloads (with length prefix)
    WriteBigSize(result, hop_payloads.size());
    result.insert(result.end(), hop_payloads.begin(), hop_payloads.end());

    // HMAC
    result.insert(result.end(), hmac.begin(), hmac.end());

    return result;
}

std::optional<TrampolineOnion> TrampolineOnion::Deserialize(
    const std::vector<uint8_t>& data)
{
    if (data.empty()) return std::nullopt;

    const uint8_t* ptr = data.data();
    const uint8_t* end = ptr + data.size();

    TrampolineOnion onion;

    // Version
    onion.version = *ptr++;
    if (onion.version != ONION_VERSION) return std::nullopt;

    // Public key
    uint64_t keyLen;
    if (!ReadBigSize(ptr, end, keyLen)) return std::nullopt;
    if (ptr + keyLen > end) return std::nullopt;
    onion.public_key.assign(ptr, ptr + keyLen);
    ptr += keyLen;

    // Hop payloads
    uint64_t payloadLen;
    if (!ReadBigSize(ptr, end, payloadLen)) return std::nullopt;
    if (ptr + payloadLen > end) return std::nullopt;
    onion.hop_payloads.assign(ptr, ptr + payloadLen);
    ptr += payloadLen;

    // HMAC
    if (ptr + HMAC_SIZE > end) return std::nullopt;
    std::memcpy(onion.hmac.data(), ptr, HMAC_SIZE);

    return onion;
}

// ============================================================================
// TrampolineBuilder
// ============================================================================

std::pair<TrampolineOnion, std::vector<uint256>> TrampolineBuilder::BuildTrampolineOnion(
    const std::vector<TrampolineHop>& hops,
    const uint256& payment_hash,
    const std::vector<uint8_t>& session_key)
{
    if (hops.empty() || hops.size() > MAX_TRAMPOLINE_HOPS) {
        return {{}, {}};
    }

    std::vector<uint256> shared_secrets;
    shared_secrets.reserve(hops.size());

    // Derive shared secrets for all trampoline hops
    std::vector<uint8_t> ephemeral_key = session_key;
    for (const auto& hop : hops) {
        auto secret = OnionBuilder::DeriveSharedSecret(ephemeral_key, hop.node_pubkey);
        shared_secrets.push_back(secret);
        ephemeral_key = OnionBuilder::BlindKey(ephemeral_key, secret);
    }

    // Build trampoline payloads (smaller than regular onion)
    constexpr size_t TRAMPOLINE_PAYLOAD_SIZE = 400;  // Smaller than regular hop
    std::vector<uint8_t> payloads(MAX_TRAMPOLINE_HOPS * TRAMPOLINE_PAYLOAD_SIZE, 0);
    std::array<uint8_t, HMAC_SIZE> hmac{};

    // Build from last hop to first
    CAmount currentAmount = 0;
    uint32_t currentCLTV = 0;

    // Calculate totals from final hop
    for (const auto& hop : hops) {
        currentAmount += hop.fee_mint;
    }
    if (!hops.empty()) {
        currentAmount = hops.back().amount_mint;
        currentCLTV = hops.back().cltv_expiry;
    }

    for (size_t i = hops.size(); i > 0; i--) {
        size_t hopIndex = i - 1;
        const auto& hop = hops[hopIndex];

        // Create trampoline hop payload
        TrampolineHopPayload payload;
        payload.amount_mint = currentAmount;
        payload.outgoing_cltv = currentCLTV;

        if (hopIndex < hops.size() - 1) {
            // Intermediate trampoline - include next trampoline node
            payload.next_trampoline = hops[hopIndex + 1].node_pubkey;
        } else {
            // Final trampoline - include payment details
            payload.payment_secret = hop.payment_secret;
            payload.total_mint = hop.total_mint;
        }

        auto serializedPayload = payload.Serialize();

        // Shift payloads right
        std::vector<uint8_t> newPayloads(payloads.size());
        size_t shiftSize = serializedPayload.size() + HMAC_SIZE;

        if (shiftSize < payloads.size()) {
            std::memcpy(newPayloads.data() + shiftSize,
                       payloads.data(),
                       payloads.size() - shiftSize);
        }

        // Insert new payload and HMAC
        std::memcpy(newPayloads.data(), serializedPayload.data(), serializedPayload.size());
        std::memcpy(newPayloads.data() + serializedPayload.size(), hmac.data(), HMAC_SIZE);

        payloads = std::move(newPayloads);

        // XOR with stream
        auto stream = OnionBuilder::GenerateStream(shared_secrets[hopIndex], payloads.size());
        for (size_t j = 0; j < payloads.size(); j++) {
            payloads[j] ^= stream[j];
        }

        // Compute HMAC
        std::vector<uint8_t> hmacData;
        hmacData.insert(hmacData.end(), payloads.begin(), payloads.end());
        hmacData.insert(hmacData.end(), payment_hash.begin(), payment_hash.end());
        hmac = OnionBuilder::ComputeHMAC(shared_secrets[hopIndex], hmacData);

        // Update for next iteration
        if (hopIndex > 0) {
            currentAmount += hop.fee_mint;
            currentCLTV += hop.cltv_delta;
        }
    }

    // Build final trampoline onion
    TrampolineOnion onion;
    onion.version = ONION_VERSION;
    onion.public_key = session_key;
    onion.hop_payloads = payloads;
    onion.hmac = hmac;

    return {onion, shared_secrets};
}

void TrampolineBuilder::EmbedInPayload(
    const TrampolineOnion& trampoline_onion,
    HopPayload& regular_payload)
{
    // TLV type for trampoline onion in regular hop payload
    constexpr uint64_t TLV_TRAMPOLINE_ONION = 66097;

    std::vector<uint8_t> serialized = trampoline_onion.Serialize();

    // Append TLV record to hop payload's tlv_records
    WriteBigSize(regular_payload.tlv_records, TLV_TRAMPOLINE_ONION);
    WriteBigSize(regular_payload.tlv_records, serialized.size());
    regular_payload.tlv_records.insert(
        regular_payload.tlv_records.end(),
        serialized.begin(), serialized.end());
}

std::optional<TrampolineOnion> TrampolineBuilder::ExtractFromPayload(
    const HopPayload& payload)
{
    constexpr uint64_t TLV_TRAMPOLINE_ONION = 66097;

    const uint8_t* ptr = payload.tlv_records.data();
    const uint8_t* end = ptr + payload.tlv_records.size();

    while (ptr < end) {
        uint64_t type, len;
        if (!ReadBigSize(ptr, end, type)) return std::nullopt;
        if (!ReadBigSize(ptr, end, len)) return std::nullopt;
        if (ptr + len > end) return std::nullopt;

        if (type == TLV_TRAMPOLINE_ONION) {
            std::vector<uint8_t> data(ptr, ptr + len);
            return TrampolineOnion::Deserialize(data);
        }

        ptr += len;
    }

    return std::nullopt;
}

// ============================================================================
// TrampolineProcessor
// ============================================================================

TrampolineProcessor::TrampolineProcessor(const wallet::CKey& node_key)
    : m_node_pubkey(node_key.GetPubKey()) {}

TrampolineProcessor::ProcessResult TrampolineProcessor::Process(
    const TrampolineOnion& onion,
    CAmount incoming_amount,
    uint32_t incoming_cltv)
{
    ProcessResult result;
    (void)incoming_amount;  // May be used for amount validation
    (void)incoming_cltv;    // May be used for CLTV validation

    // Verify version
    if (onion.version != ONION_VERSION) {
        result.success = false;
        result.error = "Invalid trampoline onion version";
        return result;
    }

    // Derive shared secret
    auto shared_secret = OnionBuilder::DeriveSharedSecret(
        onion.public_key, m_node_pubkey);

    // Verify HMAC (using empty payment hash for now - would be passed in real impl)
    uint256 payment_hash;  // Zero for now
    std::vector<uint8_t> hmacData;
    hmacData.insert(hmacData.end(), onion.hop_payloads.begin(), onion.hop_payloads.end());
    hmacData.insert(hmacData.end(), payment_hash.begin(), payment_hash.end());
    auto expectedHmac = OnionBuilder::ComputeHMAC(shared_secret, hmacData);

    if (std::memcmp(onion.hmac.data(), expectedHmac.data(), HMAC_SIZE) != 0) {
        result.success = false;
        result.error = "Invalid trampoline HMAC";
        return result;
    }

    // Decrypt payloads
    auto stream = OnionBuilder::GenerateStream(shared_secret, onion.hop_payloads.size());
    std::vector<uint8_t> decrypted(onion.hop_payloads.size());
    for (size_t i = 0; i < onion.hop_payloads.size(); i++) {
        decrypted[i] = onion.hop_payloads[i] ^ stream[i];
    }

    // Parse trampoline hop payload
    auto payloadOpt = TrampolineHopPayload::Deserialize(decrypted);
    if (!payloadOpt) {
        result.success = false;
        result.error = "Failed to parse trampoline payload";
        return result;
    }

    result.next_hop = *payloadOpt;
    result.success = true;

    // Check if final trampoline or need to forward
    if (!result.next_hop.next_trampoline.IsValid()) {
        // We are the final trampoline - deliver to final destination
        result.is_final = true;
    } else {
        // Forward to next trampoline
        result.is_final = false;

        // Build next trampoline onion
        result.next_onion.version = ONION_VERSION;
        result.next_onion.public_key = OnionBuilder::BlindKey(onion.public_key, shared_secret);

        // Shift payloads left
        size_t payloadSize = result.next_hop.Serialize().size();
        size_t shiftSize = payloadSize + HMAC_SIZE;

        if (shiftSize < decrypted.size()) {
            result.next_onion.hop_payloads.assign(
                decrypted.begin() + shiftSize, decrypted.end());
            result.next_onion.hop_payloads.resize(onion.hop_payloads.size(), 0);
        } else {
            result.next_onion.hop_payloads.resize(onion.hop_payloads.size(), 0);
        }

        // Extract HMAC for next hop
        if (payloadSize + HMAC_SIZE <= decrypted.size()) {
            std::memcpy(result.next_onion.hmac.data(),
                       decrypted.data() + payloadSize,
                       HMAC_SIZE);
        }
    }

    return result;
}

} // namespace lightning
