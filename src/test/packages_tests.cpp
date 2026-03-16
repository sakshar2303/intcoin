// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

/**
 * Unit tests for package validation (BIP331-style).
 *
 * Tests cover:
 * - Package constants and limits
 * - Topological sorting verification
 * - Conflict detection
 * - Well-formedness validation
 * - Child-with-parents topology
 * - Package hash computation
 */

#include <policy/packages.h>

#include <consensus/amount.h>
#include <crypto/crypto.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <random>
#include <vector>

namespace {

// ============================================================================
// Test Fixtures and Helpers
// ============================================================================

/**
 * Fixture for package tests - initializes crypto subsystem.
 */
struct PackagesFixture {
    PackagesFixture() {
        crypto::Initialize();
    }

    ~PackagesFixture() {
        crypto::Shutdown();
    }
};

/**
 * Create a simple transaction with specified inputs and outputs.
 */
CTransactionRef CreateTx(const std::vector<COutPoint>& inputs,
                         size_t num_outputs = 1,
                         CAmount output_value = 1 * COIN) {
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    // Add inputs
    for (const auto& input : inputs) {
        CTxIn txin(input, std::vector<uint8_t>{0x00});  // Minimal scriptSig
        txin.nSequence = CTxIn::SEQUENCE_FINAL;
        mtx.vin.push_back(std::move(txin));
    }

    // Add outputs
    for (size_t i = 0; i < num_outputs; ++i) {
        mtx.vout.emplace_back(output_value, std::vector<uint8_t>{0x00, 0x14});
    }

    return MakeTransactionRef(mtx);
}

/**
 * Create a coinbase transaction.
 */
CTransactionRef CreateCoinbase(int height = 1, CAmount value = 50 * COIN) {
    CMutableTransaction mtx;
    mtx.nVersion = 2;

    // Coinbase input (null outpoint)
    CTxIn txin;
    txin.prevout.hash.SetNull();
    txin.prevout.n = COutPoint::NULL_INDEX;
    // Encode height in scriptSig (BIP34 style)
    txin.scriptSig = {0x01, static_cast<uint8_t>(height & 0xFF)};
    txin.nSequence = CTxIn::SEQUENCE_FINAL;
    mtx.vin.push_back(std::move(txin));

    // Coinbase output
    mtx.vout.emplace_back(value, std::vector<uint8_t>{0x00, 0x14});

    return MakeTransactionRef(mtx);
}

/**
 * Create a random uint256 for testing.
 */
uint256 RandomHash() {
    uint256 hash;
    std::array<uint8_t, 32> bytes;
    crypto::GetRandomBytes(crypto::MutableByteSpan{bytes.data(), bytes.size()});
    std::memcpy(hash.begin(), bytes.data(), 32);
    return hash;
}

/**
 * Create a chain of transactions: each spends the previous one's output.
 */
std::vector<CTransactionRef> CreateTxChain(size_t length) {
    std::vector<CTransactionRef> chain;
    chain.reserve(length);

    // First transaction spends from a random "external" outpoint
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    chain.push_back(tx);

    // Each subsequent transaction spends from the previous
    for (size_t i = 1; i < length; ++i) {
        prevHash = chain.back()->GetHash();
        tx = CreateTx({COutPoint(prevHash, 0)});
        chain.push_back(tx);
    }

    return chain;
}

/**
 * Create a "child-with-parents" package structure.
 *
 * Creates N parent transactions (each spending a random external output)
 * and one child that spends from all of them.
 */
policy::Package CreateChildWithParentsPackage(size_t num_parents) {
    policy::Package package;
    package.reserve(num_parents + 1);

    // Create parent transactions
    std::vector<COutPoint> child_inputs;
    for (size_t i = 0; i < num_parents; ++i) {
        uint256 external_hash = RandomHash();
        auto parent = CreateTx({COutPoint(external_hash, 0)});
        package.push_back(parent);
        child_inputs.emplace_back(parent->GetHash(), 0);
    }

    // Create child spending from all parents
    auto child = CreateTx(child_inputs);
    package.push_back(child);

    return package;
}

} // anonymous namespace

// ============================================================================
// Test Suites
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(packages_tests, PackagesFixture)

// ============================================================================
// Constants Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(package_constants) {
    // Verify package limits are reasonable
    BOOST_CHECK_EQUAL(policy::MAX_PACKAGE_COUNT, 25u);
    BOOST_CHECK_EQUAL(policy::MAX_PACKAGE_WEIGHT, 404000u);

    // Weight limit should accommodate at least a few large transactions
    // A typical Dilithium5 tx is ~5KB = 20000 WU
    BOOST_CHECK_GT(policy::MAX_PACKAGE_WEIGHT, 20000u);

    // Should fit multiple such transactions
    BOOST_CHECK_GT(policy::MAX_PACKAGE_WEIGHT / 20000, 10u);
}

// ============================================================================
// Topological Sort Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(topo_sort_tests)

BOOST_AUTO_TEST_CASE(topo_sorted_empty) {
    policy::Package empty;
    BOOST_CHECK(policy::IsTopoSortedPackage(empty));
}

BOOST_AUTO_TEST_CASE(topo_sorted_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};
    BOOST_CHECK(policy::IsTopoSortedPackage(single));
}

BOOST_AUTO_TEST_CASE(topo_sorted_chain) {
    // A->B->C chain should be topologically sorted
    auto chain = CreateTxChain(5);
    BOOST_CHECK(policy::IsTopoSortedPackage(chain));
}

BOOST_AUTO_TEST_CASE(topo_sorted_reversed_chain) {
    // C->B->A (reversed) should NOT be topologically sorted
    auto chain = CreateTxChain(3);
    std::reverse(chain.begin(), chain.end());
    BOOST_CHECK(!policy::IsTopoSortedPackage(chain));
}

BOOST_AUTO_TEST_CASE(topo_sorted_independent) {
    // Unrelated transactions should be topologically sorted
    policy::Package package;
    for (int i = 0; i < 5; ++i) {
        uint256 prevHash = RandomHash();
        package.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }
    BOOST_CHECK(policy::IsTopoSortedPackage(package));
}

BOOST_AUTO_TEST_CASE(topo_sorted_child_before_parent) {
    // Child before parent should fail
    uint256 external = RandomHash();
    auto parent = CreateTx({COutPoint(external, 0)});
    auto child = CreateTx({COutPoint(parent->GetHash(), 0)});

    // Correct order
    policy::Package correct{parent, child};
    BOOST_CHECK(policy::IsTopoSortedPackage(correct));

    // Wrong order
    policy::Package wrong{child, parent};
    BOOST_CHECK(!policy::IsTopoSortedPackage(wrong));
}

BOOST_AUTO_TEST_CASE(topo_sorted_complex_dag) {
    // Create a DAG: P1, P2 -> C (child spends from both parents)
    uint256 ext1 = RandomHash(), ext2 = RandomHash();
    auto p1 = CreateTx({COutPoint(ext1, 0)});
    auto p2 = CreateTx({COutPoint(ext2, 0)});
    auto child = CreateTx({COutPoint(p1->GetHash(), 0), COutPoint(p2->GetHash(), 0)});

    // Valid orderings: [P1, P2, C] or [P2, P1, C]
    policy::Package valid1{p1, p2, child};
    policy::Package valid2{p2, p1, child};
    BOOST_CHECK(policy::IsTopoSortedPackage(valid1));
    BOOST_CHECK(policy::IsTopoSortedPackage(valid2));

    // Invalid: child before either parent
    policy::Package invalid1{child, p1, p2};
    policy::Package invalid2{p1, child, p2};
    BOOST_CHECK(!policy::IsTopoSortedPackage(invalid1));
    BOOST_CHECK(!policy::IsTopoSortedPackage(invalid2));
}

BOOST_AUTO_TEST_SUITE_END() // topo_sort_tests

// ============================================================================
// Consistency Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(consistency_tests)

BOOST_AUTO_TEST_CASE(consistent_empty) {
    policy::Package empty;
    // Empty package is trivially consistent (no conflicts possible)
    // But IsConsistentPackage returns false for empty because we can't
    // validate transactions with no inputs
    // Actually, let's check - empty package has no transactions
    BOOST_CHECK(policy::IsConsistentPackage(empty));
}

BOOST_AUTO_TEST_CASE(consistent_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};
    BOOST_CHECK(policy::IsConsistentPackage(single));
}

BOOST_AUTO_TEST_CASE(consistent_independent) {
    // Unrelated transactions spending different inputs
    policy::Package package;
    for (int i = 0; i < 5; ++i) {
        uint256 prevHash = RandomHash();
        package.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }
    BOOST_CHECK(policy::IsConsistentPackage(package));
}

BOOST_AUTO_TEST_CASE(consistent_chain) {
    // Chain: A->B->C, each spending the previous output
    auto chain = CreateTxChain(3);
    BOOST_CHECK(policy::IsConsistentPackage(chain));
}

BOOST_AUTO_TEST_CASE(inconsistent_double_spend) {
    // Two transactions spending the same input = conflict
    uint256 prevHash = RandomHash();
    COutPoint shared_input(prevHash, 0);

    auto tx1 = CreateTx({shared_input});
    auto tx2 = CreateTx({shared_input});

    policy::Package conflicting{tx1, tx2};
    BOOST_CHECK(!policy::IsConsistentPackage(conflicting));
}

BOOST_AUTO_TEST_CASE(inconsistent_double_spend_different_outputs) {
    // Same txid but different output index - NOT a conflict
    uint256 prevHash = RandomHash();

    auto tx1 = CreateTx({COutPoint(prevHash, 0)});
    auto tx2 = CreateTx({COutPoint(prevHash, 1)});

    policy::Package different_outputs{tx1, tx2};
    BOOST_CHECK(policy::IsConsistentPackage(different_outputs));
}

BOOST_AUTO_TEST_CASE(inconsistent_partial_conflict) {
    // tx1 spends A,B; tx2 spends B,C -> conflict on B
    uint256 hashA = RandomHash(), hashB = RandomHash(), hashC = RandomHash();

    auto tx1 = CreateTx({COutPoint(hashA, 0), COutPoint(hashB, 0)});
    auto tx2 = CreateTx({COutPoint(hashB, 0), COutPoint(hashC, 0)});

    policy::Package conflicting{tx1, tx2};
    BOOST_CHECK(!policy::IsConsistentPackage(conflicting));
}

BOOST_AUTO_TEST_CASE(inconsistent_empty_vin) {
    // Transaction with empty vin should cause IsConsistentPackage to return false
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.vout.emplace_back(1 * COIN, std::vector<uint8_t>{0x00, 0x14});
    // No inputs!
    auto tx_no_inputs = MakeTransactionRef(mtx);

    policy::Package with_empty{tx_no_inputs};
    BOOST_CHECK(!policy::IsConsistentPackage(with_empty));
}

BOOST_AUTO_TEST_SUITE_END() // consistency_tests

// ============================================================================
// Well-Formed Package Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(wellformed_tests)

BOOST_AUTO_TEST_CASE(wellformed_empty) {
    policy::Package empty;
    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(empty, state));
}

BOOST_AUTO_TEST_CASE(wellformed_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(single, state));
}

BOOST_AUTO_TEST_CASE(wellformed_valid_package) {
    auto package = CreateChildWithParentsPackage(3);

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(package, state));
}

BOOST_AUTO_TEST_CASE(wellformed_too_many_transactions) {
    // Create package with MAX_PACKAGE_COUNT + 1 transactions
    policy::Package large;
    for (uint32_t i = 0; i <= policy::MAX_PACKAGE_COUNT; ++i) {
        uint256 prevHash = RandomHash();
        large.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(large, state));
    BOOST_CHECK_EQUAL(state.GetResult(), policy::PackageValidationResult::PCKG_POLICY);
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "package-too-many-transactions");
}

BOOST_AUTO_TEST_CASE(wellformed_exactly_max_transactions) {
    // Exactly MAX_PACKAGE_COUNT should be allowed
    policy::Package exact;
    for (uint32_t i = 0; i < policy::MAX_PACKAGE_COUNT; ++i) {
        uint256 prevHash = RandomHash();
        exact.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(exact, state));
}

BOOST_AUTO_TEST_CASE(wellformed_contains_duplicates) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});

    // Same transaction twice
    policy::Package with_dup{tx, tx};

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(with_dup, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "package-contains-duplicates");
}

BOOST_AUTO_TEST_CASE(wellformed_not_sorted) {
    auto chain = CreateTxChain(3);
    std::reverse(chain.begin(), chain.end());

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(chain, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "package-not-sorted");
}

BOOST_AUTO_TEST_CASE(wellformed_conflict_in_package) {
    uint256 prevHash = RandomHash();
    COutPoint shared(prevHash, 0);

    // Create two different transactions that share an input
    // They need different outputs to have different txids
    auto tx1 = CreateTx({shared}, 1, 1 * COIN);
    auto tx2 = CreateTx({shared}, 1, 2 * COIN);  // Different output value

    // Verify they have different txids (so not caught by duplicate check)
    BOOST_REQUIRE(tx1->GetHash() != tx2->GetHash());

    policy::Package conflicting{tx1, tx2};

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(conflicting, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "conflict-in-package");
}

BOOST_AUTO_TEST_CASE(wellformed_check_package_equivalent) {
    // CheckPackage should be equivalent to IsWellFormedPackage
    auto package = CreateChildWithParentsPackage(3);

    policy::PackageValidationState state1, state2;
    bool result1 = policy::IsWellFormedPackage(package, state1);
    bool result2 = policy::CheckPackage(package, state2);

    BOOST_CHECK_EQUAL(result1, result2);
}

BOOST_AUTO_TEST_SUITE_END() // wellformed_tests

// ============================================================================
// Child-with-Parents Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(child_with_parents_tests)

BOOST_AUTO_TEST_CASE(cwp_empty) {
    policy::Package empty;
    BOOST_CHECK(!policy::IsChildWithParents(empty));
}

BOOST_AUTO_TEST_CASE(cwp_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};
    // Need at least 2 transactions
    BOOST_CHECK(!policy::IsChildWithParents(single));
}

BOOST_AUTO_TEST_CASE(cwp_valid_one_parent) {
    auto package = CreateChildWithParentsPackage(1);
    BOOST_CHECK(policy::IsChildWithParents(package));
}

BOOST_AUTO_TEST_CASE(cwp_valid_multiple_parents) {
    auto package = CreateChildWithParentsPackage(5);
    BOOST_CHECK(policy::IsChildWithParents(package));
}

BOOST_AUTO_TEST_CASE(cwp_invalid_unrelated_transactions) {
    // Two unrelated transactions - neither is parent of the other
    uint256 ext1 = RandomHash(), ext2 = RandomHash();
    auto tx1 = CreateTx({COutPoint(ext1, 0)});
    auto tx2 = CreateTx({COutPoint(ext2, 0)});

    policy::Package unrelated{tx1, tx2};
    BOOST_CHECK(!policy::IsChildWithParents(unrelated));
}

BOOST_AUTO_TEST_CASE(cwp_invalid_extra_transaction) {
    // Package with parent, child, and extra unrelated tx
    uint256 ext1 = RandomHash(), ext2 = RandomHash();
    auto parent = CreateTx({COutPoint(ext1, 0)});
    auto extra = CreateTx({COutPoint(ext2, 0)});
    auto child = CreateTx({COutPoint(parent->GetHash(), 0)});

    // [parent, extra, child] - extra is not a parent of child
    policy::Package with_extra{parent, extra, child};
    BOOST_CHECK(!policy::IsChildWithParents(with_extra));
}

BOOST_AUTO_TEST_CASE(cwp_chain_is_not_cwp) {
    // A chain A->B->C is NOT child-with-parents
    // (B is parent of C but A is grandparent, not direct parent)
    auto chain = CreateTxChain(3);
    BOOST_CHECK(!policy::IsChildWithParents(chain));
}

BOOST_AUTO_TEST_SUITE_END() // child_with_parents_tests

// ============================================================================
// Child-with-Parents Tree Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cwp_tree_tests)

BOOST_AUTO_TEST_CASE(cwp_tree_valid) {
    // Simple tree: independent parents, one child
    auto package = CreateChildWithParentsPackage(3);
    BOOST_CHECK(policy::IsChildWithParentsTree(package));
}

BOOST_AUTO_TEST_CASE(cwp_tree_invalid_parent_chain) {
    // P1 -> P2 -> C (P2 depends on P1)
    // This is NOT a tree because P2 depends on P1
    uint256 ext = RandomHash();
    auto p1 = CreateTx({COutPoint(ext, 0)});
    auto p2 = CreateTx({COutPoint(p1->GetHash(), 0)});
    auto child = CreateTx({COutPoint(p1->GetHash(), 0), COutPoint(p2->GetHash(), 0)});

    policy::Package dag{p1, p2, child};

    // This should be child-with-parents (all are parents of child)
    BOOST_CHECK(policy::IsChildWithParents(dag));
    // But NOT a tree (P2 depends on P1)
    BOOST_CHECK(!policy::IsChildWithParentsTree(dag));
}

BOOST_AUTO_TEST_CASE(cwp_tree_not_cwp) {
    // Not child-with-parents => not tree
    policy::Package empty;
    BOOST_CHECK(!policy::IsChildWithParentsTree(empty));

    uint256 ext = RandomHash();
    auto single = CreateTx({COutPoint(ext, 0)});
    policy::Package one{single};
    BOOST_CHECK(!policy::IsChildWithParentsTree(one));
}

BOOST_AUTO_TEST_SUITE_END() // cwp_tree_tests

// ============================================================================
// Package Hash Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(package_hash_tests)

BOOST_AUTO_TEST_CASE(hash_empty) {
    std::vector<CTransactionRef> empty;
    uint256 hash = policy::GetPackageHash(empty);
    // Hash of empty set should be consistent
    BOOST_CHECK(!hash.IsNull());
    // Same empty set should produce same hash
    BOOST_CHECK_EQUAL(hash, policy::GetPackageHash(empty));
}

BOOST_AUTO_TEST_CASE(hash_single) {
    uint256 ext = RandomHash();
    auto tx = CreateTx({COutPoint(ext, 0)});

    std::vector<CTransactionRef> single{tx};
    uint256 hash = policy::GetPackageHash(single);
    BOOST_CHECK(!hash.IsNull());
}

BOOST_AUTO_TEST_CASE(hash_deterministic) {
    auto package = CreateChildWithParentsPackage(3);

    // Same package should produce same hash
    uint256 hash1 = policy::GetPackageHash(package);
    uint256 hash2 = policy::GetPackageHash(package);
    BOOST_CHECK_EQUAL(hash1, hash2);
}

BOOST_AUTO_TEST_CASE(hash_order_independent) {
    // Create multiple unrelated transactions
    std::vector<CTransactionRef> txs;
    for (int i = 0; i < 5; ++i) {
        uint256 ext = RandomHash();
        txs.push_back(CreateTx({COutPoint(ext, 0)}));
    }

    // Hash should be same regardless of order
    uint256 hash1 = policy::GetPackageHash(txs);

    // Shuffle
    std::shuffle(txs.begin(), txs.end(), std::mt19937{42});
    uint256 hash2 = policy::GetPackageHash(txs);

    // Shuffle again
    std::shuffle(txs.begin(), txs.end(), std::mt19937{123});
    uint256 hash3 = policy::GetPackageHash(txs);

    BOOST_CHECK_EQUAL(hash1, hash2);
    BOOST_CHECK_EQUAL(hash2, hash3);
}

BOOST_AUTO_TEST_CASE(hash_different_packages) {
    // Different packages should have different hashes (with high probability)
    auto package1 = CreateChildWithParentsPackage(2);
    auto package2 = CreateChildWithParentsPackage(2);

    uint256 hash1 = policy::GetPackageHash(package1);
    uint256 hash2 = policy::GetPackageHash(package2);

    // Extremely unlikely to be equal for random transactions
    BOOST_CHECK(hash1 != hash2);
}

BOOST_AUTO_TEST_CASE(hash_subset_different) {
    auto package = CreateChildWithParentsPackage(3);
    uint256 full_hash = policy::GetPackageHash(package);

    // Remove one transaction
    package.pop_back();
    uint256 subset_hash = policy::GetPackageHash(package);

    BOOST_CHECK(full_hash != subset_hash);
}

BOOST_AUTO_TEST_SUITE_END() // package_hash_tests

// ============================================================================
// Transaction Weight Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(tx_weight_tests)

BOOST_AUTO_TEST_CASE(weight_basic) {
    uint256 ext = RandomHash();
    auto tx = CreateTx({COutPoint(ext, 0)});

    int64_t weight = policy::GetTransactionWeight(*tx);

    // Weight should be positive
    BOOST_CHECK_GT(weight, 0);

    // Weight = size * 4 (no witness discount)
    int64_t size = static_cast<int64_t>(GetSerializeSize(*tx));
    BOOST_CHECK_EQUAL(weight, size * 4);
}

BOOST_AUTO_TEST_CASE(weight_larger_tx) {
    // Create transaction with more inputs/outputs
    std::vector<COutPoint> inputs;
    for (int i = 0; i < 5; ++i) {
        inputs.emplace_back(RandomHash(), 0);
    }
    auto tx = CreateTx(inputs, 3);

    int64_t weight = policy::GetTransactionWeight(*tx);
    int64_t size = static_cast<int64_t>(GetSerializeSize(*tx));

    BOOST_CHECK_EQUAL(weight, size * 4);
    // Larger tx should have larger weight
    BOOST_CHECK_GT(weight, policy::GetTransactionWeight(*CreateTx({COutPoint(RandomHash(), 0)})));
}

BOOST_AUTO_TEST_SUITE_END() // tx_weight_tests

// ============================================================================
// Salted Hasher Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(hasher_tests)

BOOST_AUTO_TEST_CASE(txid_hasher_deterministic) {
    policy::SaltedTxidHasher hasher;
    uint256 txid = RandomHash();

    // Same txid should produce same hash (within process)
    size_t h1 = hasher(txid);
    size_t h2 = hasher(txid);
    BOOST_CHECK_EQUAL(h1, h2);
}

BOOST_AUTO_TEST_CASE(txid_hasher_different_txids) {
    policy::SaltedTxidHasher hasher;
    uint256 txid1 = RandomHash();
    uint256 txid2 = RandomHash();

    // Different txids should (very likely) produce different hashes
    size_t h1 = hasher(txid1);
    size_t h2 = hasher(txid2);
    // Could theoretically collide, but extremely unlikely
    BOOST_CHECK(h1 != h2);
}

BOOST_AUTO_TEST_CASE(outpoint_hasher_deterministic) {
    policy::SaltedOutpointHasher hasher;
    COutPoint outpoint(RandomHash(), 42);

    size_t h1 = hasher(outpoint);
    size_t h2 = hasher(outpoint);
    BOOST_CHECK_EQUAL(h1, h2);
}

BOOST_AUTO_TEST_CASE(outpoint_hasher_different_index) {
    policy::SaltedOutpointHasher hasher;
    uint256 txid = RandomHash();

    COutPoint op1(txid, 0);
    COutPoint op2(txid, 1);

    // Same txid but different index should produce different hash
    size_t h1 = hasher(op1);
    size_t h2 = hasher(op2);
    BOOST_CHECK(h1 != h2);
}

BOOST_AUTO_TEST_CASE(outpoint_hasher_different_txid) {
    policy::SaltedOutpointHasher hasher;

    COutPoint op1(RandomHash(), 0);
    COutPoint op2(RandomHash(), 0);

    size_t h1 = hasher(op1);
    size_t h2 = hasher(op2);
    BOOST_CHECK(h1 != h2);
}

BOOST_AUTO_TEST_SUITE_END() // hasher_tests

// ============================================================================
// Edge Cases and Stress Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(edge_case_tests)

BOOST_AUTO_TEST_CASE(many_inputs_transaction) {
    // Transaction with many inputs
    std::vector<COutPoint> inputs;
    for (int i = 0; i < 100; ++i) {
        inputs.emplace_back(RandomHash(), i % 10);
    }
    auto tx = CreateTx(inputs, 2);

    // Should still be valid and have weight
    int64_t weight = policy::GetTransactionWeight(*tx);
    BOOST_CHECK_GT(weight, 0);
}

BOOST_AUTO_TEST_CASE(max_package_stress) {
    // Create maximum allowed package
    policy::Package package;
    for (uint32_t i = 0; i < policy::MAX_PACKAGE_COUNT; ++i) {
        package.push_back(CreateTx({COutPoint(RandomHash(), 0)}));
    }

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(package, state));

    // Adding one more should fail
    package.push_back(CreateTx({COutPoint(RandomHash(), 0)}));
    BOOST_CHECK(!policy::IsWellFormedPackage(package, state));
}

BOOST_AUTO_TEST_CASE(coinbase_in_package) {
    // Coinbase transaction has special null input
    auto coinbase = CreateCoinbase();

    // Single coinbase - IsConsistentPackage returns false (empty vin check)
    // because coinbase has a "null" input which is different from no inputs
    // Let's check how it's treated
    BOOST_CHECK(coinbase->IsCoinBase());
    BOOST_CHECK_EQUAL(coinbase->vin.size(), 1);
    BOOST_CHECK(coinbase->vin[0].prevout.IsNull());

    // Coinbase alone in package - consistent since vin is not empty
    policy::Package coinbase_only{coinbase};
    BOOST_CHECK(policy::IsConsistentPackage(coinbase_only));
}

BOOST_AUTO_TEST_SUITE_END() // edge_case_tests

// ============================================================================
// Validation State Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(validation_state_tests)

BOOST_AUTO_TEST_CASE(state_initial) {
    policy::PackageValidationState state;
    BOOST_CHECK(state.IsValid());
    BOOST_CHECK(!state.IsInvalid());
    BOOST_CHECK_EQUAL(state.GetResult(), policy::PackageValidationResult::PCKG_RESULT_UNSET);
}

BOOST_AUTO_TEST_CASE(state_invalid) {
    policy::PackageValidationState state;
    state.Invalid(policy::PackageValidationResult::PCKG_POLICY, "test-reason", "debug info");

    BOOST_CHECK(!state.IsValid());
    BOOST_CHECK(state.IsInvalid());
    BOOST_CHECK_EQUAL(state.GetResult(), policy::PackageValidationResult::PCKG_POLICY);
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "test-reason");
    BOOST_CHECK_EQUAL(state.GetDebugMessage(), "debug info");
}

BOOST_AUTO_TEST_CASE(state_tostring) {
    policy::PackageValidationState state;
    BOOST_CHECK_EQUAL(state.ToString(), "Valid");

    state.Invalid(policy::PackageValidationResult::PCKG_TX, "tx-error", "details");
    std::string str = state.ToString();
    BOOST_CHECK(str.find("tx-error") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // validation_state_tests

BOOST_AUTO_TEST_SUITE_END() // packages_tests
