# INTcoin USDT Tracepoints

INTcoin includes User Statically Defined Tracing (USDT) probes that can be
attached at runtime using bpftrace or other eBPF tools. When not being traced,
these probes have zero overhead - they compile down to NOPs.

## Building with tracing support

```bash
cd depends && make -j$(nproc) && cd ..
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DENABLE_TRACING=ON
cmake --build build
```

This requires the `sys/sdt.h` header from systemtap:

- **Debian/Ubuntu:** `apt install systemtap-sdt-dev`
- **Fedora/RHEL:** `dnf install systemtap-sdt-devel`
- **Arch:** `pacman -S systemtap`

## Available tracepoints

All tracepoints use provider name `intcoin`.

| Tracepoint | Arguments | Description |
|---|---|---|
| `validation_block_connected` | height (int32), hash (string) | Block connected to chain |
| `validation_block_disconnected` | height (int32), hash (string) | Block disconnected (reorg) |
| `mempool_added` | txid (string), vsize (int64) | Transaction entered mempool |
| `mempool_removed` | txid (string), reason (string), vsize (int64) | Transaction left mempool |
| `mempool_rejected` | txid (string) | Transaction rejected |
| `net_message_received` | peer_id (int64), msg_type (string), size (int64) | P2P message received |
| `net_message_sent` | peer_id (int64), msg_type (string), size (int64) | P2P message sent |
| `net_peer_connected` | peer_id (int64), addr (string) | Peer connected |
| `net_peer_disconnected` | peer_id (int64), addr (string) | Peer disconnected |
| `mining_block_found` | height (int32), hash (string) | Miner found valid block |
| `wallet_transaction_added` | txid (string), amount (int64) | Wallet transaction added |

## Running bpftrace scripts

All scripts are in `contrib/tracing/`. Run them as root while intcoind is running:

```bash
# Trace block connections
sudo bpftrace contrib/tracing/block_connected.bt -p $(pidof intcoind)

# Monitor mempool activity
sudo bpftrace contrib/tracing/mempool_monitor.bt -p $(pidof intcoind)

# Monitor P2P network messages
sudo bpftrace contrib/tracing/p2p_monitor.bt -p $(pidof intcoind)
```

## Listing available probes

Verify that tracepoints are embedded in the binary:

```bash
bpftrace -l 'usdt:./bin/intcoind:intcoin:*'
```

## Writing custom scripts

Example one-liner to count blocks per minute:

```bash
sudo bpftrace -e '
usdt:./bin/intcoind:intcoin:validation_block_connected {
    @blocks = count();
}
interval:s:60 {
    printf("Blocks in last minute: ");
    print(@blocks);
    clear(@blocks);
}
' -p $(pidof intcoind)
```

## Platform support

USDT tracepoints require Linux with eBPF support (kernel 4.9+). The tracing
macros compile to no-ops on other platforms, so builds succeed everywhere
regardless of the `ENABLE_TRACING` setting.
