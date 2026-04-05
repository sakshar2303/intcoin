// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PST_PST_WALLET_H
#define INTCOIN_PST_PST_WALLET_H

#include <pst/pst.h>
#include <wallet/txbuilder.h>
#include <wallet/walletmanager.h>

namespace pst {

/**
 * Wallet-based signing provider for PST operations.
 *
 * Implements the SigningProvider interface using keys from a WalletManager.
 */
class WalletSigningProvider : public wallet::SigningProvider {
public:
    explicit WalletSigningProvider(wallet::WalletManager* wallet)
        : m_wallet(wallet) {}

    std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override;
    std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override;
    bool HaveKey(const wallet::CTxDestination& dest) const override;

private:
    wallet::WalletManager* m_wallet;
};

/**
 * Fill PST inputs with UTXO and key information from wallet.
 *
 * @param pst       PST to fill (modified in place)
 * @param wallet    Wallet to get data from
 * @return Number of inputs updated
 */
size_t FillPSTFromWallet(
    PartiallySignedTransaction& pst,
    wallet::WalletManager& wallet,
    int currentHeight);

/**
 * Sign PST using wallet keys.
 *
 * @param pst       PST to sign (modified in place)
 * @param wallet    Wallet containing signing keys
 * @param sighash   Sighash type (default: SIGHASH_ALL)
 * @return Number of inputs signed
 */
size_t SignPSTWithWallet(
    PartiallySignedTransaction& pst,
    wallet::WalletManager& wallet,
    uint32_t sighash = 1 /* SIGHASH_ALL */);

/**
 * Create a PST for spending from the wallet.
 *
 * @param wallet        Wallet to spend from
 * @param recipients    Output recipients
 * @param change_dest   Change destination (if empty, generates new address)
 * @param fee_rate      Fee rate per KB
 * @param error         Output: error message if failed
 * @param change_pos    Output: position of change output (-1 if no change)
 * @return PST ready for signing, or nullopt on error
 */
std::optional<PartiallySignedTransaction> CreatePSTFromWallet(
    wallet::WalletManager& wallet,
    const std::vector<wallet::Recipient>& recipients,
    int currentHeight,
    const wallet::CTxDestination& change_dest = {},
    CAmount fee_rate = DEFAULT_FEE_PER_KB,
    std::string* error = nullptr,
    int* change_pos = nullptr);

/**
 * Process a complete PST - finalize and extract transaction.
 *
 * @param pst       PST to process
 * @param error     Output: error message if failed
 * @return Signed transaction ready for broadcast, or nullopt on error
 */
std::optional<CTransaction> ProcessPST(
    PartiallySignedTransaction& pst,
    std::string* error = nullptr);

/**
 * Complete workflow: create, sign, finalize, and extract.
 *
 * @param wallet        Wallet for signing
 * @param recipients    Output recipients
 * @param fee_rate      Fee rate per KB
 * @param error         Output: error message if failed
 * @return Signed transaction, or nullopt on error
 */
std::optional<CTransaction> WalletCreateSignedTransaction(
    wallet::WalletManager& wallet,
    const std::vector<wallet::Recipient>& recipients,
    int currentHeight,
    CAmount fee_rate = DEFAULT_FEE_PER_KB,
    std::string* error = nullptr);

/**
 * Get key origin information for a pubkey from wallet.
 */
std::optional<KeyOriginInfo> GetKeyOriginFromWallet(
    wallet::WalletManager& wallet,
    const wallet::CPubKey& pubkey);

} // namespace pst

#endif // INTCOIN_PST_PST_WALLET_H
