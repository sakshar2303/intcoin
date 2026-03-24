// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_DNSSEEDS_H
#define INTCOIN_NET_DNSSEEDS_H

#include <net/netaddress.h>
#include <net/params.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace net {

/**
 * DNS lookup timeout per seed.
 */
constexpr std::chrono::seconds DNS_LOOKUP_TIMEOUT{10};

/**
 * Maximum addresses to return from DNS seeds.
 */
constexpr size_t MAX_DNS_ADDRESSES = 256;

/**
 * DNS Seeder - Resolves DNS seed hostnames to peer addresses.
 *
 * Thread Safety: All public methods are thread-safe.
 *
 * Usage:
 *   DNSSeeder seeder;
 *   if (seeder.Initialize(ChainType::MAINNET)) {
 *       auto addresses = seeder.LookupSeeds();
 *       for (const auto& addr : addresses) {
 *           connectionManager.AddAddressToTry(addr);
 *       }
 *   }
 */
class DNSSeeder {
public:
    /**
     * Create a DNS seeder (uninitialized).
     */
    DNSSeeder() = default;

    /**
     * Destructor - ensures async operations are stopped.
     */
    ~DNSSeeder();

    // Non-copyable
    DNSSeeder(const DNSSeeder&) = delete;
    DNSSeeder& operator=(const DNSSeeder&) = delete;

    /**
     * Initialize the seeder for a specific network.
     *
     * @param chain  Network type (MAINNET, TESTNET, SIGNET, REGTEST)
     * @return true if initialization succeeded
     */
    bool Initialize(ChainType chain);

    /**
     * Check if seeder is initialized.
     */
    bool IsInitialized() const { return m_initialized.load(); }

    /**
     * Get the chain type.
     */
    ChainType GetChainType() const { return m_chainType; }

    /**
     * Get the default port for the chain.
     */
    uint16_t GetDefaultPort() const { return m_defaultPort; }

    /**
     * Get the list of DNS seed hostnames.
     */
    std::vector<std::string> GetSeedHostnames() const;

    /**
     * Perform synchronous DNS lookup on all seeds.
     *
     * This will resolve all configured DNS seeds and return
     * the discovered addresses. Addresses are randomized.
     *
     * @return Vector of discovered CService addresses with default port
     */
    std::vector<CService> LookupSeeds();

    /**
     * Perform DNS lookup on a single seed hostname.
     *
     * @param hostname  DNS seed hostname to resolve
     * @return Vector of discovered addresses
     */
    std::vector<CService> LookupSeed(const std::string& hostname);

    /**
     * Perform asynchronous DNS lookup on all seeds.
     *
     * The callback will be invoked from a background thread
     * when the lookup completes.
     *
     * @param callback  Function to call with results
     */
    void LookupSeedsAsync(std::function<void(const std::vector<CService>&)> callback);

    /**
     * Stop any pending async lookups.
     */
    void Stop();

    /**
     * Check if async lookup is in progress.
     */
    bool IsLookupInProgress() const { return m_lookupInProgress.load(); }

    /**
     * Get statistics.
     */
    struct Stats {
        size_t totalLookups{0};
        size_t successfulLookups{0};
        size_t totalAddressesFound{0};
        std::chrono::steady_clock::time_point lastLookup;
    };
    Stats GetStats() const;

private:
    // Configuration
    std::atomic<bool> m_initialized{false};
    ChainType m_chainType{ChainType::MAINNET};
    uint16_t m_defaultPort{2210};
    std::vector<std::string> m_seedHostnames;

    // State
    std::atomic<bool> m_stopping{false};
    std::atomic<bool> m_lookupInProgress{false};
    std::thread m_lookupThread;
    mutable std::mutex m_mutex;

    // Statistics
    mutable std::mutex m_statsMutex;
    Stats m_stats;

    /**
     * Resolve a hostname to IP addresses using getaddrinfo.
     *
     * @param hostname  Hostname to resolve
     * @param addresses  Output vector for discovered addresses
     * @return true if at least one address was resolved
     */
    bool ResolveHostname(const std::string& hostname, std::vector<CService>& addresses);

    /**
     * Shuffle addresses to spread load across seeds.
     */
    void ShuffleAddresses(std::vector<CService>& addresses);
};

} // namespace net

#endif // INTCOIN_NET_DNSSEEDS_H
