# Merkle Tree and Proofs

**Version**: 1.5.18
**Last Updated**: March 16, 2026

This document describes INTcoin's merkle tree implementation, including the CVE-2012-2459 vulnerability fix and merkle path computation for SPV clients.

---

## Table of Contents

- [Overview](#overview)
- [Merkle Tree Structure](#merkle-tree-structure)
- [CVE-2012-2459 Vulnerability](#cve-2012-2459-vulnerability)
- [Merkle Root Computation](#merkle-root-computation)
- [Merkle Path for SPV](#merkle-path-for-spv)
- [Usage Examples](#usage-examples)
- [Security Considerations](#security-considerations)

---

## Overview

A merkle tree is a binary tree of hashes that allows efficient verification of data integrity. In INTcoin:

- **Block Header**: Contains the merkle root of all transactions
- **SPV Clients**: Use merkle paths to verify transaction inclusion
- **Compact Blocks**: Use partial merkle trees for efficient relay

---

## Merkle Tree Structure

### Construction

```
Level 0 (Leaves):   H(Tx0)   H(Tx1)   H(Tx2)   H(Tx3)
                       \       /           \       /
Level 1:              H(01)              H(23)
                          \               /
Level 2 (Root):         MerkleRoot
```

Each internal node is computed as:

```
Parent = SHA3-256(LeftChild || RightChild)
```

### Odd Number of Transactions

When a level has an odd number of nodes, the last node is duplicated:

```
Level 0:   H(Tx0)   H(Tx1)   H(Tx2)
                \     /         |
Level 1:      H(01)        H(22)  <- Tx2 hashed with itself
                  \         /
Level 2:        MerkleRoot
```

---

## CVE-2012-2459 Vulnerability

### The Problem

The original merkle tree implementation had a critical vulnerability: different transaction lists could produce the same merkle root.

**Attack Scenario**:

1. Block A contains transactions: `[Tx0, Tx1, Tx2]`
2. Attacker creates Block A': `[Tx0, Tx1, Tx2, Tx2]` (duplicate last tx)
3. Both blocks produce the **same merkle root**

**Why This Happens**:

With 3 transactions:
```
Level 0:   H(Tx0)   H(Tx1)   H(Tx2)   H(Tx2)  <- duplicated
Level 1:      H(01)              H(22)
Level 2:           MerkleRoot
```

With 4 transactions (Tx3 = Tx2):
```
Level 0:   H(Tx0)   H(Tx1)   H(Tx2)   H(Tx2)  <- same as above!
Level 1:      H(01)              H(22)
Level 2:           MerkleRoot                  <- SAME ROOT!
```

### The Impact

An attacker could:
1. Create a valid block with unique transactions
2. Craft a malformed version with duplicate transactions
3. Both versions have the same merkle root
4. Nodes might reject the malformed block but cache the root
5. Valid block is then also rejected (hash already seen)

### The Fix

INTcoin detects merkle tree mutations during root computation:

```cpp
uint256 ComputeMerkleRoot(std::vector<uint256> hashes, bool* mutated = nullptr) {
    if (hashes.empty()) {
        return uint256{};
    }

    while (hashes.size() > 1) {
        // Detect mutation: last two hashes are identical
        if (hashes.size() % 2 != 0) {
            if (mutated && hashes.back() == hashes[hashes.size() - 2]) {
                *mutated = true;
            }
            hashes.push_back(hashes.back());
        }

        // Check for identical pairs before hashing
        for (size_t i = 0; i < hashes.size(); i += 2) {
            if (mutated && hashes[i] == hashes[i + 1] && i + 2 >= hashes.size()) {
                *mutated = true;
            }
        }

        // Compute next level...
    }

    return hashes[0];
}
```

### Consensus Rule

Blocks with merkle tree mutations are **invalid**:

```cpp
bool CheckBlock(const CBlock& block, BlockValidationState& state) {
    bool mutated = false;
    uint256 computedRoot = BlockMerkleRoot(block, &mutated);

    if (mutated) {
        return state.Invalid(
            BlockValidationResult::BLOCK_MUTATED,
            "bad-merkle-mutation",
            "merkle tree mutation detected"
        );
    }

    // Continue validation...
}
```

---

## Merkle Root Computation

### Block Merkle Root

```cpp
#include <primitives/block.h>

// Compute merkle root from block transactions
uint256 BlockMerkleRoot(const CBlock& block, bool* mutated = nullptr) {
    std::vector<uint256> hashes;
    hashes.reserve(block.vtx.size());

    for (const auto& tx : block.vtx) {
        hashes.push_back(tx->GetHash());
    }

    return ComputeMerkleRoot(std::move(hashes), mutated);
}
```

### Generic Merkle Root

```cpp
// Compute merkle root from any list of hashes
uint256 ComputeMerkleRoot(std::vector<uint256> hashes, bool* mutated = nullptr);
```

### Algorithm Complexity

| Operation | Time Complexity | Space Complexity |
|-----------|-----------------|------------------|
| Compute Root | O(n) | O(n) |
| Compute Path | O(n) | O(log n) |
| Verify Path | O(log n) | O(1) |

Where n = number of transactions.

---

## Merkle Path for SPV

### What is SPV?

Simplified Payment Verification (SPV) allows lightweight clients to verify transactions without downloading full blocks. A merkle path proves a transaction is included in a block using only O(log n) hashes.

### Merkle Path Structure

For a transaction at position 2 in a block with 8 transactions:

```
                    MerkleRoot
                   /          \
               H(01)          H(4567)    <- path[1] = H(01)
              /    \          /    \
          H(0)   H(1)     H(45)   H(67)  <- path[0] = H(3)
                          /  \
                      H(4)  H(5)
                             |
                           Tx2           <- target transaction
```

The merkle path is: `[H(Tx3), H(01), H(4567)]`

### Computing Merkle Paths

```cpp
#include <primitives/block.h>

// Get merkle path for transaction at position
std::vector<uint256> BlockMerklePath(const CBlock& block, uint32_t position) {
    std::vector<uint256> hashes;
    for (const auto& tx : block.vtx) {
        hashes.push_back(tx->GetHash());
    }
    return ComputeMerklePath(hashes, position);
}

// Generic merkle path computation
std::vector<uint256> ComputeMerklePath(
    const std::vector<uint256>& hashes,
    uint32_t position);
```

### Verifying Merkle Paths

To verify a transaction is in a block:

```cpp
uint256 VerifyMerklePath(
    const uint256& txHash,
    const std::vector<uint256>& path,
    uint32_t position,
    const uint256& expectedRoot)
{
    uint256 computed = txHash;

    for (size_t i = 0; i < path.size(); ++i) {
        // Determine if we're left or right child at this level
        bool isRight = (position >> i) & 1;

        SHA3_256 hasher;
        if (isRight) {
            hasher.Update(path[i]);
            hasher.Update(computed);
        } else {
            hasher.Update(computed);
            hasher.Update(path[i]);
        }
        computed = hasher.Finalize();
    }

    return computed == expectedRoot;
}
```

---

## Usage Examples

### Computing Block Merkle Root

```cpp
#include <primitives/block.h>

CBlock block;
// ... populate block.vtx with transactions ...

// Compute merkle root (checking for mutations)
bool mutated = false;
uint256 root = BlockMerkleRoot(block, &mutated);

if (mutated) {
    std::cerr << "Warning: Merkle tree mutation detected!" << std::endl;
}

// Set in block header
block.hashMerkleRoot = root;
```

### Getting SPV Proof

```cpp
#include <primitives/block.h>

// Get merkle path for transaction at index 5
uint32_t txIndex = 5;
std::vector<uint256> path = BlockMerklePath(block, txIndex);

// Create SPV proof structure
struct SPVProof {
    uint256 txHash;
    uint32_t txIndex;
    std::vector<uint256> merklePath;
    CBlockHeader blockHeader;
};

SPVProof proof;
proof.txHash = block.vtx[txIndex]->GetHash();
proof.txIndex = txIndex;
proof.merklePath = path;
proof.blockHeader = block.GetBlockHeader();

// Serialize and send to SPV client...
```

### SPV Client Verification

```cpp
// SPV client receives proof
SPVProof proof;

// Verify transaction is in block
uint256 computed = proof.txHash;

for (size_t i = 0; i < proof.merklePath.size(); ++i) {
    bool isRight = (proof.txIndex >> i) & 1;

    SHA3_256 hasher;
    if (isRight) {
        hasher.Update(proof.merklePath[i]);
        hasher.Update(computed);
    } else {
        hasher.Update(computed);
        hasher.Update(proof.merklePath[i]);
    }
    computed = hasher.Finalize();
}

if (computed == proof.blockHeader.hashMerkleRoot) {
    std::cout << "Transaction verified in block!" << std::endl;

    // Also verify block header PoW...
    if (CheckProofOfWork(proof.blockHeader)) {
        std::cout << "Block header valid!" << std::endl;
    }
}
```

---

## Security Considerations

### Merkle Mutation Attacks

| Attack Vector | Protection |
|---------------|------------|
| Duplicate last transaction | Mutation detection flag |
| Duplicate intermediate hashes | Full tree validation |
| Malformed block caching | Reject mutated blocks early |

### SPV Security

SPV proofs provide probabilistic security:

| Confirmations | Security Level |
|---------------|----------------|
| 1 | Low (51% attack risk) |
| 6 | Medium (standard) |
| 100+ | High (coinbase maturity) |

### Best Practices

1. **Always check mutation flag** when computing merkle roots
2. **Validate block headers** before trusting merkle proofs
3. **Wait for confirmations** proportional to transaction value
4. **Use full nodes** for high-value transactions

---

## Implementation Files

- `/src/primitives/block.h` - Merkle function declarations
- `/src/primitives/block.cpp` - Merkle function implementations
- `/src/consensus/validation.cpp` - Mutation check in block validation

---

## See Also

- [CONSENSUS.md](CONSENSUS.md) - Block validation rules
- [P2P_NETWORK.md](P2P_NETWORK.md) - Compact block relay
- [IBD_OPTIMIZATION.md](IBD_OPTIMIZATION.md) - Block synchronization
