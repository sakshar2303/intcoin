// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SCRIPT_DESCRIPTOR_H
#define INTCOIN_SCRIPT_DESCRIPTOR_H

/**
 * BIP-380 Output Script Descriptors
 *
 * Descriptors are a language for describing collections of output scripts.
 * They provide a human-readable and compact way to express complex scripts.
 *
 * Supported descriptor types:
 * - pk(KEY)          - Pay to public key
 * - pkh(KEY)         - Pay to public key hash
 * - sh(SCRIPT)       - Pay to script hash (P2SH)
 * - multi(k,KEY,...) - k-of-n multisig (note: not spendable in INTcoin)
 * - sortedmulti(k,KEY,...) - Sorted k-of-n multisig
 * - combo(KEY)       - All scripts for a key (P2PK, P2PKH)
 * - raw(HEX)         - Raw script
 * - addr(ADDR)       - Address-based descriptor
 *
 * KEY expressions:
 * - Hex public key: 5184 hex chars (2592 bytes for Dilithium5)
 * - Extended public key: ixpub1...
 * - Extended private key: ixprv1... (neutered to public)
 * - With origin: [fingerprint/path]KEY
 * - With derivation: KEY/path
 * - Ranged: KEY/STAR or KEY/STAR' (where STAR represents the asterisk wildcard)
 *
 * Checksum:
 * - BIP-380 8-character checksum appended with '#'
 * - Example: pkh(ixpub1...)#checksum8
 *
 * IMPORTANT: INTcoin uses Dilithium5 signatures. OP_CHECKMULTISIG is not
 * supported for spending. Multi-party signing requires threshold signature
 * schemes or PST (Partially Signed Transaction) workflows.
 */

#include <script/script.h>
#include <wallet/wallet.h>
#include <wallet/hdchain.h>

#include <cstdint>
#include <iomanip>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace descriptor {

/**
 * Descriptor types.
 */
enum class DescriptorType {
    PK,           // pk() - Pay to public key
    PKH,          // pkh() - Pay to public key hash
    SH,           // sh() - Pay to script hash
    MULTI,        // multi() - Multisig
    SORTEDMULTI,  // sortedmulti() - Sorted multisig
    COMBO,        // combo() - All scripts for a key
    RAW,          // raw() - Raw hex script
    ADDR,         // addr() - Address
};

/**
 * Convert descriptor type to string.
 */
std::string DescriptorTypeToString(DescriptorType type);

/**
 * Parse descriptor type from string.
 */
std::optional<DescriptorType> DescriptorTypeFromString(const std::string& str);

/**
 * Key origin information.
 *
 * Contains the master key fingerprint and derivation path used to derive
 * a key. This is used for hardware wallet coordination and PST.
 */
struct KeyOrigin {
    std::array<uint8_t, 4> fingerprint{};
    wallet::HDPath path;

    /**
     * Parse origin from string.
     * Format: "fingerprint/path" e.g., "01234567/44'/2210'/0'/0/0"
     * Can also be bracketed: "[fingerprint/path]"
     */
    static std::optional<KeyOrigin> Parse(const std::string& str);

    /**
     * Convert to string.
     */
    std::string ToString() const;

    /**
     * Check if this key origin is valid (has non-zero fingerprint).
     */
    bool IsValid() const {
        return fingerprint != std::array<uint8_t, 4>{};
    }
};

/**
 * Abstract base class for public key providers.
 *
 * A PubKeyProvider can provide a public key, optionally at a given position
 * for ranged descriptors.
 */
class PubKeyProvider {
public:
    virtual ~PubKeyProvider() = default;

    /**
     * Get the public key, optionally at a position for ranged descriptors.
     *
     * @param pos Position for ranged descriptors (ignored for non-ranged)
     * @return The public key, or nullopt if unavailable
     */
    virtual std::optional<wallet::CPubKey> GetPubKey(uint32_t pos = 0) const = 0;

    /**
     * Get string representation.
     *
     * @param normalized If true, return canonical form (sorted keys, etc.)
     */
    virtual std::string ToString(bool normalized = false) const = 0;

    /**
     * Check if this is a ranged key (has wildcard derivation).
     */
    virtual bool IsRange() const = 0;

    /**
     * Get the size of the public key in bytes.
     */
    virtual size_t GetSize() const = 0;

    /**
     * Get the key origin, if any.
     */
    virtual std::optional<KeyOrigin> GetOrigin() const { return m_origin; }

    /**
     * Set the key origin.
     */
    virtual void SetOrigin(std::optional<KeyOrigin> origin) { m_origin = std::move(origin); }

protected:
    std::optional<KeyOrigin> m_origin;
};

/**
 * Literal public key provider.
 *
 * Provides a fixed public key directly embedded in the descriptor.
 */
class LiteralKeyProvider : public PubKeyProvider {
public:
    explicit LiteralKeyProvider(const wallet::CPubKey& pk);

    std::optional<wallet::CPubKey> GetPubKey(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    size_t GetSize() const override;

private:
    wallet::CPubKey m_pubkey;
};

/**
 * Extended key provider.
 *
 * Provides keys derived from an extended public or private key.
 */
class ExtKeyProvider : public PubKeyProvider {
public:
    ExtKeyProvider(const wallet::CExtPubKey& xpub,
                   const wallet::HDPath& derivePath = wallet::HDPath(),
                   bool isWildcard = false);

    std::optional<wallet::CPubKey> GetPubKey(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    size_t GetSize() const override;

    /**
     * Get the extended public key.
     */
    const wallet::CExtPubKey& GetExtPubKey() const { return m_extPubKey; }

    /**
     * Get the derivation path after the extended key.
     */
    const wallet::HDPath& GetDerivationPath() const { return m_derivationPath; }

    /**
     * Check if this has wildcard derivation.
     */
    bool IsWildcard() const { return m_isWildcard; }

private:
    wallet::CExtPubKey m_extPubKey;
    wallet::HDPath m_derivationPath;
    bool m_isWildcard;
};

/**
 * Abstract base class for descriptors.
 */
class Descriptor {
public:
    virtual ~Descriptor() = default;

    /**
     * Get the output script for this descriptor.
     *
     * @param pos Position for ranged descriptors (ignored for non-ranged)
     * @return The script, or nullopt if generation fails
     */
    virtual std::optional<CScript> GetScript(uint32_t pos = 0) const = 0;

    /**
     * Get string representation of the descriptor.
     *
     * @param normalized If true, return canonical form
     */
    virtual std::string ToString(bool normalized = false) const = 0;

    /**
     * Check if this is a ranged descriptor.
     */
    virtual bool IsRange() const = 0;

    /**
     * Check if this descriptor is solvable (we can create signatures).
     */
    virtual bool IsSolvable() const = 0;

    /**
     * Get the descriptor type.
     */
    virtual DescriptorType GetType() const = 0;

    /**
     * Get the number of signers required (for multisig, this is the total keys).
     */
    virtual size_t GetSignerCount() const = 0;
};

/**
 * pk(KEY) descriptor.
 */
class PKDescriptor : public Descriptor {
public:
    explicit PKDescriptor(std::unique_ptr<PubKeyProvider> keyProv);

    std::optional<CScript> GetScript(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    bool IsSolvable() const override;
    DescriptorType GetType() const override;
    size_t GetSignerCount() const override;

private:
    std::unique_ptr<PubKeyProvider> m_keyProvider;
};

/**
 * pkh(KEY) descriptor.
 */
class PKHDescriptor : public Descriptor {
public:
    explicit PKHDescriptor(std::unique_ptr<PubKeyProvider> keyProv);

    std::optional<CScript> GetScript(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    bool IsSolvable() const override;
    DescriptorType GetType() const override;
    size_t GetSignerCount() const override;

private:
    std::unique_ptr<PubKeyProvider> m_keyProvider;
};

/**
 * sh(SCRIPT) descriptor.
 */
class SHDescriptor : public Descriptor {
public:
    explicit SHDescriptor(std::unique_ptr<Descriptor> innerDesc);

    std::optional<CScript> GetScript(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    bool IsSolvable() const override;
    DescriptorType GetType() const override;
    size_t GetSignerCount() const override;

    /**
     * Get the inner descriptor.
     */
    const Descriptor* GetInnerDescriptor() const;

private:
    std::unique_ptr<Descriptor> m_inner;
};

/**
 * multi(k,KEY,...) and sortedmulti(k,KEY,...) descriptors.
 *
 * NOTE: INTcoin does not support OP_CHECKMULTISIG for spending.
 * These descriptors are included for compatibility and generate valid
 * scripts, but the scripts cannot be spent. Use PST workflows for
 * multi-party signing instead.
 */
class MultisigDescriptor : public Descriptor {
public:
    MultisigDescriptor(size_t threshold,
                       std::vector<std::unique_ptr<PubKeyProvider>> keyProvs,
                       bool sorted);

    std::optional<CScript> GetScript(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    bool IsSolvable() const override;
    DescriptorType GetType() const override;
    size_t GetSignerCount() const override;

    /**
     * Get the threshold (k in k-of-n).
     */
    size_t GetThreshold() const;

private:
    size_t m_threshold;
    std::vector<std::unique_ptr<PubKeyProvider>> m_keyProviders;
    bool m_sorted;
};

/**
 * raw(HEX) descriptor.
 */
class RawDescriptor : public Descriptor {
public:
    explicit RawDescriptor(const CScript& script);

    std::optional<CScript> GetScript(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    bool IsSolvable() const override;
    DescriptorType GetType() const override;
    size_t GetSignerCount() const override;

private:
    CScript m_script;
};

/**
 * addr(ADDR) descriptor.
 */
class AddrDescriptor : public Descriptor {
public:
    explicit AddrDescriptor(const std::string& address);

    std::optional<CScript> GetScript(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    bool IsSolvable() const override;
    DescriptorType GetType() const override;
    size_t GetSignerCount() const override;

private:
    std::string m_address;
};

/**
 * combo(KEY) descriptor.
 *
 * Represents all script types for a key: P2PK, P2PKH.
 * GetScript() returns P2PKH by default.
 */
class ComboDescriptor : public Descriptor {
public:
    explicit ComboDescriptor(std::unique_ptr<PubKeyProvider> keyProv);

    std::optional<CScript> GetScript(uint32_t pos = 0) const override;
    std::string ToString(bool normalized = false) const override;
    bool IsRange() const override;
    bool IsSolvable() const override;
    DescriptorType GetType() const override;
    size_t GetSignerCount() const override;

    /**
     * Get all scripts for this combo descriptor.
     *
     * @param pos Position for ranged descriptors
     * @return Vector of (type, script) pairs
     */
    std::vector<std::pair<DescriptorType, CScript>> GetAllScripts(uint32_t pos = 0) const;

private:
    std::unique_ptr<PubKeyProvider> m_keyProvider;
};

// ============================================================================
// Checksum functions
// ============================================================================

/**
 * BIP-380 polymod for checksum computation.
 */
uint64_t PolyMod(const std::vector<uint8_t>& c);

/**
 * Compute BIP-380 checksum for a descriptor.
 *
 * @param descriptor The descriptor string (without existing checksum)
 * @return 8-character checksum, or empty string on error
 */
std::string DescriptorChecksum(const std::string& descriptor);

/**
 * Verify the checksum of a descriptor.
 *
 * @param descriptor The descriptor string (with or without checksum)
 * @param error Output: error message if verification fails
 * @return true if valid (or no checksum present)
 */
bool VerifyChecksum(const std::string& descriptor, std::string& error);

/**
 * Strip checksum from a descriptor.
 */
std::string StripChecksum(const std::string& descriptor);

/**
 * Add checksum to a descriptor.
 *
 * @param descriptor The descriptor string (with or without existing checksum)
 * @return Descriptor with checksum, or empty string on error
 */
std::string AddChecksum(const std::string& descriptor);

// ============================================================================
// Parsing
// ============================================================================

/**
 * Parse a descriptor string.
 *
 * @param str The descriptor string (with optional checksum)
 * @param error Output: error message if parsing fails
 * @return Parsed descriptor, or nullopt on error
 */
std::optional<std::unique_ptr<Descriptor>> ParseDescriptor(const std::string& str,
                                                           std::string& error);

/**
 * Infer a descriptor from a script.
 *
 * Attempts to determine the appropriate descriptor type for a given script.
 * Note: This may not work for all scripts, and the resulting descriptor
 * may not be solvable without key information.
 *
 * @param script The script to analyze
 * @return Inferred descriptor, or nullopt if inference fails
 */
std::optional<std::unique_ptr<Descriptor>> InferDescriptor(const CScript& script);

// ============================================================================
// Caching
// ============================================================================

/**
 * Cache for descriptor-derived data.
 *
 * Stores computed scripts and public keys for ranged descriptors to avoid
 * repeated derivation.
 */
class DescriptorCache {
public:
    /**
     * Cache a script at a position.
     */
    void CacheScript(uint32_t pos, const CScript& script);

    /**
     * Get a cached script.
     */
    std::optional<CScript> GetCachedScript(uint32_t pos) const;

    /**
     * Cache a public key at a position.
     */
    void CachePubKey(uint32_t pos, const wallet::CPubKey& pk);

    /**
     * Get a cached public key.
     */
    std::optional<wallet::CPubKey> GetCachedPubKey(uint32_t pos) const;

    /**
     * Clear all cached data.
     */
    void Clear();

    /**
     * Get number of cached scripts.
     */
    size_t GetScriptCacheSize() const;

    /**
     * Get number of cached public keys.
     */
    size_t GetPubKeyCacheSize() const;

private:
    std::unordered_map<uint32_t, CScript> m_scriptCache;
    std::unordered_map<uint32_t, wallet::CPubKey> m_pubkeyCache;
};

} // namespace descriptor

#endif // INTCOIN_SCRIPT_DESCRIPTOR_H
