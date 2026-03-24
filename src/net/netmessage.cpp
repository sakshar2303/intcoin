// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/netmessage.h>

namespace net {

CNetMessage::CNetMessage(const std::array<uint8_t, 4>& magic,
                         std::string_view command,
                         std::vector<uint8_t> data)
    : header(magic, command, static_cast<uint32_t>(data.size())),
      payload(std::move(data))
{
    // Compute checksum
    header.pchChecksum = ComputeChecksum(payload);
}

bool CNetMessage::IsComplete() const {
    return payload.size() == header.nPayloadLength;
}

bool CNetMessage::VerifyChecksum() const {
    auto expected = ComputeChecksum(payload);
    return header.pchChecksum == expected;
}

std::vector<uint8_t> CNetMessage::Serialize() const {
    std::vector<uint8_t> result;
    VectorWriter writer(result);
    header.Serialize(writer);
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

} // namespace net
