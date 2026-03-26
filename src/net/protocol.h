// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_PROTOCOL_H
#define INTCOIN_NET_PROTOCOL_H

#include <primitives/uint256.h>
#include <util/serialize.h>
#include <version.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace net {

// Protocol versions are defined in version.h
// Use version::PROTOCOL_VERSION, version::MIN_PEER_PROTO_VERSION, etc.
// These aliases maintain backward compatibility within the net namespace.
static constexpr int PROTOCOL_VERSION = version::PROTOCOL_VERSION;
static constexpr int MIN_PEER_PROTO_VERSION = version::MIN_PEER_PROTO_VERSION;
static constexpr int PQ_HANDSHAKE_VERSION = version::PQ_HANDSHAKE_VERSION;
static constexpr int COMPACT_BLOCKS_VERSION = version::COMPACT_BLOCKS_VERSION;

/**
 * Service flags - capabilities advertised by nodes.
 */
enum ServiceFlags : uint64_t {
    NODE_NONE = 0,
    NODE_NETWORK = (1 << 0),        // Full node, can serve full blocks
    NODE_BLOOM = (1 << 2),          // Supports bloom filtering
    NODE_COMPACT_FILTERS = (1 << 6), // Supports compact block filters
    NODE_NETWORK_LIMITED = (1 << 10), // Pruned node (limited block history)
    NODE_PQ = (1 << 24),            // Supports post-quantum protocols
};

/**
 * Check if a service flag is set.
 */
inline bool HasService(uint64_t nServices, ServiceFlags flag) {
    return (nServices & flag) == flag;
}

/**
 * Message header size (4 magic + 12 command + 4 length + 4 checksum).
 */
static constexpr size_t MESSAGE_HEADER_SIZE = 24;

/**
 * Maximum message payload size (32 MB for PQ signatures).
 */
static constexpr size_t MAX_MESSAGE_SIZE = 32 * 1024 * 1024;

/**
 * Maximum protocol message command length.
 */
static constexpr size_t MESSAGE_COMMAND_SIZE = 12;

/**
 * Network message header.
 *
 * Format:
 * - 4 bytes: magic (network identifier)
 * - 12 bytes: command (null-padded ASCII)
 * - 4 bytes: payload length
 * - 4 bytes: checksum (first 4 bytes of SHA3-256 hash)
 */
class CMessageHeader {
public:
    std::array<uint8_t, 4> pchMagic;
    std::array<char, MESSAGE_COMMAND_SIZE> pchCommand;
    uint32_t nPayloadLength;
    std::array<uint8_t, 4> pchChecksum;

    CMessageHeader();
    CMessageHeader(const std::array<uint8_t, 4>& magic,
                   std::string_view command,
                   uint32_t payloadLength);

    std::string GetCommand() const;
    bool IsValid(const std::array<uint8_t, 4>& expectedMagic) const;
    bool IsOversized() const { return nPayloadLength > MAX_MESSAGE_SIZE; }

    SERIALIZE_METHODS(CMessageHeader, obj) {
        READWRITE(obj.pchMagic);
        READWRITE(obj.pchCommand);
        READWRITE(obj.nPayloadLength);
        READWRITE(obj.pchChecksum);
    }
};

/**
 * Protocol message commands.
 */
namespace msg {
    // Handshake
    inline constexpr std::string_view VERSION = "version";
    inline constexpr std::string_view VERACK = "verack";
    // PQHANDSHAKE is reserved but not used - V2 transport (Kyber1024 + ChaCha20-Poly1305)
    // handles post-quantum key exchange at the transport layer, not the message layer.
    // This message exists for protocol extensibility but is not implemented.
    inline constexpr std::string_view PQHANDSHAKE = "pqhandshake";

    // Address discovery
    inline constexpr std::string_view ADDR = "addr";
    inline constexpr std::string_view ADDRV2 = "addrv2";
    inline constexpr std::string_view SENDADDRV2 = "sendaddrv2";  // BIP155: Signal addrv2 support
    inline constexpr std::string_view GETADDR = "getaddr";

    // Inventory
    inline constexpr std::string_view INV = "inv";
    inline constexpr std::string_view GETDATA = "getdata";
    inline constexpr std::string_view NOTFOUND = "notfound";

    // Blocks
    inline constexpr std::string_view BLOCK = "block";
    inline constexpr std::string_view GETBLOCKS = "getblocks";
    inline constexpr std::string_view GETHEADERS = "getheaders";
    inline constexpr std::string_view HEADERS = "headers";
    inline constexpr std::string_view CMPCTBLOCK = "cmpctblock";
    inline constexpr std::string_view GETBLOCKTXN = "getblocktxn";
    inline constexpr std::string_view BLOCKTXN = "blocktxn";

    // Transactions
    inline constexpr std::string_view TX = "tx";
    inline constexpr std::string_view MEMPOOL = "mempool";
    inline constexpr std::string_view WTXIDRELAY = "wtxidrelay";  // BIP339: Signal wtxid relay support

    // Transaction reconciliation (BIP330 Erlay)
    inline constexpr std::string_view SENDTXRCNCL = "sendtxrcncl";  // Signal reconciliation support
    inline constexpr std::string_view REQTXRCNCL = "reqtxrcncl";    // Request reconciliation
    inline constexpr std::string_view TXRCNCL = "txrcncl";          // Reconciliation response
    inline constexpr std::string_view SKETCH = "sketch";            // Minisketch data
    inline constexpr std::string_view REQSKETCHEXT = "reqsketchext"; // Request extended sketch

    // Ping/Pong
    inline constexpr std::string_view PING = "ping";
    inline constexpr std::string_view PONG = "pong";

    // Alerts and filtering
    inline constexpr std::string_view FILTERLOAD = "filterload";
    inline constexpr std::string_view FILTERADD = "filteradd";
    inline constexpr std::string_view FILTERCLEAR = "filterclear";
    inline constexpr std::string_view MERKLEBLOCK = "merkleblock";

    // Fees
    inline constexpr std::string_view FEEFILTER = "feefilter";

    // Compact filters (BIP157/158)
    inline constexpr std::string_view GETCFILTERS = "getcfilters";
    inline constexpr std::string_view CFILTER = "cfilter";
    inline constexpr std::string_view GETCFHEADERS = "getcfheaders";
    inline constexpr std::string_view CFHEADERS = "cfheaders";
    inline constexpr std::string_view GETCFCHECKPT = "getcfcheckpt";
    inline constexpr std::string_view CFCHECKPT = "cfcheckpt";

    // Misc
    inline constexpr std::string_view REJECT = "reject";
    inline constexpr std::string_view SENDHEADERS = "sendheaders";
    inline constexpr std::string_view SENDCMPCT = "sendcmpct";

    // Connection management
    inline constexpr std::string_view GOODBYE = "goodbye";  // Graceful disconnect notification
}

/**
 * Inventory types for INV and GETDATA messages.
 */
enum class InvType : uint32_t {
    ERR = 0,           // Not ERROR - conflicts with Windows macro
    MSG_TX = 1,
    MSG_BLOCK = 2,
    MSG_FILTERED_BLOCK = 3,
    MSG_CMPCT_BLOCK = 4,
};

/**
 * Inventory vector - identifies an object by type and hash.
 */
class CInv {
public:
    InvType type;
    uint256 hash;

    CInv() : type{InvType::ERR} {}
    CInv(InvType typeIn, const uint256& hashIn) : type{typeIn}, hash{hashIn} {}

    template<typename Stream>
    void Serialize(Stream& s) const {
        uint32_t nType = static_cast<uint32_t>(type);
        ::Serialize(s, nType);
        ::Serialize(s, hash);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        uint32_t nType;
        ::Unserialize(s, nType);
        type = static_cast<InvType>(nType);
        ::Unserialize(s, hash);
    }

    bool operator==(const CInv& other) const {
        return type == other.type && hash == other.hash;
    }

    bool operator<(const CInv& other) const {
        if (type != other.type) return type < other.type;
        return hash < other.hash;
    }

    std::string ToString() const;
    std::string GetCommand() const;
    bool IsKnownType() const;
};

/**
 * Reject message codes.
 */
enum class RejectCode : uint8_t {
    MALFORMED = 0x01,
    INVALID = 0x10,
    OBSOLETE = 0x11,
    ALREADY_HAVE = 0x12,  // Not DUPLICATE - conflicts with Windows macro
    NONSTANDARD = 0x40,
    DUST = 0x41,
    INSUFFICIENTFEE = 0x42,
    CHECKPOINT = 0x43,
};

/**
 * Get string representation of reject code.
 */
std::string RejectCodeToString(RejectCode code);

/**
 * Compute message checksum (first 4 bytes of SHA3-256).
 */
std::array<uint8_t, 4> ComputeChecksum(const uint8_t* data, size_t len);
std::array<uint8_t, 4> ComputeChecksum(const std::vector<uint8_t>& data);

} // namespace net

#endif // INTCOIN_NET_PROTOCOL_H
