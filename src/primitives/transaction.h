// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_TRANSACTION_H
#define INTCOIN_PRIMITIVES_TRANSACTION_H

#include <primitives/uint256.h>
#include <util/serialize.h>

#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <ostream>
#include <vector>

/**
 * An outpoint - a combination of a transaction hash and an index n into its vout.
 */
class COutPoint {
public:
    uint256 hash;
    uint32_t n;

    static constexpr uint32_t NULL_INDEX = std::numeric_limits<uint32_t>::max();

    constexpr COutPoint() : hash{}, n{NULL_INDEX} {}
    constexpr COutPoint(const uint256& hashIn, uint32_t nIn) : hash{hashIn}, n{nIn} {}

    SERIALIZE_METHODS(COutPoint, obj) {
        READWRITE(obj.hash, obj.n);
    }

    constexpr bool IsNull() const { return hash.IsNull() && n == NULL_INDEX; }

    friend constexpr bool operator==(const COutPoint& a, const COutPoint& b) {
        return a.hash == b.hash && a.n == b.n;
    }

    friend constexpr bool operator!=(const COutPoint& a, const COutPoint& b) {
        return !(a == b);
    }

    friend constexpr bool operator<(const COutPoint& a, const COutPoint& b) {
        if (a.hash < b.hash) return true;
        if (a.hash > b.hash) return false;
        return a.n < b.n;
    }

    std::string ToString() const;

    friend std::ostream& operator<<(std::ostream& os, const COutPoint& outpoint) {
        return os << outpoint.ToString();
    }
};

/**
 * An input of a transaction. It contains the location of the previous
 * transaction's output that it claims and a signature (scriptSig) that
 * authorizes the claim.
 */
class CTxIn {
public:
    COutPoint prevout;
    std::vector<uint8_t> scriptSig;
    uint32_t nSequence;

    /**
     * Sequence number encoding:
     * - Final transaction: 0xFFFFFFFF
     * - RBF enabled: < 0xFFFFFFFE
     * - Relative locktime: Bit 31 clear, interpretation depends on bit 22
     */
    static constexpr uint32_t SEQUENCE_FINAL = 0xFFFFFFFF;
    static constexpr uint32_t SEQUENCE_LOCKTIME_DISABLE_FLAG = (1U << 31);
    static constexpr uint32_t SEQUENCE_LOCKTIME_TYPE_FLAG = (1U << 22);
    static constexpr uint32_t SEQUENCE_LOCKTIME_MASK = 0x0000FFFF;

    CTxIn() : nSequence{SEQUENCE_FINAL} {}

    explicit CTxIn(COutPoint prevoutIn, std::vector<uint8_t> scriptSigIn = {},
                   uint32_t nSequenceIn = SEQUENCE_FINAL)
        : prevout{std::move(prevoutIn)}, scriptSig{std::move(scriptSigIn)}, nSequence{nSequenceIn} {}

    CTxIn(const uint256& hashPrevTx, uint32_t nOut, std::vector<uint8_t> scriptSigIn = {},
          uint32_t nSequenceIn = SEQUENCE_FINAL)
        : prevout{hashPrevTx, nOut}, scriptSig{std::move(scriptSigIn)}, nSequence{nSequenceIn} {}

    SERIALIZE_METHODS(CTxIn, obj) {
        READWRITE(obj.prevout, obj.scriptSig, obj.nSequence);
    }

    friend bool operator==(const CTxIn& a, const CTxIn& b) {
        return a.prevout == b.prevout &&
               a.scriptSig == b.scriptSig &&
               a.nSequence == b.nSequence;
    }

    friend bool operator!=(const CTxIn& a, const CTxIn& b) {
        return !(a == b);
    }

    std::string ToString() const;

    friend std::ostream& operator<<(std::ostream& os, const CTxIn& txin) {
        return os << txin.ToString();
    }
};

/**
 * An output of a transaction. It contains the public key (scriptPubKey) that
 * the next input must satisfy to claim this output, and the amount of coins.
 */
class CTxOut {
public:
    int64_t nValue;
    std::vector<uint8_t> scriptPubKey;

    CTxOut() : nValue{-1} {}

    CTxOut(int64_t nValueIn, std::vector<uint8_t> scriptPubKeyIn)
        : nValue{nValueIn}, scriptPubKey{std::move(scriptPubKeyIn)} {}

    SERIALIZE_METHODS(CTxOut, obj) {
        READWRITE(obj.nValue, obj.scriptPubKey);
    }

    bool IsNull() const { return nValue == -1; }

    friend bool operator==(const CTxOut& a, const CTxOut& b) {
        return a.nValue == b.nValue && a.scriptPubKey == b.scriptPubKey;
    }

    friend bool operator!=(const CTxOut& a, const CTxOut& b) {
        return !(a == b);
    }

    std::string ToString() const;

    friend std::ostream& operator<<(std::ostream& os, const CTxOut& txout) {
        return os << txout.ToString();
    }
};

/**
 * The basic transaction that is broadcast on the network and contained in
 * blocks. A transaction can contain multiple inputs and outputs.
 */
class CTransaction {
public:
    // Transaction version
    static constexpr int32_t CURRENT_VERSION = 2;
    static constexpr int32_t MIN_VERSION = 1;

    const std::vector<CTxIn> vin;
    const std::vector<CTxOut> vout;
    const int32_t nVersion;
    const uint32_t nLockTime;

private:
    // Cached transaction hash (computed lazily, thread-safe)
    mutable uint256 hash;
    mutable std::atomic<bool> fHashCached{false};

    uint256 ComputeHash() const;

public:
    // Default constructor
    CTransaction();

    // Construct from components (move semantics)
    CTransaction(std::vector<CTxIn> vin, std::vector<CTxOut> vout,
                 int32_t nVersion = CURRENT_VERSION, uint32_t nLockTime = 0);

    // Copy constructor (atomic<bool> is not copyable, so we handle it manually)
    CTransaction(const CTransaction& other)
        : vin(other.vin), vout(other.vout), nVersion(other.nVersion),
          nLockTime(other.nLockTime), hash(other.hash),
          fHashCached(other.fHashCached.load(std::memory_order_acquire)) {}

    // Move constructor
    CTransaction(CTransaction&& other) noexcept
        : vin(std::move(const_cast<std::vector<CTxIn>&>(other.vin))),
          vout(std::move(const_cast<std::vector<CTxOut>&>(other.vout))),
          nVersion(other.nVersion), nLockTime(other.nLockTime),
          hash(std::move(other.hash)),
          fHashCached(other.fHashCached.load(std::memory_order_acquire)) {}

    // Delete assignment operators (immutable transaction)
    CTransaction& operator=(const CTransaction&) = delete;
    CTransaction& operator=(CTransaction&&) = delete;

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, nVersion);
        ::Serialize(s, vin);
        ::Serialize(s, vout);
        ::Serialize(s, nLockTime);
    }

    // Get transaction hash
    const uint256& GetHash() const;

    // Check if this is a coinbase transaction
    bool IsCoinBase() const {
        return vin.size() == 1 && vin[0].prevout.IsNull();
    }

    friend bool operator==(const CTransaction& a, const CTransaction& b) {
        return a.GetHash() == b.GetHash();
    }

    friend bool operator!=(const CTransaction& a, const CTransaction& b) {
        return !(a == b);
    }

    std::string ToString() const;
};

/**
 * A mutable version of CTransaction.
 */
class CMutableTransaction {
public:
    std::vector<CTxIn> vin;
    std::vector<CTxOut> vout;
    int32_t nVersion;
    uint32_t nLockTime;

    CMutableTransaction();
    explicit CMutableTransaction(const CTransaction& tx);

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, nVersion);
        ::Serialize(s, vin);
        ::Serialize(s, vout);
        ::Serialize(s, nLockTime);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        ::Unserialize(s, nVersion);
        ::Unserialize(s, vin);
        ::Unserialize(s, vout);
        ::Unserialize(s, nLockTime);
    }

    // Compute hash (not cached)
    uint256 GetHash() const;
};

// Shared pointer type for transactions
using CTransactionRef = std::shared_ptr<const CTransaction>;

inline CTransactionRef MakeTransactionRef(CTransaction&& tx) {
    return std::make_shared<const CTransaction>(std::move(tx));
}

inline CTransactionRef MakeTransactionRef(const CMutableTransaction& mtx) {
    return std::make_shared<const CTransaction>(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime
    );
}

#endif // INTCOIN_PRIMITIVES_TRANSACTION_H
