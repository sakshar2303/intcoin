// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/p2p_features.h>

#include <crypto/crypto.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <numeric>

namespace net {

// ============================================================================
// Base32 Encoding/Decoding (RFC 4648)
// ============================================================================

static const char BASE32_ALPHABET[] = "abcdefghijklmnopqrstuvwxyz234567";

static const int8_t BASE32_DECODE_TABLE[256] = {
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, 26, 27, 28, 29, 30, 31, -1, -1, -1, -1, -1, -1, -1, -1,  // 2-7
    -1,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,  // A-O
    15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, -1,  // P-Z
    -1,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,  // a-o
    15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, -1,  // p-z
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
};

std::string Base32Encode(const uint8_t* data, size_t len) {
    std::string result;
    result.reserve((len * 8 + 4) / 5);

    uint64_t buffer = 0;
    int bits = 0;

    for (size_t i = 0; i < len; ++i) {
        buffer = (buffer << 8) | data[i];
        bits += 8;

        while (bits >= 5) {
            bits -= 5;
            result.push_back(BASE32_ALPHABET[(buffer >> bits) & 0x1F]);
        }
    }

    // Handle remaining bits
    if (bits > 0) {
        result.push_back(BASE32_ALPHABET[(buffer << (5 - bits)) & 0x1F]);
    }

    return result;
}

size_t Base32Decode(const std::string& str, uint8_t* out, size_t maxLen) {
    uint64_t buffer = 0;
    int bits = 0;
    size_t outIdx = 0;

    for (char c : str) {
        if (c == '=' || c == ' ' || c == '\n' || c == '\r') {
            continue;  // Skip padding and whitespace
        }

        int8_t val = BASE32_DECODE_TABLE[static_cast<uint8_t>(c)];
        if (val < 0) {
            return 0;  // Invalid character
        }

        buffer = (buffer << 5) | val;
        bits += 5;

        if (bits >= 8) {
            bits -= 8;
            if (outIdx >= maxLen) {
                return 0;  // Output buffer too small
            }
            out[outIdx++] = static_cast<uint8_t>((buffer >> bits) & 0xFF);
        }
    }

    return outIdx;
}

// ============================================================================
// Tor v3 Address Parsing
// ============================================================================

// Tor v3 onion address format:
// - 32 bytes pubkey
// - 2 bytes checksum (SHA3-256 of ".onion checksum" || pubkey || version)
// - 1 byte version (0x03)
// Total: 35 bytes, base32 encoded to 56 characters

bool ParseTorV3Address(const std::string& addr, std::array<uint8_t, 32>& pubkey) {
    if (addr.size() != TOR_V3_ADDR_LENGTH) {
        return false;
    }

    // Decode base32
    uint8_t decoded[35];
    size_t decodedLen = Base32Decode(addr, decoded, sizeof(decoded));
    if (decodedLen != 35) {
        return false;
    }

    // Check version byte
    if (decoded[34] != 0x03) {
        return false;
    }

    // Extract pubkey
    std::memcpy(pubkey.data(), decoded, 32);

    // Verify checksum
    // checksum = SHA3-256(".onion checksum" || pubkey || version)[0:2]
    std::vector<uint8_t> checksumInput;
    const char* prefix = ".onion checksum";
    checksumInput.insert(checksumInput.end(), prefix, prefix + 15);
    checksumInput.insert(checksumInput.end(), decoded, decoded + 32);
    checksumInput.push_back(0x03);

    crypto::HashBytes hashResult = crypto::Hash256(crypto::ByteSpan{checksumInput.data(), checksumInput.size()});

    if (decoded[32] != hashResult[0] || decoded[33] != hashResult[1]) {
        return false;  // Checksum mismatch
    }

    return true;
}

std::string EncodeTorV3Address(const std::array<uint8_t, 32>& pubkey) {
    // Build: pubkey || checksum || version
    uint8_t data[35];
    std::memcpy(data, pubkey.data(), 32);

    // Compute checksum
    std::vector<uint8_t> checksumInput;
    const char* prefix = ".onion checksum";
    checksumInput.insert(checksumInput.end(), prefix, prefix + 15);
    checksumInput.insert(checksumInput.end(), pubkey.begin(), pubkey.end());
    checksumInput.push_back(0x03);

    crypto::HashBytes hashResult = crypto::Hash256(crypto::ByteSpan{checksumInput.data(), checksumInput.size()});

    data[32] = hashResult[0];
    data[33] = hashResult[1];
    data[34] = 0x03;

    return Base32Encode(data, 35);
}

// ============================================================================
// I2P Address Parsing
// ============================================================================

// I2P b32 address format:
// - 32 bytes hash of destination
// - base32 encoded to 52 characters
// - suffix: .b32.i2p

bool ParseI2PAddress(const std::string& addr, std::array<uint8_t, 32>& hash) {
    if (addr.size() != I2P_ADDR_LENGTH) {
        return false;
    }

    // Decode base32
    uint8_t decoded[32];
    size_t decodedLen = Base32Decode(addr, decoded, sizeof(decoded));
    if (decodedLen != 32) {
        return false;
    }

    std::memcpy(hash.data(), decoded, 32);
    return true;
}

std::string EncodeI2PAddress(const std::array<uint8_t, 32>& hash) {
    return Base32Encode(hash.data(), 32);
}

// ============================================================================
// Peer Eviction Policy
// ============================================================================

int SelectPeerForEviction(std::vector<EvictionCandidate>& candidates) {
    if (candidates.empty()) {
        return -1;
    }

    // Remove protected peers
    candidates.erase(
        std::remove_if(candidates.begin(), candidates.end(),
                       [](const EvictionCandidate& c) { return c.isProtected; }),
        candidates.end());

    if (candidates.empty()) {
        return -1;
    }

    // Protection strategy:
    // 1. Protect 4 peers with lowest ping latency
    // 2. Protect 4 peers that most recently sent blocks
    // 3. Protect 4 peers that most recently sent transactions
    // 4. Protect 8 peers connected longest
    // 5. Protect peers for network diversity (1 per network type)

    // Sort by ping latency, protect best 4
    std::sort(candidates.begin(), candidates.end(),
              [](const EvictionCandidate& a, const EvictionCandidate& b) {
                  return a.pingLatency < b.pingLatency;
              });
    size_t protectCount = std::min<size_t>(4, candidates.size());
    candidates.erase(candidates.begin(), candidates.begin() + protectCount);

    if (candidates.empty()) return -1;

    // Sort by last recv time (most recent first), protect best 4
    std::sort(candidates.begin(), candidates.end(),
              [](const EvictionCandidate& a, const EvictionCandidate& b) {
                  return a.lastRecvTime > b.lastRecvTime;
              });
    protectCount = std::min<size_t>(4, candidates.size());
    candidates.erase(candidates.begin(), candidates.begin() + protectCount);

    if (candidates.empty()) return -1;

    // Sort by connection time (longest first), protect best 8
    std::sort(candidates.begin(), candidates.end(),
              [](const EvictionCandidate& a, const EvictionCandidate& b) {
                  return a.connectedTime < b.connectedTime;  // Older = lower timestamp
              });
    protectCount = std::min<size_t>(8, candidates.size());
    candidates.erase(candidates.begin(), candidates.begin() + protectCount);

    if (candidates.empty()) return -1;

    // Protect one peer per network type for diversity
    std::set<Network> protectedNetworks;
    candidates.erase(
        std::remove_if(candidates.begin(), candidates.end(),
                       [&protectedNetworks](const EvictionCandidate& c) {
                           if (protectedNetworks.count(c.netGroup) == 0) {
                               protectedNetworks.insert(c.netGroup);
                               return true;  // Protect this one
                           }
                           return false;
                       }),
        candidates.end());

    if (candidates.empty()) return -1;

    // Find the network group with most connections
    std::map<Network, std::vector<size_t>> byNetwork;
    for (size_t i = 0; i < candidates.size(); ++i) {
        byNetwork[candidates[i].netGroup].push_back(i);
    }

    // Find largest group
    size_t maxCount = 0;
    Network largestGroup = Network::IPV4;
    for (const auto& [net, indices] : byNetwork) {
        if (indices.size() > maxCount) {
            maxCount = indices.size();
            largestGroup = net;
        }
    }

    // Within the largest group, evict the one with lowest score
    const auto& groupIndices = byNetwork[largestGroup];
    size_t evictIdx = groupIndices[0];
    int lowestScore = candidates[evictIdx].score;

    for (size_t idx : groupIndices) {
        if (candidates[idx].score < lowestScore) {
            lowestScore = candidates[idx].score;
            evictIdx = idx;
        }
    }

    return static_cast<int>(candidates[evictIdx].peerId);
}

} // namespace net
