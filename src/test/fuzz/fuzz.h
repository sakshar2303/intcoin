// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_TEST_FUZZ_FUZZ_H
#define INTCOIN_TEST_FUZZ_FUZZ_H

#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <string>
#include <vector>

/**
 * Fuzz testing infrastructure for INTcoin.
 *
 * This module provides harnesses for fuzzing consensus-critical code:
 * - Signature verification
 * - Transaction parsing
 * - Block parsing
 * - Script execution
 * - P2P message parsing
 *
 * Compatible with libFuzzer, AFL, and honggfuzz.
 */

namespace fuzz {

/**
 * Fuzz data provider - consumes random bytes for structured fuzzing.
 *
 * Wraps raw fuzz input and provides methods to consume it as various types.
 */
class FuzzedDataProvider {
public:
    explicit FuzzedDataProvider(std::span<const uint8_t> data)
        : m_data(data), m_offset(0) {}

    /**
     * Consume a boolean.
     */
    bool ConsumeBool() {
        return ConsumeIntegral<uint8_t>() & 1;
    }

    /**
     * Consume an integral value.
     */
    template<typename T>
    T ConsumeIntegral() {
        static_assert(std::is_integral_v<T>, "T must be integral");

        if (m_offset + sizeof(T) > m_data.size()) {
            return T{0};
        }

        T value;
        std::memcpy(&value, m_data.data() + m_offset, sizeof(T));
        m_offset += sizeof(T);
        return value;
    }

    /**
     * Consume an integral value in a range.
     */
    template<typename T>
    T ConsumeIntegralInRange(T min, T max) {
        if (min > max) {
            return min;
        }

        T range = max - min;
        if (range == 0) {
            return min;
        }

        return min + (ConsumeIntegral<T>() % (range + 1));
    }

    /**
     * Consume bytes.
     *
     * @param num_bytes Number of bytes to consume
     * @return Vector of consumed bytes
     */
    std::vector<uint8_t> ConsumeBytes(size_t num_bytes) {
        size_t available = m_data.size() - m_offset;
        size_t to_consume = std::min(num_bytes, available);

        std::vector<uint8_t> result(m_data.data() + m_offset,
                                     m_data.data() + m_offset + to_consume);
        m_offset += to_consume;

        // Pad with zeros if needed
        result.resize(num_bytes, 0);
        return result;
    }

    /**
     * Consume remaining bytes.
     */
    std::vector<uint8_t> ConsumeRemainingBytes() {
        std::vector<uint8_t> result(m_data.data() + m_offset,
                                     m_data.data() + m_data.size());
        m_offset = m_data.size();
        return result;
    }

    /**
     * Consume a string.
     *
     * @param max_length Maximum string length
     */
    std::string ConsumeString(size_t max_length) {
        size_t length = ConsumeIntegralInRange<size_t>(0, max_length);
        auto bytes = ConsumeBytes(length);
        return std::string(bytes.begin(), bytes.end());
    }

    /**
     * Check if data remains.
     */
    bool HasRemaining() const {
        return m_offset < m_data.size();
    }

    /**
     * Get remaining byte count.
     */
    size_t RemainingBytes() const {
        return m_data.size() - m_offset;
    }

private:
    std::span<const uint8_t> m_data;
    size_t m_offset;
};

/**
 * Fuzz test registration.
 */
using FuzzTarget = std::function<void(FuzzedDataProvider&)>;

struct FuzzTargetEntry {
    std::string name;
    FuzzTarget target;
};

/**
 * Register a fuzz target.
 */
#define FUZZ_TARGET(name) \
    static void FuzzTarget_##name(fuzz::FuzzedDataProvider&); \
    static fuzz::FuzzTargetRegistrar FuzzTargetReg_##name(#name, FuzzTarget_##name); \
    static void FuzzTarget_##name(fuzz::FuzzedDataProvider& fdp)

/**
 * Helper class for fuzz target registration.
 */
class FuzzTargetRegistrar {
public:
    FuzzTargetRegistrar(const std::string& name, FuzzTarget target);
};

/**
 * Get all registered fuzz targets.
 */
const std::vector<FuzzTargetEntry>& GetFuzzTargets();

/**
 * Run a specific fuzz target.
 *
 * @param name Target name
 * @param data Input data
 * @return true if target exists and ran
 */
bool RunFuzzTarget(const std::string& name, std::span<const uint8_t> data);

/**
 * Initialize fuzz testing (call once at startup).
 */
void InitializeFuzzing();

/**
 * Shutdown fuzz testing.
 */
void ShutdownFuzzing();

} // namespace fuzz

#endif // INTCOIN_TEST_FUZZ_FUZZ_H
