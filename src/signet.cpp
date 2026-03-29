// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <signet.h>

#include <consensus/params.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <crypto/impl/sha3/sha3.h>
#include <util/logging.h>

#include <algorithm>
#include <cstring>
#include <vector>

/**
 * Find the witness commitment output in a coinbase transaction.
 *
 * Scans coinbase outputs for OP_RETURN with the witness commitment
 * magic bytes (0xaa21a9ed). Returns the output index, or -1 if not found.
 */
static int GetWitnessCommitmentIndex(const CBlock& block)
{
    int commitpos = -1;
    if (!block.vtx.empty()) {
        for (size_t o = 0; o < block.vtx[0]->vout.size(); o++) {
            const auto& spk = block.vtx[0]->vout[o].scriptPubKey;
            if (spk.size() >= 38 &&
                spk[0] == OP_RETURN &&
                spk[1] == 0x24 &&
                spk[2] == 0xaa &&
                spk[3] == 0x21 &&
                spk[4] == 0xa9 &&
                spk[5] == 0xed) {
                commitpos = static_cast<int>(o);
            }
        }
    }
    return commitpos;
}

/**
 * Extract and remove signet commitment data from a witness commitment output.
 *
 * Scans the scriptPubKey for pushdata sections starting with SIGNET_HEADER,
 * extracts the data after the header, and removes the section from the script.
 */
static std::optional<std::vector<uint8_t>> FetchAndClearCommitmentSection(
    std::vector<uint8_t>& scriptPubKey)
{
    CScript script(scriptPubKey.begin(), scriptPubKey.end());
    CScript::const_iterator pc = script.begin();

    opcodetype opcode;
    std::vector<uint8_t> data;

    // Skip OP_RETURN
    if (!script.GetOp(pc, opcode, data) || opcode != OP_RETURN) {
        return std::nullopt;
    }

    // Skip witness commitment hash
    if (!script.GetOp(pc, opcode, data)) {
        return std::nullopt;
    }

    // Look for signet header in remaining pushdata
    while (script.GetOp(pc, opcode, data)) {
        if (data.size() >= SIGNET_HEADER_LEN &&
            std::memcmp(data.data(), SIGNET_HEADER, SIGNET_HEADER_LEN) == 0) {
            // Found signet data - extract payload after header
            std::vector<uint8_t> solution(data.begin() + SIGNET_HEADER_LEN, data.end());

            // Rebuild script without the signet pushdata
            CScript cleaned;
            CScript::const_iterator pc2 = script.begin();
            opcodetype op2;
            std::vector<uint8_t> d2;

            while (script.GetOp(pc2, op2, d2)) {
                if (d2.size() >= SIGNET_HEADER_LEN &&
                    std::memcmp(d2.data(), SIGNET_HEADER, SIGNET_HEADER_LEN) == 0) {
                    continue; // Skip signet section
                }
                if (d2.empty()) {
                    cleaned << op2;
                } else {
                    cleaned << d2;
                }
            }
            scriptPubKey.assign(cleaned.begin(), cleaned.end());
            return solution;
        }
    }

    return std::nullopt;
}

/**
 * Compute merkle root from a list of transaction hashes.
 */
static uint256 ComputeMerkleRoot(std::vector<uint256> leaves)
{
    if (leaves.empty()) return uint256();

    while (leaves.size() > 1) {
        if (leaves.size() % 2 != 0) {
            leaves.push_back(leaves.back());
        }
        std::vector<uint256> next;
        for (size_t i = 0; i < leaves.size(); i += 2) {
            crypto::SHA3_256 hasher;
            hasher.Init();
            hasher.Update(crypto::ByteSpan{leaves[i].data(), 32});
            hasher.Update(crypto::ByteSpan{leaves[i + 1].data(), 32});
            auto hash = hasher.Finalize();
            uint256 result;
            std::memcpy(result.data(), hash.data(), 32);
            next.push_back(result);
        }
        leaves = std::move(next);
    }
    return leaves[0];
}

std::optional<SignetTxs> SignetTxs::Create(
    const CBlock& block,
    const std::vector<uint8_t>& challenge)
{
    if (block.vtx.empty()) {
        return std::nullopt;
    }

    // Find witness commitment output
    int commitpos = GetWitnessCommitmentIndex(block);
    if (commitpos == -1) {
        // No witness commitment - only valid for empty/trivial challenges
        if (challenge.empty()) {
            CMutableTransaction to_spend;
            to_spend.nVersion = 0;
            to_spend.vin.emplace_back(COutPoint());
            to_spend.vout.emplace_back(0, challenge);

            CMutableTransaction to_sign;
            to_sign.nVersion = 0;
            to_sign.vin.emplace_back(COutPoint(CTransaction(to_spend).GetHash(), 0));
            CScript op_ret;
            op_ret << OP_RETURN;
            to_sign.vout.emplace_back(0, std::vector<uint8_t>(op_ret.begin(), op_ret.end()));

            return SignetTxs{CTransaction(to_spend), CTransaction(to_sign)};
        }
        return std::nullopt;
    }

    // Make a mutable copy of the coinbase to extract signet data
    CMutableTransaction coinbase(*block.vtx[0]);
    std::vector<uint8_t> commitScript = coinbase.vout[commitpos].scriptPubKey;

    // Extract and remove signet solution from the commitment
    auto solution = FetchAndClearCommitmentSection(commitScript);

    // Update the coinbase with the cleaned commitment (no signet data)
    coinbase.vout[commitpos].scriptPubKey = commitScript;

    // Compute the modified merkle root (without signet solution)
    std::vector<uint256> leaves;
    leaves.push_back(CTransaction(coinbase).GetHash());
    for (size_t i = 1; i < block.vtx.size(); i++) {
        leaves.push_back(block.vtx[i]->GetHash());
    }
    uint256 modified_merkle_root = ComputeMerkleRoot(std::move(leaves));

    // Build block commitment data: nVersion + hashPrevBlock + modified_merkle_root + nTime
    // (nBits and nNonce deliberately excluded per BIP 325)
    std::vector<uint8_t> commitment(4 + 32 + 32 + 4);
    uint32_t version = block.nVersion;
    std::memcpy(commitment.data(), &version, 4);
    std::memcpy(commitment.data() + 4, block.hashPrevBlock.data(), 32);
    std::memcpy(commitment.data() + 36, modified_merkle_root.data(), 32);
    uint32_t ntime = block.nTime;
    std::memcpy(commitment.data() + 68, &ntime, 4);

    // Build virtual "to_spend" transaction
    CScript commitScript_cs;
    commitScript_cs << commitment;
    CMutableTransaction to_spend;
    to_spend.nVersion = 0;
    to_spend.nLockTime = 0;
    to_spend.vin.emplace_back(COutPoint(),
        std::vector<uint8_t>(commitScript_cs.begin(), commitScript_cs.end()));
    to_spend.vout.emplace_back(0, challenge);

    // Parse signet solution into scriptSig
    std::vector<uint8_t> solutionSig;
    if (solution && !solution->empty()) {
        solutionSig = *solution;
    }

    // Build virtual "to_sign" transaction
    CScript op_ret;
    op_ret << OP_RETURN;
    CMutableTransaction to_sign;
    to_sign.nVersion = 0;
    to_sign.nLockTime = 0;
    to_sign.vin.emplace_back(COutPoint(CTransaction(to_spend).GetHash(), 0), solutionSig);
    to_sign.vout.emplace_back(0, std::vector<uint8_t>(op_ret.begin(), op_ret.end()));

    return SignetTxs{CTransaction(to_spend), CTransaction(to_sign)};
}

bool CheckSignetBlockSolution(const CBlock& block, const Consensus::Params& params)
{
    // Genesis block is always valid
    if (block.hashPrevBlock.IsNull()) {
        return true;
    }

    // Empty challenge = permissive mode (any block is valid)
    if (params.signet_challenge.empty()) {
        return true;
    }

    auto signet_txs = SignetTxs::Create(block, params.signet_challenge);
    if (!signet_txs) {
        LOG_DEBUG(logging::Category::VALIDATION, "Signet: failed to create virtual transactions");
        return false;
    }

    const CScript challenge(params.signet_challenge.begin(), params.signet_challenge.end());
    const CScript scriptSig(signet_txs->m_to_sign.vin[0].scriptSig.begin(),
                             signet_txs->m_to_sign.vin[0].scriptSig.end());

    // Verify that the spending transaction satisfies the challenge
    ScriptError serror;
    TransactionSignatureChecker checker(
        &signet_txs->m_to_sign, 0,
        signet_txs->m_to_spend.vout[0].nValue);

    if (!VerifyScript(scriptSig, challenge, SCRIPT_VERIFY_NONE, checker, &serror)) {
        LOG_DEBUG(logging::Category::VALIDATION,
            FormatLogMessage("Signet: block signature verification failed: %s",
                ScriptErrorString(serror)));
        return false;
    }

    return true;
}
