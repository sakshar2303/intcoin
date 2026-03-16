// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NODE_UTXO_SNAPSHOT_H
#define INTCOIN_NODE_UTXO_SNAPSHOT_H

#include <consensus/params.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <ios>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace node {

// ============================================================================
// UTXO Snapshot Constants
// ============================================================================

/**
 * UTXO set snapshot magic bytes.
 *
 * These bytes identify the beginning of a valid UTXO snapshot file.
 * Using 'u', 't', 'x', 'o' for human-readable identification plus
 * 0xff to prevent accidental text file matches.
 */
static constexpr std::array<uint8_t, 5> SNAPSHOT_MAGIC_BYTES = {'u', 't', 'x', 'o', 0xff};

/**
 * Current snapshot format version.
 *
 * Version history:
 *   1: Initial format (INTcoin 1.0)
 *   2: Added nchaintx field for chain statistics
 */
static constexpr uint16_t SNAPSHOT_VERSION = 2;

/**
 * Suffix appended to the chainstate directory when created from a snapshot.
 */
constexpr std::string_view SNAPSHOT_CHAINSTATE_SUFFIX = "_snapshot";

/**
 * Filename for storing the snapshot base blockhash in the chainstate directory.
 *
 * This file is written to snapshot-based chainstate directories so we can
 * identify them and reconstruct the snapshot chainstate on restart.
 */
const std::filesystem::path SNAPSHOT_BLOCKHASH_FILENAME{"base_blockhash"};

// ============================================================================
// AssumeutxoHash Type
// ============================================================================

/**
 * Strong type for AssumeUTXO hash values.
 *
 * This provides type safety to distinguish UTXO set hashes from regular
 * block hashes or other uint256 values. The hash is computed by hashing
 * the serialized UTXO set in a deterministic order.
 */
class AssumeutxoHash {
public:
    /** Default constructor - creates null hash */
    constexpr AssumeutxoHash() : m_hash() {}

    /** Construct from raw uint256 */
    explicit constexpr AssumeutxoHash(const uint256& hash) : m_hash(hash) {}

    /** Get the underlying hash value */
    const uint256& GetHash() const { return m_hash; }

    /** Check if hash is null (all zeros) */
    bool IsNull() const { return m_hash.IsNull(); }

    /** Comparison operators */
    friend bool operator==(const AssumeutxoHash& a, const AssumeutxoHash& b) {
        return a.m_hash == b.m_hash;
    }
    friend bool operator!=(const AssumeutxoHash& a, const AssumeutxoHash& b) {
        return !(a == b);
    }
    friend bool operator<(const AssumeutxoHash& a, const AssumeutxoHash& b) {
        return a.m_hash < b.m_hash;
    }

    /** Serialization */
    template<typename Stream>
    void Serialize(Stream& s) const {
        m_hash.Serialize(s);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        m_hash.Unserialize(s);
    }

    /** String representation */
    std::string ToString() const { return m_hash.ToString(); }

private:
    uint256 m_hash;
};

// ============================================================================
// AssumeutxoData
// ============================================================================

/**
 * Data for a single AssumeUTXO snapshot entry.
 *
 * This structure contains all the information needed to validate and use
 * a UTXO snapshot for fast initial synchronization. It is embedded in
 * chain parameters for each supported snapshot height.
 *
 * The hash is computed by serializing the entire UTXO set in a deterministic
 * order (sorted by outpoint) and taking SHA256 of the result.
 */
struct AssumeutxoData {
    /** Block height at which the snapshot was taken */
    int32_t height{0};

    /** Hash of the block at this height */
    uint256 blockhash;

    /**
     * Hash of the serialized UTXO set.
     *
     * This is computed by serializing all UTXOs (COutPoint -> Coin) in
     * deterministic sorted order and hashing the result with SHA256.
     */
    AssumeutxoHash utxo_hash;

    /** Number of coins (UTXOs) in the snapshot */
    uint64_t nCoins{0};

    /**
     * Cumulative transaction count up to and including this block.
     *
     * This is used for chain statistics and progress estimation during
     * background validation. It counts all transactions in blocks 0..height.
     */
    uint64_t nChainTx{0};

    /** Default constructor */
    AssumeutxoData() = default;

    /** Construct with all fields */
    AssumeutxoData(int32_t h, const uint256& hash, const AssumeutxoHash& utxo,
                   uint64_t coins, uint64_t tx)
        : height(h), blockhash(hash), utxo_hash(utxo), nCoins(coins), nChainTx(tx) {}

    /** Equality comparison */
    friend bool operator==(const AssumeutxoData& a, const AssumeutxoData& b) {
        return a.height == b.height &&
               a.blockhash == b.blockhash &&
               a.utxo_hash == b.utxo_hash &&
               a.nCoins == b.nCoins &&
               a.nChainTx == b.nChainTx;
    }
};

// ============================================================================
// SnapshotMetadata
// ============================================================================

/**
 * Metadata describing a serialized UTXO snapshot.
 *
 * This class handles serialization and validation of UTXO snapshot metadata.
 * All metadata fields come from an untrusted file and must be validated
 * against known AssumeUTXO parameters before use.
 *
 * Snapshot file format:
 *   - Magic bytes (5 bytes): SNAPSHOT_MAGIC_BYTES
 *   - Version (2 bytes): SNAPSHOT_VERSION
 *   - Network magic (4 bytes): Identifies the network
 *   - Base blockhash (32 bytes): Block hash at snapshot height
 *   - Coins count (8 bytes): Number of UTXOs in snapshot
 *   - [UTXO data follows...]
 */
class SnapshotMetadata {
public:
    /**
     * Construct metadata for reading (requires network magic for validation).
     *
     * @param network_magic The expected network magic bytes
     */
    explicit SnapshotMetadata(const std::array<uint8_t, 4>& network_magic)
        : m_network_magic(network_magic) {}

    /**
     * Construct metadata for writing.
     *
     * @param network_magic Network magic bytes to write
     * @param base_blockhash Block hash at snapshot height
     * @param coins_count Number of UTXOs in snapshot
     */
    SnapshotMetadata(const std::array<uint8_t, 4>& network_magic,
                     const uint256& base_blockhash,
                     uint64_t coins_count)
        : m_network_magic(network_magic),
          m_base_blockhash(base_blockhash),
          m_coins_count(coins_count) {}

    /** Get the base block hash */
    const uint256& GetBaseBlockHash() const { return m_base_blockhash; }

    /** Get the coins count */
    uint64_t GetCoinsCount() const { return m_coins_count; }

    /** Get network magic */
    const std::array<uint8_t, 4>& GetNetworkMagic() const { return m_network_magic; }

    /**
     * Serialize metadata to a stream.
     */
    template<typename Stream>
    void Serialize(Stream& s) const {
        // Write magic bytes
        ::Serialize(s, SNAPSHOT_MAGIC_BYTES);

        // Write version
        ::Serialize(s, SNAPSHOT_VERSION);

        // Write network magic
        ::Serialize(s, m_network_magic);

        // Write base blockhash
        m_base_blockhash.Serialize(s);

        // Write coins count
        ::Serialize(s, m_coins_count);
    }

    /**
     * Deserialize metadata from a stream.
     *
     * @throws std::ios_base::failure if format is invalid or network mismatch
     */
    template<typename Stream>
    void Unserialize(Stream& s) {
        // Read and validate magic bytes
        std::array<uint8_t, SNAPSHOT_MAGIC_BYTES.size()> magic;
        ::Unserialize(s, magic);
        if (magic != SNAPSHOT_MAGIC_BYTES) {
            throw std::ios_base::failure(
                "Invalid UTXO set snapshot magic bytes. "
                "Please check if this is a valid snapshot file or if you are "
                "using an outdated snapshot format.");
        }

        // Read and validate version
        uint16_t version;
        ::Unserialize(s, version);
        if (!m_supported_versions.contains(version)) {
            throw std::ios_base::failure(
                "Unsupported snapshot version " + std::to_string(version) + ". "
                "Supported versions: 1, 2");
        }

        // Read and validate network magic
        std::array<uint8_t, 4> file_magic;
        ::Unserialize(s, file_magic);
        if (file_magic != m_network_magic) {
            throw std::ios_base::failure(
                "Network mismatch in snapshot file. "
                "The snapshot was created for a different network.");
        }

        // Read base blockhash
        m_base_blockhash.Unserialize(s);

        // Read coins count
        ::Unserialize(s, m_coins_count);
    }

private:
    /** Supported snapshot format versions */
    const std::set<uint16_t> m_supported_versions{1, 2};

    /** Expected network magic (for validation on read) */
    std::array<uint8_t, 4> m_network_magic;

public:
    /** Hash of the block that is the tip of the snapshot's UTXO set */
    uint256 m_base_blockhash;

    /** Number of coins (UTXOs) in the snapshot */
    uint64_t m_coins_count{0};
};

// ============================================================================
// Snapshot File Operations
// ============================================================================

/**
 * Write the base blockhash to the snapshot chainstate directory.
 *
 * This file is used to identify snapshot-based chainstates on startup
 * and reconstruct them properly.
 *
 * @param chaindir Path to the chainstate directory
 * @param blockhash The base blockhash to write
 * @return true if successfully written
 */
bool WriteSnapshotBaseBlockhash(const std::filesystem::path& chaindir,
                                 const uint256& blockhash);

/**
 * Read the base blockhash from a snapshot chainstate directory.
 *
 * @param chaindir Path to the chainstate directory
 * @return The base blockhash if found and valid, nullopt otherwise
 */
std::optional<uint256> ReadSnapshotBaseBlockhash(const std::filesystem::path& chaindir);

/**
 * Check if a chainstate directory is snapshot-based.
 *
 * A directory is considered snapshot-based if it:
 * 1. Has the SNAPSHOT_CHAINSTATE_SUFFIX in its name, OR
 * 2. Contains a SNAPSHOT_BLOCKHASH_FILENAME file
 *
 * @param chaindir Path to check
 * @return true if this is a snapshot chainstate directory
 */
bool IsSnapshotChainstate(const std::filesystem::path& chaindir);

/**
 * Find the snapshot-based chainstate directory in a data directory.
 *
 * Searches for a directory named "chainstate_snapshot" or a chainstate
 * directory containing the base_blockhash file.
 *
 * @param data_dir The data directory to search
 * @return Path to the snapshot chainstate if found, nullopt otherwise
 */
std::optional<std::filesystem::path> FindSnapshotChainstateDir(
    const std::filesystem::path& data_dir);

/**
 * Get the path for a new snapshot chainstate directory.
 *
 * @param data_dir The data directory
 * @return Path where snapshot chainstate should be created
 */
std::filesystem::path GetSnapshotChainstateDir(const std::filesystem::path& data_dir);

// ============================================================================
// Snapshot Validation
// ============================================================================

/**
 * Result of snapshot validation.
 */
enum class SnapshotValidationResult {
    SUCCESS,                    // Snapshot is valid
    INVALID_MAGIC,              // Magic bytes don't match
    UNSUPPORTED_VERSION,        // Version not supported
    NETWORK_MISMATCH,           // Network magic doesn't match
    UNKNOWN_BLOCKHASH,          // Block hash not in assumeutxo data
    HASH_MISMATCH,              // UTXO hash doesn't match expected
    COINS_COUNT_MISMATCH,       // Coins count doesn't match
    FILE_ERROR,                 // File I/O error
};

/**
 * Convert validation result to human-readable string.
 */
std::string SnapshotValidationResultToString(SnapshotValidationResult result);

/**
 * Validate snapshot metadata against known AssumeUTXO parameters.
 *
 * @param metadata The metadata to validate
 * @param params Consensus parameters containing assumeutxo data
 * @return Validation result
 */
SnapshotValidationResult ValidateSnapshotMetadata(
    const SnapshotMetadata& metadata,
    const Consensus::Params& params);

} // namespace node

#endif // INTCOIN_NODE_UTXO_SNAPSHOT_H
