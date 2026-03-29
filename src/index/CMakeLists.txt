# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Blockchain Indexes

set(INDEX_HEADERS
    base.h
    coinstatsindex.h
)

set(INDEX_SOURCES
    base.cpp
    coinstatsindex.cpp
)

add_library(intcoin_index STATIC
    ${INDEX_HEADERS}
    ${INDEX_SOURCES}
)

target_include_directories(intcoin_index
    PUBLIC
        ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(intcoin_index
    PUBLIC
        intcoin_primitives
        intcoin_storage
        intcoin_util
)
