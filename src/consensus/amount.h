// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_AMOUNT_H
#define INTCOIN_CONSENSUS_AMOUNT_H

#include <cstdint>
#include <limits>

/**
 * Amount in base units (1 INT = 10000 base units).
 *
 * INTcoin uses 4 decimal places (unlike traditional 8 decimal places).
 * This allows for larger total supply while maintaining
 * reasonable precision for everyday transactions.
 */
using CAmount = int64_t;

/**
 * Base unit conversion factor.
 *
 * 1 INT = 10000 base units (4 decimal places)
 */
static constexpr CAmount COIN = 10000;

/**
 * Maximum monetary supply in base units.
 *
 * Total supply: 221 trillion INT
 * In base units: 221,000,000,000,000 * 10000 = 2,210,000,000,000,000,000
 *
 * This fits comfortably in int64_t (max ~9.2 * 10^18)
 */
static constexpr CAmount MAX_MONEY = 2'210'000'000'000'000'000LL;

/**
 * Check if a monetary value is within valid range.
 *
 * Valid range: [0, MAX_MONEY]
 */
inline constexpr bool MoneyRange(CAmount nValue) {
    return nValue >= 0 && nValue <= MAX_MONEY;
}

/**
 * Maximum number of base units in existence (alias for MAX_MONEY).
 */
static constexpr CAmount MAX_BASE_UNITS = MAX_MONEY;

/**
 * Minimum transaction output value (dust threshold).
 *
 * Outputs below this value are considered "dust" and may be
 * rejected by the network to prevent UTXO bloat.
 *
 * Default: 0.0001 INT = 1 base unit
 */
static constexpr CAmount DUST_THRESHOLD = 1;

/**
 * Default transaction fee per byte.
 *
 * Due to large signature sizes (4627 bytes for ML-DSA-87),
 * fees are calculated per 1000 bytes rather than per byte.
 */
static constexpr CAmount DEFAULT_FEE_PER_KB = 1000;  // 0.1 INT per KB

/**
 * Minimum relay fee per KB.
 */
static constexpr CAmount MIN_RELAY_FEE_PER_KB = 100;  // 0.01 INT per KB

#endif // INTCOIN_CONSENSUS_AMOUNT_H
