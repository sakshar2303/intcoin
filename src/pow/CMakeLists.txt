# INTcoin Proof-of-Work Library - Layer 4

# Source files
set(POW_SOURCES
    pow.cpp
    difficulty.cpp
)

# Header files
set(POW_HEADERS
    pow.h
    difficulty.h
)

# Create static library
add_library(intcoin_pow STATIC ${POW_SOURCES})

# Link dependencies
target_link_libraries(intcoin_pow
    PUBLIC
        intcoin_consensus
        intcoin_primitives
        intcoin_crypto
        intcoin_util
)

# Include directories
target_include_directories(intcoin_pow
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_pow PUBLIC cxx_std_20)

# RandomX integration (when available)
if(RANDOMX_FOUND)
    target_include_directories(intcoin_pow PRIVATE ${RANDOMX_INCLUDE})
    target_link_libraries(intcoin_pow PRIVATE ${RANDOMX_LIB})
    target_compile_definitions(intcoin_pow PRIVATE HAVE_RANDOMX)
endif()
