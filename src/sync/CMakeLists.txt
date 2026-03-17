# INTcoin Block Sync Library

# Source files
set(SYNC_SOURCES
    headerchain.cpp
    headerspresync.cpp
    syncman.cpp
    ibd.cpp
    staletip.cpp
    orphanpool.cpp
    compactblock.cpp
    peerscore.cpp
    controller.cpp
)

# Header files
set(SYNC_HEADERS
    headerchain.h
    headerspresync.h
    syncman.h
    ibd.h
    staletip.h
    orphanpool.h
    compactblock.h
    peerscore.h
    controller.h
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
        intcoin_mempool
)

# Include directories
target_include_directories(intcoin_sync
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_sync PUBLIC cxx_std_20)
