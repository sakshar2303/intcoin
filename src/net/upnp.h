// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_UPNP_H
#define INTCOIN_NET_UPNP_H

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
 * UPnP result codes.
 */
enum class UpnpResult {
    SUCCESS = 0,
    NOT_INITIALIZED,
    NO_IGD_FOUND,           // No Internet Gateway Device found
    IGD_NOT_CONNECTED,      // IGD found but not connected to WAN
    UNSUPPORTED,            // UPnP not supported
    MAPPING_FAILED,         // Port mapping request failed
    MAPPING_EXISTS,         // Mapping already exists (may be ours)
    MAPPING_CONFLICT,       // Mapping exists for different host
    NETWORK_ERROR,
    TIMEOUT,
    INVALID_RESPONSE,
    INVALID_ARGS,
    ACTION_NOT_AUTHORIZED,  // Router rejected action
    NO_SUCH_ENTRY,          // Mapping doesn't exist (for delete)
};

/**
 * Convert result to string.
 */
const char* UpnpResultString(UpnpResult result);

/**
 * UPnP protocol type.
 */
enum class UpnpProtocol {
    TCP,
    UDP,
};

/**
 * UPnP port mapping information.
 */
struct UpnpMapping {
    uint16_t internalPort;
    uint16_t externalPort;
    std::string internalClient;  // Internal IP address
    UpnpProtocol protocol;
    std::string description;
    uint32_t leaseDuration;      // 0 = permanent (until reboot)
    bool enabled;

    std::chrono::steady_clock::time_point createdAt;
    std::chrono::steady_clock::time_point expiresAt;  // Only if leaseDuration > 0

    bool IsExpired() const {
        if (leaseDuration == 0) return false;  // Permanent
        return std::chrono::steady_clock::now() >= expiresAt;
    }

    bool NeedsRenewal(uint32_t renewBeforeSeconds = 120) const {
        if (leaseDuration == 0) return false;  // Permanent
        auto renewAt = expiresAt - std::chrono::seconds(renewBeforeSeconds);
        return std::chrono::steady_clock::now() >= renewAt;
    }
};

/**
 * IGD (Internet Gateway Device) information.
 */
struct IgdInfo {
    std::string deviceUrl;       // Device description URL
    std::string serviceUrl;      // WANIPConnection or WANPPPConnection URL
    std::string serviceType;     // Service URN
    std::string controlUrl;      // Control URL for SOAP actions
    std::string friendlyName;    // Human-readable device name
    std::string manufacturer;
    std::string modelName;
    std::string localAddress;    // Our local address to this device
    bool isConnected{false};     // WAN connection status
};

/**
 * UPnP configuration.
 */
struct UpnpConfig {
    bool enabled{false};              // Enable UPnP
    uint32_t discoveryTimeout{3000};  // SSDP discovery timeout (ms)
    uint32_t requestTimeout{5000};    // SOAP request timeout (ms)
    uint32_t renewalInterval{1200};   // Check/renew mappings (seconds)
    uint32_t leaseDuration{0};        // 0 = permanent (recommended)
    std::string description{"INTcoin"}; // Mapping description
    bool preferPermanent{true};       // Prefer permanent mappings
};

/**
 * UPnP client for automatic port mapping via IGD.
 *
 * UPnP IGD (Internet Gateway Device) allows automatic port forwarding
 * configuration on compatible routers. This is more widely supported
 * than NAT-PMP but more complex.
 *
 * Discovery uses SSDP (Simple Service Discovery Protocol) over UDP
 * multicast to find IGD devices on the local network.
 *
 * Port mapping uses SOAP (Simple Object Access Protocol) over HTTP
 * to communicate with the IGD's WANIPConnection or WANPPPConnection
 * service.
 *
 * Usage:
 * @code
 * UpnpConfig config;
 * config.enabled = true;
 *
 * UpnpClient client(config);
 * if (client.Initialize() == UpnpResult::SUCCESS) {
 *     UpnpMapping mapping;
 *     if (client.AddMapping(2210, 2210, UpnpProtocol::TCP, mapping) == UpnpResult::SUCCESS) {
 *         std::cout << "Mapped port " << mapping.externalPort << std::endl;
 *     }
 *
 *     client.StartRenewalThread();
 *     // ... run application ...
 *     client.StopRenewalThread();
 *     client.RemoveAllMappings();
 * }
 * @endcode
 */
class UpnpClient {
public:
    using MappingCallback = std::function<void(const UpnpMapping&, UpnpResult)>;

    /**
     * Create UPnP client.
     *
     * @param config  Configuration options
     */
    explicit UpnpClient(const UpnpConfig& config);
    ~UpnpClient();

    // Non-copyable
    UpnpClient(const UpnpClient&) = delete;
    UpnpClient& operator=(const UpnpClient&) = delete;

    /**
     * Initialize the client.
     *
     * Performs SSDP discovery to find an Internet Gateway Device.
     *
     * @return SUCCESS on success, error code otherwise
     */
    UpnpResult Initialize();

    /**
     * Check if initialized.
     */
    bool IsInitialized() const { return m_initialized; }

    /**
     * Check if UPnP is supported (IGD found and connected).
     */
    bool IsSupported() const { return m_supported; }

    /**
     * Get discovered IGD information.
     */
    const IgdInfo& GetIgdInfo() const { return m_igd; }

    /**
     * Get the external (public) IP address.
     *
     * @param[out] address  External IP address
     * @return SUCCESS on success
     */
    UpnpResult GetExternalAddress(std::string& address);

    /**
     * Add a port mapping.
     *
     * @param internalPort  Local port to map
     * @param externalPort  External port (same as internal recommended)
     * @param protocol      TCP or UDP
     * @param[out] mapping  Resulting mapping information
     * @return SUCCESS on success
     */
    UpnpResult AddMapping(
        uint16_t internalPort,
        uint16_t externalPort,
        UpnpProtocol protocol,
        UpnpMapping& mapping);

    /**
     * Remove a port mapping.
     *
     * @param externalPort  External port
     * @param protocol      Protocol
     * @return SUCCESS on success, NO_SUCH_ENTRY if not found
     */
    UpnpResult RemoveMapping(uint16_t externalPort, UpnpProtocol protocol);

    /**
     * Remove all active mappings created by this client.
     */
    void RemoveAllMappings();

    /**
     * Check if a specific port mapping exists.
     *
     * @param externalPort  External port to check
     * @param protocol      Protocol
     * @param[out] mapping  Existing mapping info if found
     * @return SUCCESS if exists, NO_SUCH_ENTRY if not
     */
    UpnpResult GetSpecificMapping(uint16_t externalPort, UpnpProtocol protocol, UpnpMapping& mapping);

    /**
     * Get all active mappings (ours only).
     */
    std::vector<UpnpMapping> GetMappings() const;

    /**
     * Renew all active mappings.
     *
     * @return Number of successfully renewed mappings
     */
    size_t RenewMappings();

    /**
     * Start background renewal thread.
     */
    void StartRenewalThread();

    /**
     * Stop background renewal thread.
     */
    void StopRenewalThread();

    /**
     * Check if renewal thread is running.
     */
    bool IsRenewalThreadRunning() const { return m_renewalRunning; }

    /**
     * Set callback for mapping events.
     */
    void SetCallback(MappingCallback callback) { m_callback = std::move(callback); }

private:
    // SSDP discovery
    UpnpResult DiscoverIgd();
    UpnpResult ParseSsdpResponse(const std::string& response, std::string& location);

    // Device description parsing
    UpnpResult FetchDeviceDescription(const std::string& url);
    UpnpResult ParseDeviceDescription(const std::string& xml);

    // SOAP actions
    UpnpResult SoapAction(const std::string& action, const std::string& args, std::string& response);
    UpnpResult ParseExternalIpResponse(const std::string& response, std::string& ip);
    UpnpResult ParseAddMappingResponse(const std::string& response);
    UpnpResult ParseGetMappingResponse(const std::string& response, UpnpMapping& mapping);

    // HTTP helpers
    UpnpResult HttpGet(const std::string& url, std::string& response);
    UpnpResult HttpPost(const std::string& url, const std::string& body,
                        const std::string& soapAction, std::string& response);

    // Renewal
    void RenewalLoop();
    void NotifyCallback(const UpnpMapping& mapping, UpnpResult result);

    // Configuration
    UpnpConfig m_config;

    // State
    bool m_initialized{false};
    bool m_supported{false};
    IgdInfo m_igd;
    std::string m_externalAddress;
    std::string m_localAddress;

    // Active mappings (created by us)
    mutable std::mutex m_mappingsMutex;
    std::vector<UpnpMapping> m_mappings;

    // Renewal thread
    std::atomic<bool> m_renewalRunning{false};
    std::thread m_renewalThread;

    // Callback
    MappingCallback m_callback;
};

/**
 * Protocol string for SOAP requests.
 */
inline const char* UpnpProtocolString(UpnpProtocol protocol) {
    return protocol == UpnpProtocol::TCP ? "TCP" : "UDP";
}

/**
 * Format mapping for display.
 */
std::string FormatUpnpMapping(const UpnpMapping& mapping);

/**
 * SSDP multicast address and port.
 */
static constexpr const char* SSDP_MULTICAST_ADDR = "239.255.255.250";
static constexpr uint16_t SSDP_PORT = 1900;

/**
 * UPnP service types we look for.
 */
static constexpr const char* UPNP_WANIP_SERVICE = "urn:schemas-upnp-org:service:WANIPConnection:1";
static constexpr const char* UPNP_WANPPP_SERVICE = "urn:schemas-upnp-org:service:WANPPPConnection:1";
static constexpr const char* UPNP_IGD_DEVICE = "urn:schemas-upnp-org:device:InternetGatewayDevice:1";

} // namespace net

#endif // INTCOIN_NET_UPNP_H
