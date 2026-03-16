// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_TRANSACTION_IDENTIFIER_H
#define INTCOIN_PRIMITIVES_TRANSACTION_IDENTIFIER_H

#include <primitives/uint256.h>

#include <compare>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

/**
 * Type-safe transaction identifier template.
 *
 * This prevents accidentally mixing up txid and wtxid by making them
 * distinct types at compile time. The template parameter indicates
 * whether this identifier includes witness data in its hash.
 *
 * @tparam has_witness If true, this is a Wtxid (includes witness).
 *                     If false, this is a Txid (excludes witness).
 */
template <bool has_witness>
class transaction_identifier {
    uint256 m_wrapped;

    // Private constructor - use FromUint256 externally
    explicit transaction_identifier(const uint256& wrapped) : m_wrapped{wrapped} {}

    constexpr int Compare(const transaction_identifier<has_witness>& other) const {
        return m_wrapped.Compare(other.m_wrapped);
    }

    // Prevent comparison between Txid and Wtxid
    template <bool other_witness>
    constexpr int Compare(const transaction_identifier<other_witness>&) const {
        static_assert(has_witness == other_witness,
                      "Cannot compare Txid with Wtxid directly");
        return 0;
    }

public:
    transaction_identifier() : m_wrapped{} {}

    /** Comparison operators - only allow comparing same types. */
    template <bool other_witness>
    bool operator==(const transaction_identifier<other_witness>& other) const {
        if constexpr (has_witness == other_witness) {
            return Compare(other) == 0;
        } else {
            static_assert(has_witness == other_witness,
                          "Cannot compare Txid with Wtxid");
            return false;
        }
    }

    template <bool other_witness>
    std::strong_ordering operator<=>(const transaction_identifier<other_witness>& other) const {
        if constexpr (has_witness == other_witness) {
            return Compare(other) <=> 0;
        } else {
            static_assert(has_witness == other_witness,
                          "Cannot compare Txid with Wtxid");
            return std::strong_ordering::equal;
        }
    }

    /** Get the underlying uint256. */
    const uint256& ToUint256() const { return m_wrapped; }

    /** Construct from a uint256. */
    static transaction_identifier FromUint256(const uint256& id) { return transaction_identifier{id}; }

    /** Check if this is a null identifier. */
    constexpr bool IsNull() const { return m_wrapped.IsNull(); }

    /** Set to null. */
    constexpr void SetNull() { m_wrapped.SetNull(); }

    /**
     * Parse from hex string.
     * @param hex 64-character hex string
     * @return Parsed identifier, or nullopt if invalid
     */
    static std::optional<transaction_identifier> FromHex(std::string_view hex) {
        if (hex.size() != 64) return std::nullopt;
        try {
            uint256 u{std::string(hex)};
            return FromUint256(u);
        } catch (...) {
            return std::nullopt;
        }
    }

    /** Get hex representation. */
    std::string GetHex() const { return m_wrapped.GetHex(); }

    /** Get string representation (same as GetHex). */
    std::string ToString() const { return m_wrapped.ToString(); }

    /** Size in bytes. */
    static constexpr auto size() { return uint256::size(); }

    /** Raw data access. */
    constexpr const uint8_t* data() const { return m_wrapped.data(); }
    constexpr const uint8_t* begin() const { return m_wrapped.begin(); }
    constexpr const uint8_t* end() const { return m_wrapped.end(); }

    /** Serialization. */
    template <typename Stream>
    void Serialize(Stream& s) const { m_wrapped.Serialize(s); }

    template <typename Stream>
    void Unserialize(Stream& s) { m_wrapped.Unserialize(s); }
};

/**
 * Txid commits to all transaction fields EXCEPT the witness.
 * This is the standard transaction identifier used in most contexts.
 */
using Txid = transaction_identifier<false>;

/**
 * Wtxid commits to all transaction fields INCLUDING the witness.
 * Used for witness-aware transaction tracking.
 *
 * Note: INTcoin currently doesn't use segregated witness, but this
 * type is provided for future compatibility and API consistency.
 */
using Wtxid = transaction_identifier<true>;

/**
 * Concept for either Txid or Wtxid.
 */
template <typename T>
concept TxidOrWtxid = std::is_same_v<T, Txid> || std::is_same_v<T, Wtxid>;

/**
 * Generic transaction identifier that can hold either a Txid or Wtxid.
 *
 * Useful when you need to handle both types uniformly, such as in
 * relay logic where the identifier type may vary.
 */
class GenTxid : public std::variant<Txid, Wtxid> {
public:
    using variant::variant;

    /** Check if this holds a Wtxid. */
    bool IsWtxid() const { return std::holds_alternative<Wtxid>(*this); }

    /** Check if this holds a Txid. */
    bool IsTxid() const { return std::holds_alternative<Txid>(*this); }

    /** Get the underlying uint256 regardless of type. */
    const uint256& ToUint256() const {
        return std::visit([](const auto& id) -> const uint256& {
            return id.ToUint256();
        }, *this);
    }

    /** Get hex representation. */
    std::string GetHex() const {
        return ToUint256().GetHex();
    }

    /** Check if null. */
    bool IsNull() const {
        return std::visit([](const auto& id) { return id.IsNull(); }, *this);
    }

    /** Comparison - compares type first, then value. */
    friend auto operator<=>(const GenTxid& a, const GenTxid& b) {
        // Wtxid sorts after Txid, then by hash value
        auto a_tuple = std::tuple<bool, const uint256&>(a.IsWtxid(), a.ToUint256());
        auto b_tuple = std::tuple<bool, const uint256&>(b.IsWtxid(), b.ToUint256());
        return a_tuple <=> b_tuple;
    }

    friend bool operator==(const GenTxid& a, const GenTxid& b) {
        return a.IsWtxid() == b.IsWtxid() && a.ToUint256() == b.ToUint256();
    }
};

// Hash support for use in unordered containers
namespace std {
    template <bool has_witness>
    struct hash<transaction_identifier<has_witness>> {
        size_t operator()(const transaction_identifier<has_witness>& id) const {
            return std::hash<uint256>{}(id.ToUint256());
        }
    };

    template <>
    struct hash<GenTxid> {
        size_t operator()(const GenTxid& id) const {
            // Include type in hash
            size_t h = std::hash<uint256>{}(id.ToUint256());
            return id.IsWtxid() ? ~h : h;
        }
    };
}

#endif // INTCOIN_PRIMITIVES_TRANSACTION_IDENTIFIER_H
