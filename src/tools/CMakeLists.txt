# INTcoin Tools

# Genesis block miner (minimal dependencies)
add_executable(mine_genesis mine_genesis.cpp)
target_link_libraries(mine_genesis
    PRIVATE
        intcoin_pow
        intcoin_primitives
        intcoin_crypto
        intcoin_script
        intcoin_util
)
target_include_directories(mine_genesis PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(mine_genesis PRIVATE cxx_std_20)
