// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <script/script.h>

#include <sstream>
#include <iomanip>

/**
 * Get the human-readable name for a script opcode.
 * Returns the standard BIP naming (e.g., "OP_DUP", "OP_CHECKSIG_DILITHIUM").
 */
std::string GetOpName(opcodetype opcode) {
    switch (opcode) {
    case OP_0: return "OP_0";
    case OP_PUSHDATA1: return "OP_PUSHDATA1";
    case OP_PUSHDATA2: return "OP_PUSHDATA2";
    case OP_PUSHDATA4: return "OP_PUSHDATA4";
    case OP_1NEGATE: return "OP_1NEGATE";
    case OP_RESERVED: return "OP_RESERVED";
    case OP_1: return "OP_1";
    case OP_2: return "OP_2";
    case OP_3: return "OP_3";
    case OP_4: return "OP_4";
    case OP_5: return "OP_5";
    case OP_6: return "OP_6";
    case OP_7: return "OP_7";
    case OP_8: return "OP_8";
    case OP_9: return "OP_9";
    case OP_10: return "OP_10";
    case OP_11: return "OP_11";
    case OP_12: return "OP_12";
    case OP_13: return "OP_13";
    case OP_14: return "OP_14";
    case OP_15: return "OP_15";
    case OP_16: return "OP_16";

    case OP_NOP: return "OP_NOP";
    case OP_VER: return "OP_VER";
    case OP_IF: return "OP_IF";
    case OP_NOTIF: return "OP_NOTIF";
    case OP_VERIF: return "OP_VERIF";
    case OP_VERNOTIF: return "OP_VERNOTIF";
    case OP_ELSE: return "OP_ELSE";
    case OP_ENDIF: return "OP_ENDIF";
    case OP_VERIFY: return "OP_VERIFY";
    case OP_RETURN: return "OP_RETURN";

    case OP_TOALTSTACK: return "OP_TOALTSTACK";
    case OP_FROMALTSTACK: return "OP_FROMALTSTACK";
    case OP_2DROP: return "OP_2DROP";
    case OP_2DUP: return "OP_2DUP";
    case OP_3DUP: return "OP_3DUP";
    case OP_2OVER: return "OP_2OVER";
    case OP_2ROT: return "OP_2ROT";
    case OP_2SWAP: return "OP_2SWAP";
    case OP_IFDUP: return "OP_IFDUP";
    case OP_DEPTH: return "OP_DEPTH";
    case OP_DROP: return "OP_DROP";
    case OP_DUP: return "OP_DUP";
    case OP_NIP: return "OP_NIP";
    case OP_OVER: return "OP_OVER";
    case OP_PICK: return "OP_PICK";
    case OP_ROLL: return "OP_ROLL";
    case OP_ROT: return "OP_ROT";
    case OP_SWAP: return "OP_SWAP";
    case OP_TUCK: return "OP_TUCK";

    case OP_CAT: return "OP_CAT";
    case OP_SUBSTR: return "OP_SUBSTR";
    case OP_LEFT: return "OP_LEFT";
    case OP_RIGHT: return "OP_RIGHT";
    case OP_SIZE: return "OP_SIZE";

    case OP_INVERT: return "OP_INVERT";
    case OP_AND: return "OP_AND";
    case OP_OR: return "OP_OR";
    case OP_XOR: return "OP_XOR";
    case OP_EQUAL: return "OP_EQUAL";
    case OP_EQUALVERIFY: return "OP_EQUALVERIFY";
    case OP_RESERVED1: return "OP_RESERVED1";
    case OP_RESERVED2: return "OP_RESERVED2";

    case OP_1ADD: return "OP_1ADD";
    case OP_1SUB: return "OP_1SUB";
    case OP_2MUL: return "OP_2MUL";
    case OP_2DIV: return "OP_2DIV";
    case OP_NEGATE: return "OP_NEGATE";
    case OP_ABS: return "OP_ABS";
    case OP_NOT: return "OP_NOT";
    case OP_0NOTEQUAL: return "OP_0NOTEQUAL";
    case OP_ADD: return "OP_ADD";
    case OP_SUB: return "OP_SUB";
    case OP_MUL: return "OP_MUL";
    case OP_DIV: return "OP_DIV";
    case OP_MOD: return "OP_MOD";
    case OP_LSHIFT: return "OP_LSHIFT";
    case OP_RSHIFT: return "OP_RSHIFT";
    case OP_BOOLAND: return "OP_BOOLAND";
    case OP_BOOLOR: return "OP_BOOLOR";
    case OP_NUMEQUAL: return "OP_NUMEQUAL";
    case OP_NUMEQUALVERIFY: return "OP_NUMEQUALVERIFY";
    case OP_NUMNOTEQUAL: return "OP_NUMNOTEQUAL";
    case OP_LESSTHAN: return "OP_LESSTHAN";
    case OP_GREATERTHAN: return "OP_GREATERTHAN";
    case OP_LESSTHANOREQUAL: return "OP_LESSTHANOREQUAL";
    case OP_GREATERTHANOREQUAL: return "OP_GREATERTHANOREQUAL";
    case OP_MIN: return "OP_MIN";
    case OP_MAX: return "OP_MAX";
    case OP_WITHIN: return "OP_WITHIN";

    case OP_RIPEMD160: return "OP_RIPEMD160";
    case OP_SHA1: return "OP_SHA1";
    case OP_SHA256: return "OP_SHA256";
    case OP_HASH160: return "OP_HASH160";
    case OP_HASH256: return "OP_HASH256";
    case OP_CODESEPARATOR: return "OP_CODESEPARATOR";
    case OP_CHECKSIG: return "OP_CHECKSIG";
    case OP_CHECKSIGVERIFY: return "OP_CHECKSIGVERIFY";
    case OP_CHECKMULTISIG: return "OP_CHECKMULTISIG";
    case OP_CHECKMULTISIGVERIFY: return "OP_CHECKMULTISIGVERIFY";

    case OP_NOP1: return "OP_NOP1";
    case OP_CHECKLOCKTIMEVERIFY: return "OP_CHECKLOCKTIMEVERIFY";
    case OP_CHECKSEQUENCEVERIFY: return "OP_CHECKSEQUENCEVERIFY";
    case OP_NOP4: return "OP_NOP4";
    case OP_NOP5: return "OP_NOP5";
    case OP_NOP6: return "OP_NOP6";
    case OP_NOP7: return "OP_NOP7";
    case OP_NOP8: return "OP_NOP8";
    case OP_NOP9: return "OP_NOP9";
    case OP_NOP10: return "OP_NOP10";

    case OP_CHECKSIG_DILITHIUM: return "OP_CHECKSIG_DILITHIUM";

    case OP_INVALIDOPCODE: return "OP_INVALIDOPCODE";

    default: return "OP_UNKNOWN";
    }
}

bool CScript::IsPushOnly() const {
    for (auto it = begin(); it != end();) {
        opcodetype opcode = static_cast<opcodetype>(*it++);

        if (opcode > OP_16) {
            return false;
        }

        // Skip over push data
        if (opcode > OP_0 && opcode < OP_PUSHDATA1) {
            size_t nSize = static_cast<size_t>(opcode);
            if (static_cast<size_t>(end() - it) < nSize) return false;
            it += nSize;
        } else if (opcode == OP_PUSHDATA1) {
            if (it == end()) return false;
            size_t nSize = *it++;
            if (static_cast<size_t>(end() - it) < nSize) return false;
            it += nSize;
        } else if (opcode == OP_PUSHDATA2) {
            if (static_cast<size_t>(end() - it) < 2) return false;
            size_t nSize = *it | (static_cast<size_t>(*(it + 1)) << 8);
            it += 2;
            if (static_cast<size_t>(end() - it) < nSize) return false;
            it += nSize;
        } else if (opcode == OP_PUSHDATA4) {
            if (static_cast<size_t>(end() - it) < 4) return false;
            size_t nSize = *it | (static_cast<size_t>(*(it + 1)) << 8) |
                           (static_cast<size_t>(*(it + 2)) << 16) |
                           (static_cast<size_t>(*(it + 3)) << 24);
            it += 4;
            if (static_cast<size_t>(end() - it) < nSize) return false;
            it += nSize;
        }
    }
    return true;
}

bool CScript::IsPayToPublicKey() const {
    // Dilithium5 pubkey is 2592 bytes
    // P2PK: OP_PUSHDATA2 + 2 len bytes + 2592 bytes + OP_CHECKSIG[_DILITHIUM]
    // Size: 1 + 2 + 2592 + 1 = 2596 bytes
    if (size() < 2596) return false;

    auto it = begin();
    if (*it == OP_PUSHDATA2) {
        if (size() < 4) return false;
        size_t len = *(it + 1) | (static_cast<size_t>(*(it + 2)) << 8);
        if (len != 2592) return false;  // Dilithium5 pubkey size
        // Total size: 1 (OP_PUSHDATA2) + 2 (length) + len + 1 (OP_CHECKSIG) = 3 + len + 1
        if (size() != 3 + len + 1) return false;
        // Accept both OP_CHECKSIG and OP_CHECKSIG_DILITHIUM for INTcoin compatibility
        uint8_t lastOp = (*this)[size() - 1];
        if (lastOp != OP_CHECKSIG && lastOp != OP_CHECKSIG_DILITHIUM) return false;
        return true;
    }
    return false;
}

bool CScript::IsPayToPublicKeyHash() const {
    // P2PKH: OP_DUP OP_HASH160 <20 bytes> OP_EQUALVERIFY OP_CHECKSIG[_DILITHIUM]
    // Accept both OP_CHECKSIG and OP_CHECKSIG_DILITHIUM for INTcoin compatibility
    return size() == 25 &&
           (*this)[0] == OP_DUP &&
           (*this)[1] == OP_HASH160 &&
           (*this)[2] == 20 &&
           (*this)[23] == OP_EQUALVERIFY &&
           ((*this)[24] == OP_CHECKSIG || (*this)[24] == OP_CHECKSIG_DILITHIUM);
}

bool CScript::IsPayToScriptHash() const {
    // P2SH: OP_HASH160 <20 bytes> OP_EQUAL
    return size() == 23 &&
           (*this)[0] == OP_HASH160 &&
           (*this)[1] == 20 &&
           (*this)[22] == OP_EQUAL;
}

bool CScript::IsUnspendable() const {
    return !empty() && (*this)[0] == OP_RETURN;
}

std::string CScript::ToString() const {
    std::ostringstream ss;
    auto it = begin();

    while (it != end()) {
        if (!ss.str().empty()) ss << " ";

        opcodetype opcode = static_cast<opcodetype>(*it++);

        if (opcode <= OP_PUSHDATA4) {
            size_t nSize = 0;
            if (opcode < OP_PUSHDATA1) {
                nSize = opcode;
            } else if (opcode == OP_PUSHDATA1) {
                if (it == end()) break;
                nSize = *it++;
            } else if (opcode == OP_PUSHDATA2) {
                if (static_cast<size_t>(end() - it) < 2) break;
                nSize = *it | (static_cast<size_t>(*(it + 1)) << 8);
                it += 2;
            } else if (opcode == OP_PUSHDATA4) {
                if (static_cast<size_t>(end() - it) < 4) break;
                nSize = *it | (static_cast<size_t>(*(it + 1)) << 8) |
                        (static_cast<size_t>(*(it + 2)) << 16) |
                        (static_cast<size_t>(*(it + 3)) << 24);
                it += 4;
            }

            if (static_cast<size_t>(end() - it) < nSize) break;

            if (nSize <= 4) {
                // Show small values as integers
                int64_t val = 0;
                for (size_t i = 0; i < nSize; i++) {
                    val |= static_cast<int64_t>(*(it + i)) << (8 * i);
                }
                ss << val;
            } else {
                // Show larger data as hex
                ss << "[" << nSize << " bytes]";
            }
            it += nSize;
        } else {
            ss << GetOpName(opcode);
        }
    }

    return ss.str();
}

TxoutType Solver(const CScript& scriptPubKey, std::vector<std::vector<uint8_t>>& solutions) {
    solutions.clear();

    // OP_RETURN
    if (scriptPubKey.IsUnspendable()) {
        return TxoutType::NULL_DATA;
    }

    // P2PKH
    if (scriptPubKey.IsPayToPublicKeyHash()) {
        solutions.emplace_back(scriptPubKey.begin() + 3, scriptPubKey.begin() + 23);
        return TxoutType::PUBKEYHASH;
    }

    // P2SH
    if (scriptPubKey.IsPayToScriptHash()) {
        solutions.emplace_back(scriptPubKey.begin() + 2, scriptPubKey.begin() + 22);
        return TxoutType::SCRIPTHASH;
    }

    // P2PK (with Dilithium5)
    if (scriptPubKey.IsPayToPublicKey()) {
        // Extract the public key
        auto it = scriptPubKey.begin() + 1;
        size_t len = *it | (static_cast<size_t>(*(it + 1)) << 8);
        it += 2;
        solutions.emplace_back(it, it + len);
        return TxoutType::PUBKEY;
    }

    return TxoutType::NONSTANDARD;
}
