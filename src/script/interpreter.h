// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SCRIPT_INTERPRETER_H
#define INTCOIN_SCRIPT_INTERPRETER_H

#include <script/script.h>
#include <primitives/transaction.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

/**
 * Script verification flags.
 */
enum : uint32_t {
    SCRIPT_VERIFY_NONE = 0,

    // Require strict encoding of push operators
    SCRIPT_VERIFY_STRICTENC = (1U << 0),

    // Require minimal push operators (no OP_PUSHDATA1 for data < 76 bytes)
    SCRIPT_VERIFY_MINIMALDATA = (1U << 1),

    // Require signature check on OP_CHECKSIG failure (instead of just false)
    SCRIPT_VERIFY_NULLFAIL = (1U << 2),

    // Verify locktime in OP_CHECKLOCKTIMEVERIFY
    SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY = (1U << 3),

    // Verify sequence in OP_CHECKSEQUENCEVERIFY
    SCRIPT_VERIFY_CHECKSEQUENCEVERIFY = (1U << 4),

    // Enable OP_CHECKSIG_DILITHIUM opcode
    SCRIPT_VERIFY_DILITHIUM = (1U << 5),

    // Standard verification flags for mainnet
    SCRIPT_VERIFY_STANDARD = SCRIPT_VERIFY_STRICTENC |
                             SCRIPT_VERIFY_MINIMALDATA |
                             SCRIPT_VERIFY_NULLFAIL |
                             SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY |
                             SCRIPT_VERIFY_CHECKSEQUENCEVERIFY |
                             SCRIPT_VERIFY_DILITHIUM,
};

/**
 * Script verification error codes.
 */
enum class ScriptError {
    OK = 0,

    // Script execution errors
    UNKNOWN_ERROR,
    EVAL_FALSE,
    OP_RETURN,

    // Size limits
    SCRIPT_SIZE,
    PUSH_SIZE,
    OP_COUNT,
    STACK_SIZE,
    SIG_SIZE,
    PUBKEY_SIZE,

    // Signature verification
    SIG_VERIFY,
    SIG_NULLFAIL,
    SIG_BADLENGTH,
    PUBKEY_BADLENGTH,

    // Encoding
    MINIMALDATA,
    BAD_OPCODE,
    DISABLED_OPCODE,
    INVALID_STACK_OPERATION,
    INVALID_ALTSTACK_OPERATION,

    // Control flow
    UNBALANCED_CONDITIONAL,

    // Locktime
    UNSATISFIED_LOCKTIME,
    NEGATIVE_LOCKTIME,

    // Misc
    VERIFY,
    EQUALVERIFY,
    NUMEQUALVERIFY,

    // Post-quantum specific
    CHECKMULTISIG_UNSUPPORTED,      // CHECKMULTISIG not supported (PQ single-sig only)

    // Security errors
    NUMERIC_OVERFLOW,               // Integer overflow in arithmetic operation
    INVALID_SIGHASH_TYPE,           // Invalid signature hash type
    SIGHASH_SINGLE_MISMATCH,        // SIGHASH_SINGLE with out-of-range output index

    ERROR_COUNT
};

/**
 * Get a human-readable error message.
 */
const char* ScriptErrorString(ScriptError err);

/**
 * Script number (limited range integer) with minimal encoding.
 */
class CScriptNum {
    int64_t m_value;

public:
    static constexpr int64_t DEFAULT_MAX_NUM_SIZE = 4;

    explicit CScriptNum(int64_t n) : m_value(n) {}

    explicit CScriptNum(const std::vector<uint8_t>& vch, bool fRequireMinimal = false,
                        size_t nMaxNumSize = DEFAULT_MAX_NUM_SIZE);

    std::vector<uint8_t> getvch() const;

    int64_t getint() const {
        if (m_value > std::numeric_limits<int>::max())
            return std::numeric_limits<int>::max();
        if (m_value < std::numeric_limits<int>::min())
            return std::numeric_limits<int>::min();
        return static_cast<int>(m_value);
    }

    int64_t GetInt64() const { return m_value; }

    bool operator==(int64_t rhs) const { return m_value == rhs; }
    bool operator!=(int64_t rhs) const { return m_value != rhs; }
    bool operator<(int64_t rhs) const { return m_value < rhs; }
    bool operator>(int64_t rhs) const { return m_value > rhs; }
    bool operator<=(int64_t rhs) const { return m_value <= rhs; }
    bool operator>=(int64_t rhs) const { return m_value >= rhs; }

    // SECURITY FIX: Overflow-checked arithmetic operations
    CScriptNum operator+(int64_t rhs) const {
        // Check for overflow: if signs are the same and result has different sign, overflow
        if (rhs > 0 && m_value > std::numeric_limits<int64_t>::max() - rhs) {
            throw std::runtime_error("script number addition overflow");
        }
        if (rhs < 0 && m_value < std::numeric_limits<int64_t>::min() - rhs) {
            throw std::runtime_error("script number addition underflow");
        }
        return CScriptNum(m_value + rhs);
    }
    CScriptNum operator-(int64_t rhs) const {
        // Check for underflow/overflow
        if (rhs > 0 && m_value < std::numeric_limits<int64_t>::min() + rhs) {
            throw std::runtime_error("script number subtraction underflow");
        }
        if (rhs < 0 && m_value > std::numeric_limits<int64_t>::max() + rhs) {
            throw std::runtime_error("script number subtraction overflow");
        }
        return CScriptNum(m_value - rhs);
    }
    // SECURITY FIX: INT64_MIN negation is undefined behavior
    CScriptNum operator-() const {
        if (m_value == std::numeric_limits<int64_t>::min()) {
            throw std::runtime_error("script number negation overflow");
        }
        return CScriptNum(-m_value);
    }

    // SECURITY FIX: Overflow-checked compound assignment operators
    CScriptNum& operator+=(int64_t rhs) {
        if (rhs > 0 && m_value > std::numeric_limits<int64_t>::max() - rhs) {
            throw std::runtime_error("script number addition overflow");
        }
        if (rhs < 0 && m_value < std::numeric_limits<int64_t>::min() - rhs) {
            throw std::runtime_error("script number addition underflow");
        }
        m_value += rhs;
        return *this;
    }
    CScriptNum& operator-=(int64_t rhs) {
        if (rhs > 0 && m_value < std::numeric_limits<int64_t>::min() + rhs) {
            throw std::runtime_error("script number subtraction underflow");
        }
        if (rhs < 0 && m_value > std::numeric_limits<int64_t>::max() + rhs) {
            throw std::runtime_error("script number subtraction overflow");
        }
        m_value -= rhs;
        return *this;
    }
};

/**
 * Abstract signature checker interface.
 *
 * This interface abstracts signature verification, allowing different
 * implementations for:
 * - Actual transaction verification (real signatures)
 * - Testing (deterministic/mock signatures)
 * - Caching (skip verification for cached signatures)
 */
class BaseSignatureChecker {
public:
    virtual ~BaseSignatureChecker() = default;

    /**
     * Check a Dilithium5 signature against a public key.
     *
     * @param signature The signature bytes
     * @param pubkey The public key bytes (2592 bytes for ML-DSA-87)
     * @param sighash The hash to verify against
     * @return true if signature is valid
     */
    virtual bool CheckSignature(const std::vector<uint8_t>& signature,
                                const std::vector<uint8_t>& pubkey,
                                const uint256& sighash) const = 0;

    /**
     * Compute the signature hash for signature verification.
     *
     * @param scriptCode The script being verified (after code separator)
     * @param nHashType Hash type flags from signature
     * @return The computed signature hash
     */
    virtual uint256 ComputeSigHash(const CScript& scriptCode,
                                   uint32_t nHashType) const {
        // Default implementation returns a placeholder
        // This is overridden by TransactionSignatureChecker
        return uint256::ONE;
    }

    /**
     * Verify OP_CHECKLOCKTIMEVERIFY.
     */
    virtual bool CheckLockTime(int64_t nLockTime) const { return false; }

    /**
     * Verify OP_CHECKSEQUENCEVERIFY.
     */
    virtual bool CheckSequence(int64_t nSequence) const { return false; }
};

/**
 * Signature checker for transaction verification.
 *
 * Uses the actual Dilithium5 signature scheme from the crypto layer.
 */
class TransactionSignatureChecker : public BaseSignatureChecker {
protected:
    const CTransaction* m_tx;
    unsigned int m_nIn;
    int64_t m_amount;

public:
    TransactionSignatureChecker(const CTransaction* tx, unsigned int nIn, int64_t amount)
        : m_tx(tx), m_nIn(nIn), m_amount(amount) {}

    bool CheckSignature(const std::vector<uint8_t>& signature,
                        const std::vector<uint8_t>& pubkey,
                        const uint256& sighash) const override;

    uint256 ComputeSigHash(const CScript& scriptCode,
                           uint32_t nHashType) const override;

    bool CheckLockTime(int64_t nLockTime) const override;
    bool CheckSequence(int64_t nSequence) const override;
};

/**
 * Signature checker for mutable transactions.
 */
class MutableTransactionSignatureChecker : public TransactionSignatureChecker {
    const CTransaction m_txTo;

public:
    MutableTransactionSignatureChecker(const CMutableTransaction* tx, unsigned int nIn, int64_t amount)
        : TransactionSignatureChecker(&m_txTo, nIn, amount),
          m_txTo(std::vector<CTxIn>(tx->vin), std::vector<CTxOut>(tx->vout),
                 tx->nVersion, tx->nLockTime) {}
};

/**
 * Compute the signature hash for a transaction input.
 *
 * @param scriptCode The script being verified (after code separator)
 * @param tx The transaction
 * @param nIn Input index
 * @param nHashType Hash type flags
 * @param amount Input amount (for witness signatures)
 * @param serror Output: error code if computation fails (optional)
 * @return The signature hash, or uint256::ZERO on error
 */
uint256 SignatureHash(const CScript& scriptCode,
                      const CTransaction& tx,
                      unsigned int nIn,
                      uint32_t nHashType,
                      int64_t amount,
                      ScriptError* serror = nullptr);

/**
 * Evaluate a script.
 *
 * @param stack The stack to use (will be modified)
 * @param script The script to evaluate
 * @param flags Verification flags
 * @param checker Signature checker for OP_CHECKSIG
 * @param serror Output: error code if verification fails
 * @return true if script executed successfully
 */
bool EvalScript(std::vector<std::vector<uint8_t>>& stack,
                const CScript& script,
                uint32_t flags,
                const BaseSignatureChecker& checker,
                ScriptError* serror = nullptr);

/**
 * Verify a script pair (scriptSig + scriptPubKey).
 *
 * @param scriptSig The input script (unlocking script)
 * @param scriptPubKey The output script (locking script)
 * @param flags Verification flags
 * @param checker Signature checker
 * @param serror Output: error code if verification fails
 * @return true if verification succeeds
 */
bool VerifyScript(const CScript& scriptSig,
                  const CScript& scriptPubKey,
                  uint32_t flags,
                  const BaseSignatureChecker& checker,
                  ScriptError* serror = nullptr);

/**
 * Hash type constants for signature hashing.
 */
enum : uint32_t {
    SIGHASH_ALL = 1,
    SIGHASH_NONE = 2,
    SIGHASH_SINGLE = 3,
    SIGHASH_ANYONECANPAY = 0x80,
};

/**
 * Get next script operation.
 *
 * @param pc Current position (updated on return)
 * @param pend End of script
 * @param opcode Output: the opcode
 * @param data Output: pushed data (if any)
 * @return true if opcode was read successfully
 */
bool GetOp(CScript::const_iterator& pc,
           CScript::const_iterator pend,
           opcodetype& opcode,
           std::vector<uint8_t>* data = nullptr);

#endif // INTCOIN_SCRIPT_INTERPRETER_H
