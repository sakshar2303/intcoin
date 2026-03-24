// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_ASMAP_H
#define INTCOIN_NET_ASMAP_H

#include <net/netaddress.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace net {

/**
 * ASMAP file format error types.
 */
enum class ASMapError {
    OK = 0,
    FILE_NOT_FOUND,
    FILE_TOO_LARGE,
    FILE_READ_ERROR,
    INVALID_FORMAT,
    TRIE_TOO_DEEP,
    EMPTY_FILE,
};

/**
 * Get string representation of ASMapError.
 */
std::string ASMapErrorToString(ASMapError error);

/**
 * ASMAP (Autonomous System Map) for AS-aware peer selection.
 *
 * The ASMAP is a compressed binary trie that maps IP addresses to their
 * Autonomous System (AS) numbers. This enables AS-aware peer selection
 * to improve resistance against eclipse attacks.
 *
 * File format (Bitcoin Core compatible):
 * - Binary trie encoding where each node is encoded as:
 *   - Bit 0 (value 0): Match 0, recurse left
 *   - Bit 1 (value 1): Match 1, recurse right
 *   - Bits 10 (value 2): End of path, followed by encoded AS number
 *
 * AS numbers are encoded as:
 * - 0: Special case, encoded as single 0 bit
 * - 1+: Encoded as length prefix (unary) followed by bits
 *
 * Usage:
 * @code
 * ASMap asmap;
 * auto error = asmap.LoadFromFile("/path/to/asmap.dat");
 * if (error != ASMapError::OK) {
 *     LogPrintf("Failed to load ASMAP: %s\n", ASMapErrorToString(error));
 * }
 *
 * CNetAddr addr;
 * addr.SetFromString("8.8.8.8");
 * uint32_t asn = asmap.GetMappedAS(addr);  // Returns Google's AS (15169)
 * @endcode
 *
 * Thread Safety: All public methods are thread-safe after LoadFromFile().
 */
class ASMap {
public:
    ASMap() = default;
    ~ASMap() = default;

    // Non-copyable but movable
    ASMap(const ASMap&) = delete;
    ASMap& operator=(const ASMap&) = delete;
    ASMap(ASMap&&) = default;
    ASMap& operator=(ASMap&&) = default;

    /**
     * Load ASMAP from a binary file.
     *
     * @param path Path to the ASMAP file
     * @return ASMapError::OK on success, error code otherwise
     */
    ASMapError LoadFromFile(const std::filesystem::path& path);

    /**
     * Load ASMAP from raw bytes.
     *
     * @param data Raw ASMAP data (bit-packed)
     * @return ASMapError::OK on success, error code otherwise
     */
    ASMapError LoadFromBytes(std::vector<bool> data);

    /**
     * Get the AS number for an IP address.
     *
     * @param addr Network address to look up
     * @return AS number (0 if not found or ASMAP not loaded)
     */
    uint32_t GetMappedAS(const CNetAddr& addr) const;

    /**
     * Check if ASMAP is loaded and valid.
     */
    bool IsValid() const { return !m_asmap.empty(); }

    /**
     * Get the size of the loaded ASMAP in bits.
     */
    size_t GetSize() const { return m_asmap.size(); }

    /**
     * Clear the loaded ASMAP.
     */
    void Clear() { m_asmap.clear(); }

    /**
     * Get raw ASMAP data (for testing/serialization).
     */
    const std::vector<bool>& GetData() const { return m_asmap; }

    /**
     * Static helper: Interpret an IP address against an ASMAP trie.
     *
     * This is the core trie traversal algorithm. It walks the trie
     * bit-by-bit, matching against the IP address bits.
     *
     * @param asmap The ASMAP trie (bit vector)
     * @param ip The IP address as a bit vector (MSB first)
     * @return AS number (0 if not found or invalid)
     */
    static uint32_t Interpret(const std::vector<bool>& asmap,
                              const std::vector<bool>& ip);

    /**
     * Decode an AS number from the ASMAP at the given bit position.
     *
     * @param asmap The ASMAP data
     * @param pos Starting bit position (updated to end position)
     * @return Decoded AS number (0 if invalid)
     */
    static uint32_t DecodeASN(const std::vector<bool>& asmap, size_t& pos);

    /**
     * Sanity check an ASMAP for validity.
     *
     * Checks that the trie is well-formed:
     * - No dangling references
     * - No infinite loops
     * - Valid instruction encoding
     *
     * @param asmap The ASMAP to check
     * @param bits IP address bits to validate against
     * @return true if valid
     */
    static bool SanityCheckASMap(const std::vector<bool>& asmap, int bits);

    /**
     * Convert CNetAddr to bit vector for trie lookup.
     * IPv4: 32 bits, IPv6: 128 bits
     *
     * Made public so AddrMan can use it directly with Interpret().
     */
    static std::vector<bool> AddressToBits(const CNetAddr& addr);

private:
    // Maximum file size (10 MB)
    static constexpr size_t MAX_FILE_SIZE = 10 * 1024 * 1024;

    // Maximum trie depth (128 for IPv6 + some margin)
    static constexpr int MAX_TRIE_DEPTH = 256;

    // The ASMAP trie data (bit-packed)
    std::vector<bool> m_asmap;
};

/**
 * Global ASMAP instance (set via configuration).
 */
ASMap& GetASMap();

/**
 * Load global ASMAP from configuration.
 *
 * @param path Path to ASMAP file
 * @param error Output error message if failed
 * @return true on success
 */
bool LoadASMap(const std::filesystem::path& path, std::string& error);

/**
 * Check if global ASMAP is loaded.
 */
bool HaveASMap();

/**
 * Get AS number for address using global ASMAP.
 *
 * @param addr Address to look up
 * @return AS number (0 if no ASMAP loaded or not found)
 */
uint32_t GetMappedAS(const CNetAddr& addr);

} // namespace net

#endif // INTCOIN_NET_ASMAP_H
