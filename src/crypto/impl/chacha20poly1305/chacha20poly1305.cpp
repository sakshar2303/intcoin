// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <crypto/impl/chacha20poly1305/chacha20poly1305.h>
#include <crypto/impl/sha3/sha3.h>
#include <cstring>
#include <algorithm>

namespace crypto {

// Helper: little-endian load/store
static inline uint32_t load32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static inline void store32_le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

static inline void store64_le(uint8_t* p, uint64_t v) {
    store32_le(p, static_cast<uint32_t>(v));
    store32_le(p + 4, static_cast<uint32_t>(v >> 32));
}

static inline uint32_t rotl32(uint32_t v, int c) {
    return (v << c) | (v >> (32 - c));
}

// ChaCha20 quarter round
#define QUARTERROUND(a, b, c, d) \
    a += b; d ^= a; d = rotl32(d, 16); \
    c += d; b ^= c; b = rotl32(b, 12); \
    a += b; d ^= a; d = rotl32(d, 8);  \
    c += d; b ^= c; b = rotl32(b, 7);

void ChaCha20::SetKey(ByteSpan key) {
    if (key.size() != KEY_SIZE) return;
    for (int i = 0; i < 8; i++) {
        m_key[i] = load32_le(key.data() + i * 4);
    }
}

void ChaCha20::SetNonce(ByteSpan nonce) {
    if (nonce.size() != NONCE_SIZE) return;
    for (int i = 0; i < 3; i++) {
        m_nonce[i] = load32_le(nonce.data() + i * 4);
    }
    m_counter = 0;
}

void ChaCha20::Seek(uint32_t block_counter) {
    m_counter = block_counter;
}

void ChaCha20::Block(uint8_t output[64]) {
    // ChaCha20 state: "expand 32-byte k" + key + counter + nonce
    uint32_t state[16] = {
        0x61707865, 0x3320646e, 0x79622d32, 0x6b206574,  // "expand 32-byte k"
        m_key[0], m_key[1], m_key[2], m_key[3],
        m_key[4], m_key[5], m_key[6], m_key[7],
        m_counter, m_nonce[0], m_nonce[1], m_nonce[2]
    };

    uint32_t working[16];
    std::memcpy(working, state, sizeof(state));

    // 20 rounds (10 double rounds)
    for (int i = 0; i < 10; i++) {
        // Column rounds
        QUARTERROUND(working[0], working[4], working[8],  working[12]);
        QUARTERROUND(working[1], working[5], working[9],  working[13]);
        QUARTERROUND(working[2], working[6], working[10], working[14]);
        QUARTERROUND(working[3], working[7], working[11], working[15]);
        // Diagonal rounds
        QUARTERROUND(working[0], working[5], working[10], working[15]);
        QUARTERROUND(working[1], working[6], working[11], working[12]);
        QUARTERROUND(working[2], working[7], working[8],  working[13]);
        QUARTERROUND(working[3], working[4], working[9],  working[14]);
    }

    // Add original state
    for (int i = 0; i < 16; i++) {
        working[i] += state[i];
    }

    // Serialize to output
    for (int i = 0; i < 16; i++) {
        store32_le(output + i * 4, working[i]);
    }

    m_counter++;
}

void ChaCha20::Crypt(ByteSpan input, MutableByteSpan output) {
    if (output.size() < input.size()) return;

    uint8_t keystream[64];
    size_t pos = 0;

    while (pos < input.size()) {
        Block(keystream);
        size_t to_process = std::min<size_t>(64, input.size() - pos);
        for (size_t i = 0; i < to_process; i++) {
            output[pos + i] = input[pos + i] ^ keystream[i];
        }
        pos += to_process;
    }

    SecureZero(keystream, sizeof(keystream));
}

void ChaCha20::Keystream(MutableByteSpan output) {
    uint8_t block[64];
    size_t pos = 0;

    while (pos < output.size()) {
        Block(block);
        size_t to_copy = std::min<size_t>(64, output.size() - pos);
        std::memcpy(output.data() + pos, block, to_copy);
        pos += to_copy;
    }

    SecureZero(block, sizeof(block));
}

// Poly1305 implementation

void Poly1305::Init(ByteSpan key) {
    if (key.size() != KEY_SIZE) return;

    // r (clamped)
    uint32_t t0 = load32_le(key.data() + 0);
    uint32_t t1 = load32_le(key.data() + 4);
    uint32_t t2 = load32_le(key.data() + 8);
    uint32_t t3 = load32_le(key.data() + 12);

    // Clamp r: clear bits 4,8,12,16,20,24,28,32,36,40,44,48,52,56,60,64
    m_r[0] = t0 & 0x03ffffff;
    m_r[1] = ((t0 >> 26) | (t1 << 6)) & 0x03ffff03;
    m_r[2] = ((t1 >> 20) | (t2 << 12)) & 0x03ffc0ff;
    m_r[3] = ((t2 >> 14) | (t3 << 18)) & 0x03f03fff;
    m_r[4] = (t3 >> 8) & 0x000fffff;

    // s
    m_s[0] = load32_le(key.data() + 16);
    m_s[1] = load32_le(key.data() + 20);
    m_s[2] = load32_le(key.data() + 24);
    m_s[3] = load32_le(key.data() + 28);

    // Initialize accumulator
    m_h[0] = m_h[1] = m_h[2] = m_h[3] = m_h[4] = 0;
    m_buffer_pos = 0;
}

void Poly1305::ProcessBlock(const uint8_t* block, bool is_final) {
    // Add block to accumulator
    uint32_t t0 = load32_le(block + 0);
    uint32_t t1 = load32_le(block + 4);
    uint32_t t2 = load32_le(block + 8);
    uint32_t t3 = load32_le(block + 12);

    uint64_t h0 = m_h[0] + (t0 & 0x03ffffff);
    uint64_t h1 = m_h[1] + (((t0 >> 26) | (t1 << 6)) & 0x03ffffff);
    uint64_t h2 = m_h[2] + (((t1 >> 20) | (t2 << 12)) & 0x03ffffff);
    uint64_t h3 = m_h[3] + (((t2 >> 14) | (t3 << 18)) & 0x03ffffff);
    uint64_t h4 = m_h[4] + (t3 >> 8);

    if (!is_final) {
        h4 += (1 << 24);  // Add 2^128 for non-final blocks
    }

    // Multiply by r
    uint64_t r0 = m_r[0], r1 = m_r[1], r2 = m_r[2], r3 = m_r[3], r4 = m_r[4];
    uint64_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;

    uint64_t d0 = h0*r0 + h1*s4 + h2*s3 + h3*s2 + h4*s1;
    uint64_t d1 = h0*r1 + h1*r0 + h2*s4 + h3*s3 + h4*s2;
    uint64_t d2 = h0*r2 + h1*r1 + h2*r0 + h3*s4 + h4*s3;
    uint64_t d3 = h0*r3 + h1*r2 + h2*r1 + h3*r0 + h4*s4;
    uint64_t d4 = h0*r4 + h1*r3 + h2*r2 + h3*r1 + h4*r0;

    // Partial reduction mod 2^130 - 5
    uint64_t c;
    c = d0 >> 26; m_h[0] = d0 & 0x03ffffff; d1 += c;
    c = d1 >> 26; m_h[1] = d1 & 0x03ffffff; d2 += c;
    c = d2 >> 26; m_h[2] = d2 & 0x03ffffff; d3 += c;
    c = d3 >> 26; m_h[3] = d3 & 0x03ffffff; d4 += c;
    c = d4 >> 26; m_h[4] = d4 & 0x03ffffff; m_h[0] += c * 5;
    c = m_h[0] >> 26; m_h[0] &= 0x03ffffff; m_h[1] += c;
}

void Poly1305::Update(ByteSpan data) {
    const uint8_t* in = data.data();
    size_t len = data.size();

    // Process buffered data
    if (m_buffer_pos > 0) {
        size_t to_copy = std::min(len, 16 - m_buffer_pos);
        std::memcpy(m_buffer.data() + m_buffer_pos, in, to_copy);
        m_buffer_pos += to_copy;
        in += to_copy;
        len -= to_copy;

        if (m_buffer_pos == 16) {
            ProcessBlock(m_buffer.data(), false);
            m_buffer_pos = 0;
        }
    }

    // Process full blocks
    while (len >= 16) {
        ProcessBlock(in, false);
        in += 16;
        len -= 16;
    }

    // Buffer remaining
    if (len > 0) {
        std::memcpy(m_buffer.data(), in, len);
        m_buffer_pos = len;
    }
}

void Poly1305::Finalize(MutableByteSpan output) {
    if (output.size() < TAG_SIZE) return;

    // Process final block (if any)
    if (m_buffer_pos > 0) {
        m_buffer[m_buffer_pos] = 1;  // Pad with 0x01
        std::memset(m_buffer.data() + m_buffer_pos + 1, 0, 16 - m_buffer_pos - 1);
        ProcessBlock(m_buffer.data(), true);
    }

    // Final reduction
    uint32_t c = m_h[1] >> 26; m_h[1] &= 0x03ffffff; m_h[2] += c;
    c = m_h[2] >> 26; m_h[2] &= 0x03ffffff; m_h[3] += c;
    c = m_h[3] >> 26; m_h[3] &= 0x03ffffff; m_h[4] += c;
    c = m_h[4] >> 26; m_h[4] &= 0x03ffffff; m_h[0] += c * 5;
    c = m_h[0] >> 26; m_h[0] &= 0x03ffffff; m_h[1] += c;

    // Compute h - p
    uint32_t g0 = m_h[0] + 5; c = g0 >> 26; g0 &= 0x03ffffff;
    uint32_t g1 = m_h[1] + c; c = g1 >> 26; g1 &= 0x03ffffff;
    uint32_t g2 = m_h[2] + c; c = g2 >> 26; g2 &= 0x03ffffff;
    uint32_t g3 = m_h[3] + c; c = g3 >> 26; g3 &= 0x03ffffff;
    uint32_t g4 = m_h[4] + c - (1 << 26);

    // Select h if h < p, else h - p
    uint32_t mask = (g4 >> 31) - 1;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    m_h[0] = (m_h[0] & mask) | g0;
    m_h[1] = (m_h[1] & mask) | g1;
    m_h[2] = (m_h[2] & mask) | g2;
    m_h[3] = (m_h[3] & mask) | g3;
    m_h[4] = (m_h[4] & mask) | g4;

    // h = h + s
    uint64_t f0 = (m_h[0] | (m_h[1] << 26)) + (uint64_t)m_s[0];
    uint64_t f1 = ((m_h[1] >> 6) | (m_h[2] << 20)) + (uint64_t)m_s[1];
    uint64_t f2 = ((m_h[2] >> 12) | (m_h[3] << 14)) + (uint64_t)m_s[2];
    uint64_t f3 = ((m_h[3] >> 18) | (m_h[4] << 8)) + (uint64_t)m_s[3];

    // Propagate carry
    f1 += f0 >> 32; f2 += f1 >> 32; f3 += f2 >> 32;

    // Output
    store32_le(output.data() + 0, static_cast<uint32_t>(f0));
    store32_le(output.data() + 4, static_cast<uint32_t>(f1));
    store32_le(output.data() + 8, static_cast<uint32_t>(f2));
    store32_le(output.data() + 12, static_cast<uint32_t>(f3));
}

void Poly1305::Compute(ByteSpan key, ByteSpan data, MutableByteSpan output) {
    Poly1305 mac;
    mac.Init(key);
    mac.Update(data);
    mac.Finalize(output);
}

// ChaCha20-Poly1305 AEAD

CryptoError ChaCha20Poly1305::Encrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                       ByteSpan plaintext, MutableByteSpan output) const {
    if (key.size() != KEY_SIZE) return CryptoError::INVALID_KEY_SIZE;
    if (nonce.size() != NONCE_SIZE) return CryptoError::INVALID_KEY_SIZE;
    if (output.size() < plaintext.size() + TAG_SIZE) return CryptoError::INTERNAL_ERROR;

    // Generate Poly1305 key (first 32 bytes of keystream with counter=0)
    ChaCha20 cipher;
    cipher.SetKey(key);
    cipher.SetNonce(nonce);

    uint8_t poly_key[64];
    cipher.Keystream(MutableByteSpan{poly_key, 64});

    // Encrypt plaintext (counter starts at 1)
    cipher.Seek(1);
    cipher.Crypt(plaintext, MutableByteSpan{output.data(), plaintext.size()});

    // Compute authentication tag
    // tag = Poly1305(poly_key, aad || pad(aad) || ciphertext || pad(ct) || len(aad) || len(ct))
    Poly1305 mac;
    mac.Init(ByteSpan{poly_key, 32});

    // AAD + padding
    mac.Update(aad);
    if (aad.size() % 16 != 0) {
        uint8_t pad[16] = {0};
        mac.Update(ByteSpan{pad, 16 - (aad.size() % 16)});
    }

    // Ciphertext + padding
    mac.Update(ByteSpan{output.data(), plaintext.size()});
    if (plaintext.size() % 16 != 0) {
        uint8_t pad[16] = {0};
        mac.Update(ByteSpan{pad, 16 - (plaintext.size() % 16)});
    }

    // Lengths (little-endian 64-bit)
    uint8_t lengths[16];
    store64_le(lengths, aad.size());
    store64_le(lengths + 8, plaintext.size());
    mac.Update(ByteSpan{lengths, 16});

    // Append tag
    mac.Finalize(MutableByteSpan{output.data() + plaintext.size(), TAG_SIZE});

    SecureZero(poly_key, sizeof(poly_key));
    return CryptoError::OK;
}

CryptoError ChaCha20Poly1305::Decrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                       ByteSpan ciphertext, MutableByteSpan output) const {
    if (key.size() != KEY_SIZE) return CryptoError::INVALID_KEY_SIZE;
    if (nonce.size() != NONCE_SIZE) return CryptoError::INVALID_KEY_SIZE;
    if (ciphertext.size() < TAG_SIZE) return CryptoError::INVALID_TAG;

    size_t ct_len = ciphertext.size() - TAG_SIZE;

    // Explicit output size validation - check BEFORE any cryptographic operations
    // to provide clear error and avoid potential buffer issues
    if (output.size() < ct_len) return CryptoError::INTERNAL_ERROR;

    // Generate Poly1305 key
    ChaCha20 cipher;
    cipher.SetKey(key);
    cipher.SetNonce(nonce);

    uint8_t poly_key[64];
    cipher.Keystream(MutableByteSpan{poly_key, 64});

    // Compute expected tag
    Poly1305 mac;
    mac.Init(ByteSpan{poly_key, 32});

    mac.Update(aad);
    if (aad.size() % 16 != 0) {
        uint8_t pad[16] = {0};
        mac.Update(ByteSpan{pad, 16 - (aad.size() % 16)});
    }

    mac.Update(ByteSpan{ciphertext.data(), ct_len});
    if (ct_len % 16 != 0) {
        uint8_t pad[16] = {0};
        mac.Update(ByteSpan{pad, 16 - (ct_len % 16)});
    }

    uint8_t lengths[16];
    store64_le(lengths, aad.size());
    store64_le(lengths + 8, ct_len);
    mac.Update(ByteSpan{lengths, 16});

    uint8_t expected_tag[TAG_SIZE];
    mac.Finalize(MutableByteSpan{expected_tag, TAG_SIZE});

    // Constant-time tag comparison
    const uint8_t* received_tag = ciphertext.data() + ct_len;
    uint8_t diff = 0;
    for (size_t i = 0; i < TAG_SIZE; i++) {
        diff |= expected_tag[i] ^ received_tag[i];
    }

    SecureZero(poly_key, sizeof(poly_key));
    SecureZero(expected_tag, sizeof(expected_tag));

    if (diff != 0) {
        return CryptoError::INVALID_TAG;
    }

    // Decrypt
    cipher.Seek(1);
    cipher.Crypt(ByteSpan{ciphertext.data(), ct_len}, output);

    return CryptoError::OK;
}

// FSChaCha20Poly1305 implementation

FSChaCha20Poly1305::~FSChaCha20Poly1305() {
    SecureZero(m_key.data(), m_key.size());
}

void FSChaCha20Poly1305::Initialize(ByteSpan key, uint32_t rekey_interval) {
    if (key.size() != 32) return;
    std::memcpy(m_key.data(), key.data(), 32);
    m_counter = 0;
    m_rekey_interval = rekey_interval;
}

// Maximum counter value before overflow. We reserve some headroom to allow
// detection before the actual overflow occurs.
static constexpr uint64_t MAX_FSCHACHA20_COUNTER = UINT64_MAX - 1;

void FSChaCha20Poly1305::DeriveNonce(uint8_t nonce[12]) const {
    // Nonce = counter as little-endian 64-bit + 4 zero bytes
    store64_le(nonce, m_counter);
    std::memset(nonce + 8, 0, 4);
}

void FSChaCha20Poly1305::Rekey() {
    // new_key = HKDF-SHA3-256(old_key, "rekeying")
    HKDF_SHA3_256 hkdf;
    std::array<uint8_t, 32> new_key;
    const uint8_t info[] = "FSChaCha20Poly1305-rekey";
    hkdf.DeriveKey(ByteSpan{}, ByteSpan{m_key.data(), 32},
                   ByteSpan{info, sizeof(info) - 1},
                   MutableByteSpan{new_key.data(), 32});

    SecureZero(m_key.data(), m_key.size());
    std::memcpy(m_key.data(), new_key.data(), 32);
    SecureZero(new_key.data(), new_key.size());
}

CryptoError FSChaCha20Poly1305::Encrypt(ByteSpan aad, ByteSpan plaintext,
                                         MutableByteSpan output) {
    // Check for counter overflow BEFORE incrementing to prevent nonce reuse
    if (m_counter >= MAX_FSCHACHA20_COUNTER) {
        return CryptoError::INTERNAL_ERROR;  // Counter would overflow
    }

    uint8_t nonce[12];
    DeriveNonce(nonce);

    ChaCha20Poly1305 aead;
    CryptoError err = aead.Encrypt(ByteSpan{m_key.data(), 32},
                                    ByteSpan{nonce, 12},
                                    aad, plaintext, output);

    m_counter++;

    // Automatic rekey
    if (m_rekey_interval > 0 && m_counter % m_rekey_interval == 0) {
        Rekey();
    }

    return err;
}

CryptoError FSChaCha20Poly1305::Decrypt(ByteSpan aad, ByteSpan ciphertext,
                                         MutableByteSpan output) {
    // Check for counter overflow BEFORE incrementing to prevent nonce reuse
    if (m_counter >= MAX_FSCHACHA20_COUNTER) {
        return CryptoError::INTERNAL_ERROR;  // Counter would overflow
    }

    uint8_t nonce[12];
    DeriveNonce(nonce);

    ChaCha20Poly1305 aead;
    CryptoError err = aead.Decrypt(ByteSpan{m_key.data(), 32},
                                    ByteSpan{nonce, 12},
                                    aad, ciphertext, output);

    if (err == CryptoError::OK) {
        m_counter++;

        // Automatic rekey
        if (m_rekey_interval > 0 && m_counter % m_rekey_interval == 0) {
            Rekey();
        }
    }

    return err;
}

// Factory functions
std::unique_ptr<IAEAD> CreateChaCha20Poly1305() {
    return std::make_unique<ChaCha20Poly1305>();
}

std::unique_ptr<IForwardSecretAEAD> CreateFSChaCha20Poly1305() {
    return std::make_unique<FSChaCha20Poly1305>();
}

} // namespace crypto
