# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Layer 9: Mining

set(MINING_HEADERS
    block_template.h
    coinbase.h
    miner.h
)

set(MINING_SOURCES
    block_template.cpp
    coinbase.cpp
    miner.cpp
)

add_library(intcoin_mining STATIC
    ${MINING_HEADERS}
    ${MINING_SOURCES}
)

target_include_directories(intcoin_mining
    PUBLIC
        ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(intcoin_mining
    PUBLIC
        intcoin_primitives
        intcoin_consensus
        intcoin_pow
        intcoin_storage
        intcoin_crypto
)
