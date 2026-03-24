// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_UTIL_RESULT_H
#define INTCOIN_UTIL_RESULT_H

#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace util {

/**
 * Monostate type representing a successful void result.
 */
struct ResultSuccess {};

/**
 * Error type holding an error message string.
 */
struct ResultError {
    std::string message;

    explicit ResultError(std::string msg) : message(std::move(msg)) {}
    ResultError(const char* msg) : message(msg) {}
};

/**
 * Result type for error handling.
 *
 * Holds either a success value of type T or an error message.
 * For void results, use Result<void> which internally uses ResultSuccess.
 *
 * Compatible with std::optional API: has_value(), value(), value_or(),
 * operator*, operator->, and explicit bool conversion.
 *
 * Move-only for efficiency - cannot be copied.
 *
 * Example usage:
 *   Result<int> Compute() {
 *       if (error_condition) return ResultError("computation failed");
 *       return 42;
 *   }
 *
 *   auto result = Compute();
 *   if (result) {
 *       use(*result);
 *   } else {
 *       log(ErrorString(result));
 *   }
 */
template <typename T>
class Result {
private:
    using StorageType = std::conditional_t<std::is_void_v<T>, ResultSuccess, T>;
    std::variant<ResultError, StorageType> m_data;

public:
    // Default constructor - creates error state with empty message
    Result() : m_data(ResultError("")) {}

    // Construct from error
    Result(ResultError error) : m_data(std::move(error)) {}

    // Construct from value (disabled for void specialization via SFINAE)
    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    Result(U&& value) : m_data(std::forward<U>(value)) {}

    // Construct success for void results
    template <typename U = T, std::enable_if_t<std::is_void_v<U>, int> = 0>
    Result(ResultSuccess) : m_data(ResultSuccess{}) {}

    // Move constructor
    Result(Result&&) noexcept = default;

    // Move assignment
    Result& operator=(Result&&) noexcept = default;

    // Delete copy operations
    Result(const Result&) = delete;
    Result& operator=(const Result&) = delete;

    /**
     * Check if result contains a value (success).
     */
    [[nodiscard]] bool has_value() const noexcept {
        return std::holds_alternative<StorageType>(m_data);
    }

    /**
     * Explicit bool conversion - true if success, false if error.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return has_value();
    }

    /**
     * Get the contained value. Throws std::bad_variant_access if error.
     * Only available for non-void results.
     */
    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] U& value() & {
        return std::get<StorageType>(m_data);
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] const U& value() const& {
        return std::get<StorageType>(m_data);
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] U&& value() && {
        return std::get<StorageType>(std::move(m_data));
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] const U&& value() const&& {
        return std::get<StorageType>(std::move(m_data));
    }

    /**
     * Get value or default. Only available for non-void results.
     */
    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] U value_or(U&& default_value) const& {
        if (has_value()) {
            return std::get<StorageType>(m_data);
        }
        return std::forward<U>(default_value);
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] U value_or(U&& default_value) && {
        if (has_value()) {
            return std::get<StorageType>(std::move(m_data));
        }
        return std::forward<U>(default_value);
    }

    /**
     * Dereference operator - returns reference to value.
     * Undefined behavior if result is an error.
     * Only available for non-void results.
     */
    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] U& operator*() & noexcept {
        return *std::get_if<StorageType>(&m_data);
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] const U& operator*() const& noexcept {
        return *std::get_if<StorageType>(&m_data);
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] U&& operator*() && noexcept {
        return std::move(*std::get_if<StorageType>(&m_data));
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] const U&& operator*() const&& noexcept {
        return std::move(*std::get_if<StorageType>(&m_data));
    }

    /**
     * Arrow operator - returns pointer to value.
     * Undefined behavior if result is an error.
     * Only available for non-void results.
     */
    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] U* operator->() noexcept {
        return std::get_if<StorageType>(&m_data);
    }

    template <typename U = T, std::enable_if_t<!std::is_void_v<U>, int> = 0>
    [[nodiscard]] const U* operator->() const noexcept {
        return std::get_if<StorageType>(&m_data);
    }

    /**
     * Friend function to extract error string.
     * Returns empty string if result is success.
     */
    friend std::string ErrorString(const Result& result) {
        if (auto* err = std::get_if<ResultError>(&result.m_data)) {
            return err->message;
        }
        return {};
    }
};

/**
 * Helper function to create a successful void result.
 */
inline Result<void> Ok() {
    return Result<void>(ResultSuccess{});
}

/**
 * Helper function to create an error result.
 */
template <typename T = void>
inline Result<T> Error(std::string message) {
    return Result<T>(ResultError(std::move(message)));
}

template <typename T = void>
inline Result<T> Error(const char* message) {
    return Result<T>(ResultError(message));
}

} // namespace util

#endif // INTCOIN_UTIL_RESULT_H
