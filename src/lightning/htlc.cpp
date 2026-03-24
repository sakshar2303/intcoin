// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/htlc.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/random.h>
#include <script/interpreter.h>

#include <algorithm>

namespace lightning {

// ============================================================================
// Helper Functions
// ============================================================================

namespace {

// Compute SHA3-256 hash of data and return as uint256
uint256 HashSHA3(const std::vector<uint8_t>& data) {
    crypto::SHA3_256 hasher;
    hasher.Update(data);
    auto result = hasher.Finalize();
    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

// Compute Hash160 (first 20 bytes of SHA3-256)
std::vector<uint8_t> Hash160(const std::vector<uint8_t>& data) {
    auto hash = HashSHA3(data);
    return std::vector<uint8_t>(hash.begin(), hash.begin() + 20);
}

// Get pubkey as a vector
std::vector<uint8_t> PubKeyToVec(const wallet::CPubKey& pk) {
    return std::vector<uint8_t>(pk.begin(), pk.end());
}

// Convert to byte vector for script
std::vector<uint8_t> ToByteVector(const uint256& hash) {
    return std::vector<uint8_t>(hash.begin(), hash.end());
}

std::vector<uint8_t> ToByteVector(const std::vector<uint8_t>& vec) {
    return vec;
}

}  // anonymous namespace

// ============================================================================
// HtlcScriptBuilder
// ============================================================================

CScript HtlcScriptBuilder::BuildOfferedHtlcScript(
    const wallet::CPubKey& revocation_pubkey,
    const wallet::CPubKey& local_htlc_pubkey,
    const wallet::CPubKey& remote_htlc_pubkey,
    const uint256& payment_hash,
    uint32_t cltv_expiry)
{
    // Offered HTLC script per BOLT #3 (adapted for Dilithium5):
    //
    // # To remote node with revocation key
    // OP_DUP OP_HASH160 <RIPEMD160(revocationpubkey)> OP_EQUAL
    // OP_IF
    //     OP_CHECKSIG_DILITHIUM
    // OP_ELSE
    //     <remote_htlcpubkey> OP_SWAP OP_SIZE 32 OP_EQUAL
    //     OP_NOTIF
    //         # To local node via HTLC-timeout transaction (timelocked)
    //         OP_DROP 2 OP_SWAP <local_htlcpubkey> 2 OP_CHECKMULTISIG
    //     OP_ELSE
    //         # To remote node with preimage
    //         OP_HASH256 <payment_hash> OP_EQUALVERIFY
    //         OP_CHECKSIG_DILITHIUM
    //     OP_ENDIF
    // OP_ENDIF

    auto revocation_data = PubKeyToVec(revocation_pubkey);
    auto local_data = PubKeyToVec(local_htlc_pubkey);
    auto remote_data = PubKeyToVec(remote_htlc_pubkey);

    CScript script;

    // Revocation path
    script << OP_DUP;
    script << OP_HASH160;
    script << ToByteVector(Hash160(revocation_data));
    script << OP_EQUAL;
    script << OP_IF;
        script << OP_CHECKSIG_DILITHIUM;
    script << OP_ELSE;
        script << remote_data;
        script << OP_SWAP;
        script << OP_SIZE;
        script << 32;
        script << OP_EQUAL;
        script << OP_NOTIF;
            // Timeout path (needs 2-of-2 multisig)
            script << OP_DROP;
            script << OP_2;
            script << OP_SWAP;
            script << local_data;
            script << OP_2;
            script << OP_CHECKMULTISIG;
        script << OP_ELSE;
            // Success path (remote claims with preimage)
            script << OP_SHA256;
            script << ToByteVector(payment_hash);
            script << OP_EQUALVERIFY;
            script << OP_CHECKSIG_DILITHIUM;
        script << OP_ENDIF;
    script << OP_ENDIF;

    return script;
}

CScript HtlcScriptBuilder::BuildReceivedHtlcScript(
    const wallet::CPubKey& revocation_pubkey,
    const wallet::CPubKey& local_htlc_pubkey,
    const wallet::CPubKey& remote_htlc_pubkey,
    const uint256& payment_hash,
    uint32_t cltv_expiry)
{
    // Received HTLC script per BOLT #3 (adapted for Dilithium5):
    //
    // # To remote node with revocation key
    // OP_DUP OP_HASH160 <RIPEMD160(revocationpubkey)> OP_EQUAL
    // OP_IF
    //     OP_CHECKSIG_DILITHIUM
    // OP_ELSE
    //     <remote_htlcpubkey> OP_SWAP OP_SIZE 32 OP_EQUAL
    //     OP_IF
    //         # To local node via HTLC-success transaction
    //         OP_HASH256 <payment_hash> OP_EQUALVERIFY
    //         2 OP_SWAP <local_htlcpubkey> 2 OP_CHECKMULTISIG
    //     OP_ELSE
    //         # To remote node after timeout
    //         OP_DROP <cltv_expiry> OP_CHECKLOCKTIMEVERIFY OP_DROP
    //         OP_CHECKSIG_DILITHIUM
    //     OP_ENDIF
    // OP_ENDIF

    auto revocation_data = PubKeyToVec(revocation_pubkey);
    auto local_data = PubKeyToVec(local_htlc_pubkey);
    auto remote_data = PubKeyToVec(remote_htlc_pubkey);

    CScript script;

    // Revocation path
    script << OP_DUP;
    script << OP_HASH160;
    script << ToByteVector(Hash160(revocation_data));
    script << OP_EQUAL;
    script << OP_IF;
        script << OP_CHECKSIG_DILITHIUM;
    script << OP_ELSE;
        script << remote_data;
        script << OP_SWAP;
        script << OP_SIZE;
        script << 32;
        script << OP_EQUAL;
        script << OP_IF;
            // Success path (local claims with preimage)
            script << OP_SHA256;
            script << ToByteVector(payment_hash);
            script << OP_EQUALVERIFY;
            script << OP_2;
            script << OP_SWAP;
            script << local_data;
            script << OP_2;
            script << OP_CHECKMULTISIG;
        script << OP_ELSE;
            // Timeout path (remote claims after CLTV)
            script << OP_DROP;
            script << CScriptNum(cltv_expiry).getvch();
            script << OP_CHECKLOCKTIMEVERIFY;
            script << OP_DROP;
            script << OP_CHECKSIG_DILITHIUM;
        script << OP_ENDIF;
    script << OP_ENDIF;

    return script;
}

CScript HtlcScriptBuilder::BuildHtlcSuccessScript(
    const wallet::CPubKey& revocation_pubkey,
    const wallet::CPubKey& local_delayed_pubkey,
    uint16_t to_self_delay)
{
    // HTLC-success output script (same structure as to_local):
    //
    // OP_IF
    //     # Revocation path
    //     <revocationpubkey>
    // OP_ELSE
    //     <to_self_delay>
    //     OP_CHECKSEQUENCEVERIFY
    //     OP_DROP
    //     <local_delayed_pubkey>
    // OP_ENDIF
    // OP_CHECKSIG_DILITHIUM

    auto revocation_data = PubKeyToVec(revocation_pubkey);
    auto delayed_data = PubKeyToVec(local_delayed_pubkey);

    CScript script;
    script << OP_IF;
        script << revocation_data;
    script << OP_ELSE;
        script << CScriptNum(to_self_delay).getvch();
        script << OP_CHECKSEQUENCEVERIFY;
        script << OP_DROP;
        script << delayed_data;
    script << OP_ENDIF;
    script << OP_CHECKSIG_DILITHIUM;

    return script;
}

CScript HtlcScriptBuilder::BuildHtlcTimeoutScript(
    const wallet::CPubKey& revocation_pubkey,
    const wallet::CPubKey& local_delayed_pubkey,
    uint16_t to_self_delay)
{
    // HTLC-timeout uses the same script structure as HTLC-success
    return BuildHtlcSuccessScript(revocation_pubkey, local_delayed_pubkey, to_self_delay);
}

std::vector<std::vector<uint8_t>> HtlcScriptBuilder::BuildOfferedHtlcTimeoutWitness(
    const std::vector<uint8_t>& local_sig,
    const std::vector<uint8_t>& remote_sig,
    const CScript& witness_script)
{
    // Witness for timeout path: <> <remote_sig> <local_sig> <> <witness_script>
    // The empty elements are for the multisig dummy and the branch selection
    std::vector<std::vector<uint8_t>> witness;
    witness.push_back({});  // Multisig dummy (OP_0)
    witness.push_back(remote_sig);
    witness.push_back(local_sig);
    witness.push_back({});  // Empty for "not preimage" branch
    witness.push_back(std::vector<uint8_t>(witness_script.begin(), witness_script.end()));
    return witness;
}

std::vector<std::vector<uint8_t>> HtlcScriptBuilder::BuildReceivedHtlcSuccessWitness(
    const std::vector<uint8_t>& local_sig,
    const std::vector<uint8_t>& remote_sig,
    const uint256& preimage,
    const CScript& witness_script)
{
    // Witness for success path: <> <remote_sig> <local_sig> <preimage> <witness_script>
    std::vector<std::vector<uint8_t>> witness;
    witness.push_back({});  // Multisig dummy (OP_0)
    witness.push_back(remote_sig);
    witness.push_back(local_sig);
    witness.push_back(std::vector<uint8_t>(preimage.begin(), preimage.end()));
    witness.push_back(std::vector<uint8_t>(witness_script.begin(), witness_script.end()));
    return witness;
}

std::vector<std::vector<uint8_t>> HtlcScriptBuilder::BuildRevocationWitness(
    const std::vector<uint8_t>& revocation_sig,
    const CScript& witness_script)
{
    // Witness for revocation path: <revocation_sig> <revocation_pubkey> <1> <witness_script>
    std::vector<std::vector<uint8_t>> witness;
    witness.push_back(revocation_sig);
    // The pubkey is recovered from the signature in Dilithium
    witness.push_back({1});  // OP_TRUE for IF branch
    witness.push_back(std::vector<uint8_t>(witness_script.begin(), witness_script.end()));
    return witness;
}

uint256 HtlcScriptBuilder::ComputePaymentHash(const uint256& preimage)
{
    std::vector<uint8_t> data(preimage.begin(), preimage.end());
    return HashSHA3(data);
}

uint256 HtlcScriptBuilder::GeneratePreimage()
{
    uint256 preimage;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{preimage.data(), 32});
    return preimage;
}

bool HtlcScriptBuilder::VerifyPreimage(const uint256& preimage, const uint256& payment_hash)
{
    return ComputePaymentHash(preimage) == payment_hash;
}

// ============================================================================
// HtlcManager
// ============================================================================

void HtlcManager::Initialize(CAmount max_htlc_value_in_flight_mint,
                              size_t max_accepted_htlcs,
                              CAmount htlc_minimum_mint)
{
    m_max_htlc_value_in_flight_mint = max_htlc_value_in_flight_mint;
    m_max_accepted_htlcs = max_accepted_htlcs;
    m_htlc_minimum_mint = htlc_minimum_mint;
}

std::optional<uint64_t> HtlcManager::AddOutgoingHtlc(
    CAmount amount_mint,
    const uint256& payment_hash,
    uint32_t cltv_expiry,
    const std::vector<uint8_t>& onion_blob)
{
    // Validate
    if (amount_mint < m_htlc_minimum_mint) {
        return std::nullopt;
    }

    if (!CanAddHtlc(amount_mint)) {
        return std::nullopt;
    }

    // Create HTLC
    HTLC htlc;
    htlc.id = m_next_htlc_id++;
    htlc.direction = HtlcDirection::OFFERED;
    htlc.amount_mint = amount_mint;
    htlc.payment_hash = payment_hash;
    htlc.cltv_expiry = cltv_expiry;
    htlc.onion_blob = onion_blob;
    htlc.state = HtlcState::LOCAL_PROPOSED;

    m_htlcs.push_back(htlc);
    return htlc.id;
}

bool HtlcManager::AddIncomingHtlc(
    uint64_t id,
    CAmount amount_mint,
    const uint256& payment_hash,
    uint32_t cltv_expiry,
    const std::vector<uint8_t>& onion_blob)
{
    // Validate
    if (amount_mint < m_htlc_minimum_mint) {
        return false;
    }

    if (!CanAddHtlc(amount_mint)) {
        return false;
    }

    // Check for duplicate ID
    for (const auto& htlc : m_htlcs) {
        if (htlc.id == id && htlc.direction == HtlcDirection::RECEIVED) {
            return false;
        }
    }

    // Create HTLC
    HTLC htlc;
    htlc.id = id;
    htlc.direction = HtlcDirection::RECEIVED;
    htlc.amount_mint = amount_mint;
    htlc.payment_hash = payment_hash;
    htlc.cltv_expiry = cltv_expiry;
    htlc.onion_blob = onion_blob;
    htlc.state = HtlcState::REMOTE_PROPOSED;

    m_htlcs.push_back(htlc);
    return true;
}

bool HtlcManager::FulfillHtlc(uint64_t id, const uint256& preimage)
{
    for (auto& htlc : m_htlcs) {
        if (htlc.id == id && htlc.IsPending()) {
            // Verify preimage
            if (!HtlcScriptBuilder::VerifyPreimage(preimage, htlc.payment_hash)) {
                return false;
            }

            htlc.payment_preimage = preimage;
            htlc.state = HtlcState::FULFILLED;
            return true;
        }
    }
    return false;
}

bool HtlcManager::FailHtlc(uint64_t id, const std::vector<uint8_t>& reason)
{
    for (auto& htlc : m_htlcs) {
        if (htlc.id == id && htlc.IsPending()) {
            htlc.state = HtlcState::FAILED;
            return true;
        }
    }
    return false;
}

const HTLC* HtlcManager::GetHtlc(uint64_t id) const
{
    for (const auto& htlc : m_htlcs) {
        if (htlc.id == id) {
            return &htlc;
        }
    }
    return nullptr;
}

std::vector<const HTLC*> HtlcManager::GetPendingHtlcs() const
{
    std::vector<const HTLC*> result;
    for (const auto& htlc : m_htlcs) {
        if (htlc.IsPending()) {
            result.push_back(&htlc);
        }
    }
    return result;
}

std::vector<const HTLC*> HtlcManager::GetHtlcsForCommitment(
    uint64_t commitment_number,
    bool local_commitment) const
{
    std::vector<const HTLC*> result;

    for (const auto& htlc : m_htlcs) {
        bool include = false;

        if (local_commitment) {
            // For local commitment: include HTLCs we've acknowledged
            switch (htlc.state) {
                case HtlcState::LOCAL_COMMITTED:
                case HtlcState::LOCAL_IRREVOCABLY_COMMITTED:
                case HtlcState::REMOTE_COMMITTED:
                case HtlcState::REMOTE_IRREVOCABLY_COMMITTED:
                    include = true;
                    break;
                default:
                    break;
            }
        } else {
            // For remote commitment: include HTLCs they've acknowledged
            switch (htlc.state) {
                case HtlcState::REMOTE_COMMITTED:
                case HtlcState::REMOTE_IRREVOCABLY_COMMITTED:
                case HtlcState::LOCAL_COMMITTED:
                case HtlcState::LOCAL_IRREVOCABLY_COMMITTED:
                    include = true;
                    break;
                default:
                    break;
            }
        }

        if (include && htlc.state != HtlcState::FULFILLED &&
            htlc.state != HtlcState::FAILED &&
            htlc.state != HtlcState::REMOVED) {
            result.push_back(&htlc);
        }
    }

    return result;
}

void HtlcManager::OnCommitmentSigned(uint64_t commitment_number, bool local)
{
    for (auto& htlc : m_htlcs) {
        if (local) {
            if (htlc.state == HtlcState::LOCAL_PROPOSED) {
                htlc.state = HtlcState::LOCAL_COMMITTED;
                htlc.add_commitment_number = commitment_number;
            }
        } else {
            if (htlc.state == HtlcState::REMOTE_PROPOSED) {
                htlc.state = HtlcState::REMOTE_COMMITTED;
                htlc.add_commitment_number = commitment_number;
            }
        }
    }
}

void HtlcManager::OnRevocationReceived(uint64_t commitment_number)
{
    for (auto& htlc : m_htlcs) {
        if (htlc.state == HtlcState::LOCAL_COMMITTED) {
            htlc.state = HtlcState::LOCAL_IRREVOCABLY_COMMITTED;
        } else if (htlc.state == HtlcState::REMOTE_COMMITTED) {
            htlc.state = HtlcState::REMOTE_IRREVOCABLY_COMMITTED;
        }
    }
}

CAmount HtlcManager::GetTotalPendingMint() const
{
    CAmount total = 0;
    for (const auto& htlc : m_htlcs) {
        if (htlc.IsPending()) {
            total += htlc.amount_mint;
        }
    }
    return total;
}

CAmount HtlcManager::GetTotalOfferedMint() const
{
    CAmount total = 0;
    for (const auto& htlc : m_htlcs) {
        if (htlc.IsPending() && htlc.direction == HtlcDirection::OFFERED) {
            total += htlc.amount_mint;
        }
    }
    return total;
}

CAmount HtlcManager::GetTotalReceivedMint() const
{
    CAmount total = 0;
    for (const auto& htlc : m_htlcs) {
        if (htlc.IsPending() && htlc.direction == HtlcDirection::RECEIVED) {
            total += htlc.amount_mint;
        }
    }
    return total;
}

size_t HtlcManager::GetPendingCount() const
{
    size_t count = 0;
    for (const auto& htlc : m_htlcs) {
        if (htlc.IsPending()) {
            ++count;
        }
    }
    return count;
}

bool HtlcManager::CanAddHtlc(CAmount amount_mint) const
{
    // Check count limit
    if (GetPendingCount() >= m_max_accepted_htlcs) {
        return false;
    }

    // Check value in flight limit
    if (GetTotalPendingMint() + amount_mint > m_max_htlc_value_in_flight_mint) {
        return false;
    }

    return true;
}

std::vector<const HTLC*> HtlcManager::GetTimedOutHtlcs(uint32_t current_height) const
{
    std::vector<const HTLC*> result;
    for (const auto& htlc : m_htlcs) {
        if (htlc.IsPending() && htlc.IsExpired(current_height)) {
            result.push_back(&htlc);
        }
    }
    return result;
}

void HtlcManager::PruneRemovedHtlcs()
{
    m_htlcs.erase(
        std::remove_if(m_htlcs.begin(), m_htlcs.end(),
            [](const HTLC& htlc) { return htlc.state == HtlcState::REMOVED; }),
        m_htlcs.end());
}

// ============================================================================
// PaymentSecret
// ============================================================================

PaymentSecret::PaymentSecret()
{
    preimage = HtlcScriptBuilder::GeneratePreimage();
    payment_hash = HtlcScriptBuilder::ComputePaymentHash(preimage);
}

PaymentSecret::PaymentSecret(const uint256& preimage_)
    : preimage(preimage_)
{
    payment_hash = HtlcScriptBuilder::ComputePaymentHash(preimage);
}

}  // namespace lightning
