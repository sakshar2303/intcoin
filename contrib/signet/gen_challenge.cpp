// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

/**
 * Signet Challenge Generator
 *
 * Derives the signet authority keypair from the deterministic seed
 * "INTcoin Signet Authority 2026" and outputs the challenge script
 * hex for embedding in consensus params.
 *
 * Usage:
 *   gen_challenge              - Print challenge script hex
 *   gen_challenge --privkey    - Also print the authority private key hex
 *
 * The output hex should be pasted into SignetParams() in params.cpp.
 */

#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>
#include <script/script.h>
#include <util/strencodings.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

int main(int argc, char* argv[])
{
    bool show_privkey = false;
    if (argc > 1 && std::string(argv[1]) == "--privkey") {
        show_privkey = true;
    }

    // Initialize crypto engine
    crypto::Initialize();

    // Derive deterministic seed
    const std::string authority_seed = "INTcoin Signet Authority 2026";
    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{
        reinterpret_cast<const uint8_t*>(authority_seed.data()),
        authority_seed.size()});
    auto seed_hash = hasher.Finalize();

    // Generate authority keypair
    auto& sig = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    auto err = sig.GenerateKeyPairFromSeed(
        crypto::ByteSpan{seed_hash.data(), seed_hash.size()}, sk, pk);
    if (err != crypto::CryptoError::OK) {
        fprintf(stderr, "ERROR: Failed to generate keypair\n");
        crypto::Shutdown();
        return 1;
    }

    // Build challenge script: <pubkey> OP_CHECKSIG_DILITHIUM
    CScript challenge;
    challenge << std::vector<uint8_t>(pk.begin(), pk.end());
    challenge << OP_CHECKSIG_DILITHIUM;

    // Output challenge hex
    std::string challenge_hex = HexStr(
        std::vector<uint8_t>(challenge.begin(), challenge.end()));

    printf("Signet Authority Challenge Script\n");
    printf("=================================\n");
    printf("Seed:       \"%s\"\n", authority_seed.c_str());
    printf("Pubkey size: %zu bytes\n", pk.size());
    printf("Script size: %zu bytes\n", challenge.size());
    printf("\n");
    printf("Challenge hex (paste into SignetParams in params.cpp):\n");
    printf("%s\n", challenge_hex.c_str());

    if (show_privkey) {
        std::string sk_hex = HexStr(sk);
        printf("\n");
        printf("Authority private key (KEEP SECRET - for miner only):\n");
        printf("%s\n", sk_hex.c_str());
    }

    crypto::Shutdown();
    return 0;
}
