# PST (Partially Signed Transaction) library

add_library(intcoin_pst STATIC
    pst.cpp
    pst_wallet.cpp
)

target_include_directories(intcoin_pst
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_pst
    PUBLIC
        intcoin_wallet
        intcoin_script
        intcoin_primitives
        intcoin_crypto
)
