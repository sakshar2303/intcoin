// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/params.h>

#include <sstream>

namespace net {

static ChainType g_selectedChain = ChainType::MAINNET;

ChainParams MainnetNetParams() {
    ChainParams params;

    params.chainType = ChainType::MAINNET;
    params.networkName = "main";

    // Magic bytes: "INT\x01" (INTcoin mainnet)
    params.pchMessageStart = {0x49, 0x4e, 0x54, 0x01};

    // Ports
    params.nDefaultPort = 2210;
    params.nRPCPort = 2211;

    // DNS seeds
    params.vSeeds = {
        "seed1.international-coin.org",
        "seed2.international-coin.org",
        "seed3.international-coin.org",
    };

    // Hardcoded seed nodes
    params.vFixedSeeds = {
        CService("74.208.112.43", 2210),   // US server
        CService("87.106.23.239", 2210),   // EU server
        CService("51.155.97.192", 2210),   // UK server
        // Tor hidden services (use these when Tor is available)
        CService("2hjferbjbcva7xpph5ypu5hbwo4nk34gxk5r3rrl65qbxopl4vvfikid.onion", 2210),  // US
        CService("xaxvkklqb64opv6ypi264ypb6gphklzkddaezqnrkpjru2vp4gueriid.onion", 2210),  // EU
        CService("x6sdsy7vfr2fllvsv44izjamzdnl6vxqx4l3gopye6rgirny6kb3hrqd.onion", 2210),  // UK
    };

    // Bech32 prefix
    params.bech32_hrp = "int";

    // Minimum chain work (updated as chain grows)
    params.nMinimumChainWork = uint256();

    // Assume valid (updated as chain grows)
    params.hashAssumeValid = uint256();

    return params;
}

ChainParams TestnetNetParams() {
    ChainParams params;

    params.chainType = ChainType::TESTNET;
    params.networkName = "test";

    // Magic bytes: "INT\x02" (INTcoin testnet)
    params.pchMessageStart = {0x49, 0x4e, 0x54, 0x02};

    // Ports
    params.nDefaultPort = 12210;
    params.nRPCPort = 12211;

    // DNS seeds
    params.vSeeds = {
        "test1.international-coin.org",
        "test2.international-coin.org",
        "test3.international-coin.org",
    };

    // Hardcoded seed nodes
    params.vFixedSeeds = {
        CService("74.208.112.43", 12210),
        CService("87.106.23.239", 12210),
        CService("51.155.97.192", 12210),
    };

    // Bech32 prefix
    params.bech32_hrp = "tint";

    params.nMinimumChainWork = uint256();
    params.hashAssumeValid = uint256();

    return params;
}

ChainParams SignetNetParams() {
    ChainParams params;

    params.chainType = ChainType::SIGNET;
    params.networkName = "signet";

    // Magic bytes: "INT\x03" (INTcoin signet)
    params.pchMessageStart = {0x49, 0x4e, 0x54, 0x03};

    // Ports (same as testnet for simplicity)
    params.nDefaultPort = 22210;
    params.nRPCPort = 22211;

    // DNS seeds
    params.vSeeds = {
        "signet-seed1.international-coin.org",
        "signet-seed2.international-coin.org",
        "signet-seed3.international-coin.org",
    };

    // Fixed seed nodes (US, EU, UK)
    params.vFixedSeeds = {
        CService("74.208.112.43", 22210),
        CService("87.106.23.239", 22210),
        CService("51.155.97.192", 22210),
    };

    // Bech32 prefix
    params.bech32_hrp = "sint";

    params.nMinimumChainWork = uint256();
    params.hashAssumeValid = uint256();

    return params;
}

ChainParams RegtestNetParams() {
    ChainParams params;

    params.chainType = ChainType::REGTEST;
    params.networkName = "regtest";

    // Magic bytes: "INT\x04" (INTcoin regtest)
    params.pchMessageStart = {0x49, 0x4e, 0x54, 0x04};

    // Ports
    params.nDefaultPort = 32210;
    params.nRPCPort = 32211;

    // No DNS seeds for regtest
    params.vSeeds = {};
    params.vFixedSeeds = {};

    // Bech32 prefix
    params.bech32_hrp = "rint";

    params.nMinimumChainWork = uint256();
    params.hashAssumeValid = uint256();

    return params;
}

const ChainParams& GetChainParams(ChainType type) {
    static const ChainParams mainnet = MainnetNetParams();
    static const ChainParams testnet = TestnetNetParams();
    static const ChainParams signet = SignetNetParams();
    static const ChainParams regtest = RegtestNetParams();

    switch (type) {
        case ChainType::MAINNET: return mainnet;
        case ChainType::TESTNET: return testnet;
        case ChainType::SIGNET: return signet;
        case ChainType::REGTEST: return regtest;
        default: return mainnet;
    }
}

ChainType GetSelectedChain() {
    return g_selectedChain;
}

void SelectChain(ChainType type) {
    g_selectedChain = type;
}

const ChainParams& GetActiveChainParams() {
    return GetChainParams(g_selectedChain);
}

std::string GetUserAgent() {
    // Use centralized version from version.h
    return version::GetUserAgent();
}

} // namespace net
