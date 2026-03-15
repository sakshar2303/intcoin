// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mining/block_template.h>
#include <mining/coinbase.h>
#include <mempool/mempool.h>

#include <consensus/amount.h>
#include <consensus/params.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <storage/chainstate.h>
#include <util/serialize.h>

#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <limits>
#include <memory>

BOOST_AUTO_TEST_SUITE(mining_security_tests)

// ============================================================================
// Fee Accumulation Overflow Tests (Issue #1, #4)
// ============================================================================

BOOST_AUTO_TEST_CASE(fee_accumulation_overflow_protection)
{
    // Test that AddTransactions protects against fee accumulation overflow

    // Initialize chain state for template generator
    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_fee_overflow";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    Consensus::Params params = Consensus::RegtestParams();
    mining::BlockTemplateGenerator generator(chainman, params);

    // Create a block template
    CScript coinbaseScript;
    coinbaseScript << OP_TRUE;
    auto tmpl = generator.CreateSimpleTemplate(coinbaseScript);
    BOOST_REQUIRE(tmpl != nullptr);

    // Create transactions with fees that would overflow if not checked
    std::vector<mining::TxEntry> transactions;

    // Helper script for outputs
    CScript trueScript;
    trueScript << OP_TRUE;

    // Create a transaction with MAX_MONEY / 2 fee
    CMutableTransaction mtx1;
    mtx1.nVersion = 1;
    CTxIn vin1;
    vin1.prevout.hash = uint256::ONE;
    vin1.prevout.n = 0;
    mtx1.vin.push_back(vin1);
    CTxOut vout1;
    vout1.nValue = 1000;
    vout1.scriptPubKey = trueScript;
    mtx1.vout.push_back(vout1);

    mining::TxEntry entry1;
    entry1.tx = MakeTransactionRef(mtx1);
    entry1.nFee = MAX_MONEY / 2;
    entry1.nSigOps = 1;
    entry1.nSize = 100;
    transactions.push_back(entry1);

    // Create another transaction with MAX_MONEY / 2 fee
    CMutableTransaction mtx2;
    mtx2.nVersion = 1;
    CTxIn vin2;
    vin2.prevout.hash = uint256::ONE;
    vin2.prevout.n = 1;
    mtx2.vin.push_back(vin2);
    CTxOut vout2;
    vout2.nValue = 1000;
    vout2.scriptPubKey = trueScript;
    mtx2.vout.push_back(vout2);

    mining::TxEntry entry2;
    entry2.tx = MakeTransactionRef(mtx2);
    entry2.nFee = MAX_MONEY / 2;
    entry2.nSigOps = 1;
    entry2.nSize = 100;
    transactions.push_back(entry2);

    // Create a third transaction that would cause overflow
    CMutableTransaction mtx3;
    mtx3.nVersion = 1;
    CTxIn vin3;
    vin3.prevout.hash = uint256::ONE;
    vin3.prevout.n = 2;
    mtx3.vin.push_back(vin3);
    CTxOut vout3;
    vout3.nValue = 1000;
    vout3.scriptPubKey = trueScript;
    mtx3.vout.push_back(vout3);

    mining::TxEntry entry3;
    entry3.tx = MakeTransactionRef(mtx3);
    entry3.nFee = MAX_MONEY / 2;  // This would overflow if added to the first two
    entry3.nSigOps = 1;
    entry3.nSize = 100;
    transactions.push_back(entry3);

    // Add transactions - should not overflow
    generator.AddTransactions(*tmpl, transactions);

    // Total fees should be within MoneyRange
    BOOST_CHECK(MoneyRange(tmpl->nTotalFees));

    // Cleanup
    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(negative_fee_rejection)
{
    // Test that negative fees are rejected

    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_neg_fee";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    Consensus::Params params = Consensus::RegtestParams();
    mining::BlockTemplateGenerator generator(chainman, params);

    CScript coinbaseScript;
    coinbaseScript << OP_TRUE;
    auto tmpl = generator.CreateSimpleTemplate(coinbaseScript);
    BOOST_REQUIRE(tmpl != nullptr);

    CAmount initialFees = tmpl->nTotalFees;

    // Create transaction with negative fee
    CScript trueScript;
    trueScript << OP_TRUE;
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    CTxIn vin;
    vin.prevout.hash = uint256::ONE;
    vin.prevout.n = 0;
    mtx.vin.push_back(vin);
    CTxOut vout;
    vout.nValue = 1000;
    vout.scriptPubKey = trueScript;
    mtx.vout.push_back(vout);

    mining::TxEntry entry;
    entry.tx = MakeTransactionRef(mtx);
    entry.nFee = -1000;  // Negative fee
    entry.nSigOps = 1;
    entry.nSize = 100;

    std::vector<mining::TxEntry> transactions = {entry};
    generator.AddTransactions(*tmpl, transactions);

    // Fees should not have decreased (negative fee tx should be rejected)
    BOOST_CHECK_GE(tmpl->nTotalFees, initialFees);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

// ============================================================================
// Coinbase Value Overflow Tests (Issue #2)
// ============================================================================

BOOST_AUTO_TEST_CASE(coinbase_value_overflow_protection)
{
    // Test that coinbase builder protects against subsidy + fees overflow

    CScript outputScript;
    outputScript << OP_TRUE;

    mining::CoinbaseBuilder builder;
    builder.SetHeight(0)
           .SetSubsidy(MAX_MONEY)      // Max subsidy
           .SetFees(MAX_MONEY / 2)     // Large fees - would overflow
           .SetOutputScript(outputScript);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());

    // Output value should be capped at MAX_MONEY, not overflow
    BOOST_CHECK_LE(tx->vout[0].nValue, MAX_MONEY);
    BOOST_CHECK(MoneyRange(tx->vout[0].nValue));
}

BOOST_AUTO_TEST_CASE(coinbase_large_but_valid_value)
{
    // Test that large but valid coinbase values work correctly

    CScript outputScript;
    outputScript << OP_TRUE;

    CAmount subsidy = MAX_MONEY / 2;
    CAmount fees = MAX_MONEY / 4;
    CAmount expected = subsidy + fees;  // Should not overflow

    mining::CoinbaseBuilder builder;
    builder.SetHeight(0)
           .SetSubsidy(subsidy)
           .SetFees(fees)
           .SetOutputScript(outputScript);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);

    BOOST_CHECK_EQUAL(tx->vout[0].nValue, expected);
    BOOST_CHECK(MoneyRange(tx->vout[0].nValue));
}

// ============================================================================
// Descendant Limits Tests (Issue #3)
// ============================================================================

BOOST_AUTO_TEST_CASE(descendant_limit_enforcement)
{
    // Test that CheckDescendantLimits actually checks limits

    mempool::MempoolLimits limits;
    limits.max_descendants = 3;  // Small limit for testing
    limits.max_descendant_size = 1000;  // Small size limit

    mempool::Mempool pool(limits);

    CScript trueScript;
    trueScript << OP_TRUE;

    // Create a chain of transactions
    CMutableTransaction tx1;
    tx1.nVersion = 1;
    CTxIn vin1;
    vin1.prevout.hash.SetNull();
    vin1.prevout.n = 0xFFFFFFFF;
    tx1.vin.push_back(vin1);
    CTxOut vout1;
    vout1.nValue = 10000;
    vout1.scriptPubKey = trueScript;
    tx1.vout.push_back(vout1);

    auto txref1 = MakeTransactionRef(tx1);
    BOOST_CHECK(pool.AddTx(txref1, 100, 1, true));  // bypass limits for first

    // Create child transaction
    CMutableTransaction tx2;
    tx2.nVersion = 1;
    CTxIn vin2;
    vin2.prevout.hash = txref1->GetHash();
    vin2.prevout.n = 0;
    tx2.vin.push_back(vin2);
    CTxOut vout2;
    vout2.nValue = 9000;
    vout2.scriptPubKey = trueScript;
    tx2.vout.push_back(vout2);

    auto txref2 = MakeTransactionRef(tx2);
    BOOST_CHECK(pool.AddTx(txref2, 100, 1, true));  // bypass limits

    // Create grandchild
    CMutableTransaction tx3;
    tx3.nVersion = 1;
    CTxIn vin3;
    vin3.prevout.hash = txref2->GetHash();
    vin3.prevout.n = 0;
    tx3.vin.push_back(vin3);
    CTxOut vout3;
    vout3.nValue = 8000;
    vout3.scriptPubKey = trueScript;
    tx3.vout.push_back(vout3);

    auto txref3 = MakeTransactionRef(tx3);
    BOOST_CHECK(pool.AddTx(txref3, 100, 1, true));  // bypass limits

    // Now try to add a 4th generation - should fail with limits enforced
    CMutableTransaction tx4;
    tx4.nVersion = 1;
    CTxIn vin4;
    vin4.prevout.hash = txref3->GetHash();
    vin4.prevout.n = 0;
    tx4.vin.push_back(vin4);
    CTxOut vout4;
    vout4.nValue = 7000;
    vout4.scriptPubKey = trueScript;
    tx4.vout.push_back(vout4);

    auto txref4 = MakeTransactionRef(tx4);
    // With limits enforced (bypass_limits=false), should fail
    bool result = pool.AddTx(txref4, 100, 1, false);
    BOOST_CHECK(!result);
}

// ============================================================================
// Transaction Count Limit Tests (Issue #6)
// ============================================================================

BOOST_AUTO_TEST_CASE(block_transaction_count_limit)
{
    // Test that AddTransactions respects nMaxBlockTransactions

    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_tx_count";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    // Use regtest params which should have a tx limit
    Consensus::Params params = Consensus::RegtestParams();
    // Set a small limit for testing
    params.nMaxBlockTransactions = 5;

    mining::BlockTemplateGenerator generator(chainman, params);

    CScript coinbaseScript;
    coinbaseScript << OP_TRUE;
    auto tmpl = generator.CreateSimpleTemplate(coinbaseScript);
    BOOST_REQUIRE(tmpl != nullptr);

    // Template already has 1 coinbase tx
    size_t initialTxCount = tmpl->block.vtx.size();
    BOOST_CHECK_EQUAL(initialTxCount, 1u);

    // Create more transactions than the limit
    CScript trueScript;
    trueScript << OP_TRUE;
    std::vector<mining::TxEntry> transactions;
    for (int i = 0; i < 10; ++i) {
        CMutableTransaction mtx;
        mtx.nVersion = 1;
        mtx.nLockTime = i;  // Make each tx unique
        CTxIn vin;
        vin.prevout.hash = uint256::ONE;
        vin.prevout.n = i;
        mtx.vin.push_back(vin);
        CTxOut vout;
        vout.nValue = 1000;
        vout.scriptPubKey = trueScript;
        mtx.vout.push_back(vout);

        mining::TxEntry entry;
        entry.tx = MakeTransactionRef(mtx);
        entry.nFee = 1000;
        entry.nSigOps = 1;
        entry.nSize = 100;
        transactions.push_back(entry);
    }

    generator.AddTransactions(*tmpl, transactions);

    // Should not exceed nMaxBlockTransactions
    BOOST_CHECK_LE(tmpl->block.vtx.size(), params.nMaxBlockTransactions);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

// ============================================================================
// UpdateTime Bounds Check Tests (Issue #7)
// ============================================================================

BOOST_AUTO_TEST_CASE(update_time_bounds_check)
{
    mining::BlockTemplate tmpl;
    tmpl.nMedianTimePast = 1000000;

    // Test normal case
    tmpl.UpdateTime(2000000);
    BOOST_CHECK_EQUAL(tmpl.block.nTime, 2000000u);

    // Test time below median (should use median + 1)
    tmpl.UpdateTime(500000);
    BOOST_CHECK_EQUAL(tmpl.block.nTime, 1000001u);

    // Test negative time (should be clamped to 0)
    tmpl.nMedianTimePast = 0;
    tmpl.UpdateTime(-1000);
    BOOST_CHECK_GE(tmpl.block.nTime, 0u);

    // Test overflow case - time larger than uint32_t max
    int64_t largeTime = static_cast<int64_t>(std::numeric_limits<uint32_t>::max()) + 1000;
    tmpl.UpdateTime(largeTime);
    BOOST_CHECK_LE(tmpl.block.nTime, std::numeric_limits<uint32_t>::max());
}

// ============================================================================
// ScriptSig Size Limit Tests (Issue #8)
// ============================================================================

BOOST_AUTO_TEST_CASE(scriptsig_size_limit)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    // Create a very long message that would exceed 100 bytes
    std::string longMessage(200, 'A');

    mining::CoinbaseBuilder builder;
    builder.SetHeight(1000000)  // Large height uses more bytes
           .SetSubsidy(50 * 10000)
           .SetOutputScript(outputScript)
           .SetMessage(longMessage);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());

    // ScriptSig should not exceed 100 bytes
    BOOST_CHECK_LE(tx->vin[0].scriptSig.size(), 100u);
}

BOOST_AUTO_TEST_CASE(scriptsig_with_extra_nonce_fits)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    mining::ExtraNonce extraNonce;
    extraNonce.nonce1 = 0xFFFFFFFFFFFFFFFFULL;
    extraNonce.nonce2 = 0xFFFFFFFFFFFFFFFFULL;

    // Message that together with height and nonce should stay under 100
    std::string message = "Test mining pool";

    mining::CoinbaseBuilder builder;
    builder.SetHeight(500000)
           .SetSubsidy(25 * 10000)
           .SetOutputScript(outputScript)
           .SetExtraNonce(extraNonce)
           .SetMessage(message);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);

    // ScriptSig should fit in 100 bytes
    BOOST_CHECK_LE(tx->vin[0].scriptSig.size(), 100u);
}

// ============================================================================
// Division by Zero Protection Tests (Issue #9)
// ============================================================================

BOOST_AUTO_TEST_CASE(mempool_zero_max_size_protection)
{
    // Test that fee estimation handles zero max_size gracefully

    mempool::MempoolLimits limits;
    limits.max_size = 0;  // Zero limit

    mempool::Mempool pool(limits);

    // EstimateSmartFee should not crash or divide by zero
    auto estimate = pool.EstimateSmartFee(6, false);

    // Should return a valid estimate (minimum fee rate)
    BOOST_CHECK(estimate.found);
    BOOST_CHECK_GT(estimate.fee_rate, 0.0);
}

// ============================================================================
// BFS Iteration Limit Tests (Issue #10)
// ============================================================================

BOOST_AUTO_TEST_CASE(bfs_iteration_limit)
{
    // Test that UpdateParentsOf is bounded

    mempool::MempoolLimits limits;
    limits.max_ancestors = 1000;  // Allow large ancestor count for this test
    limits.max_descendants = 1000;

    mempool::Mempool pool(limits);

    // Create a chain of transactions (tests bounded BFS)
    std::vector<CTransactionRef> txChain;

    CScript trueScript;
    trueScript << OP_TRUE;

    // First transaction
    CMutableTransaction tx0;
    tx0.nVersion = 1;
    CTxIn vin0;
    vin0.prevout.hash.SetNull();
    vin0.prevout.n = 0xFFFFFFFF;
    tx0.vin.push_back(vin0);
    CTxOut vout0;
    vout0.nValue = 100000;
    vout0.scriptPubKey = trueScript;
    tx0.vout.push_back(vout0);

    auto txref0 = MakeTransactionRef(tx0);
    BOOST_CHECK(pool.AddTx(txref0, 100, 1, true));
    txChain.push_back(txref0);

    // Create a chain of 100 transactions (should work with bounded BFS)
    for (int i = 1; i < 100; ++i) {
        CMutableTransaction tx;
        tx.nVersion = 1;
        CTxIn vin;
        vin.prevout.hash = txChain.back()->GetHash();
        vin.prevout.n = 0;
        tx.vin.push_back(vin);
        CTxOut vout;
        vout.nValue = 100000 - i * 100;
        vout.scriptPubKey = trueScript;
        tx.vout.push_back(vout);

        auto txref = MakeTransactionRef(tx);
        // This should complete in reasonable time due to BFS bounds
        bool added = pool.AddTx(txref, 100, 1, true);
        if (added) {
            txChain.push_back(txref);
        }
    }

    // Pool should have transactions (test completed without timeout)
    BOOST_CHECK_GT(pool.Size(), 0u);
}

// ============================================================================
// Integration Test - Combined Security Checks
// ============================================================================

BOOST_AUTO_TEST_CASE(block_template_security_integration)
{
    // Integration test ensuring all security checks work together

    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_security";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    Consensus::Params params = Consensus::RegtestParams();
    params.nMaxBlockTransactions = 100;

    mining::BlockTemplateGenerator generator(chainman, params);

    CScript coinbaseScript;
    coinbaseScript << OP_TRUE;
    auto tmpl = generator.CreateSimpleTemplate(coinbaseScript);
    BOOST_REQUIRE(tmpl != nullptr);

    CScript trueScript;
    trueScript << OP_TRUE;

    // Mix of valid, negative fee, and overflow-causing transactions
    std::vector<mining::TxEntry> transactions;

    // Valid transaction
    CMutableTransaction validTx;
    validTx.nVersion = 1;
    CTxIn validVin;
    validVin.prevout.hash = uint256::ONE;
    validVin.prevout.n = 0;
    validTx.vin.push_back(validVin);
    CTxOut validVout;
    validVout.nValue = 1000;
    validVout.scriptPubKey = trueScript;
    validTx.vout.push_back(validVout);

    mining::TxEntry validEntry;
    validEntry.tx = MakeTransactionRef(validTx);
    validEntry.nFee = 1000;
    validEntry.nSigOps = 1;
    validEntry.nSize = 100;
    transactions.push_back(validEntry);

    // Negative fee transaction (should be skipped)
    CMutableTransaction negTx;
    negTx.nVersion = 1;
    CTxIn negVin;
    negVin.prevout.hash = uint256::ONE;
    negVin.prevout.n = 1;
    negTx.vin.push_back(negVin);
    CTxOut negVout;
    negVout.nValue = 1000;
    negVout.scriptPubKey = trueScript;
    negTx.vout.push_back(negVout);

    mining::TxEntry negEntry;
    negEntry.tx = MakeTransactionRef(negTx);
    negEntry.nFee = -500;  // Negative
    negEntry.nSigOps = 1;
    negEntry.nSize = 100;
    transactions.push_back(negEntry);

    // Another valid transaction
    CMutableTransaction valid2Tx;
    valid2Tx.nVersion = 1;
    CTxIn valid2Vin;
    valid2Vin.prevout.hash = uint256::ONE;
    valid2Vin.prevout.n = 2;
    valid2Tx.vin.push_back(valid2Vin);
    CTxOut valid2Vout;
    valid2Vout.nValue = 2000;
    valid2Vout.scriptPubKey = trueScript;
    valid2Tx.vout.push_back(valid2Vout);

    mining::TxEntry valid2Entry;
    valid2Entry.tx = MakeTransactionRef(valid2Tx);
    valid2Entry.nFee = 2000;
    valid2Entry.nSigOps = 1;
    valid2Entry.nSize = 100;
    transactions.push_back(valid2Entry);

    generator.AddTransactions(*tmpl, transactions);

    // Check results
    BOOST_CHECK(tmpl->IsValid());
    BOOST_CHECK(MoneyRange(tmpl->nTotalFees));
    // Should have coinbase + 2 valid transactions (negative fee skipped)
    BOOST_CHECK_EQUAL(tmpl->block.vtx.size(), 3u);
    BOOST_CHECK_EQUAL(tmpl->nTotalFees, 3000);  // 1000 + 2000

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_SUITE_END()
