# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

INTcoin is a post-quantum cryptocurrency implementing ML-DSA-87 (Dilithium5) signatures for quantum resistance. The codebase is structured in layers with post-quantum cryptographic primitives.

## Dependencies

Install dependencies using `contrib/install-deps.sh` or manually:
- **liboqs 0.15.0+** - Post-quantum crypto (ML-DSA-87, ML-KEM-1024)
- **Boost** - Unit testing, program options
- **LevelDB** - Persistent storage
- **OpenSSL 3.x** - SHA3, random bytes
- **Qt6** (optional) - GUI

## Build Commands

```bash
# Install dependencies (Linux/macOS)
./contrib/install-deps.sh

# Configure (from repository root)
mkdir -p build && cd build
cmake ..

# Build all
cmake --build .

# Build specific target
cmake --build . --target intcoin_wallet

# Run all tests
./bin/test_intcoin

# Run specific test suite
./bin/test_intcoin --run_test=wallet_tests
./bin/test_intcoin --run_test=crypto_tests/dilithium5_tests

# Run tests by label
ctest -L wallet
ctest -L crypto

# Run daemon
./bin/intcoind
./bin/intcoind -testnet
./bin/intcoind --help

# CLI client
./bin/intcoin-cli getblockchaininfo
./bin/intcoin-cli -testnet getblockcount
./bin/intcoin-cli -rpcuser=user -rpcpassword=pass getpeerinfo

# Standalone miner (RPC mode)
./bin/intcoin-miner -address=<mining_address> -threads=4
./bin/intcoin-miner -benchmark  # Run hashrate benchmark

# Standalone miner (P2P mode - no intcoind required)
./bin/intcoin-miner -p2p -connect=51.155.97.192:2210 -address=<addr> -threads=4
```

## Architecture

### Centralized Versioning

All version numbers are defined in `src/version.h`:

```cpp
#include <version.h>

// Software version
version::MAJOR, version::MINOR, version::REVISION  // 1.0.0
version::GetVersionString()    // "1.0.0"
version::GetUserAgent()        // "/INTcoin Core:1.0.0/"

// Protocol versions
version::PROTOCOL_VERSION      // 70003
version::MIN_PEER_PROTO_VERSION // 70001
version::PQ_HANDSHAKE_VERSION  // 70002

// Database versions
version::DB_FORMAT_VERSION     // 1
version::WALLET_DB_VERSION     // 1
version::ADDRDB_FORMAT_VERSION // 1

// Helper functions
version::IsProtocolVersionCompatible(peerVersion)
version::SupportsPQHandshake(peerVersion)
version::IsDatabaseVersionCompatible(dbVersion)
```

When releasing a new version, update `src/version.h` - all components reference it.

### Layer Structure

1. **crypto/** - Post-quantum cryptography (liboqs wrappers)
   - Dilithium5 signatures (ML-DSA-87)
   - Kyber1024 key encapsulation (ML-KEM-1024)
   - SHA3-256, ChaCha20-Poly1305

2. **primitives/** - Core data structures
   - uint256, uint160 (blob types)
   - CTransaction, CBlock, CBlockHeader
   - Serialization (SERIALIZE_METHODS macro)

3. **script/** - Script engine
   - CScript with OP_CHECKSIG_DILITHIUM opcode

4. **consensus/** - Consensus rules
   - Block validation, difficulty adjustment
   - Consensus::Params for network parameters

5. **pow/** - Proof of work
   - RandomX (when available) or SHA3-256 fallback
   - mining::GetPoW() global instance

6. **mempool/** - Transaction memory pool

7. **net/** - P2P networking
   - Protocol messages, peer management
   - Post-quantum V2 transport (Kyber1024 + ChaCha20-Poly1305) - only supported transport
   - PCP port mapping (RFC 6887) with NAT-PMP fallback (RFC 6886)
   - Privacy networks: I2P SAM 3.1, Tor control protocol, CJDNS
   - SOCKS5 proxy support (RFC 1928/1929)
   - Network permissions (-whitelist, -whitebind)
   - Address database persistence (peers.dat, banlist.json, anchors.dat)
   - DNS lookup and hostname resolution

8. **storage/** - LevelDB persistence
   - Block store, UTXO set, chainstate
   - Uses LevelDB when `USE_LEVELDB` is defined (default for production)
   - Falls back to in-memory database when LevelDB is unavailable
   - `UTXOSet(bool useMemoryDb)` - pass `true` for testing
   - `BlockStore(bool useMemoryDb)` - pass `true` for testing
   - Database obfuscation (XOR with random key for privacy)
   - Undo data checksums (SHA256 integrity verification)
   - Format versioning for database upgrades
   - Block pruning support (configurable disk usage target)
   - Dirty entry tracking for efficient cache flushes

9. **rpc/** - JSON-RPC interface

10. **mining/** - Block mining
    - BlockAssembler (block template generation)
    - Weight-based accounting (SegWit-style)
    - Package feerate tracking (CPFP support)
    - TipChangeNotifier (efficient template refresh)
    - Version bits signaling (BIP9)

11. **wallet/** - Key management and transaction building
    - CKey/CPubKey (Dilithium5 keys)
    - CExtKey/CExtPubKey (Extended keys with ixprv/ixpub encoding)
    - HD wallet (BIP44-style, SHA3-based derivation)
    - WalletDB (LevelDB persistence)
    - TransactionBuilder, WalletUTXOSet

12. **sync/** - Block synchronization (namespace: `blocksync`)
    - HeaderChain (header-first sync)
    - SyncManager (coordinates sync)
    - IBDState (Initial Block Download detection)

13. **node/** - Full node integration
    - Node class (main entry point)
    - NetProcessing (P2P message handling)
    - NodeConfig, NodeStats, NodeState

14. **explorer/** - Block explorer
    - HTTP server on port 2280
    - REST API for blockchain data
    - WebSocket for real-time updates (stub)

15. **consensus/fork.h** - Fork protection
    - Checkpoint validation
    - Reorg depth limits (max 100 blocks)
    - Eclipse attack detection
    - Chain locking

16. **qt/** - Qt6 GUI (optional)
    - INTcoinGUI (main window)
    - WalletModel (Qt model for wallet operations)
    - TransactionTableModel, AddressTableModel
    - EmbeddedNode (runs full node in-process)
    - RpcClient (connects to external node)
    - CoinControlDialog (UTXO selection)
    - BackupWalletDialog (key export, wallet backup)
    - PSTOperationsDialog (PST signing workflow)

17. **pst/** - Partially Signed Transactions
    - PST data format for multi-party signing
    - Hardware wallet integration support
    - Offline signing workflow
    - CoinJoin-style transaction building

### Qt Wallet Features

**Transaction Management:**
- Transaction abandonment: Mark unconfirmed transactions as abandoned to respend inputs
- Raw transaction copy: Copy raw transaction hex to clipboard via context menu
- Transaction broadcast: Wallet transactions are automatically relayed to P2P network

**Coin Control:**
- UTXO locking: Lock/unlock individual UTXOs to prevent spending
- Selection persistence: Locked coins survive across sessions

**Backup & Export:**
- Wallet file backup: Copy wallet.dat to secure location
- Private key export: Export all private keys as hex strings for recovery
- Seed phrase note: Seed phrase shown only at creation (not stored for security)

**Address Book:**
- Addresses auto-populate from wallet on startup
- Both receiving (own) and sending (contact) addresses

**Network Status:**
- Inbound/outbound peer count split displayed in status bar
- Sync progress with blocks remaining

## Key Design Choices

- **Signatures**: ML-DSA-87 (Dilithium5), not ECDSA
  - Public key: 2592 bytes
  - Secret key: 4896 bytes
  - Signature: 4627 bytes

- **Cannot derive pubkey from secret key**: Must store both together in CKey

- **COIN = 10000** (4 decimal places, not 8)

- **BIP44 coin type = 2210**

- **HD derivation**: SHA3-256 based (not BIP32/secp256k1)

- **Extended keys**: `ixpub`/`ixprv` encoding (not xpub/xprv)
  - ixpub: Extended public key (~3600 Bech32 characters)
  - ixprv: Extended private key (~10300 Bech32 characters)
  - Child pubkey derivation not supported (Dilithium limitation)

- **Script opcode**: OP_CHECKSIG_DILITHIUM instead of OP_CHECKSIG

## Critical Implementation Notes

### Dilithium5 Key Handling

The liboqs Dilithium5 implementation cannot derive public keys from secret keys. When working with keys:

```cpp
// CKey stores both secret and public key
wallet::CKey key;
key.MakeNewKey();  // Generates and stores both sk and pk

// Use Set() with both keys when deserializing
key.Set(skData, skLen, pkData, pkLen);

// GetPubKey() returns the stored public key
wallet::CPubKey pubkey = key.GetPubKey();
```

### HD Wallet Derivation

INTcoin uses SHAKE256-based HD derivation (not BIP32):

```cpp
// Generate master key from seed
wallet::HDMasterKey master;
master.SetSeed(seedBytes);

// Derive key at BIP44 path: m/44'/2210'/account'/change/index
auto path = wallet::HDPath::BIP44(0, 0, 0);  // m/44'/2210'/0'/0/0
wallet::CKey key;
master.DeriveKey(path, key);

// Extended keys use ixprv/ixpub encoding
wallet::CExtKey extKey;
extKey.SetMaster(seedBytes);
std::string encoded = extKey.Encode(true);  // ixprv1...
```

### Script Signature Hash

The script interpreter computes proper signature hashes:

```cpp
// SignatureHash computes the hash to sign
uint256 sighash = SignatureHash(scriptCode, tx, nIn, SIGHASH_ALL, amount);

// TransactionSignatureChecker uses it automatically
TransactionSignatureChecker checker(&tx, nIn, amount);
uint256 hash = checker.ComputeSigHash(scriptCode, SIGHASH_ALL);
```

Supported hash types: `SIGHASH_ALL`, `SIGHASH_NONE`, `SIGHASH_SINGLE`, `SIGHASH_ANYONECANPAY`

### Partially Signed Transactions (PST)

PST is INTcoin's format for passing unsigned or partially-signed transactions between
parties. It enables hardware wallet integration, multi-party signing, and offline workflows.

**PST Workflow Roles:**
1. **Creator** - Creates PST from inputs/outputs
2. **Updater** - Adds UTXO and key derivation info
3. **Signer** - Signs inputs with available keys
4. **Combiner** - Merges PSTs from different signers
5. **Finalizer** - Creates final scriptSig from signatures
6. **Extractor** - Extracts signed transaction for broadcast

**Usage:**

```cpp
#include <pst/pst.h>
#include <pst/pst_wallet.h>

// Create PST from inputs and outputs
std::vector<COutPoint> inputs = {{txid, 0}};
std::vector<CTxOut> outputs = {{amount, scriptPubKey}};
auto pst = pst::CreatePST(inputs, outputs);

// Update with UTXO information
pst::UpdatePSTInput(pst, 0, utxo, std::nullopt, hdKeypaths);

// Sign with wallet
pst::WalletSigningProvider provider(&wallet);
size_t signed_count = pst::SignPST(pst, provider, SIGHASH_ALL);

// Finalize and extract
pst::FinalizePST(pst);
auto tx = pst::ExtractTransaction(pst);

// Serialize for transfer
std::string base64 = pst.ToBase64();

// Deserialize
auto decoded = pst::PartiallySignedTransaction::FromBase64(base64);
```

**Analysis:**

```cpp
// Check what's missing
auto analysis = pst::AnalyzePST(pst);
// analysis.inputs_total, inputs_signed, inputs_finalized
// analysis.is_complete, is_signable
// analysis.missing_utxo, missing_sigs
// analysis.fee (if UTXOs available)
```

**Combining PSTs:**

```cpp
// Combine PSTs from multiple signers
std::vector<pst::PartiallySignedTransaction> psts = {pst1, pst2};
auto combined = pst::CombinePSTs(psts);
```

**PST Format:**
- Magic bytes: `pst\xff\x00`
- Key-value map structure with typed fields
- Base64 encoding for text transfer (starts with `cHN0`)
- Hex encoding also supported

### Consensus Parameters

Use `Consensus::Params` (capital C), not `consensus::Params`.

### Consensus Validation

The consensus layer includes critical validations that cannot be changed after launch:

**Block Validation (CheckBlockHeaderWithPoW, ContextualCheckBlock)**:
- Timestamp must not be >2 hours in future
- Timestamp must be > median time past (11 blocks)
- Timestamp must be >= parent - 10 minutes (monotonicity)
- nBits must match expected difficulty
- Merkle root must match computed value

**Coinbase Validation**:
- Height encoded in scriptSig (BIP34 style)
- Height must be >= 0 (negative height rejected)
- Coinbase value <= subsidy + fees (overflow protected)

**Script Validation**:
- Dilithium signature size: exactly 4627 bytes
- Dilithium pubkey size: exactly 2592 bytes
- Sigop counting handles malformed scripts safely

**Value Overflow Protection**:
- All amount accumulations check MoneyRange() before adding
- Input/output totals verified against MAX_MONEY

### PoW Verification

```cpp
// Use the global PoW instance
if (mining::GetPoW().IsInitialized()) {
    bool valid = mining::GetPoW().CheckProof(header);
}
```

### Block Template Generation

Use `BlockAssembler` to create block templates:

```cpp
#include <mining/block_template.h>

// Configure template options
mining::BlockTemplateOptions options;
options.coinbaseOutputScript = coinbaseScript;
options.nBlockMaxWeight = mining::DEFAULT_BLOCK_MAX_WEIGHT;  // 4M weight units
options.blockMinFeeRate = 1.0;  // sat/vB minimum

// Create template
mining::BlockAssembler assembler(chainman, params, mempool, options);
auto tmpl = assembler.CreateNewBlock();

// Access template data
const CBlock& block = tmpl->block;
size_t totalWeight = tmpl->nTotalWeight;
CAmount totalFees = tmpl->nTotalFees;
const auto& packageFeerates = tmpl->m_package_feerates;
```

**Weight-based accounting** (SegWit-compatible):
- `WITNESS_SCALE_FACTOR = 4`
- `TxEntry::nWeight` = size * 4 (no witness discount in INTcoin)
- `TxEntry::GetVirtualSize()` = (weight + 3) / 4

**Fee rate types**:
```cpp
mining::FeePerWeight fpw(fee, weight);  // Compare without division
mining::FeePerVSize fpvs(fpw);           // Convert to sat/vB
double satPerVB = fpw.ToSatPerVB();     // For display
```

**Smart template refresh** with `WaitAndCreateNewBlock`:
```cpp
mining::TipChangeNotifier notifier;

// Wait for tip change or fee increase
mining::BlockWaitOptions waitOpts;
waitOpts.timeout_ms = 30000;
waitOpts.fee_threshold = 1000;  // 1000 sat increase triggers refresh

auto newTmpl = mining::WaitAndCreateNewBlock(
    chainman, params, mempool, notifier,
    currentTmpl, waitOpts, options);
```

**Version bits signaling** (BIP9):
```cpp
int32_t version = mining::ComputeBlockVersion(chainman, params, pindexPrev);
// Returns 0x20000000 | signaling_bits
```

### Serialization

Use `SERIALIZE_METHODS` macro for primitives:

```cpp
SERIALIZE_METHODS(COutPoint, obj) {
    READWRITE(obj.hash, obj.n);
}
```

For more complex types, implement `Serialize` and `Unserialize` templates.

## Test Structure

Tests use Boost.Test framework:
- Fixtures: `BOOST_FIXTURE_TEST_SUITE(name, fixture)`
- Test cases: `BOOST_AUTO_TEST_CASE(name)`
- Assertions: `BOOST_CHECK`, `BOOST_REQUIRE`, `BOOST_CHECK_EQUAL`

Crypto tests require initialization:
```cpp
struct CryptoFixture {
    CryptoFixture() { crypto::Initialize(); }
    ~CryptoFixture() { crypto::Shutdown(); }
};
```

### Node Module

The node module (`src/node/`) integrates all components into a full node:

```cpp
node::NodeConfig config;
config.network = net::ChainType::MAINNET;  // or TESTNET, REGTEST, SIGNET
config.datadir = node::GetDefaultDataDir(config.network);
config.port = 2210;

node::Node node;
node.Initialize(config);
node.Start();
// ... node is running
node.Shutdown();
```

Network types use `net::ChainType` (not `NetworkType`), and network parameters use `net::ChainParams`:

```cpp
const net::ChainParams& params = net::GetChainParams(net::ChainType::MAINNET);
```

### Configuration File

Configuration is loaded from `intcoin.conf` in the data directory:

```cpp
#include <util/config.h>

// Initialize configuration
std::vector<std::string> errors;
util::InitConfig(argc, argv, defaultDataDir, errors);

// Access configuration values
util::Config& config = util::GetConfig();
int port = config.GetInt("port", 2210);
bool debug = config.GetBool("debug", false);
auto nodes = config.GetMulti("addnode");

// Network sections: [main], [test], [signet], [regtest]
// Command line overrides config file
```

Configuration file format:
```ini
# intcoin.conf
port=2210
rpcuser=user
rpcpassword=secret

# Network-specific
[test]
port=12210

# Multi-value keys
addnode=192.168.1.1:2210
addnode=192.168.1.2:2210
```

### Mempool Persistence

Mempool is automatically saved to `mempool.dat` on shutdown and loaded on startup:

```cpp
// Save mempool (done automatically in Node::Shutdown)
mempool.SaveToDisk(path);

// Load mempool (done automatically in Node::InitMempool)
size_t loaded = mempool.LoadFromDisk(path, currentHeight);

// Control via config
persistmempool=1  // Enable (default)
persistmempool=0  // Disable
```

### Fork Protection

```cpp
consensus::ForkProtection forkProtection;
consensus::ForkProtectionConfig config;
config.max_reorg_depth = 100;
config.warning_reorg_depth = 6;
config.enforce_checkpoints = true;
forkProtection.Initialize(config);

// Add checkpoints
forkProtection.AddCheckpoint({0, genesisHash, "genesis"});

// Validate reorg before accepting
auto result = forkProtection.ValidateReorg(currentTip, currentHeight,
                                            newTip, newHeight, forkHeight);
if (result != consensus::ForkResult::OK) {
    // Handle based on result type
}
```

### Block Synchronization

The sync module uses namespace `blocksync` (not `sync`) to avoid conflict with POSIX `sync()`:

```cpp
blocksync::SyncManager syncMan;
blocksync::HeaderChain headerChain;
```

### Block Orphan Pool

Stores blocks that arrive before their parent:

```cpp
blocksync::OrphanPool orphanPool;

// Add orphan block (returns false if already exists or pool full)
orphanPool.AddOrphan(block, fromPeerId);

// When parent arrives, process waiting orphans
auto orphans = orphanPool.GetOrphansForParent(parentHash);
for (const auto& orphan : orphans) {
    ProcessBlock(orphan.block);
    orphanPool.RemoveOrphan(orphan.block.GetHash());
}

// Cleanup on peer disconnect
orphanPool.RemoveOrphansForPeer(peerId);

// Periodic expiration (removes orphans > 20 minutes old)
orphanPool.ExpireOldOrphans();
```

### Stale Tip Detection

Detect when block sync has stalled:

```cpp
auto& detector = blocksync::GetStaleTipDetector();

// Update on new blocks
detector.UpdateTip(height, blockTime);
detector.UpdateBestPeerHeight(peerHeight);
detector.SetIBDActive(isIBD);

// Check for problems
auto reason = detector.CheckStaleTip();
if (reason == blocksync::StaleTipReason::TIP_TOO_OLD) {
    // No new blocks in 30 min (5 min during IBD)
} else if (reason == blocksync::StaleTipReason::PEER_TIPS_AHEAD) {
    // Peers report 6+ blocks ahead of us
} else if (reason == blocksync::StaleTipReason::NO_PROGRESS) {
    // IBD stuck - no progress
}

// Quick check
if (detector.IsStale()) {
    // Request headers from all peers
}
```

### Headers Presync (DoS Protection)

Prevents memory exhaustion from low-difficulty header chains:

```cpp
blocksync::HeadersPresync presync;
presync.Initialize(minimumChainWork, genesisHash);

// Process headers during presync
for (const auto& header : headers) {
    auto result = presync.ProcessHeader(header);
    if (result == blocksync::PresyncResult::PRESYNC_COMPLETE) {
        // Sufficient work - transition to full header sync
        break;
    } else if (result == blocksync::PresyncResult::INVALID_HEADER) {
        // Disconnect peer
        break;
    } else if (result == blocksync::PresyncResult::MEMORY_LIMIT) {
        // 100K headers without sufficient work - disconnect
        break;
    }
}
```

### Compact Blocks (BIP152-style)

Efficient block relay using short transaction IDs:

```cpp
// Create compact block from full block
blocksync::CompactBlock cmpct = blocksync::CreateCompactBlock(block, nonce);

// Reconstruct from compact block + mempool
blocksync::CompactBlockReconstructor reconstructor;
reconstructor.InitFromCompactBlock(cmpct, &mempool);

if (reconstructor.IsComplete()) {
    auto block = reconstructor.GetBlock();
} else {
    // Request missing transactions
    auto missing = reconstructor.GetMissingIndexes();
    // ... send BlockTransactionsRequest ...
}
```

### Initial Block Download (IBD)

Check if the node is still catching up with the network:

```cpp
#include <sync/ibd.h>

// Check IBD state
if (blocksync::IsInitialBlockDownload()) {
    // Don't relay transactions
    // Don't request mempool
    // Fee estimation unreliable
}

// Update IBD state when chain tip changes
auto& ibd = blocksync::GetIBDState();
ibd.UpdateTip(height, blockTime, chainWork);
ibd.UpdateBestPeerHeight(peerHeight);
ibd.SetHeadersSynced(true);

// Get IBD progress
auto stats = ibd.GetStats();
// stats.progress: 0.0 to 1.0
// stats.tipAge: seconds since tip timestamp
```

IBD exits when:
1. Chain tip is recent (< 24 hours old)
2. Chain work meets minimum
3. Headers synced with peers

### Peer Sync Scoring

Track peer performance for optimal sync peer selection:

```cpp
#include <sync/peerscore.h>

blocksync::PeerSyncScorer scorer;

// Register peer
scorer.RegisterPeer(peerId);

// Record performance
scorer.RecordHeadersReceived(peerId, count, latency, valid);
scorer.RecordBlockReceived(peerId, bytes, latency, valid);
scorer.RecordStall(peerId);  // Penalize stalls

// Set peer capabilities
scorer.SetSupportsCompactBlocks(peerId, true);
scorer.SetHighBandwidthMode(peerId, true);

// Get best peers for sync
auto bestHeaderPeers = scorer.GetBestHeaderPeers(5);
auto bestBlockPeers = scorer.GetBestBlockPeers(5);
```

### Block Announcement Modes

Support headers vs inv announcement preferences:

```cpp
// Record peer preferences
syncman.RecordPeerPrefersHeaders(peerId);  // Peer sent SENDHEADERS
syncman.RecordSentSendHeaders(peerId);     // We sent SENDHEADERS

// Check announcement mode
if (syncman.ShouldAnnounceViaHeaders(peerId)) {
    // Send headers message
} else {
    // Send inv message
}

// Get peers for different announcement types
auto headerPeers = syncman.GetHeaderAnnouncementPeers();
auto hbPeers = syncman.GetHighBandwidthPeers();  // Compact block relay
```

### Checkpoint Validation Integration

Integrate checkpoint validation with sync:

```cpp
// Set checkpoint callback in sync manager
syncman.SetCheckpointCallback([&forkProtection](const uint256& hash, int height) {
    return forkProtection.CheckAgainstCheckpoints(hash, height);
});

// Set highest checkpoint callback for optimization
syncman.SetHighestCheckpointCallback([&forkProtection]() {
    auto cp = forkProtection.GetHighestCheckpoint();
    return cp ? cp->height : 0;
});
```

### Block Explorer

The explorer module provides a web interface on port 2280:

```cpp
explorer::ExplorerConfig config;
config.http_port = 2280;
config.ws_port = 2281;
config.bind_address = "0.0.0.0";

explorer::Explorer explorer;
explorer.Initialize(config, chainstate, utxoSet, mempool);
explorer.Start();
```

## Executables

The project builds three main executables:

### intcoind
Full node daemon. Manages chain state, P2P networking, mempool, and RPC server.

```bash
./bin/intcoind -datadir=/path/to/data -port=2210 -rpcport=2211
./bin/intcoind -testnet  # Uses port 12210, rpcport 12211
```

### intcoin-cli
RPC command-line client for interacting with intcoind.

```bash
./bin/intcoin-cli <command> [params]
./bin/intcoin-cli getblockchaininfo
./bin/intcoin-cli getblock <hash>
./bin/intcoin-cli -rpcconnect=192.168.1.100 -rpcport=2211 getpeerinfo
```

### intcoin-miner
Standalone miner with two connection modes:

**RPC Mode** (default) - Connects to intcoind via RPC:
```bash
./bin/intcoin-miner -address=<addr> -threads=4 -rpcconnect=127.0.0.1 \
    -rpcuser=user -rpcpassword=pass
```

**P2P Mode** - Connects directly to network (no intcoind required):
```bash
./bin/intcoin-miner -p2p -connect=51.155.97.192:2210 -address=<addr> -threads=4
```

P2P mode features:
- No intcoind dependency
- V2 encrypted transport (Kyber1024 + ChaCha20-Poly1305) - **always used**
- Automatic header synchronization
- Direct block submission

```bash
./bin/intcoin-miner -benchmark  # Test hashrate without mining
```

Note: V1 (unencrypted) transport is not supported. All connections use post-quantum V2 encryption.

## RPC Commands Reference

### Blockchain Commands
- `getblockchaininfo` - Get blockchain state
- `getbestblockhash` - Get tip block hash
- `getblockcount` - Get chain height
- `getblockhash <height>` - Get block hash at height
- `getblock <hash> [verbosity]` - Get block data
- `getblockheader <hash>` - Get block header
- `getchaintips` - Get chain tips
- `getdifficulty` - Get current difficulty
- `gettxout <txid> <n>` - Get UTXO info
- `gettxoutsetinfo` - Get UTXO set stats
- `getchaintxstats [nblocks] [blockhash]` - Get chain transaction statistics
- `getblockstats <hash_or_height> [stats]` - Get per-block statistics
- `waitfornewblock [timeout]` - Wait for new block
- `waitforblock <hash> [timeout]` - Wait for specific block
- `waitforblockheight <height> [timeout]` - Wait for block height
- `invalidateblock <hash>` - Mark block as invalid (stub)
- `reconsiderblock <hash>` - Reconsider invalid block (stub)

### Network Commands
- `getnetworkinfo` - Get network state
- `getpeerinfo` - Get connected peers
- `getconnectioncount` - Get connection count
- `addnode <ip:port> add|remove` - Manage nodes
- `ping` - Ping peers
- `setban <ip> add|remove` - Ban management
- `getaddrmaninfo` - Get address manager statistics
- `addpeeraddress <address> [port] [tried]` - Add peer address manually
- `getnodeaddresses [count] [network]` - Get known peer addresses

### Wallet Commands (Phase 5)
- `getnewaddress [label]` - Generate new address
- `getaddressinfo <addr>` - Get address details
- `listaddresses` - List wallet addresses
- `getbalance [minconf]` - Get wallet balance
- `getunconfirmedbalance` - Get unconfirmed balance
- `listunspent [minconf] [maxconf]` - List UTXOs
- `sendtoaddress <addr> <amount>` - Send INT
- `sendmany {"addr": amount, ...}` - Send to multiple
- `gettransaction <txid>` - Get wallet tx details
- `listtransactions [count] [skip]` - List wallet txs
- `signmessage <addr> <message>` - Sign message
- `verifymessage <addr> <sig> <msg>` - Verify signature
- `dumpprivkey <addr>` - Export private key
- `getwalletinfo` - Get wallet state

### Raw Transaction Commands (Phase 5)
- `getrawtransaction <txid> [verbose]` - Get raw tx
- `decoderawtransaction <hex>` - Decode raw tx
- `decodescript <hex>` - Decode script
- `createrawtransaction [inputs] {outputs}` - Create tx
- `signrawtransactionwithkey <hex> [keys]` - Sign tx
- `sendrawtransaction <hex> [maxfeerate] [maxburnamount]` - Broadcast tx with fee protection
- `testmempoolaccept [rawtxs]` - Test tx acceptance

### PST Commands (Partially Signed Transactions)
INTcoin uses PST (Partially Signed Transaction) format for multi-party signing workflows,
hardware wallet integration, and offline signing. Based on the same concepts as the
Bitcoin standard but adapted for Dilithium5 post-quantum signatures.

**Raw PST Commands:**
- `createpst [inputs] [outputs] [locktime]` - Create unsigned PST
- `decodepst <pst>` - Decode PST to JSON
- `analyzepst <pst>` - Analyze PST signing status
- `combinepst [psts]` - Combine multiple PSTs for same tx
- `finalizepst <pst> [extract]` - Finalize signed PST
- `utxoupdatepst <pst>` - Update PST with UTXO info from chain
- `joinpsts [psts]` - Join PSTs (for CoinJoin-style transactions)
- `converttopst <hex> [permitsigdata]` - Convert raw tx to PST

**Wallet PST Commands:**
- `walletcreatedfundedpst [inputs] [outputs] [locktime] [options]` - Create funded PST from wallet
- `walletprocesspst <pst> [sign] [sighashtype]` - Update and sign PST with wallet
- `signpst <pst> [sighashtype]` - Sign PST with wallet keys
- `sendpst <pst> [maxfeerate]` - Finalize and broadcast complete PST
- `descriptorprocesspst <pst> [descriptors] [sighashtype]` - Process PST with descriptors

### Mempool Commands (Phase 5)
- `getmempoolinfo` - Get mempool stats
- `getrawmempool [verbose]` - Get mempool txids
- `getmempoolentry <txid>` - Get mempool entry
- `getmempoolancestors <txid>` - Get tx ancestors
- `getmempooldescendants <txid>` - Get tx descendants
- `estimatesmartfee <conf_target>` - Estimate fee
- `getmempoolcluster <txid>` - Get cluster for CPFP evaluation (BIP-431)
- `gettxspendingprevout [outputs]` - Find mempool txs spending outputs

### Mining Commands (Phase 6)
- `getmininginfo` - Get mining stats
- `getnetworkhashps [nblocks]` - Get network hashrate
- `getblocktemplate [request]` - Get block template
- `submitblock <hex>` - Submit mined block
- `submitheader <hex>` - Submit block header
- `generatetoaddress <n> <addr>` - Mine blocks (regtest)
- `prioritisetransaction <txid> <dummy> <fee_delta>` - Prioritize tx

### Control Commands
- `help [command]` - Get help
- `stop` - Shutdown daemon
- `uptime` - Get daemon uptime
- `getmemoryinfo` - Get memory usage

## Network Discovery & Peer Management

### Address Manager

The address manager stores and selects peer addresses:

```cpp
net::AddrMan addrman;

// Add address from peer relay
addrman.AddAddress(service, sourceAddr);

// Mark successful connection
addrman.Good(service);

// Select address for outbound connection
auto addr = addrman.SelectAddress(50);  // 50% bias toward tried addresses

// Get addresses for ADDR relay
auto addrs = addrman.GetAddresses(1000);
```

### DNS Seeding

DNS seeds are queried at startup for initial peer discovery:

```cpp
net::DNSSeeder seeder;
seeder.Initialize(net::ChainType::MAINNET);

// Synchronous lookup
auto addrs = seeder.LookupSeeds();

// Asynchronous lookup
seeder.LookupSeedsAsync([](const std::vector<CService>& addrs) {
    // Add to address manager
});
```

DNS seeds (per network):
- Mainnet: seed.international-coin.org, seed2.international-coin.org, seed3.international-coin.org
- Testnet: testnet-seed.international-coin.org, etc.

### Peer Scoring

Track peer behavior and reputation:

```cpp
net::PeerScoring scoring;

// Record good behavior
scoring.RecordSuccess(peerId, net::ScoreCategory::BLOCK_VALID);

// Record bad behavior
scoring.RecordFailure(peerId, net::ScoreCategory::INVALID_TX, 5);

// Check peer status
int score = scoring.GetScore(peerId);  // 0-100
if (scoring.ShouldDisconnect(peerId)) {
    // Score < 10
}
if (scoring.ShouldBan(peerId)) {
    // Score < 0 or DoS attempt
}

// Get best peers for relay
auto bestPeers = scoring.GetBestPeers(8);
```

Score categories:
- BLOCK_VALID: +5, TX_VALID: +1, HEADERS_VALID: +2
- INVALID_BLOCK: -20, INVALID_TX: -5, SLOW_RESPONSE: -2
- DOS_ATTEMPT: -50 (auto-ban)

### Network Diversity

Prevent eclipse attacks by ensuring diverse peer connections:

```cpp
net::NetGroupManager diversity;

// Check if connection allowed (max 2 outbound per group)
if (diversity.AllowConnection(addr, false)) {
    diversity.RecordConnection(addr, false);
}

// Get diversity stats
size_t groups = diversity.GetGroupCount();
auto stats = diversity.GetGroupStats();  // connections per group
```

Network grouping (without ASMAP):
- IPv4: /16 prefix
- IPv6: /32 prefix
- Tor/I2P: Single group each

### ASMAP (Autonomous System Mapping)

Enhanced eclipse attack resistance via AS-aware peer selection:

```cpp
#include <net/asmap.h>

// Load ASMAP from file
net::ASMap asmap;
auto error = asmap.LoadFromFile("/path/to/asmap.dat");
if (error != net::ASMapError::OK) {
    LogPrintf("ASMAP error: %s\n", net::ASMapErrorToString(error));
}

// Query AS number for an address
net::CNetAddr addr;
addr.SetFromString("8.8.8.8");
uint32_t asn = asmap.GetMappedAS(addr);  // Returns 15169 (Google)

// Enable in AddrMan for AS-aware bucketing
addrman.SetASMap(asmap.GetData());

// Check if ASMAP is enabled
if (addrman.HasASMap()) {
    // Bucket selection uses AS numbers instead of IP prefixes
}

// Get AS number via AddrMan
uint32_t asn = addrman.GetMappedAS(addr);
```

**Configuration:**
```ini
# intcoin.conf
asmap=/path/to/asmap.dat
```

**ASMAP file format** (Bitcoin Core compatible):
- Binary trie encoding
- Bit 0: Match 0, recurse left
- Bit 1: Match 1, recurse right
- Bits 10: End, followed by encoded AS number
- AS numbers use unary length prefix encoding

When ASMAP is loaded:
- IPv4/IPv6 addresses are grouped by AS number
- Bucket selection diversifies across autonomous systems
- Privacy networks (Tor/I2P) are unaffected (no AS mapping)

### Transport Protocol

INTcoin supports two transport protocols with automatic fallback:

**V2 Transport** - Post-quantum encrypted (only supported transport):
- Kyber1024 key exchange (1568 byte public keys)
- ChaCha20-Poly1305 authenticated encryption
- Forward secrecy via ephemeral keys
- Session ID for connection binding

```cpp
// Create V2 transport
auto transport = net::CreateTransport(magic, isInitiator);

// Initiate handshake (client side)
std::vector<uint8_t> handshakeData;
transport->InitiateHandshake(handshakeData);
// Send handshakeData to peer...

// Process handshake response
size_t consumed;
std::vector<uint8_t> response;
auto result = transport->ProcessHandshake(receivedData, consumed, response);
if (result == net::TransportResult::SUCCESS && transport->IsReady()) {
    // Session established, can now encrypt/decrypt messages
}
```

Note: V1 (unencrypted) transport is not supported. All connections use post-quantum V2 encryption.

### Self-Connection Detection

Prevent connections to ourselves (wastes resources and causes protocol issues):

```cpp
auto& detector = net::GetSelfConnectionDetector();

// Register our listening addresses at startup
detector.AddLocalAddress(CService("0.0.0.0", 2210));
detector.AddLocalAddress(CService("::", 2210));

// For OUTBOUND connections: check IP only (we connect to their port, not ours)
if (detector.ShouldRejectOutbound(targetAddr)) {
    // Don't connect - it's us
}

// For INBOUND connections: check exact IP:port match
if (detector.ShouldReject(targetService)) {
    // Reject - it's us
}

// During VERSION handshake
if (detector.IsOurNonce(remoteNonce)) {
    // Disconnect - connected to ourselves
}
```

**Outbound vs Inbound Detection:**

The key insight is that outbound and inbound connections require different checks:

- **Outbound**: We connect to THEIR listening port, not ours. So we can't use port matching.
  Use `ShouldRejectOutbound()` or `IsLocal()` which check IP only.
- **Inbound**: They connect to OUR listening port, so exact IP:port match works.
  Use `IsSelfConnection()` or `ShouldReject()` which check IP:port.

```cpp
// IsLocal() - checks IP only, ignores port (for outbound)
if (detector.IsLocal(targetIP)) {
    // This IP is ours - loopback, bound address, or external IP
}

// ShouldRejectOutbound() - convenience wrapper around IsLocal()
if (detector.ShouldRejectOutbound(targetIP)) {
    // Don't try to connect to ourselves
}
```

Detection methods:
- **Loopback IPv4**: 127.0.0.0/8 addresses (always detected regardless of port)
- **Loopback IPv6**: ::1 address (always detected regardless of port)
- **Local bind**: Our bound IP addresses (ignores port for outbound, exact match for inbound)
- **External IP**: Our discovered public IP (via NAT-PMP, UPnP, or peer consensus)
- **Nonce matching**: VERSION message contains our random nonce

```cpp
// IsSelfConnection() for detailed reason (port-aware, for inbound)
SelfConnectReason reason = detector.IsSelfConnection(addr);
switch (reason) {
    case SelfConnectReason::LOOPBACK_IPV4:  // 127.x.x.x with our port
    case SelfConnectReason::LOOPBACK_IPV6:  // ::1 with our port
    case SelfConnectReason::LOCAL_BIND:     // Exact IP:port match
    case SelfConnectReason::EXTERNAL_IP:    // External IP with our port
    case SelfConnectReason::SAME_NONCE:     // Our VERSION nonce
        // Reject connection
    case SelfConnectReason::NOT_SELF:
        // Allow connection
}
```

External IP sources:
```cpp
// From NAT-PMP/PCP
detector.AddExternalAddress(addr, ExternalIPSource::NAT_PMP);

// From UPnP
detector.AddExternalAddress(addr, ExternalIPSource::UPNP);

// From -externalip command line option
detector.AddExternalAddress(addr, ExternalIPSource::MANUAL);

// Peer consensus (needs 3 matching reports)
if (detector.RecordPeerReportedAddress(peerSeesUsAs)) {
    // Reached consensus - this is our external IP
}
```

### Port Mapping (PCP/NAT-PMP)

Automatic port forwarding through NAT gateways using PCP (RFC 6887) with NAT-PMP (RFC 6886) fallback:

```cpp
#include <net/pcp.h>

// Configure and initialize
net::PCPConfig config;
config.enabled = true;
config.preferPCP = true;           // Try PCP first
config.fallbackToNatPmp = true;    // Fall back to NAT-PMP
config.defaultLifetime = 7200;     // 2 hours
config.renewalMargin = 300;        // Renew 5 min before expiry

net::InitializePCP(config);

// Add a port mapping
auto& client = net::GetPCPClient();
auto result = client.AddMapping(2210, net::PCPProtocol::TCP);

if (auto* mapping = std::get_if<net::PCPMappingResult>(&result)) {
    LogPrintf("Mapped %s -> %s (lifetime=%ds)\n",
              mapping->internalAddr.ToStringAddrPort(),
              mapping->externalAddr.ToStringAddrPort(),
              mapping->lifetime);
}

// Get current mappings
auto mappings = client.GetMappings();

// Get external address (discovered via PCP)
auto extAddr = client.GetExternalAddress();

// Remove mapping
client.RemoveMapping(2210, net::PCPProtocol::TCP);

// Shutdown (releases all mappings)
net::ShutdownPCP();
```

Low-level request functions:

```cpp
// Generate nonce for mapping
net::PCPNonce nonce = net::GeneratePCPNonce();

// Discover default gateway
auto gateway = net::QueryDefaultGateway(NET_IPV4);

// Get local addresses
auto localAddrs = net::GetLocalAddresses();

// Direct PCP request
auto result = net::PCPRequestPortMap(
    nonce, *gateway, localAddr, 2210,
    net::PCPProtocol::TCP, 7200,  // 2 hour lifetime
    std::chrono::milliseconds(2000), 3);

// Direct NAT-PMP request (IPv4 only)
auto natpmpResult = net::NATPMPRequestPortMap(
    *gateway, 2210, net::PCPProtocol::TCP, 7200,
    std::chrono::milliseconds(1000), 3);

// Delete mapping
net::DeletePortMapping(nonce, *gateway, localAddr, 2210, net::PCPProtocol::TCP);
```

PCP vs NAT-PMP:
- **PCP** (RFC 6887): IPv4/IPv6, mapping nonces, third-party mappings
- **NAT-PMP** (RFC 6886): IPv4 only, simpler protocol
- Both use UDP port 5351

### Netbase: DNS Lookup and Proxy Support

The netbase module provides DNS resolution, SOCKS5 proxy support, and low-level connection utilities:

```cpp
#include <net/netbase.h>

// DNS Lookup
auto addrs = net::LookupHost("seed.international-coin.org", 10, true);
auto service = net::Lookup("example.com:2210", 2210, true);
auto numericService = net::LookupNumeric("192.168.1.1:2210");

// Split host:port strings
std::string host;
uint16_t port = 2210;
net::SplitHostPort("[::1]:8333", port, host);  // host="::1", port=8333

// Check bad ports (ports blocked for P2P connections)
if (net::IsBadPort(22)) {  // SSH - true
    // Skip this peer
}

// Network name conversion
net::Network net = net::ParseNetworkString("onion");  // NET_ONION
std::string name = net::GetNetworkName(net::Network::I2P);  // "i2p"
```

#### SOCKS5 Proxy (RFC 1928/1929)

```cpp
// Configure proxy for a network
net::CService proxyAddr("127.0.0.1", 9050);
net::Proxy proxy(proxyAddr, true);  // true = Tor stream isolation
net::SetProxy(net::Network::ONION, proxy);

// Check if proxy is configured
net::Proxy retrieved;
if (net::GetProxy(net::Network::ONION, retrieved)) {
    // Use proxy
}

// Name proxy (used for hostname resolution)
net::SetNameProxy(proxy);
if (net::HaveNameProxy()) {
    // DNS lookups delegated to proxy
}

// Connect through proxy
bool proxyFailed;
auto sock = net::ConnectThroughProxy(proxy, "example.onion", 2210, proxyFailed);
```

#### Reachable Networks

```cpp
// Check/modify reachable networks (runtime)
net::g_reachable_nets.Contains(net::Network::ONION);  // true by default
net::g_reachable_nets.Remove(net::Network::ONION);    // Disable Tor
net::g_reachable_nets.Add(net::Network::ONION);       // Re-enable
net::g_reachable_nets.RemoveAll();                    // -onlynet mode
net::g_reachable_nets.Reset();                        // Restore defaults
```

### Network Permissions (-whitelist, -whitebind)

Grant special permissions to specific peers or subnets:

```cpp
#include <net/net_permissions.h>

// Permission flags
using net::NetPermissionFlags;
using net::NetPermissions;

// Check flags
if (NetPermissions::HasFlag(flags, NetPermissionFlags::NoBan)) {
    // Peer cannot be banned
}

// Combine flags
NetPermissionFlags flags = NetPermissionFlags::None;
NetPermissions::AddFlag(flags, NetPermissionFlags::Relay);
NetPermissions::AddFlag(flags, NetPermissionFlags::Mempool);

// Parse whitebind string (e.g., -whitebind=bloomfilter,relay@127.0.0.1:2210)
net::NetWhitebindPermissions whitebind;
std::string error;
if (net::NetWhitebindPermissions::TryParse("noban@127.0.0.1:2210", whitebind, error)) {
    // whitebind.m_service = 127.0.0.1:2210
    // whitebind.m_flags = NoBan | Download
}

// Parse whitelist string (e.g., -whitelist=relay@192.168.0.0/16)
net::NetWhitelistPermissions whitelist;
net::ConnectionDirection direction;
if (net::NetWhitelistPermissions::TryParse("out,relay@10.0.0.0/8", whitelist, direction, error)) {
    // whitelist.m_subnet = 10.0.0.0/8
    // direction = ConnectionDirection::Out
}
```

Available permission flags:
- `bloomfilter` - Allow BIP37 filtered block/tx requests
- `relay` - Relay transactions even in -blocksonly mode
- `forcerelay` - Always relay, even if in mempool (implies relay)
- `noban` - Cannot be banned for misbehavior (implies download)
- `download` - Allow getheaders during IBD
- `mempool` - Allow BIP35 mempool queries
- `addr` - Unlimited address requests
- `all` - All permissions combined

Connection direction modifiers:
- `in` - Apply to incoming connections (default)
- `out` - Apply to outgoing connections
- Both can be combined: `in,out,relay@...`

### Address Database Persistence

```cpp
#include <net/addrdb.h>

// Banlist persistence (JSON format)
net::CBanDB bandb(datadir / "banlist");
net::banmap_t bans;
bandb.Read(bans);   // Load bans
bandb.Write(bans);  // Save bans

// Peer addresses (handled by AddrMan internally)
net::LoadAddrman(datadir, addrman, error);
net::DumpPeerAddresses(datadir, addrman);

// Anchor peers (block-relay-only connections for eclipse resistance)
std::vector<net::CAddress> anchors = {addr1, addr2};
net::DumpAnchors(datadir / "anchors.dat", anchors);
auto loaded = net::ReadAnchors(datadir / "anchors.dat");
// Note: anchors.dat is deleted after reading (security measure)
```

### Privacy Networks (I2P, Tor, CJDNS)

INTcoin supports multiple privacy networks for anonymous peer connections.

#### I2P SAM Protocol

Native I2P support via SAM 3.1 protocol:

```cpp
#include <net/i2p.h>

// Create I2P session
net::SAMSession session;
auto result = session.Connect();  // Connect to SAM router (127.0.0.1:7656)
if (result == net::SAMResult::OK) {
    result = session.CreateSession("intcoin");  // Create transient destination

    // Get our I2P destination
    auto dest = session.GetDestination();
    std::cout << "I2P address: " << dest.ToBase32() << std::endl;

    // Connect to remote destination
    auto socket = session.StreamConnect("abcdef...xyz.b32.i2p");
}

// Constants
net::i2p::DEFAULT_SAM_PORT;      // 7656
net::i2p::DEFAULT_SAM_HOST;      // "127.0.0.1"
net::i2p::STREAM_CONNECT_TIMEOUT; // 120000ms
```

#### Tor Control Protocol

Hidden service management via Tor control port:

```cpp
#include <net/torcontrol.h>

// Constants
net::DEFAULT_TOR_CONTROL_PORT;  // 9051
net::DEFAULT_TOR_SOCKS_PORT;    // 9050

// Authentication methods (in priority order)
net::TorAuthMethod::SAFECOOKIE;     // Preferred
net::TorAuthMethod::COOKIE;
net::TorAuthMethod::HASHEDPASSWORD;
net::TorAuthMethod::NONE;

// Result codes
net::TorResult::SUCCESS
net::TorResult::AUTH_FAILED
net::TorResult::SERVICE_CREATE_FAILED
```

#### CJDNS Support

CJDNS uses the fc00::/8 IPv6 range with self-certifying addresses:

```cpp
#include <net/cjdns.h>

// Check if address is CJDNS
net::IsCJDNSAddress("fc00::1");  // true
net::IsCJDNSAddress("2001:db8::1");  // false

// Create CJDNS address from bytes
std::array<uint8_t, 16> bytes = {0xfc, 0x00, ...};
auto addr = net::CreateCJDNSAddress(bytes);
if (addr) {
    BOOST_CHECK(addr->GetNetwork() == net::Network::CJDNS);
}

// CJDNS uses standard IPv6 sockets
net::GetCJDNSSocketFamily();  // AF_INET6

// Constants
net::CJDNS_NET_BYTE;          // 0xFC
net::CJDNS_ADDR_SIZE;         // 16 (same as IPv6)
net::CJDNS_DEFAULT_ADMIN_PORT; // 11234
```

## Storage Layer Enhancements

### Database Obfuscation

All database values can be XOR-obfuscated with a random key for privacy:

```cpp
storage::DBOptions opts;
opts.obfuscate = true;  // Enable obfuscation (generates random key)
// Or provide a specific key:
opts.obfuscation_key = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};

auto db = storage::CreateDatabase("leveldb");
db->Open("/path/to/db", opts);

// Key is stored in database and loaded automatically on reopen
auto key = db->GetObfuscationKey();
```

### Database Format Versioning

Databases track their format version for upgrade support:

```cpp
auto db = storage::CreateDatabase("leveldb");
db->Open("/path/to/db");

// Check format version
uint32_t version = db->GetFormatVersion();
if (version < storage::DB_FORMAT_VERSION) {
    // Handle database upgrade
}
```

### Undo Data Checksums

Undo data includes SHA256 checksums for integrity verification:

```cpp
storage::BlockUndo undo;
undo.vtxundo.push_back({...});

// Get checksum
uint256 checksum = undo.GetChecksum();

// UndoDataWrapper handles serialization with checksum
storage::UndoDataWrapper wrapper;
wrapper.version = storage::UndoDataWrapper::VERSION_WITH_CHECKSUM;
wrapper.undo = undo;
wrapper.checksum = undo.GetChecksum();

// Deserialization verifies checksum automatically
// Throws std::runtime_error on mismatch
```

### Dirty Entry Tracking

CCoinsViewCache tracks dirty entries for efficient flushes:

```cpp
storage::CCoinsViewCache cache(&baseUtxoSet);

// Add coins (marked dirty)
cache.AddCoin(outpoint, coin);

// Check dirty state
size_t dirtyCount = cache.GetDirtyCount();
bool hasUnflushed = cache.HasUnflushedData();

// Flush only writes dirty entries (30-50% faster)
cache.Flush();

// Uncache clean entries to reduce memory
cache.Uncache(outpoint);  // Returns false for dirty entries
```

### Block Pruning

Configurable pruning to limit disk usage:

```cpp
auto store = storage::CreateBlockStore("leveldb");
store->Init(datadir);

// Set prune target (1 GB)
store->SetPruneTarget(1024 * 1024 * 1024);

// Check prunable files
auto prunableFiles = store->GetPrunableFiles(pruneHeight);
uint64_t prunableSize = store->GetPrunableSize(pruneHeight);

// Prune (keeps 288 blocks for reorg safety)
int32_t pruned = store->PruneBlockFiles(pruneHeight, 288);

// Check if a file was pruned
if (store->IsPruned(fileNumber)) {
    // Block data not available
}
```

### Block File Time Tracking

Block files track access times for LRU-based pruning decisions:

```cpp
storage::BlockFileInfo info = store->GetFileInfo(fileNumber);
int64_t lastAccess = info.nLastAccess;  // Unix timestamp
bool canPrune = info.CanPrune(pruneHeight);
```
