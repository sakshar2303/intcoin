// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MINING_COINBASE_H
#define INTCOIN_MINING_COINBASE_H

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <script/script.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Consensus {
struct Params;
}

namespace mining {

/**
 * Extra nonce for coinbase transaction.
 *
 * Used to create unique coinbase txids when multiple miners
 * work on the same block template.
 */
struct ExtraNonce {
    uint64_t nonce1{0};     // Pool-assigned (fixed per worker)
    uint64_t nonce2{0};     // Worker-incremented

    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize extra nonce from bytes.
     *
     * @deprecated Use TryDeserialize for explicit error handling.
     * Returns zeroed nonce if data is too small, which may mask errors.
     */
    static ExtraNonce Deserialize(const std::vector<uint8_t>& data);

    /**
     * Deserialize extra nonce with explicit error handling.
     *
     * SECURITY: Prefer this over Deserialize() to distinguish between
     * an intentional zero nonce and a deserialization failure.
     *
     * @param data Input data (must be at least 16 bytes)
     * @return ExtraNonce if successful, nullopt if data is invalid
     */
    static std::optional<ExtraNonce> TryDeserialize(const std::vector<uint8_t>& data);
};

/**
 * Coinbase commitment data.
 *
 * Contains witness commitment and other commitments for the coinbase.
 */
struct CoinbaseCommitment {
    uint256 hashWitnessRoot;    // Merkle root of witness data
    std::vector<uint8_t> nonce; // Witness nonce (32 bytes)

    bool IsValid() const { return !nonce.empty(); }
};

/**
 * Coinbase transaction builder.
 *
 * Creates the coinbase transaction for a new block, including:
 * - Block reward output to miner
 * - Height commitment in scriptSig (BIP34)
 * - Optional extra nonce for pool mining
 * - Optional witness commitment (SegWit)
 * - Optional coinbase message
 */
class CoinbaseBuilder {
public:
    CoinbaseBuilder() = default;

    /**
     * Set the block height (required for BIP34 commitment).
     */
    CoinbaseBuilder& SetHeight(int32_t height);

    /**
     * Set the block subsidy.
     */
    CoinbaseBuilder& SetSubsidy(CAmount subsidy);

    /**
     * Set transaction fees to collect.
     */
    CoinbaseBuilder& SetFees(CAmount fees);

    /**
     * Set the output script for the reward.
     */
    CoinbaseBuilder& SetOutputScript(const CScript& script);

    /**
     * Set extra nonce for pool mining.
     */
    CoinbaseBuilder& SetExtraNonce(const ExtraNonce& extraNonce);

    /**
     * Set coinbase message (up to ~90 bytes after height).
     */
    CoinbaseBuilder& SetMessage(const std::string& message);

    /**
     * Set witness commitment (for SegWit blocks).
     */
    CoinbaseBuilder& SetWitnessCommitment(const CoinbaseCommitment& commitment);

    /**
     * Build the coinbase transaction.
     *
     * @return Coinbase transaction, or nullptr on error
     */
    CTransactionRef Build() const;

    /**
     * Get the total coinbase value (subsidy + fees).
     */
    CAmount GetTotalValue() const { return m_subsidy + m_fees; }

private:
    int32_t m_height{0};
    CAmount m_subsidy{0};
    CAmount m_fees{0};
    CScript m_outputScript;
    ExtraNonce m_extraNonce;
    std::string m_message;
    CoinbaseCommitment m_witnessCommitment;

    CScript BuildScriptSig() const;
};

/**
 * Create a simple coinbase transaction.
 *
 * @param height Block height
 * @param outputScript Script for reward output
 * @param subsidy Block subsidy
 * @param fees Transaction fees
 * @param message Optional coinbase message
 * @return Coinbase transaction
 */
CTransactionRef CreateCoinbase(
    int32_t height,
    const CScript& outputScript,
    CAmount subsidy,
    CAmount fees = 0,
    const std::string& message = "");

/**
 * Calculate coinbase scriptSig for BIP34 height encoding.
 *
 * @param height Block height
 * @return Script containing serialized height
 */
CScript HeightScript(int32_t height);

/**
 * Extract height from coinbase scriptSig (BIP34).
 *
 * @param scriptSig Coinbase input scriptSig
 * @return Height, or -1 if invalid
 */
int32_t ExtractHeight(const CScript& scriptSig);

} // namespace mining

#endif // INTCOIN_MINING_COINBASE_H
