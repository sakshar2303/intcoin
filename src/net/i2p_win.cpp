// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

// Windows stub implementation for I2P module
// I2P support requires SAM router and Unix-specific socket operations

#include <net/i2p.h>
#include <net/netbase.h>

namespace net {

// SAMResult string conversion
std::string SAMResultToString(SAMResult result) {
    switch (result) {
        case SAMResult::OK: return "OK";
        case SAMResult::CANT_REACH_PEER: return "CANT_REACH_PEER";
        case SAMResult::PEER_NOT_FOUND: return "PEER_NOT_FOUND";
        case SAMResult::DUPLICATED_ID: return "DUPLICATED_ID";
        case SAMResult::DUPLICATED_DEST: return "DUPLICATED_DEST";
        case SAMResult::INVALID_KEY: return "INVALID_KEY";
        case SAMResult::KEY_NOT_FOUND: return "KEY_NOT_FOUND";
        case SAMResult::TIMEOUT: return "TIMEOUT";
        case SAMResult::I2P_ERROR: return "I2P_ERROR";
        case SAMResult::INVALID_ID: return "INVALID_ID";
        case SAMResult::ALREADY_ACCEPTING: return "ALREADY_ACCEPTING";
        case SAMResult::SOCKET_ERROR: return "SOCKET_ERROR";
        case SAMResult::CONNECTION_REFUSED: return "CONNECTION_REFUSED";
        case SAMResult::PROTOCOL_ERROR: return "PROTOCOL_ERROR";
        case SAMResult::SESSION_CLOSED: return "SESSION_CLOSED";
        case SAMResult::NOT_CONNECTED: return "NOT_CONNECTED";
        default: return "UNKNOWN";
    }
}

// I2PDestination stub implementations
I2PDestination::I2PDestination(const std::string& base64) : m_base64(base64) {}

std::string I2PDestination::ToBase32() const { return ""; }

I2PDestination I2PDestination::FromBase32(const std::string&) {
    return I2PDestination();
}

CNetAddr I2PDestination::ToCNetAddr() const {
    return CNetAddr();
}

// I2PPrivateKey stub implementation
I2PPrivateKey::I2PPrivateKey(const std::string& base64) : m_base64(base64) {}

} // namespace net

// SAMSession stub implementations - outside namespace, use qualified names
net::SAMSession::SAMSession() = default;
net::SAMSession::~SAMSession() {}

net::SAMResult net::SAMSession::Connect(const std::string&, uint16_t) {
    return net::SAMResult::SOCKET_ERROR;
}

void net::SAMSession::Disconnect() {}

bool net::SAMSession::IsConnected() const { return false; }

net::SAMResult net::SAMSession::CreateSession(const std::string&, int) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMResult net::SAMSession::CreateSession(const std::string&, const net::I2PPrivateKey&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::I2PDestination net::SAMSession::GetDestination() const { return {}; }

net::I2PPrivateKey net::SAMSession::GetPrivateKey() const { return {}; }

std::string net::SAMSession::GetSessionId() const { return {}; }

bool net::SAMSession::IsSessionActive() const { return false; }

std::unique_ptr<net::Socket> net::SAMSession::StreamConnect(const net::I2PDestination&, int) {
    return nullptr;
}

std::unique_ptr<net::Socket> net::SAMSession::StreamConnect(const std::string&, int) {
    return nullptr;
}

std::unique_ptr<net::Socket> net::SAMSession::StreamAccept(int, net::I2PDestination*) {
    return nullptr;
}

net::SAMResult net::SAMSession::NamingLookup(const std::string&, net::I2PDestination&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMResult net::SAMSession::LookupMyDestination(net::I2PDestination&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMResult net::SAMSession::GenerateDestination(int, net::I2PPrivateKey&, net::I2PDestination&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMSession::Stats net::SAMSession::GetStats() const { return {}; }

// Private methods
net::SAMResult net::SAMSession::SendCommand(const std::string&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMResult net::SAMSession::ReadResponse(std::string&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMResult net::SAMSession::ParseResponse(const std::string&,
                                               std::unordered_map<std::string, std::string>&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMResult net::SAMSession::Hello() {
    return net::SAMResult::SOCKET_ERROR;
}

std::unique_ptr<net::Socket> net::SAMSession::CreateControlSocket() {
    return nullptr;
}

// I2PSessionManager stub implementations
net::I2PSessionManager::I2PSessionManager() = default;
net::I2PSessionManager::~I2PSessionManager() {}

bool net::I2PSessionManager::Initialize(const Config&) { return false; }
bool net::I2PSessionManager::Start() { return false; }
void net::I2PSessionManager::Stop() {}

std::unique_ptr<net::Socket> net::I2PSessionManager::Connect(const net::I2PDestination&, int) {
    return nullptr;
}

std::unique_ptr<net::Socket> net::I2PSessionManager::Connect(const std::string&, int) {
    return nullptr;
}

net::I2PDestination net::I2PSessionManager::GetDestination() const { return {}; }
net::I2PPrivateKey net::I2PSessionManager::GetPrivateKey() const { return {}; }

net::SAMResult net::I2PSessionManager::Lookup(const std::string&, net::I2PDestination&) {
    return net::SAMResult::SOCKET_ERROR;
}

net::SAMSession::Stats net::I2PSessionManager::GetStats() const { return {}; }

void net::I2PSessionManager::AcceptLoop() {}
void net::I2PSessionManager::ReconnectLoop() {}

// Free functions
namespace net {

bool ValidateI2PDestination(const std::string&) { return false; }

CService I2PDestinationToService(const I2PDestination&, uint16_t) {
    return {};
}

I2PDestination ServiceToI2PDestination(const CService&) {
    return {};
}

CService GetDefaultSAMAddress() {
    return LookupNumeric(i2p::DEFAULT_SAM_HOST, i2p::DEFAULT_SAM_PORT);
}

} // namespace net
