// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_CUCKOOCACHE_H
#define INTCOIN_UTIL_CUCKOOCACHE_H

#include <util/fastrange.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

/**
 * High-performance cache primitives using cuckoo hashing.
 *
 * Overview:
 * ---------
 * Cuckoo hashing is a technique that achieves O(1) worst-case lookup time by using
 * multiple hash functions. When inserting an element, if all candidate positions are
 * occupied, one existing element is "kicked out" (like a cuckoo bird evicting eggs)
 * and re-inserted at one of its alternative positions. This process continues until
 * an empty slot is found or a maximum depth is reached.
 *
 * Key Features:
 * -------------
 * 1. Lock-free reads: Multiple threads can safely read without synchronization
 * 2. Lazy garbage collection: Elements are only physically removed on next insert
 * 3. Bit-packed flags: Memory-efficient garbage collection tracking (1 bit per entry)
 * 4. Generation-based eviction: Older entries are preferentially evicted to maintain
 *    a working set of recently-accessed items
 *
 * Memory Layout:
 * --------------
 * - Main table: vector<Element> storing the cached items
 * - Collection flags: bit_packed_atomic_flags for GC (1 bit per entry)
 * - Epoch flags: vector<bool> for generation tracking (1 bit per entry)
 *
 * Thread Safety:
 * --------------
 * - insert(): Requires exclusive access (external lock needed)
 * - contains(erase=false): Safe with concurrent reads, no concurrent writes
 * - contains(erase=true): Safe with concurrent erases, no concurrent writes
 * - setup()/setup_bytes(): NOT thread-safe, call before any other operations
 *
 * Use Case in INTcoin:
 * --------------------
 * Primary use is for signature verification caching. Dilithium5 signature
 * verification is expensive (~500us), so caching verified signatures provides
 * significant performance improvement for transaction validation.
 *
 * Algorithm Details:
 * ------------------
 * This implementation uses 8 hash functions, allowing up to 8 candidate positions
 * for each element. The depth_limit (set to log2(n)) controls how many displacement
 * attempts are made before giving up and evicting the element.
 *
 * The epoch system divides the cache lifetime into generations:
 * - "Living" epoch: newly inserted elements (epoch_flag = true)
 * - "Dying" epoch: elements from previous generation (epoch_flag = false, not GC'd)
 * - "Dead" epoch: elements marked for GC (can be overwritten)
 *
 * When the living epoch reaches 45% capacity, all living elements become dying,
 * and all dying elements become dead (marked for GC).
 */
namespace CuckooCache
{

/**
 * Bit-packed atomic flags for garbage collection.
 *
 * This class implements a memory-efficient flag array where each flag occupies
 * exactly 1 bit. The flags are grouped into bytes (8 flags per byte), with each
 * byte stored in an atomic variable for thread-safe access.
 *
 * Memory Usage: ceil(n/8) bytes for n elements
 *
 * Thread Safety:
 * - setup(): NOT thread-safe
 * - bit_set(), bit_unset(), bit_is_set(): Thread-safe with relaxed memory ordering
 *
 * Note on Memory Ordering:
 * All operations use std::memory_order_relaxed because:
 * 1. GC flags don't need to be immediately visible to other threads
 * 2. The cache correctness doesn't depend on flag ordering
 * 3. Relaxed ordering provides better performance on weakly-ordered architectures
 *
 * External synchronization is required to ensure proper happens-before relationships
 * when needed (e.g., after setup() before allowing access).
 */
class bit_packed_atomic_flags
{
    /**
     * Underlying storage: array of atomic bytes.
     * Each byte holds 8 flags, indexed as:
     *   byte[i >> 3] contains flag[i] at bit position (i & 7)
     */
    std::unique_ptr<std::atomic<uint8_t>[]> mem;

public:
    /** Deleted default constructor - size must be specified. */
    bit_packed_atomic_flags() = delete;

    /**
     * Construct flags array for the specified number of elements.
     *
     * @param size Number of elements to track (will allocate ceil(size/8) bytes)
     *
     * @post All flags are set to 1 (marked as discardable/collected)
     * @post bit_set(), bit_unset(), bit_is_set() are valid for indices [0, size)
     */
    explicit bit_packed_atomic_flags(uint32_t size)
    {
        // Round up to next multiple of 8, then divide by 8
        size = (size + 7) / 8;
        mem.reset(new std::atomic<uint8_t>[size]);
        // Initialize all bits to 1 (0xFF), marking all slots as available for reuse
        for (uint32_t i = 0; i < size; ++i)
            mem[i].store(0xFF);
    }

    /**
     * Resize and reinitialize the flags array.
     *
     * This operation is NOT thread-safe. Must be called with exclusive access.
     *
     * @param b New number of elements to track
     * @post All flags are set to 1 (marked as discardable)
     */
    inline void setup(uint32_t b)
    {
        // Create new instance and swap storage
        bit_packed_atomic_flags d(b);
        std::swap(mem, d.mem);
    }

    /**
     * Mark an entry as discardable (can be overwritten).
     *
     * This is called when an element is "erased" from the cache. The element
     * remains in the table but its slot can be reused by future inserts.
     *
     * @param s Index of the entry to mark as discardable
     *
     * Thread-safe: Uses atomic fetch_or with relaxed ordering.
     */
    inline void bit_set(uint32_t s)
    {
        // s >> 3 = byte index, s & 7 = bit position within byte
        mem[s >> 3].fetch_or(uint8_t(1 << (s & 7)), std::memory_order_relaxed);
    }

    /**
     * Mark an entry as non-discardable (should be kept).
     *
     * This is called when an element is inserted or refreshed in the cache.
     * The slot will not be reused until explicitly marked discardable again.
     *
     * @param s Index of the entry to protect from overwriting
     *
     * Thread-safe: Uses atomic fetch_and with relaxed ordering.
     */
    inline void bit_unset(uint32_t s)
    {
        // Clear the bit by AND-ing with the complement of the bit mask
        mem[s >> 3].fetch_and(uint8_t(~(1 << (s & 7))), std::memory_order_relaxed);
    }

    /**
     * Check if an entry is marked as discardable.
     *
     * @param s Index of the entry to check
     * @return true if the entry can be overwritten, false if it should be kept
     *
     * Thread-safe: Uses atomic load with relaxed ordering.
     */
    inline bool bit_is_set(uint32_t s) const
    {
        return (1 << (s & 7)) & mem[s >> 3].load(std::memory_order_relaxed);
    }
};

/**
 * High-performance cache using cuckoo hashing with 8 hash functions.
 *
 * Capacity: Up to (2^32 - 2) elements (limited by uint32_t indexing)
 *
 * Operation Classification:
 * -------------------------
 * Read Operations:
 *   - contains(erase=false): Check if element exists
 *
 * Read+Erase Operations:
 *   - contains(erase=true): Check and mark for GC if found
 *
 * Erase Operations:
 *   - allow_erase(): Mark element as discardable (internal)
 *
 * Write Operations:
 *   - setup(), setup_bytes(): Initialize/resize cache
 *   - insert(): Add element to cache
 *   - please_keep(): Protect element from GC (internal)
 *
 * Synchronization-Free Operations:
 *   - invalid(): Get sentinel index value
 *   - compute_hashes(): Compute hash positions for element
 *
 * Synchronization Requirements:
 * -----------------------------
 * 1. Write operations require exclusive access (use external lock)
 * 2. Read operations require no concurrent writes and synchronization with last insert
 * 3. Erase operations require no concurrent writes and synchronization with last insert
 * 4. Erase callers must release all memory references before allowing new writes
 *
 * @tparam Element The cached value type. Must be movable and copyable.
 *                 Must support operator== for equality comparison.
 *
 * @tparam Hash    Hash function type. Must support:
 *                   template<int N> uint32_t operator()(const Element& e) const
 *                 for N in [0, 7], returning high-entropy 32-bit hashes.
 *                 Different N values should produce independent hash values.
 */
template <typename Element, typename Hash>
class cache
{
private:
    /** Main storage table for cached elements. */
    std::vector<Element> table;

    /** Number of slots in the table. */
    uint32_t size{0};

    /**
     * Garbage collection flags, one bit per slot.
     * Set = slot is available for reuse (element was "erased")
     * Unset = slot contains a valid element that should be kept
     *
     * Marked mutable so contains() can mark elements for GC.
     */
    mutable bit_packed_atomic_flags collection_flags;

    /**
     * Epoch flags for generation-based eviction.
     * true = element was inserted in current epoch ("living")
     * false = element was inserted in previous epoch ("dying")
     *
     * Marked mutable so insert() can update flags for existing elements.
     */
    mutable std::vector<bool> epoch_flags;

    /**
     * Heuristic counter to avoid expensive epoch scans.
     * Decremented on each insert. When it reaches zero, we perform
     * a full scan to check if epoch rotation is needed.
     */
    uint32_t epoch_heuristic_counter{0};

    /**
     * Target size for each epoch (45% of total capacity).
     *
     * Why 45%? The cache maintains approximately 90% load factor for efficiency.
     * With three epoch states (living, dying, dead), each epoch should hold
     * about 90%/2 = 45% of the capacity. This allows:
     * - ~45% living elements (current insertions)
     * - ~45% dying elements (previous generation, not yet GC'd)
     * - ~10% buffer for hash collision handling
     */
    uint32_t epoch_size{0};

    /**
     * Maximum displacement depth during cuckoo insertion.
     * Set to log2(size) which provides good balance between
     * insertion success rate and performance.
     */
    uint8_t depth_limit{0};

    /**
     * Hash function instance. May contain internal state (e.g., a nonce)
     * so it's stored as a const member rather than being static.
     */
    const Hash hash_function;

    /**
     * Compute all 8 hash positions for an element.
     *
     * Uses FastRange32 to map 32-bit hash values to the range [0, size)
     * without division. This is critical for performance since hash
     * computations happen on every insert and lookup.
     *
     * @param e Element to hash
     * @return Array of 8 candidate positions in [0, size)
     */
    inline std::array<uint32_t, 8> compute_hashes(const Element& e) const
    {
        return {{FastRange32(hash_function.template operator()<0>(e), size),
                 FastRange32(hash_function.template operator()<1>(e), size),
                 FastRange32(hash_function.template operator()<2>(e), size),
                 FastRange32(hash_function.template operator()<3>(e), size),
                 FastRange32(hash_function.template operator()<4>(e), size),
                 FastRange32(hash_function.template operator()<5>(e), size),
                 FastRange32(hash_function.template operator()<6>(e), size),
                 FastRange32(hash_function.template operator()<7>(e), size)}};
    }

    /**
     * Get the sentinel index value (indicates "no position").
     * @return ~0u (maximum uint32_t value), which is never a valid index
     */
    constexpr uint32_t invalid() const
    {
        return ~(uint32_t)0;
    }

    /**
     * Mark an element as discardable (eligible for garbage collection).
     *
     * The element remains in the table but its slot can be reused by
     * future inserts. Thread-safe without concurrent inserts.
     *
     * @param n Index of the element to mark as discardable
     */
    inline void allow_erase(uint32_t n) const
    {
        collection_flags.bit_set(n);
    }

    /**
     * Protect an element from garbage collection.
     *
     * Called when inserting or refreshing an element to ensure it
     * won't be overwritten. Thread-safe without concurrent inserts.
     *
     * @param n Index of the element to protect
     */
    inline void please_keep(uint32_t n) const
    {
        collection_flags.bit_unset(n);
    }

    /**
     * Check and perform epoch rotation if needed.
     *
     * This implements the generation-based garbage collection strategy:
     *
     * 1. Decrement the heuristic counter (cheap check)
     * 2. If counter reaches zero, scan the table (expensive)
     * 3. If living epoch exceeds epoch_size:
     *    - All living elements become dying (epoch_flag = false)
     *    - All dying elements become dead (marked for GC)
     * 4. Reset the heuristic counter based on current occupancy
     *
     * This should be called before every insert operation.
     */
    void epoch_check()
    {
        // Fast path: heuristic counter not exhausted yet
        if (epoch_heuristic_counter != 0) {
            --epoch_heuristic_counter;
            return;
        }

        // Slow path: count non-erased elements in current epoch
        uint32_t epoch_unused_count = 0;
        for (uint32_t i = 0; i < size; ++i)
            epoch_unused_count += epoch_flags[i] &&
                                  !collection_flags.bit_is_set(i);

        // Check if epoch rotation is needed
        if (epoch_unused_count >= epoch_size) {
            // Rotate epochs:
            // - Elements with epoch_flag=true become epoch_flag=false (living -> dying)
            // - Elements with epoch_flag=false get marked for GC (dying -> dead)
            for (uint32_t i = 0; i < size; ++i)
                if (epoch_flags[i])
                    epoch_flags[i] = false;
                else
                    allow_erase(i);
            epoch_heuristic_counter = epoch_size;
        } else {
            // No rotation needed, but reset counter.
            // Next scan when we expect the epoch might be full.
            // Minimum scan interval is epoch_size/16 to avoid excessive scanning.
            epoch_heuristic_counter = std::max(1u, std::max(epoch_size / 16,
                        epoch_size - epoch_unused_count));
        }
    }

public:
    /**
     * Default constructor.
     *
     * Creates an uninitialized cache. You MUST call setup() or setup_bytes()
     * before using any other operations, otherwise undefined behavior will occur.
     */
    cache() : table(), collection_flags(0), epoch_flags(), hash_function()
    {
    }

    /**
     * Initialize the cache with a specific number of elements.
     *
     * This should only be called once per cache instance. The actual capacity
     * may be slightly different from requested (minimum 2 elements).
     *
     * @param new_size Desired number of elements
     * @return Actual number of elements the cache can hold
     */
    uint32_t setup(uint32_t new_size)
    {
        // Ensure minimum size of 2 (needed for cuckoo displacement)
        size = std::max<uint32_t>(2, new_size);

        // Set depth_limit to log2(size) - provides good tradeoff between
        // insertion success rate and performance
        depth_limit = static_cast<uint8_t>(std::log2(static_cast<float>(size)));

        // Allocate storage
        table.resize(size);
        collection_flags.setup(size);
        epoch_flags.resize(size);

        // Set epoch_size to 45% of capacity (see epoch_size documentation)
        epoch_size = std::max(uint32_t{1}, (45 * size) / 100);

        // Initialize heuristic counter to scan after one full epoch
        epoch_heuristic_counter = epoch_size;

        return size;
    }

    /**
     * Initialize the cache based on desired memory usage.
     *
     * This is a convenience function that calculates the number of elements
     * that can fit in the specified memory budget. Note: The calculation
     * doesn't account for overhead (collection flags, epoch flags, vector
     * headers), but this is typically negligible compared to element size.
     *
     * @param bytes Approximate memory budget in bytes
     * @return Pair of (actual element count, approximate memory used for elements)
     */
    std::pair<uint32_t, size_t> setup_bytes(size_t bytes)
    {
        // Calculate max elements that fit in budget
        uint32_t requested_num_elems(std::min<size_t>(
            bytes / sizeof(Element),
            std::numeric_limits<uint32_t>::max()));

        auto num_elems = setup(requested_num_elems);

        size_t approx_size_bytes = num_elems * sizeof(Element);
        return std::make_pair(num_elems, approx_size_bytes);
    }

    /**
     * Insert an element into the cache.
     *
     * Uses cuckoo hashing with 8 hash functions. The algorithm:
     * 1. Check if element already exists at any of its 8 positions
     * 2. If not, try to find an empty (GC'd) slot at one of the 8 positions
     * 3. If no empty slot, displace an existing element and try to reinsert it
     * 4. Repeat step 3 up to depth_limit times
     * 5. If still no slot found, drop the current element
     *
     * WARNING: insert() does NOT guarantee the element will be retrievable!
     * After insert(x), contains(x) may return false if the insertion caused
     * a chain of displacements that eventually evicted x.
     *
     * @param e Element to insert (will be moved if possible)
     *
     * Requires: Exclusive access (use external lock)
     */
    inline void insert(Element e)
    {
        // Check if epoch rotation is needed
        epoch_check();

        uint32_t last_loc = invalid();
        bool last_epoch = true;
        std::array<uint32_t, 8> locs = compute_hashes(e);

        // First, check if element already exists
        for (const uint32_t loc : locs)
            if (table[loc] == e) {
                // Element exists - refresh it (protect from GC, mark as current epoch)
                please_keep(loc);
                epoch_flags[loc] = last_epoch;
                return;
            }

        // Try to insert, displacing elements as needed (cuckoo algorithm)
        for (uint8_t depth = 0; depth < depth_limit; ++depth) {
            // Look for an empty slot (marked for GC)
            for (const uint32_t loc : locs) {
                if (!collection_flags.bit_is_set(loc))
                    continue;
                // Found an empty slot - insert here
                table[loc] = std::move(e);
                please_keep(loc);
                epoch_flags[loc] = last_epoch;
                return;
            }

            // No empty slot found - displace an element and try again
            // Choose the next position in rotation, avoiding the slot we just came from
            // This ensures we don't immediately put the element back where it was
            last_loc = locs[(1 + (std::find(locs.begin(), locs.end(), last_loc) - locs.begin())) & 7];

            // Swap current element with the one at last_loc
            std::swap(table[last_loc], e);

            // Also swap epoch flags (can't use std::swap with vector<bool> reference)
            bool epoch = last_epoch;
            last_epoch = epoch_flags[last_loc];
            epoch_flags[last_loc] = epoch;

            // Recompute hash positions for the displaced element
            locs = compute_hashes(e);
        }

        // Depth limit reached without finding a slot - drop the element
        // This is the "eviction" case in cuckoo hashing
    }

    /**
     * Check if an element is in the cache.
     *
     * This performs a simple lookup across all 8 hash positions.
     * Note: This does NOT check the garbage collection flag, so an element
     * that was marked for GC but not yet overwritten will still be found.
     *
     * @param e Element to search for
     * @param erase If true and element is found, mark it for garbage collection
     * @return true if element was found, false otherwise
     *
     * Thread Safety:
     * - erase=false: Safe with concurrent reads, no concurrent writes
     * - erase=true: Safe with concurrent erases, no concurrent writes
     */
    inline bool contains(const Element& e, const bool erase) const
    {
        std::array<uint32_t, 8> locs = compute_hashes(e);
        for (const uint32_t loc : locs)
            if (table[loc] == e) {
                if (erase)
                    allow_erase(loc);
                return true;
            }
        return false;
    }
};

} // namespace CuckooCache

#endif // INTCOIN_UTIL_CUCKOOCACHE_H
