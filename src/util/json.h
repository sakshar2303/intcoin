// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_JSON_H
#define INTCOIN_UTIL_JSON_H

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace util {

/**
 * JSON value types.
 */
class JSONValue;

using JSONNull = std::monostate;
using JSONBool = bool;
using JSONInt = int64_t;
using JSONDouble = double;
using JSONString = std::string;
using JSONArray = std::vector<JSONValue>;
using JSONObject = std::vector<std::pair<std::string, JSONValue>>;

/**
 * JSON value - can hold any JSON type.
 *
 * A simple, self-contained JSON implementation for persistence and
 * configuration files. Used by net_types for banlist.json and other
 * network-related JSON files.
 */
class JSONValue {
public:
    using Variant = std::variant<JSONNull, JSONBool, JSONInt, JSONDouble, JSONString, JSONArray, JSONObject>;

    JSONValue() : m_value{JSONNull{}} {}
    JSONValue(std::nullptr_t) : m_value{JSONNull{}} {}
    JSONValue(bool v) : m_value{v} {}
    JSONValue(int v) : m_value{static_cast<JSONInt>(v)} {}
    JSONValue(int64_t v) : m_value{v} {}
    JSONValue(double v) : m_value{v} {}
    JSONValue(const char* v) : m_value{JSONString{v}} {}
    JSONValue(const std::string& v) : m_value{v} {}
    JSONValue(std::string&& v) : m_value{std::move(v)} {}
    JSONValue(const JSONArray& v) : m_value{v} {}
    JSONValue(JSONArray&& v) : m_value{std::move(v)} {}
    JSONValue(const JSONObject& v) : m_value{v} {}
    JSONValue(JSONObject&& v) : m_value{std::move(v)} {}

    bool isNull() const { return std::holds_alternative<JSONNull>(m_value); }
    bool isBool() const { return std::holds_alternative<JSONBool>(m_value); }
    bool isInt() const { return std::holds_alternative<JSONInt>(m_value); }
    bool isDouble() const { return std::holds_alternative<JSONDouble>(m_value); }
    bool isNumber() const { return isInt() || isDouble(); }
    bool isString() const { return std::holds_alternative<JSONString>(m_value); }
    bool isArray() const { return std::holds_alternative<JSONArray>(m_value); }
    bool isObject() const { return std::holds_alternative<JSONObject>(m_value); }

    bool getBool() const { return std::get<JSONBool>(m_value); }
    int64_t getInt() const { return std::get<JSONInt>(m_value); }
    double getDouble() const {
        if (isInt()) return static_cast<double>(getInt());
        return std::get<JSONDouble>(m_value);
    }
    const JSONString& getString() const { return std::get<JSONString>(m_value); }
    const JSONArray& getArray() const { return std::get<JSONArray>(m_value); }
    const JSONObject& getObject() const { return std::get<JSONObject>(m_value); }

    JSONArray& getArray() { return std::get<JSONArray>(m_value); }
    JSONObject& getObject() { return std::get<JSONObject>(m_value); }

    // Object access
    const JSONValue& operator[](const std::string& key) const;
    JSONValue& operator[](const std::string& key);
    bool hasKey(const std::string& key) const;

    // Array access
    const JSONValue& operator[](size_t index) const;
    JSONValue& operator[](size_t index);
    size_t size() const;

    // Array manipulation
    void push_back(JSONValue value);

    // Serialization
    std::string write(bool pretty = false) const;
    static std::optional<JSONValue> parse(const std::string& str);

    static const JSONValue& null();

private:
    std::string writeValue(bool pretty, int indent) const;

    Variant m_value;
    static JSONValue s_null;
};

} // namespace util

#endif // INTCOIN_UTIL_JSON_H
