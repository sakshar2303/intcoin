// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/dnsbootstrap.h>
#include <crypto/crypto.h>
#include <crypto/interface/hash.h>

#include <ctime>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <regex>

// Platform-specific DNS includes
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windns.h>
#pragma comment(lib, "Dnsapi.lib")
#pragma comment(lib, "Ws2_32.lib")
#else
#include <arpa/inet.h>
#include <arpa/nameser.h>
#include <netdb.h>
#include <netinet/in.h>
#include <resolv.h>
#include <sys/socket.h>
#endif

namespace lightning {

// ============================================================================
// Default DNS Seeds
// ============================================================================

std::vector<LNDNSSeed> GetDefaultLNDNSSeeds(LightningNetwork network) {
    std::vector<LNDNSSeed> seeds;

    switch (network) {
        case LightningNetwork::MAINNET:
            seeds.emplace_back("ln-nodes.international-coin.org", network);
            seeds.emplace_back("lightning1.international-coin.org", network);
            seeds.emplace_back("lightning2.international-coin.org", network);
            break;

        case LightningNetwork::TESTNET:
            seeds.emplace_back("ln-test1.international-coin.org", network);
            seeds.emplace_back("ln-test2.international-coin.org", network);
            break;

        case LightningNetwork::SIGNET:
            seeds.emplace_back("ln-signet1.international-coin.org", network);
            seeds.emplace_back("ln-signet2.international-coin.org", network);
            seeds.emplace_back("ln-signet3.international-coin.org", network);
            break;

        case LightningNetwork::REGTEST:
            // No DNS seeds for regtest
            break;
    }

    return seeds;
}

// ============================================================================
// Utility Functions
// ============================================================================

std::string GetNetworkPrefix(LightningNetwork network) {
    switch (network) {
        case LightningNetwork::MAINNET: return "ln";
        case LightningNetwork::TESTNET: return "lntest";
        case LightningNetwork::SIGNET: return "lnsig";
        case LightningNetwork::REGTEST: return "lnreg";
    }
    return "ln";
}

std::optional<LightningNetwork> ParseNetworkPrefix(const std::string& prefix) {
    if (prefix == "ln") return LightningNetwork::MAINNET;
    if (prefix == "lntest") return LightningNetwork::TESTNET;
    if (prefix == "lnsig") return LightningNetwork::SIGNET;
    if (prefix == "lnreg") return LightningNetwork::REGTEST;
    return std::nullopt;
}

bool IsValidTorV3Address(const std::string& address) {
    // Tor v3: 56 character base32 address ending in .onion
    static const std::regex tor_v3_regex(
        "^[a-z2-7]{56}\\.onion$",
        std::regex::icase);
    return std::regex_match(address, tor_v3_regex);
}

bool IsValidI2PAddress(const std::string& address) {
    // I2P: 52 character base32 address ending in .b32.i2p
    static const std::regex i2p_regex(
        "^[a-z2-7]{52}\\.b32\\.i2p$",
        std::regex::icase);
    return std::regex_match(address, i2p_regex);
}

// ============================================================================
// DNS Bootstrap
// ============================================================================

DNSBootstrap::DNSBootstrap() = default;

DNSBootstrap::~DNSBootstrap() {
    CancelAsyncQueries();
}

void DNSBootstrap::Initialize(LightningNetwork network) {
    m_network = network;
    m_seeds = GetDefaultLNDNSSeeds(network);
}

void DNSBootstrap::AddSeed(const LNDNSSeed& seed) {
    std::lock_guard<std::mutex> lock(m_seeds_mutex);
    m_seeds.push_back(seed);
}

void DNSBootstrap::ClearSeeds() {
    std::lock_guard<std::mutex> lock(m_seeds_mutex);
    m_seeds.clear();
}

std::vector<LNDNSSeed> DNSBootstrap::GetSeeds() const {
    std::lock_guard<std::mutex> lock(m_seeds_mutex);
    return m_seeds;
}

DNSBootstrapResult DNSBootstrap::QuerySeeds(size_t max_nodes) {
    DNSBootstrapResult result;
    auto start = std::chrono::steady_clock::now();

    std::vector<LNDNSSeed> seeds;
    {
        std::lock_guard<std::mutex> lock(m_seeds_mutex);
        seeds = m_seeds;
    }

    for (const auto& seed : seeds) {
        auto seed_result = QuerySeed(seed, max_nodes);
        result.queries_made += seed_result.queries_made;

        // Merge results
        for (auto& node : seed_result.nodes) {
            // Deduplicate by node ID
            bool found = false;
            for (const auto& existing : result.nodes) {
                if (existing.node_id == node.node_id) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                result.nodes.push_back(std::move(node));
            }
        }

        for (auto& channel : seed_result.channels) {
            result.channels.push_back(std::move(channel));
        }

        // Check limit
        if (max_nodes > 0 && result.nodes.size() >= max_nodes) {
            break;
        }
    }

    auto end = std::chrono::steady_clock::now();
    result.query_time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        end - start).count();
    result.success = !result.nodes.empty();

    return result;
}

DNSBootstrapResult DNSBootstrap::QuerySeed(const LNDNSSeed& seed, size_t max_nodes) {
    DNSBootstrapResult result;
    result.queries_made = 1;

    // Query TXT records for node information
    auto txt_records = ResolveTXT(seed.hostname);
    if (txt_records.empty()) {
        result.error = "No TXT records found for " + seed.hostname;
        return result;
    }

    // Parse each TXT record as a node
    for (const auto& txt : txt_records) {
        auto node = ParseNodeRecord({txt});
        if (node) {
            result.nodes.push_back(*node);

            if (max_nodes > 0 && result.nodes.size() >= max_nodes) {
                break;
            }
        }
    }

    // Also query A/AAAA records for addresses
    auto a_records = ResolveA(seed.hostname);
    auto aaaa_records = ResolveAAAA(seed.hostname);

    // If we got IP addresses but no node records, create basic entries
    if (result.nodes.empty()) {
        for (const auto& ip : a_records) {
            LNNodeRecord node;
            LNNodeAddress addr;
            addr.type = LNAddressType::IPV4;
            addr.address = ip;
            addr.port = 2216;
            node.addresses.push_back(addr);
            result.nodes.push_back(node);

            if (max_nodes > 0 && result.nodes.size() >= max_nodes) {
                break;
            }
        }
    }

    result.success = !result.nodes.empty();
    return result;
}

std::optional<LNNodeRecord> DNSBootstrap::LookupNode(
    const wallet::CPubKey& node_id,
    const LNDNSSeed& seed) {

    // Encode node ID as bech32 subdomain
    std::string encoded = EncodeNodeIdForDNS(node_id, seed.network);
    std::string hostname = encoded + "." + seed.hostname;

    auto txt_records = ResolveTXT(hostname);
    if (txt_records.empty()) {
        return std::nullopt;
    }

    return ParseNodeRecord(txt_records);
}

std::optional<LNNodeRecord> DNSBootstrap::LookupNodeByAlias(
    const std::string& alias,
    const LNDNSSeed& seed) {

    // Sanitize alias for DNS
    std::string safe_alias = alias;
    std::replace(safe_alias.begin(), safe_alias.end(), ' ', '-');
    std::transform(safe_alias.begin(), safe_alias.end(), safe_alias.begin(), ::tolower);

    std::string hostname = safe_alias + "." + seed.hostname;

    auto txt_records = ResolveTXT(hostname);
    if (txt_records.empty()) {
        return std::nullopt;
    }

    return ParseNodeRecord(txt_records);
}

void DNSBootstrap::QuerySeedsAsync(DNSBootstrapCallback callback, size_t max_nodes) {
    if (m_query_in_progress) {
        return;
    }

    m_query_in_progress = true;

    m_query_thread = std::thread([this, callback, max_nodes]() {
        auto result = QuerySeeds(max_nodes);
        m_query_in_progress = false;
        callback(result);
    });

    m_query_thread.detach();
}

void DNSBootstrap::CancelAsyncQueries() {
    m_query_in_progress = false;
}

std::vector<LNNodeAddress> DNSBootstrap::QuerySRV(const std::string& domain) {
    std::vector<LNNodeAddress> addresses;

    std::string srv_name = "_lightning._tcp." + domain;
    auto srv_records = ResolveSRV(srv_name);

    for (const auto& record : srv_records) {
        // Parse SRV record format: priority weight port target
        std::istringstream iss(record);
        int priority, weight;
        uint16_t port;
        std::string target;

        if (iss >> priority >> weight >> port >> target) {
            LNNodeAddress addr;
            addr.type = LNAddressType::DNS;
            addr.address = target;
            addr.port = port;
            addresses.push_back(addr);
        }
    }

    return addresses;
}

std::vector<LNNodeAddress> DNSBootstrap::QuerySRVByNodeId(
    const wallet::CPubKey& node_id,
    const LNDNSSeed& seed) {

    std::string encoded = EncodeNodeIdForDNS(node_id, seed.network);
    return QuerySRV(encoded + "." + seed.hostname);
}

std::string DNSBootstrap::EncodeNodeIdForDNS(
    const wallet::CPubKey& node_id,
    LightningNetwork network) {

    // BOLT #10: Bech32 encode the node public key
    // Format: ln<network><bech32_pubkey>
    std::string prefix = GetNetworkPrefix(network);

    // For Dilithium5, the pubkey is 2592 bytes - too large for a single DNS label
    // We use SHA3-256 hash of pubkey for DNS lookups
    std::vector<uint8_t> hash(32);
    auto hasher = crypto::CreateSHA3_256();
    const auto& pubkey_data = node_id.GetVch();
    hasher->Hash(crypto::ByteSpan{pubkey_data.data(), pubkey_data.size()},
                 crypto::MutableByteSpan{hash.data(), hash.size()});

    // Encode hash as base32 (DNS-safe)
    static const char* base32_alphabet = "abcdefghijklmnopqrstuvwxyz234567";
    std::string encoded;
    encoded.reserve(52);

    // 32 bytes = 256 bits -> 52 base32 characters
    for (size_t i = 0; i < hash.size(); i += 5) {
        uint64_t chunk = 0;
        for (size_t j = 0; j < 5 && i + j < hash.size(); ++j) {
            chunk = (chunk << 8) | hash[i + j];
        }
        for (int j = 7; j >= 0 && encoded.size() < 52; --j) {
            encoded += base32_alphabet[(chunk >> (j * 5)) & 0x1F];
        }
    }

    return prefix + encoded;
}

std::optional<wallet::CPubKey> DNSBootstrap::DecodeNodeIdFromDNS(
    const std::string& encoded) {

    // Check for known prefixes
    std::string prefix;
    size_t data_start = 0;

    for (const auto& p : {"lntest", "lnsig", "lnreg", "ln"}) {
        if (encoded.find(p) == 0) {
            prefix = p;
            data_start = strlen(p);
            break;
        }
    }

    if (prefix.empty() || data_start >= encoded.size()) {
        return std::nullopt;
    }

    // The encoded data is a hash of the pubkey, not the actual pubkey
    // This is intentional for DNS label length constraints:
    // - DNS labels are limited to 63 characters
    // - Dilithium5 pubkeys are 2592 bytes (>4000 characters in base32)
    //
    // To resolve a node ID from a DNS name:
    // 1. Query the TXT record at the encoded hostname
    // 2. The TXT record contains "nodeid=<hex-encoded-pubkey>"
    //
    // This function returns nullopt to indicate the caller should
    // perform a TXT lookup to get the full pubkey.
    //
    // The hash-based encoding provides:
    // - Consistent, fixed-length DNS names
    // - Privacy (pubkey not directly exposed in DNS)
    // - Deterministic mapping for caching
    return std::nullopt;
}

std::optional<LNNodeAddress> DNSBootstrap::ParseAddressFromTXT(
    const std::string& txt_record) {

    // TXT record formats:
    // "addr=1.2.3.4:2216"
    // "addr=[::1]:2216"
    // "addr=xyz.onion:2216"
    // "addr=xyz.b32.i2p:2216"

    size_t addr_pos = txt_record.find("addr=");
    if (addr_pos == std::string::npos) {
        return std::nullopt;
    }

    std::string addr_str = txt_record.substr(addr_pos + 5);

    // Find next space or end
    size_t end_pos = addr_str.find(' ');
    if (end_pos != std::string::npos) {
        addr_str = addr_str.substr(0, end_pos);
    }

    LNNodeAddress addr;

    // Parse port
    size_t port_pos = addr_str.rfind(':');
    if (port_pos != std::string::npos) {
        try {
            addr.port = static_cast<uint16_t>(std::stoi(addr_str.substr(port_pos + 1)));
            addr_str = addr_str.substr(0, port_pos);
        } catch (...) {
            addr.port = 2216;
        }
    }

    // Handle IPv6 brackets
    if (!addr_str.empty() && addr_str.front() == '[' && addr_str.back() == ']') {
        addr_str = addr_str.substr(1, addr_str.size() - 2);
    }

    addr.address = addr_str;

    // Determine type
    if (IsValidTorV3Address(addr_str + ".onion") ||
        addr_str.find(".onion") != std::string::npos) {
        addr.type = LNAddressType::TORV3;
    } else if (IsValidI2PAddress(addr_str + ".b32.i2p") ||
               addr_str.find(".i2p") != std::string::npos) {
        addr.type = LNAddressType::I2P;
    } else if (addr_str.find(':') != std::string::npos) {
        addr.type = LNAddressType::IPV6;
    } else if (std::regex_match(addr_str, std::regex("^\\d+\\.\\d+\\.\\d+\\.\\d+$"))) {
        addr.type = LNAddressType::IPV4;
    } else {
        addr.type = LNAddressType::DNS;
    }

    return addr;
}

uint64_t DNSBootstrap::ParseFeaturesFromTXT(const std::string& txt_record) {
    // Format: "features=0x..."
    size_t feat_pos = txt_record.find("features=");
    if (feat_pos == std::string::npos) {
        return 0;
    }

    std::string feat_str = txt_record.substr(feat_pos + 9);
    size_t end_pos = feat_str.find(' ');
    if (end_pos != std::string::npos) {
        feat_str = feat_str.substr(0, end_pos);
    }

    try {
        return std::stoull(feat_str, nullptr, 0);
    } catch (...) {
        return 0;
    }
}

std::optional<LNNodeRecord> DNSBootstrap::ParseNodeRecord(
    const std::vector<std::string>& txt_records) {

    LNNodeRecord record;

    for (const auto& txt : txt_records) {
        // Parse node ID
        size_t nodeid_pos = txt.find("nodeid=");
        if (nodeid_pos != std::string::npos) {
            std::string nodeid_str = txt.substr(nodeid_pos + 7);
            size_t end = nodeid_str.find(' ');
            if (end != std::string::npos) nodeid_str = nodeid_str.substr(0, end);
            // Would decode hex pubkey here
        }

        // Parse alias
        size_t alias_pos = txt.find("alias=");
        if (alias_pos != std::string::npos) {
            std::string alias_str = txt.substr(alias_pos + 6);
            size_t end = alias_str.find('"');
            if (alias_str.front() == '"') {
                alias_str = alias_str.substr(1);
                end = alias_str.find('"');
            }
            if (end != std::string::npos) alias_str = alias_str.substr(0, end);
            record.alias = alias_str;
        }

        // Parse addresses
        auto addr = ParseAddressFromTXT(txt);
        if (addr) {
            record.addresses.push_back(*addr);
        }

        // Parse features
        record.features |= ParseFeaturesFromTXT(txt);

        // Parse color
        size_t color_pos = txt.find("color=");
        if (color_pos != std::string::npos) {
            std::string color_str = txt.substr(color_pos + 6, 6);
            try {
                uint32_t color = std::stoul(color_str, nullptr, 16);
                record.color_r = (color >> 16) & 0xFF;
                record.color_g = (color >> 8) & 0xFF;
                record.color_b = color & 0xFF;
            } catch (...) {}
        }
    }

    if (record.addresses.empty() && record.alias.empty()) {
        return std::nullopt;
    }

    record.timestamp = static_cast<uint32_t>(std::time(nullptr));
    return record;
}

// Platform-specific DNS resolution

std::vector<std::string> DNSBootstrap::ResolveTXT(const std::string& hostname) {
    std::vector<std::string> results;

#ifdef _WIN32
    PDNS_RECORD pRecords = nullptr;
    DNS_STATUS status = DnsQuery_A(
        hostname.c_str(),
        DNS_TYPE_TEXT,
        DNS_QUERY_STANDARD,
        nullptr,
        &pRecords,
        nullptr);

    if (status == 0 && pRecords) {
        for (PDNS_RECORD p = pRecords; p; p = p->pNext) {
            if (p->wType == DNS_TYPE_TEXT) {
                for (DWORD i = 0; i < p->Data.TXT.dwStringCount; ++i) {
                    results.push_back(p->Data.TXT.pStringArray[i]);
                }
            }
        }
        DnsRecordListFree(pRecords, DnsFreeRecordList);
    }
#else
    unsigned char answer[4096];
    int len = res_query(hostname.c_str(), ns_c_in, ns_t_txt, answer, sizeof(answer));

    if (len > 0) {
        // Parse DNS response (simplified)
        // Full implementation would use libresolv properly
        ns_msg msg;
        if (ns_initparse(answer, len, &msg) == 0) {
            int count = ns_msg_count(msg, ns_s_an);
            for (int i = 0; i < count; ++i) {
                ns_rr rr;
                if (ns_parserr(&msg, ns_s_an, i, &rr) == 0) {
                    if (ns_rr_type(rr) == ns_t_txt) {
                        const unsigned char* data = ns_rr_rdata(rr);
                        int txt_len = data[0];
                        if (txt_len > 0) {
                            results.emplace_back(
                                reinterpret_cast<const char*>(data + 1),
                                txt_len);
                        }
                    }
                }
            }
        }
    }
#endif

    return results;
}

std::vector<std::string> DNSBootstrap::ResolveSRV(const std::string& hostname) {
    std::vector<std::string> results;
    // SRV resolution would be similar to TXT
    // Simplified for now
    return results;
}

std::vector<std::string> DNSBootstrap::ResolveA(const std::string& hostname) {
    std::vector<std::string> results;

    struct addrinfo hints{}, *res;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(hostname.c_str(), nullptr, &hints, &res) == 0) {
        for (auto* p = res; p; p = p->ai_next) {
            char ip[INET_ADDRSTRLEN];
            struct sockaddr_in* addr = reinterpret_cast<struct sockaddr_in*>(p->ai_addr);
            if (inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip))) {
                results.push_back(ip);
            }
        }
        freeaddrinfo(res);
    }

    return results;
}

std::vector<std::string> DNSBootstrap::ResolveAAAA(const std::string& hostname) {
    std::vector<std::string> results;

    struct addrinfo hints{}, *res;
    hints.ai_family = AF_INET6;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(hostname.c_str(), nullptr, &hints, &res) == 0) {
        for (auto* p = res; p; p = p->ai_next) {
            char ip[INET6_ADDRSTRLEN];
            struct sockaddr_in6* addr = reinterpret_cast<struct sockaddr_in6*>(p->ai_addr);
            if (inet_ntop(AF_INET6, &addr->sin6_addr, ip, sizeof(ip))) {
                results.push_back(ip);
            }
        }
        freeaddrinfo(res);
    }

    return results;
}

// ============================================================================
// Node Address Codec
// ============================================================================

std::vector<uint8_t> NodeAddressCodec::Encode(const LNNodeAddress& addr) {
    std::vector<uint8_t> result;

    uint8_t type_byte = GetTypeByte(addr.type);
    result.push_back(type_byte);

    switch (addr.type) {
        case LNAddressType::IPV4: {
            // 4 bytes IP + 2 bytes port
            struct in_addr in;
            if (inet_pton(AF_INET, addr.address.c_str(), &in) == 1) {
                const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&in);
                result.insert(result.end(), bytes, bytes + 4);
            }
            result.push_back((addr.port >> 8) & 0xFF);
            result.push_back(addr.port & 0xFF);
            break;
        }

        case LNAddressType::IPV6: {
            // 16 bytes IP + 2 bytes port
            struct in6_addr in6;
            if (inet_pton(AF_INET6, addr.address.c_str(), &in6) == 1) {
                const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&in6);
                result.insert(result.end(), bytes, bytes + 16);
            }
            result.push_back((addr.port >> 8) & 0xFF);
            result.push_back(addr.port & 0xFF);
            break;
        }

        case LNAddressType::TORV3: {
            // 35 bytes onion address + 2 bytes port
            // Decode base32 onion address
            // (simplified - would decode .onion address)
            std::vector<uint8_t> onion_bytes(35, 0);
            result.insert(result.end(), onion_bytes.begin(), onion_bytes.end());
            result.push_back((addr.port >> 8) & 0xFF);
            result.push_back(addr.port & 0xFF);
            break;
        }

        case LNAddressType::I2P: {
            // 32 bytes I2P address + 2 bytes port
            std::vector<uint8_t> i2p_bytes(32, 0);
            result.insert(result.end(), i2p_bytes.begin(), i2p_bytes.end());
            result.push_back((addr.port >> 8) & 0xFF);
            result.push_back(addr.port & 0xFF);
            break;
        }

        case LNAddressType::DNS: {
            // 1 byte length + hostname + 2 bytes port
            result.push_back(static_cast<uint8_t>(addr.address.size()));
            result.insert(result.end(), addr.address.begin(), addr.address.end());
            result.push_back((addr.port >> 8) & 0xFF);
            result.push_back(addr.port & 0xFF);
            break;
        }
    }

    return result;
}

std::optional<LNNodeAddress> NodeAddressCodec::Decode(
    const std::vector<uint8_t>& data,
    size_t& offset) {

    if (offset >= data.size()) {
        return std::nullopt;
    }

    auto type_opt = GetTypeFromByte(data[offset]);
    if (!type_opt) {
        return std::nullopt;
    }

    LNNodeAddress addr;
    addr.type = *type_opt;
    offset++;

    switch (addr.type) {
        case LNAddressType::IPV4: {
            if (offset + 6 > data.size()) return std::nullopt;
            char ip[INET_ADDRSTRLEN];
            struct in_addr in;
            memcpy(&in, &data[offset], 4);
            inet_ntop(AF_INET, &in, ip, sizeof(ip));
            addr.address = ip;
            offset += 4;
            addr.port = (data[offset] << 8) | data[offset + 1];
            offset += 2;
            break;
        }

        case LNAddressType::IPV6: {
            if (offset + 18 > data.size()) return std::nullopt;
            char ip[INET6_ADDRSTRLEN];
            struct in6_addr in6;
            memcpy(&in6, &data[offset], 16);
            inet_ntop(AF_INET6, &in6, ip, sizeof(ip));
            addr.address = ip;
            offset += 16;
            addr.port = (data[offset] << 8) | data[offset + 1];
            offset += 2;
            break;
        }

        case LNAddressType::TORV3: {
            if (offset + 37 > data.size()) return std::nullopt;
            // Would decode to .onion address
            addr.address = "unknown.onion";
            offset += 35;
            addr.port = (data[offset] << 8) | data[offset + 1];
            offset += 2;
            break;
        }

        case LNAddressType::I2P: {
            if (offset + 34 > data.size()) return std::nullopt;
            addr.address = "unknown.b32.i2p";
            offset += 32;
            addr.port = (data[offset] << 8) | data[offset + 1];
            offset += 2;
            break;
        }

        case LNAddressType::DNS: {
            if (offset >= data.size()) return std::nullopt;
            uint8_t len = data[offset++];
            if (offset + len + 2 > data.size()) return std::nullopt;
            addr.address = std::string(
                reinterpret_cast<const char*>(&data[offset]), len);
            offset += len;
            addr.port = (data[offset] << 8) | data[offset + 1];
            offset += 2;
            break;
        }
    }

    return addr;
}

std::vector<uint8_t> NodeAddressCodec::EncodeMultiple(
    const std::vector<LNNodeAddress>& addresses) {

    std::vector<uint8_t> result;
    for (const auto& addr : addresses) {
        auto encoded = Encode(addr);
        result.insert(result.end(), encoded.begin(), encoded.end());
    }
    return result;
}

std::vector<LNNodeAddress> NodeAddressCodec::DecodeMultiple(
    const std::vector<uint8_t>& data) {

    std::vector<LNNodeAddress> addresses;
    size_t offset = 0;

    while (offset < data.size()) {
        auto addr = Decode(data, offset);
        if (addr) {
            addresses.push_back(*addr);
        } else {
            break;
        }
    }

    return addresses;
}

} // namespace lightning
