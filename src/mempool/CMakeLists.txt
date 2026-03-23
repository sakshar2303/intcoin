# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Transaction Memory Pool

set(MEMPOOL_HEADERS
    cluster.h
    limits.h
    mempool.h
)

set(MEMPOOL_SOURCES
    cluster.cpp
    mempool.cpp
)

add_library(intcoin_mempool STATIC
    ${MEMPOOL_HEADERS}
    ${MEMPOOL_SOURCES}
)

target_include_directories(intcoin_mempool
    PUBLIC
        ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(intcoin_mempool
    PUBLIC
        intcoin_primitives
        intcoin_consensus
        intcoin_policy
)
