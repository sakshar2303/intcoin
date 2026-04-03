# Package Relay and Validation

**Version**: 1.5.18
**Last Updated**: March 16, 2026

This document describes INTcoin's package relay system, including CPFP (Child Pays For Parent) support, package topology rules, and package feerate calculation. This implementation follows BIP331 design principles.

---

## Table of Contents

- [Overview](#overview)
- [Why Package Relay?](#why-package-relay)
- [Package Topology Rules](#package-topology-rules)
- [CPFP Support](#cpfp-support)
- [Package Feerate Calculation](#package-feerate-calculation)
- [Mempool Integration](#mempool-integration)
- [Block Template Generation](#block-template-generation)
- [P2P Protocol](#p2p-protocol)
- [Security Considerations](#security-considerations)

---

## Overview

Package relay allows multiple related transactions to be evaluated together for mempool admission. This enables:

- **CPFP**: A high-fee child transaction can pay for a low-fee parent
- **Transaction pinning resistance**: Prevents certain attacks that exploit fee-based policies
- **Better fee estimation**: Considers package economics, not just individual transactions

---

## Why Package Relay?

### The Problem

Without package relay, a transaction with insufficient fees cannot be "bumped" by spending its outputs:

```
┌─────────────────────────────────────────────────────────────┐
│ Scenario: Parent TX has 0.5 int/vB fee (below mempool min)  │
├─────────────────────────────────────────────────────────────┤
│                                                              │
│   Parent (0.5 int/vB)                                       │
│        │                                                     │
│        ▼                                                     │
│   Child (100 int/vB)                                        │
│                                                              │
│ Without package relay:                                       │
│   1. Parent rejected (fee too low)                          │
│   2. Child rejected (parent not in mempool)                 │
│   3. User stuck!                                             │
│                                                              │
│ With package relay:                                          │
│   1. Submit [Parent, Child] as package                       │
│   2. Package feerate = (total fees) / (total size)          │
│   3. If package feerate sufficient, accept both              │
└─────────────────────────────────────────────────────────────┘
```

### Use Cases

| Scenario | Package Relay Benefit |
|----------|----------------------|
| Lightning anchor outputs | Commitment TX can be fee-bumped |
| Stuck transactions | Add child to increase fee |
| Batched payments | Submit related TXs together |
| Contract protocols | Ensure atomic acceptance |

---

## Package Topology Rules

### Allowed Topologies

Packages must follow specific topology rules:

```
Allowed:
─────────────────────────────

1. Single transaction
   ┌──┐
   │TX│
   └──┘

2. Parent + Child (2 transactions)
   ┌──────┐
   │Parent│
   └───┬──┘
       │
   ┌───▼──┐
   │Child │
   └──────┘

3. Parent + Multiple Children
   ┌────────┐
   │ Parent │
   └──┬─┬─┬─┘
      │ │ │
   ┌──▼─▼─▼──┐
   │ Children │
   └─────────┘

4. Multiple Parents + Single Child
   ┌──────┐  ┌──────┐
   │Parent│  │Parent│
   └───┬──┘  └──┬───┘
       │       │
       └───┬───┘
       ┌───▼───┐
       │ Child │
       └───────┘
```

### Disallowed Topologies

```
NOT Allowed:
─────────────────────────────

1. Grandparent chains (depth > 2)
   ┌────────────┐
   │Grandparent │
   └─────┬──────┘
         │
   ┌─────▼──────┐
   │  Parent    │
   └─────┬──────┘
         │
   ┌─────▼──────┐
   │   Child    │  ← Would need package depth 3
   └────────────┘

2. Conflicting transactions
   ┌──────┐  ┌──────┐
   │ TX A │  │ TX B │  ← Both spend same input
   └──────┘  └──────┘

3. Circular dependencies
   ┌──────┐
   │ TX A │◄───┐
   └───┬──┘    │
       │       │
   ┌───▼──┐    │
   │ TX B │────┘
   └──────┘
```

### Validation Rules

```cpp
enum class PackageValidationResult {
    VALID,
    INVALID_EMPTY,              // Empty package
    INVALID_TOO_LARGE,          // Exceeds max package count
    INVALID_DUPLICATE,          // Duplicate transactions
    INVALID_TOPOLOGY,           // Invalid topology (cycles, depth)
    INVALID_CONFLICTING,        // Conflicting inputs
    INVALID_MISSING_INPUTS,     // Missing parent
};

PackageValidationResult ValidatePackage(const Package& package) {
    if (package.empty()) return INVALID_EMPTY;
    if (package.size() > MAX_PACKAGE_COUNT) return INVALID_TOO_LARGE;

    // Check for duplicates
    std::set<uint256> txids;
    for (const auto& tx : package) {
        if (!txids.insert(tx->GetHash()).second) {
            return INVALID_DUPLICATE;
        }
    }

    // Topological sort to detect cycles
    if (!IsTopologicallySorted(package)) {
        return INVALID_TOPOLOGY;
    }

    // Check depth constraint
    if (GetPackageDepth(package) > MAX_PACKAGE_DEPTH) {
        return INVALID_TOPOLOGY;
    }

    return VALID;
}
```

### Constants

| Constant | Value | Purpose |
|----------|-------|---------|
| `MAX_PACKAGE_COUNT` | 25 | Maximum transactions in package |
| `MAX_PACKAGE_DEPTH` | 2 | Maximum ancestor depth |
| `MAX_PACKAGE_WEIGHT` | 404,000 | Maximum total weight (101 kWU * 4) |

---

## CPFP Support

### Child Pays For Parent

CPFP allows a child transaction to increase the effective feerate of its parent:

```
Parent: 1000 bytes, 500 base unit fee (0.5 int/vB)
Child:  200 bytes, 2000 base unit fee (10 int/vB)
──────────────────────────────────────────────
Package: 1200 bytes, 2500 base unit fee (2.08 int/vB)
```

### Ancestor Feerate Calculation

For mining selection, we use ancestor feerate:

```cpp
struct TxEntry {
    size_t nAncestorCount{1};   // Including self
    size_t nAncestorWeight{0};  // Total ancestor weight
    CAmount nAncestorFee{0};    // Total ancestor fees

    FeePerWeight GetAncestorFeePerWeight() const {
        return FeePerWeight(nAncestorFee, nAncestorWeight);
    }
};
```

### Updating Ancestor State

When a transaction enters the mempool:

```cpp
void UpdateAncestors(MempoolEntry* entry) {
    // Start with own values
    entry->nAncestorCount = 1;
    entry->nAncestorWeight = entry->GetTxWeight();
    entry->nAncestorFee = entry->GetFee();

    // Add parent contributions
    for (const auto* parent : entry->GetParents()) {
        entry->nAncestorCount += parent->GetAncestorCount();
        entry->nAncestorWeight += parent->GetAncestorWeight();
        entry->nAncestorFee += parent->GetAncestorFee();
    }
}
```

### Descendant Updates

When a new transaction enters, update all descendants:

```cpp
void UpdateDescendantState(MempoolEntry* entry,
                           int64_t countDelta,
                           int64_t sizeDelta,
                           CAmount feeDelta) {
    // Update this entry
    entry->m_descendant_count += countDelta;
    entry->m_descendant_size += sizeDelta;
    entry->m_descendant_fee += feeDelta;

    // Propagate to children
    for (auto* child : entry->GetChildren()) {
        UpdateDescendantState(child, countDelta, sizeDelta, feeDelta);
    }
}
```

---

## Package Feerate Calculation

### Individual vs Package Feerate

```cpp
// Individual feerate
double TxFeeRate(const CTransaction& tx, CAmount fee) {
    return fee / GetVirtualSize(tx);
}

// Package feerate (sum of all fees / sum of all sizes)
double PackageFeeRate(const Package& package, const std::vector<CAmount>& fees) {
    CAmount totalFee = 0;
    size_t totalWeight = 0;

    for (size_t i = 0; i < package.size(); ++i) {
        totalFee += fees[i];
        totalWeight += GetTransactionWeight(*package[i]);
    }

    size_t totalVSize = (totalWeight + 3) / 4;
    return static_cast<double>(totalFee) / totalVSize;
}
```

### Mining Selection with Package Feerates

The block template generator considers package feerates:

```cpp
// Sort mempool entries by ancestor feerate for mining
struct CompareAncestorFeeRate {
    bool operator()(const MempoolEntry* a, const MempoolEntry* b) const {
        FeePerWeight aRate = a->GetAncestorFeePerWeight();
        FeePerWeight bRate = b->GetAncestorFeePerWeight();
        return aRate > bRate;  // Higher feerate first
    }
};
```

---

## Mempool Integration

### Package Acceptance Flow

```
┌─────────────────────────────────────────────────────────────┐
│                  SubmitPackage(package)                      │
├─────────────────────────────────────────────────────────────┤
│  1. Validate package topology                                │
│  2. For each TX in topological order:                       │
│     a. Check if already in mempool → skip                   │
│     b. Validate TX (signatures, scripts)                    │
│     c. Check if inputs available (mempool + package)        │
│  3. Calculate package feerate                                │
│  4. Check against mempool minimum feerate                    │
│  5. If acceptable, add all TXs to mempool                   │
│  6. Update ancestor/descendant state                         │
└─────────────────────────────────────────────────────────────┘
```

### Ancestor/Descendant Limits

Packages must respect ancestor and descendant limits:

```cpp
struct MempoolLimits {
    size_t max_ancestors{25};
    size_t max_descendants{25};
    size_t max_ancestor_size{101 * 1024};    // 101 KB
    size_t max_descendant_size{101 * 1024};  // 101 KB
};
```

### Limit Checking

```cpp
bool CheckAncestorLimits(const CTransaction& tx, std::string& error) {
    size_t ancestorCount = 0;
    size_t ancestorSize = 0;

    // Count ancestors through inputs
    for (const auto& input : tx.vin) {
        auto* parent = mempool.GetEntry(input.prevout.hash);
        if (parent) {
            ancestorCount += parent->GetAncestorCount();
            ancestorSize += parent->GetAncestorSize();
        }
    }

    if (ancestorCount + 1 > m_limits.max_ancestors) {
        error = "too many ancestors";
        return false;
    }

    if (ancestorSize + GetTxSize(tx) > m_limits.max_ancestor_size) {
        error = "ancestor size limit exceeded";
        return false;
    }

    return true;
}
```

---

## Block Template Generation

### Package-Aware Selection

The block assembler uses ancestor feerate for selection:

```cpp
std::vector<TxEntry> GetBlockTemplate(size_t maxWeight) {
    std::vector<TxEntry> selected;
    size_t currentWeight = 0;

    // Priority queue by ancestor feerate
    auto cmp = [](const TxEntry& a, const TxEntry& b) {
        return a.GetAncestorFeePerWeight() < b.GetAncestorFeePerWeight();
    };
    std::priority_queue<TxEntry, std::vector<TxEntry>, decltype(cmp)> queue(cmp);

    // Fill queue with mempool entries
    for (const auto& entry : mempool) {
        queue.push(entry);
    }

    while (!queue.empty() && currentWeight < maxWeight) {
        TxEntry entry = queue.top();
        queue.pop();

        // Skip if already included (as ancestor of something else)
        if (IsSelected(entry)) continue;

        // Include all ancestors first
        for (const auto* ancestor : GetAncestors(entry)) {
            if (!IsSelected(ancestor)) {
                selected.push_back(*ancestor);
                currentWeight += ancestor->GetTxWeight();
            }
        }

        // Include this transaction
        selected.push_back(entry);
        currentWeight += entry.GetTxWeight();
    }

    return selected;
}
```

### Package Feerate Tracking

The block template includes package feerates for GBT clients:

```cpp
class BlockTemplate {
    // Package fee rates in selection order
    std::vector<FeePerVSize> m_package_feerates;
};
```

---

## P2P Protocol

### Package Messages (BIP331)

| Message | Direction | Description |
|---------|-----------|-------------|
| `sendpackages` | Both | Negotiate package relay |
| `ancpkginfo` | Response | Ancestor package info |
| `getpkgtxns` | Request | Request package transactions |
| `pkgtxns` | Response | Package transactions |

### Protocol Flow

```
┌─────────┐                              ┌─────────┐
│  Node A │                              │  Node B │
└────┬────┘                              └────┬────┘
     │         sendpackages                   │
     │ ──────────────────────────────────────>│
     │         sendpackages                   │
     │ <──────────────────────────────────────│
     │                                        │
     │ (Later, A receives low-fee TX)         │
     │                                        │
     │         inv(TX)                        │
     │ ──────────────────────────────────────>│
     │         getpkgtxns(TX)                 │
     │ <──────────────────────────────────────│
     │         pkgtxns([Parent, TX])          │
     │ ──────────────────────────────────────>│
```

---

## Security Considerations

### Package Pinning Attacks

An attacker might try to "pin" a package with a large, low-fee descendant:

```
Victim's TX (needs CPFP)
        │
        ▼
Attacker's TX (large, low fee)
        │
        ▼
Attacker's TX (large, low fee)
        ...
```

**Mitigation**: Replacement rules consider package feerate, not just individual.

### Resource Exhaustion

Validating large packages is expensive:

| Protection | Mechanism |
|------------|-----------|
| Max package count | 25 transactions |
| Max package weight | 404,000 WU |
| Rate limiting | Per-peer package submission limits |
| CPU limits | Timeout on validation |

### DoS via Invalid Packages

Attackers could submit invalid packages to waste validation time:

```cpp
// Quick rejection checks before full validation
bool QuickRejectPackage(const Package& package) {
    // Size check
    if (package.size() > MAX_PACKAGE_COUNT) return true;

    // Duplicate check (O(n))
    std::unordered_set<uint256> seen;
    for (const auto& tx : package) {
        if (!seen.insert(tx->GetHash()).second) return true;
    }

    // Already in mempool check
    for (const auto& tx : package) {
        if (mempool.Exists(tx->GetHash())) continue;  // OK to resubmit
    }

    return false;
}
```

---

## Implementation Files

- `/src/mempool/mempool.h` - Mempool with ancestor/descendant tracking
- `/src/mining/block_template.h` - Package-aware block assembly
- `/src/node/netprocessing.cpp` - Package relay protocol

---

## See Also

- [MEMPOOL.md](MEMPOOL.md) - Mempool details
- [transaction-relay.md](transaction-relay.md) - Transaction propagation
- [MINING.md](MINING.md) - Block template generation
