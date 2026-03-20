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
add_subdirectory(qt)

# Wallet (key management, address generation, signing)
add_subdirectory(wallet)

# PST (Partially Signed Transactions)
add_subdirectory(pst)

# Block Sync (header-first synchronization)
add_subdirectory(sync)

# Full Node (integration)
add_subdirectory(node)

# Block Filters (BIP 157/158)
add_subdirectory(blockfilter)

# Block Explorer
add_subdirectory(explorer)

# Blockchain Indexes
add_subdirectory(index)

# Benchmarks
add_subdirectory(bench)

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
        intcoin_mining
        intcoin_rpc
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

# Windows system libraries needed by OpenSSL and networking
# Use linker groups to handle circular dependencies between static libraries
if(WIN32)
    target_link_options(intcoind PRIVATE
        "LINKER:--start-group"
    )
    target_link_libraries(intcoind PRIVATE
        ws2_32          # Windows sockets (OpenSSL, networking)
        iphlpapi        # IP helper (networking)
        crypt32         # Certificate store (OpenSSL)
        bcrypt          # Cryptography (OpenSSL)
        advapi32        # Registry, security (OpenSSL)
        shlwapi         # Shell functions
        userenv         # User environment
        mpr             # Network resources
        kernel32
        user32
    )
    target_link_options(intcoind PRIVATE
        "LINKER:--end-group"
    )
endif()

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

# Windows system libraries needed by OpenSSL and networking
if(WIN32)
    target_link_options(intcoin-cli PRIVATE
        "LINKER:--start-group"
    )
    target_link_libraries(intcoin-cli PRIVATE
        ws2_32          # Windows sockets (OpenSSL, networking)
        iphlpapi        # IP helper (networking)
        crypt32         # Certificate store (OpenSSL)
        bcrypt          # Cryptography (OpenSSL)
        advapi32        # Registry, security (OpenSSL)
        shlwapi         # Shell functions
        userenv         # User environment
        mpr             # Network resources
        kernel32
        user32
    )
    target_link_options(intcoin-cli PRIVATE
        "LINKER:--end-group"
    )
endif()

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
)
target_include_directories(intcoin-miner PRIVATE ${CMAKE_SOURCE_DIR}/src)
set_target_properties(intcoin-miner PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

# Windows system libraries needed by OpenSSL and networking
if(WIN32)
    target_link_options(intcoin-miner PRIVATE
        "LINKER:--start-group"
    )
    target_link_libraries(intcoin-miner PRIVATE
        ws2_32          # Windows sockets (OpenSSL, networking)
        iphlpapi        # IP helper (networking)
        crypt32         # Certificate store (OpenSSL)
        bcrypt          # Cryptography (OpenSSL)
        advapi32        # Registry, security (OpenSSL)
        shlwapi         # Shell functions
        userenv         # User environment
        mpr             # Network resources
        kernel32
        user32
    )
    target_link_options(intcoin-miner PRIVATE
        "LINKER:--end-group"
    )
endif()
