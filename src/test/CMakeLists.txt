# INTcoin Unit Tests and Fuzz Targets

# =============================================================================
# Unit Tests (conditional on BUILD_TESTS)
# =============================================================================
if(BUILD_TESTS)

# Test sources (consolidated - one file per module)
set(TEST_SOURCES
    # Crypto tests (includes security tests)
    crypto_tests.cpp

    # Primitives tests (includes security tests)
    primitives_tests.cpp
    merkle_tests.cpp

    # Script Engine tests (includes security tests)
    script_tests.cpp

    # Consensus tests (includes security tests)
    consensus_tests.cpp

    # Mempool tests (includes limits, packages, txrequest, cluster tests)
    mempool_tests.cpp

    # Network tests (includes p2p, handshake, selfconn, pcp, banman, asmap, netbase, privacy tests)
    net_tests.cpp

    # Sync & IBD tests (includes sync_peer, bip130, ibd_blocking, ibd_optimizations tests)
    sync_tests.cpp

    # Storage tests (includes utxo_snapshot tests)
    storage_tests.cpp

    # RPC tests (includes rpc_wallet, rpc_cookie, rpc_util, rpc_security tests)
    rpc_tests.cpp

    # Mining tests (includes security tests)
    mining_tests.cpp

    # Wallet tests (includes fees, coincontrol, coinselection, hdchain, descriptor, bsms, security tests)
    wallet_tests.cpp

    # Payment Code (IIP-47) tests
    paymentcode_tests.cpp

    # PST (Partially Signed Transaction) tests
    pst_tests.cpp

    # Timelock Recovery (BIP-128) tests
    timelock_recovery_tests.cpp

    # Node tests
    node_tests.cpp

    # CLI tests
    cli_tests.cpp

    # Fork protection tests
    fork_tests.cpp

    # Explorer tests (includes security tests)
    explorer_tests.cpp

    # Block filter tests (BIP 157/158)
    blockfilter_tests.cpp

    # PoW tests
    pow_tests.cpp

    # Version bits cache tests
    versionbits_cache_tests.cpp

    # Escape utility tests
    escape_tests.cpp

    # Util tests (includes logging, checkqueue, cuckoocache tests)
    util_tests.cpp

    # General security tests
    security_tests.cpp

    # Policy tests (CFeeRate, RBF)
    policy_tests.cpp

    # Lightning Network tests
    lightning_tests.cpp

    # Institutional adoption tests (audit, RBAC, policy, whitelist, signers)
    institutional_tests.cpp
)

# Qt tests - only when GUI is enabled
if(BUILD_GUI AND Qt6_FOUND)
    list(APPEND TEST_SOURCES qt_tests.cpp)
endif()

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
        intcoin_lightning
        intcoin_institutional
        Boost::unit_test_framework
)

# Qt libraries required when Qt tests are enabled
if(BUILD_GUI AND Qt6_FOUND)
    target_link_libraries(test_intcoin PRIVATE intcoin_qt Qt6::Core Qt6::Widgets Qt6::Gui)
endif()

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

# =============================================================================
# Test Registration
# =============================================================================

# -----------------------------------------------------------------------------
# Module-level tests (one per consolidated test file)
# These cover all tests - no need for a separate full-suite test that times out
# -----------------------------------------------------------------------------

# Crypto module
add_test(NAME crypto_tests COMMAND test_intcoin --run_test=crypto_tests)
set_tests_properties(crypto_tests PROPERTIES LABELS "crypto")

# Primitives module
add_test(NAME primitives_tests COMMAND test_intcoin --run_test=uint256_tests --run_test=serialization_tests --run_test=transaction_tests --run_test=block_tests)
add_test(NAME merkle_tests COMMAND test_intcoin --run_test=merkle_tests)
set_tests_properties(primitives_tests merkle_tests PROPERTIES LABELS "primitives")

# Script module
add_test(NAME script_tests COMMAND test_intcoin --run_test=script_tests --run_test=script_interpreter_tests)
set_tests_properties(script_tests PROPERTIES LABELS "script")

# Consensus module
add_test(NAME consensus_tests COMMAND test_intcoin --run_test=amount_tests --run_test=consensus_params_tests --run_test=tx_validation_tests --run_test=block_validation_tests --run_test=difficulty_tests --run_test=validation_state_tests --run_test=consensus_integration_tests)
set_tests_properties(consensus_tests PROPERTIES LABELS "consensus")

# PoW tests (separate due to long runtime - RandomX init is slow)
add_test(NAME pow_tests COMMAND test_intcoin --run_test=pow_tests)
set_tests_properties(pow_tests PROPERTIES LABELS "pow" TIMEOUT 900)

# Network module
add_test(NAME net_tests COMMAND test_intcoin --run_test=protocol_tests --run_test=netaddress_tests --run_test=netmessage_tests --run_test=netparams_tests --run_test=banman_tests --run_test=transport_tests --run_test=peer_tests --run_test=connman_tests --run_test=handshake_tests --run_test=p2p_tests --run_test=selfconn_tests --run_test=pcp_tests --run_test=asmap_tests --run_test=netbase_tests --run_test=net_permissions_tests --run_test=addrdb_tests --run_test=privacy_net_tests --run_test=net_security_tests)
set_tests_properties(net_tests PROPERTIES LABELS "net")

# Sync module
add_test(NAME sync_tests COMMAND test_intcoin --run_test=ibd_tests --run_test=headerchain_tests --run_test=syncman_tests --run_test=sync_peer_tests --run_test=bip130_tests --run_test=orphanpool_tests --run_test=staletip_tests --run_test=headerspresync_tests --run_test=compactblock_tests --run_test=staletip_enhanced_tests --run_test=ibd_enhanced_tests --run_test=ibd_blocking_tests --run_test=ibd_message_processing_tests --run_test=ibd_fee_filter_tests --run_test=ibd_rpc_blocking_tests --run_test=ibd_fee_estimation_tests --run_test=ibd_peer_behavior_tests --run_test=ibd_edge_cases --run_test=ibd_optimizations_tests)
set_tests_properties(sync_tests PROPERTIES LABELS "sync")

# Storage module
add_test(NAME storage_tests COMMAND test_intcoin --run_test=storage_tests)
set_tests_properties(storage_tests PROPERTIES LABELS "storage")

# Mempool module
add_test(NAME mempool_tests COMMAND test_intcoin --run_test=mempool_tests --run_test=cluster_tests --run_test=packages_tests --run_test=txrequest_tests)
set_tests_properties(mempool_tests PROPERTIES LABELS "mempool")

# RPC module
add_test(NAME rpc_tests COMMAND test_intcoin --run_test=rpc_tests --run_test=rpc_cookie_tests)
set_tests_properties(rpc_tests PROPERTIES LABELS "rpc")

# Mining module
add_test(NAME mining_tests COMMAND test_intcoin --run_test=mining_tests)
set_tests_properties(mining_tests PROPERTIES LABELS "mining" TIMEOUT 900)

# Wallet module
add_test(NAME wallet_tests COMMAND test_intcoin --run_test=wallet_tests --run_test=coincontrol_tests --run_test=coinselection_tests --run_test=wallet_fees_tests --run_test=hdchain_tests --run_test=descriptor_tests --run_test=bsms_tests)
set_tests_properties(wallet_tests PROPERTIES LABELS "wallet")

# PST module
add_test(NAME pst_tests COMMAND test_intcoin --run_test=pst_tests)
set_tests_properties(pst_tests PROPERTIES LABELS "wallet;pst")

# Timelock recovery
add_test(NAME timelock_recovery_tests COMMAND test_intcoin --run_test=timelock_recovery_tests)
set_tests_properties(timelock_recovery_tests PROPERTIES LABELS "wallet;timelock")

# Node module
add_test(NAME node_tests COMMAND test_intcoin --run_test=node_tests --run_test=netprocessing_tests)
set_tests_properties(node_tests PROPERTIES LABELS "node")

# CLI module
add_test(NAME cli_tests COMMAND test_intcoin --run_test=cli_tests --run_test=jsonrpc_client_tests)
set_tests_properties(cli_tests PROPERTIES LABELS "cli")

# Fork protection
add_test(NAME fork_tests COMMAND test_intcoin --run_test=fork_tests)
set_tests_properties(fork_tests PROPERTIES LABELS "consensus;fork")

# Explorer module
add_test(NAME explorer_tests COMMAND test_intcoin --run_test=explorer_tests)
set_tests_properties(explorer_tests PROPERTIES LABELS "explorer")

# Block filter tests
add_test(NAME blockfilter_tests COMMAND test_intcoin --run_test=blockfilter_tests)
set_tests_properties(blockfilter_tests PROPERTIES LABELS "blockfilter")

# Version bits cache
add_test(NAME versionbits_cache_tests COMMAND test_intcoin --run_test=versionbits_cache_tests)
set_tests_properties(versionbits_cache_tests PROPERTIES LABELS "consensus;versionbits")

# Escape utility tests
add_test(NAME escape_tests COMMAND test_intcoin --run_test=escape_tests)
set_tests_properties(escape_tests PROPERTIES LABELS "util")

# Util module (includes threading tests that may be slow on resource-constrained CI)
add_test(NAME util_tests COMMAND test_intcoin --run_test=logging_tests --run_test=config_tests --run_test=mempool_persistence_tests --run_test=result_tests --run_test=feefrac_tests --run_test=overflow_tests --run_test=fastrange_tests --run_test=checkqueue_tests --run_test=cuckoocache_tests)
set_tests_properties(util_tests PROPERTIES LABELS "util" TIMEOUT 1200)

# Security tests
add_test(NAME security_tests COMMAND test_intcoin --run_test=security_tests)
set_tests_properties(security_tests PROPERTIES LABELS "security")

# Policy tests
add_test(NAME policy_tests COMMAND test_intcoin --run_test=policy_tests)
set_tests_properties(policy_tests PROPERTIES LABELS "policy")

# Lightning Network tests
add_test(NAME lightning_tests COMMAND test_intcoin --run_test=lightning_tests)
set_tests_properties(lightning_tests PROPERTIES LABELS "lightning")

# Institutional adoption tests (split for parallel execution)
add_test(NAME audit_tests COMMAND test_intcoin --run_test=audit_tests)
set_tests_properties(audit_tests PROPERTIES LABELS "institutional" TIMEOUT 120)

add_test(NAME rbac_tests COMMAND test_intcoin --run_test=rbac_tests)
set_tests_properties(rbac_tests PROPERTIES LABELS "institutional" TIMEOUT 120)

add_test(NAME policy_tests_institutional COMMAND test_intcoin --run_test=policy_tests_institutional)
set_tests_properties(policy_tests_institutional PROPERTIES LABELS "institutional" TIMEOUT 120)

add_test(NAME whitelist_tests COMMAND test_intcoin --run_test=whitelist_tests)
set_tests_properties(whitelist_tests PROPERTIES LABELS "institutional" TIMEOUT 120)

add_test(NAME externalsigner_tests COMMAND test_intcoin --run_test=externalsigner_tests)
set_tests_properties(externalsigner_tests PROPERTIES LABELS "institutional" TIMEOUT 120)

add_test(NAME institutional_integration_tests COMMAND test_intcoin --run_test=institutional_integration_tests)
set_tests_properties(institutional_integration_tests PROPERTIES LABELS "institutional" TIMEOUT 120)

endif() # BUILD_TESTS

# =============================================================================
# Fuzz testing targets (conditional on ENABLE_FUZZING)
# =============================================================================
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
        target_compile_definitions(fuzz_signature PRIVATE ENABLE_LIBFUZZER)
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
        target_compile_definitions(fuzz_deserialize PRIVATE ENABLE_LIBFUZZER)
        target_compile_options(fuzz_deserialize PRIVATE -fsanitize=fuzzer)
        target_link_options(fuzz_deserialize PRIVATE -fsanitize=fuzzer)

        message(STATUS "Fuzz testing targets enabled")
    endif()
endif()

# =============================================================================
# JUnit XML Test Output Support
# =============================================================================
# To generate JUnit XML reports for CI systems:
#   ctest --output-junit test_results.xml
#
# For Boost.Test native JUnit output:
#   ./bin/test_intcoin --log_format=JUNIT --log_sink=test_results.xml
#
# Custom target for JUnit XML output
if(BUILD_TESTS)
    add_custom_target(test-junit
        COMMAND ${CMAKE_CTEST_COMMAND} --output-junit ${CMAKE_BINARY_DIR}/test_results.xml --output-on-failure
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Running tests with JUnit XML output"
        DEPENDS test_intcoin
    )

    # Alternative: Direct Boost.Test JUnit output with more detail
    add_custom_target(test-junit-boost
        COMMAND $<TARGET_FILE:test_intcoin>
            --log_format=JUNIT
            --log_sink=${CMAKE_BINARY_DIR}/boost_test_results.xml
            --report_format=XML
            --report_sink=${CMAKE_BINARY_DIR}/boost_test_report.xml
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Running Boost.Test with JUnit XML output"
        DEPENDS test_intcoin
    )
endif()

# =============================================================================
# Code Coverage Support (lcov/gcov)
# =============================================================================
# Usage:
#   cmake -B build -DENABLE_COVERAGE=ON
#   cmake --build build
#   cmake --build build --target coverage
#
option(ENABLE_COVERAGE "Enable code coverage instrumentation" OFF)

if(ENABLE_COVERAGE)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(STATUS "Code coverage instrumentation enabled")

        # Add coverage flags
        set(COVERAGE_FLAGS "--coverage -fprofile-arcs -ftest-coverage")
        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${COVERAGE_FLAGS}")
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${COVERAGE_FLAGS}")
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --coverage")

        # Find required tools
        find_program(LCOV lcov)
        find_program(GENHTML genhtml)
        find_program(GCOVR gcovr)

        if(LCOV AND GENHTML)
            add_custom_target(coverage
                # Clear previous coverage data
                COMMAND ${LCOV} --directory ${CMAKE_BINARY_DIR} --zerocounters
                # Run tests
                COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
                # Capture coverage data
                COMMAND ${LCOV} --directory ${CMAKE_BINARY_DIR} --capture --output-file coverage.info
                # Remove system headers and test code from coverage
                COMMAND ${LCOV} --remove coverage.info '/usr/*' '*/test/*' '*/depends/*' --output-file coverage.info
                # Generate HTML report
                COMMAND ${GENHTML} coverage.info --output-directory ${CMAKE_BINARY_DIR}/coverage_html
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                COMMENT "Generating lcov code coverage report"
                DEPENDS test_intcoin
            )

            add_custom_target(coverage-xml
                # Requires gcovr for Cobertura XML format
                COMMAND ${CMAKE_COMMAND} -E echo "Generating coverage XML (requires gcovr)"
                COMMAND ${GCOVR} --xml-pretty --exclude-unreachable-branches
                    --exclude '.*test.*' --exclude '.*depends.*'
                    -r ${CMAKE_SOURCE_DIR}/src -o ${CMAKE_BINARY_DIR}/coverage.xml
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                COMMENT "Generating Cobertura XML coverage report"
                DEPENDS coverage
            )

            message(STATUS "Coverage targets: 'coverage' (HTML), 'coverage-xml' (Cobertura)")
        else()
            message(WARNING "lcov/genhtml not found. Coverage reports will not be available.")
        endif()
    else()
        message(WARNING "Code coverage requires GCC or Clang")
    endif()
endif()

# =============================================================================
# Performance Profiling Support
# =============================================================================
# Usage:
#   cmake -B build -DENABLE_PROFILING=ON
#   cmake --build build
#   ./bin/test_intcoin --run_test=performance_tests
#
option(ENABLE_PROFILING "Enable performance profiling instrumentation" OFF)

if(ENABLE_PROFILING)
    message(STATUS "Performance profiling enabled")

    # Add profiling flags
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pg -fno-omit-frame-pointer")
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -pg")
    endif()

    # Add compile definition for conditional profiling code
    if(BUILD_TESTS)
        target_compile_definitions(test_intcoin PRIVATE ENABLE_PROFILING)
    endif()

    # Create custom target for running profiled tests
    if(BUILD_TESTS)
        find_program(PERF perf)

        if(PERF)
            add_custom_target(profile
                COMMAND ${PERF} record -g $<TARGET_FILE:test_intcoin> --run_test=performance_tests
                COMMAND ${PERF} report
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                COMMENT "Running performance tests with perf profiling"
                DEPENDS test_intcoin
            )
        endif()

        add_custom_target(benchmark
            COMMAND $<TARGET_FILE:test_intcoin>
                --run_test=performance_tests
                --log_level=message
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
            COMMENT "Running performance benchmarks"
            DEPENDS test_intcoin
        )
    endif()
endif()
