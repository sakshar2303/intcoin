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
