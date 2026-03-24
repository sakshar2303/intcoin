// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_TEST_UTIL_SETUP_COMMON_H
#define INTCOIN_TEST_UTIL_SETUP_COMMON_H

#include <crypto/crypto.h>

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
 * - Empty UTXO set
 *
 * Use for consensus/validation tests.
 */
struct ChainTestingSetup : BasicTestingSetup {
    ChainTestingSetup()
    {
        // Future: Initialize regtest chain
        // SelectParams(ChainType::REGTEST);
        // CreateGenesisBlock();
    }

    ~ChainTestingSetup()
    {
        // Future: Cleanup chain state
    }
};

/**
 * Wallet testing setup.
 *
 * Extends ChainTestingSetup with:
 * - Test wallet with pre-generated keys
 * - Funded test outputs
 *
 * Use for wallet/spending tests.
 */
struct WalletTestingSetup : ChainTestingSetup {
    WalletTestingSetup()
    {
        // Future: Create test wallet
        // CreateTestWallet();
        // GenerateTestKeys(100);
    }

    ~WalletTestingSetup()
    {
        // Future: Cleanup wallet
    }
};

/**
 * Network testing setup.
 *
 * Extends BasicTestingSetup with:
 * - Mock network connections
 * - Test peer management
 *
 * Use for P2P/network tests.
 */
struct NetworkTestingSetup : BasicTestingSetup {
    NetworkTestingSetup()
    {
        // Future: Initialize mock network
    }

    ~NetworkTestingSetup()
    {
        // Future: Cleanup network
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
