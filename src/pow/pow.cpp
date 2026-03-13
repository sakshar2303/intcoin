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

// RandomX implementation details (requires librandomx)
// For now, we provide a stub that falls back to SHA3

struct RandomXPoW::Impl {
    // In production, this would hold:
    // - randomx_cache* cache
    // - randomx_dataset* dataset
    // - randomx_vm* vm
    // For now, use SHA3 as fallback
    SHA3PoW fallback;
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

    // TODO: Initialize RandomX with librandomx
    // For now, use SHA3 fallback
    m_impl->fallback.Initialize(epochKey);
    m_impl->initialized = true;

    return true;
}

void RandomXPoW::Shutdown() {
    if (m_impl && m_impl->initialized) {
        // TODO: Free RandomX resources
        m_impl->fallback.Shutdown();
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
    if (!IsInitialized()) {
        return uint256();
    }

    // TODO: Use RandomX hash
    // For now, use SHA3 fallback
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
