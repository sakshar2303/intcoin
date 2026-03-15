// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <script/interpreter.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>

#include <algorithm>
#include <cassert>
#include <limits>

using crypto::SHA3_256;

const char* ScriptErrorString(ScriptError err) {
    switch (err) {
        case ScriptError::OK: return "No error";
        case ScriptError::UNKNOWN_ERROR: return "Unknown error";
        case ScriptError::EVAL_FALSE: return "Script evaluated without error but finished with a false/empty top stack element";
        case ScriptError::OP_RETURN: return "OP_RETURN was encountered";
        case ScriptError::SCRIPT_SIZE: return "Script is too large";
        case ScriptError::PUSH_SIZE: return "Push value size limit exceeded";
        case ScriptError::OP_COUNT: return "Operation limit exceeded";
        case ScriptError::STACK_SIZE: return "Stack size limit exceeded";
        case ScriptError::SIG_SIZE: return "Signature size limit exceeded";
        case ScriptError::PUBKEY_SIZE: return "Public key size limit exceeded";
        case ScriptError::SIG_VERIFY: return "Signature verification failed";
        case ScriptError::SIG_NULLFAIL: return "Signature must be zero for failed CHECKSIG operation";
        case ScriptError::SIG_BADLENGTH: return "Signature has invalid length";
        case ScriptError::PUBKEY_BADLENGTH: return "Public key has invalid length";
        case ScriptError::MINIMALDATA: return "Data push is not minimal";
        case ScriptError::BAD_OPCODE: return "Opcode missing or not understood";
        case ScriptError::DISABLED_OPCODE: return "Attempted to use a disabled opcode";
        case ScriptError::INVALID_STACK_OPERATION: return "Operation not valid with the current stack size";
        case ScriptError::INVALID_ALTSTACK_OPERATION: return "Operation not valid with the current altstack size";
        case ScriptError::UNBALANCED_CONDITIONAL: return "Invalid OP_IF construction";
        case ScriptError::UNSATISFIED_LOCKTIME: return "Locktime requirement not satisfied";
        case ScriptError::NEGATIVE_LOCKTIME: return "Negative locktime";
        case ScriptError::VERIFY: return "OP_VERIFY failed";
        case ScriptError::EQUALVERIFY: return "OP_EQUALVERIFY failed";
        case ScriptError::NUMEQUALVERIFY: return "OP_NUMEQUALVERIFY failed";
        case ScriptError::CHECKMULTISIG_UNSUPPORTED: return "OP_CHECKMULTISIG not supported - INTcoin uses post-quantum single signatures only";
        case ScriptError::NUMERIC_OVERFLOW: return "Numeric overflow in script operation";
        case ScriptError::INVALID_SIGHASH_TYPE: return "Invalid signature hash type";
        case ScriptError::SIGHASH_SINGLE_MISMATCH: return "SIGHASH_SINGLE with out-of-range output index";
        default: return "Unknown error";
    }
}

// Maximum stack size
static constexpr size_t MAX_STACK_SIZE = 1000;

// CScriptNum implementation
CScriptNum::CScriptNum(const std::vector<uint8_t>& vch, bool fRequireMinimal, size_t nMaxNumSize) {
    if (vch.size() > nMaxNumSize) {
        throw std::runtime_error("script number overflow");
    }
    if (fRequireMinimal && !vch.empty()) {
        // Check that the number is encoded with the minimum possible number of bytes.
        if ((vch.back() & 0x7f) == 0) {
            if (vch.size() <= 1 || (vch[vch.size() - 2] & 0x80) == 0) {
                throw std::runtime_error("non-minimally encoded script number");
            }
        }
    }

    m_value = 0;
    if (vch.empty()) {
        return;
    }

    for (size_t i = 0; i < vch.size(); i++) {
        m_value |= static_cast<int64_t>(vch[i]) << (8 * i);
    }

    // If the input vector's most significant byte is 0x80, remove it from
    // the result's msb and return a negative.
    if (vch.back() & 0x80) {
        m_value &= ~(0x80LL << (8 * (vch.size() - 1)));
        // SECURITY FIX: INT64_MIN negation is undefined behavior
        // Reject values that would result in INT64_MIN after negation
        if (m_value == std::numeric_limits<int64_t>::min()) {
            throw std::runtime_error("script number negation overflow");
        }
        m_value = -m_value;
    }
}

std::vector<uint8_t> CScriptNum::getvch() const {
    if (m_value == 0) {
        return {};
    }

    std::vector<uint8_t> result;
    bool neg = m_value < 0;

    // Guard against INT64_MIN negation (undefined behavior in C++)
    // This should never happen due to constructor/operator guards, but
    // defense-in-depth ensures safety even if those are bypassed.
    if (neg && m_value == std::numeric_limits<int64_t>::min()) {
        throw std::runtime_error("CScriptNum: cannot serialize INT64_MIN");
    }

    uint64_t absvalue = neg ? static_cast<uint64_t>(-m_value) : static_cast<uint64_t>(m_value);

    while (absvalue) {
        result.push_back(static_cast<uint8_t>(absvalue & 0xff));
        absvalue >>= 8;
    }

    // If the most significant byte is >= 0x80 and the value is positive,
    // push a new zero-byte to make the significant byte < 0x80 again.
    // If the most significant byte is >= 0x80 and the value is negative,
    // push a new 0x80 byte to indicate negative.
    if (result.back() & 0x80) {
        result.push_back(neg ? 0x80 : 0x00);
    } else if (neg) {
        result.back() |= 0x80;
    }

    return result;
}

// Get next opcode from script
bool GetOp(CScript::const_iterator& pc, CScript::const_iterator pend,
           opcodetype& opcode, std::vector<uint8_t>* data) {
    if (data) data->clear();
    if (pc >= pend) return false;

    opcode = static_cast<opcodetype>(*pc++);

    // Immediate operand
    if (opcode <= OP_PUSHDATA4) {
        size_t nSize = 0;
        if (opcode < OP_PUSHDATA1) {
            nSize = opcode;
        } else if (opcode == OP_PUSHDATA1) {
            if (pc >= pend) return false;
            nSize = *pc++;
        } else if (opcode == OP_PUSHDATA2) {
            if (static_cast<size_t>(pend - pc) < 2) return false;
            nSize = *pc | (static_cast<size_t>(*(pc + 1)) << 8);
            pc += 2;
        } else if (opcode == OP_PUSHDATA4) {
            if (static_cast<size_t>(pend - pc) < 4) return false;
            nSize = *pc | (static_cast<size_t>(*(pc + 1)) << 8) |
                    (static_cast<size_t>(*(pc + 2)) << 16) |
                    (static_cast<size_t>(*(pc + 3)) << 24);
            pc += 4;
        }

        if (static_cast<size_t>(pend - pc) < nSize) return false;
        if (data) {
            data->assign(pc, pc + nSize);
        }
        pc += nSize;
    }

    return true;
}

// Cast bool to stack element
static std::vector<uint8_t> CastToBool(const std::vector<uint8_t>& vch) {
    for (size_t i = 0; i < vch.size(); i++) {
        if (vch[i] != 0) {
            // Negative zero
            if (i == vch.size() - 1 && vch[i] == 0x80)
                return {};
            return {1};
        }
    }
    return {};
}

// Optimized: check truth value without allocating a temporary vector
static bool IsTrue(const std::vector<uint8_t>& vch) {
    for (size_t i = 0; i < vch.size(); i++) {
        if (vch[i] != 0) {
            // Negative zero is false
            if (i == vch.size() - 1 && vch[i] == 0x80)
                return false;
            return true;
        }
    }
    return false;
}

// Helper to validate SIGHASH type
static bool IsValidSigHashType(uint32_t nHashType) {
    uint32_t baseType = nHashType & 0x1f;
    // Valid base types: SIGHASH_ALL (1), SIGHASH_NONE (2), SIGHASH_SINGLE (3)
    if (baseType < SIGHASH_ALL || baseType > SIGHASH_SINGLE) {
        return false;
    }
    // Only SIGHASH_ANYONECANPAY (0x80) is a valid modifier
    uint32_t modifier = nHashType & ~0x1f;
    if (modifier != 0 && modifier != SIGHASH_ANYONECANPAY) {
        return false;
    }
    return true;
}

// Compute signature hash
uint256 SignatureHash(const CScript& scriptCode,
                      const CTransaction& tx,
                      unsigned int nIn,
                      uint32_t nHashType,
                      int64_t /* amount */,
                      ScriptError* serror) {
    // SECURITY FIX: Validate hash type before proceeding
    if (!IsValidSigHashType(nHashType)) {
        if (serror) *serror = ScriptError::INVALID_SIGHASH_TYPE;
        return uint256::ZERO;
    }

    // SECURITY FIX: Validate input index bounds
    if (nIn >= tx.vin.size()) {
        if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
        return uint256::ZERO;
    }

    // Simplified sighash (similar to SIGHASH_ALL)
    SHA3_256 hasher;
    hasher.Init();

    // Serialize version
    std::vector<uint8_t> data;
    VectorWriter writer(data);
    ::Serialize(writer, tx.nVersion);

    // Serialize inputs
    if (!(nHashType & SIGHASH_ANYONECANPAY)) {
        ::Serialize(writer, static_cast<uint64_t>(tx.vin.size()));
        for (size_t i = 0; i < tx.vin.size(); i++) {
            ::Serialize(writer, tx.vin[i].prevout);
            if (i == nIn) {
                // Include scriptCode for the input being signed
                ::Serialize(writer, scriptCode);
            } else {
                // Empty script for other inputs
                ::Serialize(writer, std::vector<uint8_t>());
            }
            if ((nHashType & 0x1f) == SIGHASH_NONE ||
                ((nHashType & 0x1f) == SIGHASH_SINGLE && i != nIn)) {
                ::Serialize(writer, static_cast<uint32_t>(0));
            } else {
                ::Serialize(writer, tx.vin[i].nSequence);
            }
        }
    } else {
        // ANYONECANPAY: only sign current input
        ::Serialize(writer, static_cast<uint64_t>(1));
        ::Serialize(writer, tx.vin[nIn].prevout);
        ::Serialize(writer, scriptCode);
        ::Serialize(writer, tx.vin[nIn].nSequence);
    }

    // Serialize outputs
    if ((nHashType & 0x1f) == SIGHASH_NONE) {
        ::Serialize(writer, static_cast<uint64_t>(0));
    } else if ((nHashType & 0x1f) == SIGHASH_SINGLE) {
        // SECURITY FIX: Properly return error for out-of-range SIGHASH_SINGLE
        if (nIn >= tx.vout.size()) {
            if (serror) *serror = ScriptError::SIGHASH_SINGLE_MISMATCH;
            return uint256::ZERO;
        }
        ::Serialize(writer, static_cast<uint64_t>(nIn + 1));
        for (size_t i = 0; i < nIn; i++) {
            // Empty outputs before nIn
            ::Serialize(writer, static_cast<int64_t>(-1));
            ::Serialize(writer, std::vector<uint8_t>());
        }
        ::Serialize(writer, tx.vout[nIn]);
    } else {
        // SIGHASH_ALL
        ::Serialize(writer, static_cast<uint64_t>(tx.vout.size()));
        for (const auto& out : tx.vout) {
            ::Serialize(writer, out);
        }
    }

    // Serialize locktime
    ::Serialize(writer, tx.nLockTime);

    // Append hash type
    ::Serialize(writer, nHashType);

    hasher.Update(crypto::ByteSpan{data.data(), data.size()});
    if (serror) *serror = ScriptError::OK;
    return uint256(hasher.Finalize());
}

// TransactionSignatureChecker implementation
bool TransactionSignatureChecker::CheckSignature(const std::vector<uint8_t>& signature,
                                                  const std::vector<uint8_t>& pubkey,
                                                  const uint256& sighash) const {
    // Use Dilithium5 signature verification
    auto& sig_scheme = crypto::GetSignatureScheme();

    // Validate sizes
    if (pubkey.size() != crypto::DILITHIUM5_PUBKEY_SIZE) {
        return false;
    }
    if (signature.size() != crypto::DILITHIUM5_SIGNATURE_SIZE) {
        return false;
    }

    // Verify signature
    crypto::CryptoError err = sig_scheme.Verify(
        crypto::ByteSpan{pubkey.data(), pubkey.size()},
        crypto::ByteSpan{sighash.data(), sighash.size()},
        crypto::ByteSpan{signature.data(), signature.size()}
    );

    return err == crypto::CryptoError::OK;
}

bool TransactionSignatureChecker::CheckLockTime(int64_t nLockTime) const {
    // SECURITY FIX: Bounds check m_nIn before accessing vin
    if (m_nIn >= m_tx->vin.size()) {
        return false;
    }

    // There are two kinds of nLockTime: block height and block time.
    // Block height is < 500000000, block time is >= 500000000.
    // We cannot compare the two types.
    if (!((m_tx->nLockTime < 500000000 && nLockTime < 500000000) ||
          (m_tx->nLockTime >= 500000000 && nLockTime >= 500000000))) {
        return false;
    }

    // Now that we know we're comparing apples-to-apples, check for failure.
    if (nLockTime > static_cast<int64_t>(m_tx->nLockTime)) {
        return false;
    }

    // Finally the nSequence of the input must not be sequence_final.
    if (m_tx->vin[m_nIn].nSequence == CTxIn::SEQUENCE_FINAL) {
        return false;
    }

    return true;
}

bool TransactionSignatureChecker::CheckSequence(int64_t nSequence) const {
    // SECURITY FIX: Bounds check m_nIn before accessing vin
    if (m_nIn >= m_tx->vin.size()) {
        return false;
    }

    // Relative locktime is disabled
    if (m_tx->vin[m_nIn].nSequence & CTxIn::SEQUENCE_LOCKTIME_DISABLE_FLAG) {
        return false;
    }

    // Compare sequence to nSequence constraint
    uint32_t txSequence = m_tx->vin[m_nIn].nSequence & CTxIn::SEQUENCE_LOCKTIME_MASK;
    uint32_t reqSequence = static_cast<uint32_t>(nSequence) & CTxIn::SEQUENCE_LOCKTIME_MASK;

    // Compare sequence types (time vs height)
    bool txIsTime = (m_tx->vin[m_nIn].nSequence & CTxIn::SEQUENCE_LOCKTIME_TYPE_FLAG) != 0;
    bool reqIsTime = (static_cast<uint32_t>(nSequence) & CTxIn::SEQUENCE_LOCKTIME_TYPE_FLAG) != 0;

    if (txIsTime != reqIsTime) {
        return false;
    }

    return txSequence >= reqSequence;
}

uint256 TransactionSignatureChecker::ComputeSigHash(const CScript& scriptCode,
                                                     uint32_t nHashType) const {
    return SignatureHash(scriptCode, *m_tx, m_nIn, nHashType, m_amount, nullptr);
}

// Evaluate script
bool EvalScript(std::vector<std::vector<uint8_t>>& stack,
                const CScript& script,
                uint32_t flags,
                const BaseSignatureChecker& checker,
                ScriptError* serror) {
    if (serror) *serror = ScriptError::UNKNOWN_ERROR;

    // Script size check
    if (script.size() > MAX_SCRIPT_SIZE) {
        if (serror) *serror = ScriptError::SCRIPT_SIZE;
        return false;
    }

    CScript::const_iterator pc = script.begin();
    CScript::const_iterator pend = script.end();
    CScript::const_iterator pbegincodehash = script.begin();

    std::vector<std::vector<uint8_t>> altstack;
    std::vector<bool> vfExec;  // Execution stack for IF/ELSE/ENDIF

    int nOpCount = 0;

    try {
        while (pc < pend) {
            bool fExec = vfExec.empty() || vfExec.back();

            opcodetype opcode;
            std::vector<uint8_t> vchPushValue;
            if (!GetOp(pc, pend, opcode, &vchPushValue)) {
                if (serror) *serror = ScriptError::BAD_OPCODE;
                return false;
            }

            // Push value size check
            if (vchPushValue.size() > MAX_SCRIPT_ELEMENT_SIZE) {
                if (serror) *serror = ScriptError::PUSH_SIZE;
                return false;
            }

            // Opcode count check (expensive ops)
            if (opcode > OP_16 && ++nOpCount > MAX_OPS_PER_SCRIPT) {
                if (serror) *serror = ScriptError::OP_COUNT;
                return false;
            }

            // Disabled opcodes
            if (opcode == OP_CAT || opcode == OP_SUBSTR || opcode == OP_LEFT ||
                opcode == OP_RIGHT || opcode == OP_INVERT || opcode == OP_AND ||
                opcode == OP_OR || opcode == OP_XOR || opcode == OP_2MUL ||
                opcode == OP_2DIV || opcode == OP_MUL || opcode == OP_DIV ||
                opcode == OP_MOD || opcode == OP_LSHIFT || opcode == OP_RSHIFT) {
                if (serror) *serror = ScriptError::DISABLED_OPCODE;
                return false;
            }

            if (fExec && opcode <= OP_PUSHDATA4) {
                // Data push
                if (flags & SCRIPT_VERIFY_MINIMALDATA) {
                    if (opcode < OP_PUSHDATA1 && vchPushValue.size() > 0 && vchPushValue.size() < 76 &&
                        static_cast<size_t>(opcode) != vchPushValue.size()) {
                        // Could have used a smaller opcode
                        if (serror) *serror = ScriptError::MINIMALDATA;
                        return false;
                    }
                }
                stack.push_back(std::move(vchPushValue));
            } else if (fExec || (OP_IF <= opcode && opcode <= OP_ENDIF)) {
                switch (opcode) {
                    // Push value
                    case OP_1NEGATE:
                    case OP_1:
                    case OP_2:
                    case OP_3:
                    case OP_4:
                    case OP_5:
                    case OP_6:
                    case OP_7:
                    case OP_8:
                    case OP_9:
                    case OP_10:
                    case OP_11:
                    case OP_12:
                    case OP_13:
                    case OP_14:
                    case OP_15:
                    case OP_16:
                        stack.push_back(CScriptNum(static_cast<int64_t>(opcode) - static_cast<int64_t>(OP_1 - 1)).getvch());
                        break;

                    // Control
                    case OP_NOP:
                        break;

                    case OP_IF:
                    case OP_NOTIF: {
                        // Check conditional nesting depth to prevent DoS
                        if (vfExec.size() >= MAX_CONDITIONAL_DEPTH) {
                            if (serror) *serror = ScriptError::UNBALANCED_CONDITIONAL;
                            return false;
                        }
                        bool fValue = false;
                        if (fExec) {
                            if (stack.empty()) {
                                if (serror) *serror = ScriptError::UNBALANCED_CONDITIONAL;
                                return false;
                            }
                            std::vector<uint8_t> vch = std::move(stack.back());
                            stack.pop_back();
                            fValue = IsTrue(vch);
                            if (opcode == OP_NOTIF) fValue = !fValue;
                        }
                        vfExec.push_back(fValue);
                        break;
                    }

                    case OP_ELSE:
                        if (vfExec.empty()) {
                            if (serror) *serror = ScriptError::UNBALANCED_CONDITIONAL;
                            return false;
                        }
                        vfExec.back() = !vfExec.back();
                        break;

                    case OP_ENDIF:
                        if (vfExec.empty()) {
                            if (serror) *serror = ScriptError::UNBALANCED_CONDITIONAL;
                            return false;
                        }
                        vfExec.pop_back();
                        break;

                    case OP_VERIFY: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        bool fValue = IsTrue(stack.back());
                        if (!fValue) {
                            if (serror) *serror = ScriptError::VERIFY;
                            return false;
                        }
                        stack.pop_back();
                        break;
                    }

                    case OP_RETURN:
                        if (serror) *serror = ScriptError::OP_RETURN;
                        return false;

                    // Stack ops
                    case OP_TOALTSTACK: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        altstack.push_back(std::move(stack.back()));
                        stack.pop_back();
                        break;
                    }

                    case OP_FROMALTSTACK: {
                        if (altstack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_ALTSTACK_OPERATION;
                            return false;
                        }
                        stack.push_back(std::move(altstack.back()));
                        altstack.pop_back();
                        break;
                    }

                    case OP_2DROP: {
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.pop_back();
                        stack.pop_back();
                        break;
                    }

                    case OP_2DUP: {
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.push_back(stack[stack.size() - 2]);
                        stack.push_back(stack[stack.size() - 2]);
                        break;
                    }

                    case OP_3DUP: {
                        if (stack.size() < 3) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.push_back(stack[stack.size() - 3]);
                        stack.push_back(stack[stack.size() - 3]);
                        stack.push_back(stack[stack.size() - 3]);
                        break;
                    }

                    case OP_2OVER: {
                        // Copy 3rd and 4th items to top
                        if (stack.size() < 4) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.push_back(stack[stack.size() - 4]);
                        stack.push_back(stack[stack.size() - 4]);
                        break;
                    }

                    case OP_2ROT: {
                        // Move 5th and 6th items to top
                        if (stack.size() < 6) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        auto vch1 = stack[stack.size() - 6];
                        auto vch2 = stack[stack.size() - 5];
                        stack.erase(stack.end() - 6, stack.end() - 4);
                        stack.push_back(std::move(vch1));
                        stack.push_back(std::move(vch2));
                        break;
                    }

                    case OP_2SWAP: {
                        // Swap top 2 pairs
                        if (stack.size() < 4) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        std::swap(stack[stack.size() - 4], stack[stack.size() - 2]);
                        std::swap(stack[stack.size() - 3], stack[stack.size() - 1]);
                        break;
                    }

                    case OP_IFDUP: {
                        // Duplicate top item if true (non-zero)
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        if (IsTrue(stack.back())) {
                            stack.push_back(stack.back());
                        }
                        break;
                    }

                    case OP_DROP: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.pop_back();
                        break;
                    }

                    case OP_DUP: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.push_back(stack.back());
                        break;
                    }

                    case OP_NIP: {
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.erase(stack.end() - 2);
                        break;
                    }

                    case OP_OVER: {
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.push_back(stack[stack.size() - 2]);
                        break;
                    }

                    case OP_PICK: {
                        // Copy item at depth n to top
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        CScriptNum n(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA);
                        stack.pop_back();
                        if (n < 0 || static_cast<size_t>(n.GetInt64()) >= stack.size()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.push_back(stack[stack.size() - 1 - static_cast<size_t>(n.GetInt64())]);
                        break;
                    }

                    case OP_ROLL: {
                        // Move item at depth n to top
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        CScriptNum n(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA);
                        stack.pop_back();
                        if (n < 0 || static_cast<size_t>(n.GetInt64()) >= stack.size()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        auto it = stack.end() - 1 - static_cast<ptrdiff_t>(n.GetInt64());
                        std::vector<uint8_t> vch = std::move(*it);
                        stack.erase(it);
                        stack.push_back(std::move(vch));
                        break;
                    }

                    case OP_SWAP: {
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        std::swap(stack[stack.size() - 1], stack[stack.size() - 2]);
                        break;
                    }

                    case OP_ROT: {
                        if (stack.size() < 3) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        std::swap(stack[stack.size() - 3], stack[stack.size() - 2]);
                        std::swap(stack[stack.size() - 2], stack[stack.size() - 1]);
                        break;
                    }

                    case OP_TUCK: {
                        // Copy top item and insert below second item
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.insert(stack.end() - 2, stack.back());
                        break;
                    }

                    case OP_DEPTH: {
                        stack.push_back(CScriptNum(static_cast<int64_t>(stack.size())).getvch());
                        break;
                    }

                    case OP_SIZE: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        stack.push_back(CScriptNum(static_cast<int64_t>(stack.back().size())).getvch());
                        break;
                    }

                    // Bitwise
                    case OP_EQUAL:
                    case OP_EQUALVERIFY: {
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        std::vector<uint8_t> vch1 = std::move(stack[stack.size() - 2]);
                        std::vector<uint8_t> vch2 = std::move(stack.back());
                        stack.pop_back();
                        stack.pop_back();
                        bool fEqual = (vch1 == vch2);
                        stack.push_back(fEqual ? std::vector<uint8_t>{1} : std::vector<uint8_t>{});
                        if (opcode == OP_EQUALVERIFY) {
                            if (!fEqual) {
                                if (serror) *serror = ScriptError::EQUALVERIFY;
                                return false;
                            }
                            stack.pop_back();
                        }
                        break;
                    }

                    // Numeric
                    case OP_1ADD:
                    case OP_1SUB:
                    case OP_NEGATE:
                    case OP_ABS:
                    case OP_NOT:
                    case OP_0NOTEQUAL: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        CScriptNum bn(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA);
                        stack.pop_back();
                        switch (opcode) {
                            case OP_1ADD:       bn += 1; break;
                            case OP_1SUB:       bn -= 1; break;
                            case OP_NEGATE:     bn = -bn; break;
                            case OP_ABS:        if (bn < 0) bn = -bn; break;
                            case OP_NOT:        bn = CScriptNum(bn == 0 ? 1 : 0); break;
                            case OP_0NOTEQUAL:  bn = CScriptNum(bn != 0 ? 1 : 0); break;
                            default: assert(false);
                        }
                        stack.push_back(bn.getvch());
                        break;
                    }

                    case OP_ADD:
                    case OP_SUB:
                    case OP_BOOLAND:
                    case OP_BOOLOR:
                    case OP_NUMEQUAL:
                    case OP_NUMEQUALVERIFY:
                    case OP_NUMNOTEQUAL:
                    case OP_LESSTHAN:
                    case OP_GREATERTHAN:
                    case OP_LESSTHANOREQUAL:
                    case OP_GREATERTHANOREQUAL:
                    case OP_MIN:
                    case OP_MAX: {
                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        CScriptNum bn1(stack[stack.size() - 2], flags & SCRIPT_VERIFY_MINIMALDATA);
                        CScriptNum bn2(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA);
                        stack.pop_back();
                        stack.pop_back();
                        CScriptNum bn(0);
                        switch (opcode) {
                            case OP_ADD: bn = bn1 + bn2.GetInt64(); break;
                            case OP_SUB: bn = bn1 - bn2.GetInt64(); break;
                            case OP_BOOLAND: bn = CScriptNum((bn1 != 0 && bn2 != 0) ? 1 : 0); break;
                            case OP_BOOLOR: bn = CScriptNum((bn1 != 0 || bn2 != 0) ? 1 : 0); break;
                            case OP_NUMEQUAL: bn = CScriptNum((bn1 == bn2.GetInt64()) ? 1 : 0); break;
                            case OP_NUMEQUALVERIFY: bn = CScriptNum((bn1 == bn2.GetInt64()) ? 1 : 0); break;
                            case OP_NUMNOTEQUAL: bn = CScriptNum((bn1 != bn2.GetInt64()) ? 1 : 0); break;
                            case OP_LESSTHAN: bn = CScriptNum((bn1 < bn2.GetInt64()) ? 1 : 0); break;
                            case OP_GREATERTHAN: bn = CScriptNum((bn1 > bn2.GetInt64()) ? 1 : 0); break;
                            case OP_LESSTHANOREQUAL: bn = CScriptNum((bn1 <= bn2.GetInt64()) ? 1 : 0); break;
                            case OP_GREATERTHANOREQUAL: bn = CScriptNum((bn1 >= bn2.GetInt64()) ? 1 : 0); break;
                            case OP_MIN: bn = CScriptNum((bn1 < bn2.GetInt64()) ? bn1.GetInt64() : bn2.GetInt64()); break;
                            case OP_MAX: bn = CScriptNum((bn1 > bn2.GetInt64()) ? bn1.GetInt64() : bn2.GetInt64()); break;
                            default: assert(false);
                        }
                        stack.push_back(bn.getvch());

                        if (opcode == OP_NUMEQUALVERIFY) {
                            if (!IsTrue(stack.back())) {
                                if (serror) *serror = ScriptError::NUMEQUALVERIFY;
                                return false;
                            }
                            stack.pop_back();
                        }
                        break;
                    }

                    case OP_WITHIN: {
                        if (stack.size() < 3) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        CScriptNum bn1(stack[stack.size() - 3], flags & SCRIPT_VERIFY_MINIMALDATA);
                        CScriptNum bn2(stack[stack.size() - 2], flags & SCRIPT_VERIFY_MINIMALDATA);
                        CScriptNum bn3(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA);
                        stack.pop_back();
                        stack.pop_back();
                        stack.pop_back();
                        bool fValue = (bn2 <= bn1.GetInt64() && bn1 < bn3.GetInt64());
                        stack.push_back(fValue ? std::vector<uint8_t>{1} : std::vector<uint8_t>{});
                        break;
                    }

                    // Crypto
                    case OP_HASH160: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        std::vector<uint8_t>& vch = stack.back();
                        auto hash = crypto::Hash160(crypto::ByteSpan{vch.data(), vch.size()});
                        stack.back().assign(hash.begin(), hash.end());
                        break;
                    }

                    case OP_HASH256: {
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        std::vector<uint8_t>& vch = stack.back();
                        auto hash = crypto::Hash256(crypto::ByteSpan{vch.data(), vch.size()});
                        stack.back().assign(hash.begin(), hash.end());
                        break;
                    }

                    case OP_CODESEPARATOR:
                        pbegincodehash = pc;
                        break;

                    case OP_CHECKSIG:
                    case OP_CHECKSIGVERIFY:
                    case OP_CHECKSIG_DILITHIUM: {
                        // OP_CHECKSIG and OP_CHECKSIG_DILITHIUM both use Dilithium5
                        if (opcode == OP_CHECKSIG_DILITHIUM && !(flags & SCRIPT_VERIFY_DILITHIUM)) {
                            if (serror) *serror = ScriptError::DISABLED_OPCODE;
                            return false;
                        }

                        if (stack.size() < 2) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }

                        std::vector<uint8_t> vchSig = std::move(stack[stack.size() - 2]);
                        std::vector<uint8_t> vchPubKey = std::move(stack.back());
                        stack.pop_back();
                        stack.pop_back();

                        // Validate pubkey size
                        if (vchPubKey.size() != crypto::DILITHIUM5_PUBKEY_SIZE) {
                            if (flags & SCRIPT_VERIFY_STRICTENC) {
                                if (serror) *serror = ScriptError::PUBKEY_BADLENGTH;
                                return false;
                            }
                            stack.push_back({});
                            if (opcode == OP_CHECKSIGVERIFY) {
                                if (serror) *serror = ScriptError::VERIFY;
                                return false;
                            }
                            break;
                        }

                        // Empty signature always fails
                        if (vchSig.empty()) {
                            stack.push_back({});
                            if (opcode == OP_CHECKSIGVERIFY) {
                                if (serror) *serror = ScriptError::VERIFY;
                                return false;
                            }
                            break;
                        }

                        // SECURITY FIX: Validate signature size BEFORE extracting hash type
                        // Signature must be DILITHIUM5_SIGNATURE_SIZE + 1 (for hash type byte)
                        if (vchSig.size() != crypto::DILITHIUM5_SIGNATURE_SIZE + 1) {
                            if (flags & SCRIPT_VERIFY_STRICTENC) {
                                if (serror) *serror = ScriptError::SIG_BADLENGTH;
                                return false;
                            }
                            stack.push_back({});
                            if (opcode == OP_CHECKSIGVERIFY) {
                                if (serror) *serror = ScriptError::VERIFY;
                                return false;
                            }
                            break;
                        }

                        // Now safe to extract hash type from signature
                        uint32_t nHashType = vchSig.back();
                        vchSig.pop_back();

                        // Compute scriptCode (from last OP_CODESEPARATOR or script start)
                        CScript scriptCode(pbegincodehash, pend);

                        // Compute sighash from transaction data
                        uint256 sighash = checker.ComputeSigHash(scriptCode, nHashType);

                        bool fSuccess = checker.CheckSignature(vchSig, vchPubKey, sighash);

                        // Note: The different execution paths for success vs. failure
                        // could leak timing information. This is acceptable for ML-DSA-87
                        // (Dilithium5) which has different security properties than ECDSA.
                        // Post-quantum signatures are not vulnerable to timing attacks in
                        // the same way as classical elliptic curve signatures.
                        if (!fSuccess && (flags & SCRIPT_VERIFY_NULLFAIL) && !vchSig.empty()) {
                            if (serror) *serror = ScriptError::SIG_NULLFAIL;
                            return false;
                        }

                        stack.push_back(fSuccess ? std::vector<uint8_t>{1} : std::vector<uint8_t>{});
                        if (opcode == OP_CHECKSIGVERIFY) {
                            if (!fSuccess) {
                                if (serror) *serror = ScriptError::SIG_VERIFY;
                                return false;
                            }
                            stack.pop_back();
                        }
                        break;
                    }

                    case OP_CHECKLOCKTIMEVERIFY: {
                        if (!(flags & SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY)) {
                            // Treat as NOP if not enabled
                            break;
                        }
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        CScriptNum nLockTime(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA, 5);
                        if (nLockTime < 0) {
                            if (serror) *serror = ScriptError::NEGATIVE_LOCKTIME;
                            return false;
                        }
                        if (!checker.CheckLockTime(nLockTime.GetInt64())) {
                            if (serror) *serror = ScriptError::UNSATISFIED_LOCKTIME;
                            return false;
                        }
                        break;
                    }

                    case OP_CHECKSEQUENCEVERIFY: {
                        if (!(flags & SCRIPT_VERIFY_CHECKSEQUENCEVERIFY)) {
                            // Treat as NOP if not enabled
                            break;
                        }
                        if (stack.empty()) {
                            if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
                            return false;
                        }
                        CScriptNum nSequence(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA, 5);
                        if (nSequence < 0) {
                            if (serror) *serror = ScriptError::NEGATIVE_LOCKTIME;
                            return false;
                        }
                        // Skip check if disable flag is set
                        if ((static_cast<uint32_t>(nSequence.GetInt64()) & CTxIn::SEQUENCE_LOCKTIME_DISABLE_FLAG) == 0) {
                            if (!checker.CheckSequence(nSequence.GetInt64())) {
                                if (serror) *serror = ScriptError::UNSATISFIED_LOCKTIME;
                                return false;
                            }
                        }
                        break;
                    }

                    case OP_NOP1:
                    case OP_NOP4:
                    case OP_NOP5:
                    case OP_NOP6:
                    case OP_NOP7:
                    case OP_NOP8:
                    case OP_NOP9:
                    case OP_NOP10:
                        // Reserved for future soft-fork upgrades
                        break;

                    // POST-QUANTUM DESIGN DECISION: CHECKMULTISIG not supported
                    //
                    // INTcoin uses Dilithium5 (ML-DSA-87) post-quantum signatures which
                    // are single-signature only. Traditional CHECKMULTISIG semantics
                    // (m-of-n threshold signatures) are not supported because:
                    //
                    // 1. Dilithium has no native multisig support (unlike Schnorr)
                    // 2. Each Dilithium5 signature is 4627 bytes - m-of-n would be huge
                    // 3. Threshold schemes for lattice-based crypto are complex and
                    //    have different security properties
                    //
                    // For multi-party authorization, use:
                    // - P2SH with multiple CHECKSIG operations
                    // - Time-locked escrow patterns
                    // - Future threshold signature schemes when standardized
                    case OP_CHECKMULTISIG:
                    case OP_CHECKMULTISIGVERIFY:
                        if (serror) *serror = ScriptError::CHECKMULTISIG_UNSUPPORTED;
                        return false;

                    default:
                        if (serror) *serror = ScriptError::BAD_OPCODE;
                        return false;
                }
            }

            // SECURITY FIX: Stack size check using subtraction to prevent overflow
            // Instead of: stack.size() + altstack.size() > MAX_STACK_SIZE (could overflow)
            // Use: stack.size() > MAX_STACK_SIZE - altstack.size() (safe subtraction)
            if (stack.size() > MAX_STACK_SIZE - altstack.size()) {
                if (serror) *serror = ScriptError::STACK_SIZE;
                return false;
            }
        }
    } catch (const std::exception&) {
        if (serror) *serror = ScriptError::UNKNOWN_ERROR;
        return false;
    }

    // Unbalanced conditional
    if (!vfExec.empty()) {
        if (serror) *serror = ScriptError::UNBALANCED_CONDITIONAL;
        return false;
    }

    if (serror) *serror = ScriptError::OK;
    return true;
}

// Verify script pair
bool VerifyScript(const CScript& scriptSig,
                  const CScript& scriptPubKey,
                  uint32_t flags,
                  const BaseSignatureChecker& checker,
                  ScriptError* serror) {
    if (serror) *serror = ScriptError::UNKNOWN_ERROR;

    // scriptSig must be push-only
    if (!scriptSig.IsPushOnly()) {
        if (serror) *serror = ScriptError::MINIMALDATA;
        return false;
    }

    std::vector<std::vector<uint8_t>> stack;

    // Evaluate scriptSig
    if (!EvalScript(stack, scriptSig, flags, checker, serror)) {
        return false;
    }

    // Save a copy for P2SH
    std::vector<std::vector<uint8_t>> stackCopy;
    if (scriptPubKey.IsPayToScriptHash()) {
        stackCopy = stack;
    }

    // Evaluate scriptPubKey
    if (!EvalScript(stack, scriptPubKey, flags, checker, serror)) {
        return false;
    }

    // Check result
    if (stack.empty()) {
        if (serror) *serror = ScriptError::EVAL_FALSE;
        return false;
    }

    if (!IsTrue(stack.back())) {
        if (serror) *serror = ScriptError::EVAL_FALSE;
        return false;
    }

    // P2SH evaluation
    if (scriptPubKey.IsPayToScriptHash()) {
        if (stackCopy.empty()) {
            if (serror) *serror = ScriptError::EVAL_FALSE;
            return false;
        }

        // The serialized script is the last item pushed by scriptSig
        CScript serializedScript(stackCopy.back().begin(), stackCopy.back().end());
        stackCopy.pop_back();

        // Evaluate the serialized script
        if (!EvalScript(stackCopy, serializedScript, flags, checker, serror)) {
            return false;
        }

        if (stackCopy.empty()) {
            if (serror) *serror = ScriptError::EVAL_FALSE;
            return false;
        }

        if (!IsTrue(stackCopy.back())) {
            if (serror) *serror = ScriptError::EVAL_FALSE;
            return false;
        }
    }

    if (serror) *serror = ScriptError::OK;
    return true;
}
