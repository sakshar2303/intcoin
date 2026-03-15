// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <script/signature_cache.h>

#include <crypto/impl/sha3/sha3.h>

#include <cstring>
#include <memory>
#include <random>

namespace script {

// ============================================================================
// SignatureCache Implementation
// ============================================================================

SignatureCache::SignatureCache(size_t maxSize)
    : m_maxSize(maxSize)
{
    m_cache.reserve(maxSize);
}

bool SignatureCache::Contains(const SignatureCacheEntry& entry) const
{
    std::shared_lock lock(m_mutex);

    if (m_cache.find(entry) != m_cache.end()) {
        m_hits.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    m_misses.fetch_add(1, std::memory_order_relaxed);
    return false;
}

void SignatureCache::Insert(const SignatureCacheEntry& entry)
{
    std::unique_lock lock(m_mutex);

    // Random eviction if cache is full
    // Uses true randomization to prevent targeted cache pollution attacks
    if (m_cache.size() >= m_maxSize) {
        // Evict approximately 12.5% of entries (1/8)
        // This amortizes eviction cost over multiple insertions
        size_t toEvict = m_maxSize / 8;
        if (toEvict == 0) toEvict = 1;

        // Use thread_local RNG for random eviction selection
        thread_local std::mt19937 rng(std::random_device{}());

        while (toEvict > 0 && !m_cache.empty()) {
            // Generate random offset into the cache
            std::uniform_int_distribution<size_t> dist(0, m_cache.size() - 1);
            size_t offset = dist(rng);

            // Advance iterator to random position and erase
            auto it = m_cache.begin();
            std::advance(it, offset);
            m_cache.erase(it);
            --toEvict;
        }
    }

    m_cache.insert(entry);
}

void SignatureCache::Clear()
{
    std::unique_lock lock(m_mutex);
    m_cache.clear();
    m_hits.store(0, std::memory_order_relaxed);
    m_misses.store(0, std::memory_order_relaxed);
}

SignatureCache::Stats SignatureCache::GetStats() const
{
    std::shared_lock lock(m_mutex);
    Stats stats;
    stats.hits = m_hits.load(std::memory_order_relaxed);
    stats.misses = m_misses.load(std::memory_order_relaxed);
    stats.size = m_cache.size();
    stats.maxSize = m_maxSize;
    return stats;
}

SignatureCacheEntry SignatureCache::ComputeEntry(
    const uint256& sighash,
    const std::vector<uint8_t>& pubkey,
    const std::vector<uint8_t>& signature)
{
    // Compute SHA3-256(sighash || pubkey || signature)
    // This creates a unique key for this specific verification

    // Use streaming interface to avoid large temporary allocation
    crypto::SHA3_256 hasher;
    hasher.Init();

    // Update with sighash (32 bytes)
    hasher.Update(crypto::ByteSpan(sighash.begin(), 32));

    // Update with pubkey
    hasher.Update(crypto::ByteSpan(pubkey.data(), pubkey.size()));

    // Update with signature
    hasher.Update(crypto::ByteSpan(signature.data(), signature.size()));

    // Finalize and create entry
    SignatureCacheEntry entry;
    std::array<uint8_t, 32> hashOutput;
    hasher.Finalize(crypto::MutableByteSpan(hashOutput.data(), 32));

    // Copy hash output to uint256
    std::memcpy(entry.hash.begin(), hashOutput.data(), 32);

    return entry;
}

// ============================================================================
// Global Signature Cache
// ============================================================================

static std::unique_ptr<SignatureCache> g_signatureCache;
static std::mutex g_signatureCacheMutex;
static std::once_flag g_signatureCacheInitFlag;

SignatureCache& GetSignatureCache()
{
    // Fast path: use call_once for lazy initialization without locking
    // on every call. This improves performance under high contention.
    std::call_once(g_signatureCacheInitFlag, []() {
        std::lock_guard lock(g_signatureCacheMutex);
        if (!g_signatureCache) {
            g_signatureCache = std::make_unique<SignatureCache>();
        }
    });
    return *g_signatureCache;
}

void InitSignatureCache(size_t maxSize)
{
    std::lock_guard lock(g_signatureCacheMutex);
    g_signatureCache = std::make_unique<SignatureCache>(maxSize);
}

void ShutdownSignatureCache()
{
    std::lock_guard lock(g_signatureCacheMutex);
    if (g_signatureCache) {
        g_signatureCache->Clear();
        g_signatureCache.reset();
    }
}

// ============================================================================
// CachingSignatureChecker Implementation
// ============================================================================

bool CachingSignatureChecker::CheckSignature(
    const std::vector<uint8_t>& signature,
    const std::vector<uint8_t>& pubkey,
    const uint256& sighash) const
{
    // Compute cache entry key
    auto entry = SignatureCache::ComputeEntry(sighash, pubkey, signature);

    // Check cache first
    auto& cache = GetSignatureCache();
    if (cache.Contains(entry)) {
        // Cache hit - signature was previously verified as valid
        return true;
    }

    // Cache miss - perform actual verification
    bool valid = TransactionSignatureChecker::CheckSignature(signature, pubkey, sighash);

    // Cache successful verifications only
    // Failed verifications are not cached because:
    // 1. They might be due to temporary issues
    // 2. Caching failures could be used for DoS
    // 3. Invalid signatures should be rare (attack or bug)
    if (valid) {
        cache.Insert(entry);
    }

    return valid;
}

} // namespace script
