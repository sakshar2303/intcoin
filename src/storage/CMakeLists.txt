# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Layer 7: Storage

set(STORAGE_HEADERS
    db.h
    blockstore.h
    txindex.h
    addrindex.h
    utxo.h
    chainstate.h
)

set(STORAGE_SOURCES
    db.cpp
    blockstore.cpp
    txindex.cpp
    addrindex.cpp
    utxo.cpp
    chainstate.cpp
)

add_library(intcoin_storage STATIC
    ${STORAGE_HEADERS}
    ${STORAGE_SOURCES}
)

target_include_directories(intcoin_storage
    PUBLIC
        ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(intcoin_storage
    PUBLIC
        intcoin_primitives
        intcoin_crypto
        intcoin_consensus
        intcoin_pow
        intcoin_util
)

# LevelDB support for persistent storage
if(USE_LEVELDB)
    target_compile_definitions(intcoin_storage PUBLIC USE_LEVELDB)
    if(leveldb_FOUND)
        target_link_libraries(intcoin_storage PUBLIC leveldb::leveldb)
    elseif(LEVELDB_FOUND)
        target_include_directories(intcoin_storage PRIVATE ${LEVELDB_INCLUDE_DIRS})
        target_link_libraries(intcoin_storage PUBLIC ${LEVELDB_LIBRARIES})
    endif()

    # Link Snappy (LevelDB compression dependency)
    find_library(SNAPPY_LIB snappy HINTS /opt/homebrew/lib /usr/local/lib /usr/lib)
    if(SNAPPY_LIB)
        target_link_libraries(intcoin_storage PUBLIC ${SNAPPY_LIB})
    endif()
endif()
