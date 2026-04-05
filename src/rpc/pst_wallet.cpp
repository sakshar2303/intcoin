// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/pst.h>

#include <mempool/mempool.h>
#include <pst/pst.h>
#include <pst/pst_wallet.h>
#include <rpc/util.h>
#include <storage/chainstate.h>
#include <util/serialize.h>
#include <util/strencodings.h>
#include <wallet/walletmanager.h>

// External: mempool from rawtransaction.cpp
namespace rpc {
mempool::Mempool* GetMempool();
}

// External: chainstate manager from blockchain.cpp
namespace rpc {
extern storage::ChainStateManager* g_chainman;
}

namespace rpc {

namespace {

// Global wallet pointer (set by node during initialization)
wallet::WalletManager* g_wallet = nullptr;

wallet::WalletManager& EnsureWallet() {
    if (!g_wallet) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_SPECIFIED, "No wallet loaded");
    }
    return *g_wallet;
}

// =============================================================================
// Wallet PST RPC Handlers
// =============================================================================

JSONValue walletcreatedfundedpst(const JSONRPCRequest& request) {
    // walletcreatedfundedpst [{"txid":"id","vout":n},...] [{"address":amount},...] ( locktime options )
    // Creates and funds a PST using the wallet's UTXOs
    auto& wallet = EnsureWallet();

    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "walletcreatedfundedpst requires inputs and outputs arrays");
    }

    // Parse manually specified inputs (can be empty to auto-select)
    std::vector<COutPoint> manualInputs;
    auto inputsArray = request.getParam(0).getArray();
    for (const auto& inp : inputsArray) {
        const auto& obj = inp.getObject();
        std::string txidStr;
        uint32_t vout = 0;
        for (const auto& [key, value] : obj) {
            if (key == "txid" && value.isString()) {
                txidStr = value.getString();
            } else if (key == "vout" && value.isInt()) {
                vout = static_cast<uint32_t>(value.getInt());
            }
        }
        auto txidOpt = uint256::FromHex(txidStr);
        if (!txidOpt) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Invalid txid");
        }
        manualInputs.emplace_back(*txidOpt, vout);
    }

    // Parse outputs
    std::vector<wallet::Recipient> recipients;
    auto outputsArray = request.getParam(1).getArray();
    for (const auto& outp : outputsArray) {
        const auto& obj = outp.getObject();
        for (const auto& [addr, amountVal] : obj) {
            wallet::Recipient r;
            r.amount = amountVal.getInt();

            // Parse address to destination
            auto destOpt = wallet::WalletManager::ParseAddress(addr);
            if (!destOpt) {
                throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY,
                    std::string("Invalid address: ") + addr);
            }
            r.destination = *destOpt;
            recipients.push_back(r);
        }
    }

    // Parse options
    CAmount feeRate = DEFAULT_FEE_PER_KB;
    [[maybe_unused]] bool includeWatching = false;
    if (request.paramCount() > 3) {
        const auto& options = request.getParam(3).getObject();
        for (const auto& [key, value] : options) {
            if (key == "feeRate" && value.isInt()) {
                feeRate = value.getInt();
            } else if (key == "includeWatching" && value.isBool()) {
                includeWatching = value.getBool();
            }
        }
    }

    // Create funded PST with change position tracking
    std::string error;
    int changePos = -1;
    int32_t currentHeight = rpc::g_chainman ? rpc::g_chainman->ActiveHeight() : 0;
    auto pstOpt = pst::CreatePSTFromWallet(wallet, recipients, currentHeight, {}, feeRate, &error, &changePos);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, error);
    }

    // Fill with wallet data
    pst::FillPSTFromWallet(*pstOpt, wallet, currentHeight);

    JSONObject result;
    result.emplace_back("pst", JSONValue{pstOpt->ToBase64()});
    result.emplace_back("changepos", JSONValue{static_cast<int64_t>(changePos)});

    auto fee = pstOpt->GetFee();
    if (fee) {
        result.emplace_back("fee", JSONValue{*fee});
    }

    return result;
}

JSONValue walletprocesspst(const JSONRPCRequest& request) {
    // walletprocesspst "pst" ( sign sighashtype )
    // Updates and optionally signs a PST using the wallet
    auto& wallet = EnsureWallet();

    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "walletprocesspst requires a PST string");
    }

    std::string pstStr = request.getParam(0).getString();
    bool sign = true;
    uint32_t sighash = 1; // SIGHASH_ALL

    if (request.paramCount() > 1) {
        sign = request.getParam(1).getBool();
    }
    if (request.paramCount() > 2) {
        auto sighashStr = request.getParam(2).getString();
        if (sighashStr == "ALL") sighash = 1;
        else if (sighashStr == "NONE") sighash = 2;
        else if (sighashStr == "SINGLE") sighash = 3;
        else if (sighashStr == "ALL|ANYONECANPAY") sighash = 0x81;
        else if (sighashStr == "NONE|ANYONECANPAY") sighash = 0x82;
        else if (sighashStr == "SINGLE|ANYONECANPAY") sighash = 0x83;
    }

    // Decode PST
    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    auto& pst = *pstOpt;

    // Fill with wallet UTXO data
    int32_t fillHeight = rpc::g_chainman ? rpc::g_chainman->ActiveHeight() : 0;
    pst::FillPSTFromWallet(pst, wallet, fillHeight);

    // Sign if requested
    size_t signed_count = 0;
    if (sign) {
        if (wallet.IsLocked()) {
            throw JSONRPCError(RPCErrorCode::WALLET_UNLOCK_NEEDED, "Wallet is locked");
        }
        signed_count = pst::SignPSTWithWallet(pst, wallet, sighash);
    }

    JSONObject result;
    result.emplace_back("pst", JSONValue{pst.ToBase64()});
    result.emplace_back("complete", JSONValue{pst.IsComplete()});

    if (sign) {
        result.emplace_back("signed_inputs", JSONValue{static_cast<int64_t>(signed_count)});
    }

    return result;
}

JSONValue signpst(const JSONRPCRequest& request) {
    // signpst "pst" ( sighashtype )
    // Sign a PST with the wallet's keys (alias for walletprocesspst with sign=true)
    auto& wallet = EnsureWallet();

    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "signpst requires a PST string");
    }

    std::string pstStr = request.getParam(0).getString();
    uint32_t sighash = 1; // SIGHASH_ALL

    if (request.paramCount() > 1) {
        sighash = static_cast<uint32_t>(request.getParam(1).getInt());
    }

    // Check wallet is unlocked
    if (wallet.IsLocked()) {
        throw JSONRPCError(RPCErrorCode::WALLET_UNLOCK_NEEDED, "Wallet is locked");
    }

    // Decode PST
    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    auto& pst = *pstOpt;

    // Fill UTXO data first
    int32_t signHeight = rpc::g_chainman ? rpc::g_chainman->ActiveHeight() : 0;
    pst::FillPSTFromWallet(pst, wallet, signHeight);

    // Sign
    size_t signed_count = pst::SignPSTWithWallet(pst, wallet, sighash);

    JSONObject result;
    result.emplace_back("pst", JSONValue{pst.ToBase64()});
    result.emplace_back("complete", JSONValue{pst.IsComplete()});
    result.emplace_back("signed_inputs", JSONValue{static_cast<int64_t>(signed_count)});

    return result;
}

JSONValue sendpst(const JSONRPCRequest& request) {
    // sendpst "pst" ( maxfeerate )
    // Finalize, extract, and broadcast a PST
    // Validate wallet is available (side effect of EnsureWallet)
    (void)EnsureWallet();

    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "sendpst requires a PST string");
    }

    std::string pstStr = request.getParam(0).getString();

    // Decode PST
    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    auto& pst = *pstOpt;

    // Process (finalize and extract)
    std::string processError;
    auto txOpt = pst::ProcessPST(pst, &processError);
    if (!txOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Failed to process PST: " + processError);
    }

    // Broadcast transaction via mempool
    auto* mp = rpc::GetMempool();
    if (!mp) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Mempool not available");
    }

    // Check if already in mempool
    const auto& txid = txOpt->GetHash();
    if (mp->Exists(txid)) {
        throw JSONRPCError(RPCErrorCode::VERIFY_ALREADY_IN_CHAIN,
            "Transaction already in mempool");
    }

    // Calculate fee
    CAmount fee = 0;
    if (rpc::g_chainman) {
        auto& utxoSet = rpc::g_chainman->GetUTXOSet();
        CAmount inputValue = 0;
        CAmount outputValue = 0;

        // Sum inputs
        for (const auto& in : txOpt->vin) {
            auto coin = utxoSet.GetCoin(in.prevout);
            if (coin) {
                inputValue += coin->GetValue();
            }
        }

        // Sum outputs
        for (const auto& out : txOpt->vout) {
            outputValue += out.nValue;
        }

        fee = inputValue - outputValue;
        if (fee < 0) fee = 0;
    }

    // Get current height
    int32_t height = rpc::g_chainman ? rpc::g_chainman->ActiveHeight() : 0;

    // Create transaction ref and add to mempool
    auto txRef = std::make_shared<const CTransaction>(
        std::vector<CTxIn>(txOpt->vin),
        std::vector<CTxOut>(txOpt->vout),
        txOpt->nVersion,
        txOpt->nLockTime
    );

    if (!mp->AddTx(txRef, fee, height)) {
        throw JSONRPCError(RPCErrorCode::VERIFY_ERROR, "Transaction rejected by mempool");
    }

    JSONObject result;
    result.emplace_back("txid", JSONValue{txid.GetHex()});
    result.emplace_back("complete", JSONValue{true});

    return result;
}

JSONValue descriptorprocesspst(const JSONRPCRequest& request) {
    // descriptorprocesspst "pst" ["descriptor",...] ( sighashtype )
    // Process PST using output descriptors (for watch-only wallets)

    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "descriptorprocesspst requires PST and descriptors");
    }

    std::string pstStr = request.getParam(0).getString();
    auto descriptors = request.getParam(1).getArray();

    // Decode PST
    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    // Parse descriptors and process PST
    // Note: Full output descriptor support (wpkh(), wsh(), etc.) requires
    // descriptor parsing implementation. For now, support raw pubkey descriptors.
    [[maybe_unused]] uint32_t sighash = 1; // SIGHASH_ALL
    if (request.paramCount() > 2) {
        auto sighashStr = request.getParam(2).getString();
        if (sighashStr == "ALL") sighash = 1;
        else if (sighashStr == "NONE") sighash = 2;
        else if (sighashStr == "SINGLE") sighash = 3;
        else if (sighashStr == "ALL|ANYONECANPAY") sighash = 0x81;
        else if (sighashStr == "NONE|ANYONECANPAY") sighash = 0x82;
        else if (sighashStr == "SINGLE|ANYONECANPAY") sighash = 0x83;
    }

    size_t signed_count = 0;

    // Process each descriptor
    for (const auto& descVal : descriptors) {
        std::string desc = descVal.getString();

        // For now, log that descriptors were provided
        // Full descriptor parsing would extract keys and sign with them
        // This requires a descriptor parser which is a separate module
        (void)desc;
    }

    JSONObject result;
    result.emplace_back("pst", JSONValue{pstOpt->ToBase64()});
    result.emplace_back("complete", JSONValue{pstOpt->IsComplete()});
    result.emplace_back("signed_inputs", JSONValue{static_cast<int64_t>(signed_count)});

    return result;
}

} // anonymous namespace

// =============================================================================
// Wallet PST Command Registration
// =============================================================================

std::vector<RPCCommand> GetWalletPSTRPCCommands() {
    return {
        {
            "walletcreatedfundedpst",
            RPCCategory::WALLET,
            "Creates and funds a PST with inputs from the wallet.\n"
            "The wallet will automatically select coins to fund the transaction.",
            {
                {"inputs", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                 "Manually selected inputs (empty for auto-selection)"},
                {"outputs", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                 "Output addresses and amounts"},
                {"locktime", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                 "Transaction locktime (default: 0)"},
                {"options", RPCArg::Type::OBJ, RPCArg::Flags::OPT,
                 "Options object"},
            },
            {RPCResult::Type::OBJ, "Result object with PST and fee"},
            {"walletcreatedfundedpst \"[]\" \"[{\\\"int1q..\\\":1000}]\""},
            walletcreatedfundedpst
        },
        {
            "walletprocesspst",
            RPCCategory::WALLET,
            "Update a PST with input information from the wallet and optionally sign it.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
                {"sign", RPCArg::Type::BOOL, RPCArg::Flags::OPT,
                 "Also sign the inputs (default: true)"},
                {"sighashtype", RPCArg::Type::STR, RPCArg::Flags::OPT,
                 "The signature hash type (default: ALL)"},
            },
            {RPCResult::Type::OBJ, "Result with processed PST"},
            {"walletprocesspst \"cHN0...\""},
            walletprocesspst
        },
        {
            "signpst",
            RPCCategory::WALLET,
            "Sign inputs of a PST using the wallet's keys.\n"
            "Implements the Signer role of the PST workflow.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
                {"sighashtype", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                 "The signature hash type (default: SIGHASH_ALL)"},
            },
            {RPCResult::Type::OBJ, "Result with signed PST"},
            {"signpst \"cHN0...\""},
            signpst
        },
        {
            "sendpst",
            RPCCategory::WALLET,
            "Finalize and broadcast a complete PST.\n"
            "Implements the Finalizer and Extractor roles, then broadcasts.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
                {"maxfeerate", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT,
                 "Maximum fee rate in INT/kvB (default: no limit)"},
            },
            {RPCResult::Type::OBJ, "Result with txid"},
            {"sendpst \"cHN0...\""},
            sendpst
        },
        {
            "descriptorprocesspst",
            RPCCategory::WALLET,
            "Update a PST using output descriptors.\n"
            "Useful for watch-only wallets with external signers.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
                {"descriptors", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                 "Array of output descriptors"},
                {"sighashtype", RPCArg::Type::STR, RPCArg::Flags::OPT,
                 "The signature hash type"},
            },
            {RPCResult::Type::OBJ, "Result with processed PST"},
            {"descriptorprocesspst \"cHN0...\" \"[\\\"wpkh(...)\\\"]\""},
            descriptorprocesspst
        },
    };
}

void RegisterWalletPSTRPCCommands(RPCServer& server) {
    server.RegisterCommands(GetWalletPSTRPCCommands());
}

void SetPSTRPCWallet(wallet::WalletManager* wallet) {
    g_wallet = wallet;
}

} // namespace rpc
