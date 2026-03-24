// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <pst/pst_wallet.h>

#include <wallet/coinselection.h>

namespace pst {

namespace {

// Helper to convert address string to CKeyID
std::optional<wallet::CKeyID> AddressToKeyId(const std::string& address) {
    auto destOpt = wallet::WalletManager::ParseAddress(address);
    if (!destOpt) return std::nullopt;

    if (auto* keyId = std::get_if<wallet::CKeyID>(&*destOpt)) {
        return *keyId;
    }
    return std::nullopt;
}

// Helper to convert HDPath to vector<uint32_t>
std::vector<uint32_t> HDPathToIndices(const wallet::HDPath& hdPath) {
    std::vector<uint32_t> result;
    for (const auto& component : hdPath.GetPath()) {
        result.push_back(component.GetIndex());
    }
    return result;
}

} // anonymous namespace

// =============================================================================
// WalletSigningProvider Implementation
// =============================================================================

std::optional<wallet::CKey> WalletSigningProvider::GetKey(
    const wallet::CKeyID& keyId) const
{
    if (!m_wallet) return std::nullopt;
    return m_wallet->GetKey(keyId);
}

std::optional<wallet::CPubKey> WalletSigningProvider::GetPubKey(
    const wallet::CKeyID& keyId) const
{
    auto keyOpt = GetKey(keyId);
    if (keyOpt) {
        return keyOpt->GetPubKey();
    }
    return std::nullopt;
}

bool WalletSigningProvider::HaveKey(const wallet::CTxDestination& dest) const {
    if (!m_wallet) return false;

    if (auto* keyId = std::get_if<wallet::CKeyID>(&dest)) {
        return GetKey(*keyId).has_value();
    }
    return false;
}

// =============================================================================
// PST Wallet Functions
// =============================================================================

size_t FillPSTFromWallet(
    PartiallySignedTransaction& pst,
    wallet::WalletManager& wallet)
{
    if (!pst.tx) return 0;

    size_t filled = 0;

    // Get current height (approximate - use a reasonable default)
    int currentHeight = 1000000;  // Will work for most cases
    auto utxos = wallet.ListUnspent(currentHeight);

    for (size_t i = 0; i < pst.inputs.size(); ++i) {
        auto& input = pst.inputs[i];
        const auto& prevout = pst.tx->vin[i].prevout;

        // Skip if already has UTXO
        if (input.HasUTXO()) {
            filled++;
            continue;
        }

        // Find UTXO in wallet
        for (const auto& utxo : utxos) {
            if (utxo.outpoint.hash == prevout.hash && utxo.outpoint.n == prevout.n) {
                // Found it - create CTxOut
                CTxOut txout;
                txout.nValue = utxo.amount;

                // Get scriptPubKey from address
                auto destOpt = wallet::WalletManager::ParseAddress(utxo.address);
                if (destOpt) {
                    CScript script = wallet::GetScriptForDestination(*destOpt);
                    txout.scriptPubKey = std::vector<uint8_t>(script.begin(), script.end());
                }

                input.witness_utxo = txout;
                filled++;

                // Add key origin info if we have HD path
                auto addrInfoOpt = wallet.GetAddressInfo(utxo.address);
                auto keyIdOpt = AddressToKeyId(utxo.address);
                if (addrInfoOpt && keyIdOpt) {
                    auto keyOpt = wallet.GetKey(*keyIdOpt);
                    if (keyOpt) {
                        wallet::CPubKey pubkey = keyOpt->GetPubKey();
                        KeyOriginInfo origin;

                        // Set fingerprint to zero (we don't track master fingerprint here)
                        memset(origin.fingerprint, 0, 4);

                        // Set derivation path
                        if (!addrInfoOpt->hdPath.Empty()) {
                            origin.path = HDPathToIndices(addrInfoOpt->hdPath);
                        }

                        input.hd_keypaths[pubkey] = origin;
                    }
                }

                break;
            }
        }
    }

    return filled;
}

size_t SignPSTWithWallet(
    PartiallySignedTransaction& pst,
    wallet::WalletManager& wallet,
    uint32_t sighash)
{
    // Check wallet is unlocked
    if (wallet.IsLocked()) {
        return 0;
    }

    WalletSigningProvider provider(&wallet);
    return SignPST(pst, provider, sighash);
}

std::optional<PartiallySignedTransaction> CreatePSTFromWallet(
    wallet::WalletManager& wallet,
    const std::vector<wallet::Recipient>& recipients,
    const wallet::CTxDestination& change_dest,
    CAmount fee_rate,
    std::string* error,
    int* change_pos)
{
    // Initialize change position to -1 (no change)
    if (change_pos) *change_pos = -1;

    // Calculate total output amount
    CAmount total_output = 0;
    for (const auto& recipient : recipients) {
        total_output += recipient.amount;
    }

    // Get spendable UTXOs (use large height to get all confirmed)
    int currentHeight = 1000000;
    auto utxos = wallet.ListUnspent(currentHeight, 1);  // At least 1 confirmation
    if (utxos.empty()) {
        if (error) *error = "No spendable outputs available";
        return std::nullopt;
    }

    // Convert to Coin format for selection
    std::vector<wallet::Coin> coins;
    for (const auto& utxo : utxos) {
        wallet::Coin coin;
        coin.outpoint = utxo.outpoint;
        coin.txout.nValue = utxo.amount;

        // Set scriptPubKey from address
        auto destOpt = wallet::WalletManager::ParseAddress(utxo.address);
        if (destOpt) {
            CScript script = wallet::GetScriptForDestination(*destOpt);
            coin.txout.scriptPubKey = std::vector<uint8_t>(script.begin(), script.end());
        }

        coin.nHeight = currentHeight - utxo.confirmations;
        coin.fCoinBase = false;
        coins.push_back(coin);
    }

    // Select coins
    wallet::CoinSelectionOptions selectOpts;
    selectOpts.targetValue = total_output;
    selectOpts.feeRatePerKb = fee_rate;

    auto selection = wallet::SelectCoins(coins, selectOpts);
    if (!selection.success) {
        if (error) *error = selection.error.empty() ? "Coin selection failed" : selection.error;
        return std::nullopt;
    }

    // Build input list
    std::vector<COutPoint> inputs;
    for (const auto& coin : selection.selected) {
        inputs.push_back(coin.outpoint);
    }

    // Build output list
    std::vector<CTxOut> outputs;
    for (const auto& recipient : recipients) {
        CTxOut out;
        out.nValue = recipient.amount;
        CScript script = wallet::GetScriptForDestination(recipient.destination);
        out.scriptPubKey = std::vector<uint8_t>(script.begin(), script.end());
        outputs.push_back(out);
    }

    // Add change output if needed
    if (selection.change > 0) {
        wallet::CTxDestination changeDest = change_dest;
        if (!wallet::IsValidDestination(changeDest)) {
            // Generate new change address
            std::string newAddr = wallet.GetNewAddress("change");
            if (newAddr.empty()) {
                if (error) *error = "Failed to generate change address";
                return std::nullopt;
            }
            // Parse address to destination
            auto destOpt = wallet::WalletManager::ParseAddress(newAddr);
            if (destOpt) {
                changeDest = *destOpt;
            }
        }

        if (wallet::IsValidDestination(changeDest)) {
            // Record change position before adding
            if (change_pos) *change_pos = static_cast<int>(outputs.size());

            CTxOut changeOut;
            changeOut.nValue = selection.change;
            CScript changeScript = wallet::GetScriptForDestination(changeDest);
            changeOut.scriptPubKey = std::vector<uint8_t>(changeScript.begin(), changeScript.end());
            outputs.push_back(changeOut);
        }
    }

    // Create PST
    auto pst = CreatePST(inputs, outputs);

    // Fill with UTXO info
    for (size_t i = 0; i < selection.selected.size() && i < pst.inputs.size(); ++i) {
        pst.inputs[i].witness_utxo = selection.selected[i].txout;
    }

    return pst;
}

std::optional<CTransaction> ProcessPST(
    PartiallySignedTransaction& pst,
    std::string* error)
{
    // Try to finalize
    size_t finalized = FinalizePST(pst);
    if (finalized == 0 && !pst.IsComplete()) {
        if (error) *error = "PST has no signatures to finalize";
        return std::nullopt;
    }

    // Check if complete
    if (!pst.IsComplete()) {
        if (error) *error = "PST is not fully signed";
        return std::nullopt;
    }

    // Extract transaction
    PSTError extractError;
    auto tx = ExtractTransaction(pst, &extractError);
    if (!tx) {
        if (error) *error = PSTErrorString(extractError);
        return std::nullopt;
    }

    return tx;
}

std::optional<CTransaction> WalletCreateSignedTransaction(
    wallet::WalletManager& wallet,
    const std::vector<wallet::Recipient>& recipients,
    CAmount fee_rate,
    std::string* error)
{
    // Create PST
    auto pstOpt = CreatePSTFromWallet(wallet, recipients, {}, fee_rate, error);
    if (!pstOpt) {
        return std::nullopt;
    }

    auto& pst = *pstOpt;

    // Fill from wallet
    FillPSTFromWallet(pst, wallet);

    // Sign
    size_t signed_count = SignPSTWithWallet(pst, wallet);
    if (signed_count == 0) {
        if (error) *error = "Failed to sign any inputs";
        return std::nullopt;
    }

    // Process (finalize and extract)
    return ProcessPST(pst, error);
}

std::optional<KeyOriginInfo> GetKeyOriginFromWallet(
    wallet::WalletManager& wallet,
    const wallet::CPubKey& pubkey)
{
    // Find address for this pubkey
    wallet::CKeyID keyId(pubkey);
    auto addresses = wallet.ListAddresses();

    for (const auto& addrInfo : addresses) {
        auto addrKeyIdOpt = AddressToKeyId(addrInfo.address);
        if (addrKeyIdOpt && *addrKeyIdOpt == keyId) {
            KeyOriginInfo origin;

            // Set fingerprint to zero (simplified)
            memset(origin.fingerprint, 0, 4);

            // Get HD path
            if (!addrInfo.hdPath.Empty()) {
                origin.path = HDPathToIndices(addrInfo.hdPath);
            }

            return origin;
        }
    }

    return std::nullopt;
}

} // namespace pst
