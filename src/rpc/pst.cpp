// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
    result["index"] = static_cast<int64_t>(index);

    if (input.witness_utxo) {
        JSONObject utxo;
        utxo["amount"] = input.witness_utxo->nValue;
        utxo["scriptPubKey"] = HexStr(input.witness_utxo->scriptPubKey);
        result["witness_utxo"] = utxo;
    }

    if (input.non_witness_utxo) {
        result["non_witness_utxo"] = input.non_witness_utxo->GetHash().GetHex();
    }

    if (!input.partial_sigs.empty()) {
        JSONObject sigs;
        for (const auto& [pubkey, sig] : input.partial_sigs) {
            sigs[HexStr(std::vector<uint8_t>(pubkey.begin(), pubkey.end()))] = HexStr(sig);
        }
        result["partial_signatures"] = sigs;
    }

    if (input.sighash_type) {
        result["sighash"] = static_cast<int64_t>(*input.sighash_type);
    }

    if (input.redeem_script) {
        result["redeem_script"] = HexStr(*input.redeem_script);
    }

    if (!input.hd_keypaths.empty()) {
        JSONArray paths;
        for (const auto& [pubkey, origin] : input.hd_keypaths) {
            JSONObject pathInfo;
            pathInfo["pubkey"] = HexStr(std::vector<uint8_t>(pubkey.begin(), pubkey.end()));
            pathInfo["master_fingerprint"] = HexStr(std::vector<uint8_t>(
                origin.fingerprint, origin.fingerprint + 4));

            std::string pathStr = "m";
            for (uint32_t idx : origin.path) {
                pathStr += "/";
                if (idx & 0x80000000) {
                    pathStr += std::to_string(idx & 0x7fffffff) + "'";
                } else {
                    pathStr += std::to_string(idx);
                }
            }
            pathInfo["path"] = pathStr;
            paths.push_back(pathInfo);
        }
        result["bip32_derivs"] = paths;
    }

    if (input.final_script_sig) {
        result["final_scriptSig"] = HexStr(*input.final_script_sig);
    }

    result["has_utxo"] = input.HasUTXO();
    result["is_finalized"] = input.IsFinalized();

    return result;
}

/**
 * Convert PST output to JSON.
 */
JSONValue PSTOutputToJSON(const pst::PSTOutput& output, size_t index) {
    JSONObject result;
    result["index"] = static_cast<int64_t>(index);

    if (output.redeem_script) {
        result["redeem_script"] = HexStr(*output.redeem_script);
    }

    if (!output.hd_keypaths.empty()) {
        JSONArray paths;
        for (const auto& [pubkey, origin] : output.hd_keypaths) {
            JSONObject pathInfo;
            pathInfo["pubkey"] = HexStr(std::vector<uint8_t>(pubkey.begin(), pubkey.end()));
            pathInfo["master_fingerprint"] = HexStr(std::vector<uint8_t>(
                origin.fingerprint, origin.fingerprint + 4));

            std::string pathStr = "m";
            for (uint32_t idx : origin.path) {
                pathStr += "/";
                if (idx & 0x80000000) {
                    pathStr += std::to_string(idx & 0x7fffffff) + "'";
                } else {
                    pathStr += std::to_string(idx);
                }
            }
            pathInfo["path"] = pathStr;
            paths.push_back(pathInfo);
        }
        result["bip32_derivs"] = paths;
    }

    return result;
}

/**
 * Convert full PST to JSON.
 */
JSONValue PSTToJSON(const pst::PartiallySignedTransaction& pst) {
    JSONObject result;

    result["txid"] = pst.GetTxId().GetHex();
    result["version"] = static_cast<int64_t>(pst.version);
    result["is_complete"] = pst.IsComplete();

    if (pst.tx) {
        JSONObject txInfo;
        txInfo["version"] = static_cast<int64_t>(pst.tx->nVersion);
        txInfo["locktime"] = static_cast<int64_t>(pst.tx->nLockTime);
        txInfo["vin_count"] = static_cast<int64_t>(pst.tx->vin.size());
        txInfo["vout_count"] = static_cast<int64_t>(pst.tx->vout.size());
        result["tx"] = txInfo;
    }

    // Inputs
    JSONArray inputs;
    for (size_t i = 0; i < pst.inputs.size(); ++i) {
        inputs.push_back(PSTInputToJSON(pst.inputs[i], i));
    }
    result["inputs"] = inputs;

    // Outputs
    JSONArray outputs;
    for (size_t i = 0; i < pst.outputs.size(); ++i) {
        outputs.push_back(PSTOutputToJSON(pst.outputs[i], i));
    }
    result["outputs"] = outputs;

    // Fee estimate
    auto fee = pst.GetFee();
    if (fee) {
        result["fee"] = *fee;
    }

    return result;
}

// =============================================================================
// RPC Handlers
// =============================================================================

JSONValue createpst(const JSONRPCRequest& request) {
    // createpst [{"txid":"id","vout":n},...] [{"address":amount},...] ( locktime )
    if (request.params.size() < 2) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "createpst requires inputs and outputs");
    }

    // Parse inputs
    std::vector<COutPoint> inputs;
    auto inputsArray = request.params[0].getArray();
    for (const auto& inp : inputsArray) {
        auto obj = inp.getObject();
        auto txidOpt = uint256::FromHex(obj.at("txid").getString());
        if (!txidOpt) {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid txid");
        }
        uint32_t vout = static_cast<uint32_t>(obj.at("vout").getInt());
        inputs.emplace_back(*txidOpt, vout);
    }

    // Parse outputs
    std::vector<CTxOut> outputs;
    auto outputsArray = request.params[1].getArray();
    for (const auto& outp : outputsArray) {
        auto obj = outp.getObject();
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
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY,
                    std::string("Invalid address or script: ") + addr);
            }
            outputs.push_back(out);
        }
    }

    // Parse optional locktime
    uint32_t locktime = 0;
    if (request.params.size() > 2) {
        locktime = static_cast<uint32_t>(request.params[2].getInt());
    }

    // Create PST
    auto pst = pst::CreatePST(inputs, outputs, locktime);

    return pst.ToBase64();
}

JSONValue decodepst(const JSONRPCRequest& request) {
    // decodepst "pst"
    if (request.params.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "decodepst requires a PST string");
    }

    std::string pstStr = request.params[0].getString();

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    return PSTToJSON(*pstOpt);
}

JSONValue analyzepst(const JSONRPCRequest& request) {
    // analyzepst "pst"
    if (request.params.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "analyzepst requires a PST string");
    }

    std::string pstStr = request.params[0].getString();

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    auto analysis = pst::AnalyzePST(*pstOpt);

    JSONObject result;
    result["inputs_total"] = static_cast<int64_t>(analysis.inputs_total);
    result["inputs_signed"] = static_cast<int64_t>(analysis.inputs_signed);
    result["inputs_finalized"] = static_cast<int64_t>(analysis.inputs_finalized);
    result["is_complete"] = analysis.is_complete;
    result["is_signable"] = analysis.is_signable;

    if (analysis.fee) {
        result["estimated_fee"] = *analysis.fee;
    }

    if (!analysis.missing_utxo.empty()) {
        JSONArray missing;
        for (size_t idx : analysis.missing_utxo) {
            missing.push_back(static_cast<int64_t>(idx));
        }
        result["missing_utxo"] = missing;
    }

    if (!analysis.missing_sigs.empty()) {
        JSONArray missing;
        for (size_t idx : analysis.missing_sigs) {
            missing.push_back(static_cast<int64_t>(idx));
        }
        result["missing_sigs"] = missing;
    }

    // Per-input analysis
    JSONArray inputs;
    for (size_t i = 0; i < pstOpt->inputs.size(); ++i) {
        const auto& input = pstOpt->inputs[i];
        JSONObject inp;
        inp["index"] = static_cast<int64_t>(i);
        inp["has_utxo"] = input.HasUTXO();
        inp["is_finalized"] = input.IsFinalized();
        inp["signatures"] = static_cast<int64_t>(input.partial_sigs.size());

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
        inp["status"] = status;

        inputs.push_back(inp);
    }
    result["inputs"] = inputs;

    return result;
}

JSONValue combinepst(const JSONRPCRequest& request) {
    // combinepst ["pst1","pst2",...]
    if (request.params.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "combinepst requires array of PST strings");
    }

    auto pstArray = request.params[0].getArray();
    if (pstArray.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Must provide at least one PST");
    }

    std::vector<pst::PartiallySignedTransaction> psts;
    for (const auto& pstVal : pstArray) {
        pst::PSTError error;
        auto pstOpt = pst::DecodePST(pstVal.getString(), &error);
        if (!pstOpt) {
            throw JSONRPCError(RPC_DESERIALIZATION_ERROR,
                std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
        }
        psts.push_back(std::move(*pstOpt));
    }

    pst::PSTError error;
    auto combined = pst::CombinePSTs(psts, &error);
    if (!combined) {
        throw JSONRPCError(RPC_INVALID_PARAMETER,
            std::string("Failed to combine PSTs: ") + pst::PSTErrorString(error));
    }

    return combined->ToBase64();
}

JSONValue finalizepst(const JSONRPCRequest& request) {
    // finalizepst "pst" ( extract )
    if (request.params.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "finalizepst requires a PST string");
    }

    std::string pstStr = request.params[0].getString();
    bool extract = true;
    if (request.params.size() > 1) {
        extract = request.params[1].getBool();
    }

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR,
            std::string("Failed to decode PST: ") + pst::PSTErrorString(error));
    }

    auto& pst = *pstOpt;

    // Finalize all inputs
    size_t finalized = pst::FinalizePST(pst);

    JSONObject result;
    result["finalized_inputs"] = static_cast<int64_t>(finalized);
    result["complete"] = pst.IsComplete();

    if (extract && pst.IsComplete()) {
        auto txOpt = pst::ExtractTransaction(pst, &error);
        if (txOpt) {
            // Serialize transaction
            std::vector<uint8_t> txData;
            VectorWriter writer(txData);
            txOpt->Serialize(writer);
            result["hex"] = HexStr(txData);
            result["extracted"] = true;
        } else {
            result["extracted"] = false;
        }
    }

    result["pst"] = pst.ToBase64();

    return result;
}

JSONValue utxoupdatepst(const JSONRPCRequest& request) {
    // utxoupdatepst "pst" ( ["",{"desc":"str"},...] )
    if (request.params.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "utxoupdatepst requires a PST string");
    }

    std::string pstStr = request.params[0].getString();

    pst::PSTError error;
    auto pstOpt = pst::DecodePST(pstStr, &error);
    if (!pstOpt) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR,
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
    if (request.params.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "joinpsts requires array of PST strings");
    }

    auto pstArray = request.params[0].getArray();
    if (pstArray.size() < 2) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Must provide at least two PSTs");
    }

    // Parse all PSTs
    std::vector<pst::PartiallySignedTransaction> psts;
    for (const auto& pstVal : pstArray) {
        pst::PSTError error;
        auto pstOpt = pst::DecodePST(pstVal.getString(), &error);
        if (!pstOpt) {
            throw JSONRPCError(RPC_DESERIALIZATION_ERROR,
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
    if (request.params.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "converttopst requires a hex transaction");
    }

    std::string hexTx = request.params[0].getString();
    bool permitSigData = false;
    if (request.params.size() > 1) {
        permitSigData = request.params[1].getBool();
    }

    if (!IsHex(hexTx)) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "TX must be hex-encoded");
    }

    auto txData = ParseHex(hexTx);

    // Deserialize transaction
    CMutableTransaction mtx;
    try {
        DataStream stream(txData);
        mtx.Unserialize(stream);
    } catch (const std::exception& e) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR,
            std::string("TX decode failed: ") + e.what());
    }

    // Check for existing signatures if not permitted
    if (!permitSigData) {
        for (const auto& input : mtx.vin) {
            if (!input.scriptSig.empty()) {
                throw JSONRPCError(RPC_INVALID_PARAMETER,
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

std::vector<RPCCommand> GetPSTRPCCommands() {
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
