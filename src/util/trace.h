// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_UTIL_TRACE_H
#define INTCOIN_UTIL_TRACE_H

// USDT (User Statically Defined Tracing) tracepoints for INTcoin.
//
// These are no-ops when not being traced, with zero overhead in production.
// On Linux, use bpftrace or eBPF tools to attach to these tracepoints at
// runtime for live debugging without restarting the node.
//
// To enable at compile time:
//   cmake -B build -DENABLE_TRACING=ON
//
// Requires sys/sdt.h (systemtap-sdt-dev on Debian/Ubuntu).
//
// Example bpftrace usage:
//   bpftrace -e 'usdt:./intcoind:intcoin:validation_block_connected { printf("height=%d\n", arg0); }'

#ifdef ENABLE_TRACING
#include <sys/sdt.h>
#define TRACE(provider, name) DTRACE_PROBE(provider, name)
#define TRACE1(provider, name, a1) DTRACE_PROBE1(provider, name, a1)
#define TRACE2(provider, name, a1, a2) DTRACE_PROBE2(provider, name, a1, a2)
#define TRACE3(provider, name, a1, a2, a3) DTRACE_PROBE3(provider, name, a1, a2, a3)
#define TRACE4(provider, name, a1, a2, a3, a4) DTRACE_PROBE4(provider, name, a1, a2, a3, a4)
#define TRACE5(provider, name, a1, a2, a3, a4, a5) DTRACE_PROBE5(provider, name, a1, a2, a3, a4, a5)
#else
#define TRACE(provider, name)
#define TRACE1(provider, name, a1)
#define TRACE2(provider, name, a1, a2)
#define TRACE3(provider, name, a1, a2, a3)
#define TRACE4(provider, name, a1, a2, a3, a4)
#define TRACE5(provider, name, a1, a2, a3, a4, a5)
#endif

// ============================================================================
// Tracepoint catalog for INTcoin (provider: intcoin)
// ============================================================================
//
// --- Validation ---
// TRACE2(intcoin, validation_block_connected, height, hash_ptr)
//   Fires when a block is connected to the active chain.
//   arg0: int32_t  block height
//   arg1: const char*  block hash (hex string)
//
// TRACE2(intcoin, validation_block_disconnected, height, hash_ptr)
//   Fires when a block is disconnected during a reorg.
//   arg0: int32_t  block height
//   arg1: const char*  block hash (hex string)
//
// --- Mempool ---
// TRACE2(intcoin, mempool_added, txid_ptr, vsize)
//   Fires when a transaction is accepted into the mempool.
//   arg0: const char*  txid (hex string)
//   arg1: int64_t  virtual size in bytes
//
// TRACE3(intcoin, mempool_removed, txid_ptr, reason, vsize)
//   Fires when a transaction is removed from the mempool.
//   arg0: const char*  txid (hex string)
//   arg1: const char*  removal reason (e.g. "block", "conflict", "expired")
//   arg2: int64_t  virtual size in bytes
//
// TRACE1(intcoin, mempool_rejected, txid_ptr)
//   Fires when a transaction is rejected from the mempool.
//   arg0: const char*  txid (hex string)
//
// --- P2P Network ---
// TRACE3(intcoin, net_message_received, peer_id, msg_type_ptr, size)
//   Fires when a P2P message is received from a peer.
//   arg0: int64_t  peer id
//   arg1: const char*  message type (e.g. "block", "tx", "headers")
//   arg2: int64_t  message size in bytes
//
// TRACE3(intcoin, net_message_sent, peer_id, msg_type_ptr, size)
//   Fires when a P2P message is sent to a peer.
//   arg0: int64_t  peer id
//   arg1: const char*  message type
//   arg2: int64_t  message size in bytes
//
// TRACE2(intcoin, net_peer_connected, peer_id, addr_ptr)
//   Fires when a new peer connects.
//   arg0: int64_t  peer id
//   arg1: const char*  peer address (ip:port)
//
// TRACE2(intcoin, net_peer_disconnected, peer_id, addr_ptr)
//   Fires when a peer disconnects.
//   arg0: int64_t  peer id
//   arg1: const char*  peer address (ip:port)
//
// --- Mining ---
// TRACE2(intcoin, mining_block_found, height, hash_ptr)
//   Fires when the miner finds a valid block.
//   arg0: int32_t  block height
//   arg1: const char*  block hash (hex string)
//
// --- Wallet ---
// TRACE2(intcoin, wallet_transaction_added, txid_ptr, amount)
//   Fires when a wallet transaction is added or updated.
//   arg0: const char*  txid (hex string)
//   arg1: int64_t  amount in base units (COIN=10000)

#endif // INTCOIN_UTIL_TRACE_H
