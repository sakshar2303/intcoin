// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/request.h>

#include <cctype>
#include <iomanip>
#include <sstream>

namespace rpc {

JSONValue JSONValue::s_null;

const JSONValue& JSONValue::null()
{
    return s_null;
}

// ============================================================================
// JSONValue implementation
// ============================================================================

const JSONValue& JSONValue::operator[](const std::string& key) const
{
    if (!isObject()) {
        return s_null;
    }

    for (const auto& [k, v] : getObject()) {
        if (k == key) {
            return v;
        }
    }

    return s_null;
}

JSONValue& JSONValue::operator[](const std::string& key)
{
    if (!isObject()) {
        m_value = JSONObject{};
    }

    auto& obj = getObject();
    for (auto& [k, v] : obj) {
        if (k == key) {
            return v;
        }
    }

    obj.emplace_back(key, JSONValue{});
    return obj.back().second;
}

bool JSONValue::hasKey(const std::string& key) const
{
    if (!isObject()) {
        return false;
    }

    for (const auto& [k, v] : getObject()) {
        if (k == key) {
            return true;
        }
    }

    return false;
}

const JSONValue& JSONValue::operator[](size_t index) const
{
    if (!isArray() || index >= getArray().size()) {
        return s_null;
    }
    return getArray()[index];
}

JSONValue& JSONValue::operator[](size_t index)
{
    if (!isArray()) {
        m_value = JSONArray{};
    }

    auto& arr = getArray();
    while (arr.size() <= index) {
        arr.emplace_back();
    }

    return arr[index];
}

size_t JSONValue::size() const
{
    if (isArray()) {
        return getArray().size();
    }
    if (isObject()) {
        return getObject().size();
    }
    return 0;
}

void JSONValue::push_back(JSONValue value)
{
    if (!isArray()) {
        m_value = JSONArray{};
    }
    getArray().push_back(std::move(value));
}

std::string JSONValue::writeValue(bool pretty, int indent) const
{
    std::ostringstream ss;
    std::string indentStr(indent * 2, ' ');
    std::string nextIndent((indent + 1) * 2, ' ');

    if (isNull()) {
        ss << "null";
    } else if (isBool()) {
        ss << (getBool() ? "true" : "false");
    } else if (isInt()) {
        ss << getInt();
    } else if (isDouble()) {
        ss << std::fixed << getDouble();
    } else if (isString()) {
        ss << '"';
        for (char c : getString()) {
            switch (c) {
                case '"': ss << "\\\""; break;
                case '\\': ss << "\\\\"; break;
                case '\b': ss << "\\b"; break;
                case '\f': ss << "\\f"; break;
                case '\n': ss << "\\n"; break;
                case '\r': ss << "\\r"; break;
                case '\t': ss << "\\t"; break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20) {
                        ss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                           << static_cast<int>(c);
                    } else {
                        ss << c;
                    }
            }
        }
        ss << '"';
    } else if (isArray()) {
        const auto& arr = getArray();
        if (arr.empty()) {
            ss << "[]";
        } else {
            ss << "[";
            if (pretty) ss << "\n";
            for (size_t i = 0; i < arr.size(); ++i) {
                if (pretty) ss << nextIndent;
                ss << arr[i].writeValue(pretty, indent + 1);
                if (i + 1 < arr.size()) ss << ",";
                if (pretty) ss << "\n";
            }
            if (pretty) ss << indentStr;
            ss << "]";
        }
    } else if (isObject()) {
        const auto& obj = getObject();
        if (obj.empty()) {
            ss << "{}";
        } else {
            ss << "{";
            if (pretty) ss << "\n";
            for (size_t i = 0; i < obj.size(); ++i) {
                if (pretty) ss << nextIndent;
                ss << '"' << obj[i].first << '"' << ":";
                if (pretty) ss << " ";
                ss << obj[i].second.writeValue(pretty, indent + 1);
                if (i + 1 < obj.size()) ss << ",";
                if (pretty) ss << "\n";
            }
            if (pretty) ss << indentStr;
            ss << "}";
        }
    }

    return ss.str();
}

std::string JSONValue::write(bool pretty) const
{
    return writeValue(pretty, 0);
}

// Simple JSON parser
class JSONParser {
public:
    explicit JSONParser(const std::string& str) : m_str{str}, m_pos{0} {}

    std::optional<JSONValue> parse()
    {
        skipWhitespace();
        auto value = parseValue();
        skipWhitespace();
        if (m_pos != m_str.size()) {
            return std::nullopt;  // Extra data after value
        }
        return value;
    }

private:
    void skipWhitespace()
    {
        while (m_pos < m_str.size() && std::isspace(m_str[m_pos])) {
            ++m_pos;
        }
    }

    char peek() const
    {
        return m_pos < m_str.size() ? m_str[m_pos] : '\0';
    }

    char get()
    {
        return m_pos < m_str.size() ? m_str[m_pos++] : '\0';
    }

    bool match(const std::string& expected)
    {
        if (m_str.compare(m_pos, expected.size(), expected) == 0) {
            m_pos += expected.size();
            return true;
        }
        return false;
    }

    std::optional<JSONValue> parseValue()
    {
        skipWhitespace();

        char c = peek();

        if (c == 'n') {
            if (match("null")) return JSONValue{nullptr};
            return std::nullopt;
        }
        if (c == 't') {
            if (match("true")) return JSONValue{true};
            return std::nullopt;
        }
        if (c == 'f') {
            if (match("false")) return JSONValue{false};
            return std::nullopt;
        }
        if (c == '"') {
            return parseString();
        }
        if (c == '[') {
            return parseArray();
        }
        if (c == '{') {
            return parseObject();
        }
        if (c == '-' || std::isdigit(c)) {
            return parseNumber();
        }

        return std::nullopt;
    }

    std::optional<JSONValue> parseString()
    {
        if (get() != '"') return std::nullopt;

        std::string result;
        while (true) {
            char c = get();
            if (c == '\0') return std::nullopt;  // Unterminated string
            if (c == '"') break;
            if (c == '\\') {
                c = get();
                switch (c) {
                    case '"': result += '"'; break;
                    case '\\': result += '\\'; break;
                    case '/': result += '/'; break;
                    case 'b': result += '\b'; break;
                    case 'f': result += '\f'; break;
                    case 'n': result += '\n'; break;
                    case 'r': result += '\r'; break;
                    case 't': result += '\t'; break;
                    case 'u': {
                        // Parse 4 hex digits
                        std::string hex;
                        for (int i = 0; i < 4; ++i) {
                            c = get();
                            if (!std::isxdigit(c)) return std::nullopt;
                            hex += c;
                        }
                        // Simple: just use the low byte for ASCII
                        int code = std::stoi(hex, nullptr, 16);
                        if (code < 128) {
                            result += static_cast<char>(code);
                        }
                        break;
                    }
                    default:
                        return std::nullopt;
                }
            } else {
                result += c;
            }
        }

        return JSONValue{std::move(result)};
    }

    std::optional<JSONValue> parseNumber()
    {
        size_t start = m_pos;
        bool isDouble = false;

        if (peek() == '-') get();

        if (peek() == '0') {
            get();
        } else if (std::isdigit(peek())) {
            while (std::isdigit(peek())) get();
        } else {
            return std::nullopt;
        }

        if (peek() == '.') {
            isDouble = true;
            get();
            if (!std::isdigit(peek())) return std::nullopt;
            while (std::isdigit(peek())) get();
        }

        if (peek() == 'e' || peek() == 'E') {
            isDouble = true;
            get();
            if (peek() == '+' || peek() == '-') get();
            if (!std::isdigit(peek())) return std::nullopt;
            while (std::isdigit(peek())) get();
        }

        std::string numStr = m_str.substr(start, m_pos - start);

        try {
            if (isDouble) {
                return JSONValue{std::stod(numStr)};
            } else {
                return JSONValue{static_cast<int64_t>(std::stoll(numStr))};
            }
        } catch (...) {
            return std::nullopt;
        }
    }

    std::optional<JSONValue> parseArray()
    {
        if (get() != '[') return std::nullopt;

        JSONArray arr;
        skipWhitespace();

        if (peek() == ']') {
            get();
            return JSONValue{std::move(arr)};
        }

        while (true) {
            auto value = parseValue();
            if (!value) return std::nullopt;
            arr.push_back(std::move(*value));

            skipWhitespace();
            char c = get();
            if (c == ']') break;
            if (c != ',') return std::nullopt;
            skipWhitespace();
        }

        return JSONValue{std::move(arr)};
    }

    std::optional<JSONValue> parseObject()
    {
        if (get() != '{') return std::nullopt;

        JSONObject obj;
        skipWhitespace();

        if (peek() == '}') {
            get();
            return JSONValue{std::move(obj)};
        }

        while (true) {
            skipWhitespace();
            auto keyVal = parseString();
            if (!keyVal || !keyVal->isString()) return std::nullopt;

            skipWhitespace();
            if (get() != ':') return std::nullopt;

            auto value = parseValue();
            if (!value) return std::nullopt;

            obj.emplace_back(keyVal->getString(), std::move(*value));

            skipWhitespace();
            char c = get();
            if (c == '}') break;
            if (c != ',') return std::nullopt;
        }

        return JSONValue{std::move(obj)};
    }

    const std::string& m_str;
    size_t m_pos;
};

std::optional<JSONValue> JSONValue::parse(const std::string& str)
{
    JSONParser parser(str);
    return parser.parse();
}

// ============================================================================
// JSONRPCRequest implementation
// ============================================================================

std::optional<JSONRPCRequest> JSONRPCRequest::parse(const std::string& str)
{
    auto json = JSONValue::parse(str);
    if (!json || !json->isObject()) {
        return std::nullopt;
    }

    JSONRPCRequest req;

    // Get method
    if (!json->hasKey("method") || !(*json)["method"].isString()) {
        return std::nullopt;
    }
    req.method = (*json)["method"].getString();
    req.strMethod = req.method;

    // Get params (optional)
    if (json->hasKey("params")) {
        req.params = (*json)["params"];
    } else {
        req.params = JSONArray{};
    }

    // Get id (optional, can be string, int, or null)
    if (json->hasKey("id")) {
        req.id = (*json)["id"];
    }

    return req;
}

const JSONValue& JSONRPCRequest::getParam(size_t index) const
{
    if (params.isArray() && index < params.size()) {
        return params[index];
    }
    return JSONValue::null();
}

const JSONValue& JSONRPCRequest::getParam(const std::string& name) const
{
    if (params.isObject()) {
        return params[name];
    }
    return JSONValue::null();
}

size_t JSONRPCRequest::paramCount() const
{
    if (params.isArray()) {
        return params.size();
    }
    if (params.isObject()) {
        return params.size();
    }
    return 0;
}

// ============================================================================
// JSONRPCResponse implementation
// ============================================================================

JSONRPCResponse JSONRPCResponse::success(JSONValue result, JSONValue id)
{
    JSONRPCResponse resp;
    resp.result = std::move(result);
    resp.error = nullptr;
    resp.id = std::move(id);
    return resp;
}

JSONRPCResponse JSONRPCResponse::makeError(RPCErrorCode code, const std::string& message, JSONValue id)
{
    JSONRPCResponse resp;
    resp.result = nullptr;

    JSONObject err;
    err.emplace_back("code", JSONValue{static_cast<int64_t>(code)});
    err.emplace_back("message", JSONValue{message});
    resp.error = std::move(err);

    resp.id = std::move(id);
    return resp;
}

std::string JSONRPCResponse::write() const
{
    JSONObject obj;
    obj.emplace_back("result", result);
    obj.emplace_back("error", error);
    obj.emplace_back("id", id);

    return JSONValue{std::move(obj)}.write();
}

} // namespace rpc
