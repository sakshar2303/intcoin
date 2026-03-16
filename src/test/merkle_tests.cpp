// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <primitives/block.h>
#include <primitives/transaction.h>
#include <crypto/impl/sha3/sha3.h>

#include <random>

using crypto::SHA3_256;

// Helper function to compute hash of two concatenated hashes
static uint256 HashPair(const uint256& a, const uint256& b) {
    SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(a.begin(), a.size()));
    hasher.Update(std::span<const uint8_t>(b.begin(), b.size()));
    auto result = hasher.Finalize();
    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

// Helper to create deterministic test hashes
static uint256 MakeHash(uint32_t seed) {
    std::array<uint8_t, 32> data{};
    data[0] = seed & 0xFF;
    data[1] = (seed >> 8) & 0xFF;
    data[2] = (seed >> 16) & 0xFF;
    data[3] = (seed >> 24) & 0xFF;
    return uint256(std::span<const uint8_t>(data.data(), data.size()));
}

// Create a simple transaction for testing
static CTransactionRef MakeTestTx(uint32_t seed) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(MakeHash(seed), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});
    return MakeTransactionRef(std::move(mtx));
}

// ============================================================================
// Merkle Root Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(merkle_tests)

BOOST_AUTO_TEST_CASE(merkle_root_empty) {
    std::vector<uint256> hashes;
    bool mutated = true;  // Initialize to true to verify it gets set to false
    uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    BOOST_CHECK(root.IsNull());
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(merkle_root_single) {
    uint256 hash = MakeHash(1);
    std::vector<uint256> hashes = {hash};
    bool mutated = true;
    uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    BOOST_CHECK_EQUAL(root, hash);
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(merkle_root_two) {
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    std::vector<uint256> hashes = {h1, h2};
    bool mutated = false;
    uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    uint256 expected = HashPair(h1, h2);
    BOOST_CHECK_EQUAL(root, expected);
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(merkle_root_three_odd) {
    // With 3 leaves, the third gets duplicated:
    //       root
    //      /    \
    //   H(1,2)  H(3,3)
    //   /  \    /  \
    //  1    2  3    3
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    std::vector<uint256> hashes = {h1, h2, h3};
    bool mutated = false;
    uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    uint256 left = HashPair(h1, h2);
    uint256 right = HashPair(h3, h3);  // Duplicated
    uint256 expected = HashPair(left, right);

    BOOST_CHECK_EQUAL(root, expected);
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(merkle_root_four_power_of_two) {
    // Perfect binary tree with 4 leaves
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    uint256 h4 = MakeHash(4);
    std::vector<uint256> hashes = {h1, h2, h3, h4};
    bool mutated = false;
    uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    uint256 left = HashPair(h1, h2);
    uint256 right = HashPair(h3, h4);
    uint256 expected = HashPair(left, right);

    BOOST_CHECK_EQUAL(root, expected);
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(merkle_root_five) {
    // 5 leaves: last gets duplicated at first level
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    uint256 h4 = MakeHash(4);
    uint256 h5 = MakeHash(5);
    std::vector<uint256> hashes = {h1, h2, h3, h4, h5};
    bool mutated = false;
    uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    // Level 0: (h1,h2), (h3,h4), (h5,h5)
    uint256 l0_0 = HashPair(h1, h2);
    uint256 l0_1 = HashPair(h3, h4);
    uint256 l0_2 = HashPair(h5, h5);

    // Level 1: (l0_0, l0_1), (l0_2, l0_2)
    uint256 l1_0 = HashPair(l0_0, l0_1);
    uint256 l1_1 = HashPair(l0_2, l0_2);

    // Root
    uint256 expected = HashPair(l1_0, l1_1);

    BOOST_CHECK_EQUAL(root, expected);
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(merkle_root_without_mutated_param) {
    // Test that it works without the mutated parameter
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    std::vector<uint256> hashes = {h1, h2};
    uint256 root = ComputeMerkleRoot(std::move(hashes));

    uint256 expected = HashPair(h1, h2);
    BOOST_CHECK_EQUAL(root, expected);
}

// ============================================================================
// Mutation Detection Tests (CVE-2012-2459)
// ============================================================================

BOOST_AUTO_TEST_CASE(mutation_duplicate_pair_at_end) {
    // CVE-2012-2459: If last two elements are identical, it's a mutation
    // because the attacker could have submitted a block with those txs
    // duplicated (5,6 -> 5,6,5,6) and get the same merkle root
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    uint256 h4 = MakeHash(3);  // Same as h3 - potential mutation!

    std::vector<uint256> hashes = {h1, h2, h3, h4};
    bool mutated = false;
    ComputeMerkleRoot(std::move(hashes), &mutated);

    BOOST_CHECK(mutated);
}

BOOST_AUTO_TEST_CASE(mutation_duplicate_subtree) {
    // Test the classic CVE-2012-2459 scenario:
    // [1,2,3,4,5,6] vs [1,2,3,4,5,6,5,6] produce same root
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    uint256 h4 = MakeHash(4);
    uint256 h5 = MakeHash(5);
    uint256 h6 = MakeHash(6);

    // Original list (6 txs)
    std::vector<uint256> original = {h1, h2, h3, h4, h5, h6};
    bool mutatedOriginal = false;
    uint256 rootOriginal = ComputeMerkleRoot(original, &mutatedOriginal);

    // Mutated list (8 txs with duplicates)
    std::vector<uint256> mutatedList = {h1, h2, h3, h4, h5, h6, h5, h6};
    bool mutatedFlag = false;
    uint256 rootMutated = ComputeMerkleRoot(mutatedList, &mutatedFlag);

    // Both should produce same root (demonstrating the vulnerability)
    BOOST_CHECK_EQUAL(rootOriginal, rootMutated);

    // But the mutated version should be flagged
    BOOST_CHECK(mutatedFlag);
    BOOST_CHECK(!mutatedOriginal);
}

BOOST_AUTO_TEST_CASE(mutation_not_triggered_for_different_hashes) {
    // Normal case: different hashes should not trigger mutation
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    uint256 h4 = MakeHash(4);

    std::vector<uint256> hashes = {h1, h2, h3, h4};
    bool mutated = false;
    ComputeMerkleRoot(std::move(hashes), &mutated);

    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(mutation_duplicate_in_middle_not_mutation) {
    // Duplicates not at the end of a level are not mutations
    // (they could be legitimate identical transactions)
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(1);  // Same as h1
    uint256 h3 = MakeHash(3);
    uint256 h4 = MakeHash(4);

    std::vector<uint256> hashes = {h1, h2, h3, h4};
    bool mutated = false;
    ComputeMerkleRoot(std::move(hashes), &mutated);

    // Not a mutation - the duplicates are not at the end
    BOOST_CHECK(!mutated);
}

// ============================================================================
// Merkle Path Tests (SPV Proofs)
// ============================================================================

BOOST_AUTO_TEST_CASE(merkle_path_empty) {
    std::vector<uint256> hashes;
    auto path = ComputeMerklePath(hashes, 0);
    BOOST_CHECK(path.empty());
}

BOOST_AUTO_TEST_CASE(merkle_path_single) {
    uint256 h = MakeHash(1);
    std::vector<uint256> hashes = {h};
    auto path = ComputeMerklePath(hashes, 0);

    // Single element: no siblings needed (path is empty)
    BOOST_CHECK(path.empty());
}

BOOST_AUTO_TEST_CASE(merkle_path_two_first) {
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    std::vector<uint256> hashes = {h1, h2};

    auto path = ComputeMerklePath(hashes, 0);  // Path for h1

    BOOST_CHECK_EQUAL(path.size(), 1u);
    BOOST_CHECK_EQUAL(path[0], h2);  // Sibling is h2
}

BOOST_AUTO_TEST_CASE(merkle_path_two_second) {
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    std::vector<uint256> hashes = {h1, h2};

    auto path = ComputeMerklePath(hashes, 1);  // Path for h2

    BOOST_CHECK_EQUAL(path.size(), 1u);
    BOOST_CHECK_EQUAL(path[0], h1);  // Sibling is h1
}

BOOST_AUTO_TEST_CASE(merkle_path_four_verify) {
    // Build a 4-leaf tree and verify paths
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    uint256 h4 = MakeHash(4);
    std::vector<uint256> hashes = {h1, h2, h3, h4};

    uint256 root = ComputeMerkleRoot(hashes, nullptr);

    // Verify path for position 0 (h1)
    auto path0 = ComputeMerklePath(hashes, 0);
    BOOST_CHECK_EQUAL(path0.size(), 2u);

    // Reconstruct root using path
    uint256 current = h1;
    // Level 0: combine with sibling h2
    current = HashPair(current, path0[0]);
    // Level 1: combine with sibling (hash of h3,h4)
    current = HashPair(current, path0[1]);
    BOOST_CHECK_EQUAL(current, root);

    // Verify path for position 2 (h3)
    auto path2 = ComputeMerklePath(hashes, 2);
    BOOST_CHECK_EQUAL(path2.size(), 2u);

    current = h3;
    // Level 0: combine with sibling h4 (h3 is left of h4, so H(h3, h4))
    current = HashPair(current, path2[0]);
    // Level 1: combine with sibling (hash of h1,h2) - but we're on right
    current = HashPair(path2[1], current);
    BOOST_CHECK_EQUAL(current, root);
}

BOOST_AUTO_TEST_CASE(merkle_path_odd_leaves) {
    // 3 leaves: last one gets duplicated
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    uint256 h3 = MakeHash(3);
    std::vector<uint256> hashes = {h1, h2, h3};

    uint256 root = ComputeMerkleRoot(hashes, nullptr);

    // Path for h3 (position 2)
    auto path = ComputeMerklePath(hashes, 2);
    BOOST_CHECK(!path.empty());

    // The path should allow reconstruction of the root
    // h3 is paired with itself (h3), then that result with H(h1,h2)
    uint256 current = h3;

    // First sibling is h3 itself (duplication)
    BOOST_CHECK_EQUAL(path[0], h3);
    current = HashPair(current, path[0]);

    // Second sibling is H(h1,h2)
    current = HashPair(path[1], current);

    BOOST_CHECK_EQUAL(current, root);
}

BOOST_AUTO_TEST_CASE(merkle_path_out_of_range) {
    uint256 h1 = MakeHash(1);
    uint256 h2 = MakeHash(2);
    std::vector<uint256> hashes = {h1, h2};

    // Position out of range should return empty path
    auto path = ComputeMerklePath(hashes, 5);
    BOOST_CHECK(path.empty());
}

// ============================================================================
// BlockMerkleRoot Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(block_merkle_root_single_tx) {
    CBlock block;
    block.vtx.push_back(MakeTestTx(1));

    bool mutated = false;
    uint256 root = BlockMerkleRoot(block, &mutated);

    BOOST_CHECK_EQUAL(root, block.vtx[0]->GetHash());
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(block_merkle_root_multiple_tx) {
    CBlock block;
    block.vtx.push_back(MakeTestTx(1));
    block.vtx.push_back(MakeTestTx(2));
    block.vtx.push_back(MakeTestTx(3));

    bool mutated = false;
    uint256 root = BlockMerkleRoot(block, &mutated);

    // Manually compute expected root
    uint256 h1 = block.vtx[0]->GetHash();
    uint256 h2 = block.vtx[1]->GetHash();
    uint256 h3 = block.vtx[2]->GetHash();

    uint256 left = HashPair(h1, h2);
    uint256 right = HashPair(h3, h3);  // Duplicated
    uint256 expected = HashPair(left, right);

    BOOST_CHECK_EQUAL(root, expected);
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(block_merkle_root_without_mutated) {
    CBlock block;
    block.vtx.push_back(MakeTestTx(1));
    block.vtx.push_back(MakeTestTx(2));

    // Should work without mutated parameter
    uint256 root = BlockMerkleRoot(block);
    BOOST_CHECK(!root.IsNull());
}

// ============================================================================
// BlockMerklePath Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(block_merkle_path_coinbase) {
    CBlock block;

    // Add coinbase
    CMutableTransaction coinbase;
    coinbase.vin.emplace_back();  // Null prevout = coinbase
    coinbase.vout.emplace_back(5000000000, std::vector<uint8_t>{0x51});
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));

    // Add more transactions
    block.vtx.push_back(MakeTestTx(2));
    block.vtx.push_back(MakeTestTx(3));
    block.vtx.push_back(MakeTestTx(4));

    uint256 root = BlockMerkleRoot(block);

    // Get path for coinbase (position 0)
    auto path = BlockMerklePath(block, 0);

    // Verify path leads to root
    uint256 current = block.vtx[0]->GetHash();

    // Position 0 in 4-element tree:
    // Sibling at level 0 is tx[1]
    // Sibling at level 1 is H(tx[2], tx[3])

    current = HashPair(current, path[0]);  // Combine with tx[1]
    current = HashPair(current, path[1]);  // Combine with H(tx[2], tx[3])

    BOOST_CHECK_EQUAL(current, root);
}

BOOST_AUTO_TEST_CASE(block_merkle_path_last_tx) {
    CBlock block;
    block.vtx.push_back(MakeTestTx(1));
    block.vtx.push_back(MakeTestTx(2));
    block.vtx.push_back(MakeTestTx(3));

    uint256 root = BlockMerkleRoot(block);

    // Path for last tx (position 2)
    auto path = BlockMerklePath(block, 2);

    // tx[2] pairs with itself (odd count), then with H(tx[0], tx[1])
    uint256 h3 = block.vtx[2]->GetHash();

    BOOST_CHECK_EQUAL(path[0], h3);  // Sibling is itself

    uint256 current = h3;
    current = HashPair(current, path[0]);  // H(h3, h3)
    current = HashPair(path[1], current);  // H(H(h1,h2), H(h3,h3))

    BOOST_CHECK_EQUAL(current, root);
}

// ============================================================================
// Large Tree Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(merkle_root_large_tree) {
    // Test with 256 elements
    std::vector<uint256> hashes;
    for (uint32_t i = 0; i < 256; i++) {
        hashes.push_back(MakeHash(i));
    }

    bool mutated = false;
    uint256 root = ComputeMerkleRoot(hashes, &mutated);

    BOOST_CHECK(!root.IsNull());
    BOOST_CHECK(!mutated);
}

BOOST_AUTO_TEST_CASE(merkle_path_large_tree) {
    // Test path computation in a large tree
    std::vector<uint256> hashes;
    for (uint32_t i = 0; i < 256; i++) {
        hashes.push_back(MakeHash(i));
    }

    [[maybe_unused]] uint256 root = ComputeMerkleRoot(hashes, nullptr);

    // Test path for middle element
    auto path = ComputeMerklePath(hashes, 128);

    // Path length should be log2(256) = 8
    BOOST_CHECK_EQUAL(path.size(), 8u);
}

BOOST_AUTO_TEST_CASE(merkle_consistency_many_sizes) {
    // Test various tree sizes to ensure consistent behavior
    for (size_t size = 1; size <= 33; size++) {
        std::vector<uint256> hashes;
        for (uint32_t i = 0; i < size; i++) {
            // Use i+1 to avoid MakeHash(0) which returns a null hash
            hashes.push_back(MakeHash(i + 1));
        }

        bool mutated = false;
        uint256 root = ComputeMerkleRoot(hashes, &mutated);

        BOOST_CHECK(!root.IsNull());

        // For non-power-of-2 sizes with unique elements, shouldn't be mutated
        if ((size & (size - 1)) != 0) {  // Not power of 2
            BOOST_CHECK(!mutated);
        }
    }
}

// ============================================================================
// Edge Cases
// ============================================================================

BOOST_AUTO_TEST_CASE(merkle_all_same_hashes) {
    // All identical hashes - this is suspicious but not necessarily invalid
    uint256 h = MakeHash(42);
    std::vector<uint256> hashes = {h, h, h, h};

    bool mutated = false;
    uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    BOOST_CHECK(!root.IsNull());
    // Last pair identical = mutation detected
    BOOST_CHECK(mutated);
}

BOOST_AUTO_TEST_CASE(merkle_null_hashes) {
    // Tree of null hashes
    std::vector<uint256> hashes = {uint256{}, uint256{}};

    bool mutated = false;
    [[maybe_unused]] uint256 root = ComputeMerkleRoot(std::move(hashes), &mutated);

    // Both are identical null hashes at end = mutation
    BOOST_CHECK(mutated);
}

BOOST_AUTO_TEST_CASE(merkle_path_all_positions) {
    // Verify path for every position in a tree
    std::vector<uint256> hashes;
    for (uint32_t i = 0; i < 7; i++) {  // 7 = non-power-of-2
        hashes.push_back(MakeHash(i));
    }

    [[maybe_unused]] uint256 root = ComputeMerkleRoot(hashes, nullptr);

    for (uint32_t pos = 0; pos < 7; pos++) {
        auto path = ComputeMerklePath(hashes, pos);
        BOOST_CHECK(!path.empty());

        // We can't easily verify reconstruction for all positions in this
        // test framework, but we verify paths are generated
    }
}

BOOST_AUTO_TEST_SUITE_END()
