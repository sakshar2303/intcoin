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

// SAMSession stub implementations - I2P not supported on Windows
SAMSession::SAMSession() = default;
SAMSession::~SAMSession() {}

SAMResult SAMSession::Connect(const std::string&, uint16_t) {
    return SAMResult::SOCKET_ERROR;
}

void SAMSession::Disconnect() {}

bool SAMSession::IsConnected() const { return false; }

SAMResult SAMSession::CreateSession(const std::string&, int) {
    return SAMResult::SOCKET_ERROR;
}

SAMResult SAMSession::CreateSession(const std::string&, const I2PPrivateKey&) {
    return SAMResult::SOCKET_ERROR;
}

I2PDestination SAMSession::GetDestination() const { return {}; }

I2PPrivateKey SAMSession::GetPrivateKey() const { return {}; }

std::string SAMSession::GetSessionId() const { return {}; }

bool SAMSession::IsSessionActive() const { return false; }

std::unique_ptr<Socket> SAMSession::StreamConnect(const I2PDestination&, int) {
    return nullptr;
}

std::unique_ptr<Socket> SAMSession::StreamConnect(const std::string&, int) {
    return nullptr;
}

std::unique_ptr<Socket> SAMSession::StreamAccept(int, I2PDestination*) {
    return nullptr;
}

SAMResult SAMSession::NamingLookup(const std::string&, I2PDestination&) {
    return SAMResult::SOCKET_ERROR;
}

SAMResult SAMSession::LookupMyDestination(I2PDestination&) {
    return SAMResult::SOCKET_ERROR;
}

SAMResult SAMSession::GenerateDestination(int, I2PPrivateKey&, I2PDestination&) {
    return SAMResult::SOCKET_ERROR;
}

SAMSession::Stats SAMSession::GetStats() const { return {}; }

// Private methods
SAMResult SAMSession::SendCommand(const std::string&) {
    return SAMResult::SOCKET_ERROR;
}

SAMResult SAMSession::ReadResponse(std::string&) {
    return SAMResult::SOCKET_ERROR;
}

SAMResult SAMSession::ParseResponse(const std::string&,
                                     std::unordered_map<std::string, std::string>&) {
    return SAMResult::SOCKET_ERROR;
}

SAMResult SAMSession::Hello() {
    return SAMResult::SOCKET_ERROR;
}

std::unique_ptr<Socket> SAMSession::CreateControlSocket() {
    return nullptr;
}

// I2PSessionManager stub implementations
I2PSessionManager::I2PSessionManager() = default;
I2PSessionManager::~I2PSessionManager() {}

bool I2PSessionManager::Initialize(const Config&) { return false; }
bool I2PSessionManager::Start() { return false; }
void I2PSessionManager::Stop() {}

std::unique_ptr<Socket> I2PSessionManager::Connect(const I2PDestination&, int) {
    return nullptr;
}

std::unique_ptr<Socket> I2PSessionManager::Connect(const std::string&, int) {
    return nullptr;
}

I2PDestination I2PSessionManager::GetDestination() const { return {}; }
I2PPrivateKey I2PSessionManager::GetPrivateKey() const { return {}; }

SAMResult I2PSessionManager::Lookup(const std::string&, I2PDestination&) {
    return SAMResult::SOCKET_ERROR;
}

SAMSession::Stats I2PSessionManager::GetStats() const { return {}; }

void I2PSessionManager::AcceptLoop() {}
void I2PSessionManager::ReconnectLoop() {}

// Free functions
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
