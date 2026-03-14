// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_SEQUENCE_H
#define INTCOIN_CONSENSUS_SEQUENCE_H

/**
 * BIP 68 Relative Lock-time
 *
 * Implements relative timelocks using the nSequence field of transaction inputs.
 * A transaction output can only be spent after a certain number of blocks or
 * a certain amount of time has passed since the output was confirmed.
 *
 * nSequence encoding (when disable flag is NOT set):
 *   Bit 31:   Disable flag (1 = relative locktime disabled)
 *   Bit 22:   Type flag (0 = blocks, 1 = time)
 *   Bits 0-15: Value (blocks or 512-second units)
 *
 * For height-based locks: value = number of blocks
 * For time-based locks: value = number of 512-second intervals (granularity ~8.5 min)
 *
 * Reference: BIP 68 - Relative lock-time using consensus-enforced sequence numbers
 */

#include <primitives/transaction.h>
#include <storage/chainstate.h>

#include <cstdint>
#include <utility>
#include <vector>

namespace Consensus {

/**
 * Result of sequence lock calculation.
 *
 * Contains the minimum height and time at which a transaction can be included
 * in a block, based on the relative timelocks of its inputs.
 */
struct SequenceLock {
    /** Minimum block height at which tx can be included (-1 if no height lock) */
    int32_t height{-1};

    /** Minimum block time at which tx can be included (-1 if no time lock) */
    int64_t time{-1};

    /**
     * Check if the sequence lock is satisfied.
     *
     * BIP 68 semantics: A relative lock of N blocks means the spending
     * transaction can be included in a block at height (inputHeight + N)
     * or later. The stored `height` value is the minimum valid block height.
     *
     * @param blockHeight Current block height being validated
     * @param blockTime Current block's median time past
     * @return true if all relative timelocks are satisfied
     */
    bool IsSatisfied(int32_t blockHeight, int64_t blockTime) const {
        // Use <= because height/time represent the MINIMUM values at which
        // the transaction CAN be included, not the last invalid value
        return (height <= blockHeight) && (time <= blockTime);
    }
};

/**
 * Calculate the sequence lock for a transaction.
 *
 * For each input, if relative locktime is enabled (BIP 68), calculates the
 * minimum height/time at which the transaction can be included.
 *
 * @param tx Transaction to check
 * @param flags Script verification flags
 * @param prevHeights Heights at which each input was confirmed
 * @param chainState Chain state for looking up block information
 * @return SequenceLock containing minimum height and time constraints
 */
SequenceLock CalculateSequenceLocks(
    const CTransaction& tx,
    uint32_t flags,
    const std::vector<int32_t>& prevHeights,
    const storage::CBlockIndex& tip);

/**
 * Check if a transaction's sequence locks are satisfied.
 *
 * Convenience function that calculates sequence locks and checks if they
 * are satisfied for the given block.
 *
 * @param tx Transaction to validate
 * @param flags Script verification flags
 * @param prevHeights Heights at which each input was confirmed
 * @param tip Current chain tip
 * @param blockHeight Block height for evaluation
 * @param medianTimePast Median time past for the block
 * @return true if all sequence locks are satisfied
 */
bool CheckSequenceLocks(
    const CTransaction& tx,
    uint32_t flags,
    const std::vector<int32_t>& prevHeights,
    const storage::CBlockIndex& tip,
    int32_t blockHeight,
    int64_t medianTimePast);

/**
 * Constants for sequence lock calculation.
 */
namespace SequenceLockConstants {

/** BIP 68: If this flag is set, relative locktime is disabled */
constexpr uint32_t DISABLE_FLAG = (1U << 31);

/** BIP 68: If this flag is set, locktime is in 512-second intervals, else blocks */
constexpr uint32_t TYPE_FLAG = (1U << 22);

/** BIP 68: Mask for the locktime value (16 bits) */
constexpr uint32_t VALUE_MASK = 0x0000FFFF;

/** BIP 68: Granularity for time-based locks (512 seconds) */
constexpr int64_t TIME_GRANULARITY = 512;

/** Maximum number of blocks for relative lock (65535 blocks = ~90 days at 2-min blocks) */
constexpr int32_t MAX_RELATIVE_LOCK_BLOCKS = 65535;

/** Maximum time for relative lock (65535 * 512 seconds = ~388 days) */
constexpr int64_t MAX_RELATIVE_LOCK_TIME = 65535 * TIME_GRANULARITY;

} // namespace SequenceLockConstants

} // namespace Consensus

#endif // INTCOIN_CONSENSUS_SEQUENCE_H
