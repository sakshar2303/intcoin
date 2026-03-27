# INTcoin Block Filter Library - BIP 157/158

# Source files
set(BLOCKFILTER_SOURCES
    blockfilter.cpp
    blockfilterindex.cpp
)

# Header files
set(BLOCKFILTER_HEADERS
    blockfilter.h
    blockfilterindex.h
)

# Create static library
add_library(intcoin_blockfilter STATIC ${BLOCKFILTER_SOURCES})

# Link dependencies
target_link_libraries(intcoin_blockfilter
    PUBLIC
        intcoin_primitives
        intcoin_crypto
        intcoin_script
        intcoin_storage
        intcoin_util
)

# Include directories
target_include_directories(intcoin_blockfilter
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_blockfilter PUBLIC cxx_std_20)
