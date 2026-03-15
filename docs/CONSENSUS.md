# INTcoin Consensus Mechanism

**Version**: 1.7.0
**Status**: Production (Consensus Safety Enhancements)
**Tests**: 86/86 test suites passing (100%)
**Last Updated**: March 14, 2026

INTcoin uses a hybrid consensus mechanism combining RandomX Proof-of-Work with Digishield V5 dynamic difficulty adjustment (weighted averaging, asymmetric limits), enhanced with intelligent transaction prioritization.

---

## Table of Contents

1. [Overview](#overview)
2. [RandomX Proof-of-Work](#randomx-proof-of-work)
3. [Digishield V5 Difficulty Adjustment](#digishield-v3-difficulty-adjustment)
4. [Block Rewards](#block-rewards)
5. [Implementation](#implementation)
6. [Security Considerations](#security-considerations)
7. [Chain Reorganization](#chain-reorganization)
8. [Test Coverage](#test-coverage)
9. [Version Bits and Softfork Deployments](#version-bits-and-softfork-deployments)
10. [Compact Bits Encoding](#compact-bits-encoding)
11. [Consensus Safety Enhancements](#consensus-safety-enhancements-v170)

---

## Overview

### Consensus Parameters

| Parameter | Value | Purpose |
|-----------|-------|---------|
| **Algorithm** | RandomX | ASIC-resistant PoW |
| **Block Time** | 2 minutes (120 seconds) | Target block interval |
| **Difficulty Adjustment** | Digishield V5 (every block) | Responsive difficulty |
| **Initial Reward** | 105,113,636 INT | Block subsidy |
| **Halving Interval** | 1,051,200 blocks (~4 years) | Reward reduction |
| **Max Halvings** | 64 | After which rewards = 0 |
| **Total Supply** | 221 Trillion INT | Maximum coin supply |
| **Emission Period** | ~256 years | Total emission time |

### Formula Summary

```
Block Reward = 105,113,636 >> (height / 1,051,200)
Difficulty Adjustment = Digishield V5 (per-block, weighted, asymmetric)
Weighted Average = Σ(0.85^i × interval[i]) / Σ(0.85^i)
Asymmetric Bounds = +16% max increase, -8% max decrease
Target Hash < (2^256 / difficulty)
```

---

## RandomX Proof-of-Work

### Overview

RandomX is a Proof-of-Work algorithm optimized for general-purpose CPUs. It uses random code execution and memory-hard techniques to ensure ASIC resistance.

**Status**: ✅ Complete (100%)

### Why RandomX?

1. **ASIC Resistance**: Optimized for CPUs, economically unfeasible for ASICs
2. **Fair Distribution**: Allows CPU mining participation
3. **Security**: Proven algorithm used by Monero since 2019
4. **Memory Hard**: Requires 2GB+ memory, prevents lightweight implementations

### Epoch System

RandomX uses epoch-based key rotation to maintain ASIC resistance:

```cpp
Epoch Length: 2048 blocks (~2.8 days at 2-minute blocks)
Epoch Key: SHA3-256("INTcoin-RandomX-Epoch-{N}")

Block 0-2047:    Epoch 0
Block 2048-4095:  Epoch 1
Block 4096-6143:  Epoch 2
...
```

### Algorithm Flow

```
1. Get block header (excluding randomx_hash field)
2. Get epoch number: epoch = height / 2048
3. Generate epoch key: SHA3-256("INTcoin-RandomX-Epoch-{epoch}")
4. Initialize RandomX cache with epoch key
5. Serialize block header
6. Calculate RandomX hash
7. Check: hash < target
```

### Hardware Optimizations

```cpp
// x86_64 (Intel/AMD)
- JIT compilation enabled
- Hardware AES instructions
- AVX2 vectorization

// ARM64 (Apple Silicon, AWS Graviton)
- Hardware AES instructions
- NEON vectorization
- Software JIT

// Other architectures
- Interpreter mode
- Software AES
- Portable implementation
```

### Performance

| CPU | Hashrate | Power |
|-----|----------|-------|
| AMD Ryzen 9 5950X (16c) | ~18 KH/s | ~105W |
| Intel i9-12900K (16c) | ~16 KH/s | ~125W |
| Apple M1 Max (10c) | ~6 KH/s | ~30W |
| Apple M2 Ultra (24c) | ~15 KH/s | ~60W |

### API Usage

```cpp
#include "intcoin/consensus.h"

// Initialize RandomX (call once at startup)
auto init_result = RandomXValidator::Initialize();
if (init_result.IsError()) {
    // Handle error
}

// Calculate hash for block header
BlockHeader header;
header.version = 1;
header.prev_block_hash = previous_block.GetHash();
header.merkle_root = CalculateMerkleRoot(transactions);
header.timestamp = GetCurrentTime();
header.bits = next_difficulty;
header.nonce = 0;
header.randomx_key = RandomXValidator::GetRandomXKey(height);

// Mine (find valid nonce)
while (true) {
    auto hash_result = RandomXValidator::CalculateHash(header);
    if (hash_result.IsOk()) {
        uint256 hash = *hash_result.value;
        if (hash < target) {
            // Found valid block!
            header.randomx_hash = hash;
            break;
        }
    }
    header.nonce++;
}

// Validate block hash
auto validate_result = RandomXValidator::ValidateBlockHash(header);
if (validate_result.IsOk()) {
    // Block is valid
}

// Update dataset for new epoch (automatic)
if (RandomXValidator::NeedsDatasetUpdate(height)) {
    RandomXValidator::UpdateDataset(height);
}

// Shutdown (call at exit)
RandomXValidator::Shutdown();
```

### Implementation Details

**Source Files**:
- `src/consensus/consensus.cpp` - RandomX implementation
- `include/intcoin/consensus.h` - API definitions
- `tests/test_randomx.cpp` - Test suite

**Key Functions**:
```cpp
Result<void> RandomXValidator::Initialize();
void RandomXValidator::Shutdown();
Result<uint256> RandomXValidator::CalculateHash(const BlockHeader& header);
Result<void> RandomXValidator::ValidateBlockHash(const BlockHeader& header);
uint256 RandomXValidator::GetRandomXKey(uint64_t height);
bool RandomXValidator::NeedsDatasetUpdate(uint64_t height);
Result<void> RandomXValidator::UpdateDataset(uint64_t height);
```

**Global State** (thread-safe with mutex):
```cpp
randomx_cache* g_randomx_cache;  // RandomX cache
randomx_vm* g_randomx_vm;        // RandomX VM
uint256 g_current_key;           // Current epoch key
uint64_t g_current_epoch;        // Current epoch number
std::mutex g_randomx_mutex;      // Thread safety
bool g_randomx_initialized;      // Initialization flag
```

---

## Digishield V5 Difficulty Adjustment

### Overview

Digishield V5 is INTcoin's per-block difficulty adjustment algorithm, an enhancement over V3 with weighted averaging, asymmetric limits, and improved stability.

**Status**: ✅ Active from genesis

### Parameters

| Parameter | Value | Purpose |
|-----------|-------|---------|
| `nDigishieldAveragingWindow` | 17 blocks | Averaging window size |
| `nDigishieldMaxAdjustUp` | 16% | Maximum difficulty increase per block |
| `nDigishieldMaxAdjustDown` | 32% | Maximum difficulty decrease per block |
| `nPowTargetSpacing` | 120 seconds | Target block time (2 minutes) |

### Why Digishield V5?

1. **Weighted Averaging**: Recent blocks have ~3x more influence (decay factor 0.85)
2. **Asymmetric Damping**: Difficulty up 16% max, down 8% max per block
3. **Better Stability**: Reduced oscillation through improved weighting
4. **Attack Resistant**: Asymmetric limits protect against hashrate dumps
5. **Fast Response**: Adjusts every block (vs. 2016-block intervals on 10-minute chains)

### V5 Improvements Over V3

| Feature | V3 | V5 |
|---------|----|----|
| Averaging | Simple average | Weighted (0.85^i decay) |
| Max increase | 16% | 16% |
| Max decrease | 32% | 8% (asymmetric) |
| Time manipulation | Basic MTP | Weighted + MTP |

### Core Formula

**Weighted Average Timespan** (V5):
```
weight(i) = 0.85^i  // i=0 is most recent block
weightedAvg = Σ(weight[i] × interval[i]) / Σ(weight[i])
```

**Asymmetric Damping** (V5):
```
// Difficulty increases faster than decreases
maxIncrease = 16%  // difficulty up = blocks too fast
maxDecrease = 8%   // difficulty down = blocks too slow

minTimespan = targetTimespan × 84%   // max +16% difficulty
maxTimespan = targetTimespan × 108%  // max -8% difficulty
```

**Why asymmetric?**
- Hashrate dumps (mining farm leaving) cause slow blocks
- Slow response to dumps is safer than fast response
- Prevents yo-yo oscillation during hashrate volatility

### Algorithm

```cpp
// Consensus parameters (src/consensus/params.h)
nDigishieldAveragingWindow = 17;   // blocks
nDigishieldMaxAdjustUp = 16;       // percent (max difficulty increase)
nDigishieldMaxAdjustDown = 32;     // percent (divided by 4 = 8% actual max decrease)
nPowTargetSpacing = 120;           // seconds
DECAY_FACTOR = 0.85;               // weight decay per block

function GetNextWorkRequiredV5(pindexLast, nHeight, params, getBlockHeader):
    // Collect timestamps from averaging window (newest to oldest)
    blockTimes = []
    for h in range(nHeight-1, max(0, nHeight-18), -1):
        blockTimes.append(getBlockHeader(h).nTime)

    // V5: Calculate WEIGHTED average timespan
    totalWeight = 0
    weightedSum = 0
    for i in range(len(blockTimes) - 1):
        weight = DECAY_FACTOR^i
        interval = blockTimes[i] - blockTimes[i+1]
        weightedSum += weight × interval
        totalWeight += weight

    actualTimespan = (weightedSum / totalWeight) × (len(blockTimes) - 1)
    targetTimespan = nPowTargetSpacing × (len(blockTimes) - 1)

    // V5: Apply ASYMMETRIC bounds
    minTimespan = targetTimespan × (100 - nDigishieldMaxAdjustUp) / 100    // 84%
    maxTimespan = targetTimespan × (100 + nDigishieldMaxAdjustDown/4) / 100 // 108%
    adjustedTimespan = clamp(actualTimespan, minTimespan, maxTimespan)

    // Scale target: newTarget = prevTarget × adjustedTimespan / targetTimespan
    newTarget = prevTarget × adjustedTimespan / targetTimespan

    // Enforce powLimit
    if newTarget > powLimit:
        newTarget = powLimit

    return GetBitsFromTarget(newTarget)
```

### Implementation Details

**Source Files**:
- [src/pow/difficulty.cpp](../src/pow/difficulty.cpp) - Digishield implementation
- [src/pow/difficulty.h](../src/pow/difficulty.h) - API declarations
- [src/consensus/params.h](../src/consensus/params.h) - Parameters
- [src/test/consensus_tests.cpp](../src/test/consensus_tests.cpp) - Test suite

**Key Functions**:
```cpp
// Calculate next difficulty (main entry point)
uint32_t mining::GetNextWorkRequired(
    const CBlockHeader* pindexLast,
    int nHeight,
    const Consensus::Params& params,
    std::function<CBlockHeader(int)> getBlockHeader);

// Calculate timespan from block timestamps
int64_t mining::CalculateAverageTimespan(const std::vector<int64_t>& blockTimes);

// Apply Digishield damping with bounds
int64_t mining::ApplyDigishieldDamping(
    int64_t actualTimespan,
    int64_t targetTimespan,
    const Consensus::Params& params);

// Convert difficulty to human-readable number
double mining::GetDifficulty(uint32_t nBits);
```

### Formula Verification

The damping formula has been verified with comprehensive unit tests:

| Test Case | Actual | Target | Expected Result | Purpose |
|-----------|--------|--------|-----------------|---------|
| On target | 2040s | 2040s | 2040s | No adjustment needed |
| 2x fast | 1020s | 2040s | 1275s (bounded to 1713s) | Difficulty increases |
| 2x slow | 4080s | 2040s | 3570s (bounded to 2692s) | Difficulty decreases |
| Very fast | 0s | 2040s | 1713s (min bound) | Capped at 16% increase |
| Very slow | 20400s | 2040s | 2692s (max bound) | Capped at 32% decrease |

### Critical Implementation Note

**DO NOT swap the formula operands!**

```cpp
// CORRECT: 75% actual, 25% target (responsive)
int64_t adjustedTimespan = (actualTimespan * 3 + targetTimespan) / 4;

// WRONG: 25% actual, 75% target (sluggish)
int64_t adjustedTimespan = (actualTimespan + targetTimespan * 3) / 4;
```

The correct formula makes difficulty responsive to hashrate changes while providing smoothing. The wrong formula would make difficulty adjustment ~3x slower, causing:
- Slow recovery from hashrate drops (difficulty stays high too long)
- Slow adjustment to hashrate increases (blocks found too quickly)

### Bounds Explanation

**Max Adjust Up (16%)**: When blocks come too fast, difficulty can increase by at most 16% per block. This prevents:
- Over-correction causing difficulty spikes
- Gaming via timestamp manipulation

**Max Adjust Down (32%)**: When blocks come too slow, difficulty can decrease by at most 32% per block. The asymmetry allows:
- Faster recovery from miner exodus (important for network health)
- Prevents chain stalls when hashrate drops suddenly

### Safety Protections

The difficulty calculation includes several safety checks to prevent crashes and manipulation:

**1. Division by Zero Protection:**
- `targetTimespan` is checked before division
- `GetDifficulty()` returns 0.0 for invalid (zero mantissa) bits
- Prevents crash from misconfigured params or malformed block headers

**2. Integer Overflow Protection (Mantissa Scaling):**
- Mantissa scaling checks for potential overflow before multiplication
- Uses `INT64_MAX / adjustedTimespan` to detect overflow risk
- Caps mantissa if overflow would occur

**3. Integer Overflow Protection (Damping Formula):**
- Formula `(actualTimespan * 3 + targetTimespan) / 4` has multiple overflow risks
- `actualTimespan * 3` overflow: clamped to `INT64_MAX / 3` before multiplication
- Addition overflow: detected via `triple > INT64_MAX - targetTimespan`
- Bounds calculation overflow: `targetTimespan * 132` uses safe division check
- All overflows produce bounded, safe results rather than undefined behavior

**4. Negative Timespan Handling:**
- Backwards timestamps (newest < oldest) are clamped to 0
- Extreme negative values from manipulation treated as "instant" blocks
- Results in maximum allowed difficulty increase (bounded by 16%)

**5. Extreme Timespan Clamping:**
- Timespans beyond 1 year are capped to MAX_REASONABLE_TIMESPAN
- Prevents manipulation with extremely far-future timestamps
- Bounded difficulty decrease still applies

**6. Floating-Point Isolation:**
- `GetDifficulty()` is the ONLY function using floating-point arithmetic
- It is used exclusively for human-readable display (RPC, logging)
- All consensus-critical calculations use integer arithmetic (uint32_t bits, uint256 targets)
- Floating-point rounding differences cannot cause consensus divergence

**7. Block Height Overflow Protection:**
- `MAX_BLOCK_HEIGHT` constant defined as `INT32_MAX - 1`
- Height validation via `IsValidBlockHeight()` rejects negative and overflow values
- `AddToBlockIndex()` rejects blocks that would exceed MAX_BLOCK_HEIGHT
- `CChain::Height()` includes bounds checking for extreme chain sizes
- At 2-minute block times, MAX_BLOCK_HEIGHT allows ~4,085 years of blocks

**8. Block Transaction Count Limit:**
- `nMaxBlockTransactions` limits the number of transactions per block (default: 10,000)
- Prevents DoS attacks via blocks with excessive transaction counts
- Even within block size limits, millions of tiny transactions could exhaust memory
- Check in `CheckBlock()` rejects blocks exceeding the limit

**9. Negative Timespan Handling:**
- Backwards timestamps (newest < oldest) are explicitly handled
- Negative timespan is clamped to 0 in `CalculateDigishieldTarget()`
- Results in maximum allowed difficulty increase (bounded by 16%)
- Behavior is documented with clear comments explaining the rationale
- This prevents timestamp manipulation attacks on difficulty

**10. GetMedianTimePast Undefined Behavior Protection:**
- `GetMedianTimePast()` now handles null pointer input safely
- Previously, passing null caused UB when accessing empty vector
- Returns 0 (Unix epoch) for null input, ensuring block timestamp checks pass
- Also includes defensive empty vector check after loop
- Prevents crashes during genesis block handling or chain corruption

**11. SetTip OOM Risk Protection:**
- `CChain::SetTip()` now validates block height before resizing
- Previously, extreme heights could cause OOM from massive vector allocation
- Heights outside [0, MAX_BLOCK_HEIGHT] cause chain to be cleared (safe state)
- Protects against corrupted block indexes loaded from disk
- Works in conjunction with AddToBlockIndex height validation

**12. Future Block Timestamp Tolerance:**
- `MAX_FUTURE_BLOCK_TIME` reduced from 2 hours to 30 minutes
- Traditional 10-minute chains use 2 hours (12 block-times)
- INTcoin now uses 30 minutes for 2-minute blocks (15 block-times)
- Proportionally tighter limit prevents timestamp manipulation
- Still allows for reasonable NTP synchronization drift

**13. GetDifficulty Division by Zero Protection:**
- `GetDifficulty()` handles zero mantissa in nBits safely
- Zero mantissa represents target = 0, which is invalid (infinite difficulty)
- Returns 0.0 for invalid nBits encoding without crashing
- This is display-only (not consensus-critical) but prevents RPC crashes

**14. Digishield Formula Consistency (CRITICAL FIX):**
- Both `difficulty.cpp` and `validation.cpp` now use identical formula
- Formula: `(actualTimespan * 3 + targetTimespan) / 4` (75% actual, 25% target)
- Previously `validation.cpp` used inverted formula (25% actual, 75% target)
- This would have caused consensus divergence between implementations
- All difficulty calculations now use INTEGER-ONLY arithmetic
- Floating-point intermediate removed from `validation.cpp:GetNextWorkRequired()`
- Prevents platform-specific rounding differences causing chain splits

**15. Chain Work Weighted by Difficulty (CRITICAL FIX):**
- `AddToBlockIndex()` now calculates work using `GetBlockProof(nBits)`
- Previously used simple `nChainWork = pprev->nChainWork + 1`
- Proper formula: `work = 2^256 / (target + 1)` (scaled to int64_t)
- Fork selection now correctly prefers chains with more cumulative PoW
- Harder blocks contribute more work than easier blocks
- Ensures correct chain selection when forks have different difficulties
- `GetBlockProof()` handles edge cases: zero mantissa, sign bit, extreme shifts

**Test Coverage:**
| Test | Purpose |
|------|---------|
| `difficulty_division_by_zero_protection` | Zero mantissa handling |
| `difficulty_negative_timespan_handling` | Backwards timestamp safety |
| `difficulty_extreme_timespan_handling` | Very long timespan bounds |
| `difficulty_mantissa_overflow_protection` | Mantissa overflow prevention |
| `damping_formula_actual_timespan_overflow` | Damping actualTimespan * 3 overflow |
| `damping_formula_max_int64_actual` | INT64_MAX / 3 boundary handling |
| `damping_formula_target_timespan_overflow` | Bounds calculation overflow |
| `damping_formula_both_extreme` | Combined extreme values |
| `damping_formula_addition_overflow` | Addition overflow in formula |
| `difficulty_floating_point_display_only` | Float is display-only |
| `difficulty_floating_point_consistency` | Float produces consistent results |
| `block_height_max_constant` | MAX_BLOCK_HEIGHT validation |
| `block_height_validation_function` | IsValidBlockHeight() tests |
| `block_index_height_initialization` | CBlockIndex default height |
| `chain_height_empty` | Empty chain height behavior |
| `max_block_transactions_constant` | nMaxBlockTransactions validation |
| `block_within_transaction_limit` | Block with valid tx count |
| `transaction_limit_prevents_dos` | DoS protection verification |
| `negative_timespan_reset_to_target` | Backwards timestamp handling |
| `zero_timespan_handling` | Zero timespan edge case |
| `negative_timespan_maximum_difficulty_increase` | Max increase bounds |
| `negative_timespan_not_silent` | Documentation of behavior |
| `median_time_past_null_pointer` | MTP null pointer safety |
| `median_time_past_single_block` | MTP with genesis only |
| `median_time_past_short_chain` | MTP with < 11 blocks |
| `median_time_past_full_window` | MTP with full 11-block window |
| `set_tip_oom_protection_negative_height` | SetTip negative height rejection |
| `set_tip_oom_protection_excessive_height` | SetTip excessive height rejection |
| `set_tip_valid_height_accepted` | SetTip normal operation |
| `set_tip_null_clears_chain` | SetTip(nullptr) behavior |
| `timestamp_tolerance_proportional_to_block_time` | 30-min tolerance verification |
| `timestamp_tolerance_not_excessive` | Prevents 2-hour tolerance |
| `timestamp_tolerance_rejects_far_future` | Future block rejection |
| `timestamp_tolerance_accepts_near_future` | Valid near-future acceptance |
| `get_difficulty_zero_mantissa_protected` | Zero mantissa div-by-zero |
| `get_difficulty_valid_bits` | Valid nBits handling |
| `get_difficulty_null_target` | Null target handling |
| `get_block_proof_basic` | GetBlockProof larger work for harder blocks |
| `get_block_proof_ordering` | Work correctly ordered across difficulty range |
| `get_block_proof_zero_mantissa` | Zero mantissa returns minimum work |
| `get_block_proof_sign_bit` | Sign bit returns minimum work |
| `get_block_proof_extreme_shift` | Extreme shift returns minimal work |
| `digishield_formula_validation_matches_difficulty` | Both impls use same formula |
| `digishield_integer_only_arithmetic` | No float precision issues |
| `chain_work_weighted_by_difficulty` | AddToBlockIndex uses GetBlockProof |
| `fork_selection_prefers_harder_chain` | More cumulative PoW wins |

---

## Block Rewards

### Emission Schedule

```cpp
uint64_t GetBlockReward(uint64_t height) {
    uint64_t halvings = height / consensus::HALVING_INTERVAL; // 1,051,200 blocks

    if (halvings >= consensus::MAX_HALVINGS) { // 64 halvings
        return 0;
    }

    uint64_t reward = consensus::INITIAL_BLOCK_REWARD; // 105,113,636 INT
    reward >>= halvings; // Divide by 2^halvings

    return reward;
}
```

### Halving Schedule

| Halving | Block Range | Blocks | Reward (INT) | Coins Minted | % of Total |
|---------|-------------|--------|--------------|--------------|------------|
| 0 | 0 - 1,051,199 | 1,051,200 | 105,113,636 | 110.5T | 50.0% |
| 1 | 1,051,200 - 2,102,399 | 1,051,200 | 52,556,818 | 55.25T | 25.0% |
| 2 | 2,102,400 - 3,153,599 | 1,051,200 | 26,278,409 | 27.62T | 12.5% |
| 3 | 3,153,600 - 4,204,799 | 1,051,200 | 13,139,204 | 13.81T | 6.25% |
| ... | ... | ... | ... | ... | ... |
| 63 | 66,225,600 - 67,276,799 | 1,051,200 | ~0.01 | ~12K | ~0.000001% |

**Total Supply**: ~221 Trillion INT (after 64 halvings)

### Supply Calculation

```cpp
uint64_t GetSupplyAtHeight(uint64_t height) {
    uint64_t supply = 0;
    uint64_t current_height = 0;

    while (current_height < height) {
        uint64_t next_halving = ((current_height / consensus::HALVING_INTERVAL) + 1)
                               * consensus::HALVING_INTERVAL;
        uint64_t blocks_this_period = std::min(next_halving, height) - current_height;

        supply += blocks_this_period * GetBlockReward(current_height);
        current_height += blocks_this_period;
    }

    return supply;
}
```

---

## Coinbase Transaction Validation

### Overview

Coinbase transactions are special transactions that create new coins and collect transaction fees. They must be validated to prevent inflation attacks and ensure fair reward distribution.

**Status**: ✅ Complete (100%)

### Why Coinbase Validation?

1. **Inflation Prevention**: Ensures miners don't create more coins than allowed
2. **Economic Security**: Maintains the emission schedule and total supply cap
3. **Fee Collection**: Validates miners can only claim fees from included transactions
4. **Attack Prevention**: Prevents double-spending of block rewards

### Validation Rules

```cpp
// Coinbase validation checks:
1. Transaction must be a coinbase (1 input with prevout index = 0xFFFFFFFF)
2. Calculate block subsidy with halving based on height
3. Total output ≤ (subsidy + transaction fees)
4. Outputs must exist and have valid scripts
5. Miners may claim less than full reward (burns allowed)
```

### Implementation

**Source**: [src/consensus/consensus.cpp:537-587](../src/consensus/consensus.cpp#L537-L587)

```cpp
Result<void> ConsensusValidator::ValidateCoinbase(const Transaction& coinbase,
                                                 uint64_t height,
                                                 uint64_t total_fees) {
    // 1. Check if this is actually a coinbase transaction
    if (!coinbase.IsCoinbase()) {
        return Result<void>::Error("Transaction is not a coinbase transaction");
    }

    // 2. Calculate block subsidy with halving
    uint64_t subsidy = 0;
    uint64_t halving_count = height / consensus::HALVING_INTERVAL;

    if (halving_count >= consensus::MAX_HALVINGS) {
        // After max halvings, no more subsidy (only fees)
        subsidy = 0;
    } else {
        // Halve the reward for each halving period using bit shift
        subsidy = consensus::INITIAL_BLOCK_REWARD >> halving_count;
    }

    // 3. Calculate expected reward (subsidy + fees)
    uint64_t expected_reward = subsidy + total_fees;

    // 4. Validate outputs exist
    if (coinbase.outputs.empty()) {
        return Result<void>::Error("Coinbase transaction has no outputs");
    }

    // 5. Validate output scripts are not empty
    for (const auto& output : coinbase.outputs) {
        if (output.script_pubkey.bytes.empty()) {
            return Result<void>::Error("Coinbase output has empty script");
        }
    }

    // 6. Check total output value doesn't exceed expected reward
    uint64_t total_output = coinbase.GetTotalOutputValue();

    if (total_output > expected_reward) {
        return Result<void>::Error(
            "Coinbase output value exceeds expected reward (got " +
            std::to_string(total_output) + ", expected max " +
            std::to_string(expected_reward) + ")"
        );
    }

    // Note: It's acceptable for miners to claim less than the full reward
    // (this is sometimes done intentionally or due to bugs)

    return Result<void>::Ok();
}
```

### Halving Calculation

The block subsidy uses efficient bit-shift operations for halving:

```cpp
// Every 1,051,200 blocks (~4 years), reward halves
uint64_t halving_count = height / 1051200;

// Bit shift right = divide by 2^n
// subsidy >>= 1  means subsidy = subsidy / 2
// subsidy >> n   means subsidy = subsidy / 2^n

uint64_t subsidy = 105113636 >> halving_count;

// Examples:
// Height 0:         105113636 >> 0 = 105,113,636 INT
// Height 1,051,200: 105113636 >> 1 =  52,556,818 INT
// Height 2,102,400: 105113636 >> 2 =  26,278,409 INT
// Height 3,153,600: 105113636 >> 3 =  13,139,204 INT
```

### Error Cases

The validation returns specific error messages for different failure scenarios:

| Error | Cause | Impact |
|-------|-------|--------|
| `Transaction is not a coinbase transaction` | `IsCoinbase()` returns false | Block rejected |
| `Coinbase transaction has no outputs` | Empty outputs vector | Block rejected |
| `Coinbase output has empty script` | Invalid script_pubkey | Block rejected |
| `Coinbase output value exceeds expected reward` | Output > (subsidy + fees) | Block rejected (inflation attempt) |

### Security Considerations

1. **Overflow Protection**: Uses 64-bit integers for all calculations
2. **Halving Limit**: After 64 halvings, subsidy = 0 (only fees remain)
3. **Underflow Allowed**: Miners can claim less than full reward (intentional burns)
4. **Fee Calculation**: Caller must compute `total_fees` from all transactions

### API Usage

```cpp
#include "intcoin/consensus.h"

// Validate a block's coinbase transaction
Block block;
uint64_t total_fees = 0;

// Calculate fees from all non-coinbase transactions
for (size_t i = 1; i < block.transactions.size(); i++) {
    const auto& tx = block.transactions[i];

    // Get input value
    uint64_t input_value = 0;
    for (const auto& input : tx.inputs) {
        auto utxo = blockchain.GetUTXO(input.prevout);
        if (utxo.IsOk()) {
            input_value += utxo.value->amount;
        }
    }

    // Get output value
    uint64_t output_value = tx.GetTotalOutputValue();

    // Fee = input - output
    if (input_value > output_value) {
        total_fees += (input_value - output_value);
    }
}

// Validate coinbase
auto result = ConsensusValidator::ValidateCoinbase(
    block.transactions[0],  // Coinbase must be first transaction
    block.header.height,
    total_fees
);

if (result.IsError()) {
    std::cerr << "Coinbase validation failed: " << result.error << "\n";
    // Reject block
}
```

### Test Coverage

Coinbase validation is tested as part of the consensus validation test suite:

```bash
./tests/test_validation
# Tests include:
# - Valid coinbase with exact reward
# - Valid coinbase with less than full reward
# - Invalid coinbase with excessive output
# - Invalid coinbase with empty outputs
# - Coinbase validation across halving boundaries
```

---

## Implementation

### Source Files

```
src/consensus/consensus.cpp       # Implementation
include/intcoin/consensus.h      # API definitions
tests/test_randomx.cpp           # RandomX tests
tests/test_consensus.cpp         # Difficulty + validation tests
```

### Constants

```cpp
namespace consensus {
    constexpr uint64_t TARGET_BLOCK_TIME = 120;           // 2 minutes
    constexpr uint64_t HALVING_INTERVAL = 1051200;       // ~4 years
    constexpr uint64_t INITIAL_BLOCK_REWARD = 105113636; // INT
    constexpr uint64_t MAX_HALVINGS = 64;
    constexpr uint64_t MAX_SUPPLY = 221000000000000;     // 221 Trillion INT
    constexpr uint64_t MAX_BLOCK_SIZE = 8 * 1024 * 1024; // 8 MB
    constexpr uint64_t COINBASE_MATURITY = 100;          // blocks
    constexpr uint32_t MIN_DIFFICULTY_BITS = 0x1f00ffff;
}
```

---

## Security Considerations

### RandomX Security

1. **Epoch Keys**: Different keys every 2048 blocks prevents precomputation
2. **Memory Hard**: 2GB+ memory requirement prevents lightweight ASICs
3. **CPU Optimized**: Fair distribution among CPU miners
4. **Thread Safe**: All operations protected by mutex

### Difficulty Adjustment Security

1. **Timestamp Manipulation**: Limited by median time past rule
2. **Hashrate Attacks**: Damping factor prevents rapid difficulty swings
3. **Timewarp Attacks**: Per-block adjustment prevents exploitation
4. **51% Attacks**: Does not prevent, but makes consistent attacks expensive

### Attack Vectors

**Timestamp Manipulation**:
- Attacker mines blocks with false timestamps
- Mitigation: Median Time Past (MTP) rule
- Blocks must have timestamp > MTP of last 11 blocks

**Difficulty Manipulation**:
- Attacker mines blocks quickly to lower difficulty
- Mitigation: Damping factor limits adjustment speed
- Maximum adjustment: ±25% per block

**Selfish Mining**:
- Attacker withholds blocks to gain advantage
- Mitigation: Not fully prevented by consensus
- Requires >25% hashrate for profitability

---

## Chain Reorganization

### Overview

Chain reorganization (reorg) occurs when a competing chain with more cumulative work replaces the current best chain. INTcoin implements comprehensive reorg handling with security protections.

### Reorganization Algorithm

The `Reorganize()` function in `blockchain.cpp` handles chain reorganization:

```cpp
Result<void> Blockchain::Reorganize(
    const std::vector<Block>& new_chain,
    uint64_t fork_height,
    uint64_t new_chain_start_height
);
```

**Key Concepts**:
- **fork_height**: The height where chains diverge (first different block)
- **common_ancestor**: The last block shared by both chains (at `fork_height - 1`)
- **is_extension**: When `fork_height > current_height`, no blocks need disconnecting

**Algorithm Steps**:

1. **Validation Phase**
   - Check reorg depth against `MAX_REORG_DEPTH` (100 blocks)
   - Verify no finalized checkpoints would be invalidated
   - Determine if this is an extension or true reorganization

2. **Disconnect Phase** (if not extension)
   - Disconnect blocks from `current_height` down to `fork_height` (inclusive)
   - Revert UTXO changes for each disconnected block
   - Return disconnected transactions to mempool

3. **State Update Phase**
   - Set chain state to common ancestor (`fork_height - 1`)
   - Update `best_block_hash`, `best_height`, `chain_work`
   - Save chain state to database

4. **Connect Phase**
   - Connect new chain blocks starting from `fork_height`
   - Validate each block against consensus rules
   - Update UTXO set for each connected block

### Reorg Depth Limits

| Parameter | Value | Purpose |
|-----------|-------|---------|
| `MAX_REORG_DEPTH` | 100 blocks | Prevents deep reorganizations |
| `FINALITY_DEPTH` | 100 blocks | Blocks become rolling checkpoints |
| Checkpoint interval | 5040 blocks | ~1 week between checkpoints |

### Protection Mechanisms

**Rolling Checkpoints**:
- Blocks with 100+ confirmations become finalized
- Stored with database prefix `F`
- Cannot be reorganized away

**Checkpoint Validation**:
```cpp
// Prevent reorgs that would invalidate checkpoints
if (checkpoint_height >= fork_height && checkpoint_height <= current_height) {
    return Error("Reorganization would invalidate checkpoint");
}
```

**Reorg Depth Calculation**:
```cpp
// Number of blocks to disconnect (inclusive of fork_height)
uint64_t reorg_depth = current_height - fork_height + 1;
if (reorg_depth > MAX_REORG_DEPTH) {
    return Error("Reorganization too deep");
}
```

### Edge Cases

**Chain Extension** (`fork_height > current_height`):
- Not a true reorg, just adding new blocks
- Skip disconnect phase entirely
- Skip depth and checkpoint checks

**Fork at Same Height** (`fork_height == current_height`):
- Single block replacement
- Disconnect one block, connect one block

**Genesis Fork** (`fork_height == 0`):
- Extremely rare, only during initial sync
- Reset chain state to empty before connecting

### UTXO Handling During Reorg

**Disconnecting Blocks**:
1. For each transaction output: Remove from UTXO set
2. For each transaction input: Restore spent UTXO
3. Track disconnected transactions for mempool return

**Connecting Blocks**:
1. For each transaction input: Spend UTXO (mark as spent)
2. For each transaction output: Add to UTXO set
3. Validate no double-spends

### Implementation Files

| File | Purpose |
|------|---------|
| `src/blockchain/blockchain.cpp` | `Reorganize()` implementation |
| `src/consensus/consensus.cpp` | `ValidateReorgDepth()` validation |
| `include/intcoin/blockchain.h` | Reorg method declarations |
| `tests/test_fork_protection.cpp` | Reorg test coverage (8 tests) |

### v1.4.5 Fixes

Critical fixes for chain synchronization issues:

| Fix | Issue | Solution |
|-----|-------|----------|
| Disconnect loop | `h > fork_height` skipped fork_height | Changed to `h >= fork_height` |
| Chain state | Set to `fork_height` (wrong) | Set to `fork_height - 1` (ancestor) |
| Fork block storage | "Block already exists" error | Added `block_already_stored` flag |
| Depth calculation | Off-by-one allowed extra block | Added `+ 1` to depth formula |
| Checkpoint protection | `fork_height` not protected | Changed `>` to `>=` |
| Extension handling | Underflow when extending | Added `is_extension` flag |

---

## Version Bits and Softfork Deployments

### Overview

INTcoin implements BIP 9-style version bits for coordinating consensus rule changes (softforks). This allows miners to signal support for new features, enabling smooth network upgrades without hard forks.

**Status**: ✅ Complete (v1.7.0)

### Why Version Bits?

1. **Coordination**: Miners signal readiness before rules activate
2. **Safety**: Threshold ensures sufficient hashrate supports the change
3. **Flexibility**: Multiple deployments can proceed independently
4. **Reversibility**: Failed deployments can be retried with different parameters

### Deployment States

A deployment progresses through these states based on miner signaling:

```
DEFINED → STARTED → LOCKED_IN → ACTIVE
             ↓
          FAILED (if timeout reached)
```

| State | Description |
|-------|-------------|
| `DEFINED` | Deployment known but start time not reached |
| `STARTED` | Signaling period has begun, miners can signal |
| `LOCKED_IN` | Threshold reached, activation imminent |
| `ACTIVE` | New consensus rules enforced |
| `FAILED` | Timeout reached without achieving lock-in |

### Block Version Format

Block versions use the BIP 9 format:

```
Bits 29-31: Version indicator (must be 001 = 0x20000000)
Bits 0-28:  Deployment signaling bits (1 = signal support)
```

Example: Version `0x20000003` signals support for deployments 0 and 1.

### Deployment Parameters

Each deployment is configured with:

| Parameter | Description |
|-----------|-------------|
| `bit` | Version bit (0-28) used for signaling |
| `nStartTime` | Start of signaling period (timestamp or height) |
| `nTimeout` | Timeout for achieving lock-in |
| `min_activation_height` | Minimum height before ACTIVE state |
| `threshold` | Required signals per period (default: 90%) |
| `period` | Blocks per signaling period (default: 2016) |

### Activation Thresholds

```cpp
// Default: 90% of period must signal
threshold = period * 90 / 100;  // 1815 out of 2016

// Period boundary check
signals_this_period >= threshold → LOCKED_IN
```

### Script Flag Activation

The `GetScriptFlags()` function computes appropriate script verification flags based on height and deployment states:

```cpp
uint32_t GetScriptFlags(
    const storage::CBlockIndex* pindexPrev,
    const Consensus::Params& params,
    const IChainState* chainState);
```

**Always-active flags** (from genesis):
- `SCRIPT_VERIFY_STRICTENC` - Strict signature encoding
- `SCRIPT_VERIFY_DILITHIUM` - Dilithium5 signatures required
- `SCRIPT_VERIFY_MINIMALDATA` - Minimal push encoding
- `SCRIPT_VERIFY_NULLFAIL` - Failed signatures must be empty
- `SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY` - Absolute timelocks
- `SCRIPT_VERIFY_CHECKSEQUENCEVERIFY` - Relative timelocks

**Version-bits activated flags** (future):
```cpp
// Example: when TAPROOT deployment becomes ACTIVE
if (GetDeploymentState(pos) == DeploymentState::ACTIVE) {
    flags |= SCRIPT_VERIFY_TAPROOT;
}
```

### Implementation Files

| File | Purpose |
|------|---------|
| `src/consensus/deployment.h` | Deployment enums and parameters |
| `src/consensus/versionbits.h` | State tracking interface |
| `src/consensus/versionbits.cpp` | State machine implementation |
| `src/consensus/params.h` | Network-specific deployments |

### API Usage

```cpp
#include <consensus/versionbits.h>

// Check deployment state
DeploymentState state = VersionBitsState::GetState(
    pindexPrev, params, DeploymentPos::DEPLOYMENT_TAPROOT, chainState);

if (state == DeploymentState::ACTIVE) {
    // Apply new consensus rules
}

// Get signaling statistics
auto stats = VersionBitsState::GetStatistics(
    pindexPrev, params, DeploymentPos::DEPLOYMENT_TAPROOT, chainState);

printf("Period: %d, Threshold: %d, Count: %d/%d\n",
    stats.period, stats.threshold, stats.count, stats.elapsed);

// Compute block version for mining
int32_t version = ComputeBlockVersion(pindexPrev, params, chainState);
```

### Current Deployments

| Deployment | Bit | Start | Timeout | Status |
|------------|-----|-------|---------|--------|
| TESTDUMMY | 0 | Never | Never | Reserved |
| TAPROOT | 1 | TBD | TBD | Planned |
| ATOMICSWAP | 2 | TBD | TBD | Planned |
| PRIVACY | 3 | TBD | TBD | Planned |

### Special Values

```cpp
BIP9::ALWAYS_ACTIVE = -1;  // Deployment always active (testing)
BIP9::NEVER_ACTIVE = -2;   // Deployment never activates
BIP9::NO_TIMEOUT = INT64_MAX;  // No timeout, runs forever
```

### Security Considerations

1. **Threshold Safety**: 90% threshold ensures overwhelming support
2. **Timeout Protection**: Failed deployments don't block future attempts
3. **Height-Based Option**: BIP 8-style activation available for safety
4. **Cache Management**: State caching improves performance, cleared on reorg

---

## Compact Bits Encoding

### GetTargetFromBits - O(1) Implementation

The compact bits encoding (nBits) stores difficulty targets efficiently:

```
Bits 24-31: Exponent (nSize) - number of bytes in full target
Bits 0-22:  Mantissa (nWord) - significant 3 bytes
Bit 23:     Sign bit (must be 0 for valid targets)

Target = mantissa × 256^(exponent-3)
```

**Example**: `0x1d00ffff` (genesis difficulty)
- Exponent: 0x1d = 29
- Mantissa: 0x00ffff
- Target: 0x00ffff × 256^26 = 0x00ffff followed by 26 zero bytes

### Implementation

The v1.7.0 implementation uses O(1) direct construction instead of the previous O(n) byte-shifting:

```cpp
uint256 GetTargetFromBits(uint32_t nBits) {
    int nSize = (nBits >> 24) & 0xFF;
    uint32_t nWord = nBits & 0x007FFFFF;

    // Reject negative encoding (sign bit set)
    if (nBits & 0x00800000) return uint256();

    // Reject overflow
    if (nSize > 34) return uint256();

    // Build target directly - O(1)
    std::array<uint8_t, 32> data{};

    if (nSize <= 3) {
        // Right-shift mantissa to fit
        nWord >>= 8 * (3 - nSize);
        // Place bytes at positions 0, 1, 2
    } else {
        // Place 3 mantissa bytes at position (nSize - 3)
        int pos = nSize - 3;
        if (pos + 2 < 32) {
            data[pos] = nWord & 0xFF;
            data[pos + 1] = (nWord >> 8) & 0xFF;
            data[pos + 2] = (nWord >> 16) & 0xFF;
        }
    }

    return uint256(std::span<const uint8_t>(data));
}
```

**Performance**: Previous O(nSize) implementation performed up to 31 byte-by-byte copies with array reconstructions. The new O(1) implementation directly places bytes at the computed position.

---

## Test Coverage

### RandomX Tests (tests/test_randomx.cpp)

**Status**: ✅ 6/6 tests passing

1. **RandomX Initialization** - Tests VM and cache initialization
2. **Key Generation** - Tests epoch-based key generation
3. **Hash Calculation** - Tests deterministic hashing
4. **Dataset Updates** - Tests epoch transitions
5. **Block Validation** - Tests PoW validation
6. **Shutdown/Cleanup** - Tests resource cleanup

### Difficulty Tests

Difficulty adjustment tests are in `src/test/consensus_tests.cpp` under the `difficulty_tests` suite:

| Test | Description |
|------|-------------|
| `average_timespan_calculation` | Verifies timespan calculation from block timestamps |
| `average_timespan_single` | Edge case with single timestamp |
| `digishield_damping` | Basic damping behavior verification |
| `digishield_bounds` | Max adjust up/down bounds enforcement |
| `digishield_formula_exact_weights` | Verifies 75/25 weighting of formula |
| `digishield_formula_asymmetric_response` | Tests responsiveness to actual timespan |
| `digishield_formula_not_inverted` | Catches swapped operands bug |
| `digishield_bounded_edge_cases` | Edge cases: zero, very large timespans |
| `digishield_formula_mathematical_properties` | Mathematical invariants |
| `difficulty_human_readable` | GetDifficulty() conversion |
| `difficulty_adjustment_height` | Per-block adjustment verification |
| `min_difficulty_bits` | Minimum difficulty bounds |

**Test Coverage:**
1. **Formula Correctness** - Verifies `(actual×3 + target)/4` not `(actual + target×3)/4`
2. **Weight Verification** - Confirms 75% actual, 25% target weighting
3. **Damping Bounds** - Max 16% up, 32% down per block enforced
4. **Edge Cases** - Zero/negative/extreme timespan handling
5. **Mathematical Properties** - Monotonicity, damping reduction, target convergence

### Running Tests

```bash
cd build
./tests/test_randomx

# Expected output:
# ========================================
# RandomX PoW Tests
# ========================================
# ✓ Test 1: RandomX Initialization
# ✓ Test 2: Key Generation
# ✓ Test 3: Hash Calculation
# ✓ Test 4: Dataset Updates
# ✓ Test 5: Block Validation
# ✓ Test 6: Shutdown/Cleanup
# ========================================
# ✓ All RandomX tests passed!
# ========================================
```

---

## Consensus Safety Enhancements (v1.7.0)

This section documents critical consensus safety improvements implemented in v1.7.0.

### 1. Automatic Checkpoints

Automatic checkpoints are now fully functional with chain state integration:

```cpp
// Configure automatic checkpoints with hash lookup callback
ForkProtectionConfig config;
config.add_automatic_checkpoints = true;
config.automatic_checkpoint_depth = 2016;  // 2016 blocks behind tip

// Required: Callback to look up block hash at height
config.get_block_hash_at_height = [&chainState](int32_t height)
    -> std::optional<uint256> {
    return chainState.GetBlockHash(height);
};
```

When a new block extends the chain, automatic checkpoints are added for blocks that are `automatic_checkpoint_depth` blocks behind the tip, preventing deep reorganizations of confirmed blocks.

### 2. Genesis Block Exemptions

Genesis block (height 0) is properly exempt from contextual validation rules that don't apply to it:

- **Median Time Past (MTP) check**: Genesis has no prior blocks to compute MTP from
- **BIP34 height encoding**: Genesis doesn't require height in coinbase

```cpp
// In ContextualCheckBlock:
// Genesis block (pindexPrev == nullptr) is exempt from MTP check
if (pindexPrev != nullptr && static_cast<int64_t>(block.nTime) <= nMedianTimePast) {
    // Reject only non-genesis blocks that violate MTP
}
```

### 3. Comprehensive Sigop Counting

`GetTransactionSigOpCount()` now counts signature operations in both inputs and outputs:

```cpp
int64_t GetTransactionSigOpCount(const CTransaction& tx) {
    int64_t nSigOps = 0;

    // Count sigops in outputs (scriptPubKey)
    for (const auto& txout : tx.vout) {
        nSigOps += CountScriptSigOps(txout.scriptPubKey);
    }

    // Count sigops in inputs (scriptSig) - for DoS protection
    for (const auto& txin : tx.vin) {
        nSigOps += CountScriptSigOps(txin.scriptSig);
    }

    return nSigOps;
}
```

Additionally, a per-script cap of 1000 sigops prevents DoS attacks from malicious scripts with excessive sigop counts.

### 4. Safe PoW Hash Methods

New `HashSafe()` and `HashBytesSafe()` methods provide explicit error handling for uninitialized PoW algorithms:

```cpp
// Traditional method (returns null hash on failure)
uint256 hash = pow.Hash(header);
if (hash.IsNull()) {
    // Could be failure or legitimate zero hash (unlikely)
}

// Safe method (explicit error handling)
std::optional<uint256> hashOpt = pow.HashSafe(header);
if (!hashOpt) {
    // Definitely a failure - algorithm not initialized
}
```

### 5. Final Fee Validation

After accumulating all transaction fees in a block, explicit final MoneyRange checks verify the values are within valid bounds:

```cpp
// After processing all transactions...

// Final sanity check on accumulated values
if (!MoneyRange(nFees)) {
    return Invalid("bad-txns-fee-outofrange");
}
if (!MoneyRange(nTotalInputValue)) {
    return Invalid("bad-txns-total-inputs-outofrange");
}
if (!MoneyRange(nTotalOutputValue)) {
    return Invalid("bad-txns-total-outputs-outofrange");
}
```

This guards against edge cases that might bypass incremental overflow checks.

### 6. Deep Reorg Callback Handling

When `allow_deep_reorg` is enabled but no confirmation callback is configured, the system now logs a clear warning:

```cpp
if (m_config.allow_deep_reorg) {
    if (m_config.on_deep_reorg_request) {
        // User confirmation callback handles the decision
        if (m_config.on_deep_reorg_request(event)) {
            return ForkResult::OK;
        }
    } else {
        // Warning: Configuration issue - callback should be set
        LogPrintf("ForkProtection: WARNING - Deep reorg detected but no "
                  "confirmation callback configured. Rejecting by default.\n");
    }
}
```

This helps operators identify misconfiguration rather than silently rejecting valid reorgs.

### 7. AssumeValid Hash Verification

The `ShouldAssumeValid()` function now verifies the block hash for blocks at the assumed-valid height:

```cpp
// For the exact assumed-valid block, verify the hash matches
if (height == config.height) {
    if (block_hash != config.block_hash) {
        // Block at assumed-valid height has wrong hash - don't assume valid
        return false;
    }
}
```

This prevents an attacker from crafting a malicious block at the assumed-valid height.

### 8. Consensus Params Validation

A new `Params::Validate()` method verifies all consensus parameters are within safe ranges:

```cpp
bool Validate(std::string* error = nullptr) const {
    // Block time must be positive
    if (nPowTargetSpacing <= 0) return setError("nPowTargetSpacing must be positive");

    // Digishield window must be positive
    if (nDigishieldAveragingWindow <= 0) return setError("...");

    // Prevent overflow in timespan calculations
    if (nDigishieldAveragingWindow > INT64_MAX / nPowTargetSpacing) return setError("...");

    // ... more validation
    return true;
}
```

### 9. Enhanced Eclipse Detection

Eclipse attack detection now uses configurable thresholds and a larger sample window:

```cpp
// Default configuration
eclipse_detection_window = 50;        // ~1.5 hours at 2-min blocks
eclipse_diversity_threshold = 0.3;    // Require 30% unique sources
eclipse_min_sample_size = 10;         // Need minimum data before deciding
```

The improved algorithm provides better statistical significance while allowing customization.

### 10. GetDifficulty Precision

The `GetDifficulty()` function now uses `long double` for intermediate calculations:

```cpp
// Use higher precision for intermediate calculation
long double dDiff = static_cast<long double>(0x0000ffff) /
                    static_cast<long double>(nMantissa);
```

This reduces precision loss for extreme difficulty values while maintaining the display-only purpose.

### Test Coverage

All safety enhancements are covered by unit tests:

| Test | Description |
|------|-------------|
| `sigop_count_includes_inputs` | Verifies input sigops are counted |
| `sigop_count_per_script_cap` | Verifies per-script sigop limit |
| `genesis_block_mtp_exempt` | Verifies genesis MTP exemption |
| `fee_final_money_range_check` | Verifies final fee validation |
| `params_validation_basic` | Verifies Params::Validate catches errors |
| `get_difficulty_edge_cases` | Verifies GetDifficulty handles edge cases |
| `digishield_invalid_params_protection` | Verifies invalid params handling |

---

## References

### RandomX

- [RandomX Specifications](https://github.com/tevador/RandomX/blob/master/doc/specs.md)
- [RandomX Design](https://github.com/tevador/RandomX/blob/master/doc/design.md)
- [Monero RandomX Audit](https://www.getmonero.org/2019/11/25/randomx-audit.html)

### Digishield

- [Digishield Whitepaper](https://github.com/dogecoin/digishield)
- [Difficulty Adjustment Comparison](https://github.com/zawy12/difficulty-algorithms)

### Implementation

- [RandomX Repository](https://github.com/tevador/RandomX)
- [liboqs](https://github.com/open-quantum-safe/liboqs)

---

**Next**: [Address Encoding (Bech32)](ADDRESS_ENCODING.md)
