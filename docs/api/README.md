# INTcoin API Reference

Comprehensive API documentation for INTcoin development.

## Core APIs

| Document | Description |
|----------|-------------|
| [primitives-api.md](primitives-api.md) | Core types: uint256, transactions, blocks, scripts, amounts |
| [crypto-api.md](crypto-api.md) | Post-quantum cryptography: Dilithium5, Kyber1024, SHA3-256 |
| [script-api.md](script-api.md) | Script interpreter and opcodes |
| [consensus-api.md](consensus-api.md) | Consensus rules and block validation |

## Network APIs

| Document | Description |
|----------|-------------|
| [network-api.md](network-api.md) | P2P networking, peer management, transport |
| [transport-api.md](transport-api.md) | V2 encrypted transport (Kyber1024 + ChaCha20-Poly1305) |
| [sync-api.md](sync-api.md) | Block synchronization, IBD, header sync |

## Storage APIs

| Document | Description |
|----------|-------------|
| [storage-api.md](storage-api.md) | Database, UTXO set, block storage, pruning |
| [mempool-api.md](mempool-api.md) | Transaction pool, fee estimation, RBF |

## Wallet APIs

| Document | Description |
|----------|-------------|
| [wallet-api.md](wallet-api.md) | Key management, HD wallet, transaction building |
| [pst-api.md](pst-api.md) | Partially Signed Transactions |

## Mining APIs

| Document | Description |
|----------|-------------|
| [mining-api.md](mining-api.md) | Block templates, proof-of-work, version bits |

## Application APIs

| Document | Description |
|----------|-------------|
| [explorer-api.md](explorer-api.md) | Block explorer HTTP/WebSocket API |

---

## Quick Reference

### Key Sizes (ML-DSA-87 / Dilithium5)

| Type | Size |
|------|------|
| Public Key | 2592 bytes |
| Secret Key | 4896 bytes |
| Signature | 4627 bytes |

### Key Exchange (ML-KEM-1024 / Kyber1024)

| Type | Size |
|------|------|
| Public Key | 1568 bytes |
| Secret Key | 3168 bytes |
| Ciphertext | 1568 bytes |
| Shared Secret | 32 bytes |

### Monetary Constants

```cpp
constexpr CAmount COIN = 10000;  // 4 decimal places
constexpr CAmount MAX_MONEY = 2210000000000000000LL;  // 221 billion INT
```

### Network Ports

| Network | P2P Port | RPC Port |
|---------|----------|----------|
| Mainnet | 2210 | 2211 |
| Testnet | 12210 | 12211 |
| Signet | 22210 | 22211 |
| Regtest | 32210 | 32211 |

### HD Wallet

- **Coin type:** 2210 (BIP44)
- **Derivation:** SHAKE256-based (not BIP32/secp256k1)
- **Extended keys:** `ixpub`/`ixprv` encoding

### Script Opcodes

INTcoin uses post-quantum signature opcodes:
- `OP_CHECKSIG_DILITHIUM` - Verify Dilithium5 signature
- `OP_CHECKMULTISIG_DILITHIUM` - Verify multiple Dilithium5 signatures

---

## Common Patterns

### Error Handling

```cpp
#include <util/result.h>

util::Result<int> Compute(int x) {
    if (x < 0) return util::Error<int>("negative input");
    return x * 2;
}

auto result = Compute(5);
if (result) {
    int value = *result;
} else {
    std::string error = ErrorString(result);
}
```

### Serialization

```cpp
struct MyData {
    uint32_t a;
    uint256 b;

    SERIALIZE_METHODS(MyData, obj) {
        READWRITE(obj.a, obj.b);
    }
};
```

### Threading

```cpp
mutable Mutex m_mutex;
int m_value GUARDED_BY(m_mutex);

void SetValue(int v) {
    LOCK(m_mutex);
    m_value = v;
}
```

---

## See Also

- [Developer Documentation](../developers/README.md) - Quick start and development guide
- [IIP Index](../iip/README.md) - INTcoin Improvement Proposals
- [Architecture](../ARCHITECTURE.md) - System architecture overview
