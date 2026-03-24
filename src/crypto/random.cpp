// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <crypto/interface/random.h>
#include <crypto/interface/types.h>

#include <cassert>
#include <cstring>
#include <mutex>
#include <atomic>

#if defined(__linux__) || defined(__APPLE__)
#include <sys/random.h>
#include <fcntl.h>
#include <unistd.h>
#elif defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#endif

namespace crypto {

namespace {

std::mutex g_rng_mutex;
std::atomic<bool> g_rng_seeded{false};
std::atomic<bool> g_rng_shutdown{false};

// ChaCha20-based CSPRNG state
struct RNGState {
    uint64_t state[4];
    uint32_t counter;
    bool initialized;

    RNGState() : counter(0), initialized(false) {
        std::memset(state, 0, sizeof(state));
    }
};

RNGState g_rng_state;

// Get entropy from OS
bool GetOSEntropy(uint8_t* buf, size_t len) {
#if defined(__linux__)
    // Use getrandom() on Linux
    ssize_t ret = getrandom(buf, len, 0);
    return ret == static_cast<ssize_t>(len);

#elif defined(__APPLE__)
    // Use getentropy() on macOS
    // getentropy() is limited to 256 bytes per call
    while (len > 0) {
        size_t chunk = std::min(len, static_cast<size_t>(256));
        if (getentropy(buf, chunk) != 0) {
            return false;
        }
        buf += chunk;
        len -= chunk;
    }
    return true;

#elif defined(_WIN32)
    // Use BCryptGenRandom on Windows
    NTSTATUS status = BCryptGenRandom(
        NULL,
        buf,
        static_cast<ULONG>(len),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG
    );
    return BCRYPT_SUCCESS(status);

#else
    // Fallback: /dev/urandom
    // Use O_CLOEXEC to prevent file descriptor leakage to child processes
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;

    size_t total = 0;
    while (total < len) {
        ssize_t ret = read(fd, buf + total, len - total);
        if (ret <= 0) {
            close(fd);
            return false;
        }
        total += ret;
    }
    close(fd);
    return true;
#endif
}

// Simple ChaCha-based mixing
inline uint64_t rotl64(uint64_t x, int k) {
    return (x << k) | (x >> (64 - k));
}

void MixState(RNGState& state) {
    // Simple non-cryptographic mixing for fast RNG
    // The security comes from OS entropy, not this mixing
    for (int i = 0; i < 4; i++) {
        state.state[i] += state.counter;
        state.state[i] = rotl64(state.state[i], 17);
        state.state[i] ^= state.state[(i + 1) % 4];
    }
    state.counter++;
}

[[maybe_unused]] void SeedRNG() {
    std::lock_guard<std::mutex> lock(g_rng_mutex);

    uint8_t entropy[32];
    if (GetOSEntropy(entropy, 32)) {
        std::memcpy(g_rng_state.state, entropy, 32);
        g_rng_state.counter = 0;
        g_rng_state.initialized = true;
        g_rng_seeded.store(true);
        SecureZero(entropy, sizeof(entropy));
    }
}

} // anonymous namespace

CryptoError GetRandomBytes(MutableByteSpan output) {
    // Double-checked locking pattern for thread-safe lazy initialization
    // First check without lock for fast path
    if (!g_rng_seeded.load(std::memory_order_acquire)) {
        // Check if shutdown is in progress - must check under lock
        std::lock_guard<std::mutex> lock(g_rng_mutex);
        if (g_rng_shutdown.load(std::memory_order_acquire)) {
            return CryptoError::RNG_FAILURE;  // RNG has been shut down
        }
        // Second check with lock held
        if (!g_rng_seeded.load(std::memory_order_relaxed)) {
            // Seed under lock (SeedRNG already acquires lock, but we're holding it)
            uint8_t entropy[32];
            if (GetOSEntropy(entropy, 32)) {
                std::memcpy(g_rng_state.state, entropy, 32);
                g_rng_state.counter = 0;
                g_rng_state.initialized = true;
                g_rng_seeded.store(true, std::memory_order_release);
                SecureZero(entropy, sizeof(entropy));
            }
        }
    }

    if (!g_rng_state.initialized) {
        return CryptoError::RNG_FAILURE;
    }

    // For cryptographic operations, always get fresh OS entropy
    // The internal state is just for non-critical randomness
    if (!GetOSEntropy(output.data(), output.size())) {
        return CryptoError::RNG_FAILURE;
    }

    return CryptoError::OK;
}

void GetStrongRandomBytes(MutableByteSpan output) {
    CryptoError err = GetRandomBytes(output);
    assert(err == CryptoError::OK && "RNG failure is fatal");
    (void)err;  // Suppress unused warning in release
}

uint64_t GetRandomUInt64() {
    uint64_t result;
    GetStrongRandomBytes(MutableByteSpan{reinterpret_cast<uint8_t*>(&result), 8});
    return result;
}

uint64_t GetRandomRange(uint64_t max) {
    if (max <= 1) return 0;

    // Rejection sampling to avoid modulo bias
    uint64_t threshold = -max % max;  // 2^64 mod max
    uint64_t r;
    do {
        r = GetRandomUInt64();
    } while (r < threshold);

    return r % max;
}

void AddEntropy(ByteSpan entropy) {
    std::lock_guard<std::mutex> lock(g_rng_mutex);

    // XOR additional entropy into state
    const uint8_t* data = entropy.data();
    size_t len = entropy.size();
    size_t offset = 0;

    while (offset < len) {
        size_t chunk = std::min(len - offset, sizeof(g_rng_state.state));
        uint8_t* state_bytes = reinterpret_cast<uint8_t*>(g_rng_state.state);
        for (size_t i = 0; i < chunk; i++) {
            state_bytes[i] ^= data[offset + i];
        }
        MixState(g_rng_state);
        offset += chunk;
    }
}

bool IsRNGSeeded() {
    return g_rng_seeded.load();
}

// DeterministicRNG for testing

DeterministicRNG::DeterministicRNG(uint64_t seed) : m_counter(0) {
    // Initialize state from seed (simple expansion)
    m_state[0] = seed;
    m_state[1] = seed ^ 0x123456789ABCDEF0ULL;
    m_state[2] = seed ^ 0xFEDCBA9876543210ULL;
    m_state[3] = seed ^ 0x0F1E2D3C4B5A6978ULL;

    // Warm up
    for (int i = 0; i < 20; i++) {
        NextUInt64();
    }
}

uint64_t DeterministicRNG::NextUInt64() {
    // xoshiro256** algorithm
    uint64_t result = rotl64(m_state[1] * 5, 7) * 9;

    uint64_t t = m_state[1] << 17;
    m_state[2] ^= m_state[0];
    m_state[3] ^= m_state[1];
    m_state[1] ^= m_state[2];
    m_state[0] ^= m_state[3];
    m_state[2] ^= t;
    m_state[3] = rotl64(m_state[3], 45);

    m_counter++;
    return result;
}

void DeterministicRNG::Generate(MutableByteSpan output) {
    size_t pos = 0;
    while (pos < output.size()) {
        uint64_t val = NextUInt64();
        size_t to_copy = std::min(output.size() - pos, sizeof(val));
        std::memcpy(output.data() + pos, &val, to_copy);
        pos += to_copy;
    }
}

} // namespace crypto
