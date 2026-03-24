// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/txbuilder.h>
#include <crypto/crypto.h>
#include <script/interpreter.h>
#include <util/memory_safety.h>

#include <algorithm>
#include <random>

namespace wallet {

// ============================================================================
// Anti-Fee-Sniping (BIP 326)
// ============================================================================

uint32_t CalculateAntiFeeSnipingLockTime(int currentHeight) {
    // BIP 326: Set nLockTime to current block height to discourage miners
    // from reorging to steal fees from recent transactions.

    if (currentHeight <= 0) {
        return 0;  // No valid height available
    }

    uint32_t lockTime = static_cast<uint32_t>(currentHeight);

    // For privacy, occasionally use a slightly earlier height.
    // This makes transactions look like they could have been created
    // at any point in the recent past, not just at the tip.
    // Use ~10% probability of using height - 1..100
    static thread_local std::random_device rd;
    static thread_local std::mt19937 gen(rd());
    std::uniform_int_distribution<> dist(0, 9);

    if (dist(gen) == 0) {
        // 10% chance: use a random height from the last 100 blocks
        std::uniform_int_distribution<uint32_t> heightDist(1, 100);
        uint32_t offset = heightDist(gen);
        if (lockTime > offset) {
            lockTime -= offset;
        }
    }

    return lockTime;
}

// ============================================================================
// Coin Implementation
// ============================================================================

bool Coin::IsSpendable(int currentHeight) const {
    if (nHeight < 0) {
        // Mempool transaction - spendable
        return true;
    }

    if (fCoinBase) {
        // Coinbase requires maturity
        int confirmations = currentHeight - nHeight;
        return confirmations >= COINBASE_MATURITY;
    }

    return true;
}

// ============================================================================
// Coin Selection Implementation
// ============================================================================

namespace {

// Compare coins by value (descending)
bool CompareByValueDesc(const Coin& a, const Coin& b) {
    return a.GetValue() > b.GetValue();
}

// Compare coins by height (ascending - oldest first)
bool CompareByHeightAsc(const Coin& a, const Coin& b) {
    return a.nHeight < b.nHeight;
}

// Simple knapsack coin selection
CoinSelectionResult KnapsackSelection(const std::vector<Coin>& coins,
                                       const CoinSelectionOptions& options) {
    CoinSelectionResult result;

    if (coins.empty()) {
        result.error = "No coins available";
        return result;
    }

    // Sort by value descending
    std::vector<Coin> sortedCoins = coins;
    std::sort(sortedCoins.begin(), sortedCoins.end(), CompareByValueDesc);

    // Estimate fee for minimum transaction (1 input, 2 outputs - payment + change)
    CAmount estimatedFee = TransactionBuilder::EstimateFee(1, 2, options.feeRatePerKb);
    CAmount targetWithFee = options.targetValue + estimatedFee;

    // Try to find exact match first
    for (const auto& coin : sortedCoins) {
        if (coin.GetValue() == targetWithFee) {
            result.selected.push_back(coin);
            result.totalValue = coin.GetValue();
            result.fee = estimatedFee;
            result.change = 0;
            result.success = true;
            return result;
        }
    }

    // Greedy selection
    CAmount selectedValue = 0;
    for (const auto& coin : sortedCoins) {
        if (static_cast<int>(result.selected.size()) >= options.maxInputs) {
            break;
        }

        result.selected.push_back(coin);

        // SECURITY FIX: Check for overflow before accumulating coin value
        CAmount coinValue = coin.GetValue();
        if (!memory_safety::SafeAdd(selectedValue, coinValue, selectedValue)) {
            result.error = "Coin selection overflow";
            result.selected.clear();
            return result;
        }

        // Recalculate fee based on current input count
        estimatedFee = TransactionBuilder::EstimateFee(
            result.selected.size(), 2, options.feeRatePerKb);

        if (selectedValue >= options.targetValue + estimatedFee + options.minChange) {
            // We have enough with change
            result.totalValue = selectedValue;
            result.fee = estimatedFee;
            result.change = selectedValue - options.targetValue - estimatedFee;
            result.success = true;
            return result;
        }

        if (selectedValue >= options.targetValue + estimatedFee) {
            // We have enough without change (exact or dust change absorbed into fee)
            result.totalValue = selectedValue;
            result.fee = selectedValue - options.targetValue;
            result.change = 0;
            result.success = true;
            return result;
        }
    }

    result.error = "Insufficient funds";
    result.totalValue = selectedValue;
    return result;
}

// FIFO selection (oldest first)
CoinSelectionResult FIFOSelection(const std::vector<Coin>& coins,
                                   const CoinSelectionOptions& options) {
    CoinSelectionResult result;

    if (coins.empty()) {
        result.error = "No coins available";
        return result;
    }

    // Sort by height ascending (oldest first)
    std::vector<Coin> sortedCoins = coins;
    std::sort(sortedCoins.begin(), sortedCoins.end(), CompareByHeightAsc);

    CAmount selectedValue = 0;
    for (const auto& coin : sortedCoins) {
        if (static_cast<int>(result.selected.size()) >= options.maxInputs) {
            break;
        }

        result.selected.push_back(coin);

        // SECURITY FIX: Check for overflow before accumulating coin value
        CAmount coinValue = coin.GetValue();
        if (!memory_safety::SafeAdd(selectedValue, coinValue, selectedValue)) {
            result.error = "Coin selection overflow";
            result.selected.clear();
            return result;
        }

        CAmount estimatedFee = TransactionBuilder::EstimateFee(
            result.selected.size(), 2, options.feeRatePerKb);

        if (selectedValue >= options.targetValue + estimatedFee + options.minChange) {
            result.totalValue = selectedValue;
            result.fee = estimatedFee;
            result.change = selectedValue - options.targetValue - estimatedFee;
            result.success = true;
            return result;
        }

        if (selectedValue >= options.targetValue + estimatedFee) {
            result.totalValue = selectedValue;
            result.fee = selectedValue - options.targetValue;
            result.change = 0;
            result.success = true;
            return result;
        }
    }

    result.error = "Insufficient funds";
    result.totalValue = selectedValue;
    return result;
}

// Largest first selection
CoinSelectionResult LargestFirstSelection(const std::vector<Coin>& coins,
                                           const CoinSelectionOptions& options) {
    // Same as knapsack which already sorts by value descending
    return KnapsackSelection(coins, options);
}

} // anonymous namespace

CoinSelectionResult SelectCoins(const std::vector<Coin>& coins,
                                 const CoinSelectionOptions& options) {
    switch (options.algorithm) {
        case CoinSelectionAlgorithm::KNAPSACK:
        case CoinSelectionAlgorithm::BRANCH_AND_BOUND:
            // For now, branch and bound falls back to knapsack
            return KnapsackSelection(coins, options);

        case CoinSelectionAlgorithm::FIFO:
            return FIFOSelection(coins, options);

        case CoinSelectionAlgorithm::LARGEST_FIRST:
            return LargestFirstSelection(coins, options);
    }

    CoinSelectionResult result;
    result.error = "Unknown algorithm";
    return result;
}

// ============================================================================
// TransactionBuilder Implementation
// ============================================================================

size_t TransactionBuilder::EstimateSize(size_t numInputs, size_t numOutputs) {
    // Each input includes signature + pubkey for P2PKH
    size_t inputSize = INPUT_OVERHEAD + SIGNATURE_SIZE + PUBKEY_SIZE;

    return TX_OVERHEAD +
           (numInputs * inputSize) +
           (numOutputs * OUTPUT_OVERHEAD);
}

CAmount TransactionBuilder::EstimateFee(size_t numInputs, size_t numOutputs,
                                         CAmount feeRatePerKb) {
    size_t estimatedSize = EstimateSize(numInputs, numOutputs);

    // SECURITY FIX: Check for overflow before multiplication
    // Fee = size * rate / 1000 (rate is per KB)
    CAmount sizeAmount;
    if (!memory_safety::SafeCast(estimatedSize, sizeAmount)) {
        // Size too large - return max fee as safety measure
        return MAX_MONEY;
    }

    CAmount sizeTimesRate;
    if (!memory_safety::SafeMultiply(sizeAmount, feeRatePerKb, sizeTimesRate)) {
        // Overflow - return max fee as safety measure
        return MAX_MONEY;
    }

    CAmount fee = (sizeTimesRate + 999) / 1000;

    return fee;
}

bool TransactionBuilder::SignInput(CMutableTransaction& mtx, size_t inputIndex,
                                    const Coin& coin, const SigningProvider& provider) {
    if (inputIndex >= mtx.vin.size()) {
        return false;
    }

    // Extract destination from scriptPubKey
    CScript prevScript(coin.txout.scriptPubKey.begin(), coin.txout.scriptPubKey.end());
    CTxDestination dest;
    if (!ExtractDestination(prevScript, dest)) {
        return false;
    }

    // Only handle P2PKH for now
    if (!std::holds_alternative<CKeyID>(dest)) {
        return false;
    }

    const CKeyID& keyId = std::get<CKeyID>(dest);

    // Get the key
    auto keyOpt = provider.GetKey(keyId);
    if (!keyOpt) {
        return false;
    }

    const CKey& key = *keyOpt;

    // Get public key
    CPubKey pubkey = key.GetPubKey();
    if (!pubkey.IsValid()) {
        return false;
    }

    // SECURITY FIX: Use proper SignatureHash computation with SIGHASH_ALL,
    // input index, scriptCode, and amount commitment
    CTransaction txConst(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);
    uint256 sighash = SignatureHash(prevScript, txConst, static_cast<unsigned int>(inputIndex),
                                     SIGHASH_ALL, coin.txout.nValue);

    // Sign
    std::vector<uint8_t> signature;
    if (!key.Sign(sighash, signature)) {
        return false;
    }

    // SECURITY FIX: Validate signature size before use
    if (signature.size() != crypto::DILITHIUM5_SIGNATURE_SIZE) {
        return false;
    }

    // Build scriptSig: <signature> <pubkey>
    // For Dilithium, we push the signature and pubkey directly
    CScript scriptSig;
    scriptSig << signature;
    scriptSig << std::vector<uint8_t>(pubkey.begin(), pubkey.end());

    mtx.vin[inputIndex].scriptSig = std::vector<uint8_t>(scriptSig.begin(), scriptSig.end());

    return true;
}

TransactionBuildResult TransactionBuilder::Build(
    const std::vector<Recipient>& recipients,
    const std::vector<Coin>& coins,
    const SigningProvider& provider,
    const TransactionBuildOptions& options) {

    TransactionBuildResult result;

    if (recipients.empty()) {
        result.error = "No recipients";
        return result;
    }

    // Calculate total output value
    CAmount totalOutput = 0;
    for (const auto& recipient : recipients) {
        if (!IsValidDestination(recipient.destination)) {
            result.error = "Invalid recipient destination";
            return result;
        }
        if (recipient.amount <= 0) {
            result.error = "Invalid recipient amount";
            return result;
        }

        // SECURITY FIX: Check for overflow before accumulating recipient amounts
        CAmount newTotal;
        if (!memory_safety::SafeAdd(totalOutput, recipient.amount, newTotal)) {
            result.error = "Recipient amount overflow";
            return result;
        }
        // Also check against MAX_MONEY
        if (newTotal > MAX_MONEY) {
            result.error = "Total output exceeds maximum money";
            return result;
        }
        totalOutput = newTotal;
    }

    // Determine number of outputs (recipients + possible change)
    size_t numOutputs = recipients.size() + 1;  // +1 for potential change

    // Select coins
    CoinSelectionOptions selOptions;
    selOptions.targetValue = totalOutput;
    selOptions.feeRatePerKb = options.feeRatePerKb;

    CoinSelectionResult selection = SelectCoins(coins, selOptions);
    if (!selection.success) {
        result.error = selection.error;
        return result;
    }

    // Build the transaction
    CMutableTransaction mtx;
    mtx.nVersion = options.version;

    // Set locktime: use explicit value if provided, otherwise apply BIP 326
    if (options.lockTime != 0) {
        mtx.nLockTime = options.lockTime;
    } else if (options.useAntiFeeSnipping && options.currentHeight > 0) {
        // BIP 326: Anti-fee-sniping
        mtx.nLockTime = CalculateAntiFeeSnipingLockTime(options.currentHeight);
    } else {
        mtx.nLockTime = 0;
    }

    // Add inputs with appropriate sequence numbers
    for (const auto& coin : selection.selected) {
        CTxIn input(coin.outpoint);
        // If locktime is set, use sequence that enables it but disables RBF by default
        // 0xFFFFFFFE enables locktime, 0xFFFFFFFF disables it
        if (mtx.nLockTime > 0) {
            input.nSequence = 0xFFFFFFFE;  // Enable locktime
        }
        mtx.vin.push_back(std::move(input));
    }

    // Recalculate fee with exact input count
    CAmount fee = EstimateFee(selection.selected.size(), numOutputs, options.feeRatePerKb);

    // Calculate change
    CAmount change = selection.totalValue - totalOutput - fee;

    // Add recipient outputs
    for (const auto& recipient : recipients) {
        CScript scriptPubKey = GetScriptForDestination(recipient.destination);
        CAmount amount = recipient.amount;

        if (recipient.subtractFee) {
            amount -= fee / static_cast<CAmount>(recipients.size());
        }

        if (amount < DUST_THRESHOLD) {
            result.error = "Output amount below dust threshold";
            return result;
        }

        mtx.vout.emplace_back(amount, std::vector<uint8_t>(scriptPubKey.begin(), scriptPubKey.end()));
    }

    // Add change output if significant
    if (change >= DUST_THRESHOLD) {
        if (!IsValidDestination(options.changeAddress)) {
            result.error = "No change address specified";
            return result;
        }

        CScript changeScript = GetScriptForDestination(options.changeAddress);
        mtx.vout.emplace_back(change, std::vector<uint8_t>(changeScript.begin(), changeScript.end()));
    } else {
        // Absorb small change into fee
        fee += change;
        change = 0;
    }

    // Sign inputs
    if (options.sign) {
        for (size_t i = 0; i < mtx.vin.size(); i++) {
            if (!SignInput(mtx, i, selection.selected[i], provider)) {
                result.error = "Failed to sign input " + std::to_string(i);
                return result;
            }
        }
    }

    // Build result
    result.tx = MakeTransactionRef(mtx);
    result.fee = fee;
    result.totalIn = selection.totalValue;
    result.totalOut = totalOutput;
    result.usedCoins = std::move(selection.selected);
    result.success = true;

    return result;
}

// ============================================================================
// WalletUTXOSet Implementation
// ============================================================================

void WalletUTXOSet::AddCoin(const Coin& coin) {
    m_coins[coin.outpoint] = coin;
}

void WalletUTXOSet::SpendCoin(const COutPoint& outpoint) {
    m_coins.erase(outpoint);
}

std::optional<Coin> WalletUTXOSet::GetCoin(const COutPoint& outpoint) const {
    auto it = m_coins.find(outpoint);
    if (it != m_coins.end()) {
        return it->second;
    }
    return std::nullopt;
}

bool WalletUTXOSet::HaveCoin(const COutPoint& outpoint) const {
    return m_coins.count(outpoint) > 0;
}

std::vector<Coin> WalletUTXOSet::GetSpendableCoins(int currentHeight) const {
    std::vector<Coin> spendable;
    spendable.reserve(m_coins.size());

    for (const auto& [outpoint, coin] : m_coins) {
        if (coin.IsSpendable(currentHeight)) {
            spendable.push_back(coin);
        }
    }

    return spendable;
}

CAmount WalletUTXOSet::GetBalance(int currentHeight) const {
    CAmount balance = 0;

    for (const auto& [outpoint, coin] : m_coins) {
        if (coin.IsSpendable(currentHeight)) {
            balance += coin.GetValue();
        }
    }

    return balance;
}

CAmount WalletUTXOSet::GetImmatureBalance(int currentHeight) const {
    CAmount immature = 0;

    for (const auto& [outpoint, coin] : m_coins) {
        if (coin.fCoinBase && !coin.IsSpendable(currentHeight)) {
            immature += coin.GetValue();
        }
    }

    return immature;
}

} // namespace wallet
