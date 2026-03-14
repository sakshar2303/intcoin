// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <util/logging.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace logging;

// ============================================================================
// Test Sink - Captures log entries for verification
// ============================================================================

class TestSink : public ILogSink {
public:
    std::vector<LogEntry> entries;
    int flush_count = 0;

    void Write(const LogEntry& entry) override {
        entries.push_back(entry);
    }

    void Flush() override {
        flush_count++;
    }

    void Clear() {
        entries.clear();
        flush_count = 0;
    }
};

// ============================================================================
// Logging Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(logging_tests)

BOOST_AUTO_TEST_CASE(level_to_string) {
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::TRACE)), "TRACE");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::DEBUG)), "DEBUG");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::INFO)), "INFO");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::WARNING)), "WARN");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::ERROR)), "ERROR");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::CRITICAL)), "CRIT");
}

BOOST_AUTO_TEST_CASE(category_to_string) {
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::NET)), "NET");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::FORK)), "FORK");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::CONSENSUS)), "CONSENSUS");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::MINING)), "MINING");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::POW)), "POW");
}

BOOST_AUTO_TEST_CASE(format_log_message) {
    std::string msg1 = FormatLogMessage("Hello %s", "World");
    BOOST_CHECK_EQUAL(msg1, "Hello World");

    std::string msg2 = FormatLogMessage("Number: %d, Float: %.2f", 42, 3.14159);
    BOOST_CHECK_EQUAL(msg2, "Number: 42, Float: 3.14");

    std::string msg3 = FormatLogMessage("No args");
    BOOST_CHECK_EQUAL(msg3, "No args");
}

BOOST_AUTO_TEST_CASE(logger_initialization) {
    Logger& logger = GetLogger();

    logger.ClearSinks();
    logger.Initialize(Level::DEBUG, Category::ALL);

    BOOST_CHECK_EQUAL(static_cast<int>(logger.GetMinLevel()), static_cast<int>(Level::DEBUG));
    BOOST_CHECK(logger.IsCategoryEnabled(Category::NET));
    BOOST_CHECK(logger.IsCategoryEnabled(Category::FORK));

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_level_filtering) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::WARNING);
    logger.SetEnabledCategories(Category::ALL);

    // These should be filtered out
    logger.Debug(Category::NET, "test", "debug message");
    logger.Info(Category::NET, "test", "info message");

    // These should pass through
    logger.Warning(Category::NET, "test", "warning message");
    logger.Error(Category::NET, "test", "error message");

    BOOST_CHECK_EQUAL(sink->entries.size(), 2);
    BOOST_CHECK(sink->entries[0].level == Level::WARNING);
    BOOST_CHECK(sink->entries[1].level == Level::ERROR);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_category_filtering) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DEBUG);
    logger.SetEnabledCategories(Category::FORK | Category::CONSENSUS);

    // Should be filtered out (wrong category)
    logger.Info(Category::NET, "test", "net message");
    logger.Info(Category::MINING, "test", "mining message");

    // Should pass through
    logger.Info(Category::FORK, "test", "fork message");
    logger.Info(Category::CONSENSUS, "test", "consensus message");

    BOOST_CHECK_EQUAL(sink->entries.size(), 2);
    BOOST_CHECK(sink->entries[0].category == Category::FORK);
    BOOST_CHECK(sink->entries[1].category == Category::CONSENSUS);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_enable_disable_category) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    logger.SetEnabledCategories(Category::NONE);
    BOOST_CHECK(!logger.IsCategoryEnabled(Category::NET));

    logger.EnableCategory(Category::NET);
    BOOST_CHECK(logger.IsCategoryEnabled(Category::NET));
    BOOST_CHECK(!logger.IsCategoryEnabled(Category::FORK));

    logger.EnableCategory(Category::FORK);
    BOOST_CHECK(logger.IsCategoryEnabled(Category::FORK));

    logger.DisableCategory(Category::NET);
    BOOST_CHECK(!logger.IsCategoryEnabled(Category::NET));
    BOOST_CHECK(logger.IsCategoryEnabled(Category::FORK));

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_log_count) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DEBUG);
    logger.SetEnabledCategories(Category::ALL);

    uint64_t initial_count = logger.GetLogCount();

    logger.Info(Category::NET, "test", "message 1");
    logger.Info(Category::NET, "test", "message 2");
    logger.Info(Category::NET, "test", "message 3");

    BOOST_CHECK_EQUAL(logger.GetLogCount() - initial_count, 3);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_flush) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DEBUG);
    logger.SetEnabledCategories(Category::ALL);

    BOOST_CHECK_EQUAL(sink->flush_count, 0);

    logger.Flush();
    BOOST_CHECK_EQUAL(sink->flush_count, 1);

    logger.Flush();
    BOOST_CHECK_EQUAL(sink->flush_count, 2);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_multiple_sinks) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink1 = std::make_shared<TestSink>();
    auto sink2 = std::make_shared<TestSink>();
    logger.AddSink(sink1);
    logger.AddSink(sink2);
    logger.SetMinLevel(Level::DEBUG);
    logger.SetEnabledCategories(Category::ALL);

    logger.Info(Category::NET, "test", "message");

    // Both sinks should receive the message
    BOOST_CHECK_EQUAL(sink1->entries.size(), 1);
    BOOST_CHECK_EQUAL(sink2->entries.size(), 1);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_remove_sink) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink1 = std::make_shared<TestSink>();
    auto sink2 = std::make_shared<TestSink>();
    logger.AddSink(sink1);
    logger.AddSink(sink2);
    logger.SetMinLevel(Level::DEBUG);
    logger.SetEnabledCategories(Category::ALL);

    logger.Info(Category::NET, "test", "message 1");
    BOOST_CHECK_EQUAL(sink1->entries.size(), 1);
    BOOST_CHECK_EQUAL(sink2->entries.size(), 1);

    // Remove sink1
    logger.RemoveSink(sink1.get());

    logger.Info(Category::NET, "test", "message 2");
    BOOST_CHECK_EQUAL(sink1->entries.size(), 1);  // No new entry
    BOOST_CHECK_EQUAL(sink2->entries.size(), 2);  // New entry

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(callback_sink) {
    std::vector<std::string> received_messages;

    auto callback = [&](const LogEntry& entry) {
        received_messages.push_back(entry.message);
    };

    auto sink = std::make_shared<CallbackSink>(callback);

    Logger& logger = GetLogger();
    logger.ClearSinks();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DEBUG);
    logger.SetEnabledCategories(Category::ALL);

    logger.Info(Category::NET, "test", "callback test 1");
    logger.Info(Category::NET, "test", "callback test 2");

    BOOST_CHECK_EQUAL(received_messages.size(), 2);
    BOOST_CHECK_EQUAL(received_messages[0], "callback test 1");
    BOOST_CHECK_EQUAL(received_messages[1], "callback test 2");

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(file_sink_creation) {
    std::string test_path = "/tmp/intcoin_log_test_" +
                            std::to_string(std::time(nullptr)) + ".log";

    {
        FileSink sink(test_path);
        BOOST_CHECK(sink.IsOpen());
        BOOST_CHECK_EQUAL(sink.GetPath(), test_path);
    }

    // File should exist
    BOOST_CHECK(std::filesystem::exists(test_path));

    // Cleanup
    std::filesystem::remove(test_path);
}

BOOST_AUTO_TEST_CASE(file_sink_write) {
    std::string test_path = "/tmp/intcoin_log_test_write_" +
                            std::to_string(std::time(nullptr)) + ".log";

    {
        auto sink = std::make_shared<FileSink>(test_path);

        Logger& logger = GetLogger();
        logger.ClearSinks();
        logger.AddSink(sink);
        logger.SetMinLevel(Level::DEBUG);
        logger.SetEnabledCategories(Category::ALL);

        logger.Info(Category::FORK, "test", "file sink test message");
        logger.Flush();
        logger.Shutdown();
    }

    // Read file and verify
    std::ifstream file(test_path);
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());

    BOOST_CHECK(content.find("file sink test message") != std::string::npos);
    BOOST_CHECK(content.find("[FORK]") != std::string::npos);

    // Cleanup
    std::filesystem::remove(test_path);
}

BOOST_AUTO_TEST_CASE(category_operators) {
    Category combined = Category::NET | Category::FORK;
    BOOST_CHECK(HasCategory(combined, Category::NET));
    BOOST_CHECK(HasCategory(combined, Category::FORK));
    BOOST_CHECK(!HasCategory(combined, Category::MINING));

    Category intersection = combined & Category::NET;
    BOOST_CHECK(HasCategory(intersection, Category::NET));
    BOOST_CHECK(!HasCategory(intersection, Category::FORK));
}

BOOST_AUTO_TEST_CASE(log_entry_timestamp) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DEBUG);
    logger.SetEnabledCategories(Category::ALL);

    auto before = std::chrono::system_clock::now();
    logger.Info(Category::NET, "test", "timestamp test");
    auto after = std::chrono::system_clock::now();

    BOOST_REQUIRE_EQUAL(sink->entries.size(), 1);
    BOOST_CHECK(sink->entries[0].timestamp >= before);
    BOOST_CHECK(sink->entries[0].timestamp <= after);

    logger.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()
