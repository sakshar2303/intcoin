# Layer 4: Consensus Engine API Reference

This document describes the consensus engine APIs for INTcoin, including proof-of-work, difficulty adjustment, and block/transaction validation.

## Table of Contents

1. [Monetary Constants](#monetary-constants)
2. [Consensus Parameters](#consensus-parameters)
3. [Transaction Validation](#transaction-validation)
4. [Block Validation](#block-validation)
5. [Proof of Work](#proof-of-work)
6. [Difficulty Adjustment](#difficulty-adjustment)

---

## Monetary Constants

**Header:** `<consensus/amount.h>`

### Types

```cpp
using CAmount = int64_t;
```

### Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `COIN` | 10,000 | Base units per INT (4 decimal places) |
| `MAX_MONEY` | 2,210,000,000,000,000,000 | Maximum money supply (221T INT) |
| `DUST_THRESHOLD` | 1 | Minimum output value |
| `DEFAULT_FEE_PER_KB` | 1,000 | Default transaction fee per KB |

### Functions

#### `MoneyRange`
```cpp
inline constexpr bool MoneyRange(CAmount nValue);
```
Check if a value is within valid money range [0, MAX_MONEY].

---

## Consensus Parameters

**Header:** `<consensus/params.h>`

### `Consensus::Params`

Holds all consensus rules for a network.

#### Proof-of-Work Parameters

| Field | Type | Description |
|-------|------|-------------|
| `hashGenesisBlock` | `uint256` | Genesis block hash |
| `powLimit` | `uint256` | Minimum difficulty (highest target) |
| `nPowTargetSpacing` | `int64_t` | Target block time (120 seconds) |
| `nDigishieldAveragingWindow` | `int64_t` | Blocks for difficulty averaging (17) |
| `nDigishieldMaxAdjustDown` | `int64_t` | Max difficulty decrease per block (32%) |
| `nDigishieldMaxAdjustUp` | `int64_t` | Max difficulty increase per block (16%) |
| `fPowAllowMinDifficultyBlocks` | `bool` | Allow minimum difficulty (testnet) |
| `fPowNoRetargeting` | `bool` | Disable difficulty adjustment (regtest) |

#### Block Reward Parameters

| Field | Type | Description |
|-------|------|-------------|
| `nInitialSubsidy` | `CAmount` | Initial block reward (105,113,636 INT) |
| `nSubsidyHalvingInterval` | `int` | Blocks between halvings (1,051,200) |
| `nCoinbaseMaturity` | `int` | Blocks before coinbase is spendable (100) |

#### Block Size Limits

| Field | Type | Description |
|-------|------|-------------|
| `nMaxBlockSize` | `uint32_t` | Maximum block size (4 MB) |
| `nMaxBlockWeight` | `uint32_t` | Maximum block weight (16 MB) |
| `nMaxBlockSigOps` | `int64_t` | Maximum signature operations (80,000) |

#### Methods

```cpp
CAmount GetBlockSubsidy(int nHeight) const;
int64_t DifficultyAdjustmentInterval() const;
int64_t TargetTimespan() const;
int64_t MinActualTimespan() const;
int64_t MaxActualTimespan() const;
```

### Network Parameter Functions

```cpp
Consensus::Params MainnetParams();
Consensus::Params TestnetParams();
Consensus::Params RegtestParams();
Consensus::Params SignetParams();
```

---

## Transaction Validation

**Header:** `<consensus/validation.h>`

### Validation Results

```cpp
enum class TxValidationResult {
    TX_RESULT_UNSET,        // Initial state
    TX_CONSENSUS,           // Consensus rule violation
    TX_RECENT_CONSENSUS_CHANGE,
    TX_NOT_STANDARD,        // Policy violation
    TX_MISSING_INPUTS,      // Inputs not found
    TX_PREMATURE_SPEND,     // Coinbase not mature
    TX_CONFLICT,            // Double spend
    TX_MEMPOOL_POLICY,      // Mempool policy violation
    TX_NO_MEMPOOL,          // Mempool unavailable
};
```

### `TxValidationState`

```cpp
class TxValidationState {
    bool IsValid() const;
    bool IsInvalid() const;
    TxValidationResult GetResult() const;
    const std::string& GetRejectReason() const;
    const std::string& GetDebugMessage() const;
    std::string ToString() const;
};
```

### Transaction Validation Functions

#### `CheckTransaction`
```cpp
bool CheckTransaction(const CTransaction& tx, TxValidationState& state);
```
Validate transaction structure (not signatures or input existence).

**Checks:**
- Non-empty inputs and outputs
- Output values in valid range
- No duplicate inputs
- Coinbase script size (2-100 bytes)
- Non-coinbase inputs not null

#### `GetTransactionOutputValue`
```cpp
CAmount GetTransactionOutputValue(const CTransaction& tx);
```
Sum of all output values.

#### `GetTransactionSigOpCount`
```cpp
int64_t GetTransactionSigOpCount(const CTransaction& tx);
```
Count signature operations in transaction.

---

## Block Validation

**Header:** `<consensus/validation.h>`

### Block Validation Results

```cpp
enum class BlockValidationResult {
    BLOCK_RESULT_UNSET,
    BLOCK_CONSENSUS,
    BLOCK_RECENT_CONSENSUS_CHANGE,
    BLOCK_CACHED_INVALID,
    BLOCK_INVALID_HEADER,
    BLOCK_MUTATED,
    BLOCK_MISSING_PREV,
    BLOCK_INVALID_PREV,
    BLOCK_TIME_FUTURE,
};
```

### Block Validation Functions

#### `CheckBlockHeader`
```cpp
bool CheckBlockHeader(const CBlockHeader& header,
                      BlockValidationState& state,
                      const Consensus::Params& params,
                      int64_t nTimeNow = 0);
```
Validate block header (version, timestamp).

#### `CheckProofOfWork`
```cpp
bool CheckProofOfWork(const CBlockHeader& header,
                      const Consensus::Params& params);
```
Verify proof-of-work meets difficulty target.

#### `CheckBlock`
```cpp
bool CheckBlock(const CBlock& block,
                BlockValidationState& state,
                const Consensus::Params& params,
                int64_t nTimeNow = 0);
```
Full block validation (header, merkle root, transactions, size).

#### `CheckCoinbaseValue`
```cpp
bool CheckCoinbaseValue(const CBlock& block,
                        CAmount nFees,
                        const Consensus::Params& params,
                        int nHeight);
```
Verify coinbase value <= subsidy + fees.

#### `CheckBlockTime`
```cpp
bool CheckBlockTime(int64_t nTime, int64_t nMedianTimePast, int64_t nTimeNow);
```
Validate block timestamp.

### Target/Bits Conversion

#### `GetTargetFromBits`
```cpp
uint256 GetTargetFromBits(uint32_t nBits);
```
Convert compact difficulty representation to full target.

#### `GetBitsFromTarget`
```cpp
uint32_t GetBitsFromTarget(const uint256& target);
```
Convert full target to compact representation.

#### `CheckProofOfWorkHash`
```cpp
bool CheckProofOfWorkHash(const uint256& hash, uint32_t nBits);
```
Check if hash meets difficulty target.

---

## Proof of Work

**Header:** `<pow/pow.h>`

### `mining::IProofOfWork` Interface

Abstract interface for proof-of-work algorithms.

```cpp
class IProofOfWork {
public:
    virtual std::string Name() const = 0;
    virtual bool Initialize(const std::string& epochKey) = 0;
    virtual void Shutdown() = 0;
    virtual bool IsInitialized() const = 0;
    virtual uint256 Hash(const CBlockHeader& header) const = 0;
    virtual uint256 HashBytes(const uint8_t* data, size_t len) const = 0;
    virtual bool CheckProof(const CBlockHeader& header) const = 0;
    virtual bool Mine(CBlockHeader& header,
                      uint32_t startNonce = 0,
                      uint32_t maxNonce = 0xFFFFFFFF) const = 0;
};
```

### `mining::RandomXPoW`

RandomX ASIC-resistant CPU mining algorithm.

```cpp
class RandomXPoW : public IProofOfWork {
    const std::string& GetEpochKey() const;
    void SetLightMode(bool light);  // Use ~256MB instead of ~2GB
    bool IsLightMode() const;
};
```

**Features:**
- Memory-hard: Requires 2GB+ RAM for full mode
- CPU-friendly: Optimized for x86/ARM
- Epoch-based: Dataset updates every 2048 blocks

### `mining::SHA3PoW`

SHA3-256 proof-of-work (testing/fallback).

```cpp
class SHA3PoW : public IProofOfWork {
    // Simple SHA3-256 hashing
};
```

### Global PoW Functions

#### `mining::GetPoW`
```cpp
IProofOfWork& GetPoW();
```
Get global PoW instance (auto-initializes to SHA3 if needed).

#### `mining::InitializePoW`
```cpp
bool InitializePoW(const std::string& epochKey, bool useRandomX = true);
```
Initialize global PoW with specific algorithm.

#### `mining::ShutdownPoW`
```cpp
void ShutdownPoW();
```
Release PoW resources.

### Epoch Management

```cpp
std::string GetEpochKey(int nHeight);  // "INTcoin-RandomX-Epoch-N"
int GetEpoch(int nHeight);             // nHeight / EPOCH_BLOCKS
static constexpr int EPOCH_BLOCKS = 2048;
```

---

## Difficulty Adjustment

**Header:** `<pow/difficulty.h>`

INTcoin uses **Digishield v3** for difficulty adjustment, providing:
- Fast response to hashrate changes
- Resistance to time-warp attacks
- Per-block adjustment

### Functions

#### `mining::GetNextWorkRequired`
```cpp
uint32_t GetNextWorkRequired(
    const CBlockHeader* pindexLast,
    int nHeight,
    const Consensus::Params& params,
    std::function<CBlockHeader(int)> getBlockHeader);
```
Calculate next block's difficulty target.

#### `mining::CalculateDigishieldTarget`
```cpp
uint256 CalculateDigishieldTarget(
    const std::vector<int64_t>& blockTimes,
    const uint256& prevTarget,
    const Consensus::Params& params);
```
Core Digishield calculation.

#### `mining::ApplyDigishieldDamping`
```cpp
int64_t ApplyDigishieldDamping(
    int64_t actualTimespan,
    int64_t targetTimespan,
    const Consensus::Params& params);
```
Apply 75% damping to prevent wild swings.

#### `mining::GetDifficulty`
```cpp
double GetDifficulty(uint32_t nBits);
```
Human-readable difficulty from compact bits.

#### `mining::GetMinDifficultyBits`
```cpp
uint32_t GetMinDifficultyBits(const Consensus::Params& params);
```
Get minimum difficulty (powLimit) as compact bits.

### Digishield Parameters

| Parameter | Mainnet | Description |
|-----------|---------|-------------|
| Averaging window | 17 blocks | Blocks used for timespan calculation |
| Target spacing | 120 sec | Expected block time |
| Max adjust down | 32% | Maximum difficulty decrease |
| Max adjust up | 16% | Maximum difficulty increase |
| Damping factor | 75% | Adjustment dampening |

---

## Example Usage

### Validating a Transaction

```cpp
#include <consensus/validation.h>

CTransaction tx = /* ... */;
TxValidationState state;

if (!CheckTransaction(tx, state)) {
    std::cerr << "Invalid transaction: " << state.ToString() << std::endl;
}
```

### Mining a Block

```cpp
#include <pow/pow.h>
#include <consensus/validation.h>

CBlockHeader header;
header.nVersion = 1;
header.hashPrevBlock = prevBlockHash;
header.hashMerkleRoot = merkleRoot;
header.nTime = time(nullptr);
header.nBits = mining::GetNextWorkRequired(pindexLast, height, params, getHeader);
header.nNonce = 0;

if (mining::GetPoW().Mine(header)) {
    std::cout << "Block mined! Hash: " << header.GetHash().GetHex() << std::endl;
}
```

### Getting Block Subsidy

```cpp
#include <consensus/params.h>

auto params = Consensus::MainnetParams();

CAmount subsidy0 = params.GetBlockSubsidy(0);         // 105,113,636 INT
CAmount subsidy1m = params.GetBlockSubsidy(1051200);  // 52,556,818 INT (first halving)
```

---

## Test Coverage

Layer 4 includes 8 test suites with comprehensive coverage:

| Suite | Tests | Description |
|-------|-------|-------------|
| `amount_tests` | 6 | Monetary constants and ranges |
| `consensus_params_tests` | 5 | Network parameters and subsidy |
| `tx_validation_tests` | 12 | Transaction validation rules |
| `block_validation_tests` | 7 | Block header and PoW validation |
| `pow_tests` | 8 | SHA3 and RandomX PoW |
| `difficulty_tests` | 7 | Digishield calculations |
| `validation_state_tests` | 4 | ValidationState behavior |
| `consensus_integration_tests` | 5 | End-to-end block validation |

Run tests:
```bash
ctest --test-dir build -L consensus
```
