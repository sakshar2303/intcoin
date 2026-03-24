// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_PCP_H
#define INTCOIN_NET_PCP_H

/**
 * Port Control Protocol (PCP) - RFC 6887
 *
 * PCP is the successor to NAT-PMP (RFC 6886) and provides:
 * - IPv4 and IPv6 support
 * - Mapping nonces for secure renewal
 * - Third-party mappings
 * - More detailed result codes
 * - Filter options for incoming traffic
 *
 * PCP uses UDP port 5351 (same as NAT-PMP).
 */

#include <net/netaddress.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace net {

// ============================================================================
// PCP Constants
// ============================================================================

//! PCP protocol version
inline constexpr uint8_t PCP_VERSION = 2;

//! NAT-PMP protocol version (for fallback)
inline constexpr uint8_t NATPMP_VERSION = 0;

//! PCP/NAT-PMP port
inline constexpr uint16_t PCP_PORT = 5351;

//! Mapping nonce size (bytes)
inline constexpr size_t PCP_NONCE_SIZE = 12;

//! Maximum PCP message size
inline constexpr size_t PCP_MAX_MESSAGE_SIZE = 1100;

//! Minimum PCP message size (header only)
inline constexpr size_t PCP_MIN_MESSAGE_SIZE = 24;

//! PCP opcodes
inline constexpr uint8_t PCP_OPCODE_ANNOUNCE = 0;
inline constexpr uint8_t PCP_OPCODE_MAP = 1;
inline constexpr uint8_t PCP_OPCODE_PEER = 2;

//! PCP result codes
inline constexpr uint8_t PCP_RESULT_SUCCESS = 0;
inline constexpr uint8_t PCP_RESULT_UNSUPP_VERSION = 1;
inline constexpr uint8_t PCP_RESULT_NOT_AUTHORIZED = 2;
inline constexpr uint8_t PCP_RESULT_MALFORMED_REQUEST = 3;
inline constexpr uint8_t PCP_RESULT_UNSUPP_OPCODE = 4;
inline constexpr uint8_t PCP_RESULT_UNSUPP_OPTION = 5;
inline constexpr uint8_t PCP_RESULT_MALFORMED_OPTION = 6;
inline constexpr uint8_t PCP_RESULT_NETWORK_FAILURE = 7;
inline constexpr uint8_t PCP_RESULT_NO_RESOURCES = 8;
inline constexpr uint8_t PCP_RESULT_UNSUPP_PROTOCOL = 9;
inline constexpr uint8_t PCP_RESULT_USER_EX_QUOTA = 10;
inline constexpr uint8_t PCP_RESULT_CANNOT_PROVIDE_EXTERNAL = 11;
inline constexpr uint8_t PCP_RESULT_ADDRESS_MISMATCH = 12;
inline constexpr uint8_t PCP_RESULT_EXCESSIVE_REMOTE_PEERS = 13;

//! Protocol numbers (IANA)
inline constexpr uint8_t IPPROTO_TCP_NUM = 6;
inline constexpr uint8_t IPPROTO_UDP_NUM = 17;

//! Default lifetime for mappings (seconds)
inline constexpr uint32_t PCP_DEFAULT_LIFETIME = 7200;  // 2 hours

//! Minimum lifetime (seconds)
inline constexpr uint32_t PCP_MIN_LIFETIME = 120;

//! Maximum lifetime (seconds)
inline constexpr uint32_t PCP_MAX_LIFETIME = 86400;  // 24 hours

// ============================================================================
// PCP Types
// ============================================================================

//! Mapping nonce (12 bytes) - identifies a mapping for renewal/deletion
using PCPNonce = std::array<uint8_t, PCP_NONCE_SIZE>;

/**
 * PCP result enumeration.
 */
enum class PCPResult {
    SUCCESS = 0,
    NETWORK_ERROR,        // Socket/network level error
    TIMEOUT,              // No response from gateway
    PROTOCOL_ERROR,       // Invalid response format
    UNSUPP_VERSION,       // Version not supported (try NAT-PMP fallback)
    NOT_AUTHORIZED,       // Client not authorized
    NO_RESOURCES,         // No resources (port already mapped?)
    UNSUPP_PROTOCOL,      // Protocol not supported
    ADDRESS_MISMATCH,     // Internal address doesn't match
    MALFORMED_REQUEST,    // Request malformed
    GATEWAY_NOT_FOUND,    // Could not find gateway
    FALLBACK_TO_NATPMP,   // PCP not supported, try NAT-PMP
};

/**
 * Convert PCPResult to string.
 */
[[nodiscard]] const char* PCPResultString(PCPResult result);

/**
 * Protocol type for mapping.
 */
enum class PCPProtocol : uint8_t {
    TCP = IPPROTO_TCP_NUM,
    UDP = IPPROTO_UDP_NUM,
};

/**
 * Successful mapping result.
 */
struct PCPMappingResult {
    uint8_t version;              // Protocol version used (PCP_VERSION or NATPMP_VERSION)
    PCPNonce nonce;               // Mapping nonce (for renewal)
    CService internalAddr;        // Internal address:port
    CService externalAddr;        // External address:port
    uint32_t lifetime;            // Granted lifetime (seconds)
    std::chrono::steady_clock::time_point createdAt;
    std::chrono::steady_clock::time_point expiresAt;

    /**
     * Check if mapping has expired.
     */
    [[nodiscard]] bool IsExpired() const {
        return std::chrono::steady_clock::now() >= expiresAt;
    }

    /**
     * Check if mapping needs renewal.
     */
    [[nodiscard]] bool NeedsRenewal(uint32_t renewBeforeSeconds = 60) const {
        auto renewAt = expiresAt - std::chrono::seconds(renewBeforeSeconds);
        return std::chrono::steady_clock::now() >= renewAt;
    }

    /**
     * Format as string for logging.
     */
    [[nodiscard]] std::string ToString() const;
};

/**
 * Mapping error with details.
 */
struct PCPMappingError {
    PCPResult result;
    uint8_t pcpResultCode;  // Raw PCP result code if available
    std::string message;

    PCPMappingError(PCPResult r, const std::string& msg = "")
        : result(r), pcpResultCode(0), message(msg) {}

    PCPMappingError(PCPResult r, uint8_t code, const std::string& msg = "")
        : result(r), pcpResultCode(code), message(msg) {}
};

/**
 * Result type for mapping operations.
 */
using PCPMappingResponse = std::variant<PCPMappingResult, PCPMappingError>;

// ============================================================================
// PCP Configuration
// ============================================================================

/**
 * PCP client configuration.
 */
struct PCPConfig {
    bool enabled{false};              // Enable PCP
    bool preferPCP{true};             // Prefer PCP over NAT-PMP
    bool fallbackToNatPmp{true};      // Fall back to NAT-PMP if PCP fails
    std::string gatewayAddress;       // Explicit gateway (empty = auto-discover)
    uint32_t defaultLifetime{PCP_DEFAULT_LIFETIME};
    uint32_t renewalMargin{300};      // Renew this many seconds before expiry
    uint32_t requestTimeout{2000};    // Request timeout (ms)
    uint32_t maxRetries{3};           // Max retry attempts
};

// ============================================================================
// PCP Functions
// ============================================================================

/**
 * Generate a random mapping nonce.
 *
 * The nonce is used to identify a mapping for renewal or deletion.
 * Must be cryptographically random.
 *
 * @return Random 12-byte nonce
 */
[[nodiscard]] PCPNonce GeneratePCPNonce();

/**
 * Discover the default gateway for a network.
 *
 * @param network NET_IPV4 or NET_IPV6
 * @return Gateway address, or nullopt if not found
 */
[[nodiscard]] std::optional<CNetAddr> QueryDefaultGateway(Network network);

/**
 * Get all local non-loopback addresses.
 *
 * @return Vector of local addresses (IPv4 and IPv6)
 */
[[nodiscard]] std::vector<CNetAddr> GetLocalAddresses();

/**
 * Request a port mapping using PCP (RFC 6887).
 *
 * This handles IPv4 and IPv6. For IPv6, the bind address should be
 * the specific local address for pinholing.
 *
 * @param nonce      Mapping nonce (keep same for renewals)
 * @param gateway    Gateway address to send request to
 * @param bind       Local bind address (use INADDR_ANY for IPv4 auto)
 * @param port       Internal port (and desired external port)
 * @param protocol   TCP or UDP
 * @param lifetime   Requested lifetime (0 = delete mapping)
 * @param timeout    Timeout per attempt
 * @param retries    Number of retry attempts
 * @return Mapping result or error
 */
[[nodiscard]] PCPMappingResponse PCPRequestPortMap(
    const PCPNonce& nonce,
    const CNetAddr& gateway,
    const CNetAddr& bind,
    uint16_t port,
    PCPProtocol protocol,
    uint32_t lifetime,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(2000),
    int retries = 3);

/**
 * Request a port mapping using NAT-PMP (RFC 6886).
 *
 * NAT-PMP only supports IPv4.
 *
 * @param gateway    Gateway address (IPv4 only)
 * @param port       Internal port (and desired external port)
 * @param protocol   TCP or UDP
 * @param lifetime   Requested lifetime (0 = delete mapping)
 * @param timeout    Timeout per attempt
 * @param retries    Number of retry attempts
 * @return Mapping result or error
 */
[[nodiscard]] PCPMappingResponse NATPMPRequestPortMap(
    const CNetAddr& gateway,
    uint16_t port,
    PCPProtocol protocol,
    uint32_t lifetime,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(1000),
    int retries = 3);

/**
 * Request a port mapping with automatic gateway discovery.
 *
 * Tries PCP first, falls back to NAT-PMP if configured.
 *
 * @param port       Internal port
 * @param protocol   TCP or UDP
 * @param config     PCP configuration
 * @param nonce      Nonce to use (generated if nullopt)
 * @return Mapping result or error
 */
[[nodiscard]] PCPMappingResponse RequestPortMapping(
    uint16_t port,
    PCPProtocol protocol,
    const PCPConfig& config,
    std::optional<PCPNonce> nonce = std::nullopt);

/**
 * Delete a port mapping.
 *
 * @param nonce      Mapping nonce from original request
 * @param gateway    Gateway address
 * @param bind       Local bind address
 * @param port       Internal port
 * @param protocol   TCP or UDP
 * @return SUCCESS if deleted, error otherwise
 */
[[nodiscard]] PCPResult DeletePortMapping(
    const PCPNonce& nonce,
    const CNetAddr& gateway,
    const CNetAddr& bind,
    uint16_t port,
    PCPProtocol protocol);

// ============================================================================
// PCP Client Class
// ============================================================================

/**
 * PCP client for managing port mappings.
 *
 * This class manages the lifecycle of port mappings including:
 * - Automatic gateway discovery
 * - Mapping creation and renewal
 * - Fallback from PCP to NAT-PMP
 * - Background renewal thread
 *
 * Usage:
 * @code
 * PCPConfig config;
 * config.enabled = true;
 *
 * PCPClient client;
 * if (client.Initialize(config)) {
 *     auto result = client.AddMapping(2210, PCPProtocol::TCP);
 *     if (auto* mapping = std::get_if<PCPMappingResult>(&result)) {
 *         std::cout << "Mapped: " << mapping->ToString() << std::endl;
 *     }
 * }
 * // Mappings are automatically renewed
 * client.Shutdown();
 * @endcode
 */
class PCPClient {
public:
    PCPClient();
    ~PCPClient();

    // Non-copyable
    PCPClient(const PCPClient&) = delete;
    PCPClient& operator=(const PCPClient&) = delete;

    /**
     * Initialize the PCP client.
     *
     * @param config Configuration
     * @return true if initialized successfully
     */
    bool Initialize(const PCPConfig& config);

    /**
     * Shutdown the client and release all mappings.
     */
    void Shutdown();

    /**
     * Check if client is initialized.
     */
    [[nodiscard]] bool IsInitialized() const { return m_initialized; }

    /**
     * Add a port mapping.
     *
     * @param internalPort Internal port to map
     * @param protocol     TCP or UDP
     * @param externalPort Desired external port (0 = same as internal)
     * @return Mapping result or error
     */
    [[nodiscard]] PCPMappingResponse AddMapping(
        uint16_t internalPort,
        PCPProtocol protocol,
        uint16_t externalPort = 0);

    /**
     * Remove a port mapping.
     *
     * @param internalPort Internal port
     * @param protocol     TCP or UDP
     * @return true if removed successfully
     */
    bool RemoveMapping(uint16_t internalPort, PCPProtocol protocol);

    /**
     * Get current mappings.
     */
    [[nodiscard]] std::vector<PCPMappingResult> GetMappings() const;

    /**
     * Get the external address (if known).
     */
    [[nodiscard]] std::optional<CNetAddr> GetExternalAddress() const;

    /**
     * Get the gateway address being used.
     */
    [[nodiscard]] std::optional<CNetAddr> GetGatewayAddress() const;

    /**
     * Check if PCP is being used (vs NAT-PMP fallback).
     */
    [[nodiscard]] bool IsUsingPCP() const { return m_usingPCP; }

    /**
     * Statistics.
     */
    struct Stats {
        uint64_t mappingsCreated{0};
        uint64_t mappingsRenewed{0};
        uint64_t mappingsFailed{0};
        uint64_t pcpRequests{0};
        uint64_t natpmpRequests{0};
        bool usingPCP{false};
    };

    [[nodiscard]] Stats GetStats() const;

private:
    void RenewalThread();
    void RenewMappings();
    bool DiscoverGateway();

    mutable std::mutex m_mutex;
    PCPConfig m_config;
    std::atomic<bool> m_initialized{false};
    std::atomic<bool> m_shutdown{false};
    std::atomic<bool> m_usingPCP{true};

    std::optional<CNetAddr> m_gateway;
    std::optional<CNetAddr> m_localAddr;
    std::optional<CNetAddr> m_externalAddr;

    struct MappingEntry {
        PCPMappingResult result;
        PCPNonce nonce;
        uint16_t internalPort;
        PCPProtocol protocol;
    };
    std::vector<MappingEntry> m_mappings;

    Stats m_stats;

    std::thread m_renewalThread;
};

// ============================================================================
// Global PCP Client Access
// ============================================================================

/**
 * Get the global PCP client instance.
 */
PCPClient& GetPCPClient();

/**
 * Initialize the global PCP client.
 */
bool InitializePCP(const PCPConfig& config);

/**
 * Shutdown the global PCP client.
 */
void ShutdownPCP();

} // namespace net

#endif // INTCOIN_NET_PCP_H
