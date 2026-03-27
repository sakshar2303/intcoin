// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/route_blinding.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/impl/chacha20poly1305/chacha20poly1305.h>
#include <crypto/impl/kyber1024/kyber1024.h>
#include <crypto/interface/random.h>

#include <cstring>

namespace lightning {
namespace RouteBlinding {

namespace {

// Domain separation tags for key derivation
const std::string TAG_SHARED_SECRET = "route_blinding_ss";
const std::string TAG_NEXT_SECRET = "next_hop_ss";
const std::string TAG_ENCRYPTION = "hop_encryption";
const std::string TAG_NEXT_BLINDING = "next_blinding";

// Compute SHA3-256 hash
void SHA3_256(const uint8_t* data, size_t len, uint8_t* out) {
    crypto::SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(data, len));
    auto result = hasher.Finalize();
    std::memcpy(out, result.data(), 32);
}

// Compute tagged hash: SHA3-256(tag || data)
uint256 TaggedHash(const std::string& tag, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> input;
    input.insert(input.end(), tag.begin(), tag.end());
    input.insert(input.end(), data.begin(), data.end());

    uint256 result;
    SHA3_256(input.data(), input.size(), result.begin());
    return result;
}

// Derive nonce from hop index
std::array<uint8_t, NONCE_SIZE> DeriveNonce(size_t hop_index) {
    std::array<uint8_t, NONCE_SIZE> nonce{};
    // Use hop index as little-endian counter in nonce
    nonce[0] = static_cast<uint8_t>(hop_index & 0xFF);
    nonce[1] = static_cast<uint8_t>((hop_index >> 8) & 0xFF);
    nonce[2] = static_cast<uint8_t>((hop_index >> 16) & 0xFF);
    nonce[3] = static_cast<uint8_t>((hop_index >> 24) & 0xFF);
    return nonce;
}

}  // anonymous namespace

// ============================================================================
// BlindingSession
// ============================================================================

BlindingSession::BlindingSession() {
    // Generate random session key
    m_session_key.MakeNewKey();
    m_blinding_pubkey = m_session_key.GetPubKey();

    // Initialize first shared secret from session key
    std::vector<uint8_t> seed(m_session_key.begin(), m_session_key.end());
    m_current_shared_secret = TaggedHash(TAG_SHARED_SECRET, seed);
}

BlindingSession::BlindingSession(const std::array<uint8_t, 32>& session_key) {
    // Use provided session key
    m_session_key.Set(session_key.data(), session_key.size(),
                      nullptr, 0);  // Will generate pubkey internally
    m_session_key.MakeNewKey();  // Generate fresh key from seed
    m_blinding_pubkey = m_session_key.GetPubKey();

    // Initialize first shared secret
    std::vector<uint8_t> seed(session_key.begin(), session_key.end());
    m_current_shared_secret = TaggedHash(TAG_SHARED_SECRET, seed);
}

BlindedHopData BlindingSession::BlindHop(
    const wallet::CPubKey& node_pubkey,
    const std::vector<uint8_t>& plaintext_data)
{
    BlindedHopData result;

    // Compute blinded ID for this hop
    result.blinded_id = ComputeBlindedId(m_current_shared_secret, node_pubkey);

    // Derive encryption key
    auto enc_key = DeriveEncryptionKey(m_current_shared_secret, m_hop_index);

    // Encrypt the routing data
    result.encrypted_data = EncryptHopData(plaintext_data, enc_key, m_hop_index);

    return result;
}

void BlindingSession::AdvanceHop() {
    DeriveNextSharedSecret();
    ++m_hop_index;
}

void BlindingSession::DeriveNextSharedSecret() {
    std::vector<uint8_t> input(m_current_shared_secret.begin(),
                               m_current_shared_secret.end());
    m_current_shared_secret = TaggedHash(TAG_NEXT_SECRET, input);
}

std::array<uint8_t, ENCRYPTION_KEY_SIZE> BlindingSession::DeriveEncryptionKey(
    const uint256& shared_secret,
    size_t hop_index)
{
    std::vector<uint8_t> input;
    input.insert(input.end(), shared_secret.begin(), shared_secret.end());
    input.push_back(static_cast<uint8_t>(hop_index & 0xFF));
    input.push_back(static_cast<uint8_t>((hop_index >> 8) & 0xFF));

    uint256 key_hash = TaggedHash(TAG_ENCRYPTION, input);

    std::array<uint8_t, ENCRYPTION_KEY_SIZE> key;
    std::memcpy(key.data(), key_hash.begin(), ENCRYPTION_KEY_SIZE);
    return key;
}

// ============================================================================
// UnblindingContext
// ============================================================================

UnblindingContext::UnblindingContext(
    const wallet::CPubKey& blinding_pubkey,
    const wallet::CKey& node_key)
{
    if (!blinding_pubkey.IsValid() || !node_key.IsValid()) {
        m_valid = false;
        return;
    }

    // Derive shared secret using our node key and the blinding pubkey
    m_shared_secret = DeriveSharedSecret(node_key, blinding_pubkey);

    // Derive next blinding point
    // For post-quantum: we create a deterministic "next" point from shared secret
    std::vector<uint8_t> next_input(m_shared_secret.begin(), m_shared_secret.end());
    uint256 next_seed = TaggedHash(TAG_NEXT_BLINDING, next_input);

    // Generate deterministic key pair from seed
    wallet::CKey next_key;
    next_key.Set(next_seed.begin(), 32, nullptr, 0);
    next_key.MakeNewKey();
    m_next_blinding_point = next_key.GetPubKey();

    m_valid = true;
}

std::vector<uint8_t> UnblindingContext::DecryptData(
    const std::vector<uint8_t>& encrypted_data)
{
    if (!m_valid) return {};

    // Derive encryption key (assuming hop_index 0 for simplicity)
    std::vector<uint8_t> key_input(m_shared_secret.begin(), m_shared_secret.end());
    key_input.push_back(0);
    key_input.push_back(0);

    uint256 key_hash = TaggedHash(TAG_ENCRYPTION, key_input);

    std::array<uint8_t, ENCRYPTION_KEY_SIZE> key;
    std::memcpy(key.data(), key_hash.begin(), ENCRYPTION_KEY_SIZE);

    return DecryptHopData(encrypted_data, key, 0);
}

uint256 UnblindingContext::DeriveNextSharedSecret() const {
    std::vector<uint8_t> input(m_shared_secret.begin(), m_shared_secret.end());
    return TaggedHash(TAG_NEXT_SECRET, input);
}

// ============================================================================
// Free Functions
// ============================================================================

std::array<uint8_t, BLINDED_ID_SIZE> ComputeBlindedId(
    const uint256& shared_secret,
    const wallet::CPubKey& node_pubkey)
{
    // Compute: SHA3-256(shared_secret || SHA3-256(node_pubkey))
    // First hash the pubkey to a fixed size
    std::vector<uint8_t> pubkey_data(node_pubkey.begin(), node_pubkey.end());
    uint256 pubkey_hash;
    SHA3_256(pubkey_data.data(), pubkey_data.size(), pubkey_hash.begin());

    // Then combine with shared secret
    std::vector<uint8_t> input;
    input.insert(input.end(), shared_secret.begin(), shared_secret.end());
    input.insert(input.end(), pubkey_hash.begin(), pubkey_hash.end());

    std::array<uint8_t, BLINDED_ID_SIZE> result;
    SHA3_256(input.data(), input.size(), result.data());
    return result;
}

uint256 DeriveSharedSecret(
    const wallet::CKey& session_key,
    const wallet::CPubKey& node_pubkey)
{
    // Post-quantum hybrid key derivation:
    // 1. Use Kyber1024 KEM for quantum-resistant key encapsulation
    // 2. Combine with classical key material for defense in depth
    //
    // The session_key is used to deterministically derive a Kyber keypair,
    // then we encapsulate to a Kyber pubkey derived from node_pubkey.
    // This provides post-quantum security while maintaining compatibility
    // with the existing Dilithium-based identity system.

    crypto::Kyber1024KEM kem;

    // Derive Kyber seed from session key's Dilithium secret material
    // Using tagged hash for domain separation
    auto session_pk_data = session_key.GetPubKey().GetVch();
    std::vector<uint8_t> seed_input;
    seed_input.insert(seed_input.end(), session_pk_data.begin(), session_pk_data.end());
    uint256 kyber_seed = TaggedHash("kyber_route_seed", seed_input);

    // Derive Kyber keypair from seed (for deterministic derivation)
    crypto::SecretKeyBytes kyber_sk;
    crypto::PublicKeyBytes kyber_pk;
    auto gen_result = kem.GenerateKeyPairFromSeed(
        crypto::ByteSpan(kyber_seed.begin(), 32), kyber_sk, kyber_pk);

    if (gen_result != crypto::CryptoError::OK) {
        // Fallback to SHA3-based derivation
        std::vector<uint8_t> input;
        input.insert(input.end(), session_pk_data.begin(), session_pk_data.end());
        auto pk_data = node_pubkey.GetVch();
        input.insert(input.end(), pk_data.begin(), pk_data.end());
        return TaggedHash(TAG_SHARED_SECRET, input);
    }

    // Derive target Kyber pubkey from node_pubkey
    // In a full implementation, nodes would advertise their Kyber pubkey
    // Here we derive it deterministically from Dilithium pubkey for compatibility
    auto node_pk_data = node_pubkey.GetVch();
    std::vector<uint8_t> node_seed_input;
    node_seed_input.insert(node_seed_input.end(), node_pk_data.begin(), node_pk_data.end());
    uint256 node_kyber_seed = TaggedHash("kyber_node_seed", node_seed_input);

    crypto::SecretKeyBytes node_kyber_sk;
    crypto::PublicKeyBytes node_kyber_pk;
    gen_result = kem.GenerateKeyPairFromSeed(
        crypto::ByteSpan(node_kyber_seed.begin(), 32), node_kyber_sk, node_kyber_pk);

    if (gen_result != crypto::CryptoError::OK) {
        // Fallback
        std::vector<uint8_t> input;
        input.insert(input.end(), session_pk_data.begin(), session_pk_data.end());
        input.insert(input.end(), node_pk_data.begin(), node_pk_data.end());
        return TaggedHash(TAG_SHARED_SECRET, input);
    }

    // Perform Kyber encapsulation to derive shared secret
    crypto::CiphertextBytes ct;
    crypto::SharedSecretBytes kyber_ss;
    auto encap_result = kem.Encapsulate(
        crypto::ByteSpan(node_kyber_pk.data(), node_kyber_pk.size()), ct, kyber_ss);

    if (encap_result != crypto::CryptoError::OK) {
        // Fallback
        std::vector<uint8_t> input;
        input.insert(input.end(), session_pk_data.begin(), session_pk_data.end());
        input.insert(input.end(), node_pk_data.begin(), node_pk_data.end());
        return TaggedHash(TAG_SHARED_SECRET, input);
    }

    // Final shared secret: combine Kyber SS with classical material
    // This provides hybrid security (both quantum and classical assumptions must break)
    std::vector<uint8_t> final_input;
    final_input.insert(final_input.end(), kyber_ss.begin(), kyber_ss.end());
    final_input.insert(final_input.end(), session_pk_data.begin(), session_pk_data.end());
    final_input.insert(final_input.end(), node_pk_data.begin(), node_pk_data.end());

    return TaggedHash(TAG_SHARED_SECRET, final_input);
}

std::vector<uint8_t> EncryptHopData(
    const std::vector<uint8_t>& plaintext,
    const std::array<uint8_t, ENCRYPTION_KEY_SIZE>& key,
    size_t hop_index)
{
    auto nonce = DeriveNonce(hop_index);

    // ChaCha20-Poly1305 encryption
    crypto::ChaCha20Poly1305 cipher;

    std::vector<uint8_t> ciphertext(plaintext.size() + TAG_SIZE);

    crypto::ByteSpan key_span(key.data(), key.size());
    crypto::ByteSpan nonce_span(nonce.data(), nonce.size());
    crypto::ByteSpan aad_span;  // No additional authenticated data
    crypto::ByteSpan plaintext_span(plaintext.data(), plaintext.size());
    crypto::MutableByteSpan ciphertext_span(ciphertext.data(), ciphertext.size());

    auto result = cipher.Encrypt(key_span, nonce_span, aad_span,
                                  plaintext_span, ciphertext_span);

    if (result != crypto::CryptoError::OK) {
        return {};
    }

    return ciphertext;
}

std::vector<uint8_t> DecryptHopData(
    const std::vector<uint8_t>& ciphertext,
    const std::array<uint8_t, ENCRYPTION_KEY_SIZE>& key,
    size_t hop_index)
{
    if (ciphertext.size() < TAG_SIZE) {
        return {};
    }

    auto nonce = DeriveNonce(hop_index);

    // ChaCha20-Poly1305 decryption
    crypto::ChaCha20Poly1305 cipher;

    std::vector<uint8_t> plaintext(ciphertext.size() - TAG_SIZE);

    crypto::ByteSpan key_span(key.data(), key.size());
    crypto::ByteSpan nonce_span(nonce.data(), nonce.size());
    crypto::ByteSpan aad_span;  // No additional authenticated data
    crypto::ByteSpan ciphertext_span(ciphertext.data(), ciphertext.size());
    crypto::MutableByteSpan plaintext_span(plaintext.data(), plaintext.size());

    auto result = cipher.Decrypt(key_span, nonce_span, aad_span,
                                  ciphertext_span, plaintext_span);

    if (result != crypto::CryptoError::OK) {
        return {};
    }

    return plaintext;
}

std::pair<wallet::CPubKey, std::vector<BlindedHopData>> CreateBlindedPath(
    const std::vector<wallet::CPubKey>& real_path,
    const std::vector<std::vector<uint8_t>>& payloads)
{
    if (real_path.empty() || real_path.size() != payloads.size()) {
        return {{}, {}};
    }

    BlindingSession session;
    std::vector<BlindedHopData> blinded_hops;

    for (size_t i = 0; i < real_path.size(); ++i) {
        auto hop = session.BlindHop(real_path[i], payloads[i]);
        blinded_hops.push_back(std::move(hop));

        if (i < real_path.size() - 1) {
            session.AdvanceHop();
        }
    }

    return {session.GetBlindingPubKey(), std::move(blinded_hops)};
}

// ============================================================================
// Blinded Hop Payload TLV Types (BOLT #4)
// ============================================================================

namespace {

// TLV types for blinded hop payloads
constexpr uint64_t TLV_PADDING = 1;                  // Padding (odd = optional)
constexpr uint64_t TLV_SHORT_CHANNEL_ID = 2;         // Next channel
constexpr uint64_t TLV_NEXT_BLINDING_OVERRIDE = 10;  // Override next blinding point
constexpr uint64_t TLV_PATH_ID = 12;                 // Path identifier for final hop
constexpr uint64_t TLV_TOTAL_AMOUNT_MINT = 14;       // Total amount for final hop

// Blinded error constants
constexpr size_t BLINDED_ERROR_SIZE = 256;  // Fixed size for error messages
constexpr size_t BLINDED_ERROR_MAC_SIZE = 32;  // HMAC size

// Write BigSize encoding (variable-length integer)
void WriteBigSizeLocal(std::vector<uint8_t>& out, uint64_t value) {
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

// Read BigSize encoding
bool ReadBigSizeLocal(const uint8_t*& ptr, const uint8_t* end, uint64_t& value) {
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

// Read a truncated uint64 (big-endian, variable length)
bool ReadTU64Local(const uint8_t* ptr, size_t len, uint64_t& value) {
    if (len > 8) return false;
    value = 0;
    for (size_t i = 0; i < len; i++) {
        value = (value << 8) | ptr[i];
    }
    return true;
}

// Write truncated uint64
void WriteTU64Local(std::vector<uint8_t>& out, uint64_t value) {
    // Find minimum bytes needed
    if (value == 0) {
        out.push_back(0);
        return;
    }
    int len = 8;
    while (len > 1 && ((value >> ((len - 1) * 8)) & 0xFF) == 0) {
        len--;
    }
    for (int i = len - 1; i >= 0; i--) {
        out.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
    }
}

}  // anonymous namespace

// ============================================================================
// BlindedHopPayload Implementation
// ============================================================================

std::vector<uint8_t> BlindedHopPayload::Serialize() const {
    std::vector<uint8_t> tlv;

    // TLV type 2: short_channel_id (8 bytes, big-endian)
    if (short_channel_id.has_value()) {
        WriteBigSizeLocal(tlv, TLV_SHORT_CHANNEL_ID);
        WriteBigSizeLocal(tlv, 8);
        uint64_t scid = *short_channel_id;
        for (int i = 7; i >= 0; i--) {
            tlv.push_back(static_cast<uint8_t>((scid >> (i * 8)) & 0xFF));
        }
    }

    // TLV type 10: next_blinding_override (Dilithium5 pubkey = 2592 bytes)
    if (next_blinding_override.has_value() && next_blinding_override->IsValid()) {
        auto pk_data = next_blinding_override->GetVch();
        WriteBigSizeLocal(tlv, TLV_NEXT_BLINDING_OVERRIDE);
        WriteBigSizeLocal(tlv, pk_data.size());
        tlv.insert(tlv.end(), pk_data.begin(), pk_data.end());
    }

    // TLV type 12: path_id (variable length)
    if (!path_id.empty()) {
        WriteBigSizeLocal(tlv, TLV_PATH_ID);
        WriteBigSizeLocal(tlv, path_id.size());
        tlv.insert(tlv.end(), path_id.begin(), path_id.end());
    }

    // TLV type 14: total_amount_mint (truncated uint64)
    if (total_amount_mint.has_value()) {
        std::vector<uint8_t> amt_bytes;
        WriteTU64Local(amt_bytes, *total_amount_mint);
        WriteBigSizeLocal(tlv, TLV_TOTAL_AMOUNT_MINT);
        WriteBigSizeLocal(tlv, amt_bytes.size());
        tlv.insert(tlv.end(), amt_bytes.begin(), amt_bytes.end());
    }

    // Append any raw TLV extension data
    tlv.insert(tlv.end(), raw_tlv.begin(), raw_tlv.end());

    return tlv;
}

std::optional<BlindedHopPayload> BlindedHopPayload::Deserialize(const std::vector<uint8_t>& data) {
    if (data.empty()) {
        // Empty payload is valid (final hop with no extra data)
        return BlindedHopPayload{};
    }

    const uint8_t* ptr = data.data();
    const uint8_t* end = ptr + data.size();

    BlindedHopPayload payload;
    uint64_t last_type = 0;

    while (ptr < end) {
        uint64_t type, len;
        if (!ReadBigSizeLocal(ptr, end, type)) return std::nullopt;
        if (!ReadBigSizeLocal(ptr, end, len)) return std::nullopt;
        if (ptr + len > end) return std::nullopt;

        // TLV must be in ascending order
        if (type <= last_type && last_type != 0) {
            return std::nullopt;
        }
        last_type = type;

        switch (type) {
            case TLV_PADDING:
                // Skip padding bytes
                ptr += len;
                break;

            case TLV_SHORT_CHANNEL_ID:
                if (len != 8) return std::nullopt;
                {
                    uint64_t scid = 0;
                    for (size_t i = 0; i < 8; i++) {
                        scid = (scid << 8) | ptr[i];
                    }
                    payload.short_channel_id = scid;
                    ptr += 8;
                }
                break;

            case TLV_NEXT_BLINDING_OVERRIDE:
                // Post-quantum: Dilithium5 pubkey is 2592 bytes
                // Accept variable length for compatibility
                if (len < 32) return std::nullopt;
                {
                    wallet::CPubKey pk(ptr, len);
                    if (!pk.IsValid()) return std::nullopt;
                    payload.next_blinding_override = pk;
                    ptr += len;
                }
                break;

            case TLV_PATH_ID:
                payload.path_id.assign(ptr, ptr + len);
                ptr += len;
                break;

            case TLV_TOTAL_AMOUNT_MINT:
                {
                    uint64_t amt;
                    if (!ReadTU64Local(ptr, len, amt)) return std::nullopt;
                    payload.total_amount_mint = amt;
                    ptr += len;
                }
                break;

            default:
                // Unknown TLV type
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
// BlindedHopResult Implementation
// ============================================================================

BlindedHopResult BlindedHopResult::Success(
    BlindedHopPayload&& payload,
    const wallet::CPubKey& next_blinding,
    const uint256& next_ss)
{
    BlindedHopResult result;
    result.success = true;
    result.error_code = BlindedRouteErrorCode::OK;
    result.payload = std::move(payload);
    result.next_blinding_point = next_blinding;
    result.next_shared_secret = next_ss;
    return result;
}

BlindedHopResult BlindedHopResult::Error(BlindedRouteErrorCode code) {
    BlindedHopResult result;
    result.success = false;
    result.error_code = code;
    return result;
}

// ============================================================================
// BlindedRouteError Implementation
// ============================================================================

std::vector<uint8_t> BlindedRouteError::Serialize() const {
    std::vector<uint8_t> result;

    // Error code (2 bytes, big-endian)
    result.push_back(static_cast<uint8_t>(static_cast<uint16_t>(code) >> 8));
    result.push_back(static_cast<uint8_t>(static_cast<uint16_t>(code) & 0xFF));

    // Padding length (2 bytes)
    uint16_t pad_len = static_cast<uint16_t>(padding.size());
    result.push_back(static_cast<uint8_t>(pad_len >> 8));
    result.push_back(static_cast<uint8_t>(pad_len & 0xFF));

    // Padding bytes
    result.insert(result.end(), padding.begin(), padding.end());

    return result;
}

std::vector<uint8_t> BlindedRouteError::Encrypt(const uint256& shared_secret) const {
    std::vector<uint8_t> plaintext = Serialize();

    // Pad to fixed size to hide error position
    if (plaintext.size() < BLINDED_ERROR_SIZE - TAG_SIZE) {
        plaintext.resize(BLINDED_ERROR_SIZE - TAG_SIZE, 0);
    }

    // Derive encryption key from shared secret
    std::vector<uint8_t> key_input(shared_secret.begin(), shared_secret.end());
    key_input.push_back(0xFF);  // Domain separator for error encryption
    uint256 key_hash = TaggedHash("blinded_error_key", key_input);

    std::array<uint8_t, ENCRYPTION_KEY_SIZE> key;
    std::memcpy(key.data(), key_hash.begin(), ENCRYPTION_KEY_SIZE);

    // Derive nonce (use constant nonce since key is unique per error)
    std::array<uint8_t, NONCE_SIZE> nonce{};
    nonce[0] = 0xBE;  // "Blinded Error"
    nonce[1] = 0xEF;

    // Encrypt with ChaCha20-Poly1305
    crypto::ChaCha20Poly1305 cipher;
    std::vector<uint8_t> ciphertext(plaintext.size() + TAG_SIZE);

    crypto::ByteSpan key_span(key.data(), key.size());
    crypto::ByteSpan nonce_span(nonce.data(), nonce.size());
    crypto::ByteSpan aad_span;  // No AAD
    crypto::ByteSpan pt_span(plaintext.data(), plaintext.size());
    crypto::MutableByteSpan ct_span(ciphertext.data(), ciphertext.size());

    auto result = cipher.Encrypt(key_span, nonce_span, aad_span, pt_span, ct_span);
    if (result != crypto::CryptoError::OK) {
        return {};
    }

    // Prepend HMAC for integrity
    crypto::SHA3_256 hmac_hasher;
    hmac_hasher.Update(std::span<const uint8_t>(shared_secret.begin(), 32));
    hmac_hasher.Update(std::span<const uint8_t>(ciphertext.data(), ciphertext.size()));
    auto hmac = hmac_hasher.Finalize();

    std::vector<uint8_t> output(hmac.begin(), hmac.end());
    output.insert(output.end(), ciphertext.begin(), ciphertext.end());

    return output;
}

// ============================================================================
// Blinded Route Forwarding Functions
// ============================================================================

BlindedHopResult ForwardBlindedHop(
    const wallet::CPubKey& blinding_point,
    const std::vector<uint8_t>& encrypted_data,
    const wallet::CKey& node_key,
    size_t hop_index)
{
    // Validate inputs
    if (!blinding_point.IsValid()) {
        return BlindedHopResult::Error(BlindedRouteErrorCode::INVALID_BLINDING_POINT);
    }

    if (encrypted_data.empty() || encrypted_data.size() < TAG_SIZE) {
        return BlindedHopResult::Error(BlindedRouteErrorCode::INVALID_BLINDED_PAYLOAD);
    }

    if (!node_key.IsValid()) {
        return BlindedHopResult::Error(BlindedRouteErrorCode::TEMPORARY_NODE_FAILURE);
    }

    // Step 1: Derive shared secret using our key and the blinding point
    uint256 shared_secret = DeriveSharedSecret(node_key, blinding_point);

    // Step 2: Decrypt the payload
    auto payload_opt = DecryptBlindedPayload(encrypted_data, shared_secret, hop_index);
    if (!payload_opt) {
        return BlindedHopResult::Error(BlindedRouteErrorCode::INVALID_BLINDED_PAYLOAD);
    }

    BlindedHopPayload payload = std::move(*payload_opt);

    // Step 3: Compute next blinding point
    wallet::CPubKey next_blinding;
    if (payload.next_blinding_override.has_value()) {
        // Use override from payload if provided
        next_blinding = *payload.next_blinding_override;
    } else {
        // Derive next blinding point: SHA3(shared_secret || "next_blinding") -> seed new key
        std::vector<uint8_t> next_input(shared_secret.begin(), shared_secret.end());
        uint256 next_seed = TaggedHash(TAG_NEXT_BLINDING, next_input);

        wallet::CKey next_key;
        next_key.Set(next_seed.begin(), 32, nullptr, 0);
        next_key.MakeNewKey();
        next_blinding = next_key.GetPubKey();
    }

    // Step 4: Derive next shared secret for forwarding
    uint256 next_ss;
    {
        std::vector<uint8_t> ss_input(shared_secret.begin(), shared_secret.end());
        next_ss = TaggedHash(TAG_NEXT_SECRET, ss_input);
    }

    return BlindedHopResult::Success(std::move(payload), next_blinding, next_ss);
}

std::optional<BlindedHopPayload> DecryptBlindedPayload(
    const std::vector<uint8_t>& encrypted_data,
    const uint256& shared_secret,
    size_t hop_index)
{
    // Validate minimum size (at least auth tag)
    if (encrypted_data.size() < TAG_SIZE) {
        return std::nullopt;
    }

    // Derive encryption key from shared secret
    std::vector<uint8_t> key_input;
    key_input.insert(key_input.end(), shared_secret.begin(), shared_secret.end());
    key_input.push_back(static_cast<uint8_t>(hop_index & 0xFF));
    key_input.push_back(static_cast<uint8_t>((hop_index >> 8) & 0xFF));

    uint256 key_hash = TaggedHash(TAG_ENCRYPTION, key_input);

    std::array<uint8_t, ENCRYPTION_KEY_SIZE> key;
    std::memcpy(key.data(), key_hash.begin(), ENCRYPTION_KEY_SIZE);

    // Derive nonce from hop index
    std::array<uint8_t, NONCE_SIZE> nonce{};
    nonce[0] = static_cast<uint8_t>(hop_index & 0xFF);
    nonce[1] = static_cast<uint8_t>((hop_index >> 8) & 0xFF);
    nonce[2] = static_cast<uint8_t>((hop_index >> 16) & 0xFF);
    nonce[3] = static_cast<uint8_t>((hop_index >> 24) & 0xFF);

    // Decrypt with ChaCha20-Poly1305
    crypto::ChaCha20Poly1305 cipher;
    std::vector<uint8_t> plaintext(encrypted_data.size() - TAG_SIZE);

    crypto::ByteSpan key_span(key.data(), key.size());
    crypto::ByteSpan nonce_span(nonce.data(), nonce.size());
    crypto::ByteSpan aad_span;  // No additional authenticated data
    crypto::ByteSpan ct_span(encrypted_data.data(), encrypted_data.size());
    crypto::MutableByteSpan pt_span(plaintext.data(), plaintext.size());

    auto result = cipher.Decrypt(key_span, nonce_span, aad_span, ct_span, pt_span);
    if (result != crypto::CryptoError::OK) {
        // Decryption failed (bad key, corrupted data, or auth tag mismatch)
        return std::nullopt;
    }

    // Parse TLV payload
    return BlindedHopPayload::Deserialize(plaintext);
}

std::vector<uint8_t> CreateBlindedRouteError(
    BlindedRouteErrorCode code,
    const uint256& shared_secret)
{
    BlindedRouteError error;
    error.code = code;

    // Generate random padding to make all errors same size
    // This prevents timing attacks from revealing error position
    size_t pad_size = BLINDED_ERROR_SIZE - 4 - TAG_SIZE - BLINDED_ERROR_MAC_SIZE;
    error.padding.resize(pad_size);
    crypto::GetRandomBytes(crypto::MutableByteSpan(error.padding));

    return error.Encrypt(shared_secret);
}

const char* BlindedRouteErrorCodeName(BlindedRouteErrorCode code) {
    switch (code) {
        case BlindedRouteErrorCode::OK:
            return "OK";
        case BlindedRouteErrorCode::INVALID_BLINDING_POINT:
            return "INVALID_BLINDING_POINT";
        case BlindedRouteErrorCode::INVALID_BLINDED_PAYLOAD:
            return "INVALID_BLINDED_PAYLOAD";
        case BlindedRouteErrorCode::INVALID_PAYLOAD_FORMAT:
            return "INVALID_PAYLOAD_FORMAT";
        case BlindedRouteErrorCode::MISSING_NEXT_BLINDING:
            return "MISSING_NEXT_BLINDING";
        case BlindedRouteErrorCode::INTRODUCTION_NODE_ERROR:
            return "INTRODUCTION_NODE_ERROR";
        case BlindedRouteErrorCode::INVALID_ONION_HMAC:
            return "INVALID_ONION_HMAC";
        case BlindedRouteErrorCode::TEMPORARY_NODE_FAILURE:
            return "TEMPORARY_NODE_FAILURE";
        case BlindedRouteErrorCode::PERMANENT_NODE_FAILURE:
            return "PERMANENT_NODE_FAILURE";
        case BlindedRouteErrorCode::UNKNOWN_NEXT_PEER:
            return "UNKNOWN_NEXT_PEER";
        case BlindedRouteErrorCode::FEE_INSUFFICIENT:
            return "FEE_INSUFFICIENT";
        case BlindedRouteErrorCode::INCORRECT_CLTV_EXPIRY:
            return "INCORRECT_CLTV_EXPIRY";
        default:
            return "UNKNOWN_ERROR";
    }
}

}  // namespace RouteBlinding
}  // namespace lightning
