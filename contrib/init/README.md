# INTcoin systemd Service Files

Service files for running INTcoin daemons and miners under systemd on Linux.

## Installation

1. Create the `intcoin` system user:

```bash
sudo useradd -r -m -s /bin/bash intcoin
```

2. Create the configuration directory and data directory:

```bash
sudo mkdir -p /etc/intcoin
sudo mkdir -p /var/lib/intcoin
sudo chown intcoin:intcoin /var/lib/intcoin
```

3. Copy your `intcoin.conf` to `/etc/intcoin/intcoin.conf` and set permissions:

```bash
sudo cp intcoin.conf /etc/intcoin/intcoin.conf
sudo chown intcoin:intcoin /etc/intcoin/intcoin.conf
sudo chmod 600 /etc/intcoin/intcoin.conf
```

4. Copy the desired service file(s) to `/etc/systemd/system/`:

```bash
sudo cp intcoind.service /etc/systemd/system/
sudo systemctl daemon-reload
```

5. Enable and start the service:

```bash
sudo systemctl enable intcoind
sudo systemctl start intcoind
```

## Available Services

| Service File | Description |
|---|---|
| `intcoind.service` | Mainnet full node daemon |
| `intcoind-testnet.service` | Testnet full node daemon |
| `intcoind-signet.service` | Signet full node daemon |
| `intcoin-miner.service` | Mainnet standalone miner (RPC mode) |
| `intcoin-miner-testnet.service` | Testnet standalone miner (RPC mode) |

## Configuring the Miner

The miner services use environment variables. Create an override file:

```bash
sudo systemctl edit intcoin-miner
```

Add your configuration:

```ini
[Service]
Environment=MINING_ADDRESS=int1qyouraddresshere
Environment=MINING_THREADS=6
Environment=RPC_PASSWORD=yourrpcpassword
```

Alternatively, create a drop-in file at `/etc/systemd/system/intcoin-miner.service.d/override.conf`.

## Monitoring

```bash
# Check status
sudo systemctl status intcoind

# View logs
sudo journalctl -u intcoind -f

# View miner logs
sudo journalctl -u intcoin-miner -f
```
