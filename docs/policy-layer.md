# Policy Layer

This document describes the policy modules in `src/policy/` that implement transaction acceptance and relay policies.

## CFeeRate: Transaction Fee Rate

**Header:** `src/policy/feerate.h`
**Implementation:** `src/policy/feerate.cpp`

### Overview

`CFeeRate` represents a fee rate in base units per kilobyte (base/kB) or base units per kvB (virtual kilobytes). It provides a simple interface for fee calculations and comparisons.

Note: INTcoin's base unit is 1/10000 INT (COIN = 10000), not "satoshi". Code comments may use "sat" as shorthand for "base unit".

### Key Features

- **Constructor from fee and size**: Computes base/kB automatically
- **Safe fee calculation**: `GetFee(size_t)` with rounding modes
- **Comparison operators**: Full ordering support
- **String representation**: Human-readable format

### Usage

```cpp
#include <policy/feerate.h>

// Create from base units per kB
policy::CFeeRate rate(1000);  // 1000 base units/kB

// Create from fee and size (auto-computes rate)
policy::CFeeRate rate2(500, 250);  // 500 base units for 250 bytes = 2000 base units/kB

// Calculate fee for a transaction size
CAmount fee = rate.GetFee(1000);  // Fee for 1000 byte tx

// Comparison
if (rate < rate2) {
    // rate has lower feerate
}

// Display
std::string str = rate.ToString();  // "1000.00 base/kB"
```

### Constants

```cpp
// Minimum relay fee rate (1 base unit/vB = 1000 base units/kB)
static const policy::CFeeRate MIN_RELAY_TX_FEE(1000);

// Dust relay fee rate
static const policy::CFeeRate DUST_RELAY_TX_FEE(3000);

// Incremental relay fee (for RBF)
static const policy::CFeeRate INCREMENTAL_RELAY_FEE(1000);
```

---

## Replace-by-Fee (RBF) Policy

**Header:** `src/policy/rbf.h`
**Implementation:** `src/policy/rbf.cpp`

### Overview

Implements BIP125 Replace-by-Fee policy, allowing unconfirmed transactions to be replaced by higher-fee versions.

### BIP125 Rules Implemented

1. **Signaling**: Original transaction must signal replaceability (nSequence < 0xfffffffe)
2. **Fee increase**: Replacement must pay higher absolute fees
3. **Feerate increase**: Replacement must have higher feerate
4. **No new unconfirmed inputs**: Replacement cannot add new unconfirmed parents
5. **Descendant limit**: Limited number of transactions can be replaced (MAX_REPLACEMENT_CANDIDATES = 100)
6. **Incremental fee**: Must pay for its own bandwidth at the incremental relay fee rate

### Transaction States

```cpp
enum class RBFTransactionState {
    UNKNOWN,           // Not in mempool, doesn't signal
    REPLACEABLE_BIP125, // This tx or ancestor signals replaceability
    FINAL              // Not replaceable
};
```

### Key Functions

```cpp
#include <policy/rbf.h>

// Check if a transaction is replaceable
RBFTransactionState state = policy::IsRBFOptIn(tx, mempool);

// Get all transactions that would be replaced
std::optional<std::string> error = policy::GetEntriesForConflicts(
    replacementTx, mempool, directConflicts, allConflicts);

// Check that replacement doesn't spend ancestors being replaced
error = policy::EntriesAndTxidsDisjoint(ancestors, conflicts, txid);

// Verify fee requirements
error = policy::PaysForRBF(
    originalFees,      // Total fees of replaced txs
    replacementFees,   // Fee of replacement
    replacementVSize,  // Virtual size of replacement
    relayFeeRate,      // Incremental relay fee
    txid);

// Diagram check for RBF (cluster mempool)
auto result = policy::ImprovesFeerateDiagram(changeset);
```

### Example: RBF Validation

```cpp
// Check if replacement is valid
bool ValidateReplacement(const CTransaction& replacement,
                         const CTxMemPool& mempool) {
    // 1. Find conflicting transactions
    CTxMemPool::setEntries conflicts;
    for (const auto& input : replacement.vin) {
        auto it = mempool.GetByPrevout(input.prevout);
        if (it) conflicts.insert(it);
    }

    // 2. Check RBF signaling
    for (const auto& entry : conflicts) {
        auto state = policy::IsRBFOptIn(entry->GetTx(), mempool);
        if (state != RBFTransactionState::REPLACEABLE_BIP125) {
            return false;  // Not replaceable
        }
    }

    // 3. Get all descendants that will be evicted
    CTxMemPool::setEntries allConflicts;
    auto error = policy::GetEntriesForConflicts(
        replacement, mempool, conflicts, allConflicts);
    if (error) return false;

    // 4. Calculate fees
    CAmount originalFees = 0;
    for (const auto& entry : allConflicts) {
        originalFees += entry->GetFee();
    }

    // 5. Check fee requirements
    error = policy::PaysForRBF(
        originalFees,
        replacement.GetFee(),
        replacement.GetVirtualSize(),
        CFeeRate(1000),  // incremental relay fee
        replacement.GetHash());

    return !error.has_value();
}
```

### Diagram Check (Cluster Mempool)

For advanced RBF validation with cluster mempool:

```cpp
// Create a changeset describing the replacement
auto changeset = mempool.CreateChangeSet();
for (const auto& evict : allConflicts) {
    changeset->StageRemoval(evict);
}
changeset->StageAddition(replacementEntry);

// Check if the feerate diagram improves
auto result = policy::ImprovesFeerateDiagram(changeset);
if (result) {
    // result->first: DiagramCheckError enum
    // result->second: Error message
    return false;
}
// Replacement improves the diagram
```

---

## Policy Constants

```cpp
namespace policy {

// Maximum number of replaced transactions
static constexpr uint32_t MAX_REPLACEMENT_CANDIDATES = 100;

// Standard transaction version
static constexpr int32_t TX_VERSION = 2;

// Maximum transaction weight (virtual size * 4)
static constexpr uint32_t MAX_STANDARD_TX_WEIGHT = 400000;

// Maximum number of sigops
static constexpr uint32_t MAX_STANDARD_TX_SIGOPS = 4000;

} // namespace policy
```

---

## Best Practices

1. **Always check RBF state before accepting replacement**
2. **Verify fee increase covers bandwidth cost**
3. **Use diagram check for complex replacement scenarios**
4. **Respect MAX_REPLACEMENT_CANDIDATES to prevent DoS**
5. **Handle partial errors gracefully** - some checks may pass while others fail
