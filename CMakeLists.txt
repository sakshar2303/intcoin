cmake_minimum_required(VERSION 3.20)

project(INTcoin
    VERSION 1.0.0
    DESCRIPTION "Post-quantum cryptocurrency"
    LANGUAGES CXX
)

# C++20 required
set(CMAKE_CXX_STANDARD 23)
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
find_package(PkgConfig QUIET)

# liboqs (post-quantum crypto)
# Try multiple detection methods for cross-platform compatibility
find_package(liboqs QUIET CONFIG)
if(NOT liboqs_FOUND)
    # Try pkg-config
    if(PkgConfig_FOUND)
        pkg_check_modules(LIBOQS QUIET liboqs)
    endif()

    # Try manual detection
    if(NOT LIBOQS_FOUND)
        find_library(OQS_LIBRARY NAMES oqs liboqs
            HINTS ${CMAKE_PREFIX_PATH}/lib $ENV{OQS_ROOT}/lib)
        find_path(OQS_INCLUDE_DIR oqs/oqs.h
            HINTS ${CMAKE_PREFIX_PATH}/include $ENV{OQS_ROOT}/include)

        if(OQS_LIBRARY AND OQS_INCLUDE_DIR)
            set(LIBOQS_FOUND ON)
            set(LIBOQS_LIBRARIES ${OQS_LIBRARY})
            set(LIBOQS_INCLUDE_DIRS ${OQS_INCLUDE_DIR})
            message(STATUS "liboqs found manually: ${OQS_LIBRARY}")
        endif()
    endif()
endif()

if(NOT liboqs_FOUND AND NOT LIBOQS_FOUND)
    message(FATAL_ERROR "liboqs not found. Install liboqs or set CMAKE_PREFIX_PATH/OQS_ROOT.")
endif()

# Boost (required for multi_index in txrequest.cpp, optional unit_test_framework for tests)
find_package(Boost 1.75 REQUIRED)
if(BUILD_TESTS)
    find_package(Boost 1.75 REQUIRED COMPONENTS unit_test_framework)
endif()

# Qt6 (for GUI)
if(BUILD_GUI)
    find_package(Qt6 6.8.3 COMPONENTS Core Widgets Gui Network QUIET)
    if(NOT Qt6_FOUND)
        message(STATUS "Qt6 6.8.3+ not found, GUI will not be built")
        set(BUILD_GUI OFF)
    endif()
endif()

# RandomX (for ASIC-resistant PoW)
option(USE_RANDOMX "Enable RandomX proof-of-work" ON)
if(USE_RANDOMX)
    find_library(RANDOMX_LIB randomx HINTS /opt/homebrew/lib /usr/local/lib /usr/lib)
    find_path(RANDOMX_INCLUDE randomx.h HINTS /opt/homebrew/include /usr/local/include /usr/include)
    if(RANDOMX_LIB AND RANDOMX_INCLUDE)
        set(RANDOMX_FOUND ON)
        message(STATUS "RandomX found: ${RANDOMX_LIB}")
    else()
        set(RANDOMX_FOUND OFF)
        message(STATUS "RandomX not found, using SHA3 fallback for PoW")
    endif()
else()
    set(RANDOMX_FOUND OFF)
endif()

# Threading (required by LevelDB and other components)
find_package(Threads REQUIRED)

# LevelDB (for persistent storage)
find_package(leveldb QUIET)
if(NOT leveldb_FOUND)
    pkg_check_modules(LEVELDB leveldb)
endif()
if(leveldb_FOUND OR LEVELDB_FOUND)
    set(USE_LEVELDB ON)
    message(STATUS "LevelDB found, persistent storage enabled")
    # Add Homebrew library path for snappy dependency
    if(APPLE)
        link_directories(/opt/homebrew/lib /usr/local/lib)
    endif()
else()
    set(USE_LEVELDB OFF)
    message(STATUS "LevelDB not found, using in-memory storage only")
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
message(STATUS "  Use LevelDB:    ${USE_LEVELDB}")
message(STATUS "  Use RandomX:    ${RANDOMX_FOUND}")
message(STATUS "")
