# INTcoin Qt Unit Tests

find_package(Qt6 COMPONENTS Core Widgets Test QUIET)

if(NOT Qt6_FOUND)
    message(STATUS "Qt6 not found - skipping Qt tests")
    return()
endif()

find_package(Boost REQUIRED COMPONENTS unit_test_framework)

set(CMAKE_AUTOMOC ON)

# Test sources
set(QT_TEST_SOURCES
    test_qt.cpp
)

# Create test executable
add_executable(test_intcoin_qt ${QT_TEST_SOURCES})

target_link_libraries(test_intcoin_qt PRIVATE
    intcoin_qt
    Qt6::Core
    Qt6::Widgets
    Qt6::Test
    Boost::unit_test_framework
)

target_compile_definitions(test_intcoin_qt PRIVATE
    BOOST_TEST_DYN_LINK
)

# Register tests with CTest
add_test(NAME qt_tests COMMAND test_intcoin_qt)

# Add test label
set_tests_properties(qt_tests PROPERTIES LABELS "qt")
