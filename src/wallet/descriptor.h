// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_DESCRIPTOR_H
#define INTCOIN_WALLET_DESCRIPTOR_H

#include <wallet/wallet.h>
#include <wallet/hdchain.h>
#include <script/descriptor.h>
#include <script/script.h>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace wallet {

/**
 * Output descriptor types supported by the wallet descriptor manager.
 */
enum class WalletDescriptorType {
    PK,           // pk(key)
    PKH,          // pkh(key)
    ADDR,         // addr(address)
    RAW,          // raw(hex)
    MULTI,        // multi(k, key1, key2, ...)
    SORTEDMULTI,  // sortedmulti(k, key1, key2, ...)
};

/**
 * A parsed output descriptor for wallet management.
 *
 * Wraps the script-level descriptor::Descriptor with wallet-specific
 * metadata such as import timestamps, active status, and derivation tracking.
 */
struct WalletDescriptor {
    WalletDescriptorType type;
    std::string raw;           // Original descriptor string (with checksum)
    std::string checksum;      // Descriptor checksum

    // For key-based descriptors
    std::vector<std::string> keys;  // Key expressions (ixpub, ixprv, hex pubkey)
    int threshold{1};               // For multi descriptors

    // Derivation range
    bool has_range{false};
    int32_t range_start{0};
    int32_t range_end{1000};

    // Wallet metadata
    int64_t creation_time{0};   // Import timestamp
    bool active{false};         // Whether this is an active descriptor
    bool internal{false};       // Whether this is for internal (change) use
    int32_t next_index{0};      // Next unused derivation index

    /**
     * Parse a descriptor string into a WalletDescriptor.
     *
     * Supports all descriptor types: pk(), pkh(), multi(), sortedmulti(),
     * addr(), raw(). Validates checksum if present.
     *
     * @param desc  Descriptor string (with optional #checksum)
     * @param error Output: error message if parsing fails
     * @return Parsed descriptor, or nullopt on error
     */
    static std::optional<WalletDescriptor> Parse(const std::string& desc, std::string& error);

    /**
     * Compute BIP-380 checksum for a descriptor string.
     *
     * Uses the polymod-based checksum from the script descriptor module.
     *
     * @param desc Descriptor string (without checksum)
     * @return 8-character checksum, or empty string on error
     */
    static std::string ComputeChecksum(const std::string& desc);

    /**
     * Derive addresses from this descriptor.
     *
     * For ranged descriptors, derives addresses in [start, end).
     * For non-ranged descriptors, returns a single address.
     *
     * @param start Start index (inclusive)
     * @param end   End index (exclusive)
     * @return Vector of derived address strings
     */
    std::vector<std::string> DeriveAddresses(int32_t start, int32_t end) const;

    /**
     * Get the output script for a specific derivation index.
     *
     * @param index Derivation index (for ranged descriptors)
     * @return Script bytes, or empty on error
     */
    std::vector<uint8_t> GetScript(int32_t index) const;

    /**
     * Check if this descriptor has private key material.
     */
    bool IsSolvable() const;

    /**
     * Get string representation with optional checksum.
     *
     * @param with_checksum If true, append #checksum
     * @return Descriptor string
     */
    std::string ToString(bool with_checksum = true) const;

private:
    // Cached parsed descriptor from the script layer
    mutable std::shared_ptr<descriptor::Descriptor> m_parsed;

    // Ensure parsed descriptor is available
    bool EnsureParsed() const;
};

/**
 * Descriptor ScriptPubKey Manager.
 *
 * Manages a set of output descriptors and their derived scripts for the
 * wallet. This enables descriptor-based wallet functionality alongside
 * the existing HD key management.
 *
 * Key features:
 * - Import descriptors with timestamps
 * - Track derived scripts for IsMine detection
 * - Generate new addresses from ranged descriptors
 * - Persist descriptors to the wallet database
 *
 * Thread Safety: All public methods are thread-safe.
 */
class DescriptorScriptPubKeyMan {
public:
    explicit DescriptorScriptPubKeyMan(const std::string& datadir);
    ~DescriptorScriptPubKeyMan() = default;

    // Non-copyable
    DescriptorScriptPubKeyMan(const DescriptorScriptPubKeyMan&) = delete;
    DescriptorScriptPubKeyMan& operator=(const DescriptorScriptPubKeyMan&) = delete;

    /**
     * Import a descriptor into the manager.
     *
     * Parses the descriptor, validates it, pre-derives scripts for the
     * initial range, and persists to the wallet database.
     *
     * @param desc      Parsed WalletDescriptor to import
     * @param timestamp Import timestamp (seconds since epoch)
     * @param error     Output: error message on failure
     * @return true on success
     */
    bool ImportDescriptor(const WalletDescriptor& desc, int64_t timestamp, std::string& error);

    /**
     * List all imported descriptors.
     *
     * @param include_private If true, include private key material
     * @return Vector of descriptors
     */
    std::vector<WalletDescriptor> ListDescriptors(bool include_private = false) const;

    /**
     * Check if a script matches any imported descriptor.
     *
     * @param script Script bytes to check
     * @return true if the script was derived from an imported descriptor
     */
    bool IsMine(const std::vector<uint8_t>& script) const;

    /**
     * Get the descriptor that produced a given script.
     *
     * @param script Script bytes to look up
     * @return The matching descriptor, or nullopt if not found
     */
    std::optional<WalletDescriptor> GetDescriptorForScript(const std::vector<uint8_t>& script) const;

    /**
     * Get a new address from a descriptor.
     *
     * Increments the next_index for the descriptor and returns the
     * derived address.
     *
     * @param descriptor_index Index of the descriptor to use (0-based)
     * @return New address string, or empty on error
     */
    std::string GetNewAddress(int descriptor_index = 0);

    /**
     * Get the number of imported descriptors.
     */
    size_t GetDescriptorCount() const;

    /**
     * Load descriptors from wallet database.
     *
     * Called during wallet initialization to restore descriptor state.
     *
     * @param db Wallet database to read from
     * @return Number of descriptors loaded
     */
    size_t LoadFromDatabase(WalletDB& db);

private:
    mutable std::mutex m_mutex;
    std::string m_datadir;

    // Imported descriptors (ordered by import time)
    std::vector<WalletDescriptor> m_descriptors;

    // Script -> descriptor index mapping for IsMine lookups
    std::map<std::vector<uint8_t>, int> m_script_to_descriptor;

    // Pre-derive scripts for a descriptor and populate the lookup map
    void PopulateScriptMap(int descriptor_index);
};

} // namespace wallet

#endif // INTCOIN_WALLET_DESCRIPTOR_H
