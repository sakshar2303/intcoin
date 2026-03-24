// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_TXBUILDER_H
#define INTCOIN_WALLET_TXBUILDER_H

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <script/script.h>
#include <wallet/wallet.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace wallet {

/**
 * A coin represents an unspent transaction output (UTXO).
 */
struct Coin {
    COutPoint outpoint;     // Location in the blockchain
    CTxOut txout;           // The actual output (value + script)
    int nHeight;            // Block height where this was confirmed (-1 if mempool)
    bool fCoinBase;         // Whether this is from a coinbase transaction

    Coin() : nHeight{-1}, fCoinBase{false} {}

    Coin(const COutPoint& outpointIn, const CTxOut& txoutIn,
         int heightIn, bool coinbaseIn)
        : outpoint{outpointIn}, txout{txoutIn},
          nHeight{heightIn}, fCoinBase{coinbaseIn} {}

    CAmount GetValue() const { return txout.nValue; }
    bool IsSpendable(int currentHeight) const;

    // Coinbase outputs require 100 confirmations
    static constexpr int COINBASE_MATURITY = 100;
};

/**
 * Result of coin selection.
 */
struct CoinSelectionResult {
    std::vector<Coin> selected;     // Selected coins
    CAmount totalValue{0};          // Total value of selected coins
    CAmount fee{0};                 // Estimated fee
    CAmount change{0};              // Change amount (if any)
    bool success{false};            // Whether selection succeeded
    std::string error;              // Error message if failed
};

/**
 * Coin selection algorithms.
 */
enum class CoinSelectionAlgorithm {
    KNAPSACK,           // Standard knapsack solver
    BRANCH_AND_BOUND,   // Optimal selection (slower)
    FIFO,               // First-in-first-out (oldest coins first)
    LARGEST_FIRST,      // Largest UTXOs first
};

/**
 * Options for coin selection.
 */
struct CoinSelectionOptions {
    CAmount targetValue{0};                 // Target amount to select
    CAmount feeRatePerKb{DEFAULT_FEE_PER_KB};  // Fee rate per KB
    CAmount minChange{DUST_THRESHOLD};      // Minimum change output
    bool avoidPartialSpends{true};          // Group UTXOs by address
    CoinSelectionAlgorithm algorithm{CoinSelectionAlgorithm::KNAPSACK};
    int maxInputs{100};                     // Maximum number of inputs
};

/**
 * Select coins for a transaction.
 *
 * @param coins     Available coins
 * @param options   Selection parameters
 * @return Selection result
 */
CoinSelectionResult SelectCoins(const std::vector<Coin>& coins,
                                 const CoinSelectionOptions& options);

/**
 * A recipient for a transaction output.
 */
struct Recipient {
    CTxDestination destination;
    CAmount amount;
    bool subtractFee{false};  // Subtract fee from this output

    Recipient() : amount{0} {}
    Recipient(const CTxDestination& dest, CAmount amt, bool subFee = false)
        : destination{dest}, amount{amt}, subtractFee{subFee} {}
};

/**
 * Signing provider interface - provides keys for signing.
 */
class SigningProvider {
public:
    virtual ~SigningProvider() = default;

    /**
     * Get the private key for a key ID.
     */
    virtual std::optional<CKey> GetKey(const CKeyID& keyId) const = 0;

    /**
     * Get the public key for a key ID.
     */
    virtual std::optional<CPubKey> GetPubKey(const CKeyID& keyId) const = 0;

    /**
     * Check if we have a key for a destination.
     */
    virtual bool HaveKey(const CTxDestination& dest) const = 0;
};

/**
 * Result of building a transaction.
 */
struct TransactionBuildResult {
    CTransactionRef tx;             // The built transaction (null if failed)
    CAmount fee{0};                 // Total fee
    CAmount totalIn{0};             // Total input value
    CAmount totalOut{0};            // Total output value
    std::vector<Coin> usedCoins;    // Coins used as inputs
    bool success{false};            // Whether build succeeded
    std::string error;              // Error message if failed
};

/**
 * Options for building a transaction.
 */
struct TransactionBuildOptions {
    CAmount feeRatePerKb{DEFAULT_FEE_PER_KB};
    CTxDestination changeAddress;       // Where to send change
    bool sign{true};                    // Sign the transaction
    uint32_t lockTime{0};               // nLockTime value (0 = use anti-fee-sniping)
    int32_t version{CTransaction::CURRENT_VERSION};
    bool useAntiFeeSnipping{true};      // BIP 326: Set locktime to current height
    int currentHeight{-1};              // Current blockchain height (for anti-fee-sniping)
};

/**
 * Calculate anti-fee-sniping locktime per BIP 326.
 *
 * Sets nLockTime to the current block height to discourage miners from
 * reorging to steal fees from transactions in recent blocks. Occasionally
 * uses a slightly earlier height for privacy.
 *
 * @param currentHeight Current blockchain height
 * @return Locktime value to use
 */
uint32_t CalculateAntiFeeSnipingLockTime(int currentHeight);

/**
 * Transaction builder - creates and signs transactions.
 */
class TransactionBuilder {
public:
    /**
     * Build a transaction.
     *
     * @param recipients    Output recipients
     * @param coins         Available coins
     * @param provider      Key provider for signing
     * @param options       Build options
     * @return Build result
     */
    static TransactionBuildResult Build(
        const std::vector<Recipient>& recipients,
        const std::vector<Coin>& coins,
        const SigningProvider& provider,
        const TransactionBuildOptions& options = {});

    /**
     * Sign a transaction input.
     *
     * @param mtx           Mutable transaction to sign
     * @param inputIndex    Index of input to sign
     * @param coin          The coin being spent
     * @param provider      Key provider
     * @return true if signing succeeded
     */
    static bool SignInput(CMutableTransaction& mtx, size_t inputIndex,
                          const Coin& coin, const SigningProvider& provider);

    /**
     * Estimate transaction size in bytes.
     *
     * @param numInputs     Number of inputs
     * @param numOutputs    Number of outputs
     * @return Estimated size in bytes
     */
    static size_t EstimateSize(size_t numInputs, size_t numOutputs);

    /**
     * Estimate fee for a transaction.
     *
     * @param numInputs     Number of inputs
     * @param numOutputs    Number of outputs
     * @param feeRatePerKb  Fee rate per KB
     * @return Estimated fee
     */
    static CAmount EstimateFee(size_t numInputs, size_t numOutputs,
                               CAmount feeRatePerKb);

private:
    // Signature size for Dilithium5
    static constexpr size_t SIGNATURE_SIZE = 4627;

    // Pubkey size for Dilithium5
    static constexpr size_t PUBKEY_SIZE = 2592;

    // Overhead per input (outpoint + sequence + scriptsig length)
    static constexpr size_t INPUT_OVERHEAD = 32 + 4 + 4 + 4;

    // Overhead per output (value + scriptpubkey length + typical P2PKH script)
    static constexpr size_t OUTPUT_OVERHEAD = 8 + 1 + 25;

    // Fixed transaction overhead (version + locktime + vin/vout counts)
    static constexpr size_t TX_OVERHEAD = 4 + 4 + 2 + 2;
};

/**
 * UTXO set for a wallet.
 *
 * Tracks unspent outputs owned by the wallet.
 */
class WalletUTXOSet {
public:
    WalletUTXOSet() = default;

    /**
     * Add a coin to the UTXO set.
     */
    void AddCoin(const Coin& coin);

    /**
     * Remove a coin (mark as spent).
     */
    void SpendCoin(const COutPoint& outpoint);

    /**
     * Get a coin by outpoint.
     */
    std::optional<Coin> GetCoin(const COutPoint& outpoint) const;

    /**
     * Check if a coin exists.
     */
    bool HaveCoin(const COutPoint& outpoint) const;

    /**
     * Get all spendable coins.
     *
     * @param currentHeight Current blockchain height
     * @return Vector of spendable coins
     */
    std::vector<Coin> GetSpendableCoins(int currentHeight) const;

    /**
     * Get total balance.
     *
     * @param currentHeight Current blockchain height (for coinbase maturity)
     * @return Total spendable balance
     */
    CAmount GetBalance(int currentHeight) const;

    /**
     * Get immature balance (coinbase not yet mature).
     */
    CAmount GetImmatureBalance(int currentHeight) const;

    /**
     * Get number of UTXOs.
     */
    size_t Size() const { return m_coins.size(); }

    /**
     * Clear all coins.
     */
    void Clear() { m_coins.clear(); }

    /**
     * Iterate over all coins.
     */
    template<typename Func>
    void ForEachCoin(Func&& func) const {
        for (const auto& [outpoint, coin] : m_coins) {
            func(coin);
        }
    }

private:
    std::map<COutPoint, Coin> m_coins;
};

} // namespace wallet

#endif // INTCOIN_WALLET_TXBUILDER_H
