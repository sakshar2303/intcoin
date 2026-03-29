// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <storage/utxo.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <consensus/amount.h>

#include <cstring>

// ============================================================================
// UTXO Cache Fuzz Targets
// ============================================================================

/**
 * Fuzz Coin construction with random values.
 */
FUZZ_TARGET(coin_construct) {
    if (fdp.RemainingBytes() < 12) return;

    try {
        // Create a random TxOut
        CTxOut txout;
        txout.nValue = fdp.ConsumeIntegral<int64_t>();
        auto scriptData = fdp.ConsumeBytes(fdp.ConsumeIntegralInRange<size_t>(0, 100));
        txout.scriptPubKey = CScript(scriptData.begin(), scriptData.end());

        int32_t height = fdp.ConsumeIntegral<int32_t>();
        bool isCoinbase = fdp.ConsumeBool();

        storage::Coin coin(txout, height, isCoinbase);

        // Accessors should not crash
        (void)coin.IsSpent();
        (void)coin.GetValue();
        (void)coin.nHeight;
        (void)coin.fCoinBase;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz MemoryUTXOSet operations - add, spend, lookup.
 */
FUZZ_TARGET(coins_memory_utxo) {
    try {
        storage::MemoryUTXOSet utxoSet;

        while (fdp.RemainingBytes() >= 4) {
            uint8_t action = fdp.ConsumeIntegral<uint8_t>() % 4;

            switch (action) {
            case 0: {
                // AddCoin
                if (fdp.RemainingBytes() < 44) break;

                COutPoint outpoint;
                auto hash = fdp.ConsumeBytes(32);
                std::memcpy(outpoint.hash.begin(), hash.data(), 32);
                outpoint.n = fdp.ConsumeIntegralInRange<uint32_t>(0, 100);

                CTxOut txout;
                txout.nValue = fdp.ConsumeIntegralInRange<int64_t>(0, MAX_MONEY);
                auto script = fdp.ConsumeBytes(fdp.ConsumeIntegralInRange<size_t>(0, 50));
                txout.scriptPubKey = CScript(script.begin(), script.end());

                int32_t height = fdp.ConsumeIntegralInRange<int32_t>(0, 1000000);
                bool coinbase = fdp.ConsumeBool();
                bool overwrite = fdp.ConsumeBool();

                storage::Coin coin(txout, height, coinbase);
                utxoSet.AddCoin(outpoint, std::move(coin), overwrite);
                break;
            }
            case 1: {
                // SpendCoin
                if (fdp.RemainingBytes() < 36) break;

                COutPoint outpoint;
                auto hash = fdp.ConsumeBytes(32);
                std::memcpy(outpoint.hash.begin(), hash.data(), 32);
                outpoint.n = fdp.ConsumeIntegralInRange<uint32_t>(0, 100);

                bool spent = utxoSet.SpendCoin(outpoint);
                (void)spent;
                break;
            }
            case 2: {
                // GetCoin
                if (fdp.RemainingBytes() < 36) break;

                COutPoint outpoint;
                auto hash = fdp.ConsumeBytes(32);
                std::memcpy(outpoint.hash.begin(), hash.data(), 32);
                outpoint.n = fdp.ConsumeIntegralInRange<uint32_t>(0, 100);

                auto coin = utxoSet.GetCoin(outpoint);
                if (coin) {
                    (void)coin->GetValue();
                    (void)coin->nHeight;
                    (void)coin->fCoinBase;
                }
                break;
            }
            case 3: {
                // HaveCoin
                if (fdp.RemainingBytes() < 36) break;

                COutPoint outpoint;
                auto hash = fdp.ConsumeBytes(32);
                std::memcpy(outpoint.hash.begin(), hash.data(), 32);
                outpoint.n = fdp.ConsumeIntegralInRange<uint32_t>(0, 100);

                bool have = utxoSet.HaveCoin(outpoint);
                (void)have;
                break;
            }
            }
        }

    } catch (const std::exception&) {
        // Expected for some operations
    }
}

/**
 * Fuzz CCoinsViewCache with MemoryUTXOSet backing.
 */
FUZZ_TARGET(coins_cache) {
    try {
        storage::MemoryUTXOSet base;
        storage::CCoinsViewCache cache(&base);

        // Track what we've added for consistency checks
        std::vector<COutPoint> addedCoins;

        while (fdp.RemainingBytes() >= 4) {
            uint8_t action = fdp.ConsumeIntegral<uint8_t>() % 5;

            switch (action) {
            case 0: {
                // Add
                if (fdp.RemainingBytes() < 44) break;

                COutPoint outpoint;
                auto hash = fdp.ConsumeBytes(32);
                std::memcpy(outpoint.hash.begin(), hash.data(), 32);
                outpoint.n = fdp.ConsumeIntegralInRange<uint32_t>(0, 50);

                CTxOut txout;
                txout.nValue = fdp.ConsumeIntegralInRange<int64_t>(1, MAX_MONEY);

                storage::Coin coin(txout, fdp.ConsumeIntegralInRange<int32_t>(0, 100000),
                                   fdp.ConsumeBool());

                cache.AddCoin(outpoint, std::move(coin), fdp.ConsumeBool());
                addedCoins.push_back(outpoint);
                break;
            }
            case 1: {
                // Spend from cache
                if (addedCoins.empty()) break;
                size_t idx = fdp.ConsumeIntegralInRange<size_t>(0,
                    addedCoins.empty() ? 0 : addedCoins.size() - 1);
                if (idx < addedCoins.size()) {
                    cache.SpendCoin(addedCoins[idx]);
                }
                break;
            }
            case 2: {
                // Lookup
                if (addedCoins.empty()) break;
                size_t idx = fdp.ConsumeIntegralInRange<size_t>(0,
                    addedCoins.empty() ? 0 : addedCoins.size() - 1);
                if (idx < addedCoins.size()) {
                    auto coin = cache.GetCoin(addedCoins[idx]);
                    (void)coin;
                }
                break;
            }
            case 3: {
                // Flush
                cache.Flush();
                break;
            }
            case 4: {
                // GetDirtyCount
                size_t dirty = cache.GetDirtyCount();
                (void)dirty;
                break;
            }
            }
        }

    } catch (const std::exception&) {
        // Expected for some operations
    }
}

/**
 * Fuzz add-then-spend consistency.
 */
FUZZ_TARGET(coins_add_spend_consistency) {
    try {
        storage::MemoryUTXOSet utxoSet;

        // Add a coin
        COutPoint outpoint;
        auto hash = fdp.ConsumeBytes(32);
        if (hash.size() < 32) return;
        std::memcpy(outpoint.hash.begin(), hash.data(), 32);
        outpoint.n = 0;

        CTxOut txout;
        txout.nValue = fdp.ConsumeIntegralInRange<int64_t>(1, MAX_MONEY);

        storage::Coin coin(txout, 100, false);
        utxoSet.AddCoin(outpoint, std::move(coin), false);

        // Should exist
        if (!utxoSet.HaveCoin(outpoint)) {
            std::abort();  // Added coin should exist
        }

        // Spend it
        utxoSet.SpendCoin(outpoint);

        // Should not exist
        if (utxoSet.HaveCoin(outpoint)) {
            std::abort();  // Spent coin should not exist
        }

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}
