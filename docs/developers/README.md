# INTcoin Developer Documentation

## Architecture Overview

INTcoin is a modular cryptocurrency implementation using post-quantum cryptography.

### Layer Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                        APPLICATION LAYER                        │
│                    (Wallet, GUI, RPC, Miner)                    │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                        PROTOCOL LAYER                           │
│                  (P2P, Mempool, Validation)                     │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                        CONSENSUS LAYER                          │
│              (RandomX PoW, Digishield, Scripts)                 │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                     CRYPTOGRAPHIC LAYER                         │
│           (Dilithium5, Kyber1024, SHA3-256, ChaCha20)          │
└─────────────────────────────────────────────────────────────────┘
```

## Cryptographic Primitives

INTcoin uses exclusively post-quantum algorithms:

| Component | Algorithm | Security Level |
|-----------|-----------|----------------|
| Signatures | ML-DSA-87 (Dilithium5) | NIST Level 5 (128-bit PQ) |
| Key Exchange | Kyber1024 | NIST Level 5 (128-bit PQ) |
| Hashing | SHA3-256 | 128-bit collision resistance |
| AEAD | ChaCha20-Poly1305 | 256-bit key |

### Key Sizes

```cpp
// ML-DSA-87 (formerly Dilithium5)
constexpr size_t DILITHIUM5_PUBKEY_SIZE = 2592;
constexpr size_t DILITHIUM5_SECRETKEY_SIZE = 4896;
constexpr size_t DILITHIUM5_SIGNATURE_SIZE = 4627;

// Kyber1024
constexpr size_t KYBER1024_PUBKEY_SIZE = 1568;
constexpr size_t KYBER1024_SECRETKEY_SIZE = 3168;
constexpr size_t KYBER1024_CIPHERTEXT_SIZE = 1568;
constexpr size_t KYBER1024_SHARED_SECRET_SIZE = 32;
```

## Building from Source

### Prerequisites

- C++20 compiler (GCC 11+, Clang 14+, MSVC 2022)
- CMake 3.20+
- liboqs 0.15.0+
- Boost 1.75+
- Qt 6.2+ (for GUI)

### Build Steps

```bash
# Install dependencies
./contrib/install-deps.sh

# Configure
cmake -B build -DCMAKE_BUILD_TYPE=Release

# Build
cmake --build build -j$(nproc)

# Run tests
ctest --test-dir build

# Install
cmake --install build
```

### Build Options

| Option | Default | Description |
|--------|---------|-------------|
| `-DBUILD_GUI=ON` | ON | Build Qt GUI |
| `-DBUILD_TESTS=ON` | ON | Build unit tests |
| `-DBUILD_MINER=ON` | ON | Build standalone miner |
| `-DENABLE_WALLET=ON` | ON | Enable wallet functionality |

## Project Structure

```
src/
├── crypto/                 # Cryptographic layer
│   ├── interface/          # Abstract interfaces
│   │   ├── signature.h     # ISignatureScheme
│   │   ├── kem.h           # IKeyEncapsulation
│   │   ├── hash.h          # IHashFunction, IHMAC, IHKDF
│   │   ├── aead.h          # IAEAD, IForwardSecretAEAD
│   │   ├── random.h        # RNG functions
│   │   └── types.h         # Common types
│   ├── impl/               # Implementations
│   │   ├── dilithium5/     # Dilithium5 signature
│   │   ├── kyber1024/      # Kyber1024 KEM
│   │   ├── sha3/           # SHA3-256, HMAC, HKDF
│   │   └── chacha20poly1305/
│   ├── crypto.h            # Main include
│   └── engine.cpp          # Runtime initialization
│
├── primitives/             # Core data structures
│   ├── transaction.h       # CTransaction, CTxIn, CTxOut
│   └── block.h             # CBlock, CBlockHeader
│
├── script/                 # Script engine
│   ├── script.h            # Opcodes, CScript, TxoutType
│   ├── interpreter.h/cpp   # EvalScript, VerifyScript, CScriptNum
│   └── sign.h/cpp          # SigningProvider, transaction signing
│
├── consensus/              # Consensus rules
│   └── params.h            # Consensus parameters
│
├── pow/                    # Proof-of-work
│   ├── randomx/            # RandomX implementation
│   └── digishield/         # Difficulty adjustment
│
├── net/                    # P2P networking
│   ├── net.cpp             # Connection management
│   └── v2transport.cpp     # Encrypted transport
│
├── wallet/                 # Wallet functionality
│   ├── wallet.cpp          # CWallet
│   └── scriptpubkeyman.cpp # Key management
│
└── qt/                     # GUI application
```

## Using the Crypto Layer

### Initialization

```cpp
#include <crypto/crypto.h>

int main() {
    // Initialize crypto subsystem (required once)
    crypto::Initialize();

    // ... use crypto functions ...

    // Cleanup
    crypto::Shutdown();
}
```

### Signing Transactions

```cpp
#include <crypto/crypto.h>

void SignTransaction(CMutableTransaction& tx, const CKey& key) {
    auto& sig_scheme = crypto::GetSignatureScheme();

    // Hash the transaction
    auto hasher = crypto::GetHasher();
    hasher->Update(tx.Serialize());
    auto hash = hasher->Finalize();

    // Sign
    crypto::SignatureBytes signature;
    auto err = sig_scheme.Sign(
        crypto::ByteSpan{key.data(), key.size()},
        crypto::ByteSpan{hash.data(), hash.size()},
        signature
    );

    if (err != crypto::CryptoError::OK) {
        throw std::runtime_error(crypto::CryptoErrorString(err));
    }

    // Add to witness
    tx.vin[0].scriptWitness.stack.push_back(signature);
}
```

### V2 Transport Handshake

```cpp
#include <crypto/crypto.h>

class V2Handshake {
    crypto::SecretKeyBytes m_our_sk;
    crypto::PublicKeyBytes m_our_pk;
    crypto::SharedSecretBytes m_shared_secret;

public:
    void Initialize() {
        auto& kem = crypto::GetKEM();
        kem.GenerateKeyPair(m_our_sk, m_our_pk);
    }

    const crypto::PublicKeyBytes& GetPublicKey() const {
        return m_our_pk;
    }

    void ProcessPeerKey(crypto::ByteSpan peer_pk) {
        auto& kem = crypto::GetKEM();

        crypto::CiphertextBytes ciphertext;
        kem.Encapsulate(peer_pk, ciphertext, m_shared_secret);

        // Send ciphertext to peer...
    }

    void ProcessPeerCiphertext(crypto::ByteSpan peer_ct) {
        auto& kem = crypto::GetKEM();
        kem.Decapsulate(m_our_sk, peer_ct, m_shared_secret);
    }
};
```

### Hashing

```cpp
#include <crypto/crypto.h>

// One-shot hash
auto hash = crypto::Hash256(data);

// Streaming hash
auto hasher = crypto::GetHasher();
hasher->Init();
hasher->Update(chunk1);
hasher->Update(chunk2);
auto result = hasher->Finalize();

// Address hash (20 bytes)
auto addr_hash = crypto::Hash160(pubkey_bytes);
```

### AEAD Encryption

```cpp
#include <crypto/crypto.h>

void EncryptMessage(
    crypto::ByteSpan key,
    crypto::ByteSpan nonce,
    crypto::ByteSpan plaintext,
    std::vector<uint8_t>& output
) {
    auto aead = crypto::GetAEAD();

    output.resize(plaintext.size() + aead->TagSize());

    aead->Encrypt(
        key, nonce,
        crypto::ByteSpan{},  // No AAD
        plaintext,
        crypto::MutableByteSpan{output.data(), output.size()}
    );
}
```

## Using the Script Engine

### Creating Standard Scripts

```cpp
#include <script/sign.h>

// P2PK (Pay to Public Key)
std::vector<uint8_t> pubkey = ...;  // 2592-byte ML-DSA-87 pubkey
CScript p2pk = GetP2PKScript(pubkey);

// P2PKH (Pay to Public Key Hash)
auto pkHash = crypto::Hash160(crypto::ByteSpan{pubkey.data(), pubkey.size()});
std::vector<uint8_t> pkHashVec(pkHash.begin(), pkHash.end());
CScript p2pkh = GetP2PKHScript(pkHashVec);

// OP_RETURN data carrier
std::vector<uint8_t> data = {...};
CScript nullData = GetNullDataScript(data);
```

### Signing Transactions

```cpp
#include <script/sign.h>
#include <crypto/crypto.h>

// Generate key pair
auto& sig_scheme = crypto::GetSignatureScheme();
crypto::SecretKeyBytes sk;
crypto::PublicKeyBytes pk;
sig_scheme.GenerateKeyPair(sk, pk);

// Set up signing provider
BasicSigningProvider provider;
provider.AddKey(pk, sk);

// Create and sign transaction
CMutableTransaction mtx;
mtx.vin.emplace_back(prevTxHash, 0);
mtx.vout.emplace_back(amount, scriptPubKey);

std::vector<CTxOut> prevOutputs = {...};
SignTransaction(provider, mtx, prevOutputs, SIGHASH_ALL);
```

### Verifying Scripts

```cpp
#include <script/interpreter.h>

// Set up signature checker
TransactionSignatureChecker checker(&tx, nIn, amount);

// Verify
ScriptError err;
bool valid = VerifyScript(
    scriptSig,
    scriptPubKey,
    SCRIPT_VERIFY_STANDARD,
    checker,
    &err
);

if (!valid) {
    std::cerr << "Script error: " << ScriptErrorString(err) << "\n";
}
```

### Computing Signature Hashes

```cpp
#include <script/interpreter.h>

CScript scriptCode = ...;  // Script being signed
uint256 sighash = SignatureHash(
    scriptCode,
    tx,
    nIn,              // Input index
    SIGHASH_ALL,      // Hash type
    amount            // Input value
);
```

## Extended Keys (ixpub/ixprv)

INTcoin uses extended key encoding for HD wallet support, similar to traditional xpub/xprv but adapted for post-quantum keys.

### Key Encoding Format

| Type | Prefix | Size | Encoded Length |
|------|--------|------|----------------|
| Extended Public Key | `ixpub1` | 2637 bytes | ~3600 chars |
| Extended Private Key | `ixprv1` | 7533 bytes | ~10300 chars |
| Testnet Public Key | `ixpub_test1` | 2637 bytes | ~3600 chars |
| Testnet Private Key | `ixprv_test1` | 7533 bytes | ~10300 chars |

### Extended Key Structure

```cpp
// Extended public key structure
struct CExtPubKey {
    uint8_t nDepth;           // Derivation depth (0 = master)
    uint32_t nFingerprint;    // Parent key fingerprint
    uint32_t nChild;          // Child index (with hardened bit if applicable)
    std::array<uint8_t, 32> chaincode;  // Chain code for derivation
    CPubKey pubkey;           // 2592-byte Dilithium5 public key
};

// Extended private key structure
struct CExtKey {
    uint8_t nDepth;
    uint32_t nFingerprint;
    uint32_t nChild;
    std::array<uint8_t, 32> chaincode;
    CKey key;                 // 4896-byte Dilithium5 secret key
    // Plus stored public key (Dilithium can't derive pubkey from secret)
};
```

### Using Extended Keys

```cpp
#include <wallet/hdchain.h>

// Create master key from seed
wallet::CExtKey masterKey;
std::array<uint8_t, 32> seed = {...};
masterKey.SetMaster(seed);

// Derive BIP44 path: m/44'/2210'/0'/0/0
wallet::CExtKey child44, child2210, child0, child_external, child_addr;
masterKey.Derive(child44, wallet::Hardened(44));
child44.Derive(child2210, wallet::Hardened(2210));
child2210.Derive(child0, wallet::Hardened(0));
child0.Derive(child_external, 0);
child_external.Derive(child_addr, 0);

// Encode to string
std::string encoded = child_addr.Encode(true);  // mainnet
// Result: ixprv1qpzry9x8gf2...

// Decode from string
auto decoded = wallet::CExtKey::Decode(encoded);
if (decoded) {
    // Use decoded->key
}

// Get extended public key (neuter)
wallet::CExtPubKey extPub = masterKey.Neuter();
std::string pubEncoded = extPub.Encode(true);
// Result: ixpub1qpzry9x8gf2...
```

### Key Derivation Paths

INTcoin uses BIP44-style paths with coin type 2210:

```
m / 44' / 2210' / account' / change / address_index
```

| Path Component | Value | Description |
|----------------|-------|-------------|
| purpose | 44' | BIP44 compliant |
| coin_type | 2210' | INTcoin (matches mainnet port) |
| account | 0', 1', ... | Account index (hardened) |
| change | 0 or 1 | 0 = external (receiving), 1 = internal (change) |
| address_index | 0, 1, ... | Address sequence |

**Note**: Due to properties of Dilithium5 signatures, child public key derivation from extended public keys is not supported. Extended public keys can be used for address generation and verification, but deriving new child keys requires the corresponding private key.

## P2P Mining Client

The standalone miner includes a lightweight P2P client for mining without running a full node.

### P2P Client Architecture

```cpp
#include <mining/p2p_client.h>

// P2P client states
enum class P2PState {
    DISCONNECTED,      // Not connected
    CONNECTING,        // TCP connection in progress
    VERSION_SENT,      // Version message sent
    VERACK_RECEIVED,   // Handshake complete
    CONNECTED,         // Connected, ready to sync
    SYNCING_HEADERS,   // Downloading headers
    READY,             // Synced, ready to mine
    ERROR              // Connection error
};
```

### Using the P2P Client

```cpp
#include <mining/p2p_client.h>

// Configure client
mining::P2PClientConfig config;
config.host = "51.155.97.192";
config.port = 2210;
config.testnet = false;
config.useV2Transport = true;  // Kyber1024 encrypted

// Create client
mining::P2PClient client(config);

// Connect and sync
if (client.Connect()) {
    // Wait for header sync
    while (!client.IsReady()) {
        client.ProcessIO();
    }

    std::cout << "Synced to height: " << client.GetBestHeight() << std::endl;
}

// Set up callbacks
client.SetNewTipCallback([](const CBlockHeader& header, int32_t height) {
    std::cout << "New tip at height " << height << std::endl;
});

client.SetBlockAcceptedCallback([](const uint256& hash, bool accepted) {
    std::cout << "Block " << hash.ToString() << (accepted ? " accepted" : " rejected") << std::endl;
});

// Create block template
CScript coinbaseScript;
coinbaseScript << OP_DUP << OP_HASH160 << addressHash << OP_EQUALVERIFY << OP_CHECKSIG;

auto tmpl = mining::CreateP2PBlockTemplate(client, coinbaseScript, "Miner Message");
if (tmpl && tmpl->IsValid()) {
    // Mine on tmpl->header
    // ...

    // Submit found block
    CBlock block;
    // ... fill block ...
    client.SubmitBlock(block);
}

// Cleanup
client.Disconnect();
```

### P2P Protocol Messages

The P2P client implements minimal protocol support:

| Message | Direction | Purpose |
|---------|-----------|---------|
| VERSION | Both | Initial handshake |
| VERACK | Both | Handshake acknowledgment |
| GETHEADERS | Out | Request block headers |
| HEADERS | In | Receive headers |
| INV | Both | Announce blocks |
| BLOCK | Out | Submit mined block |
| PING/PONG | Both | Keep connection alive |

### V2 Transport

P2P connections use V2 encrypted transport by default:

1. Exchange Kyber1024 ephemeral public keys
2. Encapsulate shared secret using Kyber KEM
3. Derive ChaCha20-Poly1305 session keys
4. All subsequent messages are authenticated-encrypted

Disable V2 transport with `config.useV2Transport = false` for compatibility with older nodes.

## AssumeUTXO

AssumeUTXO allows nodes to bootstrap quickly by loading a pre-validated UTXO set snapshot.

### How It Works

1. A trusted snapshot is created at a known block height
2. New nodes can load this snapshot to start with a complete UTXO set
3. The node can immediately start validating new blocks
4. Full validation of historical blocks proceeds in the background

### Creating Snapshots

```bash
# Via RPC (requires intcoind)
intcoin-cli dumptxoutset /path/to/snapshot.dat

# Response includes metadata:
# {
#   "path": "/path/to/snapshot.dat",
#   "height": 10000,
#   "blockhash": "0000000000000...",
#   "utxo_hash": "abcdef123456...",
#   "coins": 50000,
#   "txs": 10000
# }
```

### Snapshot Format

```cpp
// Snapshot file structure
struct UTXOSnapshotMetadata {
    uint32_t magic;        // 0x494E5455 ("INTU")
    uint32_t version;      // 1
    int32_t height;        // Block height
    uint256 blockhash;     // Block hash at height
    uint256 utxoSetHash;   // SHA256 of serialized UTXO set
    uint64_t nCoins;       // Number of UTXOs
    uint64_t nTxs;         // Cumulative transaction count
};
// Followed by serialized coins...
```

### Using Snapshots

```cpp
#include <storage/utxo.h>
#include <storage/chainstate.h>

// Load snapshot into UTXO set
storage::UTXOSnapshotMetadata metadata;
auto result = storage::LoadUTXOSnapshot(utxoSet, "/path/to/snapshot.dat", metadata);

if (result == storage::SnapshotResult::SUCCESS) {
    std::cout << "Loaded " << metadata.nCoins << " UTXOs at height " << metadata.height << std::endl;
}

// Validate a snapshot without loading
auto verifyResult = storage::VerifyUTXOSnapshot("/path/to/snapshot.dat", metadata);
if (verifyResult == storage::SnapshotResult::SUCCESS) {
    std::cout << "Snapshot is valid" << std::endl;
}
```

### Consensus Parameters

AssumeUTXO hashes are defined in consensus parameters:

```cpp
// In consensus/params.h
struct Params {
    struct AssumeUTXOData {
        int32_t height;         // Block height of snapshot
        uint256 blockhash;      // Block hash at that height
        uint256 utxoSetHash;    // Hash of serialized UTXO set
        uint64_t nCoins;        // Number of UTXOs
        uint64_t nTxs;          // Cumulative transaction count
    };

    std::vector<AssumeUTXOData> assumeutxo;

    const AssumeUTXOData* GetAssumeUTXO(int32_t height) const;
};
```

### RPC Commands

| Command | Description |
|---------|-------------|
| `dumptxoutset <path>` | Dump UTXO set to snapshot file |
| `loadtxoutset <path>` | Validate a snapshot file |

### Snapshot Result Codes

```cpp
enum class SnapshotResult {
    SUCCESS,             // Operation completed successfully
    OPEN_FAILED,         // Could not open file
    WRITE_FAILED,        // Write error
    READ_FAILED,         // Read error
    INVALID_MAGIC,       // Bad magic bytes (not a snapshot)
    INVALID_VERSION,     // Unsupported snapshot version
    HASH_MISMATCH,       // UTXO set hash doesn't match
    COIN_COUNT_MISMATCH, // Coin count doesn't match
};
```

## V2 Transport (Post-Quantum Encrypted P2P)

INTcoin uses V2 Transport for encrypted P2P communication using Kyber1024 key exchange.

### V2 vs V1 Transport

| Feature | V1 Transport | V2 Transport |
|---------|--------------|--------------|
| Encryption | None | ChaCha20-Poly1305 |
| Key Exchange | N/A | Kyber1024 KEM |
| Handshake | None | 4-message KEM exchange |
| Forward Secrecy | No | Yes |
| Post-Quantum | No | Yes (NIST Level 5) |

### V2 Handshake Protocol

```
 Initiator                              Responder
    |                                      |
    |-- PublicKey (1568 bytes) ----------->|
    |                                      |
    |<--------- PublicKey (1568 bytes) ----|
    |                                      |
    |-- Ciphertext (1568 bytes) ---------->|
    |                                      |
    |<-------- Ciphertext (1568 bytes) ----|
    |                                      |
    [Both derive session keys from shared secrets]
```

Both parties derive identical session keys using SHA3-256:
- Session ID: `SHA3(initiator_secret || responder_secret || "session_id")`
- Send Key: `SHA3(initiator_secret || responder_secret || direction_label)`
- Recv Key: (opposite direction)

### Using V2 Transport

```cpp
#include <net/transport.h>

// Create V2 transport (initiator)
std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};
auto transport = net::CreateTransport(magic, true /* v2 */, true /* initiator */);

// Initiate handshake
std::vector<uint8_t> handshakeData;
transport->InitiateHandshake(handshakeData);
// Send handshakeData to peer...

// Process handshake responses
size_t consumed;
std::vector<uint8_t> response;
while (!transport->IsReady()) {
    auto result = transport->ProcessHandshake(receivedData, consumed, response);
    if (result == net::TransportResult::SUCCESS && !response.empty()) {
        // Send response to peer
    }
}

// Encrypt/decrypt messages once established
if (transport->IsReady()) {
    // Encrypt
    net::CNetMessage msg;
    msg.header = net::CMessageHeader(magic, "ping", 8);
    msg.payload = {0, 1, 2, 3, 4, 5, 6, 7};

    std::vector<uint8_t> encrypted;
    transport->EncryptMessage(msg, encrypted);

    // Decrypt
    net::CNetMessage decrypted;
    size_t consumed;
    transport->DecryptMessage(encrypted, consumed, decrypted);
}
```

### Transport Constants

```cpp
namespace net::transport {
    // Kyber1024 sizes
    constexpr size_t V2_PUBKEY_SIZE = 1568;     // Kyber1024 public key
    constexpr size_t V2_CIPHERTEXT_SIZE = 1568; // Kyber1024 ciphertext

    // Message overhead
    constexpr size_t V2_HEADER_SIZE = 3;        // Encrypted length
    constexpr size_t V2_TAG_SIZE = 16;          // Poly1305 tag
    constexpr size_t V2_OVERHEAD = 19;          // Per-message overhead

    constexpr size_t V2_MAX_CONTENTS = 4 * 1024 * 1024;  // 4MB max message
}
```

### Session Verification

Each V2 session has a unique session ID that can be used for out-of-band verification:

```cpp
auto sessionId = transport->GetSessionId();
// Display or compare session ID to verify connection
```

## NAT-PMP Port Mapping

NAT-PMP (RFC 6886) allows nodes behind NAT firewalls to request port forwarding from the gateway router.

### Configuration

```cpp
#include <net/natpmp.h>

net::NatPmpConfig config;
config.enabled = true;               // Enable NAT-PMP
config.gatewayAddress = "";          // Auto-discover gateway
config.defaultLifetime = 3600;       // 1 hour mapping lifetime
config.renewalMargin = 120;          // Renew 2 minutes before expiry
config.requestTimeout = 5000;        // 5 second timeout
config.maxRetries = 3;               // Retry 3 times
```

### Basic Usage

```cpp
#include <net/natpmp.h>

net::NatPmpConfig config;
config.enabled = true;

net::NatPmpClient client(config);

// Initialize (discovers gateway, tests support)
auto result = client.Initialize();
if (result == net::NatPmpResult::SUCCESS) {
    std::cout << "Gateway: " << client.GetGatewayAddress() << std::endl;

    // Get external IP
    std::string externalIP;
    if (client.GetExternalAddress(externalIP) == net::NatPmpResult::SUCCESS) {
        std::cout << "External IP: " << externalIP << std::endl;
    }

    // Request port mapping
    net::PortMapping mapping;
    result = client.AddMapping(2210, 2210, net::Protocol::TCP, mapping);
    if (result == net::NatPmpResult::SUCCESS) {
        std::cout << "Mapped port " << mapping.externalPort
                  << " for " << mapping.lifetime << " seconds" << std::endl;
    }

    // Start background renewal thread
    client.StartRenewalThread();

    // ... application runs ...

    // Cleanup
    client.StopRenewalThread();
    client.RemoveAllMappings();
}
```

### Port Mapping Lifecycle

```cpp
// Check if mapping needs renewal
if (mapping.NeedsRenewal(60)) {  // Renew 60s before expiry
    client.RenewMappings();
}

// Check if mapping expired
if (mapping.IsExpired()) {
    // Re-request mapping
    client.AddMapping(...);
}

// Get all active mappings
auto mappings = client.GetMappings();
for (const auto& m : mappings) {
    std::cout << net::FormatMapping(m) << std::endl;
}
```

### Callbacks

```cpp
client.SetCallback([](const net::PortMapping& mapping, net::NatPmpResult result) {
    if (result == net::NatPmpResult::SUCCESS) {
        std::cout << "Mapping updated: " << net::FormatMapping(mapping) << std::endl;
    } else {
        std::cerr << "Mapping failed: " << net::NatPmpResultString(result) << std::endl;
    }
});
```

### Result Codes

| Code | Description |
|------|-------------|
| `SUCCESS` | Operation completed successfully |
| `NOT_INITIALIZED` | Client not initialized or disabled |
| `GATEWAY_NOT_FOUND` | Could not discover default gateway |
| `GATEWAY_UNREACHABLE` | Gateway address unreachable |
| `UNSUPPORTED` | Gateway doesn't support NAT-PMP |
| `MAPPING_FAILED` | Mapping request failed |
| `NETWORK_ERROR` | Network communication error |
| `TIMEOUT` | Request timed out |
| `INVALID_RESPONSE` | Malformed response from gateway |
| `REFUSED` | Gateway refused the request |

### Command Line Options

The `intcoind` daemon supports NAT-PMP via command line:

```bash
# Enable NAT-PMP with auto-discovery
intcoind -natpmp

# Specify gateway explicitly
intcoind -natpmp -natpmp-gateway=192.168.1.1

# Disable NAT-PMP (default)
intcoind -nonatpmp
```

## Block Explorer

INTcoin includes a built-in block explorer with web interface and REST API.

### Configuration

```cpp
#include <explorer/explorer.h>

explorer::ExplorerConfig config;
config.http_port = 2280;              // Web/API port
config.ws_port = 2281;                // WebSocket port for real-time updates
config.bind_address = "0.0.0.0";      // Listen on all interfaces
config.enable_websocket = true;       // Enable real-time updates
config.enable_api = true;             // Enable REST API
config.enable_rich_list = true;       // Enable rich list feature
config.rich_list_size = 100;          // Top 100 addresses
config.cache_ttl_seconds = 10;        // Cache lifetime
```

### Basic Usage

```cpp
#include <explorer/explorer.h>
#include <storage/chainstate.h>
#include <storage/utxo.h>

// Create explorer
explorer::Explorer exp;

// Initialize with data sources
exp.Initialize(config, chainstate, utxoSet, mempool);

// Start server
if (exp.Start()) {
    std::cout << "Explorer running at http://localhost:" << config.http_port << std::endl;
}

// Notify of new blocks/transactions
exp.NotifyNewBlock(block);
exp.NotifyNewTransaction(tx);

// Query data
auto stats = exp.GetNetworkStats();
auto block = exp.GetBlockByHeight(100);
auto address = exp.GetAddressStats("int1q...");

// Shutdown
exp.Stop();
```

### REST API Endpoints

| Endpoint | Description |
|----------|-------------|
| `GET /api/stats` | Network statistics |
| `GET /api/blocks?page=1&per_page=10` | List blocks |
| `GET /api/block/{hash_or_height}` | Block details |
| `GET /api/tx/{txid}` | Transaction details |
| `GET /api/address/{address}` | Address balance and stats |
| `GET /api/address/{address}/txs` | Address transactions |
| `GET /api/mempool` | Mempool contents |
| `GET /api/richlist?count=100` | Top addresses by balance |
| `GET /api/search?q={query}` | Search blocks, txs, addresses |

### WebSocket Events

Real-time updates via WebSocket on port 2281:

```javascript
const ws = new WebSocket('ws://localhost:2281');
ws.onmessage = (event) => {
    const data = JSON.parse(event.data);
    switch (data.type) {
        case 'NEW_BLOCK':
            console.log('New block:', data.payload);
            break;
        case 'NEW_TRANSACTION':
            console.log('New tx:', data.payload);
            break;
    }
};
```

### Command Line Options

```bash
# Enable explorer on daemon
intcoind -explorer
intcoind -explorer -explorerport=2280 -explorerwsport=2281

# Disable explorer (default)
intcoind -noexplorer
```

## Fork Protection

Fork protection monitors the blockchain for reorganizations and protects against deep reorgs, checkpoint violations, and eclipse attacks.

### Configuration

```cpp
#include <consensus/fork.h>

consensus::ForkProtectionConfig config;
config.max_reorg_depth = 100;              // Reject reorgs deeper than this
config.warning_reorg_depth = 6;            // Warn on reorgs deeper than this
config.allow_deep_reorg = false;           // Reject deep reorgs automatically
config.enforce_checkpoints = true;         // Enforce checkpoint validation
config.add_automatic_checkpoints = true;   // Add checkpoints for old blocks
config.automatic_checkpoint_depth = 2016;  // Checkpoint blocks this far back
config.stale_tip_age_seconds = 3600;       // Alert after 1 hour without blocks
config.finality_depth = 100;               // Blocks considered final
config.enforce_finality = false;           // Reject reorgs past finality
config.eclipse_detection_window = 10;      // Check last N blocks for diversity
```

### Basic Usage

```cpp
#include <consensus/fork.h>

consensus::ForkProtection fp;
fp.Initialize(config);

// Add checkpoints
fp.AddCheckpoint(consensus::Checkpoint(0, genesisHash, "Genesis"));
fp.AddCheckpoints(consensus::GetMainnetCheckpoints());

// Validate a potential reorg
auto result = fp.ValidateReorg(
    currentTip, currentHeight,
    newTip, newHeight,
    forkHeight
);

switch (result) {
    case consensus::ForkResult::OK:
        // Accept reorg
        break;
    case consensus::ForkResult::CHECKPOINT_VIOLATION:
        // Reject - would orphan checkpoint
        break;
    case consensus::ForkResult::DEEP_REORG_REJECTED:
        // Reject - too deep
        break;
}

// Notify of completed reorg
fp.NotifyReorg(oldTip, oldHeight, newTip, newHeight, forkHeight);

// Update current tip
fp.UpdateTip(hash, height, timestamp);

// Check for stale tip
if (fp.CheckStaleTip() == consensus::ForkResult::STALE_TIP) {
    std::cerr << "Warning: No new blocks received recently" << std::endl;
}

// Check for eclipse attack
if (fp.CheckEclipseAttack() == consensus::ForkResult::ECLIPSE_SUSPECTED) {
    std::cerr << "Warning: Possible eclipse attack detected" << std::endl;
}
```

### Checkpoints

Checkpoints are known-good block hashes that cannot be reorged past:

```cpp
// Add checkpoint
fp.AddCheckpoint(consensus::Checkpoint(100000, blockHash, "Description"));

// Check block against checkpoints
if (!fp.CheckAgainstCheckpoints(hash, height)) {
    // Block violates checkpoint
}

// Get highest checkpoint
auto highest = fp.GetHighestCheckpoint();
```

### Chain Lock

Lock the chain to prevent all reorgs (emergency use):

```cpp
fp.LockChain();    // Reject all reorgs
fp.UnlockChain();  // Allow reorgs again

if (fp.IsChainLocked()) {
    // Chain is locked
}
```

### Force Accept Reorg

Allow a specific deep reorg (admin override):

```cpp
fp.ForceAcceptReorg(newTip);

// Next validation of this tip will succeed
auto result = fp.ValidateReorg(..., newTip, ...);
// result == ForkResult::OK
```

### Block Finality

Check if a block is considered final (won't be reorged):

```cpp
if (fp.IsBlockFinal(height)) {
    // Block is final
}

int depth = fp.GetFinalityDepth();  // Default: 100 blocks
```

### Event Callbacks

```cpp
config.on_fork_event = [](const consensus::ForkEvent& event) {
    std::cout << "Fork event: " << consensus::ForkResultToString(event.type)
              << " depth=" << event.reorg_depth << std::endl;
};

config.on_deep_reorg_request = [](const consensus::ForkEvent& event) -> bool {
    // Return true to allow, false to reject
    return UserConfirm("Accept deep reorg?");
};
```

### Statistics

```cpp
auto stats = fp.GetStats();
std::cout << "Total reorgs: " << stats.total_reorgs << std::endl;
std::cout << "Max reorg depth: " << stats.max_reorg_seen << std::endl;
std::cout << "Checkpoint violations: " << stats.checkpoint_violations << std::endl;
```

### Result Codes

| Code | Description |
|------|-------------|
| `OK` | No issue, proceed normally |
| `SHALLOW_REORG` | Small reorg within limits |
| `DEEP_REORG_DETECTED` | Deep reorg detected |
| `DEEP_REORG_REJECTED` | Deep reorg rejected by policy |
| `CHECKPOINT_VIOLATION` | Block violates checkpoint |
| `INVALID_CHAIN` | Chain is invalid |
| `STALE_TIP` | No new blocks for too long |
| `COMPETING_CHAINS` | Multiple competing tips |
| `ECLIPSE_SUSPECTED` | Possible eclipse attack |

## Testing

### Running Unit Tests

```bash
# All tests
ctest --test-dir build

# Specific test suite
./build/bin/test_intcoin --run_test=crypto_tests

# With verbose output
./build/bin/test_intcoin --log_level=all
```

### Writing Tests

```cpp
#include <boost/test/unit_test.hpp>
#include <crypto/crypto.h>

BOOST_AUTO_TEST_SUITE(crypto_tests)

BOOST_AUTO_TEST_CASE(dilithium5_sign_verify) {
    crypto::Initialize();

    auto& sig = crypto::GetSignatureScheme();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig.GenerateKeyPair(sk, pk);

    std::vector<uint8_t> message = {1, 2, 3, 4, 5};
    crypto::SignatureBytes signature;

    auto err = sig.Sign(sk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);

    err = sig.Verify(pk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_SUITE_END()
```

## Contributing

1. Fork the repository
2. Create a feature branch
3. Write tests for new functionality
4. Ensure all tests pass
5. Submit a pull request

See [CONTRIBUTING.md](../../CONTRIBUTING.md) for detailed guidelines.
