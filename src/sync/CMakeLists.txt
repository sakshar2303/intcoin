# INTcoin Block Sync Library

# Source files
set(SYNC_SOURCES
    headerchain.cpp
    syncman.cpp
)

# Header files
set(SYNC_HEADERS
    headerchain.h
    syncman.h
)

# Create static library
add_library(intcoin_sync STATIC ${SYNC_SOURCES})

# Link dependencies
target_link_libraries(intcoin_sync
    PUBLIC
        intcoin_crypto
        intcoin_primitives
        intcoin_consensus
        intcoin_pow
)

# Include directories
target_include_directories(intcoin_sync
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_sync PUBLIC cxx_std_20)
