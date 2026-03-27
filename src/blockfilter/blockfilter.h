// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_BLOCKFILTER_BLOCKFILTER_H
#define INTCOIN_BLOCKFILTER_BLOCKFILTER_H

/**
 * Compact Block Filters (BIP 157/158)
 *
 * Implements Golomb-Rice Coded Sets (GCS) for efficient block content filtering.
 * Light clients can download these small filters to determine if a block
 * contains transactions relevant to them, without downloading full blocks.
 *
 * Filter Types:
 *   - Basic (0x00): Contains scriptPubKeys from outputs and spent inputs
 *
 * The filter allows probabilistic queries with a configurable false positive rate.
 * Default parameters: M=784931, P=19 (1 in 784931 false positive rate per element)
 *
 * References:
 *   - BIP 157: Client Side Block Filtering
 *   - BIP 158: Compact Block Filters for Light Clients
 */

#include <primitives/block.h>
#include <primitives/uint256.h>
#include <script/script.h>

#include <cstdint>
#include <ostream>
#include <set>
#include <vector>

namespace blockfilter {

// ============================================================================
// Constants
// ============================================================================

/**
 * Filter type identifiers (BIP 158).
 */
enum class FilterType : uint8_t {
    BASIC = 0,        // Basic filter (scriptPubKeys)
    // Extended types can be added here
};

// Forward declaration for GetFilterTypeName
const char* GetFilterTypeName(FilterType type);

// Stream operator for FilterType (needed for Boost.Test)
inline std::ostream& operator<<(std::ostream& os, FilterType type) {
    return os << GetFilterTypeName(type);
}

/**
 * GCS parameters for basic filter (BIP 158).
 */
namespace BasicFilterParams {
    constexpr uint64_t M = 784931;  // Target false positive rate denominator
    constexpr uint8_t P = 19;       // Golomb-Rice parameter (bits per element)
}

// ============================================================================
// Golomb-Rice Coded Set (GCS)
// ============================================================================

/**
 * A Golomb-Rice Coded Set for compact probabilistic set membership testing.
 *
 * Elements are hashed, sorted, delta-encoded, and Golomb-Rice coded.
 * This provides very compact storage while allowing probabilistic queries.
 */
class GCSFilter {
public:
    /**
     * Parameters for GCS construction.
     */
    struct Params {
        uint64_t m;     // False positive rate = 1/M
        uint8_t p;      // Golomb-Rice parameter (typically log2(M/N))

        static Params Basic() {
            return {BasicFilterParams::M, BasicFilterParams::P};
        }
    };

    /**
     * Construct an empty filter.
     */
    GCSFilter() = default;

    /**
     * Construct a filter from a set of elements.
     *
     * @param params GCS parameters
     * @param key 128-bit SipHash key for element hashing
     * @param elements Set of elements to include
     */
    GCSFilter(const Params& params,
              const uint8_t* key,
              const std::set<std::vector<uint8_t>>& elements);

    /**
     * Construct a filter by decoding serialized data.
     *
     * @param params GCS parameters
     * @param encoded Encoded filter data
     * @param n Number of elements in filter
     */
    GCSFilter(const Params& params,
              const std::vector<uint8_t>& encoded,
              uint64_t n);

    /**
     * Check if an element may be in the set.
     *
     * @param key SipHash key used during construction
     * @param element Element to test
     * @return true if element might be in set, false if definitely not
     */
    bool Match(const uint8_t* key, const std::vector<uint8_t>& element) const;

    /**
     * Check if any element from a set may be in the filter.
     *
     * More efficient than calling Match() repeatedly.
     *
     * @param key SipHash key used during construction
     * @param elements Elements to test
     * @return true if any element might be in set
     */
    bool MatchAny(const uint8_t* key,
                  const std::set<std::vector<uint8_t>>& elements) const;

    /**
     * Get the encoded filter data.
     */
    const std::vector<uint8_t>& GetEncoded() const { return m_encoded; }

    /**
     * Get the number of elements in the filter.
     */
    uint64_t GetN() const { return m_n; }

    /**
     * Get filter parameters.
     */
    const Params& GetParams() const { return m_params; }

    /**
     * Check if filter is empty.
     */
    bool IsEmpty() const { return m_n == 0; }

private:
    /**
     * Hash an element to a 64-bit value using SipHash.
     */
    uint64_t HashElement(const uint8_t* key, const std::vector<uint8_t>& element) const;

    /**
     * Build sorted hash list from elements.
     */
    std::vector<uint64_t> BuildHashList(const uint8_t* key,
                                        const std::set<std::vector<uint8_t>>& elements) const;

    /**
     * Encode hash list using Golomb-Rice coding.
     */
    void Encode(const std::vector<uint64_t>& sortedHashes);

    /**
     * Decode filter to hash list.
     */
    std::vector<uint64_t> Decode() const;

    Params m_params{};
    uint64_t m_n{0};                    // Number of elements
    uint64_t m_f{0};                    // N * M (filter modulus)
    std::vector<uint8_t> m_encoded;     // Golomb-Rice encoded data
};

// ============================================================================
// Block Filter
// ============================================================================

/**
 * A block filter for a specific block.
 *
 * Contains the GCS filter and metadata needed for filter header computation.
 */
class BlockFilter {
public:
    /**
     * Construct an empty filter.
     */
    BlockFilter() = default;

    /**
     * Construct a filter for a block.
     *
     * @param type Filter type
     * @param block The block to create filter for
     * @param undoData Spent outputs (scriptPubKeys) for inputs
     */
    BlockFilter(FilterType type,
                const CBlock& block,
                const std::vector<CScript>& undoData);

    /**
     * Construct a filter from serialized data.
     *
     * @param type Filter type
     * @param blockHash Block hash (for SipHash key derivation)
     * @param encoded Encoded filter data
     * @param n Number of elements
     */
    BlockFilter(FilterType type,
                const uint256& blockHash,
                const std::vector<uint8_t>& encoded,
                uint64_t n);

    /**
     * Get filter type.
     */
    FilterType GetFilterType() const { return m_type; }

    /**
     * Get the block hash this filter is for.
     */
    const uint256& GetBlockHash() const { return m_blockHash; }

    /**
     * Get the underlying GCS filter.
     */
    const GCSFilter& GetFilter() const { return m_filter; }

    /**
     * Compute the filter hash (SHA3-256).
     * Note: INTcoin uses SHA3-256 instead of BIP 158's SHA256 for
     * consistency with the rest of the codebase. Both output 32 bytes.
     */
    uint256 ComputeFilterHash() const;

    /**
     * Compute the filter header.
     *
     * FilterHeader = SHA3-256(FilterHash || PrevFilterHeader)
     *
     * @param prevHeader Previous filter header in chain
     * @return Filter header for this block
     */
    uint256 ComputeHeader(const uint256& prevHeader) const;

    /**
     * Match an element against the filter.
     */
    bool Match(const std::vector<uint8_t>& element) const;

    /**
     * Match any element from a set.
     */
    bool MatchAny(const std::set<std::vector<uint8_t>>& elements) const;

    /**
     * Get serialized filter data for network transmission.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize filter from network data.
     */
    static BlockFilter Deserialize(FilterType type,
                                   const uint256& blockHash,
                                   const std::vector<uint8_t>& data);

private:
    /**
     * Derive SipHash key from block hash.
     */
    void DeriveKey();

    /**
     * Build elements for basic filter.
     */
    std::set<std::vector<uint8_t>> BuildBasicFilterElements(
        const CBlock& block,
        const std::vector<CScript>& undoData) const;

    FilterType m_type{FilterType::BASIC};
    uint256 m_blockHash;
    uint8_t m_key[16];      // SipHash key derived from block hash
    GCSFilter m_filter;
};

// ============================================================================
// Filter Index
// ============================================================================

/**
 * In-memory filter header cache entry.
 */
struct FilterHeaderEntry {
    uint256 filterHash;
    uint256 header;
};

/**
 * Filter index for maintaining filter header chain.
 *
 * Stores filter headers for commitment verification.
 */
class BlockFilterIndex {
public:
    /**
     * Construct index for a filter type.
     */
    explicit BlockFilterIndex(FilterType type);

    /**
     * Add a filter to the index.
     *
     * @param height Block height
     * @param filter The block filter
     * @return true on success
     */
    bool AddFilter(int32_t height, const BlockFilter& filter);

    /**
     * Get filter header at height.
     *
     * @param height Block height
     * @return Filter header, or null hash if not found
     */
    uint256 GetFilterHeader(int32_t height) const;

    /**
     * Get filter hash at height.
     */
    uint256 GetFilterHash(int32_t height) const;

    /**
     * Rewind index to height (for reorg handling).
     *
     * @param height New tip height
     */
    void Rewind(int32_t height);

    /**
     * Get current index height.
     */
    int32_t Height() const;

    /**
     * Get filter type.
     */
    FilterType GetFilterType() const { return m_type; }

private:
    FilterType m_type;
    std::vector<FilterHeaderEntry> m_headers;
};

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Get filter type name.
 */
const char* GetFilterTypeName(FilterType type);

/**
 * Parse filter type from string.
 *
 * @param name Filter type name
 * @return Filter type, or nullopt if invalid
 */
std::optional<FilterType> ParseFilterType(const std::string& name);

/**
 * Get GCS parameters for filter type.
 */
GCSFilter::Params GetFilterParams(FilterType type);

/**
 * Extract scriptPubKey from an output script for filter inclusion.
 *
 * Some scripts (like OP_RETURN) are excluded from filters.
 *
 * @param script The script to process
 * @return Script data to include, or empty if excluded
 */
std::vector<uint8_t> GetFilterElement(const CScript& script);

} // namespace blockfilter

#endif // INTCOIN_BLOCKFILTER_BLOCKFILTER_H
