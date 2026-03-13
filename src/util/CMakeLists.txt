# Layer 2: Utility library (serialization)

add_library(intcoin_util INTERFACE)

target_include_directories(intcoin_util INTERFACE
    ${CMAKE_SOURCE_DIR}/src
)

# Require C++20
target_compile_features(intcoin_util INTERFACE cxx_std_20)
