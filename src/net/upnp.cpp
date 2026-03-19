// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/upnp.h>

#include <sstream>

#ifndef _WIN32
// Full UPnP implementation for Unix platforms
#include <algorithm>
#include <arpa/inet.h>
#include <cstring>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <regex>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace net {

// Common functions that work on all platforms
const char* UpnpResultString(UpnpResult result) {
    switch (result) {
        case UpnpResult::SUCCESS: return "Success";
        case UpnpResult::NOT_INITIALIZED: return "Not initialized";
        case UpnpResult::NO_IGD_FOUND: return "No Internet Gateway Device found";
        case UpnpResult::IGD_NOT_CONNECTED: return "IGD not connected to WAN";
        case UpnpResult::UNSUPPORTED: return "UPnP not supported";
        case UpnpResult::MAPPING_FAILED: return "Port mapping failed";
        case UpnpResult::MAPPING_EXISTS: return "Mapping already exists";
        case UpnpResult::MAPPING_CONFLICT: return "Mapping conflict with another host";
        case UpnpResult::NETWORK_ERROR: return "Network error";
        case UpnpResult::TIMEOUT: return "Request timed out";
        case UpnpResult::INVALID_RESPONSE: return "Invalid response";
        case UpnpResult::INVALID_ARGS: return "Invalid arguments";
        case UpnpResult::ACTION_NOT_AUTHORIZED: return "Action not authorized";
        case UpnpResult::NO_SUCH_ENTRY: return "No such entry";
        default: return "Unknown error";
    }
}

std::string FormatUpnpMapping(const UpnpMapping& mapping) {
    std::ostringstream ss;
    ss << mapping.externalPort << " -> " << mapping.internalClient
       << ":" << mapping.internalPort << " "
       << (mapping.protocol == UpnpProtocol::TCP ? "TCP" : "UDP");
    if (!mapping.description.empty()) {
        ss << " (" << mapping.description << ")";
    }
    return ss.str();
}

#ifdef _WIN32
// Windows stub implementation - UPnP not supported on Windows builds
// Use NAT-PMP/PCP instead which has Windows support

UpnpClient::UpnpClient(const UpnpConfig&) {}
UpnpClient::~UpnpClient() {}
UpnpResult UpnpClient::Initialize() { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::AddMapping(uint16_t, uint16_t, UpnpProtocol, UpnpMapping&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::RemoveMapping(uint16_t, UpnpProtocol) { return UpnpResult::UNSUPPORTED; }
void UpnpClient::RemoveAllMappings() {}
UpnpResult UpnpClient::GetExternalAddress(std::string&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::GetSpecificMapping(uint16_t, UpnpProtocol, UpnpMapping&) { return UpnpResult::UNSUPPORTED; }
std::vector<UpnpMapping> UpnpClient::GetMappings() const { return {}; }
size_t UpnpClient::RenewMappings() { return 0; }
void UpnpClient::StartRenewalThread() {}
void UpnpClient::StopRenewalThread() {}
bool UpnpClient::IsSupported() const { return false; }
bool UpnpClient::IsInitialized() const { return false; }
std::string UpnpClient::GetExternalAddress() const { return {}; }
std::string UpnpClient::GetLocalAddress() const { return {}; }
const IgdInfo& UpnpClient::GetIgdInfo() const { static IgdInfo empty; return empty; }
void UpnpClient::SetCallback(std::function<void(const UpnpMapping&, UpnpResult)>) {}
UpnpResult UpnpClient::DiscoverIgd() { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::ParseSsdpResponse(const std::string&, std::string&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::FetchDeviceDescription(const std::string&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::ParseDeviceDescription(const std::string&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::ParseExternalIpResponse(const std::string&, std::string&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::ParseGetMappingResponse(const std::string&, UpnpMapping&) { return UpnpResult::UNSUPPORTED; }
void UpnpClient::RenewalLoop() {}
void UpnpClient::NotifyCallback(const UpnpMapping&, UpnpResult) {}
UpnpResult UpnpClient::SoapAction(const std::string&, const std::string&, std::string&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::HttpGet(const std::string&, std::string&) { return UpnpResult::UNSUPPORTED; }
UpnpResult UpnpClient::HttpPost(const std::string&, const std::string&, const std::string&, std::string&) { return UpnpResult::UNSUPPORTED; }
std::string UpnpClient::UpnpProtocolString(UpnpProtocol protocol) { return protocol == UpnpProtocol::TCP ? "TCP" : "UDP"; }
UpnpResult UpnpClient::ParseSoapResponse(const std::string&, bool) { return UpnpResult::UNSUPPORTED; }

#else
// Full Unix implementation below

UpnpClient::UpnpClient(const UpnpConfig& config)
    : m_config(config) {}

UpnpClient::~UpnpClient() {
    StopRenewalThread();
    RemoveAllMappings();
}

UpnpResult UpnpClient::Initialize() {
    if (!m_config.enabled) {
        return UpnpResult::NOT_INITIALIZED;
    }

    // Discover IGD via SSDP
    auto result = DiscoverIgd();
    if (result != UpnpResult::SUCCESS) {
        return result;
    }

    // Fetch and parse device description
    result = FetchDeviceDescription(m_igd.deviceUrl);
    if (result != UpnpResult::SUCCESS) {
        return result;
    }

    // Try to get external address to verify connectivity
    std::string extAddr;
    result = GetExternalAddress(extAddr);
    if (result != UpnpResult::SUCCESS) {
        m_igd.isConnected = false;
        return UpnpResult::IGD_NOT_CONNECTED;
    }

    m_igd.isConnected = true;
    m_externalAddress = extAddr;
    m_initialized = true;
    m_supported = true;

    return UpnpResult::SUCCESS;
}

UpnpResult UpnpClient::DiscoverIgd() {
    // Create UDP socket for SSDP discovery
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        return UpnpResult::NETWORK_ERROR;
    }

    // Set socket options
    int reuse = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    // Set timeout
    struct timeval tv;
    tv.tv_sec = m_config.discoveryTimeout / 1000;
    tv.tv_usec = (m_config.discoveryTimeout % 1000) * 1000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    // SSDP M-SEARCH request
    std::string searchRequest =
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\n"
        "MX: 3\r\n"
        "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
        "\r\n";

    // Send to SSDP multicast address
    struct sockaddr_in dest;
    std::memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = htons(SSDP_PORT);
    inet_pton(AF_INET, SSDP_MULTICAST_ADDR, &dest.sin_addr);

    ssize_t sent = sendto(sock, searchRequest.c_str(), searchRequest.size(), 0,
                          (struct sockaddr*)&dest, sizeof(dest));
    if (sent < 0) {
        close(sock);
        return UpnpResult::NETWORK_ERROR;
    }

    // Receive responses
    char buffer[2048];
    struct sockaddr_in from;
    socklen_t fromLen = sizeof(from);

    while (true) {
        ssize_t received = recvfrom(sock, buffer, sizeof(buffer) - 1, 0,
                                    (struct sockaddr*)&from, &fromLen);
        if (received <= 0) {
            break;  // Timeout or error
        }

        buffer[received] = '\0';
        std::string response(buffer);

        // Parse SSDP response for LOCATION header
        std::string location;
        if (ParseSsdpResponse(response, location) == UpnpResult::SUCCESS) {
            m_igd.deviceUrl = location;

            // Get our local address to this device
            char localAddr[INET_ADDRSTRLEN];
            struct sockaddr_in localSock;
            socklen_t localLen = sizeof(localSock);
            getsockname(sock, (struct sockaddr*)&localSock, &localLen);
            inet_ntop(AF_INET, &localSock.sin_addr, localAddr, sizeof(localAddr));
            m_igd.localAddress = localAddr;
            m_localAddress = localAddr;

            close(sock);
            return UpnpResult::SUCCESS;
        }
    }

    close(sock);
    return UpnpResult::NO_IGD_FOUND;
}

UpnpResult UpnpClient::ParseSsdpResponse(const std::string& response, std::string& location) {
    // Check for 200 OK or NOTIFY
    if (response.find("200 OK") == std::string::npos &&
        response.find("NOTIFY") == std::string::npos) {
        return UpnpResult::INVALID_RESPONSE;
    }

    // Extract LOCATION header (case-insensitive)
    std::regex locationRegex("LOCATION:\\s*(.+?)\\r?\\n", std::regex::icase);
    std::smatch match;
    if (std::regex_search(response, match, locationRegex) && match.size() > 1) {
        location = match[1].str();
        // Trim whitespace
        while (!location.empty() && (location.back() == '\r' || location.back() == ' ')) {
            location.pop_back();
        }
        return UpnpResult::SUCCESS;
    }

    return UpnpResult::INVALID_RESPONSE;
}

UpnpResult UpnpClient::FetchDeviceDescription(const std::string& url) {
    std::string response;
    auto result = HttpGet(url, response);
    if (result != UpnpResult::SUCCESS) {
        return result;
    }

    return ParseDeviceDescription(response);
}

UpnpResult UpnpClient::ParseDeviceDescription(const std::string& xml) {
    // Extract friendly name
    std::regex nameRegex("<friendlyName>(.+?)</friendlyName>");
    std::smatch nameMatch;
    if (std::regex_search(xml, nameMatch, nameRegex) && nameMatch.size() > 1) {
        m_igd.friendlyName = nameMatch[1].str();
    }

    // Extract manufacturer
    std::regex mfgRegex("<manufacturer>(.+?)</manufacturer>");
    std::smatch mfgMatch;
    if (std::regex_search(xml, mfgMatch, mfgRegex) && mfgMatch.size() > 1) {
        m_igd.manufacturer = mfgMatch[1].str();
    }

    // Extract model name
    std::regex modelRegex("<modelName>(.+?)</modelName>");
    std::smatch modelMatch;
    if (std::regex_search(xml, modelMatch, modelRegex) && modelMatch.size() > 1) {
        m_igd.modelName = modelMatch[1].str();
    }

    // Look for WANIPConnection or WANPPPConnection service
    std::regex serviceRegex(
        "<serviceType>(urn:schemas-upnp-org:service:WAN(IP|PPP)Connection:\\d+)</serviceType>"
        ".*?<controlURL>(.+?)</controlURL>",
        std::regex::icase);
    std::smatch serviceMatch;

    std::string::const_iterator searchStart(xml.cbegin());
    while (std::regex_search(searchStart, xml.cend(), serviceMatch, serviceRegex)) {
        m_igd.serviceType = serviceMatch[1].str();

        // Get control URL
        std::string controlUrl = serviceMatch[3].str();

        // Make absolute URL if relative
        if (controlUrl[0] == '/') {
            // Extract base URL from device URL
            std::regex baseRegex("(https?://[^/]+)");
            std::smatch baseMatch;
            if (std::regex_search(m_igd.deviceUrl, baseMatch, baseRegex)) {
                controlUrl = baseMatch[1].str() + controlUrl;
            }
        }

        m_igd.controlUrl = controlUrl;
        m_igd.serviceUrl = m_igd.controlUrl;

        return UpnpResult::SUCCESS;
    }

    return UpnpResult::NO_IGD_FOUND;
}

UpnpResult UpnpClient::GetExternalAddress(std::string& address) {
    if (m_igd.controlUrl.empty()) {
        return UpnpResult::NOT_INITIALIZED;
    }

    std::string response;
    auto result = SoapAction("GetExternalIPAddress", "", response);
    if (result != UpnpResult::SUCCESS) {
        return result;
    }

    return ParseExternalIpResponse(response, address);
}

UpnpResult UpnpClient::ParseExternalIpResponse(const std::string& response, std::string& ip) {
    std::regex ipRegex("<NewExternalIPAddress>(.+?)</NewExternalIPAddress>");
    std::smatch match;
    if (std::regex_search(response, match, ipRegex) && match.size() > 1) {
        ip = match[1].str();
        return UpnpResult::SUCCESS;
    }
    return UpnpResult::INVALID_RESPONSE;
}

UpnpResult UpnpClient::AddMapping(uint16_t internalPort, uint16_t externalPort,
                                   UpnpProtocol protocol, UpnpMapping& mapping) {
    if (!m_initialized) {
        return UpnpResult::NOT_INITIALIZED;
    }

    // Build SOAP arguments
    std::ostringstream args;
    args << "<NewRemoteHost></NewRemoteHost>"
         << "<NewExternalPort>" << externalPort << "</NewExternalPort>"
         << "<NewProtocol>" << UpnpProtocolString(protocol) << "</NewProtocol>"
         << "<NewInternalPort>" << internalPort << "</NewInternalPort>"
         << "<NewInternalClient>" << m_localAddress << "</NewInternalClient>"
         << "<NewEnabled>1</NewEnabled>"
         << "<NewPortMappingDescription>" << m_config.description << "</NewPortMappingDescription>"
         << "<NewLeaseDuration>" << m_config.leaseDuration << "</NewLeaseDuration>";

    std::string response;
    auto result = SoapAction("AddPortMapping", args.str(), response);

    if (result != UpnpResult::SUCCESS) {
        // Check for specific error codes
        if (response.find("718") != std::string::npos) {
            return UpnpResult::MAPPING_CONFLICT;  // ConflictInMappingEntry
        }
        if (response.find("725") != std::string::npos) {
            return UpnpResult::MAPPING_EXISTS;  // OnlyPermanentLeasesSupported
        }
        return result;
    }

    // Populate mapping info
    mapping.internalPort = internalPort;
    mapping.externalPort = externalPort;
    mapping.internalClient = m_localAddress;
    mapping.protocol = protocol;
    mapping.description = m_config.description;
    mapping.leaseDuration = m_config.leaseDuration;
    mapping.enabled = true;
    mapping.createdAt = std::chrono::steady_clock::now();
    if (m_config.leaseDuration > 0) {
        mapping.expiresAt = mapping.createdAt + std::chrono::seconds(m_config.leaseDuration);
    }

    // Track this mapping
    {
        std::lock_guard<std::mutex> lock(m_mappingsMutex);
        m_mappings.push_back(mapping);
    }

    NotifyCallback(mapping, UpnpResult::SUCCESS);
    return UpnpResult::SUCCESS;
}

UpnpResult UpnpClient::RemoveMapping(uint16_t externalPort, UpnpProtocol protocol) {
    if (!m_initialized) {
        return UpnpResult::NOT_INITIALIZED;
    }

    std::ostringstream args;
    args << "<NewRemoteHost></NewRemoteHost>"
         << "<NewExternalPort>" << externalPort << "</NewExternalPort>"
         << "<NewProtocol>" << UpnpProtocolString(protocol) << "</NewProtocol>";

    std::string response;
    auto result = SoapAction("DeletePortMapping", args.str(), response);

    if (result == UpnpResult::SUCCESS || response.find("714") != std::string::npos) {
        // Remove from our tracking (714 = NoSuchEntryInArray, consider success)
        std::lock_guard<std::mutex> lock(m_mappingsMutex);
        m_mappings.erase(
            std::remove_if(m_mappings.begin(), m_mappings.end(),
                [externalPort, protocol](const UpnpMapping& m) {
                    return m.externalPort == externalPort && m.protocol == protocol;
                }),
            m_mappings.end());
        return UpnpResult::SUCCESS;
    }

    return result;
}

void UpnpClient::RemoveAllMappings() {
    std::vector<UpnpMapping> toRemove;
    {
        std::lock_guard<std::mutex> lock(m_mappingsMutex);
        toRemove = m_mappings;
    }

    for (const auto& mapping : toRemove) {
        RemoveMapping(mapping.externalPort, mapping.protocol);
    }
}

UpnpResult UpnpClient::GetSpecificMapping(uint16_t externalPort, UpnpProtocol protocol,
                                           UpnpMapping& mapping) {
    if (!m_initialized) {
        return UpnpResult::NOT_INITIALIZED;
    }

    std::ostringstream args;
    args << "<NewRemoteHost></NewRemoteHost>"
         << "<NewExternalPort>" << externalPort << "</NewExternalPort>"
         << "<NewProtocol>" << UpnpProtocolString(protocol) << "</NewProtocol>";

    std::string response;
    auto result = SoapAction("GetSpecificPortMappingEntry", args.str(), response);
    if (result != UpnpResult::SUCCESS) {
        if (response.find("714") != std::string::npos) {
            return UpnpResult::NO_SUCH_ENTRY;
        }
        return result;
    }

    return ParseGetMappingResponse(response, mapping);
}

UpnpResult UpnpClient::ParseGetMappingResponse(const std::string& response, UpnpMapping& mapping) {
    std::regex portRegex("<NewInternalPort>(\\d+)</NewInternalPort>");
    std::regex clientRegex("<NewInternalClient>(.+?)</NewInternalClient>");
    std::regex enabledRegex("<NewEnabled>(\\d+)</NewEnabled>");
    std::regex descRegex("<NewPortMappingDescription>(.+?)</NewPortMappingDescription>");
    std::regex leaseRegex("<NewLeaseDuration>(\\d+)</NewLeaseDuration>");

    std::smatch match;

    if (std::regex_search(response, match, portRegex) && match.size() > 1) {
        mapping.internalPort = static_cast<uint16_t>(std::stoi(match[1].str()));
    }
    if (std::regex_search(response, match, clientRegex) && match.size() > 1) {
        mapping.internalClient = match[1].str();
    }
    if (std::regex_search(response, match, enabledRegex) && match.size() > 1) {
        mapping.enabled = match[1].str() == "1";
    }
    if (std::regex_search(response, match, descRegex) && match.size() > 1) {
        mapping.description = match[1].str();
    }
    if (std::regex_search(response, match, leaseRegex) && match.size() > 1) {
        mapping.leaseDuration = static_cast<uint32_t>(std::stoul(match[1].str()));
    }

    return UpnpResult::SUCCESS;
}

std::vector<UpnpMapping> UpnpClient::GetMappings() const {
    std::lock_guard<std::mutex> lock(m_mappingsMutex);
    return m_mappings;
}

size_t UpnpClient::RenewMappings() {
    std::vector<UpnpMapping> toRenew;
    {
        std::lock_guard<std::mutex> lock(m_mappingsMutex);
        for (const auto& m : m_mappings) {
            if (m.NeedsRenewal()) {
                toRenew.push_back(m);
            }
        }
    }

    size_t renewed = 0;
    for (const auto& m : toRenew) {
        UpnpMapping newMapping;
        if (AddMapping(m.internalPort, m.externalPort, m.protocol, newMapping) == UpnpResult::SUCCESS) {
            ++renewed;
        }
    }

    return renewed;
}

void UpnpClient::StartRenewalThread() {
    if (m_renewalRunning) return;

    m_renewalRunning = true;
    m_renewalThread = std::thread(&UpnpClient::RenewalLoop, this);
}

void UpnpClient::StopRenewalThread() {
    m_renewalRunning = false;
    if (m_renewalThread.joinable()) {
        m_renewalThread.join();
    }
}

void UpnpClient::RenewalLoop() {
    while (m_renewalRunning) {
        // Sleep for renewal interval (in smaller chunks for responsiveness)
        for (uint32_t i = 0; i < m_config.renewalInterval && m_renewalRunning; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }

        if (!m_renewalRunning) break;

        // Check and renew mappings
        RenewMappings();

        // Also verify external address hasn't changed
        std::string newExtAddr;
        if (GetExternalAddress(newExtAddr) == UpnpResult::SUCCESS) {
            if (newExtAddr != m_externalAddress) {
                m_externalAddress = newExtAddr;
                // External IP changed - mappings may need recreation
            }
        }
    }
}

void UpnpClient::NotifyCallback(const UpnpMapping& mapping, UpnpResult result) {
    if (m_callback) {
        m_callback(mapping, result);
    }
}

UpnpResult UpnpClient::SoapAction(const std::string& action, const std::string& args,
                                   std::string& response) {
    // Build SOAP envelope
    std::ostringstream soap;
    soap << "<?xml version=\"1.0\"?>\r\n"
         << "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         << "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">\r\n"
         << "<s:Body>\r\n"
         << "<u:" << action << " xmlns:u=\"" << m_igd.serviceType << "\">\r\n"
         << args
         << "</u:" << action << ">\r\n"
         << "</s:Body>\r\n"
         << "</s:Envelope>\r\n";

    std::string soapAction = "\"" + m_igd.serviceType + "#" + action + "\"";
    return HttpPost(m_igd.controlUrl, soap.str(), soapAction, response);
}

UpnpResult UpnpClient::HttpGet(const std::string& url, std::string& response) {
    // Parse URL
    std::regex urlRegex("https?://([^:/]+)(:(\\d+))?(.*)");
    std::smatch match;
    if (!std::regex_match(url, match, urlRegex)) {
        return UpnpResult::INVALID_ARGS;
    }

    std::string host = match[1].str();
    int port = match[3].matched ? std::stoi(match[3].str()) : 80;
    std::string path = match[4].matched ? match[4].str() : "/";
    if (path.empty()) path = "/";

    // Connect
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return UpnpResult::NETWORK_ERROR;

    struct timeval tv;
    tv.tv_sec = m_config.requestTimeout / 1000;
    tv.tv_usec = (m_config.requestTimeout % 1000) * 1000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    struct hostent* he = gethostbyname(host.c_str());
    if (!he) {
        close(sock);
        return UpnpResult::NETWORK_ERROR;
    }
    std::memcpy(&addr.sin_addr, he->h_addr, he->h_length);

    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(sock);
        return UpnpResult::NETWORK_ERROR;
    }

    // Send request
    std::ostringstream req;
    req << "GET " << path << " HTTP/1.1\r\n"
        << "Host: " << host << ":" << port << "\r\n"
        << "Connection: close\r\n"
        << "\r\n";

    std::string reqStr = req.str();
    if (send(sock, reqStr.c_str(), reqStr.size(), 0) < 0) {
        close(sock);
        return UpnpResult::NETWORK_ERROR;
    }

    // Receive response
    char buffer[4096];
    response.clear();
    while (true) {
        ssize_t received = recv(sock, buffer, sizeof(buffer) - 1, 0);
        if (received <= 0) break;
        buffer[received] = '\0';
        response += buffer;
    }

    close(sock);

    if (response.empty()) {
        return UpnpResult::TIMEOUT;
    }

    // Skip HTTP headers
    size_t bodyStart = response.find("\r\n\r\n");
    if (bodyStart != std::string::npos) {
        response = response.substr(bodyStart + 4);
    }

    return UpnpResult::SUCCESS;
}

UpnpResult UpnpClient::HttpPost(const std::string& url, const std::string& body,
                                 const std::string& soapAction, std::string& response) {
    // Parse URL
    std::regex urlRegex("https?://([^:/]+)(:(\\d+))?(.*)");
    std::smatch match;
    if (!std::regex_match(url, match, urlRegex)) {
        return UpnpResult::INVALID_ARGS;
    }

    std::string host = match[1].str();
    int port = match[3].matched ? std::stoi(match[3].str()) : 80;
    std::string path = match[4].matched ? match[4].str() : "/";
    if (path.empty()) path = "/";

    // Connect
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return UpnpResult::NETWORK_ERROR;

    struct timeval tv;
    tv.tv_sec = m_config.requestTimeout / 1000;
    tv.tv_usec = (m_config.requestTimeout % 1000) * 1000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    struct hostent* he = gethostbyname(host.c_str());
    if (!he) {
        close(sock);
        return UpnpResult::NETWORK_ERROR;
    }
    std::memcpy(&addr.sin_addr, he->h_addr, he->h_length);

    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(sock);
        return UpnpResult::NETWORK_ERROR;
    }

    // Send request
    std::ostringstream req;
    req << "POST " << path << " HTTP/1.1\r\n"
        << "Host: " << host << ":" << port << "\r\n"
        << "Content-Type: text/xml; charset=\"utf-8\"\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "SOAPAction: " << soapAction << "\r\n"
        << "Connection: close\r\n"
        << "\r\n"
        << body;

    std::string reqStr = req.str();
    if (send(sock, reqStr.c_str(), reqStr.size(), 0) < 0) {
        close(sock);
        return UpnpResult::NETWORK_ERROR;
    }

    // Receive response
    char buffer[8192];
    response.clear();
    while (true) {
        ssize_t received = recv(sock, buffer, sizeof(buffer) - 1, 0);
        if (received <= 0) break;
        buffer[received] = '\0';
        response += buffer;
    }

    close(sock);

    if (response.empty()) {
        return UpnpResult::TIMEOUT;
    }

    // Check for error response
    if (response.find("500 Internal Server Error") != std::string::npos ||
        response.find("UPnPError") != std::string::npos) {
        return UpnpResult::MAPPING_FAILED;
    }

    // Skip HTTP headers
    size_t bodyStart = response.find("\r\n\r\n");
    if (bodyStart != std::string::npos) {
        response = response.substr(bodyStart + 4);
    }

    return UpnpResult::SUCCESS;
}

#endif // _WIN32

} // namespace net
