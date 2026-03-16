# Policy library (fee rates, transaction policies, package validation)

add_library(intcoin_policy STATIC
    feerate.cpp
    packages.cpp
    rbf.cpp
)

target_include_directories(intcoin_policy PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_policy PUBLIC
    intcoin_primitives
    intcoin_crypto
    intcoin_mining
    intcoin_mempool
)

# Require C++20
target_compile_features(intcoin_policy PUBLIC cxx_std_20)
