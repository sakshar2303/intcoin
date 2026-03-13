cmake_minimum_required(VERSION 3.20)

project(INTcoin
    VERSION 1.0.0
    DESCRIPTION "Post-quantum cryptocurrency"
    LANGUAGES CXX
)

# C++20 required
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Build options
option(BUILD_TESTS "Build unit tests" ON)
option(BUILD_GUI "Build Qt GUI" ON)
option(BUILD_MINER "Build standalone miner" ON)
option(ENABLE_WALLET "Enable wallet functionality" ON)

# Output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# Find required packages
find_package(PkgConfig REQUIRED)

# liboqs (post-quantum crypto)
find_package(liboqs REQUIRED)
if(NOT liboqs_FOUND)
    pkg_check_modules(LIBOQS REQUIRED liboqs)
endif()

# Boost (for unit tests)
if(BUILD_TESTS)
    find_package(Boost 1.75 REQUIRED COMPONENTS unit_test_framework)
endif()

# Qt6 (for GUI)
if(BUILD_GUI)
    find_package(Qt6 COMPONENTS Core Widgets Gui Network QUIET)
    if(NOT Qt6_FOUND)
        message(STATUS "Qt6 not found, GUI will not be built")
        set(BUILD_GUI OFF)
    endif()
endif()

# Compiler warnings
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(
        -Wall
        -Wextra
        -Wpedantic
        -Wno-unused-parameter
        -Wno-unused-function
    )
endif()

# Debug/Release flags
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_definitions(DEBUG)
elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_compile_options(-O3)
    add_compile_definitions(NDEBUG)
endif()

# Include directories
include_directories(${CMAKE_SOURCE_DIR}/src)

# Add subdirectories
add_subdirectory(src)

# Tests
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(src/test)
endif()

# Summary
message(STATUS "")
message(STATUS "INTcoin ${PROJECT_VERSION} Configuration:")
message(STATUS "  Build type:     ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ compiler:   ${CMAKE_CXX_COMPILER}")
message(STATUS "  Build tests:    ${BUILD_TESTS}")
message(STATUS "  Build GUI:      ${BUILD_GUI}")
message(STATUS "  Build miner:    ${BUILD_MINER}")
message(STATUS "  Enable wallet:  ${ENABLE_WALLET}")
message(STATUS "")
