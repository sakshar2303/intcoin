# Node Monitoring

INTcoin includes an embedded Prometheus metrics endpoint for production monitoring. No external exporter tools are needed — metrics are served directly by intcoind.

## Quick Start

1. Enable metrics in `intcoin.conf`:
```ini
metrics=1
metricsport=9090
metricsbind=127.0.0.1
```

2. Verify metrics are available:
```bash
curl http://127.0.0.1:9090/metrics
```

3. Add to Prometheus `prometheus.yml`:
```yaml
scrape_configs:
  - job_name: 'intcoin'
    static_configs:
      - targets: ['127.0.0.1:9090']
        labels:
          network: 'mainnet'
```

## Configuration

| Option | Default | Description |
|--------|---------|-------------|
| `metrics` | `0` | Enable metrics endpoint (`1` to enable) |
| `metricsport` | `9090` | HTTP port for metrics |
| `metricsbind` | `127.0.0.1` | Bind address (`0.0.0.0` for remote access) |

### Per-Network Configuration

```ini
# intcoin.conf
metrics=1
metricsport=9090

[test]
metricsport=19090

[signet]
metricsport=29090
```

## Available Metrics

### Blockchain

| Metric | Type | Description |
|--------|------|-------------|
| `intcoin_blocks` | gauge | Current block height |
| `intcoin_difficulty` | gauge | Current mining difficulty |
| `intcoin_chainwork` | gauge | Total accumulated chain work |
| `intcoin_verification_progress` | gauge | Sync progress (0.0 to 1.0) |
| `intcoin_size_on_disk` | gauge | Blockchain size in bytes |

### Mempool

| Metric | Type | Description |
|--------|------|-------------|
| `intcoin_mempool_size` | gauge | Number of transactions in mempool |
| `intcoin_mempool_bytes` | gauge | Total mempool size in bytes |

### Network

| Metric | Type | Description |
|--------|------|-------------|
| `intcoin_connections` | gauge | Total peer connections |
| `intcoin_connections_in` | gauge | Inbound connections |
| `intcoin_connections_out` | gauge | Outbound connections |

### Mining

| Metric | Type | Description |
|--------|------|-------------|
| `intcoin_hashrate` | gauge | Estimated network hashrate (H/s) |

### Wallet

| Metric | Type | Description |
|--------|------|-------------|
| `intcoin_wallet_balance` | gauge | Wallet balance in base units (only if wallet loaded) |

### System

| Metric | Type | Description |
|--------|------|-------------|
| `intcoin_uptime_seconds` | gauge | Node uptime in seconds |
| `intcoin_version_info` | gauge | Version information (labels: version, network) |

## Grafana Dashboard

Import the following JSON dashboard or build your own using the metrics above.

### Recommended Panels

**Overview Row:**
- Block height (single stat)
- Peer connections (gauge)
- Mempool size (single stat)
- Sync progress (percentage bar)

**Blockchain Row:**
- Block height over time (graph)
- Difficulty over time (graph)
- Chain work (graph)

**Network Row:**
- Connections (inbound vs outbound, stacked)
- Peer count over time (graph)

**Mempool Row:**
- Transaction count over time (graph)
- Mempool bytes over time (graph)

**Mining Row:**
- Network hashrate over time (graph)

### Example Grafana Queries

```promql
# Block height
intcoin_blocks

# Blocks per minute (rate)
rate(intcoin_blocks[5m]) * 60

# Sync progress percentage
intcoin_verification_progress * 100

# Connection ratio
intcoin_connections_in / intcoin_connections

# Mempool growth rate
rate(intcoin_mempool_bytes[5m])
```

## Alerting

### Prometheus Alert Rules

```yaml
groups:
  - name: intcoin
    rules:
      - alert: NodeDown
        expr: up{job="intcoin"} == 0
        for: 5m
        annotations:
          summary: "INTcoin node is down"

      - alert: NoPeers
        expr: intcoin_connections == 0
        for: 10m
        annotations:
          summary: "INTcoin node has no peers"

      - alert: SyncStalled
        expr: changes(intcoin_blocks[30m]) == 0 and intcoin_verification_progress < 0.999
        for: 30m
        annotations:
          summary: "Blockchain sync has stalled"

      - alert: MempoolFull
        expr: intcoin_mempool_bytes > 200000000
        for: 5m
        annotations:
          summary: "Mempool exceeds 200MB"

      - alert: LowPeerCount
        expr: intcoin_connections < 3
        for: 15m
        annotations:
          summary: "Fewer than 3 peer connections"
```

## Multi-Node Monitoring

For monitoring multiple nodes (mainnet, testnet, signet):

```yaml
scrape_configs:
  - job_name: 'intcoin-mainnet'
    static_configs:
      - targets: ['51.155.97.192:9090']
        labels:
          network: 'mainnet'
          server: 'uk'
      - targets: ['74.208.112.43:9090']
        labels:
          network: 'mainnet'
          server: 'us'
      - targets: ['87.106.23.239:9090']
        labels:
          network: 'mainnet'
          server: 'eu'

  - job_name: 'intcoin-testnet'
    static_configs:
      - targets: ['51.155.97.192:19090']
        labels:
          network: 'testnet'
          server: 'uk'

  - job_name: 'intcoin-signet'
    static_configs:
      - targets: ['51.155.97.192:29090']
        labels:
          network: 'signet'
          server: 'uk'
```

## Security

- Bind to `127.0.0.1` by default (local access only)
- No authentication (read-only, public blockchain data)
- For remote access, use SSH tunnel or reverse proxy with authentication
- Do not expose metrics port directly to the internet without a firewall

```bash
# SSH tunnel for remote Grafana access
ssh -L 9090:127.0.0.1:9090 user@server
```

## Firewall Rules

If exposing metrics on the network:

```bash
# Allow only Prometheus server
ufw allow from <prometheus_ip> to any port 9090

# Or use iptables
iptables -A INPUT -p tcp --dport 9090 -s <prometheus_ip> -j ACCEPT
iptables -A INPUT -p tcp --dport 9090 -j DROP
```
