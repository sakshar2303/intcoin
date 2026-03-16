# Layer 2: Primitives library (uint256, transaction, block)

add_library(intcoin_primitives STATIC
    arith_uint256.cpp
    block.cpp
    transaction.cpp
)

target_include_directories(intcoin_primitives PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_primitives PUBLIC
    intcoin_crypto
)

# Require C++20
target_compile_features(intcoin_primitives PUBLIC cxx_std_20)
