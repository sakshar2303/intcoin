# INTcoin Signet

Signet is a controlled test network where block production is restricted to
a single authority key (BIP 325 adapted for post-quantum signatures).

## How It Works

1. A **challenge script** is hardcoded in consensus params (`SignetParams()`)
2. Each block's coinbase must contain a valid **signature** satisfying the challenge
3. The signature is stored in the coinbase witness commitment output (magic: `0xecc7daa2`)
4. Validation constructs virtual transaction pairs and verifies via the script interpreter
5. The genesis block is exempt from signature checks

This follows the same architecture as Bitcoin Core's signet implementation.

## Authority Key

The signet authority key is derived deterministically:

```
Seed:    "INTcoin Signet Authority 2026"
Hash:    SHA3-256(seed) -> 32-byte deterministic seed
Keygen:  Dilithium5 deterministic keypair from seed
Script:  <pubkey> OP_CHECKSIG_DILITHIUM
```

## Initial Setup (One-Time)

### 1. Generate the challenge script

Build the gen_challenge tool and run it:

```bash
# Build (requires crypto libraries)
g++ -std=c++20 -I src/ contrib/signet/gen_challenge.cpp \
    -o gen_challenge -lcrypto -loqs

# Generate challenge hex
./gen_challenge

# Also export private key for miner (keep secure!)
./gen_challenge --privkey
```

### 2. Hardcode the challenge in params.cpp

Paste the challenge hex output into `SignetParams()` in `src/consensus/params.cpp`:

```cpp
params.signet_challenge = ParseHex("4d...c0");  // <pubkey> OP_CHECKSIG_DILITHIUM
```

### 3. Import the authority key on the signing server

```bash
intcoin-cli -signet importprivkey <authority_privkey_hex>
```

## Network Parameters

| Parameter | Value |
|-----------|-------|
| P2P Port | 22210 |
| RPC Port | 22211 |
| Lightning Port | 22216 |
| Bech32 Prefix | sint |
| Block Time | 120 seconds |
| Magic Bytes | 49 4e 54 03 |

## DNS Seeds

- signet-seed1.international-coin.org (US - 74.208.112.43)
- signet-seed2.international-coin.org (EU - 87.106.23.239)
- signet-seed3.international-coin.org (UK - 51.155.97.192)

## Running a Signet Node

```bash
./intcoind -signet
```

## Mining Signet Blocks

Only the signet authority can produce valid blocks.

### Using the miner script

```bash
export SIGNET_ADDRESS=sint1q...
export RPC_PASSWORD=<password>
./contrib/signet/miner.sh start
./contrib/signet/miner.sh status
./contrib/signet/miner.sh stop
```

### Using systemd

```bash
sudo cp contrib/signet/intcoind-signet.service /etc/systemd/system/
sudo cp contrib/signet/intcoin-signet-miner.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now intcoind-signet
sudo systemctl enable --now intcoin-signet-miner
```

## Custom Signets

Create your own signet with a different challenge:

```bash
intcoind -signet -signetchallenge=<your_challenge_hex>
```

Each unique challenge produces a different network magic, preventing
cross-contamination between custom signets.

## Files

| File | Purpose |
|------|---------|
| `src/signet.h` | Signet validation interface |
| `src/signet.cpp` | Block signature validation (virtual tx pair) |
| `src/consensus/params.h` | `signet_blocks` flag and `signet_challenge` field |
| `contrib/signet/gen_challenge.cpp` | Authority key derivation and challenge generation |
| `contrib/signet/miner.sh` | Operational miner management script |
| `contrib/signet/intcoind-signet.service` | systemd service for signet node |
| `contrib/signet/intcoin-signet-miner.service` | systemd service for signet miner |
