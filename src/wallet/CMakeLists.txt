# INTcoin Wallet Library

# Source files
set(WALLET_SOURCES
    wallet.cpp
    hdchain.cpp
    walletdb.cpp
    walletmanager.cpp
    txbuilder.cpp
    txstate.cpp
    bip39.cpp
    bsms.cpp
    bsms_session.cpp
    coincontrol.cpp
    coinselection.cpp
    dnspayments.cpp
    fees.cpp
    knapsack.cpp
    labels.cpp
    mini_miner.cpp
    paymentcode.cpp
    signmessage.cpp
    timelock_recovery.cpp
)

# Header files
set(WALLET_HEADERS
    wallet.h
    hdchain.h
    walletdb.h
    walletmanager.h
    txbuilder.h
    txstate.h
    bip39.h
    bsms.h
    bsms_session.h
    coincontrol.h
    coinselection.h
    dnspayments.h
    fees.h
    knapsack.h
    labels.h
    mini_miner.h
    paymentcode.h
    signmessage.h
    timelock_recovery.h
)

# Create static library
add_library(intcoin_wallet STATIC ${WALLET_SOURCES})

# Link dependencies
target_link_libraries(intcoin_wallet
    PUBLIC
        intcoin_crypto
        intcoin_mempool
        intcoin_mining
        intcoin_primitives
        intcoin_script
        intcoin_storage
        intcoin_util
        intcoin_policy
)

# Include directories
target_include_directories(intcoin_wallet
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_wallet PUBLIC cxx_std_20)

# OpenSSL is required for BSMS AES-256-CTR encryption (BIP-129)
find_package(OpenSSL QUIET)
if(NOT OpenSSL_FOUND)
    include(FindPkgConfig)
    pkg_check_modules(OPENSSL openssl)
endif()

if(OpenSSL_FOUND)
    target_link_libraries(intcoin_wallet PRIVATE OpenSSL::SSL OpenSSL::Crypto)
elseif(OPENSSL_FOUND)
    target_link_libraries(intcoin_wallet PRIVATE ${OPENSSL_LIBRARIES})
    target_include_directories(intcoin_wallet PRIVATE ${OPENSSL_INCLUDE_DIRS})
else()
    message(WARNING "OpenSSL not found - BSMS encryption will not work")
endif()
