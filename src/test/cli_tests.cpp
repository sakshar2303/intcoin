// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <rpc/request.h>

#include <string>

namespace {

// Base64 encoding (copied from intcoin-cli.cpp for testing)
std::string Base64Encode(const std::string& input) {
    static const char* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    int val = 0;
    int valb = -6;

    for (unsigned char c : input) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            result.push_back(chars[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }

    if (valb > -6) {
        result.push_back(chars[((val << 8) >> (valb + 8)) & 0x3F]);
    }

    while (result.size() % 4) {
        result.push_back('=');
    }

    return result;
}

// HTTP body extraction (copied from intcoin-cli.cpp for testing)
std::string extractBody(const std::string& response) {
    size_t pos = response.find("\r\n\r\n");
    if (pos == std::string::npos) {
        pos = response.find("\n\n");
        if (pos == std::string::npos) {
            return response;
        }
        return response.substr(pos + 2);
    }
    return response.substr(pos + 4);
}

int extractStatusCode(const std::string& response) {
    size_t pos = response.find(' ');
    if (pos == std::string::npos) return 0;

    size_t end = response.find(' ', pos + 1);
    if (end == std::string::npos) return 0;

    // Safe subtraction: end > pos guaranteed since find starts at pos + 1
    // Need end > pos + 1 to have at least one digit
    if (end <= pos + 1) return 0;

    try {
        size_t start = pos + 1;
        size_t len = end - start;  // Safe: end > pos + 1 = start
        return std::stoi(response.substr(start, len));
    } catch (...) {
        return 0;
    }
}

} // namespace

BOOST_AUTO_TEST_SUITE(cli_tests)

BOOST_AUTO_TEST_CASE(base64_encode_empty)
{
    BOOST_CHECK_EQUAL(Base64Encode(""), "");
}

BOOST_AUTO_TEST_CASE(base64_encode_simple)
{
    BOOST_CHECK_EQUAL(Base64Encode("f"), "Zg==");
    BOOST_CHECK_EQUAL(Base64Encode("fo"), "Zm8=");
    BOOST_CHECK_EQUAL(Base64Encode("foo"), "Zm9v");
    BOOST_CHECK_EQUAL(Base64Encode("foob"), "Zm9vYg==");
    BOOST_CHECK_EQUAL(Base64Encode("fooba"), "Zm9vYmE=");
    BOOST_CHECK_EQUAL(Base64Encode("foobar"), "Zm9vYmFy");
}

BOOST_AUTO_TEST_CASE(base64_encode_auth)
{
    // Test user:password encoding
    std::string auth = "intcoinrpc:testpass123";
    BOOST_CHECK_EQUAL(Base64Encode(auth), "aW50Y29pbnJwYzp0ZXN0cGFzczEyMw==");
}

BOOST_AUTO_TEST_CASE(extract_body_crlf)
{
    std::string response = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n{\"result\":true}";
    BOOST_CHECK_EQUAL(extractBody(response), "{\"result\":true}");
}

BOOST_AUTO_TEST_CASE(extract_body_lf)
{
    std::string response = "HTTP/1.1 200 OK\nContent-Type: application/json\n\n{\"result\":true}";
    BOOST_CHECK_EQUAL(extractBody(response), "{\"result\":true}");
}

BOOST_AUTO_TEST_CASE(extract_body_no_headers)
{
    std::string response = "{\"result\":true}";
    BOOST_CHECK_EQUAL(extractBody(response), "{\"result\":true}");
}

BOOST_AUTO_TEST_CASE(extract_status_code_200)
{
    std::string response = "HTTP/1.1 200 OK\r\n";
    BOOST_CHECK_EQUAL(extractStatusCode(response), 200);
}

BOOST_AUTO_TEST_CASE(extract_status_code_401)
{
    std::string response = "HTTP/1.1 401 Unauthorized\r\n";
    BOOST_CHECK_EQUAL(extractStatusCode(response), 401);
}

BOOST_AUTO_TEST_CASE(extract_status_code_500)
{
    std::string response = "HTTP/1.1 500 Internal Server Error\r\n";
    BOOST_CHECK_EQUAL(extractStatusCode(response), 500);
}

BOOST_AUTO_TEST_CASE(extract_status_code_invalid)
{
    BOOST_CHECK_EQUAL(extractStatusCode("invalid"), 0);
    BOOST_CHECK_EQUAL(extractStatusCode(""), 0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// JSON-RPC Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(jsonrpc_client_tests)

BOOST_AUTO_TEST_CASE(build_simple_request)
{
    rpc::JSONObject request;
    request.push_back({"jsonrpc", rpc::JSONValue("1.0")});
    request.push_back({"id", rpc::JSONValue("test")});
    request.push_back({"method", rpc::JSONValue("getblockcount")});
    request.push_back({"params", rpc::JSONValue(rpc::JSONArray{})});

    std::string json = rpc::JSONValue(std::move(request)).write();

    BOOST_CHECK(json.find("\"jsonrpc\":\"1.0\"") != std::string::npos ||
                json.find("\"jsonrpc\": \"1.0\"") != std::string::npos);
    BOOST_CHECK(json.find("\"method\":\"getblockcount\"") != std::string::npos ||
                json.find("\"method\": \"getblockcount\"") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(build_request_with_params)
{
    rpc::JSONObject request;
    request.push_back({"jsonrpc", rpc::JSONValue("1.0")});
    request.push_back({"id", rpc::JSONValue("test")});
    request.push_back({"method", rpc::JSONValue("getblock")});

    rpc::JSONArray params;
    params.push_back(rpc::JSONValue("0000000000000000000123456789abcdef"));
    params.push_back(rpc::JSONValue(1));
    request.push_back({"params", rpc::JSONValue(std::move(params))});

    std::string json = rpc::JSONValue(std::move(request)).write();

    BOOST_CHECK(json.find("\"method\":\"getblock\"") != std::string::npos ||
                json.find("\"method\": \"getblock\"") != std::string::npos);
    BOOST_CHECK(json.find("0000000000000000000123456789abcdef") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(parse_success_response)
{
    std::string responseJson = R"({"result":12345,"error":null,"id":"test"})";
    auto parsed = rpc::JSONValue::parse(responseJson);

    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK(parsed->hasKey("result"));
    BOOST_CHECK_EQUAL(parsed->operator[]("result").getInt(), 12345);
    BOOST_CHECK(parsed->operator[]("error").isNull());
}

BOOST_AUTO_TEST_CASE(parse_error_response)
{
    std::string responseJson = R"({"result":null,"error":{"code":-32601,"message":"Method not found"},"id":"test"})";
    auto parsed = rpc::JSONValue::parse(responseJson);

    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK(parsed->operator[]("result").isNull());
    BOOST_CHECK(!parsed->operator[]("error").isNull());

    const auto& error = parsed->operator[]("error");
    BOOST_CHECK_EQUAL(error["code"].getInt(), -32601);
    BOOST_CHECK_EQUAL(error["message"].getString(), "Method not found");
}

BOOST_AUTO_TEST_SUITE_END()
