// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_UTIL_CHECKQUEUE_H
#define INTCOIN_UTIL_CHECKQUEUE_H

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace util {

/**
 * Queue for running background checks in parallel.
 *
 * CCheckQueue manages a pool of worker threads that execute validation checks.
 * Checks are added via Add() and the queue waits for all checks to complete
 * when Complete() is called. If any check fails, Complete() returns the error.
 *
 * Template parameter T should be a callable type that returns
 * std::optional<std::string>. A return of std::nullopt means success,
 * a string value indicates failure with the error message.
 *
 * Usage:
 *   CCheckQueue<MyCheck> queue(4);  // 4 worker threads
 *   queue.StartWorkers();
 *
 *   {
 *       CCheckQueueControl<MyCheck> control(queue);
 *       control.Add(checks);  // Add checks to run
 *       auto result = control.Complete();  // Wait for completion
 *       if (result) {
 *           // Handle error: *result contains error message
 *       }
 *   }
 *
 *   queue.StopWorkers();
 */
template <typename T>
class CCheckQueue {
private:
    //! Mutex protecting the queue state
    mutable std::mutex m_mutex;

    //! Condition variable for workers waiting for work
    std::condition_variable m_worker_cv;

    //! Condition variable for controller waiting for completion
    std::condition_variable m_control_cv;

    //! Queue of checks to process
    std::vector<T> m_checks;

    //! Number of checks currently being processed (not yet finished)
    size_t m_in_flight{0};

    //! Total number of checks that have been added
    size_t m_total_added{0};

    //! First error message encountered (if any)
    std::optional<std::string> m_error;

    //! Whether workers should stop
    std::atomic<bool> m_stop{false};

    //! Whether a control object is currently active
    bool m_control_active{false};

    //! Worker threads
    std::vector<std::thread> m_workers;

    //! Number of worker threads
    size_t m_worker_count;

    //! Batch size for check processing
    static constexpr size_t BATCH_SIZE = 128;

    void WorkerLoop() {
        while (!m_stop.load(std::memory_order_relaxed)) {
            std::vector<T> batch;

            {
                std::unique_lock<std::mutex> lock(m_mutex);

                // Wait for work or stop signal
                m_worker_cv.wait(lock, [this] {
                    return m_stop.load(std::memory_order_relaxed) || !m_checks.empty();
                });

                if (m_stop.load(std::memory_order_relaxed) && m_checks.empty()) {
                    return;
                }

                // Take up to BATCH_SIZE checks
                size_t count = std::min(m_checks.size(), BATCH_SIZE);
                if (count > 0) {
                    batch.reserve(count);
                    auto begin_it = m_checks.end() - static_cast<std::ptrdiff_t>(count);
                    batch.insert(batch.end(),
                                 std::make_move_iterator(begin_it),
                                 std::make_move_iterator(m_checks.end()));
                    m_checks.erase(begin_it, m_checks.end());
                    m_in_flight += count;
                }
            }

            // Process checks outside the lock
            for (auto& check : batch) {
                auto result = check();
                if (result) {
                    // Check failed
                    std::lock_guard<std::mutex> lock(m_mutex);
                    if (!m_error) {
                        m_error = std::move(result);
                    }
                }
            }

            // Mark batch as completed
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_in_flight -= batch.size();

                // Notify controller if all work is done
                if (m_in_flight == 0 && m_checks.empty()) {
                    m_control_cv.notify_all();
                }
            }
        }
    }

public:
    /**
     * Construct a check queue with specified number of worker threads.
     *
     * @param workerCount Number of worker threads (0 = use hardware concurrency)
     */
    explicit CCheckQueue(size_t workerCount = 0)
        : m_worker_count(workerCount > 0 ? workerCount : std::max(1u, std::thread::hardware_concurrency())) {}

    ~CCheckQueue() {
        StopWorkers();
    }

    // Non-copyable, non-movable
    CCheckQueue(const CCheckQueue&) = delete;
    CCheckQueue& operator=(const CCheckQueue&) = delete;
    CCheckQueue(CCheckQueue&&) = delete;
    CCheckQueue& operator=(CCheckQueue&&) = delete;

    /**
     * Start worker threads.
     */
    void StartWorkers() {
        if (!m_workers.empty()) {
            return;  // Already started
        }

        m_stop.store(false, std::memory_order_relaxed);
        m_workers.reserve(m_worker_count);
        for (size_t i = 0; i < m_worker_count; ++i) {
            m_workers.emplace_back([this] { WorkerLoop(); });
        }
    }

    /**
     * Stop worker threads.
     */
    void StopWorkers() {
        m_stop.store(true, std::memory_order_relaxed);
        m_worker_cv.notify_all();

        for (auto& worker : m_workers) {
            if (worker.joinable()) {
                worker.join();
            }
        }
        m_workers.clear();
    }

    /**
     * Get the number of worker threads.
     */
    [[nodiscard]] size_t WorkerCount() const {
        return m_worker_count;
    }

    /**
     * Add checks to the queue.
     *
     * @param checks Vector of checks to add
     */
    void Add(std::vector<T>&& checks) {
        if (checks.empty()) return;

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_total_added += checks.size();
            m_checks.insert(m_checks.end(),
                           std::make_move_iterator(checks.begin()),
                           std::make_move_iterator(checks.end()));
        }
        m_worker_cv.notify_all();
    }

    /**
     * Wait for all checks to complete and return any error.
     *
     * @return std::nullopt if all checks passed, error message if any failed
     */
    [[nodiscard]] std::optional<std::string> Complete() {
        std::unique_lock<std::mutex> lock(m_mutex);

        // Wait for all checks to complete
        m_control_cv.wait(lock, [this] {
            return m_in_flight == 0 && m_checks.empty();
        });

        // Retrieve and clear the error
        std::optional<std::string> error = std::move(m_error);
        m_error.reset();
        m_total_added = 0;
        m_control_active = false;

        return error;
    }

    /**
     * Check if a control object can be acquired.
     */
    [[nodiscard]] bool TryAcquireControl() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_control_active) {
            return false;
        }
        m_control_active = true;
        return true;
    }

    /**
     * Release control.
     */
    void ReleaseControl() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_control_active = false;
    }

    /**
     * Check if workers are running.
     */
    [[nodiscard]] bool HasWorkers() const {
        return !m_workers.empty();
    }
};

/**
 * RAII class for controlling a CCheckQueue.
 *
 * Ensures that Complete() is called when the control object goes out of scope.
 */
template <typename T>
class CCheckQueueControl {
private:
    CCheckQueue<T>* m_queue;
    bool m_completed{false};

public:
    /**
     * Construct a control object for the given queue.
     *
     * @param queue Pointer to the queue to control (can be nullptr for no-op)
     */
    explicit CCheckQueueControl(CCheckQueue<T>* queue) : m_queue(queue) {
        if (m_queue) {
            if (!m_queue->TryAcquireControl()) {
                m_queue = nullptr;  // Another control is active
            }
        }
    }

    ~CCheckQueueControl() {
        if (m_queue && !m_completed) {
            // Complete without checking result
            (void)m_queue->Complete();
            m_queue->ReleaseControl();
        }
    }

    // Non-copyable, non-movable
    CCheckQueueControl(const CCheckQueueControl&) = delete;
    CCheckQueueControl& operator=(const CCheckQueueControl&) = delete;
    CCheckQueueControl(CCheckQueueControl&&) = delete;
    CCheckQueueControl& operator=(CCheckQueueControl&&) = delete;

    /**
     * Check if the control is valid (has a queue).
     */
    [[nodiscard]] explicit operator bool() const {
        return m_queue != nullptr;
    }

    /**
     * Add checks to the queue.
     */
    void Add(std::vector<T>&& checks) {
        if (m_queue) {
            m_queue->Add(std::move(checks));
        }
    }

    /**
     * Wait for all checks to complete.
     *
     * @return std::nullopt if all passed or no queue, error message if any failed
     */
    [[nodiscard]] std::optional<std::string> Complete() {
        if (!m_queue) {
            return std::nullopt;
        }

        m_completed = true;
        auto result = m_queue->Complete();
        m_queue->ReleaseControl();
        m_queue = nullptr;
        return result;
    }
};

} // namespace util

#endif // INTCOIN_UTIL_CHECKQUEUE_H
