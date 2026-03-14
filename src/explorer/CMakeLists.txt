# INTcoin Block Explorer

set(EXPLORER_SOURCES
    explorer.cpp
)

set(EXPLORER_HEADERS
    explorer.h
)

add_library(intcoin_explorer STATIC ${EXPLORER_SOURCES})

target_link_libraries(intcoin_explorer
    PUBLIC
        intcoin_primitives
        intcoin_storage
        intcoin_mempool
        intcoin_crypto
        intcoin_util
)

target_include_directories(intcoin_explorer
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_explorer PUBLIC cxx_std_20)

# Platform-specific socket libraries
if(WIN32)
    target_link_libraries(intcoin_explorer PRIVATE ws2_32)
endif()
