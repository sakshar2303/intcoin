// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/txreconciliation.h>
#include <crypto/impl/sha3/sha3.h>
#include <util/logging.h>

#ifdef HAVE_MINISKETCH
#include <minisketch.h>
#endif

#include <cstring>
#include <random>

using crypto::SHA3_256;

namespace net {

// Global Erlay enabled flag
static std::atomic<bool> g_erlay_enabled{true};

// SipHash implementation for short ID computation
// Based on SipHash-2-4
static void SipHashRound(uint64_t& v0, uint64_t& v1, uint64_t& v2, uint64_t& v3) {
    v0 += v1; v1 = (v1 << 13) | (v1 >> 51); v1 ^= v0;
    v0 = (v0 << 32) | (v0 >> 32);
    v2 += v3; v3 = (v3 << 16) | (v3 >> 48); v3 ^= v2;
    v0 += v3; v3 = (v3 << 21) | (v3 >> 43); v3 ^= v0;
    v2 += v1; v1 = (v1 << 17) | (v1 >> 47); v1 ^= v2;
    v2 = (v2 << 32) | (v2 >> 32);
}

static uint64_t SipHash(uint64_t k0, uint64_t k1, const uint8_t* data, size_t len) {
    uint64_t v0 = k0 ^ 0x736f6d6570736575ULL;
    uint64_t v1 = k1 ^ 0x646f72616e646f6dULL;
    uint64_t v2 = k0 ^ 0x6c7967656e657261ULL;
    uint64_t v3 = k1 ^ 0x7465646279746573ULL;

    // Process full 8-byte blocks
    const size_t blocks = len / 8;
    for (size_t i = 0; i < blocks; ++i) {
        uint64_t m = 0;
        for (int j = 0; j < 8; ++j) {
            m |= static_cast<uint64_t>(data[i * 8 + j]) << (j * 8);
        }
        v3 ^= m;
        for (int r = 0; r < 2; ++r) {
            SipHashRound(v0, v1, v2, v3);
        }
        v0 ^= m;
    }

    // Process remaining bytes
    uint64_t b = static_cast<uint64_t>(len) << 56;
    size_t remaining = len % 8;
    for (size_t i = 0; i < remaining; ++i) {
        b |= static_cast<uint64_t>(data[blocks * 8 + i]) << (i * 8);
    }

    v3 ^= b;
    for (int r = 0; r < 2; ++r) {
        SipHashRound(v0, v1, v2, v3);
    }
    v0 ^= b;

    // Finalization
    v2 ^= 0xff;
    for (int r = 0; r < 4; ++r) {
        SipHashRound(v0, v1, v2, v3);
    }

    return v0 ^ v1 ^ v2 ^ v3;
}

ShortTxId ComputeShortId(const uint256& wtxid, uint64_t k0, uint64_t k1) {
    uint64_t hash = SipHash(k0, k1, wtxid.data(), 32);
    return ShortTxId(static_cast<uint32_t>(hash));
}

// PeerReconciliationState implementation

void PeerReconciliationState::AddToLocalSet(const uint256& wtxid) {
    if (m_local_set.size() < MAX_RECON_SET_SIZE) {
        m_local_set.insert(wtxid);
    }
}

void PeerReconciliationState::AddToRemoteSet(const uint256& wtxid) {
    // Keep a bounded set of known remote wtxids
    if (m_remote_set.size() >= MAX_RECON_SET_SIZE * 2) {
        // Remove oldest entries (approximation: remove some random entries)
        auto it = m_remote_set.begin();
        std::advance(it, m_remote_set.size() / 4);
        m_remote_set.erase(m_remote_set.begin(), it);
    }
    m_remote_set.insert(wtxid);
}

void PeerReconciliationState::ClearLocalSet() {
    m_local_set.clear();
}

bool PeerReconciliationState::IsReconciliationDue(int64_t interval_seconds) const {
    if (role == ReconciliationRole::NONE) return false;
    if (m_recon_in_progress) return false;
    if (m_local_set.empty()) return false;

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        now - m_last_recon_time).count();

    return elapsed >= interval_seconds;
}

std::vector<uint256> PeerReconciliationState::GetDifference() const {
    std::vector<uint256> diff;
    for (const auto& wtxid : m_local_set) {
        if (m_remote_set.find(wtxid) == m_remote_set.end()) {
            diff.push_back(wtxid);
        }
    }
    return diff;
}

// TxReconciliationTracker implementation

TxReconciliationTracker::TxReconciliationTracker() {
    // Generate random salt
    std::random_device rd;
    std::mt19937_64 gen(rd());
    m_local_salt = gen();
}

TxReconciliationTracker::~TxReconciliationTracker() = default;

bool TxReconciliationTracker::RegisterPeer(uint64_t peerId, bool isOutbound,
                                           uint32_t peerVersion, uint64_t peerSalt) {
    if (peerVersion < 1) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);

    auto state = std::make_unique<PeerReconciliationState>();
    state->peerId = peerId;

    // Role assignment per BIP 330:
    // - Outbound connections: we are the initiator
    // - Inbound connections: peer is the initiator
    state->role = isOutbound ? ReconciliationRole::INITIATOR : ReconciliationRole::RESPONDER;

    // Derive shared SipHash keys
    DeriveKeys(m_local_salt, peerSalt, isOutbound, state->k0, state->k1);

    state->m_last_recon_time = std::chrono::steady_clock::now();

    m_states[peerId] = std::move(state);

    logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:RegisterPeer",
        "Registered peer " + std::to_string(peerId) + " as " +
        (isOutbound ? "initiator" : "responder"));

    return true;
}

void TxReconciliationTracker::UnregisterPeer(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_states.erase(peerId);
}

bool TxReconciliationTracker::IsPeerRegistered(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_states.find(peerId) != m_states.end();
}

void TxReconciliationTracker::AddToAnnounce(uint64_t peerId, const uint256& wtxid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it != m_states.end()) {
        it->second->AddToLocalSet(wtxid);
    }
}

void TxReconciliationTracker::AddToAnnounceAll(const uint256& wtxid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& [peerId, state] : m_states) {
        state->AddToLocalSet(wtxid);
    }
}

void TxReconciliationTracker::RecordPeerHas(uint64_t peerId, const uint256& wtxid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it != m_states.end()) {
        it->second->AddToRemoteSet(wtxid);
    }
}

std::vector<uint64_t> TxReconciliationTracker::GetPeersDueForReconciliation() const {
    std::vector<uint64_t> peers;

    std::lock_guard<std::mutex> lock(m_mutex);

    for (const auto& [peerId, state] : m_states) {
        // Only initiators start reconciliation
        if (state->role == ReconciliationRole::INITIATOR &&
            state->IsReconciliationDue(m_interval_seconds)) {
            peers.push_back(peerId);
        }
    }

    return peers;
}

bool TxReconciliationTracker::InitiateReconciliation(uint64_t peerId,
                                                      std::vector<uint8_t>& sketch) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it == m_states.end()) {
        return false;
    }

    auto& state = it->second;
    if (state->m_recon_in_progress) {
        return false;
    }

    // Compute short IDs for local set
    std::set<ShortTxId> shortIds;
    for (const auto& wtxid : state->m_local_set) {
        shortIds.insert(ComputeShortId(wtxid, state->k0, state->k1));
    }

    // Create sketch
    sketch = CreateSketch(shortIds);

    state->m_recon_in_progress = true;
    state->m_pending_sketch = sketch;

    logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:InitiateReconciliation",
        "Initiated reconciliation with peer " + std::to_string(peerId) +
        ", set size " + std::to_string(state->m_local_set.size()));

    return true;
}

bool TxReconciliationTracker::ProcessSketch(uint64_t peerId,
                                            const std::vector<uint8_t>& sketch,
                                            std::vector<uint256>& missing,
                                            std::vector<uint256>& toAnnounce) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it == m_states.end()) {
        return false;
    }

    auto& state = it->second;

    // Compute our short IDs and build mapping
    std::set<ShortTxId> ourShortIds;
    std::map<ShortTxId, uint256> shortIdToWtxid;
    for (const auto& wtxid : state->m_local_set) {
        ShortTxId sid = ComputeShortId(wtxid, state->k0, state->k1);
        ourShortIds.insert(sid);
        shortIdToWtxid[sid] = wtxid;
    }

    // Create our sketch
    auto ourSketch = CreateSketch(ourShortIds);

    // Decode difference
    std::set<ShortTxId> localOnly, remoteOnly;
    if (!DecodeSketch(ourSketch, sketch, localOnly, remoteOnly)) {
        logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:ProcessSketch",
            "Sketch decode failed for peer " + std::to_string(peerId));
        return false;
    }

#ifdef HAVE_MINISKETCH
    // With Minisketch, DecodeSketch returns the symmetric difference in remoteOnly
    // We need to separate into localOnly and remoteOnly based on our local set
    std::set<ShortTxId> actualLocalOnly, actualRemoteOnly;
    for (const auto& sid : remoteOnly) {
        if (ourShortIds.count(sid) > 0) {
            // This element is in our set, so we have it but peer doesn't
            actualLocalOnly.insert(sid);
        } else {
            // This element is NOT in our set, so peer has it but we don't
            actualRemoteOnly.insert(sid);
        }
    }
    localOnly = std::move(actualLocalOnly);
    remoteOnly = std::move(actualRemoteOnly);
#endif

    // Convert localOnly short IDs back to wtxids - these we announce to peer
    for (const auto& sid : localOnly) {
        auto wtxidIt = shortIdToWtxid.find(sid);
        if (wtxidIt != shortIdToWtxid.end()) {
            toAnnounce.push_back(wtxidIt->second);
        }
    }

    // remoteOnly contains short IDs that peer has but we don't
    // We need to request the full wtxids via REQSKETCHEXT
    if (!remoteOnly.empty()) {
        logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:ProcessSketch",
            "Peer " + std::to_string(peerId) + " has " + std::to_string(remoteOnly.size()) +
            " transactions we don't have");

        // Store pending requests for this peer
        state->m_pending_requests = remoteOnly;

        // Convert to vector for callback
        std::vector<ShortTxId> shortIdVec(remoteOnly.begin(), remoteOnly.end());

        // Send REQSKETCHEXT via callback if registered
        if (m_reqSketchExtCallback) {
            m_reqSketchExtCallback(peerId, shortIdVec);
            logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:ProcessSketch",
                "Sent REQSKETCHEXT to peer " + std::to_string(peerId) +
                " for " + std::to_string(shortIdVec.size()) + " short IDs");
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:ProcessSketch",
        "Reconciliation with peer " + std::to_string(peerId) + ": " +
        std::to_string(toAnnounce.size()) + " to announce, " +
        std::to_string(remoteOnly.size()) + " missing");

    return true;
}

void TxReconciliationTracker::CompleteReconciliation(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it != m_states.end()) {
        auto& state = it->second;
        state->m_recon_in_progress = false;
        state->m_last_recon_time = std::chrono::steady_clock::now();
        state->ClearLocalSet();
        state->m_pending_sketch.clear();
    }
}

ReconciliationRole TxReconciliationTracker::GetRole(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it != m_states.end()) {
        return it->second->role;
    }
    return ReconciliationRole::NONE;
}

void TxReconciliationTracker::DeriveKeys(uint64_t salt1, uint64_t salt2,
                                          bool weAreInitiator,
                                          uint64_t& k0, uint64_t& k1) {
    // Combine salts deterministically
    // Lower salt value peer is k0, higher is k1
    uint64_t combined[2];
    if ((salt1 < salt2) == weAreInitiator) {
        combined[0] = salt1;
        combined[1] = salt2;
    } else {
        combined[0] = salt2;
        combined[1] = salt1;
    }

    // Hash to derive keys
    SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(combined), sizeof(combined)});
    auto result = hasher.Finalize();

    // Extract k0 and k1 from hash
    k0 = 0;
    k1 = 0;
    for (int i = 0; i < 8; ++i) {
        k0 |= static_cast<uint64_t>(result[i]) << (i * 8);
        k1 |= static_cast<uint64_t>(result[8 + i]) << (i * 8);
    }
}

#ifdef HAVE_MINISKETCH

// Minisketch-based implementation (bandwidth efficient)
// Uses BCH codes for efficient set reconciliation

// Minisketch field size (32 bits for short IDs)
static constexpr uint32_t MINISKETCH_BITS = 32;

// False positive bits (2^-12 = ~0.02% false positive rate)
static constexpr uint32_t MINISKETCH_FPBITS = 12;

std::vector<uint8_t> TxReconciliationTracker::CreateSketch(
    const std::set<ShortTxId>& shortIds) {

    // Compute capacity based on set size with extra buffer for collisions
    size_t capacity = Minisketch::ComputeCapacity(MINISKETCH_BITS,
        std::min(shortIds.size() + 10, MAX_RECON_SET_SIZE), MINISKETCH_FPBITS);

    Minisketch sketch(MINISKETCH_BITS, 0, capacity);
    if (!sketch) {
        logging::GetLogger().Warning(logging::Category::NET, "txreconciliation.cpp:CreateSketch",
            "Failed to create Minisketch object");
        return {};
    }

    // Add all short IDs to the sketch
    for (const auto& sid : shortIds) {
        if (sid.id != 0) {  // Minisketch cannot handle element 0
            sketch.Add(sid.id);
        }
    }

    // Serialize the sketch
    auto serialized = sketch.Serialize();

    // Prepend capacity as header (needed for deserialization)
    std::vector<uint8_t> result;
    result.reserve(4 + serialized.size());

    uint32_t cap = static_cast<uint32_t>(capacity);
    result.push_back(cap & 0xFF);
    result.push_back((cap >> 8) & 0xFF);
    result.push_back((cap >> 16) & 0xFF);
    result.push_back((cap >> 24) & 0xFF);

    result.insert(result.end(), serialized.begin(), serialized.end());

    logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:CreateSketch",
        "Created Minisketch: " + std::to_string(shortIds.size()) + " elements, capacity " +
        std::to_string(capacity) + ", serialized " + std::to_string(result.size()) + " bytes");

    return result;
}

bool TxReconciliationTracker::DecodeSketch(
    const std::vector<uint8_t>& localSketch,
    const std::vector<uint8_t>& remoteSketch,
    std::set<ShortTxId>& localOnly,
    std::set<ShortTxId>& remoteOnly) {

    // Parse capacity from headers
    if (localSketch.size() < 4 || remoteSketch.size() < 4) {
        return false;
    }

    uint32_t localCap = localSketch[0] | (localSketch[1] << 8) |
                        (localSketch[2] << 16) | (localSketch[3] << 24);
    uint32_t remoteCap = remoteSketch[0] | (remoteSketch[1] << 8) |
                         (remoteSketch[2] << 16) | (remoteSketch[3] << 24);

    // Use minimum capacity for merged sketch
    size_t capacity = std::min(localCap, remoteCap);

    // Create sketches from serialized data
    Minisketch local(MINISKETCH_BITS, 0, localCap);
    Minisketch remote(MINISKETCH_BITS, 0, remoteCap);

    if (!local || !remote) {
        logging::GetLogger().Warning(logging::Category::NET, "txreconciliation.cpp:DecodeSketch",
            "Failed to create Minisketch objects for decoding");
        return false;
    }

    // Deserialize
    std::vector<unsigned char> localData(localSketch.begin() + 4, localSketch.end());
    std::vector<unsigned char> remoteData(remoteSketch.begin() + 4, remoteSketch.end());

    if (localData.size() != local.GetSerializedSize() ||
        remoteData.size() != remote.GetSerializedSize()) {
        logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:DecodeSketch",
            "Sketch size mismatch");
        return false;
    }

    local.Deserialize(localData);
    remote.Deserialize(remoteData);

    // Merge sketches to get the symmetric difference
    local.Merge(remote);

    // Decode the difference
    auto maxElements = Minisketch::ComputeMaxElements(MINISKETCH_BITS, capacity, MINISKETCH_FPBITS);
    auto decoded = local.Decode(maxElements);

    if (!decoded) {
        logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:DecodeSketch",
            "Minisketch decode failed - too many differences or collision");
        return false;
    }

    // The decoded elements are the symmetric difference
    // We need to determine which elements are local-only vs remote-only
    // by checking against our local set
    // Note: This requires the caller to track the mapping from short IDs to wtxids
    for (uint64_t elem : *decoded) {
        // For now, mark all as "remoteOnly" - the caller will filter
        // based on their local short ID set
        if (elem != 0) {
            remoteOnly.insert(ShortTxId(static_cast<uint32_t>(elem)));
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "txreconciliation.cpp:DecodeSketch",
        "Minisketch decoded " + std::to_string(decoded->size()) + " differences");

    return true;
}

#else // !HAVE_MINISKETCH

// Fallback: simplified implementation without Minisketch library
// Encodes short IDs directly (inefficient but functional)

std::vector<uint8_t> TxReconciliationTracker::CreateSketch(
    const std::set<ShortTxId>& shortIds) {

    std::vector<uint8_t> sketch;
    sketch.reserve(4 + shortIds.size() * 4);

    // Header: number of elements
    uint32_t count = static_cast<uint32_t>(shortIds.size());
    sketch.push_back(count & 0xFF);
    sketch.push_back((count >> 8) & 0xFF);
    sketch.push_back((count >> 16) & 0xFF);
    sketch.push_back((count >> 24) & 0xFF);

    // Elements
    for (const auto& sid : shortIds) {
        sketch.push_back(sid.id & 0xFF);
        sketch.push_back((sid.id >> 8) & 0xFF);
        sketch.push_back((sid.id >> 16) & 0xFF);
        sketch.push_back((sid.id >> 24) & 0xFF);
    }

    return sketch;
}

bool TxReconciliationTracker::DecodeSketch(
    const std::vector<uint8_t>& localSketch,
    const std::vector<uint8_t>& remoteSketch,
    std::set<ShortTxId>& localOnly,
    std::set<ShortTxId>& remoteOnly) {

    // Parse local sketch
    if (localSketch.size() < 4) return false;
    uint32_t localCount = localSketch[0] | (localSketch[1] << 8) |
                          (localSketch[2] << 16) | (localSketch[3] << 24);
    if (localSketch.size() < 4 + localCount * 4) return false;

    std::set<ShortTxId> localSet;
    for (uint32_t i = 0; i < localCount; ++i) {
        size_t offset = 4 + i * 4;
        uint32_t id = localSketch[offset] | (localSketch[offset + 1] << 8) |
                      (localSketch[offset + 2] << 16) | (localSketch[offset + 3] << 24);
        localSet.insert(ShortTxId(id));
    }

    // Parse remote sketch
    if (remoteSketch.size() < 4) return false;
    uint32_t remoteCount = remoteSketch[0] | (remoteSketch[1] << 8) |
                           (remoteSketch[2] << 16) | (remoteSketch[3] << 24);
    if (remoteSketch.size() < 4 + remoteCount * 4) return false;

    std::set<ShortTxId> remoteSet;
    for (uint32_t i = 0; i < remoteCount; ++i) {
        size_t offset = 4 + i * 4;
        uint32_t id = remoteSketch[offset] | (remoteSketch[offset + 1] << 8) |
                      (remoteSketch[offset + 2] << 16) | (remoteSketch[offset + 3] << 24);
        remoteSet.insert(ShortTxId(id));
    }

    // Compute set differences
    for (const auto& sid : localSet) {
        if (remoteSet.find(sid) == remoteSet.end()) {
            localOnly.insert(sid);
        }
    }

    for (const auto& sid : remoteSet) {
        if (localSet.find(sid) == localSet.end()) {
            remoteOnly.insert(sid);
        }
    }

    return true;
}

#endif // HAVE_MINISKETCH

// Global instance
static std::unique_ptr<TxReconciliationTracker> g_tx_reconciliation;
static std::once_flag g_tx_reconciliation_init;

TxReconciliationTracker& GetTxReconciliation() {
    std::call_once(g_tx_reconciliation_init, []() {
        g_tx_reconciliation = std::make_unique<TxReconciliationTracker>();
    });
    return *g_tx_reconciliation;
}

bool IsErlayEnabled() {
    return g_erlay_enabled.load();
}

void SetErlayEnabled(bool enabled) {
    g_erlay_enabled.store(enabled);
}

std::vector<ShortTxId> TxReconciliationTracker::GetPendingRequests(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it == m_states.end()) {
        return {};
    }

    return std::vector<ShortTxId>(
        it->second->m_pending_requests.begin(),
        it->second->m_pending_requests.end());
}

void TxReconciliationTracker::ProcessReqSketchExtResponse(
    uint64_t peerId,
    const std::vector<uint256>& wtxids) {

    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(peerId);
    if (it == m_states.end()) {
        return;
    }

    auto& state = it->second;

    // The response contains full wtxids for the short IDs we requested
    // Add them to the remote set (peer has these transactions)
    for (const auto& wtxid : wtxids) {
        state->AddToRemoteSet(wtxid);
    }

    // Clear pending requests
    state->m_pending_requests.clear();

    logging::GetLogger().Debug(logging::Category::NET,
        "txreconciliation.cpp:ProcessReqSketchExtResponse",
        "Received " + std::to_string(wtxids.size()) +
        " wtxids from peer " + std::to_string(peerId));
}

std::vector<uint8_t> TxReconciliationTracker::SerializeShortIds(
    const std::vector<ShortTxId>& shortIds) {

    std::vector<uint8_t> data;
    data.reserve(4 + shortIds.size() * 4);

    // Header: count of short IDs
    uint32_t count = static_cast<uint32_t>(shortIds.size());
    data.push_back(count & 0xFF);
    data.push_back((count >> 8) & 0xFF);
    data.push_back((count >> 16) & 0xFF);
    data.push_back((count >> 24) & 0xFF);

    // Short IDs (4 bytes each)
    for (const auto& sid : shortIds) {
        data.push_back(sid.id & 0xFF);
        data.push_back((sid.id >> 8) & 0xFF);
        data.push_back((sid.id >> 16) & 0xFF);
        data.push_back((sid.id >> 24) & 0xFF);
    }

    return data;
}

std::vector<ShortTxId> TxReconciliationTracker::DeserializeShortIds(
    const std::vector<uint8_t>& data) {

    std::vector<ShortTxId> shortIds;

    if (data.size() < 4) {
        return shortIds;
    }

    // Read count
    uint32_t count = data[0] | (data[1] << 8) | (data[2] << 16) | (data[3] << 24);

    // Validate size
    if (data.size() < 4 + count * 4) {
        return shortIds;
    }

    shortIds.reserve(count);

    // Read short IDs
    for (uint32_t i = 0; i < count; ++i) {
        size_t offset = 4 + i * 4;
        uint32_t id = data[offset] | (data[offset + 1] << 8) |
                      (data[offset + 2] << 16) | (data[offset + 3] << 24);
        shortIds.push_back(ShortTxId(id));
    }

    return shortIds;
}

} // namespace net
