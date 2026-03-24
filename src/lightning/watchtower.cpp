// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/watchtower.h>
#include <lightning/keys.h>
#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/hash.h>
#include <script/script.h>
#include <storage/db.h>
#include <util/logging.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <filesystem>

namespace lightning {

// ============================================================================
// Serialization helpers
// ============================================================================

namespace {

// Database key prefixes
constexpr char DB_VERSION_KEY = 'V';
constexpr char DB_MONITOR_PREFIX = 'M';
constexpr char DB_STATE_PREFIX = 'S';
constexpr char DB_BLOB_PREFIX = 'B';
constexpr char DB_CLIENT_PREFIX = 'C';
constexpr uint8_t CURRENT_DB_VERSION = 1;

void WriteUint8(std::vector<uint8_t>& out, uint8_t v) {
    out.push_back(v);
}

void WriteUint16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back((v >> 8) & 0xFF);
    out.push_back(v & 0xFF);
}

void WriteUint32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back((v >> 24) & 0xFF);
    out.push_back((v >> 16) & 0xFF);
    out.push_back((v >> 8) & 0xFF);
    out.push_back(v & 0xFF);
}

void WriteUint64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 7; i >= 0; i--) {
        out.push_back((v >> (i * 8)) & 0xFF);
    }
}

void WriteInt64(std::vector<uint8_t>& out, int64_t v) {
    WriteUint64(out, static_cast<uint64_t>(v));
}

void WriteHash(std::vector<uint8_t>& out, const uint256& hash) {
    out.insert(out.end(), hash.begin(), hash.end());
}

void WriteBytes(std::vector<uint8_t>& out, const uint8_t* data, size_t len) {
    WriteUint32(out, static_cast<uint32_t>(len));
    out.insert(out.end(), data, data + len);
}

void WriteScript(std::vector<uint8_t>& out, const CScript& script) {
    WriteUint32(out, static_cast<uint32_t>(script.size()));
    out.insert(out.end(), script.begin(), script.end());
}

void WritePubKey(std::vector<uint8_t>& out, const wallet::CPubKey& pk) {
    WriteUint32(out, static_cast<uint32_t>(pk.size()));
    out.insert(out.end(), pk.begin(), pk.end());
}

bool ReadUint8(const std::vector<uint8_t>& in, size_t& pos, uint8_t& v) {
    if (pos >= in.size()) return false;
    v = in[pos++];
    return true;
}

bool ReadUint16(const std::vector<uint8_t>& in, size_t& pos, uint16_t& v) {
    if (pos + 2 > in.size()) return false;
    v = (static_cast<uint16_t>(in[pos]) << 8) | in[pos + 1];
    pos += 2;
    return true;
}

bool ReadUint32(const std::vector<uint8_t>& in, size_t& pos, uint32_t& v) {
    if (pos + 4 > in.size()) return false;
    v = (static_cast<uint32_t>(in[pos]) << 24) |
        (static_cast<uint32_t>(in[pos + 1]) << 16) |
        (static_cast<uint32_t>(in[pos + 2]) << 8) |
        in[pos + 3];
    pos += 4;
    return true;
}

bool ReadUint64(const std::vector<uint8_t>& in, size_t& pos, uint64_t& v) {
    if (pos + 8 > in.size()) return false;
    v = 0;
    for (int i = 0; i < 8; i++) {
        v = (v << 8) | in[pos + i];
    }
    pos += 8;
    return true;
}

bool ReadInt64(const std::vector<uint8_t>& in, size_t& pos, int64_t& v) {
    uint64_t u;
    if (!ReadUint64(in, pos, u)) return false;
    v = static_cast<int64_t>(u);
    return true;
}

bool ReadHash(const std::vector<uint8_t>& in, size_t& pos, uint256& hash) {
    if (pos + 32 > in.size()) return false;
    hash = uint256(std::span<const uint8_t>(in.data() + pos, 32));
    pos += 32;
    return true;
}

bool ReadBytes(const std::vector<uint8_t>& in, size_t& pos, std::vector<uint8_t>& out) {
    uint32_t len;
    if (!ReadUint32(in, pos, len)) return false;
    if (pos + len > in.size()) return false;
    out.assign(in.begin() + pos, in.begin() + pos + len);
    pos += len;
    return true;
}

bool ReadScript(const std::vector<uint8_t>& in, size_t& pos, CScript& script) {
    uint32_t len;
    if (!ReadUint32(in, pos, len)) return false;
    if (pos + len > in.size()) return false;
    script = CScript(in.begin() + pos, in.begin() + pos + len);
    pos += len;
    return true;
}

bool ReadPubKey(const std::vector<uint8_t>& in, size_t& pos, wallet::CPubKey& pk) {
    uint32_t len;
    if (!ReadUint32(in, pos, len)) return false;
    if (pos + len > in.size()) return false;
    pk = wallet::CPubKey(in.data() + pos, len);
    pos += len;
    return pk.IsValid();
}

} // anonymous namespace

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

std::vector<uint8_t> WatchtowerState::Serialize() const
{
    std::vector<uint8_t> out;

    WriteUint8(out, 1);  // Version
    WriteHash(out, channel_id.id);
    WriteUint64(out, commitment_number);
    WriteHash(out, per_commitment_secret);
    WriteInt64(out, to_local_mint);
    WriteInt64(out, to_remote_mint);

    // HTLCs
    WriteUint32(out, static_cast<uint32_t>(htlcs.size()));
    for (const auto& htlc : htlcs) {
        WriteUint64(out, htlc.id);
        WriteHash(out, htlc.payment_hash);
        WriteInt64(out, htlc.amount_mint);
        WriteUint32(out, htlc.cltv_expiry);
        WriteUint8(out, htlc.direction == HtlcDirection::OFFERED ? 1 : 0);
    }

    WriteUint32(out, feerate_per_kw);
    WriteScript(out, penalty_script);
    WriteInt64(out, timestamp);
    out.insert(out.end(), txid_hint.begin(), txid_hint.end());

    return out;
}

std::optional<WatchtowerState> WatchtowerState::Deserialize(const std::vector<uint8_t>& data)
{
    WatchtowerState state;
    size_t pos = 0;

    uint8_t version;
    if (!ReadUint8(data, pos, version) || version != 1) return std::nullopt;

    if (!ReadHash(data, pos, state.channel_id.id)) return std::nullopt;
    if (!ReadUint64(data, pos, state.commitment_number)) return std::nullopt;
    if (!ReadHash(data, pos, state.per_commitment_secret)) return std::nullopt;
    if (!ReadInt64(data, pos, state.to_local_mint)) return std::nullopt;
    if (!ReadInt64(data, pos, state.to_remote_mint)) return std::nullopt;

    uint32_t htlc_count;
    if (!ReadUint32(data, pos, htlc_count)) return std::nullopt;
    for (uint32_t i = 0; i < htlc_count; i++) {
        HTLC htlc;
        if (!ReadUint64(data, pos, htlc.id)) return std::nullopt;
        if (!ReadHash(data, pos, htlc.payment_hash)) return std::nullopt;
        if (!ReadInt64(data, pos, htlc.amount_mint)) return std::nullopt;
        if (!ReadUint32(data, pos, htlc.cltv_expiry)) return std::nullopt;
        uint8_t offered;
        if (!ReadUint8(data, pos, offered)) return std::nullopt;
        htlc.direction = (offered != 0) ? HtlcDirection::OFFERED : HtlcDirection::RECEIVED;
        state.htlcs.push_back(htlc);
    }

    if (!ReadUint32(data, pos, state.feerate_per_kw)) return std::nullopt;
    if (!ReadScript(data, pos, state.penalty_script)) return std::nullopt;
    if (!ReadInt64(data, pos, state.timestamp)) return std::nullopt;

    if (pos + 16 > data.size()) return std::nullopt;
    std::memcpy(state.txid_hint.data(), data.data() + pos, 16);

    return state;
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

    // Load persisted state from db_path if provided
    if (!db_path.empty()) {
        m_db_path = db_path;

        std::error_code ec;
        std::filesystem::create_directories(m_db_path, ec);
        if (ec) {
            logging::GetLogger().Error(logging::Category::DB, "WatchtowerClient::Initialize",
                "Failed to create directory: " + m_db_path.string());
            return false;
        }

        m_db = storage::CreateDatabase("leveldb");
        if (!m_db) {
            logging::GetLogger().Error(logging::Category::DB, "WatchtowerClient::Initialize",
                "Failed to create database instance");
            return false;
        }

        storage::DBOptions opts;
        opts.create_if_missing = true;

        auto err = m_db->Open((m_db_path / "watchtower_client").string(), opts);
        if (err != storage::DBError::OK) {
            logging::GetLogger().Error(logging::Category::DB, "WatchtowerClient::Initialize",
                "Failed to open database");
            m_db.reset();
            return false;
        }

        // Check version
        std::vector<uint8_t> version_key = {DB_VERSION_KEY};
        std::vector<uint8_t> version_val;
        if (m_db->Get(std::span<const uint8_t>(version_key), version_val) == storage::DBError::OK) {
            if (version_val.size() != 1 || version_val[0] != CURRENT_DB_VERSION) {
                logging::GetLogger().Error(logging::Category::DB, "WatchtowerClient::Initialize",
                    "Incompatible database version");
                m_db->Close();
                m_db.reset();
                return false;
            }
        } else {
            // Write version
            version_val = {CURRENT_DB_VERSION};
            m_db->Put(std::span<const uint8_t>(version_key), std::span<const uint8_t>(version_val));
        }

        // Load existing state
        if (!LoadFromDatabase()) {
            logging::GetLogger().Warning(logging::Category::DB, "WatchtowerClient::Initialize",
                "Failed to load watchtower state, starting fresh");
        }

        logging::GetLogger().Info(logging::Category::DB, "WatchtowerClient::Initialize",
            "Watchtower database opened at " + m_db_path.string() +
            " with " + std::to_string(m_monitors.size()) + " channels");
    }

    m_initialized = true;
    return true;
}

void WatchtowerClient::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    // Persist state to database
    if (m_db) {
        SaveToDatabase();
        m_db->Close();
        m_db.reset();
    }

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

    // Track input metadata for signing
    struct InputMeta {
        CTxIn input;
        CAmount amount;
        CScript witness_script;
        bool is_htlc;
        std::optional<uint256> payment_hash;
    };
    std::vector<InputMeta> input_metas;
    CAmount total_value = 0;

    // 1. Claim to_local output (their funds, now ours via revocation)
    auto to_local_input = BuildToLocalPenaltyInput(state, revoked_tx, monitor);
    if (to_local_input) {
        InputMeta meta;
        meta.input = *to_local_input;
        meta.amount = state.to_remote_mint / 1000;  // Their to_local is our to_remote
        // Note: witness_script will be constructed by the signer using channel keys
        meta.witness_script = CScript();
        meta.is_htlc = false;
        input_metas.push_back(meta);
        total_value += meta.amount;
    }

    // 2. Claim HTLC outputs
    auto htlc_inputs = BuildHtlcPenaltyInputs(state, revoked_tx, monitor);
    size_t htlc_index = 0;
    for (const auto& input : htlc_inputs) {
        InputMeta meta;
        meta.input = input;
        if (htlc_index < state.htlcs.size()) {
            meta.amount = state.htlcs[htlc_index].amount_mint / 1000;
            meta.payment_hash = state.htlcs[htlc_index].payment_hash;
            total_value += meta.amount;
        }
        meta.is_htlc = true;
        input_metas.push_back(meta);
        htlc_index++;
    }

    if (input_metas.empty()) {
        result.error = "No claimable outputs found";
        return result;
    }

    // Calculate fee
    // Estimate size: ~150 bytes base + ~5000 bytes per input (Dilithium signatures are large)
    size_t estimated_size = 150 + input_metas.size() * 5000;
    uint32_t feerate = std::max(
        static_cast<uint32_t>(state.feerate_per_kw * m_config.penalty_fee_multiplier),
        m_config.min_penalty_feerate * 4  // Convert to per-kw
    );
    CAmount fee = (estimated_size * feerate) / 1000;

    if (fee >= total_value) {
        result.error = "Fee exceeds recoverable value";
        return result;
    }

    // Build inputs vector
    std::vector<CTxIn> inputs;
    for (const auto& meta : input_metas) {
        inputs.push_back(meta.input);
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

    // Sign inputs with derived revocation keys via callback
    if (m_signing_callback) {
        for (size_t i = 0; i < input_metas.size(); ++i) {
            PenaltySigningContext context;
            context.channel_id = state.channel_id;
            context.per_commitment_secret = state.per_commitment_secret;
            context.input_index = i;
            context.input_amount = input_metas[i].amount;
            context.witness_script = input_metas[i].witness_script;
            context.is_htlc = input_metas[i].is_htlc;
            context.payment_hash = input_metas[i].payment_hash;

            auto signed_tx = m_signing_callback(context, penalty_mtx);
            if (!signed_tx) {
                result.error = "Failed to sign input " + std::to_string(i);
                return result;
            }
            // The signing callback returns the fully signed tx
            // Update penalty_mtx for next iteration
            penalty_mtx = CMutableTransaction(**signed_tx);
            result.penalty_tx = *signed_tx;
        }
    } else {
        // No signing callback - return unsigned transaction
        result.penalty_tx = MakeTransactionRef(penalty_mtx);
    }

    result.success = true;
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
    // First derive the per_commitment_point from the secret
    uint256 per_commitment_point = CommitmentSecretGenerator::DerivePoint(per_commitment_secret);

    // Then derive the revocation pubkey using the standard derivation
    return LightningKeyDerivation::DeriveRevocationPubKey(
        basepoints.revocation, per_commitment_point);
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

bool WatchtowerClient::LoadFromDatabase()
{
    if (!m_db) return false;

    // Iterate over all monitor keys
    auto iter = m_db->NewIterator();
    if (!iter) return false;

    iter->SeekToFirst();
    while (iter->Valid()) {
        auto key_span = iter->Key();
        if (key_span.empty()) {
            iter->Next();
            continue;
        }

        if (key_span[0] == static_cast<uint8_t>(DB_MONITOR_PREFIX)) {
            std::vector<uint8_t> key_vec(key_span.begin(), key_span.end());
            ChannelMonitor monitor;
            if (LoadChannelMonitor(key_vec, monitor)) {
                m_monitors[monitor.channel_id] = std::move(monitor);
            }
        }
        iter->Next();
    }

    return true;
}

bool WatchtowerClient::SaveToDatabase()
{
    if (!m_db) return false;

    for (const auto& [channel_id, monitor] : m_monitors) {
        if (!SaveChannelMonitor(channel_id, monitor)) {
            return false;
        }
    }

    return true;
}

bool WatchtowerClient::SaveChannelMonitor(const ChannelId& channel_id, const ChannelMonitor& monitor)
{
    if (!m_db) return false;

    // Serialize monitor metadata
    std::vector<uint8_t> data;
    WriteUint8(data, 1);  // Version
    WriteHash(data, channel_id.id);

    // Serialize basepoints
    WritePubKey(data, monitor.local_basepoints.payment);
    WritePubKey(data, monitor.local_basepoints.delayed_payment);
    WritePubKey(data, monitor.local_basepoints.htlc);
    WritePubKey(data, monitor.local_basepoints.revocation);

    WritePubKey(data, monitor.remote_basepoints.payment);
    WritePubKey(data, monitor.remote_basepoints.delayed_payment);
    WritePubKey(data, monitor.remote_basepoints.htlc);
    WritePubKey(data, monitor.remote_basepoints.revocation);

    WriteScript(data, monitor.penalty_script);

    // Write state count
    WriteUint32(data, static_cast<uint32_t>(monitor.revoked_states.size()));

    // Build monitor key
    std::vector<uint8_t> key;
    key.push_back(static_cast<uint8_t>(DB_MONITOR_PREFIX));
    key.insert(key.end(), channel_id.id.begin(), channel_id.id.end());

    auto err = m_db->Put(std::span<const uint8_t>(key), std::span<const uint8_t>(data));
    if (err != storage::DBError::OK) return false;

    // Save each state separately for efficient updates
    for (const auto& [hint, state] : monitor.revoked_states) {
        std::vector<uint8_t> state_key;
        state_key.push_back(static_cast<uint8_t>(DB_STATE_PREFIX));
        state_key.insert(state_key.end(), channel_id.id.begin(), channel_id.id.end());
        state_key.insert(state_key.end(), hint.begin(), hint.end());

        auto state_data = state.Serialize();
        err = m_db->Put(std::span<const uint8_t>(state_key), std::span<const uint8_t>(state_data));
        if (err != storage::DBError::OK) return false;
    }

    return true;
}

bool WatchtowerClient::LoadChannelMonitor(const std::vector<uint8_t>& key, ChannelMonitor& monitor)
{
    if (!m_db || key.size() < 33 || key[0] != static_cast<uint8_t>(DB_MONITOR_PREFIX)) return false;

    std::vector<uint8_t> value;
    if (m_db->Get(std::span<const uint8_t>(key), value) != storage::DBError::OK) return false;

    size_t pos = 0;

    uint8_t version;
    if (!ReadUint8(value, pos, version) || version != 1) return false;

    if (!ReadHash(value, pos, monitor.channel_id.id)) return false;

    // Read basepoints
    if (!ReadPubKey(value, pos, monitor.local_basepoints.payment)) return false;
    if (!ReadPubKey(value, pos, monitor.local_basepoints.delayed_payment)) return false;
    if (!ReadPubKey(value, pos, monitor.local_basepoints.htlc)) return false;
    if (!ReadPubKey(value, pos, monitor.local_basepoints.revocation)) return false;

    if (!ReadPubKey(value, pos, monitor.remote_basepoints.payment)) return false;
    if (!ReadPubKey(value, pos, monitor.remote_basepoints.delayed_payment)) return false;
    if (!ReadPubKey(value, pos, monitor.remote_basepoints.htlc)) return false;
    if (!ReadPubKey(value, pos, monitor.remote_basepoints.revocation)) return false;

    if (!ReadScript(value, pos, monitor.penalty_script)) return false;

    uint32_t state_count;
    if (!ReadUint32(value, pos, state_count)) return false;

    // Load states for this channel
    std::vector<uint8_t> state_prefix;
    state_prefix.push_back(static_cast<uint8_t>(DB_STATE_PREFIX));
    state_prefix.insert(state_prefix.end(), monitor.channel_id.id.begin(), monitor.channel_id.id.end());

    auto iter = m_db->NewIterator();
    if (iter) {
        iter->Seek(std::span<const uint8_t>(state_prefix));
        while (iter->Valid()) {
            auto state_key = iter->Key();
            if (state_key.size() < state_prefix.size() ||
                std::memcmp(state_key.data(), state_prefix.data(), state_prefix.size()) != 0) {
                break;
            }

            auto state_value = iter->Value();
            std::vector<uint8_t> state_data(state_value.begin(), state_value.end());
            auto state_opt = WatchtowerState::Deserialize(state_data);
            if (state_opt) {
                monitor.revoked_states[state_opt->txid_hint] = *state_opt;
            }
            iter->Next();
        }
    }

    return true;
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

    // Serialize state using proper serialization
    std::vector<uint8_t> plaintext = state.Serialize();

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

    // Deserialize using proper deserialization
    return WatchtowerState::Deserialize(plaintext);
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

    // Load state from db_path
    if (!db_path.empty()) {
        m_db_path = db_path;

        std::error_code ec;
        std::filesystem::create_directories(m_db_path, ec);
        if (ec) {
            logging::GetLogger().Error(logging::Category::DB, "WatchtowerServer::Initialize",
                "Failed to create directory: " + m_db_path.string());
            return false;
        }

        m_db = storage::CreateDatabase("leveldb");
        if (!m_db) {
            logging::GetLogger().Error(logging::Category::DB, "WatchtowerServer::Initialize",
                "Failed to create database instance");
            return false;
        }

        storage::DBOptions opts;
        opts.create_if_missing = true;

        auto err = m_db->Open((m_db_path / "watchtower_server").string(), opts);
        if (err != storage::DBError::OK) {
            logging::GetLogger().Error(logging::Category::DB, "WatchtowerServer::Initialize",
                "Failed to open database");
            m_db.reset();
            return false;
        }

        // Check version
        std::vector<uint8_t> version_key = {static_cast<uint8_t>(DB_VERSION_KEY)};
        std::vector<uint8_t> version_val;
        if (m_db->Get(std::span<const uint8_t>(version_key), version_val) == storage::DBError::OK) {
            if (version_val.size() != 1 || version_val[0] != CURRENT_DB_VERSION) {
                logging::GetLogger().Error(logging::Category::DB, "WatchtowerServer::Initialize",
                    "Incompatible database version");
                m_db->Close();
                m_db.reset();
                return false;
            }
        } else {
            version_val = {CURRENT_DB_VERSION};
            m_db->Put(std::span<const uint8_t>(version_key), std::span<const uint8_t>(version_val));
        }

        // Load existing state
        LoadFromDatabase();

        logging::GetLogger().Info(logging::Category::DB, "WatchtowerServer::Initialize",
            "Watchtower server database opened at " + m_db_path.string() +
            " with " + std::to_string(m_clients.size()) + " clients, " +
            std::to_string(m_blobs.size()) + " blobs");
    }

    return true;
}

bool WatchtowerServer::Start()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_running) {
        return false;
    }

    // Network listener would be started here - currently handled externally
    // via peer-to-peer connections in the Lightning node
    logging::GetLogger().Info(logging::Category::DB, "WatchtowerServer::Start",
        "Watchtower server started on " + m_config.bind_address +
        ":" + std::to_string(m_config.port));

    m_running = true;
    return true;
}

void WatchtowerServer::Stop()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_running) {
        return;
    }

    // Persist state to database
    if (m_db) {
        SaveToDatabase();
        m_db->Close();
        m_db.reset();
    }

    logging::GetLogger().Info(logging::Category::DB, "WatchtowerServer::Stop",
        "Watchtower server stopped");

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

bool WatchtowerServer::LoadFromDatabase()
{
    if (!m_db) return false;

    auto iter = m_db->NewIterator();
    if (!iter) return false;

    iter->SeekToFirst();
    while (iter->Valid()) {
        auto key = iter->Key();
        auto value = iter->Value();
        if (key.empty()) {
            iter->Next();
            continue;
        }

        if (key[0] == static_cast<uint8_t>(DB_CLIENT_PREFIX) && key.size() == 33) {
            // Load client ID
            uint256 client_id(std::span<const uint8_t>(key.data() + 1, 32));
            m_clients.insert(client_id);
        } else if (key[0] == static_cast<uint8_t>(DB_BLOB_PREFIX) && key.size() == 49) {
            // Load blob: key = prefix (1) + client_id (32) + hint (16)
            uint256 client_id(std::span<const uint8_t>(key.data() + 1, 32));

            std::array<uint8_t, 16> hint;
            std::memcpy(hint.data(), key.data() + 33, 16);

            // Deserialize blob
            std::vector<uint8_t> data(value.begin(), value.end());
            size_t pos = 0;

            uint8_t version;
            if (!ReadUint8(data, pos, version) || version != 1) {
                iter->Next();
                continue;
            }

            EncryptedBlob blob;
            std::memcpy(blob.breach_hint.data(), hint.data(), 16);

            if (!ReadBytes(data, pos, blob.encrypted_data)) {
                iter->Next();
                continue;
            }

            m_blobs.emplace(hint, std::make_pair(client_id, blob));
        }
        iter->Next();
    }

    return true;
}

bool WatchtowerServer::SaveToDatabase()
{
    if (!m_db) return false;

    // Save clients
    for (const auto& client_id : m_clients) {
        std::vector<uint8_t> key;
        key.push_back(static_cast<uint8_t>(DB_CLIENT_PREFIX));
        key.insert(key.end(), client_id.begin(), client_id.end());
        std::vector<uint8_t> value = {1};  // Simple presence marker
        m_db->Put(std::span<const uint8_t>(key), std::span<const uint8_t>(value));
    }

    // Save blobs
    for (const auto& [hint, entry] : m_blobs) {
        if (!SaveBlob(entry.first, entry.second)) {
            return false;
        }
    }

    return true;
}

bool WatchtowerServer::SaveBlob(const uint256& client_id, const EncryptedBlob& blob)
{
    if (!m_db) return false;

    // Build key: prefix + client_id + hint
    std::vector<uint8_t> key;
    key.push_back(static_cast<uint8_t>(DB_BLOB_PREFIX));
    key.insert(key.end(), client_id.begin(), client_id.end());
    key.insert(key.end(), blob.breach_hint.begin(), blob.breach_hint.end());

    // Serialize blob
    std::vector<uint8_t> data;
    WriteUint8(data, 1);  // Version
    WriteBytes(data, blob.encrypted_data.data(), blob.encrypted_data.size());
    return m_db->Put(std::span<const uint8_t>(key), std::span<const uint8_t>(data)) == storage::DBError::OK;
}

} // namespace lightning
