// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <consensus/sequence.h>
#include <script/interpreter.h>

#include <algorithm>
#include <limits>

namespace Consensus {

using namespace SequenceLockConstants;

SequenceLock CalculateSequenceLocks(
    const CTransaction& tx,
    uint32_t flags,
    const std::vector<int32_t>& prevHeights,
    const storage::CBlockIndex& tip)
{
    SequenceLock lock;

    // If CSV is not enabled, no relative timelocks are enforced
    if (!(flags & SCRIPT_VERIFY_CHECKSEQUENCEVERIFY)) {
        return lock;
    }

    // Coinbase transactions have no inputs to check
    if (tx.IsCoinBase()) {
        return lock;
    }

    // Validate prevHeights size matches inputs
    if (prevHeights.size() != tx.vin.size()) {
        return lock;
    }

    for (size_t i = 0; i < tx.vin.size(); i++) {
        uint32_t nSequence = tx.vin[i].nSequence;

        // Skip if relative locktime is disabled for this input
        if (nSequence & DISABLE_FLAG) {
            continue;
        }

        int32_t inputHeight = prevHeights[i];

        // Extract the lock value (16 bits)
        uint32_t lockValue = nSequence & VALUE_MASK;

        // HIGH PRIORITY: Validate inputHeight before use
        // Negative heights should not occur in valid chains, but we guard against it
        if (inputHeight < 0) {
            // Invalid input height - skip this input's lock calculation
            // This is defensive; the transaction should be rejected earlier
            continue;
        }

        if (nSequence & TYPE_FLAG) {
            // Time-based lock
            // Lock value represents 512-second intervals
            // BIP 68: Use MTP of the block at inputHeight for the base time
            int64_t inputMTP = 0;

            // Get MTP at the input's confirmation block
            const storage::CBlockIndex* inputBlock = tip.GetAncestor(inputHeight);
            if (inputBlock != nullptr) {
                inputMTP = storage::GetMedianTimePast(inputBlock);
            } else {
                // Fallback if ancestor not found (shouldn't happen in valid chain)
                inputMTP = tip.GetMedianTimePast();
            }

            int64_t relativeTime = static_cast<int64_t>(lockValue) * TIME_GRANULARITY;

            // HIGH PRIORITY: Check for overflow before adding
            // inputMTP is typically ~1.7 billion (seconds since 1970)
            // relativeTime max is 65535 * 512 = ~33.5 million
            // Sum could theoretically overflow int64_t in far future, so check
            if (relativeTime > 0 && inputMTP > std::numeric_limits<int64_t>::max() - relativeTime) {
                // Overflow would occur - use max int64_t as the lock time
                // This effectively makes the tx unspendable, which is safe
                lock.time = std::numeric_limits<int64_t>::max();
            } else {
                int64_t minTime = inputMTP + relativeTime;
                lock.time = std::max(lock.time, minTime);
            }
        } else {
            // Height-based lock
            // Lock value represents number of blocks
            // HIGH PRIORITY: Check for overflow before adding
            // inputHeight is int32_t, lockValue is uint32_t (masked to 16 bits max 65535)
            // Sum could overflow int32_t if inputHeight is near INT32_MAX
            int64_t minHeight64 = static_cast<int64_t>(inputHeight) + static_cast<int64_t>(lockValue);
            int32_t minHeight;
            if (minHeight64 > std::numeric_limits<int32_t>::max()) {
                // Overflow - cap at max int32_t (effectively unspendable)
                minHeight = std::numeric_limits<int32_t>::max();
            } else {
                minHeight = static_cast<int32_t>(minHeight64);
            }
            lock.height = std::max(lock.height, minHeight);
        }
    }

    return lock;
}

bool CheckSequenceLocks(
    const CTransaction& tx,
    uint32_t flags,
    const std::vector<int32_t>& prevHeights,
    const storage::CBlockIndex& tip,
    int32_t blockHeight,
    int64_t medianTimePast)
{
    SequenceLock lock = CalculateSequenceLocks(tx, flags, prevHeights, tip);
    return lock.IsSatisfied(blockHeight, medianTimePast);
}

} // namespace Consensus
