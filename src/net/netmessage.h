// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_NETMESSAGE_H
#define INTCOIN_NET_NETMESSAGE_H

#include <net/protocol.h>
#include <net/netaddress.h>
#include <primitives/block.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <cstdint>
#include <string>
#include <vector>

namespace net {

/**
 * Version message - sent at start of connection.
 *
 * Format:
 * - nVersion: protocol version
 * - nServices: service flags
 * - nTime: timestamp
 * - addrTo: receiving node address
 * - addrFrom: sending node address
 * - nNonce: random nonce (for self-connection detection)
 * - strSubVer: user agent string
 * - nStartingHeight: best known block height
 * - fRelay: relay transactions flag
 */
class CVersionMessage {
public:
    int32_t nVersion{PROTOCOL_VERSION};
    uint64_t nServices{NODE_NETWORK | NODE_PQ};
    int64_t nTime{0};
    CAddress addrTo;
    CAddress addrFrom;
    uint64_t nNonce{0};
    std::string strSubVer;
    int32_t nStartingHeight{0};
    bool fRelay{true};

    CVersionMessage() = default;
    CVersionMessage(int32_t version, uint64_t services, int64_t time,
                    const CAddress& to, const CAddress& from,
                    uint64_t nonce, const std::string& subVer,
                    int32_t height, bool relay = true)
        : nVersion{version}, nServices{services}, nTime{time},
          addrTo{to}, addrFrom{from}, nNonce{nonce}, strSubVer{subVer},
          nStartingHeight{height}, fRelay{relay} {}

    SERIALIZE_METHODS(CVersionMessage, obj) {
        READWRITE(obj.nVersion);
        READWRITE(obj.nServices);
        READWRITE(obj.nTime);
        READWRITE(obj.addrTo);
        READWRITE(obj.addrFrom);
        READWRITE(obj.nNonce);
        READWRITE(obj.strSubVer);
        READWRITE(obj.nStartingHeight);
        READWRITE(obj.fRelay);
    }
};

/**
 * Addr message - list of known peers.
 */
class CAddrMessage {
public:
    std::vector<CAddress> vAddr;

    static constexpr size_t MAX_ADDR_TO_SEND = 1000;

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, vAddr);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        // Pre-flight size check: read vector size first
        CompactSize cs;
        cs.Unserialize(s);
        if (cs.n > MAX_ADDR_TO_SEND) {
            throw std::runtime_error("CAddrMessage: vector size exceeds limit");
        }
        vAddr.resize(cs.n);
        for (auto& addr : vAddr) {
            ::Unserialize(s, addr);
        }
    }
};

/**
 * GetBlocks/GetHeaders message - request block locator.
 */
class CBlockLocator {
public:
    std::vector<uint256> vHave;

    CBlockLocator() = default;
    explicit CBlockLocator(std::vector<uint256> have) : vHave{std::move(have)} {}

    SERIALIZE_METHODS(CBlockLocator, obj) {
        READWRITE(obj.vHave);
    }

    bool IsNull() const { return vHave.empty(); }
    void SetNull() { vHave.clear(); }
};

/**
 * GetBlocks message.
 */
class CGetBlocksMessage {
public:
    CBlockLocator locator;
    uint256 hashStop;

    SERIALIZE_METHODS(CGetBlocksMessage, obj) {
        READWRITE(obj.locator);
        READWRITE(obj.hashStop);
    }
};

/**
 * GetHeaders message.
 */
class CGetHeadersMessage {
public:
    CBlockLocator locator;
    uint256 hashStop;

    SERIALIZE_METHODS(CGetHeadersMessage, obj) {
        READWRITE(obj.locator);
        READWRITE(obj.hashStop);
    }
};

/**
 * Inv/GetData message - list of inventory items.
 */
class CInvMessage {
public:
    std::vector<CInv> vInv;

    static constexpr size_t MAX_INV_SIZE = 50000;

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, vInv);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        // Pre-flight size check: read vector size first
        CompactSize cs;
        cs.Unserialize(s);
        if (cs.n > MAX_INV_SIZE) {
            throw std::runtime_error("CInvMessage: vector size exceeds limit");
        }
        vInv.resize(cs.n);
        for (auto& inv : vInv) {
            ::Unserialize(s, inv);
        }
    }
};

/**
 * Headers message - list of block headers.
 */
class CHeadersMessage {
public:
    std::vector<CBlockHeader> vHeaders;

    static constexpr size_t MAX_HEADERS = 2000;

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, vHeaders);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        // Pre-flight size check: read vector size first
        CompactSize cs;
        cs.Unserialize(s);
        if (cs.n > MAX_HEADERS) {
            throw std::runtime_error("CHeadersMessage: vector size exceeds limit");
        }
        vHeaders.resize(cs.n);
        for (auto& header : vHeaders) {
            ::Unserialize(s, header);
        }
    }
};

/**
 * Ping message.
 */
class CPingMessage {
public:
    uint64_t nNonce{0};

    CPingMessage() = default;
    explicit CPingMessage(uint64_t nonce) : nNonce{nonce} {}

    SERIALIZE_METHODS(CPingMessage, obj) {
        READWRITE(obj.nNonce);
    }
};

/**
 * Pong message.
 */
class CPongMessage {
public:
    uint64_t nNonce{0};

    CPongMessage() = default;
    explicit CPongMessage(uint64_t nonce) : nNonce{nonce} {}

    SERIALIZE_METHODS(CPongMessage, obj) {
        READWRITE(obj.nNonce);
    }
};

/**
 * Reject message.
 */
class CRejectMessage {
public:
    std::string strMessage;
    uint8_t ccode{0};
    std::string strReason;
    uint256 hashData;

    CRejectMessage() = default;
    CRejectMessage(const std::string& msg, RejectCode code,
                   const std::string& reason, const uint256& hash = uint256())
        : strMessage{msg}, ccode{static_cast<uint8_t>(code)},
          strReason{reason}, hashData{hash} {}

    SERIALIZE_METHODS(CRejectMessage, obj) {
        READWRITE(obj.strMessage);
        READWRITE(obj.ccode);
        READWRITE(obj.strReason);
        if (obj.strMessage == "block" || obj.strMessage == "tx") {
            READWRITE(obj.hashData);
        }
    }
};

/**
 * FeeFilter message - minimum fee for relay.
 */
class CFeeFilterMessage {
public:
    int64_t nFeeRate{0};

    CFeeFilterMessage() = default;
    explicit CFeeFilterMessage(int64_t feeRate) : nFeeRate{feeRate} {}

    SERIALIZE_METHODS(CFeeFilterMessage, obj) {
        READWRITE(obj.nFeeRate);
    }
};

/**
 * SendCompact message - request compact blocks.
 */
class CSendCompactMessage {
public:
    bool fAnnounceUsingCmpctBlock{false};
    uint64_t nVersion{1};

    SERIALIZE_METHODS(CSendCompactMessage, obj) {
        READWRITE(obj.fAnnounceUsingCmpctBlock);
        READWRITE(obj.nVersion);
    }
};

/**
 * Network message with header and payload.
 */
class CNetMessage {
public:
    CMessageHeader header;
    std::vector<uint8_t> payload;

    CNetMessage() = default;
    CNetMessage(const std::array<uint8_t, 4>& magic,
                std::string_view command,
                std::vector<uint8_t> data);

    /**
     * Check if message is complete (header + payload received).
     */
    bool IsComplete() const;

    /**
     * Verify checksum.
     */
    bool VerifyChecksum() const;

    /**
     * Get command string.
     */
    std::string GetCommand() const { return header.GetCommand(); }

    /**
     * Serialize message to wire format.
     */
    std::vector<uint8_t> Serialize() const;
};

/**
 * Build a network message from a serializable object.
 */
template<typename T>
CNetMessage MakeMessage(const std::array<uint8_t, 4>& magic,
                        std::string_view command,
                        const T& obj)
{
    std::vector<uint8_t> payload;
    VectorWriter writer(payload);
    obj.Serialize(writer);
    return CNetMessage(magic, command, std::move(payload));
}

} // namespace net

#endif // INTCOIN_NET_NETMESSAGE_H
