// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PST_PST_H
#define INTCOIN_PST_PST_H

// GCC 14 false positive: std::map with vector keys triggers spurious warning
#if defined(__GNUC__) && __GNUC__ >= 14
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overread"
#endif

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <util/serialize.h>
#include <version.h>
#include <wallet/wallet.h>
#include <wallet/txbuilder.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pst {

/**
 * PST - Partially Signed Transaction
 *
 * A data format for passing around unsigned or partially-signed transactions,
 * allowing multiple parties to collaboratively sign a transaction. This is
 * especially useful for:
 *
 * - Hardware wallet integration (offline signing)
 * - Multi-party transactions
 * - CoinJoin-style privacy transactions
 * - Cold storage spending
 *
 * The format is based on a key-value map structure with typed fields.
 */

// Magic bytes: "pst\xff"
static constexpr uint8_t PST_MAGIC_BYTES[5] = {'p', 's', 't', 0xff, 0x00};

// PST version (defined in version.h)
static constexpr uint32_t PST_VERSION = version::PST_FORMAT_VERSION;

// Global PST field types
enum class GlobalType : uint8_t {
    UNSIGNED_TX = 0x00,     // The unsigned transaction
    XPUB = 0x01,            // Extended public key (ixpub)
    TX_VERSION = 0x02,      // Transaction version (for PST v2)
    FALLBACK_LOCKTIME = 0x03,
    INPUT_COUNT = 0x04,
    OUTPUT_COUNT = 0x05,
    TX_MODIFIABLE = 0x06,
    VERSION = 0xfb,         // PST version number
    PROPRIETARY = 0xfc,     // Proprietary use
};

// Per-input PST field types
enum class InputType : uint8_t {
    NON_WITNESS_UTXO = 0x00,    // Full previous transaction
    WITNESS_UTXO = 0x01,        // Just the UTXO being spent
    PARTIAL_SIG = 0x02,         // Partial signature (pubkey -> sig)
    SIGHASH_TYPE = 0x03,        // Sighash type to use
    REDEEM_SCRIPT = 0x04,       // P2SH redeem script
    BIP32_DERIVATION = 0x06,    // HD key derivation path
    FINAL_SCRIPTSIG = 0x07,     // Finalized scriptSig
    POR_COMMITMENT = 0x09,      // Proof of reserves commitment
    RIPEMD160 = 0x0a,           // RIPEMD160 preimage
    SHA256 = 0x0b,              // SHA256 preimage
    HASH160 = 0x0c,             // HASH160 preimage
    HASH256 = 0x0d,             // HASH256 preimage
    PREVIOUS_TXID = 0x0e,       // Previous transaction ID (PST v2)
    OUTPUT_INDEX = 0x0f,        // Previous output index (PST v2)
    SEQUENCE = 0x10,            // Input sequence number (PST v2)
    REQUIRED_TIME_LOCKTIME = 0x11,
    REQUIRED_HEIGHT_LOCKTIME = 0x12,
    PROPRIETARY = 0xfc,
};

// Per-output PST field types
enum class OutputType : uint8_t {
    REDEEM_SCRIPT = 0x00,       // P2SH redeem script
    BIP32_DERIVATION = 0x02,    // HD key derivation path
    AMOUNT = 0x03,              // Output amount (PST v2)
    SCRIPT = 0x04,              // Output script (PST v2)
    PROPRIETARY = 0xfc,
};

/**
 * Key derivation path information.
 */
struct KeyOriginInfo {
    uint8_t fingerprint[4]{0};  // Master key fingerprint
    std::vector<uint32_t> path; // Derivation path

    bool operator==(const KeyOriginInfo& other) const {
        return memcmp(fingerprint, other.fingerprint, 4) == 0 && path == other.path;
    }

    template<typename Stream>
    void Serialize(Stream& s) const {
        s.write(reinterpret_cast<const char*>(fingerprint), 4);
        for (const auto& index : path) {
            uint32_t le = index;
            s.write(reinterpret_cast<const char*>(&le), 4);
        }
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        s.read(reinterpret_cast<char*>(fingerprint), 4);
        path.clear();
        while (s.size() >= 4) {
            uint32_t index;
            s.read(reinterpret_cast<char*>(&index), 4);
            path.push_back(index);
        }
    }
};

/**
 * PST input - per-input signing data.
 */
struct PSTInput {
    // UTXO data (at least one should be present for signing)
    std::optional<CTransaction> non_witness_utxo;  // Full previous tx
    std::optional<CTxOut> witness_utxo;            // Just the output being spent

    // Partial signatures: pubkey -> signature
    std::map<wallet::CPubKey, std::vector<uint8_t>> partial_sigs;

    // Sighash type (default: SIGHASH_ALL)
    std::optional<uint32_t> sighash_type;

    // Scripts
    std::optional<CScript> redeem_script;  // P2SH redeem script

    // Key origin information: pubkey -> derivation path
    std::map<wallet::CPubKey, KeyOriginInfo> hd_keypaths;

    // Final script (set when input is finalized)
    std::optional<CScript> final_script_sig;

    // Hash preimages for various hash types
    std::map<uint160, std::vector<uint8_t>> ripemd160_preimages;
    std::map<uint256, std::vector<uint8_t>> sha256_preimages;
    std::map<uint160, std::vector<uint8_t>> hash160_preimages;
    std::map<uint256, std::vector<uint8_t>> hash256_preimages;

    // Proprietary data: identifier -> value
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> proprietary;

    // Unknown fields: key -> value
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> unknown;

    /**
     * Check if this input is finalized (ready for extraction).
     */
    bool IsFinalized() const {
        return final_script_sig.has_value();
    }

    /**
     * Check if this input has complete UTXO information.
     */
    bool HasUTXO() const {
        return non_witness_utxo.has_value() || witness_utxo.has_value();
    }

    /**
     * Get the UTXO being spent (if available).
     */
    std::optional<CTxOut> GetUTXO(const COutPoint& prevout) const {
        if (witness_utxo) {
            return *witness_utxo;
        }
        if (non_witness_utxo && prevout.n < non_witness_utxo->vout.size()) {
            return non_witness_utxo->vout[prevout.n];
        }
        return std::nullopt;
    }

    /**
     * Clear signing data (after finalization).
     */
    void ClearForFinalize() {
        partial_sigs.clear();
        sighash_type.reset();
        redeem_script.reset();
        hd_keypaths.clear();
        ripemd160_preimages.clear();
        sha256_preimages.clear();
        hash160_preimages.clear();
        hash256_preimages.clear();
    }

    /**
     * Merge another input into this one.
     */
    void Merge(const PSTInput& other);

    bool operator==(const PSTInput& other) const;
};

/**
 * PST output - per-output data.
 */
struct PSTOutput {
    // Scripts
    std::optional<CScript> redeem_script;

    // Key origin information
    std::map<wallet::CPubKey, KeyOriginInfo> hd_keypaths;

    // Proprietary data
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> proprietary;

    // Unknown fields
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> unknown;

    /**
     * Merge another output into this one.
     */
    void Merge(const PSTOutput& other);

    bool operator==(const PSTOutput& other) const;
};

/**
 * Result codes for PST operations.
 */
enum class PSTError {
    OK = 0,
    INVALID_MAGIC,
    INVALID_FORMAT,
    UNSUPPORTED_VERSION,
    MISSING_UTXO,
    INCOMPLETE_SIGNATURES,
    SIGHASH_MISMATCH,
    DUPLICATE_KEY,
    INVALID_PUBKEY,
    SIGNING_FAILED,
    ALREADY_FINALIZED,
    NOT_FINALIZED,
    EXTRACTION_FAILED,
    INTERNAL_ERROR,
};

/**
 * Get error message for PST error code.
 */
const char* PSTErrorString(PSTError err);

/**
 * PST - The main Partially Signed Transaction container.
 */
class PartiallySignedTransaction {
public:
    // Version 0: Original format (like PSBT v0)
    // Version 2: Modern format with separate fields
    uint32_t version{PST_VERSION};

    // The unsigned transaction (for v0)
    std::optional<CMutableTransaction> tx;

    // Extended public keys: serialized xpub -> KeyOriginInfo
    std::map<std::vector<uint8_t>, KeyOriginInfo> xpubs;

    // Per-input data (same count as tx.vin)
    std::vector<PSTInput> inputs;

    // Per-output data (same count as tx.vout)
    std::vector<PSTOutput> outputs;

    // Proprietary global data
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> proprietary;

    // Unknown global fields
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> unknown;

    PartiallySignedTransaction() = default;

    /**
     * Create PST from an unsigned transaction.
     */
    explicit PartiallySignedTransaction(const CMutableTransaction& tx);

    /**
     * Check if the PST is null/empty.
     */
    bool IsNull() const { return !tx.has_value() || tx->vin.empty(); }

    /**
     * Check if all inputs are finalized.
     */
    bool IsComplete() const;

    /**
     * Get the number of inputs.
     */
    size_t GetInputCount() const { return inputs.size(); }

    /**
     * Get the number of outputs.
     */
    size_t GetOutputCount() const { return outputs.size(); }

    /**
     * Compute the transaction ID (of the unsigned tx).
     */
    uint256 GetTxId() const;

    /**
     * Get total input value (sum of UTXOs).
     * Returns nullopt if any UTXO is missing.
     */
    std::optional<CAmount> GetTotalInputValue() const;

    /**
     * Get total output value.
     */
    CAmount GetTotalOutputValue() const;

    /**
     * Get estimated fee (inputs - outputs).
     * Returns nullopt if any UTXO is missing.
     */
    std::optional<CAmount> GetFee() const;

    /**
     * Merge another PST into this one.
     * Both must refer to the same transaction.
     */
    PSTError Merge(const PartiallySignedTransaction& other);

    /**
     * Serialize to bytes.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from bytes.
     */
    static std::optional<PartiallySignedTransaction> Deserialize(
        const std::vector<uint8_t>& data, PSTError* error = nullptr);

    /**
     * Encode as base64 string.
     */
    std::string ToBase64() const;

    /**
     * Decode from base64 string.
     */
    static std::optional<PartiallySignedTransaction> FromBase64(
        const std::string& base64, PSTError* error = nullptr);

    bool operator==(const PartiallySignedTransaction& other) const;
};

// =============================================================================
// PST Roles - Standard workflow functions
// =============================================================================

/**
 * Creator - Creates a new PST from transaction parameters.
 *
 * @param inputs    Input outpoints
 * @param outputs   Output scripts and amounts
 * @param locktime  Transaction locktime
 * @param version   Transaction version
 * @return New PST
 */
PartiallySignedTransaction CreatePST(
    const std::vector<COutPoint>& inputs,
    const std::vector<CTxOut>& outputs,
    uint32_t locktime = 0,
    int32_t version = CTransaction::CURRENT_VERSION);

/**
 * Updater - Adds UTXO and key derivation information to a PST.
 *
 * @param pst           PST to update (modified in place)
 * @param input_index   Input index to update
 * @param utxo          The UTXO being spent
 * @param redeem_script Redeem script (for P2SH)
 * @param hd_keypaths   Key derivation paths
 * @return Error code
 */
PSTError UpdatePSTInput(
    PartiallySignedTransaction& pst,
    size_t input_index,
    const CTxOut& utxo,
    const std::optional<CScript>& redeem_script = std::nullopt,
    const std::map<wallet::CPubKey, KeyOriginInfo>& hd_keypaths = {});

/**
 * Signer - Signs PST inputs that we have keys for.
 *
 * @param pst       PST to sign (modified in place)
 * @param provider  Key provider for looking up private keys
 * @param sighash   Sighash type to use (default: SIGHASH_ALL)
 * @return Number of inputs signed
 */
size_t SignPST(
    PartiallySignedTransaction& pst,
    const wallet::SigningProvider& provider,
    uint32_t sighash = 1 /* SIGHASH_ALL */);

/**
 * Sign a single PST input.
 *
 * @param pst           PST containing the input
 * @param input_index   Input index to sign
 * @param provider      Key provider
 * @param sighash       Sighash type
 * @return true if signed successfully
 */
bool SignPSTInput(
    PartiallySignedTransaction& pst,
    size_t input_index,
    const wallet::SigningProvider& provider,
    uint32_t sighash = 1);

/**
 * Combiner - Merges multiple PSTs for the same transaction.
 *
 * @param psts  Vector of PSTs to combine
 * @param error Output: error code if failed
 * @return Combined PST, or nullopt on error
 */
std::optional<PartiallySignedTransaction> CombinePSTs(
    const std::vector<PartiallySignedTransaction>& psts,
    PSTError* error = nullptr);

/**
 * Finalizer - Finalizes PST inputs (creates final scriptSig).
 *
 * @param pst   PST to finalize (modified in place)
 * @return Number of inputs finalized
 */
size_t FinalizePST(PartiallySignedTransaction& pst);

/**
 * Finalize a single PST input.
 *
 * @param pst           PST containing the input
 * @param input_index   Input index to finalize
 * @return true if finalized successfully
 */
bool FinalizePSTInput(PartiallySignedTransaction& pst, size_t input_index);

/**
 * Extractor - Extracts the final signed transaction from a complete PST.
 *
 * @param pst   The finalized PST
 * @param error Output: error code if failed
 * @return The signed transaction, or nullopt if not complete
 */
std::optional<CTransaction> ExtractTransaction(
    const PartiallySignedTransaction& pst,
    PSTError* error = nullptr);

// =============================================================================
// Utility Functions
// =============================================================================

/**
 * Analyze a PST to determine what's missing for completion.
 */
struct PSTAnalysis {
    size_t inputs_signed{0};      // Number of inputs with signatures
    size_t inputs_finalized{0};   // Number of finalized inputs
    size_t inputs_total{0};       // Total number of inputs
    std::vector<size_t> missing_utxo;  // Inputs missing UTXO info
    std::vector<size_t> missing_sigs;  // Inputs missing signatures
    std::optional<CAmount> fee;   // Estimated fee (if UTXOs available)
    bool is_complete{false};      // All inputs finalized
    bool is_signable{false};      // Has enough info to sign
};

PSTAnalysis AnalyzePST(const PartiallySignedTransaction& pst);

/**
 * Decode a PST from hex or base64.
 * Automatically detects format.
 */
std::optional<PartiallySignedTransaction> DecodePST(
    const std::string& str, PSTError* error = nullptr);

/**
 * Check if a string looks like a PST (hex or base64).
 */
bool IsPSTString(const std::string& str);

} // namespace pst

#if defined(__GNUC__) && __GNUC__ >= 14
#pragma GCC diagnostic pop
#endif

#endif // INTCOIN_PST_PST_H
