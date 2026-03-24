# INTcoin Improvement Proposals (IIPs)

This directory contains IIP specifications adapted from Bitcoin BIPs for INTcoin's post-quantum cryptographic architecture.

## Index

### Core Protocol

| IIP | Title | Status | Bitcoin BIP |
|-----|-------|--------|-------------|
| [IIP-8](iip-0008.md) | P2PKH Address Encoding | Final | BIP 8 |
| [IIP-16](iip-0016.md) | Pay-to-Script-Hash | Final | BIP 16 |
| [IIP-30](iip-0030.md) | Duplicate Transaction Prevention | Final | BIP 30 |
| [IIP-32](iip-0032.md) | HD Wallet Derivation | Final | BIP 32 |
| [IIP-34](iip-0034.md) | Block Version 2 (Height in Coinbase) | Final | BIP 34 |
| [IIP-42](iip-0042.md) | Finite Monetary Supply | Final | BIP 42 |
| [IIP-47](iip-0047.md) | Key Serialization (ixpub/ixprv) | Final | BIP 47 |
| [IIP-53](iip-0053.md) | Disallow 64-Byte Transactions | Final | BIP 53 |
| [IIP-100](iip-0100.md) | Version Bits Signaling | Final | BIP 9 |

### Wallet

| IIP | Title | Status | Bitcoin BIP |
|-----|-------|--------|-------------|
| [IIP-21](iip-0021.md) | URI Scheme | Final | BIP 21 |
| [IIP-39](iip-0039.md) | Mnemonic Code for Deterministic Keys | Final | BIP 39 |
| [IIP-174](iip-0174.md) | Partially Signed Transaction Format | Final | BIP 174 |
| [IIP-329](iip-0329.md) | Wallet Labels Export Format | Final | BIP 329 |

### Time-Lock Features (Lightning Precursors)

| IIP | Title | Status | Bitcoin BIP |
|-----|-------|--------|-------------|
| [IIP-65](iip-0065.md) | OP_CHECKLOCKTIMEVERIFY | Final | BIP 65 |
| [IIP-68](iip-0068.md) | Relative Lock-Time via nSequence | Final | BIP 68 |
| [IIP-112](iip-0112.md) | OP_CHECKSEQUENCEVERIFY | Final | BIP 112 |
| [IIP-113](iip-0113.md) | Median Time-Past | Final | BIP 113 |

### Transaction Policy

| IIP | Title | Status | Bitcoin BIP |
|-----|-------|--------|-------------|
| [IIP-125](iip-0125.md) | Replace-by-Fee | Final | BIP 125 |
| [IIP-326](iip-0326.md) | Anti-Fee-Sniping Protection | Final | BIP 326 |

### P2P Network

| IIP | Title | Status | Bitcoin BIP |
|-----|-------|--------|-------------|
| [IIP-130](iip-0130.md) | sendheaders Message | Final | BIP 130 |
| [IIP-133](iip-0133.md) | feefilter Message | Final | BIP 133 |
| [IIP-152](iip-0152.md) | Compact Block Relay | Final | BIP 152 |
| [IIP-155](iip-0155.md) | addrv2 Message | Final | BIP 155 |

### Lightning Network

#### Overview

| IIP | Title | Status | Description |
|-----|-------|--------|-------------|
| [IIP-500](iip-0500.md) | Lightning Network Overview | Draft | Core concepts and architecture |
| [IIP-501](iip-0501.md) | Lightning Channels | Draft | Channel lifecycle and management |
| [IIP-502](iip-0502.md) | HTLC Operations | Draft | Hash Time-Locked Contracts |
| [IIP-503](iip-0503.md) | Invoices and Payments | Draft | Invoice format and payment flow |
| [IIP-504](iip-0504.md) | Routing | Draft | Pathfinding and onion routing |
| [IIP-505](iip-0505.md) | Watchtowers | Draft | Channel breach protection |

#### Protocol Details

| IIP | Title | Status | Based On |
|-----|-------|--------|----------|
| [IIP-199](iip-0199.md) | Hashed Time-Locked Contracts | Final | BIP 199 |
| [IIP-403](iip-0403.md) | Lightning Key Derivation | Final | BOLT #3 |
| [IIP-404](iip-0404.md) | Onion Routing | Final | BOLT #4 |
| [IIP-405](iip-0405.md) | On-Chain Transaction Handling | Final | BOLT #5 |
| [IIP-407](iip-0407.md) | Gossip Protocol | Final | BOLT #7 |
| [IIP-410](iip-0410.md) | DNS Node Discovery | Final | BOLT #10 |
| [IIP-411](iip-0411.md) | Invoice Protocol | Final | BOLT #11 |
| [IIP-412](iip-0412.md) | Offers Protocol | Final | BOLT #12 |
| [IIP-413](iip-0413.md) | Channel Reestablishment | Final | BOLT #2 |
| [IIP-414](iip-0414.md) | Post-Quantum Route Blinding | Final | BOLT #4 |
| [IIP-415](iip-0415.md) | Lightning Channel Splicing | Draft | BOLT #2 (Proposal) |
| [IIP-416](iip-0416.md) | Lightning Dual-Funding | Draft | BOLT #2 (Proposal) |
| [IIP-417](iip-0417.md) | Zero-Conf Channels and SCID Aliases | Draft | BOLT #2 (Proposal) |
| [IIP-418](iip-0418.md) | Trampoline Routing | Draft | Trampoline Proposal |
| [IIP-419](iip-0419.md) | Payment Metadata | Draft | BOLT #11 (Proposal) |

#### Validation and Security

| IIP | Title | Status | Description |
|-----|-------|--------|-------------|
| [IIP-420](iip-0420.md) | Lightning Gossip Message Validation | Draft | BOLT #7 message authentication |
| [IIP-421](iip-0421.md) | HTLC Dust and Reserve Validation | Draft | Dust limits and reserve requirements |
| [IIP-422](iip-0422.md) | Fee Rate Bounds Validation | Draft | Fee rate limits and change protection |
| [IIP-423](iip-0423.md) | Query Rate Limiting | Draft | DoS protection for gossip queries |
| [IIP-424](iip-0424.md) | Channel Configuration Validation | Draft | Parameter bounds validation |
| [IIP-425](iip-0425.md) | RevokeAndAck Secret Validation | Draft | Per-commitment secret verification |
| [IIP-426](iip-0426.md) | Dual-Funding UTXO Validation | Draft | UTXO verification for dual-funding |
| [IIP-427](iip-0427.md) | Channel Reestablishment Protocol | Draft | State recovery after reconnection |
| [IIP-428](iip-0428.md) | TLV Stream Validation | Draft | BigSize encoding and type ordering |
| [IIP-429](iip-0429.md) | Channel State Machine Enforcement | Draft | State transitions and guards |
| [IIP-430](iip-0430.md) | Breach Detection and Penalty Transactions | Draft | Revoked commitment detection |
| [IIP-431](iip-0431.md) | Payment Secret Validation | Draft | MPP and payment security |
| [IIP-432](iip-0432.md) | HTLC Signature Verification | Draft | Dilithium5 HTLC signatures |
| [IIP-433](iip-0433.md) | Channel Type Negotiation | Draft | Feature-based channel types |
| [IIP-434](iip-0434.md) | Error Message Validation | Draft | Error/warning message parsing |

### Output Script Descriptors

| IIP | Title | Status | Bitcoin BIP |
|-----|-------|--------|-------------|
| [IIP-380](iip-0380.md) | Output Script Descriptors General Operation | Final | BIP 380 |
| [IIP-381](iip-0381.md) | Output Script Descriptors | Final | BIP 381 |

## Key Differences from Bitcoin BIPs

### Cryptographic Primitives

INTcoin uses post-quantum cryptography throughout:

- **Signatures**: ML-DSA-87 (Dilithium5) instead of ECDSA
  - Public key: 2592 bytes
  - Signature: 4627 bytes
  - Script opcode: `OP_CHECKSIG_DILITHIUM`

- **Key Exchange**: ML-KEM-1024 (Kyber1024) for V2 transport
  - Public key: 1568 bytes
  - Ciphertext: 1568 bytes

- **Hashing**: SHA3-256 instead of SHA256/RIPEMD160
  - All merkle trees, address derivation, HTLC payment hashes

### HD Wallet Derivation

- SHAKE256-based derivation (not secp256k1)
- BIP44 coin type: 2210
- Extended key encoding: `ixpub`/`ixprv` (not `xpub`/`xprv`)
- Cannot derive child public keys from parent public key (Dilithium limitation)

### Transaction Format

- No SegWit witness structure (Dilithium signatures are non-malleable)
- Larger transaction sizes due to post-quantum signatures
- COIN = 10000 (4 decimal places)

## Creating New IIPs

1. Choose the next available IIP number
2. Create `iip-XXXX.md` following the template format
3. Include:
   - Frontmatter with IIP number, title, status, type
   - Abstract, Motivation, Specification sections
   - Implementation notes with INTcoin-specific adaptations
   - References to original BIP if applicable

## License

All IIPs are licensed under the MIT License unless otherwise specified.
