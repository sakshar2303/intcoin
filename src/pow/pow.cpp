// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <pow/pow.h>
#include <consensus/validation.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>
#include <util/serialize.h>

#include <memory>
#include <mutex>

#ifdef HAVE_RANDOMX
#include <randomx.h>
#endif

namespace mining {

// ============================================================================
// Global PoW Instance
// ============================================================================

static std::unique_ptr<IProofOfWork> g_pow;
static std::mutex g_pow_mutex;

IProofOfWork& GetPoW() {
    std::lock_guard<std::mutex> lock(g_pow_mutex);
    if (!g_pow) {
        // Default to SHA3 for initial operation
        g_pow = std::make_unique<SHA3PoW>();
        g_pow->Initialize("");
    }
    return *g_pow;
}

bool InitializePoW(const std::string& epochKey, bool useRandomX) {
    std::lock_guard<std::mutex> lock(g_pow_mutex);

    if (useRandomX) {
        g_pow = std::make_unique<RandomXPoW>();
    } else {
        g_pow = std::make_unique<SHA3PoW>();
    }

    return g_pow->Initialize(epochKey);
}

void ShutdownPoW() {
    std::lock_guard<std::mutex> lock(g_pow_mutex);
    if (g_pow) {
        g_pow->Shutdown();
        g_pow.reset();
    }
}

std::string GetEpochKey(int nHeight) {
    int epoch = GetEpoch(nHeight);
    return "INTcoin-RandomX-Epoch-" + std::to_string(epoch);
}

int GetEpoch(int nHeight) {
    return nHeight / EPOCH_BLOCKS;
}

// ============================================================================
// SHA3 PoW Implementation
// ============================================================================

bool SHA3PoW::Initialize(const std::string& /* epochKey */) {
    m_initialized = true;
    return true;
}

void SHA3PoW::Shutdown() {
    m_initialized = false;
}

uint256 SHA3PoW::Hash(const CBlockHeader& header) const {
    return header.GetHash();
}

uint256 SHA3PoW::HashBytes(const uint8_t* data, size_t len) const {
    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{data, len});
    return uint256(hasher.Finalize());
}

bool SHA3PoW::CheckProof(const CBlockHeader& header) const {
    uint256 hash = Hash(header);
    return CheckProofOfWorkHash(hash, header.nBits);
}

bool SHA3PoW::Mine(CBlockHeader& header, uint32_t startNonce, uint32_t maxNonce) const {
    uint256 target = GetTargetFromBits(header.nBits);

    for (uint32_t nonce = startNonce; nonce <= maxNonce; nonce++) {
        header.nNonce = nonce;
        uint256 hash = Hash(header);

        if (hash <= target) {
            return true;
        }

        // Prevent infinite loop if maxNonce wraps
        if (nonce == maxNonce) break;
    }

    return false;
}

// ============================================================================
// RandomX PoW Implementation
// ============================================================================

struct RandomXPoW::Impl {
#ifdef HAVE_RANDOMX
    // RandomX resources
    randomx_cache* cache{nullptr};
    randomx_dataset* dataset{nullptr};
    randomx_vm* vm{nullptr};
    randomx_flags flags{RANDOMX_FLAG_DEFAULT};
    bool light_mode{false};
#endif
    // SHA3 fallback for when RandomX is not available
    SHA3PoW fallback;
    bool initialized{false};
    bool using_fallback{true};  // Track if using SHA3 fallback
};

RandomXPoW::RandomXPoW() : m_impl(std::make_unique<Impl>()) {}

RandomXPoW::~RandomXPoW() {
    Shutdown();
}

RandomXPoW::RandomXPoW(RandomXPoW&& other) noexcept
    : m_impl(std::move(other.m_impl)),
      m_epochKey(std::move(other.m_epochKey)),
      m_lightMode(other.m_lightMode) {}

RandomXPoW& RandomXPoW::operator=(RandomXPoW&& other) noexcept {
    if (this != &other) {
        Shutdown();
        m_impl = std::move(other.m_impl);
        m_epochKey = std::move(other.m_epochKey);
        m_lightMode = other.m_lightMode;
    }
    return *this;
}

bool RandomXPoW::Initialize(const std::string& epochKey) {
    m_epochKey = epochKey;

#ifdef HAVE_RANDOMX
    // Determine RandomX flags based on hardware capabilities
    m_impl->flags = randomx_get_flags();

    // Light mode uses cache only (256MB) instead of full dataset (2GB)
    m_impl->light_mode = m_lightMode;
    if (m_impl->light_mode) {
        m_impl->flags |= RANDOMX_FLAG_DEFAULT;
    } else {
        m_impl->flags |= RANDOMX_FLAG_FULL_MEM;
    }

    // Allocate cache
    m_impl->cache = randomx_alloc_cache(m_impl->flags);
    if (m_impl->cache == nullptr) {
        // Fall back to SHA3
        m_impl->fallback.Initialize(epochKey);
        m_impl->using_fallback = true;
        m_impl->initialized = true;
        return true;
    }

    // Initialize cache with epoch key
    randomx_init_cache(m_impl->cache,
                       epochKey.data(),
                       epochKey.size());

    // Full dataset mode for mining (faster but uses 2GB RAM)
    if (!m_impl->light_mode) {
        m_impl->dataset = randomx_alloc_dataset(m_impl->flags);
        if (m_impl->dataset == nullptr) {
            // Fall back to light mode
            m_impl->light_mode = true;
        } else {
            // Initialize dataset (single-threaded for simplicity)
            unsigned long datasetItemCount = randomx_dataset_item_count();
            randomx_init_dataset(m_impl->dataset, m_impl->cache, 0, datasetItemCount);
        }
    }

    // Create VM
    if (m_impl->light_mode || m_impl->dataset == nullptr) {
        m_impl->vm = randomx_create_vm(m_impl->flags, m_impl->cache, nullptr);
    } else {
        m_impl->vm = randomx_create_vm(m_impl->flags | RANDOMX_FLAG_FULL_MEM,
                                        nullptr, m_impl->dataset);
    }

    if (m_impl->vm == nullptr) {
        // Cleanup and fall back to SHA3
        if (m_impl->dataset) {
            randomx_release_dataset(m_impl->dataset);
            m_impl->dataset = nullptr;
        }
        randomx_release_cache(m_impl->cache);
        m_impl->cache = nullptr;
        m_impl->fallback.Initialize(epochKey);
        m_impl->using_fallback = true;
        m_impl->initialized = true;
        return true;
    }

    m_impl->using_fallback = false;
    m_impl->initialized = true;
    return true;
#else
    // No RandomX available - use SHA3 fallback
    m_impl->fallback.Initialize(epochKey);
    m_impl->using_fallback = true;
    m_impl->initialized = true;
    return true;
#endif
}

void RandomXPoW::Shutdown() {
    if (m_impl && m_impl->initialized) {
#ifdef HAVE_RANDOMX
        if (!m_impl->using_fallback) {
            if (m_impl->vm) {
                randomx_destroy_vm(m_impl->vm);
                m_impl->vm = nullptr;
            }
            if (m_impl->dataset) {
                randomx_release_dataset(m_impl->dataset);
                m_impl->dataset = nullptr;
            }
            if (m_impl->cache) {
                randomx_release_cache(m_impl->cache);
                m_impl->cache = nullptr;
            }
        }
#endif
        if (m_impl->using_fallback) {
            m_impl->fallback.Shutdown();
        }
        m_impl->initialized = false;
    }
}

bool RandomXPoW::IsInitialized() const {
    return m_impl && m_impl->initialized;
}

bool RandomXPoW::IsUsingFallback() const {
    return !m_impl || m_impl->using_fallback;
}

uint256 RandomXPoW::Hash(const CBlockHeader& header) const {
    if (!IsInitialized()) {
        return uint256();
    }

    // Serialize header
    std::vector<uint8_t> data;
    VectorWriter writer(data);
    header.Serialize(writer);

    return HashBytes(data.data(), data.size());
}

uint256 RandomXPoW::HashBytes(const uint8_t* data, size_t len) const {
    if (!IsInitialized()) {
        return uint256();
    }

#ifdef HAVE_RANDOMX
    if (!m_impl->using_fallback && m_impl->vm) {
        // Use RandomX hash
        uint8_t hash[RANDOMX_HASH_SIZE];
        randomx_calculate_hash(m_impl->vm, data, len, hash);
        return uint256(std::vector<uint8_t>(hash, hash + 32));
    }
#endif

    // SHA3 fallback
    return m_impl->fallback.HashBytes(data, len);
}

bool RandomXPoW::CheckProof(const CBlockHeader& header) const {
    if (!IsInitialized()) {
        return false;
    }

    uint256 hash = Hash(header);
    return CheckProofOfWorkHash(hash, header.nBits);
}

bool RandomXPoW::Mine(CBlockHeader& header, uint32_t startNonce, uint32_t maxNonce) const {
    if (!IsInitialized()) {
        return false;
    }

    uint256 target = GetTargetFromBits(header.nBits);

    for (uint32_t nonce = startNonce; nonce <= maxNonce; nonce++) {
        header.nNonce = nonce;
        uint256 hash = Hash(header);

        if (hash <= target) {
            return true;
        }

        if (nonce == maxNonce) break;
    }

    return false;
}

} // namespace mining
