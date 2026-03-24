# Lightning Developer Guide

This guide covers the technical implementation of INTcoin Lightning for developers building applications or extending the protocol.

## Module Architecture

The Lightning implementation is in `src/lightning/`:

```
src/lightning/
  keys.cpp/h           # Per-commitment key derivation
  htlc.cpp/h           # HTLC script building
  commitment.cpp/h     # Commitment transaction building
  channel.cpp/h        # Channel state machine
  messages.cpp/h       # BOLT message serialization
  invoice.cpp/h        # BOLT #11 invoice format
  onion.cpp/h          # Onion routing (BOLT #4)
  router.cpp/h         # Payment pathfinding
  peer.cpp/h           # Lightning peer management
  channeldb.cpp/h      # Channel database persistence
  watchtower.cpp/h     # Watchtower client/server
  node.cpp/h           # LightningNode integration
  chainmonitor.cpp/h   # On-chain monitoring
  offers.cpp/h         # BOLT #12 offers
  gossipsync.cpp/h     # Gossip synchronization
  route_blinding.cpp/h # Post-quantum route blinding
```

## Key Derivation

INTcoin Lightning uses SHA3-256 based key derivation instead of secp256k1 (see IIP-403):

```cpp
#include <lightning/keys.h>

// Derive per-commitment keys
PerCommitmentKeys keys = LightningKeyDerivation::DerivePerCommitmentKeys(
    commitment_number,
    local_basepoints,
    remote_basepoints,
    per_commitment_point);

// Access derived keys
wallet::CPubKey revocation_pubkey = keys.revocation_pubkey;
wallet::CPubKey local_htlc_pubkey = keys.local_htlc_pubkey;
wallet::CPubKey remote_htlc_pubkey = keys.remote_htlc_pubkey;
```

## Commitment Transactions

Building commitment transactions with optional anchor outputs:

```cpp
#include <lightning/commitment.h>

// Build commitment with anchor outputs enabled
CommitmentTx commitment = CommitmentTxBuilder::Build(
    funding,                // Funding information
    config,                 // Channel config
    local_keys,             // Per-commitment keys
    commitment_number,      // Current commitment number
    local_balance_mint,     // Local balance
    remote_balance_mint,    // Remote balance
    htlcs,                  // Active HTLCs
    feerate_per_kw,         // Fee rate
    is_local_commitment,    // Is this our commitment?
    obscuring_factor,       // Commitment number obscuring
    true);                  // use_anchors = true

// Access anchor output script
CScript anchor_script = CommitmentTxBuilder::BuildAnchorScript(
    funding.local_funding_pubkey);
```

### Anchor Output Support

Anchor outputs allow CPFP fee bumping (see IIP-405):

```cpp
// Check if channel supports anchors
bool supports_anchors = HasFeature(features, FeatureBits::OPTION_ANCHOR_OUTPUTS);

// Constants
constexpr CAmount ANCHOR_VALUE = 330;  // Base units
constexpr uint16_t ANCHOR_CSV_DELAY = 16;  // Blocks
```

## Channel Reestablishment

Handling peer reconnection (see IIP-413):

```cpp
#include <lightning/peer.h>

// Set channel reestablish callback
peer.SetCallbacks({
    .on_channel_reestablish = [](uint64_t peer_id,
                                  const ChannelId& channel_id,
                                  uint64_t next_commitment_number,
                                  uint64_t next_revocation_number,
                                  const uint256& your_last_secret,
                                  const uint256& my_current_point) {
        // Validate state synchronization
        if (!ValidateReestablish(channel_id, next_commitment_number)) {
            // Handle desync or data loss
            InitiateRecovery(channel_id);
            return;
        }

        // Resume channel operations
        ResumeChannel(channel_id);
    }
});
```

## Gossip Queries

BOLT #7 gossip query handlers:

```cpp
// Query channel range (for initial sync)
peer.QueryChannelRange(chain_hash, first_block, number_of_blocks);

// Handle incoming gossip queries
peer.SetCallbacks({
    .on_query_channel_range = [](uint64_t peer_id,
                                  const uint256& chain_hash,
                                  uint32_t first_block,
                                  uint32_t number_of_blocks) {
        // Respond with channel IDs in range
        auto scids = GetChannelsInRange(first_block, number_of_blocks);
        SendReplyChannelRange(peer_id, scids);
    },

    .on_gossip_timestamp_filter = [](uint64_t peer_id,
                                      uint32_t first_timestamp,
                                      uint32_t timestamp_range) {
        // Set filter for gossip messages to this peer
        SetGossipFilter(peer_id, first_timestamp, timestamp_range);
    }
});
```

## Route Blinding

Post-quantum route blinding for privacy (see IIP-414):

```cpp
#include <lightning/route_blinding.h>

// Create a blinded path
std::vector<wallet::CPubKey> real_path = {node1, node2, node3};
std::vector<std::vector<uint8_t>> payloads = {payload1, payload2, payload3};

auto [blinding_pubkey, hops] = RouteBlinding::CreateBlindedPath(
    real_path, payloads);

// Process at receiving hop
RouteBlinding::UnblindingContext ctx(blinding_point, my_key);
if (ctx.IsValid()) {
    auto decrypted = ctx.DecryptData(hop.encrypted_data);
    auto routing_info = ParseRoutingData(decrypted);

    // Forward to next hop
    if (routing_info.next_node_id) {
        ForwardWithBlinding(*routing_info.next_node_id,
                            ctx.GetNextBlindingPoint());
    }
}
```

### Blinding Session API

```cpp
// Create blinding session
RouteBlinding::BlindingSession session;

// Get ephemeral blinding public key
wallet::CPubKey blinding_key = session.GetBlindingPubKey();

// Blind each hop
for (size_t i = 0; i < path.size(); ++i) {
    auto hop = session.BlindHop(path[i], payloads[i]);
    blinded_hops.push_back(hop);

    if (i < path.size() - 1) {
        session.AdvanceHop();
    }
}
```

## BOLT #12 Offers

Async invoice fetching:

```cpp
#include <lightning/node.h>

// Async fetch (preferred)
node.FetchBolt12InvoiceAsync(
    request,
    paths,
    [](const FetchBolt12InvoiceResult& result) {
        if (result.success) {
            ProcessInvoice(result.invoice);
        } else {
            HandleError(result.error);
        }
    },
    30000);  // 30 second timeout

// Synchronous fetch (blocks)
auto result = node.FetchBolt12Invoice(request, paths);
```

## Message Serialization

OpenChannel and AcceptChannel include Dilithium5 pubkeys:

```cpp
#include <lightning/messages.h>

// OpenChannel serialization
OpenChannelMessage msg;
msg.funding_pubkey = local_funding_key.GetPubKey();
msg.revocation_basepoint = basepoints.revocation;
msg.payment_basepoint = basepoints.payment;
msg.delayed_payment_basepoint = basepoints.delayed_payment;
msg.htlc_basepoint = basepoints.htlc;

std::vector<uint8_t> serialized = msg.Serialize();
// Includes 5 x 2592-byte Dilithium5 pubkeys = 12960 bytes for keys alone
```

## Feature Bits

```cpp
namespace FeatureBits {
    // Post-quantum features
    constexpr uint64_t OPTION_POST_QUANTUM = 52;
    constexpr uint64_t OPTION_KYBER_TRANSPORT = 54;

    // Anchor outputs
    constexpr uint64_t OPTION_ANCHOR_OUTPUTS = 20;
    constexpr uint64_t OPTION_ANCHORS_ZERO_FEE_HTLC_TX = 22;

    // Data loss protection
    constexpr uint64_t OPTION_DATA_LOSS_PROTECT = 0;

    // Gossip queries
    constexpr uint64_t GOSSIP_QUERIES = 6;
    constexpr uint64_t GOSSIP_QUERIES_EX = 10;

    // Channel funding enhancements
    constexpr uint64_t OPTION_DUAL_FUND = 28;
    constexpr uint64_t OPTION_SCID_ALIAS = 46;
    constexpr uint64_t OPTION_ZEROCONF = 50;
    constexpr uint64_t OPTION_TRAMPOLINE_ROUTING = 56;
    constexpr uint64_t OPTION_SPLICING = 62;
}
```

## Zero-Conf Channels

Zero-conf channels allow immediate use before funding confirmation (see IIP-417):

```cpp
// Configure channel for zero-conf
ChannelConfig config;
config.minimum_depth = 0;  // Accept immediately
config.accept_zero_conf = true;
config.require_confirmed_inputs = true;  // Mitigate double-spend griefing

// Check if channel is ready for use
if (channel.GetState() == ChannelState::NORMAL ||
    (channel.GetConfig().minimum_depth == 0 &&
     channel.GetState() == ChannelState::AWAITING_FUNDING_DEPTH)) {
    // Channel can route payments
}
```

## SCID Aliases

SCID aliases hide on-chain funding location for privacy (see IIP-417):

```cpp
// Generate alias for private channel
uint64_t GenerateSCIDAlias() {
    // Use reserved block height range
    uint32_t block = 0x7FFF00 + (rand() % 256);
    uint32_t tx_index = rand() % (1 << 24);
    uint16_t output = rand() % (1 << 16);
    return ((uint64_t)block << 40) | ((uint64_t)tx_index << 16) | output;
}

// Configure alias in channel
config.use_scid_alias = true;
config.local_scid_alias = GenerateSCIDAlias();

// Include alias in invoice routing hints
InvoiceRoutingHint hint;
hint.node_id = peer_node_id;
hint.short_channel_id = config.local_scid_alias;  // Use alias, not real SCID
```

## Splicing

Channel splicing allows dynamic capacity adjustment (see IIP-415):

```cpp
#include <lightning/messages.h>

// Initiate splice-in (add capacity)
SpliceInitMessage splice_init;
splice_init.channel_id = channel.GetChannelId();
splice_init.funding_contribution = 10000000;  // Add 10 INT
splice_init.funding_feerate_per_kw = 2000;
splice_init.locktime = 0;
splice_init.funding_pubkey = new_funding_key.GetPubKey();

peer.SendMessage(splice_init);

// Initiate splice-out (remove capacity)
splice_init.funding_contribution = -5000000;  // Remove 5 INT
```

## Dual-Funding

Dual-funding allows both parties to contribute to channel opens (see IIP-416):

```cpp
// Interactive transaction construction callbacks
peer.SetCallbacks({
    .on_tx_add_input = [](uint64_t peer_id, const ChannelId& channel_id,
                          uint64_t serial_id, const COutPoint& prevout,
                          uint32_t sequence) {
        // Validate and track remote input
        ValidateInput(prevout, require_confirmed_inputs);
        tx_state.AddInput(serial_id, prevout, sequence, false);
    },

    .on_tx_add_output = [](uint64_t peer_id, const ChannelId& channel_id,
                           uint64_t serial_id, CAmount amount,
                           const CScript& script) {
        // Validate and track remote output
        tx_state.AddOutput(serial_id, amount, script, false);
    },

    .on_tx_complete = [](uint64_t peer_id, const ChannelId& channel_id) {
        if (tx_state.BothComplete()) {
            // Construct and sign funding transaction
            auto funding_tx = tx_state.BuildTransaction();
            SendTxSignatures(channel_id, funding_tx);
        }
    }
});
```

## Error Handling

```cpp
// Channel events include errors
channel.SetEventCallback([](const ChannelEvent& event) {
    if (event.type == ChannelEvent::Type::ERROR) {
        LogError("Channel error: %s", event.message);
        HandleChannelError(event.channel_id, event.message);
    }
});
```

## Testing

```bash
# Run Lightning tests
./bin/test_intcoin --run_test=lightning_tests

# Specific test suites
./bin/test_intcoin --run_test=lightning_tests/keys_tests
./bin/test_intcoin --run_test=lightning_tests/commitment_tests
./bin/test_intcoin --run_test=lightning_tests/channel_tests
./bin/test_intcoin --run_test=lightning_tests/route_blinding_tests
```

## References

- [IIP-500](../iip/iip-0500.md) through [IIP-417](../iip/iip-0417.md) - Technical specifications
- [BOLT specifications](https://github.com/lightning/bolts) - Original Lightning spec
