// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_REQUEST_H
#define INTCOIN_RPC_REQUEST_H

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace rpc {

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

/**
 * JSON-RPC error codes.
 */
enum class RPCErrorCode : int {
    // Standard JSON-RPC errors
    PARSE_ERROR = -32700,
    INVALID_REQUEST = -32600,
    METHOD_NOT_FOUND = -32601,
    INVALID_PARAMS = -32602,
    INTERNAL_ERROR = -32603,

    // Application errors (-32000 to -32099)
    MISC_ERROR = -1,
    TYPE_ERROR = -3,
    INVALID_ADDRESS_OR_KEY = -5,
    OUT_OF_MEMORY = -7,
    INVALID_PARAMETER = -8,
    DATABASE_ERROR = -20,
    DESERIALIZATION_ERROR = -22,
    VERIFY_ERROR = -25,
    VERIFY_REJECTED = -26,
    VERIFY_ALREADY_IN_CHAIN = -27,
    IN_WARMUP = -28,

    // P2P client errors
    CLIENT_NOT_CONNECTED = -9,
    CLIENT_IN_INITIAL_DOWNLOAD = -10,
    CLIENT_NODE_ALREADY_ADDED = -23,
    CLIENT_NODE_NOT_ADDED = -24,
    CLIENT_NODE_NOT_CONNECTED = -29,
    CLIENT_INVALID_IP_OR_SUBNET = -30,
    CLIENT_P2P_DISABLED = -31,

    // Wallet errors
    WALLET_ERROR = -4,
    WALLET_INSUFFICIENT_FUNDS = -6,
    WALLET_INVALID_LABEL_NAME = -11,
    WALLET_KEYPOOL_RAN_OUT = -12,
    WALLET_UNLOCK_NEEDED = -13,
    WALLET_PASSPHRASE_INCORRECT = -14,
    WALLET_WRONG_ENC_STATE = -15,
    WALLET_ENCRYPTION_FAILED = -16,
    WALLET_ALREADY_UNLOCKED = -17,
    WALLET_NOT_FOUND = -18,
    WALLET_NOT_SPECIFIED = -19,
};

/**
 * JSON-RPC request.
 */
struct JSONRPCRequest {
    std::string method;
    JSONValue params;
    JSONValue id;  // string, int, or null
    std::string strMethod;  // Original method string

    // Authentication
    std::string authUser;
    bool fHelp{false};

    JSONRPCRequest() = default;

    /**
     * Parse JSON-RPC request from string.
     */
    static std::optional<JSONRPCRequest> parse(const std::string& str);

    /**
     * Get parameter by index.
     */
    const JSONValue& getParam(size_t index) const;

    /**
     * Get parameter by name (for named parameters).
     */
    const JSONValue& getParam(const std::string& name) const;

    /**
     * Get number of parameters.
     */
    size_t paramCount() const;
};

/**
 * JSON-RPC response.
 */
struct JSONRPCResponse {
    JSONValue result;
    JSONValue error;
    JSONValue id;

    JSONRPCResponse() = default;

    /**
     * Create success response.
     */
    static JSONRPCResponse success(JSONValue result, JSONValue id);

    /**
     * Create error response.
     */
    static JSONRPCResponse makeError(RPCErrorCode code, const std::string& message, JSONValue id);

    /**
     * Serialize to JSON string.
     */
    std::string write() const;
};

/**
 * JSON-RPC error exception.
 */
class JSONRPCError : public std::exception {
public:
    JSONRPCError(RPCErrorCode code, const std::string& message)
        : m_code{code}, m_message{message} {}

    RPCErrorCode code() const { return m_code; }
    const char* what() const noexcept override { return m_message.c_str(); }

private:
    RPCErrorCode m_code;
    std::string m_message;
};

} // namespace rpc

#endif // INTCOIN_RPC_REQUEST_H
