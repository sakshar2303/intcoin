// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POW_POW_H
#define INTCOIN_POW_POW_H

#include <primitives/block.h>
#include <primitives/uint256.h>

#include <memory>
#include <optional>
#include <string>

namespace mining {

/**
 * Proof-of-Work algorithm interface.
 *
 * Supports different PoW algorithms (RandomX, etc.) through
 * a common interface.
 */
class IProofOfWork {
public:
    virtual ~IProofOfWork() = default;

    /**
     * Get the algorithm name.
     */
    virtual std::string Name() const = 0;

    /**
     * Initialize the PoW algorithm.
     *
     * @param epochKey Key material for the current epoch
     * @return true if initialization succeeded
     */
    virtual bool Initialize(const std::string& epochKey) = 0;

    /**
     * Shutdown the PoW algorithm.
     *
     * Releases any resources (e.g., RandomX dataset).
     */
    virtual void Shutdown() = 0;

    /**
     * Check if the algorithm is initialized.
     */
    virtual bool IsInitialized() const = 0;

    /**
     * Compute the PoW hash of a block header.
     *
     * @param header Block header to hash
     * @return 256-bit hash result, or null hash if not initialized
     * @note Prefer HashSafe() for explicit error handling
     */
    virtual uint256 Hash(const CBlockHeader& header) const = 0;

    /**
     * Compute the PoW hash of a block header with explicit error handling.
     *
     * @param header Block header to hash
     * @return Hash result, or nullopt if algorithm not initialized
     */
    virtual std::optional<uint256> HashSafe(const CBlockHeader& header) const {
        if (!IsInitialized()) {
            return std::nullopt;
        }
        return Hash(header);
    }

    /**
     * Compute the PoW hash of raw bytes.
     *
     * @param data Input data
     * @param len Length of data
     * @return 256-bit hash result, or null hash if not initialized
     * @note Prefer HashBytesSafe() for explicit error handling
     */
    virtual uint256 HashBytes(const uint8_t* data, size_t len) const = 0;

    /**
     * Compute the PoW hash of raw bytes with explicit error handling.
     *
     * @param data Input data
     * @param len Length of data
     * @return Hash result, or nullopt if algorithm not initialized
     */
    virtual std::optional<uint256> HashBytesSafe(const uint8_t* data, size_t len) const {
        if (!IsInitialized()) {
            return std::nullopt;
        }
        return HashBytes(data, len);
    }

    /**
     * Check if a block header meets its difficulty target.
     *
     * @param header Block header with nBits and nNonce set
     * @return true if hash <= target
     */
    virtual bool CheckProof(const CBlockHeader& header) const = 0;

    /**
     * Mine a block (find valid nonce).
     *
     * @param header Block header (nNonce will be modified)
     * @param startNonce Starting nonce value
     * @param maxNonce Maximum nonce to try
     * @return true if valid nonce found
     */
    virtual bool Mine(CBlockHeader& header,
                      uint32_t startNonce = 0,
                      uint32_t maxNonce = 0xFFFFFFFF) const = 0;
};

/**
 * RandomX proof-of-work implementation.
 *
 * RandomX is a PoW algorithm designed for CPU mining fairness.
 * It uses random code execution and memory-hard computations
 * to resist ASIC and GPU optimization.
 *
 * Key features:
 * - Memory-hard: Requires 2GB+ RAM for efficient mining
 * - CPU-friendly: Optimized for x86 and ARM
 * - Epoch-based: Dataset changes periodically to prevent optimization
 */
class RandomXPoW : public IProofOfWork {
public:
    RandomXPoW();
    ~RandomXPoW() override;

    // Non-copyable
    RandomXPoW(const RandomXPoW&) = delete;
    RandomXPoW& operator=(const RandomXPoW&) = delete;

    // Movable
    RandomXPoW(RandomXPoW&&) noexcept;
    RandomXPoW& operator=(RandomXPoW&&) noexcept;

    std::string Name() const override { return "RandomX"; }

    bool Initialize(const std::string& epochKey) override;
    void Shutdown() override;
    bool IsInitialized() const override;

    uint256 Hash(const CBlockHeader& header) const override;
    uint256 HashBytes(const uint8_t* data, size_t len) const override;
    bool CheckProof(const CBlockHeader& header) const override;
    bool Mine(CBlockHeader& header,
              uint32_t startNonce = 0,
              uint32_t maxNonce = 0xFFFFFFFF) const override;

    /**
     * Get the current epoch key.
     */
    const std::string& GetEpochKey() const { return m_epochKey; }

    /**
     * Set light mode (uses cache instead of full dataset).
     *
     * Light mode uses ~256MB instead of ~2GB but is slower.
     * Useful for validation on low-memory systems.
     */
    void SetLightMode(bool light) { m_lightMode = light; }
    bool IsLightMode() const { return m_lightMode; }

    /**
     * Check if using SHA3 fallback instead of true RandomX.
     *
     * Returns true if RandomX initialization failed or if librandomx
     * is not available, and we're using SHA3 as a fallback.
     */
    bool IsUsingFallback() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::string m_epochKey;
    bool m_lightMode{false};
};

/**
 * SHA3-256 proof-of-work (for testing/fallback).
 *
 * Simple SHA3-256 hashing. Not ASIC-resistant but useful
 * for regtest and initial testing.
 */
class SHA3PoW : public IProofOfWork {
    bool m_initialized{false};

public:
    std::string Name() const override { return "SHA3-256"; }

    bool Initialize(const std::string& epochKey) override;
    void Shutdown() override;
    bool IsInitialized() const override { return m_initialized; }

    uint256 Hash(const CBlockHeader& header) const override;
    uint256 HashBytes(const uint8_t* data, size_t len) const override;
    bool CheckProof(const CBlockHeader& header) const override;
    bool Mine(CBlockHeader& header,
              uint32_t startNonce = 0,
              uint32_t maxNonce = 0xFFFFFFFF) const override;
};

/**
 * Get the global PoW instance.
 *
 * Returns RandomX for production, SHA3 as fallback.
 */
IProofOfWork& GetPoW();

/**
 * Initialize the global PoW instance.
 *
 * @param epochKey Epoch key for RandomX
 * @param useRandomX true for RandomX, false for SHA3 fallback
 * @return true if initialization succeeded
 */
bool InitializePoW(const std::string& epochKey, bool useRandomX = true);

/**
 * Shutdown the global PoW instance.
 */
void ShutdownPoW();

/**
 * Calculate epoch key from block height.
 *
 * Epoch changes every 2048 blocks for RandomX.
 */
std::string GetEpochKey(int nHeight);

/**
 * Get the epoch number for a given height.
 */
int GetEpoch(int nHeight);

/**
 * Blocks per epoch for RandomX dataset updates.
 */
static constexpr int EPOCH_BLOCKS = 2048;

} // namespace mining

#endif // INTCOIN_POW_POW_H
