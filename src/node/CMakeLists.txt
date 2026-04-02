# INTcoin Node Library

# Source files
set(NODE_SOURCES
    node.cpp
    netprocessing.cpp
    utxo_snapshot.cpp
)

# Header files
set(NODE_HEADERS
    node.h
    netprocessing.h
    utxo_snapshot.h
)

# Create static library
add_library(intcoin_node STATIC ${NODE_SOURCES})

# Link dependencies
target_link_libraries(intcoin_node
    PUBLIC
        intcoin_crypto
        intcoin_primitives
        intcoin_consensus
        intcoin_pow
        intcoin_storage
        intcoin_mempool
        intcoin_net
        intcoin_sync
        intcoin_explorer
        intcoin_metrics
        intcoin_rest
        intcoin_index
)

# Include directories
target_include_directories(intcoin_node
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_node PUBLIC cxx_std_20)
