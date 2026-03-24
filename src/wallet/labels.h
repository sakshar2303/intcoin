// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_LABELS_H
#define INTCOIN_WALLET_LABELS_H

/**
 * BIP 329: Wallet Labels Export Format
 *
 * Provides a standardized JSON Lines format for exporting and importing
 * wallet labels. This enables wallet portability and backup of user-assigned
 * labels for transactions, addresses, public keys, inputs, outputs, and xpubs.
 *
 * Format: JSON Lines (one JSON object per line)
 * Each line contains: {"type": "<type>", "ref": "<reference>", "label": "<label>"}
 *
 * Supported types:
 * - tx: Transaction label (ref = txid)
 * - addr: Address label (ref = address string)
 * - pubkey: Public key label (ref = hex pubkey)
 * - input: Input label (ref = txid:vout)
 * - output: Output label (ref = txid:vout)
 * - xpub: Extended public key label (ref = xpub/ixpub string)
 *
 * Reference: https://github.com/bitcoin/bips/blob/master/bip-0329.mediawiki
 */

#include <primitives/uint256.h>

#include <optional>
#include <string>
#include <vector>

namespace wallet {

class WalletManager;
class WalletDB;

namespace labels {

/**
 * Label types per BIP 329.
 */
enum class LabelType {
    TX,      // Transaction
    ADDR,    // Address
    PUBKEY,  // Public key
    INPUT,   // Transaction input (txid:vout)
    OUTPUT,  // Transaction output (txid:vout)
    XPUB     // Extended public key
};

/**
 * Convert label type to string.
 */
std::string LabelTypeToString(LabelType type);

/**
 * Parse label type from string.
 */
std::optional<LabelType> ParseLabelType(const std::string& str);

/**
 * A single label record per BIP 329.
 */
struct LabelRecord {
    LabelType type;
    std::string ref;     // Reference (txid, address, pubkey, etc.)
    std::string label;   // User-assigned label

    // Optional fields (BIP 329 extensions)
    std::optional<std::string> origin;    // Key origin info
    std::optional<bool> spendable;        // For addresses

    /**
     * Serialize to JSON string.
     */
    std::string ToJSON() const;

    /**
     * Parse from JSON string.
     */
    static std::optional<LabelRecord> FromJSON(const std::string& json);

    /**
     * Validate the record.
     */
    bool IsValid() const;
};

/**
 * Export result statistics.
 */
struct ExportStats {
    size_t tx_count{0};
    size_t addr_count{0};
    size_t pubkey_count{0};
    size_t input_count{0};
    size_t output_count{0};
    size_t xpub_count{0};

    size_t Total() const {
        return tx_count + addr_count + pubkey_count +
               input_count + output_count + xpub_count;
    }
};

/**
 * Import result statistics.
 */
struct ImportStats {
    size_t imported{0};
    size_t skipped{0};
    size_t errors{0};
    std::vector<std::string> error_messages;
};

/**
 * Export all labels from wallet to BIP 329 format.
 *
 * @param wallet    Wallet to export from
 * @param records   Output: label records
 * @param stats     Output: export statistics
 * @return true on success
 */
bool ExportLabels(
    WalletManager& wallet,
    std::vector<LabelRecord>& records,
    ExportStats& stats);

/**
 * Export labels to JSON Lines string.
 *
 * @param records   Label records to export
 * @return JSON Lines formatted string
 */
std::string ExportToJSONLines(const std::vector<LabelRecord>& records);

/**
 * Export labels directly to file.
 *
 * @param wallet    Wallet to export from
 * @param filepath  Output file path
 * @param stats     Output: export statistics
 * @return true on success
 */
bool ExportLabelsToFile(
    WalletManager& wallet,
    const std::string& filepath,
    ExportStats& stats);

/**
 * Import labels from BIP 329 format.
 *
 * @param wallet    Wallet to import into
 * @param records   Label records to import
 * @param stats     Output: import statistics
 * @return true if any labels were imported
 */
bool ImportLabels(
    WalletManager& wallet,
    const std::vector<LabelRecord>& records,
    ImportStats& stats);

/**
 * Parse labels from JSON Lines string.
 *
 * @param jsonlines JSON Lines formatted string
 * @param records   Output: parsed label records
 * @param errors    Output: parse error messages
 * @return true if any records were parsed
 */
bool ParseJSONLines(
    const std::string& jsonlines,
    std::vector<LabelRecord>& records,
    std::vector<std::string>& errors);

/**
 * Import labels directly from file.
 *
 * @param wallet    Wallet to import into
 * @param filepath  Input file path
 * @param stats     Output: import statistics
 * @return true if any labels were imported
 */
bool ImportLabelsFromFile(
    WalletManager& wallet,
    const std::string& filepath,
    ImportStats& stats);

} // namespace labels
} // namespace wallet

#endif // INTCOIN_WALLET_LABELS_H
