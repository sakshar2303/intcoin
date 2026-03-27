// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

// Qt GUI unit tests
// Note: BOOST_TEST_MODULE is defined in crypto_tests.cpp (the main test entry point)
// Note: These tests can run without a display by using QCoreApplication
// instead of QApplication for non-widget tests.

#include <qt/models/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/platformstyle.h>
#include <qt/models/transactiontablemodel.h>
#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>

#include <boost/test/unit_test.hpp>

#include <QCoreApplication>
#include <QString>

#include <mutex>

// Helper to convert QString to std::string for Boost.Test output
inline std::string qstr(const QString& s) { return s.toStdString(); }

// Thread-safe Qt application initialization
namespace {
    std::once_flag g_qtInitFlag;
    int g_argc = 1;
    char* g_argv[] = {const_cast<char*>("test"), nullptr};
    QCoreApplication* g_app = nullptr;

    void InitQtApp() {
        if (!QCoreApplication::instance()) {
            g_app = new QCoreApplication(g_argc, g_argv);
        }
    }
}

// Initialize Qt application for tests (without display)
struct QtTestFixture {
    QtTestFixture() {
        std::call_once(g_qtInitFlag, InitQtApp);
    }
    ~QtTestFixture() {
        // Don't delete - Qt manages lifetime (single app per process)
    }
};

BOOST_FIXTURE_TEST_SUITE(qt_tests, QtTestFixture)

// ============================================================================
// Unit Display Type Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(unit_display_tests)

BOOST_AUTO_TEST_CASE(unit_info_basic)
{
    using namespace gui;

    // INT unit
    const auto& intInfo = GetUnitInfo(UnitDisplayType::INT);
    BOOST_CHECK_EQUAL(intInfo.factor, 10000);
    BOOST_CHECK_EQUAL(intInfo.decimals, 4);
    BOOST_CHECK_EQUAL(std::string(intInfo.name), "INT");

    // mINT unit
    const auto& mIntInfo = GetUnitInfo(UnitDisplayType::mINT);
    BOOST_CHECK_EQUAL(mIntInfo.factor, 10);
    BOOST_CHECK_EQUAL(mIntInfo.decimals, 1);

    // Base units
    const auto& baseInfo = GetUnitInfo(UnitDisplayType::BaseUnits);
    BOOST_CHECK_EQUAL(baseInfo.factor, 1);
    BOOST_CHECK_EQUAL(baseInfo.decimals, 0);
}

BOOST_AUTO_TEST_CASE(unit_count)
{
    using namespace gui;

    BOOST_CHECK_EQUAL(GetUnitCount(), 4);

    // All units should be accessible
    for (int i = 0; i < GetUnitCount(); ++i) {
        UnitDisplayType unit = GetUnitByIndex(i);
        BOOST_CHECK(static_cast<int>(unit) == i);
    }
}

BOOST_AUTO_TEST_CASE(unit_names)
{
    using namespace gui;

    BOOST_CHECK(GetUnitName(UnitDisplayType::INT) == QString("INT"));
    BOOST_CHECK(GetUnitName(UnitDisplayType::mINT) == QString("mINT"));
    BOOST_CHECK(GetUnitName(UnitDisplayType::uINT) == QString("uINT"));
    BOOST_CHECK(GetUnitName(UnitDisplayType::BaseUnits) == QString("base"));
}

BOOST_AUTO_TEST_SUITE_END() // unit_display_tests

// ============================================================================
// INTcoin Amount Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_tests)

BOOST_AUTO_TEST_CASE(format_positive)
{
    using namespace gui;

    // 1 INT = 10000 base units
    QString formatted = INTcoinAmount::Format(10000, UnitDisplayType::INT, false);
    BOOST_CHECK(formatted.contains("1"));

    // 100 INT
    formatted = INTcoinAmount::Format(1000000, UnitDisplayType::INT, false);
    BOOST_CHECK(formatted.contains("100"));
}

BOOST_AUTO_TEST_CASE(format_negative)
{
    using namespace gui;

    QString formatted = INTcoinAmount::Format(-10000, UnitDisplayType::INT, false);
    BOOST_CHECK(formatted.startsWith("-"));
}

BOOST_AUTO_TEST_CASE(format_with_unit)
{
    using namespace gui;

    QString formatted = INTcoinAmount::FormatWithUnit(50000, UnitDisplayType::INT);
    BOOST_CHECK(formatted.contains("INT"));
    BOOST_CHECK(formatted.contains("5"));
}

BOOST_AUTO_TEST_CASE(parse_valid)
{
    using namespace gui;

    auto result = INTcoinAmount::Parse("1.0000", UnitDisplayType::INT);
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(*result, 10000);

    result = INTcoinAmount::Parse("100", UnitDisplayType::INT);
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(*result, 1000000);
}

BOOST_AUTO_TEST_CASE(parse_invalid)
{
    using namespace gui;

    auto result = INTcoinAmount::Parse("", UnitDisplayType::INT);
    BOOST_CHECK(!result.has_value());

    result = INTcoinAmount::Parse("abc", UnitDisplayType::INT);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(is_valid_amount)
{
    using namespace gui;

    BOOST_CHECK(INTcoinAmount::IsValidAmount("1.0000"));
    BOOST_CHECK(INTcoinAmount::IsValidAmount("100"));
    BOOST_CHECK(INTcoinAmount::IsValidAmount("0.0001"));
    BOOST_CHECK(!INTcoinAmount::IsValidAmount(""));
    BOOST_CHECK(!INTcoinAmount::IsValidAmount("xyz"));
}

BOOST_AUTO_TEST_CASE(conversion)
{
    using namespace gui;

    // Base units to display
    double display = INTcoinAmount::ConvertToDisplay(10000, UnitDisplayType::INT);
    BOOST_CHECK_CLOSE(display, 1.0, 0.001);

    display = INTcoinAmount::ConvertToDisplay(10000, UnitDisplayType::mINT);
    BOOST_CHECK_CLOSE(display, 1000.0, 0.001);

    // Display to base units
    CAmount base = INTcoinAmount::ConvertFromDisplay(1.0, UnitDisplayType::INT);
    BOOST_CHECK_EQUAL(base, 10000);

    base = INTcoinAmount::ConvertFromDisplay(1000.0, UnitDisplayType::mINT);
    BOOST_CHECK_EQUAL(base, 10000);
}

BOOST_AUTO_TEST_CASE(constants)
{
    BOOST_CHECK_EQUAL(gui::INTcoinAmount::Coin(), gui::COIN);
    BOOST_CHECK_EQUAL(gui::INTcoinAmount::MaxMoney(), gui::MAX_MONEY);
    BOOST_CHECK_EQUAL(gui::INTcoinAmount::Decimals(), 4);
}

BOOST_AUTO_TEST_SUITE_END() // amount_tests

// ============================================================================
// GUI Utility Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(guiutil_tests)

BOOST_AUTO_TEST_CASE(format_bytes)
{
    using namespace gui;

    BOOST_CHECK(FormatBytes(0) == QString("0 B"));
    BOOST_CHECK(FormatBytes(512) == QString("512 B"));
    BOOST_CHECK(FormatBytes(1024).contains("KB"));
    BOOST_CHECK(FormatBytes(1024 * 1024).contains("MB"));
    BOOST_CHECK(FormatBytes(1024ULL * 1024 * 1024).contains("GB"));
}

BOOST_AUTO_TEST_CASE(format_hash_rate)
{
    using namespace gui;

    BOOST_CHECK(FormatHashRate(100).contains("H/s"));
    BOOST_CHECK(FormatHashRate(1500).contains("KH/s"));
    BOOST_CHECK(FormatHashRate(2000000).contains("MH/s"));
}

BOOST_AUTO_TEST_CASE(format_duration)
{
    using namespace gui;

    BOOST_CHECK(FormatDurationStr(0) == QString("0s"));
    BOOST_CHECK(FormatDurationStr(59) == QString("59s"));
    BOOST_CHECK(FormatDurationStr(60).contains("m"));
    BOOST_CHECK(FormatDurationStr(3600).contains("h"));
    BOOST_CHECK(FormatDurationStr(86400).contains("d"));
}

BOOST_AUTO_TEST_CASE(truncate_middle)
{
    using namespace gui;

    QString shortStr = "abc";
    BOOST_CHECK(TruncateMiddle(shortStr, 10) == shortStr);

    QString longStr = "abcdefghijklmnop";
    QString truncated = TruncateMiddle(longStr, 10);
    BOOST_CHECK(truncated.contains("..."));
    BOOST_CHECK(truncated.length() <= 10);
}

BOOST_AUTO_TEST_CASE(format_address_display)
{
    using namespace gui;

    QString addr = "int1q123456789abcdefghijklmnopqrstuvwxyz";
    QString formatted = FormatAddressDisplay(addr, 8, 6);
    BOOST_CHECK(formatted.contains("..."));
    BOOST_CHECK(formatted.startsWith("int1q123"));
    BOOST_CHECK(formatted.endsWith("uvwxyz"));
}

BOOST_AUTO_TEST_CASE(validate_address)
{
    using namespace gui;

    // Valid mainnet address (needs at least 50 chars)
    BOOST_CHECK(IsValidAddress("int1q123456789abcdefghijklmnopqrstuvwxyzabcdefghijklm"));

    // Valid testnet address (needs at least 51 chars)
    BOOST_CHECK(IsValidAddress("tint1q123456789abcdefghijklmnopqrstuvwxyzabcdefghijklm"));

    // Invalid addresses
    BOOST_CHECK(!IsValidAddress(""));
    BOOST_CHECK(!IsValidAddress("abc"));
    BOOST_CHECK(!IsValidAddress("btc1q..."));  // Wrong prefix
    BOOST_CHECK(!IsValidAddress("int1q123"));  // Too short
}

BOOST_AUTO_TEST_CASE(parse_address_input)
{
    using namespace gui;

    // Plain address
    QString addr = "int1qabc123";
    BOOST_CHECK(ParseAddressInput(addr) == addr);

    // With whitespace
    BOOST_CHECK(ParseAddressInput("  int1qabc123  ") == QString("int1qabc123"));

    // URI format
    QString uri = "intcoin:int1qabc123?amount=1";
    QString parsed = ParseAddressInput(uri);
    BOOST_CHECK(parsed == QString("int1qabc123"));
}

BOOST_AUTO_TEST_CASE(path_operations)
{
    using namespace gui;

    QString path1 = "/home/user";
    QString path2 = "wallet";
    QString combined = CombinePaths(path1, path2);
    BOOST_CHECK(combined.contains("wallet"));
}

BOOST_AUTO_TEST_SUITE_END() // guiutil_tests

// ============================================================================
// Transaction Record Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(transaction_record_tests)

BOOST_AUTO_TEST_CASE(transaction_record_creation)
{
    using namespace gui;

    TransactionRecord recv;
    recv.type = "receive";
    recv.amount = 10000;
    recv.fee = 0;
    recv.confirmations = 10;
    recv.abandoned = false;

    BOOST_CHECK_EQUAL(qstr(recv.type), "receive");
    BOOST_CHECK_EQUAL(recv.amount, 10000);
    BOOST_CHECK_EQUAL(recv.fee, 0);
    BOOST_CHECK_EQUAL(recv.confirmations, 10);
    BOOST_CHECK(!recv.abandoned);
}

BOOST_AUTO_TEST_CASE(transaction_record_types)
{
    using namespace gui;

    // Receive transaction
    TransactionRecord recv;
    recv.type = "receive";
    BOOST_CHECK_EQUAL(qstr(recv.type), "receive");

    // Send transaction
    TransactionRecord sent;
    sent.type = "send";
    BOOST_CHECK_EQUAL(qstr(sent.type), "send");

    // Generated (mined) transaction
    TransactionRecord mined;
    mined.type = "generate";
    BOOST_CHECK_EQUAL(qstr(mined.type), "generate");

    // Immature coinbase
    TransactionRecord immature;
    immature.type = "immature";
    BOOST_CHECK_EQUAL(qstr(immature.type), "immature");
}

BOOST_AUTO_TEST_CASE(transaction_amounts)
{
    using namespace gui;

    // Received amount (positive)
    TransactionRecord recv;
    recv.type = "receive";
    recv.amount = 10000;
    recv.fee = 0;
    BOOST_CHECK_EQUAL(recv.amount, 10000);

    // Sent amount (negative)
    TransactionRecord sent;
    sent.type = "send";
    sent.amount = -10000;
    sent.fee = 100;
    BOOST_CHECK_EQUAL(sent.amount, -10000);
    BOOST_CHECK_EQUAL(sent.fee, 100);
}

BOOST_AUTO_TEST_CASE(transaction_status_icon)
{
    using namespace gui;

    TransactionRecord record;

    // Unconfirmed
    record.confirmations = 0;
    QString icon = record.getStatusIcon();
    BOOST_CHECK(!icon.isEmpty());

    // Partially confirmed
    record.confirmations = 3;
    icon = record.getStatusIcon();
    BOOST_CHECK(!icon.isEmpty());

    // Fully confirmed
    record.confirmations = 10;
    icon = record.getStatusIcon();
    BOOST_CHECK(!icon.isEmpty());
}

BOOST_AUTO_TEST_CASE(transaction_formatted_amount)
{
    using namespace gui;

    TransactionRecord recv;
    recv.amount = 10000;  // 1 INT
    QString formatted = recv.getFormattedAmount();
    BOOST_CHECK(!formatted.isEmpty());

    TransactionRecord sent;
    sent.amount = -50000;  // -5 INT
    formatted = sent.getFormattedAmount();
    BOOST_CHECK(formatted.contains("-") || formatted.contains("5"));
}

BOOST_AUTO_TEST_CASE(transaction_amount_color)
{
    using namespace gui;

    TransactionRecord recv;
    recv.type = "receive";
    recv.amount = 10000;
    QString color = recv.getAmountColor();
    BOOST_CHECK(!color.isEmpty());

    TransactionRecord sent;
    sent.type = "send";
    sent.amount = -10000;
    color = sent.getAmountColor();
    BOOST_CHECK(!color.isEmpty());
}

BOOST_AUTO_TEST_SUITE_END() // transaction_record_tests

// ============================================================================
// Address Table Model Tests
// Note: Model tests require INodeInterface, skipped in unit tests.
// Full integration tests are in qt_integration_tests.cpp.
// ============================================================================

BOOST_AUTO_TEST_SUITE(address_model_tests)

BOOST_AUTO_TEST_CASE(address_entry_type)
{
    using namespace gui;

    // Test AddressEntry struct
    AddressEntry receiving;
    receiving.address = "int1qtest123";
    receiving.label = "My Address";
    receiving.type = AddressEntry::Type::Receiving;

    BOOST_CHECK_EQUAL(qstr(receiving.address), "int1qtest123");
    BOOST_CHECK_EQUAL(qstr(receiving.label), "My Address");

    AddressEntry sending;
    sending.type = AddressEntry::Type::Sending;
    BOOST_CHECK(sending.type != receiving.type);
}

BOOST_AUTO_TEST_SUITE_END() // address_model_tests

// ============================================================================
// Transaction Table Model Tests
// Note: Model tests require INodeInterface, skipped in unit tests.
// Full integration tests are in qt_integration_tests.cpp.
// ============================================================================

BOOST_AUTO_TEST_SUITE(transaction_model_tests)

BOOST_AUTO_TEST_CASE(transaction_column_enum)
{
    using namespace gui;

    // Test column enum values
    BOOST_CHECK_EQUAL(static_cast<int>(TransactionColumn::Status), 0);
    BOOST_CHECK_EQUAL(static_cast<int>(TransactionColumn::Date), 1);
    BOOST_CHECK_EQUAL(static_cast<int>(TransactionColumn::Type), 2);
    BOOST_CHECK_EQUAL(static_cast<int>(TransactionColumn::Address), 3);
    BOOST_CHECK_EQUAL(static_cast<int>(TransactionColumn::Amount), 4);
}

BOOST_AUTO_TEST_SUITE_END() // transaction_model_tests

// ============================================================================
// Platform Style Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(platform_style_tests)

BOOST_AUTO_TEST_CASE(singleton_instance)
{
    using namespace gui;

    const PlatformStyle* style1 = PlatformStyle::Instance();
    const PlatformStyle* style2 = PlatformStyle::Instance();
    BOOST_CHECK(style1 == style2);
}

BOOST_AUTO_TEST_CASE(platform_name)
{
    using namespace gui;

    const PlatformStyle* style = PlatformStyle::Instance();
    QString platformName = style->GetPlatformName();
    BOOST_CHECK(!platformName.isEmpty());
}

BOOST_AUTO_TEST_CASE(platform_colors)
{
    using namespace gui;

    const PlatformStyle* style = PlatformStyle::Instance();

    QColor text = style->TextColor();
    BOOST_CHECK(text.isValid());

    QColor accent = style->AccentColor();
    BOOST_CHECK(accent.isValid());

    QColor success = style->SuccessColor();
    BOOST_CHECK(success.isValid());
    BOOST_CHECK(success.name() == QString(gui::colors::SUCCESS).toLower());

    QColor warning = style->WarningColor();
    BOOST_CHECK(warning.isValid());

    QColor error = style->ErrorColor();
    BOOST_CHECK(error.isValid());
}

BOOST_AUTO_TEST_CASE(dimensions)
{
    using namespace gui;

    const PlatformStyle* style = PlatformStyle::Instance();

    BOOST_CHECK(style->Margin() > 0);
    BOOST_CHECK(style->Padding() > 0);
    BOOST_CHECK(style->Spacing() > 0);
    BOOST_CHECK(style->ButtonHeight() > 0);
    BOOST_CHECK(style->InputHeight() > 0);
    BOOST_CHECK(style->ToolbarHeight() > 0);
}

BOOST_AUTO_TEST_CASE(stylesheet)
{
    using namespace gui;

    const PlatformStyle* style = PlatformStyle::Instance();
    QString stylesheet = style->GenerateStylesheet();
    BOOST_CHECK(!stylesheet.isEmpty());
    BOOST_CHECK(stylesheet.contains("QMainWindow"));
    BOOST_CHECK(stylesheet.contains("QPushButton"));
}

BOOST_AUTO_TEST_SUITE_END() // platform_style_tests

// ============================================================================
// GUI Constants Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(gui_constants_tests)

BOOST_AUTO_TEST_CASE(app_info)
{
    using namespace gui;

    BOOST_CHECK(strlen(APP_NAME) > 0);
    BOOST_CHECK(strlen(APP_VERSION()) > 0);
    BOOST_CHECK(strlen(ORG_NAME) > 0);
    BOOST_CHECK(strlen(ORG_DOMAIN) > 0);
}

BOOST_AUTO_TEST_CASE(window_dimensions)
{
    using namespace gui;

    BOOST_CHECK(DEFAULT_WINDOW_WIDTH > MIN_WINDOW_WIDTH);
    BOOST_CHECK(DEFAULT_WINDOW_HEIGHT > MIN_WINDOW_HEIGHT);
    BOOST_CHECK(MIN_WINDOW_WIDTH > 0);
    BOOST_CHECK(MIN_WINDOW_HEIGHT > 0);
}

BOOST_AUTO_TEST_CASE(intervals)
{
    using namespace gui;

    BOOST_CHECK(MODEL_UPDATE_DELAY_MS > 0);
    BOOST_CHECK(BALANCE_UPDATE_INTERVAL_MS > 0);
    BOOST_CHECK(PEER_UPDATE_INTERVAL_MS > 0);
    BOOST_CHECK(BLOCK_UPDATE_INTERVAL_MS > 0);
}

BOOST_AUTO_TEST_CASE(limits)
{
    using namespace gui;

    BOOST_CHECK(TRANSACTION_PAGE_SIZE > 0);
    BOOST_CHECK(MAX_RECENT_TRANSACTIONS > 0);
    BOOST_CHECK(MAX_ADDRESS_LABEL_LENGTH > 0);
}

BOOST_AUTO_TEST_CASE(confirmations)
{
    using namespace gui;

    BOOST_CHECK(RECOMMENDED_CONFIRMATIONS > MIN_CONFIRMATIONS_SECURE);
    BOOST_CHECK(MIN_CONFIRMATIONS_SECURE > 0);
}

BOOST_AUTO_TEST_CASE(colors_valid)
{
    using namespace gui;

    // Check that color strings are valid hex colors
    auto isValidHexColor = [](const char* color) {
        return color[0] == '#' && strlen(color) == 7;
    };

    BOOST_CHECK(isValidHexColor(colors::CYAN));
    BOOST_CHECK(isValidHexColor(colors::BLUE));
    BOOST_CHECK(isValidHexColor(colors::PURPLE));
    BOOST_CHECK(isValidHexColor(colors::SUCCESS));
    BOOST_CHECK(isValidHexColor(colors::WARNING));
    BOOST_CHECK(isValidHexColor(colors::COLOR_ERROR));
}

BOOST_AUTO_TEST_SUITE_END() // gui_constants_tests

BOOST_AUTO_TEST_SUITE_END() // qt_tests
