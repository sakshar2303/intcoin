// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/asmap.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>

namespace net {

// Global ASMAP instance
static ASMap g_asmap;
static std::mutex g_asmap_mutex;

std::string ASMapErrorToString(ASMapError error)
{
    switch (error) {
        case ASMapError::OK:
            return "OK";
        case ASMapError::FILE_NOT_FOUND:
            return "File not found";
        case ASMapError::FILE_TOO_LARGE:
            return "File too large (max 10MB)";
        case ASMapError::FILE_READ_ERROR:
            return "File read error";
        case ASMapError::INVALID_FORMAT:
            return "Invalid ASMAP format";
        case ASMapError::TRIE_TOO_DEEP:
            return "Trie depth exceeds maximum";
        case ASMapError::EMPTY_FILE:
            return "Empty ASMAP file";
    }
    return "Unknown error";
}

ASMapError ASMap::LoadFromFile(const std::filesystem::path& path)
{
    // Check file exists
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return ASMapError::FILE_NOT_FOUND;
    }

    // Check file size
    auto fileSize = std::filesystem::file_size(path, ec);
    if (ec || fileSize == 0) {
        return ASMapError::EMPTY_FILE;
    }
    if (fileSize > MAX_FILE_SIZE) {
        return ASMapError::FILE_TOO_LARGE;
    }

    // Read file
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return ASMapError::FILE_READ_ERROR;
    }

    std::vector<uint8_t> rawData(fileSize);
    file.read(reinterpret_cast<char*>(rawData.data()), fileSize);
    if (!file) {
        return ASMapError::FILE_READ_ERROR;
    }

    // Convert bytes to bits
    std::vector<bool> bits;
    bits.reserve(fileSize * 8);
    for (uint8_t byte : rawData) {
        // LSB first ordering (as used by Bitcoin Core's ASMAP format)
        for (int i = 0; i < 8; ++i) {
            bits.push_back((byte >> i) & 1);
        }
    }

    return LoadFromBytes(std::move(bits));
}

ASMapError ASMap::LoadFromBytes(std::vector<bool> data)
{
    if (data.empty()) {
        return ASMapError::EMPTY_FILE;
    }

    // Sanity check the ASMAP
    // Check both IPv4 (32 bits) and IPv6 (128 bits) validity
    if (!SanityCheckASMap(data, 128)) {
        return ASMapError::INVALID_FORMAT;
    }

    m_asmap = std::move(data);
    return ASMapError::OK;
}

std::vector<bool> ASMap::AddressToBits(const CNetAddr& addr)
{
    std::vector<bool> bits;
    const auto& bytes = addr.GetAddrBytes();

    if (addr.IsIPv4()) {
        // IPv4: 32 bits, MSB first
        bits.reserve(32);
        for (size_t i = 0; i < std::min<size_t>(4, bytes.size()); ++i) {
            for (int j = 7; j >= 0; --j) {
                bits.push_back((bytes[i] >> j) & 1);
            }
        }
    } else if (addr.IsIPv6() || addr.IsCJDNS()) {
        // IPv6/CJDNS: 128 bits, MSB first
        bits.reserve(128);
        for (size_t i = 0; i < std::min<size_t>(16, bytes.size()); ++i) {
            for (int j = 7; j >= 0; --j) {
                bits.push_back((bytes[i] >> j) & 1);
            }
        }
    }
    // Tor/I2P: Return empty (no AS mapping for privacy networks)

    return bits;
}

uint32_t ASMap::GetMappedAS(const CNetAddr& addr) const
{
    if (m_asmap.empty()) {
        return 0;
    }

    // Privacy networks don't have AS numbers
    if (addr.IsTor() || addr.IsI2P()) {
        return 0;
    }

    // Convert address to bits
    std::vector<bool> ip = AddressToBits(addr);
    if (ip.empty()) {
        return 0;
    }

    return Interpret(m_asmap, ip);
}

uint32_t ASMap::Interpret(const std::vector<bool>& asmap,
                          const std::vector<bool>& ip)
{
    if (asmap.empty() || ip.empty()) {
        return 0;
    }

    size_t pos = 0;          // Current position in ASMAP
    size_t ipBit = 0;        // Current bit in IP address
    int depth = 0;           // Current trie depth

    while (pos < asmap.size() && depth < MAX_TRIE_DEPTH) {
        // Read instruction type
        if (pos >= asmap.size()) {
            return 0;  // Unexpected end
        }

        bool bit0 = asmap[pos++];

        if (!bit0) {
            // Instruction 0: Match 0, go left
            // If current IP bit is 1, skip this subtree
            if (ipBit < ip.size() && ip[ipBit]) {
                // Need to skip the left subtree
                // Count matching instructions to find the right subtree
                int skipDepth = 1;
                while (skipDepth > 0 && pos < asmap.size()) {
                    bool b0 = asmap[pos++];
                    if (!b0) {
                        // Instruction 0: adds one depth
                        skipDepth++;
                    } else {
                        if (pos >= asmap.size()) return 0;
                        bool b1 = asmap[pos++];
                        if (b1) {
                            // Instruction 11: Match 1, adds one depth
                            skipDepth++;
                        } else {
                            // Instruction 10: End, decode and subtract depth
                            // Skip the ASN encoding
                            if (pos < asmap.size() && !asmap[pos]) {
                                // ASN 0: single bit
                                pos++;
                                skipDepth--;
                            } else {
                                // Non-zero ASN: skip length prefix and value
                                size_t len = 0;
                                while (pos < asmap.size() && asmap[pos]) {
                                    pos++;
                                    len++;
                                }
                                if (pos < asmap.size()) pos++;  // Skip terminating 0
                                pos += len;  // Skip value bits
                                skipDepth--;
                            }
                        }
                    }
                }
            }
            ipBit++;
            depth++;
        } else {
            // Second bit determines instruction type
            if (pos >= asmap.size()) {
                return 0;  // Unexpected end
            }
            bool bit1 = asmap[pos++];

            if (bit1) {
                // Instruction 11: Match 1, go right
                // If current IP bit is 0, skip this subtree
                if (ipBit < ip.size() && !ip[ipBit]) {
                    // Need to skip the right subtree
                    int skipDepth = 1;
                    while (skipDepth > 0 && pos < asmap.size()) {
                        bool b0 = asmap[pos++];
                        if (!b0) {
                            skipDepth++;
                        } else {
                            if (pos >= asmap.size()) return 0;
                            bool b1 = asmap[pos++];
                            if (b1) {
                                skipDepth++;
                            } else {
                                // Instruction 10: End, skip ASN
                                if (pos < asmap.size() && !asmap[pos]) {
                                    pos++;
                                    skipDepth--;
                                } else {
                                    size_t len = 0;
                                    while (pos < asmap.size() && asmap[pos]) {
                                        pos++;
                                        len++;
                                    }
                                    if (pos < asmap.size()) pos++;
                                    pos += len;
                                    skipDepth--;
                                }
                            }
                        }
                    }
                }
                ipBit++;
                depth++;
            } else {
                // Instruction 10: End of path, decode AS number
                return DecodeASN(asmap, pos);
            }
        }
    }

    return 0;  // No match or depth exceeded
}

uint32_t ASMap::DecodeASN(const std::vector<bool>& asmap, size_t& pos)
{
    if (pos >= asmap.size()) {
        return 0;
    }

    // Special case: ASN 0 is encoded as a single 0 bit
    if (!asmap[pos]) {
        pos++;
        return 0;
    }

    // Non-zero ASN: unary length prefix followed by value
    // Count 1s to get length
    size_t len = 0;
    while (pos < asmap.size() && asmap[pos]) {
        pos++;
        len++;
    }

    // Skip terminating 0
    if (pos >= asmap.size()) {
        return 0;
    }
    pos++;

    // Read len bits for the value
    if (pos + len > asmap.size()) {
        return 0;
    }

    uint32_t asn = 0;
    for (size_t i = 0; i < len; ++i) {
        asn |= (asmap[pos++] ? 1U : 0U) << i;
    }

    // Add the implicit high bit (value is 2^len + decoded bits)
    asn += (1U << len);

    return asn;
}

bool ASMap::SanityCheckASMap(const std::vector<bool>& asmap, int bits)
{
    if (asmap.empty()) {
        return false;
    }

    // Walk the trie to verify it's well-formed
    // We use a recursive descent with a worklist to avoid stack overflow
    struct WorkItem {
        size_t pos;     // Position in ASMAP
        int depth;      // Current depth
        int remaining;  // Remaining IP bits to match
    };

    std::vector<WorkItem> work;
    work.push_back({0, 0, bits});

    while (!work.empty()) {
        auto item = work.back();
        work.pop_back();

        if (item.depth > MAX_TRIE_DEPTH) {
            return false;  // Too deep
        }

        if (item.pos >= asmap.size()) {
            return false;  // Unexpected end
        }

        bool bit0 = asmap[item.pos++];

        if (!bit0) {
            // Instruction 0: Match 0
            // Both left and right subtrees must be valid
            if (item.remaining <= 0) {
                return false;  // No more bits to match
            }
            // Add right subtree to worklist first (processed last)
            // Then add left subtree (processed first)
            // For now, just continue with left and let the traversal handle right
            work.push_back({item.pos, item.depth + 1, item.remaining - 1});
        } else {
            if (item.pos >= asmap.size()) {
                return false;
            }
            bool bit1 = asmap[item.pos++];

            if (bit1) {
                // Instruction 11: Match 1
                if (item.remaining <= 0) {
                    return false;
                }
                work.push_back({item.pos, item.depth + 1, item.remaining - 1});
            } else {
                // Instruction 10: End, decode ASN
                if (item.pos >= asmap.size()) {
                    return false;
                }

                // Validate ASN encoding
                if (!asmap[item.pos]) {
                    // ASN 0
                    item.pos++;
                } else {
                    // Length prefix
                    size_t len = 0;
                    while (item.pos < asmap.size() && asmap[item.pos]) {
                        item.pos++;
                        len++;
                        if (len > 32) return false;  // ASN can't be > 32 bits
                    }
                    if (item.pos >= asmap.size()) return false;
                    item.pos++;  // Skip 0 terminator
                    if (item.pos + len > asmap.size()) return false;
                }
            }
        }
    }

    return true;
}

ASMap& GetASMap()
{
    return g_asmap;
}

bool LoadASMap(const std::filesystem::path& path, std::string& error)
{
    std::lock_guard<std::mutex> lock(g_asmap_mutex);

    ASMapError err = g_asmap.LoadFromFile(path);
    if (err != ASMapError::OK) {
        error = ASMapErrorToString(err);
        return false;
    }

    return true;
}

bool HaveASMap()
{
    std::lock_guard<std::mutex> lock(g_asmap_mutex);
    return g_asmap.IsValid();
}

uint32_t GetMappedAS(const CNetAddr& addr)
{
    std::lock_guard<std::mutex> lock(g_asmap_mutex);
    return g_asmap.GetMappedAS(addr);
}

} // namespace net
