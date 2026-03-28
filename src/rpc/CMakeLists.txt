# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Layer 8: RPC

set(RPC_HEADERS
    blockfilter.h
    cookie.h
    descriptor.h
    httpserver.h
    institutional.h
    lightning.h
    request.h
    server.h
    util.h
    blockchain.h
    net.h
    control.h
    wallet.h
    wallet_bsms.h
    rawtransaction.h
    mempool.h
    mining.h
    pst.h
)

set(RPC_SOURCES
    blockfilter.cpp
    cookie.cpp
    descriptor.cpp
    httpserver.cpp
    institutional.cpp
    lightning.cpp
    request.cpp
    server.cpp
    util.cpp
    blockchain.cpp
    net.cpp
    control.cpp
    wallet.cpp
    wallet_bsms.cpp
    rawtransaction.cpp
    mempool.cpp
    mining.cpp
    pst.cpp
    pst_wallet.cpp
)

add_library(intcoin_rpc STATIC
    ${RPC_HEADERS}
    ${RPC_SOURCES}
)

target_include_directories(intcoin_rpc
    PUBLIC
        ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(intcoin_rpc
    PUBLIC
        intcoin_primitives
        intcoin_script
        intcoin_descriptor
        intcoin_storage
        intcoin_net
        intcoin_consensus
        intcoin_mempool
        intcoin_wallet
        intcoin_institutional
        intcoin_mining
        intcoin_pow
        intcoin_util
        intcoin_sync
        intcoin_pst
        intcoin_lightning
        intcoin_blockfilter
)
