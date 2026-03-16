// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_SERIALIZE_H
#define INTCOIN_UTIL_SERIALIZE_H

#include <array>
#include <cstdint>
#include <cstring>
#include <ios>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

/**
 * Serialization framework for INTcoin data structures.
 *
 * Supports:
 * - Primitive types (integers, bool)
 * - Containers (vector, array, map, optional)
 * - Custom types via SERIALIZE_METHODS macro
 * - CompactSize encoding for variable-length integers
 */

// Serialization version flags
static constexpr int SERIALIZE_TRANSACTION_NO_WITNESS = 0x40000000;

// Compact size encoding limits
static constexpr uint64_t MAX_SIZE = 0x02000000;  // 32MB

/**
 * Compact size encoding.
 *
 * Values < 253        : 1 byte
 * Values <= 0xFFFF    : 3 bytes (0xFD + 2 bytes)
 * Values <= 0xFFFFFFFF: 5 bytes (0xFE + 4 bytes)
 * Values > 0xFFFFFFFF : 9 bytes (0xFF + 8 bytes)
 */
class CompactSize {
public:
    uint64_t n;

    explicit CompactSize(uint64_t nIn = 0) : n(nIn) {}

    template<typename Stream>
    void Serialize(Stream& s) const {
        if (n < 253) {
            uint8_t v = static_cast<uint8_t>(n);
            s.write(reinterpret_cast<const char*>(&v), 1);
        } else if (n <= 0xFFFF) {
            uint8_t marker = 253;
            uint16_t v = static_cast<uint16_t>(n);
            s.write(reinterpret_cast<const char*>(&marker), 1);
            s.write(reinterpret_cast<const char*>(&v), 2);
        } else if (n <= 0xFFFFFFFF) {
            uint8_t marker = 254;
            uint32_t v = static_cast<uint32_t>(n);
            s.write(reinterpret_cast<const char*>(&marker), 1);
            s.write(reinterpret_cast<const char*>(&v), 4);
        } else {
            uint8_t marker = 255;
            s.write(reinterpret_cast<const char*>(&marker), 1);
            s.write(reinterpret_cast<const char*>(&n), 8);
        }
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        uint8_t marker;
        s.read(reinterpret_cast<char*>(&marker), 1);

        if (marker < 253) {
            n = marker;
        } else if (marker == 253) {
            uint16_t v;
            s.read(reinterpret_cast<char*>(&v), 2);
            n = v;
        } else if (marker == 254) {
            uint32_t v;
            s.read(reinterpret_cast<char*>(&v), 4);
            n = v;
        } else {
            s.read(reinterpret_cast<char*>(&n), 8);
        }
    }
};

/**
 * Variable-length integer with limited size.
 */
template<typename I>
class LimitedCompactSize {
    I& n;
    I max_size;

public:
    LimitedCompactSize(I& nIn, I maxIn = std::numeric_limits<I>::max())
        : n(nIn), max_size(maxIn) {}

    template<typename Stream>
    void Unserialize(Stream& s) {
        CompactSize cs;
        cs.Unserialize(s);
        if (cs.n > max_size) {
            throw std::ios_base::failure("size too large");
        }
        n = static_cast<I>(cs.n);
    }
};

// Serialization helpers

template<typename Stream, typename T>
void Serialize(Stream& s, const T& a) {
    a.Serialize(s);
}

template<typename Stream, typename T>
void Unserialize(Stream& s, T& a) {
    a.Unserialize(s);
}

// Primitive type serialization

#define SERIALIZE_PRIMITIVE(TYPE) \
    template<typename Stream> \
    void Serialize(Stream& s, TYPE a) { \
        s.write(reinterpret_cast<const char*>(&a), sizeof(a)); \
    } \
    template<typename Stream> \
    void Unserialize(Stream& s, TYPE& a) { \
        s.read(reinterpret_cast<char*>(&a), sizeof(a)); \
    }

SERIALIZE_PRIMITIVE(int8_t)
SERIALIZE_PRIMITIVE(uint8_t)
SERIALIZE_PRIMITIVE(int16_t)
SERIALIZE_PRIMITIVE(uint16_t)
SERIALIZE_PRIMITIVE(int32_t)
SERIALIZE_PRIMITIVE(uint32_t)
SERIALIZE_PRIMITIVE(int64_t)
SERIALIZE_PRIMITIVE(uint64_t)

#undef SERIALIZE_PRIMITIVE

// Bool serialization (as single byte)
template<typename Stream>
void Serialize(Stream& s, bool a) {
    uint8_t v = a ? 1 : 0;
    s.write(reinterpret_cast<const char*>(&v), 1);
}

template<typename Stream>
void Unserialize(Stream& s, bool& a) {
    uint8_t v;
    s.read(reinterpret_cast<char*>(&v), 1);
    a = (v != 0);
}

// Vector serialization
template<typename Stream, typename T, typename A>
void Serialize(Stream& s, const std::vector<T, A>& v) {
    CompactSize(v.size()).Serialize(s);
    for (const auto& item : v) {
        Serialize(s, item);
    }
}

template<typename Stream, typename T, typename A>
void Unserialize(Stream& s, std::vector<T, A>& v) {
    CompactSize size;
    size.Unserialize(s);
    if (size.n > MAX_SIZE) {
        throw std::ios_base::failure("vector size too large");
    }
    v.resize(static_cast<size_t>(size.n));
    for (auto& item : v) {
        Unserialize(s, item);
    }
}

// Specialization for vector<uint8_t> (raw bytes)
template<typename Stream>
void Serialize(Stream& s, const std::vector<uint8_t>& v) {
    CompactSize(v.size()).Serialize(s);
    if (!v.empty()) {
        s.write(reinterpret_cast<const char*>(v.data()), v.size());
    }
}

template<typename Stream>
void Unserialize(Stream& s, std::vector<uint8_t>& v) {
    CompactSize size;
    size.Unserialize(s);
    if (size.n > MAX_SIZE) {
        throw std::ios_base::failure("vector size too large");
    }
    v.resize(static_cast<size_t>(size.n));
    if (!v.empty()) {
        s.read(reinterpret_cast<char*>(v.data()), v.size());
    }
}

// Array serialization
template<typename Stream, typename T, size_t N>
void Serialize(Stream& s, const std::array<T, N>& a) {
    for (const auto& item : a) {
        Serialize(s, item);
    }
}

template<typename Stream, typename T, size_t N>
void Unserialize(Stream& s, std::array<T, N>& a) {
    for (auto& item : a) {
        Unserialize(s, item);
    }
}

// Specialization for array<uint8_t, N>
template<typename Stream, size_t N>
void Serialize(Stream& s, const std::array<uint8_t, N>& a) {
    s.write(reinterpret_cast<const char*>(a.data()), N);
}

template<typename Stream, size_t N>
void Unserialize(Stream& s, std::array<uint8_t, N>& a) {
    s.read(reinterpret_cast<char*>(a.data()), N);
}

// Specialization for array<char, N> (command strings, etc.)
template<typename Stream, size_t N>
void Serialize(Stream& s, const std::array<char, N>& a) {
    s.write(a.data(), N);
}

template<typename Stream, size_t N>
void Unserialize(Stream& s, std::array<char, N>& a) {
    s.read(a.data(), N);
}

// String serialization
template<typename Stream>
void Serialize(Stream& s, const std::string& str) {
    CompactSize(str.size()).Serialize(s);
    if (!str.empty()) {
        s.write(str.data(), str.size());
    }
}

template<typename Stream>
void Unserialize(Stream& s, std::string& str) {
    CompactSize size;
    size.Unserialize(s);
    if (size.n > MAX_SIZE) {
        throw std::ios_base::failure("string size too large");
    }
    str.resize(static_cast<size_t>(size.n));
    if (!str.empty()) {
        s.read(str.data(), str.size());
    }
}

// Optional serialization
template<typename Stream, typename T>
void Serialize(Stream& s, const std::optional<T>& opt) {
    bool has_value = opt.has_value();
    Serialize(s, has_value);
    if (has_value) {
        Serialize(s, *opt);
    }
}

template<typename Stream, typename T>
void Unserialize(Stream& s, std::optional<T>& opt) {
    bool has_value;
    Unserialize(s, has_value);
    if (has_value) {
        T value;
        Unserialize(s, value);
        opt = std::move(value);
    } else {
        opt = std::nullopt;
    }
}

// Map serialization
template<typename Stream, typename K, typename V>
void Serialize(Stream& s, const std::map<K, V>& m) {
    CompactSize(m.size()).Serialize(s);
    for (const auto& [key, value] : m) {
        Serialize(s, key);
        Serialize(s, value);
    }
}

template<typename Stream, typename K, typename V>
void Unserialize(Stream& s, std::map<K, V>& m) {
    CompactSize size;
    size.Unserialize(s);
    if (size.n > MAX_SIZE) {
        throw std::ios_base::failure("map size too large");
    }
    m.clear();
    for (uint64_t i = 0; i < size.n; i++) {
        K key;
        V value;
        Unserialize(s, key);
        Unserialize(s, value);
        m.emplace(std::move(key), std::move(value));
    }
}

/**
 * Macro for implementing Serialize and Unserialize methods.
 *
 * Usage:
 *   class MyClass {
 *       int value;
 *       std::string name;
 *
 *       SERIALIZE_METHODS(MyClass, obj) {
 *           READWRITE(obj.value, obj.name);
 *       }
 *   };
 */
#define SERIALIZE_METHODS(cls, obj) \
    template<typename Stream> \
    void Serialize(Stream& s) const { \
        SerializationOp(*this, s, SerializeAction{}); \
    } \
    template<typename Stream> \
    void Unserialize(Stream& s) { \
        SerializationOp(*this, s, UnserializeAction{}); \
    } \
    template<typename This, typename Stream, typename Operation> \
    static void SerializationOp(This& obj, Stream& s, Operation)

struct SerializeAction {
    template<typename Stream, typename T>
    static void SerReadOne(Stream& s, const T& obj) {}

    template<typename Stream, typename T>
    static void SerWriteOne(Stream& s, const T& obj) {
        ::Serialize(s, obj);
    }

    template<typename Stream, typename... Args>
    static void SerRead(Stream& s, Args&&... args) {
        (SerReadOne(s, args), ...);
    }

    template<typename Stream, typename... Args>
    static void SerWrite(Stream& s, Args&&... args) {
        (SerWriteOne(s, args), ...);
    }
};

struct UnserializeAction {
    template<typename Stream, typename T>
    static void SerReadOne(Stream& s, T& obj) {
        ::Unserialize(s, obj);
    }

    template<typename Stream, typename T>
    static void SerWriteOne(Stream& s, const T& obj) {}

    template<typename Stream, typename... Args>
    static void SerRead(Stream& s, Args&&... args) {
        (SerReadOne(s, args), ...);
    }

    template<typename Stream, typename... Args>
    static void SerWrite(Stream& s, Args&&... args) {
        (SerWriteOne(s, args), ...);
    }
};

#define READWRITE(...) \
    (Operation::SerRead(s, __VA_ARGS__), Operation::SerWrite(s, __VA_ARGS__))

/**
 * Vector stream for serialization to/from memory.
 */
class VectorWriter {
    std::vector<uint8_t>& m_data;
    size_t m_pos;

public:
    explicit VectorWriter(std::vector<uint8_t>& data, size_t pos = 0)
        : m_data(data), m_pos(pos) {}

    void write(const char* data, size_t len) {
        if (m_pos + len > m_data.size()) {
            m_data.resize(m_pos + len);
        }
        std::memcpy(m_data.data() + m_pos, data, len);
        m_pos += len;
    }

    size_t size() const { return m_pos; }
};

class VectorReader {
    std::span<const uint8_t> m_data;
    size_t m_pos;

public:
    explicit VectorReader(std::span<const uint8_t> data, size_t pos = 0)
        : m_data(data), m_pos(pos) {}

    void read(char* dst, size_t len) {
        if (m_pos + len > m_data.size()) {
            throw std::ios_base::failure("read past end");
        }
        std::memcpy(dst, m_data.data() + m_pos, len);
        m_pos += len;
    }

    size_t size() const { return m_data.size() - m_pos; }
    bool empty() const { return m_pos >= m_data.size(); }
};

/**
 * Compute serialized size of an object.
 */
class SizeComputer {
    size_t m_size = 0;

public:
    void write(const char*, size_t len) { m_size += len; }
    size_t size() const { return m_size; }
};

template<typename T>
size_t GetSerializeSize(const T& obj) {
    SizeComputer sc;
    Serialize(sc, obj);
    return sc.size();
}

/**
 * Double-ended stream for serialization to/from memory.
 * Supports both reading and writing.
 */
class DataStream {
    std::vector<uint8_t> m_data;
    size_t m_read_pos{0};

public:
    DataStream() = default;

    explicit DataStream(std::vector<uint8_t> data)
        : m_data(std::move(data)) {}

    explicit DataStream(std::span<const uint8_t> data)
        : m_data(data.begin(), data.end()) {}

    // Write interface
    void write(const char* src, size_t len) {
        m_data.insert(m_data.end(), src, src + len);
    }

    // Read interface
    void read(char* dst, size_t len) {
        if (m_read_pos + len > m_data.size()) {
            throw std::ios_base::failure("read past end");
        }
        std::memcpy(dst, m_data.data() + m_read_pos, len);
        m_read_pos += len;
    }

    // Serialization helpers
    template<typename T>
    DataStream& operator<<(const T& obj) {
        ::Serialize(*this, obj);
        return *this;
    }

    template<typename T>
    DataStream& operator>>(T& obj) {
        ::Unserialize(*this, obj);
        return *this;
    }

    // Data access
    const uint8_t* data() const { return m_data.data(); }
    uint8_t* data() { return m_data.data(); }
    size_t size() const { return m_data.size(); }
    bool empty() const { return m_data.empty(); }

    // Iterator access
    auto begin() { return m_data.begin(); }
    auto end() { return m_data.end(); }
    auto begin() const { return m_data.begin(); }
    auto end() const { return m_data.end(); }

    // Clear/reset
    void clear() {
        m_data.clear();
        m_read_pos = 0;
    }
};

#endif // INTCOIN_UTIL_SERIALIZE_H
