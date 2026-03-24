// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/dnsseeds.h>

#include <util/logging.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <random>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <netdb.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <unistd.h>
#include <fcntl.h>
#endif

namespace net {

DNSSeeder::~DNSSeeder()
{
    Stop();
}

bool DNSSeeder::Initialize(ChainType chain)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized.load()) {
        return true;
    }

    m_chainType = chain;
    const ChainParams& params = GetChainParams(chain);

    m_defaultPort = params.nDefaultPort;
    m_seedHostnames = params.vSeeds;

    if (m_seedHostnames.empty()) {
        // REGTEST has no DNS seeds, this is expected
        if (chain == ChainType::REGTEST) {
            m_initialized.store(true);
            return true;
        }
        logging::GetLogger().Warning(logging::Category::NET, "dnsseeds.cpp:Initialize",
            "No DNS seeds configured for " + params.networkName);
    }

    m_initialized.store(true);
    return true;
}

std::vector<std::string> DNSSeeder::GetSeedHostnames() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_seedHostnames;
}

std::vector<CService> DNSSeeder::LookupSeeds()
{
    if (!m_initialized.load()) {
        logging::GetLogger().Error(logging::Category::NET, "dnsseeds.cpp:LookupSeeds",
            "DNSSeeder not initialized");
        return {};
    }

    std::vector<std::string> seeds;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        seeds = m_seedHostnames;
    }

    if (seeds.empty()) {
        return {};
    }

    // Randomize seed order to spread load
    {
        std::random_device rd;
        std::mt19937 g(rd());
        std::shuffle(seeds.begin(), seeds.end(), g);
    }

    std::vector<CService> allAddresses;

    for (const auto& hostname : seeds) {
        if (m_stopping.load()) {
            break;
        }

        std::vector<CService> addresses;
        if (ResolveHostname(hostname, addresses)) {
            logging::GetLogger().Debug(logging::Category::NET, "dnsseeds.cpp:LookupSeeds",
                "Resolved " + std::to_string(addresses.size()) + " addresses from " + hostname);

            // Update stats
            {
                std::lock_guard<std::mutex> lock(m_statsMutex);
                m_stats.successfulLookups++;
                m_stats.totalAddressesFound += addresses.size();
            }

            allAddresses.insert(allAddresses.end(), addresses.begin(), addresses.end());
        } else {
            logging::GetLogger().Debug(logging::Category::NET, "dnsseeds.cpp:LookupSeeds",
                "Failed to resolve " + hostname);
        }

        // Update total lookups
        {
            std::lock_guard<std::mutex> lock(m_statsMutex);
            m_stats.totalLookups++;
            m_stats.lastLookup = std::chrono::steady_clock::now();
        }
    }

    // Remove duplicates
    std::sort(allAddresses.begin(), allAddresses.end());
    allAddresses.erase(std::unique(allAddresses.begin(), allAddresses.end()), allAddresses.end());

    // Shuffle to randomize connection order
    ShuffleAddresses(allAddresses);

    // Limit to max addresses
    if (allAddresses.size() > MAX_DNS_ADDRESSES) {
        allAddresses.resize(MAX_DNS_ADDRESSES);
    }

    logging::GetLogger().Info(logging::Category::NET, "dnsseeds.cpp:LookupSeeds",
        "Total unique addresses discovered: " + std::to_string(allAddresses.size()));

    return allAddresses;
}

std::vector<CService> DNSSeeder::LookupSeed(const std::string& hostname)
{
    if (!m_initialized.load()) {
        return {};
    }

    std::vector<CService> addresses;
    if (ResolveHostname(hostname, addresses)) {
        // Update stats
        std::lock_guard<std::mutex> lock(m_statsMutex);
        m_stats.totalLookups++;
        m_stats.successfulLookups++;
        m_stats.totalAddressesFound += addresses.size();
        m_stats.lastLookup = std::chrono::steady_clock::now();
    } else {
        std::lock_guard<std::mutex> lock(m_statsMutex);
        m_stats.totalLookups++;
        m_stats.lastLookup = std::chrono::steady_clock::now();
    }

    return addresses;
}

void DNSSeeder::LookupSeedsAsync(std::function<void(const std::vector<CService>&)> callback)
{
    if (!m_initialized.load()) {
        if (callback) {
            callback({});
        }
        return;
    }

    // If lookup already in progress, don't start another
    bool expected = false;
    if (!m_lookupInProgress.compare_exchange_strong(expected, true)) {
        logging::GetLogger().Debug(logging::Category::NET, "dnsseeds.cpp:LookupSeedsAsync",
            "DNS lookup already in progress");
        return;
    }

    // Wait for any previous thread to finish
    if (m_lookupThread.joinable()) {
        m_lookupThread.join();
    }

    m_stopping.store(false);

    m_lookupThread = std::thread([this, callback]() {
        std::vector<CService> results = LookupSeeds();

        m_lookupInProgress.store(false);

        if (callback && !m_stopping.load()) {
            callback(results);
        }
    });
}

void DNSSeeder::Stop()
{
    m_stopping.store(true);

    if (m_lookupThread.joinable()) {
        m_lookupThread.join();
    }

    m_lookupInProgress.store(false);
}

DNSSeeder::Stats DNSSeeder::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_statsMutex);
    return m_stats;
}

bool DNSSeeder::ResolveHostname(const std::string& hostname, std::vector<CService>& addresses)
{
    addresses.clear();

    struct addrinfo hints;
    struct addrinfo* result = nullptr;

    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;      // Allow IPv4 or IPv6
    hints.ai_socktype = SOCK_STREAM;  // TCP
    hints.ai_flags = AI_ADDRCONFIG;   // Only return addresses we can use

    // Convert port to string for getaddrinfo
    std::string portStr = std::to_string(m_defaultPort);

    int ret = getaddrinfo(hostname.c_str(), portStr.c_str(), &hints, &result);
    if (ret != 0) {
        logging::GetLogger().Debug(logging::Category::NET, "dnsseeds.cpp:ResolveHostname",
            "getaddrinfo failed for " + hostname + ": " + std::string(gai_strerror(ret)));
        return false;
    }

    // Iterate through all returned addresses
    for (struct addrinfo* rp = result; rp != nullptr; rp = rp->ai_next) {
        if (m_stopping.load()) {
            break;
        }

        CService service;

        if (rp->ai_family == AF_INET) {
            // IPv4
            struct sockaddr_in* addr4 = reinterpret_cast<struct sockaddr_in*>(rp->ai_addr);
            std::array<uint8_t, 4> ipv4;
            std::memcpy(ipv4.data(), &addr4->sin_addr, 4);

            CNetAddr netAddr;
            netAddr.SetIPv4(ipv4);
            service = CService(netAddr, m_defaultPort);

        } else if (rp->ai_family == AF_INET6) {
            // IPv6
            struct sockaddr_in6* addr6 = reinterpret_cast<struct sockaddr_in6*>(rp->ai_addr);
            std::array<uint8_t, 16> ipv6;
            std::memcpy(ipv6.data(), &addr6->sin6_addr, 16);

            CNetAddr netAddr;
            netAddr.SetIPv6(ipv6);
            service = CService(netAddr, m_defaultPort);

        } else {
            // Unknown address family, skip
            continue;
        }

        // Only add valid, routable addresses
        if (service.IsValid() && service.IsRoutable()) {
            addresses.push_back(service);
        }
    }

    freeaddrinfo(result);

    return !addresses.empty();
}

void DNSSeeder::ShuffleAddresses(std::vector<CService>& addresses)
{
    if (addresses.size() <= 1) {
        return;
    }

    std::random_device rd;
    std::mt19937 g(rd());
    std::shuffle(addresses.begin(), addresses.end(), g);
}

} // namespace net
