# INTcoin source directory

# Layer 1: Crypto library
add_subdirectory(crypto)

# Layer 2: Data Structures (primitives, serialization, script basics)
add_subdirectory(primitives)
add_subdirectory(util)
add_subdirectory(script)

# Layer 4: Consensus Engine
add_subdirectory(consensus)
add_subdirectory(pow)

# Transaction Memory Pool
add_subdirectory(mempool)

# Layer 5 & 6: P2P Network & Transport
add_subdirectory(net)

# Layer 7: Storage
add_subdirectory(storage)

# Layer 8: RPC Interface
add_subdirectory(rpc)

# Layer 9: Mining
add_subdirectory(mining)

# Policy (fee rates, transaction policies)
add_subdirectory(policy)

# Layer 10: GUI (requires Qt6)
if(BUILD_GUI OR BUILD_WALLET_QT)
    # Check if Qt6 is available before adding the subdirectory
    find_package(Qt6 QUIET COMPONENTS Core)
    if(Qt6_FOUND)
        add_subdirectory(qt)
    else()
        message(STATUS "Qt6 not found - Qt wallet will not be built")
    endif()
endif()

# Wallet (key management, address generation, signing)
add_subdirectory(wallet)

# PST (Partially Signed Transactions)
add_subdirectory(pst)

# Lightning Network (pre-cursor components)
add_subdirectory(lightning)

# Block Sync (header-first synchronization)
add_subdirectory(sync)

# Full Node (integration)
add_subdirectory(node)

# Block Filters (BIP 157/158)
add_subdirectory(blockfilter)

# Block Explorer
add_subdirectory(explorer)

# ZMQ Notifications (optional)
add_subdirectory(zmq)

# REST Interface
add_library(intcoin_rest STATIC rest.cpp rest.h)
target_include_directories(intcoin_rest PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(intcoin_rest
    PUBLIC
        intcoin_primitives
        intcoin_rpc
        intcoin_storage
        intcoin_mempool
        intcoin_util
)

# Blockchain Indexes
add_subdirectory(index)

# Institutional (enterprise/custody features)
add_subdirectory(institutional)

# Benchmarks
add_subdirectory(bench)

# Tools (genesis miner, etc.)
add_subdirectory(tools)

# Daemon executable
add_executable(intcoind intcoind.cpp)
add_windows_resources(intcoind intcoind-res.rc)
add_windows_application_manifest(intcoind)
target_link_libraries(intcoind
    PRIVATE
        intcoin_node
        intcoin_index
        intcoin_explorer
        intcoin_blockfilter
        intcoin_sync
        intcoin_pst
        intcoin_wallet
        intcoin_institutional
        intcoin_mining
        intcoin_rpc
        intcoin_rest
        intcoin_zmq
        intcoin_storage
        intcoin_mempool
        intcoin_net
        intcoin_pow
        intcoin_consensus
        intcoin_crypto
        intcoin_primitives
        intcoin_script
)
target_include_directories(intcoind PRIVATE ${CMAKE_SOURCE_DIR}/src)
set_target_properties(intcoind PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

# Note: Windows system libraries (ws2_32, crypt32, etc.) are added via
# CMAKE_CXX_STANDARD_LIBRARIES in the toolchain to ensure they appear
# at the END of the link line (after OpenSSL which needs them)

# CLI executable
add_executable(intcoin-cli intcoin-cli.cpp)
add_windows_resources(intcoin-cli intcoin-cli-res.rc)
add_windows_application_manifest(intcoin-cli)
target_link_libraries(intcoin-cli
    PRIVATE
        intcoin_rpc
        intcoin_primitives
)
target_include_directories(intcoin-cli PRIVATE ${CMAKE_SOURCE_DIR}/src)
set_target_properties(intcoin-cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

# Miner executable
add_executable(intcoin-miner intcoin-miner.cpp)
add_windows_resources(intcoin-miner intcoin-miner-res.rc)
add_windows_application_manifest(intcoin-miner)
target_link_libraries(intcoin-miner
    PRIVATE
        intcoin_mining
        intcoin_pow
        intcoin_consensus
        intcoin_rpc
        intcoin_net
        intcoin_crypto
        intcoin_primitives
        intcoin_script
        intcoin_storage
        intcoin_blockfilter
)
target_include_directories(intcoin-miner PRIVATE ${CMAKE_SOURCE_DIR}/src)
set_target_properties(intcoin-miner PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

# Wallet tool executable
add_executable(intcoin-wallet wallet/wallettool.cpp)
add_windows_resources(intcoin-wallet intcoin-wallet-res.rc)
add_windows_application_manifest(intcoin-wallet)
target_link_libraries(intcoin-wallet
    PRIVATE
        intcoin_wallet
        intcoin_crypto
        intcoin_util
        intcoin_primitives
        intcoin_script
        intcoin_storage
)
target_include_directories(intcoin-wallet PRIVATE ${CMAKE_SOURCE_DIR}/src)
set_target_properties(intcoin-wallet PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
