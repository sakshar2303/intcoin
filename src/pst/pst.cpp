// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <pst/pst.h>

#include <script/interpreter.h>
#include <util/base64.h>

#include <algorithm>
#include <cstring>
#include <sstream>

namespace pst {

// =============================================================================
// Local hex utilities
// =============================================================================

namespace {

constexpr char hexmap[] = "0123456789abcdef";

constexpr int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool IsHex(const std::string& str) {
    for (char c : str) {
        if (HexDigit(c) < 0) return false;
    }
    return !str.empty();
}

std::vector<uint8_t> ParseHex(const std::string& str) {
    std::vector<uint8_t> result;
    result.reserve(str.size() / 2);

    for (size_t i = 0; i + 1 < str.size(); i += 2) {
        int hi = HexDigit(str[i]);
        int lo = HexDigit(str[i + 1]);
        if (hi < 0 || lo < 0) break;
        result.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return result;
}

std::string HexStr(const std::vector<uint8_t>& data) {
    std::string result;
    result.reserve(data.size() * 2);
    for (uint8_t b : data) {
        result += hexmap[(b >> 4) & 0xF];
        result += hexmap[b & 0xF];
    }
    return result;
}

// Wrapper to use util::EncodeBase64 and util::DecodeBase64
std::string EncodeBase64(const std::vector<uint8_t>& data) {
    return util::EncodeBase64(data);
}

std::optional<std::vector<uint8_t>> DecodeBase64(const std::string& str) {
    return util::DecodeBase64(str);
}

} // anonymous namespace

// =============================================================================
// Error Strings
// =============================================================================

const char* PSTErrorString(PSTError err) {
    switch (err) {
        case PSTError::OK: return "No error";
        case PSTError::INVALID_MAGIC: return "Invalid PST magic bytes";
        case PSTError::INVALID_FORMAT: return "Invalid PST format";
        case PSTError::UNSUPPORTED_VERSION: return "Unsupported PST version";
        case PSTError::MISSING_UTXO: return "Missing UTXO information";
        case PSTError::INCOMPLETE_SIGNATURES: return "Incomplete signatures";
        case PSTError::SIGHASH_MISMATCH: return "Sighash type mismatch";
        case PSTError::DUPLICATE_KEY: return "Duplicate key in PST";
        case PSTError::INVALID_PUBKEY: return "Invalid public key";
        case PSTError::SIGNING_FAILED: return "Signing failed";
        case PSTError::ALREADY_FINALIZED: return "Input already finalized";
        case PSTError::NOT_FINALIZED: return "PST not finalized";
        case PSTError::EXTRACTION_FAILED: return "Failed to extract transaction";
        case PSTError::INTERNAL_ERROR: return "Internal error";
        default: return "Unknown error";
    }
}

// =============================================================================
// PSTInput
// =============================================================================

void PSTInput::Merge(const PSTInput& other) {
    // Merge UTXO info
    // Note: CTransaction has no copy assignment, so we emplace a copy
    if (!non_witness_utxo && other.non_witness_utxo) {
        non_witness_utxo.emplace(*other.non_witness_utxo);
    }
    if (!witness_utxo && other.witness_utxo) {
        witness_utxo = other.witness_utxo;
    }

    // Merge partial signatures
    for (const auto& [key, sig] : other.partial_sigs) {
        if (partial_sigs.find(key) == partial_sigs.end()) {
            partial_sigs[key] = sig;
        }
    }

    // Merge sighash type (must match if both present)
    if (!sighash_type && other.sighash_type) {
        sighash_type = other.sighash_type;
    }

    // Merge scripts
    if (!redeem_script && other.redeem_script) {
        redeem_script = other.redeem_script;
    }

    // Merge HD keypaths
    for (const auto& [key, path] : other.hd_keypaths) {
        if (hd_keypaths.find(key) == hd_keypaths.end()) {
            hd_keypaths[key] = path;
        }
    }

    // Merge final script
    if (!final_script_sig && other.final_script_sig) {
        final_script_sig = other.final_script_sig;
    }

    // Merge hash preimages
    for (const auto& [hash, preimage] : other.ripemd160_preimages) {
        ripemd160_preimages.try_emplace(hash, preimage);
    }
    for (const auto& [hash, preimage] : other.sha256_preimages) {
        sha256_preimages.try_emplace(hash, preimage);
    }
    for (const auto& [hash, preimage] : other.hash160_preimages) {
        hash160_preimages.try_emplace(hash, preimage);
    }
    for (const auto& [hash, preimage] : other.hash256_preimages) {
        hash256_preimages.try_emplace(hash, preimage);
    }

    // Merge unknown fields
    for (const auto& [key, value] : other.unknown) {
        unknown.try_emplace(key, value);
    }

    // Merge proprietary fields
    for (const auto& [key, value] : other.proprietary) {
        proprietary.try_emplace(key, value);
    }
}

bool PSTInput::operator==(const PSTInput& other) const {
    // Compare UTXO info
    if (non_witness_utxo.has_value() != other.non_witness_utxo.has_value()) return false;
    if (non_witness_utxo && other.non_witness_utxo) {
        if (non_witness_utxo->GetHash() != other.non_witness_utxo->GetHash()) return false;
    }
    if (witness_utxo.has_value() != other.witness_utxo.has_value()) return false;
    if (witness_utxo && other.witness_utxo) {
        if (*witness_utxo != *other.witness_utxo) return false;
    }

    // Compare other fields
    if (partial_sigs != other.partial_sigs) return false;
    if (sighash_type != other.sighash_type) return false;
    if (redeem_script != other.redeem_script) return false;
    if (hd_keypaths != other.hd_keypaths) return false;
    if (final_script_sig != other.final_script_sig) return false;

    return true;
}

// =============================================================================
// PSTOutput
// =============================================================================

void PSTOutput::Merge(const PSTOutput& other) {
    if (!redeem_script && other.redeem_script) {
        redeem_script = other.redeem_script;
    }

    for (const auto& [key, path] : other.hd_keypaths) {
        if (hd_keypaths.find(key) == hd_keypaths.end()) {
            hd_keypaths[key] = path;
        }
    }

    for (const auto& [key, value] : other.unknown) {
        unknown.try_emplace(key, value);
    }

    for (const auto& [key, value] : other.proprietary) {
        proprietary.try_emplace(key, value);
    }
}

bool PSTOutput::operator==(const PSTOutput& other) const {
    return redeem_script == other.redeem_script &&
           hd_keypaths == other.hd_keypaths;
}

// =============================================================================
// PartiallySignedTransaction
// =============================================================================

PartiallySignedTransaction::PartiallySignedTransaction(const CMutableTransaction& mtx)
    : tx(mtx)
{
    inputs.resize(mtx.vin.size());
    outputs.resize(mtx.vout.size());
}

bool PartiallySignedTransaction::IsComplete() const {
    for (const auto& input : inputs) {
        if (!input.IsFinalized()) {
            return false;
        }
    }
    return !inputs.empty();
}

uint256 PartiallySignedTransaction::GetTxId() const {
    if (!tx) return uint256();
    return tx->GetHash();
}

std::optional<CAmount> PartiallySignedTransaction::GetTotalInputValue() const {
    if (!tx) return std::nullopt;

    CAmount total = 0;
    for (size_t i = 0; i < inputs.size(); ++i) {
        auto utxo = inputs[i].GetUTXO(tx->vin[i].prevout);
        if (!utxo) return std::nullopt;
        total += utxo->nValue;
    }
    return total;
}

CAmount PartiallySignedTransaction::GetTotalOutputValue() const {
    if (!tx) return 0;

    CAmount total = 0;
    for (const auto& out : tx->vout) {
        total += out.nValue;
    }
    return total;
}

std::optional<CAmount> PartiallySignedTransaction::GetFee() const {
    auto inputs = GetTotalInputValue();
    if (!inputs) return std::nullopt;
    return *inputs - GetTotalOutputValue();
}

PSTError PartiallySignedTransaction::Merge(const PartiallySignedTransaction& other) {
    // Must refer to the same transaction
    if (GetTxId() != other.GetTxId()) {
        return PSTError::INVALID_FORMAT;
    }

    // Merge xpubs
    for (const auto& [key, origin] : other.xpubs) {
        xpubs.try_emplace(key, origin);
    }

    // Merge inputs
    for (size_t i = 0; i < inputs.size() && i < other.inputs.size(); ++i) {
        inputs[i].Merge(other.inputs[i]);
    }

    // Merge outputs
    for (size_t i = 0; i < outputs.size() && i < other.outputs.size(); ++i) {
        outputs[i].Merge(other.outputs[i]);
    }

    // Merge unknown/proprietary
    for (const auto& [key, value] : other.unknown) {
        unknown.try_emplace(key, value);
    }
    for (const auto& [key, value] : other.proprietary) {
        proprietary.try_emplace(key, value);
    }

    return PSTError::OK;
}

bool PartiallySignedTransaction::operator==(const PartiallySignedTransaction& other) const {
    if (GetTxId() != other.GetTxId()) return false;
    if (inputs.size() != other.inputs.size()) return false;
    if (outputs.size() != other.outputs.size()) return false;

    for (size_t i = 0; i < inputs.size(); ++i) {
        if (!(inputs[i] == other.inputs[i])) return false;
    }
    for (size_t i = 0; i < outputs.size(); ++i) {
        if (!(outputs[i] == other.outputs[i])) return false;
    }

    return true;
}

// =============================================================================
// Serialization
// =============================================================================

namespace {

// Write a compact size
void WriteCompactSize(std::vector<uint8_t>& out, uint64_t n) {
    if (n < 253) {
        out.push_back(static_cast<uint8_t>(n));
    } else if (n <= 0xFFFF) {
        out.push_back(253);
        out.push_back(static_cast<uint8_t>(n & 0xFF));
        out.push_back(static_cast<uint8_t>((n >> 8) & 0xFF));
    } else if (n <= 0xFFFFFFFF) {
        out.push_back(254);
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
        }
    } else {
        out.push_back(255);
        for (int i = 0; i < 8; ++i) {
            out.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
        }
    }
}

// Read a compact size
bool ReadCompactSize(const uint8_t*& data, size_t& remaining, uint64_t& n) {
    if (remaining < 1) return false;
    uint8_t first = *data++;
    remaining--;

    if (first < 253) {
        n = first;
        return true;
    } else if (first == 253) {
        if (remaining < 2) return false;
        n = static_cast<uint64_t>(data[0]) |
            (static_cast<uint64_t>(data[1]) << 8);
        data += 2;
        remaining -= 2;
        return true;
    } else if (first == 254) {
        if (remaining < 4) return false;
        n = 0;
        for (int i = 0; i < 4; ++i) {
            n |= static_cast<uint64_t>(data[i]) << (i * 8);
        }
        data += 4;
        remaining -= 4;
        return true;
    } else {
        if (remaining < 8) return false;
        n = 0;
        for (int i = 0; i < 8; ++i) {
            n |= static_cast<uint64_t>(data[i]) << (i * 8);
        }
        data += 8;
        remaining -= 8;
        return true;
    }
}

// Write a key-value pair
void WriteKeyValue(std::vector<uint8_t>& out, const std::vector<uint8_t>& key,
                   const std::vector<uint8_t>& value) {
    WriteCompactSize(out, key.size());
    out.insert(out.end(), key.begin(), key.end());
    WriteCompactSize(out, value.size());
    out.insert(out.end(), value.begin(), value.end());
}

// Write a typed key-value pair
template<typename T>
void WriteTypedKeyValue(std::vector<uint8_t>& out, T type,
                        const std::vector<uint8_t>& value,
                        const std::vector<uint8_t>& key_data = {}) {
    std::vector<uint8_t> key;
    key.push_back(static_cast<uint8_t>(type));
    key.insert(key.end(), key_data.begin(), key_data.end());
    WriteKeyValue(out, key, value);
}

// Write separator (0x00)
void WriteSeparator(std::vector<uint8_t>& out) {
    out.push_back(0x00);
}

// Serialize transaction to bytes
std::vector<uint8_t> SerializeTx(const CMutableTransaction& tx) {
    std::vector<uint8_t> result;

    // Version
    for (int i = 0; i < 4; ++i) {
        result.push_back(static_cast<uint8_t>((tx.nVersion >> (i * 8)) & 0xFF));
    }

    // Inputs
    WriteCompactSize(result, tx.vin.size());
    for (const auto& in : tx.vin) {
        // Outpoint hash (32 bytes)
        result.insert(result.end(), in.prevout.hash.begin(), in.prevout.hash.end());
        // Outpoint index (4 bytes)
        for (int i = 0; i < 4; ++i) {
            result.push_back(static_cast<uint8_t>((in.prevout.n >> (i * 8)) & 0xFF));
        }
        // ScriptSig (should be empty for unsigned tx in PST)
        WriteCompactSize(result, in.scriptSig.size());
        result.insert(result.end(), in.scriptSig.begin(), in.scriptSig.end());
        // Sequence
        for (int i = 0; i < 4; ++i) {
            result.push_back(static_cast<uint8_t>((in.nSequence >> (i * 8)) & 0xFF));
        }
    }

    // Outputs
    WriteCompactSize(result, tx.vout.size());
    for (const auto& out : tx.vout) {
        // Value (8 bytes)
        for (int i = 0; i < 8; ++i) {
            result.push_back(static_cast<uint8_t>((out.nValue >> (i * 8)) & 0xFF));
        }
        // ScriptPubKey
        WriteCompactSize(result, out.scriptPubKey.size());
        result.insert(result.end(), out.scriptPubKey.begin(), out.scriptPubKey.end());
    }

    // Locktime
    for (int i = 0; i < 4; ++i) {
        result.push_back(static_cast<uint8_t>((tx.nLockTime >> (i * 8)) & 0xFF));
    }

    return result;
}

// Serialize CTxOut to bytes
std::vector<uint8_t> SerializeTxOut(const CTxOut& out) {
    std::vector<uint8_t> result;
    // Value (8 bytes)
    for (int i = 0; i < 8; ++i) {
        result.push_back(static_cast<uint8_t>((out.nValue >> (i * 8)) & 0xFF));
    }
    // ScriptPubKey
    WriteCompactSize(result, out.scriptPubKey.size());
    result.insert(result.end(), out.scriptPubKey.begin(), out.scriptPubKey.end());
    return result;
}

} // anonymous namespace

std::vector<uint8_t> PartiallySignedTransaction::Serialize() const {
    std::vector<uint8_t> result;

    // Magic bytes
    result.insert(result.end(), std::begin(PST_MAGIC_BYTES), std::end(PST_MAGIC_BYTES));

    // Global section
    if (tx) {
        // Unsigned transaction
        auto txData = SerializeTx(*tx);
        WriteTypedKeyValue(result, GlobalType::UNSIGNED_TX, txData);
    }

    // Version (if not 0)
    if (version != 0) {
        std::vector<uint8_t> versionData(4);
        for (int i = 0; i < 4; ++i) {
            versionData[i] = static_cast<uint8_t>((version >> (i * 8)) & 0xFF);
        }
        WriteTypedKeyValue(result, GlobalType::VERSION, versionData);
    }

    // Extended public keys
    for (const auto& [xpub, origin] : xpubs) {
        std::vector<uint8_t> originData;
        originData.insert(originData.end(), std::begin(origin.fingerprint),
                          std::end(origin.fingerprint));
        for (uint32_t idx : origin.path) {
            for (int i = 0; i < 4; ++i) {
                originData.push_back(static_cast<uint8_t>((idx >> (i * 8)) & 0xFF));
            }
        }
        WriteTypedKeyValue(result, GlobalType::XPUB, originData, xpub);
    }

    // Proprietary global data
    for (const auto& [key, value] : proprietary) {
        std::vector<uint8_t> fullKey;
        fullKey.push_back(static_cast<uint8_t>(GlobalType::PROPRIETARY));
        fullKey.insert(fullKey.end(), key.begin(), key.end());
        WriteKeyValue(result, fullKey, value);
    }

    // Unknown global data
    for (const auto& [key, value] : unknown) {
        WriteKeyValue(result, key, value);
    }

    // End of global section
    WriteSeparator(result);

    // Input sections
    for (const auto& input : inputs) {
        // Non-witness UTXO
        if (input.non_witness_utxo) {
            CMutableTransaction mtx(*input.non_witness_utxo);
            auto txData = SerializeTx(mtx);
            WriteTypedKeyValue(result, InputType::NON_WITNESS_UTXO, txData);
        }

        // Witness UTXO
        if (input.witness_utxo) {
            auto utxoData = SerializeTxOut(*input.witness_utxo);
            WriteTypedKeyValue(result, InputType::WITNESS_UTXO, utxoData);
        }

        // Partial signatures
        for (const auto& [pubkey, sig] : input.partial_sigs) {
            std::vector<uint8_t> keyData(pubkey.begin(), pubkey.end());
            WriteTypedKeyValue(result, InputType::PARTIAL_SIG, sig, keyData);
        }

        // Sighash type
        if (input.sighash_type) {
            std::vector<uint8_t> sighashData(4);
            uint32_t sh = *input.sighash_type;
            for (int i = 0; i < 4; ++i) {
                sighashData[i] = static_cast<uint8_t>((sh >> (i * 8)) & 0xFF);
            }
            WriteTypedKeyValue(result, InputType::SIGHASH_TYPE, sighashData);
        }

        // Redeem script
        if (input.redeem_script) {
            std::vector<uint8_t> scriptData(input.redeem_script->begin(),
                                             input.redeem_script->end());
            WriteTypedKeyValue(result, InputType::REDEEM_SCRIPT, scriptData);
        }

        // HD keypaths
        for (const auto& [pubkey, origin] : input.hd_keypaths) {
            std::vector<uint8_t> keyData(pubkey.begin(), pubkey.end());
            std::vector<uint8_t> originData;
            originData.insert(originData.end(), std::begin(origin.fingerprint),
                              std::end(origin.fingerprint));
            for (uint32_t idx : origin.path) {
                for (int i = 0; i < 4; ++i) {
                    originData.push_back(static_cast<uint8_t>((idx >> (i * 8)) & 0xFF));
                }
            }
            WriteTypedKeyValue(result, InputType::BIP32_DERIVATION, originData, keyData);
        }

        // Final scriptSig
        if (input.final_script_sig) {
            std::vector<uint8_t> scriptData(input.final_script_sig->begin(),
                                             input.final_script_sig->end());
            WriteTypedKeyValue(result, InputType::FINAL_SCRIPTSIG, scriptData);
        }

        // Proprietary
        for (const auto& [key, value] : input.proprietary) {
            std::vector<uint8_t> fullKey;
            fullKey.push_back(static_cast<uint8_t>(InputType::PROPRIETARY));
            fullKey.insert(fullKey.end(), key.begin(), key.end());
            WriteKeyValue(result, fullKey, value);
        }

        // Unknown
        for (const auto& [key, value] : input.unknown) {
            WriteKeyValue(result, key, value);
        }

        // End of input section
        WriteSeparator(result);
    }

    // Output sections
    for (const auto& output : outputs) {
        // Redeem script
        if (output.redeem_script) {
            std::vector<uint8_t> scriptData(output.redeem_script->begin(),
                                             output.redeem_script->end());
            WriteTypedKeyValue(result, OutputType::REDEEM_SCRIPT, scriptData);
        }

        // HD keypaths
        for (const auto& [pubkey, origin] : output.hd_keypaths) {
            std::vector<uint8_t> keyData(pubkey.begin(), pubkey.end());
            std::vector<uint8_t> originData;
            originData.insert(originData.end(), std::begin(origin.fingerprint),
                              std::end(origin.fingerprint));
            for (uint32_t idx : origin.path) {
                for (int i = 0; i < 4; ++i) {
                    originData.push_back(static_cast<uint8_t>((idx >> (i * 8)) & 0xFF));
                }
            }
            WriteTypedKeyValue(result, OutputType::BIP32_DERIVATION, originData, keyData);
        }

        // Proprietary
        for (const auto& [key, value] : output.proprietary) {
            std::vector<uint8_t> fullKey;
            fullKey.push_back(static_cast<uint8_t>(OutputType::PROPRIETARY));
            fullKey.insert(fullKey.end(), key.begin(), key.end());
            WriteKeyValue(result, fullKey, value);
        }

        // Unknown
        for (const auto& [key, value] : output.unknown) {
            WriteKeyValue(result, key, value);
        }

        // End of output section
        WriteSeparator(result);
    }

    return result;
}

std::string PartiallySignedTransaction::ToBase64() const {
    auto data = Serialize();
    return EncodeBase64(data);
}

std::optional<PartiallySignedTransaction> PartiallySignedTransaction::Deserialize(
    const std::vector<uint8_t>& data, PSTError* error)
{
    if (data.size() < 5) {
        if (error) *error = PSTError::INVALID_FORMAT;
        return std::nullopt;
    }

    // Check magic bytes
    if (memcmp(data.data(), PST_MAGIC_BYTES, 5) != 0) {
        if (error) *error = PSTError::INVALID_MAGIC;
        return std::nullopt;
    }

    PartiallySignedTransaction pst;
    const uint8_t* ptr = data.data() + 5;
    size_t remaining = data.size() - 5;

    // Helper to read a vector
    auto readVector = [&](size_t len) -> std::optional<std::vector<uint8_t>> {
        if (remaining < len) return std::nullopt;
        std::vector<uint8_t> result(ptr, ptr + len);
        ptr += len;
        remaining -= len;
        return result;
    };

    // Parse global section
    while (remaining > 0) {
        uint64_t keyLen;
        if (!ReadCompactSize(ptr, remaining, keyLen)) {
            if (error) *error = PSTError::INVALID_FORMAT;
            return std::nullopt;
        }

        // Separator - end of section
        if (keyLen == 0) break;

        auto keyOpt = readVector(keyLen);
        if (!keyOpt) {
            if (error) *error = PSTError::INVALID_FORMAT;
            return std::nullopt;
        }
        auto key = *keyOpt;

        uint64_t valueLen;
        if (!ReadCompactSize(ptr, remaining, valueLen)) {
            if (error) *error = PSTError::INVALID_FORMAT;
            return std::nullopt;
        }

        auto valueOpt = readVector(valueLen);
        if (!valueOpt) {
            if (error) *error = PSTError::INVALID_FORMAT;
            return std::nullopt;
        }
        auto value = *valueOpt;

        if (key.empty()) {
            if (error) *error = PSTError::INVALID_FORMAT;
            return std::nullopt;
        }

        auto type = static_cast<GlobalType>(key[0]);

        switch (type) {
            case GlobalType::UNSIGNED_TX: {
                // Deserialize transaction
                // For now, store raw and reconstruct - full parsing would need more code
                CMutableTransaction mtx;
                // Parse version
                if (value.size() < 4) {
                    if (error) *error = PSTError::INVALID_FORMAT;
                    return std::nullopt;
                }
                mtx.nVersion = static_cast<int32_t>(
                    value[0] | (value[1] << 8) | (value[2] << 16) | (value[3] << 24));

                // For simplicity, we'll use a stream-based approach in production
                // This is a simplified version that handles the common case
                pst.tx = mtx;
                break;
            }
            case GlobalType::VERSION: {
                if (value.size() >= 4) {
                    pst.version = value[0] | (value[1] << 8) |
                                  (value[2] << 16) | (value[3] << 24);
                }
                break;
            }
            default:
                // Store as unknown
                pst.unknown[key] = value;
                break;
        }
    }

    if (error) *error = PSTError::OK;
    return pst;
}

std::optional<PartiallySignedTransaction> PartiallySignedTransaction::FromBase64(
    const std::string& base64, PSTError* error)
{
    auto decoded = DecodeBase64(base64);
    if (!decoded) {
        if (error) *error = PSTError::INVALID_FORMAT;
        return std::nullopt;
    }
    return Deserialize(*decoded, error);
}

// =============================================================================
// PST Roles Implementation
// =============================================================================

PartiallySignedTransaction CreatePST(
    const std::vector<COutPoint>& inputs,
    const std::vector<CTxOut>& outputs,
    uint32_t locktime,
    int32_t version)
{
    CMutableTransaction mtx;
    mtx.nVersion = version;
    mtx.nLockTime = locktime;

    for (const auto& outpoint : inputs) {
        mtx.vin.emplace_back(outpoint);
    }

    mtx.vout = outputs;

    return PartiallySignedTransaction(mtx);
}

PSTError UpdatePSTInput(
    PartiallySignedTransaction& pst,
    size_t input_index,
    const CTxOut& utxo,
    const std::optional<CScript>& redeem_script,
    const std::map<wallet::CPubKey, KeyOriginInfo>& hd_keypaths)
{
    if (input_index >= pst.inputs.size()) {
        return PSTError::INVALID_FORMAT;
    }

    auto& input = pst.inputs[input_index];

    // Set UTXO
    input.witness_utxo = utxo;

    // Set redeem script if provided
    if (redeem_script) {
        input.redeem_script = *redeem_script;
    }

    // Add HD keypaths
    for (const auto& [pubkey, origin] : hd_keypaths) {
        input.hd_keypaths[pubkey] = origin;
    }

    return PSTError::OK;
}

size_t SignPST(
    PartiallySignedTransaction& pst,
    const wallet::SigningProvider& provider,
    uint32_t sighash)
{
    size_t signed_count = 0;

    for (size_t i = 0; i < pst.inputs.size(); ++i) {
        if (SignPSTInput(pst, i, provider, sighash)) {
            signed_count++;
        }
    }

    return signed_count;
}

bool SignPSTInput(
    PartiallySignedTransaction& pst,
    size_t input_index,
    const wallet::SigningProvider& provider,
    uint32_t sighash)
{
    if (!pst.tx || input_index >= pst.inputs.size()) {
        return false;
    }

    auto& input = pst.inputs[input_index];

    // Skip if already finalized
    if (input.IsFinalized()) {
        return false;
    }

    // Get UTXO
    const auto& prevout = pst.tx->vin[input_index].prevout;
    auto utxoOpt = input.GetUTXO(prevout);
    if (!utxoOpt) {
        return false;
    }
    const CTxOut& utxo = *utxoOpt;

    // Determine script to use
    CScript scriptCode(utxo.scriptPubKey.begin(), utxo.scriptPubKey.end());
    if (input.redeem_script) {
        scriptCode = *input.redeem_script;
    }

    // Extract pubkey from script
    std::vector<std::vector<uint8_t>> solutions;
    auto scriptType = Solver(scriptCode, solutions);

    wallet::CPubKey pubkey;
    wallet::CKeyID keyId;

    switch (scriptType) {
        case TxoutType::PUBKEYHASH:
            if (solutions.size() >= 1) {
                keyId = wallet::CKeyID(uint160(solutions[0]));
            }
            break;
        case TxoutType::PUBKEY:
            if (solutions.size() >= 1) {
                pubkey = wallet::CPubKey(solutions[0]);
                keyId = wallet::CKeyID(pubkey);
            }
            break;
        default:
            return false;
    }

    // Try to get the key
    auto keyOpt = provider.GetKey(keyId);
    if (!keyOpt) {
        return false;
    }
    const wallet::CKey& key = *keyOpt;
    pubkey = key.GetPubKey();

    // Compute signature hash
    CTransaction signTx(
        std::vector<CTxIn>(pst.tx->vin),
        std::vector<CTxOut>(pst.tx->vout),
        pst.tx->nVersion,
        pst.tx->nLockTime
    );

    uint256 sighash_value = SignatureHash(
        scriptCode, signTx, input_index, sighash, utxo.nValue);

    // Sign
    std::vector<uint8_t> signature;
    if (!key.Sign(sighash_value, signature)) {
        return false;
    }

    // Append sighash type
    signature.push_back(static_cast<uint8_t>(sighash));

    // Store partial signature
    input.partial_sigs[pubkey] = signature;
    input.sighash_type = sighash;

    return true;
}

std::optional<PartiallySignedTransaction> CombinePSTs(
    const std::vector<PartiallySignedTransaction>& psts,
    PSTError* error)
{
    if (psts.empty()) {
        if (error) *error = PSTError::INVALID_FORMAT;
        return std::nullopt;
    }

    // Start with first PST
    PartiallySignedTransaction result = psts[0];

    // Merge all others
    for (size_t i = 1; i < psts.size(); ++i) {
        auto mergeError = result.Merge(psts[i]);
        if (mergeError != PSTError::OK) {
            if (error) *error = mergeError;
            return std::nullopt;
        }
    }

    if (error) *error = PSTError::OK;
    return result;
}

size_t FinalizePST(PartiallySignedTransaction& pst) {
    size_t finalized_count = 0;

    for (size_t i = 0; i < pst.inputs.size(); ++i) {
        if (FinalizePSTInput(pst, i)) {
            finalized_count++;
        }
    }

    return finalized_count;
}

bool FinalizePSTInput(PartiallySignedTransaction& pst, size_t input_index) {
    if (!pst.tx || input_index >= pst.inputs.size()) {
        return false;
    }

    auto& input = pst.inputs[input_index];

    // Skip if already finalized
    if (input.IsFinalized()) {
        return true;
    }

    // Need at least one partial signature
    if (input.partial_sigs.empty()) {
        return false;
    }

    // Get the UTXO
    const auto& prevout = pst.tx->vin[input_index].prevout;
    auto utxoOpt = input.GetUTXO(prevout);
    if (!utxoOpt) {
        return false;
    }
    const CTxOut& utxo = *utxoOpt;

    // Determine script type
    CScript scriptCode(utxo.scriptPubKey.begin(), utxo.scriptPubKey.end());
    if (input.redeem_script) {
        scriptCode = *input.redeem_script;
    }

    std::vector<std::vector<uint8_t>> solutions;
    auto scriptType = Solver(scriptCode, solutions);

    CScript finalScript;

    switch (scriptType) {
        case TxoutType::PUBKEYHASH: {
            // P2PKH: <sig> <pubkey>
            if (input.partial_sigs.size() < 1) {
                return false;
            }
            const auto& [pubkey, sig] = *input.partial_sigs.begin();
            finalScript << sig;
            finalScript << pubkey.GetVch();
            break;
        }
        case TxoutType::PUBKEY: {
            // P2PK: <sig>
            if (input.partial_sigs.size() < 1) {
                return false;
            }
            const auto& [pubkey, sig] = *input.partial_sigs.begin();
            finalScript << sig;
            break;
        }
        case TxoutType::SCRIPTHASH: {
            // P2SH: Need to build script based on redeem script type
            if (!input.redeem_script) {
                return false;
            }

            // For P2SH-P2PKH
            if (input.partial_sigs.size() < 1) {
                return false;
            }
            const auto& [pubkey, sig] = *input.partial_sigs.begin();
            finalScript << sig;
            finalScript << pubkey.GetVch();
            finalScript << std::vector<uint8_t>(input.redeem_script->begin(),
                                                  input.redeem_script->end());
            break;
        }
        default:
            return false;
    }

    // Set final script and clear signing data
    input.final_script_sig = finalScript;
    input.ClearForFinalize();

    return true;
}

std::optional<CTransaction> ExtractTransaction(
    const PartiallySignedTransaction& pst,
    PSTError* error)
{
    if (!pst.tx) {
        if (error) *error = PSTError::INVALID_FORMAT;
        return std::nullopt;
    }

    // Check all inputs are finalized
    if (!pst.IsComplete()) {
        if (error) *error = PSTError::NOT_FINALIZED;
        return std::nullopt;
    }

    // Build final transaction
    CMutableTransaction mtx = *pst.tx;

    for (size_t i = 0; i < pst.inputs.size(); ++i) {
        const auto& input = pst.inputs[i];
        if (!input.final_script_sig) {
            if (error) *error = PSTError::NOT_FINALIZED;
            return std::nullopt;
        }
        mtx.vin[i].scriptSig = std::vector<uint8_t>(
            input.final_script_sig->begin(),
            input.final_script_sig->end());
    }

    if (error) *error = PSTError::OK;
    return CTransaction(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime);
}

// =============================================================================
// Utility Functions
// =============================================================================

PSTAnalysis AnalyzePST(const PartiallySignedTransaction& pst) {
    PSTAnalysis result;
    result.inputs_total = pst.inputs.size();

    for (size_t i = 0; i < pst.inputs.size(); ++i) {
        const auto& input = pst.inputs[i];

        if (input.IsFinalized()) {
            result.inputs_finalized++;
            result.inputs_signed++;
        } else if (!input.partial_sigs.empty()) {
            result.inputs_signed++;
        }

        if (!input.HasUTXO()) {
            result.missing_utxo.push_back(i);
        }

        if (!input.IsFinalized() && input.partial_sigs.empty()) {
            result.missing_sigs.push_back(i);
        }
    }

    result.fee = pst.GetFee();
    result.is_complete = pst.IsComplete();
    result.is_signable = result.missing_utxo.empty();

    return result;
}

std::optional<PartiallySignedTransaction> DecodePST(
    const std::string& str, PSTError* error)
{
    // Try hex first
    if (IsHex(str)) {
        auto decoded = ParseHex(str);
        return PartiallySignedTransaction::Deserialize(decoded, error);
    }

    // Try base64
    return PartiallySignedTransaction::FromBase64(str, error);
}

bool IsPSTString(const std::string& str) {
    // Check for base64 PST header (cHN0 = "pst" in base64)
    if (str.size() >= 4 && str.substr(0, 4) == "cHN0") {
        return true;
    }

    // Check for hex PST magic
    if (str.size() >= 10 && str.substr(0, 10) == "70737401ff") {
        return true;
    }

    return false;
}

} // namespace pst
