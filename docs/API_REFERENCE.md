# INTcoin API Reference

This document provides an overview of INTcoin's APIs and links to detailed documentation.

## JSON-RPC API

The JSON-RPC API is the primary interface for interacting with the INTcoin daemon.

See [RPC.md](RPC.md) for the complete RPC command reference.

### Quick Start

```bash
# Get blockchain info
intcoin-cli getblockchaininfo

# Get wallet balance
intcoin-cli getbalance

# Send coins
intcoin-cli sendtoaddress <address> <amount>
```

### Connection Settings

| Parameter | Default | Description |
|-----------|---------|-------------|
| `-rpcport` | 2211 (mainnet), 12211 (testnet) | RPC server port |
| `-rpcuser` | - | RPC username |
| `-rpcpassword` | - | RPC password |
| `-rpcbind` | 127.0.0.1 | RPC bind address |

## Internal APIs

These APIs are for developers building on or contributing to INTcoin.

### Core APIs

| API | Description | Documentation |
|-----|-------------|---------------|
| Crypto | Post-quantum cryptography (Dilithium5, Kyber1024, SHA3) | [crypto-api.md](api/crypto-api.md) |
| Consensus | Block and transaction validation | [consensus-api.md](api/consensus-api.md) |
| Network | P2P networking and message handling | [network-api.md](api/network-api.md) |
| Script | Script interpreter and opcodes | [script-api.md](api/script-api.md) |
| Transport | V2 encrypted P2P transport | [transport-api.md](api/transport-api.md) |

### Cryptographic Layer

```cpp
#include <crypto/crypto.h>

// Initialize crypto subsystem
crypto::Initialize();

// Create Dilithium5 signature
auto signer = crypto::CreateDilithium5();
crypto::KeyPair keys;
signer->GenerateKeyPair(keys);

std::vector<uint8_t> signature;
signer->Sign(keys.secretKey, message, signature);

// Verify signature
bool valid = signer->Verify(keys.publicKey, message, signature);
```

See [CRYPTOGRAPHY.md](CRYPTOGRAPHY.md) for detailed cryptographic documentation.

### Storage Layer

```cpp
#include <storage/utxo.h>
#include <storage/blockstore.h>

// UTXO set operations
auto utxo = storage::CreateUTXOSet("disk");
utxo->Init(datadir);

storage::Coin coin;
if (utxo->GetCoin(outpoint, coin)) {
    // Process coin
}
```

See [STORAGE.md](STORAGE.md) for storage layer documentation.

### Wallet API

```cpp
#include <wallet/wallet.h>

// Create new wallet
wallet::Wallet w;
w.Create(walletPath, passphrase);

// Generate address
std::string address = w.GetNewAddress("label");

// Create transaction
wallet::TransactionBuilder builder(w);
builder.AddRecipient(destAddress, amount);
auto tx = builder.Build();
```

See [WALLET.md](WALLET.md) for wallet documentation.

## REST API (Block Explorer)

The block explorer provides a REST API on port 2280.

### Endpoints

| Endpoint | Method | Description |
|----------|--------|-------------|
| `/api/block/<hash>` | GET | Get block by hash |
| `/api/block/height/<n>` | GET | Get block by height |
| `/api/tx/<txid>` | GET | Get transaction |
| `/api/address/<addr>` | GET | Get address info |
| `/api/status` | GET | Get chain status |

### Example

```bash
curl http://localhost:2280/api/status
```

```json
{
  "height": 12345,
  "bestBlockHash": "000000...",
  "difficulty": 1.234,
  "connections": 8
}
```

## WebSocket API

Real-time updates are available via WebSocket on port 2281.

### Events

| Event | Description |
|-------|-------------|
| `block` | New block received |
| `tx` | New transaction in mempool |
| `hashrate` | Network hashrate update |

### Example

```javascript
const ws = new WebSocket('ws://localhost:2281');
ws.onmessage = (event) => {
  const data = JSON.parse(event.data);
  console.log('New block:', data.hash);
};
```

## See Also

- [DEVELOPER_GUIDE.md](DEVELOPER_GUIDE.md) - Developer onboarding guide
- [BUILDING.md](BUILDING.md) - Build instructions
- [TESTING.md](TESTING.md) - Testing guide
- [CLI.md](CLI.md) - Command-line interface reference
