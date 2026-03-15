# Medium Priority Fixes

This document describes medium priority improvements implemented in INTcoin Core.

## Compact Block Serialization

### Overview

Compact blocks (BIP152) allow efficient block relay by sending short transaction IDs instead of full transactions. Receivers can reconstruct blocks using transactions from their mempool.

### Changes

**Fixed `SendCmpctBlock`** ([netprocessing.cpp](../src/node/netprocessing.cpp)):

Previously sent full blocks as a workaround. Now properly creates and sends compact blocks:

```cpp
void NetProcessing::SendCmpctBlock(uint64_t peerId, const CBlock& block) {
    // Generate random nonce for short ID calculation
    uint64_t nonce = GetRandNonce();

    // Create compact block from full block
    blocksync::CompactBlock cmpct = blocksync::CreateCompactBlock(block, nonce);

    // Send compact block message
    m_connman->SendTypedMessage(peerId, "cmpctblock", cmpct);
}
```

**Fixed `SendGetBlockTxn`** ([netprocessing.cpp](../src/node/netprocessing.cpp)):

Now properly serializes `BlockTransactionsRequest` instead of requesting full blocks:

```cpp
void NetProcessing::SendGetBlockTxn(uint64_t peerId,
                                     const blocksync::BlockTransactionsRequest& req) {
    m_connman->SendTypedMessage(peerId, "getblocktxn", req);
}
```

**Fixed `SendBlockTxn`** ([netprocessing.cpp](../src/node/netprocessing.cpp)):

Now properly serializes `BlockTransactions` response:

```cpp
void NetProcessing::SendBlockTxn(uint64_t peerId,
                                  const blocksync::BlockTransactions& txs) {
    m_connman->SendTypedMessage(peerId, "blocktxn", txs);
}
```

### Benefits

1. **Bandwidth reduction**: Compact blocks are typically 90%+ smaller than full blocks
2. **Faster propagation**: Less data to transmit means faster block relay
3. **Particularly valuable for INTcoin**: Dilithium5 signatures are 4627 bytes each, so avoiding retransmission of known transactions provides significant savings

### Testing

See `src/test/sync_tests.cpp`:
- `compactblock_serialization_roundtrip`
- `blocktransactionsrequest_serialization`
- `blocktransactions_serialization`

---

## Fee Filter Calculation

### Overview

The `feefilter` message (BIP133) allows nodes to tell peers not to relay transactions below a minimum fee rate. This prevents bandwidth waste on transactions that won't be accepted.

### Changes

**Fixed `PassesFeeFilter`** ([netprocessing.cpp](../src/node/netprocessing.cpp)):

Previously accepted all transactions when a fee filter was set. Now properly looks up transaction fees from the mempool:

```cpp
bool NetProcessing::PassesFeeFilter(uint64_t peerId, const CTransaction& tx) const {
    // ... peer lookup ...

    // No fee filter means accept all
    if (it->second.minFeeFilter == 0) {
        return true;
    }

    // Look up fee from mempool
    const mempool::MempoolEntry* entry = m_mempool->GetEntry(tx.GetHash());
    if (!entry) {
        return true;  // Not in mempool, can't determine fee
    }

    // Calculate fee rate in sat/KB
    double feeRateSatPerKB = entry->GetFeeRate() * 1000.0;

    // Compare against peer's minimum fee filter
    return feeRateSatPerKB >= static_cast<double>(it->second.minFeeFilter);
}
```

### How It Works

1. Peer sends `feefilter` message with minimum fee rate (sat/KB)
2. When relaying a transaction, we check if it meets the peer's threshold
3. Transactions below the threshold are not relayed to that peer

### Benefits

1. **Reduced bandwidth**: Don't send transactions the peer will reject
2. **Faster mempool sync**: Peers only receive transactions they can accept
3. **DoS protection**: Reduces spam transaction relay

---

## Coinbase Size Calculation

### Overview

Block templates include transaction size information for miners. The coinbase transaction size was previously hardcoded to 0.

### Changes

**Fixed coinbase size** ([block_template.cpp](../src/mining/block_template.cpp)):

```cpp
// Add coinbase entry
TxEntry coinbaseEntry;
coinbaseEntry.tx = coinbaseTx;
coinbaseEntry.nFee = 0;  // Coinbase has no fee
coinbaseEntry.nSigOps = 0;
coinbaseEntry.nSize = GetSerializeSize(*coinbaseTx);  // Actual size
```

### Why It Matters

1. **Accurate block weight**: Miners need to know actual block size
2. **Correct fee calculations**: Total block size affects fee estimation
3. **getblocktemplate accuracy**: RPC returns correct transaction sizes

### Testing

See `src/test/mining_tests.cpp`:
- `coinbase_serialized_size`

---

## Deferred: Compact Block Filter Serving

### Status

Compact block filter serving (BIP157/158) requires significant infrastructure:
- Filter index with persistent storage
- Undo data tracking for spent outputs
- Filter header chain computation

The message handlers are stubbed and acknowledge requests but don't serve filters.

### Current Behavior

- `getcfilters`: Acknowledges but doesn't send filters
- `getcfheaders`: Acknowledges but doesn't send headers
- `getcfcheckpt`: Acknowledges but doesn't send checkpoints

### Future Work

Full BIP157/158 serving requires:
1. Computing filters during block validation
2. Storing filters in LevelDB index
3. Maintaining filter header chain
4. Serving filter responses

Light client receiving (for SPV mode) is also stubbed.

---

## Explorer REST API

### Overview

The block explorer provides a REST API for querying blockchain data. Previously, the lookup handlers returned stub responses. Now they provide actual data from chainstate, mempool, and UTXO set.

### Endpoints

**GET /api/v1/block/{hash|height}** - Block lookup

Returns block header information including hash, height, timestamp, difficulty, merkle root, and links to previous/next blocks.

```json
{
  "hash": "d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58",
  "height": 0,
  "version": 1,
  "time": 1769299200,
  "nonce": 122280,
  "bits": "1f007fff",
  "difficulty": 0.00012207,
  "merkleroot": "19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4",
  "confirmations": 1234,
  "previousblockhash": null,
  "nextblockhash": "..."
}
```

**GET /api/v1/tx/{txid}** - Transaction lookup (mempool only)

Returns transaction details for mempool transactions. On-chain lookup requires a transaction index which is not currently implemented.

```json
{
  "txid": "...",
  "size": 4890,
  "fee": 1000,
  "feerate": 0.20449898,
  "time": 1769299300,
  "value": 50000000,
  "vin_count": 1,
  "vout_count": 2,
  "confirmations": 0,
  "in_mempool": true
}
```

**GET /api/v1/address/{address}** - Address balance lookup

Returns the current balance for an address by scanning the UTXO set. Supports both P2PKH (int1q...) and P2SH (int1s...) addresses.

```json
{
  "address": "int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y",
  "balance": 500000000,
  "utxo_count": 3,
  "balance_display": "50000.0000 INT"
}
```

### Implementation Details

**Block Lookup** ([explorer.cpp](../src/explorer/explorer.cpp)):
- Accepts block hash (64 hex chars) or height (numeric)
- Uses `ChainStateManager::GetBlockIndex()` for hash lookups
- Uses `ChainStateManager::ActiveChain()[height]` for height lookups
- Calculates confirmations from current tip height

**Transaction Lookup**:
- Checks mempool using `Mempool::GetEntry(txid)`
- Returns detailed fee and size information for mempool transactions
- Chain lookup deferred until transaction index is implemented

**Address Lookup**:
- Decodes Bech32 address using `DecodeHash160()`
- Iterates UTXO set with `ForEachCoin()` callback
- Matches P2PKH (25-byte) or P2SH (23-byte) script patterns
- Sums balance across all matching UTXOs

### Performance Notes

Address lookups iterate the entire UTXO set, which can be slow for large chains. For production use, consider:
- Maintaining an address index
- Caching frequently-queried addresses
- Adding pagination for high-UTXO addresses

---

## Summary

| Fix | Priority | Status |
|-----|----------|--------|
| CompactBlock serialization | Medium | Complete |
| BlockTransactionsRequest serialization | Medium | Complete |
| BlockTransactions serialization | Medium | Complete |
| Fee filter calculation | Medium | Complete |
| Coinbase size calculation | Low | Complete |
| Explorer REST API lookups | Medium | Complete |
| Compact block filter serving | Medium | Deferred |
| Light client mode | Low | Deferred |
