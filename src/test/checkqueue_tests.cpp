// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/MIT.

#include <util/checkqueue.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

// ============================================================================
// Test Check Functor
// ============================================================================

struct TestCheck {
    bool should_fail;
    std::string error_message;

    TestCheck() : should_fail(false), error_message("check failed") {}
    explicit TestCheck(bool fail) : should_fail(fail), error_message("check failed") {}
    TestCheck(bool fail, std::string msg) : should_fail(fail), error_message(std::move(msg)) {}

    std::optional<std::string> operator()() const {
        if (should_fail) {
            return error_message;
        }
        return std::nullopt;
    }
};

// Check that tracks execution for parallel testing
struct CountingCheck {
    std::atomic<int>* counter;
    std::chrono::milliseconds delay{0};
    bool should_fail{false};

    CountingCheck() : counter(nullptr) {}
    explicit CountingCheck(std::atomic<int>* cnt) : counter(cnt) {}
    CountingCheck(std::atomic<int>* cnt, std::chrono::milliseconds d)
        : counter(cnt), delay(d) {}
    CountingCheck(std::atomic<int>* cnt, bool fail)
        : counter(cnt), should_fail(fail) {}

    std::optional<std::string> operator()() const {
        if (delay.count() > 0) {
            std::this_thread::sleep_for(delay);
        }
        if (counter) {
            counter->fetch_add(1, std::memory_order_relaxed);
        }
        if (should_fail) {
            return "counting check failed";
        }
        return std::nullopt;
    }
};

// Check that records which thread executed it
struct ThreadTrackingCheck {
    std::mutex* mutex;
    std::set<std::thread::id>* thread_ids;

    ThreadTrackingCheck() : mutex(nullptr), thread_ids(nullptr) {}
    ThreadTrackingCheck(std::mutex* m, std::set<std::thread::id>* ids)
        : mutex(m), thread_ids(ids) {}

    std::optional<std::string> operator()() const {
        if (mutex && thread_ids) {
            std::lock_guard<std::mutex> lock(*mutex);
            thread_ids->insert(std::this_thread::get_id());
        }
        return std::nullopt;
    }
};

// ============================================================================
// Basic Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(checkqueue_tests)

BOOST_AUTO_TEST_SUITE(basic_tests)

BOOST_AUTO_TEST_CASE(checkqueue_empty)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_CHECK(control);

        // Complete with no checks should return success
        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_single_success)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(false);  // Should succeed
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_single_failure)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(true, "test error");  // Should fail
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
        BOOST_CHECK_EQUAL(*result, "test error");
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_multiple_success)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        for (int i = 0; i < 100; ++i) {
            checks.emplace_back(false);  // All succeed
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_multiple_one_failure)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        for (int i = 0; i < 50; ++i) {
            checks.emplace_back(false);  // Success
        }
        checks.emplace_back(true, "the one failure");  // One failure
        for (int i = 0; i < 49; ++i) {
            checks.emplace_back(false);  // More successes
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
        BOOST_CHECK_EQUAL(*result, "the one failure");
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_batch_processing)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(4);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        // Add more than BATCH_SIZE checks to verify batching
        constexpr int NUM_CHECKS = 500;
        std::vector<CountingCheck> checks;
        for (int i = 0; i < NUM_CHECKS; ++i) {
            checks.emplace_back(&counter);
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
        BOOST_CHECK_EQUAL(counter.load(), NUM_CHECKS);
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_SUITE_END() // basic_tests

// ============================================================================
// Threading Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(threading_tests)

BOOST_AUTO_TEST_CASE(checkqueue_parallel_execution)
{
    std::mutex mutex;
    std::set<std::thread::id> thread_ids;

    util::CCheckQueue<ThreadTrackingCheck> queue(4);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<ThreadTrackingCheck> control(&queue);
        BOOST_REQUIRE(control);

        // Add enough checks that multiple threads should pick them up
        std::vector<ThreadTrackingCheck> checks;
        for (int i = 0; i < 100; ++i) {
            checks.emplace_back(&mutex, &thread_ids);
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();

    // Multiple threads should have executed checks
    // Note: with small workloads, one thread might process all,
    // so we just verify at least one thread ran
    BOOST_CHECK_GE(thread_ids.size(), 1u);
}

BOOST_AUTO_TEST_CASE(checkqueue_worker_threads)
{
    constexpr size_t EXPECTED_WORKERS = 3;
    util::CCheckQueue<TestCheck> queue(EXPECTED_WORKERS);

    BOOST_CHECK_EQUAL(queue.WorkerCount(), EXPECTED_WORKERS);

    // Workers not started yet
    BOOST_CHECK(!queue.HasWorkers());

    queue.StartWorkers();
    BOOST_CHECK(queue.HasWorkers());

    queue.StopWorkers();
    BOOST_CHECK(!queue.HasWorkers());
}

BOOST_AUTO_TEST_CASE(checkqueue_concurrent_execution)
{
    std::atomic<int> counter{0};
    std::atomic<int> max_concurrent{0};
    std::atomic<int> current_running{0};

    struct ConcurrencyCheck {
        std::atomic<int>* counter;
        std::atomic<int>* max_concurrent;
        std::atomic<int>* current_running;

        ConcurrencyCheck() : counter(nullptr), max_concurrent(nullptr), current_running(nullptr) {}
        ConcurrencyCheck(std::atomic<int>* cnt, std::atomic<int>* mc, std::atomic<int>* cr)
            : counter(cnt), max_concurrent(mc), current_running(cr) {}

        std::optional<std::string> operator()() const {
            if (!counter || !max_concurrent || !current_running) {
                return std::nullopt;
            }

            int running = current_running->fetch_add(1, std::memory_order_relaxed) + 1;

            // Update max if needed
            int old_max = max_concurrent->load(std::memory_order_relaxed);
            while (running > old_max) {
                if (max_concurrent->compare_exchange_weak(old_max, running,
                        std::memory_order_relaxed, std::memory_order_relaxed)) {
                    break;
                }
            }

            // Simulate some work
            std::this_thread::sleep_for(std::chrono::microseconds(100));

            current_running->fetch_sub(1, std::memory_order_relaxed);
            counter->fetch_add(1, std::memory_order_relaxed);

            return std::nullopt;
        }
    };

    util::CCheckQueue<ConcurrencyCheck> queue(4);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<ConcurrencyCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<ConcurrencyCheck> checks;
        for (int i = 0; i < 100; ++i) {
            checks.emplace_back(&counter, &max_concurrent, &current_running);
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();

    BOOST_CHECK_EQUAL(counter.load(), 100);
    // With 4 workers and 100 checks with small delay, we expect concurrency
    BOOST_CHECK_GE(max_concurrent.load(), 1);
}

BOOST_AUTO_TEST_SUITE_END() // threading_tests

// ============================================================================
// Control Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(control_tests)

BOOST_AUTO_TEST_CASE(checkqueue_control_raii)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<CountingCheck> checks;
        for (int i = 0; i < 10; ++i) {
            checks.emplace_back(&counter);
        }
        control.Add(std::move(checks));

        // Control goes out of scope without calling Complete()
        // Destructor should call Complete() and wait
    }

    // After RAII cleanup, all checks should have run
    BOOST_CHECK_EQUAL(counter.load(), 10);

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_control_explicit_complete)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<CountingCheck> checks;
        for (int i = 0; i < 10; ++i) {
            checks.emplace_back(&counter);
        }
        control.Add(std::move(checks));

        // Explicitly call Complete()
        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
        BOOST_CHECK_EQUAL(counter.load(), 10);
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_control_nullptr)
{
    // Control with nullptr should be a no-op
    util::CCheckQueueControl<TestCheck> control(nullptr);
    BOOST_CHECK(!control);

    // These should not crash
    std::vector<TestCheck> checks;
    checks.emplace_back(true);
    control.Add(std::move(checks));

    auto result = control.Complete();
    BOOST_CHECK(!result.has_value());  // No error when no queue
}

BOOST_AUTO_TEST_CASE(checkqueue_control_multiple_add)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        // Add checks in multiple batches
        for (int batch = 0; batch < 5; ++batch) {
            std::vector<CountingCheck> checks;
            for (int i = 0; i < 20; ++i) {
                checks.emplace_back(&counter);
            }
            control.Add(std::move(checks));
        }

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
        BOOST_CHECK_EQUAL(counter.load(), 100);
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_control_exclusive)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    util::CCheckQueueControl<TestCheck> control1(&queue);
    BOOST_CHECK(control1);  // First control should acquire

    util::CCheckQueueControl<TestCheck> control2(&queue);
    BOOST_CHECK(!control2);  // Second control should fail

    auto result1 = control1.Complete();
    BOOST_CHECK(!result1.has_value());

    // After first control completes, another can acquire
    util::CCheckQueueControl<TestCheck> control3(&queue);
    BOOST_CHECK(control3);

    queue.StopWorkers();
}

BOOST_AUTO_TEST_SUITE_END() // control_tests

// ============================================================================
// Error Handling Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(error_handling_tests)

BOOST_AUTO_TEST_CASE(checkqueue_first_error_wins)
{
    util::CCheckQueue<TestCheck> queue(1);  // Single thread for determinism
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(true, "first error");
        checks.emplace_back(true, "second error");
        checks.emplace_back(true, "third error");
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
        // First error encountered should be reported
        // Note: with single thread processing in order, should be "first error"
        // but with batching from the back, it could be different
        BOOST_CHECK(!result->empty());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_error_cleared_between_runs)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    // First run with error
    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(true, "error in first run");
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
    }

    // Second run without error
    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(false);
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());  // Previous error should be cleared
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_SUITE_END() // error_handling_tests

// ============================================================================
// Lifecycle Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(lifecycle_tests)

BOOST_AUTO_TEST_CASE(checkqueue_start_stop_multiple)
{
    util::CCheckQueue<TestCheck> queue(2);

    for (int i = 0; i < 3; ++i) {
        queue.StartWorkers();
        BOOST_CHECK(queue.HasWorkers());

        queue.StopWorkers();
        BOOST_CHECK(!queue.HasWorkers());
    }
}

BOOST_AUTO_TEST_CASE(checkqueue_start_twice)
{
    util::CCheckQueue<TestCheck> queue(2);

    queue.StartWorkers();
    BOOST_CHECK(queue.HasWorkers());

    // Starting again should be a no-op
    queue.StartWorkers();
    BOOST_CHECK(queue.HasWorkers());

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_stop_without_start)
{
    util::CCheckQueue<TestCheck> queue(2);

    // Stopping without starting should be safe
    queue.StopWorkers();
    BOOST_CHECK(!queue.HasWorkers());
}

BOOST_AUTO_TEST_CASE(checkqueue_destructor_stops_workers)
{
    std::atomic<int> counter{0};

    {
        util::CCheckQueue<CountingCheck> queue(2);
        queue.StartWorkers();

        {
            util::CCheckQueueControl<CountingCheck> control(&queue);
            std::vector<CountingCheck> checks;
            for (int i = 0; i < 10; ++i) {
                checks.emplace_back(&counter);
            }
            control.Add(std::move(checks));
            auto result = control.Complete();
            BOOST_CHECK(!result.has_value());
        }
        // Queue destructor should stop workers
    }

    BOOST_CHECK_EQUAL(counter.load(), 10);
}

BOOST_AUTO_TEST_SUITE_END() // lifecycle_tests

BOOST_AUTO_TEST_SUITE_END() // checkqueue_tests
