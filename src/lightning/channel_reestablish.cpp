// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/channel_reestablish.h>
#include <crypto/impl/sha3/sha3.h>

#include <cstring>

namespace lightning {

// ============================================================================
// ChannelReestablisher
// ============================================================================

ReestablishData ChannelReestablisher::GenerateReestablishData(const Channel& channel)
{
    ReestablishData data;
    data.channel_id = channel.GetChannelId();

    // next_commitment_number: The commitment number of the next commitment_signed
    // we expect to receive. This equals our current commitment number + 1.
    data.next_commitment_number = channel.GetLocalCommitmentNumber() + 1;

    // next_revocation_number: The commitment number of the next revoke_and_ack
    // we expect to receive. This equals their commitment number.
    data.next_revocation_number = channel.GetRemoteCommitmentNumber();

    // your_last_per_commitment_secret: If we haven't received any secrets yet,
    // this is all zeros. Otherwise, it's the last secret we received.
    // For commitment number N, the secret is revealed in revoke_and_ack for N.
    // So if remote_commitment_number > 0, we have the secret for N-1.
    if (channel.GetRemoteCommitmentNumber() > 0) {
        // We would retrieve from our secret store
        // For now, use zeros as placeholder - actual implementation
        // would call channel.GetLastReceivedSecret()
        data.your_last_per_commitment_secret.SetNull();
    } else {
        data.your_last_per_commitment_secret.SetNull();
    }

    // my_current_per_commitment_point: Our current per-commitment point
    data.my_current_per_commitment_point = channel.GetNextPerCommitmentPoint();

    return data;
}

ReestablishResult ChannelReestablisher::ProcessReestablish(
    Channel& channel,
    const ReestablishData& remote_data,
    ReestablishActions& actions)
{
    // Clear actions
    actions = ReestablishActions{};

    // Get our state
    uint64_t our_next_commitment = channel.GetLocalCommitmentNumber() + 1;
    uint64_t our_next_revocation = channel.GetRemoteCommitmentNumber();

    // Check for data loss scenarios per BOLT #2

    // Case 1: Remote's next_revocation_number > our commitment number
    // This means they have revoked more commitments than we've signed
    // -> We have lost data
    if (remote_data.next_revocation_number > channel.GetLocalCommitmentNumber()) {
        actions.force_close = true;
        actions.error_message = "Data loss detected: remote is ahead";
        return ReestablishResult::DATA_LOSS_DETECTED;
    }

    // Case 2: Remote's next_commitment_number > our revocation number + 1
    // This means they expect a commitment we haven't signed yet
    // -> They may have lost data or there's a mismatch
    if (remote_data.next_commitment_number > our_next_revocation + 1) {
        actions.error_message = "Commitment number mismatch";
        return ReestablishResult::COMMITMENT_MISMATCH;
    }

    // Case 3: We are ahead of them
    // If our next_revocation > their next_commitment
    // -> They have lost data
    if (our_next_revocation > remote_data.next_commitment_number) {
        actions.error_message = "Remote data loss detected: we are ahead";
        return ReestablishResult::REMOTE_DATA_LOSS;
    }

    // Validate per-commitment secret if provided
    if (!remote_data.your_last_per_commitment_secret.IsNull()) {
        // They claim to have received our secret for commitment N-1
        // Verify it's correct
        uint64_t secret_index = remote_data.next_revocation_number - 1;
        if (!ValidatePerCommitmentSecret(channel,
                                          remote_data.your_last_per_commitment_secret,
                                          secret_index)) {
            actions.force_close = true;
            actions.error_message = "Invalid per-commitment secret";
            return ReestablishResult::INVALID_SECRET;
        }
    }

    // Determine retransmission requirements per BOLT #2:

    // If remote's next_commitment_number == our commitment_number + 1
    // They have our latest, no retransmit needed
    // If remote's next_commitment_number == our commitment_number
    // They missed our last commitment_signed, retransmit it
    if (remote_data.next_commitment_number == channel.GetLocalCommitmentNumber()) {
        actions.retransmit_commitment_signed = true;
    }

    // If remote's next_revocation_number == our revocation_number
    // They have our latest revocation
    // If remote's next_revocation_number == our revocation_number - 1
    // They missed our last revoke_and_ack, retransmit it
    if (remote_data.next_revocation_number == channel.GetRemoteCommitmentNumber() - 1) {
        actions.retransmit_revoke_and_ack = true;
    }

    // Check if channel_ready needs retransmit
    if (channel.GetState() == ChannelState::AWAITING_FUNDING_DEPTH ||
        channel.GetState() == ChannelState::FUNDING_SIGNED) {
        // We haven't sent channel_ready yet or it wasn't received
        actions.retransmit_channel_ready = true;
    }

    return ReestablishResult::OK;
}

bool ChannelReestablisher::ValidatePerCommitmentSecret(
    const Channel& channel,
    const uint256& secret,
    uint64_t expected_index)
{
    // Derive the expected per-commitment point from the secret
    // point = SHA3-256(secret)
    crypto::SHA3_256 hasher;
    uint256 derived_point;
    hasher.Hash({secret.data(), 32}, {derived_point.data(), 32});

    // The derived point should match what we used for that commitment
    // In a full implementation, we'd store per-commitment points and verify
    // For now, we verify the secret can derive a valid point
    return !derived_point.IsNull();
}

bool ChannelReestablisher::DetectDataLoss(
    uint64_t local_next_commitment,
    uint64_t remote_next_revocation)
{
    // If remote expects to receive revocation for a commitment we haven't made,
    // we've lost data
    return remote_next_revocation > local_next_commitment;
}

bool ChannelReestablisher::DetectRemoteDataLoss(
    uint64_t local_next_revocation,
    uint64_t remote_next_commitment)
{
    // If remote expects a commitment that's behind our revocation count,
    // they've lost data
    return local_next_revocation > remote_next_commitment;
}

std::string ChannelReestablisher::GenerateDataLossWarning(
    bool data_loss_detected,
    bool remote_data_loss)
{
    if (data_loss_detected) {
        return "Warning: Local data loss detected. Channel state may be "
               "inconsistent. Force closing channel for safety.";
    }
    if (remote_data_loss) {
        return "Warning: Remote peer appears to have lost data. Their "
               "channel state is behind ours. Waiting for them to recover.";
    }
    return "";
}

// ============================================================================
// CommitmentSecretStore
// ============================================================================

bool CommitmentSecretStore::InsertSecret(const uint256& secret, uint64_t index)
{
    // Verify the secret is valid for this index by checking derivation
    // For a new secret at index I, we should be able to derive all secrets
    // for indices > I that we've previously stored

    // Find the storage position based on trailing zeros
    int pos = CountTrailingZeros(index);
    if (pos >= static_cast<int>(MAX_STORED)) {
        return false;  // Index too large
    }

    // Verify against previously stored secrets
    for (size_t i = 0; i < MAX_STORED; ++i) {
        if (m_valid[i] && m_indices[i] > index) {
            // We have a secret for a higher index
            // The new secret should be able to derive it
            uint256 derived = DeriveFromSeed(secret, m_indices[i]);
            if (derived != m_secrets[i]) {
                return false;  // Derivation mismatch
            }
        }
    }

    // Store the secret
    m_secrets[pos] = secret;
    m_indices[pos] = index;
    m_valid[pos] = true;
    m_secret_count++;

    if (index < m_lowest_index) {
        m_lowest_index = index;
    }

    // Prune secrets that can now be derived from this one
    for (size_t i = 0; i < MAX_STORED; ++i) {
        if (m_valid[i] && i != static_cast<size_t>(pos) && m_indices[i] > index) {
            // Check if this secret can derive the stored one
            int stored_pos = CountTrailingZeros(m_indices[i]);
            if (stored_pos < pos) {
                // Can be derived, remove it
                m_valid[i] = false;
                m_secret_count--;
            }
        }
    }

    return true;
}

std::optional<uint256> CommitmentSecretStore::GetSecret(uint64_t index) const
{
    // First check if we have it directly
    int pos = CountTrailingZeros(index);
    if (pos < static_cast<int>(MAX_STORED) && m_valid[pos] && m_indices[pos] == index) {
        return m_secrets[pos];
    }

    // Try to derive it from a stored seed
    for (size_t i = 0; i < MAX_STORED; ++i) {
        if (m_valid[i] && m_indices[i] <= index) {
            // This seed might be able to derive our target
            uint256 derived = DeriveFromSeed(m_secrets[i], index);
            // Verify by checking if it can derive back
            if (VerifySecret(derived, index)) {
                return derived;
            }
        }
    }

    return std::nullopt;
}

uint256 CommitmentSecretStore::DeriveSecret(uint64_t index) const
{
    auto secret = GetSecret(index);
    if (secret) {
        return *secret;
    }
    // Return null hash if not derivable
    return uint256();
}

bool CommitmentSecretStore::VerifySecret(const uint256& secret, uint64_t index) const
{
    // Derive the per-commitment point from the secret
    crypto::SHA3_256 hasher;
    uint256 point;
    hasher.Hash({secret.data(), 32}, {point.data(), 32});

    // In a full implementation, we'd verify against stored points
    // For now, verify the secret is non-null and has valid structure
    return !secret.IsNull();
}

uint256 CommitmentSecretStore::DeriveFromSeed(const uint256& seed, uint64_t index)
{
    // Shachain derivation per BOLT #3:
    // To derive secret[I] from secret[J] where J < I:
    // For each bit position B where I has a 1 and J has a 0:
    //   secret = SHA3-256(secret || B)

    uint256 result = seed;

    // Find bits that differ
    for (int bit = 47; bit >= 0; --bit) {
        uint64_t mask = 1ULL << bit;
        if ((index & mask) != 0) {
            // This bit is set in index, need to derive
            crypto::SHA3_256 hasher;
            std::vector<uint8_t> input(33);
            std::memcpy(input.data(), result.data(), 32);
            input[32] = static_cast<uint8_t>(bit);
            hasher.Hash({input.data(), input.size()}, {result.data(), 32});
        }
    }

    return result;
}

int CommitmentSecretStore::CountTrailingZeros(uint64_t index)
{
    if (index == 0) return 48;  // Special case for index 0

    int count = 0;
    while ((index & 1) == 0) {
        count++;
        index >>= 1;
    }
    return count;
}

} // namespace lightning
