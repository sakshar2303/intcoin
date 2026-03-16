// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#define BOOST_TEST_MODULE INTcoin Qt Tests
#include <boost/test/unit_test.hpp>

#include <qt/intcoinaddressvalidator.h>
#include <qt/intcoinamount.h>
#include <qt/paymentserver.h>
#include <qt/unitdisplaytype.h>

#include <QApplication>
#include <QString>

// Use gui namespace for amount/unit types
using gui::INTcoinAmount;
using gui::UnitDisplayType;

// Boost.Test helper for QString output
namespace boost { namespace test_tools { namespace tt_detail {
inline std::ostream& operator<<(std::ostream& os, const QString& str) {
    return os << str.toStdString();
}
}}} // namespace boost::test_tools::tt_detail

// Global fixture to initialize Qt
struct QtTestFixture
{
    QtTestFixture()
    {
        static int argc = 1;
        static char* argv[] = {const_cast<char*>("test_qt"), nullptr};
        if (!QApplication::instance()) {
            app = new QApplication(argc, argv);
        }
    }

    ~QtTestFixture()
    {
        // Don't delete app - it's shared across tests
    }

    QApplication* app{nullptr};
};

BOOST_GLOBAL_FIXTURE(QtTestFixture);

// ============================================================================
// Address Validator Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(address_validator_tests)

BOOST_AUTO_TEST_CASE(empty_input)
{
    INTcoinAddressValidator validator;
    QString input;
    int pos = 0;

    BOOST_CHECK_EQUAL(validator.validate(input, pos), QValidator::Intermediate);
}

BOOST_AUTO_TEST_CASE(partial_mainnet_prefix)
{
    INTcoinAddressValidator validator;
    int pos = 0;

    QString input1 = "i";
    BOOST_CHECK_EQUAL(validator.validate(input1, pos), QValidator::Intermediate);

    QString input2 = "int";
    BOOST_CHECK_EQUAL(validator.validate(input2, pos), QValidator::Intermediate);

    QString input3 = "int1";
    BOOST_CHECK_EQUAL(validator.validate(input3, pos), QValidator::Intermediate);

    QString input4 = "int1q";
    BOOST_CHECK_EQUAL(validator.validate(input4, pos), QValidator::Intermediate);
}

BOOST_AUTO_TEST_CASE(partial_testnet_prefix)
{
    INTcoinAddressValidator validator;
    int pos = 0;

    QString input1 = "t";
    BOOST_CHECK_EQUAL(validator.validate(input1, pos), QValidator::Intermediate);

    QString input2 = "tint";
    BOOST_CHECK_EQUAL(validator.validate(input2, pos), QValidator::Intermediate);

    QString input3 = "tint1";
    BOOST_CHECK_EQUAL(validator.validate(input3, pos), QValidator::Intermediate);

    QString input4 = "tint1q";
    BOOST_CHECK_EQUAL(validator.validate(input4, pos), QValidator::Intermediate);
}

BOOST_AUTO_TEST_CASE(invalid_prefix)
{
    INTcoinAddressValidator validator;
    int pos = 0;

    QString input1 = "btc1q";
    BOOST_CHECK_EQUAL(validator.validate(input1, pos), QValidator::Invalid);

    QString input2 = "xyz";
    BOOST_CHECK_EQUAL(validator.validate(input2, pos), QValidator::Invalid);
}

BOOST_AUTO_TEST_CASE(invalid_bech32_characters)
{
    INTcoinAddressValidator validator;
    int pos = 0;

    // 'b', '1' (except in prefix), 'i', 'o' are not valid Bech32 characters
    QString input = "int1qb";
    BOOST_CHECK_EQUAL(validator.validate(input, pos), QValidator::Invalid);
}

BOOST_AUTO_TEST_CASE(uppercase_converted_to_lowercase)
{
    INTcoinAddressValidator validator;
    int pos = 0;

    QString input = "INT1Q";
    validator.validate(input, pos);

    BOOST_CHECK_EQUAL(input, "int1q");
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Amount Validator Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_validator_tests)

BOOST_AUTO_TEST_CASE(empty_input)
{
    INTcoinAmountValidator validator;
    QString input;
    int pos = 0;

    BOOST_CHECK_EQUAL(validator.validate(input, pos), QValidator::Intermediate);
}

BOOST_AUTO_TEST_CASE(valid_amounts)
{
    INTcoinAmountValidator validator;
    int pos = 0;

    QString input1 = "0";
    BOOST_CHECK_EQUAL(validator.validate(input1, pos), QValidator::Acceptable);

    QString input2 = "1";
    BOOST_CHECK_EQUAL(validator.validate(input2, pos), QValidator::Acceptable);

    QString input3 = "100";
    BOOST_CHECK_EQUAL(validator.validate(input3, pos), QValidator::Acceptable);

    QString input4 = "1.5";
    BOOST_CHECK_EQUAL(validator.validate(input4, pos), QValidator::Acceptable);

    QString input5 = "0.0001";
    BOOST_CHECK_EQUAL(validator.validate(input5, pos), QValidator::Acceptable);
}

BOOST_AUTO_TEST_CASE(too_many_decimals)
{
    INTcoinAmountValidator validator;
    int pos = 0;

    // Only 4 decimal places allowed (COIN = 10000)
    QString input = "1.00001";
    BOOST_CHECK_EQUAL(validator.validate(input, pos), QValidator::Invalid);
}

BOOST_AUTO_TEST_CASE(negative_amount)
{
    INTcoinAmountValidator validator;
    int pos = 0;

    QString input = "-1";
    BOOST_CHECK_EQUAL(validator.validate(input, pos), QValidator::Invalid);
}

BOOST_AUTO_TEST_CASE(exceeds_max_money)
{
    INTcoinAmountValidator validator;
    int pos = 0;

    // MAX_MONEY is 221 trillion INT
    QString input = "999999999999999";
    BOOST_CHECK_EQUAL(validator.validate(input, pos), QValidator::Invalid);
}

BOOST_AUTO_TEST_CASE(fixup_removes_trailing_zeros)
{
    INTcoinAmountValidator validator;

    QString input = "1.0000";
    validator.fixup(input);
    BOOST_CHECK_EQUAL(input.toStdString(), "1");

    QString input2 = "1.5000";
    validator.fixup(input2);
    BOOST_CHECK_EQUAL(input2.toStdString(), "1.5");
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Amount Formatting Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_formatting_tests)

BOOST_AUTO_TEST_CASE(format_int)
{
    // 1 INT = 10000 base units
    QString result = INTcoinAmount::Format(10000, UnitDisplayType::INT);
    BOOST_CHECK(result.contains("1"));
}

BOOST_AUTO_TEST_CASE(format_with_unit)
{
    QString result = INTcoinAmount::FormatWithUnit(10000, UnitDisplayType::INT);
    BOOST_CHECK(result.contains("INT"));
}

BOOST_AUTO_TEST_CASE(parse_amount)
{
    auto amount = INTcoinAmount::Parse("1.0", UnitDisplayType::INT);
    BOOST_CHECK(amount.has_value());
    BOOST_CHECK_EQUAL(*amount, 10000);
}

BOOST_AUTO_TEST_CASE(parse_amount_with_decimals)
{
    auto amount = INTcoinAmount::Parse("0.5", UnitDisplayType::INT);
    BOOST_CHECK(amount.has_value());
    BOOST_CHECK_EQUAL(*amount, 5000);
}

BOOST_AUTO_TEST_CASE(parse_invalid_amount)
{
    auto amount = INTcoinAmount::Parse("invalid", UnitDisplayType::INT);
    BOOST_CHECK(!amount.has_value());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Payment Server Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(payment_server_tests)

BOOST_AUTO_TEST_CASE(parse_basic_uri)
{
    PaymentRequestData request;
    bool result = PaymentServer::parseURI("intcoin:int1q0000000000000000000000000000000000000000", request);

    BOOST_CHECK(result);
    BOOST_CHECK(request.address.startsWith("int1q"));
}

BOOST_AUTO_TEST_CASE(parse_uri_with_amount)
{
    PaymentRequestData request;
    bool result = PaymentServer::parseURI(
        "intcoin:int1qtest?amount=1.5", request);

    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(request.amount, 15000);  // 1.5 INT * 10000
}

BOOST_AUTO_TEST_CASE(parse_uri_with_label)
{
    PaymentRequestData request;
    bool result = PaymentServer::parseURI(
        "intcoin:int1qtest?label=Test%20Payment", request);

    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(request.label.toStdString(), "Test Payment");
}

BOOST_AUTO_TEST_CASE(parse_uri_with_message)
{
    PaymentRequestData request;
    bool result = PaymentServer::parseURI(
        "intcoin:int1qtest?message=For%20services", request);

    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(request.message.toStdString(), "For services");
}

BOOST_AUTO_TEST_CASE(parse_uri_with_all_params)
{
    PaymentRequestData request;
    bool result = PaymentServer::parseURI(
        "intcoin:int1qtest?amount=10&label=Shop&message=Order%20123", request);

    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(request.address.toStdString(), "int1qtest");
    BOOST_CHECK_EQUAL(request.amount, 100000);  // 10 INT
    BOOST_CHECK_EQUAL(request.label.toStdString(), "Shop");
    BOOST_CHECK_EQUAL(request.message.toStdString(), "Order 123");
}

BOOST_AUTO_TEST_CASE(parse_invalid_scheme)
{
    PaymentRequestData request;
    bool result = PaymentServer::parseURI("bitcoin:bc1qtest", request);

    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(create_uri_basic)
{
    QString uri = PaymentServer::createURI("int1qtest");
    BOOST_CHECK_EQUAL(uri.toStdString(), "intcoin:int1qtest");
}

BOOST_AUTO_TEST_CASE(create_uri_with_params)
{
    QString uri = PaymentServer::createURI("int1qtest", 50000, "Label", "Message");

    BOOST_CHECK(uri.startsWith("intcoin:int1qtest?"));
    BOOST_CHECK(uri.contains("amount=5"));
    BOOST_CHECK(uri.contains("label=Label"));
    BOOST_CHECK(uri.contains("message=Message"));
}

BOOST_AUTO_TEST_SUITE_END()
