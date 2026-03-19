// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

// Windows implementation for I2P module
// Note: SAMSession and I2PSessionManager are not available on Windows
// I2P support requires Unix socket operations and SAM router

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

// I2PDestination implementations
I2PDestination::I2PDestination(const std::string& base64) : m_base64(base64) {}

std::string I2PDestination::ToBase32() const {
    // Windows stub - I2P not supported
    return "";
}

I2PDestination I2PDestination::FromBase32(const std::string&) {
    // Windows stub - I2P not supported
    return I2PDestination();
}

CNetAddr I2PDestination::ToCNetAddr() const {
    // Windows stub - I2P not supported
    return CNetAddr();
}

// I2PPrivateKey implementation
I2PPrivateKey::I2PPrivateKey(const std::string& base64) : m_base64(base64) {}

// Utility functions

bool IsValidI2PBase32(const std::string& address) {
    // Windows stub - I2P not supported
    return false;
}

bool IsValidI2PBase64(const std::string& destination) {
    // Windows stub - I2P not supported
    return false;
}

CService I2PDestinationToService(const I2PDestination& destination, uint16_t port) {
    // Windows stub - I2P not supported
    return CService();
}

I2PDestination ServiceToI2PDestination(const CService& service) {
    // Windows stub - I2P not supported
    return I2PDestination();
}

CService GetDefaultSAMAddress() {
    return LookupNumeric(i2p::DEFAULT_SAM_HOST, i2p::DEFAULT_SAM_PORT);
}

} // namespace net
