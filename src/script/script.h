// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SCRIPT_SCRIPT_H
#define INTCOIN_SCRIPT_SCRIPT_H

#include <util/serialize.h>

#include <cstdint>
#include <string>
#include <vector>

/**
 * Script opcodes.
 *
 * Note: INTcoin uses a simplified script system focused on
 * post-quantum signatures (Dilithium5).
 */
enum opcodetype : uint8_t {
    // Push value
    OP_0 = 0x00,
    OP_FALSE = OP_0,
    OP_PUSHDATA1 = 0x4c,
    OP_PUSHDATA2 = 0x4d,
    OP_PUSHDATA4 = 0x4e,
    OP_1NEGATE = 0x4f,
    OP_RESERVED = 0x50,
    OP_1 = 0x51,
    OP_TRUE = OP_1,
    OP_2 = 0x52,
    OP_3 = 0x53,
    OP_4 = 0x54,
    OP_5 = 0x55,
    OP_6 = 0x56,
    OP_7 = 0x57,
    OP_8 = 0x58,
    OP_9 = 0x59,
    OP_10 = 0x5a,
    OP_11 = 0x5b,
    OP_12 = 0x5c,
    OP_13 = 0x5d,
    OP_14 = 0x5e,
    OP_15 = 0x5f,
    OP_16 = 0x60,

    // Control
    OP_NOP = 0x61,
    OP_VER = 0x62,
    OP_IF = 0x63,
    OP_NOTIF = 0x64,
    OP_VERIF = 0x65,
    OP_VERNOTIF = 0x66,
    OP_ELSE = 0x67,
    OP_ENDIF = 0x68,
    OP_VERIFY = 0x69,
    OP_RETURN = 0x6a,

    // Stack ops
    OP_TOALTSTACK = 0x6b,
    OP_FROMALTSTACK = 0x6c,
    OP_2DROP = 0x6d,
    OP_2DUP = 0x6e,
    OP_3DUP = 0x6f,
    OP_2OVER = 0x70,
    OP_2ROT = 0x71,
    OP_2SWAP = 0x72,
    OP_IFDUP = 0x73,
    OP_DEPTH = 0x74,
    OP_DROP = 0x75,
    OP_DUP = 0x76,
    OP_NIP = 0x77,
    OP_OVER = 0x78,
    OP_PICK = 0x79,
    OP_ROLL = 0x7a,
    OP_ROT = 0x7b,
    OP_SWAP = 0x7c,
    OP_TUCK = 0x7d,

    // Splice ops (disabled)
    OP_CAT = 0x7e,
    OP_SUBSTR = 0x7f,
    OP_LEFT = 0x80,
    OP_RIGHT = 0x81,
    OP_SIZE = 0x82,

    // Bit logic
    OP_INVERT = 0x83,
    OP_AND = 0x84,
    OP_OR = 0x85,
    OP_XOR = 0x86,
    OP_EQUAL = 0x87,
    OP_EQUALVERIFY = 0x88,
    OP_RESERVED1 = 0x89,
    OP_RESERVED2 = 0x8a,

    // Numeric
    OP_1ADD = 0x8b,
    OP_1SUB = 0x8c,
    OP_2MUL = 0x8d,
    OP_2DIV = 0x8e,
    OP_NEGATE = 0x8f,
    OP_ABS = 0x90,
    OP_NOT = 0x91,
    OP_0NOTEQUAL = 0x92,
    OP_ADD = 0x93,
    OP_SUB = 0x94,
    OP_MUL = 0x95,
    OP_DIV = 0x96,
    OP_MOD = 0x97,
    OP_LSHIFT = 0x98,
    OP_RSHIFT = 0x99,
    OP_BOOLAND = 0x9a,
    OP_BOOLOR = 0x9b,
    OP_NUMEQUAL = 0x9c,
    OP_NUMEQUALVERIFY = 0x9d,
    OP_NUMNOTEQUAL = 0x9e,
    OP_LESSTHAN = 0x9f,
    OP_GREATERTHAN = 0xa0,
    OP_LESSTHANOREQUAL = 0xa1,
    OP_GREATERTHANOREQUAL = 0xa2,
    OP_MIN = 0xa3,
    OP_MAX = 0xa4,
    OP_WITHIN = 0xa5,

    // Crypto
    OP_RIPEMD160 = 0xa6,
    OP_SHA1 = 0xa7,
    OP_SHA256 = 0xa8,
    OP_HASH160 = 0xa9,
    OP_HASH256 = 0xaa,
    OP_CODESEPARATOR = 0xab,
    OP_CHECKSIG = 0xac,
    OP_CHECKSIGVERIFY = 0xad,
    OP_CHECKMULTISIG = 0xae,
    OP_CHECKMULTISIGVERIFY = 0xaf,

    // Expansion
    OP_NOP1 = 0xb0,
    OP_CHECKLOCKTIMEVERIFY = 0xb1,
    OP_NOP2 = OP_CHECKLOCKTIMEVERIFY,
    OP_CHECKSEQUENCEVERIFY = 0xb2,
    OP_NOP3 = OP_CHECKSEQUENCEVERIFY,
    OP_NOP4 = 0xb3,
    OP_NOP5 = 0xb4,
    OP_NOP6 = 0xb5,
    OP_NOP7 = 0xb6,
    OP_NOP8 = 0xb7,
    OP_NOP9 = 0xb8,
    OP_NOP10 = 0xb9,

    // Post-quantum specific opcodes
    OP_CHECKSIG_DILITHIUM = 0xc0,  // Dilithium5 signature verification

    // Invalid
    OP_INVALIDOPCODE = 0xff,
};

// Maximum script element size (for Dilithium5 signatures: 4595 bytes)
static constexpr size_t MAX_SCRIPT_ELEMENT_SIZE = 5000;

// Maximum script size
static constexpr size_t MAX_SCRIPT_SIZE = 10000;

// Maximum number of public keys per multisig
static constexpr int MAX_PUBKEYS_PER_MULTISIG = 20;

// Maximum number of opcodes per script
static constexpr int MAX_OPS_PER_SCRIPT = 201;

// Maximum depth of IF/ELSE/ENDIF nesting
// Prevents memory exhaustion from deeply nested conditionals
static constexpr size_t MAX_CONDITIONAL_DEPTH = 100;

/**
 * Serialized script, used inside transaction inputs and outputs.
 */
class CScript : public std::vector<uint8_t> {
public:
    CScript() = default;

    CScript(const_iterator begin, const_iterator end) : std::vector<uint8_t>(begin, end) {}
    CScript(const uint8_t* begin, const uint8_t* end) : std::vector<uint8_t>(begin, end) {}
    explicit CScript(std::vector<uint8_t> data) : std::vector<uint8_t>(std::move(data)) {}

    // Push operations
    CScript& operator<<(opcodetype opcode) {
        push_back(static_cast<uint8_t>(opcode));
        return *this;
    }

    CScript& operator<<(int64_t n) {
        if (n == -1 || (n >= 1 && n <= 16)) {
            push_back(static_cast<uint8_t>(n + (OP_1 - 1)));
        } else if (n == 0) {
            push_back(OP_0);
        } else {
            // Encode as minimal-length little-endian
            std::vector<uint8_t> v;
            bool neg = n < 0;
            uint64_t absn = neg ? static_cast<uint64_t>(-n) : static_cast<uint64_t>(n);
            while (absn) {
                v.push_back(static_cast<uint8_t>(absn & 0xff));
                absn >>= 8;
            }
            if (v.back() & 0x80) {
                v.push_back(neg ? 0x80 : 0x00);
            } else if (neg) {
                v.back() |= 0x80;
            }
            *this << v;
        }
        return *this;
    }

    CScript& operator<<(const std::vector<uint8_t>& data) {
        if (data.size() < OP_PUSHDATA1) {
            push_back(static_cast<uint8_t>(data.size()));
        } else if (data.size() <= 0xff) {
            push_back(OP_PUSHDATA1);
            push_back(static_cast<uint8_t>(data.size()));
        } else if (data.size() <= 0xffff) {
            push_back(OP_PUSHDATA2);
            uint16_t len = static_cast<uint16_t>(data.size());
            push_back(static_cast<uint8_t>(len & 0xff));
            push_back(static_cast<uint8_t>((len >> 8) & 0xff));
        } else {
            push_back(OP_PUSHDATA4);
            uint32_t len = static_cast<uint32_t>(data.size());
            push_back(static_cast<uint8_t>(len & 0xff));
            push_back(static_cast<uint8_t>((len >> 8) & 0xff));
            push_back(static_cast<uint8_t>((len >> 16) & 0xff));
            push_back(static_cast<uint8_t>((len >> 24) & 0xff));
        }
        insert(end(), data.begin(), data.end());
        return *this;
    }

    // Script type detection
    bool IsPayToPublicKey() const;
    bool IsPayToPublicKeyHash() const;
    bool IsPayToScriptHash() const;
    bool IsUnspendable() const;

    // Check if script contains only push operations
    bool IsPushOnly() const;

    // Get human-readable representation
    std::string ToString() const;

    // Serialization (as raw bytes with CompactSize prefix)
    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, static_cast<const std::vector<uint8_t>&>(*this));
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        ::Unserialize(s, static_cast<std::vector<uint8_t>&>(*this));
    }
};

/**
 * Get the name of an opcode.
 */
std::string GetOpName(opcodetype opcode);

/**
 * Script destination types.
 */
enum class TxoutType {
    NONSTANDARD,
    PUBKEY,          // Pay to public key (P2PK)
    PUBKEYHASH,      // Pay to public key hash (P2PKH)
    SCRIPTHASH,      // Pay to script hash (P2SH)
    NULL_DATA,       // OP_RETURN data carrier
};

/**
 * Identify the type of a scriptPubKey.
 */
TxoutType Solver(const CScript& scriptPubKey, std::vector<std::vector<uint8_t>>& solutions);

#endif // INTCOIN_SCRIPT_SCRIPT_H
