# Coin Selection Algorithms

**Version**: 1.5.18
**Last Updated**: March 16, 2026

This document describes the coin selection algorithms used by INTcoin wallets to choose which UTXOs to spend when creating transactions.

---

## Table of Contents

- [Overview](#overview)
- [The Coin Selection Problem](#the-coin-selection-problem)
- [Available Algorithms](#available-algorithms)
- [Branch and Bound](#branch-and-bound)
- [Knapsack Solver](#knapsack-solver)
- [Single Random Draw](#single-random-draw)
- [CoinGrinder](#coingrinder)
- [Waste Metric](#waste-metric)
- [Algorithm Selection Guide](#algorithm-selection-guide)
- [Usage Examples](#usage-examples)
- [Configuration](#configuration)

---

## Overview

Coin selection is the process of choosing which unspent transaction outputs (UTXOs) to use as inputs when creating a new transaction. Good coin selection:

- **Minimizes fees**: Uses fewer or smaller inputs
- **Reduces future costs**: Avoids creating dust outputs
- **Preserves privacy**: Doesn't link unrelated coins unnecessarily
- **Manages UTXO set**: Consolidates coins when fees are low

---

## The Coin Selection Problem

### Input

- Available UTXOs with their values
- Target amount to send
- Current fee rate (base units/vB)
- Change output requirements

### Output

- Selected UTXOs (inputs)
- Fee amount
- Change amount (if any)

### Constraints

1. **Sum of inputs >= target + fee**
2. **Change >= dust threshold** (or no change at all)
3. **Minimize total cost** (current fee + future fee to spend change)

### Example

```
Available UTXOs:
  - 0.5 INT (5000 base units)
  - 0.3 INT (3000 base units)
  - 0.2 INT (2000 base units)
  - 0.1 INT (1000 base units)

Target: 0.4 INT (4000 base units)
Fee Rate: 10 base units/vB

Possible selections:
  A: [0.5] = 5000 → fee ~320, change ~680
  B: [0.3, 0.2] = 5000 → fee ~480, change ~520
  C: [0.5, 0.1] = 6000 → fee ~480, change ~1520

Best: Selection A (lowest fee)
```

---

## Available Algorithms

INTcoin supports multiple coin selection algorithms at two levels:

**Transaction builder level** (`CoinSelectionAlgorithm` in `txbuilder.h`):

| Algorithm | Best For | Time Complexity |
|-----------|----------|-----------------|
| Branch and Bound | Optimal solution, avoiding change | O(2^n) worst case |
| Knapsack | General purpose, fast | O(n log n) |
| FIFO | Using oldest coins first | O(n log n) |
| Largest First | Quick consolidation | O(n log n) |

**Lower-level coin selection** (`SelectionAlgorithm` in `coinselection.h`), used internally:

| Algorithm | Best For | Time Complexity |
|-----------|----------|-----------------|
| Single Random Draw (SRD) | Privacy, fee estimation | O(n) |
| CoinGrinder (CG) | Minimizing input weight | O(n log n) |
| Knapsack | General purpose with randomization | O(n log n) |

---

## Branch and Bound

### Algorithm

Branch and Bound searches for an exact match (no change output needed) by exploring the space of possible selections:

```
BranchAndBound(coins, target, depth=0):
    if current_sum == target:
        return current_selection  # Exact match!

    if current_sum > target:
        return FAIL  # Overshot

    if depth >= max_depth or remaining_coins empty:
        return FAIL  # No solution in this branch

    # Try including next coin
    include = BranchAndBound(coins[1:], target, depth+1)
    if include != FAIL:
        return include

    # Try excluding next coin
    exclude = BranchAndBound(coins[1:], target, depth+1)
    return exclude
```

### Characteristics

| Property | Value |
|----------|-------|
| Optimal | Yes (finds exact matches) |
| Time Complexity | O(2^n) worst case, practical with pruning |
| Best Case | Exact match found early |
| Worst Case | No exact match exists |

### When to Use

- Fee rates are high (avoiding change saves fee)
- UTXO set has good coverage of values
- Transaction value allows exact matching

### Implementation

```cpp
CoinSelectionResult BranchAndBound(
    const std::vector<Coin>& coins,
    CAmount target,
    CAmount feePerInput)
{
    // Sort coins by effective value (value - fee to spend)
    auto sortedCoins = coins;
    std::sort(sortedCoins.begin(), sortedCoins.end(),
        [feePerInput](const Coin& a, const Coin& b) {
            return (a.value - feePerInput) > (b.value - feePerInput);
        });

    // Search for exact match within tolerance
    CAmount tolerance = 3 * feePerInput;  // Allow small overpayment

    std::vector<bool> selection(coins.size(), false);
    CAmount currentSum = 0;

    // Recursive search with pruning...
}
```

---

## Knapsack Solver

### Algorithm

The knapsack solver uses a greedy approach with randomization:

1. Sort coins by value (descending)
2. Add coins until target is reached
3. If overshoot, try removing coins to get closer
4. Repeat with different random orderings

### Characteristics

| Property | Value |
|----------|-------|
| Optimal | No (heuristic) |
| Time Complexity | O(n log n) |
| Change Output | Usually produces change |
| Reliability | Very high success rate |

### Implementation

```cpp
CoinSelectionResult KnapsackSelection(
    const std::vector<Coin>& coins,
    const CoinSelectionOptions& options)
{
    CoinSelectionResult result;

    // Sort by value descending
    std::vector<Coin> sortedCoins = coins;
    std::sort(sortedCoins.begin(), sortedCoins.end(),
        [](const Coin& a, const Coin& b) {
            return a.GetValue() > b.GetValue();
        });

    // Greedy selection
    CAmount selectedValue = 0;
    for (const auto& coin : sortedCoins) {
        result.selected.push_back(coin);
        selectedValue += coin.GetValue();

        CAmount fee = EstimateFee(result.selected.size(), 2, options.feeRatePerKb);

        if (selectedValue >= options.targetValue + fee + options.minChange) {
            // Success with change
            result.totalValue = selectedValue;
            result.fee = fee;
            result.change = selectedValue - options.targetValue - fee;
            result.success = true;
            return result;
        }
    }

    result.error = "Insufficient funds";
    return result;
}
```

---

## Single Random Draw

### Algorithm

Single Random Draw (SRD) randomly selects coins until the target is met:

1. Shuffle all available coins
2. Add coins in random order until target is reached
3. Accept the result (don't optimize)

### Characteristics

| Property | Value |
|----------|-------|
| Optimal | No |
| Time Complexity | O(n) |
| Privacy | Better (unpredictable selection) |
| Fee Efficiency | Variable |

### When to Use

- Privacy is a priority
- Fee estimation (average case analysis)
- Large UTXO sets where optimization is slow

### Implementation

```cpp
CoinSelectionResult SingleRandomDraw(
    const std::vector<Coin>& coins,
    CAmount target,
    std::mt19937& rng)
{
    std::vector<Coin> shuffled = coins;
    std::shuffle(shuffled.begin(), shuffled.end(), rng);

    CoinSelectionResult result;
    CAmount sum = 0;

    for (const auto& coin : shuffled) {
        result.selected.push_back(coin);
        sum += coin.GetValue();

        if (sum >= target + EstimateFee(result.selected.size(), 2)) {
            result.success = true;
            result.totalValue = sum;
            break;
        }
    }

    return result;
}
```

---

## CoinGrinder

### Algorithm

CoinGrinder minimizes the total input weight (size), producing smaller transactions:

1. Calculate effective value for each coin (value - cost to spend)
2. Sort by effective value per weight unit
3. Select coins with best value-to-weight ratio

### Characteristics

| Property | Value |
|----------|-------|
| Optimal | For minimizing weight |
| Time Complexity | O(n log n) |
| Fee Efficiency | Very high |
| Change Output | Usually produces change |

### When to Use

- Fee rates are high
- Minimizing transaction size is important
- UTXO consolidation is not a priority

### Effective Value Calculation

```cpp
CAmount EffectiveValue(const Coin& coin, CAmount feePerInputByte) {
    // Size of input spending this coin
    size_t inputSize = INPUT_OVERHEAD + SIGNATURE_SIZE + PUBKEY_SIZE;
    CAmount costToSpend = feePerInputByte * inputSize;

    return coin.GetValue() - costToSpend;
}
```

---

## Waste Metric

### Definition

The waste metric quantifies how "wasteful" a coin selection is, considering both current and future costs:

```
Waste = InputCost - TargetValue + ChangeCost + ExcessValue
```

Where:
- **InputCost**: Fee to spend selected inputs at current rate
- **ChangeCost**: Fee to spend change output in future
- **ExcessValue**: Value above target (extra fee paid)

### Components

| Component | Formula |
|-----------|---------|
| Input Fee | `numInputs * inputSize * currentFeeRate` |
| Change Fee | `changeOutputSize * futureMedianFeeRate` |
| Excess | `totalInput - target - inputFee - change` |

### Long-Term Fee Rate

The waste metric uses an estimated long-term fee rate for change cost:

```cpp
// Estimate future fee rate as median of recent blocks
CAmount longTermFeeRate = GetMedianFeeRate(100);  // Past 100 blocks

CAmount waste = CalculateWaste(
    selection,
    currentFeeRate,
    longTermFeeRate,
    target
);
```

### Minimizing Waste

```cpp
CoinSelectionResult SelectWithMinimalWaste(
    const std::vector<Coin>& coins,
    CAmount target,
    CAmount currentFeeRate,
    CAmount longTermFeeRate)
{
    // Try multiple algorithms
    auto bnb = BranchAndBound(coins, target);
    auto knapsack = KnapsackSelection(coins, target);
    auto srd = SingleRandomDraw(coins, target);

    // Calculate waste for each
    CAmount wastebnb = CalculateWaste(bnb, currentFeeRate, longTermFeeRate);
    CAmount wasteKnap = CalculateWaste(knapsack, currentFeeRate, longTermFeeRate);
    CAmount wasteSrd = CalculateWaste(srd, currentFeeRate, longTermFeeRate);

    // Return selection with lowest waste
    if (wastebnb <= wasteKnap && wastebnb <= wasteSrd) return bnb;
    if (wasteKnap <= wasteSrd) return knapsack;
    return srd;
}
```

---

## Algorithm Selection Guide

### By Fee Environment

| Fee Level | Recommended Algorithm |
|-----------|----------------------|
| Very Low (<1 base units/vB) | Knapsack (consolidate UTXOs) |
| Low (1-10 base units/vB) | CoinGrinder or Knapsack |
| Medium (10-50 base units/vB) | Branch and Bound first, then Knapsack |
| High (>50 base units/vB) | Branch and Bound (avoid change) |

### By Use Case

| Use Case | Recommended Algorithm |
|----------|----------------------|
| Regular payments | Knapsack |
| Privacy-focused | Single Random Draw |
| Fee-sensitive | Branch and Bound |
| UTXO management | Largest First (consolidate) |
| Oldest coins first | FIFO |

### By UTXO Set

| UTXO Set Characteristics | Recommendation |
|--------------------------|----------------|
| Few large UTXOs | Knapsack |
| Many small UTXOs | CoinGrinder |
| Diverse values | Branch and Bound |
| All similar values | Single Random Draw |

---

## Usage Examples

### Basic Coin Selection

```cpp
#include <wallet/txbuilder.h>

// Get available coins
std::vector<wallet::Coin> coins = wallet.GetSpendableCoins(currentHeight);

// Configure selection
wallet::CoinSelectionOptions options;
options.targetValue = 100000;  // 10 INT in base units (COIN = 10000)
options.feeRatePerKb = DEFAULT_FEE_PER_KB;
options.minChange = DUST_THRESHOLD;
options.algorithm = wallet::CoinSelectionAlgorithm::KNAPSACK;

// Select coins
wallet::CoinSelectionResult result = wallet::SelectCoins(coins, options);

if (result.success) {
    std::cout << "Selected " << result.selected.size() << " coins" << std::endl;
    std::cout << "Total value: " << result.totalValue << std::endl;
    std::cout << "Fee: " << result.fee << std::endl;
    std::cout << "Change: " << result.change << std::endl;
}
```

### Building Complete Transaction

```cpp
#include <wallet/txbuilder.h>

// Define recipients
std::vector<wallet::Recipient> recipients;
recipients.emplace_back(destAddress, 100000);  // 10 INT

// Get coins and provider
auto coins = wallet.GetSpendableCoins(height);
const wallet::SigningProvider& provider = wallet.GetSigningProvider();

// Build options
wallet::TransactionBuildOptions buildOpts;
buildOpts.feeRatePerKb = 10000;  // 1 INT per KB
buildOpts.changeAddress = wallet.GetNewChangeAddress();
buildOpts.sign = true;

// Build transaction
auto result = wallet::TransactionBuilder::Build(
    recipients, coins, provider, buildOpts);

if (result.success) {
    // Broadcast transaction
    BroadcastTransaction(result.tx);
}
```

### Selecting Algorithm Dynamically

```cpp
wallet::CoinSelectionAlgorithm ChooseAlgorithm(
    CAmount feeRate,
    size_t utxoCount,
    bool privacyPriority)
{
    if (feeRate > 50 * COIN / 1000) {  // High fees
        return wallet::CoinSelectionAlgorithm::BRANCH_AND_BOUND;
    }

    if (utxoCount > 1000) {  // Large UTXO set
        return wallet::CoinSelectionAlgorithm::LARGEST_FIRST;
    }

    return wallet::CoinSelectionAlgorithm::KNAPSACK;
}
```

---

## Configuration

### Wallet Configuration

```bash
# Set default coin selection algorithm
intcoind -coinselection=knapsack  # or bnb, srd, coingrinder

# Avoid partial spends (group by address)
intcoind -avoidpartialspends=1

# Minimum change output value
intcoind -minchange=10000
```

### RPC Options

```bash
# Send with specific coin selection
intcoin-cli sendtoaddress "addr" 10 "" "" false true "ECONOMICAL"
# Last parameter: ECONOMICAL (Branch and Bound) or CONSERVATIVE (Knapsack)
```

---

## Implementation Files

- `/src/wallet/txbuilder.h` - Coin selection interface
- `/src/wallet/txbuilder.cpp` - Algorithm implementations
- `/src/wallet/wallet.cpp` - Wallet integration

---

## See Also

- [WALLET.md](WALLET.md) - Wallet documentation
- [transaction-relay.md](transaction-relay.md) - Transaction propagation
- [MEMPOOL.md](MEMPOOL.md) - Fee estimation
