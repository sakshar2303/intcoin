// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/addrman.h>
#include <net/asmap.h>
#include <net/peer.h>
#include <crypto/crypto.h>
#include <util/serialize.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <random>

namespace net {

// File format version
static constexpr uint8_t ADDRMAN_VERSION = 1;
static constexpr char ADDRMAN_FILENAME[] = "peers.dat";

// Timing constants
static constexpr int64_t ADDRMAN_NEW_BUCKET_FRESH_WINDOW = 24 * 60 * 60;           // 1 day
static constexpr int64_t ADDRMAN_HORIZON_DAYS = 30;                                 // Max age
static constexpr int64_t ADDRMAN_RETRIES = 3;                                       // Retries before marking terrible
static constexpr int64_t ADDRMAN_MAX_FAILURES = 10;                                 // Max failures before removal
static constexpr int64_t ADDRMAN_MIN_FAIL_SECONDS = 600;                            // Min time between fail attempts

// Timestamp validation constants (for address relay security)
static constexpr int64_t ADDRMAN_MAX_FUTURE_TIMESTAMP = 2 * 60 * 60;               // 2 hours in future max
static constexpr int64_t ADDRMAN_MAX_PAST_TIMESTAMP = 30 * 24 * 60 * 60;           // 30 days in past max

std::string AddrSourceToString(AddrSource source)
{
    switch (source) {
        case AddrSource::DNS:      return "dns";
        case AddrSource::ADDR:     return "addr";
        case AddrSource::MANUAL:   return "manual";
        case AddrSource::SEED:     return "seed";
        case AddrSource::INCOMING: return "incoming";
    }
    return "unknown";
}

bool AddrInfo::IsTerrible(int64_t now) const
{
    // Never connected and over 30 days old
    if (nLastSuccess == 0 && nAttempts >= ADDRMAN_RETRIES && now - addr.nTime > ADDRMAN_HORIZON_DAYS * 24 * 60 * 60) {
        return true;
    }

    // Too many failures
    if (nAttempts >= ADDRMAN_MAX_FAILURES) {
        return true;
    }

    // Recently failed, don't retry too quickly
    if (nLastTry > 0 && now - nLastTry < ADDRMAN_MIN_FAIL_SECONDS && nAttempts > 0) {
        return true;
    }

    return false;
}

double AddrInfo::GetChance(int64_t now) const
{
    double fChance = 1.0;

    // Reduce chance based on time since last seen
    int64_t nSinceLastSeen = std::max<int64_t>(now - addr.nTime, 0);
    double nHours = static_cast<double>(nSinceLastSeen) / 3600.0;

    // Exponential decay: halve chance every 8 hours
    fChance *= std::pow(0.5, nHours / 8.0);

    // Reduce chance based on failed attempts
    // Each failure reduces chance by factor of 0.66
    if (nAttempts > 0) {
        fChance *= std::pow(0.66, std::min(nAttempts, 8));
    }

    return fChance;
}

AddrMan::AddrMan(const AddrManConfig& config)
    : m_config(config)
{
    // Initialize buckets to empty (0 = no address)
    for (auto& bucket : m_newBuckets) {
        bucket.fill(0);
    }
    for (auto& bucket : m_triedBuckets) {
        bucket.fill(0);
    }
}

AddrMan::~AddrMan()
{
    // Save on destruction if persistence enabled
    if (m_config.fPersist && !m_config.dataDir.empty()) {
        Save();
    }
}

void AddrMan::EnsureKey()
{
    if (m_keySet) return;

    // Generate random key for bucketing
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{m_key.data(), m_key.size()});
    m_keySet = true;
}

void AddrMan::SetKey(const std::array<uint8_t, 32>& key)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_key = key;
    m_keySet = true;
}

uint64_t AddrMan::GetAddrKey(const CService& addr) const
{
    // Hash the address to get a unique key
    std::vector<uint8_t> data;
    data.insert(data.end(), addr.GetAddrBytes().begin(), addr.GetAddrBytes().end());

    // Add port
    uint16_t port = addr.GetPort();
    data.push_back(static_cast<uint8_t>(port >> 8));
    data.push_back(static_cast<uint8_t>(port & 0xFF));

    // Hash with key for randomization
    std::vector<uint8_t> toHash;
    toHash.insert(toHash.end(), m_key.begin(), m_key.end());
    toHash.insert(toHash.end(), data.begin(), data.end());

    crypto::HashBytes hash = crypto::Hash256(crypto::ByteSpan{toHash.data(), toHash.size()});

    // Use first 8 bytes as key
    uint64_t result = 0;
    for (int i = 0; i < 8; i++) {
        result |= static_cast<uint64_t>(hash[i]) << (i * 8);
    }

    return result;
}

std::vector<uint8_t> AddrMan::GetGroup(const CNetAddr& addr) const
{
    // Use ASMAP-based grouping if available for IPv4/IPv6
    if (!m_asmap.empty() && (addr.IsIPv4() || addr.IsIPv6())) {
        return GetASMapGroup(addr);
    }

    // Fall back to prefix-based grouping
    std::vector<uint8_t> group;
    const auto& bytes = addr.GetAddrBytes();

    switch (addr.GetNetwork()) {
        case Network::IPV4:
            // /16 prefix (first 2 bytes)
            group.push_back(static_cast<uint8_t>(Network::IPV4));
            if (bytes.size() >= 2) {
                group.push_back(bytes[0]);
                group.push_back(bytes[1]);
            }
            break;

        case Network::IPV6:
            // /32 prefix (first 4 bytes)
            group.push_back(static_cast<uint8_t>(Network::IPV6));
            for (size_t i = 0; i < std::min<size_t>(4, bytes.size()); i++) {
                group.push_back(bytes[i]);
            }
            break;

        case Network::ONION:
        case Network::I2P:
            // First 4 bytes of address
            group.push_back(static_cast<uint8_t>(addr.GetNetwork()));
            for (size_t i = 0; i < std::min<size_t>(4, bytes.size()); i++) {
                group.push_back(bytes[i]);
            }
            break;

        default:
            // Unroutable - put in single group
            group.push_back(static_cast<uint8_t>(Network::UNROUTABLE));
            break;
    }

    return group;
}

std::vector<uint8_t> AddrMan::GetASMapGroup(const CNetAddr& addr) const
{
    std::vector<uint8_t> group;

    // Get AS number using the ASMAP
    uint32_t asn = ASMap::Interpret(m_asmap, ASMap::AddressToBits(addr));

    if (asn != 0) {
        // Use AS number as group identifier
        // Prefix with 0xFF to distinguish from network-based groups
        group.push_back(0xFF);
        group.push_back(static_cast<uint8_t>(asn >> 24));
        group.push_back(static_cast<uint8_t>(asn >> 16));
        group.push_back(static_cast<uint8_t>(asn >> 8));
        group.push_back(static_cast<uint8_t>(asn));
    } else {
        // AS not found - fall back to prefix-based grouping
        const auto& bytes = addr.GetAddrBytes();
        if (addr.IsIPv4()) {
            group.push_back(static_cast<uint8_t>(Network::IPV4));
            if (bytes.size() >= 2) {
                group.push_back(bytes[0]);
                group.push_back(bytes[1]);
            }
        } else {
            group.push_back(static_cast<uint8_t>(Network::IPV6));
            for (size_t i = 0; i < std::min<size_t>(4, bytes.size()); i++) {
                group.push_back(bytes[i]);
            }
        }
    }

    return group;
}

int AddrMan::GetNewBucket(const CNetAddr& source, const CNetAddr& addr) const
{
    // Bucket based on source group XOR address group
    std::vector<uint8_t> sourceGroup = GetGroup(source);
    std::vector<uint8_t> addrGroup = GetGroup(addr);

    // Hash source group + key
    std::vector<uint8_t> toHash;
    toHash.insert(toHash.end(), m_key.begin(), m_key.end());
    toHash.insert(toHash.end(), sourceGroup.begin(), sourceGroup.end());
    toHash.push_back(0); // separator
    toHash.insert(toHash.end(), addrGroup.begin(), addrGroup.end());

    crypto::HashBytes hash = crypto::Hash256(crypto::ByteSpan{toHash.data(), toHash.size()});

    // Use first 4 bytes to determine bucket
    uint32_t bucket = 0;
    for (int i = 0; i < 4; i++) {
        bucket |= static_cast<uint32_t>(hash[i]) << (i * 8);
    }

    return bucket % AddrManConfig::NEW_BUCKET_COUNT;
}

int AddrMan::GetTriedBucket(const CNetAddr& addr) const
{
    // Bucket based on address group only
    std::vector<uint8_t> addrGroup = GetGroup(addr);

    std::vector<uint8_t> toHash;
    toHash.insert(toHash.end(), m_key.begin(), m_key.end());
    toHash.insert(toHash.end(), addrGroup.begin(), addrGroup.end());

    crypto::HashBytes hash = crypto::Hash256(crypto::ByteSpan{toHash.data(), toHash.size()});

    uint32_t bucket = 0;
    for (int i = 0; i < 4; i++) {
        bucket |= static_cast<uint32_t>(hash[i]) << (i * 8);
    }

    return bucket % AddrManConfig::TRIED_BUCKET_COUNT;
}

int AddrMan::GetBucketPosition(int bucket, bool tried, const CNetAddr& addr) const
{
    // Position within bucket based on address hash
    std::vector<uint8_t> toHash;
    toHash.insert(toHash.end(), m_key.begin(), m_key.end());
    toHash.push_back(tried ? 1 : 0);

    // Add bucket number
    for (int i = 0; i < 4; i++) {
        toHash.push_back(static_cast<uint8_t>((bucket >> (i * 8)) & 0xFF));
    }

    // Add address bytes
    const auto& bytes = addr.GetAddrBytes();
    toHash.insert(toHash.end(), bytes.begin(), bytes.end());

    crypto::HashBytes hash = crypto::Hash256(crypto::ByteSpan{toHash.data(), toHash.size()});

    uint32_t pos = 0;
    for (int i = 0; i < 4; i++) {
        pos |= static_cast<uint32_t>(hash[i]) << (i * 8);
    }

    return pos % AddrManConfig::BUCKET_SIZE;
}

bool AddrMan::AddAddress(const CAddress& addr, const CNetAddr& source, int64_t nTimePenalty)
{
    return AddAddress(addr, source, AddrSource::ADDR, nTimePenalty);
}

bool AddrMan::AddAddress(const CAddress& addr, const CNetAddr& source, AddrSource sourceType, int64_t nTimePenalty)
{
    // Validate address
    if (!addr.IsValid() || !addr.IsRoutable()) {
        return false;
    }

    // Validate timestamp to prevent timestamp manipulation attacks
    int64_t now = GetTime();
    int64_t addrTime = addr.nTime - nTimePenalty;

    // Reject timestamps more than 2 hours in the future
    if (addrTime > now + ADDRMAN_MAX_FUTURE_TIMESTAMP) {
        return false;
    }

    // Reject timestamps more than 30 days in the past
    if (addrTime < now - ADDRMAN_MAX_PAST_TIMESTAMP) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    EnsureKey();

    // Check size limit
    if (m_mapAddr.size() >= m_config.nMaxAddresses) {
        return false;
    }

    uint64_t addrKey = GetAddrKey(addr);

    // Check if we already know this address
    auto it = m_mapAddr.find(addrKey);
    if (it != m_mapAddr.end()) {
        // Update existing entry
        AddrInfo& info = it->second;

        // Only update if new info is more recent
        bool fCurrentlyOnline = (GetTime() - info.addr.nTime < ADDRMAN_NEW_BUCKET_FRESH_WINDOW);
        int64_t adjustedTime = addr.nTime - nTimePenalty;

        if (!fCurrentlyOnline && adjustedTime > info.addr.nTime) {
            info.addr.nTime = adjustedTime;
            info.addr.nServices |= addr.nServices;
        }

        return false; // Not a new address
    }

    // Create new entry
    AddrInfo info;
    info.addr = addr;
    info.addr.nTime = addr.nTime - nTimePenalty;
    info.source = source;
    info.sourceType = sourceType;
    info.nLastSuccess = 0;
    info.nLastTry = 0;
    info.nAttempts = 0;
    info.fInTried = false;
    info.nRefCount = 0;

    // Determine bucket
    int bucket = GetNewBucket(source, addr);
    int pos = GetBucketPosition(bucket, false, addr);

    // Try to add to bucket
    if (!AddToNew(addrKey, bucket, pos)) {
        return false;
    }

    // Add to map
    m_mapAddr[addrKey] = info;
    m_nNew++;

    return true;
}

size_t AddrMan::AddAddresses(const std::vector<CAddress>& addrs, const CNetAddr& source, int64_t nTimePenalty)
{
    size_t added = 0;
    for (const auto& addr : addrs) {
        if (AddAddress(addr, source, nTimePenalty)) {
            added++;
        }
    }
    return added;
}

bool AddrMan::AddToNew(uint64_t addrKey, int bucket, int pos)
{
    // Check if position is empty
    if (m_newBuckets[bucket][pos] == 0) {
        m_newBuckets[bucket][pos] = addrKey;
        return true;
    }

    // Position occupied - try to make space
    if (MakeSpace(bucket, false)) {
        // Recalculate position after eviction
        auto it = m_mapAddr.find(addrKey);
        if (it != m_mapAddr.end()) {
            pos = GetBucketPosition(bucket, false, it->second.addr);
            if (m_newBuckets[bucket][pos] == 0) {
                m_newBuckets[bucket][pos] = addrKey;
                return true;
            }
        }
    }

    return false;
}

bool AddrMan::MakeSpace(int bucket, bool tried)
{
    int64_t now = GetTime();

    if (tried) {
        // Find worst entry in TRIED bucket
        int worstPos = -1;
        double worstChance = std::numeric_limits<double>::max();

        for (int i = 0; i < AddrManConfig::BUCKET_SIZE; i++) {
            uint64_t key = m_triedBuckets[bucket][i];
            if (key == 0) continue;

            auto it = m_mapAddr.find(key);
            if (it == m_mapAddr.end()) continue;

            double chance = it->second.GetChance(now);
            if (chance < worstChance) {
                worstChance = chance;
                worstPos = i;
            }
        }

        if (worstPos >= 0) {
            // Remove worst entry
            uint64_t key = m_triedBuckets[bucket][worstPos];
            m_triedBuckets[bucket][worstPos] = 0;
            m_mapAddr.erase(key);
            m_nTried--;
            return true;
        }
    } else {
        // Find worst entry in NEW bucket
        int worstPos = -1;
        double worstChance = std::numeric_limits<double>::max();

        for (int i = 0; i < AddrManConfig::BUCKET_SIZE; i++) {
            uint64_t key = m_newBuckets[bucket][i];
            if (key == 0) continue;

            auto it = m_mapAddr.find(key);
            if (it == m_mapAddr.end()) continue;

            // Prefer to evict terrible addresses
            if (it->second.IsTerrible(now)) {
                m_newBuckets[bucket][i] = 0;
                m_mapAddr.erase(key);
                m_nNew--;
                return true;
            }

            double chance = it->second.GetChance(now);
            if (chance < worstChance) {
                worstChance = chance;
                worstPos = i;
            }
        }

        if (worstPos >= 0) {
            uint64_t key = m_newBuckets[bucket][worstPos];
            m_newBuckets[bucket][worstPos] = 0;
            m_mapAddr.erase(key);
            m_nNew--;
            return true;
        }
    }

    return false;
}

void AddrMan::Good(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    EnsureKey();

    uint64_t addrKey = GetAddrKey(addr);
    auto it = m_mapAddr.find(addrKey);
    if (it == m_mapAddr.end()) {
        return;
    }

    AddrInfo& info = it->second;
    int64_t now = GetTime();

    // Update timestamps
    info.nLastSuccess = now;
    info.addr.nTime = now;
    info.nAttempts = 0;

    // If already in TRIED, just update
    if (info.fInTried) {
        return;
    }

    // Move from NEW to TRIED
    int newBucket = -1, newPos = -1;

    // Find in NEW table
    for (int b = 0; b < AddrManConfig::NEW_BUCKET_COUNT && newBucket < 0; b++) {
        for (int p = 0; p < AddrManConfig::BUCKET_SIZE; p++) {
            if (m_newBuckets[b][p] == addrKey) {
                newBucket = b;
                newPos = p;
                break;
            }
        }
    }

    if (newBucket >= 0) {
        MakeTried(addrKey, newBucket, newPos);
    }
}

void AddrMan::MakeTried(uint64_t addrKey, int newBucket, int newPos)
{
    auto it = m_mapAddr.find(addrKey);
    if (it == m_mapAddr.end()) return;

    AddrInfo& info = it->second;

    // Remove from NEW
    m_newBuckets[newBucket][newPos] = 0;
    m_nNew--;

    // Find bucket in TRIED
    int triedBucket = GetTriedBucket(info.addr);
    int triedPos = GetBucketPosition(triedBucket, true, info.addr);

    // Make space if needed
    if (m_triedBuckets[triedBucket][triedPos] != 0) {
        // Evict existing entry back to NEW
        uint64_t evictKey = m_triedBuckets[triedBucket][triedPos];
        auto evictIt = m_mapAddr.find(evictKey);
        if (evictIt != m_mapAddr.end()) {
            evictIt->second.fInTried = false;
            m_nTried--;

            // Find new bucket for evicted address
            int evictBucket = GetNewBucket(evictIt->second.source, evictIt->second.addr);
            int evictPos = GetBucketPosition(evictBucket, false, evictIt->second.addr);

            if (m_newBuckets[evictBucket][evictPos] == 0) {
                m_newBuckets[evictBucket][evictPos] = evictKey;
                m_nNew++;
            } else {
                // Can't place in NEW - remove entirely
                m_mapAddr.erase(evictKey);
            }
        }
    }

    // Add to TRIED
    m_triedBuckets[triedBucket][triedPos] = addrKey;
    info.fInTried = true;
    info.nBucketPos = triedPos;
    m_nTried++;
}

void AddrMan::Attempt(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    EnsureKey();

    uint64_t addrKey = GetAddrKey(addr);
    auto it = m_mapAddr.find(addrKey);
    if (it == m_mapAddr.end()) {
        return;
    }

    AddrInfo& info = it->second;
    int64_t now = GetTime();

    // Don't count rapid attempts
    if (now - info.nLastTry < ADDRMAN_MIN_FAIL_SECONDS) {
        return;
    }

    info.nLastTry = now;
    info.nAttempts++;
}

void AddrMan::Connected(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    EnsureKey();

    uint64_t addrKey = GetAddrKey(addr);
    auto it = m_mapAddr.find(addrKey);
    if (it == m_mapAddr.end()) {
        return;
    }

    AddrInfo& info = it->second;
    int64_t now = GetTime();

    // Update timestamp if stale
    if (now - info.addr.nTime > ADDRMAN_NEW_BUCKET_FRESH_WINDOW) {
        info.addr.nTime = now;
    }
}

std::optional<CAddress> AddrMan::SelectAddress(int nUnkBias)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    EnsureKey();

    if (m_mapAddr.empty()) {
        return std::nullopt;
    }

    // Clamp bias to 0-100
    nUnkBias = std::clamp(nUnkBias, 0, 100);

    // Decide whether to select from NEW or TRIED
    bool selectNew = false;

    if (m_nNew == 0) {
        selectNew = false;
    } else if (m_nTried == 0) {
        selectNew = true;
    } else {
        // Random selection based on bias
        uint64_t rand = crypto::GetRandomRange(100);
        selectNew = (rand < static_cast<uint64_t>(nUnkBias));
    }

    std::optional<uint64_t> addrKey;
    if (selectNew) {
        addrKey = SelectFromNew();
    } else {
        addrKey = SelectFromTried();
    }

    // If first choice failed, try the other table
    if (!addrKey) {
        if (selectNew) {
            addrKey = SelectFromTried();
        } else {
            addrKey = SelectFromNew();
        }
    }

    if (!addrKey) {
        return std::nullopt;
    }

    auto it = m_mapAddr.find(*addrKey);
    if (it == m_mapAddr.end()) {
        return std::nullopt;
    }

    return it->second.addr;
}

std::optional<uint64_t> AddrMan::SelectFromNew() const
{
    if (m_nNew == 0) {
        return std::nullopt;
    }

    int64_t now = GetTime();

    // Random selection with weighting
    // Try up to 10 times to find a good address
    for (int attempt = 0; attempt < 10; attempt++) {
        // Pick random bucket
        int bucket = crypto::GetRandomRange(AddrManConfig::NEW_BUCKET_COUNT);

        // Count non-empty entries in bucket
        int count = 0;
        for (int i = 0; i < AddrManConfig::BUCKET_SIZE; i++) {
            if (m_newBuckets[bucket][i] != 0) count++;
        }

        if (count == 0) continue;

        // Pick random position among non-empty
        int target = crypto::GetRandomRange(count);
        int seen = 0;

        for (int i = 0; i < AddrManConfig::BUCKET_SIZE; i++) {
            uint64_t key = m_newBuckets[bucket][i];
            if (key == 0) continue;

            if (seen == target) {
                auto it = m_mapAddr.find(key);
                if (it != m_mapAddr.end() && !it->second.IsTerrible(now)) {
                    // Probabilistic selection based on chance
                    double chance = it->second.GetChance(now);
                    if (crypto::GetRandomRange(1000000) < static_cast<uint64_t>(chance * 1000000)) {
                        return key;
                    }
                }
                break;
            }
            seen++;
        }
    }

    // Fall back to first non-terrible address
    for (const auto& bucket : m_newBuckets) {
        for (uint64_t key : bucket) {
            if (key == 0) continue;
            auto it = m_mapAddr.find(key);
            if (it != m_mapAddr.end() && !it->second.IsTerrible(now)) {
                return key;
            }
        }
    }

    return std::nullopt;
}

std::optional<uint64_t> AddrMan::SelectFromTried() const
{
    if (m_nTried == 0) {
        return std::nullopt;
    }

    int64_t now = GetTime();

    // Random selection with weighting
    for (int attempt = 0; attempt < 10; attempt++) {
        int bucket = crypto::GetRandomRange(AddrManConfig::TRIED_BUCKET_COUNT);

        int count = 0;
        for (int i = 0; i < AddrManConfig::BUCKET_SIZE; i++) {
            if (m_triedBuckets[bucket][i] != 0) count++;
        }

        if (count == 0) continue;

        int target = crypto::GetRandomRange(count);
        int seen = 0;

        for (int i = 0; i < AddrManConfig::BUCKET_SIZE; i++) {
            uint64_t key = m_triedBuckets[bucket][i];
            if (key == 0) continue;

            if (seen == target) {
                auto it = m_mapAddr.find(key);
                if (it != m_mapAddr.end() && !it->second.IsTerrible(now)) {
                    double chance = it->second.GetChance(now);
                    if (crypto::GetRandomRange(1000000) < static_cast<uint64_t>(chance * 1000000)) {
                        return key;
                    }
                }
                break;
            }
            seen++;
        }
    }

    // Fall back
    for (const auto& bucket : m_triedBuckets) {
        for (uint64_t key : bucket) {
            if (key == 0) continue;
            auto it = m_mapAddr.find(key);
            if (it != m_mapAddr.end() && !it->second.IsTerrible(now)) {
                return key;
            }
        }
    }

    return std::nullopt;
}

std::vector<CAddress> AddrMan::GetAddresses(size_t maxAddresses, size_t maxPct) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_mapAddr.empty()) {
        return {};
    }

    // Limit by percentage of total
    size_t maxByPct = (m_mapAddr.size() * maxPct) / 100;
    maxAddresses = std::min(maxAddresses, maxByPct);
    maxAddresses = std::min(maxAddresses, m_mapAddr.size());

    if (maxAddresses == 0) {
        return {};
    }

    // Collect all addresses
    std::vector<std::pair<double, CAddress>> candidates;
    candidates.reserve(m_mapAddr.size());

    int64_t now = GetTime();
    for (const auto& [key, info] : m_mapAddr) {
        if (!info.IsTerrible(now)) {
            // Weight by chance + random factor
            double weight = info.GetChance(now) * (1.0 + (crypto::GetRandomRange(100) / 100.0));
            candidates.emplace_back(weight, info.addr);
        }
    }

    // Sort by weight (descending)
    std::sort(candidates.begin(), candidates.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });

    // Take top N
    std::vector<CAddress> result;
    result.reserve(maxAddresses);
    for (size_t i = 0; i < maxAddresses && i < candidates.size(); i++) {
        result.push_back(candidates[i].second);
    }

    return result;
}

void AddrMan::Clear()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    m_mapAddr.clear();
    m_nNew = 0;
    m_nTried = 0;

    for (auto& bucket : m_newBuckets) {
        bucket.fill(0);
    }
    for (auto& bucket : m_triedBuckets) {
        bucket.fill(0);
    }
}

size_t AddrMan::Size() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_mapAddr.size();
}

size_t AddrMan::SizeNew() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_nNew;
}

size_t AddrMan::SizeTried() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_nTried;
}

bool AddrMan::Contains(const CService& addr) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if key is initialized
    if (!m_keySet) return false;

    // SECURITY: GetAddrKey is const-safe, no const_cast needed
    uint64_t addrKey = GetAddrKey(addr);
    return m_mapAddr.find(addrKey) != m_mapAddr.end();
}

std::optional<AddrInfo> AddrMan::GetInfo(const CService& addr) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_keySet) return std::nullopt;

    // SECURITY: GetAddrKey is const-safe, no const_cast needed
    uint64_t addrKey = GetAddrKey(addr);
    auto it = m_mapAddr.find(addrKey);
    if (it == m_mapAddr.end()) {
        return std::nullopt;
    }

    return it->second;
}

bool AddrMan::Remove(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    EnsureKey();

    uint64_t addrKey = GetAddrKey(addr);
    auto it = m_mapAddr.find(addrKey);
    if (it == m_mapAddr.end()) {
        return false;
    }

    AddrInfo& info = it->second;

    // Remove from bucket
    if (info.fInTried) {
        for (auto& bucket : m_triedBuckets) {
            for (auto& slot : bucket) {
                if (slot == addrKey) {
                    slot = 0;
                    m_nTried--;
                    break;
                }
            }
        }
    } else {
        for (auto& bucket : m_newBuckets) {
            for (auto& slot : bucket) {
                if (slot == addrKey) {
                    slot = 0;
                    m_nNew--;
                    break;
                }
            }
        }
    }

    m_mapAddr.erase(it);
    return true;
}

bool AddrMan::Save() const
{
    if (m_config.dataDir.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);

    std::string path = m_config.dataDir + "/" + ADDRMAN_FILENAME;
    std::string tmpPath = path + ".tmp";

    std::ofstream file(tmpPath, std::ios::binary);
    if (!file) {
        return false;
    }

    try {
        // Write header
        file.write(reinterpret_cast<const char*>(&ADDRMAN_VERSION), sizeof(ADDRMAN_VERSION));

        // Write key
        file.write(reinterpret_cast<const char*>(m_key.data()), m_key.size());

        // Write address count
        uint64_t count = m_mapAddr.size();
        file.write(reinterpret_cast<const char*>(&count), sizeof(count));

        // Write addresses
        DataStream ss;
        for (const auto& [key, info] : m_mapAddr) {
            ss.clear();
            ::Serialize(ss, key);
            ::Serialize(ss, info);
            file.write(reinterpret_cast<const char*>(ss.data()), ss.size());
        }

        // Write bucket tables (NEW)
        for (const auto& bucket : m_newBuckets) {
            file.write(reinterpret_cast<const char*>(bucket.data()),
                       bucket.size() * sizeof(uint64_t));
        }

        // Write bucket tables (TRIED)
        for (const auto& bucket : m_triedBuckets) {
            file.write(reinterpret_cast<const char*>(bucket.data()),
                       bucket.size() * sizeof(uint64_t));
        }

        file.close();

        // Atomic rename
        std::rename(tmpPath.c_str(), path.c_str());

        return true;
    } catch (...) {
        return false;
    }
}

bool AddrMan::Load()
{
    if (m_config.dataDir.empty()) {
        return false;
    }

    std::string path = m_config.dataDir + "/" + ADDRMAN_FILENAME;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);

    try {
        // Clear existing data
        m_mapAddr.clear();
        m_nNew = 0;
        m_nTried = 0;

        // Read header
        uint8_t version;
        file.read(reinterpret_cast<char*>(&version), sizeof(version));
        if (version != ADDRMAN_VERSION) {
            return false;
        }

        // Read key
        file.read(reinterpret_cast<char*>(m_key.data()), m_key.size());
        m_keySet = true;

        // Read address count
        uint64_t count;
        file.read(reinterpret_cast<char*>(&count), sizeof(count));

        if (count > m_config.nMaxAddresses) {
            return false;
        }

        // Read addresses
        std::vector<uint8_t> buffer(1024 * 10); // 10KB buffer for each entry
        for (uint64_t i = 0; i < count; i++) {
            // Read key
            uint64_t addrKey;
            file.read(reinterpret_cast<char*>(&addrKey), sizeof(addrKey));

            // Read AddrInfo
            AddrInfo info;

            // Read CAddress
            uint32_t time32;
            file.read(reinterpret_cast<char*>(&time32), sizeof(time32));
            info.addr.nTime = time32;
            file.read(reinterpret_cast<char*>(&info.addr.nServices), sizeof(info.addr.nServices));

            // Read network address
            uint8_t netType;
            file.read(reinterpret_cast<char*>(&netType), sizeof(netType));
            std::vector<uint8_t> addrBytes;

            // Read addr bytes with compact size
            uint8_t addrLen;
            file.read(reinterpret_cast<char*>(&addrLen), sizeof(addrLen));
            addrBytes.resize(addrLen);
            if (addrLen > 0) {
                file.read(reinterpret_cast<char*>(addrBytes.data()), addrLen);
            }

            // Set address based on network type
            if (netType == static_cast<uint8_t>(Network::IPV4) && addrBytes.size() >= 4) {
                std::array<uint8_t, 4> ipv4;
                std::copy_n(addrBytes.begin(), 4, ipv4.begin());
                info.addr.SetIPv4(ipv4);
            } else if (netType == static_cast<uint8_t>(Network::IPV6) && addrBytes.size() >= 16) {
                std::array<uint8_t, 16> ipv6;
                std::copy_n(addrBytes.begin(), 16, ipv6.begin());
                info.addr.SetIPv6(ipv6);
            }

            // Read port
            uint16_t port;
            file.read(reinterpret_cast<char*>(&port), sizeof(port));
            info.addr.SetPort(port);

            // Read source info
            file.read(reinterpret_cast<char*>(&netType), sizeof(netType));
            file.read(reinterpret_cast<char*>(&addrLen), sizeof(addrLen));
            addrBytes.resize(addrLen);
            if (addrLen > 0) {
                file.read(reinterpret_cast<char*>(addrBytes.data()), addrLen);
            }

            if (netType == static_cast<uint8_t>(Network::IPV4) && addrBytes.size() >= 4) {
                std::array<uint8_t, 4> ipv4;
                std::copy_n(addrBytes.begin(), 4, ipv4.begin());
                info.source.SetIPv4(ipv4);
            } else if (netType == static_cast<uint8_t>(Network::IPV6) && addrBytes.size() >= 16) {
                std::array<uint8_t, 16> ipv6;
                std::copy_n(addrBytes.begin(), 16, ipv6.begin());
                info.source.SetIPv6(ipv6);
            }

            // Read remaining fields
            uint8_t srcType;
            file.read(reinterpret_cast<char*>(&srcType), sizeof(srcType));
            info.sourceType = static_cast<AddrSource>(srcType);

            file.read(reinterpret_cast<char*>(&info.nLastSuccess), sizeof(info.nLastSuccess));
            file.read(reinterpret_cast<char*>(&info.nLastTry), sizeof(info.nLastTry));
            file.read(reinterpret_cast<char*>(&info.nAttempts), sizeof(info.nAttempts));
            file.read(reinterpret_cast<char*>(&info.nRefCount), sizeof(info.nRefCount));

            uint8_t inTried;
            file.read(reinterpret_cast<char*>(&inTried), sizeof(inTried));
            info.fInTried = (inTried != 0);

            m_mapAddr[addrKey] = info;

            if (info.fInTried) {
                m_nTried++;
            } else {
                m_nNew++;
            }
        }

        // Read bucket tables (NEW)
        for (auto& bucket : m_newBuckets) {
            file.read(reinterpret_cast<char*>(bucket.data()),
                      bucket.size() * sizeof(uint64_t));
        }

        // Read bucket tables (TRIED)
        for (auto& bucket : m_triedBuckets) {
            file.read(reinterpret_cast<char*>(bucket.data()),
                      bucket.size() * sizeof(uint64_t));
        }

        return true;
    } catch (...) {
        // Reset on failure
        m_mapAddr.clear();
        m_nNew = 0;
        m_nTried = 0;
        for (auto& bucket : m_newBuckets) bucket.fill(0);
        for (auto& bucket : m_triedBuckets) bucket.fill(0);
        return false;
    }
}

AddrMan::Stats AddrMan::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    Stats stats;
    stats.nNew = m_nNew;
    stats.nTried = m_nTried;
    stats.nTotal = m_mapAddr.size();

    // Count non-empty buckets
    for (const auto& bucket : m_newBuckets) {
        bool hasEntry = false;
        for (uint64_t key : bucket) {
            if (key != 0) {
                hasEntry = true;
                break;
            }
        }
        if (hasEntry) stats.nNewBuckets++;
    }

    for (const auto& bucket : m_triedBuckets) {
        bool hasEntry = false;
        for (uint64_t key : bucket) {
            if (key != 0) {
                hasEntry = true;
                break;
            }
        }
        if (hasEntry) stats.nTriedBuckets++;
    }

    stats.asmapEnabled = !m_asmap.empty();

    return stats;
}

std::map<Network, AddrMan::NetworkStats> AddrMan::GetNetworkStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::map<Network, NetworkStats> result;

    // Initialize stats for all network types
    result[Network::IPV4] = NetworkStats{};
    result[Network::IPV6] = NetworkStats{};
    result[Network::ONION] = NetworkStats{};
    result[Network::I2P] = NetworkStats{};
    result[Network::CJDNS] = NetworkStats{};

    // Iterate through all addresses and classify by network
    for (const auto& [addrKey, info] : m_mapAddr) {
        Network netType = info.addr.GetNetwork();

        // Skip internal/unroutable addresses
        if (netType == Network::INTERNAL || netType == Network::UNROUTABLE) {
            continue;
        }

        auto& stats = result[netType];
        stats.nTotal++;

        if (info.fInTried) {
            stats.nTried++;
        } else {
            stats.nNew++;
        }
    }

    return result;
}

void AddrMan::SetASMap(std::vector<bool> asmap)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_asmap = std::move(asmap);
}

bool AddrMan::HasASMap() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return !m_asmap.empty();
}

uint32_t AddrMan::GetMappedAS(const CNetAddr& addr) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_asmap.empty()) {
        return 0;
    }

    // Privacy networks don't have AS numbers
    if (addr.IsTor() || addr.IsI2P()) {
        return 0;
    }

    std::vector<bool> ip = ASMap::AddressToBits(addr);
    if (ip.empty()) {
        return 0;
    }

    return ASMap::Interpret(m_asmap, ip);
}

} // namespace net
