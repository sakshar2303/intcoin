// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_TEST_UTIL_SETUP_COMMON_H
#define INTCOIN_TEST_UTIL_SETUP_COMMON_H

#include <consensus/params.h>
#include <crypto/crypto.h>
#include <net/addrman.h>
#include <net/params.h>
#include <net/protocol.h>
#include <storage/utxo.h>
#include <wallet/walletmanager.h>

#include <ctime>
#include <filesystem>
#include <memory>

/**
 * Basic testing setup.
 *
 * Initializes:
 * - Crypto subsystem (Dilithium5, Kyber1024, SHA3-256)
 * - Random number generator
 *
 * Use as BOOST_FIXTURE_TEST_SUITE base.
 */
struct BasicTestingSetup {
    BasicTestingSetup()
    {
        // Initialize crypto subsystem
        crypto::Initialize();
    }

    ~BasicTestingSetup()
    {
        // Cleanup
        crypto::Shutdown();
    }
};

/**
 * Chain testing setup.
 *
 * Extends BasicTestingSetup with:
 * - Regtest chain parameters
 * - Genesis block
 * - Empty UTXO set (in-memory)
 *
 * Use for consensus/validation tests.
 */
struct ChainTestingSetup : BasicTestingSetup {
    // Regtest consensus parameters
    Consensus::Params m_consensusParams;

    // In-memory UTXO set for testing
    std::unique_ptr<storage::UTXOSet> m_utxoSet;

    ChainTestingSetup()
    {
        // Select regtest network
        net::SelectChain(net::ChainType::REGTEST);

        // Get regtest consensus parameters with genesis block
        m_consensusParams = Consensus::RegtestParams();

        // Create in-memory UTXO set (no disk I/O)
        m_utxoSet = std::make_unique<storage::UTXOSet>(true);  // useMemoryDb=true
        m_utxoSet->Init(std::filesystem::path{});  // Empty path for memory-only

        // Initialize UTXO set with genesis block hash
        m_utxoSet->SetBestBlock(m_consensusParams.hashGenesisBlock);
    }

    ~ChainTestingSetup()
    {
        // Shutdown UTXO set
        if (m_utxoSet) {
            m_utxoSet->Shutdown();
            m_utxoSet.reset();
        }
    }

    // Accessors
    const Consensus::Params& GetConsensusParams() const { return m_consensusParams; }
    const CBlock& GetGenesisBlock() const { return m_consensusParams.genesisBlock; }
    storage::UTXOSet& GetUTXOSet() { return *m_utxoSet; }
    const storage::UTXOSet& GetUTXOSet() const { return *m_utxoSet; }
};

/**
 * Wallet testing setup.
 *
 * Extends ChainTestingSetup with:
 * - Test wallet with pre-generated keys
 * - Deterministic seed for reproducible tests
 *
 * Use for wallet/spending tests.
 */
struct WalletTestingSetup : ChainTestingSetup {
    // Wallet manager for key management
    std::unique_ptr<wallet::WalletManager> m_wallet;

    // Temporary directory for wallet files
    std::filesystem::path m_walletDir;

    // Test mnemonic (deterministic for reproducible tests)
    std::string m_testMnemonic;

    WalletTestingSetup()
    {
        // Create temporary directory for wallet
        m_walletDir = std::filesystem::temp_directory_path() / "intcoin_wallet_test";
        std::filesystem::create_directories(m_walletDir);

        // Create wallet manager
        m_wallet = std::make_unique<wallet::WalletManager>();

        // Create wallet with deterministic test mnemonic
        // Using a fixed seed for reproducible tests
        m_testMnemonic = "abandon abandon abandon abandon abandon abandon "
                         "abandon abandon abandon abandon abandon about";

        auto err = m_wallet->CreateFromMnemonic(m_walletDir.string(), m_testMnemonic, "");
        if (err != wallet::WalletError::OK) {
            // If wallet already exists from previous test, try to open it
            err = m_wallet->Open(m_walletDir.string());
        }

        // Pre-generate addresses for testing
        if (m_wallet->IsOpen()) {
            for (int i = 0; i < 10; ++i) {
                m_wallet->GetNewAddress("test_" + std::to_string(i));
            }
        }
    }

    ~WalletTestingSetup()
    {
        // Close wallet
        if (m_wallet) {
            m_wallet->Close();
            m_wallet.reset();
        }

        // Clean up temporary wallet directory
        std::error_code ec;
        std::filesystem::remove_all(m_walletDir, ec);
    }

    // Accessors
    wallet::WalletManager& GetWallet() { return *m_wallet; }
    const wallet::WalletManager& GetWallet() const { return *m_wallet; }
    const std::string& GetTestMnemonic() const { return m_testMnemonic; }
};

/**
 * Network testing setup.
 *
 * Extends BasicTestingSetup with:
 * - Address manager for peer address storage
 * - Regtest network parameters
 *
 * Use for P2P/network tests.
 */
struct NetworkTestingSetup : BasicTestingSetup {
    // Address manager for peer address storage
    std::unique_ptr<net::AddrMan> m_addrMan;

    // Network chain parameters
    const net::ChainParams* m_chainParams{nullptr};

    NetworkTestingSetup()
    {
        // Select regtest network for isolated testing
        net::SelectChain(net::ChainType::REGTEST);
        m_chainParams = &net::GetActiveChainParams();

        // Create address manager with test config (no persistence)
        net::AddrManConfig addrConfig;
        addrConfig.fPersist = false;  // Disable persistence for testing
        m_addrMan = std::make_unique<net::AddrMan>(addrConfig);
    }

    ~NetworkTestingSetup()
    {
        // Clean up address manager
        m_addrMan.reset();
    }

    // Accessors
    net::AddrMan& GetAddrMan() { return *m_addrMan; }
    const net::AddrMan& GetAddrMan() const { return *m_addrMan; }
    const net::ChainParams& GetChainParams() const { return *m_chainParams; }

    /**
     * Add a test peer address to the address manager.
     *
     * @param ip   IP address (e.g., "192.168.1.1")
     * @param port Port number
     * @return true if address was added
     */
    bool AddTestPeer(const std::string& ip, uint16_t port)
    {
        net::CService service;
        if (!service.SetFromString(ip + ":" + std::to_string(port))) {
            return false;
        }
        // Create CAddress with full node services and current time
        net::CAddress addr(service, net::NODE_NETWORK, std::time(nullptr));
        return m_addrMan->AddAddress(addr, service);
    }
};

/**
 * Test utilities
 */
namespace test_util {

/**
 * Generate random bytes for testing.
 */
inline std::vector<uint8_t> RandomBytes(size_t len)
{
    std::vector<uint8_t> result(len);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{result.data(), len});
    return result;
}

/**
 * Generate deterministic bytes for reproducible tests.
 */
inline std::vector<uint8_t> DeterministicBytes(size_t len, uint64_t seed)
{
    crypto::DeterministicRNG rng(seed);
    std::vector<uint8_t> result(len);
    rng.Generate(crypto::MutableByteSpan{result.data(), len});
    return result;
}

/**
 * Convert bytes to hex string for display.
 */
inline std::string HexStr(const std::vector<uint8_t>& bytes)
{
    static const char hexchars[] = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        result.push_back(hexchars[b >> 4]);
        result.push_back(hexchars[b & 0xF]);
    }
    return result;
}

template<size_t N>
inline std::string HexStr(const std::array<uint8_t, N>& bytes)
{
    static const char hexchars[] = "0123456789abcdef";
    std::string result;
    result.reserve(N * 2);
    for (uint8_t b : bytes) {
        result.push_back(hexchars[b >> 4]);
        result.push_back(hexchars[b & 0xF]);
    }
    return result;
}

} // namespace test_util

#endif // INTCOIN_TEST_UTIL_SETUP_COMMON_H
