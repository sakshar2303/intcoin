cmake_minimum_required(VERSION 3.20)

project(INTcoin
    VERSION 1.0.0
    DESCRIPTION "Post-quantum cryptocurrency"
    LANGUAGES CXX C
)

# CMake module path
list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)

# Windows resources support
include(AddWindowsResources)

# Version info for Windows manifests
set(CLIENT_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set(CLIENT_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set(CLIENT_VERSION_BUILD ${PROJECT_VERSION_PATCH})

# Check for minimum compiler versions
# GCC 15+ recommended for full C++23 support
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "14.0")
        message(WARNING "GCC ${CMAKE_CXX_COMPILER_VERSION} detected. GCC 15+ recommended for best C++23 support. "
                        "Run ./scripts/install-deps.sh to build GCC 15.2.")
    elseif(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "15.0")
        message(STATUS "GCC ${CMAKE_CXX_COMPILER_VERSION} detected. GCC 15+ available for improved C++23 support.")
    else()
        message(STATUS "GCC ${CMAKE_CXX_COMPILER_VERSION} detected. Full C++23 support available.")
    endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "17.0")
        message(WARNING "Clang ${CMAKE_CXX_COMPILER_VERSION} detected. Clang 17+ recommended for C++23 support.")
    endif()
endif()

# C++23 with C++20 fallback for compatibility
# Try C++23 first, fall back to C++20 if not available
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag("-std=c++23" COMPILER_SUPPORTS_CXX23)
check_cxx_compiler_flag("-std=c++2b" COMPILER_SUPPORTS_CXX2B)

if(COMPILER_SUPPORTS_CXX23 OR COMPILER_SUPPORTS_CXX2B)
    set(CMAKE_CXX_STANDARD 23)
    message(STATUS "Using C++23 standard")
else()
    set(CMAKE_CXX_STANDARD 20)
    message(STATUS "C++23 not available, using C++20 fallback")
endif()

set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# C23 with C17 fallback (for any C code)
include(CheckCCompilerFlag)
check_c_compiler_flag("-std=c23" COMPILER_SUPPORTS_C23)
check_c_compiler_flag("-std=c2x" COMPILER_SUPPORTS_C2X)

if(COMPILER_SUPPORTS_C23 OR COMPILER_SUPPORTS_C2X)
    set(CMAKE_C_STANDARD 23)
    message(STATUS "Using C23 standard")
else()
    set(CMAKE_C_STANDARD 17)
    message(STATUS "C23 not available, using C17 fallback")
endif()

set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# C++23 feature detection macros
if(CMAKE_CXX_STANDARD EQUAL 23)
    add_compile_definitions(INTCOIN_CXX23=1)
    # Check for specific C++23 features
    include(CheckCXXSourceCompiles)

    # std::expected
    check_cxx_source_compiles("
        #include <expected>
        int main() { std::expected<int, int> e{42}; return 0; }
    " HAS_STD_EXPECTED)
    if(HAS_STD_EXPECTED)
        add_compile_definitions(INTCOIN_HAS_STD_EXPECTED=1)
    endif()

    # std::print
    check_cxx_source_compiles("
        #include <print>
        int main() { std::print(\"test\"); return 0; }
    " HAS_STD_PRINT)
    if(HAS_STD_PRINT)
        add_compile_definitions(INTCOIN_HAS_STD_PRINT=1)
    endif()

    # std::flat_map
    check_cxx_source_compiles("
        #include <flat_map>
        int main() { std::flat_map<int, int> m; return 0; }
    " HAS_STD_FLAT_MAP)
    if(HAS_STD_FLAT_MAP)
        add_compile_definitions(INTCOIN_HAS_STD_FLAT_MAP=1)
    endif()

    # std::ranges improvements (zip, enumerate)
    check_cxx_source_compiles("
        #include <ranges>
        #include <vector>
        int main() {
            std::vector<int> v{1,2,3};
            for (auto [i, x] : std::views::enumerate(v)) {}
            return 0;
        }
    " HAS_STD_RANGES_ZIP)
    if(HAS_STD_RANGES_ZIP)
        add_compile_definitions(INTCOIN_HAS_STD_RANGES_ZIP=1)
    endif()
else()
    add_compile_definitions(INTCOIN_CXX20=1)
endif()

# Build options
option(BUILD_TESTS "Build unit tests" ON)
option(BUILD_GUI "Build Qt GUI" ON)
option(BUILD_MINER "Build standalone miner" ON)
option(ENABLE_WALLET "Enable wallet functionality" ON)
option(ENABLE_FUZZING "Build fuzz testing targets (requires Clang)" OFF)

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

# ZLIB (for gossip protocol compression)
# Optional for fuzzing builds which don't need gossip compression
if(ENABLE_FUZZING)
    find_package(ZLIB QUIET)
else()
    find_package(ZLIB REQUIRED)
endif()
if(ZLIB_FOUND)
    add_compile_definitions(USE_ZLIB)
endif()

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

# GCC-specific: suppress false positive warning with std::vector<uint8_t> comparisons
# GCC 13+ reports spurious -Wstringop-overread in lexicographical_compare_three_way
# when comparing vectors used as map keys (e.g., CScript, public keys)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL "13.0")
    add_compile_options(-Wno-stringop-overread)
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

# Tests and fuzz targets
if(BUILD_TESTS OR ENABLE_FUZZING)
    if(BUILD_TESTS)
        enable_testing()
    endif()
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
message(STATUS "  Enable fuzzing: ${ENABLE_FUZZING}")
message(STATUS "  Use LevelDB:    ${USE_LEVELDB}")
message(STATUS "  Use RandomX:    ${RANDOMX_FOUND}")
message(STATUS "")
