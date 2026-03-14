// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_NATPMP_H
#define INTCOIN_NET_NATPMP_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace net {

/**
 * NAT-PMP result codes.
 */
enum class NatPmpResult {
    SUCCESS = 0,
    NOT_INITIALIZED,
    GATEWAY_NOT_FOUND,
    GATEWAY_UNREACHABLE,
    UNSUPPORTED,
    MAPPING_FAILED,
    NETWORK_ERROR,
    TIMEOUT,
    INVALID_RESPONSE,
    REFUSED,
};

/**
 * Convert result to string.
 */
const char* NatPmpResultString(NatPmpResult result);

/**
 * Port mapping protocol.
 */
enum class Protocol {
    UDP = 0,
    TCP = 1,
};

/**
 * Active port mapping.
 */
struct PortMapping {
    uint16_t internalPort;
    uint16_t externalPort;
    Protocol protocol;
    uint32_t lifetime;  // Seconds remaining
    std::chrono::steady_clock::time_point createdAt;
    std::chrono::steady_clock::time_point expiresAt;

    bool IsExpired() const {
        return std::chrono::steady_clock::now() >= expiresAt;
    }

    bool NeedsRenewal(uint32_t renewBeforeSeconds = 60) const {
        auto renewAt = expiresAt - std::chrono::seconds(renewBeforeSeconds);
        return std::chrono::steady_clock::now() >= renewAt;
    }
};

/**
 * NAT-PMP configuration.
 */
struct NatPmpConfig {
    bool enabled{false};              // Enable NAT-PMP
    std::string gatewayAddress;       // Explicit gateway (empty = auto-discover)
    uint32_t defaultLifetime{3600};   // Default mapping lifetime (seconds)
    uint32_t renewalMargin{120};      // Renew this many seconds before expiry
    uint32_t discoveryTimeout{2000};  // Gateway discovery timeout (ms)
    uint32_t requestTimeout{5000};    // Request timeout (ms)
    uint32_t maxRetries{3};           // Max retry attempts
};

/**
 * NAT-PMP client for automatic port mapping.
 *
 * NAT-PMP (RFC 6886) allows clients behind a NAT firewall to request
 * port forwarding from the gateway. This is simpler than UPnP and
 * supported by many routers.
 *
 * Usage:
 * @code
 * NatPmpConfig config;
 * config.enabled = true;
 *
 * NatPmpClient client(config);
 * if (client.Initialize() == NatPmpResult::SUCCESS) {
 *     PortMapping mapping;
 *     if (client.AddMapping(2210, 2210, Protocol::TCP, mapping) == NatPmpResult::SUCCESS) {
 *         std::cout << "Mapped external port " << mapping.externalPort << std::endl;
 *     }
 *
 *     // Start background renewal thread
 *     client.StartRenewalThread();
 *
 *     // ... run application ...
 *
 *     client.StopRenewalThread();
 *     client.RemoveAllMappings();
 * }
 * @endcode
 */
class NatPmpClient {
public:
    using MappingCallback = std::function<void(const PortMapping&, NatPmpResult)>;

    /**
     * Create NAT-PMP client.
     *
     * @param config  Configuration options
     */
    explicit NatPmpClient(const NatPmpConfig& config);
    ~NatPmpClient();

    // Non-copyable
    NatPmpClient(const NatPmpClient&) = delete;
    NatPmpClient& operator=(const NatPmpClient&) = delete;

    /**
     * Initialize the client.
     *
     * Discovers the NAT gateway if not explicitly configured.
     *
     * @return SUCCESS on success, error code otherwise
     */
    NatPmpResult Initialize();

    /**
     * Check if initialized.
     */
    bool IsInitialized() const { return initialized_; }

    /**
     * Check if NAT-PMP is supported by the gateway.
     */
    bool IsSupported() const { return supported_; }

    /**
     * Get the discovered/configured gateway address.
     */
    const std::string& GetGatewayAddress() const { return gatewayAddress_; }

    /**
     * Get the external (public) IP address.
     *
     * @param[out] address  External IP address
     * @return SUCCESS on success
     */
    NatPmpResult GetExternalAddress(std::string& address);

    /**
     * Add a port mapping.
     *
     * @param internalPort  Local port to map
     * @param externalPort  Requested external port (0 = any)
     * @param protocol      UDP or TCP
     * @param[out] mapping  Resulting mapping information
     * @param lifetime      Requested lifetime in seconds (0 = default)
     * @return SUCCESS on success
     */
    NatPmpResult AddMapping(
        uint16_t internalPort,
        uint16_t externalPort,
        Protocol protocol,
        PortMapping& mapping,
        uint32_t lifetime = 0);

    /**
     * Remove a port mapping.
     *
     * @param internalPort  Local port
     * @param protocol      Protocol
     * @return SUCCESS on success
     */
    NatPmpResult RemoveMapping(uint16_t internalPort, Protocol protocol);

    /**
     * Remove all active mappings.
     */
    void RemoveAllMappings();

    /**
     * Renew all active mappings.
     *
     * @return Number of successfully renewed mappings
     */
    size_t RenewMappings();

    /**
     * Get all active mappings.
     */
    std::vector<PortMapping> GetMappings() const;

    /**
     * Start background renewal thread.
     *
     * The thread periodically checks mappings and renews them
     * before they expire.
     */
    void StartRenewalThread();

    /**
     * Stop background renewal thread.
     */
    void StopRenewalThread();

    /**
     * Check if renewal thread is running.
     */
    bool IsRenewalThreadRunning() const { return renewalRunning_; }

    /**
     * Set callback for mapping events.
     */
    void SetCallback(MappingCallback callback) { callback_ = std::move(callback); }

private:
    NatPmpResult DiscoverGateway();
    NatPmpResult SendRequest(const std::vector<uint8_t>& request, std::vector<uint8_t>& response);
    NatPmpResult ParseMappingResponse(const std::vector<uint8_t>& response, PortMapping& mapping);
    void RenewalLoop();
    void NotifyCallback(const PortMapping& mapping, NatPmpResult result);

    // Configuration
    NatPmpConfig config_;

    // State
    bool initialized_{false};
    bool supported_{false};
    std::string gatewayAddress_;
    std::string externalAddress_;
    int socket_{-1};

    // Active mappings
    mutable std::mutex mappingsMutex_;
    std::vector<PortMapping> mappings_;

    // Renewal thread
    std::atomic<bool> renewalRunning_{false};
    std::thread renewalThread_;

    // Callback
    MappingCallback callback_;
};

/**
 * Discover default gateway address.
 *
 * @param[out] gateway  Gateway IP address
 * @return true if found
 */
bool DiscoverDefaultGateway(std::string& gateway);

/**
 * Format port mapping for display.
 */
std::string FormatMapping(const PortMapping& mapping);

} // namespace net

#endif // INTCOIN_NET_NATPMP_H
