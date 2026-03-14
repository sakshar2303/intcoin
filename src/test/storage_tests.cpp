// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <storage/blockstore.h>
#include <storage/chainstate.h>
#include <storage/db.h>
#include <storage/utxo.h>

#include <consensus/params.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <util/serialize.h>

#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>

BOOST_AUTO_TEST_SUITE(storage_tests)

// ============================================================================
// Database tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(db_tests)

BOOST_AUTO_TEST_CASE(memory_database_basic)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);

    BOOST_CHECK(db->Open("/test/path") == storage::DBError::OK);
    BOOST_CHECK(db->IsOpen());

    // Put and Get
    std::string key = "test_key";
    std::string value = "test_value";

    BOOST_CHECK(db->Put(storage::ToSpan(key), storage::ToSpan(value)) == storage::DBError::OK);

    std::vector<uint8_t> retrieved;
    BOOST_CHECK(db->Get(storage::ToSpan(key), retrieved) == storage::DBError::OK);
    BOOST_CHECK_EQUAL(storage::ToString(retrieved), value);

    // Exists
    BOOST_CHECK(db->Exists(storage::ToSpan(key)));
    BOOST_CHECK(!db->Exists(storage::ToSpan(std::string("nonexistent"))));

    db->Close();
    BOOST_CHECK(!db->IsOpen());
}

BOOST_AUTO_TEST_CASE(memory_database_delete)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);
    db->Open("/test/path");

    std::string key = "delete_key";
    std::string value = "delete_value";

    db->Put(storage::ToSpan(key), storage::ToSpan(value));
    BOOST_CHECK(db->Exists(storage::ToSpan(key)));

    db->Delete(storage::ToSpan(key));
    BOOST_CHECK(!db->Exists(storage::ToSpan(key)));

    std::vector<uint8_t> retrieved;
    BOOST_CHECK(db->Get(storage::ToSpan(key), retrieved) == storage::DBError::NOT_FOUND);
}

BOOST_AUTO_TEST_CASE(memory_database_batch)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);
    db->Open("/test/path");

    auto batch = db->NewBatch();
    BOOST_REQUIRE(batch != nullptr);

    batch->Put(storage::ToSpan(std::string("key1")), storage::ToSpan(std::string("value1")));
    batch->Put(storage::ToSpan(std::string("key2")), storage::ToSpan(std::string("value2")));
    batch->Put(storage::ToSpan(std::string("key3")), storage::ToSpan(std::string("value3")));

    // Keys shouldn't exist yet
    BOOST_CHECK(!db->Exists(storage::ToSpan(std::string("key1"))));

    // Write batch
    BOOST_CHECK(db->Write(*batch) == storage::DBError::OK);

    // Now keys should exist
    BOOST_CHECK(db->Exists(storage::ToSpan(std::string("key1"))));
    BOOST_CHECK(db->Exists(storage::ToSpan(std::string("key2"))));
    BOOST_CHECK(db->Exists(storage::ToSpan(std::string("key3"))));
}

BOOST_AUTO_TEST_CASE(memory_database_iterator)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);
    db->Open("/test/path");

    // Insert some data
    db->Put(storage::ToSpan(std::string("aaa")), storage::ToSpan(std::string("1")));
    db->Put(storage::ToSpan(std::string("bbb")), storage::ToSpan(std::string("2")));
    db->Put(storage::ToSpan(std::string("ccc")), storage::ToSpan(std::string("3")));

    auto iter = db->NewIterator();
    BOOST_REQUIRE(iter != nullptr);

    // SeekToFirst
    iter->SeekToFirst();
    BOOST_CHECK(iter->Valid());
    BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "aaa");

    // Next
    iter->Next();
    BOOST_CHECK(iter->Valid());
    BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "bbb");

    // Seek
    iter->Seek(storage::ToSpan(std::string("bb")));
    BOOST_CHECK(iter->Valid());
    BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "bbb");

    // SeekToLast
    iter->SeekToLast();
    BOOST_CHECK(iter->Valid());
    BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "ccc");
}

BOOST_AUTO_TEST_CASE(db_error_string)
{
    BOOST_CHECK_EQUAL(std::string(storage::DBErrorString(storage::DBError::OK)), "OK");
    BOOST_CHECK_EQUAL(std::string(storage::DBErrorString(storage::DBError::NOT_FOUND)), "Not found");
    BOOST_CHECK_EQUAL(std::string(storage::DBErrorString(storage::DBError::CORRUPTION)), "Database corruption");
}

#ifdef USE_LEVELDB

BOOST_AUTO_TEST_CASE(leveldb_basic)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_leveldb_basic";
    std::filesystem::remove_all(tempDir);

    auto db = storage::CreateDatabase("leveldb");
    BOOST_REQUIRE(db != nullptr);

    BOOST_CHECK(db->Open(tempDir.string()) == storage::DBError::OK);
    BOOST_CHECK(db->IsOpen());

    // Put and Get
    std::string key = "test_key";
    std::string value = "test_value";

    BOOST_CHECK(db->Put(storage::ToSpan(key), storage::ToSpan(value)) == storage::DBError::OK);

    std::vector<uint8_t> retrieved;
    BOOST_CHECK(db->Get(storage::ToSpan(key), retrieved) == storage::DBError::OK);
    BOOST_CHECK_EQUAL(storage::ToString(retrieved), value);

    // Exists
    BOOST_CHECK(db->Exists(storage::ToSpan(key)));
    BOOST_CHECK(!db->Exists(storage::ToSpan(std::string("nonexistent"))));

    db->Close();
    BOOST_CHECK(!db->IsOpen());

    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_persistence)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_leveldb_persist";
    std::filesystem::remove_all(tempDir);

    // Write data
    {
        auto db = storage::CreateDatabase("leveldb");
        BOOST_REQUIRE(db != nullptr);
        BOOST_REQUIRE(db->Open(tempDir.string()) == storage::DBError::OK);

        db->Put(storage::ToSpan(std::string("persist_key")), storage::ToSpan(std::string("persist_value")));
        db->Close();
    }

    // Reopen and read
    {
        auto db = storage::CreateDatabase("leveldb");
        BOOST_REQUIRE(db != nullptr);
        BOOST_REQUIRE(db->Open(tempDir.string()) == storage::DBError::OK);

        std::vector<uint8_t> retrieved;
        BOOST_CHECK(db->Get(storage::ToSpan(std::string("persist_key")), retrieved) == storage::DBError::OK);
        BOOST_CHECK_EQUAL(storage::ToString(retrieved), "persist_value");

        db->Close();
    }

    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_delete)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_leveldb_delete";
    std::filesystem::remove_all(tempDir);

    auto db = storage::CreateDatabase("leveldb");
    BOOST_REQUIRE(db != nullptr);
    db->Open(tempDir.string());

    std::string key = "delete_key";
    std::string value = "delete_value";

    db->Put(storage::ToSpan(key), storage::ToSpan(value));
    BOOST_CHECK(db->Exists(storage::ToSpan(key)));

    db->Delete(storage::ToSpan(key));
    BOOST_CHECK(!db->Exists(storage::ToSpan(key)));

    std::vector<uint8_t> retrieved;
    BOOST_CHECK(db->Get(storage::ToSpan(key), retrieved) == storage::DBError::NOT_FOUND);

    db->Close();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_batch)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_leveldb_batch";
    std::filesystem::remove_all(tempDir);

    auto db = storage::CreateDatabase("leveldb");
    BOOST_REQUIRE(db != nullptr);
    db->Open(tempDir.string());

    auto batch = db->NewBatch();
    BOOST_REQUIRE(batch != nullptr);

    batch->Put(storage::ToSpan(std::string("key1")), storage::ToSpan(std::string("value1")));
    batch->Put(storage::ToSpan(std::string("key2")), storage::ToSpan(std::string("value2")));
    batch->Put(storage::ToSpan(std::string("key3")), storage::ToSpan(std::string("value3")));

    // Keys shouldn't exist yet
    BOOST_CHECK(!db->Exists(storage::ToSpan(std::string("key1"))));

    // Write batch atomically
    BOOST_CHECK(db->Write(*batch) == storage::DBError::OK);

    // Now keys should exist
    BOOST_CHECK(db->Exists(storage::ToSpan(std::string("key1"))));
    BOOST_CHECK(db->Exists(storage::ToSpan(std::string("key2"))));
    BOOST_CHECK(db->Exists(storage::ToSpan(std::string("key3"))));

    db->Close();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_iterator)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_leveldb_iter";
    std::filesystem::remove_all(tempDir);

    auto db = storage::CreateDatabase("leveldb");
    BOOST_REQUIRE(db != nullptr);
    db->Open(tempDir.string());

    // Insert some data
    db->Put(storage::ToSpan(std::string("aaa")), storage::ToSpan(std::string("1")));
    db->Put(storage::ToSpan(std::string("bbb")), storage::ToSpan(std::string("2")));
    db->Put(storage::ToSpan(std::string("ccc")), storage::ToSpan(std::string("3")));

    {
        // Scope the iterator so it's destroyed before db->Close()
        auto iter = db->NewIterator();
        BOOST_REQUIRE(iter != nullptr);

        // SeekToFirst
        iter->SeekToFirst();
        BOOST_CHECK(iter->Valid());
        BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "aaa");

        // Next
        iter->Next();
        BOOST_CHECK(iter->Valid());
        BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "bbb");

        // Seek
        iter->Seek(storage::ToSpan(std::string("bb")));
        BOOST_CHECK(iter->Valid());
        BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "bbb");

        // SeekToLast
        iter->SeekToLast();
        BOOST_CHECK(iter->Valid());
        BOOST_CHECK_EQUAL(storage::ToString(iter->Key()), "ccc");
    }

    db->Close();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_compact)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_leveldb_compact";
    std::filesystem::remove_all(tempDir);

    auto db = storage::CreateDatabase("leveldb");
    BOOST_REQUIRE(db != nullptr);
    db->Open(tempDir.string());

    // Write some data
    for (int i = 0; i < 100; ++i) {
        std::string key = "key_" + std::to_string(i);
        std::string value = "value_" + std::to_string(i);
        db->Put(storage::ToSpan(key), storage::ToSpan(value));
    }

    // Compact should not throw
    db->Compact();

    // Data should still be accessible
    std::vector<uint8_t> retrieved;
    BOOST_CHECK(db->Get(storage::ToSpan(std::string("key_50")), retrieved) == storage::DBError::OK);
    BOOST_CHECK_EQUAL(storage::ToString(retrieved), "value_50");

    BOOST_CHECK(db->ApproximateSize() > 0);

    db->Close();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_sync_write)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_leveldb_sync";
    std::filesystem::remove_all(tempDir);

    auto db = storage::CreateDatabase("leveldb");
    BOOST_REQUIRE(db != nullptr);
    db->Open(tempDir.string());

    // Write with sync=true (forces fsync)
    BOOST_CHECK(db->Put(storage::ToSpan(std::string("sync_key")),
                        storage::ToSpan(std::string("sync_value")),
                        true) == storage::DBError::OK);

    std::vector<uint8_t> retrieved;
    BOOST_CHECK(db->Get(storage::ToSpan(std::string("sync_key")), retrieved) == storage::DBError::OK);

    db->Close();
    std::filesystem::remove_all(tempDir);
}

#endif // USE_LEVELDB

BOOST_AUTO_TEST_SUITE_END() // db_tests

// ============================================================================
// Block store tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(blockstore_tests)

BOOST_AUTO_TEST_CASE(memory_blockstore_basic)
{
    auto store = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(store != nullptr);

    BOOST_CHECK(store->Init("/test/path"));

    // Create a simple block
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;
    block.nBits = 0x1d00ffff;
    block.nNonce = 12345;

    // Write block
    storage::BlockLocation location;
    BOOST_CHECK(store->WriteBlock(block, 0, location));
    BOOST_CHECK(!location.IsNull());

    // Check existence
    uint256 hash = block.GetHash();
    BOOST_CHECK(store->HasBlock(hash));

    // Read block back
    CBlock retrieved;
    BOOST_CHECK(store->ReadBlock(location, retrieved));
    BOOST_CHECK_EQUAL(retrieved.nVersion, block.nVersion);
    BOOST_CHECK_EQUAL(retrieved.nTime, block.nTime);
    BOOST_CHECK_EQUAL(retrieved.nNonce, block.nNonce);

    store->Shutdown();
}

BOOST_AUTO_TEST_CASE(memory_blockstore_location)
{
    auto store = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(store != nullptr);
    store->Init("/test/path");

    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;

    storage::BlockLocation location;
    store->WriteBlock(block, 0, location);

    // Get location
    auto locOpt = store->GetBlockLocation(block.GetHash());
    BOOST_REQUIRE(locOpt.has_value());
    BOOST_CHECK_EQUAL(locOpt->nFile, location.nFile);
    BOOST_CHECK_EQUAL(locOpt->nPos, location.nPos);

    store->Shutdown();
}

BOOST_AUTO_TEST_CASE(memory_blockstore_undo)
{
    auto store = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(store != nullptr);
    store->Init("/test/path");

    CBlock block;
    block.nVersion = 1;
    storage::BlockLocation location;
    store->WriteBlock(block, 0, location);

    // Write undo data
    storage::BlockUndo undo;
    undo.vtxundo.push_back({0x01, 0x02, 0x03});
    undo.vtxundo.push_back({0x04, 0x05});

    BOOST_CHECK(store->WriteUndo(block.GetHash(), undo));

    // Read undo data
    storage::BlockUndo retrieved;
    BOOST_CHECK(store->ReadUndo(block.GetHash(), retrieved));
    BOOST_CHECK_EQUAL(retrieved.vtxundo.size(), 2u);
    BOOST_CHECK_EQUAL(retrieved.vtxundo[0].size(), 3u);

    store->Shutdown();
}

BOOST_AUTO_TEST_CASE(blockstore_file_info)
{
    auto store = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(store != nullptr);
    store->Init("/test/path");

    CBlock block;
    block.nVersion = 1;
    storage::BlockLocation location;
    store->WriteBlock(block, 0, location);

    auto info = store->GetFileInfo(0);
    BOOST_CHECK_EQUAL(info.nBlocks, 1u);

    BOOST_CHECK_EQUAL(store->GetFileCount(), 1);
    BOOST_CHECK(store->GetTotalSize() > 0);

    store->Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // blockstore_tests

// ============================================================================
// UTXO set tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(utxo_tests)

BOOST_AUTO_TEST_CASE(memory_utxo_basic)
{
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);

    BOOST_CHECK(utxo->Init("/test/path"));

    // Create an outpoint and coin
    uint256 txid;
    txid.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    COutPoint outpoint(txid, 0);

    CTxOut txout(50 * COIN, {0x76, 0xa9});  // Simple P2PKH-like script
    storage::Coin coin(txout, 100, false);

    // Add coin
    BOOST_CHECK(utxo->AddCoin(outpoint, coin));
    BOOST_CHECK(utxo->HaveCoin(outpoint));

    // Get coin
    auto retrieved = utxo->GetCoin(outpoint);
    BOOST_REQUIRE(retrieved.has_value());
    BOOST_CHECK_EQUAL(retrieved->GetValue(), 50 * COIN);
    BOOST_CHECK_EQUAL(retrieved->nHeight, 100);
    BOOST_CHECK(!retrieved->fCoinBase);

    utxo->Shutdown();
}

BOOST_AUTO_TEST_CASE(memory_utxo_spend)
{
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);
    utxo->Init("/test/path");

    uint256 txid;
    txid.SetHex("abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890");
    COutPoint outpoint(txid, 1);

    CTxOut txout(25 * COIN, {0x00, 0x14});
    storage::Coin coin(txout, 200, true);

    utxo->AddCoin(outpoint, coin);

    // Spend coin
    storage::Coin spent;
    BOOST_CHECK(utxo->SpendCoin(outpoint, spent));
    BOOST_CHECK_EQUAL(spent.GetValue(), 25 * COIN);
    BOOST_CHECK(spent.fCoinBase);

    // Should no longer exist
    BOOST_CHECK(!utxo->HaveCoin(outpoint));

    utxo->Shutdown();
}

BOOST_AUTO_TEST_CASE(memory_utxo_add_coins_from_tx)
{
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);
    utxo->Init("/test/path");

    // Create a transaction with multiple outputs
    std::vector<CTxIn> vin;
    vin.emplace_back();  // Coinbase input

    std::vector<CTxOut> vout;
    vout.emplace_back(50 * COIN, std::vector<uint8_t>{0x76, 0xa9});
    vout.emplace_back(25 * COIN, std::vector<uint8_t>{0x00, 0x14});
    vout.emplace_back(10 * COIN, std::vector<uint8_t>{0x6a});  // OP_RETURN (should be skipped)

    CTransaction tx(std::move(vin), std::move(vout));
    uint256 txid = tx.GetHash();

    utxo->AddCoins(tx, 500);

    // First two outputs should exist
    BOOST_CHECK(utxo->HaveCoin(COutPoint(txid, 0)));
    BOOST_CHECK(utxo->HaveCoin(COutPoint(txid, 1)));

    // OP_RETURN output should not exist
    BOOST_CHECK(!utxo->HaveCoin(COutPoint(txid, 2)));

    utxo->Shutdown();
}

BOOST_AUTO_TEST_CASE(memory_utxo_best_block)
{
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);
    utxo->Init("/test/path");

    uint256 hash;
    hash.SetHex("fedcba0987654321fedcba0987654321fedcba0987654321fedcba0987654321");

    utxo->SetBestBlock(hash);
    BOOST_CHECK(utxo->GetBestBlock() == hash);

    utxo->Shutdown();
}

BOOST_AUTO_TEST_CASE(memory_utxo_stats)
{
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);
    utxo->Init("/test/path");

    // Add some coins
    for (int i = 0; i < 5; ++i) {
        uint256 txid;
        txid.SetHex(std::string(64, '0' + i));
        COutPoint outpoint(txid, 0);
        CTxOut txout(10 * COIN, {0x76, 0xa9});
        storage::Coin coin(txout, i, false);
        utxo->AddCoin(outpoint, coin);
    }

    BOOST_CHECK_EQUAL(utxo->GetCoinCount(), 5u);
    BOOST_CHECK_EQUAL(utxo->GetTotalValue(), 50 * COIN);

    auto stats = utxo->GetStats();
    BOOST_CHECK_EQUAL(stats.nCoins, 5u);
    BOOST_CHECK_EQUAL(stats.nTotalAmount, 50 * COIN);

    utxo->Shutdown();
}

BOOST_AUTO_TEST_CASE(coins_view_cache)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    // Add coin to base
    uint256 txid;
    txid.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    COutPoint outpoint(txid, 0);
    CTxOut txout(100 * COIN, {0x76});
    storage::Coin coin(txout, 50, false);
    base->AddCoin(outpoint, coin);

    // Create cache
    storage::CCoinsViewCache cache(base.get());

    // Read from cache (should fetch from base)
    BOOST_CHECK(cache.HaveCoin(outpoint));
    auto retrieved = cache.GetCoin(outpoint);
    BOOST_REQUIRE(retrieved.has_value());
    BOOST_CHECK_EQUAL(retrieved->GetValue(), 100 * COIN);

    // Should now be in cache
    BOOST_CHECK(cache.HaveCoinInCache(outpoint));

    // Modify through cache
    uint256 txid2;
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    COutPoint outpoint2(txid2, 0);
    CTxOut txout2(50 * COIN, {0x00});
    storage::Coin coin2(txout2, 60, true);
    cache.AddCoin(outpoint2, coin2);

    // New coin in cache but not in base yet
    BOOST_CHECK(cache.HaveCoin(outpoint2));
    BOOST_CHECK(!base->HaveCoin(outpoint2));

    // Flush cache
    cache.Flush();

    // Now should be in base
    BOOST_CHECK(base->HaveCoin(outpoint2));

    base->Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // utxo_tests

// ============================================================================
// Chain state tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(chainstate_tests)

BOOST_AUTO_TEST_CASE(chain_basic)
{
    storage::CChain chain;

    BOOST_CHECK(chain.Genesis() == nullptr);
    BOOST_CHECK(chain.Tip() == nullptr);
    BOOST_CHECK_EQUAL(chain.Height(), -1);
}

BOOST_AUTO_TEST_CASE(block_index_basic)
{
    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;
    header.nBits = 0x1d00ffff;
    header.nNonce = 12345;

    storage::CBlockIndex index(header);

    BOOST_CHECK_EQUAL(index.nVersion, 1);
    BOOST_CHECK_EQUAL(index.nTime, 1234567890u);
    BOOST_CHECK_EQUAL(index.nBits, 0x1d00ffffu);
    BOOST_CHECK_EQUAL(index.nNonce, 12345u);
    BOOST_CHECK_EQUAL(index.nHeight, -1);  // Not yet linked

    // Get header back
    CBlockHeader retrieved = index.GetBlockHeader();
    BOOST_CHECK_EQUAL(retrieved.nVersion, header.nVersion);
    BOOST_CHECK_EQUAL(retrieved.nTime, header.nTime);
}

BOOST_AUTO_TEST_CASE(block_index_status)
{
    storage::CBlockIndex index;

    BOOST_CHECK(!index.IsValid());
    BOOST_CHECK(!index.HasData());
    BOOST_CHECK(!index.HasUndo());

    index.nStatus |= storage::BlockStatus::VALID_HEADER;
    BOOST_CHECK(index.IsValid(storage::BlockStatus::VALID_HEADER));

    index.nStatus |= storage::BlockStatus::BLOCK_HAVE_DATA;
    BOOST_CHECK(index.HasData());

    index.nStatus |= storage::BlockStatus::BLOCK_HAVE_UNDO;
    BOOST_CHECK(index.HasUndo());
}

BOOST_AUTO_TEST_CASE(block_index_ancestor)
{
    // Create a chain of block indexes
    storage::CBlockIndex genesis;
    genesis.nHeight = 0;
    genesis.hash.SetHex("0000000000000000000000000000000000000000000000000000000000000001");

    storage::CBlockIndex block1;
    block1.nHeight = 1;
    block1.pprev = &genesis;
    block1.hash.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    storage::CBlockIndex block2;
    block2.nHeight = 2;
    block2.pprev = &block1;
    block2.hash.SetHex("0000000000000000000000000000000000000000000000000000000000000003");

    // Test GetAncestor
    BOOST_CHECK(block2.GetAncestor(2) == &block2);
    BOOST_CHECK(block2.GetAncestor(1) == &block1);
    BOOST_CHECK(block2.GetAncestor(0) == &genesis);
    BOOST_CHECK(block2.GetAncestor(-1) == nullptr);
    BOOST_CHECK(block2.GetAncestor(3) == nullptr);
}

BOOST_AUTO_TEST_CASE(chainstate_manager_init)
{
    storage::ChainStateManager chainman;

    // Create temp directory
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_chainstate";
    std::filesystem::remove_all(tempDir);

    BOOST_CHECK(chainman.Init(tempDir));

    BOOST_CHECK_EQUAL(chainman.ActiveHeight(), -1);
    BOOST_CHECK(chainman.ActiveTip() == nullptr);
    BOOST_CHECK_EQUAL(chainman.GetBlockCount(), 0u);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(chainstate_manager_add_block)
{
    storage::ChainStateManager chainman;

    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_chainstate2";
    std::filesystem::remove_all(tempDir);

    BOOST_REQUIRE(chainman.Init(tempDir));

    // Add genesis block header
    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.nTime = 1234567890;
    genesis.nBits = 0x1d00ffff;
    genesis.nNonce = 12345;

    auto* pindex = chainman.AddToBlockIndex(genesis);
    BOOST_REQUIRE(pindex != nullptr);
    BOOST_CHECK_EQUAL(pindex->nHeight, 0);
    BOOST_CHECK(pindex->pprev == nullptr);
    BOOST_CHECK(chainman.HaveBlock(genesis.GetHash()));

    // Add child block header
    CBlockHeader child;
    child.nVersion = 1;
    child.hashPrevBlock = genesis.GetHash();
    child.nTime = 1234567900;
    child.nBits = 0x1d00ffff;
    child.nNonce = 67890;

    auto* pindexChild = chainman.AddToBlockIndex(child);
    BOOST_REQUIRE(pindexChild != nullptr);
    BOOST_CHECK_EQUAL(pindexChild->nHeight, 1);
    BOOST_CHECK(pindexChild->pprev == pindex);

    BOOST_CHECK_EQUAL(chainman.GetBlockCount(), 2u);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(chain_locator)
{
    storage::CChain chain;

    // Create some block indexes and link them
    std::vector<std::unique_ptr<storage::CBlockIndex>> indexes;
    for (int i = 0; i < 100; ++i) {
        auto idx = std::make_unique<storage::CBlockIndex>();
        idx->nHeight = i;
        idx->hash.SetHex(std::string(64 - std::to_string(i).length(), '0') + std::to_string(i));
        if (i > 0) {
            idx->pprev = indexes[i - 1].get();
        }
        indexes.push_back(std::move(idx));
    }

    chain.SetTip(indexes.back().get());
    BOOST_CHECK_EQUAL(chain.Height(), 99);

    auto locator = chain.GetLocator();
    BOOST_CHECK(!locator.empty());
    BOOST_CHECK(locator.front() == chain.Tip()->GetBlockHash());
    BOOST_CHECK(locator.back() == chain.Genesis()->GetBlockHash());
}

BOOST_AUTO_TEST_SUITE_END() // chainstate_tests

// ============================================================================
// AssumeUTXO tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(assumeutxo_tests)

BOOST_AUTO_TEST_CASE(snapshot_metadata_basic)
{
    storage::UTXOSnapshotMetadata metadata;

    // Check defaults
    BOOST_CHECK_EQUAL(metadata.magic, storage::UTXOSnapshotMetadata::SNAPSHOT_MAGIC);
    BOOST_CHECK_EQUAL(metadata.version, storage::UTXOSnapshotMetadata::SNAPSHOT_VERSION);
    BOOST_CHECK_EQUAL(metadata.height, 0);
    BOOST_CHECK_EQUAL(metadata.nCoins, 0u);
    BOOST_CHECK_EQUAL(metadata.nTxs, 0u);
    BOOST_CHECK(metadata.IsValid());

    // Test serialization roundtrip
    metadata.height = 100;
    metadata.nCoins = 50000;
    metadata.nTxs = 10000;
    metadata.blockhash.SetHex("0000000000000000000000000000000000000000000000000000000000001234");
    metadata.utxoSetHash.SetHex("abcdef0000000000000000000000000000000000000000000000000000000001");

    // Serialize
    DataStream ss;
    ss << metadata;

    // Deserialize
    storage::UTXOSnapshotMetadata restored;
    ss >> restored;

    BOOST_CHECK_EQUAL(restored.magic, metadata.magic);
    BOOST_CHECK_EQUAL(restored.version, metadata.version);
    BOOST_CHECK_EQUAL(restored.height, 100);
    BOOST_CHECK_EQUAL(restored.nCoins, 50000u);
    BOOST_CHECK_EQUAL(restored.nTxs, 10000u);
    BOOST_CHECK(restored.blockhash == metadata.blockhash);
    BOOST_CHECK(restored.utxoSetHash == metadata.utxoSetHash);
    BOOST_CHECK(restored.IsValid());
}

BOOST_AUTO_TEST_CASE(snapshot_metadata_invalid)
{
    storage::UTXOSnapshotMetadata metadata;

    // Invalid magic
    metadata.magic = 0x12345678;
    BOOST_CHECK(!metadata.IsValid());

    // Reset magic, invalid version
    metadata.magic = storage::UTXOSnapshotMetadata::SNAPSHOT_MAGIC;
    metadata.version = 999;
    BOOST_CHECK(!metadata.IsValid());

    // Reset version, negative height
    metadata.version = storage::UTXOSnapshotMetadata::SNAPSHOT_VERSION;
    metadata.height = -1;
    BOOST_CHECK(!metadata.IsValid());
}

BOOST_AUTO_TEST_CASE(snapshot_result_to_string)
{
    BOOST_CHECK_EQUAL(storage::SnapshotResultToString(storage::SnapshotResult::SUCCESS), "success");
    BOOST_CHECK_EQUAL(storage::SnapshotResultToString(storage::SnapshotResult::OPEN_FAILED), "failed to open file");
    BOOST_CHECK_EQUAL(storage::SnapshotResultToString(storage::SnapshotResult::INVALID_MAGIC), "invalid magic bytes");
    BOOST_CHECK_EQUAL(storage::SnapshotResultToString(storage::SnapshotResult::HASH_MISMATCH), "hash mismatch");
}

BOOST_AUTO_TEST_CASE(snapshot_dump_and_load)
{
    // Create a memory UTXO set with some coins
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);
    BOOST_CHECK(utxo->Init(""));

    // Add some coins
    uint256 txhash1;
    txhash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 txhash2;
    txhash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    COutPoint outpoint1(txhash1, 0);
    COutPoint outpoint2(txhash2, 1);

    CTxOut txout1;
    txout1.nValue = 50 * COIN;
    txout1.scriptPubKey = CScript() << OP_TRUE;

    CTxOut txout2;
    txout2.nValue = 100 * COIN;
    txout2.scriptPubKey = CScript() << OP_DUP << OP_HASH160;

    storage::Coin coin1(txout1, 1, true);
    storage::Coin coin2(txout2, 2, false);

    BOOST_CHECK(utxo->AddCoin(outpoint1, coin1));
    BOOST_CHECK(utxo->AddCoin(outpoint2, coin2));

    // Set best block
    uint256 bestBlock;
    bestBlock.SetHex("0000000000000000000000000000000000000000000000000000000000005678");
    utxo->SetBestBlock(bestBlock);

    // Dump snapshot
    auto tempPath = std::filesystem::temp_directory_path() / "intcoin_test_snapshot.dat";
    std::filesystem::remove(tempPath);  // Clean up any existing file

    storage::UTXOSnapshotMetadata metadata;
    auto dumpResult = storage::DumpUTXOSnapshot(*utxo, tempPath, metadata);
    BOOST_CHECK(dumpResult == storage::SnapshotResult::SUCCESS);
    BOOST_CHECK(metadata.IsValid());
    BOOST_CHECK(metadata.blockhash == bestBlock);
    BOOST_CHECK_EQUAL(metadata.nCoins, 2u);

    // Verify the snapshot file
    storage::UTXOSnapshotMetadata verifyMetadata;
    auto verifyResult = storage::VerifyUTXOSnapshot(tempPath, verifyMetadata);
    BOOST_CHECK(verifyResult == storage::SnapshotResult::SUCCESS);
    BOOST_CHECK_EQUAL(verifyMetadata.nCoins, metadata.nCoins);
    BOOST_CHECK(verifyMetadata.blockhash == metadata.blockhash);

    // Clean up
    std::filesystem::remove(tempPath);
    utxo->Shutdown();
}

BOOST_AUTO_TEST_CASE(snapshot_verify_nonexistent_file)
{
    storage::UTXOSnapshotMetadata metadata;
    auto result = storage::VerifyUTXOSnapshot("/nonexistent/path/snapshot.dat", metadata);
    BOOST_CHECK(result == storage::SnapshotResult::OPEN_FAILED);
}

BOOST_AUTO_TEST_CASE(snapshot_verify_invalid_file)
{
    // Create a file with invalid magic but full metadata size
    // Metadata size: 2*uint32 + int32 + 2*uint256 + 2*uint64 = 8 + 4 + 64 + 16 = 92 bytes
    auto tempPath = std::filesystem::temp_directory_path() / "intcoin_test_invalid.dat";

    {
        std::ofstream file(tempPath, std::ios::binary);
        // Write invalid magic followed by zeros for the rest
        uint32_t badMagic = 0xDEADBEEF;
        file.write(reinterpret_cast<const char*>(&badMagic), sizeof(badMagic));
        // Write padding to make total size >= 92 bytes
        std::vector<uint8_t> padding(88, 0);  // 92 - 4 = 88 more bytes
        file.write(reinterpret_cast<const char*>(padding.data()), padding.size());
    }

    storage::UTXOSnapshotMetadata metadata;
    auto result = storage::VerifyUTXOSnapshot(tempPath, metadata);
    BOOST_CHECK(result == storage::SnapshotResult::INVALID_MAGIC);

    std::filesystem::remove(tempPath);
}

BOOST_AUTO_TEST_CASE(assumeutxo_params)
{
    // Test AssumeUTXO data structure in consensus params
    Consensus::Params params;

    // Initially empty
    BOOST_CHECK(params.assumeutxo.empty());
    BOOST_CHECK(params.GetAssumeUTXO(0) == nullptr);
    BOOST_CHECK(params.GetAssumeUTXO(100) == nullptr);

    // Add an entry
    Consensus::Params::AssumeUTXOData entry;
    entry.height = 100;
    entry.blockhash.SetHex("0000000000000000000000000000000000000000000000000000000000001234");
    entry.utxoSetHash.SetHex("abcdef0000000000000000000000000000000000000000000000000000000001");
    entry.nCoins = 50000;
    entry.nTxs = 10000;
    params.assumeutxo.push_back(entry);

    // Should find height 100
    auto* found = params.GetAssumeUTXO(100);
    BOOST_REQUIRE(found != nullptr);
    BOOST_CHECK_EQUAL(found->height, 100);
    BOOST_CHECK_EQUAL(found->nCoins, 50000u);
    BOOST_CHECK_EQUAL(found->nTxs, 10000u);

    // Should not find other heights
    BOOST_CHECK(params.GetAssumeUTXO(0) == nullptr);
    BOOST_CHECK(params.GetAssumeUTXO(99) == nullptr);
    BOOST_CHECK(params.GetAssumeUTXO(101) == nullptr);
}

BOOST_AUTO_TEST_CASE(chainstate_manager_dump_snapshot)
{
    // Test snapshot dump without full chain activation
    // (Full activation test is slow due to RandomX init)
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);
    BOOST_CHECK(utxo->Init(""));

    // Add some coins
    uint256 txhash;
    txhash.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    COutPoint outpoint(txhash, 0);

    CTxOut txout;
    txout.nValue = 100 * COIN;
    txout.scriptPubKey = CScript() << OP_TRUE;
    storage::Coin coin(txout, 0, true);

    BOOST_CHECK(utxo->AddCoin(outpoint, coin));

    uint256 bestBlock;
    bestBlock.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    utxo->SetBestBlock(bestBlock);

    // Dump snapshot directly
    auto tempPath = std::filesystem::temp_directory_path() / "intcoin_test_snapshot_direct.dat";
    std::filesystem::remove(tempPath);

    storage::UTXOSnapshotMetadata metadata;
    auto result = storage::DumpUTXOSnapshot(*utxo, tempPath, metadata);
    BOOST_CHECK(result == storage::SnapshotResult::SUCCESS);
    BOOST_CHECK(metadata.IsValid());
    BOOST_CHECK(metadata.blockhash == bestBlock);
    BOOST_CHECK_EQUAL(metadata.nCoins, 1u);

    std::filesystem::remove(tempPath);
    utxo->Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // assumeutxo_tests

BOOST_AUTO_TEST_SUITE_END() // storage_tests
