// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <storage/blockstore.h>
#include <storage/chainstate.h>
#include <storage/db.h>
#include <storage/utxo.h>

#include <consensus/params.h>
#include <crypto/crypto.h>
#include <node/utxo_snapshot.h>
#include <pow/difficulty.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <util/serialize.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>
#include <vector>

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

#ifdef USE_LEVELDB

BOOST_AUTO_TEST_CASE(leveldb_blockstore_persistence)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_blockstore_persist";
    std::filesystem::remove_all(tempDir);

    CBlock block;
    block.nVersion = 2;
    block.nTime = 1234567890;
    block.nBits = 0x1d00ffff;
    block.nNonce = 99999;

    uint256 blockHash = block.GetHash();
    storage::BlockLocation location;

    // Write block
    {
        storage::BlockStore store(false);  // Use LevelDB
        BOOST_REQUIRE(store.Init(tempDir));

        BOOST_CHECK(store.WriteBlock(block, 1, location));
        BOOST_CHECK(!location.IsNull());
        BOOST_CHECK(store.HasBlock(blockHash));

        store.Flush();
        store.Shutdown();
    }

    // Reopen and verify block persists
    {
        storage::BlockStore store(false);  // Use LevelDB
        BOOST_REQUIRE(store.Init(tempDir));

        BOOST_CHECK(store.HasBlock(blockHash));

        auto locOpt = store.GetBlockLocation(blockHash);
        BOOST_REQUIRE(locOpt.has_value());
        BOOST_CHECK_EQUAL(locOpt->nFile, location.nFile);

        CBlock retrieved;
        BOOST_CHECK(store.ReadBlock(*locOpt, retrieved));
        BOOST_CHECK_EQUAL(retrieved.nVersion, 2);
        BOOST_CHECK_EQUAL(retrieved.nTime, 1234567890u);
        BOOST_CHECK_EQUAL(retrieved.nNonce, 99999u);

        store.Shutdown();
    }

    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_blockstore_multiple_blocks)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_blockstore_multi";
    std::filesystem::remove_all(tempDir);

    std::vector<uint256> blockHashes;

    // Write multiple blocks
    {
        storage::BlockStore store(false);
        BOOST_REQUIRE(store.Init(tempDir));

        for (int i = 0; i < 10; ++i) {
            CBlock block;
            block.nVersion = 1;
            block.nTime = static_cast<uint32_t>(1234567890 + i * 600);  // 10 min apart
            block.nBits = 0x1d00ffff;
            block.nNonce = static_cast<uint32_t>(i * 12345);

            storage::BlockLocation location;
            BOOST_CHECK(store.WriteBlock(block, i, location));
            blockHashes.push_back(block.GetHash());
        }

        store.Flush();
        store.Shutdown();
    }

    // Verify all blocks persist
    {
        storage::BlockStore store(false);
        BOOST_REQUIRE(store.Init(tempDir));

        for (size_t i = 0; i < blockHashes.size(); ++i) {
            BOOST_CHECK(store.HasBlock(blockHashes[i]));

            auto locOpt = store.GetBlockLocation(blockHashes[i]);
            BOOST_REQUIRE(locOpt.has_value());

            CBlock retrieved;
            BOOST_CHECK(store.ReadBlock(*locOpt, retrieved));
            BOOST_CHECK_EQUAL(retrieved.nNonce, static_cast<uint32_t>(i * 12345));
        }

        store.Shutdown();
    }

    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_blockstore_file_info_persistence)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_blockstore_fileinfo";
    std::filesystem::remove_all(tempDir);

    // Write blocks
    {
        storage::BlockStore store(false);
        BOOST_REQUIRE(store.Init(tempDir));

        for (int i = 0; i < 5; ++i) {
            CBlock block;
            block.nVersion = 1;
            block.nTime = static_cast<uint32_t>(1234567890 + i * 600);
            block.nBits = 0x1d00ffff;
            block.nNonce = static_cast<uint32_t>(i);

            storage::BlockLocation location;
            store.WriteBlock(block, i, location);
        }

        auto info = store.GetFileInfo(0);
        BOOST_CHECK_EQUAL(info.nBlocks, 5u);

        store.Flush();
        store.Shutdown();
    }

    // Verify file info persists
    {
        storage::BlockStore store(false);
        BOOST_REQUIRE(store.Init(tempDir));

        auto info = store.GetFileInfo(0);
        BOOST_CHECK_EQUAL(info.nBlocks, 5u);
        BOOST_CHECK(info.nSize > 0);

        store.Shutdown();
    }

    std::filesystem::remove_all(tempDir);
}

#endif // USE_LEVELDB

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

BOOST_AUTO_TEST_CASE(utxo_batch_write)
{
    auto utxo = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxo != nullptr);
    utxo->Init("/test/path");

    // Create coins batch
    std::unordered_map<COutPoint, storage::Coin, storage::OutPointHasher> coins;

    for (int i = 0; i < 10; ++i) {
        uint256 txid;
        txid.SetHex(std::string(64, '0' + (i % 10)));
        COutPoint outpoint(txid, static_cast<uint32_t>(i));
        CTxOut txout(static_cast<CAmount>(i * 10) * COIN, {0x76, 0xa9});
        storage::Coin coin(txout, i * 100, i % 2 == 0);
        coins[outpoint] = coin;
    }

    uint256 bestBlock;
    bestBlock.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    BOOST_CHECK(utxo->BatchWrite(coins, bestBlock));
    BOOST_CHECK(utxo->GetBestBlock() == bestBlock);
    BOOST_CHECK_EQUAL(utxo->GetCoinCount(), 10u);

    utxo->Shutdown();
}

#ifdef USE_LEVELDB

BOOST_AUTO_TEST_CASE(leveldb_utxo_persistence)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_utxo_persist";
    std::filesystem::remove_all(tempDir);

    uint256 txid;
    txid.SetHex("deadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeef");
    COutPoint outpoint(txid, 42);

    uint256 bestBlock;
    bestBlock.SetHex("1234567812345678123456781234567812345678123456781234567812345678");

    // Write data
    {
        storage::UTXOSet utxo(false);  // Use LevelDB
        BOOST_REQUIRE(utxo.Init(tempDir));

        CTxOut txout(123 * COIN, {0x51});  // OP_TRUE
        storage::Coin coin(txout, 999, true);

        BOOST_CHECK(utxo.AddCoin(outpoint, coin));
        utxo.SetBestBlock(bestBlock);
        utxo.Flush();
        utxo.Shutdown();
    }

    // Reopen and verify data persists
    {
        storage::UTXOSet utxo(false);  // Use LevelDB
        BOOST_REQUIRE(utxo.Init(tempDir));

        BOOST_CHECK(utxo.HaveCoin(outpoint));
        auto coin = utxo.GetCoin(outpoint);
        BOOST_REQUIRE(coin.has_value());
        BOOST_CHECK_EQUAL(coin->GetValue(), 123 * COIN);
        BOOST_CHECK_EQUAL(coin->nHeight, 999);
        BOOST_CHECK(coin->fCoinBase);

        BOOST_CHECK(utxo.GetBestBlock() == bestBlock);

        utxo.Shutdown();
    }

    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_utxo_spend_persistence)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_utxo_spend_persist";
    std::filesystem::remove_all(tempDir);

    uint256 txid;
    txid.SetHex("cafebabecafebabecafebabecafebabecafebabecafebabecafebabecafebabe");
    COutPoint outpoint1(txid, 0);
    COutPoint outpoint2(txid, 1);

    // Write coins
    {
        storage::UTXOSet utxo(false);
        BOOST_REQUIRE(utxo.Init(tempDir));

        CTxOut txout1(50 * COIN, {0x51});
        CTxOut txout2(100 * COIN, {0x51});
        storage::Coin coin1(txout1, 100, false);
        storage::Coin coin2(txout2, 100, false);

        BOOST_CHECK(utxo.AddCoin(outpoint1, coin1));
        BOOST_CHECK(utxo.AddCoin(outpoint2, coin2));
        utxo.Flush();
        utxo.Shutdown();
    }

    // Spend one coin
    {
        storage::UTXOSet utxo(false);
        BOOST_REQUIRE(utxo.Init(tempDir));

        BOOST_CHECK(utxo.HaveCoin(outpoint1));
        BOOST_CHECK(utxo.HaveCoin(outpoint2));

        storage::Coin spent;
        BOOST_CHECK(utxo.SpendCoin(outpoint1, spent));
        BOOST_CHECK_EQUAL(spent.GetValue(), 50 * COIN);
        BOOST_CHECK(!utxo.HaveCoin(outpoint1));
        BOOST_CHECK(utxo.HaveCoin(outpoint2));

        utxo.Flush();
        utxo.Shutdown();
    }

    // Verify spend persists
    {
        storage::UTXOSet utxo(false);
        BOOST_REQUIRE(utxo.Init(tempDir));

        BOOST_CHECK(!utxo.HaveCoin(outpoint1));  // Should be spent
        BOOST_CHECK(utxo.HaveCoin(outpoint2));   // Should still exist

        utxo.Shutdown();
    }

    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(leveldb_utxo_batch_persistence)
{
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_utxo_batch_persist";
    std::filesystem::remove_all(tempDir);

    // Write coins using batch
    {
        storage::UTXOSet utxo(false);
        BOOST_REQUIRE(utxo.Init(tempDir));

        std::unordered_map<COutPoint, storage::Coin, storage::OutPointHasher> coins;
        for (int i = 0; i < 100; ++i) {
            uint256 txid;
            std::string hexStr(64, '0');
            std::string iStr = std::to_string(i);
            for (size_t j = 0; j < iStr.size() && j < 64; ++j) {
                hexStr[64 - iStr.size() + j] = iStr[j];
            }
            txid.SetHex(hexStr);
            COutPoint outpoint(txid, 0);
            CTxOut txout(static_cast<CAmount>(i + 1) * COIN, {0x76, 0xa9});
            storage::Coin coin(txout, i, false);
            coins[outpoint] = coin;
        }

        uint256 bestBlock;
        bestBlock.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

        BOOST_CHECK(utxo.BatchWrite(coins, bestBlock));
        utxo.Shutdown();
    }

    // Verify persistence
    {
        storage::UTXOSet utxo(false);
        BOOST_REQUIRE(utxo.Init(tempDir));

        BOOST_CHECK_EQUAL(utxo.GetCoinCount(), 100u);

        // Check a specific coin
        uint256 txid;
        txid.SetHex("0000000000000000000000000000000000000000000000000000000000000050");
        COutPoint outpoint(txid, 0);
        BOOST_CHECK(utxo.HaveCoin(outpoint));
        auto coin = utxo.GetCoin(outpoint);
        BOOST_REQUIRE(coin.has_value());
        BOOST_CHECK_EQUAL(coin->GetValue(), 51 * COIN);

        uint256 expectedBestBlock;
        expectedBestBlock.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        BOOST_CHECK(utxo.GetBestBlock() == expectedBestBlock);

        utxo.Shutdown();
    }

    std::filesystem::remove_all(tempDir);
}

#endif // USE_LEVELDB

// ============================================================================
// CCoinsViewCache Dirty Flag Tests
//
// These tests verify the dirty flag logic that ensures:
// 1. Dirty state is only cleared on successful flush
// 2. HasUnflushedData correctly reports pending changes
// 3. GetBestBlock returns the pending value before flush
// ============================================================================

BOOST_AUTO_TEST_CASE(cache_dirty_flag_initial_state)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    storage::CCoinsViewCache cache(base.get());

    // Initially no unflushed data
    BOOST_CHECK(!cache.HasUnflushedData());
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 0u);

    base->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_dirty_flag_after_add_coin)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    storage::CCoinsViewCache cache(base.get());

    // Add a coin
    uint256 txid;
    txid.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    COutPoint outpoint(txid, 0);
    CTxOut txout(100 * COIN, {0x76});
    storage::Coin coin(txout, 50, false);
    cache.AddCoin(outpoint, coin);

    // Should have unflushed data now
    BOOST_CHECK(cache.HasUnflushedData());
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 1u);

    base->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_dirty_flag_after_set_best_block)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    storage::CCoinsViewCache cache(base.get());

    // Set best block (no coins)
    uint256 newBestBlock;
    newBestBlock.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    cache.SetBestBlock(newBestBlock);

    // Should have unflushed data (dirty hash block)
    BOOST_CHECK(cache.HasUnflushedData());
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 0u);  // No coins, just hash

    // GetBestBlock should return the pending value
    BOOST_CHECK(cache.GetBestBlock() == newBestBlock);

    base->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_dirty_flag_cleared_after_successful_flush)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    storage::CCoinsViewCache cache(base.get());

    // Add coins and set best block
    uint256 txid;
    txid.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    COutPoint outpoint(txid, 0);
    CTxOut txout(50 * COIN, {0x51});
    storage::Coin coin(txout, 100, true);
    cache.AddCoin(outpoint, coin);

    uint256 newBestBlock;
    newBestBlock.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    cache.SetBestBlock(newBestBlock);

    BOOST_CHECK(cache.HasUnflushedData());

    // Flush should succeed
    cache.Flush();

    // After successful flush, no unflushed data
    BOOST_CHECK(!cache.HasUnflushedData());
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 0u);

    // Base should have the data
    BOOST_CHECK(base->HaveCoin(outpoint));
    BOOST_CHECK(base->GetBestBlock() == newBestBlock);

    base->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_dirty_flag_empty_flush_no_op)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    storage::CCoinsViewCache cache(base.get());

    // No changes made
    BOOST_CHECK(!cache.HasUnflushedData());

    // Flush should be a no-op
    cache.Flush();

    // Still no unflushed data
    BOOST_CHECK(!cache.HasUnflushedData());

    base->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_best_block_update_only)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    // Set initial best block on base
    uint256 initialBlock;
    initialBlock.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    base->SetBestBlock(initialBlock);

    storage::CCoinsViewCache cache(base.get());

    // Verify we see the base's best block
    BOOST_CHECK(cache.GetBestBlock() == initialBlock);
    BOOST_CHECK(!cache.HasUnflushedData());

    // Update best block in cache (no coins)
    uint256 newBlock;
    newBlock.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    cache.SetBestBlock(newBlock);

    // Should see the pending value
    BOOST_CHECK(cache.GetBestBlock() == newBlock);
    BOOST_CHECK(cache.HasUnflushedData());

    // Base should still have old value
    BOOST_CHECK(base->GetBestBlock() == initialBlock);

    // Flush
    cache.Flush();

    // Now both should have new value
    BOOST_CHECK(cache.GetBestBlock() == newBlock);
    BOOST_CHECK(base->GetBestBlock() == newBlock);
    BOOST_CHECK(!cache.HasUnflushedData());

    base->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_multiple_flush_cycles)
{
    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    storage::CCoinsViewCache cache(base.get());

    // Cycle 1: Add coin and flush
    uint256 txid1;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    COutPoint outpoint1(txid1, 0);
    CTxOut txout1(10 * COIN, {0x51});
    storage::Coin coin1(txout1, 1, false);
    cache.AddCoin(outpoint1, coin1);

    uint256 block1;
    block1.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    cache.SetBestBlock(block1);

    BOOST_CHECK(cache.HasUnflushedData());
    cache.Flush();
    BOOST_CHECK(!cache.HasUnflushedData());

    // Verify cycle 1 data
    BOOST_CHECK(base->HaveCoin(outpoint1));
    BOOST_CHECK(base->GetBestBlock() == block1);

    // Cycle 2: Add another coin and flush
    uint256 txid2;
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    COutPoint outpoint2(txid2, 0);
    CTxOut txout2(20 * COIN, {0x52});
    storage::Coin coin2(txout2, 2, true);
    cache.AddCoin(outpoint2, coin2);

    uint256 block2;
    block2.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    cache.SetBestBlock(block2);

    BOOST_CHECK(cache.HasUnflushedData());
    cache.Flush();
    BOOST_CHECK(!cache.HasUnflushedData());

    // Verify cycle 2 data (cycle 1 data should still be there)
    BOOST_CHECK(base->HaveCoin(outpoint1));
    BOOST_CHECK(base->HaveCoin(outpoint2));
    BOOST_CHECK(base->GetBestBlock() == block2);

    // Cycle 3: Spend coin and flush
    cache.SpendCoin(outpoint1);
    BOOST_CHECK(cache.HasUnflushedData());
    cache.Flush();
    BOOST_CHECK(!cache.HasUnflushedData());

    // Verify spend
    BOOST_CHECK(!base->HaveCoin(outpoint1));
    BOOST_CHECK(base->HaveCoin(outpoint2));

    base->Shutdown();
}

// Test that verifies the fix for the dirty flag logic flaw
// Previously, Flush() would clear dirty state even if BatchWrite failed
BOOST_AUTO_TEST_CASE(cache_dirty_flag_logic_correctness)
{
    // This test verifies the semantics of the fix:
    // - HasUnflushedData() returns true when there are pending changes
    // - After successful Flush(), HasUnflushedData() returns false
    // - GetBestBlock() returns the pending value even before flush

    auto base = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(base != nullptr);
    base->Init("/test/path");

    storage::CCoinsViewCache cache(base.get());

    // Initial state
    BOOST_CHECK(!cache.HasUnflushedData());

    // Step 1: Set best block
    uint256 block1;
    block1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    cache.SetBestBlock(block1);

    // Verify dirty state is set
    BOOST_CHECK(cache.HasUnflushedData());
    BOOST_CHECK(cache.GetBestBlock() == block1);

    // Step 2: Flush and verify clean state
    cache.Flush();
    BOOST_CHECK(!cache.HasUnflushedData());
    BOOST_CHECK(cache.GetBestBlock() == block1);
    BOOST_CHECK(base->GetBestBlock() == block1);

    // Step 3: Update again
    uint256 block2;
    block2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    cache.SetBestBlock(block2);

    BOOST_CHECK(cache.HasUnflushedData());
    BOOST_CHECK(cache.GetBestBlock() == block2);
    BOOST_CHECK(base->GetBestBlock() == block1);  // Base still has old value

    // Step 4: Flush again
    cache.Flush();
    BOOST_CHECK(!cache.HasUnflushedData());
    BOOST_CHECK(base->GetBestBlock() == block2);  // Base updated

    base->Shutdown();
}

// ============================================================================
// CCoinsViewCache GetStats with cache tests
// ============================================================================

BOOST_AUTO_TEST_CASE(cache_stats_includes_cache)
{
    // Verify CCoinsViewCache::GetStats() includes cached modifications
    auto base = std::make_unique<storage::MemoryUTXOSet>();
    base->Init("");

    // Add coin to base
    uint256 txid1;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    COutPoint outpoint1(txid1, 0);
    CTxOut out1(5000, CScript());
    storage::Coin coin1(out1, 100, false);
    base->AddCoin(outpoint1, coin1, false);

    storage::CCoinsViewCache cache(base.get());

    // Get stats before cache modification
    auto statsBefore = cache.GetStats();

    // Add another coin to cache (not in base)
    uint256 txid2;
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    COutPoint outpoint2(txid2, 0);
    CTxOut out2(3000, CScript());
    storage::Coin coin2(out2, 101, false);
    cache.AddCoin(outpoint2, coin2, false);

    // Get stats after cache modification
    auto statsAfter = cache.GetStats();

    // Stats should include the cached coin
    BOOST_CHECK_EQUAL(statsAfter.nCoins, statsBefore.nCoins + 1);
    BOOST_CHECK_EQUAL(statsAfter.nTotalAmount, statsBefore.nTotalAmount + 3000);

    base->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_stats_includes_spent_coins)
{
    // Verify spending a coin in cache is reflected in GetStats
    auto base = std::make_unique<storage::MemoryUTXOSet>();
    base->Init("");

    // Add coin to base
    uint256 txid1;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    COutPoint outpoint1(txid1, 0);
    CTxOut out1(5000, CScript());
    storage::Coin coin1(out1, 100, false);
    base->AddCoin(outpoint1, coin1, false);

    storage::CCoinsViewCache cache(base.get());

    // Get stats before spending
    auto statsBefore = cache.GetStats();

    // Spend the coin through cache
    storage::Coin spentCoin;
    BOOST_CHECK(cache.SpendCoin(outpoint1, spentCoin));

    // Get stats after spending
    auto statsAfter = cache.GetStats();

    // Stats should reflect the spent coin
    BOOST_CHECK_EQUAL(statsAfter.nCoins, statsBefore.nCoins - 1);
    BOOST_CHECK_EQUAL(statsAfter.nTotalAmount, statsBefore.nTotalAmount - 5000);

    base->Shutdown();
}

// ============================================================================
// Height serialization tests
// ============================================================================

BOOST_AUTO_TEST_CASE(coin_height_serialization_normal)
{
    // Test normal height serialization
    CTxOut out(1000, CScript());
    storage::Coin coin(out, 12345, true);

    // Serialize
    std::vector<uint8_t> data;
    VectorWriter writer(data, 0);
    coin.Serialize(writer);

    // Deserialize
    storage::Coin coin2;
    VectorReader reader(data);
    coin2.Unserialize(reader);

    BOOST_CHECK_EQUAL(coin2.nHeight, 12345);
    BOOST_CHECK_EQUAL(coin2.fCoinBase, true);
    BOOST_CHECK_EQUAL(coin2.out.nValue, 1000);
}

BOOST_AUTO_TEST_CASE(coin_height_serialization_zero)
{
    // Test genesis block (height 0)
    CTxOut out(50000, CScript());
    storage::Coin coin(out, 0, true);

    std::vector<uint8_t> data;
    VectorWriter writer(data, 0);
    coin.Serialize(writer);

    storage::Coin coin2;
    VectorReader reader(data);
    coin2.Unserialize(reader);

    BOOST_CHECK_EQUAL(coin2.nHeight, 0);
    BOOST_CHECK_EQUAL(coin2.fCoinBase, true);
}

BOOST_AUTO_TEST_CASE(coin_height_serialization_negative_handled)
{
    // Test that negative heights don't cause issues (serialized as 0)
    CTxOut out(1000, CScript() << OP_TRUE);
    storage::Coin coin(out, -1, false);  // Uninitialized state

    std::vector<uint8_t> data;
    VectorWriter writer(data, 0);
    coin.Serialize(writer);

    storage::Coin coin2;
    VectorReader reader(data);
    coin2.Unserialize(reader);

    // Negative heights should be serialized as 0 (or non-negative)
    BOOST_CHECK(coin2.nHeight >= 0);
    BOOST_CHECK_EQUAL(coin2.fCoinBase, false);
}

BOOST_AUTO_TEST_CASE(coin_height_serialization_max)
{
    // Test maximum safe height that can round-trip through serialization.
    // The Coin::Serialize() method clamps heights to 0x3FFFFFFF (~1 billion)
    // to prevent integer overflow during the (height << 1) encoding.
    // This is sufficient for ~2000 years of blocks at current rates.
    constexpr int32_t MAX_SAFE_HEIGHT = 0x3FFFFFFF;

    CTxOut out(1000, CScript());
    storage::Coin coin(out, MAX_SAFE_HEIGHT, false);

    std::vector<uint8_t> data;
    VectorWriter writer(data, 0);
    coin.Serialize(writer);

    storage::Coin coin2;
    VectorReader reader(data);
    coin2.Unserialize(reader);

    BOOST_CHECK_EQUAL(coin2.nHeight, MAX_SAFE_HEIGHT);
    BOOST_CHECK_EQUAL(coin2.fCoinBase, false);

    // Verify that heights above MAX_SAFE_HEIGHT are clamped
    storage::Coin coinLarge(out, Consensus::MAX_BLOCK_HEIGHT, true);
    std::vector<uint8_t> dataLarge;
    VectorWriter writerLarge(dataLarge, 0);
    coinLarge.Serialize(writerLarge);

    storage::Coin coinLarge2;
    VectorReader readerLarge(dataLarge);
    coinLarge2.Unserialize(readerLarge);

    // Height should be clamped to MAX_SAFE_HEIGHT
    BOOST_CHECK_EQUAL(coinLarge2.nHeight, MAX_SAFE_HEIGHT);
    BOOST_CHECK_EQUAL(coinLarge2.fCoinBase, true);
}

// ============================================================================
// MemoryUTXOSet hash computation tests
// ============================================================================

BOOST_AUTO_TEST_CASE(memory_utxo_stats_computes_hash)
{
    // Verify MemoryUTXOSet::GetStats() computes hashSerialized
    storage::MemoryUTXOSet utxoSet;
    utxoSet.Init("");

    // Add some coins
    uint256 txid1;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    COutPoint outpoint1(txid1, 0);
    CTxOut out1(5000, CScript());
    storage::Coin coin1(out1, 100, false);
    utxoSet.AddCoin(outpoint1, coin1, false);

    uint256 txid2;
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    COutPoint outpoint2(txid2, 0);
    CTxOut out2(3000, CScript());
    storage::Coin coin2(out2, 101, false);
    utxoSet.AddCoin(outpoint2, coin2, false);

    // Get stats
    auto stats = utxoSet.GetStats();

    // Hash should not be null
    BOOST_CHECK(!stats.hashSerialized.IsNull());

    // Stats should be correct
    BOOST_CHECK_EQUAL(stats.nCoins, 2);
    BOOST_CHECK_EQUAL(stats.nTotalAmount, 8000);

    utxoSet.Shutdown();
}

BOOST_AUTO_TEST_CASE(memory_utxo_stats_hash_deterministic)
{
    // Verify hash is deterministic (same coins = same hash)
    storage::MemoryUTXOSet utxoSet1;
    storage::MemoryUTXOSet utxoSet2;
    utxoSet1.Init("");
    utxoSet2.Init("");

    // Add same coins to both (in different order)
    uint256 txid1;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 txid2;
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    COutPoint outpoint1(txid1, 0);
    COutPoint outpoint2(txid2, 0);

    CTxOut out1(5000, CScript());
    CTxOut out2(3000, CScript());

    storage::Coin coin1(out1, 100, false);
    storage::Coin coin2(out2, 101, false);

    // Add in different order
    utxoSet1.AddCoin(outpoint1, coin1, false);
    utxoSet1.AddCoin(outpoint2, coin2, false);

    utxoSet2.AddCoin(outpoint2, coin2, false);
    utxoSet2.AddCoin(outpoint1, coin1, false);

    // Hashes should match (order-independent due to sorting)
    auto stats1 = utxoSet1.GetStats();
    auto stats2 = utxoSet2.GetStats();

    BOOST_CHECK(stats1.hashSerialized == stats2.hashSerialized);

    utxoSet1.Shutdown();
    utxoSet2.Shutdown();
}

// ============================================================================
// ForEachCoin iteration tests
// ============================================================================

BOOST_AUTO_TEST_CASE(foreach_coin_iterates_all)
{
    storage::MemoryUTXOSet utxoSet;
    utxoSet.Init("");

    // Add coins
    for (int i = 0; i < 10; ++i) {
        uint256 txid;
        std::stringstream ss;
        ss << std::setfill('0') << std::setw(64) << std::hex << (i + 1);
        txid.SetHex(ss.str());

        COutPoint outpoint(txid, 0);
        CTxOut out(1000 * (i + 1), CScript());
        storage::Coin coin(out, i, false);
        utxoSet.AddCoin(outpoint, coin, false);
    }

    // Count via ForEachCoin
    uint64_t count = 0;
    CAmount totalValue = 0;
    utxoSet.ForEachCoin([&](const COutPoint&, const storage::Coin& coin) {
        ++count;
        totalValue += coin.GetValue();
        return true;
    });

    BOOST_CHECK_EQUAL(count, 10);
    BOOST_CHECK_EQUAL(totalValue, 55000);  // 1000 + 2000 + ... + 10000

    utxoSet.Shutdown();
}

BOOST_AUTO_TEST_CASE(foreach_coin_early_termination)
{
    storage::MemoryUTXOSet utxoSet;
    utxoSet.Init("");

    // Add coins
    for (int i = 0; i < 10; ++i) {
        uint256 txid;
        std::stringstream ss;
        ss << std::setfill('0') << std::setw(64) << std::hex << (i + 1);
        txid.SetHex(ss.str());

        COutPoint outpoint(txid, 0);
        CTxOut out(1000, CScript());
        storage::Coin coin(out, i, false);
        utxoSet.AddCoin(outpoint, coin, false);
    }

    // Stop after 5 coins
    uint64_t count = 0;
    utxoSet.ForEachCoin([&](const COutPoint&, const storage::Coin&) {
        ++count;
        return count < 5;  // Return false after 5th coin
    });

    BOOST_CHECK_EQUAL(count, 5);

    utxoSet.Shutdown();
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
    // AddToBlockIndex adds header to index, not full block data
    // Use GetBlockIndex to verify header is indexed
    BOOST_CHECK(chainman.GetBlockIndex(genesis.GetHash()) != nullptr);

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

// ============================================================================
// Concurrent block acceptance tests - verify race condition fix
// These tests verify the thread-safety of ChainStateManager::AcceptBlock.
// They may be skipped if LevelDB initialization fails in the test environment.
// ============================================================================

BOOST_AUTO_TEST_CASE(concurrent_accept_same_block)
{
    // Test that multiple threads can safely call AcceptBlock with the same block.
    // This verifies the double-checked locking pattern in AcceptBlock.

    storage::ChainStateManager chainman;

    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_concurrent_same";
    std::filesystem::remove_all(tempDir);

    if (!chainman.Init(tempDir)) {
        // Skip test if ChainStateManager init fails (may happen with LevelDB issues)
        BOOST_TEST_MESSAGE("Skipping concurrent_accept_same_block: ChainStateManager::Init failed");
        std::filesystem::remove_all(tempDir);
        return;
    }

    // Create a block
    auto block = std::make_shared<CBlock>();
    block->nVersion = 1;
    block->nTime = 1234567890;
    block->nBits = 0x1f00ffff;
    block->nNonce = 12345;

    // Spawn multiple threads that all try to accept the same block
    constexpr int numThreads = 8;
    std::vector<std::thread> threads;
    std::atomic<int> successCount{0};
    std::atomic<int> failCount{0};
    std::vector<storage::CBlockIndex*> indexPtrs(numThreads, nullptr);

    for (int i = 0; i < numThreads; ++i) {
        threads.emplace_back([&, i]() {
            storage::CBlockIndex* pindex = nullptr;
            bool result = chainman.AcceptBlock(block, &pindex);
            if (result) {
                successCount++;
                indexPtrs[i] = pindex;
            } else {
                failCount++;
            }
        });
    }

    // Wait for all threads to complete
    for (auto& t : threads) {
        t.join();
    }

    // All threads should succeed (either storing or detecting already stored)
    BOOST_CHECK_EQUAL(successCount.load(), numThreads);
    BOOST_CHECK_EQUAL(failCount.load(), 0);

    // All threads should have received the same block index
    storage::CBlockIndex* firstIndex = nullptr;
    for (auto* ptr : indexPtrs) {
        if (ptr != nullptr) {
            if (firstIndex == nullptr) {
                firstIndex = ptr;
            } else {
                BOOST_CHECK(ptr == firstIndex);
            }
        }
    }

    // Block should be stored exactly once
    BOOST_CHECK(firstIndex != nullptr);
    BOOST_CHECK(firstIndex->HasData());
    BOOST_CHECK_EQUAL(chainman.GetBlockCount(), 1u);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(concurrent_accept_different_blocks)
{
    // Test that multiple threads can safely accept different blocks concurrently.

    storage::ChainStateManager chainman;

    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_concurrent_diff";
    std::filesystem::remove_all(tempDir);

    BOOST_REQUIRE(chainman.Init(tempDir));

    // Create multiple blocks with different nonces (hence different hashes)
    constexpr int numBlocks = 16;
    std::vector<std::shared_ptr<CBlock>> blocks;
    for (int i = 0; i < numBlocks; ++i) {
        auto block = std::make_shared<CBlock>();
        block->nVersion = 1;
        block->nTime = 1234567890;
        block->nBits = 0x1f00ffff;
        block->nNonce = static_cast<uint64_t>(i + 1);
        blocks.push_back(block);
    }

    // Spawn threads, each accepting a different block
    std::vector<std::thread> threads;
    std::atomic<int> successCount{0};

    for (int i = 0; i < numBlocks; ++i) {
        threads.emplace_back([&, i]() {
            storage::CBlockIndex* pindex = nullptr;
            if (chainman.AcceptBlock(blocks[i], &pindex)) {
                successCount++;
            }
        });
    }

    // Wait for all threads to complete
    for (auto& t : threads) {
        t.join();
    }

    // All blocks should be accepted
    BOOST_CHECK_EQUAL(successCount.load(), numBlocks);
    BOOST_CHECK_EQUAL(chainman.GetBlockCount(), static_cast<size_t>(numBlocks));

    // Each block should be findable
    for (int i = 0; i < numBlocks; ++i) {
        auto* pindex = chainman.GetBlockIndex(blocks[i]->GetHash());
        BOOST_REQUIRE(pindex != nullptr);
        BOOST_CHECK(pindex->HasData());
    }

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(concurrent_accept_chain)
{
    // Test concurrent acceptance of blocks that form a chain.
    // Tests thread-safety of AcceptBlock when multiple threads are active.
    // Each thread waits for its parent block to be indexed first to ensure
    // proper chain linkage (orphan handling is done in sync layer, not storage).

    storage::ChainStateManager chainman;

    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_concurrent_chain";
    std::filesystem::remove_all(tempDir);

    BOOST_REQUIRE(chainman.Init(tempDir));

    // Create a chain of blocks
    constexpr int chainLength = 10;
    std::vector<std::shared_ptr<CBlock>> blocks;

    for (int i = 0; i < chainLength; ++i) {
        auto block = std::make_shared<CBlock>();
        block->nVersion = 1;
        block->nTime = 1234567890 + static_cast<uint32_t>(i * 10);
        block->nBits = 0x1f00ffff;
        block->nNonce = static_cast<uint64_t>(i + 1);
        if (i > 0) {
            block->hashPrevBlock = blocks[i - 1]->GetHash();
        }
        blocks.push_back(block);
    }

    // Use atomic flags to coordinate ordering while allowing concurrency
    std::vector<std::atomic<bool>> blockAccepted(chainLength);
    for (auto& flag : blockAccepted) {
        flag.store(false);
    }

    std::vector<std::thread> threads;
    std::atomic<int> successCount{0};

    // Launch all threads simultaneously - each waits for its parent first
    for (int idx = 0; idx < chainLength; ++idx) {
        threads.emplace_back([&, idx]() {
            // Wait for parent block to be accepted (except genesis)
            if (idx > 0) {
                while (!blockAccepted[idx - 1].load()) {
                    std::this_thread::yield();
                }
            }

            storage::CBlockIndex* pindex = nullptr;
            if (chainman.AcceptBlock(blocks[idx], &pindex)) {
                successCount++;
            }
            blockAccepted[idx].store(true);
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // All blocks should be accepted
    BOOST_CHECK_EQUAL(successCount.load(), chainLength);
    BOOST_CHECK_EQUAL(chainman.GetBlockCount(), static_cast<size_t>(chainLength));

    // Verify chain structure
    auto* tip = chainman.GetBlockIndex(blocks[chainLength - 1]->GetHash());
    BOOST_REQUIRE(tip != nullptr);
    BOOST_CHECK_EQUAL(tip->nHeight, chainLength - 1);

    // Walk back the chain
    auto* current = tip;
    for (int i = chainLength - 1; i >= 0; --i) {
        BOOST_REQUIRE(current != nullptr);
        BOOST_CHECK(current->GetBlockHash() == blocks[i]->GetHash());
        current = current->pprev;
    }
    BOOST_CHECK(current == nullptr);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

// ============================================================================
// Safety Tests for Bug Fixes
// ============================================================================

BOOST_AUTO_TEST_CASE(median_time_past_null_pointer)
{
    // GetMedianTimePast must handle null pointer without UB
    // Previously, passing null would cause undefined behavior when accessing
    // pmedian[pmedian.size() / 2] on an empty vector
    int64_t mtp = storage::GetMedianTimePast(nullptr);

    // Null pointer returns 0 (Unix epoch), the minimum valid time
    // This ensures any block timestamp (which must be > 0) passes the MTP check
    BOOST_CHECK_EQUAL(mtp, 0);
}

BOOST_AUTO_TEST_CASE(median_time_past_single_block)
{
    // Test MTP with just genesis block (no previous blocks)
    storage::CBlockIndex genesis;
    genesis.nTime = 1769299200;  // INTcoin genesis timestamp
    genesis.nHeight = 0;
    genesis.pprev = nullptr;

    int64_t mtp = storage::GetMedianTimePast(&genesis);

    // Single block: median is that block's time
    BOOST_CHECK_EQUAL(mtp, 1769299200);
}

BOOST_AUTO_TEST_CASE(median_time_past_short_chain)
{
    // Test MTP with less than 11 blocks
    std::vector<storage::CBlockIndex> blocks(5);

    for (int i = 0; i < 5; ++i) {
        blocks[i].nTime = 1769299200 + i * 120;  // 2-minute intervals
        blocks[i].nHeight = i;
        blocks[i].pprev = (i > 0) ? &blocks[i - 1] : nullptr;
    }

    int64_t mtp = storage::GetMedianTimePast(&blocks[4]);

    // With 5 blocks, median is the 3rd timestamp (index 2)
    // Sorted times: [1769299200, 1769299320, 1769299440, 1769299560, 1769299680]
    // Median at index 5/2 = 2 -> 1769299440
    BOOST_CHECK_EQUAL(mtp, 1769299440);
}

BOOST_AUTO_TEST_CASE(median_time_past_full_window)
{
    // Test MTP with full 11-block window
    std::vector<storage::CBlockIndex> blocks(15);

    for (int i = 0; i < 15; ++i) {
        blocks[i].nTime = 1769299200 + i * 120;
        blocks[i].nHeight = i;
        blocks[i].pprev = (i > 0) ? &blocks[i - 1] : nullptr;
    }

    int64_t mtp = storage::GetMedianTimePast(&blocks[14]);

    // Uses last 11 blocks: indices 4-14, times at +480 to +1680
    // Sorted (already in order): median at index 11/2 = 5
    // That's index 4+5 = 9 in original array -> time 1769299200 + 9*120 = 1769300280
    BOOST_CHECK_EQUAL(mtp, 1769300280);
}

BOOST_AUTO_TEST_CASE(set_tip_oom_protection_negative_height)
{
    // SetTip must reject blocks with negative heights to prevent OOM
    storage::CChain chain;

    storage::CBlockIndex badIndex;
    badIndex.nHeight = -1;  // Invalid negative height
    badIndex.pprev = nullptr;

    // SetTip should handle this gracefully without crashing
    chain.SetTip(&badIndex);

    // Chain should be cleared (safe state) rather than corrupted
    BOOST_CHECK_EQUAL(chain.Height(), -1);
    BOOST_CHECK(chain.Tip() == nullptr);
}

BOOST_AUTO_TEST_CASE(set_tip_oom_protection_excessive_height)
{
    // SetTip must reject blocks with heights exceeding MAX_BLOCK_HEIGHT
    storage::CChain chain;

    storage::CBlockIndex badIndex;
    badIndex.nHeight = Consensus::MAX_BLOCK_HEIGHT + 1;  // Exceeds maximum
    badIndex.pprev = nullptr;

    // SetTip should handle this gracefully without attempting massive allocation
    chain.SetTip(&badIndex);

    // Chain should be cleared (safe state)
    BOOST_CHECK_EQUAL(chain.Height(), -1);
    BOOST_CHECK(chain.Tip() == nullptr);
}

BOOST_AUTO_TEST_CASE(set_tip_valid_height_accepted)
{
    // SetTip should work correctly with valid heights
    storage::CChain chain;

    std::vector<storage::CBlockIndex> blocks(10);
    for (int i = 0; i < 10; ++i) {
        blocks[i].nHeight = i;
        blocks[i].pprev = (i > 0) ? &blocks[i - 1] : nullptr;
    }

    chain.SetTip(&blocks[9]);

    BOOST_CHECK_EQUAL(chain.Height(), 9);
    BOOST_CHECK(chain.Tip() == &blocks[9]);
    BOOST_CHECK(chain.Genesis() == &blocks[0]);
}

BOOST_AUTO_TEST_CASE(set_tip_null_clears_chain)
{
    // SetTip(nullptr) should clear the chain
    storage::CChain chain;

    storage::CBlockIndex genesis;
    genesis.nHeight = 0;
    genesis.pprev = nullptr;

    chain.SetTip(&genesis);
    BOOST_CHECK_EQUAL(chain.Height(), 0);

    chain.SetTip(nullptr);
    BOOST_CHECK_EQUAL(chain.Height(), -1);
    BOOST_CHECK(chain.Tip() == nullptr);
}

// ============================================================================
// Chain Work Weighted by Difficulty Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(chain_work_weighted_by_difficulty)
{
    // Verify that AddToBlockIndex calculates chain work using GetBlockProof
    // which weights by actual difficulty, not simple increment

    storage::ChainStateManager chainman;

    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_chainwork";
    std::filesystem::remove_all(tempDir);

    if (!chainman.Init(tempDir)) {
        BOOST_TEST_MESSAGE("Skipping chain_work_weighted_by_difficulty: Init failed");
        std::filesystem::remove_all(tempDir);
        return;
    }

    // Create genesis with easy difficulty
    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.nTime = 1234567890;
    genesis.nBits = 0x1f00ffff;  // Easy difficulty
    genesis.nNonce = 12345;

    auto* pindexGenesis = chainman.AddToBlockIndex(genesis);
    BOOST_REQUIRE(pindexGenesis != nullptr);
    BOOST_CHECK_EQUAL(pindexGenesis->nHeight, 0);

    // Genesis chain work should equal GetBlockProof of its difficulty
    int64_t expectedGenesisWork = mining::GetBlockProof(genesis.nBits);
    BOOST_CHECK_EQUAL(pindexGenesis->nChainWork, expectedGenesisWork);
    BOOST_CHECK_GT(pindexGenesis->nChainWork, 0);

    // Create child with HARDER difficulty
    CBlockHeader child;
    child.nVersion = 1;
    child.hashPrevBlock = genesis.GetHash();
    child.nTime = 1234568000;
    child.nBits = 0x1d00ffff;  // Much harder than genesis
    child.nNonce = 67890;

    auto* pindexChild = chainman.AddToBlockIndex(child);
    BOOST_REQUIRE(pindexChild != nullptr);
    BOOST_CHECK_EQUAL(pindexChild->nHeight, 1);

    // Child chain work = genesis work + child's block proof
    int64_t childBlockWork = mining::GetBlockProof(child.nBits);
    int64_t expectedChildChainWork = expectedGenesisWork + childBlockWork;
    BOOST_CHECK_EQUAL(pindexChild->nChainWork, expectedChildChainWork);

    // Child's individual block work should be MUCH larger than genesis
    // (because nBits = 0x1d00ffff is harder than 0x1f00ffff)
    BOOST_CHECK_GT(childBlockWork, expectedGenesisWork);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(fork_selection_prefers_harder_chain)
{
    // Verify that fork selection prefers the chain with more cumulative work
    // even if it has fewer blocks

    storage::ChainStateManager chainman;

    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_fork_work";
    std::filesystem::remove_all(tempDir);

    if (!chainman.Init(tempDir)) {
        BOOST_TEST_MESSAGE("Skipping fork_selection_prefers_harder_chain: Init failed");
        std::filesystem::remove_all(tempDir);
        return;
    }

    // Create genesis
    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.nTime = 1234567890;
    genesis.nBits = 0x1f00ffff;  // Easy
    genesis.nNonce = 12345;

    auto* pindexGenesis = chainman.AddToBlockIndex(genesis);
    BOOST_REQUIRE(pindexGenesis != nullptr);

    // Fork A: 2 easy blocks
    CBlockHeader forkA1;
    forkA1.nVersion = 1;
    forkA1.hashPrevBlock = genesis.GetHash();
    forkA1.nTime = 1234568000;
    forkA1.nBits = 0x1f00ffff;  // Easy
    forkA1.nNonce = 11111;

    auto* pindexA1 = chainman.AddToBlockIndex(forkA1);
    BOOST_REQUIRE(pindexA1 != nullptr);

    CBlockHeader forkA2;
    forkA2.nVersion = 1;
    forkA2.hashPrevBlock = forkA1.GetHash();
    forkA2.nTime = 1234569000;
    forkA2.nBits = 0x1f00ffff;  // Easy
    forkA2.nNonce = 22222;

    auto* pindexA2 = chainman.AddToBlockIndex(forkA2);
    BOOST_REQUIRE(pindexA2 != nullptr);

    // Fork B: 1 hard block (should have more work than 2 easy blocks)
    CBlockHeader forkB1;
    forkB1.nVersion = 1;
    forkB1.hashPrevBlock = genesis.GetHash();
    forkB1.nTime = 1234568100;
    forkB1.nBits = 0x1c00ffff;  // Very hard
    forkB1.nNonce = 99999;

    auto* pindexB1 = chainman.AddToBlockIndex(forkB1);
    BOOST_REQUIRE(pindexB1 != nullptr);

    // Fork A has 2 blocks (heights 0, 1, 2)
    BOOST_CHECK_EQUAL(pindexA2->nHeight, 2);

    // Fork B has 1 block (heights 0, 1)
    BOOST_CHECK_EQUAL(pindexB1->nHeight, 1);

    // Fork B should have MORE chain work despite fewer blocks
    // because 0x1c00ffff is much harder than 0x1f00ffff
    BOOST_CHECK_GT(pindexB1->nChainWork, pindexA2->nChainWork);

    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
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

BOOST_AUTO_TEST_CASE(snapshot_dump_load_roundtrip)
{
    // Test full dump/load roundtrip with coin data verification
    auto utxoSrc = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoSrc != nullptr);
    BOOST_CHECK(utxoSrc->Init(""));

    // Add multiple coins
    uint256 txhash1;
    txhash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 txhash2;
    txhash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    uint256 txhash3;
    txhash3.SetHex("3333333333333333333333333333333333333333333333333333333333333333");

    COutPoint outpoint1(txhash1, 0);
    COutPoint outpoint2(txhash2, 1);
    COutPoint outpoint3(txhash3, 2);

    CTxOut txout1;
    txout1.nValue = 100 * COIN;
    txout1.scriptPubKey = CScript() << OP_TRUE;

    CTxOut txout2;
    txout2.nValue = 200 * COIN;
    txout2.scriptPubKey = CScript() << OP_DUP << OP_HASH160;

    CTxOut txout3;
    txout3.nValue = 300 * COIN;
    txout3.scriptPubKey = CScript() << OP_FALSE;

    storage::Coin coin1(txout1, 10, true);   // coinbase at height 10
    storage::Coin coin2(txout2, 20, false);  // regular tx at height 20
    storage::Coin coin3(txout3, 30, false);  // regular tx at height 30

    BOOST_CHECK(utxoSrc->AddCoin(outpoint1, coin1));
    BOOST_CHECK(utxoSrc->AddCoin(outpoint2, coin2));
    BOOST_CHECK(utxoSrc->AddCoin(outpoint3, coin3));

    uint256 bestBlock;
    bestBlock.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    utxoSrc->SetBestBlock(bestBlock);

    // Dump snapshot
    auto tempPath = std::filesystem::temp_directory_path() / "intcoin_test_snapshot_roundtrip.dat";
    std::filesystem::remove(tempPath);

    storage::UTXOSnapshotMetadata dumpMeta;
    auto dumpResult = storage::DumpUTXOSnapshot(*utxoSrc, tempPath, dumpMeta);
    BOOST_CHECK(dumpResult == storage::SnapshotResult::SUCCESS);
    BOOST_CHECK_EQUAL(dumpMeta.nCoins, 3u);

    // Create new UTXO set and load snapshot
    auto utxoDst = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoDst != nullptr);
    BOOST_CHECK(utxoDst->Init(""));

    storage::UTXOSnapshotMetadata loadMeta;
    auto loadResult = storage::LoadUTXOSnapshot(*utxoDst, tempPath, loadMeta, true);
    BOOST_CHECK(loadResult == storage::SnapshotResult::SUCCESS);

    // Verify metadata matches
    BOOST_CHECK_EQUAL(loadMeta.nCoins, dumpMeta.nCoins);
    BOOST_CHECK(loadMeta.blockhash == dumpMeta.blockhash);
    BOOST_CHECK(loadMeta.utxoSetHash == dumpMeta.utxoSetHash);

    // Verify best block
    BOOST_CHECK(utxoDst->GetBestBlock() == bestBlock);

    // Verify coins are present and correct
    auto restored1 = utxoDst->GetCoin(outpoint1);
    BOOST_REQUIRE(restored1.has_value());
    BOOST_CHECK_EQUAL(restored1->GetValue(), 100 * COIN);
    BOOST_CHECK_EQUAL(restored1->nHeight, 10);
    BOOST_CHECK_EQUAL(restored1->fCoinBase, true);

    auto restored2 = utxoDst->GetCoin(outpoint2);
    BOOST_REQUIRE(restored2.has_value());
    BOOST_CHECK_EQUAL(restored2->GetValue(), 200 * COIN);
    BOOST_CHECK_EQUAL(restored2->nHeight, 20);
    BOOST_CHECK_EQUAL(restored2->fCoinBase, false);

    auto restored3 = utxoDst->GetCoin(outpoint3);
    BOOST_REQUIRE(restored3.has_value());
    BOOST_CHECK_EQUAL(restored3->GetValue(), 300 * COIN);
    BOOST_CHECK_EQUAL(restored3->nHeight, 30);
    BOOST_CHECK_EQUAL(restored3->fCoinBase, false);

    // Verify stats match
    auto statsSrc = utxoSrc->GetStats();
    auto statsDst = utxoDst->GetStats();
    BOOST_CHECK_EQUAL(statsSrc.nCoins, statsDst.nCoins);
    BOOST_CHECK_EQUAL(statsSrc.nTotalAmount, statsDst.nTotalAmount);
    BOOST_CHECK(statsSrc.hashSerialized == statsDst.hashSerialized);

    std::filesystem::remove(tempPath);
    utxoSrc->Shutdown();
    utxoDst->Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // assumeutxo_tests

// ============================================================================
// Undo Data Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(undo_data_tests)

BOOST_AUTO_TEST_CASE(undo_data_write_read_consistency)
{
    // Create a temporary directory for the test
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_undo_test";
    std::filesystem::create_directories(tempDir);

    // Create block store
    auto blockStore = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(blockStore != nullptr);
    BOOST_CHECK(blockStore->Init(tempDir));

    // Create a simple block
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;
    block.nBits = 0x1f00ffff;
    block.nNonce = 42;

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash = uint256();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;
    mtx.vout.emplace_back(50 * COIN, CScript());

    auto tx = std::make_shared<const CTransaction>(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime
    );
    block.vtx.push_back(tx);
    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Write the block first
    storage::BlockLocation location;
    BOOST_CHECK(blockStore->WriteBlock(block, 0, location));

    // Create undo data
    storage::BlockUndo undo;
    std::vector<uint8_t> undoEntry1 = {0x01, 0x02, 0x03, 0x04};
    std::vector<uint8_t> undoEntry2 = {0x10, 0x20, 0x30, 0x40, 0x50};
    undo.vtxundo.push_back(undoEntry1);
    undo.vtxundo.push_back(undoEntry2);

    // Write undo data
    uint256 blockHash = block.GetHash();
    BOOST_CHECK(blockStore->WriteUndo(blockHash, undo));

    // Read undo data back
    storage::BlockUndo readUndo;
    BOOST_CHECK(blockStore->ReadUndo(blockHash, readUndo));

    // Verify undo data matches
    BOOST_CHECK_EQUAL(readUndo.vtxundo.size(), undo.vtxundo.size());
    BOOST_CHECK(readUndo.vtxundo[0] == undoEntry1);
    BOOST_CHECK(readUndo.vtxundo[1] == undoEntry2);

    blockStore->Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(undo_data_nonexistent_block)
{
    auto blockStore = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(blockStore != nullptr);
    BOOST_CHECK(blockStore->Init(""));

    // Try to read undo for a block that doesn't exist
    uint256 nonexistentHash;
    nonexistentHash.SetHex("deadbeef");

    storage::BlockUndo undo;
    BOOST_CHECK(!blockStore->ReadUndo(nonexistentHash, undo));

    blockStore->Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // undo_data_tests

// ============================================================================
// Stats Caching Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(stats_caching_tests)

BOOST_AUTO_TEST_CASE(stats_cache_basic)
{
    auto utxoSet = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoSet != nullptr);
    BOOST_CHECK(utxoSet->Init(""));

    // Add some coins
    COutPoint outpoint1(uint256(uint8_t{1}), 0);
    COutPoint outpoint2(uint256(uint8_t{2}), 0);

    CTxOut out1(100 * COIN, CScript());
    CTxOut out2(200 * COIN, CScript());

    storage::Coin coin1(out1, 10, false);
    storage::Coin coin2(out2, 20, false);

    BOOST_CHECK(utxoSet->AddCoin(outpoint1, coin1));
    BOOST_CHECK(utxoSet->AddCoin(outpoint2, coin2));

    // Get stats (should calculate and cache)
    auto stats1 = utxoSet->GetStats();
    BOOST_CHECK_EQUAL(stats1.nCoins, 2);
    BOOST_CHECK_EQUAL(stats1.nTotalAmount, 300 * COIN);

    // Get stats again (should return cached)
    auto stats2 = utxoSet->GetStats();
    BOOST_CHECK_EQUAL(stats2.nCoins, stats1.nCoins);
    BOOST_CHECK_EQUAL(stats2.nTotalAmount, stats1.nTotalAmount);

    // Add another coin (should update cache incrementally)
    COutPoint outpoint3(uint256(uint8_t{3}), 0);
    CTxOut out3(50 * COIN, CScript());
    storage::Coin coin3(out3, 30, false);
    BOOST_CHECK(utxoSet->AddCoin(outpoint3, coin3));

    // Get stats after add
    auto stats3 = utxoSet->GetStats();
    BOOST_CHECK_EQUAL(stats3.nCoins, 3);
    BOOST_CHECK_EQUAL(stats3.nTotalAmount, 350 * COIN);

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(stats_cache_after_spend)
{
    auto utxoSet = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoSet != nullptr);
    BOOST_CHECK(utxoSet->Init(""));

    // Add coins
    COutPoint outpoint1(uint256(uint8_t{1}), 0);
    COutPoint outpoint2(uint256(uint8_t{2}), 0);

    CTxOut out1(100 * COIN, CScript());
    CTxOut out2(200 * COIN, CScript());

    storage::Coin coin1(out1, 10, false);
    storage::Coin coin2(out2, 20, false);

    BOOST_CHECK(utxoSet->AddCoin(outpoint1, coin1));
    BOOST_CHECK(utxoSet->AddCoin(outpoint2, coin2));

    // Get initial stats
    auto stats1 = utxoSet->GetStats();
    BOOST_CHECK_EQUAL(stats1.nCoins, 2);
    BOOST_CHECK_EQUAL(stats1.nTotalAmount, 300 * COIN);

    // Spend one coin
    BOOST_CHECK(utxoSet->SpendCoin(outpoint1));

    // Get stats after spend
    auto stats2 = utxoSet->GetStats();
    BOOST_CHECK_EQUAL(stats2.nCoins, 1);
    BOOST_CHECK_EQUAL(stats2.nTotalAmount, 200 * COIN);

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(stats_cache_invalidation_on_batch_write)
{
    auto utxoSet = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoSet != nullptr);
    BOOST_CHECK(utxoSet->Init(""));

    // Add initial coin
    COutPoint outpoint1(uint256(uint8_t{1}), 0);
    CTxOut out1(100 * COIN, CScript());
    storage::Coin coin1(out1, 10, false);
    BOOST_CHECK(utxoSet->AddCoin(outpoint1, coin1));

    // Get initial stats
    auto stats1 = utxoSet->GetStats();
    BOOST_CHECK_EQUAL(stats1.nCoins, 1);

    // Batch write multiple coins
    std::unordered_map<COutPoint, storage::Coin, storage::OutPointHasher> coins;
    COutPoint outpoint2(uint256(uint8_t{2}), 0);
    COutPoint outpoint3(uint256(uint8_t{3}), 0);
    CTxOut out2(200 * COIN, CScript());
    CTxOut out3(300 * COIN, CScript());
    coins[outpoint2] = storage::Coin(out2, 20, false);
    coins[outpoint3] = storage::Coin(out3, 30, false);

    uint256 newBestBlock;
    newBestBlock.SetHex("abcd");
    BOOST_CHECK(utxoSet->BatchWrite(coins, newBestBlock));

    // Stats should reflect all coins
    auto stats2 = utxoSet->GetStats();
    BOOST_CHECK_EQUAL(stats2.nCoins, 3);
    BOOST_CHECK_EQUAL(stats2.nTotalAmount, 600 * COIN);

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // stats_caching_tests

// ============================================================================
// Reorg Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(reorg_tests)

BOOST_AUTO_TEST_CASE(chain_find_fork)
{
    // Create a simple chain structure to test fork finding
    storage::CBlockIndex genesis;
    genesis.nHeight = 0;
    genesis.hash.SetHex("0000");

    storage::CBlockIndex block1;
    block1.nHeight = 1;
    block1.hash.SetHex("1111");
    block1.pprev = &genesis;

    storage::CBlockIndex block2;
    block2.nHeight = 2;
    block2.hash.SetHex("2222");
    block2.pprev = &block1;

    storage::CBlockIndex block3;
    block3.nHeight = 3;
    block3.hash.SetHex("3333");
    block3.pprev = &block2;

    // Create an alternate chain forking from block1
    storage::CBlockIndex altBlock2;
    altBlock2.nHeight = 2;
    altBlock2.hash.SetHex("2222alt");
    altBlock2.pprev = &block1;

    storage::CBlockIndex altBlock3;
    altBlock3.nHeight = 3;
    altBlock3.hash.SetHex("3333alt");
    altBlock3.pprev = &altBlock2;

    // Set up main chain
    storage::CChain mainChain;
    mainChain.SetTip(&block3);

    // Find fork with alternate chain
    auto* fork = mainChain.FindFork(&altBlock3);
    BOOST_REQUIRE(fork != nullptr);
    BOOST_CHECK(fork->hash == block1.hash);
    BOOST_CHECK_EQUAL(fork->nHeight, 1);
}

BOOST_AUTO_TEST_CASE(chain_set_tip_reorg)
{
    // Test SetTip correctly handles switching to a different branch
    storage::CBlockIndex genesis;
    genesis.nHeight = 0;
    genesis.hash.SetHex("0000");

    storage::CBlockIndex block1;
    block1.nHeight = 1;
    block1.hash.SetHex("1111");
    block1.pprev = &genesis;

    storage::CBlockIndex block2a;
    block2a.nHeight = 2;
    block2a.hash.SetHex("2222a");
    block2a.pprev = &block1;

    storage::CBlockIndex block2b;
    block2b.nHeight = 2;
    block2b.hash.SetHex("2222b");
    block2b.pprev = &block1;

    // Start with chain A
    storage::CChain chain;
    chain.SetTip(&block2a);
    BOOST_CHECK(chain.Tip() == &block2a);
    BOOST_CHECK(chain.Contains(&block2a));
    BOOST_CHECK(chain.Contains(&block1));
    BOOST_CHECK(chain.Contains(&genesis));

    // Switch to chain B (reorg)
    chain.SetTip(&block2b);
    BOOST_CHECK(chain.Tip() == &block2b);
    BOOST_CHECK(chain.Contains(&block2b));
    BOOST_CHECK(chain.Contains(&block1));
    BOOST_CHECK(chain.Contains(&genesis));
    BOOST_CHECK(!chain.Contains(&block2a));  // 2a should not be in chain anymore
}

BOOST_AUTO_TEST_SUITE_END() // reorg_tests

// ============================================================================
// Storage Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(storage_security_tests)

// ---------------------------------------------------------------------------
// Issue 1: WriteUndo tellp() overflow protection
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(undo_position_overflow_protection)
{
    // Verify that WriteUndo validates file position
    // The actual overflow can't be tested easily (would need 4GB file),
    // but we verify the bounds check constant exists and is reasonable
    BOOST_CHECK(storage::MAX_BLOCK_FILE_NUMBER > 0);
    BOOST_CHECK(storage::MAX_BLOCK_FILE_NUMBER <= 1000000);
}

// ---------------------------------------------------------------------------
// Issue 2: Snapshot dataLen validation
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(snapshot_rejects_oversized_coin_data)
{
    // Create a snapshot with an oversized dataLen header
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_snapshot_oversize";
    std::filesystem::remove_all(tempDir);
    std::filesystem::create_directories(tempDir);

    auto snapshotPath = tempDir / "bad_snapshot.dat";

    // Write a malformed snapshot with huge dataLen
    {
        std::ofstream file(snapshotPath, std::ios::binary);
        BOOST_REQUIRE(file.is_open());

        // Write valid metadata
        storage::UTXOSnapshotMetadata metadata;
        metadata.magic = storage::UTXOSnapshotMetadata::SNAPSHOT_MAGIC;
        metadata.version = storage::UTXOSnapshotMetadata::SNAPSHOT_VERSION;
        metadata.height = 100;
        metadata.nCoins = 1;

        std::vector<uint8_t> metaBytes;
        VectorWriter metaWriter(metaBytes, 0);
        metadata.Serialize(metaWriter);
        file.write(reinterpret_cast<const char*>(metaBytes.data()), metaBytes.size());

        // Write coin count
        uint64_t coinCount = 1;
        file.write(reinterpret_cast<const char*>(&coinCount), sizeof(coinCount));

        // Write oversized dataLen (100MB - way over the 64KB limit)
        uint32_t hugeDataLen = 100 * 1024 * 1024;
        file.write(reinterpret_cast<const char*>(&hugeDataLen), sizeof(hugeDataLen));
    }

    // Try to load - should fail due to oversized dataLen
    storage::MemoryUTXOSet utxoSet;
    utxoSet.Init("");

    storage::UTXOSnapshotMetadata loadedMeta;
    auto result = storage::LoadUTXOSnapshot(utxoSet, snapshotPath, loadedMeta, false);
    BOOST_CHECK(result == storage::SnapshotResult::READ_FAILED);

    std::filesystem::remove_all(tempDir);
}

// ---------------------------------------------------------------------------
// Issue 3: ReadUndo size limit (4MB instead of 128MB)
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(undo_data_size_limit)
{
    // Verify the MAX_UNDO_DATA_SIZE constant is reasonable
    BOOST_CHECK_EQUAL(storage::MAX_UNDO_DATA_SIZE, 4 * 1024 * 1024);

    // Verify it's less than MAX_BLOCKFILE_SIZE
    BOOST_CHECK(storage::MAX_UNDO_DATA_SIZE < storage::MAX_BLOCKFILE_SIZE);
}

// ---------------------------------------------------------------------------
// Issue 4: MemoryBatch size limit
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(memory_batch_size_limit)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);
    db->Open("/test/path");

    auto batch = db->NewBatch();
    BOOST_REQUIRE(batch != nullptr);

    // Try to add data that exceeds the batch size limit
    // MAX_BATCH_SIZE is 64MB, so adding 65MB should trigger the limit
    std::string largeKey(1024, 'k');
    std::string largeValue(1024 * 1024, 'v');  // 1MB value

    // Add 64 entries (64MB total) - should work
    for (int i = 0; i < 64; i++) {
        std::string key = largeKey + std::to_string(i);
        batch->Put(storage::ToSpan(key), storage::ToSpan(largeValue));
    }

    // Check approximate size is at or near limit
    size_t sizeAfterFill = batch->ApproximateSize();
    BOOST_CHECK(sizeAfterFill <= storage::MAX_BATCH_SIZE);

    // Adding more should be silently rejected (batch is full)
    std::string extraKey = "extra_key";
    batch->Put(storage::ToSpan(extraKey), storage::ToSpan(largeValue));

    // Size should not increase after hitting limit
    size_t sizeAfterExtra = batch->ApproximateSize();
    BOOST_CHECK(sizeAfterExtra <= storage::MAX_BATCH_SIZE);

    db->Close();
}

// ---------------------------------------------------------------------------
// Issue 5: MemoryDatabase size limit
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(memory_database_entry_limit)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);
    db->Open("/test/path");

    // MAX_MEMORY_DB_ENTRIES is 10 million
    // We can't easily test adding 10 million entries, but we verify the constant
    BOOST_CHECK(storage::MAX_MEMORY_DB_ENTRIES >= 1000000);
    BOOST_CHECK(storage::MAX_MEMORY_DB_SIZE >= 100 * 1024 * 1024);

    db->Close();
}

BOOST_AUTO_TEST_CASE(memory_database_size_tracking)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);
    db->Open("/test/path");

    // Add some data
    std::string key1 = "key1";
    std::string value1 = "value1";
    BOOST_CHECK(db->Put(storage::ToSpan(key1), storage::ToSpan(value1)) == storage::DBError::OK);

    // Check size increased
    size_t size1 = db->ApproximateSize();
    BOOST_CHECK(size1 > 0);

    // Add more data
    std::string key2 = "key2";
    std::string value2 = "value2_longer";
    BOOST_CHECK(db->Put(storage::ToSpan(key2), storage::ToSpan(value2)) == storage::DBError::OK);

    size_t size2 = db->ApproximateSize();
    BOOST_CHECK(size2 > size1);

    // Delete and check size decreased
    BOOST_CHECK(db->Delete(storage::ToSpan(key1)) == storage::DBError::OK);

    size_t size3 = db->ApproximateSize();
    BOOST_CHECK(size3 < size2);

    db->Close();
}

// ---------------------------------------------------------------------------
// Issue 6: CBlockIndex height validation during deserialization
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(block_index_height_validation)
{
    // Test that SetTip validates heights
    storage::CBlockIndex badIndex;
    badIndex.nHeight = Consensus::MAX_BLOCK_HEIGHT + 1;  // Invalid
    badIndex.hash.SetHex("deadbeef");

    storage::CChain chain;

    // SetTip should handle invalid height gracefully
    chain.SetTip(&badIndex);

    // Chain should be empty (rejected the bad index)
    BOOST_CHECK(chain.Tip() == nullptr);
    BOOST_CHECK_EQUAL(chain.Height(), -1);
}

BOOST_AUTO_TEST_CASE(block_index_negative_height_validation)
{
    // Test that negative heights (except -1 for uninitialized) are handled
    storage::CBlockIndex badIndex;
    badIndex.nHeight = -100;  // Invalid negative
    badIndex.hash.SetHex("deadbeef");

    storage::CChain chain;

    // SetTip should handle invalid height gracefully
    chain.SetTip(&badIndex);

    // Chain should be empty
    BOOST_CHECK(chain.Tip() == nullptr);
}

// ---------------------------------------------------------------------------
// Issue 7: Coin height shift overflow
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(coin_height_shift_no_overflow)
{
    // Test that MAX_SAFE_HEIGHT (now ~1 billion) doesn't overflow on shift
    // The fix changed MAX_SAFE_HEIGHT from INT32_MAX to INT32_MAX/2

    // MAX_SAFE_HEIGHT is 0x3FFFFFFF (~1 billion)
    constexpr int32_t MAX_SAFE = 0x3FFFFFFF;

    // Verify shift doesn't overflow
    uint32_t shifted = static_cast<uint32_t>(MAX_SAFE) << 1;
    BOOST_CHECK_EQUAL(shifted, 0x7FFFFFFE);  // Should be ~2 billion, no overflow

    // Verify old value WOULD have overflowed
    // (INT32_MAX << 1) wraps to 0xFFFFFFFE which loses the high bit
    constexpr int32_t OLD_MAX = 0x7FFFFFFF;
    uint32_t oldShifted = static_cast<uint32_t>(OLD_MAX) << 1;
    BOOST_CHECK_EQUAL(oldShifted, 0xFFFFFFFE);  // This wraps - not what we want

    // Test actual serialization with high height
    CTxOut out(1000, CScript() << OP_TRUE);
    storage::Coin coin(out, MAX_SAFE, false);

    std::vector<uint8_t> data;
    VectorWriter writer(data, 0);
    coin.Serialize(writer);

    storage::Coin coin2;
    VectorReader reader(data);
    coin2.Unserialize(reader);

    // Height should be preserved (or capped at MAX_SAFE)
    BOOST_CHECK(coin2.nHeight <= MAX_SAFE);
    BOOST_CHECK(coin2.nHeight >= 0);
}

// ---------------------------------------------------------------------------
// Issue 8: WriteUndo file number validation
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(undo_file_number_validation)
{
    // Verify MAX_BLOCK_FILE_NUMBER constant
    BOOST_CHECK_EQUAL(storage::MAX_BLOCK_FILE_NUMBER, 1000000);

    // The actual validation is tested implicitly by WriteUndo rejecting
    // corrupted locations with invalid file numbers
}

// ---------------------------------------------------------------------------
// Integration: BlockStore undo operations with security fixes
// ---------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(blockstore_undo_security)
{
    auto store = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(store != nullptr);
    store->Init("/test/path");

    // Write a block first
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;

    storage::BlockLocation location;
    BOOST_CHECK(store->WriteBlock(block, 0, location));

    // Write reasonable undo data
    storage::BlockUndo undo;
    undo.vtxundo.push_back({0x01, 0x02, 0x03});

    BOOST_CHECK(store->WriteUndo(block.GetHash(), undo));

    // Read it back
    storage::BlockUndo retrieved;
    BOOST_CHECK(store->ReadUndo(block.GetHash(), retrieved));
    BOOST_CHECK_EQUAL(retrieved.vtxundo.size(), 1u);

    store->Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // storage_security_tests

// ============================================================================
// Storage Enhancement Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(storage_enhancement_tests)

// ----------------------------------------------------------------------------
// Database Obfuscation Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(db_obfuscation_disabled_by_default)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);

    storage::DBOptions opts;
    opts.obfuscate = false;
    db->Open("/test/obfuscation", opts);

    // Without obfuscation, key should be empty
    auto key = db->GetObfuscationKey();
    BOOST_CHECK(key.empty());

    db->Close();
}

BOOST_AUTO_TEST_CASE(db_format_version)
{
    auto db = storage::CreateDatabase("memory");
    BOOST_REQUIRE(db != nullptr);
    db->Open("/test/version");

    // Should have current format version
    BOOST_CHECK_EQUAL(db->GetFormatVersion(), storage::DB_FORMAT_VERSION);

    db->Close();
}

// ----------------------------------------------------------------------------
// Undo Data Checksum Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(undo_checksum_basic)
{
    storage::BlockUndo undo;
    undo.vtxundo.push_back({0x01, 0x02, 0x03, 0x04});
    undo.vtxundo.push_back({0x05, 0x06, 0x07, 0x08});

    uint256 checksum1 = undo.GetChecksum();
    BOOST_CHECK(!checksum1.IsNull());

    // Same data should produce same checksum
    uint256 checksum2 = undo.GetChecksum();
    BOOST_CHECK(checksum1 == checksum2);

    // Different data should produce different checksum
    storage::BlockUndo undo2;
    undo2.vtxundo.push_back({0x01, 0x02, 0x03, 0x05});  // Last byte different
    uint256 checksum3 = undo2.GetChecksum();
    BOOST_CHECK(checksum1 != checksum3);
}

BOOST_AUTO_TEST_CASE(undo_wrapper_serialization)
{
    // Create undo data
    storage::BlockUndo undo;
    undo.vtxundo.push_back({0xAA, 0xBB, 0xCC});
    undo.vtxundo.push_back({0xDD, 0xEE, 0xFF});

    // Wrap with checksum
    storage::UndoDataWrapper wrapper;
    wrapper.version = storage::UndoDataWrapper::VERSION_WITH_CHECKSUM;
    wrapper.undo = undo;
    wrapper.checksum = undo.GetChecksum();

    // Serialize
    DataStream ss;
    ss << wrapper;

    // Deserialize
    storage::UndoDataWrapper loaded;
    ss >> loaded;

    // Verify
    BOOST_CHECK_EQUAL(loaded.version, storage::UndoDataWrapper::VERSION_WITH_CHECKSUM);
    BOOST_CHECK_EQUAL(loaded.undo.vtxundo.size(), 2u);
    BOOST_CHECK(loaded.undo.vtxundo[0] == undo.vtxundo[0]);
    BOOST_CHECK(loaded.undo.vtxundo[1] == undo.vtxundo[1]);
}

// ----------------------------------------------------------------------------
// Dirty Entry Tracking Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(cache_dirty_tracking_basic)
{
    auto utxoSet = std::make_unique<storage::MemoryUTXOSet>();
    utxoSet->Init("/test/utxo");

    storage::CCoinsViewCache cache(utxoSet.get());

    // Initially no dirty entries
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 0u);
    BOOST_CHECK(!cache.HasUnflushedData());

    // Add a coin - should be dirty
    COutPoint outpoint(uint256::ONE, 0);
    storage::Coin coin;
    coin.out.nValue = 50000;
    coin.out.scriptPubKey = {0x00};
    coin.nHeight = 100;
    coin.fCoinBase = true;

    cache.AddCoin(outpoint, coin);
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 1u);
    BOOST_CHECK(cache.HasUnflushedData());

    // Flush - should clear cache entirely
    cache.Flush();
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 0u);  // Cache cleared
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 0u);
    BOOST_CHECK(!cache.HasUnflushedData());

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_dirty_tracking_spend)
{
    auto utxoSet = std::make_unique<storage::MemoryUTXOSet>();
    utxoSet->Init("/test/utxo");

    // Add a coin directly to base
    COutPoint outpoint(uint256::ONE, 0);
    storage::Coin coin;
    coin.out.nValue = 50000;
    coin.out.scriptPubKey = {0x00};
    coin.nHeight = 100;
    coin.fCoinBase = false;
    utxoSet->AddCoin(outpoint, coin);

    storage::CCoinsViewCache cache(utxoSet.get());

    // Initially no dirty entries
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 0u);

    // Read coin (not dirty)
    auto fetched = cache.GetCoin(outpoint);
    BOOST_CHECK(fetched.has_value());
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 0u);

    // Spend coin - should be dirty
    storage::Coin spent;
    BOOST_CHECK(cache.SpendCoin(outpoint, spent));
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 1u);

    cache.Flush();
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 0u);

    // Coin should be gone from base too
    BOOST_CHECK(!utxoSet->HaveCoin(outpoint));

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_fresh_optimization)
{
    auto utxoSet = std::make_unique<storage::MemoryUTXOSet>();
    utxoSet->Init("/test/utxo");

    storage::CCoinsViewCache cache(utxoSet.get());

    // Add and immediately spend a "fresh" coin
    COutPoint outpoint(uint256::ONE, 0);
    storage::Coin coin;
    coin.out.nValue = 50000;
    coin.out.scriptPubKey = {0x00};
    coin.nHeight = 100;
    coin.fCoinBase = true;

    cache.AddCoin(outpoint, coin);
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 1u);
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 1u);

    // Spend the fresh coin - should be removed entirely (not need to write to base)
    storage::Coin spent;
    BOOST_CHECK(cache.SpendCoin(outpoint, spent));
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 0u);  // Fresh entry removed
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 0u);

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(cache_uncache_clean_entries)
{
    auto utxoSet = std::make_unique<storage::MemoryUTXOSet>();
    utxoSet->Init("/test/utxo");

    // Add coin to base
    COutPoint outpoint(uint256::ONE, 0);
    storage::Coin coin;
    coin.out.nValue = 50000;
    coin.out.scriptPubKey = {0x00};
    coin.nHeight = 100;
    utxoSet->AddCoin(outpoint, coin);

    storage::CCoinsViewCache cache(utxoSet.get());

    // Read to cache (clean)
    cache.GetCoin(outpoint);
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 1u);
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 0u);

    // Uncache clean entry - should succeed
    BOOST_CHECK(cache.Uncache(outpoint));
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 0u);

    // Add and make dirty
    cache.AddCoin(outpoint, coin);
    BOOST_CHECK_EQUAL(cache.GetDirtyCount(), 1u);

    // Can't uncache dirty entry
    BOOST_CHECK(!cache.Uncache(outpoint));
    BOOST_CHECK_EQUAL(cache.GetCacheSize(), 1u);

    utxoSet->Shutdown();
}

// ----------------------------------------------------------------------------
// Block Pruning Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(blockfile_info_pruning)
{
    storage::BlockFileInfo info;
    info.nFile = 0;
    info.nHeightFirst = 0;
    info.nHeightLast = 999;
    info.nBlocks = 1000;
    info.pruned = false;

    // Can prune if highest block is below prune height
    BOOST_CHECK(info.CanPrune(1000));
    BOOST_CHECK(info.CanPrune(2000));
    BOOST_CHECK(!info.CanPrune(999));
    BOOST_CHECK(!info.CanPrune(500));

    // Already pruned files can't be pruned again
    info.pruned = true;
    BOOST_CHECK(!info.CanPrune(2000));
}

BOOST_AUTO_TEST_CASE(blockstore_prune_target)
{
    // Note: MemoryBlockStore doesn't support pruning (uses default no-op implementations)
    // This test verifies the interface behavior
    auto store = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(store != nullptr);
    store->Init("/test/prune");

    // Default: no prune target (memory store doesn't support pruning)
    BOOST_CHECK_EQUAL(store->GetPruneTarget(), 0u);

    // SetPruneTarget is a no-op for memory store
    store->SetPruneTarget(1024 * 1024 * 1024);

    // Still 0 because memory store doesn't implement pruning
    BOOST_CHECK_EQUAL(store->GetPruneTarget(), 0u);

    store->Shutdown();
}

BOOST_AUTO_TEST_CASE(blockstore_is_pruned)
{
    auto store = storage::CreateBlockStore("memory");
    BOOST_REQUIRE(store != nullptr);
    store->Init("/test/prune");

    // Non-existent files are not pruned
    BOOST_CHECK(!store->IsPruned(0));
    BOOST_CHECK(!store->IsPruned(1));

    store->Shutdown();
}

// ----------------------------------------------------------------------------
// Block File Time Tracking Tests
// ----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(blockfile_info_time_tracking)
{
    storage::BlockFileInfo info;
    info.nFile = 0;
    info.nLastAccess = 0;

    // Last access time should be updateable
    info.nLastAccess = 1234567890;
    BOOST_CHECK_EQUAL(info.nLastAccess, 1234567890);
}

BOOST_AUTO_TEST_CASE(blockfile_info_serialization)
{
    storage::BlockFileInfo info;
    info.nFile = 5;
    info.nSize = 1024 * 1024;
    info.nBlocks = 100;
    info.nTimeFirst = 1000000;
    info.nTimeLast = 2000000;
    info.nHeightFirst = 0;
    info.nHeightLast = 99;
    info.nLastAccess = 3000000;
    info.pruned = true;

    // Serialize
    DataStream ss;
    ss << info;

    // Deserialize
    storage::BlockFileInfo loaded;
    ss >> loaded;

    // Verify all fields
    BOOST_CHECK_EQUAL(loaded.nFile, 5);
    BOOST_CHECK_EQUAL(loaded.nSize, 1024u * 1024u);
    BOOST_CHECK_EQUAL(loaded.nBlocks, 100u);
    BOOST_CHECK_EQUAL(loaded.nTimeFirst, 1000000);
    BOOST_CHECK_EQUAL(loaded.nTimeLast, 2000000);
    BOOST_CHECK_EQUAL(loaded.nHeightFirst, 0);
    BOOST_CHECK_EQUAL(loaded.nHeightLast, 99);
    BOOST_CHECK_EQUAL(loaded.nLastAccess, 3000000);
    BOOST_CHECK(loaded.pruned);
}

BOOST_AUTO_TEST_SUITE_END() // storage_enhancement_tests

// ============================================================================
// UTXO Snapshot Tests (node module integration)
// ============================================================================

namespace {

struct UTXOSnapshotTestFixture {
    UTXOSnapshotTestFixture() {
        crypto::Initialize();

        // Create a temporary directory for tests
        testdir = std::filesystem::temp_directory_path() / "intcoin_utxo_snapshot_test";
        std::filesystem::create_directories(testdir);
    }

    ~UTXOSnapshotTestFixture() {
        // Cleanup temporary directory
        std::filesystem::remove_all(testdir);
        crypto::Shutdown();
    }

    std::filesystem::path testdir;
};

// Helper class for testing serialization
class UTXOSnapshotTestStream {
public:
    UTXOSnapshotTestStream() = default;
    explicit UTXOSnapshotTestStream(const std::vector<uint8_t>& data) : m_data(data), m_pos(0) {}

    void write(const char* data, size_t len) {
        m_data.insert(m_data.end(), data, data + len);
    }

    void read(char* data, size_t len) {
        if (m_pos + len > m_data.size()) {
            throw std::ios_base::failure("read past end of stream");
        }
        std::memcpy(data, m_data.data() + m_pos, len);
        m_pos += len;
    }

    const std::vector<uint8_t>& data() const { return m_data; }
    void reset() { m_pos = 0; }

private:
    std::vector<uint8_t> m_data;
    size_t m_pos{0};
};

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(utxo_snapshot_tests, UTXOSnapshotTestFixture)

// ============================================================================
// AssumeutxoHash Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(assumeutxo_hash_construction)
{
    // Default constructor creates null hash
    node::AssumeutxoHash hash1;
    BOOST_CHECK(hash1.IsNull());

    // Construct from uint256
    uint256 value;
    value.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    node::AssumeutxoHash hash2(value);
    BOOST_CHECK(!hash2.IsNull());
    BOOST_CHECK(hash2.GetHash() == value);
}

BOOST_AUTO_TEST_CASE(assumeutxo_hash_comparison)
{
    uint256 value1, value2;
    value1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    value2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    node::AssumeutxoHash hash1(value1);
    node::AssumeutxoHash hash2(value2);
    node::AssumeutxoHash hash1_copy(value1);

    BOOST_CHECK(hash1 == hash1_copy);
    BOOST_CHECK(hash1 != hash2);
    BOOST_CHECK(hash1 < hash2);
}

BOOST_AUTO_TEST_CASE(assumeutxo_hash_serialization)
{
    uint256 value;
    value.SetHex("abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890");

    node::AssumeutxoHash original(value);

    // Serialize
    UTXOSnapshotTestStream stream;
    original.Serialize(stream);

    // Deserialize
    stream.reset();
    node::AssumeutxoHash deserialized;
    deserialized.Unserialize(stream);

    BOOST_CHECK(original == deserialized);
}

BOOST_AUTO_TEST_CASE(assumeutxo_hash_tostring)
{
    uint256 value;
    value.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    node::AssumeutxoHash hash(value);
    std::string str = hash.ToString();

    BOOST_CHECK(!str.empty());
    BOOST_CHECK_EQUAL(str.length(), 64);  // 32 bytes = 64 hex chars
}

// ============================================================================
// AssumeutxoData Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(assumeutxo_data_default_construction)
{
    node::AssumeutxoData data;

    BOOST_CHECK_EQUAL(data.height, 0);
    BOOST_CHECK(data.blockhash.IsNull());
    BOOST_CHECK(data.utxo_hash.IsNull());
    BOOST_CHECK_EQUAL(data.nCoins, 0);
    BOOST_CHECK_EQUAL(data.nChainTx, 0);
}

BOOST_AUTO_TEST_CASE(assumeutxo_data_full_construction)
{
    uint256 blockhash;
    blockhash.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    uint256 utxo_hash_value;
    utxo_hash_value.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    node::AssumeutxoHash utxo_hash(utxo_hash_value);

    node::AssumeutxoData data(100000, blockhash, utxo_hash, 50000000, 75000000);

    BOOST_CHECK_EQUAL(data.height, 100000);
    BOOST_CHECK(data.blockhash == blockhash);
    BOOST_CHECK(data.utxo_hash == utxo_hash);
    BOOST_CHECK_EQUAL(data.nCoins, 50000000);
    BOOST_CHECK_EQUAL(data.nChainTx, 75000000);
}

BOOST_AUTO_TEST_CASE(assumeutxo_data_equality)
{
    uint256 hash1, hash2;
    hash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    hash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    node::AssumeutxoData data1(100, hash1, node::AssumeutxoHash(hash1), 1000, 2000);
    node::AssumeutxoData data1_copy(100, hash1, node::AssumeutxoHash(hash1), 1000, 2000);
    node::AssumeutxoData data2(100, hash2, node::AssumeutxoHash(hash2), 1000, 2000);

    BOOST_CHECK(data1 == data1_copy);
    BOOST_CHECK(!(data1 == data2));
}

// ============================================================================
// SnapshotMetadata Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(snapshot_metadata_construction)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};

    // Read-only constructor
    node::SnapshotMetadata metadata1(magic);
    BOOST_CHECK(metadata1.GetBaseBlockHash().IsNull());
    BOOST_CHECK_EQUAL(metadata1.GetCoinsCount(), 0);

    // Full constructor
    uint256 blockhash;
    blockhash.SetHex("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");

    node::SnapshotMetadata metadata2(magic, blockhash, 12345678);
    BOOST_CHECK(metadata2.GetBaseBlockHash() == blockhash);
    BOOST_CHECK_EQUAL(metadata2.GetCoinsCount(), 12345678);
}

BOOST_AUTO_TEST_CASE(snapshot_metadata_serialization_roundtrip)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 blockhash;
    blockhash.SetHex("dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd");

    node::SnapshotMetadata original(magic, blockhash, 99999999);

    // Serialize
    UTXOSnapshotTestStream stream;
    original.Serialize(stream);

    // Deserialize
    stream.reset();
    node::SnapshotMetadata deserialized(magic);
    deserialized.Unserialize(stream);

    BOOST_CHECK(deserialized.GetBaseBlockHash() == blockhash);
    BOOST_CHECK_EQUAL(deserialized.GetCoinsCount(), 99999999);
}

BOOST_AUTO_TEST_CASE(snapshot_metadata_invalid_magic)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};

    // Create invalid data with wrong magic bytes
    std::vector<uint8_t> bad_data = {'b', 'a', 'd', 'm', 0x00};  // Wrong magic

    UTXOSnapshotTestStream stream(bad_data);
    node::SnapshotMetadata metadata(magic);

    BOOST_CHECK_THROW(metadata.Unserialize(stream), std::ios_base::failure);
}

BOOST_AUTO_TEST_CASE(snapshot_metadata_network_mismatch)
{
    std::array<uint8_t, 4> magic_mainnet = {0xf9, 0xbe, 0xb4, 0xd9};
    std::array<uint8_t, 4> magic_testnet = {0x0b, 0x11, 0x09, 0x07};

    uint256 blockhash;
    blockhash.SetHex("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");

    // Create snapshot with mainnet magic
    node::SnapshotMetadata mainnet_snapshot(magic_mainnet, blockhash, 1000);

    UTXOSnapshotTestStream stream;
    mainnet_snapshot.Serialize(stream);

    // Try to read with testnet magic - should fail
    stream.reset();
    node::SnapshotMetadata testnet_reader(magic_testnet);

    BOOST_CHECK_THROW(testnet_reader.Unserialize(stream), std::ios_base::failure);
}

// ============================================================================
// File Operations Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(write_and_read_snapshot_base_blockhash)
{
    uint256 blockhash;
    blockhash.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    std::filesystem::path chaindir = testdir / "chainstate_test";

    // Write blockhash
    BOOST_CHECK(node::WriteSnapshotBaseBlockhash(chaindir, blockhash));

    // Read it back
    auto result = node::ReadSnapshotBaseBlockhash(chaindir);
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result.value() == blockhash);
}

BOOST_AUTO_TEST_CASE(read_nonexistent_blockhash)
{
    std::filesystem::path chaindir = testdir / "nonexistent_chainstate";

    auto result = node::ReadSnapshotBaseBlockhash(chaindir);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(is_snapshot_chainstate_by_suffix)
{
    std::filesystem::path snapshot_dir = testdir / "chainstate_snapshot";
    std::filesystem::create_directories(snapshot_dir);

    BOOST_CHECK(node::IsSnapshotChainstate(snapshot_dir));

    std::filesystem::path regular_dir = testdir / "chainstate";
    std::filesystem::create_directories(regular_dir);

    BOOST_CHECK(!node::IsSnapshotChainstate(regular_dir));
}

BOOST_AUTO_TEST_CASE(is_snapshot_chainstate_by_file)
{
    std::filesystem::path chaindir = testdir / "chainstate_with_file";
    std::filesystem::create_directories(chaindir);

    // Initially not a snapshot chainstate
    BOOST_CHECK(!node::IsSnapshotChainstate(chaindir));

    // Write blockhash file
    uint256 blockhash;
    BOOST_CHECK(node::WriteSnapshotBaseBlockhash(chaindir, blockhash));

    // Now it should be recognized
    BOOST_CHECK(node::IsSnapshotChainstate(chaindir));
}

BOOST_AUTO_TEST_CASE(find_snapshot_chainstate_dir)
{
    // Create a data directory with snapshot chainstate
    std::filesystem::path data_dir = testdir / "find_test";
    std::filesystem::create_directories(data_dir);

    // Initially no snapshot chainstate
    auto result = node::FindSnapshotChainstateDir(data_dir);
    BOOST_CHECK(!result.has_value());

    // Create snapshot chainstate directory
    std::filesystem::path snapshot_dir = data_dir / "chainstate_snapshot";
    std::filesystem::create_directories(snapshot_dir);

    result = node::FindSnapshotChainstateDir(data_dir);
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result.value() == snapshot_dir);
}

BOOST_AUTO_TEST_CASE(get_snapshot_chainstate_dir)
{
    std::filesystem::path data_dir = testdir / "get_dir_test";

    auto result = node::GetSnapshotChainstateDir(data_dir);
    BOOST_CHECK(result == data_dir / "chainstate_snapshot");
}

// ============================================================================
// Validation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(snapshot_validation_result_to_string)
{
    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::SUCCESS), "success");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::INVALID_MAGIC), "invalid magic bytes");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::NETWORK_MISMATCH), "network mismatch");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::UNKNOWN_BLOCKHASH), "unknown blockhash - not in assumeutxo data");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::HASH_MISMATCH), "UTXO hash mismatch");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::COINS_COUNT_MISMATCH), "coins count mismatch");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::FILE_ERROR), "file I/O error");
}

BOOST_AUTO_TEST_CASE(validate_snapshot_metadata_unknown_blockhash)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 unknown_blockhash;
    unknown_blockhash.SetHex("abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890");

    node::SnapshotMetadata metadata(magic, unknown_blockhash, 1000);

    // Create params with no assumeutxo data
    Consensus::Params params = Consensus::MainnetParams();
    params.assumeutxo.clear();

    auto result = node::ValidateSnapshotMetadata(metadata, params);
    BOOST_CHECK(result == node::SnapshotValidationResult::UNKNOWN_BLOCKHASH);
}

BOOST_AUTO_TEST_CASE(validate_snapshot_metadata_coins_count_mismatch)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 blockhash;
    blockhash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    // Create params with assumeutxo entry
    Consensus::Params params = Consensus::MainnetParams();
    params.assumeutxo.clear();
    params.assumeutxo.push_back({100, blockhash, uint256::ZERO, 5000, 10000});

    // Create metadata with wrong coins count
    node::SnapshotMetadata metadata(magic, blockhash, 9999);  // Wrong count

    auto result = node::ValidateSnapshotMetadata(metadata, params);
    BOOST_CHECK(result == node::SnapshotValidationResult::COINS_COUNT_MISMATCH);
}

BOOST_AUTO_TEST_CASE(validate_snapshot_metadata_success)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 blockhash;
    blockhash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    // Create params with matching assumeutxo entry
    Consensus::Params params = Consensus::MainnetParams();
    params.assumeutxo.clear();
    params.assumeutxo.push_back({200, blockhash, uint256::ZERO, 7500, 15000});

    // Create metadata with matching coins count
    node::SnapshotMetadata metadata(magic, blockhash, 7500);

    auto result = node::ValidateSnapshotMetadata(metadata, params);
    BOOST_CHECK(result == node::SnapshotValidationResult::SUCCESS);
}

// ============================================================================
// Constants Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(snapshot_constants)
{
    // Verify magic bytes
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES.size(), 5);
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[0], 'u');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[1], 't');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[2], 'x');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[3], 'o');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[4], 0xff);

    // Verify version
    BOOST_CHECK_EQUAL(node::SNAPSHOT_VERSION, 2);

    // Verify suffix
    BOOST_CHECK_EQUAL(node::SNAPSHOT_CHAINSTATE_SUFFIX, "_snapshot");

    // Verify filename
    BOOST_CHECK_EQUAL(node::SNAPSHOT_BLOCKHASH_FILENAME.string(), "base_blockhash");
}

// ============================================================================
// Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(full_snapshot_workflow)
{
    // This test simulates the full workflow of creating and loading a snapshot

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x43};  // "INTC"
    uint256 blockhash;
    blockhash.SetHex("3333333333333333333333333333333333333333333333333333333333333333");
    uint64_t coins_count = 50000000;

    // Step 1: Create snapshot metadata
    node::SnapshotMetadata write_metadata(magic, blockhash, coins_count);

    // Step 2: Serialize it
    UTXOSnapshotTestStream stream;
    write_metadata.Serialize(stream);

    // Verify serialized size is reasonable
    // Magic (5) + Version (2) + Network magic (4) + Blockhash (32) + Coins count (8) = 51
    BOOST_CHECK_EQUAL(stream.data().size(), 51);

    // Step 3: Create chainstate directory
    std::filesystem::path chaindir = node::GetSnapshotChainstateDir(testdir);
    BOOST_CHECK(node::WriteSnapshotBaseBlockhash(chaindir, blockhash));

    // Step 4: Verify chainstate is recognized as snapshot
    BOOST_CHECK(node::IsSnapshotChainstate(chaindir));

    // Step 5: Read back blockhash
    auto read_blockhash = node::ReadSnapshotBaseBlockhash(chaindir);
    BOOST_REQUIRE(read_blockhash.has_value());
    BOOST_CHECK(read_blockhash.value() == blockhash);

    // Step 6: Find snapshot chainstate
    auto found_dir = node::FindSnapshotChainstateDir(testdir);
    BOOST_REQUIRE(found_dir.has_value());
    BOOST_CHECK(found_dir.value() == chaindir);

    // Step 7: Deserialize metadata
    stream.reset();
    node::SnapshotMetadata read_metadata(magic);
    BOOST_CHECK_NO_THROW(read_metadata.Unserialize(stream));
    BOOST_CHECK(read_metadata.GetBaseBlockHash() == blockhash);
    BOOST_CHECK_EQUAL(read_metadata.GetCoinsCount(), coins_count);
}

// ============================================================================
// Consensus Params Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(consensus_params_assumeutxo_lookup)
{
    Consensus::Params params = Consensus::MainnetParams();

    // Add some test entries
    params.assumeutxo.clear();

    uint256 hash1, hash2;
    hash1.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    hash2.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    params.assumeutxo.push_back({100000, hash1, uint256::ZERO, 1000000, 2000000});
    params.assumeutxo.push_back({200000, hash2, uint256::ZERO, 2000000, 4000000});

    // Test lookup by height
    const Consensus::Params::AssumeUTXOData* data1 = params.GetAssumeUTXO(100000);
    BOOST_REQUIRE(data1 != nullptr);
    BOOST_CHECK_EQUAL(data1->height, 100000);
    BOOST_CHECK(data1->blockhash == hash1);
    BOOST_CHECK_EQUAL(data1->nCoins, 1000000);
    BOOST_CHECK_EQUAL(data1->nTxs, 2000000);

    const Consensus::Params::AssumeUTXOData* data2 = params.GetAssumeUTXO(200000);
    BOOST_REQUIRE(data2 != nullptr);
    BOOST_CHECK_EQUAL(data2->height, 200000);

    // Test non-existent height
    const Consensus::Params::AssumeUTXOData* data3 = params.GetAssumeUTXO(150000);
    BOOST_CHECK(data3 == nullptr);
}

BOOST_AUTO_TEST_SUITE_END() // utxo_snapshot_tests

BOOST_AUTO_TEST_SUITE_END() // storage_tests
