cmake_minimum_required(VERSION 3.31)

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

# Check minimum compiler versions for C++23/C23 support
# GCC 15+ recommended, GCC 13+ minimum (partial C++23)
# Clang 18+ recommended, Clang 16+ minimum
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "13.0")
        message(FATAL_ERROR "GCC 13+ required for C++23 support. "
                            "Found GCC ${CMAKE_CXX_COMPILER_VERSION}.")
    elseif(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "15.0")
        message(WARNING "GCC ${CMAKE_CXX_COMPILER_VERSION} has partial C++23 support. "
                        "GCC 15+ recommended for full C++23 compliance. "
                        "Run ./scripts/install-deps.sh to build GCC 15.")
    else()
        message(STATUS "GCC ${CMAKE_CXX_COMPILER_VERSION} - full C++23/C23 support")
    endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "16.0")
        message(FATAL_ERROR "Clang 16+ required for C++23 support. "
                            "Found Clang ${CMAKE_CXX_COMPILER_VERSION}.")
    elseif(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "18.0")
        message(WARNING "Clang ${CMAKE_CXX_COMPILER_VERSION} has partial C++23 support. "
                        "Clang 18+ recommended for full C++23 compliance.")
    else()
        message(STATUS "Clang ${CMAKE_CXX_COMPILER_VERSION} - full C++23/C23 support")
    endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "19.35")
        message(FATAL_ERROR "MSVC 2022 17.5+ required for C++23 support. "
                            "Found MSVC ${CMAKE_CXX_COMPILER_VERSION}.")
    elseif(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "19.40")
        message(WARNING "MSVC ${CMAKE_CXX_COMPILER_VERSION} has partial C++23 support. "
                        "MSVC 2022 17.10+ recommended for full C++23 compliance.")
    else()
        message(STATUS "MSVC ${CMAKE_CXX_COMPILER_VERSION} - full C++23/C23 support")
    endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
    if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "15.0")
        message(FATAL_ERROR "Apple Clang 15+ required for C++23 support. "
                            "Found Apple Clang ${CMAKE_CXX_COMPILER_VERSION}. "
                            "Update Xcode or use Homebrew GCC/LLVM.")
    elseif(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "16.0")
        message(WARNING "Apple Clang ${CMAKE_CXX_COMPILER_VERSION} has partial C++23 support. "
                        "Apple Clang 16+ (Xcode 16) recommended for full C++23 compliance.")
    else()
        message(STATUS "Apple Clang ${CMAKE_CXX_COMPILER_VERSION} - full C++23/C23 support")
    endif()
endif()

# Require C++23 standard
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
message(STATUS "Using C++23 standard (required)")

# Require C23 standard
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
message(STATUS "Using C23 standard (required)")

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
option(BUILD_WALLET_QT "Build Qt wallet (alias for BUILD_GUI)" ON)
option(BUILD_MINER "Build standalone miner" ON)
option(ENABLE_WALLET "Enable wallet functionality" ON)
option(ENABLE_FUZZING "Build fuzz testing targets (requires Clang)" OFF)

# Synchronize BUILD_GUI and BUILD_WALLET_QT
if(NOT BUILD_WALLET_QT)
    set(BUILD_GUI OFF)
endif()
if(NOT BUILD_GUI)
    set(BUILD_WALLET_QT OFF)
endif()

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
# CMake 3.31+ removed FindBoost module; fall back to header-only detection if config mode fails.
find_package(Boost 1.75 QUIET)
if(NOT Boost_FOUND)
    # Try to locate Boost headers if Boost_INCLUDE_DIR wasn't set
    if(NOT Boost_INCLUDE_DIR)
        find_path(Boost_INCLUDE_DIR boost/version.hpp
            PATHS /usr/include /usr/local/include /opt/homebrew/include
            PATH_SUFFIXES boost)
        if(Boost_INCLUDE_DIR)
            # find_path may return the boost/ subdir; we need the parent
            get_filename_component(_boost_parent "${Boost_INCLUDE_DIR}" DIRECTORY)
            if(EXISTS "${_boost_parent}/boost/version.hpp")
                set(Boost_INCLUDE_DIR "${_boost_parent}")
            endif()
        endif()
    endif()
    if(Boost_INCLUDE_DIR)
        message(STATUS "Boost config not found, using headers from Boost_INCLUDE_DIR=${Boost_INCLUDE_DIR}")
        add_library(Boost::headers INTERFACE IMPORTED)
        set_target_properties(Boost::headers PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${Boost_INCLUDE_DIR}")
        add_library(Boost::boost ALIAS Boost::headers)
        set(Boost_FOUND TRUE)
    else()
        message(FATAL_ERROR "Boost not found. Install Boost or set Boost_INCLUDE_DIR.")
    endif()
endif()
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

# RandomX (REQUIRED for ASIC-resistant PoW)
# RandomX is mandatory - no fallback algorithm is supported
if(NOT RANDOMX_FOUND)
    find_library(RANDOMX_LIB randomx HINTS ${CMAKE_PREFIX_PATH}/lib /opt/homebrew/lib /usr/local/lib /usr/lib)
    find_path(RANDOMX_INCLUDE randomx.h HINTS ${CMAKE_PREFIX_PATH}/include /opt/homebrew/include /usr/local/include /usr/include)
    if(RANDOMX_LIB AND RANDOMX_INCLUDE)
        set(RANDOMX_FOUND ON)
    endif()
endif()
if(RANDOMX_FOUND)
    message(STATUS "RandomX found: ${RANDOMX_LIB}")
else()
    message(FATAL_ERROR "RandomX library not found. RandomX is REQUIRED for ASIC-resistant proof-of-work. "
                        "Build dependencies with: cd depends && make")
endif()

# Threading (required by LevelDB and other components)
find_package(Threads REQUIRED)

# ZLIB (optional, for gossip protocol compression)
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    add_compile_definitions(USE_ZLIB)
endif()

# ZeroMQ (optional, for notifications)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(ZeroMQ QUIET libzmq)
endif()
if(NOT ZeroMQ_FOUND)
    find_library(ZMQ_LIBRARY NAMES zmq libzmq
        HINTS ${CMAKE_PREFIX_PATH}/lib /opt/homebrew/lib /usr/local/lib /usr/lib)
    find_path(ZMQ_INCLUDE_DIR zmq.h
        HINTS ${CMAKE_PREFIX_PATH}/include /opt/homebrew/include /usr/local/include /usr/include)
    if(ZMQ_LIBRARY AND ZMQ_INCLUDE_DIR)
        set(ZeroMQ_FOUND ON)
        set(ZeroMQ_LIBRARIES ${ZMQ_LIBRARY})
        set(ZeroMQ_INCLUDE_DIRS ${ZMQ_INCLUDE_DIR})
        message(STATUS "ZeroMQ found: ${ZMQ_LIBRARY}")
    endif()
endif()
if(ZeroMQ_FOUND)
    message(STATUS "ZMQ notifications enabled")
else()
    message(STATUS "ZeroMQ not found, ZMQ notifications disabled")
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
message(STATUS "  Use ZMQ:        ${ZeroMQ_FOUND}")
message(STATUS "")
