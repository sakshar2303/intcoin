// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <node/utxo_snapshot.h>

#include <crypto/crypto.h>
#include <util/serialize.h>

#include <fstream>
#include <sstream>

namespace node {

// ============================================================================
// Snapshot File Operations
// ============================================================================

bool WriteSnapshotBaseBlockhash(const std::filesystem::path& chaindir,
                                 const uint256& blockhash)
{
    std::filesystem::path filepath = chaindir / SNAPSHOT_BLOCKHASH_FILENAME;

    try {
        // Create directory if it doesn't exist
        if (!std::filesystem::exists(chaindir)) {
            std::filesystem::create_directories(chaindir);
        }

        // Write blockhash as raw bytes
        std::ofstream file(filepath, std::ios::binary);
        if (!file) {
            return false;
        }

        file.write(reinterpret_cast<const char*>(blockhash.data()), blockhash.size());
        return file.good();
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
}

std::optional<uint256> ReadSnapshotBaseBlockhash(const std::filesystem::path& chaindir)
{
    std::filesystem::path filepath = chaindir / SNAPSHOT_BLOCKHASH_FILENAME;

    try {
        if (!std::filesystem::exists(filepath)) {
            return std::nullopt;
        }

        std::ifstream file(filepath, std::ios::binary);
        if (!file) {
            return std::nullopt;
        }

        uint256 blockhash;
        file.read(reinterpret_cast<char*>(blockhash.data()), blockhash.size());

        if (!file.good() && !file.eof()) {
            return std::nullopt;
        }

        // Validate we read exactly 32 bytes
        if (file.gcount() != static_cast<std::streamsize>(blockhash.size())) {
            return std::nullopt;
        }

        return blockhash;
    } catch (const std::filesystem::filesystem_error&) {
        return std::nullopt;
    }
}

bool IsSnapshotChainstate(const std::filesystem::path& chaindir)
{
    // Check if directory name has snapshot suffix
    std::string dirname = chaindir.filename().string();
    if (dirname.find(SNAPSHOT_CHAINSTATE_SUFFIX) != std::string::npos) {
        return true;
    }

    // Check if base_blockhash file exists
    return std::filesystem::exists(chaindir / SNAPSHOT_BLOCKHASH_FILENAME);
}

std::optional<std::filesystem::path> FindSnapshotChainstateDir(
    const std::filesystem::path& data_dir)
{
    try {
        // First, look for directory with snapshot suffix
        std::filesystem::path snapshot_dir = data_dir / ("chainstate" + std::string(SNAPSHOT_CHAINSTATE_SUFFIX));
        if (std::filesystem::exists(snapshot_dir) && std::filesystem::is_directory(snapshot_dir)) {
            return snapshot_dir;
        }

        // Otherwise, check all chainstate* directories for base_blockhash file
        for (const auto& entry : std::filesystem::directory_iterator(data_dir)) {
            if (!entry.is_directory()) {
                continue;
            }

            std::string dirname = entry.path().filename().string();
            if (dirname.find("chainstate") != 0) {
                continue;
            }

            if (std::filesystem::exists(entry.path() / SNAPSHOT_BLOCKHASH_FILENAME)) {
                return entry.path();
            }
        }

        return std::nullopt;
    } catch (const std::filesystem::filesystem_error&) {
        return std::nullopt;
    }
}

std::filesystem::path GetSnapshotChainstateDir(const std::filesystem::path& data_dir)
{
    return data_dir / ("chainstate" + std::string(SNAPSHOT_CHAINSTATE_SUFFIX));
}

// ============================================================================
// Snapshot Validation
// ============================================================================

std::string SnapshotValidationResultToString(SnapshotValidationResult result)
{
    switch (result) {
        case SnapshotValidationResult::SUCCESS:
            return "success";
        case SnapshotValidationResult::INVALID_MAGIC:
            return "invalid magic bytes";
        case SnapshotValidationResult::UNSUPPORTED_VERSION:
            return "unsupported snapshot version";
        case SnapshotValidationResult::NETWORK_MISMATCH:
            return "network mismatch";
        case SnapshotValidationResult::UNKNOWN_BLOCKHASH:
            return "unknown blockhash - not in assumeutxo data";
        case SnapshotValidationResult::HASH_MISMATCH:
            return "UTXO hash mismatch";
        case SnapshotValidationResult::COINS_COUNT_MISMATCH:
            return "coins count mismatch";
        case SnapshotValidationResult::FILE_ERROR:
            return "file I/O error";
        default:
            return "unknown error";
    }
}

SnapshotValidationResult ValidateSnapshotMetadata(
    const SnapshotMetadata& metadata,
    const Consensus::Params& params)
{
    // Look up the assumeutxo data for this blockhash
    const Consensus::Params::AssumeUTXOData* assumeutxo = nullptr;

    for (const auto& entry : params.assumeutxo) {
        if (entry.blockhash == metadata.GetBaseBlockHash()) {
            assumeutxo = &entry;
            break;
        }
    }

    if (!assumeutxo) {
        return SnapshotValidationResult::UNKNOWN_BLOCKHASH;
    }

    // Validate coins count matches
    if (metadata.GetCoinsCount() != assumeutxo->nCoins) {
        return SnapshotValidationResult::COINS_COUNT_MISMATCH;
    }

    // Note: Full UTXO hash validation happens during snapshot loading,
    // not during metadata validation. This function only validates
    // the metadata against known parameters.

    return SnapshotValidationResult::SUCCESS;
}

} // namespace node
