// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <pow/pow.h>
#include <pow/difficulty.h>
#include <crypto/crypto.h>
#include <util/serialize.h>

#include <memory>
#include <mutex>
#include <stdexcept>

#include <randomx.h>

namespace mining {

// ============================================================================
// Global PoW Instance
// ============================================================================

static std::unique_ptr<IProofOfWork> g_pow;
static std::mutex g_pow_mutex;

IProofOfWork& GetPoW() {
    std::lock_guard<std::mutex> lock(g_pow_mutex);
    if (!g_pow) {
        g_pow = std::make_unique<RandomXPoW>();
        g_pow->Initialize("");
    }
    return *g_pow;
}

bool InitializePoW(const std::string& epochKey) {
    std::lock_guard<std::mutex> lock(g_pow_mutex);
    g_pow = std::make_unique<RandomXPoW>();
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
// RandomX PoW Implementation
// ============================================================================

struct RandomXPoW::Impl {
    randomx_cache* cache{nullptr};
    randomx_dataset* dataset{nullptr};
    randomx_vm* vm{nullptr};
    randomx_flags flags{RANDOMX_FLAG_DEFAULT};
    bool light_mode{false};
    bool initialized{false};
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

    // Determine RandomX flags based on hardware capabilities
    m_impl->flags = randomx_get_flags();

    // Enable RandomX v2 algorithm (consensus change in v2.0)
    m_impl->flags |= RANDOMX_FLAG_V2;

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
        throw std::runtime_error("RandomX cache allocation failed");
    }

    // Initialize cache with epoch key
    randomx_init_cache(m_impl->cache,
                       epochKey.data(),
                       epochKey.size());

    // Full dataset mode for mining (faster but uses 2GB RAM)
    if (!m_impl->light_mode) {
        m_impl->dataset = randomx_alloc_dataset(m_impl->flags);
        if (m_impl->dataset == nullptr) {
            // Fall back to light mode if dataset allocation fails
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
        // Cleanup on failure
        if (m_impl->dataset) {
            randomx_release_dataset(m_impl->dataset);
            m_impl->dataset = nullptr;
        }
        randomx_release_cache(m_impl->cache);
        m_impl->cache = nullptr;
        throw std::runtime_error("RandomX VM creation failed");
    }

    m_impl->initialized = true;
    return true;
}

void RandomXPoW::Shutdown() {
    if (m_impl && m_impl->initialized) {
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
        m_impl->initialized = false;
    }
}

bool RandomXPoW::IsInitialized() const {
    return m_impl && m_impl->initialized;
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
    if (!IsInitialized() || !m_impl->vm) {
        return uint256();
    }

    // Use RandomX hash
    uint8_t hash[RANDOMX_HASH_SIZE];
    randomx_calculate_hash(m_impl->vm, data, len, hash);
    return uint256(std::vector<uint8_t>(hash, hash + 32));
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
