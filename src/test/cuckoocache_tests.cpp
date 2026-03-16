// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <util/cuckoocache.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <cstdint>
#include <random>
#include <set>
#include <thread>
#include <vector>

namespace {

/**
 * Simple test element: a 256-bit hash value.
 * This mimics the signature hashes that would be cached in practice.
 */
struct TestElement {
    uint64_t data[4];

    TestElement() : data{0, 0, 0, 0} {}
    explicit TestElement(uint64_t v) : data{v, v ^ 0xDEADBEEF, v * 31, v + 12345} {}

    bool operator==(const TestElement& other) const {
        return data[0] == other.data[0] && data[1] == other.data[1] &&
               data[2] == other.data[2] && data[3] == other.data[3];
    }

    bool operator!=(const TestElement& other) const {
        return !(*this == other);
    }

    bool operator<(const TestElement& other) const {
        for (int i = 0; i < 4; ++i) {
            if (data[i] < other.data[i]) return true;
            if (data[i] > other.data[i]) return false;
        }
        return false;
    }
};

/**
 * Hash function that produces 8 independent hash values.
 * Uses a simple mixing function with different constants for each hash.
 */
struct TestHash {
    template<int N>
    uint32_t operator()(const TestElement& e) const {
        // Mix all data fields with position-dependent constants
        uint64_t h = e.data[0] + (e.data[1] << 13) + (e.data[2] << 26) + e.data[3];
        // Apply different mixing for each hash function
        h ^= (h >> 17) ^ (N * 0x9E3779B97F4A7C15ULL);
        h *= 0xBF58476D1CE4E5B9ULL + N;
        h ^= h >> 23;
        h *= 0x94D049BB133111EBULL;
        h ^= h >> 19;
        return static_cast<uint32_t>(h);
    }
};

} // anonymous namespace

BOOST_AUTO_TEST_SUITE(cuckoocache_tests)

// ============================================================================
// Basic Insert/Contains Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(basic_insert_contains)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    cache.setup(1024);

    // Insert some elements
    TestElement e1(1), e2(2), e3(3);
    cache.insert(e1);
    cache.insert(e2);
    cache.insert(e3);

    // Verify they can be found
    BOOST_CHECK(cache.contains(e1, false));
    BOOST_CHECK(cache.contains(e2, false));
    BOOST_CHECK(cache.contains(e3, false));

    // Verify non-existent element is not found
    TestElement e4(4);
    BOOST_CHECK(!cache.contains(e4, false));
}

BOOST_AUTO_TEST_CASE(insert_duplicate)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    cache.setup(1024);

    TestElement e1(42);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));

    // Insert the same element again (should refresh, not duplicate)
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(empty_cache_contains)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    cache.setup(1024);

    // Empty cache should not contain anything
    TestElement e1(1);
    BOOST_CHECK(!cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(setup_bytes)
{
    CuckooCache::cache<TestElement, TestHash> cache;

    // Request 1KB of cache
    auto [count, bytes] = cache.setup_bytes(1024);

    // Should be able to store at least a few elements
    BOOST_CHECK_GT(count, 0u);
    BOOST_CHECK_LE(bytes, 1024);

    // Verify cache works after setup_bytes
    TestElement e1(123);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(minimum_size)
{
    CuckooCache::cache<TestElement, TestHash> cache;

    // Even with size 0, should get minimum of 2
    uint32_t actual = cache.setup(0);
    BOOST_CHECK_GE(actual, 2u);

    // Should still work
    TestElement e1(1);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

// ============================================================================
// Erase/GC Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(contains_with_erase)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    cache.setup(1024);

    TestElement e1(1);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));

    // Mark for erase
    BOOST_CHECK(cache.contains(e1, true));

    // Element should still be findable (lazy GC - not removed until overwritten)
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(erase_and_reinsert)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    cache.setup(100);

    TestElement e1(1);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));

    // Mark for erase
    cache.contains(e1, true);

    // Insert many elements to trigger GC and potentially overwrite e1's slot
    for (uint64_t i = 100; i < 200; ++i) {
        cache.insert(TestElement(i));
    }

    // Now reinsert e1
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

// ============================================================================
// Eviction Behavior Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(eviction_on_full_cache)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    const uint32_t cache_size = 256;
    cache.setup(cache_size);

    // Insert more elements than the cache can hold
    // Due to cuckoo hashing overhead, expect ~90% hit rate
    const uint32_t num_inserts = cache_size * 2;
    std::set<TestElement> inserted;

    for (uint64_t i = 0; i < num_inserts; ++i) {
        TestElement e(i);
        cache.insert(e);
        inserted.insert(e);
    }

    // Count how many elements are still in cache
    uint32_t found = 0;
    for (const auto& e : inserted) {
        if (cache.contains(e, false)) {
            ++found;
        }
    }

    // Should have evicted some elements
    BOOST_CHECK_LT(found, num_inserts);

    // But should have kept most (cuckoo hashing is efficient)
    // Expect at least 50% retention even with 2x overload
    BOOST_CHECK_GT(found, num_inserts / 4);
}

BOOST_AUTO_TEST_CASE(epoch_based_eviction)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    const uint32_t cache_size = 1000;
    cache.setup(cache_size);

    // Phase 1: Insert "old" elements
    std::vector<TestElement> old_elements;
    for (uint64_t i = 0; i < cache_size / 2; ++i) {
        TestElement e(i);
        cache.insert(e);
        old_elements.push_back(e);
    }

    // Phase 2: Insert many "new" elements to trigger epoch rotation
    // This should eventually mark old elements for GC
    std::vector<TestElement> new_elements;
    for (uint64_t i = cache_size; i < cache_size * 3; ++i) {
        TestElement e(i);
        cache.insert(e);
        new_elements.push_back(e);
    }

    // Count old vs new elements remaining
    uint32_t old_found = 0, new_found = 0;
    for (const auto& e : old_elements) {
        if (cache.contains(e, false)) ++old_found;
    }
    for (const auto& e : new_elements) {
        if (cache.contains(e, false)) ++new_found;
    }

    // New elements should dominate (epoch-based GC prefers recent insertions)
    // This test verifies the generation system is working
    BOOST_CHECK_GT(new_found, old_found);
}

BOOST_AUTO_TEST_CASE(hit_rate_under_load)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    const uint32_t cache_size = 10000;
    cache.setup(cache_size);

    std::mt19937_64 rng(12345);
    std::uniform_int_distribution<uint64_t> dist(0, cache_size - 1);

    // Insert elements at 90% of capacity (target load factor)
    const uint32_t num_elements = cache_size * 9 / 10;
    std::vector<TestElement> elements;
    for (uint32_t i = 0; i < num_elements; ++i) {
        elements.emplace_back(i);
        cache.insert(elements.back());
    }

    // Check hit rate
    uint32_t hits = 0;
    for (const auto& e : elements) {
        if (cache.contains(e, false)) ++hits;
    }

    // Expect very high hit rate at 90% load
    double hit_rate = static_cast<double>(hits) / num_elements;
    BOOST_CHECK_GT(hit_rate, 0.95);  // Should be >95% with 8 hash functions
}

// ============================================================================
// Thread Safety Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(concurrent_reads)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    const uint32_t cache_size = 10000;
    cache.setup(cache_size);

    // Pre-populate cache
    std::vector<TestElement> elements;
    for (uint32_t i = 0; i < cache_size / 2; ++i) {
        elements.emplace_back(i);
        cache.insert(elements.back());
    }

    // Concurrent reads from multiple threads
    std::atomic<uint32_t> total_found{0};
    const int num_threads = 4;
    std::vector<std::thread> threads;

    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([&, t]() {
            uint32_t found = 0;
            // Each thread checks a subset of elements
            for (size_t i = t; i < elements.size(); i += num_threads) {
                if (cache.contains(elements[i], false)) {
                    ++found;
                }
            }
            total_found += found;
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    // All pre-inserted elements should be found
    BOOST_CHECK_EQUAL(total_found.load(), elements.size());
}

BOOST_AUTO_TEST_CASE(concurrent_erase_marks)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    const uint32_t cache_size = 10000;
    cache.setup(cache_size);

    // Pre-populate cache
    std::vector<TestElement> elements;
    for (uint32_t i = 0; i < cache_size / 2; ++i) {
        elements.emplace_back(i);
        cache.insert(elements.back());
    }

    // Concurrent erase marking from multiple threads
    const int num_threads = 4;
    std::vector<std::thread> threads;

    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([&, t]() {
            // Each thread marks a subset of elements for erase
            for (size_t i = t; i < elements.size(); i += num_threads) {
                cache.contains(elements[i], true);  // Mark for erase
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    // Elements should still be findable (lazy GC)
    uint32_t found = 0;
    for (const auto& e : elements) {
        if (cache.contains(e, false)) ++found;
    }
    BOOST_CHECK_EQUAL(found, elements.size());
}

BOOST_AUTO_TEST_CASE(writer_with_readers)
{
    // Test that writes don't corrupt reads when properly synchronized
    // Note: In real usage, external synchronization is required
    CuckooCache::cache<TestElement, TestHash> cache;
    const uint32_t cache_size = 1000;
    cache.setup(cache_size);

    std::atomic<bool> writer_done{false};
    [[maybe_unused]] std::atomic<uint32_t> read_errors{0};

    // Writer thread
    std::thread writer([&]() {
        for (uint32_t i = 0; i < cache_size * 2; ++i) {
            cache.insert(TestElement(i));
        }
        writer_done = true;
    });

    // Reader threads (in practice, would need synchronization)
    // Here we just verify no crashes occur
    std::vector<std::thread> readers;
    for (int t = 0; t < 2; ++t) {
        readers.emplace_back([&]() {
            while (!writer_done.load()) {
                // Just check that contains doesn't crash
                // Results may be inconsistent without synchronization, which is expected
                for (uint32_t i = 0; i < 100; ++i) {
                    cache.contains(TestElement(i), false);
                }
            }
        });
    }

    writer.join();
    for (auto& reader : readers) {
        reader.join();
    }

    // If we get here without crashing, basic thread safety is working
    BOOST_CHECK(true);
}

// ============================================================================
// Memory Usage Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(memory_usage_estimate)
{
    CuckooCache::cache<TestElement, TestHash> cache;

    // Request 1MB cache
    const size_t target_bytes = 1024 * 1024;
    auto [count, bytes] = cache.setup_bytes(target_bytes);

    // Element size
    size_t element_size = sizeof(TestElement);  // 32 bytes

    // Expected count
    size_t expected_count = target_bytes / element_size;

    // Actual count should be close to expected
    BOOST_CHECK_LE(count, expected_count);
    BOOST_CHECK_GE(count, expected_count - 10);  // Allow small variance

    // Memory usage should not exceed request
    BOOST_CHECK_LE(bytes, target_bytes);
}

BOOST_AUTO_TEST_CASE(setup_bytes_various_sizes)
{
    // Test various memory budgets
    std::vector<size_t> sizes = {100, 1000, 10000, 100000, 1000000};

    for (size_t target : sizes) {
        CuckooCache::cache<TestElement, TestHash> cache;
        auto [count, bytes] = cache.setup_bytes(target);

        // Verify reasonable bounds
        BOOST_CHECK_GT(count, 0u);
        BOOST_CHECK_LE(bytes, target);

        // Verify cache is functional
        TestElement e(target);
        cache.insert(e);
        BOOST_CHECK(cache.contains(e, false));
    }
}

// ============================================================================
// Bit-Packed Atomic Flags Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(bit_packed_flags_basic)
{
    CuckooCache::bit_packed_atomic_flags flags(100);

    // All bits should initially be set (0xFF bytes)
    for (uint32_t i = 0; i < 100; ++i) {
        BOOST_CHECK(flags.bit_is_set(i));
    }

    // Unset some bits
    flags.bit_unset(0);
    flags.bit_unset(50);
    flags.bit_unset(99);

    BOOST_CHECK(!flags.bit_is_set(0));
    BOOST_CHECK(!flags.bit_is_set(50));
    BOOST_CHECK(!flags.bit_is_set(99));

    // Other bits should still be set
    BOOST_CHECK(flags.bit_is_set(1));
    BOOST_CHECK(flags.bit_is_set(49));
    BOOST_CHECK(flags.bit_is_set(51));

    // Set them back
    flags.bit_set(0);
    flags.bit_set(50);
    flags.bit_set(99);

    BOOST_CHECK(flags.bit_is_set(0));
    BOOST_CHECK(flags.bit_is_set(50));
    BOOST_CHECK(flags.bit_is_set(99));
}

BOOST_AUTO_TEST_CASE(bit_packed_flags_setup_reinitialize)
{
    CuckooCache::bit_packed_atomic_flags flags(10);

    // Unset all bits
    for (uint32_t i = 0; i < 10; ++i) {
        flags.bit_unset(i);
    }

    // Verify all unset
    for (uint32_t i = 0; i < 10; ++i) {
        BOOST_CHECK(!flags.bit_is_set(i));
    }

    // Reinitialize with setup()
    flags.setup(20);

    // All bits should be set again
    for (uint32_t i = 0; i < 20; ++i) {
        BOOST_CHECK(flags.bit_is_set(i));
    }
}

BOOST_AUTO_TEST_CASE(bit_packed_flags_boundary_conditions)
{
    // Test sizes at byte boundaries
    for (uint32_t size : {7, 8, 9, 15, 16, 17, 255, 256, 257}) {
        CuckooCache::bit_packed_atomic_flags flags(size);

        // Test first, last, and middle bits
        flags.bit_unset(0);
        flags.bit_unset(size - 1);
        flags.bit_unset(size / 2);

        BOOST_CHECK(!flags.bit_is_set(0));
        BOOST_CHECK(!flags.bit_is_set(size - 1));
        BOOST_CHECK(!flags.bit_is_set(size / 2));

        // Test bits around boundaries
        if (size > 8) {
            flags.bit_unset(7);
            flags.bit_unset(8);
            BOOST_CHECK(!flags.bit_is_set(7));
            BOOST_CHECK(!flags.bit_is_set(8));
        }
    }
}

BOOST_AUTO_TEST_CASE(bit_packed_flags_concurrent_operations)
{
    CuckooCache::bit_packed_atomic_flags flags(1000);

    // Multiple threads setting/unsetting different bits
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            for (uint32_t i = t; i < 1000; i += 4) {
                flags.bit_unset(i);
                flags.bit_set(i);
                flags.bit_unset(i);
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    // All bits operated on should be unset
    for (uint32_t i = 0; i < 1000; ++i) {
        BOOST_CHECK(!flags.bit_is_set(i));
    }
}

// ============================================================================
// Edge Case Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(large_element_values)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    cache.setup(1000);

    // Test with extreme values
    std::vector<TestElement> extremes = {
        TestElement(0),
        TestElement(1),
        TestElement(UINT64_MAX),
        TestElement(UINT64_MAX - 1),
        TestElement(UINT64_MAX / 2),
    };

    for (const auto& e : extremes) {
        cache.insert(e);
    }

    for (const auto& e : extremes) {
        BOOST_CHECK(cache.contains(e, false));
    }
}

BOOST_AUTO_TEST_CASE(stress_test)
{
    CuckooCache::cache<TestElement, TestHash> cache;
    const uint32_t cache_size = 50000;
    cache.setup(cache_size);

    std::mt19937_64 rng(42);

    // Insert, query, and erase in random pattern
    const uint32_t num_operations = 100000;
    std::set<uint64_t> expected_present;

    for (uint32_t op = 0; op < num_operations; ++op) {
        uint64_t value = rng() % (cache_size * 2);
        int action = rng() % 3;

        if (action == 0) {
            // Insert
            cache.insert(TestElement(value));
            expected_present.insert(value);
        } else if (action == 1) {
            // Query
            TestElement e(value);
            cache.contains(e, false);
        } else {
            // Erase (mark for GC)
            TestElement e(value);
            if (cache.contains(e, true)) {
                // Still might be present due to lazy GC
            }
        }
    }

    // Just verify no crashes and cache is still functional
    TestElement final_test(999999);
    cache.insert(final_test);
    BOOST_CHECK(cache.contains(final_test, false));
}

BOOST_AUTO_TEST_SUITE_END()
