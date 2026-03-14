# INTcoin Wallet Library

# Source files
set(WALLET_SOURCES
    wallet.cpp
    hdchain.cpp
    walletdb.cpp
    txbuilder.cpp
    bip39.cpp
)

# Header files
set(WALLET_HEADERS
    wallet.h
    hdchain.h
    walletdb.h
    txbuilder.h
    bip39.h
)

# Create static library
add_library(intcoin_wallet STATIC ${WALLET_SOURCES})

# Link dependencies
target_link_libraries(intcoin_wallet
    PUBLIC
        intcoin_crypto
        intcoin_primitives
        intcoin_script
        intcoin_storage
        intcoin_util
)

# Include directories
target_include_directories(intcoin_wallet
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_wallet PUBLIC cxx_std_20)
