// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <util/feefrac.h>

#include <algorithm>
#include <cstdint>

namespace util {

int CompareChunks(const std::vector<FeeFrac>& chunks_a, const std::vector<FeeFrac>& chunks_b)
{
    // Empty chunks are considered equal
    if (chunks_a.empty() && chunks_b.empty()) {
        return 0;
    }

    // Compare feerate diagrams by walking along cumulative size
    // A diagram is better if it's never worse and sometimes strictly better
    // at any cumulative size point

    int64_t fee_a = 0, fee_b = 0;
    int32_t size_a = 0, size_b = 0;
    size_t idx_a = 0, idx_b = 0;

    bool a_dominated = true;   // chunks_a is never strictly worse
    bool b_dominated = true;   // chunks_b is never strictly worse
    bool a_strictly_better = false;  // chunks_a is sometimes strictly better
    bool b_strictly_better = false;  // chunks_b is sometimes strictly better

    while (idx_a < chunks_a.size() || idx_b < chunks_b.size()) {
        // Find next size boundary
        int32_t next_size;
        if (idx_a >= chunks_a.size()) {
            next_size = size_b + chunks_b[idx_b].size;
        } else if (idx_b >= chunks_b.size()) {
            next_size = size_a + chunks_a[idx_a].size;
        } else {
            next_size = std::min(size_a + chunks_a[idx_a].size,
                                 size_b + chunks_b[idx_b].size);
        }

        // Compute fees at next_size for both diagrams using linear interpolation
        int64_t fee_a_at_size = fee_a;
        int64_t fee_b_at_size = fee_b;

        if (idx_a < chunks_a.size()) {
            int32_t chunk_size = chunks_a[idx_a].size;
            if (chunk_size > 0) {
                int32_t delta = next_size - size_a;
                fee_a_at_size = fee_a + (chunks_a[idx_a].fee * delta) / chunk_size;
            }
        }

        if (idx_b < chunks_b.size()) {
            int32_t chunk_size = chunks_b[idx_b].size;
            if (chunk_size > 0) {
                int32_t delta = next_size - size_b;
                fee_b_at_size = fee_b + (chunks_b[idx_b].fee * delta) / chunk_size;
            }
        }

        // Compare fees at this size point
        if (fee_a_at_size < fee_b_at_size) {
            a_dominated = false;
            b_strictly_better = true;
        } else if (fee_a_at_size > fee_b_at_size) {
            b_dominated = false;
            a_strictly_better = true;
        }

        // Advance past completed chunks
        while (idx_a < chunks_a.size() && size_a + chunks_a[idx_a].size <= next_size) {
            fee_a += chunks_a[idx_a].fee;
            size_a += chunks_a[idx_a].size;
            idx_a++;
        }
        while (idx_b < chunks_b.size() && size_b + chunks_b[idx_b].size <= next_size) {
            fee_b += chunks_b[idx_b].fee;
            size_b += chunks_b[idx_b].size;
            idx_b++;
        }
    }

    // Determine result:
    // +1 if chunks_a is strictly better (a dominates and has strict advantage)
    // -1 if chunks_b is strictly better (b dominates and has strict advantage)
    //  0 if equal or incomparable
    if (a_dominated && a_strictly_better) {
        return 1;   // chunks_a is better
    }
    if (b_dominated && b_strictly_better) {
        return -1;  // chunks_b is better
    }
    return 0;  // Equal or incomparable
}

} // namespace util
