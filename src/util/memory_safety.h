// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_MEMORY_SAFETY_H
#define INTCOIN_UTIL_MEMORY_SAFETY_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace memory_safety {

/**
 * Memory safety utilities for preventing buffer overflows, integer overflows,
 * and other memory-related vulnerabilities in C++ code.
 *
 * Key principles:
 * - All size calculations check for overflow BEFORE allocation
 * - All bounds checks happen BEFORE memory access
 * - Sensitive data is zeroed on deallocation
 * - No undefined behavior from signed integer overflow
 */

// ============================================================================
// Integer Overflow Protection
// ============================================================================

/**
 * Safe addition with overflow detection.
 *
 * @param a First operand
 * @param b Second operand
 * @param result Output parameter for result
 * @return true if addition succeeded without overflow
 */
template<typename T>
constexpr bool SafeAdd(T a, T b, T& result) {
    static_assert(std::is_integral_v<T>, "SafeAdd requires integral type");

    if constexpr (std::is_unsigned_v<T>) {
        // Unsigned overflow wraps - check if result would be less than either operand
        if (a > std::numeric_limits<T>::max() - b) {
            return false;
        }
        result = a + b;
        return true;
    } else {
        // Signed overflow is UB - must check before operation
        if (b > 0 && a > std::numeric_limits<T>::max() - b) {
            return false;
        }
        if (b < 0 && a < std::numeric_limits<T>::min() - b) {
            return false;
        }
        result = a + b;
        return true;
    }
}

/**
 * Safe multiplication with overflow detection.
 *
 * @param a First operand
 * @param b Second operand
 * @param result Output parameter for result
 * @return true if multiplication succeeded without overflow
 */
template<typename T>
constexpr bool SafeMultiply(T a, T b, T& result) {
    static_assert(std::is_integral_v<T>, "SafeMultiply requires integral type");

    if (a == 0 || b == 0) {
        result = 0;
        return true;
    }

    if constexpr (std::is_unsigned_v<T>) {
        if (a > std::numeric_limits<T>::max() / b) {
            return false;
        }
        result = a * b;
        return true;
    } else {
        // Signed multiplication overflow detection
        if (a > 0) {
            if (b > 0) {
                if (a > std::numeric_limits<T>::max() / b) return false;
            } else {
                if (b < std::numeric_limits<T>::min() / a) return false;
            }
        } else {
            if (b > 0) {
                if (a < std::numeric_limits<T>::min() / b) return false;
            } else {
                if (a != 0 && b < std::numeric_limits<T>::max() / a) return false;
            }
        }
        result = a * b;
        return true;
    }
}

/**
 * Safe cast between integral types with overflow detection.
 *
 * @param value Value to cast
 * @param result Output parameter for result
 * @return true if cast succeeded without truncation/overflow
 */
template<typename To, typename From>
constexpr bool SafeCast(From value, To& result) {
    static_assert(std::is_integral_v<From> && std::is_integral_v<To>,
                  "SafeCast requires integral types");

    // Handle all signedness combinations with constexpr if-else chain
    if constexpr (std::is_signed_v<From> && !std::is_signed_v<To>) {
        // Signed to unsigned: check for negative and upper bound
        if (value < 0) {
            return false;
        }
        // value is non-negative, safe to compare as unsigned
        auto unsigned_value = static_cast<std::make_unsigned_t<From>>(value);
        if (unsigned_value > std::numeric_limits<To>::max()) {
            return false;
        }
    } else if constexpr (!std::is_signed_v<From> && std::is_signed_v<To>) {
        // Unsigned to signed: check upper bound
        if (value > static_cast<From>(std::numeric_limits<To>::max())) {
            return false;
        }
    } else {
        // Same signedness: check bounds directly
        if (value < std::numeric_limits<To>::min() ||
            value > std::numeric_limits<To>::max()) {
            return false;
        }
    }

    result = static_cast<To>(value);
    return true;
}

// ============================================================================
// Bounds-Checked Memory Operations
// ============================================================================

/**
 * Bounds-checked memory copy.
 *
 * @param dest Destination buffer
 * @param dest_size Size of destination buffer
 * @param src Source buffer
 * @param count Bytes to copy
 * @return true if copy succeeded (count <= dest_size)
 */
inline bool SafeMemcpy(void* dest, size_t dest_size, const void* src, size_t count) {
    if (count > dest_size) {
        return false;
    }
    if (count == 0) {
        return true;
    }
    if (dest == nullptr || src == nullptr) {
        return false;
    }
    std::memcpy(dest, src, count);
    return true;
}

/**
 * Bounds-checked memory move (handles overlapping regions).
 *
 * @param dest Destination buffer
 * @param dest_size Size of destination buffer
 * @param src Source buffer
 * @param count Bytes to move
 * @return true if move succeeded
 */
inline bool SafeMemmove(void* dest, size_t dest_size, const void* src, size_t count) {
    if (count > dest_size) {
        return false;
    }
    if (count == 0) {
        return true;
    }
    if (dest == nullptr || src == nullptr) {
        return false;
    }
    std::memmove(dest, src, count);
    return true;
}

/**
 * Bounds-checked memory set.
 *
 * @param dest Destination buffer
 * @param dest_size Size of destination buffer
 * @param value Value to set
 * @param count Bytes to set
 * @return true if memset succeeded
 */
inline bool SafeMemset(void* dest, size_t dest_size, int value, size_t count) {
    if (count > dest_size) {
        return false;
    }
    if (count == 0) {
        return true;
    }
    if (dest == nullptr) {
        return false;
    }
    std::memset(dest, value, count);
    return true;
}

// ============================================================================
// Safe Vector Operations
// ============================================================================

/**
 * Bounds-checked vector element access.
 *
 * @param vec Vector to access
 * @param index Index to access
 * @param out Output parameter for element
 * @return true if index is valid
 */
template<typename T>
bool SafeVectorGet(const std::vector<T>& vec, size_t index, T& out) {
    if (index >= vec.size()) {
        return false;
    }
    out = vec[index];
    return true;
}

/**
 * Safe vector resize with overflow check.
 *
 * @param vec Vector to resize
 * @param new_size Requested new size
 * @param max_size Maximum allowed size
 * @return true if resize succeeded
 */
template<typename T>
bool SafeVectorResize(std::vector<T>& vec, size_t new_size, size_t max_size) {
    if (new_size > max_size) {
        return false;
    }

    // Check for allocation overflow
    size_t alloc_size;
    if (!SafeMultiply(new_size, sizeof(T), alloc_size)) {
        return false;
    }

    try {
        vec.resize(new_size);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

/**
 * Safe vector append with size limit.
 *
 * @param vec Vector to append to
 * @param data Data to append
 * @param count Elements to append
 * @param max_size Maximum total size
 * @return true if append succeeded
 */
template<typename T>
bool SafeVectorAppend(std::vector<T>& vec, const T* data, size_t count, size_t max_size) {
    if (data == nullptr && count > 0) {
        return false;
    }

    size_t new_size;
    if (!SafeAdd(vec.size(), count, new_size)) {
        return false;
    }

    if (new_size > max_size) {
        return false;
    }

    try {
        vec.insert(vec.end(), data, data + count);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

// ============================================================================
// Safe Deserialization Helpers
// ============================================================================

/**
 * Maximum sizes for deserialized data to prevent memory exhaustion.
 */
struct DeserializationLimits {
    static constexpr size_t MAX_SCRIPT_SIZE = 10000;
    static constexpr size_t MAX_PUBKEY_SIZE = 4096;      // Dilithium5: 2592
    static constexpr size_t MAX_SIGNATURE_SIZE = 8192;   // Dilithium5: 4627
    static constexpr size_t MAX_VECTOR_SIZE = 100000;
    static constexpr size_t MAX_STRING_SIZE = 1000000;
    static constexpr size_t MAX_TX_SIZE = 4000000;
    static constexpr size_t MAX_BLOCK_SIZE = 32000000;
};

/**
 * Validate deserialized size against limits.
 *
 * @param size Size to validate
 * @param max_size Maximum allowed size
 * @param what Description for error message
 * @throws std::runtime_error if size exceeds limit
 */
inline void ValidateSize(size_t size, size_t max_size, const char* what) {
    if (size > max_size) {
        throw std::runtime_error(
            std::string(what) + " size " + std::to_string(size) +
            " exceeds limit " + std::to_string(max_size));
    }
}

/**
 * Read size from stream with validation.
 *
 * @tparam Stream Stream type
 * @param s Stream to read from
 * @param max_size Maximum allowed size
 * @param what Description for error
 * @return Validated size
 */
template<typename Stream>
size_t ReadValidatedSize(Stream& s, size_t max_size, const char* what) {
    uint64_t size;
    s >> size;

    if (size > max_size) {
        throw std::runtime_error(
            std::string(what) + " size " + std::to_string(size) +
            " exceeds limit " + std::to_string(max_size));
    }

    return static_cast<size_t>(size);
}

// ============================================================================
// Secure Memory Handling
// ============================================================================

/**
 * Securely zero memory using volatile write.
 *
 * Prevents compiler from optimizing away the zeroing.
 */
inline void SecureZero(void* ptr, size_t len) {
    if (ptr == nullptr || len == 0) return;

    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    while (len--) {
        *p++ = 0;
    }

    // Memory barrier
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

/**
 * Allocator that securely zeros memory on deallocation.
 */
template<typename T>
struct SecureAllocator {
    using value_type = T;

    SecureAllocator() = default;

    template<typename U>
    SecureAllocator(const SecureAllocator<U>&) noexcept {}

    T* allocate(size_t n) {
        if (n > std::numeric_limits<size_t>::max() / sizeof(T)) {
            throw std::bad_alloc();
        }
        return static_cast<T*>(::operator new(n * sizeof(T)));
    }

    void deallocate(T* ptr, size_t n) noexcept {
        if (ptr) {
            SecureZero(ptr, n * sizeof(T));
            ::operator delete(ptr);
        }
    }

    template<typename U>
    bool operator==(const SecureAllocator<U>&) const noexcept { return true; }

    template<typename U>
    bool operator!=(const SecureAllocator<U>&) const noexcept { return false; }
};

/**
 * Secure vector that zeros memory on destruction.
 */
template<typename T>
using SecureVector = std::vector<T, SecureAllocator<T>>;

} // namespace memory_safety

#endif // INTCOIN_UTIL_MEMORY_SAFETY_H
