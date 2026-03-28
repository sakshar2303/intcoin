// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/pst.h>

#include <pst/pst.h>
#include <pst/pst_wallet.h>
#include <rpc/util.h>
#include <storage/chainstate.h>
#include <util/serialize.h>
#include <util/strencodings.h>
#include <wallet/wallet.h>
#include <wallet/walletmanager.h>

// External: chainstate manager from blockchain.cpp
namespace rpc {
extern storage::ChainStateManager* g_chainman;
}

namespace rpc {

namespace {

/**
 * Convert PST input to JSON.
 */
JSONValue PSTInputToJSON(const pst::PSTInput& input, size_t index) {
    JSONObject result;
    result.emplace_back("index", JSONValue{static_cast<int64_t>(index)});

    if (input.witness_utxo) {
        JSONObject utxo;
        utxo.emplace_back("amount", JSONValue{input.witness_utxo->nValue});
        utxo.emplace_back("scriptPubKey", JSONValue{HexStr(input.witness_utxo->scriptPubKey)});
        result.emplace_back("witness_utxo", JSONValue{std::move(utxo)});
    }

    if (input.non_witness_utxo) {
        result.emplace_back("non_witness_utxo", JSONValue{input.non_witness_utxo->GetHash().GetHex()});
    }

    if (!input.partial_sigs.empty()) {
        JSONObject sigs;
        for (const auto& [pubkey, sig] : input.partial_sigs) {
            sigs.emplace_back(HexStr(std::vector<uint8_t>(pubkey.begin(), pubkey.end())),
                              JSONValue{HexStr(sig)});
        }
        result.emplace_back("partial_signatures", JSONValue{std::move(sigs)});
    }

    if (input.sighash_type) {
        result.emplace_back("sighash", JSONValue{static_cast<int64_t>(*input.sighash_type)});
    }

    if (input.redeem_script) {
        result.emplace_back("redeem_script", JSONValue{HexStr(*input.redeem_script)});
    }

    if (!input.hd_keypaths.empty()) {
        JSONArray paths;
        for (const auto& [pubkey, origin] : input.hd_keypaths) {
            JSONObject pathInfo;
            pathInfo.emplace_back("pubkey", JSONValue{HexStr(std::vector<uint8_t>(pubkey.begin(), pubkey.end()))});
            pathInfo.emplace_back("master_fingerprint", JSONValue{HexStr(std::vector<uint8_t>(
                origin.fingerprint, origin.fingerprint + 4))});

            std::string pathStr = "m";
            for (uint32_t idx : origin.path) {
                pathStr += "/";
                if (idx & 0x80000000) {
                    pathStr += std::to_string(idx & 0x7fffffff) + "'";
                } else {
                    pathStr += std::to_string(idx);
                }
            }
            pathInfo.emplace_back("path", JSONValue{pathStr});
            paths.push_back(JSONValue{std::move(pathInfo)});
        }
        result.emplace_back("bip32_derivs", JSONValue{std::move(paths)});
    }

    if (input.final_script_sig) {
        result.emplace_back("final_scriptSig", JSONValue{HexStr(*input.final_script_sig)});
    }

    result.emplace_back("has_utxo", JSONValue{input.HasUTXO()});
    result.emplace_back("is_finalized", JSONValue{input.IsFinalized()});

    return result;
}

/**
 * Convert PST output to JSON.
 */
JSONValue PSTOutputToJSON(const pst::PSTOutput& output, size_t index) {
    JSONObject result;
    result.emplace_back("index", JSONValue{static_cast<int64_t>(index)});

    if (output.redeem_script) {
        result.emplace_back("redeem_script", JSONValue{HexStr(*output.redeem_script)});
    }

    if (!output.hd_keypaths.empty()) {
        JSONArray paths;
        for (const auto& [pubkey, origin] : output.hd_keypaths) {
            JSONObject pathInfo;
            pathInfo.emplace_back("pubkey", JSONValue{HexStr(std::vector<uint8_t>(pubkey.begin(), pubkey.end()))});
            pathInfo.emplace_back("master_fingerprint", JSONValue{HexStr(std::vector<uint8_t>(
                origin.fingerprint, origin.fingerprint + 4))});

            std::string pathStr = "m";
            for (uint32_t idx : origin.path) {
                pathStr += "/";
                if (idx & 0x80000000) {
                    pathStr += std::to_string(idx & 0x7fffffff) + "'";
                } else {
                    pathStr += std::to_string(idx);
                }
            }
            pathInfo.emplace_back("path", JSONValue{pathStr});
            paths.push_back(JSONValue{std::move(pathInfo)});
        }
        result.emplace_back("bip32_derivs", JSONValue{std::move(paths)});
    }

    return result;
}

/**
 * Convert full PST to JSON.
 */
JSONValue PSTToJSON(const pst::PartiallySignedTransaction& pst) {
    JSONObject result;

    result.emplace_back("txid", JSONValue{pst.GetTxId().GetHex()});
    result.emplace_back("version", JSONValue{static_cast<int64_t>(pst.version)});
    result.emplace_back("is_complete", JSONValue{pst.IsComplete()});

    if (pst.tx) {
        JSONObject txInfo;
        txInfo.emplace_back("version", JSONValue{static_cast<int64_t>(pst.tx->nVersion)});
        txInfo.emplace_back("locktime", JSONValue{static_cast<int64_t>(pst.tx->nLockTime)});
        txInfo.emplace_back("vin_count", JSONValue{static_cast<int64_t>(pst.tx->vin.size())});
        txInfo.emplace_back("vout_count", JSONValue{static_cast<int64_t>(pst.tx->vout.size())});
        result.emplace_back("tx", JSONValue{std::move(txInfo)});
    }

    // Inputs
    JSONArray inputs;
    for (size_t i = 0; i < pst.inputs.size(); ++i) {
        inputs.push_back(PSTInputToJSON(pst.inputs[i], i));
    }
    result.emplace_back("inputs", JSONValue{std::move(inputs)});

    // Outputs
    JSONArray outputs;
    for (size_t i = 0; i < pst.outputs.size(); ++i) {
        outputs.push_back(PSTOutputToJSON(pst.outputs[i], i));
    }
    result.emplace_back("outputs", JSONValue{std::move(outputs)});

    // Fee estimate
    auto fee = pst.GetFee();
    if (fee) {
        result.emplace_back("fee", JSONValue{*fee});
    }

    return result;
}

// =============================================================================
// RPC Handlers
// =============================================================================

JSONValue createpst(const JSONRPCRequest& request) {
    // createpst [{"txid":"id","vout":n},...] [{"address":amount},...] ( locktime )
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "createpst requires inputs and outputs");
    }

    // Parse inputs
    std::vector<COutPoint> inputs;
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
        inputs.emplace_back(*txidOpt, vout);
    }

    // Parse outputs
    std::vector<CTxOut> outputs;
    auto outputsArray = request.getParam(1).getArray();
    for (const auto& outp : outputsArray) {
        const auto& obj = outp.getObject();
        for (const auto& [addr, amountVal] : obj) {
            CTxOut out;
            out.nValue = amountVal.getInt();

            // Try to parse as address first
            auto destOpt = wallet::WalletManager::ParseAddress(addr);
            if (destOpt) {
                CScript script = wallet::GetScriptForDestination(*destOpt);
                out.scriptPubKey = std::vector<uint8_t>(script.begin(), script.end());
            } else if (IsHex(addr)) {
                // Fall back to hex scriptPubKey
                out.scriptPubKey = ParseHex(addr);
            } else {
                throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY,
                    std::string("Invalid address or script: ") + addr);
            }
            outputs.push_back(out);
        }
    }

    // Parse optional locktime
    uint32_t locktime = 0;
    if (request.paramCount() > 2) {
        locktime = static_cast<uint32_t>(request.getParam(2).getInt());
    }

    // Create PST
    auto pst = pst::CreatePST(inputs, outputs, locktime);

    return pst.ToBase64();
}

JSONValue decodepst(const JSONRPCRequest& request) {
    // decodepst "pst"
    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "decodepst requires a PST string");
    }

    std::string pstStr = request.getParam(0).getString();

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    return PSTToJSON(*pstOpt);
}

JSONValue analyzepst(const JSONRPCRequest& request) {
    // analyzepst "pst"
    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "analyzepst requires a PST string");
    }

    std::string pstStr = request.getParam(0).getString();

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    auto analysis = pst::AnalyzePST(*pstOpt);

    JSONObject result;
    result.emplace_back("inputs_total", JSONValue{static_cast<int64_t>(analysis.inputs_total)});
    result.emplace_back("inputs_signed", JSONValue{static_cast<int64_t>(analysis.inputs_signed)});
    result.emplace_back("inputs_finalized", JSONValue{static_cast<int64_t>(analysis.inputs_finalized)});
    result.emplace_back("is_complete", JSONValue{analysis.is_complete});
    result.emplace_back("is_signable", JSONValue{analysis.is_signable});

    if (analysis.fee) {
        result.emplace_back("estimated_fee", JSONValue{*analysis.fee});
    }

    if (!analysis.missing_utxo.empty()) {
        JSONArray missing;
        for (size_t idx : analysis.missing_utxo) {
            missing.push_back(JSONValue{static_cast<int64_t>(idx)});
        }
        result.emplace_back("missing_utxo", JSONValue{std::move(missing)});
    }

    if (!analysis.missing_sigs.empty()) {
        JSONArray missing;
        for (size_t idx : analysis.missing_sigs) {
            missing.push_back(JSONValue{static_cast<int64_t>(idx)});
        }
        result.emplace_back("missing_sigs", JSONValue{std::move(missing)});
    }

    // Per-input analysis
    JSONArray inputs;
    for (size_t i = 0; i < pstOpt->inputs.size(); ++i) {
        const auto& input = pstOpt->inputs[i];
        JSONObject inp;
        inp.emplace_back("index", JSONValue{static_cast<int64_t>(i)});
        inp.emplace_back("has_utxo", JSONValue{input.HasUTXO()});
        inp.emplace_back("is_finalized", JSONValue{input.IsFinalized()});
        inp.emplace_back("signatures", JSONValue{static_cast<int64_t>(input.partial_sigs.size())});

        std::string status;
        if (input.IsFinalized()) {
            status = "finalized";
        } else if (!input.partial_sigs.empty()) {
            status = "signed";
        } else if (input.HasUTXO()) {
            status = "ready_to_sign";
        } else {
            status = "missing_utxo";
        }
        inp.emplace_back("status", JSONValue{status});

        inputs.push_back(JSONValue{std::move(inp)});
    }
    result.emplace_back("inputs", JSONValue{std::move(inputs)});

    return result;
}

JSONValue combinepst(const JSONRPCRequest& request) {
    // combinepst ["pst1","pst2",...]
    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "combinepst requires array of PST strings");
    }

    auto pstArray = request.getParam(0).getArray();
    if (pstArray.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Must provide at least one PST");
    }

    std::vector<pst::PartiallySignedTransaction> psts;
    for (const auto& pstVal : pstArray) {
        pst::PSTError error;
        auto pstOpt = pst::DecodePST(pstVal.getString(), &error);
        if (!pstOpt) {
            throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
                std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
        }
        psts.push_back(std::move(*pstOpt));
    }

    pst::PSTError error;
    auto combined = pst::CombinePSTs(psts, &error);
    if (!combined) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            std::string("Failed to combine PSTs: ") + pst::PSTErrorString(error));
    }

    return combined->ToBase64();
}

JSONValue finalizepst(const JSONRPCRequest& request) {
    // finalizepst "pst" ( extract )
    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "finalizepst requires a PST string");
    }

    std::string pstStr = request.getParam(0).getString();
    bool extract = true;
    if (request.paramCount() > 1) {
        extract = request.getParam(1).getBool();
    }

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    auto& pst = *pstOpt;

    // Finalize all inputs
    size_t finalized = pst::FinalizePST(pst);

    JSONObject result;
    result.emplace_back("finalized_inputs", JSONValue{static_cast<int64_t>(finalized)});
    result.emplace_back("complete", JSONValue{pst.IsComplete()});

    if (extract && pst.IsComplete()) {
        auto txOpt = pst::ExtractTransaction(pst, &error);
        if (txOpt) {
            // Serialize transaction
            std::vector<uint8_t> txData;
            VectorWriter writer(txData);
            txOpt->Serialize(writer);
            result.emplace_back("hex", JSONValue{HexStr(txData)});
            result.emplace_back("extracted", JSONValue{true});
        } else {
            result.emplace_back("extracted", JSONValue{false});
        }
    }

    result.emplace_back("pst", JSONValue{pst.ToBase64()});

    return result;
}

JSONValue utxoupdatepst(const JSONRPCRequest& request) {
    // utxoupdatepst "pst" ( ["",{"desc":"str"},...] )
    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "utxoupdatepst requires a PST string");
    }

    std::string pstStr = request.getParam(0).getString();

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    // Look up UTXOs from chainstate and fill in
    if (rpc::g_chainman && pstOpt->tx) {
        auto& utxoSet = rpc::g_chainman->GetUTXOSet();

        for (size_t i = 0; i < pstOpt->tx->vin.size(); ++i) {
            auto& input = pstOpt->inputs[i];

            // Skip if already has UTXO data
            if (input.HasUTXO()) continue;

            const auto& outpoint = pstOpt->tx->vin[i].prevout;
            auto coinOpt = utxoSet.GetCoin(outpoint);

            if (coinOpt && coinOpt->IsAvailable()) {
                // Fill in witness UTXO (the output being spent)
                input.witness_utxo = coinOpt->out;
            }
        }
    }

    return pstOpt->ToBase64();
}

JSONValue joinpsts(const JSONRPCRequest& request) {
    // joinpsts ["pst",...]
    // Join multiple PSTs into a single transaction (for CoinJoin-style)
    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "joinpsts requires array of PST strings");
    }

    auto pstArray = request.getParam(0).getArray();
    if (pstArray.size() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Must provide at least two PSTs");
    }

    // Parse all PSTs
    std::vector<pst::PartiallySignedTransaction> psts;
    for (const auto& pstVal : pstArray) {
        pst::PSTError error;
        auto pstOpt = pst::DecodePST(pstVal.getString(), &error);
        if (!pstOpt) {
            throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
                std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
        }
        psts.push_back(std::move(*pstOpt));
    }

    // Build combined transaction
    CMutableTransaction mtx;
    mtx.nVersion = CTransaction::CURRENT_VERSION;
    mtx.nLockTime = 0;

    std::vector<pst::PSTInput> combinedInputs;
    std::vector<pst::PSTOutput> combinedOutputs;

    for (const auto& p : psts) {
        if (!p.tx) continue;

        for (size_t i = 0; i < p.tx->vin.size(); ++i) {
            mtx.vin.push_back(p.tx->vin[i]);
            if (i < p.inputs.size()) {
                combinedInputs.push_back(p.inputs[i]);
            } else {
                combinedInputs.emplace_back();
            }
        }

        for (size_t i = 0; i < p.tx->vout.size(); ++i) {
            mtx.vout.push_back(p.tx->vout[i]);
            if (i < p.outputs.size()) {
                combinedOutputs.push_back(p.outputs[i]);
            } else {
                combinedOutputs.emplace_back();
            }
        }
    }

    pst::PartiallySignedTransaction joined(mtx);
    joined.inputs = std::move(combinedInputs);
    joined.outputs = std::move(combinedOutputs);

    return joined.ToBase64();
}

JSONValue converttopst(const JSONRPCRequest& request) {
    // converttopst "hexstring" ( permitsigdata iswitness )
    // Convert a network serialized transaction to a PST
    if (request.paramCount() == 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "converttopst requires a hex transaction");
    }

    std::string hexTx = request.getParam(0).getString();
    bool permitSigData = false;
    if (request.paramCount() > 1) {
        permitSigData = request.getParam(1).getBool();
    }

    if (!IsHex(hexTx)) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "TX must be hex-encoded");
    }

    auto txData = ParseHex(hexTx);

    // Deserialize transaction
    CMutableTransaction mtx;
    try {
        DataStream stream(txData);
        mtx.Unserialize(stream);
    } catch (const std::exception& e) {
        throw JSONRPCError(RPCErrorCode::DESERIALIZATION_ERROR,
            std::string("TX decode failed: ") + e.what());
    }

    // Check for existing signatures if not permitted
    if (!permitSigData) {
        for (const auto& input : mtx.vin) {
            if (!input.scriptSig.empty()) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
                    "Inputs must not have scriptSigs. Use permitsigdata=true to override.");
            }
        }
    }

    // Create PST from transaction
    pst::PartiallySignedTransaction pst(mtx);

    return pst.ToBase64();
}

} // anonymous namespace

// =============================================================================
// Registration
// =============================================================================

/**
 * Returns all PST (Partially Signed Transaction) RPC commands.
 *
 * PST is INTcoin's format for passing unsigned or partially-signed transactions
 * between parties, enabling hardware wallet integration, multi-party signing,
 * and offline signing workflows. Based on the same concepts as Bitcoin's PSBT
 * but adapted for Dilithium5 post-quantum signatures.
 *
 * PST Workflow Roles (each command implements one or more roles):
 *   - Creator:   Creates unsigned PST from inputs/outputs (createpst)
 *   - Updater:   Adds UTXO and key derivation info (utxoupdatepst)
 *   - Signer:    Signs inputs with available keys (wallet commands)
 *   - Combiner:  Merges PSTs from different signers (combinepst)
 *   - Finalizer: Creates final scriptSig from signatures (finalizepst)
 *   - Extractor: Extracts signed transaction for broadcast (finalizepst with extract)
 *
 * Commands registered:
 *   - createpst:     Create unsigned PST from inputs/outputs
 *   - decodepst:     Decode PST to JSON for inspection
 *   - analyzepst:    Analyze PST signing status and completeness
 *   - combinepst:    Combine multiple PSTs for same transaction
 *   - finalizepst:   Finalize signed PST and optionally extract transaction
 *   - utxoupdatepst: Update PST inputs with UTXO data from blockchain
 *   - joinpsts:      Join multiple PSTs into one (for CoinJoin-style transactions)
 *   - converttopst:  Convert raw transaction hex to PST format
 *
 * @return Vector of RPCCommand structures for registration with the RPC server
 */
std::vector<RPCCommand> GetPSTRPCCommands() {  // lgtm[cpp/poorly-documented-function] - Documented above
    return {
        {
            "createpst",
            RPCCategory::RAWTRANSACTIONS,
            "Creates a PST (Partially Signed Transaction) from inputs and outputs.\n"
            "Implements the Creator role of the PST workflow.",
            {
                {"inputs", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                 "Array of input objects [{\"txid\":\"id\",\"vout\":n},...]"},
                {"outputs", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                 "Array of output objects [{\"address\":amount},...]"},
                {"locktime", RPCArg::Type::NUM, RPCArg::Flags::OPT,
                 "Transaction locktime (default: 0)"},
            },
            {RPCResult::Type::STR, "Base64-encoded PST"},
            {"createpst \"[{\\\"txid\\\":\\\"abc...\\\",\\\"vout\\\":0}]\" \"[{\\\"int1q..\\\":1000}]\""},
            createpst
        },
        {
            "decodepst",
            RPCCategory::RAWTRANSACTIONS,
            "Return a JSON object representing the PST.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
            },
            {RPCResult::Type::OBJ, "JSON object with PST details"},
            {"decodepst \"cHN0...\""},
            decodepst
        },
        {
            "analyzepst",
            RPCCategory::RAWTRANSACTIONS,
            "Analyzes and provides information about the current status of a PST and its inputs.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
            },
            {RPCResult::Type::OBJ, "JSON object with analysis"},
            {"analyzepst \"cHN0...\""},
            analyzepst
        },
        {
            "combinepst",
            RPCCategory::RAWTRANSACTIONS,
            "Combine multiple PSTs for the same transaction into one.\n"
            "Implements the Combiner role of the PST workflow.",
            {
                {"psts", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                 "Array of base64 PST strings to combine"},
            },
            {RPCResult::Type::STR, "Base64-encoded combined PST"},
            {"combinepst \"[\\\"cHN0...\\\",\\\"cHN0...\\\"]\""},
            combinepst
        },
        {
            "finalizepst",
            RPCCategory::RAWTRANSACTIONS,
            "Finalize PST inputs that have all required signatures.\n"
            "Implements the Finalizer role of the PST workflow.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
                {"extract", RPCArg::Type::BOOL, RPCArg::Flags::OPT,
                 "If true and complete, extract the transaction (default: true)"},
            },
            {RPCResult::Type::OBJ, "JSON object with finalization result"},
            {"finalizepst \"cHN0...\""},
            finalizepst
        },
        {
            "utxoupdatepst",
            RPCCategory::RAWTRANSACTIONS,
            "Updates all inputs of a PST with UTXO data from the blockchain.\n"
            "Implements the Updater role of the PST workflow.",
            {
                {"pst", RPCArg::Type::STR, RPCArg::Flags::NONE,
                 "The PST base64 string"},
            },
            {RPCResult::Type::STR, "Base64-encoded updated PST"},
            {"utxoupdatepst \"cHN0...\""},
            utxoupdatepst
        },
        {
            "joinpsts",
            RPCCategory::RAWTRANSACTIONS,
            "Joins multiple PSTs into a single transaction.\n"
            "Useful for CoinJoin-style transactions where multiple parties contribute inputs/outputs.",
            {
                {"psts", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                 "Array of base64 PST strings to join"},
            },
            {RPCResult::Type::STR, "Base64-encoded joined PST"},
            {"joinpsts \"[\\\"cHN0...\\\",\\\"cHN0...\\\"]\""},
            joinpsts
        },
        {
            "converttopst",
            RPCCategory::RAWTRANSACTIONS,
            "Converts a network serialized transaction to a PST.\n"
            "The transaction must have empty scriptSigs for all inputs.",
            {
                {"hexstring", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE,
                 "The hex string of a raw transaction"},
                {"permitsigdata", RPCArg::Type::BOOL, RPCArg::Flags::OPT,
                 "Allow inputs with scriptSigs (default: false)"},
            },
            {RPCResult::Type::STR, "Base64-encoded PST"},
            {"converttopst \"0200000001...\""},
            converttopst
        },
    };
}

void RegisterPSTRPCCommands(RPCServer& server) {
    server.RegisterCommands(GetPSTRPCCommands());
}

} // namespace rpc
