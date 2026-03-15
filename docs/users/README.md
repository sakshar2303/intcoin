# INTcoin User Documentation

Welcome to INTcoin, the post-quantum cryptocurrency.

## What is INTcoin?

INTcoin is a cryptocurrency designed to be secure against both classical computers and future quantum computers. Unlike traditional chains which use ECDSA signatures (vulnerable to quantum attacks), INTcoin uses Dilithium5 signatures which remain secure even against quantum computers.

## Key Features

- **Post-Quantum Security**: Uses Dilithium5 signatures and Kyber1024 key exchange
- **ASIC-Resistant Mining**: RandomX proof-of-work for fair CPU mining
- **Modern Hashing**: SHA3-256 (Keccak) for all hashing operations
- **Encrypted P2P**: All peer connections are encrypted by default

## Quick Start

### Installation

Download the latest release from [international-coin.org](https://international-coin.org/download/).

### Running INTcoin

**GUI Wallet:**
```bash
./intcoin-qt
```

**Command Line:**
```bash
./intcoind
./intcoin-cli getblockchaininfo
```

### Creating a Wallet

1. Start `intcoin-qt`
2. The wallet is created automatically on first run
3. **Important**: Write down your seed phrase and store it safely

### Receiving INTcoin

1. Click "Receive" in the wallet
2. Copy your address (starts with `int1q...`)
3. Share this address with the sender

### Sending INTcoin

1. Click "Send" in the wallet
2. Enter the recipient's address
3. Enter the amount
4. Click "Send"

## Mining

INTcoin uses RandomX, designed for CPU mining. GPU and ASIC mining provide no advantage.

**Start mining in GUI:**
1. Go to the "Mining" tab
2. Set the number of threads
3. Click "Start Mining"

**Command line miner:**
```bash
./intcoin-miner --address=int1q... --threads=4
```

See [Mining Guide](mining.md) for details.

## Addresses

INTcoin uses Bech32 addresses with the `int1q` prefix:
```
int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y
```

- Mainnet: `int1q...`
- Testnet: `tint1q...`
- Signet: `sint1q...`

## Configuration

Configuration file location:
- Linux: `~/.intcoin/intcoin.conf`
- macOS: `~/Library/Application Support/INTcoin/intcoin.conf`
- Windows: `%APPDATA%\INTcoin\intcoin.conf`

Example configuration:
```ini
# Network
port=2210
rpcport=2211

# Mining
miningthreads=4

# Security
disablewallet=0
```

## Security

### Backup Your Wallet

**Seed Phrase**: Write down your 24-word seed phrase when creating a wallet. This is the ONLY way to recover your funds if you lose access.

**Wallet File**: The wallet file is at:
- Linux: `~/.intcoin/wallets/default/wallet.dat`
- macOS: `~/Library/Application Support/INTcoin/wallets/default/wallet.dat`

### Encryption

Always encrypt your wallet with a strong password:
```bash
intcoin-cli encryptwallet "your-strong-password"
```

## Troubleshooting

### Node won't sync

1. Check your internet connection
2. Ensure port 2210 is open in your firewall
3. Try adding seed nodes manually in `intcoin.conf`:
   ```
   addnode=seed.international-coin.org
   ```

### Wallet won't load

1. Ensure only one instance of INTcoin is running
2. Check disk space
3. Try starting with `-rescan`

### Mining shows 0 H/s

1. Ensure you have 4GB+ free RAM (RandomX requirement)
2. Try reducing thread count
3. Check CPU temperature (may be throttling)

## Getting Help

- Website: [international-coin.org](https://international-coin.org)
- Discord: [discord.gg/Y7dX4Ps2Ha](https://discord.gg/Y7dX4Ps2Ha)
- GitHub: [github.com/INT-devs/intcoin](https://github.com/INT-devs/intcoin)
