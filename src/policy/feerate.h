// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POLICY_FEERATE_H
#define INTCOIN_POLICY_FEERATE_H

#include <consensus/amount.h>
#include <mining/block_template.h>
#include <util/serialize.h>

#include <cstdint>
#include <string>

/** Currency unit for display */
static constexpr const char* CURRENCY_UNIT = "INT";

/** Currency atom (smallest unit) for display */
static constexpr const char* CURRENCY_ATOM = "int";

/**
 * Fee rate display format.
 */
enum class FeeRateFormat {
    INT_KVB,  // INT per 1000 virtual bytes (e.g., "0.0001 INT/kvB")
    INT_VB    // int per virtual byte (e.g., "1 int/vB")
};

/**
 * Fee rate in base units per kilobyte (1000 virtual bytes).
 *
 * CFeeRate provides a standardized way to express and compute fees
 * for transactions. Internally uses FeePerVSize from the mining module
 * for precise cross-multiplication comparisons.
 *
 * Note: INTcoin uses 4 decimal places (COIN = 10000).
 * A fee of 1000 base units per kvB = 0.1 INT per kvB = 1 int per vB.
 */
class CFeeRate {
private:
    /** Fee rate stored as base units per 1000 vB */
    CAmount nSatoshisPerK{0};

public:
    /** Default constructor: zero fee rate */
    CFeeRate() = default;

    /**
     * Construct from fee per kvB (1000 virtual bytes).
     *
     * @param nSatoshisPerKIn Fee in base units per 1000 vB
     */
    explicit CFeeRate(CAmount nSatoshisPerKIn) : nSatoshisPerK(nSatoshisPerKIn) {}

    /**
     * Construct from total fee and transaction size.
     *
     * @param nFeePaid Total fee in base units
     * @param nVSize Transaction virtual size in bytes
     */
    CFeeRate(CAmount nFeePaid, uint32_t nVSize);

    /**
     * Construct from FeePerVSize.
     *
     * @param fpvs Fee per virtual size from mining module
     */
    explicit CFeeRate(const mining::FeePerVSize& fpvs);

    /**
     * Get fee for a given transaction size.
     *
     * The fee is computed by multiplying the fee rate by the size,
     * then dividing by 1000 and rounding up to ensure the transaction
     * pays at least the minimum required fee.
     *
     * @param nVSize Transaction virtual size in bytes
     * @return Fee in base units, rounded up
     */
    CAmount GetFee(uint32_t nVSize) const;

    /**
     * Get fee per 1000 virtual bytes.
     *
     * @return Fee rate in base units per kvB
     */
    CAmount GetFeePerK() const { return nSatoshisPerK; }

    /**
     * Get fee rate as FeePerVSize.
     *
     * Converts to FeePerVSize using 1000 vB as the reference size.
     *
     * @return FeePerVSize representation
     */
    mining::FeePerVSize GetFeePerVSize() const {
        return mining::FeePerVSize(nSatoshisPerK, 1000);
    }

    /**
     * Addition-assignment operator.
     *
     * Combines two fee rates. Useful for computing total fees
     * when multiple fee components need to be summed.
     *
     * @param a Fee rate to add
     * @return Reference to this
     */
    CFeeRate& operator+=(const CFeeRate& a) {
        nSatoshisPerK += a.nSatoshisPerK;
        return *this;
    }

    /**
     * Multiplication operator.
     *
     * Scales the fee rate by a factor.
     *
     * @param factor Scale factor
     * @return New scaled fee rate
     */
    CFeeRate operator*(int64_t factor) const {
        return CFeeRate(nSatoshisPerK * factor);
    }

    /**
     * Comparison operators using FeeRateCompare semantics.
     *
     * These use cross-multiplication to avoid floating-point
     * precision issues: a/b < c/d iff a*d < c*b
     */
    friend bool operator<(const CFeeRate& a, const CFeeRate& b) {
        return a.nSatoshisPerK < b.nSatoshisPerK;
    }

    friend bool operator>(const CFeeRate& a, const CFeeRate& b) {
        return b < a;
    }

    friend bool operator<=(const CFeeRate& a, const CFeeRate& b) {
        return !(b < a);
    }

    friend bool operator>=(const CFeeRate& a, const CFeeRate& b) {
        return !(a < b);
    }

    friend bool operator==(const CFeeRate& a, const CFeeRate& b) {
        return a.nSatoshisPerK == b.nSatoshisPerK;
    }

    friend bool operator!=(const CFeeRate& a, const CFeeRate& b) {
        return !(a == b);
    }

    /**
     * Format fee rate as human-readable string.
     *
     * @param format Output format (INT_KVB or INT_VB)
     * @return Formatted string
     */
    std::string ToString(FeeRateFormat format = FeeRateFormat::INT_KVB) const;

    /**
     * Serialization support for persistence.
     */
    SERIALIZE_METHODS(CFeeRate, obj) {
        READWRITE(obj.nSatoshisPerK);
    }
};

/**
 * Addition operator for CFeeRate.
 */
inline CFeeRate operator+(const CFeeRate& a, const CFeeRate& b) {
    CFeeRate result = a;
    result += b;
    return result;
}

/**
 * Multiplication with factor on left side.
 */
inline CFeeRate operator*(int64_t factor, const CFeeRate& rate) {
    return rate * factor;
}

#endif // INTCOIN_POLICY_FEERATE_H
