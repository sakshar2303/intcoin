# INTcoin Consensus Library - Layer 4

# Source files
set(CONSENSUS_SOURCES
    params.cpp
    validation.cpp
    versionbits.cpp
    fork.cpp
    sequence.cpp
    dos_protection.cpp
    ${CMAKE_SOURCE_DIR}/src/signet.cpp
)

# Header files
set(CONSENSUS_HEADERS
    amount.h
    deployment.h
    params.h
    validation.h
    versionbits.h
    fork.h
    sequence.h
    dos_protection.h
    ${CMAKE_SOURCE_DIR}/src/signet.h
)

# Create static library
add_library(intcoin_consensus STATIC ${CONSENSUS_SOURCES})

# Link dependencies
target_link_libraries(intcoin_consensus
    PUBLIC
        intcoin_primitives
        intcoin_crypto
        intcoin_util
)

# Include directories
target_include_directories(intcoin_consensus
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_consensus PUBLIC cxx_std_20)
