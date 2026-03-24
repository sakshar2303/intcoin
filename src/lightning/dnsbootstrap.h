// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_DNSBOOTSTRAP_H
#define INTCOIN_LIGHTNING_DNSBOOTSTRAP_H

#include <consensus/amount.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace lightning {

/**
 * BOLT #10: DNS Bootstrap and Assisted Node Location
 *
 * This module implements DNS-based discovery for Lightning nodes:
 * - DNS seed queries for node announcements
 * - SRV record lookups for node addresses
 * - Node alias resolution
 */

// ============================================================================
// DNS Record Types
// ============================================================================

/**
 * Lightning network type for DNS seeds.
 */
enum class LightningNetwork {
    MAINNET,
    TESTNET,
    SIGNET,
    REGTEST
};

/**
 * Address type from DNS records.
 */
enum class LNAddressType {
    IPV4,       // IPv4 address
    IPV6,       // IPv6 address
    TORV3,      // Tor v3 onion address
    I2P,        // I2P address
    DNS         // DNS hostname
};

/**
 * Lightning node address from DNS.
 */
struct LNNodeAddress {
    LNAddressType type;
    std::string address;
    uint16_t port{9735};

    std::string ToString() const {
        return address + ":" + std::to_string(port);
    }
};

/**
 * Lightning node record from DNS.
 */
struct LNNodeRecord {
    wallet::CPubKey node_id;
    std::string alias;
    std::vector<LNNodeAddress> addresses;
    uint32_t timestamp{0};
    uint64_t features{0};

    // Color (RGB)
    uint8_t color_r{0};
    uint8_t color_g{0};
    uint8_t color_b{0};
};

/**
 * Channel record from DNS.
 */
struct LNChannelRecord {
    uint64_t short_channel_id{0};
    wallet::CPubKey node1;
    wallet::CPubKey node2;
    CAmount capacity{0};
    uint32_t timestamp{0};
};

// ============================================================================
// DNS Seed Configuration
// ============================================================================

/**
 * DNS seed entry.
 */
struct LNDNSSeed {
    std::string hostname;
    LightningNetwork network;
    bool supports_bech32{true};  // Supports BOLT #10 bech32 encoding

    LNDNSSeed(const std::string& host, LightningNetwork net, bool bech32 = true)
        : hostname(host), network(net), supports_bech32(bech32) {}
};

/**
 * Get default DNS seeds for a network.
 */
std::vector<LNDNSSeed> GetDefaultLNDNSSeeds(LightningNetwork network);

// ============================================================================
// DNS Query Results
// ============================================================================

/**
 * Result of a DNS bootstrap query.
 */
struct DNSBootstrapResult {
    bool success{false};
    std::string error;

    std::vector<LNNodeRecord> nodes;
    std::vector<LNChannelRecord> channels;

    size_t queries_made{0};
    int64_t query_time_ms{0};
};

/**
 * Callback for async DNS queries.
 */
using DNSBootstrapCallback = std::function<void(const DNSBootstrapResult&)>;

// ============================================================================
// DNS Bootstrap Client
// ============================================================================

/**
 * DNS Bootstrap client for Lightning node discovery.
 *
 * Queries DNS seeds to discover Lightning nodes for initial
 * network graph population.
 */
class DNSBootstrap {
public:
    DNSBootstrap();
    ~DNSBootstrap();

    /**
     * Initialize with network type.
     */
    void Initialize(LightningNetwork network);

    /**
     * Add a custom DNS seed.
     */
    void AddSeed(const LNDNSSeed& seed);

    /**
     * Clear all DNS seeds.
     */
    void ClearSeeds();

    /**
     * Get configured seeds.
     */
    std::vector<LNDNSSeed> GetSeeds() const;

    // ========================================================================
    // Synchronous Queries
    // ========================================================================

    /**
     * Query all DNS seeds synchronously.
     *
     * @param max_nodes Maximum nodes to retrieve (0 = no limit)
     * @return Bootstrap result
     */
    DNSBootstrapResult QuerySeeds(size_t max_nodes = 0);

    /**
     * Query a specific seed.
     */
    DNSBootstrapResult QuerySeed(const LNDNSSeed& seed, size_t max_nodes = 0);

    /**
     * Lookup a node by public key (via DNS).
     *
     * Uses bech32-encoded pubkey as subdomain.
     */
    std::optional<LNNodeRecord> LookupNode(
        const wallet::CPubKey& node_id,
        const LNDNSSeed& seed);

    /**
     * Lookup a node by alias.
     */
    std::optional<LNNodeRecord> LookupNodeByAlias(
        const std::string& alias,
        const LNDNSSeed& seed);

    // ========================================================================
    // Asynchronous Queries
    // ========================================================================

    /**
     * Query all seeds asynchronously.
     */
    void QuerySeedsAsync(DNSBootstrapCallback callback, size_t max_nodes = 0);

    /**
     * Cancel pending async queries.
     */
    void CancelAsyncQueries();

    /**
     * Check if async query is in progress.
     */
    bool IsQueryInProgress() const { return m_query_in_progress; }

    // ========================================================================
    // SRV Records (RFC 2782)
    // ========================================================================

    /**
     * Query SRV records for a node.
     *
     * SRV record format: _lightning._tcp.<domain>
     */
    std::vector<LNNodeAddress> QuerySRV(const std::string& domain);

    /**
     * Query SRV with bech32 node ID.
     */
    std::vector<LNNodeAddress> QuerySRVByNodeId(
        const wallet::CPubKey& node_id,
        const LNDNSSeed& seed);

    // ========================================================================
    // BOLT #10 Encoding
    // ========================================================================

    /**
     * Encode node ID for DNS query (bech32).
     *
     * Format: ln<network><bech32_pubkey>
     */
    static std::string EncodeNodeIdForDNS(
        const wallet::CPubKey& node_id,
        LightningNetwork network);

    /**
     * Decode node ID from DNS record.
     */
    static std::optional<wallet::CPubKey> DecodeNodeIdFromDNS(
        const std::string& encoded);

    /**
     * Parse address from DNS TXT record.
     */
    static std::optional<LNNodeAddress> ParseAddressFromTXT(
        const std::string& txt_record);

    /**
     * Parse node features from DNS TXT record.
     */
    static uint64_t ParseFeaturesFromTXT(const std::string& txt_record);

private:
    LightningNetwork m_network{LightningNetwork::MAINNET};
    std::vector<LNDNSSeed> m_seeds;
    mutable std::mutex m_seeds_mutex;

    std::atomic<bool> m_query_in_progress{false};
    std::thread m_query_thread;

    // DNS resolution helpers
    std::vector<std::string> ResolveTXT(const std::string& hostname);
    std::vector<std::string> ResolveSRV(const std::string& hostname);
    std::vector<std::string> ResolveA(const std::string& hostname);
    std::vector<std::string> ResolveAAAA(const std::string& hostname);

    /**
     * Parse node record from DNS response.
     */
    std::optional<LNNodeRecord> ParseNodeRecord(
        const std::vector<std::string>& txt_records);
};

// ============================================================================
// Node Address Encoder
// ============================================================================

/**
 * Encode/decode node addresses per BOLT #7/10.
 */
class NodeAddressCodec {
public:
    /**
     * Encode address to wire format.
     */
    static std::vector<uint8_t> Encode(const LNNodeAddress& addr);

    /**
     * Decode address from wire format.
     */
    static std::optional<LNNodeAddress> Decode(
        const std::vector<uint8_t>& data,
        size_t& offset);

    /**
     * Encode multiple addresses.
     */
    static std::vector<uint8_t> EncodeMultiple(
        const std::vector<LNNodeAddress>& addresses);

    /**
     * Decode multiple addresses.
     */
    static std::vector<LNNodeAddress> DecodeMultiple(
        const std::vector<uint8_t>& data);

    /**
     * Address type byte per BOLT #7.
     */
    static uint8_t GetTypeByte(LNAddressType type) {
        switch (type) {
            case LNAddressType::IPV4: return 1;
            case LNAddressType::IPV6: return 2;
            case LNAddressType::TORV3: return 4;
            case LNAddressType::I2P: return 5;
            case LNAddressType::DNS: return 6;
        }
        return 0;
    }

    /**
     * Get address type from byte.
     */
    static std::optional<LNAddressType> GetTypeFromByte(uint8_t byte) {
        switch (byte) {
            case 1: return LNAddressType::IPV4;
            case 2: return LNAddressType::IPV6;
            case 4: return LNAddressType::TORV3;
            case 5: return LNAddressType::I2P;
            case 6: return LNAddressType::DNS;
        }
        return std::nullopt;
    }
};

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Get network prefix for DNS encoding.
 */
std::string GetNetworkPrefix(LightningNetwork network);

/**
 * Parse network from prefix.
 */
std::optional<LightningNetwork> ParseNetworkPrefix(const std::string& prefix);

/**
 * Validate Tor v3 address format.
 */
bool IsValidTorV3Address(const std::string& address);

/**
 * Validate I2P address format.
 */
bool IsValidI2PAddress(const std::string& address);

} // namespace lightning

#endif // INTCOIN_LIGHTNING_DNSBOOTSTRAP_H
