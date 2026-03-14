# INTcoin RPC API Documentation

**Version**: 1.5.16
**Last Updated**: March 14, 2026

This document describes the JSON-RPC API for interacting with the INTcoin daemon (`intcoind`).

## What's New in v1.5.16

### Ban Management RPCs

The ban management RPCs (`setban`, `listbanned`, `clearbanned`) are now fully implemented:

**`setban`** - Add or remove IP/subnet bans
- Supports single IPs and CIDR subnets (e.g., "192.168.0.0/24")
- Configurable ban duration (default 1 year for manual bans)
- Absolute timestamp support for scheduled unbans
- Automatically disconnects peers in banned subnets

**`listbanned`** - List all active bans
- Returns ban entries with address, timestamps, duration, and reason
- Automatically sweeps expired bans before returning
- Ban reasons: manual, misbehaving, invalid-block, invalid-tx, dos-attack

**`clearbanned`** - Remove all bans
- Clears the entire ban list immediately

```bash
# Ban an IP for 24 hours
./intcoin-cli setban "192.168.1.100" "add" 86400

# Ban a subnet permanently
./intcoin-cli setban "10.0.0.0/16" "add" 0

# List all bans
./intcoin-cli listbanned

# Clear all bans
./intcoin-cli clearbanned
```

### Digishield V5 Activation

Block template generation and consensus validation now use Digishield V5 from genesis:
- **Weighted averaging**: Recent blocks weighted more heavily (0.85^i decay factor)
- **Asymmetric limits**: +16% max increase, -8% max decrease per block
- **Better stability**: Reduced oscillation during hashrate volatility

---

## What's New in v1.5.15

### Blockchain RPC Improvements

**`getblock` Response Enhancements**:
- `confirmations` - Now properly calculated as `(tip_height - block_height + 1)` instead of hardcoded 1
- `size` - Now returns actual serialized block size in bytes
- `bits` - Now formatted as 8-character hex string (e.g., "1f00ffff")
- `difficulty` - Now calculated from nBits using proper difficulty formula

**`verifychain` Implementation**:
The `verifychain` RPC now performs actual chain verification:
- Level 0: Block connectivity verification
- Level 1: Header validity (timestamp checks)
- Level 2: PoW verification (nBits validity)
- Level 3+: Height continuity verification

```bash
# Verify last 6 blocks at level 3
./intcoin-cli verifychain 3 6
```

### Transaction Fee Calculation

Transaction fees are now properly calculated from UTXO inputs:
- Sum all input values by looking up UTXOs
- Subtract total output value
- Fee = inputs - outputs

This affects mempool transaction handling and fee estimation.

---

## What's New in v1.5.14

### Database Management RPC Methods

New methods for blockchain database maintenance and diagnostics:

- `compactdb` - Trigger RocksDB compaction
  - Parameters: none
  - Returns: `{success, message, space_reclaimed_mb}`
  - **Effect**: Triggers manual compaction to reclaim disk space

- `backupblockchain` - Create database backup
  - Parameters: `[destination_path]` (string, required)
  - Returns: `{success, path, size_bytes, duration_ms}`
  - **Effect**: Creates full backup using RocksDB BackupEngine

- `verifydb` - Verify database integrity
  - Parameters: `[level]` (string, optional) - "quick", "standard", "thorough", "full"
  - Returns: `{valid, level, blocks_checked, issues, duration_ms}`
  - **Levels**: quick (seconds), standard (minutes), thorough (10-30min), full (hours)

- `repairdb` - Attempt database repair
  - Parameters: `[options]` (object, optional) - `{rebuild_indexes, rebuild_utxo, truncate_height}`
  - Returns: `{success, repairs_attempted, repairs_succeeded, message}`
  - **Effect**: Rebuilds corrupted indexes or truncates chain

- `getdatabasestats` - Get detailed statistics
  - Parameters: none
  - Returns: `{block_data_size, utxo_size, index_size, undo_data_size, pending_compactions, live_sst_files, rocksdb_version}`

- `getdbinfo` - Get database summary
  - Parameters: none
  - Returns: `{path, size_gb, blocks, utxo_count, is_open, version}`

- `getcorruptionlog` - View corruption log
  - Parameters: `[limit]` (int, optional, default 100)
  - Returns: Array of `{timestamp, type, description, database_path, repair_attempted, repair_success}`

- `clearcorruptionlog` - Clear old log entries
  - Parameters: `[max_age_days]` (int, optional, default 30)
  - Returns: `{success, entries_removed}`

**Example:**
```bash
# Verify database integrity (quick check)
./intcoin-cli verifydb quick
# {"valid": true, "level": "quick", "blocks_checked": 150000, "issues": []}

# Create backup
./intcoin-cli backupblockchain "/backup/intcoin-2026-03-03"
# {"success": true, "path": "/backup/intcoin-2026-03-03", "size_bytes": 5368709120}

# Get database stats
./intcoin-cli getdatabasestats
# {"block_data_size": 4294967296, "utxo_size": 536870912, "live_sst_files": 42}
```

### Wallet Recovery RPC Methods

New methods for wallet integrity verification and recovery:

- `verifywallet` - Verify wallet integrity
  - Parameters: none
  - Returns: `{valid, database_ok, keys_ok, transactions_ok, addresses_ok, issues, duration_ms}`
  - **Effect**: Checks SQLite integrity, key derivation, address validity

- `recoverwallet` - Recover wallet from seed
  - Parameters: `[address_lookahead]` (int, optional, default 100), `[rebuild_addresses]` (bool, optional, default true), `[rebuild_transactions]` (bool, optional, default true)
  - Returns: `{success, addresses_recovered, transactions_recovered, duration_ms, message}`
  - **Effect**: Re-derives addresses from HD seed and rescans blockchain

- `exportrecoverydata` - Export recovery data
  - Parameters: `[path]` (string, required), `[passphrase]` (string, optional)
  - Returns: `{success, path, warning}`
  - **Effect**: Exports mnemonic and addresses to file for emergency recovery
  - **Warning**: Contains sensitive data - store securely!

**Example:**
```bash
# Verify wallet integrity
./intcoin-cli verifywallet
# {
#   "valid": true,
#   "database_ok": true,
#   "keys_ok": true,
#   "transactions_ok": true,
#   "addresses_ok": true,
#   "issues": [],
#   "duration_ms": 127
# }

# Recover wallet with extended lookahead
./intcoin-cli recoverwallet 500 true true
# {
#   "success": true,
#   "addresses_recovered": 523,
#   "transactions_recovered": 89,
#   "duration_ms": 45230,
#   "message": "Wallet recovery completed..."
# }

# Export recovery data (requires unlocked wallet)
./intcoin-cli exportrecoverydata "/secure/wallet-recovery.txt"
# {
#   "success": true,
#   "path": "/secure/wallet-recovery.txt",
#   "warning": "Recovery data exported. Contains sensitive information..."
# }
```

---

## What's New in v1.5.8

### Dynamic IP Change Monitoring

New RPC methods for monitoring and handling dynamic IP changes (critical for NAT'd miners):

- `getexternalip` - Get current external IP address and discovery information
  - Parameters: none
  - Returns: `{ip, port, confirmed, discovery_method, peer_reports, discovered_at, last_verified}`
  - **Discovery methods**: `peer_consensus`, `stun`, `manual`, `unknown`

- `checkipchange` - Force immediate check for external IP change
  - Parameters: `[use_stun]` (boolean, optional) - true to use STUN, false for peer consensus
  - Returns: `{ip_changed, method, current_ip, port, message}`
  - **Effect**: Checks for IP change; if detected, triggers recovery actions

- `setipmonitor` - Configure IP change monitoring behavior
  - Parameters: JSON object with optional fields:
    - `enabled` (boolean) - Enable/disable monitoring
    - `stun_enabled` (boolean) - Enable STUN protocol discovery
    - `peer_check_interval` (int) - Seconds between peer consensus checks
    - `stun_check_interval` (int) - Seconds between STUN checks
    - `auto_reconnect` (boolean) - Auto-reconnect peers on IP change
    - `auto_reannounce` (boolean) - Re-announce address on IP change
    - `ip_change_threshold` (int) - Peer reports needed to trigger change
  - Returns: Current configuration with success status

- `getipchangestats` - Get IP change monitoring statistics
  - Parameters: none
  - Returns: `{ip_changes_detected, stun_checks_performed, stun_checks_failed, peer_ip_reports, reconnections_triggered, reannouncements_sent, current_ip, last_ip, last_change_time}`

**Example:**
```bash
# Get current external IP
./intcoin-cli getexternalip
# {
#   "ip": "203.0.113.50",
#   "port": 2210,
#   "confirmed": true,
#   "discovery_method": "stun",
#   "peer_reports": 5
# }

# Force IP check via STUN
./intcoin-cli checkipchange true
# {"method": "stun", "ip_changed": false, "current_ip": "203.0.113.50"}

# Configure aggressive STUN checking for miners
./intcoin-cli setipmonitor '{"stun_enabled": true, "stun_check_interval": 60}'

# Monitor IP change statistics
./intcoin-cli getipchangestats
# {
#   "ip_changes_detected": 2,
#   "stun_checks_performed": 48,
#   "current_ip": "5.6.7.8",
#   "last_ip": "1.2.3.4"
# }
```

**Use Case**: Miners and nodes behind NAT with dynamic IP addresses can proactively detect IP changes before they cause chain forks from mining in isolation.

---

## What's New in v1.5.9

### UPnP/NAT-PMP Port Mapping

New RPC methods for automatic port forwarding configuration:

- `getportmapping` - Get current port mapping status
  - Parameters: none
  - Returns: `{active, protocol, gateway_ip, external_ip, external_port, internal_port, lease_duration, last_refreshed, stats}`
  - **Protocols**: `UPnP` (IGDv1/v2), `NAT-PMP`

- `setportmapping` - Configure automatic port mapping
  - Parameters: JSON object with optional fields:
    - `enabled` (boolean) - Enable/disable automatic port mapping
    - `upnp_enabled` (boolean) - Enable UPnP protocol
    - `natpmp_enabled` (boolean) - Enable NAT-PMP protocol
    - `external_port` (int) - Preferred external port (default: 2210)
    - `lease_duration` (int) - Lease duration in seconds
    - `refresh_interval` (int) - Refresh interval in seconds
  - Returns: Current configuration with success status

**Example:**
```bash
# Check current port mapping status
./intcoin-cli getportmapping
# {
#   "active": true,
#   "protocol": "UPnP",
#   "gateway_ip": "192.168.1.1",
#   "external_ip": "203.0.113.50",
#   "external_port": 2210,
#   "internal_port": 2210
# }

# Enable UPnP and NAT-PMP port mapping
./intcoin-cli setportmapping '{"enabled": true, "upnp_enabled": true, "natpmp_enabled": true}'

# Disable automatic port mapping
./intcoin-cli setportmapping '{"enabled": false}'
```

**Use Case**: Automatically configure router port forwarding for nodes behind NAT routers that support UPnP or NAT-PMP protocols.

---

## What's New in v1.5.7

### Connect-Only Mode (Standalone Miners)

New RPC methods for standalone miners to disable peer discovery and inbound connections:

- `setconnectonly` - Enable or disable connect-only mode
  - Parameters: `enable` (boolean)
  - Returns: `{success, enabled}`
  - **Effect**: When enabled, closes listen socket and disables peer discovery. Manual outbound connections remain functional.

- `getconnectonlystatus` - Get current connect-only mode status
  - Parameters: none
  - Returns: `{enabled, discovery_disabled, inbound_disabled, manual_connections, connect_targets}`

**Example:**
```bash
# Enable connect-only mode
./intcoin-cli setconnectonly true
# {"success": true, "enabled": true}

# Check status
./intcoin-cli getconnectonlystatus
# {
#   "enabled": true,
#   "discovery_disabled": true,
#   "inbound_disabled": true,
#   "manual_connections": 1,
#   "connect_targets": ["51.155.97.192:2210"]
# }
```

**Use Case**: Standalone miners connecting to a trusted full node can reduce overhead by disabling automatic peer discovery and inbound connection handling.

---

## What's New in v1.5.4

### Hardware Wallet Methods
- `enumeratesigners` - List connected external hardware wallet signers (Ledger, Trezor)

### PST Enhancements
- `descriptorprocesspst` - Process PST using output descriptors (enhanced multi-input support)

---

## What's New in v1.5.3

### Method-Level Authorization

When RPC credentials are not configured, only read-only "safe" methods are allowed. This prevents accidental exposure of sensitive wallet operations.

**Safe Methods** (allowed without auth):
- Blockchain: `getblockchaininfo`, `getblockcount`, `getblockhash`, `getblock`, `getblockheader`, `getchaintips`, `getdifficulty`, `getbestblockhash`, `getblockstats`, `getchaintxstats`, `getmempoolinfo`, `getrawmempool`, `getmempoolentry`, `gettxoutsetinfo`, `gettxout`, `getblockfilter`
- Network: `getnetworkinfo`, `getpeerinfo`, `getconnectioncount`, `getnettotals`, `getaddednodeinfo`, `listbanned`, `ping`, `getnetworkstats`
- Utility: `help`, `uptime`, `validateaddress`, `estimatesmartfee`, `getdescriptorinfo`, `verifymessage`
- Mining: `getmininginfo`, `getnetworkhashps`
- Control: `getmemoryinfo`, `getrpcinfo`

**Write methods** (`sendtoaddress`, `signmessage`, `dumpprivkey`, etc.) return error `-403 FORBIDDEN` when no credentials are configured.

### Input Validation

All string parameters now validated against length limits:
| Parameter Type | Max Length |
|---------------|------------|
| Address | 256 chars |
| TXID | 64 chars |
| Label | 1024 chars |
| Hex data | 1 MB |

---

## What's New in v1.5.3 (Security Hardening)

### RPC Security Improvements
- **Amount validation**: All INT amount parameters now properly validated against overflow and maximum supply
- **Rate limiting**: Client IP-based rate limiting (was incorrectly using auth header hash)
- **Parameter bounds**: All count/skip parameters validated with sensible limits
- **Query caching**: Expensive queries (`gettxoutsetinfo`, `getrichlist`, `getblockstats`) now cached to reduce DB load

### Enhanced Wallet Methods
- `sendtoaddress` - Now supports `subtract_fee_from_amount`, `replaceable`, `conf_target` parameters
- `listunspent` - Now supports full `minconf`, `maxconf`, `addresses`, `include_unsafe`, and `query_options` filtering

### Network Diagnostics
Full suite of network diagnostic methods:
- `getnettotals` - Network traffic statistics
- `getaddrmaninfo` - Address manager information by network type
- `getpeerbanscores` - Ban scores for all connected peers
- `getforkinfo` - Detected chain fork information
- `getpqcinfo` - Post-quantum crypto adoption statistics
- `getreconnectionstats` - Reconnection queue statistics (v1.5.1)
- `getreconnectionqueue` - Current reconnection queue entries
- `getconnectionstats` - Connection failure and disconnect statistics (v1.5.12)

### Error Codes
Added industry-standard error codes for better client compatibility:
- `-18` `RPC_WALLET_NOT_FOUND` - Wallet file not found
- `-19` `RPC_WALLET_NOT_SPECIFIED` - No wallet specified in multi-wallet
- `-35` `RPC_WALLET_ALREADY_LOADED` - Wallet already loaded
- `-36` `RPC_WALLET_ALREADY_EXISTS` - Wallet file already exists
- `-37` `RPC_TX_MEMPOOL_CONFLICT` - Transaction conflicts with mempool
- `-38` `RPC_TX_ALREADY_IN_UTXO_SET` - Transaction already in UTXO set

---

## What's New in v1.5.0 (Full Feature Parity)

### UTXO Snapshot Methods (4 methods)
- `dumptxoutset` - Export UTXO set to binary file for assumeutxo
- `loadtxoutset` - Load UTXO snapshot for fast node bootstrapping
- `getchainstates` - Get state of all active chainstates (assumeutxo progress)
- `pruneblockchain` - Prune blockchain data up to specified height

### New Wallet Methods (4 methods)
- `getrawchangeaddress` - Get a change address from internal keypool
- `sendall` - Send entire wallet balance to recipients
- `abortrescan` - Stop running wallet rescan
- `simulaterawtransaction` - Preview transaction effects on balance

### New Network Methods (1 method)
- `addconnection` - Open outbound connection with specific type

### Privacy Methods (10 methods - BIP 47/78)
- `stealth_scanparallel` - Multi-threaded stealth scanning
- `stealth_listpayments` - List found stealth payments
- `coinjoin_addcommitment` - Add blinded output commitment
- `coinjoin_revealoutput` - Reveal output with opening values
- `coinjoin_generatecommitment` - Generate commitment hash
- `payjoin_send` - Send via Payjoin (BIP 78)
- `payjoin_createurl` - Generate Payjoin receiver URL
- `payjoin_start` - Start Payjoin receiver
- `payjoin_stop` - Stop Payjoin receiver
- `payjoin_stats` - Get Payjoin statistics

### Implemented Feature Parity
All wallet methods from v1.4.5 planned section are now implemented:
- `keypoolrefill` - Refill keypool with pre-generated addresses
- `listlockunspent` - List temporarily locked UTXOs
- `listreceivedbyaddress` - List balances by receiving address
- `send` - Modern transaction sending interface

## What's New in v1.4.0 (Institutional Wallet Features)

### Institutional Wallet Management (4 methods)
- `inst_createwallet` - Create institutional wallet with policy controls
  - Parameters: `name`, `password`, `flags`, `disable_private_keys` (optional)
  - Returns: `{status, message, flags}`
- `inst_loadwallet` - Load existing institutional wallet
  - Parameters: `name`, `password`
  - Returns: `{status, locked}`
- `inst_getwalletinfo` - Get wallet info with flags and policy
  - Parameters: none
  - Returns: `{name, balance_confirmed, balance_unconfirmed, locked, flags, spending_policy, external_signer, audit_log}`
- `inst_setwalletflags` - Set institutional wallet flags
  - Parameters: `flags` (bitmask)
  - Returns: `{status, flags}`

### Institutional Wallet Flags
| Flag | Value | Description |
|------|-------|-------------|
| `DISABLE_PRIVATE_KEYS` | 0x01 | Watch-only wallet, no private keys |
| `EXTERNAL_SIGNER` | 0x02 | Keys managed by external HSM |
| `BLANK` | 0x04 | Empty wallet, no HD seed |
| `REQUIRE_MULTI_APPROVAL` | 0x10 | All transactions require multi-party approval |
| `ENFORCE_SPENDING_LIMITS` | 0x20 | Daily/monthly/per-tx limits enforced |
| `REQUIRE_DESTINATION_LIST` | 0x40 | Only send to whitelisted addresses |
| `REQUIRE_AUDIT_LOGGING` | 0x80 | All operations logged |
| `CUSTODY_MODE` | 0x100 | Full custody management enabled |
| `COLD_STORAGE` | 0x200 | Keys in air-gapped storage |

### Spending Policy Methods (5 methods)
- `inst_getspendingpolicy` - Get current spending policy
  - Parameters: none
  - Returns: `{whitelist_only, single_approval_threshold_ints, dual_approval_threshold_ints, per_transaction_limit, daily_limit, monthly_limit}`
- `inst_setspendingpolicy` - Update spending policy
  - Parameters: `whitelist_only`, `single_approval_threshold`, `dual_approval_threshold`
  - Returns: `{status}`
- `inst_setlimits` - Set spending limits
  - Parameters: `per_tx_limit`, `daily_limit`, `monthly_limit` (all in INTS)
  - Returns: `{status}`
- `inst_whitelist` - Manage address whitelist
  - Parameters: `action` (add/remove/list/enable/disable), `address` (optional)
  - Returns: `{status, address}` or `{addresses, enabled}`
- `inst_blacklist` - Manage address blacklist
  - Parameters: `action` (add/remove/list), `address` (optional)
  - Returns: `{status, address}` or `{addresses}`

### Coin Control Methods (3 methods)
- `inst_listunspent` - List UTXOs with institutional filters
  - Parameters: `minconf`, `maxconf`, `addresses`, `include_locked` (all optional)
  - Returns: `[{txid, vout, address, amount_ints, confirmations, is_change, is_coinbase, is_locked, label}]`
- `inst_lockunspent` - Lock or unlock UTXOs
  - Parameters: `unlock` (boolean), `transactions` (array of {txid, vout})
  - Returns: `{status}`
- `inst_listlockunspent` - List locked UTXOs
  - Parameters: none
  - Returns: `[{txid, vout}]`

### Multi-Party Approval Workflow (7 methods)
- `inst_createtx` - Create transaction with policy check
  - Parameters: `destination`, `amount`, `require_approval` (optional)
  - Returns: `{success, psbt, requires_approval, approval_request_id, error}`
- `inst_requestapproval` - Request multi-party approval
  - Parameters: `psbt`, `destination`, `amount`, `fee`, `memo`
  - Returns: `{request_id, status}`
- `inst_listapprovals` - List pending approval requests
  - Parameters: `status`, `approver` (optional)
  - Returns: `[{request_id, destination, amount_ints, approvals_required, approvals_received, status, created_at, expires_at}]`
- `inst_getapproval` - Get approval request details
  - Parameters: `request_id`
  - Returns: `{request_id, destination, amount_ints, memo, approvals_required, creator, psbt, approvals}`
- `inst_approve` - Approve a pending request
  - Parameters: `request_id`, `approver_id`, `comment` (optional)
  - Returns: `{success, request_id}`
- `inst_reject` - Reject a pending request
  - Parameters: `request_id`, `rejector_id`, `reason`
  - Returns: `{success, request_id}`
- `inst_execute` - Execute an approved transaction
  - Parameters: `request_id`
  - Returns: `{success, txid}`

### Audit Logging Methods (3 methods)
- `inst_getauditlog` - Query audit log entries
  - Parameters: `start_time`, `end_time`, `event_type`, `actor`, `limit` (all optional)
  - Returns: `[{sequence_number, entry_id, event_type, timestamp, actor_id, description, wallet_id, transaction_id, address, amount_ints, entry_hash}]`
- `inst_exportauditlog` - Export audit log to JSON file
  - Parameters: `filepath`, `start_time`, `end_time`
  - Returns: `{success, filepath}`
- `inst_verifyauditlog` - Verify audit log integrity (hash chain)
  - Parameters: none
  - Returns: `{verified, entry_count, latest_hash}`

### External Signer (HSM) Methods (5 methods)
- `inst_listsigners` - List available external signing devices
  - Parameters: none
  - Returns: `[{device_id, device_name, manufacturer, model, firmware_version, supports_dilithium5, supports_kyber1024, supports_psbt}]`
- `inst_connectsigner` - Connect to external signing device
  - Parameters: `device_id`
  - Returns: `{connected}`
- `inst_disconnectsigner` - Disconnect from external signing device
  - Parameters: none
  - Returns: `{disconnected}`
- `inst_getsignerinfo` - Get connected signer information
  - Parameters: none
  - Returns: `{device_id, device_name, manufacturer, model, firmware_version, supports_dilithium5, supports_kyber1024, master_fingerprint}`
- `inst_displayaddress` - Display address on HSM for verification
  - Parameters: `address`, `derivation_path`
  - Returns: `{displayed}`

### PSBT Workflow Methods (4 methods)
- `inst_createpsbt` - Create unsigned PSBT with coin control
  - Parameters: `outputs`, `coin_control` (optional)
  - Returns: `{psbt}`
- `inst_signpsbt` - Sign PSBT using HSM or local keys
  - Parameters: `psbt`
  - Returns: `{psbt, complete}`
- `inst_finalizepsbt` - Finalize PSBT for broadcast
  - Parameters: `psbt`
  - Returns: `{psbt, complete}`
- `inst_broadcastpsbt` - Broadcast finalized PSBT
  - Parameters: `psbt`
  - Returns: `{txid}`

### Watch-Only Methods (2 methods)
- `inst_exportwatchonly` - Export watch-only wallet descriptor
  - Parameters: none
  - Returns: `{descriptor}`
- `inst_importwatchonly` - Import watch-only wallet from descriptor
  - Parameters: `descriptor`
  - Returns: `{success}`

### Audit Event Types
| Event Type | Value | Description |
|------------|-------|-------------|
| `WALLET_CREATED` | 0 | Wallet was created |
| `WALLET_OPENED` | 1 | Wallet was opened |
| `WALLET_CLOSED` | 2 | Wallet was closed |
| `WALLET_LOCKED` | 3 | Wallet was locked |
| `WALLET_UNLOCKED` | 4 | Wallet was unlocked |
| `KEY_GENERATED` | 6 | New key was generated |
| `ADDRESS_GENERATED` | 9 | New address was generated |
| `TX_CREATED` | 12 | Transaction was created |
| `TX_SIGNED` | 13 | Transaction was signed |
| `TX_BROADCAST` | 14 | Transaction was broadcast |
| `APPROVAL_REQUESTED` | 17 | Approval was requested |
| `APPROVAL_GRANTED` | 18 | Approval was granted |
| `APPROVAL_REJECTED` | 19 | Approval was rejected |
| `POLICY_UPDATED` | 22 | Spending policy was updated |
| `AUTH_FAILURE` | 26 | Authentication failed |
| `PERMISSION_DENIED` | 27 | Permission was denied |

---

## What's New in v1.3.0 (PST, Output Descriptors, BOLT #12 Offers)

### PST Methods (6 methods)
- `createpst` - Create an unsigned PST from inputs and outputs
  - Parameters: `inputs` (array), `outputs` (object), `locktime` (optional)
  - Returns: `{pst, fee, changepos}`
- `decodepst` - Decode and display PST contents
  - Parameters: `pst` (base64 string)
  - Returns: `{tx, inputs, outputs, fee}`
- `analyzepst` - Analyze signing progress
  - Parameters: `pst` (base64 string)
  - Returns: `{inputs, next}`
- `combinepst` - Combine multiple PSTs with partial signatures
  - Parameters: `psts` (array of base64 strings)
  - Returns: `{pst}`
- `finalizepst` - Finalize PST and optionally extract transaction
  - Parameters: `pst` (base64 string), `extract` (boolean)
  - Returns: `{pst, hex, complete}`
- `walletprocesspst` - Sign PST with wallet keys
  - Parameters: `pst` (base64 string), `sign` (boolean)
  - Returns: `{pst, complete}`

### Output Descriptor Methods (4 methods)
- `getdescriptorinfo` - Analyze descriptor and compute checksum
  - Parameters: `descriptor` (string)
  - Returns: `{descriptor, checksum, isrange, issolvable, hasprivatekeys}`
- `deriveaddresses` - Derive addresses from ranged descriptor
  - Parameters: `descriptor` (string), `range` (optional array [start, end])
  - Returns: `["int1...", ...]`
- `importdescriptors` - Import descriptors to wallet
  - Parameters: `requests` (array of {desc, timestamp, range})
  - Returns: `[{success, warnings}]`
- `listdescriptors` - List all wallet descriptors
  - Parameters: `private` (boolean, optional)
  - Returns: `{descriptors: [...]}`

### BOLT #12 Offers Methods (4 methods)
- `lightning_createoffer` - Create a signed reusable payment offer
  - Parameters: `amount_msat`, `description`, `expiry` (optional)
  - Returns: `{offer, offer_id, signed}`
- `lightning_decodeoffer` - Decode and display offer contents
  - Parameters: `offer` (bech32 string starting with "lno1")
  - Returns: `{amount_msat, description, node_id, expiry, ...}`
- `lightning_requestinvoice` - Request an invoice from an offer
  - Parameters: `offer`, `quantity` (optional), `payer_note` (optional)
  - Returns: `{invoice_request, request_id}`
- `lightning_payoffer` - Pay an offer (request invoice and pay)
  - Parameters: `offer`, `amount_msat` (optional), `quantity` (optional)
  - Returns: `{payment_hash, status}`

### Multi-Wallet Management Methods (7 methods)
- `createwallet` - Create and load a new wallet
  - Parameters: `wallet_name`, `disable_private_keys` (opt), `blank` (opt), `passphrase` (opt), `avoid_reuse` (opt), `descriptors` (opt), `load_on_startup` (opt)
  - Returns: `{name, warning}`
- `loadwallet` - Load an existing wallet
  - Parameters: `filename`, `load_on_startup` (optional)
  - Returns: `{name, warning}`
- `unloadwallet` - Unload a wallet
  - Parameters: `wallet_name` (optional), `load_on_startup` (optional)
  - Returns: `{warning}`
- `listwallets` - List currently loaded wallets
  - Parameters: none
  - Returns: `["wallet1", "wallet2", ...]`
- `listwalletdir` - List wallets in the wallet directory
  - Parameters: none
  - Returns: `{wallets: [{name}, ...]}`
- `setdefaultwallet` - Set the default wallet for RPC
  - Parameters: `wallet_name`
  - Returns: `true`
- `backupwallet` - Backup a wallet to destination
  - Parameters: `wallet_name`, `destination`
  - Returns: `null` on success

### Supported Descriptor Types
| Type | Example | Description |
|------|---------|-------------|
| `dil5(KEY)` | `dil5(02abc...)` | Dilithium5 P2PKH |
| `multi(K,KEY,...)` | `multi(2,02a...,02b...)` | K-of-N multisig |
| `sortedmulti(K,KEY,...)` | `sortedmulti(2,02a...,02b...)` | Sorted K-of-N multisig |
| `sh(EXPR)` | `sh(multi(...))` | P2SH wrapper |
| `after(TIME)` | `after(1700000000)` | Absolute timelock |
| `older(BLOCKS)` | `older(144)` | Relative timelock |

## What's New in v1.0.1 (Exchange Integration)

### Exchange Operations (8 methods)
- `exchange_generateaddresses` - Batch generate HD deposit addresses (up to 10,000)
- `exchange_importaddresses` - Import watch-only addresses for monitoring
- `exchange_queuewithdrawal` - Queue a withdrawal with priority
- `exchange_processwithdrawals` - Process pending withdrawals
- `exchange_getwithdrawalstatus` - Check withdrawal status by ID
- `exchange_getbalances` - Query balances for multiple addresses
- `exchange_consolidateutxos` - Consolidate small UTXOs
- `exchange_getdeposits` - Get deposits with confirmation counts

### API Key Management (4 methods)
- `apikey_create` - Create API key with permissions (READ, WITHDRAW, ADMIN, GENERATE)
- `apikey_list` - List all API keys
- `apikey_revoke` - Delete an API key
- `apikey_update` - Update API key permissions or settings

### Webhook Management (4 methods)
- `webhook_register` - Register notification webhook with HMAC secret
- `webhook_list` - List all registered webhooks
- `webhook_delete` - Delete a webhook
- `webhook_test` - Send test event to webhook

### Batch JSON-RPC
- **Batch Requests**: Send array of requests, receive array of responses
- **Order Preservation**: Responses match request order

### Real-Time Notifications
- **WebSocket**: Port 2212 (mainnet) - subscription-based
- **ZMQ PUB**: Port 2213 (mainnet) - 9 topics available:
  - Core: hashblock, hashtx, rawblock, rawtx
  - Lightning: lnchanopen, lnchanclose, lnpaysent, lnpayrecv, lninvoice

### Post-Quantum Cryptography Methods (3 methods)
- `getpqcinfo` - Get Dilithium5/Kyber1024 network adoption statistics
  - Parameters: none
  - Returns: `{protocol_version, signature_algorithm, key_encapsulation, connections: {total, v2_encrypted, v1_legacy, dilithium5_verified}, security_level, quantum_resistant}`
- `getzmqnotifications` - List all active ZMQ notification endpoints
  - Parameters: none
  - Returns: `[{type, address, hwm}]` for each of 9 topics
- `lightning_getnetworkinfo` - Get Lightning Network channel and payment statistics
  - Parameters: none
  - Returns: `{node_pubkey, alias, channels: {active, pending, closing}, balances: {local_msat, remote_msat, total_capacity_msat}, payments: {sent_count, received_count, fees_earned_msat}, synced_to_chain, synced_to_graph}`

## What's New in v1.2.0 (Hardware Wallet Integration)

### Hardware Wallet - Device Management (5 methods)
- `hw_enumerate` - List connected hardware wallets
- `hw_connect` - Connect to a hardware wallet by device path
- `hw_disconnect` - Disconnect from current hardware wallet
- `hw_status` - Get current connection status
- `hw_getversion` - Get device firmware and app version

### Hardware Wallet - Address Operations (4 methods)
- `hw_getaddress` - Get address from hardware wallet (account, index, display)
- `hw_getaddresses` - Get multiple addresses at once
- `hw_displayaddress` - Display address on device for verification
- `hw_getxpub` - Get extended public key for account

### Hardware Wallet - Signing Operations (2 methods)
- `hw_signtransaction` - Sign a transaction with hardware wallet
- `hw_signmessage` - Sign a message with hardware wallet

### Hardware Wallet - Wallet Integration (4 methods)
- `hw_importwatchonly` - Import hardware wallet addresses as watch-only
- `hw_sendtoaddress` - Send INT using hardware wallet for signing
- `hw_getbalance` - Get balance of hardware wallet accounts
- `hw_listtransactions` - List hardware wallet transactions

### Supported Devices
- **Ledger**: Nano S, Nano X, Nano S Plus, Stax
- **Trezor**: Model One, Model T, Safe 3

### HSM Methods (Post-Quantum Dilithium5)
- `hsm_status` - Get HSM connection status
- `hsm_listkeys` - List HSM key slots
- `hsm_generatekey` - Generate Dilithium5 key in HSM
- `hsm_sign` - Sign with HSM key
- `hsm_backup` - Export encrypted key backup

## Previous: v1.7.0

- **Unified Address Indexing Infrastructure**: Complete backend support for address queries
- **Address Index Methods** (backend implemented, RPC planned for v1.7.x):
  - `getaddressbalance` - O(1) cached balance lookup
  - `getaddressutxos` - All UTXOs for an address
  - `getaddresshistory` - Unified send/receive history with running balance
  - `getaddressmempool` - Pending unconfirmed transactions
  - `getrichlist` - Top addresses by balance
  - `getaddressrank` - Address position in rich list
  - `getaddressstats` - Transaction count, first/last seen
- **Event Log Index Methods** (backend implemented):
  - `getlogsbytopic` - Query contract logs by topic hash
  - `getlogsbycontract` - Query logs by contract address
- **Index Maintenance CLI**: New `intcoin-reindex` tool for index verification and rebuild

## Previous: v1.6.3

- **Fork Prevention & Ban Enforcement**: Automatic peer banning when ban score threshold exceeded
- **Deep Reorg Punishment**: +100 ban score penalty for reorganization attempts >6 blocks
- **Resync Support**: CLI flags `-resync` and `-reindex` for blockchain maintenance
- **6 New RPC Methods**:
  - `getpeerbanscores` - View ban scores for all connected peers
  - `getforkinfo` - Get detected chain fork information
  - `setbanthreshold` - Configure automatic ban threshold
  - `getbanthreshold` - Get current ban threshold
  - `getresyncstatus` - Check blockchain sync/reindex status
  - `reindex` - Trigger blockchain reindex (startup only)

## Previous: v1.6.2

- **Uptime RPC Fix**: `uptime` method now returns actual daemon uptime
- **Debug Flag**: Added `-noibd` flag to force exit IBD mode for debugging

## Previous: v1.6.1

- **Wallet RPCs**: Full wallet management methods for exchanges and users
  - `getnewaddress`, `getbalance`, `sendtoaddress`, `sendmany`
  - `listunspent`, `listtransactions`, `gettransaction`
  - `getwalletinfo`, `listaddresses`, `encryptwallet`
  - `walletpassphrase`, `walletlock`

## Previous: v1.5.0

- **Stealth Address RPCs**: One-time address generation and scanning
- **CoinJoin RPCs**: Multi-party mixing session management
- **Dandelion++ RPCs**: Transaction propagation privacy status
- **Privacy RPC Extensions**: Enhanced privacy network control

## Previous: v1.2.0-beta

- Enhanced Mempool RPCs, Metrics RPCs, Bridge RPCs, Atomic Swap RPCs, SPV RPCs

---

## Table of Contents

- [Overview](#overview)
- [Connection](#connection)
- [Authentication](#authentication)
- [Request Format](#request-format)
- [Response Format](#response-format)
- [Error Codes](#error-codes)
- [RPC Methods](#rpc-methods)
  - [Blockchain](#blockchain-methods)
  - [Network](#network-methods)
  - [Mining](#mining-methods)
  - [Wallet](#wallet-methods)   - [Raw Transactions](#raw-transaction-methods)
  - [Utility](#utility-methods)
  - [Fee Estimation](#fee-estimation-methods)
  - [Lightning Network](#lightning-network-methods)
  - [Enhanced Blockchain](#enhanced-blockchain-methods)
  - [Enhanced Mempool](#enhanced-mempool-methods)   - [Metrics & Monitoring](#metrics-and-monitoring-methods)   - [Atomic Swaps](#atomic-swap-methods)   - [Cross-Chain Bridges](#cross-chain-bridge-methods)   - [SPV & Bloom Filters](#spv-and-bloom-filter-methods)   - [Stealth Addresses](#stealth-address-methods)   - [CoinJoin](#coinjoin-methods)   - [Payjoin](#payjoin-methods)   - [Dandelion++](#dandelion-methods)   - [Fork Prevention & Ban Enforcement](#fork-prevention-and-ban-enforcement-methods)
  - [Resync & Maintenance](#resync-and-maintenance-methods)
  - [Address Indexing](#address-indexing-methods) **(New in v1.7.0)**
  - [Event Log Queries](#event-log-query-methods) **(New in v1.7.0)**
  - [Index and Debug](#index-and-debug-methods)
- [Examples](#examples)

---

## Overview

INTcoin implements a JSON-RPC 2.0 server for integration with existing tools and libraries.

**Features**:
- JSON-RPC 2.0 protocol
- HTTP Basic Authentication
- Industry-standard error codes
- Zero external JSON library dependencies
- Thread-safe multi-client support
- Non-blocking accept loop

---

## Connection

### Default Ports
- **Mainnet RPC**: 2211
- **Testnet RPC**: 12211

### Connection URL
```
http://127.0.0.1:2211
```

### Using intcoin-cli

The simplest way to interact with the RPC server is using `intcoin-cli`:

```bash
# Basic command
./intcoin-cli getblockcount

# With authentication
./intcoin-cli -rpcuser=myuser -rpcpassword=mypass getblockcount

# Testnet
./intcoin-cli -testnet getblockcount

# Remote server
./intcoin-cli -rpcconnect=203.0.113.100 -rpcport=2211 getblockcount
```

---

## Authentication

The RPC server supports HTTP Basic Authentication.

### Configuration

Set authentication in `intcoind` startup:

```bash
./intcoind -rpcuser=myuser -rpcpassword=mypassword
```

Or in configuration file (`~/.intcoin/intcoin.conf`):

```conf
rpcuser=myuser
rpcpassword=mypassword
rpcport=2211
rpcbind=127.0.0.1
```

### Security Best Practices

✅ **DO**:
- Use strong, randomly generated passwords (32+ characters)
- Bind to localhost (127.0.0.1) only unless necessary
- Use firewall rules to restrict access
- Use TLS/SSL proxy (nginx, stunnel) for remote access

❌ **DON'T**:
- Use weak or default passwords
- Expose RPC to public internet without TLS
- Reuse passwords across systems

### Troubleshooting Authentication

**Problem:** Admin RPC commands fail with "Authentication required for this method"

**Symptoms:**
- Commands like `loadtxoutset`, `stop`, etc. fail
- Daemon logs show: `WARNING: No RPC authentication configured!`
- Config file has `rpcuser` and `rpcpassword` set but they're not loaded

**Root Cause:**
The daemon reads config from `<datadir>/intcoin.conf`. If `-datadir=` isn't passed on the command line, the config file isn't found.

**Solution:**

1. **Ensure config is in the data directory:**
   ```bash
   # If your config is elsewhere, create a symlink
   ln -s /path/to/actual/intcoin.conf ~/.intcoin/intcoin.conf
   ```

2. **Pass `-datadir=` when starting intcoind:**
   ```bash
   intcoind -datadir=/path/to/datadir -daemon
   ```

3. **For systemd services:**
   ```ini
   ExecStart=/usr/local/bin/intcoind -datadir=/path/to/datadir -nodaemon
   ```
   Then reload: `systemctl daemon-reload && systemctl restart intcoind`

**Verify fix:** Check daemon logs for `Authentication: enabled` instead of the warning.

> **Note:** The `-conf=` argument is not currently implemented. The daemon only reads config from the data directory.

---

## Request Format

JSON-RPC 2.0 request structure:

```json
{
  "jsonrpc": "2.0",
  "id": "client-id",
  "method": "method_name",
  "params": ["param1", "param2"]
}
```

### Fields

- `jsonrpc` (string): Must be `"2.0"`
- `id` (string|number): Client-provided request identifier
- `method` (string): RPC method name
- `params` (array): Method parameters (optional, defaults to `[]`)

---

## Response Format

### Success Response

```json
{
  "jsonrpc": "2.0",
  "id": "client-id",
  "result": { ... }
}
```

### Error Response

```json
{
  "jsonrpc": "2.0",
  "id": "client-id",
  "error": {
    "code": -32601,
    "message": "Method not found"
  }
}
```

---

## Error Codes

INTcoin uses industry-standard error codes:

### Standard JSON-RPC Errors

| Code | Message | Description |
|------|---------|-------------|
| `-32700` | Parse error | Invalid JSON |
| `-32600` | Invalid request | Invalid JSON-RPC |
| `-32601` | Method not found | Unknown method |
| `-32602` | Invalid params | Invalid method parameters |
| `-32603` | Internal error | Internal JSON-RPC error |

### Application Errors

| Code | Message | Description |
|------|---------|-------------|
| `-1` | Miscellaneous error | Generic error |
| `-3` | Invalid amount | Invalid amount specified |
| `-5` | Invalid address | Invalid INTcoin address |
| `-8` | Block not found | Block hash not found |
| `-17` | Database error | Database read/write error |
| `-25` | Transaction rejected | Transaction not accepted |

---

## RPC Methods

### Blockchain Methods

#### `getblockcount`

Returns the current blockchain height.

**Parameters**: None

**Returns**: `number` - Block height

**Example**:
```bash
./intcoin-cli getblockcount
```

```json
{
  "result": 12345
}
```

---

#### `getbestblockhash`

Returns the hash of the best (tip) block.

**Parameters**: None

**Returns**: `string` - Block hash (hex)

**Example**:
```bash
./intcoin-cli getbestblockhash
```

```json
{
  "result": "00000000000000000007878ec04bb2b2e12317804810f4c26033585b3f81ffaa"
}
```

---

#### `getblockhash`

Returns the hash of the block at the specified height.

**Parameters**:
- `height` (number): Block height

**Returns**: `string` - Block hash (hex)

**Example**:
```bash
./intcoin-cli getblockhash 100
```

```json
{
  "result": "00000000009e2958c15ff9290d571bf9459e93b19765c6801ddeccadbb160a1e"
}
```

---

#### `getblock`

Returns information about a block.

**Parameters**:
- `hash` (string): Block hash (hex)
- `verbosity` (number, optional): 0 = hex, 1 = JSON, 2 = JSON with tx details (default: 1)

**Returns**: `object|string` - Block information or hex

**Example**:
```bash
./intcoin-cli getblock "00000000000000000007878ec04bb2b2e12317804810f4c26033585b3f81ffaa"
```

```json
{
  "result": {
    "hash": "00000000000000000007878ec04bb2b2e12317804810f4c26033585b3f81ffaa",
    "height": 12345,
    "version": 1,
    "merkleroot": "4a5e1e4baab89f3a32518a88c31bc87f618f76673e2cc77ab2127b7afdeda33b",
    "time": 1701648000,
    "nonce": 123456789,
    "bits": "1d00ffff",
    "difficulty": 1.0,
    "previousblockhash": "0000000000000000000123...",
    "tx": ["txid1", "txid2", ...],
    "size": 1234,
    "weight": 4936
  }
}
```

---

#### `getblockheader`

Returns block header information.

**Parameters**:
- `hash` (string): Block hash (hex)
- `verbose` (boolean, optional): true = JSON, false = hex (default: true)

**Returns**: `object|string` - Block header

---

#### `getblockchaininfo`

Returns information about the blockchain.

**Parameters**: None

**Returns**: `object` - Blockchain information

**Response Fields**:
| Field | Type | Description |
|-------|------|-------------|
| `chain` | string | Network name ("mainnet" or "testnet") |
| `blocks` | number | Current block height |
| `headers` | number | Number of headers validated |
| `bestblockhash` | string | Hash of the best (tip) block |
| `difficulty` | number | Current mining difficulty |
| `time` | number | Current Unix timestamp |
| `verificationprogress` | number | Sync progress (0.0 to 1.0) |
| `initialblockdownload` | boolean | True if node is syncing |
| `size_on_disk` | number | Total blockchain database size in bytes |
| `pruned` | boolean | True if pruning is enabled |
| `warnings` | string | Any network warnings |

**Example**:
```bash
./intcoin-cli getblockchaininfo
```

```json
{
  "result": {
    "chain": "mainnet",
    "blocks": 12345,
    "headers": 12345,
    "bestblockhash": "00000000000...",
    "difficulty": 1234567.89,
    "time": 1701648000,
    "verificationprogress": 0.9999,
    "initialblockdownload": false,
    "size_on_disk": 12345678901,
    "pruned": false,
    "warnings": ""
  }
}
```

---

#### `gettxout`

Returns details about an unspent transaction output (UTXO).

**Parameters**:
- `txid` (string): Transaction ID
- `n` (number): Output index
- `include_mempool` (boolean, optional): Include mempool (default: true)

**Returns**: `object|null` - UTXO details or null if spent

---

#### `getchaintxstats`

Returns statistics about the blockchain.

**Parameters**:
- `nblocks` (number, optional): Number of blocks to analyze (default: 1 month)
- `blockhash` (string, optional): Block hash to start from

**Returns**: `object` - Transaction statistics

---

#### `getdifficulty`

Returns the current proof-of-work difficulty.

**Parameters**: None

**Returns**: `number` - Difficulty

---

#### `getmempoolinfo`

Returns information about the memory pool.

**Parameters**: None

**Returns**: `object` - Mempool information

**Example**:
```bash
./intcoin-cli getmempoolinfo
```

```json
{
  "result": {
    "size": 123,
    "bytes": 45678,
    "usage": 234567,
    "maxmempool": 104857600,
    "mempoolminfee": 0.00001
  }
}
```

---

#### `getrawmempool`

Returns all transaction IDs in the memory pool.

**Parameters**:
- `verbose` (boolean, optional): true = JSON with details, false = array of txids (default: false)

**Returns**: `array|object` - Transaction IDs or details

---

#### `dumptxoutset`

Dump the UTXO set to a file for assumeutxo bootstrapping.

**Parameters**:
- `path` (string): File path for the UTXO snapshot

**Returns**: `object` - Snapshot information

**Example**:
```bash
./intcoin-cli dumptxoutset "/path/to/utxo_snapshot.dat"
```

```json
{
  "result": {
    "coins_written": 1234567,
    "base_hash": "00000000000000000007878ec04bb2b2e12317804810f4c26033585b3f81ffaa",
    "base_height": 500000,
    "path": "/path/to/utxo_snapshot.dat",
    "txoutset_hash": "abc123def456..."
  }
}
```

**Notes**:
- Creates a binary file with "INTUTXO1" magic header
- Includes SHA3-256 checksum for integrity verification
- Can be used with `loadtxoutset` for fast node bootstrapping

---

#### `loadtxoutset`

Load a UTXO snapshot from a file created by `dumptxoutset`.

**Parameters**:
- `path` (string): File path to the UTXO snapshot
- `expected_hash` (string, optional): Expected block hash for verification

**Returns**: `object` - Load result

**Example**:
```bash
./intcoin-cli loadtxoutset "/path/to/utxo_snapshot.dat"
```

```json
{
  "result": {
    "base_hash": "00000000000000000007878ec04bb2b2e12317804810f4c26033585b3f81ffaa",
    "coins_loaded": 1234567,
    "path": "/path/to/utxo_snapshot.dat",
    "tip_hash": "00000000000000000007878ec04bb2b2e12317804810f4c26033585b3f81ffaa"
  }
}
```

**Notes**:
- Verifies SHA3-256 checksum before loading
- Used for assumeutxo fast sync
- Optional hash verification for additional security

---

#### `getchainstates`

Returns information about all active chainstates, including background validation status for assumeutxo.

**Parameters**: None

**Returns**: `object` - Chainstate information
- `chainstates`: Array of chainstate objects

**Example**:
```bash
./intcoin-cli getchainstates
```

```json
{
  "result": {
    "chainstates": [
      {
        "validated": true,
        "best_block_hash": "00000000000000000007878...",
        "best_block_height": 500000,
        "blocks_until_snapshot_complete": 0,
        "coins_count": 12345678,
        "difficulty": 25000000.5
      }
    ]
  }
}
```

**With background validation (assumeutxo)**:
```json
{
  "result": {
    "chainstates": [
      {
        "validated": true,
        "best_block_hash": "00000000000000000007878...",
        "best_block_height": 500000,
        "blocks_until_snapshot_complete": 0,
        "coins_count": 12345678,
        "difficulty": 25000000.5
      },
      {
        "validated": false,
        "best_block_hash": "000000000000000000054a1...",
        "best_block_height": 450000,
        "blocks_until_snapshot_complete": 50000,
        "snapshot_blockhash": "00000000000000000007878..."
      }
    ]
  }
}
```

**Notes**:
- First chainstate is always the main validation chainstate
- Second chainstate appears when running assumeutxo background validation
- `validated: false` indicates blocks not yet fully validated
- `blocks_until_snapshot_complete` shows progress of background validation

---

#### `pruneblockchain`

Prune blockchain data up to a specified height.

**Parameters**:
- `height` (number): Prune blocks up to this height

**Returns**: `number` - Height of last pruned block

**Example**:
```bash
./intcoin-cli pruneblockchain 100000
```

```json
{
  "result": 99999
}
```

**Notes**:
- Requires `-prune` to be enabled in configuration
- Maintains minimum 288 blocks from tip for reorg safety
- Cannot prune at or above current tip

---

### Network Methods

#### `getnetworkinfo`

Returns information about the P2P network.

**Parameters**: None

**Returns**: `object` - Network information

**Example**:
```bash
./intcoin-cli getnetworkinfo
```

```json
{
  "result": {
    "version": 100000,
    "subversion": "/INTcoin:1.0.0/",
    "protocolversion": 70002,
    "localservices": "0000000000000001",
    "localrelay": true,
    "timeoffset": 0,
    "networkactive": true,
    "connections": 8,
    "networks": [
      {
        "name": "ipv4",
        "limited": false,
        "reachable": true,
        "proxy": "",
        "proxy_randomize_credentials": false
      }
    ],
    "relayfee": 0.00001000,
    "incrementalfee": 0.00001000,
    "asmap_enabled": true,
    "asmap_file": "/path/to/asmap.dat",
    "asmap_size": 15234567,
    "warnings": ""
  }
}
```

**ASMap Fields** (v1.5.3):
- `asmap_enabled`: Whether ASMap is loaded for ASN-aware peer diversity
- `asmap_file`: Path to loaded ASMap file (only if enabled)
- `asmap_size`: Size of ASMap data in bytes (only if enabled)

---

#### `getpeerinfo`

Returns information about connected peers.

**Parameters**: None

**Returns**: `array` - Array of peer objects

**Example**:
```bash
./intcoin-cli getpeerinfo
```

```json
{
  "result": [
    {
      "id": 1,
      "addr": "51.155.97.192:2210",
      "addrlocal": "203.0.113.50:50123",
      "services": "0000000000000001",
      "lastsend": 1701648000,
      "lastrecv": 1701648001,
      "bytessent": 12345,
      "bytesrecv": 54321,
      "conntime": 1701640000,
      "timeoffset": 0,
      "pingtime": 0.012,
      "version": 70015,
      "subver": "/INTcoin:1.0.0/",
      "inbound": false,
      "banscore": 0,
      "synced_headers": 12345,
      "synced_blocks": 12345
    }
  ]
}
```

---

#### `getconnectioncount`

Returns the number of connections to other nodes.

**Parameters**: None

**Returns**: `number` - Connection count

---

#### `addnode`

Manually add or remove a node.

**Parameters**:
- `node` (string): Node address (IP:port)
- `command` (string): "add", "remove", or "onetry"

**Returns**: `null`

**Example**:
```bash
./intcoin-cli addnode "51.155.97.192:2210" "add"
```

---

#### `addconnection`

Open an outbound connection to a specified peer with a specific connection type.

**Parameters**:
- `address` (string): Node address (IP:port)
- `connection_type` (string): Connection type: "outbound-full-relay", "block-relay-only", "addr-fetch", or "feeler"

**Returns**: `object` - Connection result
- `address`: The address connected to
- `connection_type`: The type of connection
- `connected`: Whether connection succeeded

**Example**:
```bash
./intcoin-cli addconnection "51.155.97.192:2210" "outbound-full-relay"
./intcoin-cli addconnection "51.155.97.192:2210" "block-relay-only"
```

```json
{
  "result": {
    "address": "51.155.97.192:2210",
    "connection_type": "block-relay-only",
    "connected": true
  }
}
```

**Connection Types**:
- `outbound-full-relay`: Full relay connection (blocks + transactions)
- `block-relay-only`: Block relay only (privacy-preserving)
- `addr-fetch`: Temporary connection to fetch peer addresses
- `feeler`: Short-lived test connection

**Notes**:
- Requires admin authentication
- More granular control than `addnode`
- `block-relay-only` improves privacy by not relaying transactions

---

#### `getreconnectionstats`

Returns statistics about the reconnection queue for outbound peers. (v1.5.1)

**Parameters**: None

**Returns**: `object` - Reconnection queue statistics
- `total_queued`: Total peers ever queued for reconnection
- `successful`: Successful reconnections
- `failed`: Failed after maximum retries
- `expired`: Expired from queue (5+ minutes old)
- `current_queue_size`: Current number of entries in queue

**Example**:
```bash
./intcoin-cli getreconnectionstats
```

```json
{
  "result": {
    "total_queued": 47,
    "successful": 38,
    "failed": 3,
    "expired": 2,
    "current_queue_size": 4
  }
}
```

**Notes**:
- The reconnection queue helps NAT'd peers reconnect quickly after temporary disconnections
- Only outbound peers that were connected for 30+ seconds are queued
- Each entry retries up to 3 times before being removed
- Queue entries expire after 5 minutes

---

#### `getreconnectionqueue`

Returns the current reconnection queue entries. (v1.5.1)

**Parameters**: None

**Returns**: `array` - Array of reconnection queue entries
- `address`: Peer address
- `connection_type`: Original connection type
- `retry_count`: Number of reconnection attempts made
- `session_uptime`: How long the peer was previously connected (seconds)
- `queued_at`: When the entry was queued (Unix timestamp)

**Example**:
```bash
./intcoin-cli getreconnectionqueue
```

```json
{
  "result": [
    {
      "address": "38.165.21.95:2210",
      "connection_type": "outbound-full-relay",
      "retry_count": 1,
      "session_uptime": 3847,
      "queued_at": 1740422500
    }
  ]
}
```

---

#### `getconnectionstats`

Returns detailed connection failure and disconnect statistics for network diagnostics. (v1.5.12)

**Parameters**: None

**Returns**: `object` - Connection statistics
- `connection_failures`: Connection failure statistics
  - `total_attempts`: Total connection attempts
  - `successful`: Successful connections
  - `failed`: Failed connections
  - `success_rate`: Success rate (0.0-1.0)
  - `by_reason`: Per-reason failure counts
    - `backoff`: Peer in exponential backoff
    - `banned`: Peer is banned
    - `loopback`: Loopback address rejected
    - `self_connection`: Would connect to self
    - `diversity_violation`: NetGroup/ASN diversity not met
    - `socket_error`: Socket creation failed
    - `connect_failed`: connect() error
    - `timeout`: Connection timed out
    - `fd_limit`: File descriptor limit exceeded
    - `handshake`: Handshake failure
    - `wrong_network`: Wrong network magic
    - `protocol_error`: Protocol violation
    - `max_connections`: Connection limit reached
    - `unreachable`: Network unreachable
    - `refused`: Connection refused
    - `reset`: Connection reset
    - `other`: Other failures
- `disconnects`: Disconnect statistics
  - `total`: Total disconnects
  - `by_reason`: Per-reason disconnect counts
    - `timeout_no_version`: VERSION timeout
    - `timeout_no_verack`: VERACK timeout
    - `timeout_idle`: Idle timeout (10 min)
    - `timeout_ping`: Ping timeout
    - `buffer_overflow`: Buffer overflow
    - `ban_score_exceeded`: Ban score exceeded
    - `wrong_network`: Wrong network magic
    - `block_stall`: Block download stalled
    - `self_connection`: Self-connection via nonce
    - `manual`: Manual disconnect
    - `shutdown`: Node shutting down
    - `connection_lost`: Connection closed by remote
    - `connection_reset`: TCP RST received
    - `protocol_error`: Protocol error
    - `other`: Other disconnects

**Example**:
```bash
./intcoin-cli getconnectionstats
```

```json
{
  "result": {
    "connection_failures": {
      "total_attempts": 150,
      "successful": 120,
      "failed": 30,
      "success_rate": 0.8,
      "by_reason": {
        "backoff": 5,
        "banned": 2,
        "loopback": 0,
        "self_connection": 1,
        "diversity_violation": 3,
        "socket_error": 0,
        "connect_failed": 2,
        "timeout": 8,
        "fd_limit": 0,
        "handshake": 1,
        "wrong_network": 0,
        "protocol_error": 0,
        "max_connections": 0,
        "unreachable": 3,
        "refused": 10,
        "reset": 2,
        "other": 0
      }
    },
    "disconnects": {
      "total": 45,
      "by_reason": {
        "timeout_no_version": 3,
        "timeout_no_verack": 2,
        "timeout_idle": 10,
        "timeout_ping": 0,
        "buffer_overflow": 0,
        "ban_score_exceeded": 1,
        "wrong_network": 0,
        "block_stall": 5,
        "self_connection": 0,
        "manual": 2,
        "shutdown": 0,
        "connection_lost": 15,
        "connection_reset": 5,
        "protocol_error": 2,
        "other": 0
      }
    }
  }
}
```

**Notes**:
- Use this method to diagnose network connectivity issues
- High `refused` count may indicate firewall issues or dead peers in address book
- High `timeout` count may indicate network latency issues
- High `self_connection` count may indicate NAT/routing configuration issues
- `block_stall` disconnects are normal during IBD when some peers are slow

---

#### `disconnectnode`

Disconnect from a node.

**Parameters**:
- `address` (string, optional): Node IP address
- `nodeid` (number, optional): Node ID

**Returns**: `null`

---

#### `getaddednodeinfo`

Returns information about manually added nodes.

**Parameters**:
- `node` (string, optional): Specific node address

**Returns**: `array` - Added node information

---

#### `setban`

Ban or unban an IP address or subnet. Bans are persisted to disk in `banlist.json` and survive restarts.

**Parameters**:
- `subnet` (string): IP address or CIDR subnet (e.g., "192.168.1.100" or "192.168.0.0/16")
- `command` (string): "add" or "remove"
- `bantime` (number, optional): Ban duration in seconds. Default: 86400 (24h). Use 0 for permanent ban.
- `absolute` (boolean, optional): If true, bantime is a Unix timestamp. If false (default), it's relative to now.

**Returns**: `null`

**Examples**:
```bash
# Ban single IP for 24 hours
./intcoin-cli setban "203.0.113.100" "add" 86400

# Ban entire /16 subnet permanently
./intcoin-cli setban "10.0.0.0/16" "add" 0

# Ban until specific timestamp (absolute)
./intcoin-cli setban "192.168.1.50" "add" 1735689600 true

# Remove ban
./intcoin-cli setban "203.0.113.100" "remove"
```

---

#### `listbanned`

Returns all banned IPs/subnets with ban details.

**Parameters**: None

**Returns**: `array` - Array of ban entries:
- `address` (string): IP or CIDR subnet
- `banned_until` (number): Unix timestamp when ban expires (0 = permanent)
- `ban_remaining` (number): Seconds until expiry (-1 = permanent)
- `ban_created` (number): Unix timestamp when ban was created
- `ban_reason` (string): Reason for ban ("manually_added", "node_misbehaving", etc.)

**Example Response**:
```json
[
  {
    "address": "192.168.1.100",
    "banned_until": 1735776000,
    "ban_remaining": 86400,
    "ban_created": 1735689600,
    "ban_reason": "manually_added"
  },
  {
    "address": "10.0.0.0/16",
    "banned_until": 0,
    "ban_remaining": -1,
    "ban_created": 1735600000,
    "ban_reason": "dos_attack"
  }
]
```

---

#### `clearbanned`

Clear all banned IPs. Changes are persisted immediately to disk.

**Parameters**: None

**Returns**: `null`

---

### Mining Methods

#### `getmininginfo`

Returns mining-related information.

**Parameters**: None

**Returns**: `object` - Mining information

**Example**:
```bash
./intcoin-cli getmininginfo
```

```json
{
  "result": {
    "blocks": 12345,
    "currentblocksize": 1234,
    "currentblockweight": 4936,
    "difficulty": 1234567.89,
    "networkhashps": 123456789012345,
    "pooledtx": 123,
    "chain": "main",
    "warnings": ""
  }
}
```

---

#### `getblocktemplate`

Returns a block template for mining.

**Parameters**:
- `template_request` (object, optional): Template request options

**Returns**: `object` - Block template

---

#### `submitblock`

Submit a mined block.

**Parameters**:
- `hexdata` (string): Block data (hex)

**Returns**: `null|string` - null on success, error string on failure

---

#### `generatetoaddress`

Mine blocks immediately to specified address (testnet/regtest only).

**Parameters**:
- `nblocks` (number): Number of blocks to mine
- `address` (string): Address to receive block rewards

**Returns**: `array` - Array of block hashes

**Example**:
```bash
./intcoin-cli -testnet generatetoaddress 10 "int1qxyz..."
```

---

### Pool Server Methods

These methods are available when the built-in pool server is enabled (`-poolserver` option).

#### `pool_getinfo`

Returns pool server statistics.

**Parameters**: None

**Returns**: `object` - Pool statistics

**Example**:
```bash
./intcoin-cli pool_getinfo
```

```json
{
  "result": {
    "workers_online": 42,
    "workers_total": 156,
    "pool_hashrate": 1234567890.0,
    "pool_hashrate_formatted": "1.23 GH/s",
    "network_hashrate": 98765432100.0,
    "network_difficulty": 12345678.9,
    "current_height": 8500,
    "blocks_found": 23,
    "blocks_orphaned": 1,
    "shares_total": 456789,
    "total_paid": 2400000000000000,
    "luck": 105.2
  }
}
```

---

#### `pool_getworkers`

Returns statistics for all connected workers.

**Parameters**: None

**Returns**: `array` - Array of worker statistics

**Example**:
```bash
./intcoin-cli pool_getworkers
```

```json
{
  "result": [
    {
      "name": "miner01",
      "ip": "192.168.1.100",
      "difficulty": 16.0,
      "hashrate": 45000000.0,
      "hashrate_formatted": "45.00 MH/s",
      "shares_accepted": 1234,
      "shares_rejected": 5,
      "blocks_found": 1,
      "online": true
    }
  ]
}
```

---

#### `pool_getworker`

Returns statistics for a specific worker.

**Parameters**:
- `worker_name` (string): Name of the worker

**Returns**: `object` - Worker statistics

**Example**:
```bash
./intcoin-cli pool_getworker "miner01"
```

---

#### `pool_getpendingblocks`

Returns list of blocks pending maturity (waiting for 100 confirmations).

**Parameters**: None

**Returns**: `array` - Array of pending blocks

**Example**:
```bash
./intcoin-cli pool_getpendingblocks
```

```json
{
  "result": [
    {
      "height": 8456,
      "hash": "0000000abc123...",
      "reward": 10511363600000000,
      "finder": "miner01",
      "confirmations": 44,
      "mature": false,
      "paid": false
    }
  ]
}
```

---

#### `pool_triggerpayout`

Manually trigger payout processing.

**Parameters**: None

**Returns**: `boolean` - true on success

**Example**:
```bash
./intcoin-cli pool_triggerpayout
```

---

### Wallet Methods


These methods require the daemon to be started with a wallet loaded (`-wallet=<name>` option).

#### `getnewaddress`

Generate a new receiving address.

**Parameters**:
- `label` (string, optional): Account label for the address
- `address_type` (string, optional): Address type (default: bech32)

**Returns**: `string` - New INTcoin address

**Example**:
```bash
./intcoin-cli getnewaddress
./intcoin-cli getnewaddress "savings"
```

```json
{
  "result": "int1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4"
}
```

---

#### `getbalance`

Get the total available balance in the wallet.

**Parameters**:
- `dummy` (string, optional): Ignored (for compatibility)
- `minconf` (number, optional): Minimum confirmations (default: 1)
- `include_watchonly` (boolean, optional): Include watch-only addresses

**Returns**: `number` - Balance in INT

**Example**:
```bash
./intcoin-cli getbalance
./intcoin-cli getbalance "*" 6
```

```json
{
  "result": 1234.56789012
}
```

---

#### `getunconfirmedbalance`

Get the unconfirmed balance (0 confirmations).

**Parameters**: None

**Returns**: `number` - Unconfirmed balance in INT

**Example**:
```bash
./intcoin-cli getunconfirmedbalance
```

---

#### `listunspent`

List unspent transaction outputs (UTXOs).

**Parameters**:
- `minconf` (number, optional): Minimum confirmations (default: 1)
- `maxconf` (number, optional): Maximum confirmations (default: 9999999)
- `addresses` (array, optional): Filter by addresses
- `include_unsafe` (boolean, optional): Include UTXOs not safe to spend (default: true)
- `query_options` (object, optional): Additional query options:
  - `minimumAmount` (number): Minimum value of UTXOs to return
  - `maximumAmount` (number): Maximum value of UTXOs to return
  - `maximumCount` (number): Maximum number of UTXOs to return (default: 0 = unlimited)
  - `minimumSumAmount` (number): Minimum sum value of all UTXOs

**Returns**: `array` - List of UTXOs with fields:
- `txid`, `vout`, `address`, `amount`, `confirmations`
- `scriptPubKey`, `spendable`, `solvable`, `safe`

**Example**:
```bash
./intcoin-cli listunspent
./intcoin-cli listunspent 6 9999999 '["int1qxyz..."]'
./intcoin-cli listunspent 1 9999999 '[]' true '{"minimumAmount": 0.1, "maximumCount": 100}'
```

```json
{
  "result": [
    {
      "txid": "abc123...",
      "vout": 0,
      "address": "int1qw508d6...",
      "amount": 10.5,
      "confirmations": 100,
      "spendable": true,
      "solvable": true,
      "safe": true
    }
  ]
}
```

---

#### `listtransactions`

List recent transactions for the wallet.

**Parameters**:
- `label` (string, optional): Filter by label (use "*" for all)
- `count` (number, optional): Number of transactions (default: 10)
- `skip` (number, optional): Skip first N transactions (default: 0)
- `include_watchonly` (boolean, optional): Include watch-only addresses

**Returns**: `array` - List of transactions

**Example**:
```bash
./intcoin-cli listtransactions
./intcoin-cli listtransactions "*" 20 0
```

```json
{
  "result": [
    {
      "txid": "abc123...",
      "category": "receive",
      "amount": 10.5,
      "confirmations": 50,
      "time": 1705689600,
      "address": "int1qw508d6..."
    }
  ]
}
```

---

#### `gettransaction`

Get detailed information about a wallet transaction.

**Parameters**:
- `txid` (string): Transaction ID
- `include_watchonly` (boolean, optional): Include watch-only addresses

**Returns**: `object` - Transaction details

**Example**:
```bash
./intcoin-cli gettransaction "abc123..."
```

```json
{
  "result": {
    "txid": "abc123...",
    "amount": 10.5,
    "confirmations": 50,
    "blockhash": "def456...",
    "blockindex": 5,
    "blocktime": 1705689600,
    "time": 1705689500,
    "details": [
      {
        "address": "int1qw508d6...",
        "category": "receive",
        "amount": 10.5
      }
    ]
  }
}
```

---

#### `sendtoaddress`

Send INT to an address.

**Parameters**:
- `address` (string): Destination address
- `amount` (number): Amount in INT (max: 21000000)
- `comment` (string, optional): Transaction comment
- `comment_to` (string, optional): Comment for recipient
- `subtractfeefromamount` (boolean, optional): Deduct fee from amount (default: false)
- `replaceable` (boolean, optional): Allow RBF fee bumping (default: false)
- `conf_target` (number, optional): Confirmation target in blocks for fee estimation (default: 6)

**Returns**: `string` - Transaction ID

**Notes**:
- Amount is validated against maximum supply (21M INT)
- Fee is estimated using smart fee estimation if `conf_target` specified
- RBF-enabled transactions can be bumped with `bumpfee`

**Example**:
```bash
./intcoin-cli sendtoaddress "int1qxyz..." 10.5
./intcoin-cli sendtoaddress "int1qxyz..." 100 "Payment" "John" true
./intcoin-cli sendtoaddress "int1qxyz..." 50 "" "" false true 3
```

```json
{
  "result": "txid123..."
}
```

---

#### `sendmany`

Send to multiple addresses in a single transaction.

**Parameters**:
- `dummy` (string): Must be "" (for compatibility)
- `amounts` (object): Address-amount pairs
- `minconf` (number, optional): Minimum confirmations (default: 1)
- `comment` (string, optional): Transaction comment
- `subtractfeefrom` (array, optional): Addresses to subtract fee from

**Returns**: `string` - Transaction ID

**Example**:
```bash
./intcoin-cli sendmany "" '{"int1qaddr1":10,"int1qaddr2":20}'
```

```json
{
  "result": "txid456..."
}
```

---

#### `getwalletinfo`

Get wallet status and information.

**Parameters**: None

**Returns**: `object` - Wallet information

**Example**:
```bash
./intcoin-cli getwalletinfo
```

```json
{
  "result": {
    "walletname": "default",
    "walletversion": 169900,
    "balance": 1234.56789012,
    "unconfirmed_balance": 10.5,
    "immature_balance": 0,
    "txcount": 150,
    "keypoololdest": 1700000000,
    "keypoolsize": 1000,
    "unlocked_until": 0,
    "paytxfee": 0.0001
  }
}
```

---

#### `listaddresses`

List all addresses in the wallet.

**Parameters**:
- `label` (string, optional): Filter by label

**Returns**: `array` - List of addresses

**Example**:
```bash
./intcoin-cli listaddresses
```

```json
{
  "result": [
    "int1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4",
    "int1qrp33g0q5c5txsp9arysrx4k6zdkfs4nce4xj0g"
  ]
}
```

---

#### `encryptwallet`

Encrypt the wallet with a passphrase.

**Parameters**:
- `passphrase` (string): Encryption passphrase

**Returns**: `string` - Status message

**Example**:
```bash
./intcoin-cli encryptwallet "my_secure_passphrase"
```

**Note**: This will shut down the daemon. You must restart it after encryption.

---

#### `walletpassphrase`

Unlock an encrypted wallet for a specified time.

**Parameters**:
- `passphrase` (string): Wallet passphrase
- `timeout` (number): Time in seconds to keep wallet unlocked

**Returns**: `null`

**Example**:
```bash
./intcoin-cli walletpassphrase "my_secure_passphrase" 60
```

---

#### `walletlock`

Lock the wallet immediately.

**Parameters**: None

**Returns**: `null`

**Example**:
```bash
./intcoin-cli walletlock
```

---

#### `keypoolrefill`

Refill the keypool with pre-generated addresses.

**Parameters**:
- `newsize` (number, optional): Target keypool size (default: 100, max: 10000)

**Returns**: `null`

**Example**:
```bash
./intcoin-cli keypoolrefill
./intcoin-cli keypoolrefill 200
```

**Notes**:
- Pre-generates addresses for better privacy and backup safety
- Requires wallet to be unlocked

---

#### `getrawchangeaddress`

Returns a new address for receiving change. This uses the internal keypool and does not get a label.

**Parameters**: None

**Returns**: `string` - A new change address

**Example**:
```bash
./intcoin-cli getrawchangeaddress
```

```json
{
  "result": "int1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4"
}
```

**Notes**:
- Change addresses are from the internal keypool
- Used for coin control and custom transaction building
- Requires wallet to be unlocked

---

#### `sendall`

Spend the value of all (or specific) confirmed UTXOs to one or more recipients.

**Parameters**:
- `recipients` (array, required): Array of recipient addresses
- `conf_target` (number, optional): Confirmation target in blocks
- `fee_rate` (number, optional): Fee rate in ints/vB
- `options` (object, optional): Additional options

**Returns**: `object` - Transaction details
- `txid`: Transaction ID
- `complete`: Whether the transaction is complete

**Example**:
```bash
./intcoin-cli sendall '["int1abc123..."]'
./intcoin-cli sendall '["int1abc123..."]' null 2
```

```json
{
  "result": {
    "txid": "abc123def456...",
    "complete": true
  }
}
```

**Notes**:
- Drains entire wallet balance to the specified recipients
- Fees are automatically calculated and deducted
- Useful for consolidation or closing a wallet

---

#### `abortrescan`

Abort a running wallet rescan triggered by rescanblockchain.

**Parameters**: None

**Returns**: `boolean` - True if rescan was aborted, false if no rescan was running

**Example**:
```bash
./intcoin-cli abortrescan
```

**Notes**:
- Useful if rescan is taking too long
- Safe to call even if no rescan is running

---

#### `simulaterawtransaction`

Simulate the effects of one or more raw transactions on wallet balance.

**Parameters**:
- `rawtxs` (array, required): Array of raw transaction hex strings
- `options` (object, optional): Simulation options

**Returns**: `object` - Simulation results
- `balance_change`: Net change to wallet balance in INT

**Example**:
```bash
./intcoin-cli simulaterawtransaction '["0100000001..."]'
```

```json
{
  "result": {
    "balance_change": -1.5
  }
}
```

**Notes**:
- Does not broadcast transactions
- Useful for previewing transaction effects
- Accounts for inputs from and outputs to wallet

---

#### `listlockunspent`

List all temporarily locked unspent transaction outputs.

**Parameters**: None

**Returns**: `array` - List of locked outputs

**Example**:
```bash
./intcoin-cli listlockunspent
```

```json
{
  "result": [
    {
      "txid": "abc123...",
      "vout": 0
    }
  ]
}
```

---

#### `listreceivedbyaddress`

List balances by receiving address.

**Parameters**:
- `minconf` (number, optional): Minimum confirmations (default: 1)
- `include_empty` (boolean, optional): Include addresses with zero balance (default: false)
- `include_watchonly` (boolean, optional): Include watch-only addresses (default: false)
- `address_filter` (string, optional): Filter to specific address

**Returns**: `array` - List of addresses with balances

**Example**:
```bash
./intcoin-cli listreceivedbyaddress
./intcoin-cli listreceivedbyaddress 6 true
```

```json
{
  "result": [
    {
      "address": "int1qw508d6...",
      "amount": 10.5,
      "confirmations": 100,
      "label": "savings",
      "txids": ["abc123...", "def456..."]
    }
  ]
}
```

---

#### `send`

Send a transaction (modern interface).

**Parameters**:
- `outputs` (object|array): `{"address": amount}` or `[{"address": amount}, ...]`
- `conf_target` (number, optional): Confirmation target in blocks
- `fee_rate` (number, optional): Fee rate in ints per vbyte
- `options` (object, optional): Additional options

**Returns**: `object` - Transaction result

**Example**:
```bash
./intcoin-cli send '{"int1qxyz...": 1.5}'
./intcoin-cli send '{"int1qxyz...": 1.5, "int1qabc...": 2.0}'
```

```json
{
  "result": {
    "txid": "abc123def456...",
    "complete": true
  }
}
```

**Notes**:
- Modern replacement for `sendtoaddress` and `sendmany`
- Supports multiple outputs in a single call
- Optional fee rate control

---

#### `setwalletflag`

Configure wallet flags.

**Parameters**:
- `flag` (string): Flag name to set
- `value` (boolean): Value to set (default: true)

**Supported Flags**:
| Flag | Description |
|------|-------------|
| `avoid_reuse` | Avoid address reuse for improved privacy |

**Returns**: `object` - Result with flag name and new value

**Example**:
```bash
./intcoin-cli setwalletflag "avoid_reuse" true
./intcoin-cli setwalletflag "avoid_reuse" false
```

```json
{
  "result": {
    "flag_name": "avoid_reuse",
    "flag_state": true,
    "warnings": ""
  }
}
```

**Notes**:
- Changes are persisted to wallet database
- Some flags may require wallet encryption to be unlocked

---

#### `migratewallet`

Migrate wallet to descriptor format.

**Parameters**:
- `wallet_name` (string, optional): Name of wallet to migrate (default: currently loaded wallet)
- `passphrase` (string, optional): Wallet passphrase if encrypted

**Returns**: `object` - Migration result

**Example**:
```bash
./intcoin-cli migratewallet
./intcoin-cli migratewallet "legacy_wallet" "mypassphrase"
```

```json
{
  "result": {
    "wallet_name": "wallet.dat",
    "watchonly_name": "wallet_watchonly.dat",
    "solvables_name": "wallet_solvables.dat",
    "backup_path": "/path/to/backup/wallet.dat.bak"
  }
}
```

**Notes**:
- INTcoin wallets use descriptor format by default
- For wallets already in descriptor format, returns `{"status": "already-migrated"}`
- Creates backup of original wallet before migration
- May create additional watchonly/solvables wallets for complex scripts

---

### Raw Transaction Methods

#### `getrawtransaction`

Returns raw transaction data.

**Parameters**:
- `txid` (string): Transaction ID
- `verbose` (boolean, optional): true = JSON, false = hex (default: false)

**Returns**: `string|object` - Transaction hex or details

---

#### `decoderawtransaction`

Decode a raw transaction hex.

**Parameters**:
- `hexstring` (string): Transaction hex

**Returns**: `object` - Decoded transaction

---

#### `createrawtransaction`

Create a raw transaction.

**Parameters**:
- `inputs` (array): Array of input objects
- `outputs` (object): Output addresses and amounts

**Returns**: `string` - Transaction hex

**Example**:
```bash
./intcoin-cli createrawtransaction '[{"txid":"abc...","vout":0}]' '{"int1qxyz...":10.5}'
```

---

#### `signrawtransaction`

Sign a raw transaction.

**Parameters**:
- `hexstring` (string): Transaction hex
- `prevtxs` (array, optional): Previous transaction outputs
- `privkeys` (array, optional): Private keys

**Returns**: `object` - Signed transaction

---

#### `sendrawtransaction`

Broadcast a raw transaction.

**Parameters**:
- `hexstring` (string): Signed transaction hex

**Returns**: `string` - Transaction ID

---

#### `bumpfee`

Bump the fee of an unconfirmed transaction using RBF (Replace-By-Fee).

**Parameters**:
- `txid` (string, required): The txid to bump
- `options` (object, optional):
  - `fee_rate` (number): New fee rate in ints/vbyte (0 = auto estimate)
  - `replaceable` (boolean): Make new tx RBF-replaceable (default: true)
  - `conf_target` (number): Confirmation target in blocks
  - `estimate_mode` (string): "conservative" or "economical"

**Returns**: `object`
- `txid` (string): The new transaction ID
- `origfee` (number): Original fee in INT
- `fee` (number): New fee in INT
- `errors` (array): Any warnings

**Example**:
```bash
./intcoin-cli bumpfee "abc123def456..."
./intcoin-cli bumpfee "abc123def456..." '{"fee_rate": 20}'
```

**Notes**:
- Requires the transaction to be in the wallet
- Original transaction must be unconfirmed
- Original transaction must signal RBF (sequence < 0xfffffffe)

---

#### `pstbumpfee`

Create a PST (Partially Signed Transaction) for bumping fee of an unconfirmed transaction.

**Parameters**: Same as `bumpfee`

**Returns**: `object`
- `pst` (string): Base64-encoded PST
- `origfee` (number): Original fee in INT
- `fee` (number): New fee in INT
- `errors` (array): Any warnings

**Notes**:
- Does not broadcast automatically
- Use for hardware wallet or multisig workflows

---

#### `bumpfeecpfp`

Bump the fee of an unconfirmed transaction using CPFP (Child Pays For Parent). Creates a child transaction that spends an output from the parent with a high enough fee to incentivize miners to include both. (v1.5.3)

**Parameters**:
- `txid` (string, required): The parent txid to bump
- `options` (object, optional):
  - `fee_rate` (number): Target package fee rate in ints/vbyte (0 = auto)
  - `replaceable` (boolean): Make child tx RBF-replaceable (default: true)
  - `conf_target` (number): Confirmation target in blocks
  - `change_address` (string): Custom change address

**Returns**: `object`
- `txid` (string): The child transaction ID
- `parent_txid` (string): The parent transaction ID
- `parent_fee` (number): Parent fee in INT
- `parent_size` (number): Parent size in bytes
- `child_fee` (number): Child fee in INT
- `child_size` (number): Child size in bytes
- `package_fee` (number): Total package fee in INT
- `package_size` (number): Total package size in bytes
- `package_feerate` (number): Package fee rate in ints/vbyte
- `errors` (array): Any warnings

**Example**:
```bash
./intcoin-cli bumpfeecpfp "abc123def456..."
./intcoin-cli bumpfeecpfp "abc123def456..." '{"fee_rate": 50}'
```

**Notes**:
- Use when the parent transaction doesn't signal RBF
- Requires a wallet-owned unspent output in the parent
- Works with package relay for mempool acceptance
- Parent can be any unconfirmed transaction with wallet outputs

**When to use CPFP vs RBF**:
| Scenario | Use |
|----------|-----|
| Original tx signals RBF | `bumpfee` (more efficient) |
| Original tx doesn't signal RBF | `bumpfeecpfp` |
| Received payment is stuck | `bumpfeecpfp` (only option) |
| Hardware wallet/multisig | `pstbumpfee` |

---

### Utility Methods

#### `help`

List all commands or get help for a specific command.

**Parameters**:
- `command` (string, optional): Command name

**Returns**: `string` - Help text

**Example**:
```bash
./intcoin-cli help
./intcoin-cli help getblock
```

---

#### `uptime`

Returns the daemon uptime in seconds.

**Parameters**: None

**Returns**: `number` - Uptime in seconds

---

#### `getinfo`

Returns general information about the node.

**Parameters**: None

**Returns**: `object` - Node information (deprecated, use specialized methods)

---

#### `validateaddress`

Validate an INTcoin address.

**Parameters**:
- `address` (string): INTcoin address

**Returns**: `object` - Validation result

**Example**:
```bash
./intcoin-cli validateaddress "int1qxyz..."
```

```json
{
  "result": {
    "isvalid": true,
    "address": "int1qxyz...",
    "scriptPubKey": "0014...",
    "iswitness": true,
    "witness_version": 0,
    "witness_program": "..."
  }
}
```

---

#### `verifymessage`

Verify a signed message.

**Parameters**:
- `address` (string): INTcoin address
- `signature` (string): Message signature
- `message` (string): Message text

**Returns**: `boolean` - Verification result

---

#### `echo`

Echo parameters back for RPC testing.

**Parameters**:
- Any parameters (variadic)

**Returns**: `array` - The same parameters echoed back

**Example**:
```bash
./intcoin-cli echo "hello" 123 true
```

```json
{
  "result": ["hello", 123, true]
}
```

**Notes**:
- Useful for testing RPC client implementations
- Available in all network modes

---

#### `echojson`

Echo JSON parameters for testing.

**Parameters**:
- `json` (object|array): JSON data to echo

**Returns**: `object|array` - The same JSON data echoed back

**Example**:
```bash
./intcoin-cli echojson '{"key": "value", "num": 42}'
```

```json
{
  "result": {"key": "value", "num": 42}
}
```

---

#### `setmocktime`

Set mock time for regtest testing.

**Parameters**:
- `timestamp` (number): Unix timestamp to set, or 0 to return to real time

**Returns**: `null`

**Example**:
```bash
./intcoin-cli setmocktime 1700000000
./intcoin-cli setmocktime 0
```

**Notes**:
- Only available in regtest mode
- Affects block timestamps, transaction locktime validation, etc.
- Set to 0 to return to using real system time

---

#### `mockscheduler`

Bump scheduler forward for regtest testing.

**Parameters**:
- `delta_time` (number): Seconds to bump forward (1-3600)

**Returns**: `null`

**Example**:
```bash
./intcoin-cli mockscheduler 60
```

**Notes**:
- Only available in regtest mode
- Useful for testing time-dependent scheduled tasks
- Maximum delta is 3600 seconds (1 hour)

---

#### `syncwithvalidationinterfacequeue`

Wait for validation callbacks to complete.

**Parameters**: None

**Returns**: `null`

**Example**:
```bash
./intcoin-cli syncwithvalidationinterfacequeue
```

**Notes**:
- Blocks until all pending validation callbacks have been processed
- Useful for testing to ensure all async validation has completed
- Called internally before shutdown to ensure clean state

---

### Fee Estimation Methods

#### `estimatesmartfee`

Estimate the fee rate needed for a transaction to be confirmed within a target number of blocks.

**Parameters**:
- `conf_target` (number): Number of blocks for confirmation (1-1000)
- `estimate_mode` (string, optional): "ECONOMICAL" or "CONSERVATIVE" (default: "CONSERVATIVE")

**Returns**: `object` - Fee estimation

**Example**:
```bash
./intcoin-cli estimatesmartfee 6
```

```json
{
  "result": {
    "feerate": 0.00001000,
    "blocks": 6
  }
}
```

---

#### `estimaterawfee`

Estimate the fee rate for raw transactions with detailed statistics.

**Parameters**:
- `conf_target` (number): Number of blocks for confirmation
- `threshold` (number, optional): Success probability threshold (0-1, default: 0.95)

**Returns**: `object` - Detailed fee estimation with statistics

---

#### `estimatefee`

**DEPRECATED** - Use `estimatesmartfee` instead.

Estimate fee rate for transactions (legacy method).

**Parameters**:
- `nblocks` (number): Number of blocks

**Returns**: `number` - Fee rate in INTS/kB

---

### Lightning Network Methods

#### `lightning_openchannel`

Open a new Lightning Network payment channel with a remote node.

**Parameters**:
- `node_id` (string): Remote node public key (hex, 2592 bytes for Dilithium5)
- `capacity` (number): Channel capacity in INTS
- `push_amount` (number, optional): Amount to push to remote (default: 0)

**Returns**: `object` - Channel information

**Example**:
```bash
./intcoin-cli lightning_openchannel "03abc..." 10000000
```

```json
{
  "result": {
    "channel_id": "a1b2c3d4...",
    "capacity": 10000000,
    "state": "opening"
  }
}
```

---

#### `lightning_closechannel`

Close an existing Lightning Network channel.

**Parameters**:
- `channel_id` (string): Channel ID (hex)
- `force` (boolean, optional): Force close without cooperation (default: false)

**Returns**: `object` - Closing transaction information

**Example**:
```bash
./intcoin-cli lightning_closechannel "a1b2c3d4..." false
```

```json
{
  "result": {
    "txid": "e5f6g7h8...",
    "type": "mutual_close"
  }
}
```

---

#### `lightning_sendpayment`

Send a Lightning Network payment via invoice or directly to a node.

**Parameters**:
- `invoice_or_node_id` (string): BOLT #11 invoice or destination node public key
- `amount` (number, optional): Amount in INTS (required if using node_id)

**Returns**: `object` - Payment result

**Example**:
```bash
# Via invoice
./intcoin-cli lightning_sendpayment "lnint1..."

# Direct payment
./intcoin-cli lightning_sendpayment "03xyz..." 1000000
```

```json
{
  "result": {
    "payment_hash": "hash123...",
    "amount": 1000000,
    "fee": 1000,
    "status": "succeeded"
  }
}
```

---

#### `lightning_createinvoice`

Create a BOLT #11 Lightning invoice for receiving payments.

**Parameters**:
- `amount` (number): Amount in INTS
- `description` (string): Payment description
- `expiry` (number, optional): Expiry time in seconds (default: 3600)

**Returns**: `object` - Invoice information

**Example**:
```bash
./intcoin-cli lightning_createinvoice 500000 "Payment for services"
```

```json
{
  "result": {
    "bolt11": "lnint1...",
    "payment_hash": "hash456...",
    "amount": 500000,
    "description": "Payment for services",
    "expiry": 3600
  }
}
```

---

#### `lightning_listchannels`

List all Lightning Network channels.

**Parameters**: None

**Returns**: `array` - List of channels

**Example**:
```bash
./intcoin-cli lightning_listchannels
```

```json
{
  "result": [
    {
      "channel_id": "a1b2c3...",
      "remote_node": "03def...",
      "capacity": 10000000,
      "local_balance": 6000000,
      "remote_balance": 4000000,
      "state": 2,
      "active": true
    }
  ]
}
```

---

#### `lightning_getnodeinfo`

Get information about the local Lightning node.

**Parameters**: None

**Returns**: `object` - Node information and statistics

**Example**:
```bash
./intcoin-cli lightning_getnodeinfo
```

```json
{
  "result": {
    "node_id": "03abc...",
    "alias": "MyLightningNode",
    "running": true,
    "num_channels": 5,
    "num_active_channels": 4,
    "total_capacity": 50000000,
    "local_balance": 30000000,
    "remote_balance": 20000000,
    "num_pending_htlcs": 2,
    "num_payments_sent": 150,
    "num_payments_received": 200,
    "total_fees_earned": 50000,
    "total_fees_paid": 25000
  }
}
```

---

#### `lightning_getnetworkgraph`

Get the Lightning Network graph (nodes and channels).

**Parameters**: None

**Returns**: `object` - Network graph information

**Example**:
```bash
./intcoin-cli lightning_getnetworkgraph
```

```json
{
  "result": {
    "num_nodes": 0,
    "num_channels": 0,
    "nodes": [],
    "channels": []
  }
}
```

---

#### `lightning_getnetworkinfo`

Get comprehensive Lightning Network statistics including channel states and payment stats.

**Parameters**: None

**Returns**: `object` - Lightning Network information

**Example**:
```bash
./intcoin-cli lightning_getnetworkinfo
```

```json
{
  "result": {
    "node_pubkey": "03abc123...",
    "alias": "MyLightningNode",
    "channels": {
      "active": 5,
      "pending": 2,
      "closing": 1
    },
    "balances": {
      "local_msat": 50000000000,
      "remote_msat": 30000000000,
      "total_capacity_msat": 80000000000
    },
    "payments": {
      "sent_count": 150,
      "received_count": 200,
      "fees_earned_msat": 50000
    },
    "synced_to_chain": true,
    "synced_to_graph": true
  }
}
```

---

### Post-Quantum Cryptography Methods

#### `getpqcinfo`

Get post-quantum cryptography network statistics showing Dilithium5 and Kyber1024 adoption across the network.

**Parameters**: None

**Returns**: `object` - PQC network statistics

**Example**:
```bash
./intcoin-cli getpqcinfo
```

```json
{
  "result": {
    "protocol_version": 70002,
    "signature_algorithm": "Dilithium5",
    "key_encapsulation": "Kyber1024",
    "connections": {
      "total": 12,
      "v2_encrypted": 8,
      "v1_legacy": 4,
      "dilithium5_verified": 10
    },
    "security_level": "NIST Level 5",
    "quantum_resistant": true
  }
}
```

---

#### `getzmqnotifications`

List all active ZMQ notification endpoints and their configuration.

**Parameters**: None

**Returns**: `array` - List of ZMQ notification endpoints

**Example**:
```bash
./intcoin-cli getzmqnotifications
```

```json
{
  "result": [
    {"type": "hashblock", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "hashtx", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "rawblock", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "rawtx", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "lnchanopen", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "lnchanclose", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "lnpaysent", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "lnpayrecv", "address": "tcp://127.0.0.1:2213", "hwm": 1000},
    {"type": "lninvoice", "address": "tcp://127.0.0.1:2213", "hwm": 1000}
  ]
}
```

**ZMQ Topics**:

| Topic | Description |
|-------|-------------|
| `hashblock` | Block hash when new block is connected |
| `hashtx` | Transaction hash when added to mempool |
| `rawblock` | Raw block data when new block is connected |
| `rawtx` | Raw transaction data when added to mempool |
| `lnchanopen` | Lightning channel opened notification |
| `lnchanclose` | Lightning channel closed notification |
| `lnpaysent` | Lightning payment sent notification |
| `lnpayrecv` | Lightning payment received notification |
| `lninvoice` | Lightning invoice created notification |

**ZMQ Subscriber Example (Python)**:
```python
import zmq

ctx = zmq.Context()
sock = ctx.socket(zmq.SUB)
sock.connect('tcp://127.0.0.1:2213')

# Subscribe to topics
sock.setsockopt_string(zmq.SUBSCRIBE, 'hashblock')
sock.setsockopt_string(zmq.SUBSCRIBE, 'lnchanopen')

print('Listening for blocks and Lightning events...')
while True:
    msg = sock.recv_multipart()
    topic = msg[0].decode()
    body = msg[1].hex()[:32]
    seq = int.from_bytes(msg[2], 'little')
    print(f'{topic}: {body}... (seq={seq})')
```

---

### Enhanced Blockchain Methods

#### `getblockstats`

Get comprehensive statistics for a specific block.

**Parameters**:
- `hash_or_height` (string|number): Block hash or height

**Returns**: `object` - Block statistics

**Example**:
```bash
./intcoin-cli getblockstats 100
./intcoin-cli getblockstats "00000000009e2958..."
```

```json
{
  "result": {
    "blockhash": "00000000009e2958...",
    "time": 1609459200,
    "txs": 150,
    "total_out": 5000000000,
    "total_size": 250000,
    "avgtxsize": 1666,
    "feerate_percentiles": [10, 25, 50, 75, 100],
    "totalfee": 15000,
    "avgfee": 100,
    "avgfeerate": 60
  }
}
```

---

#### `getrawmempool` (Enhanced)

Get all transactions in the mempool with optional verbose output.

**Parameters**:
- `verbose` (boolean, optional): Return detailed transaction info (default: false)

**Returns**: `array|object` - Transaction IDs or detailed transaction information

**Example**:
```bash
# Simple (transaction IDs only)
./intcoin-cli getrawmempool

# Verbose (with details)
./intcoin-cli getrawmempool true
```

```json
{
  "result": {
    "txid1": {
      "size": 250,
      "fee": 1000,
      "time": 1609459200,
      "height": 12345
    }
  }
}
```

---

#### `gettxoutsetinfo`

Get statistics about the UTXO set.

**Parameters**: None

**Returns**: `object` - UTXO set statistics

**Example**:
```bash
./intcoin-cli gettxoutsetinfo
```

```json
{
  "result": {
    "height": 12345,
    "bestblock": "00000000009e2958...",
    "txouts": 1500000,
    "bogosize": 150000000,
    "hash_serialized_2": "abc123...",
    "total_amount": 21000000000000
  }
}
```

---

### Index and Debug Methods

#### `gettxospender`

Query which transaction spent an output.

**Parameters**:
- `txid` (string): Transaction ID of the output
- `vout` (number): Output index

**Returns**: `object|null` - Spending transaction info or null if unspent

**Example**:
```bash
./intcoin-cli gettxospender "abc123def456..." 0
```

```json
{
  "result": {
    "txid": "def789abc012...",
    "vin": 2,
    "height": 12500
  }
}
```

**Notes**:
- Requires `-txindex` to be enabled
- Returns null if the output is unspent or doesn't exist

---

#### `getmempoolfeeratediagram`

Visualize mempool fee distribution.

**Parameters**: None

**Returns**: `object` - Fee rate distribution data

**Example**:
```bash
./intcoin-cli getmempoolfeeratediagram
```

```json
{
  "result": {
    "diagram": [
      {"feerate": 1, "size": 100000},
      {"feerate": 2, "size": 85000},
      {"feerate": 5, "size": 50000},
      {"feerate": 10, "size": 20000},
      {"feerate": 20, "size": 5000}
    ],
    "total_size": 260000,
    "total_fee": 0.00500000
  }
}
```

**Notes**:
- Useful for fee estimation visualization
- Shows cumulative transaction sizes at different fee rate thresholds

---

#### `getrawaddrman`

Debug address manager state.

**Parameters**: None

**Returns**: `object` - Address manager internal state

**Example**:
```bash
./intcoin-cli getrawaddrman
```

```json
{
  "result": {
    "new_buckets": [...],
    "tried_buckets": [...],
    "num_new": 1500,
    "num_tried": 500,
    "key": "hidden"
  }
}
```

**Notes**:
- Debug-only method for address manager inspection
- May expose internal state; use with caution
- Key is hidden for security

---

#### `sendmsgtopeer`

Send P2P message to peer.

**Parameters**:
- `peer_id` (number): Peer ID from getpeerinfo
- `msg_type` (string): Message type (e.g., "ping", "addr", "inv")
- `msg_data` (string, optional): Hex-encoded message data

**Returns**: `object` - Result of message send attempt

**Example**:
```bash
./intcoin-cli sendmsgtopeer 5 "ping"
./intcoin-cli sendmsgtopeer 5 "inv" "01000000abc123..."
```

```json
{
  "result": {
    "sent": true
  }
}
```

**Notes**:
- Debug method for P2P protocol testing
- Only available in regtest mode by default
- Use with caution; may affect peer connections

---

#### `descriptorprocesspst`

Process PST with descriptors.

**Parameters**:
- `pst` (string): Base64-encoded PST
- `descriptors` (array): Array of output descriptors for signing

**Returns**: `object` - Processed PST result

**Example**:
```bash
./intcoin-cli descriptorprocesspst "cHNidP8BA..." '["dil5(xpub...)"]'
```

```json
{
  "result": {
    "pst": "cHNidP8BA...",
    "complete": true,
    "hex": "0200000001..."
  }
}
```

**Notes**:
- Alternative to `walletprocesspst` using explicit descriptors
- Useful for offline signing workflows
- Does not require a loaded wallet

---

#### `enumeratesigners`

List external hardware signers.

**Parameters**: None

**Returns**: `array` - List of detected hardware signing devices

**Example**:
```bash
./intcoin-cli enumeratesigners
```

```json
{
  "result": {
    "signers": [
      {
        "fingerprint": "ab12cd34",
        "name": "Ledger Nano S",
        "model": "Nano S",
        "path": "/dev/hidraw0"
      }
    ]
  }
}
```

**Notes**:
- Requires `-signer` option or HWI to be configured
- Detects USB-connected hardware wallets
- Returns empty array if no signers found

---

## Examples

### Python Example

```python
import requests
import json

class INTcoinRPC:
    def __init__(self, url='http://127.0.0.1:2211', user='', password=''):
        self.url = url
        self.auth = (user, password) if user else None

    def call(self, method, params=[]):
        payload = {
            'jsonrpc': '2.0',
            'id': 'python',
            'method': method,
            'params': params
        }
        response = requests.post(self.url, json=payload, auth=self.auth)
        return response.json()

# Usage
rpc = INTcoinRPC(user='myuser', password='mypass')

# Get block count
result = rpc.call('getblockcount')
print(f"Block height: {result['result']}")

# Get best block hash
result = rpc.call('getbestblockhash')
print(f"Best block: {result['result']}")

# Get block info
result = rpc.call('getblock', [result['result']])
print(f"Block info: {json.dumps(result['result'], indent=2)}")
```

### JavaScript/Node.js Example

```javascript
const axios = require('axios');

class INTcoinRPC {
    constructor(url = 'http://127.0.0.1:2211', user = '', password = '') {
        this.url = url;
        this.auth = user ? {
            username: user,
            password: password
        } : null;
    }

    async call(method, params = []) {
        const response = await axios.post(this.url, {
            jsonrpc: '2.0',
            id: 'nodejs',
            method: method,
            params: params
        }, {
            auth: this.auth
        });
        return response.data;
    }
}

// Usage
(async () => {
    const rpc = new INTcoinRPC('http://127.0.0.1:2211', 'myuser', 'mypass');

    // Get block count
    const count = await rpc.call('getblockcount');
    console.log(`Block height: ${count.result}`);

    // Get peer info
    const peers = await rpc.call('getpeerinfo');
    console.log(`Connected peers: ${peers.result.length}`);
})();
```

### cURL Example

```bash
# Get block count
curl --user myuser:mypass --data-binary '{"jsonrpc":"2.0","id":"curl","method":"getblockcount","params":[]}' -H 'content-type: application/json;' http://127.0.0.1:2211/

# Get best block hash
curl --user myuser:mypass --data-binary '{"jsonrpc":"2.0","id":"curl","method":"getbestblockhash","params":[]}' -H 'content-type: application/json;' http://127.0.0.1:2211/

# Get block
curl --user myuser:mypass --data-binary '{"jsonrpc":"2.0","id":"curl","method":"getblock","params":["blockhash"]}' -H 'content-type: application/json;' http://127.0.0.1:2211/
```

---

## Enhanced Mempool Methods


### getmempoolinfo

Get detailed mempool statistics including priority breakdown.

**Syntax**:
```bash
intcoin-cli getmempoolinfo
```

**Response**:
```json
{
  "size": 1523,
  "bytes": 456789,
  "usage": 1234567,
  "maxmempool": 314572800,
  "mempoolminfee": 0.00001000,
  "minrelaytxfee": 0.00001000,
  "priority_stats": {
    "LOW": {"count": 100, "bytes": 25000},
    "NORMAL": {"count": 1200, "bytes": 400000},
    "HIGH": {"count": 200, "bytes": 30000},
    "HTLC": {"count": 15, "bytes": 1500},
    "BRIDGE": {"count": 7, "bytes": 289},
    "CRITICAL": {"count": 1, "bytes": 250}
  },
  "total_fees": "15.5"
}
```

### getmempoolentry

Get mempool entry for a specific transaction.

**Syntax**:
```bash
intcoin-cli getmempoolentry <txid>
```

**Parameters**:
- `txid` (string, required): Transaction ID

**Response**:
```json
{
  "fees": {
    "base": 0.00050000,
    "modified": 0.00050000,
    "ancestor": 0.00050000,
    "descendant": 0.00050000
  },
  "size": 250,
  "fee": 0.00050000,
  "modifiedfee": 0.00050000,
  "time": 1704153600,
  "height": 150000,
  "priority": "NORMAL",
  "depends": [],
  "spentby": [],
  "bip125-replaceable": false
}
```

### savemempool

Manually save mempool to disk.

**Syntax**:
```bash
intcoin-cli savemempool
```

**Response**:
```json
{
  "result": "Mempool saved to disk",
  "file": "/home/user/.intcoin/mempool.dat",
  "transactions": 1523
}
```

### setmempoolpriority

Set priority for a transaction (requires authorization).

**Syntax**:
```bash
intcoin-cli setmempoolpriority <txid> <priority>
```

**Parameters**:
- `txid` (string, required): Transaction ID
- `priority` (string, required): LOW, NORMAL, HIGH, HTLC, BRIDGE, CRITICAL

**Response**:
```json
{
  "result": "Priority updated",
  "txid": "abc123...",
  "old_priority": "NORMAL",
  "new_priority": "HIGH"
}
```

---

## Metrics and Monitoring Methods


### getmetricsinfo

Get Prometheus metrics endpoint information.

**Syntax**:
```bash
intcoin-cli getmetricsinfo
```

**Response**:
```json
{
  "enabled": true,
  "bind_address": "127.0.0.1",
  "port": 9090,
  "threads": 2,
  "endpoint": "http://127.0.0.1:9090/metrics",
  "uptime": 3600,
  "requests_total": 245
}
```

### getprometheusmetrics

Get Prometheus metrics in text exposition format.

**Syntax**:
```bash
intcoin-cli getprometheusmetrics
```

**Response**: Prometheus text format (truncated example)
```
# HELP intcoin_blocks_processed_total Total number of blocks processed
# TYPE intcoin_blocks_processed_total counter
intcoin_blocks_processed_total 150234.00

# HELP intcoin_blockchain_height Current blockchain height
# TYPE intcoin_blockchain_height gauge
intcoin_blockchain_height 150234.00

# HELP intcoin_mempool_size Current mempool transaction count
# TYPE intcoin_mempool_size gauge
intcoin_mempool_size 1523.00
...
```

---

## Atomic Swap Methods


### initiate_atomic_swap

Initiate an atomic swap (creates HTLC on chain A).

**Syntax**:
```bash
intcoin-cli initiate_atomic_swap <amount> <recipient_address> <refund_address> <secret_hash> <locktime>
```

**Parameters**:
- `amount` (numeric, required): Amount to swap
- `recipient_address` (string, required): Counterparty's address
- `refund_address` (string, required): Your refund address
- `secret_hash` (string, required): SHA256 hash of secret
- `locktime` (numeric, required): Refund locktime (Unix timestamp)

**Response**:
```json
{
  "txid": "abc123...",
  "htlc_address": "int1qhtlc...",
  "secret_hash": "def456...",
  "locktime": 1704240000,
  "amount": 10.5,
  "status": "initiated"
}
```

### participate_atomic_swap

Participate in atomic swap (creates HTLC on chain B).

**Syntax**:
```bash
intcoin-cli participate_atomic_swap <amount> <recipient_address> <refund_address> <secret_hash> <locktime>
```

**Response**: Same format as `initiate_atomic_swap`

### redeem_atomic_swap

Redeem atomic swap by revealing secret.

**Syntax**:
```bash
intcoin-cli redeem_atomic_swap <htlc_address> <secret>
```

**Parameters**:
- `htlc_address` (string, required): HTLC contract address
- `secret` (string, required): Preimage of secret_hash

**Response**:
```json
{
  "txid": "ghi789...",
  "secret": "jkl012...",
  "amount": 10.5,
  "status": "redeemed"
}
```

### refund_atomic_swap

Refund atomic swap after locktime expires.

**Syntax**:
```bash
intcoin-cli refund_atomic_swap <htlc_address>
```

**Response**:
```json
{
  "txid": "mno345...",
  "amount": 10.5,
  "status": "refunded"
}
```

### get_atomic_swap_status

Get status of an atomic swap.

**Syntax**:
```bash
intcoin-cli get_atomic_swap_status <htlc_address>
```

**Response**:
```json
{
  "htlc_address": "int1qhtlc...",
  "status": "initiated",
  "amount": 10.5,
  "locktime": 1704240000,
  "secret_hash": "def456...",
  "confirmations": 3
}
```

---

## Cross-Chain Bridge Methods


### bridge_deposit

Deposit INT tokens to cross-chain bridge.

**Syntax**:
```bash
intcoin-cli bridge_deposit <amount> <destination_chain> <destination_address>
```

**Parameters**:
- `amount` (numeric, required): Amount to bridge
- `destination_chain` (string, required): ethereum, bitcoin, bsc
- `destination_address` (string, required): Address on destination chain

**Response**:
```json
{
  "deposit_txid": "pqr678...",
  "bridge_id": "BRG-123456",
  "amount": 100.0,
  "destination_chain": "ethereum",
  "destination_address": "0xabc...",
  "estimated_time": "10-30 minutes",
  "status": "pending"
}
```

### bridge_withdraw

Withdraw tokens from bridge back to INT.

**Syntax**:
```bash
intcoin-cli bridge_withdraw <bridge_id> <int_address>
```

**Parameters**:
- `bridge_id` (string, required): Bridge transaction ID
- `int_address` (string, required): INT address to receive tokens

**Response**:
```json
{
  "withdrawal_txid": "stu901...",
  "bridge_id": "BRG-123456",
  "amount": 100.0,
  "int_address": "int1q...",
  "status": "processing"
}
```

### bridge_status

Get status of bridge transaction.

**Syntax**:
```bash
intcoin-cli bridge_status <bridge_id>
```

**Response**:
```json
{
  "bridge_id": "BRG-123456",
  "type": "deposit",
  "source_chain": "intcoin",
  "destination_chain": "ethereum",
  "amount": 100.0,
  "status": "completed",
  "confirmations": {
    "source": 50,
    "destination": 12
  },
  "txids": {
    "source": "pqr678...",
    "destination": "0xdef..."
  }
}
```

### list_bridges

List all bridge transactions for current wallet.

**Syntax**:
```bash
intcoin-cli list_bridges [count] [skip]
```

**Response**:
```json
[
  {
    "bridge_id": "BRG-123456",
    "type": "deposit",
    "amount": 100.0,
    "destination_chain": "ethereum",
    "status": "completed",
    "timestamp": 1704153600
  },
  ...
]
```

---

## SPV and Bloom Filter Methods


### loadbloomfilter

Load Bloom filter for SPV client.

**Syntax**:
```bash
intcoin-cli loadbloomfilter <filter_data> <num_hash_funcs> <tweak> <flags>
```

**Parameters**:
- `filter_data` (string, required): Hex-encoded filter data
- `num_hash_funcs` (numeric, required): Number of hash functions
- `tweak` (numeric, required): Randomization parameter
- `flags` (numeric, required): Update flags (0=NONE, 1=ALL, 2=P2PUBKEY_ONLY)

**Response**:
```json
{
  "result": "Bloom filter loaded",
  "size": 180,
  "hash_funcs": 10,
  "false_positive_rate": 0.001
}
```

### addtobloomfilter

Add element to existing Bloom filter.

**Syntax**:
```bash
intcoin-cli addtobloomfilter <element>
```

**Parameters**:
- `element` (string, required): Hex-encoded element to add

**Response**:
```json
{
  "result": "Element added to Bloom filter"
}
```

### clearbloomfilter

Clear loaded Bloom filter.

**Syntax**:
```bash
intcoin-cli clearbloomfilter
```

**Response**:
```json
{
  "result": "Bloom filter cleared"
}
```

### getheaders

Get block headers for SPV synchronization.

**Syntax**:
```bash
intcoin-cli getheaders <start_height> [count]
```

**Parameters**:
- `start_height` (numeric, required): Starting block height
- `count` (numeric, optional, default=2000): Number of headers

**Response**:
```json
{
  "headers": [
    {
      "height": 150000,
      "hash": "abc123...",
      "version": 1,
      "prev_hash": "def456...",
      "merkle_root": "ghi789...",
      "timestamp": 1704153600,
      "bits": "1f0ff0f0",
      "nonce": 12345678
    },
    ...
  ],
  "count": 2000
}
```

### getmerkleproof

Get merkle proof for a transaction.

**Syntax**:
```bash
intcoin-cli getmerkleproof <txid>
```

**Parameters**:
- `txid` (string, required): Transaction ID

**Response**:
```json
{
  "txid": "jkl012...",
  "block_hash": "mno345...",
  "merkle_root": "pqr678...",
  "proof": ["stu901...", "vwx234...", "yza567..."],
  "position": 42,
  "total_transactions": 1000
}
```


## Hardware Wallet RPC Methods

These methods provide integration with Ledger hardware wallets for secure key storage and transaction signing.

### Device Management

#### hw_enumerate

List connected hardware wallets.

**Syntax**:
```bash
intcoin-cli hw_enumerate
```

**Response**:
```json
[
  {
    "path": "/dev/hidraw0",
    "vendor": "ledger",
    "model": "nano_x",
    "serial": "ABC123",
    "connected": false
  }
]
```

#### hw_connect

Connect to a hardware wallet by device path.

**Syntax**:
```bash
intcoin-cli hw_connect "device_path"
```

**Parameters**:
- `device_path` (string): Device path from hw_enumerate

**Response**:
```json
{
  "success": true,
  "device": {
    "path": "/dev/hidraw0",
    "vendor": "ledger",
    "model": "nano_x"
  },
  "message": "Connected to hardware wallet"
}
```

#### hw_disconnect

Disconnect from current hardware wallet.

**Syntax**:
```bash
intcoin-cli hw_disconnect
```

**Response**:
```json
{
  "success": true,
  "message": "Disconnected from hardware wallet"
}
```

#### hw_status

Get current hardware wallet connection status.

**Syntax**:
```bash
intcoin-cli hw_status
```

**Response**:
```json
{
  "connected": true,
  "state": "connected",
  "device": {
    "vendor": "ledger",
    "model": "nano_x"
  }
}
```

#### hw_getversion

Get hardware wallet app and firmware version.

**Syntax**:
```bash
intcoin-cli hw_getversion
```

**Response**:
```json
{
  "app_name": "INTcoin",
  "app_version": "1.0.0",
  "firmware_version": "2.1.0"
}
```

### Address Operations

#### hw_getaddress

Get address from hardware wallet.

**Syntax**:
```bash
intcoin-cli hw_getaddress [account] [index] [display]
```

**Parameters**:
- `account` (number, optional): Account index, default 0
- `index` (number, optional): Address index, default 0
- `display` (boolean, optional): Display on device for verification, default false

**Response**:
```json
{
  "address": "int1qpzry...",
  "public_key": "0x...",
  "path": "m/44'/2210'/0'/0/0",
  "account": 0,
  "index": 0
}
```

#### hw_getaddresses

Get multiple addresses from hardware wallet.

**Syntax**:
```bash
intcoin-cli hw_getaddresses account start_index count
```

**Parameters**:
- `account` (number): Account index
- `start_index` (number): Starting address index
- `count` (number): Number of addresses (max 100)

**Response**:
```json
{
  "account": 0,
  "addresses": [
    {
      "address": "int1qpzry...",
      "path": "m/44'/2210'/0'/0/0",
      "index": 0
    }
  ],
  "count": 10
}
```

#### hw_displayaddress

Display address on hardware wallet for verification.

**Syntax**:
```bash
intcoin-cli hw_displayaddress [account] [index]
```

**Parameters**:
- `account` (number, optional): Account index, default 0
- `index` (number, optional): Address index, default 0

**Response**:
```json
{
  "success": true,
  "address": "int1qpzry...",
  "path": "m/44'/2210'/0'/0/0",
  "message": "Please verify the address on your device"
}
```

#### hw_getxpub

Get extended public key (xpub) for account.

**Syntax**:
```bash
intcoin-cli hw_getxpub [account]
```

**Parameters**:
- `account` (number, optional): Account index, default 0

**Response**:
```json
{
  "xpub": "xpub...",
  "account": 0,
  "path": "m/44'/2210'/0'"
}
```

### Signing Operations

#### hw_signtransaction

Sign a transaction with hardware wallet. Requires user confirmation on device.

**Syntax**:
```bash
intcoin-cli hw_signtransaction "hex_tx" '["path1", "path2"]'
```

**Parameters**:
- `hex_tx` (string): Raw transaction hex
- `paths` (array): Array of BIP44 paths for signing

**Response**:
```json
{
  "signed_tx": "0100...",
  "complete": true
}
```

#### hw_signmessage

Sign a message with hardware wallet. Requires user confirmation on device.

**Syntax**:
```bash
intcoin-cli hw_signmessage "message" [account] [index]
```

**Parameters**:
- `message` (string): Message to sign
- `account` (number, optional): Account index, default 0
- `index` (number, optional): Address index, default 0

**Response**:
```json
{
  "signature": "0x...",
  "address": "int1qpzry...",
  "message": "Hello INTcoin",
  "path": "m/44'/2210'/0'/0/0"
}
```

### Wallet Integration

#### hw_importwatchonly

Import hardware wallet addresses as watch-only.

**Syntax**:
```bash
intcoin-cli hw_importwatchonly [account] [count]
```

**Parameters**:
- `account` (number, optional): Account index, default 0
- `count` (number, optional): Number of addresses to import, default 20

**Response**:
```json
{
  "success": true,
  "account": 0,
  "imported_count": 20,
  "addresses": [
    {
      "address": "int1qpzry...",
      "path": "m/44'/2210'/0'/0/0",
      "label": "hw_0_0"
    }
  ]
}
```

#### hw_sendtoaddress

Send INT using hardware wallet for signing.

**Syntax**:
```bash
intcoin-cli hw_sendtoaddress "address" amount [account]
```

**Parameters**:
- `address` (string): Destination address
- `amount` (number): Amount in INT
- `account` (number, optional): Source account, default 0

**Response**:
```json
{
  "txid": "abc123...",
  "amount": 100.0,
  "destination": "int1qpzry...",
  "signed": true
}
```

#### hw_getbalance

Get balance of hardware wallet accounts.

**Syntax**:
```bash
intcoin-cli hw_getbalance [account]
```

**Parameters**:
- `account` (number, optional): Account index, or all accounts if omitted

**Response**:
```json
{
  "balance": 1000.123456,
  "unconfirmed": 50.0,
  "total": 1050.123456
}
```

---

## Privacy/Tor RPC Methods


### Tor Methods

#### tor_status

Get Tor connection status.

**Syntax**:
```bash
intcoin-cli tor_status
```

**Response**:
```json
{
  "available": true,
  "connected": true,
  "version": "Tor 0.4.8+ (detected)",
  "circuits_built": 3,
  "circuits_active": 2,
  "streams_active": 1,
  "bandwidth_read_kbps": 125.5,
  "bandwidth_write_kbps": 45.2
}
```

#### tor_newcircuit

Request a new Tor circuit (sends NEWNYM signal).

**Syntax**:
```bash
intcoin-cli tor_newcircuit
```

#### tor_circuits

List active Tor circuits with relay paths.

**Syntax**:
```bash
intcoin-cli tor_circuits
```

**Response**:
```json
{
  "circuits": [
    {
      "circuit_id": "1",
      "status": "BUILT",
      "relay_path": ["Guard1", "Middle1", "Exit1"],
      "streams_attached": 2
    }
  ],
  "count": 1
}
```

#### tor_createhiddenservice

Create an ephemeral Tor hidden service.

**Syntax**:
```bash
intcoin-cli tor_createhiddenservice [port]
```

**Response**:
```json
{
  "success": true,
  "onion_address": "abcdef...xyz.onion",
  "port": 8765
}
```

#### tor_hiddenservices

List active hidden services.

**Syntax**:
```bash
intcoin-cli tor_hiddenservices
```

### I2P Methods

#### i2p_status

Get I2P connection status.

**Syntax**:
```bash
intcoin-cli i2p_status
```

#### i2p_tunnels

Get I2P tunnel statistics.

**Syntax**:
```bash
intcoin-cli i2p_tunnels
```

### Privacy Network Methods

#### privacy_status

Get combined privacy network status.

**Syntax**:
```bash
intcoin-cli privacy_status
```

**Response**:
```json
{
  "tor_available": true,
  "i2p_available": false,
  "privacy_available": true,
  "total_privacy_peers": 5,
  "total_clearnet_peers": 12,
  "active_networks": ["tor"],
  "announced_addresses": ["abc...xyz.onion:8765"]
}
```

#### privacy_addpeer / privacy_removepeer

Add or remove privacy network peers.

**Syntax**:
```bash
intcoin-cli privacy_addpeer "address:port"
intcoin-cli privacy_removepeer "address:port"
```

#### privacy_listpeers

List privacy network peers.

**Syntax**:
```bash
intcoin-cli privacy_listpeers [type]
```

**Arguments**:
- `type` (optional): Filter by "tor", "i2p", or "clearnet"

### Onion Address Utilities

#### encodeonionv3

Encode Ed25519 public key to onion v3 address.

**Syntax**:
```bash
intcoin-cli encodeonionv3 <pubkey_hex>
```

#### decodeonionv3

Decode onion v3 address to Ed25519 public key.

**Syntax**:
```bash
intcoin-cli decodeonionv3 <onion_address>
```

#### validateonion

Validate onion address format.

**Syntax**:
```bash
intcoin-cli validateonion <onion_address>
```

**Response**:
```json
{
  "address": "abc...xyz.onion",
  "is_onion_address": true,
  "is_valid_v3": true,
  "checksum_valid": true
}
```

---

## Stealth Address Methods

Methods for generating and managing stealth addresses (one-time payment addresses).

### stealth_newaddress

Generate a new stealth address (meta-address).

**Syntax**:
```bash
intcoin-cli stealth_newaddress [testnet]
```

**Parameters**:
- `testnet` (optional, bool): Use testnet prefix (default: false)

**Response**:
```json
{
  "stealth_address": "intst1...",
  "fingerprint": 1234567890123456,
  "success": true
}
```

### stealth_scan

Get stealth address scanning statistics.

**Syntax**:
```bash
intcoin-cli stealth_scan
```

**Response**:
```json
{
  "transactions_scanned": 1500,
  "outputs_scanned": 4200,
  "payments_found": 12,
  "view_tag_matches": 45,
  "scan_duration_ms": 523
}
```

### stealth_generateonetimeaddress

Generate a one-time address from a stealth meta-address (for sending payments).

**Syntax**:
```bash
intcoin-cli stealth_generateonetimeaddress <stealth_address>
```

**Parameters**:
- `stealth_address` (required): Stealth meta-address (`intst1...`)

**Response**:
```json
{
  "one_time_address": "int1...",
  "ephemeral_data": "0x...",
  "output_index": 0,
  "success": true
}
```

### stealth_scanparallel

Scan transactions for stealth payments using parallel processing (v1.5.0).

**Syntax**:
```bash
intcoin-cli stealth_scanparallel [start_height] [end_height] [threads]
```

**Parameters**:
- `start_height` (optional): Starting block height (default: last scanned)
- `end_height` (optional): Ending block height (default: current tip)
- `threads` (optional): Number of worker threads (default: 0 = auto-detect)

**Response**:
```json
{
  "success": true,
  "blocks_scanned": 1000,
  "transactions_scanned": 15000,
  "outputs_scanned": 42000,
  "view_tag_matches": 164,
  "payments_found": 3,
  "threads_used": 8,
  "scan_duration_ms": 2340,
  "payments": [
    {
      "txid": "abc123...",
      "output_index": 0,
      "amount": 100000000,
      "address": "int1..."
    }
  ]
}
```

### stealth_listpayments

List all received stealth payments.

**Syntax**:
```bash
intcoin-cli stealth_listpayments [count] [skip]
```

**Parameters**:
- `count` (optional): Maximum payments to return (default: 10)
- `skip` (optional): Number of payments to skip (default: 0)

**Response**:
```json
{
  "payments": [
    {
      "txid": "abc123...",
      "output_index": 0,
      "amount": 100000000,
      "address": "int1...",
      "confirmations": 6,
      "block_height": 150000,
      "spent": false
    }
  ],
  "total": 12
}
```

---

## CoinJoin Methods

Methods for CoinJoin mixing (multi-party transaction mixing).

### coinjoin_create

Create a new CoinJoin mixing session.

**Syntax**:
```bash
intcoin-cli coinjoin_create [denomination]
```

**Parameters**:
- `denomination` (optional): Amount in base units. Valid: 1000000000 (10 INT), 100000000 (1 INT), 10000000 (0.1 INT), 1000000 (0.01 INT)

**Response**:
```json
{
  "session_id": "cj_a1b2c3d4...",
  "denomination": "1.00 INT",
  "state": "waiting",
  "success": true
}
```

### coinjoin_status

Get CoinJoin status or session details.

**Syntax**:
```bash
intcoin-cli coinjoin_status [session_id]
```

**Parameters**:
- `session_id` (optional): Specific session to query

**Response (overall)**:
```json
{
  "enabled": true,
  "initialized": true,
  "active_sessions": 2,
  "queued_amount": 500000000,
  "queued_inputs": 5,
  "total_mixed": 10000000000,
  "sessions": [...],
  "statistics": {
    "sessions_created": 15,
    "sessions_completed": 12,
    "sessions_failed": 1,
    "mixing_rounds": 45
  }
}
```

**Response (specific session)**:
```json
{
  "session_id": "cj_a1b2c3d4...",
  "denomination": "1.00 INT",
  "state": "signing",
  "participants": 5,
  "inputs": 5,
  "outputs": 5,
  "signatures": 3
}
```

### coinjoin_queue

Queue an amount for CoinJoin mixing.

**Syntax**:
```bash
intcoin-cli coinjoin_queue <amount>
```

**Parameters**:
- `amount` (required): Amount to mix in base units

**Response**:
```json
{
  "success": true,
  "queued_amount": 100000000,
  "denomination": "1.00 INT"
}
```

### coinjoin_addcommitment

Add a blinded output commitment to a session (v1.5.0 - privacy enhancement).

**Syntax**:
```bash
intcoin-cli coinjoin_addcommitment <session_id> <commitment_hex>
```

**Parameters**:
- `session_id` (required): Session ID
- `commitment_hex` (required): SHA3-256 commitment hash (64 hex chars)

**Response**:
```json
{
  "success": true,
  "session_id": "cj_a1b2c3d4...",
  "state": "commitments_collected"
}
```

**Note**: Commitment is calculated as `SHA3-256(blinding_factor || address || amount)`. Use `coinjoin_generatecommitment` to create commitments.

### coinjoin_generatecommitment

Generate a blinded output commitment (v1.5.0).

**Syntax**:
```bash
intcoin-cli coinjoin_generatecommitment <address> <amount>
```

**Parameters**:
- `address` (required): Destination address
- `amount` (required): Amount in base units

**Response**:
```json
{
  "commitment": "a1b2c3d4...",
  "blinding_factor": "e5f6a7b8...",
  "address": "int1...",
  "amount": 100000000
}
```

**Important**: Save the `blinding_factor` - it's required to reveal the output later.

### coinjoin_revealoutput

Reveal a committed output after all commitments are collected (v1.5.0).

**Syntax**:
```bash
intcoin-cli coinjoin_revealoutput <session_id> <commitment_hex> <address> <amount> <blinding_factor>
```

**Parameters**:
- `session_id` (required): Session ID
- `commitment_hex` (required): Original commitment hash
- `address` (required): Destination address
- `amount` (required): Amount in base units
- `blinding_factor` (required): 32-byte blinding factor (64 hex chars)

**Response**:
```json
{
  "success": true,
  "verified": true,
  "session_id": "cj_a1b2c3d4...",
  "state": "outputs_revealed"
}
```

---

## Payjoin Methods

Methods for Payjoin interactive payment protocol (v1.5.0).

### payjoin_send

Send a Payjoin payment.

**Syntax**:
```bash
intcoin-cli payjoin_send <address> <amount> <payjoin_url>
```

**Parameters**:
- `address` (required): Receiver's address
- `amount` (required): Amount to send in base units
- `payjoin_url` (required): Receiver's Payjoin endpoint URL

**Response**:
```json
{
  "success": true,
  "txid": "abc123...",
  "payjoin": true,
  "inputs_added_by_receiver": 2,
  "fee": 1500
}
```

### payjoin_createurl

Generate a Payjoin-capable payment URL.

**Syntax**:
```bash
intcoin-cli payjoin_createurl <address> <amount>
```

**Parameters**:
- `address` (required): Your receiving address
- `amount` (required): Expected amount in base units

**Response**:
```json
{
  "uri": "intcoin:int1...?amount=1.0&pj=https://localhost:8079/.well-known/payjoin",
  "address": "int1...",
  "amount": 100000000,
  "payjoin_endpoint": "https://localhost:8079/.well-known/payjoin"
}
```

### payjoin_start

Start the Payjoin receiver endpoint.

**Syntax**:
```bash
intcoin-cli payjoin_start
```

**Response**:
```json
{
  "success": true,
  "endpoint": "http://127.0.0.1:8079/.well-known/payjoin",
  "status": "running"
}
```

### payjoin_stop

Stop the Payjoin receiver endpoint.

**Syntax**:
```bash
intcoin-cli payjoin_stop
```

**Response**:
```json
{
  "success": true,
  "status": "stopped"
}
```

### payjoin_stats

Get Payjoin statistics.

**Syntax**:
```bash
intcoin-cli payjoin_stats
```

**Response**:
```json
{
  "receiver": {
    "enabled": true,
    "running": true,
    "requests_received": 15,
    "payjoins_completed": 12,
    "payjoins_failed": 3,
    "total_received": 500000000,
    "avg_response_time_ms": 45
  },
  "sender": {
    "payjoins_sent": 8,
    "payjoins_failed": 1
  }
}
```

---

## Dandelion++ Methods

Methods for Dandelion++ transaction propagation status.

### dandelion_status

Get Dandelion++ routing status.

**Syntax**:
```bash
intcoin-cli dandelion_status
```

**Response**:
```json
{
  "enabled": true,
  "initialized": true,
  "pending_stem_txs": 3,
  "available_peers": 12,
  "stem_relay_count": 2,
  "current_epoch": 145,
  "time_to_next_epoch_secs": 342,
  "stem_relays": ["peer1", "peer2"],
  "statistics": {
    "transactions_handled": 1523,
    "local_transactions": 45,
    "stem_relays": 892,
    "fluff_broadcasts": 631,
    "stem_timeouts": 12,
    "probability_fluffs": 156,
    "epoch_transitions": 145,
    "avg_stem_hops": 2.3
  }
}
```

### dandelion_gettxinfo

Get Dandelion++ routing info for a specific transaction.

**Syntax**:
```bash
intcoin-cli dandelion_gettxinfo <tx_hash>
```

**Parameters**:
- `tx_hash` (required): Transaction hash (32 bytes hex)

**Response**:
```json
{
  "tx_hash": "0x...",
  "state": "stem",
  "stem_hops": 2,
  "is_local": false,
  "fluffed": false,
  "source_peer": "peer_id",
  "stem_relay_peer": "peer_id"
}
```

---

## Fork Prevention and Ban Enforcement Methods

*New in v1.6.3*

These methods provide visibility into peer ban scores and fork detection, enabling automatic protection against malicious peers attempting deep reorganizations or fork attacks.

### getpeerbanscores

Get ban scores for all connected peers.

**Syntax**:
```bash
intcoin-cli getpeerbanscores
```

**Response**:
```json
[
  {
    "id": 1,
    "address": "51.155.97.192:2210",
    "ban_score": 25,
    "threshold": 100,
    "percent_to_ban": 25.0
  },
  {
    "id": 2,
    "address": "87.106.23.239:2210",
    "ban_score": 0,
    "threshold": 100,
    "percent_to_ban": 0.0
  }
]
```

### getforkinfo

Get information about detected chain forks from peers.

**Syntax**:
```bash
intcoin-cli getforkinfo
```

**Response**:
```json
{
  "detected_forks": [
    {
      "peer_id": 3,
      "peer_address": "74.208.112.43:2210",
      "fork_height": 12340,
      "fork_hash": "000000abc...",
      "our_hash_at_height": "000000def...",
      "depth": 5,
      "first_seen": 1705689600
    }
  ],
  "count": 1
}
```

### setbanthreshold

Set the automatic ban threshold (peers exceeding this score are banned).

**Syntax**:
```bash
intcoin-cli setbanthreshold <threshold>
```

**Parameters**:
- `threshold` (required): Ban score threshold (default: 100)

**Response**:
```json
{
  "success": true,
  "old_threshold": 100,
  "new_threshold": 50
}
```

### getbanthreshold

Get the current automatic ban threshold.

**Syntax**:
```bash
intcoin-cli getbanthreshold
```

**Response**:
```json
{
  "threshold": 100,
  "description": "Peers exceeding this ban score are automatically banned"
}
```

### Ban Score Reference

| Violation | Points | Auto-ban? |
|-----------|--------|-----------|
| Invalid PoW | 100 | YES (immediate) |
| Invalid merkle root | 100 | YES (immediate) |
| Deep reorg attempt (>6 blocks) | 100 | YES (immediate) |
| Fork attempt (competing chain) | 100 | YES (immediate) |
| Transaction validation failure | 50 | After 2 violations |
| Block validation failure | 20 | After 5 violations |
| Protocol violations | 10 | After 10 violations |

---

## Resync and Maintenance Methods

*New in v1.6.3*

Methods for blockchain maintenance, resynchronization, and reindexing.

### getresyncstatus

Get the current synchronization and reindex status.

**Syntax**:
```bash
intcoin-cli getresyncstatus
```

**Response**:
```json
{
  "is_syncing": false,
  "sync_progress": 1.0,
  "current_height": 12345,
  "reindexing": false,
  "reindex_progress": 0.0
}
```

### reindex

Trigger a blockchain reindex (must be done at startup).

**Syntax**:
```bash
intcoin-cli reindex
```

**Response**:
```json
{
  "error": "Reindex must be initiated at daemon startup using -reindex flag"
}
```

**Note**: Use the `-reindex` CLI flag when starting the daemon:
```bash
intcoind -reindex
```

### CLI Maintenance Flags

These flags are used when starting the daemon:

| Flag | Description |
|------|-------------|
| `-resync` | Clear all blockchain data and resync from network (DESTRUCTIVE) |
| `-reindex` | Revalidate all blocks from existing data |

**Examples**:
```bash
# Full resync (clears all data)
intcoind -resync

# Reindex existing data
intcoind -reindex

# Testnet resync
intcoind -testnet -resync
```

**Warning**: The `-resync` flag permanently deletes all blockchain data. Ensure you have backups before using this option.

---

## Address Indexing Methods

*New in v1.7.0*

Methods for efficient address queries using the unified indexing infrastructure. These methods provide O(1) lookups for address data.

### getaddressbalance

Get the cached balance for an address (O(1) lookup).

**Syntax**:
```bash
intcoin-cli getaddressbalance "address"
```

**Arguments**:
- `address` (string, required) - The INTcoin address

**Response**:
```json
{
  "address": "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh",
  "balance": 1000000000,
  "balance_int": 1000.0
}
```

### getaddressutxos

Get all unspent transaction outputs for an address.

**Syntax**:
```bash
intcoin-cli getaddressutxos "address"
```

**Arguments**:
- `address` (string, required) - The INTcoin address

**Response**:
```json
{
  "address": "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh",
  "utxo_count": 5,
  "utxos": [
    {
      "txid": "abc123...",
      "vout": 0,
      "value": 500000000,
      "script_pubkey": "76a914..."
    }
  ]
}
```

### getaddresshistory

Get unified transaction history (both sends and receives) for an address.

**Syntax**:
```bash
intcoin-cli getaddresshistory "address" from_height to_height limit offset
```

**Arguments**:
- `address` (string, required) - The INTcoin address
- `from_height` (number, optional) - Starting block height (default: 0)
- `to_height` (number, optional) - Ending block height (default: current)
- `limit` (number, optional) - Maximum results (default: 100)
- `offset` (number, optional) - Skip first N results (default: 0)

**Response**:
```json
{
  "address": "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh",
  "count": 3,
  "history": [
    {
      "txid": "abc123...",
      "block_height": 12345,
      "timestamp": 1705779600,
      "type": "receive",
      "delta": 1000000000,
      "balance_after": 1500000000
    },
    {
      "txid": "def456...",
      "block_height": 12400,
      "timestamp": 1705780200,
      "type": "send",
      "delta": -500000000,
      "balance_after": 1000000000
    }
  ]
}
```

### getaddressmempool

Get pending (unconfirmed) transactions for an address.

**Syntax**:
```bash
intcoin-cli getaddressmempool "address"
```

**Arguments**:
- `address` (string, required) - The INTcoin address

**Response**:
```json
{
  "address": "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh",
  "pending_delta": -100000000,
  "pending_txs": ["txid1...", "txid2..."]
}
```

### getrichlist

Get the top addresses by balance (rich list).

**Syntax**:
```bash
intcoin-cli getrichlist limit offset
```

**Arguments**:
- `limit` (number, optional) - Number of addresses (default: 100)
- `offset` (number, optional) - Skip first N addresses (default: 0)

**Response**:
```json
{
  "count": 100,
  "richlist": [
    {
      "rank": 1,
      "address": "int1abc...",
      "balance": 50000000000000,
      "percentage": 0.0226
    },
    {
      "rank": 2,
      "address": "int1def...",
      "balance": 45000000000000,
      "percentage": 0.0203
    }
  ]
}
```

### getaddressrank

Get the rank of an address in the rich list.

**Syntax**:
```bash
intcoin-cli getaddressrank "address"
```

**Arguments**:
- `address` (string, required) - The INTcoin address

**Response**:
```json
{
  "address": "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh",
  "rank": 1234,
  "balance": 1000000000,
  "percentage": 0.00045
}
```

### rebuildaddresstxcount

Rebuild the address transaction count index from the address index. This is useful after blockchain data has been copied between nodes or when the transaction count index becomes out of sync.

**Syntax**:
```bash
intcoin-cli rebuildaddresstxcount
```

**Arguments**: None

**Response**:
```json
{
  "success": true,
  "message": "Address transaction count index rebuilt successfully"
}
```

**Notes**:
- This operation scans the entire address index and counts transactions per address
- May take several seconds on large databases
- Useful when `getrichlist` shows incorrect `txcount` values
- Localhost-only operation (no authentication required)

### rebuildaddressbalance

Rebuild the address balance cache from the UTXO index. This is useful after blockchain data has been copied between nodes or when the balance cache becomes out of sync.

**Syntax**:
```bash
intcoin-cli rebuildaddressbalance
```

**Arguments**: None

**Response**:
```json
{
  "success": true,
  "message": "Address balance cache rebuilt successfully"
}
```

**Notes**:
- This operation scans the entire UTXO index and aggregates balances per address
- May take several seconds on large databases
- Useful when `getrichlist` shows incorrect balance values
- Also rebuilds the rich list ranking index
- Localhost-only operation (no authentication required)

---

## Event Log Query Methods

*New in v1.7.0*

Methods for querying smart contract event logs using optimized indexes.

### getlogsbytopic

Get event logs matching a specific topic hash.

**Syntax**:
```bash
intcoin-cli getlogsbytopic "topic" from_block to_block limit
```

**Arguments**:
- `topic` (string, required) - Topic hash (32 bytes hex)
- `from_block` (number, optional) - Starting block (default: 0)
- `to_block` (number, optional) - Ending block (default: latest)
- `limit` (number, optional) - Maximum results (default: 1000)

**Response**:
```json
{
  "topic": "ddf252ad...",
  "count": 5,
  "logs": [
    {
      "address": "int1contract...",
      "block_number": 12345,
      "tx_hash": "abc123...",
      "log_index": 0,
      "topics": ["ddf252ad...", "..."],
      "data": "0x..."
    }
  ]
}
```

### getlogsbycontract

Get all event logs from a specific contract.

**Syntax**:
```bash
intcoin-cli getlogsbycontract "contract_address" from_block to_block limit
```

**Arguments**:
- `contract_address` (string, required) - Contract address
- `from_block` (number, optional) - Starting block (default: 0)
- `to_block` (number, optional) - Ending block (default: latest)
- `limit` (number, optional) - Maximum results (default: 1000)

**Response**:
```json
{
  "contract": "int1contract...",
  "count": 10,
  "logs": [
    {
      "block_number": 12345,
      "tx_hash": "abc123...",
      "log_index": 0,
      "topics": ["..."],
      "data": "0x..."
    }
  ]
}
```

---

## Index Maintenance CLI

*New in v1.7.0*

The `intcoin-reindex` tool provides index verification and rebuild capabilities.

**Syntax**:
```bash
intcoin-reindex [options] <command>
```

**Commands**:
- `verify` - Verify all index consistency
- `rebuild-address` - Rebuild address UTXO and balance indexes
- `rebuild-events` - Rebuild event log topic and contract indexes
- `rebuild-all` - Rebuild all indexes

**Options**:
- `-datadir=<dir>` - Data directory (default: ~/.intcoin)
- `-testnet` - Use testnet data directory
- `-quiet` - Suppress progress output

**Examples**:
```bash
# Verify indexes
intcoin-reindex verify

# Rebuild address indexes
intcoin-reindex rebuild-address

# Rebuild all indexes with custom data directory
intcoin-reindex -datadir=/path/to/data rebuild-all
```

---

## See Also

- [CLI Guide](../wiki/CLI-Guide.md) - intcoin-cli usage guide
- [Running intcoind](../wiki/Running-intcoind.md) - Daemon setup guide
- [Developer Hub](../wiki/Developers.md) - Complete developer documentation

---

**Version**: 1.3.0
**Last Updated**: February 3, 2026
**Build**: Complete - 191 RPC methods implemented (includes Lightning, Fee Estimation, Mempool Priority, Metrics, Atomic Swaps, Bridges, SPV, Faucet, Privacy/Tor, Stealth Addresses, CoinJoin, Payjoin, Dandelion++, Wallet, Fork Prevention, Resync, Address Indexing, Event Log Queries, Hardware Wallet, HSM, PST, Output Descriptors, Index/Debug, and BOLT #12 Offers)
