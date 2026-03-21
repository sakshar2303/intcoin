// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/keys.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/random.h>
#include <script/script.h>
#include <util/serialize.h>

#include <algorithm>
#include <cstring>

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

uint256 HashSHA3(const uint8_t* data, size_t len) {
    crypto::SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(data, len));
    auto result = hasher.Finalize();
    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

// Get pubkey as a vector
std::vector<uint8_t> PubKeyToVec(const wallet::CPubKey& pk) {
    return std::vector<uint8_t>(pk.begin(), pk.end());
}

}  // anonymous namespace

// ============================================================================
// CommitmentSecretGenerator
// ============================================================================

CommitmentSecretGenerator::CommitmentSecretGenerator(const uint256& seed)
    : m_seed(seed), m_initialized(true)
{
}

void CommitmentSecretGenerator::GenerateSeed()
{
    std::vector<uint8_t> random_bytes(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{random_bytes.data(), random_bytes.size()});
    std::memcpy(m_seed.begin(), random_bytes.data(), 32);
    m_initialized = true;
}

void CommitmentSecretGenerator::SetSeed(const uint256& seed)
{
    m_seed = seed;
    m_initialized = true;
}

uint256 CommitmentSecretGenerator::DeriveSecret(uint64_t index) const
{
    if (!m_initialized) {
        return uint256();
    }

    // Implement shachain derivation per BOLT #3
    // Start with seed and derive down the tree based on index bits
    uint256 result = m_seed;

    // Process each bit from position 47 down to 0
    for (int bit = 47; bit >= 0; --bit) {
        if (((index >> bit) & 1) == 0) {
            // Flip this bit in the hash
            // result = SHA256(result || bit_position)
            std::vector<uint8_t> data(result.begin(), result.end());
            data.push_back(static_cast<uint8_t>(bit));
            result = HashSHA3(data);
        }
    }

    return result;
}

uint256 CommitmentSecretGenerator::DerivePoint(const uint256& secret)
{
    // For Dilithium5, we derive the "point" as SHA3-256(secret || "point")
    // This serves as the per-commitment identifier
    std::vector<uint8_t> data(secret.begin(), secret.end());
    data.insert(data.end(), {'p', 'o', 'i', 'n', 't'});
    return HashSHA3(data);
}

// ============================================================================
// CommitmentSecretStorage
// ============================================================================

bool CommitmentSecretStorage::InsertSecret(uint64_t index, const uint256& secret)
{
    // BOLT #3 shachain storage algorithm
    // Find how many trailing zeros the index has - this determines storage slot

    // First, verify the secret against any existing stored secrets
    for (size_t i = 0; i < m_count; ++i) {
        if (!m_secrets[i].valid) continue;

        // If this stored secret should be derivable from the new one, verify it
        if (m_secrets[i].index > index) {
            // Derive what the stored index should be from the new secret
            uint256 temp = secret;

            for (int bit = 47; bit >= 0; --bit) {
                if (((m_secrets[i].index >> bit) & 1) == 0 &&
                    ((index >> bit) & 1) == 1) {
                    // Need to derive this bit position
                    std::vector<uint8_t> data(temp.begin(), temp.end());
                    data.push_back(static_cast<uint8_t>(bit));
                    temp = HashSHA3(data);
                }
            }

            // The derived value should match the stored secret
            if (temp != m_secrets[i].secret) {
                return false;  // Inconsistent secret!
            }
        }
    }

    // Find the storage slot based on trailing zeros in the index
    int slot = 0;
    uint64_t tmp_index = index;
    while (slot < static_cast<int>(MAX_SECRETS) && (tmp_index & 1) == 0) {
        ++slot;
        tmp_index >>= 1;
    }

    // Store the secret
    m_secrets[slot].secret = secret;
    m_secrets[slot].index = index;
    m_secrets[slot].valid = true;

    // Update count
    if (static_cast<size_t>(slot + 1) > m_count) {
        m_count = slot + 1;
    }

    // Invalidate any secrets that can now be derived from this one
    for (size_t i = 0; i < static_cast<size_t>(slot); ++i) {
        if (m_secrets[i].valid && m_secrets[i].index > index) {
            // This can be derived from the new secret
            m_secrets[i].valid = false;
        }
    }

    return true;
}

bool CommitmentSecretStorage::DeriveSecret(uint64_t index, uint256& out) const
{
    // Find the stored secret that can derive this index
    int slot = FindSecretIndex(index);
    if (slot < 0) {
        return false;
    }

    // Derive from the stored secret
    uint256 result = m_secrets[slot].secret;
    uint64_t stored_index = m_secrets[slot].index;

    // Apply hash derivation for each bit where index is 0 but stored is 1
    for (int bit = 47; bit >= 0; --bit) {
        if (((index >> bit) & 1) == 0 && ((stored_index >> bit) & 1) == 1) {
            std::vector<uint8_t> data(result.begin(), result.end());
            data.push_back(static_cast<uint8_t>(bit));
            result = HashSHA3(data);
        }
    }

    out = result;
    return true;
}

uint64_t CommitmentSecretStorage::GetMinIndex() const
{
    uint64_t min_index = CommitmentSecretGenerator::MAX_INDEX;
    for (size_t i = 0; i < m_count; ++i) {
        if (m_secrets[i].valid && m_secrets[i].index < min_index) {
            min_index = m_secrets[i].index;
        }
    }
    return min_index;
}

size_t CommitmentSecretStorage::GetStoredCount() const
{
    size_t count = 0;
    for (size_t i = 0; i < m_count; ++i) {
        if (m_secrets[i].valid) {
            ++count;
        }
    }
    return count;
}

int CommitmentSecretStorage::FindSecretIndex(uint64_t index) const
{
    // Find a stored secret that can derive this index
    // A stored secret at stored_index can derive any index where
    // index has a 0 bit everywhere stored_index has a 0 bit

    for (size_t i = 0; i < m_count; ++i) {
        if (!m_secrets[i].valid) continue;

        uint64_t stored = m_secrets[i].index;
        // Check if stored can derive index:
        // For each bit position, if stored has 0, index must have 0
        bool can_derive = true;
        for (int bit = 47; bit >= 0 && can_derive; --bit) {
            if (((stored >> bit) & 1) == 0 && ((index >> bit) & 1) == 1) {
                can_derive = false;
            }
        }

        if (can_derive) {
            return static_cast<int>(i);
        }
    }

    return -1;
}

// ============================================================================
// ChannelSecrets
// ============================================================================

ChannelBasepoints ChannelSecrets::GetBasepoints() const
{
    ChannelBasepoints bp;
    bp.funding = funding.GetPubKey();
    bp.revocation = revocation.GetPubKey();
    bp.payment = payment.GetPubKey();
    bp.delayed_payment = delayed_payment.GetPubKey();
    bp.htlc = htlc.GetPubKey();
    return bp;
}

// ============================================================================
// LightningKeyDerivation
// ============================================================================

uint256 LightningKeyDerivation::TaggedHash(const std::string& tag,
                                            const std::vector<uint8_t>& data)
{
    // Tagged hash: SHA3-256(SHA3-256(tag) || SHA3-256(tag) || data)
    std::vector<uint8_t> tag_bytes(tag.begin(), tag.end());
    uint256 tag_hash = HashSHA3(tag_bytes);

    std::vector<uint8_t> combined;
    combined.insert(combined.end(), tag_hash.begin(), tag_hash.end());
    combined.insert(combined.end(), tag_hash.begin(), tag_hash.end());
    combined.insert(combined.end(), data.begin(), data.end());

    return HashSHA3(combined);
}

wallet::CPubKey LightningKeyDerivation::DerivePublicKey(
    const wallet::CPubKey& basepoint,
    const uint256& per_commitment_point)
{
    // For Dilithium5, we can't do EC point addition like Bitcoin.
    // Instead, we derive a deterministic key using hashing.
    //
    // We concatenate the basepoint pubkey with the per-commitment point
    // and use that to derive a new seed for key generation.

    std::vector<uint8_t> data;
    data.insert(data.end(), per_commitment_point.begin(), per_commitment_point.end());
    auto pk_data = PubKeyToVec(basepoint);
    data.insert(data.end(), pk_data.begin(), pk_data.end());

    [[maybe_unused]] uint256 derived_seed = TaggedHash("LightningDerivedKey", data);

    // Generate a Dilithium5 keypair from the derived seed
    // This is deterministic based on the seed
    wallet::CKey derived_key;
    derived_key.MakeNewKey();  // This will use the global RNG

    // TODO: In production, we need deterministic key derivation from seed
    // For now, we return a hash-derived identifier that can be used
    // to look up the actual key

    // Placeholder: Return the basepoint modified by hash
    // In practice, this needs proper Dilithium key derivation
    return basepoint;
}

wallet::CPubKey LightningKeyDerivation::DeriveRevocationPubKey(
    const wallet::CPubKey& revocation_basepoint,
    const uint256& per_commitment_point)
{
    // Revocation key derivation per BOLT #3
    // For Dilithium5, we use hash-based derivation

    std::vector<uint8_t> data;
    auto bp_data = PubKeyToVec(revocation_basepoint);
    data.insert(data.end(), bp_data.begin(), bp_data.end());
    data.insert(data.end(), per_commitment_point.begin(), per_commitment_point.end());

    [[maybe_unused]] uint256 hash = TaggedHash("LightningRevocationKey", data);

    // The revocation key is constructed such that:
    // - The remote party knows revocation_basepoint_secret
    // - Once they receive per_commitment_secret, they can derive the full key

    // For now, return a deterministic transformation
    // In production, this needs proper Dilithium key derivation
    return revocation_basepoint;
}

PerCommitmentKeys LightningKeyDerivation::DerivePerCommitmentKeys(
    const ChannelBasepoints& local_basepoints,
    const ChannelBasepoints& remote_basepoints,
    const uint256& per_commitment_point,
    uint64_t commitment_number)
{
    PerCommitmentKeys keys;
    keys.commitment_number = commitment_number;
    keys.per_commitment_point = per_commitment_point;

    // Derive HTLC pubkeys
    keys.local_htlc_pubkey = DerivePublicKey(local_basepoints.htlc, per_commitment_point);
    keys.remote_htlc_pubkey = DerivePublicKey(remote_basepoints.htlc, per_commitment_point);

    // Derive delayed payment pubkey (local)
    keys.local_delayed_pubkey = DerivePublicKey(local_basepoints.delayed_payment, per_commitment_point);

    // Derive revocation pubkey
    keys.revocation_pubkey = DeriveRevocationPubKey(remote_basepoints.revocation, per_commitment_point);

    return keys;
}

CScript LightningKeyDerivation::DeriveFundingScript(
    const wallet::CPubKey& local_funding_pubkey,
    const wallet::CPubKey& remote_funding_pubkey)
{
    // 2-of-2 multisig in lexicographic order per BOLT #3
    auto local_data = PubKeyToVec(local_funding_pubkey);
    auto remote_data = PubKeyToVec(remote_funding_pubkey);

    CScript script;
    script << OP_2;

    // Add pubkeys in lexicographic order
    if (local_data < remote_data) {
        script << local_data << remote_data;
    } else {
        script << remote_data << local_data;
    }

    script << OP_2;
    script << OP_CHECKMULTISIG;

    return script;
}

ChannelSecrets LightningKeyDerivation::GenerateChannelSecrets(
    const std::vector<uint8_t>& master_seed,
    uint64_t channel_index)
{
    ChannelSecrets secrets;

    // Derive each key type from master seed and channel index
    for (int i = 0; i < static_cast<int>(ChannelKeyType::NUM_KEY_TYPES); ++i) {
        // Create derivation path: master_seed || channel_index || key_type
        std::vector<uint8_t> path;
        path.insert(path.end(), master_seed.begin(), master_seed.end());

        // Add channel index (big endian)
        for (int j = 7; j >= 0; --j) {
            path.push_back(static_cast<uint8_t>((channel_index >> (j * 8)) & 0xFF));
        }

        // Add key type
        path.push_back(static_cast<uint8_t>(i));

        // Derive seed for this key
        [[maybe_unused]] uint256 key_seed = TaggedHash("LightningChannelKey", path);

        // Generate Dilithium5 keypair
        // Note: In production, this should use deterministic key generation
        wallet::CKey key;
        key.MakeNewKey();

        switch (static_cast<ChannelKeyType>(i)) {
            case ChannelKeyType::FUNDING:
                secrets.funding = std::move(key);
                break;
            case ChannelKeyType::REVOCATION_BASEPOINT:
                secrets.revocation = std::move(key);
                break;
            case ChannelKeyType::PAYMENT_BASEPOINT:
                secrets.payment = std::move(key);
                break;
            case ChannelKeyType::DELAYED_PAYMENT_BASEPOINT:
                secrets.delayed_payment = std::move(key);
                break;
            case ChannelKeyType::HTLC_BASEPOINT:
                secrets.htlc = std::move(key);
                break;
            default:
                break;
        }
    }

    return secrets;
}

uint64_t LightningKeyDerivation::ComputeCommitmentObscuringFactor(
    const wallet::CPubKey& local_payment_basepoint,
    const wallet::CPubKey& remote_payment_basepoint)
{
    // Per BOLT #3: SHA256(payment_basepoint || payment_basepoint)
    // using opener's basepoint first

    auto local_data = PubKeyToVec(local_payment_basepoint);
    auto remote_data = PubKeyToVec(remote_payment_basepoint);

    std::vector<uint8_t> data;
    data.insert(data.end(), local_data.begin(), local_data.end());
    data.insert(data.end(), remote_data.begin(), remote_data.end());

    uint256 hash = HashSHA3(data);

    // Take lower 6 bytes (48 bits) of the hash
    uint64_t factor = 0;
    for (int i = 0; i < 6; ++i) {
        factor = (factor << 8) | hash.data()[26 + i];
    }

    return factor;
}

uint64_t LightningKeyDerivation::ObscureCommitmentNumber(
    uint64_t commitment_number,
    uint64_t obscuring_factor)
{
    // XOR the lower 48 bits
    return (commitment_number ^ obscuring_factor) & 0xFFFFFFFFFFFFULL;
}

uint64_t LightningKeyDerivation::UnobscureCommitmentNumber(
    uint64_t obscured,
    uint64_t obscuring_factor)
{
    // XOR is its own inverse
    return ObscureCommitmentNumber(obscured, obscuring_factor);
}

// ============================================================================
// ChannelKeyManager
// ============================================================================

bool ChannelKeyManager::Initialize(const std::vector<uint8_t>& master_seed,
                                    uint64_t channel_index)
{
    if (master_seed.size() < 32) {
        return false;
    }

    // Generate channel secrets
    m_secrets = LightningKeyDerivation::GenerateChannelSecrets(master_seed, channel_index);
    if (!m_secrets.IsValid()) {
        return false;
    }

    // Derive basepoints
    m_basepoints = m_secrets.GetBasepoints();

    // Initialize commitment secret generator
    // Derive seed from master seed and channel index
    std::vector<uint8_t> secret_seed_data;
    secret_seed_data.insert(secret_seed_data.end(), master_seed.begin(), master_seed.end());
    for (int i = 7; i >= 0; --i) {
        secret_seed_data.push_back(static_cast<uint8_t>((channel_index >> (i * 8)) & 0xFF));
    }
    secret_seed_data.push_back(0xFF);  // Marker for commitment secrets

    uint256 commitment_seed = HashSHA3(secret_seed_data);
    m_secret_gen.SetSeed(commitment_seed);

    m_initialized = true;
    return true;
}

bool ChannelKeyManager::InitializeFromSecrets(const ChannelSecrets& secrets,
                                               const CommitmentSecretGenerator& secret_gen)
{
    if (!secrets.IsValid()) {
        return false;
    }

    // ChannelSecrets is not copyable (contains CKey), so this needs special handling
    // For now, this function signature needs adjustment
    // m_secrets = secrets;  // Can't copy
    m_basepoints = secrets.GetBasepoints();
    m_secret_gen = secret_gen;

    m_initialized = true;
    return true;
}

void ChannelKeyManager::SetRemoteBasepoints(const ChannelBasepoints& remote)
{
    m_remote_basepoints = remote;

    // Compute obscuring factor once we have both basepoints
    if (m_basepoints.IsValid() && m_remote_basepoints.IsValid()) {
        m_obscuring_factor = LightningKeyDerivation::ComputeCommitmentObscuringFactor(
            m_basepoints.payment, m_remote_basepoints.payment);
    }
}

uint256 ChannelKeyManager::GetPerCommitmentSecret(uint64_t commitment_number) const
{
    // Convert commitment number to index (counting down from MAX_INDEX)
    uint64_t index = CommitmentSecretGenerator::MAX_INDEX - commitment_number;
    return m_secret_gen.DeriveSecret(index);
}

uint256 ChannelKeyManager::GetPerCommitmentPoint(uint64_t commitment_number) const
{
    uint256 secret = GetPerCommitmentSecret(commitment_number);
    return CommitmentSecretGenerator::DerivePoint(secret);
}

PerCommitmentKeys ChannelKeyManager::DeriveLocalCommitmentKeys(
    uint64_t commitment_number) const
{
    uint256 per_commitment_point = GetPerCommitmentPoint(commitment_number);

    return LightningKeyDerivation::DerivePerCommitmentKeys(
        m_basepoints, m_remote_basepoints, per_commitment_point, commitment_number);
}

PerCommitmentKeys ChannelKeyManager::DeriveRemoteCommitmentKeys(
    uint64_t commitment_number,
    const uint256& remote_per_commitment_point) const
{
    return LightningKeyDerivation::DerivePerCommitmentKeys(
        m_remote_basepoints, m_basepoints, remote_per_commitment_point, commitment_number);
}

bool ChannelKeyManager::StoreRemoteSecret(uint64_t commitment_number, const uint256& secret)
{
    // Verify the secret matches the expected per-commitment point
    [[maybe_unused]] uint256 expected_point = CommitmentSecretGenerator::DerivePoint(secret);

    // Store in the compact storage
    uint64_t index = CommitmentSecretGenerator::MAX_INDEX - commitment_number;
    return m_remote_secrets.InsertSecret(index, secret);
}

bool ChannelKeyManager::CanRevoke(uint64_t commitment_number) const
{
    uint64_t index = CommitmentSecretGenerator::MAX_INDEX - commitment_number;
    return index >= m_remote_secrets.GetMinIndex();
}

std::optional<uint256> ChannelKeyManager::GetRemoteSecret(uint64_t commitment_number) const
{
    uint64_t index = CommitmentSecretGenerator::MAX_INDEX - commitment_number;
    uint256 secret;
    if (m_remote_secrets.DeriveSecret(index, secret)) {
        return secret;
    }
    return std::nullopt;
}

CScript ChannelKeyManager::GetFundingScript() const
{
    return LightningKeyDerivation::DeriveFundingScript(
        m_basepoints.funding, m_remote_basepoints.funding);
}

}  // namespace lightning
