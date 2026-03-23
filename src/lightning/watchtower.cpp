// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/watchtower.h>
#include <lightning/keys.h>
#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/hash.h>
#include <script/script.h>

#include <algorithm>
#include <cstring>
#include <ctime>

namespace lightning {

// ============================================================================
// WatchtowerState
// ============================================================================

std::array<uint8_t, 16> WatchtowerState::ComputeTxidHint(const CTransaction& tx)
{
    std::array<uint8_t, 16> hint;
    uint256 txid = tx.GetHash();
    std::memcpy(hint.data(), txid.begin(), 16);
    return hint;
}

bool WatchtowerState::MatchesTxidHint(const CTransaction& tx) const
{
    auto computed = ComputeTxidHint(tx);
    return computed == txid_hint;
}

// ============================================================================
// WatchtowerClient
// ============================================================================

WatchtowerClient::WatchtowerClient() = default;

WatchtowerClient::~WatchtowerClient()
{
    Shutdown();
}

bool WatchtowerClient::Initialize(const WatchtowerClientConfig& config,
                                   const std::string& db_path)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return false;
    }

    m_config = config;

    // TODO: Load persisted state from db_path if provided

    m_initialized = true;
    return true;
}

void WatchtowerClient::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    // TODO: Persist state to database

    m_monitors.clear();
    m_initialized = false;
}

bool WatchtowerClient::RegisterRevokedState(
    const ChannelId& channel_id,
    uint64_t commitment_number,
    const uint256& per_commitment_secret,
    const WatchtowerState& state)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_monitors.find(channel_id);
    if (it == m_monitors.end()) {
        return false;  // Channel not registered
    }

    ChannelMonitor& monitor = it->second;

    // Create complete state
    WatchtowerState complete_state = state;
    complete_state.channel_id = channel_id;
    complete_state.commitment_number = commitment_number;
    complete_state.per_commitment_secret = per_commitment_secret;
    complete_state.timestamp = static_cast<int64_t>(std::time(nullptr));

    // Store by txid hint for efficient lookup
    monitor.revoked_states[state.txid_hint] = complete_state;

    // Prune if we exceed limits
    PruneOldStates(monitor);

    return true;
}

bool WatchtowerClient::RegisterChannel(
    const ChannelId& channel_id,
    const ChannelBasepoints& local_basepoints,
    const ChannelBasepoints& remote_basepoints,
    const CScript& penalty_script)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_monitors.count(channel_id) > 0) {
        return false;  // Already registered
    }

    ChannelMonitor monitor;
    monitor.channel_id = channel_id;
    monitor.local_basepoints = local_basepoints;
    monitor.remote_basepoints = remote_basepoints;
    monitor.penalty_script = penalty_script;

    m_monitors[channel_id] = std::move(monitor);
    return true;
}

void WatchtowerClient::UnregisterChannel(const ChannelId& channel_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_monitors.erase(channel_id);
}

std::optional<WatchtowerState> WatchtowerClient::CheckForBreach(const CTransaction& tx)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto hint = WatchtowerState::ComputeTxidHint(tx);

    // Check all monitors for matching txid hint
    for (const auto& [channel_id, monitor] : m_monitors) {
        auto it = monitor.revoked_states.find(hint);
        if (it != monitor.revoked_states.end()) {
            return it->second;
        }
    }

    return std::nullopt;
}

std::vector<WatchtowerState> WatchtowerClient::ProcessBlock(
    const uint256& block_hash,
    const std::vector<CTransaction>& transactions)
{
    std::vector<WatchtowerState> breaches;

    for (const auto& tx : transactions) {
        auto breach = CheckForBreach(tx);
        if (breach) {
            breaches.push_back(*breach);

            // Build and potentially broadcast penalty tx
            auto penalty_result = BuildPenaltyTransaction(*breach, tx);
            if (penalty_result.success && penalty_result.penalty_tx) {
                if (m_breach_callback) {
                    m_breach_callback(breach->channel_id, *penalty_result.penalty_tx);
                }

                if (m_config.auto_broadcast && m_broadcast_callback) {
                    m_broadcast_callback(*penalty_result.penalty_tx);
                }
            }
        }
    }

    return breaches;
}

PenaltyResult WatchtowerClient::BuildPenaltyTransaction(
    const WatchtowerState& state,
    const CTransaction& revoked_tx)
{
    PenaltyResult result;

    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_monitors.find(state.channel_id);
    if (it == m_monitors.end()) {
        result.error = "Channel not found";
        return result;
    }

    const ChannelMonitor& monitor = it->second;

    // Build penalty inputs
    std::vector<CTxIn> inputs;
    CAmount total_value = 0;

    // 1. Claim to_local output (their funds, now ours via revocation)
    auto to_local_input = BuildToLocalPenaltyInput(state, revoked_tx, monitor);
    if (to_local_input) {
        inputs.push_back(*to_local_input);
        total_value += state.to_remote_mint / 1000;  // Their to_local is our to_remote
    }

    // 2. Claim HTLC outputs
    auto htlc_inputs = BuildHtlcPenaltyInputs(state, revoked_tx, monitor);
    for (const auto& input : htlc_inputs) {
        inputs.push_back(input);
    }
    for (const auto& htlc : state.htlcs) {
        total_value += htlc.amount_mint / 1000;
    }

    if (inputs.empty()) {
        result.error = "No claimable outputs found";
        return result;
    }

    // Calculate fee
    // Estimate size: ~150 bytes base + ~100 bytes per input (Dilithium signatures are large)
    size_t estimated_size = 150 + inputs.size() * 5000;  // Dilithium5 sigs are ~4627 bytes
    uint32_t feerate = std::max(
        static_cast<uint32_t>(state.feerate_per_kw * m_config.penalty_fee_multiplier),
        m_config.min_penalty_feerate * 4  // Convert to per-kw
    );
    CAmount fee = (estimated_size * feerate) / 1000;

    if (fee >= total_value) {
        result.error = "Fee exceeds recoverable value";
        return result;
    }

    // Build output
    std::vector<CTxOut> outputs;
    outputs.emplace_back(total_value - fee, state.penalty_script);

    // Create transaction
    CMutableTransaction penalty_mtx;
    penalty_mtx.nVersion = 2;
    penalty_mtx.nLockTime = 0;
    penalty_mtx.vin = inputs;
    penalty_mtx.vout = outputs;

    // TODO: Sign inputs with derived revocation keys
    // This requires access to the channel key manager

    result.success = true;
    result.penalty_tx = MakeTransactionRef(penalty_mtx);
    result.recovered_amount = total_value - fee;

    return result;
}

std::optional<CTxIn> WatchtowerClient::BuildToLocalPenaltyInput(
    const WatchtowerState& state,
    const CTransaction& revoked_tx,
    const ChannelMonitor& monitor)
{
    // Find the to_local output in the revoked commitment
    // The to_local output has a revocation path that we can now use

    for (size_t i = 0; i < revoked_tx.vout.size(); ++i) {
        const CTxOut& output = revoked_tx.vout[i];

        // Check if this is the to_local output
        // The to_local script has the structure:
        // OP_IF
        //   <revocation_pubkey>
        // OP_ELSE
        //   <to_self_delay>
        //   OP_CHECKSEQUENCEVERIFY
        //   OP_DROP
        //   <delayed_pubkey>
        // OP_ENDIF
        // OP_CHECKSIG_DILITHIUM

        // For now, we identify it by value matching
        CAmount expected_to_local = state.to_remote_mint / 1000;  // Their balance
        if (output.nValue == expected_to_local) {
            CTxIn input;
            input.prevout = COutPoint(revoked_tx.GetHash(), i);
            input.nSequence = 0xFFFFFFFF;  // No CSV for revocation path

            // scriptSig will be populated during signing:
            // <revocation_sig> OP_TRUE (to take OP_IF branch)

            return input;
        }
    }

    return std::nullopt;
}

std::vector<CTxIn> WatchtowerClient::BuildHtlcPenaltyInputs(
    const WatchtowerState& state,
    const CTransaction& revoked_tx,
    const ChannelMonitor& monitor)
{
    std::vector<CTxIn> inputs;

    // For each HTLC, find the corresponding output and build input
    for (const auto& htlc : state.htlcs) {
        CAmount htlc_value = htlc.amount_mint / 1000;

        for (size_t i = 0; i < revoked_tx.vout.size(); ++i) {
            const CTxOut& output = revoked_tx.vout[i];

            if (output.nValue == htlc_value) {
                CTxIn input;
                input.prevout = COutPoint(revoked_tx.GetHash(), i);
                input.nSequence = 0xFFFFFFFF;

                inputs.push_back(input);
                break;  // Found this HTLC
            }
        }
    }

    return inputs;
}

wallet::CPubKey WatchtowerClient::DeriveRevocationPubKey(
    const uint256& per_commitment_secret,
    const ChannelBasepoints& basepoints)
{
    // Derive revocation pubkey from:
    // revocation_pubkey = revocation_basepoint * SHA3(revocation_basepoint || per_commitment_point)
    //                   + per_commitment_point * SHA3(per_commitment_point || revocation_basepoint)
    //
    // But with the secret, we can derive the full revocation key

    // For Dilithium5, we use the per_commitment_secret directly combined with
    // the revocation basepoint to derive the revocation key

    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();
    hasher->Update(crypto::ByteSpan{basepoints.revocation.begin(), basepoints.revocation.size()});
    hasher->Update(crypto::ByteSpan{per_commitment_secret.begin(), per_commitment_secret.size()});

    uint256 hash;
    hasher->Finalize(crypto::MutableByteSpan{hash.begin(), hash.size()});

    // In practice, we need the full signing key, not just pubkey
    // This is a placeholder - actual implementation needs key derivation
    return basepoints.revocation;
}

void WatchtowerClient::PruneOldStates(ChannelMonitor& monitor)
{
    if (monitor.revoked_states.size() <= m_config.max_states_per_channel) {
        return;
    }

    // Find oldest states by timestamp
    std::vector<std::pair<int64_t, std::array<uint8_t, 16>>> states_by_time;
    for (const auto& [hint, state] : monitor.revoked_states) {
        states_by_time.emplace_back(state.timestamp, hint);
    }

    std::sort(states_by_time.begin(), states_by_time.end());

    // Remove oldest states to get back under limit
    size_t to_remove = monitor.revoked_states.size() - m_config.max_states_per_channel;
    for (size_t i = 0; i < to_remove; ++i) {
        monitor.revoked_states.erase(states_by_time[i].second);
    }
}

size_t WatchtowerClient::GetMonitoredChannelCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_monitors.size();
}

size_t WatchtowerClient::GetTotalStateCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    size_t total = 0;
    for (const auto& [id, monitor] : m_monitors) {
        total += monitor.revoked_states.size();
    }
    return total;
}

size_t WatchtowerClient::GetChannelStateCount(const ChannelId& channel_id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_monitors.find(channel_id);
    if (it == m_monitors.end()) {
        return 0;
    }
    return it->second.revoked_states.size();
}

size_t WatchtowerClient::GetStorageSize() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Estimate storage size
    size_t size = 0;
    for (const auto& [id, monitor] : m_monitors) {
        size += sizeof(ChannelMonitor);
        size += monitor.revoked_states.size() * sizeof(WatchtowerState);
    }
    return size;
}

// ============================================================================
// EncryptedBlob
// ============================================================================

EncryptedBlob EncryptedBlob::Encrypt(const WatchtowerState& state,
                                      const uint256& revoked_txid)
{
    EncryptedBlob blob;

    // Use first 16 bytes of txid as hint
    std::memcpy(blob.breach_hint.data(), revoked_txid.begin(), 16);

    // Derive encryption key from txid
    auto hasher = crypto::CreateSHA3_256();
    uint256 key_material;
    hasher->Hash(crypto::ByteSpan{revoked_txid.begin(), revoked_txid.size()},
                 crypto::MutableByteSpan{key_material.begin(), key_material.size()});

    // Serialize state
    std::vector<uint8_t> plaintext;
    // TODO: Proper serialization of WatchtowerState
    plaintext.resize(sizeof(WatchtowerState));
    std::memcpy(plaintext.data(), &state, sizeof(WatchtowerState));

    // Encrypt with ChaCha20-Poly1305
    std::array<uint8_t, 12> nonce{};  // Zero nonce is OK since key is unique per txid
    std::array<uint8_t, 32> key;
    std::memcpy(key.data(), key_material.begin(), 32);

    auto cipher = crypto::CreateChaCha20Poly1305();
    blob.encrypted_data.resize(plaintext.size() + 16);  // +16 for auth tag
    cipher->Encrypt(
        crypto::ByteSpan{key.data(), key.size()},
        crypto::ByteSpan{nonce.data(), nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{plaintext.data(), plaintext.size()},
        crypto::MutableByteSpan{blob.encrypted_data.data(), blob.encrypted_data.size()});

    return blob;
}

std::optional<WatchtowerState> EncryptedBlob::Decrypt(const CTransaction& breach_tx) const
{
    uint256 txid = breach_tx.GetHash();

    // Check if hint matches
    if (std::memcmp(breach_hint.data(), txid.begin(), 16) != 0) {
        return std::nullopt;
    }

    // Derive decryption key
    auto hasher = crypto::CreateSHA3_256();
    uint256 key_material;
    hasher->Hash(crypto::ByteSpan{txid.begin(), txid.size()},
                 crypto::MutableByteSpan{key_material.begin(), key_material.size()});

    std::array<uint8_t, 12> nonce{};
    std::array<uint8_t, 32> key;
    std::memcpy(key.data(), key_material.begin(), 32);

    auto cipher = crypto::CreateChaCha20Poly1305();
    std::vector<uint8_t> plaintext(encrypted_data.size() - 16);

    auto err = cipher->Decrypt(
        crypto::ByteSpan{key.data(), key.size()},
        crypto::ByteSpan{nonce.data(), nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{encrypted_data.data(), encrypted_data.size()},
        crypto::MutableByteSpan{plaintext.data(), plaintext.size()});

    if (err != crypto::CryptoError::OK) {
        return std::nullopt;  // Decryption failed
    }

    // Deserialize
    WatchtowerState state;
    // TODO: Proper deserialization
    if (plaintext.size() >= sizeof(WatchtowerState)) {
        std::memcpy(&state, plaintext.data(), sizeof(WatchtowerState));
    }

    return state;
}

// ============================================================================
// WatchtowerServer
// ============================================================================

WatchtowerServer::WatchtowerServer() = default;

WatchtowerServer::~WatchtowerServer()
{
    Stop();
}

bool WatchtowerServer::Initialize(const WatchtowerServerConfig& config,
                                   const std::string& db_path)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    m_config = config;

    // TODO: Load state from db_path

    return true;
}

bool WatchtowerServer::Start()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_running) {
        return false;
    }

    // TODO: Start network listener

    m_running = true;
    return true;
}

void WatchtowerServer::Stop()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_running) {
        return;
    }

    // TODO: Stop network listener and persist state

    m_running = false;
}

bool WatchtowerServer::RegisterBlob(const uint256& client_id, const EncryptedBlob& blob)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check limits
    if (m_clients.size() >= m_config.max_clients && m_clients.count(client_id) == 0) {
        return false;  // Max clients reached
    }

    size_t client_blob_count = 0;
    for (const auto& [hint, entry] : m_blobs) {
        if (entry.first == client_id) {
            ++client_blob_count;
        }
    }
    if (client_blob_count >= m_config.max_states_per_client) {
        return false;  // Max states for this client
    }

    m_clients.insert(client_id);
    m_blobs.emplace(blob.breach_hint, std::make_pair(client_id, blob));

    return true;
}

std::vector<std::pair<uint256, EncryptedBlob>> WatchtowerServer::CheckTransaction(
    const CTransaction& tx)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<uint256, EncryptedBlob>> matches;

    auto hint = WatchtowerState::ComputeTxidHint(tx);
    auto range = m_blobs.equal_range(hint);

    for (auto it = range.first; it != range.second; ++it) {
        matches.emplace_back(it->second.first, it->second.second);
        ++m_stats.breaches_detected;
    }

    return matches;
}

WatchtowerServer::Stats WatchtowerServer::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Stats stats = m_stats;
    stats.client_count = m_clients.size();
    stats.blob_count = m_blobs.size();
    return stats;
}

} // namespace lightning
