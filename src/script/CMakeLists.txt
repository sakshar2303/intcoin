# Layer 3: Script Engine (interpreter, signing)

add_library(intcoin_script STATIC
    script.cpp
    interpreter.cpp
    sign.cpp
    signature_cache.cpp
)

target_include_directories(intcoin_script PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_script PUBLIC
    intcoin_util
    intcoin_primitives
    intcoin_crypto
)

# Require C++20
target_compile_features(intcoin_script PUBLIC cxx_std_20)

# Descriptor library (separate to avoid circular dependency with wallet)
# Descriptors use wallet types (CPubKey, CExtPubKey) but wallet uses script.
add_library(intcoin_descriptor STATIC
    descriptor.cpp
)

target_include_directories(intcoin_descriptor PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

# Link against wallet (which already links script)
target_link_libraries(intcoin_descriptor PUBLIC
    intcoin_script
    intcoin_wallet
)

target_compile_features(intcoin_descriptor PUBLIC cxx_std_20)
