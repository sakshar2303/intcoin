// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <crypto/impl/sha3/sha3.h>
#include <cstring>
#include <algorithm>

namespace crypto {

// Keccak round constants
static const uint64_t KECCAK_RC[24] = {
    0x0000000000000001ULL, 0x0000000000008082ULL,
    0x800000000000808aULL, 0x8000000080008000ULL,
    0x000000000000808bULL, 0x0000000080000001ULL,
    0x8000000080008081ULL, 0x8000000000008009ULL,
    0x000000000000008aULL, 0x0000000000000088ULL,
    0x0000000080008009ULL, 0x000000008000000aULL,
    0x000000008000808bULL, 0x800000000000008bULL,
    0x8000000000008089ULL, 0x8000000000008003ULL,
    0x8000000000008002ULL, 0x8000000000000080ULL,
    0x000000000000800aULL, 0x800000008000000aULL,
    0x8000000080008081ULL, 0x8000000000008080ULL,
    0x0000000080000001ULL, 0x8000000080008008ULL
};

// Rotation offsets
static const int KECCAK_RO[24] = {
    1, 3, 6, 10, 15, 21, 28, 36, 45, 55, 2, 14,
    27, 41, 56, 8, 25, 43, 62, 18, 39, 61, 20, 44
};

// Pi permutation indices
static const int KECCAK_PI[24] = {
    10, 7, 11, 17, 18, 3, 5, 16, 8, 21, 24, 4,
    15, 23, 19, 13, 12, 2, 20, 14, 22, 9, 6, 1
};

static inline uint64_t rotl64(uint64_t x, int n) {
    return (x << n) | (x >> (64 - n));
}

SHA3_256::SHA3_256() {
    Init();
}

SHA3_256::~SHA3_256() {
    SecureZero(m_state.data(), m_state.size() * sizeof(uint64_t));
    SecureZero(m_buffer.data(), m_buffer.size());
}

void SHA3_256::Init() {
    m_state.fill(0);
    m_buffer.fill(0);
    m_buffer_pos = 0;
    m_finalized = false;
}

void SHA3_256::KeccakF1600() {
    uint64_t* A = m_state.data();
    uint64_t B[5], C[5], D[5];

    for (int round = 0; round < 24; round++) {
        // Theta
        for (int x = 0; x < 5; x++) {
            C[x] = A[x] ^ A[x + 5] ^ A[x + 10] ^ A[x + 15] ^ A[x + 20];
        }
        for (int x = 0; x < 5; x++) {
            D[x] = C[(x + 4) % 5] ^ rotl64(C[(x + 1) % 5], 1);
        }
        for (int x = 0; x < 5; x++) {
            for (int y = 0; y < 5; y++) {
                A[x + 5 * y] ^= D[x];
            }
        }

        // Rho and Pi
        uint64_t t = A[1];
        for (int i = 0; i < 24; i++) {
            int j = KECCAK_PI[i];
            B[0] = A[j];
            A[j] = rotl64(t, KECCAK_RO[i]);
            t = B[0];
        }

        // Chi
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 5; x++) {
                B[x] = A[x + 5 * y];
            }
            for (int x = 0; x < 5; x++) {
                A[x + 5 * y] = B[x] ^ ((~B[(x + 1) % 5]) & B[(x + 2) % 5]);
            }
        }

        // Iota
        A[0] ^= KECCAK_RC[round];
    }
}

void SHA3_256::Absorb(const uint8_t* data, size_t len) {
    while (len > 0) {
        size_t to_copy = std::min(len, BLOCK_SIZE - m_buffer_pos);
        std::memcpy(m_buffer.data() + m_buffer_pos, data, to_copy);
        m_buffer_pos += to_copy;
        data += to_copy;
        len -= to_copy;

        if (m_buffer_pos == BLOCK_SIZE) {
            // XOR buffer into state
            for (size_t i = 0; i < BLOCK_SIZE / 8; i++) {
                uint64_t lane;
                std::memcpy(&lane, m_buffer.data() + i * 8, 8);
                m_state[i] ^= lane;
            }
            KeccakF1600();
            m_buffer_pos = 0;
        }
    }
}

void SHA3_256::Squeeze(uint8_t* output) {
    // Pad: SHA3 uses domain separation byte 0x06, then 10*1 padding
    m_buffer[m_buffer_pos] = 0x06;
    std::memset(m_buffer.data() + m_buffer_pos + 1, 0, BLOCK_SIZE - m_buffer_pos - 1);
    m_buffer[BLOCK_SIZE - 1] |= 0x80;

    // XOR padded buffer into state
    for (size_t i = 0; i < BLOCK_SIZE / 8; i++) {
        uint64_t lane;
        std::memcpy(&lane, m_buffer.data() + i * 8, 8);
        m_state[i] ^= lane;
    }
    KeccakF1600();

    // Extract output (first 32 bytes of state)
    for (size_t i = 0; i < OUTPUT_SIZE / 8; i++) {
        std::memcpy(output + i * 8, &m_state[i], 8);
    }
}

void SHA3_256::Hash(ByteSpan data, MutableByteSpan output) const {
    if (output.size() < OUTPUT_SIZE) return;

    // Create temporary instance for one-shot hashing
    SHA3_256 hasher;
    hasher.Absorb(data.data(), data.size());
    hasher.Squeeze(output.data());
}

bool SHA3_256::Update(ByteSpan data) {
    if (m_finalized) {
        // Attempting to update after finalize is a programming error
        // Return false to signal the error instead of silently resetting
        return false;
    }
    Absorb(data.data(), data.size());
    return true;
}

bool SHA3_256::Finalize(MutableByteSpan output) {
    if (output.size() < OUTPUT_SIZE) return false;

    if (m_finalized) {
        // Already finalized - return false to signal error
        // Caller should call Init() to reset if they want to hash again
        return false;
    }

    Squeeze(output.data());
    m_finalized = true;
    return true;
}

std::unique_ptr<IHashFunction> SHA3_256::Clone() const {
    auto clone = std::make_unique<SHA3_256>();
    clone->m_state = m_state;
    clone->m_buffer = m_buffer;
    clone->m_buffer_pos = m_buffer_pos;
    clone->m_finalized = m_finalized;
    return clone;
}

// HMAC-SHA3-256 Implementation

HMAC_SHA3_256::HMAC_SHA3_256() {
    m_opad.fill(0);
}

HMAC_SHA3_256::~HMAC_SHA3_256() {
    SecureZero(m_opad.data(), m_opad.size());
}

void HMAC_SHA3_256::Init(ByteSpan key) {
    std::array<uint8_t, SHA3_256::BLOCK_SIZE> key_block{};
    std::array<uint8_t, SHA3_256::BLOCK_SIZE> ipad{};

    // If key > block size, hash it first
    if (key.size() > SHA3_256::BLOCK_SIZE) {
        SHA3_256 hasher;
        hasher.Update(key);
        std::array<uint8_t, 32> hashed_key;
        hasher.Finalize(MutableByteSpan{hashed_key.data(), 32});
        std::memcpy(key_block.data(), hashed_key.data(), 32);
    } else {
        std::memcpy(key_block.data(), key.data(), key.size());
    }

    // Compute ipad and opad
    for (size_t i = 0; i < SHA3_256::BLOCK_SIZE; i++) {
        ipad[i] = key_block[i] ^ 0x36;
        m_opad[i] = key_block[i] ^ 0x5c;
    }

    // Initialize inner hash with ipad
    m_inner.Init();
    m_inner.Update(ByteSpan{ipad.data(), ipad.size()});

    SecureZero(key_block.data(), key_block.size());
    SecureZero(ipad.data(), ipad.size());
}

void HMAC_SHA3_256::Update(ByteSpan data) {
    m_inner.Update(data);
}

void HMAC_SHA3_256::Finalize(MutableByteSpan output) {
    // Finalize inner hash
    std::array<uint8_t, 32> inner_hash;
    m_inner.Finalize(MutableByteSpan{inner_hash.data(), 32});

    // Compute outer hash: H(opad || inner_hash)
    m_outer.Init();
    m_outer.Update(ByteSpan{m_opad.data(), m_opad.size()});
    m_outer.Update(ByteSpan{inner_hash.data(), 32});
    m_outer.Finalize(output);

    SecureZero(inner_hash.data(), inner_hash.size());
}

void HMAC_SHA3_256::Compute(ByteSpan key, ByteSpan data, MutableByteSpan output) {
    Init(key);
    Update(data);
    Finalize(output);
}

// HKDF-SHA3-256 Implementation

void HKDF_SHA3_256::Extract(ByteSpan salt, ByteSpan ikm, MutableByteSpan prk) const {
    HMAC_SHA3_256 hmac;
    if (salt.empty()) {
        // Use zero salt if not provided
        std::array<uint8_t, 32> zero_salt{};
        hmac.Compute(ByteSpan{zero_salt.data(), zero_salt.size()}, ikm, prk);
    } else {
        hmac.Compute(salt, ikm, prk);
    }
}

void HKDF_SHA3_256::Expand(ByteSpan prk, ByteSpan info, MutableByteSpan okm) const {
    size_t hash_len = 32;
    size_t n = (okm.size() + hash_len - 1) / hash_len;

    std::array<uint8_t, 32> t{};
    size_t t_len = 0;
    size_t offset = 0;

    for (size_t i = 1; i <= n && offset < okm.size(); i++) {
        HMAC_SHA3_256 hmac;
        hmac.Init(prk);

        // T(i) = HMAC(PRK, T(i-1) || info || i)
        if (t_len > 0) {
            hmac.Update(ByteSpan{t.data(), t_len});
        }
        hmac.Update(info);
        uint8_t counter = static_cast<uint8_t>(i);
        hmac.Update(ByteSpan{&counter, 1});
        hmac.Finalize(MutableByteSpan{t.data(), 32});
        t_len = 32;

        // Copy to output
        size_t to_copy = std::min(hash_len, okm.size() - offset);
        std::memcpy(okm.data() + offset, t.data(), to_copy);
        offset += to_copy;
    }

    SecureZero(t.data(), t.size());
}

void HKDF_SHA3_256::DeriveKey(ByteSpan salt, ByteSpan ikm, ByteSpan info,
                               MutableByteSpan okm) const {
    std::array<uint8_t, 32> prk;
    Extract(salt, ikm, MutableByteSpan{prk.data(), 32});
    Expand(ByteSpan{prk.data(), 32}, info, okm);
    SecureZero(prk.data(), prk.size());
}

// Factory functions
std::unique_ptr<IHashFunction> CreateSHA3_256() {
    return std::make_unique<SHA3_256>();
}

std::unique_ptr<IHMAC> CreateHMAC_SHA3_256() {
    return std::make_unique<HMAC_SHA3_256>();
}

std::unique_ptr<IHKDF> CreateHKDF_SHA3_256() {
    return std::make_unique<HKDF_SHA3_256>();
}

// SHAKE256 Implementation (Extendable Output Function)

SHAKE256::SHAKE256() {
    Init();
}

SHAKE256::~SHAKE256() {
    SecureZero(m_state.data(), m_state.size() * sizeof(uint64_t));
    SecureZero(m_buffer.data(), m_buffer.size());
}

void SHAKE256::Init() {
    m_state.fill(0);
    m_buffer.fill(0);
    m_buffer_pos = 0;
    m_squeezing = false;
}

void SHAKE256::KeccakF1600() {
    // Same Keccak permutation as SHA3-256
    uint64_t* A = m_state.data();
    uint64_t B[5], C[5], D[5];

    for (int round = 0; round < 24; round++) {
        // Theta
        for (int x = 0; x < 5; x++) {
            C[x] = A[x] ^ A[x + 5] ^ A[x + 10] ^ A[x + 15] ^ A[x + 20];
        }
        for (int x = 0; x < 5; x++) {
            D[x] = C[(x + 4) % 5] ^ rotl64(C[(x + 1) % 5], 1);
        }
        for (int x = 0; x < 5; x++) {
            for (int y = 0; y < 5; y++) {
                A[x + 5 * y] ^= D[x];
            }
        }

        // Rho and Pi
        uint64_t t = A[1];
        for (int i = 0; i < 24; i++) {
            int j = KECCAK_PI[i];
            B[0] = A[j];
            A[j] = rotl64(t, KECCAK_RO[i]);
            t = B[0];
        }

        // Chi
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 5; x++) {
                B[x] = A[x + 5 * y];
            }
            for (int x = 0; x < 5; x++) {
                A[x + 5 * y] = B[x] ^ ((~B[(x + 1) % 5]) & B[(x + 2) % 5]);
            }
        }

        // Iota
        A[0] ^= KECCAK_RC[round];
    }
}

void SHAKE256::AbsorbBlock() {
    // XOR buffer into state
    for (size_t i = 0; i < BLOCK_SIZE / 8; i++) {
        uint64_t lane;
        std::memcpy(&lane, m_buffer.data() + i * 8, 8);
        m_state[i] ^= lane;
    }
    KeccakF1600();
    m_buffer_pos = 0;
}

void SHAKE256::Pad() {
    // SHAKE256 padding: domain separator 0x1F, then 10*1 padding
    m_buffer[m_buffer_pos] = 0x1F;  // SHAKE domain separator
    std::memset(m_buffer.data() + m_buffer_pos + 1, 0, BLOCK_SIZE - m_buffer_pos - 1);
    m_buffer[BLOCK_SIZE - 1] |= 0x80;

    // Final absorption
    for (size_t i = 0; i < BLOCK_SIZE / 8; i++) {
        uint64_t lane;
        std::memcpy(&lane, m_buffer.data() + i * 8, 8);
        m_state[i] ^= lane;
    }
    KeccakF1600();
    m_buffer_pos = 0;
}

void SHAKE256::Update(ByteSpan data) {
    if (m_squeezing) {
        // Reset if trying to update after squeezing
        Init();
    }

    const uint8_t* ptr = data.data();
    size_t len = data.size();

    while (len > 0) {
        size_t to_copy = std::min(len, BLOCK_SIZE - m_buffer_pos);
        std::memcpy(m_buffer.data() + m_buffer_pos, ptr, to_copy);
        m_buffer_pos += to_copy;
        ptr += to_copy;
        len -= to_copy;

        if (m_buffer_pos == BLOCK_SIZE) {
            AbsorbBlock();
        }
    }
}

void SHAKE256::Squeeze(MutableByteSpan output) {
    if (!m_squeezing) {
        Pad();
        m_squeezing = true;
    }

    size_t pos = 0;
    while (pos < output.size()) {
        // Extract from current state
        size_t available = BLOCK_SIZE - m_buffer_pos;
        size_t to_copy = std::min(output.size() - pos, available);

        // Extract bytes from state
        for (size_t i = 0; i < to_copy; i++) {
            size_t state_byte = m_buffer_pos + i;
            size_t lane = state_byte / 8;
            size_t byte_in_lane = state_byte % 8;
            output[pos + i] = static_cast<uint8_t>(m_state[lane] >> (8 * byte_in_lane));
        }

        pos += to_copy;
        m_buffer_pos += to_copy;

        // If we've exhausted the current block, permute and reset
        if (m_buffer_pos == BLOCK_SIZE && pos < output.size()) {
            KeccakF1600();
            m_buffer_pos = 0;
        }
    }
}

void SHAKE256::Hash(ByteSpan data, MutableByteSpan output) {
    SHAKE256 hasher;
    hasher.Update(data);
    hasher.Squeeze(output);
}

} // namespace crypto
