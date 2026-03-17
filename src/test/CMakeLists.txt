# INTcoin Unit Tests

# Test sources
set(TEST_SOURCES
    # Layer 1: Crypto tests
    crypto_tests.cpp
    crypto_security_tests.cpp

    # Layer 2: Data structure tests
    primitives_tests.cpp
    merkle_tests.cpp

    # Layer 3: Script Engine tests
    script_tests.cpp

    # Layer 4: Consensus tests
    consensus_tests.cpp

    # Mempool tests
    mempool_tests.cpp
    mempool_limits_tests.cpp
    cluster_tests.cpp

    # Layer 5 & 6: Network & Transport tests
    net_tests.cpp
    banman_tests.cpp

    # Sync & IBD tests
    sync_tests.cpp

    # Single-peer IBD sync tests
    sync_peer_tests.cpp

    # BIP-130 (Direct Headers Announcement) tests
    bip130_tests.cpp

    # IBD blocking behavior tests
    ibd_blocking_tests.cpp

    # IBD-aware storage optimizations tests
    ibd_optimizations_tests.cpp

    # Layer 7: Storage tests
    storage_tests.cpp

    # Layer 8: RPC tests
    rpc_tests.cpp
    rpc_cookie_tests.cpp
    rpc_util_tests.cpp

    # Layer 9: Mining tests
    mining_tests.cpp

    # Wallet tests
    wallet_tests.cpp
    coincontrol_tests.cpp
    coinselection_tests.cpp
    wallet_fees_tests.cpp

    # HD Chain tests (BIP-32)
    hdchain_tests.cpp

    # Descriptor tests (BIP-380)
    descriptor_tests.cpp

    # PST (Partially Signed Transaction) tests
    pst_tests.cpp

    # BSMS (BIP-128/BIP-129 Secure Multisig Setup) tests
    bsms_tests.cpp

    # Timelock Recovery (BIP-128) tests
    timelock_recovery_tests.cpp

    # Node tests
    node_tests.cpp

    # CLI tests
    cli_tests.cpp

    # Phase 5 & 6: RPC Wallet, Mempool, Mining tests
    rpc_wallet_tests.cpp

    # Fork protection tests
    fork_tests.cpp

    # Explorer tests
    explorer_tests.cpp
    explorer_security_tests.cpp

    # Block filter tests (BIP 157/158)
    blockfilter_tests.cpp

    # PoW tests
    pow_tests.cpp

    # Version bits cache tests
    versionbits_cache_tests.cpp

    # Logging tests
    logging_tests.cpp

    # Util tests (config, etc.)
    util_tests.cpp
    util_enhanced_tests.cpp

    # Security tests
    security_tests.cpp

    # Script security tests
    script_security_tests.cpp

    # Primitives security tests
    primitives_security_tests.cpp

    # P2P networking tests
    p2p_tests.cpp

    # VERSION/VERACK handshake tests
    handshake_tests.cpp

    # Network security tests
    net_security_tests.cpp

    # Netbase, permissions, and addrdb tests
    netbase_tests.cpp

    # Privacy networks (I2P, Tor, CJDNS) tests
    privacy_net_tests.cpp

    # PCP (Port Control Protocol) tests
    pcp_tests.cpp

    # Self-connection detection tests
    selfconn_tests.cpp

    # Transaction request tracker tests
    txrequest_tests.cpp

    # ASMAP (Autonomous System mapping) tests
    asmap_tests.cpp

    # Policy tests (CFeeRate, RBF, packages)
    policy_tests.cpp
    packages_tests.cpp

    # Checkqueue tests
    checkqueue_tests.cpp

    # CuckooCache tests
    cuckoocache_tests.cpp

    # UTXO Snapshot tests
    utxo_snapshot_tests.cpp
)

# Create test executable
add_executable(test_intcoin ${TEST_SOURCES})

# Link libraries
target_link_libraries(test_intcoin
    PRIVATE
        intcoin_node
        intcoin_explorer
        intcoin_blockfilter
        intcoin_sync
        intcoin_wallet
        intcoin_pst
        intcoin_mining
        intcoin_rpc
        intcoin_storage
        intcoin_mempool
        intcoin_net
        intcoin_pow
        intcoin_consensus
        intcoin_crypto
        intcoin_primitives
        intcoin_script
        intcoin_util
        intcoin_policy
        Boost::unit_test_framework
)

# Include directories
target_include_directories(test_intcoin
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/src/test
)

# Boost test settings - use static library mode
target_compile_definitions(test_intcoin
    PRIVATE
        $<$<NOT:$<BOOL:${BUILD_SHARED_LIBS}>>:BOOST_TEST_NO_LIB>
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
add_test(NAME crypto_security_tests COMMAND test_intcoin --run_test=crypto_security_tests)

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

# Sync & IBD tests
add_test(NAME ibd_tests COMMAND test_intcoin --run_test=ibd_tests)
add_test(NAME headerchain_tests COMMAND test_intcoin --run_test=headerchain_tests)
add_test(NAME syncman_tests COMMAND test_intcoin --run_test=syncman_tests)
add_test(NAME sync_peer_tests COMMAND test_intcoin --run_test=sync_peer_tests)
add_test(NAME sync_peer_selection_tests COMMAND test_intcoin --run_test=sync_peer_tests/sync_peer_selection_*)
add_test(NAME sync_peer_failover_tests COMMAND test_intcoin --run_test=sync_peer_tests/failover_*)
add_test(NAME bip130_tests COMMAND test_intcoin --run_test=bip130_tests)
add_test(NAME bip130_sendheaders_tests COMMAND test_intcoin --run_test=bip130_tests/sendheaders_*)
add_test(NAME bip130_announcement_tests COMMAND test_intcoin --run_test=bip130_tests/*announcement*)
add_test(NAME bip130_connectivity_tests COMMAND test_intcoin --run_test=bip130_tests/*connect*)
add_test(NAME orphanpool_tests COMMAND test_intcoin --run_test=orphanpool_tests)
add_test(NAME staletip_tests COMMAND test_intcoin --run_test=staletip_tests)
add_test(NAME headerspresync_tests COMMAND test_intcoin --run_test=headerspresync_tests)
add_test(NAME compactblock_tests COMMAND test_intcoin --run_test=compactblock_tests)

# Set test properties
set_tests_properties(intcoin_tests PROPERTIES
    TIMEOUT 300
    LABELS "all"
)

set_tests_properties(crypto_tests dilithium5_tests kyber1024_tests sha3_256_tests chacha20poly1305_tests rng_tests crypto_security_tests PROPERTIES
    LABELS "crypto"
)

# Merkle tree tests (CVE-2012-2459 mitigation)
add_test(NAME merkle_tests COMMAND test_intcoin --run_test=merkle_tests)
add_test(NAME merkle_root_tests COMMAND test_intcoin --run_test=merkle_tests/merkle_root_*)
add_test(NAME merkle_mutation_tests COMMAND test_intcoin --run_test=merkle_tests/mutation_*)
add_test(NAME merkle_path_tests COMMAND test_intcoin --run_test=merkle_tests/merkle_path_*)
add_test(NAME block_merkle_tests COMMAND test_intcoin --run_test=merkle_tests/block_merkle_*)

set_tests_properties(uint256_tests serialization_tests transaction_tests block_tests script_basic_tests layer2_integration_tests merkle_tests merkle_root_tests merkle_mutation_tests merkle_path_tests block_merkle_tests PROPERTIES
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

# VERSION/VERACK Handshake tests
add_test(NAME handshake_tests COMMAND test_intcoin --run_test=handshake_tests)

set_tests_properties(handshake_tests PROPERTIES
    LABELS "net;handshake"
)

# Enhanced sync tests
add_test(NAME staletip_enhanced_tests COMMAND test_intcoin --run_test=staletip_enhanced_tests)
add_test(NAME ibd_enhanced_tests COMMAND test_intcoin --run_test=ibd_enhanced_tests)

# IBD blocking behavior tests
add_test(NAME ibd_blocking_tests COMMAND test_intcoin --run_test=ibd_blocking_tests)
add_test(NAME ibd_state_detection COMMAND test_intcoin --run_test=ibd_blocking_tests/ibd_state_detection)
add_test(NAME ibd_chain_work_requirement COMMAND test_intcoin --run_test=ibd_blocking_tests/ibd_chain_work_requirement)
add_test(NAME ibd_no_reentry COMMAND test_intcoin --run_test=ibd_blocking_tests/ibd_no_reentry)
add_test(NAME ibd_message_processing_tests COMMAND test_intcoin --run_test=ibd_message_processing_tests)
add_test(NAME ibd_fee_filter_tests COMMAND test_intcoin --run_test=ibd_fee_filter_tests)
add_test(NAME ibd_rpc_blocking_tests COMMAND test_intcoin --run_test=ibd_rpc_blocking_tests)
add_test(NAME ibd_fee_estimation_tests COMMAND test_intcoin --run_test=ibd_fee_estimation_tests)
add_test(NAME ibd_peer_behavior_tests COMMAND test_intcoin --run_test=ibd_peer_behavior_tests)
add_test(NAME ibd_edge_cases COMMAND test_intcoin --run_test=ibd_edge_cases)

set_tests_properties(ibd_tests headerchain_tests syncman_tests sync_peer_tests sync_peer_selection_tests sync_peer_failover_tests bip130_tests bip130_sendheaders_tests bip130_announcement_tests bip130_connectivity_tests orphanpool_tests staletip_tests headerspresync_tests compactblock_tests staletip_enhanced_tests ibd_enhanced_tests ibd_blocking_tests ibd_state_detection ibd_chain_work_requirement ibd_no_reentry ibd_message_processing_tests ibd_fee_filter_tests ibd_rpc_blocking_tests ibd_fee_estimation_tests ibd_peer_behavior_tests ibd_edge_cases PROPERTIES
    LABELS "sync"
)

# IBD-aware storage optimization tests
add_test(NAME ibd_optimizations_tests COMMAND test_intcoin --run_test=ibd_optimizations_tests)
add_test(NAME cache_allocation_tests COMMAND test_intcoin --run_test=ibd_optimizations_tests/cache_allocation_tests)
add_test(NAME pruning_buffer_tests COMMAND test_intcoin --run_test=ibd_optimizations_tests/pruning_buffer_tests)
add_test(NAME chainstate_cache_tests COMMAND test_intcoin --run_test=ibd_optimizations_tests/chainstate_cache_tests)
add_test(NAME blockstore_ibd_tests COMMAND test_intcoin --run_test=ibd_optimizations_tests/blockstore_ibd_tests)
add_test(NAME rebalancing_tests COMMAND test_intcoin --run_test=ibd_optimizations_tests/rebalancing_tests)

set_tests_properties(ibd_optimizations_tests cache_allocation_tests pruning_buffer_tests chainstate_cache_tests blockstore_ibd_tests rebalancing_tests PROPERTIES
    LABELS "storage;sync"
)

# Individual test suites - Layer 7: Storage
add_test(NAME storage_tests COMMAND test_intcoin --run_test=storage_tests)
add_test(NAME db_tests COMMAND test_intcoin --run_test=storage_tests/db_tests)
add_test(NAME blockstore_tests COMMAND test_intcoin --run_test=storage_tests/blockstore_tests)
add_test(NAME utxo_tests COMMAND test_intcoin --run_test=storage_tests/utxo_tests)
add_test(NAME chainstate_tests COMMAND test_intcoin --run_test=storage_tests/chainstate_tests)

# LevelDB-specific tests (conditional)
if(USE_LEVELDB)
    add_test(NAME leveldb_tests COMMAND test_intcoin --run_test=storage_tests/db_tests/leveldb*)
    set_tests_properties(leveldb_tests PROPERTIES LABELS "storage;leveldb")
endif()

set_tests_properties(storage_tests db_tests blockstore_tests utxo_tests chainstate_tests PROPERTIES
    LABELS "storage"
)

# Mempool tests
add_test(NAME mempool_tests COMMAND test_intcoin --run_test=mempool_tests)
add_test(NAME mempool_basic_tests COMMAND test_intcoin --run_test=mempool_tests/basic_tests)
add_test(NAME mempool_fee_tests COMMAND test_intcoin --run_test=mempool_tests/fee_sorting_tests)
add_test(NAME mempool_ancestor_tests COMMAND test_intcoin --run_test=mempool_tests/ancestor_tests)
add_test(NAME mempool_rbf_tests COMMAND test_intcoin --run_test=mempool_tests/rbf_tests)
add_test(NAME mempool_block_tests COMMAND test_intcoin --run_test=mempool_tests/block_tests)
add_test(NAME mempool_stats_tests COMMAND test_intcoin --run_test=mempool_tests/stats_tests)
add_test(NAME mempool_limits_tests COMMAND test_intcoin --run_test=mempool_tests/limits_tests)
add_test(NAME mempool_callback_tests COMMAND test_intcoin --run_test=mempool_tests/callback_tests)

set_tests_properties(mempool_tests mempool_basic_tests mempool_fee_tests mempool_ancestor_tests mempool_rbf_tests mempool_block_tests mempool_stats_tests mempool_limits_tests mempool_callback_tests PROPERTIES
    LABELS "mempool"
)

# Cluster mempool limits tests (separate test file)
add_test(NAME cluster_limits_tests COMMAND test_intcoin --run_test=mempool_limits_tests)
add_test(NAME cluster_limits_struct_tests COMMAND test_intcoin --run_test=mempool_limits_tests/limits_struct_tests)
add_test(NAME cluster_tests COMMAND test_intcoin --run_test=mempool_limits_tests/cluster_tests)
add_test(NAME cluster_manager_tests COMMAND test_intcoin --run_test=mempool_limits_tests/cluster_manager_tests)
add_test(NAME cluster_utility_tests COMMAND test_intcoin --run_test=mempool_limits_tests/utility_tests)
add_test(NAME cluster_integration_tests COMMAND test_intcoin --run_test=mempool_limits_tests/integration_tests)

set_tests_properties(cluster_limits_tests cluster_limits_struct_tests cluster_tests cluster_manager_tests cluster_utility_tests cluster_integration_tests PROPERTIES
    LABELS "mempool;cluster"
)

# Cluster splitting and merging tests (dedicated cluster_tests.cpp)
add_test(NAME cluster_splitting_tests COMMAND test_intcoin --run_test=cluster_tests)
add_test(NAME cluster_basic_tests COMMAND test_intcoin --run_test=cluster_tests/basic_cluster_tests)
add_test(NAME cluster_manager_basic_tests COMMAND test_intcoin --run_test=cluster_tests/cluster_manager_tests)
add_test(NAME cluster_split_tests COMMAND test_intcoin --run_test=cluster_tests/cluster_splitting_tests)
add_test(NAME cluster_merge_tests COMMAND test_intcoin --run_test=cluster_tests/cluster_merging_tests)
add_test(NAME cluster_edge_tests COMMAND test_intcoin --run_test=cluster_tests/edge_case_tests)
add_test(NAME cluster_cpfp_tests COMMAND test_intcoin --run_test=cluster_tests/cpfp_tests)
add_test(NAME cluster_utility_fn_tests COMMAND test_intcoin --run_test=cluster_tests/utility_tests)

set_tests_properties(cluster_splitting_tests cluster_basic_tests cluster_manager_basic_tests cluster_split_tests cluster_merge_tests cluster_edge_tests cluster_cpfp_tests cluster_utility_fn_tests PROPERTIES
    LABELS "mempool;cluster"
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

# RPC Cookie Authentication tests
add_test(NAME rpc_cookie_tests COMMAND test_intcoin --run_test=rpc_cookie_tests)
add_test(NAME cookie_generation_tests COMMAND test_intcoin --run_test=rpc_cookie_tests/cookie_generation_tests)
add_test(NAME cookie_reading_tests COMMAND test_intcoin --run_test=rpc_cookie_tests/cookie_reading_tests)
add_test(NAME cookie_deletion_tests COMMAND test_intcoin --run_test=rpc_cookie_tests/cookie_deletion_tests)
add_test(NAME cookie_auth_tests COMMAND test_intcoin --run_test=rpc_cookie_tests/cookie_auth_tests)
add_test(NAME server_cookie_integration_tests COMMAND test_intcoin --run_test=rpc_cookie_tests/server_cookie_integration_tests)

set_tests_properties(rpc_cookie_tests cookie_generation_tests cookie_reading_tests cookie_deletion_tests cookie_auth_tests server_cookie_integration_tests PROPERTIES
    LABELS "rpc;cookie"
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

# Wallet tests
add_test(NAME wallet_tests COMMAND test_intcoin --run_test=wallet_tests)
add_test(NAME ckey_tests COMMAND test_intcoin --run_test=wallet_tests/ckey_tests)
add_test(NAME cpubkey_tests COMMAND test_intcoin --run_test=wallet_tests/cpubkey_tests)
add_test(NAME hdwallet_tests COMMAND test_intcoin --run_test=wallet_tests/hdwallet_tests)
add_test(NAME destination_tests COMMAND test_intcoin --run_test=wallet_tests/destination_tests)
add_test(NAME walletdb_tests COMMAND test_intcoin --run_test=wallet_tests/walletdb_tests)
add_test(NAME txbuilder_tests COMMAND test_intcoin --run_test=wallet_tests/txbuilder_tests)

set_tests_properties(wallet_tests ckey_tests cpubkey_tests hdwallet_tests destination_tests walletdb_tests txbuilder_tests PROPERTIES
    LABELS "wallet"
)

# Coin control tests
add_test(NAME coincontrol_tests COMMAND test_intcoin --run_test=coincontrol_tests)
add_test(NAME coincontrol_basic_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_basic_tests)
add_test(NAME coincontrol_selection_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_selection_tests)
add_test(NAME coincontrol_order_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_order_tests)
add_test(NAME coincontrol_external_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_external_tests)
add_test(NAME coincontrol_weight_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_weight_tests)
add_test(NAME coincontrol_sequence_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_sequence_tests)
add_test(NAME preselected_input_tests COMMAND test_intcoin --run_test=coincontrol_tests/preselected_input_tests)
add_test(NAME coincontrol_feerate_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_feerate_tests)
add_test(NAME coincontrol_rbf_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_rbf_tests)
add_test(NAME coincontrol_depth_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_depth_tests)
add_test(NAME coincontrol_change_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_change_tests)
add_test(NAME coincontrol_reuse_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_reuse_tests)
add_test(NAME coincontrol_unsafe_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_unsafe_tests)
add_test(NAME coincontrol_tx_properties_tests COMMAND test_intcoin --run_test=coincontrol_tests/coincontrol_tx_properties_tests)

set_tests_properties(coincontrol_tests coincontrol_basic_tests coincontrol_selection_tests coincontrol_order_tests coincontrol_external_tests coincontrol_weight_tests coincontrol_sequence_tests preselected_input_tests coincontrol_feerate_tests coincontrol_rbf_tests coincontrol_depth_tests coincontrol_change_tests coincontrol_reuse_tests coincontrol_unsafe_tests coincontrol_tx_properties_tests PROPERTIES
    LABELS "wallet;coincontrol"
)

# Coin selection tests (BnB, SRD, CoinGrinder)
add_test(NAME coinselection_tests COMMAND test_intcoin --run_test=coinselection_tests)
add_test(NAME coutput_tests COMMAND test_intcoin --run_test=coinselection_tests/coutput_tests)
add_test(NAME outputgroup_tests COMMAND test_intcoin --run_test=coinselection_tests/outputgroup_tests)
add_test(NAME selectionresult_tests COMMAND test_intcoin --run_test=coinselection_tests/selectionresult_tests)
add_test(NAME waste_tests COMMAND test_intcoin --run_test=coinselection_tests/waste_tests)
add_test(NAME bnb_tests COMMAND test_intcoin --run_test=coinselection_tests/bnb_tests)
add_test(NAME srd_tests COMMAND test_intcoin --run_test=coinselection_tests/srd_tests)
add_test(NAME coingrinder_tests COMMAND test_intcoin --run_test=coinselection_tests/coingrinder_tests)
add_test(NAME coinselection_edgecase_tests COMMAND test_intcoin --run_test=coinselection_tests/edgecase_tests)
add_test(NAME eligibility_tests COMMAND test_intcoin --run_test=coinselection_tests/eligibility_tests)

set_tests_properties(coinselection_tests coutput_tests outputgroup_tests selectionresult_tests waste_tests bnb_tests srd_tests coingrinder_tests coinselection_edgecase_tests eligibility_tests PROPERTIES
    LABELS "wallet;coinselection"
)

# Wallet fees tests
add_test(NAME wallet_fees_tests COMMAND test_intcoin --run_test=wallet_fees_tests)
add_test(NAME wallet_fee_reason_tests COMMAND test_intcoin --run_test=wallet_fees_tests/fee_reason_tests)
add_test(NAME wallet_fee_calculation_tests COMMAND test_intcoin --run_test=wallet_fees_tests/fee_calculation_tests)
add_test(NAME wallet_fee_settings_tests COMMAND test_intcoin --run_test=wallet_fees_tests/wallet_fee_settings_tests)
add_test(NAME wallet_get_required_fee_tests COMMAND test_intcoin --run_test=wallet_fees_tests/get_required_fee_tests)
add_test(NAME wallet_get_minimum_fee_tests COMMAND test_intcoin --run_test=wallet_fees_tests/get_minimum_fee_tests)
add_test(NAME wallet_get_minimum_fee_rate_tests COMMAND test_intcoin --run_test=wallet_fees_tests/get_minimum_fee_rate_tests)
add_test(NAME wallet_get_discard_rate_tests COMMAND test_intcoin --run_test=wallet_fees_tests/get_discard_rate_tests)
add_test(NAME wallet_fee_limit_tests COMMAND test_intcoin --run_test=wallet_fees_tests/fee_limit_tests)
add_test(NAME wallet_dust_threshold_tests COMMAND test_intcoin --run_test=wallet_fees_tests/dust_threshold_tests)
add_test(NAME wallet_default_fee_estimation_tests COMMAND test_intcoin --run_test=wallet_fees_tests/default_fee_estimation_tests)
add_test(NAME wallet_fee_constants_tests COMMAND test_intcoin --run_test=wallet_fees_tests/constants_tests)

set_tests_properties(wallet_fees_tests wallet_fee_reason_tests wallet_fee_calculation_tests wallet_fee_settings_tests wallet_get_required_fee_tests wallet_get_minimum_fee_tests wallet_get_minimum_fee_rate_tests wallet_get_discard_rate_tests wallet_fee_limit_tests wallet_dust_threshold_tests wallet_default_fee_estimation_tests wallet_fee_constants_tests PROPERTIES
    LABELS "wallet;fees"
)

# Node tests
add_test(NAME node_tests COMMAND test_intcoin --run_test=node_tests)
add_test(NAME netprocessing_tests COMMAND test_intcoin --run_test=netprocessing_tests)

set_tests_properties(node_tests netprocessing_tests PROPERTIES
    LABELS "node"
)

# UTXO Snapshot tests
add_test(NAME utxo_snapshot_tests COMMAND test_intcoin --run_test=utxo_snapshot_tests)
add_test(NAME assumeutxo_hash_tests COMMAND test_intcoin --run_test=utxo_snapshot_tests/assumeutxo_hash_*)
add_test(NAME assumeutxo_data_tests COMMAND test_intcoin --run_test=utxo_snapshot_tests/assumeutxo_data_*)
add_test(NAME snapshot_metadata_tests COMMAND test_intcoin --run_test=utxo_snapshot_tests/snapshot_metadata_*)
add_test(NAME snapshot_file_tests COMMAND test_intcoin --run_test=utxo_snapshot_tests/*blockhash* --run_test=utxo_snapshot_tests/*chainstate*)
add_test(NAME snapshot_validation_tests COMMAND test_intcoin --run_test=utxo_snapshot_tests/validate_*)

set_tests_properties(utxo_snapshot_tests assumeutxo_hash_tests assumeutxo_data_tests snapshot_metadata_tests snapshot_file_tests snapshot_validation_tests PROPERTIES
    LABELS "node;snapshot"
)

# CLI tests
add_test(NAME cli_tests COMMAND test_intcoin --run_test=cli_tests)
add_test(NAME jsonrpc_client_tests COMMAND test_intcoin --run_test=jsonrpc_client_tests)

set_tests_properties(cli_tests jsonrpc_client_tests PROPERTIES
    LABELS "cli"
)

# Phase 5 & 6: Wallet, Mempool, Raw Transaction, Mining RPC tests
add_test(NAME rpc_wallet_tests COMMAND test_intcoin --run_test=rpc_wallet_tests)
add_test(NAME rpc_mempool_tests COMMAND test_intcoin --run_test=rpc_mempool_tests)
add_test(NAME rpc_rawtransaction_tests COMMAND test_intcoin --run_test=rpc_rawtransaction_tests)
add_test(NAME rpc_mining_tests COMMAND test_intcoin --run_test=rpc_mining_tests)

set_tests_properties(rpc_wallet_tests rpc_mempool_tests rpc_rawtransaction_tests rpc_mining_tests PROPERTIES
    LABELS "rpc"
)

# Fork protection tests
add_test(NAME fork_tests COMMAND test_intcoin --run_test=fork_tests)
add_test(NAME fork_checkpoint_tests COMMAND test_intcoin --run_test=fork_tests/fork_protection_checkpoints)
add_test(NAME fork_reorg_tests COMMAND test_intcoin --run_test=fork_tests/fork_protection_*)

set_tests_properties(fork_tests fork_checkpoint_tests fork_reorg_tests PROPERTIES
    LABELS "consensus;fork"
)

# Explorer tests
add_test(NAME explorer_tests COMMAND test_intcoin --run_test=explorer_tests)

set_tests_properties(explorer_tests PROPERTIES
    LABELS "explorer"
)

# Block filter tests (BIP 157/158)
add_test(NAME blockfilter_tests COMMAND test_intcoin --run_test=blockfilter_tests)
add_test(NAME gcs_tests COMMAND test_intcoin --run_test=blockfilter_tests/gcs_*)
add_test(NAME block_filter_index_tests COMMAND test_intcoin --run_test=blockfilter_tests/block_filter_index_*)

set_tests_properties(blockfilter_tests gcs_tests block_filter_index_tests PROPERTIES
    LABELS "blockfilter"
)

# PoW subtests (pow_tests already added in consensus tests section)
add_test(NAME sha3_pow_tests COMMAND test_intcoin --run_test=pow_tests/sha3_pow_*)
add_test(NAME randomx_pow_tests COMMAND test_intcoin --run_test=pow_tests/randomx_pow_*)
add_test(NAME global_pow_tests COMMAND test_intcoin --run_test=pow_tests/global_pow_*)

set_tests_properties(sha3_pow_tests randomx_pow_tests global_pow_tests PROPERTIES
    LABELS "pow"
)

# Version bits cache tests
add_test(NAME versionbits_cache_tests COMMAND test_intcoin --run_test=versionbits_cache_tests)

set_tests_properties(versionbits_cache_tests PROPERTIES
    LABELS "consensus;versionbits"
)

# Logging tests
add_test(NAME logging_tests COMMAND test_intcoin --run_test=logging_tests)

set_tests_properties(logging_tests PROPERTIES
    LABELS "util;logging"
)

# Config tests
add_test(NAME config_tests COMMAND test_intcoin --run_test=config_tests)
add_test(NAME mempool_persistence_tests COMMAND test_intcoin --run_test=mempool_persistence_tests)

set_tests_properties(config_tests mempool_persistence_tests PROPERTIES
    LABELS "util;node"
)

# Util enhanced tests (Result, FeeFrac, Overflow, FastRange)
add_test(NAME result_tests COMMAND test_intcoin --run_test=result_tests)
add_test(NAME feefrac_tests COMMAND test_intcoin --run_test=feefrac_tests)
add_test(NAME overflow_tests COMMAND test_intcoin --run_test=overflow_tests)
add_test(NAME fastrange_tests COMMAND test_intcoin --run_test=fastrange_tests)

set_tests_properties(result_tests feefrac_tests overflow_tests fastrange_tests PROPERTIES
    LABELS "util"
)

# Checkqueue tests
add_test(NAME checkqueue_tests COMMAND test_intcoin --run_test=checkqueue_tests)
add_test(NAME checkqueue_basic_tests COMMAND test_intcoin --run_test=checkqueue_tests/basic_tests)
add_test(NAME checkqueue_threading_tests COMMAND test_intcoin --run_test=checkqueue_tests/threading_tests)
add_test(NAME checkqueue_control_tests COMMAND test_intcoin --run_test=checkqueue_tests/control_tests)
add_test(NAME checkqueue_error_tests COMMAND test_intcoin --run_test=checkqueue_tests/error_handling_tests)
add_test(NAME checkqueue_lifecycle_tests COMMAND test_intcoin --run_test=checkqueue_tests/lifecycle_tests)

set_tests_properties(checkqueue_tests checkqueue_basic_tests checkqueue_threading_tests checkqueue_control_tests checkqueue_error_tests checkqueue_lifecycle_tests PROPERTIES
    LABELS "util;checkqueue"
    TIMEOUT 60
)

# CuckooCache tests
add_test(NAME cuckoocache_tests COMMAND test_intcoin --run_test=cuckoocache_tests)
add_test(NAME cuckoocache_basic_tests COMMAND test_intcoin --run_test=cuckoocache_tests/basic_*)
add_test(NAME cuckoocache_eviction_tests COMMAND test_intcoin --run_test=cuckoocache_tests/*eviction*)
add_test(NAME cuckoocache_thread_tests COMMAND test_intcoin --run_test=cuckoocache_tests/concurrent_*)
add_test(NAME cuckoocache_memory_tests COMMAND test_intcoin --run_test=cuckoocache_tests/memory_*)
add_test(NAME cuckoocache_bitflags_tests COMMAND test_intcoin --run_test=cuckoocache_tests/bit_packed_*)

set_tests_properties(cuckoocache_tests cuckoocache_basic_tests cuckoocache_eviction_tests cuckoocache_thread_tests cuckoocache_memory_tests cuckoocache_bitflags_tests PROPERTIES
    LABELS "util;cuckoocache"
)

# Security tests
add_test(NAME security_tests COMMAND test_intcoin --run_test=security_tests)
add_test(NAME signature_safety_tests COMMAND test_intcoin --run_test=security_tests/signature_safety_*)
add_test(NAME memory_safety_tests COMMAND test_intcoin --run_test=security_tests/memory_safety_*)
add_test(NAME dos_protection_tests COMMAND test_intcoin --run_test=security_tests/dos_protection_*)

set_tests_properties(security_tests signature_safety_tests memory_safety_tests dos_protection_tests PROPERTIES
    LABELS "security"
)

# Script/Primitives security tests
add_test(NAME script_security_tests COMMAND test_intcoin --run_test=script_security_tests)
add_test(NAME primitives_security_tests COMMAND test_intcoin --run_test=primitives_security_tests)

set_tests_properties(script_security_tests primitives_security_tests PROPERTIES
    LABELS "security;primitives"
)

# P2P networking tests
add_test(NAME p2p_tests COMMAND test_intcoin --run_test=p2p_tests)
add_test(NAME base32_tests COMMAND test_intcoin --run_test=p2p_tests/base32_*)
add_test(NAME tor_i2p_tests COMMAND test_intcoin --run_test=p2p_tests/tor_i2p_*)
add_test(NAME bloom_filter_tests COMMAND test_intcoin --run_test=p2p_tests/bloom_filter_*)
add_test(NAME peer_eviction_tests COMMAND test_intcoin --run_test=p2p_tests/peer_eviction_*)
add_test(NAME socket_tests COMMAND test_intcoin --run_test=p2p_tests/socket_*)
add_test(NAME netaddr_tests COMMAND test_intcoin --run_test=p2p_tests/netaddr_*)

set_tests_properties(p2p_tests base32_tests tor_i2p_tests bloom_filter_tests peer_eviction_tests socket_tests netaddr_tests PROPERTIES
    LABELS "p2p"
)

# Network security tests
add_test(NAME net_security_tests COMMAND test_intcoin --run_test=net_security_tests)

set_tests_properties(net_security_tests PROPERTIES
    LABELS "net;security"
)

# Netbase, permissions, and addrdb tests
add_test(NAME netbase_tests COMMAND test_intcoin --run_test=netbase_tests)
add_test(NAME net_permissions_tests COMMAND test_intcoin --run_test=net_permissions_tests)
add_test(NAME addrdb_tests COMMAND test_intcoin --run_test=addrdb_tests)

set_tests_properties(netbase_tests net_permissions_tests addrdb_tests PROPERTIES
    LABELS "net"
)

# Privacy network tests (I2P, Tor, CJDNS)
add_test(NAME privacy_net_tests COMMAND test_intcoin --run_test=privacy_net_tests)
add_test(NAME i2p_tests COMMAND test_intcoin --run_test=privacy_net_tests/i2p_*)
add_test(NAME tor_control_tests COMMAND test_intcoin --run_test=privacy_net_tests/tor_*)
add_test(NAME cjdns_tests COMMAND test_intcoin --run_test=privacy_net_tests/cjdns_*)

set_tests_properties(privacy_net_tests i2p_tests tor_control_tests cjdns_tests PROPERTIES
    LABELS "net;privacy"
)

# PCP (Port Control Protocol) tests
add_test(NAME pcp_tests COMMAND test_intcoin --run_test=pcp_tests)
add_test(NAME pcp_constants_tests COMMAND test_intcoin --run_test=pcp_tests/pcp_constants)
add_test(NAME pcp_nonce_tests COMMAND test_intcoin --run_test=pcp_tests/generate_nonce)
add_test(NAME pcp_client_tests COMMAND test_intcoin --run_test=pcp_tests/client_*)

set_tests_properties(pcp_tests pcp_constants_tests pcp_nonce_tests pcp_client_tests PROPERTIES
    LABELS "net;pcp"
)

# Self-connection detection tests
add_test(NAME selfconn_tests COMMAND test_intcoin --run_test=selfconn_tests)
add_test(NAME selfconn_loopback_tests COMMAND test_intcoin --run_test=selfconn_tests/loopback_*)
add_test(NAME selfconn_local_tests COMMAND test_intcoin --run_test=selfconn_tests/local_*)
add_test(NAME selfconn_islocal_tests COMMAND test_intcoin --run_test=selfconn_tests/is_local_*)
add_test(NAME selfconn_outbound_tests COMMAND test_intcoin --run_test=selfconn_tests/should_reject_outbound_*)
add_test(NAME selfconn_nonce_tests COMMAND test_intcoin --run_test=selfconn_tests/*nonce*)
add_test(NAME selfconn_external_tests COMMAND test_intcoin --run_test=selfconn_tests/external_*)
add_test(NAME selfconn_peer_consensus_tests COMMAND test_intcoin --run_test=selfconn_tests/peer_reported_*)

set_tests_properties(selfconn_tests selfconn_loopback_tests selfconn_local_tests selfconn_islocal_tests selfconn_outbound_tests selfconn_nonce_tests selfconn_external_tests selfconn_peer_consensus_tests PROPERTIES
    LABELS "net;selfconn"
)

# Transaction request tracker tests
add_test(NAME txrequest_tests COMMAND test_intcoin --run_test=txrequest_tests)
add_test(NAME txrequest_basic_tests COMMAND test_intcoin --run_test=txrequest_tests/txrequest_*)
add_test(NAME txrequest_priority_tests COMMAND test_intcoin --run_test=txrequest_tests/*priority*)
add_test(NAME txrequest_peer_tests COMMAND test_intcoin --run_test=txrequest_tests/*peer*)

set_tests_properties(txrequest_tests txrequest_basic_tests txrequest_priority_tests txrequest_peer_tests PROPERTIES
    LABELS "net;txrequest"
)

# ASMAP tests
add_test(NAME asmap_tests COMMAND test_intcoin --run_test=asmap_tests)
add_test(NAME asmap_loading_tests COMMAND test_intcoin --run_test=asmap_tests/asmap_load_*)
add_test(NAME asmap_decode_tests COMMAND test_intcoin --run_test=asmap_tests/asmap_decode_*)
add_test(NAME asmap_interpret_tests COMMAND test_intcoin --run_test=asmap_tests/asmap_interpret_*)
add_test(NAME asmap_addrman_tests COMMAND test_intcoin --run_test=asmap_tests/addrman_*)

set_tests_properties(asmap_tests asmap_loading_tests asmap_decode_tests asmap_interpret_tests asmap_addrman_tests PROPERTIES
    LABELS "net;asmap"
)

# Policy tests (CFeeRate, RBF)
add_test(NAME policy_tests COMMAND test_intcoin --run_test=policy_tests)
add_test(NAME feerate_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests)
add_test(NAME feerate_construction_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests/feerate_construction)
add_test(NAME feerate_from_fee_and_size_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests/feerate_from_fee_and_size)
add_test(NAME feerate_get_fee_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests/feerate_get_fee)
add_test(NAME feerate_comparison_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests/feerate_comparison)
add_test(NAME feerate_arithmetic_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests/feerate_arithmetic)
add_test(NAME feerate_serialization_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests/feerate_serialization*)
add_test(NAME feerate_tostring_tests COMMAND test_intcoin --run_test=policy_tests/feerate_tests/feerate_tostring)
add_test(NAME policy_rbf_tests COMMAND test_intcoin --run_test=policy_tests/rbf_tests)
add_test(NAME rbf_sequence_final_tests COMMAND test_intcoin --run_test=policy_tests/rbf_tests/rbf_sequence_final)
add_test(NAME rbf_sequence_replaceable_tests COMMAND test_intcoin --run_test=policy_tests/rbf_tests/rbf_sequence_replaceable)
add_test(NAME rbf_opt_in_empty_mempool_tests COMMAND test_intcoin --run_test=policy_tests/rbf_tests/rbf_opt_in_empty_mempool)
add_test(NAME rbf_pays_for_replacement_tests COMMAND test_intcoin --run_test=policy_tests/rbf_tests/rbf_pays_for_replacement)
add_test(NAME rbf_pays_insufficient_tests COMMAND test_intcoin --run_test=policy_tests/rbf_tests/rbf_pays_insufficient)

set_tests_properties(policy_tests feerate_tests feerate_construction_tests feerate_from_fee_and_size_tests feerate_get_fee_tests feerate_comparison_tests feerate_arithmetic_tests feerate_serialization_tests feerate_tostring_tests policy_rbf_tests rbf_sequence_final_tests rbf_sequence_replaceable_tests rbf_opt_in_empty_mempool_tests rbf_pays_for_replacement_tests rbf_pays_insufficient_tests PROPERTIES
    LABELS "policy"
)

# Package validation tests (BIP331-style)
add_test(NAME packages_tests COMMAND test_intcoin --run_test=packages_tests)
add_test(NAME packages_topo_sort_tests COMMAND test_intcoin --run_test=packages_tests/topo_sort_tests)
add_test(NAME packages_consistency_tests COMMAND test_intcoin --run_test=packages_tests/consistency_tests)
add_test(NAME packages_wellformed_tests COMMAND test_intcoin --run_test=packages_tests/wellformed_tests)
add_test(NAME packages_cwp_tests COMMAND test_intcoin --run_test=packages_tests/child_with_parents_tests)
add_test(NAME packages_cwp_tree_tests COMMAND test_intcoin --run_test=packages_tests/cwp_tree_tests)
add_test(NAME packages_hash_tests COMMAND test_intcoin --run_test=packages_tests/package_hash_tests)
add_test(NAME packages_tx_weight_tests COMMAND test_intcoin --run_test=packages_tests/tx_weight_tests)
add_test(NAME packages_hasher_tests COMMAND test_intcoin --run_test=packages_tests/hasher_tests)
add_test(NAME packages_edge_case_tests COMMAND test_intcoin --run_test=packages_tests/edge_case_tests)
add_test(NAME packages_validation_state_tests COMMAND test_intcoin --run_test=packages_tests/validation_state_tests)

set_tests_properties(packages_tests packages_topo_sort_tests packages_consistency_tests packages_wellformed_tests packages_cwp_tests packages_cwp_tree_tests packages_hash_tests packages_tx_weight_tests packages_hasher_tests packages_edge_case_tests packages_validation_state_tests PROPERTIES
    LABELS "policy;packages"
)

# PST (Partially Signed Transaction) tests
add_test(NAME pst_tests COMMAND test_intcoin --run_test=pst_tests)
add_test(NAME pst_creation_tests COMMAND test_intcoin --run_test=pst_tests/pst_creation)
add_test(NAME pst_serialization_tests COMMAND test_intcoin --run_test=pst_tests/pst_serialization_roundtrip --run_test=pst_tests/pst_base64_roundtrip --run_test=pst_tests/pst_invalid_magic)
add_test(NAME pst_merge_tests COMMAND test_intcoin --run_test=pst_tests/pst_input_merge --run_test=pst_tests/pst_merge --run_test=pst_tests/pst_combine_function)
add_test(NAME pst_analysis_tests COMMAND test_intcoin --run_test=pst_tests/pst_analysis*)
add_test(NAME pst_fee_tests COMMAND test_intcoin --run_test=pst_tests/pst_fee_*)

set_tests_properties(pst_tests pst_creation_tests pst_serialization_tests pst_merge_tests pst_analysis_tests pst_fee_tests PROPERTIES
    LABELS "wallet;pst"
)

# BSMS (BIP-128/BIP-129 Secure Multisig Setup) tests
add_test(NAME bsms_tests COMMAND test_intcoin --run_test=bsms_tests)
add_test(NAME bsms_key_record_tests COMMAND test_intcoin --run_test=bsms_tests/key_record_*)
add_test(NAME bsms_descriptor_record_tests COMMAND test_intcoin --run_test=bsms_tests/descriptor_record_*)
add_test(NAME bsms_encryption_tests COMMAND test_intcoin --run_test=bsms_tests/*encrypt* --run_test=bsms_tests/token_* --run_test=bsms_tests/*token*)
add_test(NAME bsms_multisig_config_tests COMMAND test_intcoin --run_test=bsms_tests/multisig_config_*)
add_test(NAME bsms_coordinator_tests COMMAND test_intcoin --run_test=bsms_tests/coordinator_*)
add_test(NAME bsms_signer_tests COMMAND test_intcoin --run_test=bsms_tests/signer_*)
add_test(NAME bsms_util_tests COMMAND test_intcoin --run_test=bsms_tests/util_*)
add_test(NAME bsms_workflow_tests COMMAND test_intcoin --run_test=bsms_tests/full_bsms_* --run_test=bsms_tests/encrypted_*)

set_tests_properties(bsms_tests bsms_key_record_tests bsms_descriptor_record_tests bsms_encryption_tests bsms_multisig_config_tests bsms_coordinator_tests bsms_signer_tests bsms_util_tests bsms_workflow_tests PROPERTIES
    LABELS "wallet;bsms;multisig"
)

# Timelock Recovery (BIP-128) tests
add_test(NAME timelock_recovery_tests COMMAND test_intcoin --run_test=timelock_recovery_tests)
add_test(NAME timelock_plan_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/recovery_plan_*)
add_test(NAME timelock_calculation_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/timelock_*)
add_test(NAME timelock_status_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/recovery_status_*)
add_test(NAME timelock_alert_tx_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/alert_tx_*)
add_test(NAME timelock_recovery_tx_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/recovery_tx_*)
add_test(NAME timelock_plan_manager_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/plan_manager_*)
add_test(NAME timelock_workflow_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/full_recovery_* --run_test=timelock_recovery_tests/multiple_recovery_*)
add_test(NAME timelock_edge_case_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/recovery_plan_minimum_* --run_test=timelock_recovery_tests/recovery_plan_maximum_* --run_test=timelock_recovery_tests/*dust*)
add_test(NAME timelock_version_tests COMMAND test_intcoin --run_test=timelock_recovery_tests/*version*)

set_tests_properties(timelock_recovery_tests timelock_plan_tests timelock_calculation_tests timelock_status_tests timelock_alert_tx_tests timelock_recovery_tx_tests timelock_plan_manager_tests timelock_workflow_tests timelock_edge_case_tests timelock_version_tests PROPERTIES
    LABELS "wallet;timelock;recovery"
)

# HD Chain tests (BIP-32)
add_test(NAME hdchain_tests COMMAND test_intcoin --run_test=hdchain_tests)
add_test(NAME hdpath_tests COMMAND test_intcoin --run_test=hdchain_tests/hdpath_tests)
add_test(NAME extkey_tests COMMAND test_intcoin --run_test=hdchain_tests/extkey_tests)
add_test(NAME extpubkey_tests COMMAND test_intcoin --run_test=hdchain_tests/extpubkey_tests)
add_test(NAME hdmasterkey_tests COMMAND test_intcoin --run_test=hdchain_tests/hdmasterkey_tests)
add_test(NAME fingerprint_tests COMMAND test_intcoin --run_test=hdchain_tests/fingerprint_tests)
add_test(NAME hdchain_convenience_tests COMMAND test_intcoin --run_test=hdchain_tests/convenience_tests)

set_tests_properties(hdchain_tests hdpath_tests extkey_tests extpubkey_tests hdmasterkey_tests fingerprint_tests hdchain_convenience_tests PROPERTIES
    LABELS "wallet"
)

# Descriptor tests (BIP-380)
add_test(NAME descriptor_tests COMMAND test_intcoin --run_test=descriptor_tests)
add_test(NAME descriptor_checksum_tests COMMAND test_intcoin --run_test=descriptor_tests/checksum_tests)
add_test(NAME descriptor_key_origin_tests COMMAND test_intcoin --run_test=descriptor_tests/key_origin_tests)
add_test(NAME descriptor_type_tests COMMAND test_intcoin --run_test=descriptor_tests/descriptor_type_tests)
add_test(NAME descriptor_pk_tests COMMAND test_intcoin --run_test=descriptor_tests/pk_descriptor_tests)
add_test(NAME descriptor_pkh_tests COMMAND test_intcoin --run_test=descriptor_tests/pkh_descriptor_tests)
add_test(NAME descriptor_multisig_tests COMMAND test_intcoin --run_test=descriptor_tests/multisig_descriptor_tests)
add_test(NAME descriptor_addr_tests COMMAND test_intcoin --run_test=descriptor_tests/addr_descriptor_tests)
add_test(NAME descriptor_raw_tests COMMAND test_intcoin --run_test=descriptor_tests/raw_descriptor_tests)
add_test(NAME descriptor_literal_key_tests COMMAND test_intcoin --run_test=descriptor_tests/literal_key_provider_tests)
add_test(NAME descriptor_extkey_provider_tests COMMAND test_intcoin --run_test=descriptor_tests/ext_key_provider_tests)
add_test(NAME descriptor_parsing_tests COMMAND test_intcoin --run_test=descriptor_tests/parsing_tests)
add_test(NAME descriptor_range_tests COMMAND test_intcoin --run_test=descriptor_tests/range_descriptor_tests)

set_tests_properties(descriptor_tests descriptor_checksum_tests descriptor_key_origin_tests descriptor_type_tests descriptor_pk_tests descriptor_pkh_tests descriptor_multisig_tests descriptor_addr_tests descriptor_raw_tests descriptor_literal_key_tests descriptor_extkey_provider_tests descriptor_parsing_tests descriptor_range_tests PROPERTIES
    LABELS "wallet;descriptor"
)

# Layer 10: Qt GUI tests are defined in src/qt/test/CMakeLists.txt
# See add_subdirectory(test) in src/qt/CMakeLists.txt

# Fuzz testing targets (conditional on ENABLE_FUZZING)
option(ENABLE_FUZZING "Build fuzz testing targets" OFF)
if(ENABLE_FUZZING)
    # Check for Clang (required for libFuzzer)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(WARNING "Fuzz testing requires Clang. Skipping fuzz targets.")
    else()
        # Fuzz testing infrastructure
        set(FUZZ_COMMON_SOURCES
            fuzz/fuzz.cpp
        )

        # Signature fuzz target
        add_executable(fuzz_signature
            ${FUZZ_COMMON_SOURCES}
            fuzz/fuzz_signature.cpp
        )
        target_link_libraries(fuzz_signature
            PRIVATE
                intcoin_crypto
                intcoin_primitives
        )
        target_include_directories(fuzz_signature
            PRIVATE
                ${CMAKE_SOURCE_DIR}/src
        )
        target_compile_options(fuzz_signature PRIVATE -fsanitize=fuzzer)
        target_link_options(fuzz_signature PRIVATE -fsanitize=fuzzer)

        # Deserialization fuzz target
        add_executable(fuzz_deserialize
            ${FUZZ_COMMON_SOURCES}
            fuzz/fuzz_deserialize.cpp
        )
        target_link_libraries(fuzz_deserialize
            PRIVATE
                intcoin_primitives
                intcoin_script
                intcoin_consensus
        )
        target_include_directories(fuzz_deserialize
            PRIVATE
                ${CMAKE_SOURCE_DIR}/src
        )
        target_compile_options(fuzz_deserialize PRIVATE -fsanitize=fuzzer)
        target_link_options(fuzz_deserialize PRIVATE -fsanitize=fuzzer)

        message(STATUS "Fuzz testing targets enabled")
    endif()
endif()
