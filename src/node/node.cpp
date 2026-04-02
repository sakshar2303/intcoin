// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <node/node.h>
#include <consensus/validation.h>
#include <index/coinstatsindex.h>
#include <storage/chainstate.h>
#include <crypto/crypto.h>
#include <crypto/interface/random.h>
#include <net/netbase.h>
#include <pow/pow.h>
#include <rpc/blockfilter.h>
#include <rpc/blockchain.h>
#include <rpc/control.h>
#include <rpc/descriptor.h>
#include <rpc/httpserver.h>
#include <rpc/institutional.h>
#include <institutional/audit.h>
#include <institutional/rbac.h>
#include <institutional/policy.h>
#include <institutional/whitelist.h>
#include <institutional/externalsigner.h>
#include <rpc/mempool.h>
#include <rpc/mining.h>
#include <rpc/net.h>
#include <rpc/pst.h>
#include <rpc/rawtransaction.h>
#include <rpc/server.h>
#include <rpc/wallet.h>
#include <rpc/wallet_bsms.h>
#include <rpc/lightning.h>
#include <storage/blockstore.h>
#include <sync/ibd.h>
#include <util/config.h>
#include <util/logging.h>
#include <util/serialize.h>
#include <util/strencodings.h>

#include <cstdlib>
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace node {

// ============================================================================
// Node Implementation
// ============================================================================

Node::Node() = default;

Node::~Node() {
    if (m_state.load() != NodeState::SHUTDOWN) {
        Shutdown();
    }
}

bool Node::Initialize(const NodeConfig& config) {
    if (m_state.load() != NodeState::UNINITIALIZED) {
        return false;
    }

    m_state.store(NodeState::INITIALIZING);
    m_config = config;

    // Set the global chain selection so all components use the correct network
    net::SelectChain(m_config.network);

    // Validate and canonicalize datadir to prevent path injection attacks
    // CodeQL cpp/path-injection: Environment-derived paths are validated here
    if (!m_config.datadir.is_absolute()) {
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    std::error_code ec;
    if (std::filesystem::exists(m_config.datadir)) {
        m_config.datadir = std::filesystem::canonical(m_config.datadir, ec);
    } else {
        m_config.datadir = std::filesystem::weakly_canonical(m_config.datadir, ec);
    }
    if (ec) {
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize crypto subsystem
    crypto::Initialize();

    // Get network parameters
    m_params = node::GetConsensusParams(config.network);
    m_netParams = node::GetNetworkParams(config.network);

    // Apply custom signet challenge if provided via -signetchallenge
    if (config.network == net::ChainType::SIGNET && !config.signetChallenge.empty()) {
        auto challenge = ParseHex(config.signetChallenge);
        if (challenge.empty()) {
            LOG_ERROR(logging::Category::NET, "Invalid -signetchallenge hex string");
            m_state.store(NodeState::SHUTDOWN);
            return false;
        }
        m_params.signet_challenge = std::move(challenge);
        LOG_INFO(logging::Category::NET, "Using custom signet challenge (" +
            std::to_string(m_params.signet_challenge.size()) + " bytes)");
    }

    // Initialize PoW (RandomX - ASIC resistant)
    std::string epochKey = mining::GetEpochKey(0);
    mining::InitializePoW(epochKey);

    // Initialize components with cleanup on failure
    if (!InitChainState()) {
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize IBD state with current chain tip
    // Note: We pass empty work since nChainWork is CAmount (int64), not uint256
    // The minimum work check passes when m_min_chain_work is null (default)
    if (auto* tip = m_chainState->ActiveTip()) {
        blocksync::GetIBDState().UpdateTip(tip->nHeight,
                                           tip->GetBlockTime(),
                                           uint256());
        // Only mark headers as synced if we have more than genesis
        // Otherwise, freshChain logic triggers premature IBD exit
        if (tip->nHeight > 0) {
            blocksync::GetIBDState().SetHeadersSynced(true);
        }
    }

    if (!InitMempool()) {
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    if (!InitNetwork()) {
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    if (!InitSync()) {
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    if (!InitForkProtection()) {
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    if (m_config.enableRpc && !InitRPC()) {
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize wallet (after RPC so wallet context is set)
    if (!InitWallet()) {
        ShutdownRPC();
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize institutional features (audit, RBAC, policy, whitelist, signers)
    if (!InitInstitutional()) {
        ShutdownWallet();
        ShutdownRPC();
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    if (m_config.enableExplorer && !InitExplorer()) {
        ShutdownInstitutional();
        ShutdownWallet();
        ShutdownRPC();
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize Prometheus metrics if enabled
    if (m_config.enableMetrics && !InitMetrics()) {
        ShutdownExplorer();
        ShutdownInstitutional();
        ShutdownWallet();
        ShutdownRPC();
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize Lightning Network if enabled
    if (m_config.enableLightning && !InitLightning()) {
        ShutdownMetrics();
        ShutdownExplorer();
        ShutdownInstitutional();
        ShutdownWallet();
        ShutdownRPC();
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize REST server if enabled
    if (!InitREST()) {
        ShutdownLightning();
        ShutdownMetrics();
        ShutdownExplorer();
        ShutdownInstitutional();
        ShutdownWallet();
        ShutdownRPC();
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize ZMQ notifications if configured
    if (!InitZMQ()) {
        ShutdownREST();
        ShutdownLightning();
        ShutdownMetrics();
        ShutdownExplorer();
        ShutdownInstitutional();
        ShutdownWallet();
        ShutdownRPC();
        m_syncManager.reset();
        m_connman.reset();
        m_mempool.reset();
        m_chainState.reset();
        crypto::Shutdown();
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Initialize coin stats index if enabled
    if (util::GetConfig().GetBool("coinstatsindex", false)) {
        indexing::InitCoinStatsIndex();
        auto* coinStatsIndex = indexing::GetCoinStatsIndex();
        if (coinStatsIndex && m_chainState) {
            coinStatsIndex->Start(*m_chainState, m_config.datadir);
            m_coinstatsindex_enabled = true;
            LOG_INFO(logging::Category::DB, "Coin stats index initialized");
        }
    }

    return true;
}

bool Node::InitChainState() {
    m_chainState = std::make_unique<storage::ChainStateManager>();
    if (!m_chainState->Init(m_config.datadir)) {
        return false;
    }

    // Load genesis block if chain is empty
    if (m_chainState->ActiveTip() == nullptr) {
        // Accept the genesis block (m_params is set before this is called)
        auto genesisPtr = std::make_shared<const CBlock>(m_params.genesisBlock);
        storage::CBlockIndex* pindex = nullptr;
        if (!m_chainState->AcceptBlock(genesisPtr, &pindex)) {
            return false;
        }

        // Activate the best chain (connects genesis as tip)
        if (!m_chainState->ActivateBestChain()) {
            return false;
        }
    }

    return true;
}

bool Node::InitMempool() {
    mempool::MempoolLimits limits;
    limits.max_size = m_config.maxMempoolSize;

    m_mempool = std::make_unique<mempool::Mempool>(limits);

    // Load mempool from disk if persistence is enabled
    if (util::GetConfig().GetBool("persistmempool", true)) {
        auto mempoolPath = mempool::Mempool::GetDefaultPath(m_config.datadir);
        if (std::filesystem::exists(mempoolPath)) {
            // Security: Verify the path is within the validated datadir
            std::error_code ec;
            auto canonicalMempoolPath = std::filesystem::canonical(mempoolPath, ec);
            if (ec) {
                LOG_ERROR(logging::Category::MEMPOOL, "Invalid mempool path");
                return false;
            }

            // Verify path is under datadir (m_config.datadir is already canonical from Initialize)
            std::string pathStr = canonicalMempoolPath.string();
            std::string datadirStr = m_config.datadir.string();
            if (pathStr.find(datadirStr) != 0) {
                LOG_ERROR(logging::Category::MEMPOOL, "Mempool path outside data directory");
                return false;
            }

            uint32_t height = 0;
            if (m_chainState && m_chainState->ActiveTip()) {
                height = m_chainState->ActiveTip()->nHeight;
            }

            // codeql[cpp/path-injection] - False positive: path verified under canonical datadir
            m_mempool->LoadFromDisk(canonicalMempoolPath, height);
        }
    }

    // Initialize multi-horizon fee estimator
    m_feeEstimator = std::make_unique<policy::CBlockPolicyEstimator>();

    // Load persisted fee estimation data
    // CodeQL cpp/path-injection: m_config.datadir validated and canonicalized in Initialize() (lines 61-75)
    auto feePath = policy::CBlockPolicyEstimator::GetDefaultPath(m_config.datadir);
    if (std::filesystem::exists(feePath)) {
        m_feeEstimator->Read(feePath);
    }

    // Register with RPC layer
    rpc::SetFeeEstimator(m_feeEstimator.get());

    // Register mempool removal callback to update fee estimator.
    // When transactions leave the mempool without confirming (eviction,
    // expiry, conflict, RBF replacement), notify the fee estimator so it
    // can account for unconfirmed exits in its statistics.
    m_mempool->SetTxRemovedCallback(
        [this](const CTransactionRef& tx, mempool::MempoolRemovalReason reason) {
            if (!m_feeEstimator) return;
            // Only notify for non-block removals; block confirmations are
            // handled separately in OnBlockConnected via processBlock().
            if (reason != mempool::MempoolRemovalReason::BLOCK) {
                m_feeEstimator->removeTx(tx->GetHash(), /*inBlock=*/false);
            }
        });

    return true;
}

bool Node::InitNetwork() {
    net::ConnmanOptions options;
    options.chainType = m_config.network;
    options.nMaxInbound = m_config.maxConnections - m_config.maxOutbound;
    options.nMaxOutbound = m_config.maxOutbound;
    options.fListen = true;
    options.nListenPort = m_config.port;

    // Parse external IPs for NAT self-connection detection
    for (const auto& ipStr : m_config.externalIP) {
        net::CNetAddr addr;
        if (addr.SetFromString(ipStr)) {
            options.vExternalIP.push_back(addr);
        }
    }

    // Parse proxy settings
    if (!m_config.proxy.empty()) {
        auto service = net::LookupNumeric(m_config.proxy);
        if (service.IsValid()) {
            net::ProxySettings proxySettings;
            proxySettings.proxy = service;
            proxySettings.randomizeCredentials = m_config.randomizeCredentials;
            options.proxy = proxySettings;

            // Also set as onion proxy if no separate onion proxy specified
            if (m_config.onionProxy.empty()) {
                options.onionProxy = proxySettings;
            }

            LogNet(logging::Level::INFO, "Using SOCKS5 proxy: " + m_config.proxy);
        }
    }

    // Parse separate onion proxy if specified
    if (!m_config.onionProxy.empty()) {
        auto service = net::LookupNumeric(m_config.onionProxy);
        if (service.IsValid()) {
            net::ProxySettings proxySettings;
            proxySettings.proxy = service;
            proxySettings.randomizeCredentials = m_config.randomizeCredentials;
            options.onionProxy = proxySettings;

            LogNet(logging::Level::INFO, "Using Onion proxy: " + m_config.onionProxy);
        }
    }

    // Create ban manager and load bans from disk
    m_banman = std::make_unique<net::BanMan>();
    m_bandb = std::make_unique<net::CBanDB>(m_config.datadir / "banlist");

    // Load existing bans
    net::banmap_t bans;
    if (m_bandb->Read(bans)) {
        int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count();
        size_t loadedCount = 0;
        for (const auto& [subnet, entry] : bans) {
            // Re-add non-expired bans to banman
            if (!entry.IsExpired(now)) {
                int64_t duration = (entry.nBanUntil == 0) ? 0 : entry.nBanUntil - now;
                m_banman->Ban(subnet, entry.banReason, duration);
                ++loadedCount;
            }
        }
        LogNet(logging::Level::INFO, "Loaded " + std::to_string(loadedCount) + " active bans from banlist.json");
    }

    m_connman = std::make_unique<net::ConnectionManager>(options, m_banman.get());

    // Create address manager for peer address storage
    net::AddrManConfig addrmanConfig;
    addrmanConfig.dataDir = m_config.datadir.string();
    m_addrman = std::make_unique<net::AddrMan>(addrmanConfig);
    // Try to load saved addresses from peers.dat
    m_addrman->Load();

    // Create NetProcessing with dependencies
    // Note: Some dependencies will be set later after all components initialize
    NetProcessing::Dependencies deps;
    deps.chainState = m_chainState.get();
    deps.mempool = m_mempool.get();
    deps.connman = m_connman.get();
    deps.syncManager = nullptr;  // Set later in InitSync
    deps.params = &m_params;

    m_netProcessing = std::make_unique<NetProcessing>(deps);

    // Wire up message callback from connman to netprocessing
    m_connman->SetMessageCallback([this](net::PeerId peerId, const net::CNetMessage& msg) {
        if (m_netProcessing) {
            m_netProcessing->ProcessMessage(peerId, msg.GetCommand(), msg.payload);
        }
    });

    // Wire up connection/disconnection callbacks
    m_connman->SetConnectionCallback([this](net::PeerId peerId, bool inbound) {
        if (m_netProcessing && m_chainState) {
            // Initialize peer state with current chain height
            auto* tip = m_chainState->ActiveTip();
            int height = tip ? tip->nHeight : 0;
            uint256 bestBlock = tip ? tip->GetBlockHash() : uint256();
            m_netProcessing->InitializePeer(peerId, height, bestBlock);
            // Note: VERSION is sent after transport handshake completes (see TransportReadyCallback)
        }
    });

    // Start protocol handshake (VERSION/VERACK) after transport handshake completes
    m_connman->SetTransportReadyCallback([this](net::PeerId peerId, bool inbound) {
        if (m_netProcessing && !inbound) {
            m_netProcessing->StartOutboundHandshake(peerId);
        }
    });

    m_connman->SetDisconnectionCallback([this](net::PeerId peerId, net::DisconnectReason reason) {
        if (m_netProcessing) {
            m_netProcessing->FinalizeNode(peerId);
        }
    });

    return true;
}

bool Node::InitSync() {
    m_syncManager = std::make_unique<blocksync::SyncManager>();

    // Get genesis block
    CBlockHeader genesis = m_params.genesisBlock.GetBlockHeader();

    if (!m_syncManager->Initialize(m_params, genesis)) {
        return false;
    }

    // Set initial block height from chainstate so sync manager knows
    // what blocks we already have (important after restart)
    if (m_chainState) {
        const storage::CBlockIndex* tip = m_chainState->ActiveTip();
        if (tip && tip->nHeight > 0) {
            m_syncManager->SetInitialBlockHeight(tip->nHeight);
            logging::GetLogger().Info(logging::Category::NET, "node.cpp:InitSync",
                "Set sync manager initial height to " + std::to_string(tip->nHeight));

            // Load existing headers into header chain so new headers can build on them
            std::vector<CBlockHeader> existingHeaders;
            existingHeaders.reserve(tip->nHeight + 1);
            const storage::CChain& chain = m_chainState->ActiveChain();
            for (int h = 0; h <= tip->nHeight; ++h) {
                const storage::CBlockIndex* pindex = chain[h];
                if (pindex) {
                    existingHeaders.push_back(pindex->GetBlockHeader());
                }
            }
            size_t loaded = m_syncManager->LoadExistingHeaders(existingHeaders);
            logging::GetLogger().Info(logging::Category::NET, "node.cpp:InitSync",
                "Loaded " + std::to_string(loaded) + " existing headers into header chain");
        }
    }

    // Update NetProcessing with sync manager reference
    if (m_netProcessing) {
        m_netProcessing->SetSyncManager(m_syncManager.get());

        // Wire up block request callback so SyncManager can request blocks via NetProcessing
        m_syncManager->SetRequestBlocksCallback(
            [this](uint64_t peerId, const std::vector<uint256>& hashes) {
                if (m_netProcessing) {
                    m_netProcessing->RequestBlocks(peerId, hashes);
                }
            });

        // Wire up header request callback so SyncManager can request headers via NetProcessing
        m_syncManager->SetRequestHeadersCallback(
            [this](uint64_t peerId, const std::vector<uint256>& locator, const uint256& stop) {
                if (m_netProcessing) {
                    m_netProcessing->RequestHeaders(peerId, locator, stop);
                }
            });
    }

    return true;
}

bool Node::InitForkProtection() {
    consensus::ForkProtectionConfig config;

    // Configure based on network
    switch (m_config.network) {
        case net::ChainType::MAINNET:
            config.max_reorg_depth = 100;
            config.warning_reorg_depth = 6;
            config.finality_depth = 100;
            config.enforce_finality = false;  // Soft enforcement
            config.enforce_checkpoints = true;
            config.add_automatic_checkpoints = true;
            config.automatic_checkpoint_depth = 2016;
            m_forkProtection.AddCheckpoints(consensus::GetMainnetCheckpoints());
            break;

        case net::ChainType::TESTNET:
            config.max_reorg_depth = 200;  // More permissive for testnet
            config.warning_reorg_depth = 10;
            config.finality_depth = 100;
            config.enforce_finality = false;
            config.enforce_checkpoints = true;
            config.add_automatic_checkpoints = false;
            m_forkProtection.AddCheckpoints(consensus::GetTestnetCheckpoints());
            break;

        case net::ChainType::REGTEST:
            config.max_reorg_depth = 1000;  // Very permissive for regtest
            config.warning_reorg_depth = 50;
            config.finality_depth = 100;
            config.enforce_finality = false;
            config.enforce_checkpoints = false;
            config.add_automatic_checkpoints = false;
            break;

        case net::ChainType::SIGNET:
            config.max_reorg_depth = 100;
            config.warning_reorg_depth = 6;
            config.finality_depth = 100;
            config.enforce_finality = false;
            config.enforce_checkpoints = true;
            config.add_automatic_checkpoints = false;
            break;
    }

    m_forkProtection.Initialize(config);
    return true;
}

bool Node::InitRPC() {
    // Set up RPC context - connect handlers to node components
    rpc::SetChainStateManager(m_chainState.get());
    rpc::SetMempool(m_mempool.get());
    rpc::SetConnectionManager(m_connman.get());
    rpc::SetBanManager(m_connman ? m_connman->GetBanMan() : nullptr);
    rpc::SetAddrManager(m_addrman.get());
    rpc::SetNode(this);

    // Set up mining context
    m_miningCtx.chainman = m_chainState.get();
    m_miningCtx.mempool = m_mempool.get();
    m_miningCtx.consensusParams = m_params;
    m_miningCtx.relayBlockCallback = [this](const uint256& hash) {
        if (m_netProcessing) {
            m_netProcessing->RelayBlock(hash);
        }
    };
    m_miningCtx.blockConnectedCallback = [this](const CBlock& block, int height) {
        OnBlockConnected(block, height);
    };
    rpc::SetMiningContext(&m_miningCtx);

    // Set up shutdown callback so RPC 'stop' command works
    rpc::SetShutdownCallback([this]() {
        // Signal shutdown asynchronously to avoid deadlock
        // (stop RPC runs on the HTTP server thread which Shutdown() closes)
        std::thread([this]() {
            this->Shutdown();
        }).detach();
    });

    // Initialize RPC server options
    rpc::RPCServerOptions rpcOptions;
    rpcOptions.bind = m_config.rpcBindAddress;
    rpcOptions.port = m_config.rpcPort;

    // Generate or use provided credentials
    if (!m_config.rpcUser.empty() && !m_config.rpcPassword.empty()) {
        rpcOptions.rpcuser = m_config.rpcUser;
        rpcOptions.rpcpassword = m_config.rpcPassword;
        m_rpcCookieUser = m_config.rpcUser;
        m_rpcCookiePassword = m_config.rpcPassword;
    } else {
        // Generate random cookie credentials
        m_rpcCookieUser = "__cookie__";
        std::array<uint8_t, 32> randomBytes;
        crypto::GetStrongRandomBytes(crypto::MutableByteSpan{randomBytes.data(), randomBytes.size()});
        std::ostringstream hex;
        for (uint8_t b : randomBytes) {
            hex << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
        }
        m_rpcCookiePassword = hex.str();
        rpcOptions.rpcuser = m_rpcCookieUser;
        rpcOptions.rpcpassword = m_rpcCookiePassword;
    }

    // Write cookie file
    if (!WriteCookieFile()) {
        return false;
    }

    // Initialize RPC server
    rpc::InitRPCServer(rpcOptions);

    // Register all RPC commands
    rpc::RegisterBlockchainRPCCommands(rpc::GetRPCServer());
    rpc::RegisterNetworkRPCCommands(rpc::GetRPCServer());
    rpc::RegisterControlRPCCommands(rpc::GetRPCServer());
    rpc::RegisterMempoolRPCCommands(rpc::GetRPCServer());
    rpc::RegisterRawTransactionRPCCommands(rpc::GetRPCServer());
    rpc::RegisterMiningRPCCommands(rpc::GetRPCServer());
    rpc::RegisterWalletRPCCommands(rpc::GetRPCServer());
    rpc::RegisterPSTRPCCommands(rpc::GetRPCServer());
    rpc::RegisterWalletPSTRPCCommands(rpc::GetRPCServer());
    rpc::RegisterBSMSRPCCommands(rpc::GetRPCServer());
    rpc::RegisterTimelockRecoveryRPCCommands(rpc::GetRPCServer());
    rpc::RegisterDescriptorRPCCommands(rpc::GetRPCServer());
    rpc::RegisterLightningRPCCommands(rpc::GetRPCServer());
    rpc::RegisterBlockFilterRPCCommands(rpc::GetRPCServer());
    rpc::RegisterInstitutionalRPCCommands(rpc::GetRPCServer());

    // Configure HTTP server
    rpc::HTTPServerConfig httpConfig;
    httpConfig.bindAddress = m_config.rpcBindAddress;
    httpConfig.port = m_config.rpcPort;

    // Start HTTP server with RPC handler
    auto handler = [](const std::string& method,
                      const std::string& path,
                      const std::string& body,
                      const std::string& authHeader) -> std::string {
        return rpc::GetRPCServer().ExecuteRequest(body, authHeader);
    };

    if (!rpc::StartHTTPRPCServer(httpConfig, handler)) {
        DeleteCookieFile();
        return false;
    }

    // Mark warmup complete
    rpc::GetRPCServer().SetWarmupFinished();

    return true;
}

void Node::ShutdownRPC() {
    rpc::StopHTTPRPCServer();
    DeleteCookieFile();

    // Clear RPC context
    rpc::SetShutdownCallback(nullptr);
    rpc::SetMiningContext(nullptr);
    rpc::SetChainStateManager(nullptr);
    rpc::SetMempool(nullptr);
    rpc::SetBanManager(nullptr);
    rpc::SetConnectionManager(nullptr);
    rpc::SetNode(nullptr);
}

bool Node::InitWallet() {
    // Set wallet node pointer for RPC createwallet
    rpc::SetWalletNode(this);

    if (m_config.disableWallet) {
        LOG_INFO(logging::Category::WALLET, "Wallet disabled");
        return true;
    }

    // Determine wallet directory
    std::filesystem::path walletDir;
    if (!m_config.walletDir.empty()) {
        walletDir = m_config.walletDir;
    } else {
        walletDir = m_config.datadir / "wallets";
    }

    // Create wallet directory if it doesn't exist
    std::error_code ec;
    std::filesystem::create_directories(walletDir, ec);
    if (ec) {
        LOG_ERROR(logging::Category::WALLET, "Failed to create wallet directory: " + ec.message());
        return false;
    }

    // Create wallet manager
    m_walletManager = std::make_unique<wallet::WalletManager>();
    m_walletManager->SetNetwork(m_config.network);

    // Try to open existing wallet (don't auto-create - let user create via RPC/GUI)
    std::filesystem::path walletPath = walletDir / "default";
    wallet::WalletError err;

    if (std::filesystem::exists(walletPath / "CURRENT", ec)) {
        // Open existing wallet
        err = m_walletManager->Open(walletPath.string());
        if (err != wallet::WalletError::OK) {
            LOG_ERROR(logging::Category::WALLET, "Failed to open wallet: error " + std::to_string(static_cast<int>(err)));
            m_walletManager.reset();
            return false;
        }
        LOG_INFO(logging::Category::WALLET, "Opened wallet at " + walletPath.string());
    } else {
        // No wallet exists - user needs to create one via GUI or RPC
        LOG_INFO(logging::Category::WALLET, "No wallet found. Use 'createwallet' RPC or File->Create Wallet in GUI.");
        // Keep wallet manager but don't set context yet - will be set when wallet is created
        m_walletManager.reset();
        return true;  // Not an error - just no wallet yet
    }

    // Set up wallet RPC context
    m_walletCtx.manager = m_walletManager.get();
    m_walletCtx.walletdb = m_walletManager->GetDatabase();
    m_walletCtx.utxoset = &m_walletManager->GetUTXOSet();
    m_walletCtx.getChainHeight = [this]() -> int {
        if (m_chainState && m_chainState->ActiveTip()) {
            return m_chainState->ActiveTip()->nHeight;
        }
        return 0;
    };
    m_walletCtx.getChangeAddress = [this]() -> wallet::CTxDestination {
        if (m_walletManager) {
            std::string addr = m_walletManager->GetNewChangeAddress();
            auto dest = wallet::WalletManager::ParseAddress(addr);
            if (dest) return *dest;
        }
        return wallet::CKeyID{};
    };

    // Set RPC wallet context
    rpc::SetWalletContext(&m_walletCtx);

    // Wire wallet manager to explorer (for faucet functionality)
    if (m_explorer && m_walletManager) {
        m_explorer->SetWalletManager(m_walletManager.get());
    }

    // Register wallet for block notifications
    RegisterBlockConnected([this](const CBlock& block, int height) {
        if (m_walletManager) {
            m_walletManager->BlockConnected(block, height);
        }
    });

    RegisterBlockDisconnected([this](const CBlock& block, int height) {
        if (m_walletManager) {
            m_walletManager->BlockDisconnected(height, block.GetHash());
        }
    });

    // Register for mempool notifications
    RegisterTransactionAdded([this](const CTransactionRef& tx) {
        if (m_walletManager) {
            m_walletManager->TransactionAddedToMempool(tx);
        }
    });

    LOG_INFO(logging::Category::WALLET, "Wallet initialized");
    return true;
}

void Node::ShutdownWallet() {
    // Clear RPC wallet context and node pointer
    rpc::SetWalletContext(nullptr);
    rpc::SetWalletNode(nullptr);

    // Close wallet
    if (m_walletManager) {
        m_walletManager->Close();
        m_walletManager.reset();
    }

    LOG_INFO(logging::Category::WALLET, "Wallet shutdown complete");
}

bool Node::InitInstitutional() {
    std::string instDir = (m_config.datadir / "institutional").string();

    // Create institutional directory if it doesn't exist
    std::error_code ec;
    std::filesystem::create_directories(instDir, ec);
    if (ec) {
        LOG_ERROR(logging::Category::WALLET, "Failed to create institutional directory: " + ec.message());
        return false;
    }

    // Initialize all institutional modules
    institutional::AuditLog::GetInstance().Initialize(instDir);
    institutional::RBAC::GetInstance().Initialize(instDir);
    institutional::PolicyManager::GetInstance().Initialize(instDir);
    institutional::WhitelistManager::GetInstance().Initialize(instDir);
    institutional::ExternalSignerManager::GetInstance().Initialize(instDir);

    LOG_INFO(logging::Category::WALLET, "Institutional modules initialized");
    return true;
}

void Node::ShutdownInstitutional() {
    institutional::ExternalSignerManager::GetInstance().Shutdown();
    institutional::WhitelistManager::GetInstance().Shutdown();
    institutional::PolicyManager::GetInstance().Shutdown();
    institutional::RBAC::GetInstance().Shutdown();
    institutional::AuditLog::GetInstance().Shutdown();

    LOG_INFO(logging::Category::WALLET, "Institutional modules shutdown complete");
}

bool Node::CreateWallet(std::string& mnemonic, std::string& error) {
    if (m_config.disableWallet) {
        error = "Wallet is disabled";
        return false;
    }

    // Check if wallet already exists
    if (m_walletManager && m_walletManager->IsOpen()) {
        error = "Wallet already exists";
        return false;
    }

    // Determine wallet directory
    std::filesystem::path walletDir;
    if (!m_config.walletDir.empty()) {
        walletDir = m_config.walletDir;
    } else {
        walletDir = m_config.datadir / "wallets";
    }

    // Create wallet directory if it doesn't exist
    std::error_code ec;
    std::filesystem::create_directories(walletDir, ec);
    if (ec) {
        error = "Failed to create wallet directory: " + ec.message();
        return false;
    }

    // Create wallet manager if needed
    if (!m_walletManager) {
        m_walletManager = std::make_unique<wallet::WalletManager>();
        m_walletManager->SetNetwork(m_config.network);
    }

    // Create the wallet
    std::filesystem::path walletPath = walletDir / "default";
    wallet::WalletError err = m_walletManager->Create(walletPath.string(), mnemonic);
    if (err != wallet::WalletError::OK) {
        error = "Failed to create wallet: error " + std::to_string(static_cast<int>(err));
        m_walletManager.reset();
        return false;
    }

    LOG_INFO(logging::Category::WALLET, "Created new wallet at " + walletPath.string());
    // Note: mnemonic is returned to caller, NOT logged for security

    // Set up wallet RPC context
    m_walletCtx.manager = m_walletManager.get();
    m_walletCtx.walletdb = m_walletManager->GetDatabase();
    m_walletCtx.utxoset = &m_walletManager->GetUTXOSet();
    m_walletCtx.getChainHeight = [this]() -> int {
        if (m_chainState && m_chainState->ActiveTip()) {
            return m_chainState->ActiveTip()->nHeight;
        }
        return 0;
    };
    m_walletCtx.getChangeAddress = [this]() -> wallet::CTxDestination {
        if (m_walletManager) {
            std::string addr = m_walletManager->GetNewChangeAddress();
            auto dest = wallet::WalletManager::ParseAddress(addr);
            if (dest) return *dest;
        }
        return wallet::CKeyID{};
    };

    // Set RPC wallet context
    rpc::SetWalletContext(&m_walletCtx);

    // Wire wallet manager to explorer (for faucet functionality)
    if (m_explorer && m_walletManager) {
        m_explorer->SetWalletManager(m_walletManager.get());
    }

    // Register wallet for block notifications
    RegisterBlockConnected([this](const CBlock& block, int height) {
        if (m_walletManager) {
            m_walletManager->BlockConnected(block, height);
        }
    });

    RegisterBlockDisconnected([this](const CBlock& block, int height) {
        if (m_walletManager) {
            m_walletManager->BlockDisconnected(height, block.GetHash());
        }
    });

    // Register for mempool notifications
    RegisterTransactionAdded([this](const CTransactionRef& tx) {
        if (m_walletManager) {
            m_walletManager->TransactionAddedToMempool(tx);
        }
    });

    LOG_INFO(logging::Category::WALLET, "Wallet created and initialized");
    return true;
}

bool Node::InitExplorer() {
    if (!m_config.enableExplorer) {
        return true;  // Explorer disabled, nothing to do
    }

    m_explorer = std::make_unique<explorer::Explorer>();

    explorer::ExplorerConfig config;
    config.http_port = m_config.explorerPort;
    config.bind_address = m_config.explorerBindAddress;
    config.enable_websocket = false;  // WebSocket on separate port if needed

    // Set chain type for faucet network detection
    config.chain_type = m_config.network;

    // Enable faucet on testnet/signet if configured
    if (m_config.network == net::ChainType::TESTNET || m_config.network == net::ChainType::SIGNET) {
        auto& cfg = util::GetConfig();
        config.faucet_enabled = cfg.GetBool("faucet", true);  // Default enabled on testnet/signet
        config.faucet_amount = static_cast<CAmount>(cfg.GetInt("faucetamount", 100)) * COIN;
        config.faucet_cooldown_hours = cfg.GetInt("faucetcooldown", 24);
    }

    // Create aliased shared_ptrs that reference Node-owned objects
    // Using no-op deleters since Node owns these objects
    auto chainstatePtr = std::shared_ptr<storage::ChainStateManager>(
        m_chainState.get(), [](storage::ChainStateManager*) {});
    auto mempoolPtr = std::shared_ptr<mempool::Mempool>(
        m_mempool.get(), [](mempool::Mempool*) {});

    if (!m_explorer->Initialize(config, chainstatePtr, nullptr, mempoolPtr)) {
        std::cerr << "[EXPLORER] Failed to initialize block explorer" << std::endl;
        m_explorer.reset();
        return false;
    }

    if (!m_explorer->Start()) {
        std::cerr << "[EXPLORER] Failed to start block explorer server" << std::endl;
        m_explorer.reset();
        return false;
    }

    // Wire wallet manager for faucet
    if (m_walletManager) {
        m_explorer->SetWalletManager(m_walletManager.get());
    }

    std::cout << "[EXPLORER] Block explorer started on " << m_config.explorerBindAddress
              << ":" << m_config.explorerPort << std::endl;
    return true;
}

void Node::ShutdownExplorer() {
    if (m_explorer) {
        m_explorer->Stop();
        m_explorer.reset();
        std::cout << "[EXPLORER] Block explorer stopped" << std::endl;
    }
}

bool Node::InitMetrics() {
    if (!m_config.enableMetrics) {
        return true;  // Metrics disabled, nothing to do
    }

    m_metricsServer = std::make_unique<metrics::MetricsServer>();

    metrics::MetricsConfig config;
    config.enabled = true;
    config.port = m_config.metricsPort;
    config.bind_address = m_config.metricsBindAddress;

    if (!m_metricsServer->Start(config, *this)) {
        LOG_ERROR(logging::Category::NET, "Failed to start metrics server");
        m_metricsServer.reset();
        return false;
    }

    LOG_INFO(logging::Category::NET, "Prometheus metrics server started on " +
             m_config.metricsBindAddress + ":" + std::to_string(m_config.metricsPort));
    std::cout << "[METRICS] Prometheus metrics server started on "
              << m_config.metricsBindAddress << ":" << m_config.metricsPort << std::endl;
    return true;
}

void Node::ShutdownMetrics() {
    if (m_metricsServer) {
        m_metricsServer->Stop();
        m_metricsServer.reset();
        LOG_INFO(logging::Category::NET, "Prometheus metrics server stopped");
    }
}

bool Node::InitLightning() {
    // Check if wallet is available
    auto* walletCtx = rpc::GetWalletContext();

    // Create Lightning node
    m_lightningNode = std::make_unique<lightning::LightningNode>();

    // Configure Lightning
    lightning::LightningNodeConfig lnConfig;
    lnConfig.data_dir = m_config.datadir.string();
    lnConfig.listen_port = m_config.lightningPort;
    lnConfig.alias = m_config.lightningAlias;
    lnConfig.enable_autopilot = m_config.lightningAutopilot;

    // Network-specific configuration
    if (m_config.network == net::ChainType::TESTNET) {
        lnConfig.listen_port = m_config.lightningPort + 10000;  // 12216 for testnet
    }

    // Get wallet manager if available (optional for Lightning)
    wallet::WalletManager* walletManager = nullptr;
    if (walletCtx && walletCtx->HasManager()) {
        walletManager = walletCtx->manager;
    }

    // Initialize Lightning node (wallet is optional)
    if (!m_lightningNode->Initialize(lnConfig, walletManager)) {
        LOG_WARNING(logging::Category::NET, "Lightning: Failed to initialize Lightning node");
        m_lightningNode.reset();
        return false;
    }

    // Set broadcast callback for Lightning to relay transactions
    m_lightningNode->SetBroadcastCallback([this](const CTransaction& tx) -> bool {
        std::string error;
        CTransactionRef txRef = std::make_shared<const CTransaction>(tx);
        return this->AcceptAndRelayTransaction(txRef, error);
    });

    // Register Lightning RPC commands context
    rpc::SetLightningNode(m_lightningNode.get());

    std::string msg = "Lightning: Node initialized (port " + std::to_string(lnConfig.listen_port) + ")";
    if (!walletManager) {
        msg += " (standalone mode, no wallet)";
    }
    LOG_INFO(logging::Category::NET, msg);
    return true;
}

void Node::ShutdownLightning() {
    if (m_lightningNode) {
        m_lightningNode->Stop();
        m_lightningNode.reset();
        rpc::SetLightningNode(nullptr);
        LOG_INFO(logging::Category::NET, "Lightning: Node shutdown");
    }
}

bool Node::InitREST() {
    if (!m_config.enableRest) {
        return true;
    }

    m_restServer = std::make_unique<rest::RESTServer>();

    rest::RESTConfig restConfig;
    restConfig.bindAddress = m_config.restBindAddress;
    restConfig.port = m_config.restPort;

    if (!m_restServer->Start(restConfig, *this)) {
        LOG_ERROR(logging::Category::NET, "Failed to start REST server");
        m_restServer.reset();
        return false;
    }

    LOG_INFO(logging::Category::NET,
        logging::FormatLogMessage("REST server started on %s:%u",
            m_config.restBindAddress.c_str(), m_config.restPort));
    return true;
}

void Node::ShutdownREST() {
    if (m_restServer) {
        m_restServer->Stop();
        m_restServer.reset();
        LOG_INFO(logging::Category::NET, "REST server stopped");
    }
}

bool Node::InitZMQ() {
#ifdef USE_ZMQ
    m_zmqNotifier = zmq_notify::CZMQNotificationInterface::Create();
    if (m_zmqNotifier) {
        if (!m_zmqNotifier->Initialize()) {
            LOG_ERROR(logging::Category::NET, "Failed to initialize ZMQ notifications");
            m_zmqNotifier.reset();
            return false;
        }
        LOG_INFO(logging::Category::NET, "ZMQ notification interface initialized");

        // Register block/tx callbacks to forward events to ZMQ
        RegisterBlockConnected([this](const CBlock& block, int height) {
            if (m_zmqNotifier) m_zmqNotifier->BlockConnected(block, height);
        });
        RegisterBlockDisconnected([this](const CBlock& block, int height) {
            if (m_zmqNotifier) m_zmqNotifier->BlockDisconnected(block, height);
        });
        RegisterTransactionAdded([this](const CTransactionRef& tx) {
            if (m_zmqNotifier) m_zmqNotifier->TransactionAddedToMempool(tx);
        });
    }
#endif
    return true;
}

void Node::ShutdownZMQ() {
#ifdef USE_ZMQ
    if (m_zmqNotifier) {
        m_zmqNotifier->Shutdown();
        m_zmqNotifier.reset();
        LOG_INFO(logging::Category::NET, "ZMQ notification interface shutdown");
    }
#endif
}

bool Node::WriteCookieFile() {
    // Security: m_config.datadir is validated and canonicalized in Initialize()
    // (lines 61-75) - requires absolute path, canonicalizes, and fails if invalid
    // CodeQL cpp/path-injection: validated above
    m_cookiePath = m_config.datadir / ".cookie";

    // CodeQL cpp/cleartext-storage-file: RPC cookie protected by 0600 permissions (standard cryptocurrency node auth)
    std::ofstream cookieFile(m_cookiePath);
    if (!cookieFile) {
        return false;
    }

    // Security: RPC cookie authentication uses filesystem permissions (0600) for protection,
    // not encryption. This is the standard model for cryptocurrency nodes.
    // The cookie is a random session token, not user credentials - encrypting it would require
    // storing a key somewhere, providing no additional security benefit.
    // codeql[cpp/cleartext-storage-file] - False positive: protected by filesystem permissions
    cookieFile << m_rpcCookieUser << ":" << m_rpcCookiePassword;
    cookieFile.close();

    // Set restrictive permissions (owner read/write only)
#ifndef _WIN32
    if (chmod(m_cookiePath.c_str(), 0600) != 0) {
        // Failed to set secure permissions - remove cookie file and fail
        std::filesystem::remove(m_cookiePath);
        return false;
    }
#endif

    return true;
}

void Node::DeleteCookieFile() {
    if (!m_cookiePath.empty() && std::filesystem::exists(m_cookiePath)) {
        std::filesystem::remove(m_cookiePath);
    }
}

bool Node::Start() {
    if (m_state.load() != NodeState::INITIALIZING) {
        return false;
    }

    // Initialize net processing
    if (m_netProcessing && !m_netProcessing->Initialize()) {
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Start connection manager
    if (!m_connman || !m_connman->Start()) {
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    // Start message processing thread
    m_stopRequested.store(false);
    m_messageThread = std::thread(&Node::MessageProcessingLoop, this);

    // Start message worker threads (2 additional threads for parallel processing)
    constexpr size_t NUM_MESSAGE_WORKERS = 2;
    for (size_t i = 0; i < NUM_MESSAGE_WORKERS; ++i) {
        m_messageWorkers.emplace_back(&Node::MessageWorkerLoop, this);
    }

    // Start Lightning Network node if enabled
    if (m_lightningNode && !m_lightningNode->Start()) {
        m_state.store(NodeState::SHUTDOWN);
        return false;
    }

    m_state.store(NodeState::RUNNING);

    // Immediately try to establish outbound connections
    if (m_connman && m_connman->NeedsMoreOutbound()) {
        m_connman->MaintainOutboundConnections();
    }

    // Re-broadcast mempool transactions loaded from disk
    // This ensures transactions that were pending when we last shut down
    // get propagated to the network when we come back online
    if (m_netProcessing && m_mempool && m_mempool->Size() > 0) {
        auto mempoolTxs = m_mempool->GetAllTxIds();
        if (!mempoolTxs.empty()) {
            LOG_INFO(logging::Category::NET, "Re-broadcasting " + std::to_string(mempoolTxs.size()) +
                " mempool transactions from previous session");
            for (const auto& txid : mempoolTxs) {
                m_netProcessing->RelayTransaction(txid, 0);
            }
        }
    }

    return true;
}

void Node::Stop() {
    if (m_state.load() != NodeState::RUNNING) {
        return;
    }

    m_state.store(NodeState::SHUTTING_DOWN);
    m_stopRequested.store(true);

    // Ensure mempool transactions are relayed to at least 2 peers before shutdown
    // This prevents transactions from being "stuck" on a single node
    if (m_netProcessing && m_mempool && m_mempool->Size() > 0) {
        LOG_INFO(logging::Category::NET, "Graceful shutdown: Ensuring mempool transactions are propagated...");
        size_t failed = m_netProcessing->EnsureMempoolRelayed(std::chrono::seconds(30));
        if (failed > 0) {
            LOG_WARNING(logging::Category::NET, "Graceful shutdown: " + std::to_string(failed) +
                " transactions could not be fully relayed");
        }
    }

    // Stop connection manager (sends GOODBYE to all peers)
    if (m_connman) {
        m_connman->Stop();
    }

    // Wait for message worker threads
    for (auto& worker : m_messageWorkers) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    m_messageWorkers.clear();

    // Wait for message thread
    if (m_messageThread.joinable()) {
        m_messageThread.join();
    }

    // Shutdown net processing
    if (m_netProcessing) {
        m_netProcessing->Shutdown();
    }
}

void Node::Shutdown() {
    Stop();

    // Shutdown coin stats index before chain state flush
    if (m_coinstatsindex_enabled) {
        auto* coinStatsIndex = indexing::GetCoinStatsIndex();
        if (coinStatsIndex) {
            coinStatsIndex->Stop();
        }
        indexing::DestroyCoinStatsIndex();
        m_coinstatsindex_enabled = false;
        LOG_INFO(logging::Category::DB, "Coin stats index shutdown");
    }

    // Shutdown ZMQ before REST (ZMQ may reference block/tx data)
    ShutdownZMQ();

    // Shutdown REST server
    ShutdownREST();

    // Shutdown Lightning Network
    ShutdownLightning();

    // Shutdown metrics server
    ShutdownMetrics();

    // Shutdown explorer
    ShutdownExplorer();

    // Shutdown institutional modules
    ShutdownInstitutional();

    // Shutdown wallet (before RPC so wallet context is cleared properly)
    ShutdownWallet();

    // Shutdown RPC (before clearing context pointers)
    ShutdownRPC();

    // Shutdown sync manager
    if (m_syncManager) {
        m_syncManager->Shutdown();
    }

    // Save fee estimation data before mempool save
    if (m_feeEstimator) {
        auto feePath = policy::CBlockPolicyEstimator::GetDefaultPath(m_config.datadir);
        if (m_feeEstimator->Write(feePath)) {
            LOG_INFO(logging::Category::WALLET, "Fee estimation data saved");
        } else {
            LOG_ERROR(logging::Category::WALLET, "Failed to save fee estimation data");
        }
    }

    // Save mempool to disk before clearing
    if (m_mempool && util::GetConfig().GetBool("persistmempool", true)) {
        auto mempoolPath = mempool::Mempool::GetDefaultPath(m_config.datadir);
        if (m_mempool->Size() > 0) {
            m_mempool->SaveToDisk(mempoolPath);
        }
    }

    // Save bans to disk
    if (m_banman && m_bandb) {
        auto bans = m_banman->GetBanned();
        if (!bans.empty()) {
            m_bandb->Write(bans);
            LogNet(logging::Level::INFO, "Saved " + std::to_string(bans.size()) + " bans to banlist.json");
        }
    }

    // Flush chain state
    if (m_chainState) {
        m_chainState->Flush();
        m_chainState->Shutdown();
    }

    // Shutdown PoW
    mining::ShutdownPoW();

    // Shutdown crypto
    crypto::Shutdown();

    m_chainState.reset();
    m_mempool.reset();
    m_netProcessing.reset();
    m_connman.reset();
    m_banman.reset();
    m_bandb.reset();
    m_syncManager.reset();

    m_state.store(NodeState::SHUTDOWN);
}

NodeStats Node::GetStats() const {
    NodeStats stats;

    if (m_chainState) {
        const auto* tip = m_chainState->ActiveTip();
        if (tip) {
            stats.chainHeight = tip->nHeight;
            stats.bestBlockHash = tip->GetBlockHash();
            stats.bestBlockTime = tip->GetBlockTime();
        }
    }

    if (m_connman) {
        stats.connectionCount = m_connman->GetPeerCount();
        stats.outboundCount = m_connman->GetOutboundCount();
        stats.inboundCount = stats.connectionCount > stats.outboundCount
                           ? stats.connectionCount - stats.outboundCount
                           : 0;
    }

    if (m_mempool) {
        stats.mempoolSize = m_mempool->Size();
        stats.mempoolBytes = m_mempool->Bytes();
    }

    if (m_syncManager) {
        auto progress = m_syncManager->GetProgress();
        stats.isSyncing = progress.state != blocksync::SyncState::COMPLETE &&
                          progress.state != blocksync::SyncState::IDLE;
        stats.syncProgress = progress.progress;
    }

    return stats;
}

bool Node::AcceptTransaction(const CTransactionRef& tx, std::string& error) {
    if (!m_mempool) {
        error = "Mempool not initialized";
        return false;
    }

    // Validate transaction
    TxValidationState state;
    if (!CheckTransaction(*tx, state)) {
        error = state.ToString();
        return false;
    }

    // Calculate fee from UTXO set: fee = sum(inputs) - sum(outputs)
    CAmount inputValue = 0;
    CAmount outputValue = 0;
    uint32_t height = m_chainState ? m_chainState->ActiveHeight() : 0;
    bool allInputsResolved = true;

    // Skip fee calculation for coinbase (no inputs to look up)
    if (!tx->IsCoinBase() && m_chainState) {
        const auto& utxoSet = m_chainState->GetUTXOSet();

        // Sum input values from UTXO set and mempool
        for (const auto& txin : tx->vin) {
            auto coin = utxoSet.GetCoin(txin.prevout);
            if (coin) {
                // SECURITY: Check for overflow before adding
                if (inputValue > std::numeric_limits<CAmount>::max() - coin->out.nValue) {
                    error = "Input value overflow";
                    return false;
                }
                inputValue += coin->out.nValue;
            } else {
                // Input not in UTXO set - check if parent is in mempool
                auto parentTx = m_mempool->Get(txin.prevout.hash);
                if (parentTx && txin.prevout.n < parentTx->vout.size()) {
                    // Parent is in mempool - use its output value
                    CAmount parentOutputValue = parentTx->vout[txin.prevout.n].nValue;
                    if (inputValue > std::numeric_limits<CAmount>::max() - parentOutputValue) {
                        error = "Input value overflow";
                        return false;
                    }
                    inputValue += parentOutputValue;
                } else {
                    // Input not found in UTXO set or mempool
                    // SECURITY: Track that we couldn't resolve all inputs
                    // This prevents fee bypass attacks
                    allInputsResolved = false;
                }
            }
        }
    }

    // Sum output values with overflow check
    for (const auto& txout : tx->vout) {
        if (outputValue > std::numeric_limits<CAmount>::max() - txout.nValue) {
            error = "Output value overflow";
            return false;
        }
        outputValue += txout.nValue;
    }

    // Fee = inputs - outputs (if inputs are known)
    CAmount fee = 0;
    if (allInputsResolved && inputValue >= outputValue) {
        fee = inputValue - outputValue;
    } else if (!allInputsResolved) {
        // SECURITY: If inputs can't be resolved, reject the transaction
        // rather than accepting it with fee=0 (which could bypass fee requirements)
        error = "Cannot determine fee: some inputs not found";
        return false;
    }

    // Add to mempool
    LOG_INFO(logging::Category::WALLET, "AcceptTransaction: AddTx");
    if (!m_mempool->AddTx(tx, fee, height)) {
        error = "Failed to add to mempool";
        return false;
    }

    // Track in fee estimator
    if (m_feeEstimator) {
        size_t txSize = ::GetSerializeSize(*tx);
        double feeRate = (txSize > 0)
            ? static_cast<double>(fee) / static_cast<double>(txSize) : 0.0;

        policy::TxFeeInfo feeInfo;
        feeInfo.hash = tx->GetHash();
        feeInfo.feeRate = feeRate;
        feeInfo.entryHeight = static_cast<int64_t>(height);
        m_feeEstimator->processTransaction(feeInfo, fee > 0);
    }

    // Notify callbacks
    OnTransactionAdded(tx);

    return true;
}

bool Node::AcceptAndRelayTransaction(const CTransactionRef& tx, std::string& error) {
    // First accept to mempool
    if (!AcceptTransaction(tx, error)) {
        return false;
    }

    // Then relay to peers
    RelayTransaction(tx->GetHash());

    return true;
}

void Node::RelayTransaction(const uint256& txid) {
    if (m_netProcessing) {
        m_netProcessing->RelayTransaction(txid, 0);  // 0 = don't exclude any peer
    }
}

size_t Node::ResendWalletTransactions(const std::vector<CTransactionRef>& txs) {
    // Per BIP guidance: don't rebroadcast during Initial Block Download.
    // During IBD, the wallet may contain transactions from an outdated chain
    // state. Rebroadcasting these could spam the network with stale or
    // conflicting transactions. Wait until sync completes.
    if (blocksync::IsInitialBlockDownload()) {
        return 0;
    }

    if (!m_mempool || !m_netProcessing) {
        return 0;
    }

    size_t rebroadcast_count = 0;

    for (const auto& tx : txs) {
        if (!tx) continue;

        const uint256& txid = tx->GetHash();

        // Check if transaction is already in mempool
        if (m_mempool->Exists(txid)) {
            // Already in mempool, just relay
            RelayTransaction(txid);
            ++rebroadcast_count;
        } else {
            // Try to add to mempool and relay
            std::string error;
            if (AcceptAndRelayTransaction(tx, error)) {
                ++rebroadcast_count;
            }
            // If it fails (e.g., inputs spent), silently skip
        }
    }

    return rebroadcast_count;
}

bool Node::SubmitBlock(const std::shared_ptr<const CBlock>& block, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    // Validate block
    BlockValidationState state;
    if (!CheckBlock(*block, state, m_params)) {
        error = state.ToString();
        return false;
    }

    // Accept block
    storage::CBlockIndex* pindex = nullptr;
    if (!m_chainState->AcceptBlock(block, &pindex)) {
        error = "Failed to accept block";
        return false;
    }

    // Activate best chain (using our new reorg-aware version)
    if (!ActivateBestChain(pindex)) {
        error = "Failed to activate best chain";
        return false;
    }

    return true;
}

bool Node::GetBlockByHeight(int height, CBlock& block) const {
    if (!m_chainState) {
        return false;
    }

    // Get the block index at the specified height
    auto* pindex = m_chainState->ActiveChain()[height];
    if (!pindex) {
        return false;
    }

    // Read the block from disk
    return m_chainState->GetBlockStore().ReadBlock(pindex->location, block);
}

bool Node::GetBlock(const uint256& hash, CBlock& block) const {
    if (!m_chainState) {
        return false;
    }

    // Look up the block index by hash
    auto* pindex = m_chainState->GetBlockIndex(hash);
    if (!pindex) {
        return false;
    }

    // Read the block from disk
    return m_chainState->GetBlockStore().ReadBlock(pindex->location, block);
}

uint256 Node::GetBlockHash(int height) const {
    if (!m_chainState) {
        return uint256();
    }

    // Get the block index at the specified height
    auto* pindex = m_chainState->ActiveChain()[height];
    if (!pindex) {
        return uint256();
    }

    return pindex->GetBlockHash();
}

// ============================================================================
// Reorg Handling Implementation
// ============================================================================

bool Node::DisconnectBlock(const CBlock& block, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    auto* tip = m_chainState->ActiveTip();
    if (!tip) {
        error = "No active tip";
        return false;
    }

    // Verify this is the current tip
    if (block.GetHash() != tip->GetBlockHash()) {
        error = "Block is not the current tip";
        return false;
    }

    // Can't disconnect genesis
    if (tip->nHeight == 0) {
        error = "Cannot disconnect genesis block";
        return false;
    }

    // Read undo data
    storage::BlockUndo undo;
    if (!m_chainState->GetBlockStore().ReadUndo(tip->GetBlockHash(), undo)) {
        error = "Failed to read undo data";
        return false;
    }

    // SECURITY: Validate undo data structure before processing
    // Count non-coinbase transactions that need undo data
    size_t nonCoinbaseTxCount = 0;
    for (size_t i = 0; i < block.vtx.size(); ++i) {
        if (!block.vtx[i]->IsCoinBase()) {
            ++nonCoinbaseTxCount;
        }
    }

    // Undo data should have entries for all non-coinbase transactions
    // (coinbase at index 0 has no inputs to undo)
    if (undo.vtxundo.size() < nonCoinbaseTxCount) {
        error = "Undo data incomplete: expected " + std::to_string(nonCoinbaseTxCount) +
                " entries, got " + std::to_string(undo.vtxundo.size());
        return false;
    }

    // Undo the UTXO changes
    auto& utxoSet = m_chainState->GetUTXOSet();

    // Process transactions in reverse order
    for (int i = static_cast<int>(block.vtx.size()) - 1; i >= 0; --i) {
        const CTransaction& tx = *block.vtx[i];

        // Remove outputs added by this transaction
        for (uint32_t j = 0; j < tx.vout.size(); ++j) {
            COutPoint outpoint(tx.GetHash(), j);
            utxoSet.SpendCoin(outpoint);
        }

        // Restore inputs spent by this transaction (except coinbase)
        if (!tx.IsCoinBase() && i < static_cast<int>(undo.vtxundo.size())) {
            // SECURITY: Validate undo data size before deserialization
            // Each coin should be at least a few bytes (height + CTxOut)
            const auto& undoData = undo.vtxundo[i];
            if (undoData.empty() && !tx.vin.empty()) {
                error = "Undo data for tx " + std::to_string(i) + " is empty but tx has " +
                        std::to_string(tx.vin.size()) + " inputs";
                return false;
            }

            try {
                // Deserialize spent coins from undo data
                DataStream ss(undoData);
                for (size_t j = 0; j < tx.vin.size(); ++j) {
                    // Check if stream has data remaining
                    if (ss.empty()) {
                        error = "Undo data truncated for tx " + std::to_string(i) +
                                " at input " + std::to_string(j);
                        return false;
                    }
                    storage::Coin coin;
                    ss >> coin;
                    utxoSet.AddCoin(tx.vin[j].prevout, std::move(coin), true);
                }
            } catch (const std::exception& e) {
                error = "Failed to deserialize undo data for tx " + std::to_string(i) +
                        ": " + e.what();
                return false;
            }
        }
    }

    // Update chain tip
    m_chainState->ActiveChain().SetTip(tip->pprev);
    utxoSet.SetBestBlock(tip->pprev ? tip->pprev->GetBlockHash() : uint256());

    // Return transactions to mempool
    ReturnTransactionsToMempool(block);

    // Update fork protection
    if (tip->pprev) {
        m_forkProtection.UpdateTip(tip->pprev->GetBlockHash(),
                                    tip->pprev->nHeight,
                                    tip->pprev->GetBlockTime());

        // Update IBD state
        blocksync::GetIBDState().UpdateTip(tip->pprev->nHeight,
                                           tip->pprev->GetBlockTime(),
                                           uint256());
    }

    // Notify callbacks
    OnBlockDisconnected(block, tip->nHeight);

    return true;
}

bool Node::ReconnectBlock(const CBlock& block, storage::CBlockIndex* pindex, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    if (!pindex) {
        error = "Null block index";
        return false;
    }

    auto* tip = m_chainState->ActiveTip();

    // Verify parent is current tip (or we're connecting to genesis)
    if (tip && pindex->pprev != tip) {
        error = "Block parent is not the current tip";
        return false;
    }

    // Validate block
    BlockValidationState state;
    if (!CheckBlock(block, state, m_params)) {
        error = state.ToString();
        return false;
    }

    auto& utxoSet = m_chainState->GetUTXOSet();

    // Build undo data and apply UTXO changes
    storage::BlockUndo undo;
    undo.vtxundo.resize(block.vtx.size());

    for (size_t i = 0; i < block.vtx.size(); ++i) {
        const CTransaction& tx = *block.vtx[i];

        // Spend inputs (except for coinbase)
        if (!tx.IsCoinBase()) {
            DataStream ss;
            for (const CTxIn& txin : tx.vin) {
                storage::Coin coin;
                if (!utxoSet.SpendCoin(txin.prevout, coin)) {
                    error = "Input not found in UTXO set";
                    return false;
                }
                ss << coin;
            }
            undo.vtxundo[i] = std::vector<uint8_t>(ss.begin(), ss.end());
        }

        // Add outputs
        utxoSet.AddCoins(tx, pindex->nHeight);
    }

    // Write undo data
    if (!m_chainState->GetBlockStore().WriteUndo(pindex->GetBlockHash(), undo)) {
        error = "Failed to write undo data";
        return false;
    }

    // Mark block as having undo data
    pindex->nStatus |= storage::BlockStatus::BLOCK_HAVE_UNDO;

    // Update chain tip
    m_chainState->ActiveChain().SetTip(pindex);
    utxoSet.SetBestBlock(pindex->GetBlockHash());

    // Remove transactions from mempool
    RemoveTransactionsFromMempool(block);

    // Update fork protection
    m_forkProtection.UpdateTip(pindex->GetBlockHash(),
                                pindex->nHeight,
                                pindex->GetBlockTime());

    // Update IBD state
    blocksync::GetIBDState().UpdateTip(pindex->nHeight,
                                       pindex->GetBlockTime(),
                                       uint256());
    // Mark headers synced since we have the block
    blocksync::GetIBDState().SetHeadersSynced(true);

    // Notify callbacks
    OnBlockConnected(block, pindex->nHeight);

    return true;
}

storage::CBlockIndex* Node::FindBestTip() const {
    if (!m_chainState) {
        return nullptr;
    }

    storage::CBlockIndex* pindexBest = nullptr;

    for (auto* pindex : m_chainState->GetAllBlockIndexes()) {
        // Skip invalid blocks
        if (storage::HasFlag(pindex->nStatus, storage::BlockStatus::FAILED_VALID) ||
            storage::HasFlag(pindex->nStatus, storage::BlockStatus::FAILED_CHILD)) {
            continue;
        }

        // Skip explicitly invalidated blocks
        {
            std::lock_guard<std::mutex> lock(m_invalidatedMutex);
            if (m_invalidatedBlocks.count(pindex->GetBlockHash())) {
                continue;
            }
        }

        // Must have valid transactions and data
        if (!pindex->IsValid(storage::BlockStatus::VALID_TRANSACTIONS) ||
            !pindex->HasData()) {
            continue;
        }

        // Check checkpoints
        if (!m_forkProtection.CheckAgainstCheckpoints(pindex->GetBlockHash(),
                                                       pindex->nHeight)) {
            continue;
        }

        // Track best by chain work
        if (!pindexBest || pindex->nChainWork > pindexBest->nChainWork) {
            pindexBest = pindex;
        }
    }

    return pindexBest;
}

bool Node::ActivateBestChain(storage::CBlockIndex* pindexNewTip) {
    if (!m_chainState) {
        return false;
    }

    // SECURITY: Acquire exclusive reorg lock to prevent concurrent access during chain tip changes
    std::unique_lock<std::shared_mutex> reorg_lock(m_reorg_mutex);

    // Find best tip if not provided
    storage::CBlockIndex* pindexBest = pindexNewTip;
    if (!pindexBest) {
        pindexBest = FindBestTip();
    }

    if (!pindexBest) {
        return true;  // No valid tip found, stay at current
    }

    auto* currentTip = m_chainState->ActiveTip();

    // Already at best tip
    if (currentTip == pindexBest) {
        return true;
    }

    // Find fork point
    storage::CBlockIndex* pindexFork = m_chainState->ActiveChain().FindFork(pindexBest);

    // Calculate reorg depth
    int32_t currentHeight = currentTip ? currentTip->nHeight : -1;
    int32_t forkHeight = pindexFork ? pindexFork->nHeight : -1;
    int32_t reorgDepth = currentHeight - forkHeight;

    // Validate reorg with fork protection
    if (currentTip && reorgDepth > 0) {
        consensus::ForkResult result = m_forkProtection.ValidateReorg(
            currentTip->GetBlockHash(), currentHeight,
            pindexBest->GetBlockHash(), pindexBest->nHeight,
            forkHeight);

        if (result == consensus::ForkResult::DEEP_REORG_REJECTED ||
            result == consensus::ForkResult::CHECKPOINT_VIOLATION) {
            // Reorg rejected
            return false;
        }
    }

    // Collect blocks to disconnect (from tip down to fork)
    std::vector<storage::CBlockIndex*> toDisconnect;
    for (auto* pindex = currentTip; pindex && pindex != pindexFork; pindex = pindex->pprev) {
        toDisconnect.push_back(pindex);
    }

    // Collect blocks to connect (from fork up to new tip)
    std::vector<storage::CBlockIndex*> toConnect;
    for (auto* pindex = pindexBest; pindex && pindex != pindexFork; pindex = pindex->pprev) {
        toConnect.push_back(pindex);
    }
    std::reverse(toConnect.begin(), toConnect.end());

    // Disconnect blocks
    for (auto* pindex : toDisconnect) {
        CBlock block;
        if (!m_chainState->GetBlockStore().ReadBlock(pindex->location, block)) {
            return false;
        }

        std::string error;
        if (!DisconnectBlock(block, error)) {
            return false;
        }
    }

    // Connect blocks
    for (auto* pindex : toConnect) {
        CBlock block;
        if (!m_chainState->GetBlockStore().ReadBlock(pindex->location, block)) {
            return false;
        }

        std::string error;
        if (!ReconnectBlock(block, pindex, error)) {
            // Failed to connect - invalidate this block
            pindex->nStatus |= storage::BlockStatus::FAILED_VALID;
            return false;
        }
    }

    // Notify fork protection of completed reorg
    if (!toDisconnect.empty()) {
        m_forkProtection.NotifyReorg(
            toDisconnect.front()->GetBlockHash(),
            toDisconnect.front()->nHeight,
            pindexBest->GetBlockHash(),
            pindexBest->nHeight,
            forkHeight);
    }

    // Notify GBT longpoll waiters that the tip changed
    m_miningCtx.NotifyTipChanged();

    return true;
}

bool Node::InvalidateBlock(const uint256& hash, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    // SECURITY: Rate limit InvalidateBlock to prevent DoS (max 1 per minute)
    {
        std::lock_guard<std::mutex> rateLock(m_invalidateRateMutex);
        auto now = std::chrono::steady_clock::now();
        if (m_lastInvalidateTime != std::chrono::steady_clock::time_point{} &&
            now - m_lastInvalidateTime < INVALIDATE_RATE_LIMIT) {
            error = "Rate limited: InvalidateBlock can only be called once per minute";
            return false;
        }
        m_lastInvalidateTime = now;
    }

    // SECURITY: Acquire exclusive reorg lock
    std::unique_lock<std::shared_mutex> reorg_lock(m_reorg_mutex);

    auto* pindex = m_chainState->GetBlockIndex(hash);
    if (!pindex) {
        error = "Block not found";
        return false;
    }

    // Can't invalidate genesis
    if (pindex->nHeight == 0) {
        error = "Cannot invalidate genesis block";
        return false;
    }

    // Mark as invalid
    {
        std::lock_guard<std::mutex> lock(m_invalidatedMutex);
        m_invalidatedBlocks.insert(hash);
    }

    // Mark status
    pindex->nStatus |= storage::BlockStatus::FAILED_VALID;

    // Mark all descendants as having failed parent
    for (auto* pdesc : m_chainState->GetAllBlockIndexes()) {
        // Check if pdesc is a descendant of pindex
        auto* pcheck = pdesc;
        while (pcheck && pcheck->nHeight > pindex->nHeight) {
            pcheck = pcheck->pprev;
        }
        if (pcheck == pindex) {
            pdesc->nStatus |= storage::BlockStatus::FAILED_CHILD;
        }
    }

    // If invalidated block is in active chain, we need to reorg
    if (m_chainState->ActiveChain().Contains(pindex)) {
        // Disconnect back to the invalidated block's parent
        while (m_chainState->ActiveTip() != pindex->pprev) {
            auto* tip = m_chainState->ActiveTip();
            if (!tip) break;

            CBlock block;
            if (!m_chainState->GetBlockStore().ReadBlock(tip->location, block)) {
                error = "Failed to read block for disconnect";
                return false;
            }

            if (!DisconnectBlock(block, error)) {
                return false;
            }
        }

        // Now activate the best remaining chain
        if (!ActivateBestChain()) {
            error = "Failed to activate best chain after invalidation";
            return false;
        }
    }

    return true;
}

bool Node::ReconsiderBlock(const uint256& hash, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    auto* pindex = m_chainState->GetBlockIndex(hash);
    if (!pindex) {
        error = "Block not found";
        return false;
    }

    // Remove from invalidated set
    {
        std::lock_guard<std::mutex> lock(m_invalidatedMutex);
        m_invalidatedBlocks.erase(hash);
    }

    // Clear invalid status flags from this block and descendants
    for (auto* pdesc : m_chainState->GetAllBlockIndexes()) {
        // Check if pdesc is this block or a descendant
        auto* pcheck = pdesc;
        while (pcheck && pcheck->nHeight >= pindex->nHeight) {
            if (pcheck == pindex) {
                // Clear failed flags
                uint32_t status = static_cast<uint32_t>(pdesc->nStatus);
                status &= ~static_cast<uint32_t>(storage::BlockStatus::FAILED_VALID);
                status &= ~static_cast<uint32_t>(storage::BlockStatus::FAILED_CHILD);
                pdesc->nStatus = static_cast<storage::BlockStatus>(status);
                break;
            }
            pcheck = pcheck->pprev;
        }
    }

    // Try to activate best chain (may include reconsidered block)
    if (!ActivateBestChain()) {
        error = "Failed to activate best chain after reconsideration";
        return false;
    }

    return true;
}

bool Node::DisconnectTip(std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    auto* tip = m_chainState->ActiveTip();
    if (!tip) {
        error = "No active tip";
        return false;
    }

    CBlock block;
    if (!m_chainState->GetBlockStore().ReadBlock(tip->location, block)) {
        error = "Failed to read block";
        return false;
    }

    return DisconnectBlock(block, error);
}

bool Node::ConnectTip(storage::CBlockIndex* pindexNew, std::string& error) {
    if (!m_chainState) {
        error = "Chain state not initialized";
        return false;
    }

    if (!pindexNew) {
        error = "Null block index";
        return false;
    }

    CBlock block;
    if (!m_chainState->GetBlockStore().ReadBlock(pindexNew->location, block)) {
        error = "Failed to read block";
        return false;
    }

    return ReconnectBlock(block, pindexNew, error);
}

void Node::ReturnTransactionsToMempool(const CBlock& block) {
    if (!m_mempool) return;

    uint32_t currentHeight = m_chainState ? m_chainState->ActiveHeight() : 0;
    const auto* utxoSet = m_chainState ? &m_chainState->GetUTXOSet() : nullptr;

    // Skip coinbase (index 0)
    for (size_t i = 1; i < block.vtx.size(); ++i) {
        const CTransaction& tx = *block.vtx[i];

        // SECURITY: Calculate actual fee from UTXO set instead of using 0.
        // After disconnect, the inputs are restored to UTXO set, so we can
        // compute the correct fee for proper mempool prioritization.
        CAmount fee = 0;
        if (utxoSet) {
            CAmount inputValue = 0;
            CAmount outputValue = 0;
            bool allInputsFound = true;

            for (const auto& txin : tx.vin) {
                auto coin = utxoSet->GetCoin(txin.prevout);
                if (coin) {
                    inputValue += coin->out.nValue;
                } else {
                    // Input not in UTXO set - might be from another tx in same block
                    // Check if parent is in the block itself
                    bool foundInBlock = false;
                    for (size_t j = 1; j < i; ++j) {
                        if (block.vtx[j]->GetHash() == txin.prevout.hash) {
                            if (txin.prevout.n < block.vtx[j]->vout.size()) {
                                inputValue += block.vtx[j]->vout[txin.prevout.n].nValue;
                                foundInBlock = true;
                            }
                            break;
                        }
                    }
                    if (!foundInBlock) {
                        allInputsFound = false;
                        break;
                    }
                }
            }

            for (const auto& txout : tx.vout) {
                outputValue += txout.nValue;
            }

            if (allInputsFound && inputValue >= outputValue) {
                fee = inputValue - outputValue;
            }
        }

        // Add transaction back to mempool with calculated fee
        m_mempool->AddTx(block.vtx[i], fee, currentHeight, true);  // bypass_limits
    }
}

void Node::RemoveTransactionsFromMempool(const CBlock& block) {
    if (!m_mempool) return;
    m_mempool->RemoveForBlock(block.vtx);
}

void Node::MessageProcessingLoop() {
    logging::GetLogger().Info(logging::Category::NET, "node.cpp:MessageProcessingLoop",
        "MessageProcessingLoop thread started");

    while (!m_stopRequested) {
        ProcessMessages();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    logging::GetLogger().Info(logging::Category::NET, "node.cpp:MessageProcessingLoop",
        "MessageProcessingLoop thread exiting");
}

void Node::MessageWorkerLoop() {
    // Worker thread for parallel message processing
    // These threads help handle high-volume message periods (IBD, many peers)
    while (!m_stopRequested) {
        // Periodic maintenance tasks that can be done in parallel
        if (m_netProcessing) {
            // Run periodic orphan expiration and peer state maintenance
            m_netProcessing->PeriodicMaintenance();
        }

        // Process outgoing messages
        if (m_netProcessing) {
            m_netProcessing->SendMessages();
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void Node::ProcessMessages() {
    static int iteration = 0;
    iteration++;
    if (iteration <= 5 || iteration % 100 == 0) {  // Log first 5 iterations and every 100 after
        logging::GetLogger().Info(logging::Category::NET, "node.cpp:ProcessMessages",
            "Loop iteration " + std::to_string(iteration));
    }

    // Check sync state
    if (m_syncManager && m_syncManager->NeedsSync()) {
        m_syncManager->StartSync();
    }

    // Check for stalled downloads
    if (m_syncManager) {
        m_syncManager->CheckStalls();
    }

    // =========================================================================
    // Mesh Network Maintenance - maintain outbound connections
    // =========================================================================
    static auto lastPeerMaintenance = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();

    // Run peer maintenance every 30 seconds
    if (m_connman && std::chrono::duration_cast<std::chrono::seconds>(
            now - lastPeerMaintenance).count() >= 30) {
        lastPeerMaintenance = now;

        // Try to maintain minimum outbound connections
        if (m_connman->NeedsMoreOutbound()) {
            m_connman->MaintainOutboundConnections();
        }
    }
}

void Node::OnBlockConnected(const CBlock& block, int height) {
    // Feed the fee estimator before removing txs from mempool
    if (m_feeEstimator && m_mempool) {
        std::vector<policy::TxFeeInfo> feeEntries;
        for (const auto& tx : block.vtx) {
            if (tx->IsCoinBase()) continue;
            const auto* entry = m_mempool->GetEntry(tx->GetHash());
            if (entry) {
                policy::TxFeeInfo info;
                info.hash = tx->GetHash();
                info.feeRate = entry->GetFeeRate();
                info.entryHeight = static_cast<int64_t>(entry->GetHeight());
                feeEntries.push_back(info);
            }
        }
        m_feeEstimator->processBlock(static_cast<unsigned int>(height), feeEntries);
    }

    // Remove transactions from mempool
    if (m_mempool) {
        m_mempool->RemoveForBlock(block.vtx);
    }

    // Update coin stats index
    if (m_coinstatsindex_enabled) {
        auto* coinStatsIndex = indexing::GetCoinStatsIndex();
        if (coinStatsIndex) {
            coinStatsIndex->BlockConnected(block, height);
        }
    }

    // Notify callbacks
    for (const auto& cb : m_blockConnectedCallbacks) {
        cb(block, height);
    }
}

void Node::OnBlockDisconnected(const CBlock& block, int height) {
    // NOTE: Transactions are already re-added to mempool by DisconnectBlock()
    // via ReturnTransactionsToMempool(), which properly calculates fees.

    // Flush unconfirmed fee estimation data on reorg
    if (m_feeEstimator) {
        m_feeEstimator->FlushUnconfirmed();
    }

    // Rewind coin stats index on reorg
    if (m_coinstatsindex_enabled) {
        auto* coinStatsIndex = indexing::GetCoinStatsIndex();
        if (coinStatsIndex) {
            coinStatsIndex->BlockDisconnected(block, height);
        }
    }

    // Notify callbacks
    for (const auto& cb : m_blockDisconnectedCallbacks) {
        cb(block, height);
    }
}

void Node::OnTransactionAdded(const CTransactionRef& tx) {
    for (const auto& cb : m_txAddedCallbacks) {
        cb(tx);
    }
}

// ============================================================================
// Helper Functions
// ============================================================================

const net::ChainParams& GetNetworkParams(net::ChainType type) {
    return net::GetChainParams(type);
}

Consensus::Params GetConsensusParams(net::ChainType type) {
    switch (type) {
        case net::ChainType::MAINNET:
            return Consensus::MainnetParams();
        case net::ChainType::TESTNET:
            return Consensus::TestnetParams();
        case net::ChainType::REGTEST:
            return Consensus::RegtestParams();
        case net::ChainType::SIGNET:
            return Consensus::SignetParams();
    }
    return Consensus::MainnetParams();
}

std::filesystem::path GetDefaultDataDir(net::ChainType type) {
    std::filesystem::path datadir;

#ifdef _WIN32
    const char* appdata = std::getenv("APPDATA");
    if (appdata) {
        datadir = std::filesystem::path(appdata) / "INTcoin";
    }
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    if (home) {
        datadir = std::filesystem::path(home) / "Library" / "Application Support" / "INTcoin";
    }
#else
    const char* home = std::getenv("HOME");
    if (home) {
        datadir = std::filesystem::path(home) / ".intcoin";
    }
#endif

    // Append network subdirectory
    switch (type) {
        case net::ChainType::TESTNET:
            datadir /= "testnet";
            break;
        case net::ChainType::REGTEST:
            datadir /= "regtest";
            break;
        case net::ChainType::SIGNET:
            datadir /= "signet";
            break;
        default:
            break;
    }

    return datadir;
}

std::string Node::ExecuteRPC(const std::string& method, const std::vector<std::string>& params)
{
    if (!m_config.enableRpc) {
        throw std::runtime_error("RPC not enabled");
    }

    // Build JSON-RPC request
    std::string paramsJson = "[";
    for (size_t i = 0; i < params.size(); ++i) {
        if (i > 0) paramsJson += ",";
        // Try to parse as JSON, otherwise quote as string
        const std::string& p = params[i];
        if (p.empty() || p == "true" || p == "false" || p == "null" ||
            (p[0] >= '0' && p[0] <= '9') || p[0] == '-' ||
            p[0] == '[' || p[0] == '{') {
            paramsJson += p;
        } else {
            paramsJson += "\"" + p + "\"";
        }
    }
    paramsJson += "]";

    std::string requestStr = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"" + method + "\",\"params\":" + paramsJson + "}";

    // Execute via RPC server
    std::string result = rpc::GetRPCServer().ExecuteRequest(requestStr);

    // Parse result to extract just the result field or error
    // Simple parsing - find "result": or "error":
    size_t resultPos = result.find("\"result\":");
    size_t errorPos = result.find("\"error\":");

    if (errorPos != std::string::npos && (resultPos == std::string::npos || errorPos < resultPos)) {
        // Has error - extract error message
        size_t msgPos = result.find("\"message\":", errorPos);
        if (msgPos != std::string::npos) {
            size_t start = result.find('"', msgPos + 10) + 1;
            size_t end = result.find('"', start);
            throw std::runtime_error(result.substr(start, end - start));
        }
        throw std::runtime_error("RPC error");
    }

    if (resultPos != std::string::npos) {
        // Extract result value
        size_t start = resultPos + 9;  // After "result":
        // Skip whitespace
        while (start < result.size() && (result[start] == ' ' || result[start] == '\t')) {
            start++;
        }

        // Find end of value - need to handle nested objects/arrays
        int depth = 0;
        bool inString = false;
        size_t end = start;
        while (end < result.size()) {
            char c = result[end];
            if (inString) {
                if (c == '\\' && end + 1 < result.size()) {
                    end += 2;  // Skip escape sequence
                    continue;
                } else if (c == '"') {
                    inString = false;
                }
            } else {
                if (c == '"') inString = true;
                else if (c == '{' || c == '[') depth++;
                else if (c == '}' || c == ']') depth--;
                else if (c == ',' && depth == 0) break;
            }
            if (depth < 0) break;
            ++end;
        }

        return result.substr(start, end - start);
    }

    return result;
}

} // namespace node
