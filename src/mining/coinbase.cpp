// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mining/coinbase.h>

#include <consensus/params.h>
#include <util/serialize.h>

namespace mining {

// ============================================================================
// ExtraNonce
// ============================================================================

std::vector<uint8_t> ExtraNonce::Serialize() const
{
    std::vector<uint8_t> data;
    data.reserve(16);

    // Serialize nonce1 and nonce2 as little-endian
    for (int i = 0; i < 8; ++i) {
        data.push_back(static_cast<uint8_t>(nonce1 >> (i * 8)));
    }
    for (int i = 0; i < 8; ++i) {
        data.push_back(static_cast<uint8_t>(nonce2 >> (i * 8)));
    }

    return data;
}

ExtraNonce ExtraNonce::Deserialize(const std::vector<uint8_t>& data)
{
    ExtraNonce result;
    if (data.size() < 16) {
        return result;
    }

    result.nonce1 = 0;
    result.nonce2 = 0;

    for (int i = 0; i < 8; ++i) {
        result.nonce1 |= static_cast<uint64_t>(data[i]) << (i * 8);
    }
    for (int i = 0; i < 8; ++i) {
        result.nonce2 |= static_cast<uint64_t>(data[8 + i]) << (i * 8);
    }

    return result;
}

// ============================================================================
// CoinbaseBuilder
// ============================================================================

CoinbaseBuilder& CoinbaseBuilder::SetHeight(int32_t height)
{
    m_height = height;
    return *this;
}

CoinbaseBuilder& CoinbaseBuilder::SetSubsidy(CAmount subsidy)
{
    m_subsidy = subsidy;
    return *this;
}

CoinbaseBuilder& CoinbaseBuilder::SetFees(CAmount fees)
{
    m_fees = fees;
    return *this;
}

CoinbaseBuilder& CoinbaseBuilder::SetOutputScript(const CScript& script)
{
    m_outputScript = script;
    return *this;
}

CoinbaseBuilder& CoinbaseBuilder::SetExtraNonce(const ExtraNonce& extraNonce)
{
    m_extraNonce = extraNonce;
    return *this;
}

CoinbaseBuilder& CoinbaseBuilder::SetMessage(const std::string& message)
{
    m_message = message;
    return *this;
}

CoinbaseBuilder& CoinbaseBuilder::SetWitnessCommitment(const CoinbaseCommitment& commitment)
{
    m_witnessCommitment = commitment;
    return *this;
}

CScript CoinbaseBuilder::BuildScriptSig() const
{
    CScript script;

    // BIP34: Height in scriptSig
    script = HeightScript(m_height);

    // Extra nonce
    auto extraNonceData = m_extraNonce.Serialize();
    if (!extraNonceData.empty()) {
        script << extraNonceData;
    }

    // Coinbase message (truncate if too long)
    if (!m_message.empty()) {
        std::string msg = m_message;
        // Leave room for height (max 5 bytes) and extra nonce (16 bytes)
        const size_t maxMsgLen = 100 - 21;
        if (msg.size() > maxMsgLen) {
            msg = msg.substr(0, maxMsgLen);
        }
        script << std::vector<uint8_t>(msg.begin(), msg.end());
    }

    return script;
}

CTransactionRef CoinbaseBuilder::Build() const
{
    CMutableTransaction tx;
    tx.nVersion = CTransaction::CURRENT_VERSION;
    tx.nLockTime = 0;

    // Coinbase input (null prevout)
    CTxIn txin;
    txin.prevout.hash.SetNull();
    txin.prevout.n = 0xFFFFFFFF;
    txin.scriptSig = BuildScriptSig();
    txin.nSequence = 0xFFFFFFFF;
    tx.vin.push_back(std::move(txin));

    // Reward output
    CAmount totalValue = m_subsidy + m_fees;
    if (totalValue > 0 && m_outputScript.size() > 0) {
        CTxOut txout;
        txout.nValue = totalValue;
        txout.scriptPubKey = m_outputScript;
        tx.vout.push_back(std::move(txout));
    }

    // Witness commitment output (OP_RETURN)
    if (m_witnessCommitment.IsValid()) {
        CTxOut commitmentOut;
        commitmentOut.nValue = 0;

        // Build witness commitment script
        // OP_RETURN <commitment>
        CScript commitmentScript;
        commitmentScript << OP_RETURN;

        // Witness commitment header (0xaa21a9ed) + 32 byte hash
        std::vector<uint8_t> commitment;
        commitment.push_back(0xaa);
        commitment.push_back(0x21);
        commitment.push_back(0xa9);
        commitment.push_back(0xed);
        commitment.insert(commitment.end(),
                         m_witnessCommitment.hashWitnessRoot.begin(),
                         m_witnessCommitment.hashWitnessRoot.end());

        commitmentScript << commitment;
        commitmentOut.scriptPubKey = commitmentScript;
        tx.vout.push_back(std::move(commitmentOut));
    }

    return MakeTransactionRef(tx);
}

// ============================================================================
// Helper Functions
// ============================================================================

CTransactionRef CreateCoinbase(
    int32_t height,
    const CScript& outputScript,
    CAmount subsidy,
    CAmount fees,
    const std::string& message)
{
    CoinbaseBuilder builder;
    builder.SetHeight(height)
           .SetSubsidy(subsidy)
           .SetFees(fees)
           .SetOutputScript(outputScript);

    if (!message.empty()) {
        builder.SetMessage(message);
    }

    return builder.Build();
}

CScript HeightScript(int32_t height)
{
    CScript script;

    // Use CScript's operator<< for int64_t which handles encoding
    script << static_cast<int64_t>(height);

    return script;
}

int32_t ExtractHeight(const CScript& scriptSig)
{
    if (scriptSig.empty()) {
        return -1;
    }

    // First byte is the opcode/length
    uint8_t opcode = scriptSig[0];

    // OP_0 represents 0
    if (opcode == static_cast<uint8_t>(OP_0)) {
        return 0;
    }

    // OP_1 through OP_16 (0x51-0x60) represent 1-16
    if (opcode >= static_cast<uint8_t>(OP_1) && opcode <= static_cast<uint8_t>(OP_16)) {
        return static_cast<int32_t>(opcode) - static_cast<int32_t>(OP_1) + 1;
    }

    // Direct push (1-75 bytes)
    if (opcode >= 1 && opcode <= 75) {
        size_t len = opcode;
        if (scriptSig.size() < 1 + len) {
            return -1;
        }

        // Decode as little-endian integer
        int32_t height = 0;
        bool negative = false;

        if (len > 0) {
            negative = (scriptSig[len] & 0x80) != 0;
        }

        for (size_t i = 0; i < len && i < 4; ++i) {
            uint8_t byte = scriptSig[1 + i];
            if (i == len - 1 && negative) {
                byte &= 0x7F;
            }
            height |= static_cast<int32_t>(byte) << (i * 8);
        }

        if (negative) {
            height = -height;
        }

        return height;
    }

    return -1;
}

} // namespace mining
