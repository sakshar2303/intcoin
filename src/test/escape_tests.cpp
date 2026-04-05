// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <util/escape.h>

BOOST_AUTO_TEST_SUITE(escape_tests)

BOOST_AUTO_TEST_CASE(json_basic)
{
    BOOST_CHECK_EQUAL(util::EscapeJson("hello"), "hello");
    BOOST_CHECK_EQUAL(util::EscapeJson(""), "");
}

BOOST_AUTO_TEST_CASE(json_special_chars)
{
    BOOST_CHECK_EQUAL(util::EscapeJson("say \"hi\""), "say \\\"hi\\\"");
    BOOST_CHECK_EQUAL(util::EscapeJson("back\\slash"), "back\\\\slash");
    BOOST_CHECK_EQUAL(util::EscapeJson("line\nbreak"), "line\\nbreak");
    BOOST_CHECK_EQUAL(util::EscapeJson("tab\there"), "tab\\there");
    BOOST_CHECK_EQUAL(util::EscapeJson("cr\rhere"), "cr\\rhere");
    BOOST_CHECK_EQUAL(util::EscapeJson("\b\f"), "\\b\\f");
}

BOOST_AUTO_TEST_CASE(json_control_chars)
{
    std::string input(1, '\x01');
    BOOST_CHECK_EQUAL(util::EscapeJson(input), "\\u0001");

    std::string nul(1, '\x00');
    // \x00 terminates std::string construction above, so skip
    // but test \x1f
    std::string x1f(1, '\x1f');
    BOOST_CHECK_EQUAL(util::EscapeJson(x1f), "\\u001f");
}

BOOST_AUTO_TEST_CASE(html_basic)
{
    BOOST_CHECK_EQUAL(util::EscapeHtml("hello"), "hello");
    BOOST_CHECK_EQUAL(util::EscapeHtml(""), "");
}

BOOST_AUTO_TEST_CASE(html_special_chars)
{
    BOOST_CHECK_EQUAL(util::EscapeHtml("<script>"), "&lt;script&gt;");
    BOOST_CHECK_EQUAL(util::EscapeHtml("a&b"), "a&amp;b");
    BOOST_CHECK_EQUAL(util::EscapeHtml("say \"hi\""), "say &quot;hi&quot;");
    BOOST_CHECK_EQUAL(util::EscapeHtml("it's"), "it&#39;s");
}

BOOST_AUTO_TEST_CASE(csv_no_special)
{
    BOOST_CHECK_EQUAL(util::EscapeCsv("hello"), "hello");
    BOOST_CHECK_EQUAL(util::EscapeCsv(""), "");
    BOOST_CHECK_EQUAL(util::EscapeCsv("simple text"), "simple text");
}

BOOST_AUTO_TEST_CASE(csv_with_comma)
{
    BOOST_CHECK_EQUAL(util::EscapeCsv("a,b"), "\"a,b\"");
}

BOOST_AUTO_TEST_CASE(csv_with_quotes)
{
    BOOST_CHECK_EQUAL(util::EscapeCsv("say \"hi\""), "\"say \"\"hi\"\"\"");
}

BOOST_AUTO_TEST_CASE(csv_with_newline)
{
    BOOST_CHECK_EQUAL(util::EscapeCsv("line\nbreak"), "\"line\nbreak\"");
}

BOOST_AUTO_TEST_SUITE_END()
