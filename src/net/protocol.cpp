// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/protocol.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>

#include <algorithm>
#include <cstring>

namespace net {

CMessageHeader::CMessageHeader() : pchMagic{}, pchCommand{}, nPayloadLength{0}, pchChecksum{} {}

CMessageHeader::CMessageHeader(const std::array<uint8_t, 4>& magic,
                               std::string_view command,
                               uint32_t payloadLength)
    : pchMagic{magic}, pchCommand{}, nPayloadLength{payloadLength}, pchChecksum{}
{
    // Copy command, null-pad the rest
    size_t len = std::min(command.size(), MESSAGE_COMMAND_SIZE);
    std::copy_n(command.begin(), len, pchCommand.begin());
    std::fill(pchCommand.begin() + len, pchCommand.end(), '\0');
}

std::string CMessageHeader::GetCommand() const {
    // Find null terminator or end
    auto end = std::find(pchCommand.begin(), pchCommand.end(), '\0');
    return std::string(pchCommand.begin(), end);
}

bool CMessageHeader::IsValid(const std::array<uint8_t, 4>& expectedMagic) const {
    // Check magic bytes
    if (pchMagic != expectedMagic) {
        return false;
    }

    // Check command is null-terminated or full
    bool foundNull = false;
    for (size_t i = 0; i < MESSAGE_COMMAND_SIZE; i++) {
        if (pchCommand[i] == '\0') {
            foundNull = true;
        } else if (foundNull) {
            // Non-null after null
            return false;
        }
    }

    // Check payload size
    if (nPayloadLength > MAX_MESSAGE_SIZE) {
        return false;
    }

    return true;
}

std::string CInv::ToString() const {
    std::string typeStr;
    switch (type) {
        case InvType::ERR: typeStr = "ERROR"; break;
        case InvType::MSG_TX: typeStr = "TX"; break;
        case InvType::MSG_BLOCK: typeStr = "BLOCK"; break;
        case InvType::MSG_FILTERED_BLOCK: typeStr = "FILTERED_BLOCK"; break;
        case InvType::MSG_CMPCT_BLOCK: typeStr = "CMPCT_BLOCK"; break;
        default: typeStr = "UNKNOWN"; break;
    }
    return typeStr + " " + hash.GetHex();
}

std::string CInv::GetCommand() const {
    switch (type) {
        case InvType::MSG_TX: return std::string(msg::TX);
        case InvType::MSG_BLOCK:
        case InvType::MSG_FILTERED_BLOCK:
        case InvType::MSG_CMPCT_BLOCK:
            return std::string(msg::BLOCK);
        default: return "";
    }
}

bool CInv::IsKnownType() const {
    switch (type) {
        case InvType::MSG_TX:
        case InvType::MSG_BLOCK:
        case InvType::MSG_FILTERED_BLOCK:
        case InvType::MSG_CMPCT_BLOCK:
            return true;
        default:
            return false;
    }
}

std::string RejectCodeToString(RejectCode code) {
    switch (code) {
        case RejectCode::MALFORMED: return "MALFORMED";
        case RejectCode::INVALID: return "INVALID";
        case RejectCode::OBSOLETE: return "OBSOLETE";
        case RejectCode::ALREADY_HAVE: return "DUPLICATE";
        case RejectCode::NONSTANDARD: return "NONSTANDARD";
        case RejectCode::DUST: return "DUST";
        case RejectCode::INSUFFICIENTFEE: return "INSUFFICIENTFEE";
        case RejectCode::CHECKPOINT: return "CHECKPOINT";
        default: return "UNKNOWN";
    }
}

std::array<uint8_t, 4> ComputeChecksum(const uint8_t* data, size_t len) {
    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{data, len});
    auto hash = hasher.Finalize();

    std::array<uint8_t, 4> checksum;
    std::copy_n(hash.begin(), 4, checksum.begin());
    return checksum;
}

std::array<uint8_t, 4> ComputeChecksum(const std::vector<uint8_t>& data) {
    return ComputeChecksum(data.data(), data.size());
}

} // namespace net
