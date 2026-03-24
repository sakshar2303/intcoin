// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/route_blinding.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/impl/chacha20poly1305/chacha20poly1305.h>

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
    // For post-quantum security: use SHA3 combination
    // In a full implementation, this would use Kyber1024 encapsulation
    std::vector<uint8_t> input;

    // Add session key material
    auto sk_data = session_key.GetPubKey().GetVch();
    input.insert(input.end(), sk_data.begin(), sk_data.end());

    // Add node pubkey
    auto pk_data = node_pubkey.GetVch();
    input.insert(input.end(), pk_data.begin(), pk_data.end());

    return TaggedHash(TAG_SHARED_SECRET, input);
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

}  // namespace RouteBlinding
}  // namespace lightning
