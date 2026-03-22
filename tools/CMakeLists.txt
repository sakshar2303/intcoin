# Tools directory - utility programs

add_executable(mine_genesis mine_genesis.cpp)
target_link_libraries(mine_genesis
    intcoin_consensus
    intcoin_primitives
    intcoin_script
    intcoin_crypto
)
