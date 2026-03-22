# Mining API Reference

This document describes the mining APIs for block template generation, proof-of-work, and block submission.

## Table of Contents

1. [Block Assembler](#block-assembler)
2. [Block Template](#block-template)
3. [Proof of Work](#proof-of-work)
4. [Version Bits](#version-bits)
5. [Stratum/RPC Interface](#stratumrpc-interface)

---

## Block Assembler

**Header:** `<mining/block_template.h>`

### `mining::BlockAssembler`

Constructs block templates for mining.

```cpp
class BlockAssembler {
public:
    BlockAssembler(ChainManager& chainman,
                   const Consensus::Params& params,
                   mempool::TxMempool& mempool,
                   const BlockTemplateOptions& options);

    // Create new block template
    std::unique_ptr<BlockTemplate> CreateNewBlock();

    // Create block for specific previous block
    std::unique_ptr<BlockTemplate> CreateNewBlock(const CBlockIndex* pindexPrev);
};
```

### `mining::BlockTemplateOptions`

```cpp
struct BlockTemplateOptions {
    CScript coinbaseOutputScript;     // Coinbase output script
    size_t nBlockMaxWeight = 4000000; // Max block weight (4M)
    size_t nBlockMinWeight = 0;       // Min block weight
    double blockMinFeeRate = 1.0;     // Min fee rate (sat/vB)
    bool fIncludeWitness = true;      // Include witness data
};
```

**Example:**

```cpp
mining::BlockTemplateOptions options;
options.coinbaseOutputScript = GetScriptForDestination(miningAddress);
options.nBlockMaxWeight = 4000000;
options.blockMinFeeRate = 1.0;

mining::BlockAssembler assembler(chainman, params, mempool, options);
auto tmpl = assembler.CreateNewBlock();

// Access template
const CBlock& block = tmpl->block;
CAmount fees = tmpl->nTotalFees;
size_t weight = tmpl->nTotalWeight;
```

---

## Block Template

**Header:** `<mining/block_template.h>`

### `mining::BlockTemplate`

```cpp
struct BlockTemplate {
    CBlock block;                  // The block to mine
    size_t nTotalWeight;           // Total weight of block
    CAmount nTotalFees;            // Total fees collected
    std::vector<CAmount> vTxFees;  // Fee for each transaction
    std::vector<int64_t> vTxSigOpsCost; // Sigops for each tx

    // Package fee rates for CPFP evaluation
    std::map<uint256, FeePerWeight> m_package_feerates;
};
```

### `mining::FeePerWeight`

Fee rate comparison without floating point.

```cpp
struct FeePerWeight {
    CAmount fee;
    size_t weight;

    // Compare fee rates without division
    bool operator<(const FeePerWeight& other) const {
        return fee * other.weight < other.fee * weight;
    }

    // Convert to sat/vB for display
    double ToSatPerVB() const {
        return static_cast<double>(fee * 4) / weight;
    }
};

struct FeePerVSize {
    explicit FeePerVSize(const FeePerWeight& fpw);
    double satPerVB;
};
```

---

## Template Refresh

**Header:** `<mining/block_template.h>`

### `mining::TipChangeNotifier`

Efficient notification of chain tip changes.

```cpp
class TipChangeNotifier {
public:
    // Wait for tip change
    void WaitForTipChange(const uint256& currentTip,
                          std::chrono::milliseconds timeout);

    // Notify tip changed
    void NotifyTipChanged(const uint256& newTip);

    // Check if tip changed
    bool HasTipChanged(const uint256& knownTip) const;
};
```

### `mining::WaitAndCreateNewBlock`

Wait for events and create new template.

```cpp
struct BlockWaitOptions {
    std::chrono::milliseconds timeout_ms = std::chrono::seconds(30);
    CAmount fee_threshold = 1000;  // Refresh if fees increase by this amount
};

std::unique_ptr<BlockTemplate> WaitAndCreateNewBlock(
    ChainManager& chainman,
    const Consensus::Params& params,
    mempool::TxMempool& mempool,
    TipChangeNotifier& notifier,
    const BlockTemplate* currentTemplate,
    const BlockWaitOptions& waitOpts,
    const BlockTemplateOptions& options);
```

**Example:**

```cpp
mining::TipChangeNotifier notifier;
mining::BlockWaitOptions waitOpts;
waitOpts.timeout_ms = std::chrono::seconds(30);
waitOpts.fee_threshold = 1000;  // 1000 sat increase triggers refresh

while (mining) {
    auto tmpl = mining::WaitAndCreateNewBlock(
        chainman, params, mempool, notifier,
        currentTmpl.get(), waitOpts, options);

    if (tmpl) {
        currentTmpl = std::move(tmpl);
        // Update miner with new template
    }
}
```

---

## Proof of Work

**Header:** `<pow/pow.h>`

### `mining::ProofOfWork`

RandomX proof-of-work implementation.

```cpp
class ProofOfWork {
public:
    // Initialize RandomX
    bool Initialize(const Consensus::Params& params);

    // Shutdown RandomX
    void Shutdown();

    // Check if initialized
    bool IsInitialized() const;

    // Compute block hash
    uint256 ComputeHash(const CBlockHeader& header) const;

    // Verify proof of work
    bool CheckProof(const CBlockHeader& header) const;

    // Get difficulty target
    uint256 GetTarget(const CBlockHeader& header) const;
};

// Global PoW instance
ProofOfWork& GetPoW();
```

### Difficulty Adjustment

```cpp
namespace mining {

// Calculate next difficulty target
uint32_t CalculateNextWorkRequired(
    const CBlockIndex* pindexLast,
    int64_t nFirstBlockTime,
    const Consensus::Params& params);

// Get work required for block
uint32_t GetNextWorkRequired(
    const CBlockIndex* pindexLast,
    const CBlockHeader* pblock,
    const Consensus::Params& params);

// Check proof of work
bool CheckProofOfWork(
    const uint256& hash,
    uint32_t nBits,
    const Consensus::Params& params);

} // namespace mining
```

**Example:**

```cpp
// Verify block PoW
if (!mining::GetPoW().CheckProof(block.GetBlockHeader())) {
    return error("Invalid proof of work");
}

// Mine block
CBlockHeader header = block.GetBlockHeader();
while (true) {
    uint256 hash = mining::GetPoW().ComputeHash(header);
    if (hash <= GetTarget(header.nBits)) {
        // Found valid nonce!
        break;
    }
    header.nNonce++;
}
```

---

## Version Bits

**Header:** `<consensus/versionbits.h>`

### Soft Fork Signaling (IIP-100)

```cpp
namespace consensus {

enum class DeploymentPos {
    // Defined deployments
    DEPLOYMENT_TESTDUMMY,
    MAX_VERSION_BITS_DEPLOYMENTS
};

struct BIP9Deployment {
    int bit;                  // Bit position in version
    int64_t nStartTime;       // Start time for signaling
    int64_t nTimeout;         // Timeout for activation
    int64_t min_activation_height; // Minimum activation height
};

// Get deployment state
ThresholdState VersionBitsState(
    const CBlockIndex* pindexPrev,
    const Consensus::Params& params,
    DeploymentPos pos);

// Compute block version with signaling bits
int32_t ComputeBlockVersion(
    const ChainManager& chainman,
    const Consensus::Params& params,
    const CBlockIndex* pindexPrev);

} // namespace consensus
```

**Threshold States:**

```cpp
enum class ThresholdState {
    DEFINED,    // Deployment defined but not active
    STARTED,    // Signaling period started
    LOCKED_IN,  // Threshold reached, will activate
    ACTIVE,     // Deployment active
    FAILED      // Activation timeout exceeded
};
```

**Example:**

```cpp
// Set block version with signaling
block.nVersion = consensus::ComputeBlockVersion(chainman, params, pindexPrev);

// Check deployment state
auto state = consensus::VersionBitsState(pindexPrev, params,
    consensus::DeploymentPos::DEPLOYMENT_TESTDUMMY);

if (state == consensus::ThresholdState::ACTIVE) {
    // Apply new consensus rules
}
```

---

## Stratum/RPC Interface

### RPC Commands

#### getblocktemplate

```bash
intcoin-cli getblocktemplate '{"rules": ["segwit"]}'
```

Returns:

```json
{
    "version": 536870912,
    "rules": ["csv", "segwit"],
    "previousblockhash": "00000...",
    "transactions": [
        {
            "data": "0100...",
            "txid": "abc...",
            "hash": "def...",
            "fee": 1234,
            "sigops": 4,
            "weight": 900
        }
    ],
    "coinbaseaux": {},
    "coinbasevalue": 5000010000,
    "target": "0000000...",
    "mintime": 1640000000,
    "mutable": ["time", "transactions", "prevblock"],
    "noncerange": "00000000ffffffff",
    "sigoplimit": 80000,
    "sizelimit": 4000000,
    "weightlimit": 4000000,
    "curtime": 1640000100,
    "bits": "1d00ffff",
    "height": 12345
}
```

#### submitblock

```bash
intcoin-cli submitblock "0100..."
```

Returns null on success, error string on failure.

#### submitheader

```bash
intcoin-cli submitheader "0100..."
```

Submit block header for validation.

#### getmininginfo

```bash
intcoin-cli getmininginfo
```

Returns:

```json
{
    "blocks": 12345,
    "currentblockweight": 4000000,
    "currentblocktx": 1234,
    "difficulty": 1.234,
    "networkhashps": 123456789,
    "pooledtx": 100,
    "chain": "main"
}
```

#### getnetworkhashps

```bash
intcoin-cli getnetworkhashps 120 -1
```

Calculate network hash rate over last 120 blocks.

---

## Standalone Miner

**Binary:** `intcoin-miner`

### RPC Mode

Connect to intcoind via RPC:

```bash
./intcoin-miner \
    -address=int1q... \
    -threads=4 \
    -rpcconnect=127.0.0.1 \
    -rpcport=2211 \
    -rpcuser=user \
    -rpcpassword=pass
```

### P2P Mode

Connect directly to network (no intcoind required):

```bash
./intcoin-miner \
    -p2p \
    -connect=51.155.97.192:2210 \
    -address=int1q... \
    -threads=4
```

P2P mode features:
- Direct V2 encrypted connection (Kyber1024 + ChaCha20-Poly1305)
- Automatic header synchronization
- Block submission via P2P

### Benchmark

Test hashrate:

```bash
./intcoin-miner -benchmark
```

---

## Coinbase Transaction

```cpp
// Create coinbase transaction
CMutableTransaction coinbaseTx;
coinbaseTx.vin.resize(1);
coinbaseTx.vin[0].prevout.SetNull();

// Encode height in scriptSig (IIP-34 / BIP 34)
coinbaseTx.vin[0].scriptSig = CScript() << height << OP_0;

// Output: subsidy + fees
CAmount reward = GetBlockSubsidy(height, params) + totalFees;
coinbaseTx.vout.emplace_back(reward, coinbaseScript);
```

### Block Subsidy

```cpp
CAmount GetBlockSubsidy(int height, const Consensus::Params& params) {
    int halvings = height / params.nSubsidyHalvingInterval;
    if (halvings >= 64) return 0;

    CAmount subsidy = 50 * COIN;  // 50 INT initial reward
    subsidy >>= halvings;
    return subsidy;
}
```
