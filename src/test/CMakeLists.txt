# INTcoin Unit Tests

# Test sources
set(TEST_SOURCES
    # Layer 1: Crypto tests
    crypto_tests.cpp

    # Layer 2: Data structure tests
    primitives_tests.cpp

    # Layer 3: Script Engine tests
    script_tests.cpp

    # Layer 4: Consensus tests
    consensus_tests.cpp

    # Layer 5 & 6: Network & Transport tests
    net_tests.cpp

    # Layer 7: Storage tests
    storage_tests.cpp

    # Layer 8: RPC tests
    rpc_tests.cpp

    # Layer 9: Mining tests
    mining_tests.cpp
)

# Create test executable
add_executable(test_intcoin ${TEST_SOURCES})

# Link libraries
target_link_libraries(test_intcoin
    PRIVATE
        intcoin_mining
        intcoin_rpc
        intcoin_storage
        intcoin_net
        intcoin_pow
        intcoin_consensus
        intcoin_crypto
        intcoin_primitives
        intcoin_script
        Boost::unit_test_framework
)

# Include directories
target_include_directories(test_intcoin
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/src/test
)

# Boost test settings
target_compile_definitions(test_intcoin
    PRIVATE
        BOOST_TEST_DYN_LINK
)

# Register with CTest
add_test(NAME intcoin_tests COMMAND test_intcoin)

# Individual test suites - Layer 1: Crypto
add_test(NAME crypto_tests COMMAND test_intcoin --run_test=crypto_tests)
add_test(NAME dilithium5_tests COMMAND test_intcoin --run_test=crypto_tests/dilithium5_tests)
add_test(NAME kyber1024_tests COMMAND test_intcoin --run_test=crypto_tests/kyber1024_tests)
add_test(NAME sha3_256_tests COMMAND test_intcoin --run_test=crypto_tests/sha3_256_tests)
add_test(NAME chacha20poly1305_tests COMMAND test_intcoin --run_test=crypto_tests/chacha20poly1305_tests)
add_test(NAME rng_tests COMMAND test_intcoin --run_test=crypto_tests/rng_tests)

# Individual test suites - Layer 2: Data Structures
add_test(NAME uint256_tests COMMAND test_intcoin --run_test=uint256_tests)
add_test(NAME serialization_tests COMMAND test_intcoin --run_test=serialization_tests)
add_test(NAME transaction_tests COMMAND test_intcoin --run_test=transaction_tests)
add_test(NAME block_tests COMMAND test_intcoin --run_test=block_tests)
add_test(NAME script_basic_tests COMMAND test_intcoin --run_test=script_tests)
add_test(NAME layer2_integration_tests COMMAND test_intcoin --run_test=integration_tests)

# Individual test suites - Layer 3: Script Engine
add_test(NAME script_interpreter_tests COMMAND test_intcoin --run_test=script_interpreter_tests)

# Individual test suites - Layer 4: Consensus
add_test(NAME amount_tests COMMAND test_intcoin --run_test=amount_tests)
add_test(NAME consensus_params_tests COMMAND test_intcoin --run_test=consensus_params_tests)
add_test(NAME tx_validation_tests COMMAND test_intcoin --run_test=tx_validation_tests)
add_test(NAME block_validation_tests COMMAND test_intcoin --run_test=block_validation_tests)
add_test(NAME pow_tests COMMAND test_intcoin --run_test=pow_tests)
add_test(NAME difficulty_tests COMMAND test_intcoin --run_test=difficulty_tests)
add_test(NAME validation_state_tests COMMAND test_intcoin --run_test=validation_state_tests)
add_test(NAME consensus_integration_tests COMMAND test_intcoin --run_test=consensus_integration_tests)

# Individual test suites - Layer 5: Network
add_test(NAME protocol_tests COMMAND test_intcoin --run_test=protocol_tests)
add_test(NAME netaddress_tests COMMAND test_intcoin --run_test=netaddress_tests)
add_test(NAME netmessage_tests COMMAND test_intcoin --run_test=netmessage_tests)
add_test(NAME netparams_tests COMMAND test_intcoin --run_test=netparams_tests)
add_test(NAME banman_tests COMMAND test_intcoin --run_test=banman_tests)

# Individual test suites - Layer 6: Transport & Connection
add_test(NAME transport_tests COMMAND test_intcoin --run_test=transport_tests)
add_test(NAME peer_tests COMMAND test_intcoin --run_test=peer_tests)
add_test(NAME connman_tests COMMAND test_intcoin --run_test=connman_tests)

# Set test properties
set_tests_properties(intcoin_tests PROPERTIES
    TIMEOUT 300
    LABELS "all"
)

set_tests_properties(crypto_tests dilithium5_tests kyber1024_tests sha3_256_tests chacha20poly1305_tests rng_tests PROPERTIES
    LABELS "crypto"
)

set_tests_properties(uint256_tests serialization_tests transaction_tests block_tests script_basic_tests layer2_integration_tests PROPERTIES
    LABELS "primitives"
)

set_tests_properties(script_interpreter_tests PROPERTIES
    LABELS "script"
)

set_tests_properties(amount_tests consensus_params_tests tx_validation_tests block_validation_tests pow_tests difficulty_tests validation_state_tests consensus_integration_tests PROPERTIES
    LABELS "consensus"
)

set_tests_properties(protocol_tests netaddress_tests netmessage_tests netparams_tests banman_tests PROPERTIES
    LABELS "net"
)

set_tests_properties(transport_tests peer_tests connman_tests PROPERTIES
    LABELS "transport"
)

# Individual test suites - Layer 7: Storage
add_test(NAME storage_tests COMMAND test_intcoin --run_test=storage_tests)
add_test(NAME db_tests COMMAND test_intcoin --run_test=storage_tests/db_tests)
add_test(NAME blockstore_tests COMMAND test_intcoin --run_test=storage_tests/blockstore_tests)
add_test(NAME utxo_tests COMMAND test_intcoin --run_test=storage_tests/utxo_tests)
add_test(NAME chainstate_tests COMMAND test_intcoin --run_test=storage_tests/chainstate_tests)

set_tests_properties(storage_tests db_tests blockstore_tests utxo_tests chainstate_tests PROPERTIES
    LABELS "storage"
)

# Individual test suites - Layer 8: RPC
add_test(NAME rpc_tests COMMAND test_intcoin --run_test=rpc_tests)
add_test(NAME json_value_tests COMMAND test_intcoin --run_test=rpc_tests/json_value_tests)
add_test(NAME jsonrpc_tests COMMAND test_intcoin --run_test=rpc_tests/jsonrpc_tests)
add_test(NAME rpc_server_tests COMMAND test_intcoin --run_test=rpc_tests/rpc_server_tests)
add_test(NAME control_rpc_tests COMMAND test_intcoin --run_test=rpc_tests/control_rpc_tests)

set_tests_properties(rpc_tests json_value_tests jsonrpc_tests rpc_server_tests control_rpc_tests PROPERTIES
    LABELS "rpc"
)

# Individual test suites - Layer 9: Mining
add_test(NAME mining_tests COMMAND test_intcoin --run_test=mining_tests)
add_test(NAME coinbase_tests COMMAND test_intcoin --run_test=mining_tests/coinbase_tests)
add_test(NAME block_template_tests COMMAND test_intcoin --run_test=mining_tests/block_template_tests)
add_test(NAME mining_result_tests COMMAND test_intcoin --run_test=mining_tests/mining_result_tests)
add_test(NAME template_generator_tests COMMAND test_intcoin --run_test=mining_tests/template_generator_tests)
add_test(NAME miner_tests COMMAND test_intcoin --run_test=mining_tests/miner_tests)

set_tests_properties(mining_tests coinbase_tests block_template_tests mining_result_tests template_generator_tests miner_tests PROPERTIES
    LABELS "mining"
)

# Layer 10: Qt GUI tests (conditional on Qt6)
find_package(Qt6 COMPONENTS Core QUIET)
if(Qt6_FOUND)
    add_executable(test_intcoin_qt qt_tests.cpp)

    target_link_libraries(test_intcoin_qt
        PRIVATE
            intcoin_qt
            Qt6::Core
            Boost::unit_test_framework
    )

    target_include_directories(test_intcoin_qt
        PRIVATE
            ${CMAKE_SOURCE_DIR}/src
            ${CMAKE_SOURCE_DIR}/src/test
    )

    target_compile_definitions(test_intcoin_qt
        PRIVATE
            BOOST_TEST_DYN_LINK
    )

    add_test(NAME qt_tests COMMAND test_intcoin_qt)
    add_test(NAME unit_display_tests COMMAND test_intcoin_qt --run_test=qt_tests/unit_display_tests)
    add_test(NAME qt_amount_tests COMMAND test_intcoin_qt --run_test=qt_tests/amount_tests)
    add_test(NAME guiutil_tests COMMAND test_intcoin_qt --run_test=qt_tests/guiutil_tests)
    add_test(NAME transaction_record_tests COMMAND test_intcoin_qt --run_test=qt_tests/transaction_record_tests)
    add_test(NAME address_model_tests COMMAND test_intcoin_qt --run_test=qt_tests/address_model_tests)
    add_test(NAME transaction_model_tests COMMAND test_intcoin_qt --run_test=qt_tests/transaction_model_tests)
    add_test(NAME platform_style_tests COMMAND test_intcoin_qt --run_test=qt_tests/platform_style_tests)
    add_test(NAME gui_constants_tests COMMAND test_intcoin_qt --run_test=qt_tests/gui_constants_tests)

    set_tests_properties(qt_tests unit_display_tests qt_amount_tests guiutil_tests transaction_record_tests address_model_tests transaction_model_tests platform_style_tests gui_constants_tests PROPERTIES
        LABELS "qt"
    )
endif()
