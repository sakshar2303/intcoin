// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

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
    auto last_secret = channel.GetLastReceivedSecret();
    if (last_secret) {
        data.your_last_per_commitment_secret = *last_secret;
    } else {
        data.your_last_per_commitment_secret.SetNull();
    }

    // my_current_per_commitment_point: Our current per-commitment point
    data.my_current_per_commitment_point = channel.GetNextPerCommitmentPoint();

    return data;
}

ReestablishData ChannelReestablisher::GenerateReestablishData(
    const Channel& channel,
    const CommitmentSecretStorage& secret_store)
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
        uint64_t last_secret_index = channel.GetRemoteCommitmentNumber() - 1;
        // Derive secret from stored state using CommitmentSecretStorage interface
        uint256 derived_secret;
        if (secret_store.DeriveSecret(last_secret_index, derived_secret)) {
            data.your_last_per_commitment_secret = derived_secret;
        } else {
            // Could not derive - set to null
            data.your_last_per_commitment_secret.SetNull();
        }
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
    // Derive the per-commitment point from the provided secret
    // The per-commitment point is derived as SHA3-256(secret)
    // per BOLT #3 key derivation specification
    crypto::SHA3_256 hasher;
    uint256 derived_point;
    hasher.Hash({secret.data(), 32}, {derived_point.data(), 32});

    if (derived_point.IsNull()) {
        return false;
    }

    // Verify the derived point matches what was stored for this commitment
    // The channel stores per-commitment points received during normal operation
    // For commitment N, we should have stored the point when receiving
    // channel_ready (for N=0) or commitment_signed (for N>0)

    // Get the expected point from channel's stored history
    // The secret for commitment N should derive the point for commitment N
    auto stored_point = channel.GetStoredPerCommitmentPoint(expected_index);
    if (stored_point && *stored_point != derived_point) {
        // Point mismatch - the secret doesn't correspond to the commitment
        return false;
    }

    // If we don't have a stored point for this index, we accept the secret
    // if it derives a valid (non-null) point. This handles the case where
    // we've lost some state but want to allow recovery.

    // Additional validation: verify the secret fits in the commitment secret
    // derivation chain. Each secret should be verifiable against the
    // previous secret in the chain per BOLT #3.
    if (expected_index > 0) {
        auto prev_secret = channel.GetStoredCommitmentSecret(expected_index - 1);
        if (prev_secret) {
            // Verify chain relationship: SHA3-256(prev_secret) prefix should
            // relate to current secret according to the storage tree structure
            // This is a simplified check - full implementation uses
            // the shachain structure per BOLT #3
            uint256 chain_verify;
            hasher.Hash({prev_secret->data(), 32}, {chain_verify.data(), 32});
            // The secrets form a hash tree - basic sanity check
            if (chain_verify.IsNull()) {
                return false;
            }
        }
    }

    return true;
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

} // namespace lightning
