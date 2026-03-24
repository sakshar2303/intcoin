// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_SIGNATURE_SAFETY_H
#define INTCOIN_CRYPTO_SIGNATURE_SAFETY_H

#include <crypto/interface/types.h>
#include <primitives/uint256.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace crypto {

/**
 * Signature safety validation for Dilithium5.
 *
 * This module provides additional security checks beyond the basic
 * signature verification to detect:
 * - Malformed/pathological signatures
 * - Potential side-channel attack vectors
 * - DoS vectors via expensive verification
 *
 * Security Model:
 * - All signatures from untrusted sources must pass SafeValidate()
 * - Failed validation does NOT mean signature is definitely invalid
 * - Failed validation means signature should be rejected for safety
 */

// Dilithium5/ML-DSA-87 size constants
constexpr size_t DILITHIUM5_SIG_SIZE = 4627;
constexpr size_t DILITHIUM5_PK_SIZE = 2592;
constexpr size_t DILITHIUM5_SK_SIZE = 4896;

/**
 * Signature safety check result.
 */
enum class SignatureSafetyResult {
    SAFE,                    // Signature passes all safety checks
    ZERO_SIGNATURE,          // Signature is all zeros (obvious invalid)
    ZERO_PUBKEY,             // Public key is all zeros
    MALFORMED_STRUCTURE,     // Internal structure doesn't match expected format
    SIZE_MISMATCH,           // Size doesn't match expected
    SUSPICIOUS_PATTERN,      // Contains suspicious byte patterns
    INTERNAL_ERROR           // Check failed due to internal error
};

/**
 * Convert safety result to human-readable string.
 */
const char* SafetyResultToString(SignatureSafetyResult result);

/**
 * Perform comprehensive safety validation on a Dilithium5 signature.
 *
 * This function performs fast checks that can detect obviously invalid
 * or potentially malicious signatures WITHOUT performing full verification.
 *
 * Use this as a pre-filter before expensive verification:
 * 1. SafeValidateSignature() - Fast, rejects obvious problems
 * 2. crypto::Verify() - Slow, cryptographic verification
 *
 * @param signature The signature bytes
 * @return Safety check result
 */
SignatureSafetyResult SafeValidateSignature(ByteSpan signature);

/**
 * Perform comprehensive safety validation on a Dilithium5 public key.
 *
 * @param pubkey The public key bytes
 * @return Safety check result
 */
SignatureSafetyResult SafeValidatePublicKey(ByteSpan pubkey);

/**
 * Check if a byte array is all zeros.
 *
 * Uses constant-time comparison to prevent timing attacks.
 *
 * @param data Data to check
 * @return true if all bytes are zero
 */
bool IsAllZeros(ByteSpan data);

/**
 * Check if a byte array contains suspicious patterns.
 *
 * Detects patterns that might indicate:
 * - Uninitialized memory
 * - Test/placeholder data
 * - Potential attack payloads
 *
 * @param data Data to check
 * @return true if suspicious pattern detected
 */
bool HasSuspiciousPattern(ByteSpan data);

/**
 * Constant-time comparison of two byte arrays.
 *
 * Prevents timing attacks by ensuring comparison takes same time
 * regardless of where the first difference occurs.
 *
 * @param a First array
 * @param b Second array
 * @return true if arrays are equal
 */
bool ConstantTimeCompare(ByteSpan a, ByteSpan b);

/**
 * Securely zero memory.
 *
 * Uses volatile writes to prevent compiler optimization.
 *
 * @param data Memory to zero
 */
void SecureZeroMemory(MutableByteSpan data);

/**
 * Validate signature hash is well-formed.
 *
 * Checks that sighash doesn't match known problematic values.
 *
 * @param sighash The signature hash
 * @return true if sighash passes validation
 */
bool ValidateSigHash(const uint256& sighash);

/**
 * Rate-limited signature verification.
 *
 * Tracks verification attempts and rejects if rate exceeds threshold.
 * Used to prevent DoS via expensive verification operations.
 */
class SignatureRateLimiter {
public:
    /**
     * Create rate limiter.
     *
     * @param maxPerSecond Maximum verifications per second
     * @param burstSize Maximum burst before rate limiting kicks in
     */
    explicit SignatureRateLimiter(uint32_t maxPerSecond = 1000, uint32_t burstSize = 100);

    /**
     * Check if a verification attempt should be allowed.
     *
     * @return true if verification should proceed
     */
    bool TryAcquire();

    /**
     * Reset the rate limiter.
     */
    void Reset();

    /**
     * Get statistics.
     */
    struct Stats {
        uint64_t total_attempts;
        uint64_t allowed_attempts;
        uint64_t rejected_attempts;
        uint64_t current_rate;
    };

    Stats GetStats() const;

private:
    uint32_t m_max_per_second;
    uint32_t m_burst_size;
    uint64_t m_tokens;
    uint64_t m_last_update;
    uint64_t m_total_attempts{0};
    uint64_t m_allowed{0};
    uint64_t m_rejected{0};
};

/**
 * Global signature rate limiter.
 */
SignatureRateLimiter& GetSignatureRateLimiter();

/**
 * Signature verification statistics for monitoring.
 */
struct SignatureVerificationStats {
    std::atomic<uint64_t> total_verifications{0};
    std::atomic<uint64_t> successful_verifications{0};
    std::atomic<uint64_t> failed_verifications{0};
    std::atomic<uint64_t> safety_rejections{0};
    std::atomic<uint64_t> rate_limited{0};
    std::atomic<uint64_t> cache_hits{0};
    std::atomic<uint64_t> cache_misses{0};

    void Reset() {
        total_verifications = 0;
        successful_verifications = 0;
        failed_verifications = 0;
        safety_rejections = 0;
        rate_limited = 0;
        cache_hits = 0;
        cache_misses = 0;
    }
};

/**
 * Global verification statistics.
 */
SignatureVerificationStats& GetVerificationStats();

} // namespace crypto

#endif // INTCOIN_CRYPTO_SIGNATURE_SAFETY_H
