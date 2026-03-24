// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <crypto/signature_safety.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>

namespace crypto {

// ============================================================================
// Safety Result Strings
// ============================================================================

const char* SafetyResultToString(SignatureSafetyResult result) {
    switch (result) {
        case SignatureSafetyResult::SAFE:
            return "Safe";
        case SignatureSafetyResult::ZERO_SIGNATURE:
            return "All-zero signature";
        case SignatureSafetyResult::ZERO_PUBKEY:
            return "All-zero public key";
        case SignatureSafetyResult::MALFORMED_STRUCTURE:
            return "Malformed internal structure";
        case SignatureSafetyResult::SIZE_MISMATCH:
            return "Size mismatch";
        case SignatureSafetyResult::SUSPICIOUS_PATTERN:
            return "Suspicious byte pattern";
        case SignatureSafetyResult::INTERNAL_ERROR:
            return "Internal error";
        default:
            return "Unknown";
    }
}

// ============================================================================
// Constant-Time Operations
// ============================================================================

bool ConstantTimeCompare(ByteSpan a, ByteSpan b) {
    if (a.size() != b.size()) {
        return false;
    }

    // XOR all bytes and accumulate - takes same time regardless of content
    // Use volatile to prevent compiler optimization of the loop
    volatile uint8_t result = 0;
    volatile const uint8_t* va = a.data();
    volatile const uint8_t* vb = b.data();

    for (size_t i = 0; i < a.size(); ++i) {
        result |= va[i] ^ vb[i];
    }

    // Memory barrier to ensure all reads complete before comparison
    // This prevents speculative execution from leaking timing information
    std::atomic_thread_fence(std::memory_order_seq_cst);

    // Convert to bool in constant time: result == 0 -> true, else false
    // Use bitwise operations to avoid branches
    return (static_cast<uint8_t>(result) | static_cast<uint8_t>(-static_cast<int8_t>(result))) >> 7 == 0;
}

bool IsAllZeros(ByteSpan data) {
    if (data.empty()) {
        return true;
    }

    // Constant-time check - OR all bytes together
    // Use volatile pointers to prevent loop optimization
    volatile uint8_t acc = 0;
    volatile const uint8_t* vdata = data.data();

    for (size_t i = 0; i < data.size(); ++i) {
        acc |= vdata[i];
    }

    // Memory barrier to ensure all reads complete before comparison
    std::atomic_thread_fence(std::memory_order_seq_cst);

    return acc == 0;
}

void SecureZeroMemory(MutableByteSpan data) {
    // Use volatile to prevent compiler optimization
    volatile uint8_t* ptr = data.data();
    for (size_t i = 0; i < data.size(); ++i) {
        ptr[i] = 0;
    }

    // Memory barrier to ensure writes complete
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

// ============================================================================
// Suspicious Pattern Detection
// ============================================================================

bool HasSuspiciousPattern(ByteSpan data) {
    if (data.size() < 8) {
        return false;
    }

    // Check for repeated byte patterns (uninitialized memory, test data)
    // Pattern: All same byte (except 0x00 which is checked separately)
    uint8_t first = data[0];
    if (first != 0x00) {
        bool all_same = true;
        for (size_t i = 1; i < data.size() && all_same; ++i) {
            if (data[i] != first) {
                all_same = false;
            }
        }
        if (all_same) {
            return true;  // All same non-zero byte is suspicious
        }
    }

    // Check for repeating 2-byte patterns
    if (data.size() >= 4) {
        uint16_t pattern;
        std::memcpy(&pattern, data.data(), 2);
        bool repeating = true;
        for (size_t i = 2; i + 1 < data.size() && repeating; i += 2) {
            uint16_t current;
            std::memcpy(&current, data.data() + i, 2);
            if (current != pattern) {
                repeating = false;
            }
        }
        if (repeating && pattern != 0x0000) {
            return true;
        }
    }

    // Check for common uninitialized patterns (0xCC, 0xCD, 0xDD, 0xFE)
    // These are debug heap fill patterns on various platforms
    size_t suspicious_count = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        uint8_t b = data[i];
        if (b == 0xCC || b == 0xCD || b == 0xDD || b == 0xFE || b == 0xAB) {
            ++suspicious_count;
        }
    }
    // If > 90% of bytes are suspicious pattern bytes, flag it
    if (suspicious_count > (data.size() * 9 / 10)) {
        return true;
    }

    return false;
}

// ============================================================================
// Signature Validation
// ============================================================================

SignatureSafetyResult SafeValidateSignature(ByteSpan signature) {
    // Size check
    if (signature.size() != DILITHIUM5_SIG_SIZE) {
        return SignatureSafetyResult::SIZE_MISMATCH;
    }

    // All-zeros check (constant time)
    if (IsAllZeros(signature)) {
        return SignatureSafetyResult::ZERO_SIGNATURE;
    }

    // Suspicious pattern check
    if (HasSuspiciousPattern(signature)) {
        return SignatureSafetyResult::SUSPICIOUS_PATTERN;
    }

    // Dilithium5/ML-DSA-87 signature structure check
    // The signature format is: c_tilde (32) || z (L*poly) || h (hint bits)
    //
    // For ML-DSA-87:
    // - c_tilde: 32 bytes (commitment hash)
    // - z: response vector (variable encoding)
    // - h: hint bits
    //
    // Basic structure validation: ensure non-trivial entropy
    // by checking that different regions have different content

    // Check first 32 bytes (commitment) vs last 32 bytes
    ByteSpan first32{signature.data(), 32};
    ByteSpan last32{signature.data() + signature.size() - 32, 32};

    if (ConstantTimeCompare(first32, last32)) {
        // First and last 32 bytes identical - suspicious
        return SignatureSafetyResult::MALFORMED_STRUCTURE;
    }

    // Check entropy distribution - signature should have varied content
    // Count unique byte values in sample (faster than full analysis)
    bool seen[256] = {false};
    size_t unique_count = 0;

    // Sample every 16th byte for efficiency
    for (size_t i = 0; i < signature.size(); i += 16) {
        uint8_t b = signature[i];
        if (!seen[b]) {
            seen[b] = true;
            ++unique_count;
        }
    }

    // A valid signature should have reasonable entropy
    // Expect at least 32 unique values in ~290 samples
    if (unique_count < 16) {
        return SignatureSafetyResult::MALFORMED_STRUCTURE;
    }

    return SignatureSafetyResult::SAFE;
}

SignatureSafetyResult SafeValidatePublicKey(ByteSpan pubkey) {
    // Size check
    if (pubkey.size() != DILITHIUM5_PK_SIZE) {
        return SignatureSafetyResult::SIZE_MISMATCH;
    }

    // All-zeros check
    if (IsAllZeros(pubkey)) {
        return SignatureSafetyResult::ZERO_PUBKEY;
    }

    // Suspicious pattern check
    if (HasSuspiciousPattern(pubkey)) {
        return SignatureSafetyResult::SUSPICIOUS_PATTERN;
    }

    // Public key structure check
    // ML-DSA-87 pubkey format: rho (32 bytes) || t1 (2560 bytes)
    //
    // rho is a random seed - should have good entropy
    // t1 is compressed public matrix - should have varied content

    ByteSpan rho{pubkey.data(), 32};

    // rho should not be all zeros (checked above) or trivial pattern
    if (HasSuspiciousPattern(rho)) {
        return SignatureSafetyResult::MALFORMED_STRUCTURE;
    }

    // Check entropy in t1 portion
    bool seen[256] = {false};
    size_t unique_count = 0;

    for (size_t i = 32; i < pubkey.size(); i += 16) {
        uint8_t b = pubkey[i];
        if (!seen[b]) {
            seen[b] = true;
            ++unique_count;
        }
    }

    // Expect reasonable entropy
    if (unique_count < 16) {
        return SignatureSafetyResult::MALFORMED_STRUCTURE;
    }

    return SignatureSafetyResult::SAFE;
}

// ============================================================================
// SigHash Validation
// ============================================================================

bool ValidateSigHash(const uint256& sighash) {
    // Check for null hash (never sign empty data)
    if (sighash.IsNull()) {
        return false;
    }

    // Check for common test/placeholder values
    // These would indicate a bug in sighash computation
    static const uint256 ones = []() {
        uint256 h;
        std::memset(h.begin(), 0xFF, 32);
        return h;
    }();

    if (sighash == ones) {
        return false;
    }

    // Check for sequential bytes (test pattern)
    bool sequential = true;
    const uint8_t* data = sighash.begin();
    for (int i = 1; i < 32 && sequential; ++i) {
        if (data[i] != data[i-1] + 1) {
            sequential = false;
        }
    }
    if (sequential && data[0] == 0x00) {
        return false;  // Looks like 0x00, 0x01, 0x02, ...
    }

    return true;
}

// ============================================================================
// Rate Limiter
// ============================================================================

SignatureRateLimiter::SignatureRateLimiter(uint32_t maxPerSecond, uint32_t burstSize)
    : m_max_per_second(maxPerSecond)
    , m_burst_size(burstSize)
    , m_tokens(burstSize)
    , m_last_update(0)
{
    auto now = std::chrono::steady_clock::now();
    m_last_update = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();
}

bool SignatureRateLimiter::TryAcquire() {
    ++m_total_attempts;

    auto now = std::chrono::steady_clock::now();
    uint64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();

    // Replenish tokens based on elapsed time
    uint64_t elapsed_ms = now_ms - m_last_update;
    uint64_t new_tokens = (elapsed_ms * m_max_per_second) / 1000;

    if (new_tokens > 0) {
        m_tokens = std::min(m_tokens + new_tokens, static_cast<uint64_t>(m_burst_size));
        m_last_update = now_ms;
    }

    // Try to consume a token
    if (m_tokens > 0) {
        --m_tokens;
        ++m_allowed;
        return true;
    }

    ++m_rejected;
    return false;
}

void SignatureRateLimiter::Reset() {
    m_tokens = m_burst_size;
    auto now = std::chrono::steady_clock::now();
    m_last_update = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();
    m_total_attempts = 0;
    m_allowed = 0;
    m_rejected = 0;
}

SignatureRateLimiter::Stats SignatureRateLimiter::GetStats() const {
    Stats stats;
    stats.total_attempts = m_total_attempts;
    stats.allowed_attempts = m_allowed;
    stats.rejected_attempts = m_rejected;

    // Estimate current rate (tokens consumed in last second)
    if (m_total_attempts > 0) {
        stats.current_rate = m_max_per_second - static_cast<uint64_t>(m_tokens);
    } else {
        stats.current_rate = 0;
    }

    return stats;
}

// ============================================================================
// Global Instances
// ============================================================================

static SignatureRateLimiter s_rate_limiter(1000, 100);
static SignatureVerificationStats s_verification_stats;

SignatureRateLimiter& GetSignatureRateLimiter() {
    return s_rate_limiter;
}

SignatureVerificationStats& GetVerificationStats() {
    return s_verification_stats;
}

} // namespace crypto
