# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

add_executable(bench_intcoin
    bench_intcoin.cpp
    bench.cpp
    nanobench.cpp
    # Benchmarks:
    crypto_dilithium.cpp
    checkqueue.cpp
)

target_link_libraries(bench_intcoin
    PRIVATE
        intcoin_crypto
        intcoin_primitives
)

target_include_directories(bench_intcoin
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
)

set_target_properties(bench_intcoin PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
