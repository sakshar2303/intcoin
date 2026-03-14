// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <consensus/sequence.h>
#include <script/interpreter.h>

#include <algorithm>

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
            int64_t minTime = inputMTP + relativeTime;
            lock.time = std::max(lock.time, minTime);
        } else {
            // Height-based lock
            // Lock value represents number of blocks
            int32_t minHeight = inputHeight + static_cast<int32_t>(lockValue);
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
