# INTcoin Project Roadmap

## Current Release: v1.0.0

INTcoin is a post-quantum cryptocurrency implementing ML-DSA-87 (Dilithium5) signatures with ASIC-resistant RandomX proof-of-work. The core infrastructure is production-ready with a full node, Qt wallet, Lightning Network, block explorer, and institutional features.

---

## Phase 1: Stabilization & Testnet Launch (Q2 2026)

**Status: In Progress**

### Network Launch
- [x] Genesis blocks mined (mainnet, testnet, signet)
- [x] DNS seeds configured (3 servers: US, EU, UK)
- [x] Tor hidden services running
- [x] I2P bridges running
- [x] Signet authority key generated and hardcoded
- [ ] Mainnet block production begins
- [ ] Testnet faucet operational at faucet.international-coin.org
- [ ] Network stability monitoring (Prometheus/Grafana)

### Core Fixes
- [x] Wallet balance tracking (BlockConnected callback)
- [x] Address prefix per network (int1q, tint1q, sint1q, rint1q)
- [x] Chain name in RPC responses (regtest/testnet/signet)
- [x] CLI hex parameter parsing
- [x] Transaction mempool submission from sendtoaddress
- [x] Fee estimator persistence and removeTx callbacks
- [x] REST/ZMQ/coinstatsindex lifecycle wiring
- [ ] AcceptAndRelayTransaction deadlock resolution
- [ ] Full transaction relay in regtest mode
- [ ] Mempool persistence validation

### Testing
- [x] 31 unit test suites passing
- [x] Python functional test framework (6 tests)
- [x] 13 fuzz targets
- [x] Regtest automated test suite
- [ ] Multi-node functional tests (P2P relay, reorgs)
- [ ] Testnet soak testing (72+ hours)
- [ ] Stress testing (mempool flooding, block storms)

---

## Phase 2: Ecosystem Growth (Q3 2026)

### Mining Infrastructure
- [ ] Stratum v2 protocol implementation for mining pools
- [ ] Pool share difficulty calculation
- [ ] Pool web dashboard
- [ ] Mining pool deployment guide
- [ ] GPU mining evaluation (RandomX is CPU-optimized)

### Exchange Readiness
- [ ] Exchange integration documentation
- [ ] Deposit/withdrawal API guide
- [ ] Confirmation requirements specification
- [ ] Cold/hot wallet architecture guide
- [ ] Transaction monitoring webhooks (ZMQ-based)

### Hardware Wallet Support
- [ ] Ledger app development (Dilithium5 signing on secure element)
- [ ] Trezor integration via PST workflow
- [ ] Air-gapped signing documentation
- [ ] QR-based offline transaction signing

### Developer Tools
- [ ] Block explorer public API documentation
- [ ] SDK/library for common integrations (Python, JavaScript)
- [ ] Transaction builder library
- [ ] Address validation library

---

## Phase 3: Feature Expansion (Q4 2026)

### Mobile Wallets
- [ ] Mobile wallet architecture design
- [ ] SPV/light client protocol
- [ ] iOS wallet application
- [ ] Android wallet application
- [ ] Push notification infrastructure
- [ ] QR code scanning for payments

### Cross-Chain
- [ ] Atomic swap protocol specification (IIP)
- [ ] HTLC script implementation
- [ ] Swap peer discovery
- [ ] Litecoin atomic swap support
- [ ] Ethereum bridge (ERC-20 wrapped INT)

### Lightning Network Enhancements
- [ ] Multi-path payments
- [ ] Trampoline routing
- [ ] Channel splicing (resize without close)
- [ ] Dual-funded channels (interactive-tx completion)
- [ ] Lightning Service Provider (LSP) framework

### Privacy Improvements
- [ ] CoinJoin coordination protocol
- [ ] Stealth addresses (one-time payment addresses)
- [ ] Dandelion++ transaction relay
- [ ] Encrypted mempool submission

---

## Phase 4: Enterprise & Scale (2027)

### Institutional Features
- [ ] Multi-signature wallet GUI
- [ ] Policy engine enhancements (time-based, geo-fencing)
- [ ] Compliance reporting tools
- [ ] Key ceremony tooling
- [ ] Disaster recovery procedures

### Performance
- [ ] UTXO set optimization (assume-valid snapshots)
- [ ] Parallel block validation
- [ ] Compact block relay optimization
- [ ] Memory-mapped UTXO cache
- [ ] Database compaction scheduling

### Governance
- [ ] On-chain signaling for protocol upgrades
- [ ] Community voting mechanism
- [ ] Treasury/development fund discussion
- [ ] Formal specification of consensus rules

### Reproducible Builds
- [ ] GNU Guix build system finalization
- [ ] Build attestation workflow
- [ ] Multi-builder verification
- [ ] Deterministic release process

---

## Completed Milestones

### v1.0.0 (March 2026)
- Post-quantum ML-DSA-87 signatures
- RandomX v2.0 ASIC-resistant PoW
- V2 encrypted transport (Kyber1024 + ChaCha20-Poly1305)
- Qt6 desktop wallet with embedded full node
- Lightning Network (BOLT-compliant)
- Block explorer with embedded faucet
- Institutional features (RBAC, audit, policies)
- PST (Partially Signed Transactions)
- HD wallet with SHA3-based derivation
- 4 networks: mainnet, testnet, signet, regtest
- 110+ RPC commands
- Tor and I2P privacy network support
- BIP330 Erlay transaction reconciliation
- Block filter index (BIP 157/158)
- TRUC (v3) transaction policy
- Ephemeral dust policy
- Package relay and submission
- Multi-horizon fee estimation
- ZMQ notifications
- REST interface
- Coin statistics index
- 31 unit test suites, 13 fuzz targets, 6 functional tests
- Windows cross-compilation (CLI + Qt)
- systemd service files
- Shell completions (bash/zsh/fish)
- Seed generation pipeline
- USDT/eBPF tracepoints
- 66 IIPs (INTcoin Improvement Proposals)
- Comprehensive documentation and wiki

---

## How to Contribute

1. Check the [GitHub Issues](https://github.com/INT-devs/intcoin/issues) for open tasks
2. Join the [Discord](https://discord.gg/Y7dX4Ps2Ha) #development channel
3. Read the [Contributing Guide](https://github.com/INT-devs/intcoin/wiki/Contributing)
4. Submit IIPs for new features via the [IIPs repository](https://github.com/INT-devs/IIPs)

---

*This roadmap is a living document. Priorities may shift based on community feedback, security requirements, and ecosystem needs. Items marked with [x] are complete; [ ] are planned.*
