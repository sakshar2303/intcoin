// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/channeldb.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/random.h>
#include <util/logging.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <fstream>

namespace lightning {

// ============================================================================
// Serialization helpers
// ============================================================================

namespace {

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

void WriteBytes(std::vector<uint8_t>& out, const uint8_t* data, size_t len) {
    WriteUint32(out, static_cast<uint32_t>(len));
    out.insert(out.end(), data, data + len);
}

void WriteHash(std::vector<uint8_t>& out, const uint256& hash) {
    out.insert(out.end(), hash.begin(), hash.end());
}

void WriteString(std::vector<uint8_t>& out, const std::string& str) {
    WriteUint32(out, static_cast<uint32_t>(str.size()));
    out.insert(out.end(), str.begin(), str.end());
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

bool ReadBytes(const std::vector<uint8_t>& in, size_t& pos, std::vector<uint8_t>& out) {
    uint32_t len;
    if (!ReadUint32(in, pos, len)) return false;
    if (pos + len > in.size()) return false;
    out.assign(in.begin() + pos, in.begin() + pos + len);
    pos += len;
    return true;
}

bool ReadHash(const std::vector<uint8_t>& in, size_t& pos, uint256& hash) {
    if (pos + 32 > in.size()) return false;
    hash = uint256(std::span<const uint8_t>(in.data() + pos, 32));
    pos += 32;
    return true;
}

bool ReadString(const std::vector<uint8_t>& in, size_t& pos, std::string& str) {
    uint32_t len;
    if (!ReadUint32(in, pos, len)) return false;
    if (pos + len > in.size()) return false;
    str.assign(in.begin() + pos, in.begin() + pos + len);
    pos += len;
    return true;
}

} // anonymous namespace

// ============================================================================
// HTLCData serialization
// ============================================================================

std::vector<uint8_t> HTLCData::Serialize() const {
    std::vector<uint8_t> out;

    WriteUint8(out, 1);  // Version
    WriteUint64(out, htlc_id);
    WriteHash(out, channel_id.id);
    WriteHash(out, payment_hash);
    WriteInt64(out, amount_mint);
    WriteUint32(out, cltv_expiry);
    WriteUint8(out, incoming ? 1 : 0);
    WriteUint8(out, static_cast<uint8_t>(state));

    WriteUint8(out, source_channel.has_value() ? 1 : 0);
    if (source_channel) {
        WriteHash(out, source_channel->id);
        WriteUint64(out, source_htlc_id.value_or(0));
    }

    WriteInt64(out, created_time);
    WriteInt64(out, resolved_time);

    return out;
}

std::optional<HTLCData> HTLCData::Deserialize(const std::vector<uint8_t>& data) {
    HTLCData htlc;
    size_t pos = 0;

    uint8_t version;
    if (!ReadUint8(data, pos, version)) return std::nullopt;
    if (version != 1) return std::nullopt;

    if (!ReadUint64(data, pos, htlc.htlc_id)) return std::nullopt;
    if (!ReadHash(data, pos, htlc.channel_id.id)) return std::nullopt;
    if (!ReadHash(data, pos, htlc.payment_hash)) return std::nullopt;
    if (!ReadInt64(data, pos, htlc.amount_mint)) return std::nullopt;
    if (!ReadUint32(data, pos, htlc.cltv_expiry)) return std::nullopt;

    uint8_t incoming;
    if (!ReadUint8(data, pos, incoming)) return std::nullopt;
    htlc.incoming = (incoming != 0);

    uint8_t state;
    if (!ReadUint8(data, pos, state)) return std::nullopt;
    htlc.state = static_cast<HTLCState>(state);

    uint8_t has_source;
    if (!ReadUint8(data, pos, has_source)) return std::nullopt;
    if (has_source) {
        uint256 source_id;
        if (!ReadHash(data, pos, source_id)) return std::nullopt;
        htlc.source_channel = ChannelId(source_id);
        uint64_t source_htlc;
        if (!ReadUint64(data, pos, source_htlc)) return std::nullopt;
        htlc.source_htlc_id = source_htlc;
    }

    if (!ReadInt64(data, pos, htlc.created_time)) return std::nullopt;
    if (!ReadInt64(data, pos, htlc.resolved_time)) return std::nullopt;

    return htlc;
}

// ============================================================================
// PaymentData serialization
// ============================================================================

std::vector<uint8_t> PaymentData::Serialize() const {
    std::vector<uint8_t> out;

    WriteUint8(out, 1);
    WriteHash(out, payment_hash);
    WriteHash(out, payment_preimage);
    WriteHash(out, payment_secret);
    WriteInt64(out, amount_mint);
    WriteInt64(out, fees_mint);
    WriteUint8(out, static_cast<uint8_t>(status));
    WriteString(out, destination);
    WriteString(out, description);
    WriteInt64(out, created_time);
    WriteInt64(out, settled_time);

    WriteUint32(out, static_cast<uint32_t>(route_hops.size()));
    for (const auto& hop : route_hops) {
        WriteString(out, hop);
    }

    return out;
}

std::optional<PaymentData> PaymentData::Deserialize(const std::vector<uint8_t>& data) {
    PaymentData payment;
    size_t pos = 0;

    uint8_t version;
    if (!ReadUint8(data, pos, version)) return std::nullopt;
    if (version != 1) return std::nullopt;

    if (!ReadHash(data, pos, payment.payment_hash)) return std::nullopt;
    if (!ReadHash(data, pos, payment.payment_preimage)) return std::nullopt;
    if (!ReadHash(data, pos, payment.payment_secret)) return std::nullopt;
    if (!ReadInt64(data, pos, payment.amount_mint)) return std::nullopt;
    if (!ReadInt64(data, pos, payment.fees_mint)) return std::nullopt;

    uint8_t status;
    if (!ReadUint8(data, pos, status)) return std::nullopt;
    payment.status = static_cast<PaymentData::Status>(status);

    if (!ReadString(data, pos, payment.destination)) return std::nullopt;
    if (!ReadString(data, pos, payment.description)) return std::nullopt;
    if (!ReadInt64(data, pos, payment.created_time)) return std::nullopt;
    if (!ReadInt64(data, pos, payment.settled_time)) return std::nullopt;

    uint32_t hop_count;
    if (!ReadUint32(data, pos, hop_count)) return std::nullopt;
    for (uint32_t i = 0; i < hop_count; i++) {
        std::string hop;
        if (!ReadString(data, pos, hop)) return std::nullopt;
        payment.route_hops.push_back(hop);
    }

    return payment;
}

// ============================================================================
// InvoiceData serialization
// ============================================================================

std::vector<uint8_t> InvoiceData::Serialize() const {
    std::vector<uint8_t> out;

    WriteUint8(out, 1);
    WriteHash(out, payment_hash);
    WriteHash(out, payment_secret);
    WriteInt64(out, amount_mint);
    WriteString(out, description);
    WriteInt64(out, created_time);
    WriteInt64(out, expiry);
    WriteUint8(out, static_cast<uint8_t>(status));

    WriteUint8(out, preimage.has_value() ? 1 : 0);
    if (preimage) {
        WriteHash(out, *preimage);
    }
    WriteInt64(out, settled_time);

    return out;
}

std::optional<InvoiceData> InvoiceData::Deserialize(const std::vector<uint8_t>& data) {
    InvoiceData invoice;
    size_t pos = 0;

    uint8_t version;
    if (!ReadUint8(data, pos, version)) return std::nullopt;
    if (version != 1) return std::nullopt;

    if (!ReadHash(data, pos, invoice.payment_hash)) return std::nullopt;
    if (!ReadHash(data, pos, invoice.payment_secret)) return std::nullopt;
    if (!ReadInt64(data, pos, invoice.amount_mint)) return std::nullopt;
    if (!ReadString(data, pos, invoice.description)) return std::nullopt;
    if (!ReadInt64(data, pos, invoice.created_time)) return std::nullopt;
    if (!ReadInt64(data, pos, invoice.expiry)) return std::nullopt;

    uint8_t status;
    if (!ReadUint8(data, pos, status)) return std::nullopt;
    invoice.status = static_cast<InvoiceData::Status>(status);

    uint8_t has_preimage;
    if (!ReadUint8(data, pos, has_preimage)) return std::nullopt;
    if (has_preimage) {
        uint256 preimage;
        if (!ReadHash(data, pos, preimage)) return std::nullopt;
        invoice.preimage = preimage;
    }
    if (!ReadInt64(data, pos, invoice.settled_time)) return std::nullopt;

    return invoice;
}

// ============================================================================
// ChannelDB implementation
// ============================================================================

ChannelDB::~ChannelDB() {
    Close();
}

bool ChannelDB::Initialize(const std::filesystem::path& path) {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_path = path;

    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    if (ec) {
        logging::GetLogger().Error(logging::Category::DB, "ChannelDB::Initialize",
            "Failed to create directory: " + path.string());
        return false;
    }

    m_db = storage::CreateDatabase("leveldb");
    if (!m_db) {
        logging::GetLogger().Error(logging::Category::DB, "ChannelDB::Initialize",
            "Failed to create database instance");
        return false;
    }

    storage::DBOptions opts;
    opts.create_if_missing = true;

    auto err = m_db->Open((path / "channeldb").string(), opts);
    if (err != storage::DBError::OK) {
        logging::GetLogger().Error(logging::Category::DB, "ChannelDB::Initialize",
            "Failed to open database");
        m_db.reset();
        return false;
    }

    if (!CheckVersion()) {
        Close();
        return false;
    }

    logging::GetLogger().Info(logging::Category::DB, "ChannelDB::Initialize",
        "Lightning channel database opened at " + path.string());

    return true;
}

void ChannelDB::Close() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_db) {
        m_db->Close();
        m_db.reset();
    }
}

std::string ChannelDB::MakeChannelKey(const ChannelId& channel_id) {
    std::string key;
    key.push_back(DBKeys::CHANNEL_PREFIX);
    key.append(reinterpret_cast<const char*>(channel_id.id.begin()), 32);
    return key;
}

std::string ChannelDB::MakeHTLCKey(const ChannelId& channel_id, uint64_t htlc_id) {
    std::string key;
    key.push_back(DBKeys::CHANNEL_HTLC_PREFIX);
    key.append(reinterpret_cast<const char*>(channel_id.id.begin()), 32);
    for (int i = 7; i >= 0; i--) {
        key.push_back((htlc_id >> (i * 8)) & 0xFF);
    }
    return key;
}

std::string ChannelDB::MakePaymentKey(const uint256& payment_hash) {
    std::string key;
    key.push_back(DBKeys::PAYMENT_PREFIX);
    key.append(reinterpret_cast<const char*>(payment_hash.begin()), 32);
    return key;
}

std::string ChannelDB::MakeInvoiceKey(const uint256& payment_hash) {
    std::string key;
    key.push_back(DBKeys::INVOICE_PREFIX);
    key.append(reinterpret_cast<const char*>(payment_hash.begin()), 32);
    return key;
}

std::string ChannelDB::MakeRevocationKey(const ChannelId& channel_id, uint64_t commitment_number) {
    std::string key;
    key.push_back(DBKeys::CHANNEL_REVOCATION_PREFIX);
    key.append(reinterpret_cast<const char*>(channel_id.id.begin()), 32);
    for (int i = 7; i >= 0; i--) {
        key.push_back((commitment_number >> (i * 8)) & 0xFF);
    }
    return key;
}

std::string ChannelDB::MakeNodeKey(const wallet::CPubKey& node_id) {
    std::string key;
    key.push_back(DBKeys::GRAPH_NODE_PREFIX);
    key.append(reinterpret_cast<const char*>(node_id.begin()), node_id.size());
    return key;
}

std::string ChannelDB::MakeGraphChannelKey(ShortChannelId scid) {
    std::string key;
    key.push_back(DBKeys::GRAPH_CHANNEL_PREFIX);
    for (int i = 7; i >= 0; i--) {
        key.push_back((scid.id >> (i * 8)) & 0xFF);
    }
    return key;
}

std::string ChannelDB::MakePolicyKey(ShortChannelId scid, const wallet::CPubKey& node_id) {
    std::string key;
    key.push_back(DBKeys::GRAPH_POLICY_PREFIX);
    for (int i = 7; i >= 0; i--) {
        key.push_back((scid.id >> (i * 8)) & 0xFF);
    }
    key.append(reinterpret_cast<const char*>(node_id.begin()), node_id.size());
    return key;
}

bool ChannelDB::CheckVersion() {
    std::string keyStr;
    keyStr.push_back(DBKeys::META_PREFIX);
    keyStr.append(DBKeys::DB_VERSION_KEY);

    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    std::vector<uint8_t> value;

    auto err = m_db->Get(std::span<const uint8_t>(key), value);
    if (err == storage::DBError::OK) {
        if (value.size() < 4) return false;
        uint32_t version = 0;
        for (int i = 0; i < 4; i++) {
            version = (version << 8) | value[i];
        }
        if (version != DB_VERSION) {
            logging::GetLogger().Error(logging::Category::DB, "ChannelDB::CheckVersion",
                "Database version mismatch: got " + std::to_string(version) +
                ", expected " + std::to_string(DB_VERSION));
            return false;
        }
        return true;
    }

    return WriteVersion();
}

bool ChannelDB::WriteVersion() {
    std::string keyStr;
    keyStr.push_back(DBKeys::META_PREFIX);
    keyStr.append(DBKeys::DB_VERSION_KEY);

    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    std::vector<uint8_t> value;
    for (int i = 3; i >= 0; i--) {
        value.push_back((DB_VERSION >> (i * 8)) & 0xFF);
    }

    return m_db->Put(std::span<const uint8_t>(key), std::span<const uint8_t>(value)) == storage::DBError::OK;
}

// Payment operations

bool ChannelDB::SavePayment(const PaymentData& payment) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) return false;

    std::string keyStr = MakePaymentKey(payment.payment_hash);
    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    auto value = payment.Serialize();

    return m_db->Put(std::span<const uint8_t>(key), std::span<const uint8_t>(value)) == storage::DBError::OK;
}

std::optional<PaymentData> ChannelDB::LoadPayment(const uint256& payment_hash) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) return std::nullopt;

    std::string keyStr = MakePaymentKey(payment_hash);
    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    std::vector<uint8_t> value;

    if (m_db->Get(std::span<const uint8_t>(key), value) != storage::DBError::OK) {
        return std::nullopt;
    }

    return PaymentData::Deserialize(value);
}

std::vector<PaymentData> ChannelDB::ListPayments() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<PaymentData> result;
    if (!m_db) return result;

    std::string prefix;
    prefix.push_back(DBKeys::PAYMENT_PREFIX);

    auto iter = m_db->NewIterator();
    if (!iter) return result;

    std::vector<uint8_t> prefixBytes(prefix.begin(), prefix.end());
    iter->Seek(std::span<const uint8_t>(prefixBytes));

    while (iter->Valid()) {
        auto keySpan = iter->Key();
        if (keySpan.empty() || keySpan[0] != static_cast<uint8_t>(DBKeys::PAYMENT_PREFIX)) break;

        auto valueSpan = iter->Value();
        std::vector<uint8_t> data(valueSpan.begin(), valueSpan.end());
        auto payment = PaymentData::Deserialize(data);
        if (payment) {
            result.push_back(*payment);
        }
        iter->Next();
    }

    return result;
}

std::vector<PaymentData> ChannelDB::ListPaymentsByStatus(PaymentData::Status status) {
    auto all = ListPayments();
    std::vector<PaymentData> result;
    for (const auto& p : all) {
        if (p.status == status) {
            result.push_back(p);
        }
    }
    return result;
}

// Invoice operations

bool ChannelDB::SaveInvoice(const InvoiceData& invoice) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) return false;

    std::string keyStr = MakeInvoiceKey(invoice.payment_hash);
    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    auto value = invoice.Serialize();

    return m_db->Put(std::span<const uint8_t>(key), std::span<const uint8_t>(value)) == storage::DBError::OK;
}

std::optional<InvoiceData> ChannelDB::LoadInvoice(const uint256& payment_hash) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) return std::nullopt;

    std::string keyStr = MakeInvoiceKey(payment_hash);
    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    std::vector<uint8_t> value;

    if (m_db->Get(std::span<const uint8_t>(key), value) != storage::DBError::OK) {
        return std::nullopt;
    }

    return InvoiceData::Deserialize(value);
}

bool ChannelDB::DeleteInvoice(const uint256& payment_hash) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) return false;

    std::string keyStr = MakeInvoiceKey(payment_hash);
    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());

    return m_db->Delete(std::span<const uint8_t>(key)) == storage::DBError::OK;
}

std::vector<InvoiceData> ChannelDB::ListInvoices() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<InvoiceData> result;
    if (!m_db) return result;

    std::string prefix;
    prefix.push_back(DBKeys::INVOICE_PREFIX);

    auto iter = m_db->NewIterator();
    if (!iter) return result;

    std::vector<uint8_t> prefixBytes(prefix.begin(), prefix.end());
    iter->Seek(std::span<const uint8_t>(prefixBytes));

    while (iter->Valid()) {
        auto keySpan = iter->Key();
        if (keySpan.empty() || keySpan[0] != static_cast<uint8_t>(DBKeys::INVOICE_PREFIX)) break;

        auto valueSpan = iter->Value();
        std::vector<uint8_t> data(valueSpan.begin(), valueSpan.end());
        auto invoice = InvoiceData::Deserialize(data);
        if (invoice) {
            result.push_back(*invoice);
        }
        iter->Next();
    }

    return result;
}

std::vector<InvoiceData> ChannelDB::ListInvoicesByStatus(InvoiceData::Status status) {
    auto all = ListInvoices();
    std::vector<InvoiceData> result;
    for (const auto& inv : all) {
        if (inv.status == status) {
            result.push_back(inv);
        }
    }
    return result;
}

// Revocation storage

bool ChannelDB::StoreRevocationSecret(const ChannelId& channel_id, uint64_t commitment_number,
                                       const uint256& secret) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) return false;

    std::string keyStr = MakeRevocationKey(channel_id, commitment_number);
    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    std::vector<uint8_t> value(secret.begin(), secret.end());

    return m_db->Put(std::span<const uint8_t>(key), std::span<const uint8_t>(value)) == storage::DBError::OK;
}

std::optional<uint256> ChannelDB::LoadRevocationSecret(const ChannelId& channel_id,
                                                        uint64_t commitment_number) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db) return std::nullopt;

    std::string keyStr = MakeRevocationKey(channel_id, commitment_number);
    std::vector<uint8_t> key(keyStr.begin(), keyStr.end());
    std::vector<uint8_t> value;

    if (m_db->Get(std::span<const uint8_t>(key), value) != storage::DBError::OK || value.size() != 32) {
        return std::nullopt;
    }

    return uint256(std::span<const uint8_t>(value.data(), 32));
}

std::map<uint64_t, uint256> ChannelDB::LoadAllRevocationSecrets(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::map<uint64_t, uint256> result;
    if (!m_db) return result;

    std::string prefix;
    prefix.push_back(DBKeys::CHANNEL_REVOCATION_PREFIX);
    prefix.append(reinterpret_cast<const char*>(channel_id.id.begin()), 32);

    auto iter = m_db->NewIterator();
    if (!iter) return result;

    std::vector<uint8_t> prefixBytes(prefix.begin(), prefix.end());
    iter->Seek(std::span<const uint8_t>(prefixBytes));

    while (iter->Valid()) {
        auto keySpan = iter->Key();
        if (keySpan.size() < prefix.size() + 8) break;
        if (std::memcmp(keySpan.data(), prefixBytes.data(), prefixBytes.size()) != 0) break;

        uint64_t commitment = 0;
        for (int i = 0; i < 8; i++) {
            commitment = (commitment << 8) | keySpan[prefix.size() + i];
        }

        auto valueSpan = iter->Value();
        if (valueSpan.size() == 32) {
            result[commitment] = uint256(std::span<const uint8_t>(valueSpan.data(), 32));
        }
        iter->Next();
    }

    return result;
}

// Maintenance

void ChannelDB::Compact() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_db) {
        m_db->Compact();
    }
}

size_t ChannelDB::GetDiskUsage() const {
    std::error_code ec;
    size_t total = 0;

    for (const auto& entry : std::filesystem::recursive_directory_iterator(m_path, ec)) {
        if (entry.is_regular_file()) {
            total += entry.file_size();
        }
    }

    return total;
}

bool ChannelDB::Backup(const std::filesystem::path& backup_path) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::error_code ec;
    std::filesystem::copy(m_path, backup_path,
        std::filesystem::copy_options::recursive |
        std::filesystem::copy_options::overwrite_existing, ec);

    return !ec;
}

NetworkGraph ChannelDB::LoadNetworkGraph() {
    // Would iterate over GRAPH_CHANNEL_PREFIX and GRAPH_NODE_PREFIX keys
    return NetworkGraph();
}

ChannelDB::GraphStats ChannelDB::GetGraphStats() {
    return GraphStats{};
}

// ============================================================================
// ChannelBackup
// ============================================================================

std::vector<uint8_t> ChannelBackup::Serialize() const {
    std::vector<uint8_t> out;

    WriteUint8(out, 1);
    WriteHash(out, channel_id.id);
    WriteHash(out, funding_outpoint.hash);
    WriteUint32(out, funding_outpoint.n);
    WriteBytes(out, remote_node_id.begin(), remote_node_id.size());
    WriteUint64(out, local_commitment_number);
    WriteHash(out, local_per_commitment_secret_seed);

    WriteUint32(out, static_cast<uint32_t>(local_shutdown_script.size()));
    out.insert(out.end(), local_shutdown_script.begin(), local_shutdown_script.end());

    return out;
}

std::optional<ChannelBackup> ChannelBackup::Deserialize(const std::vector<uint8_t>& data) {
    ChannelBackup backup;
    size_t pos = 0;

    uint8_t version;
    if (!ReadUint8(data, pos, version)) return std::nullopt;
    if (version != 1) return std::nullopt;

    if (!ReadHash(data, pos, backup.channel_id.id)) return std::nullopt;
    if (!ReadHash(data, pos, backup.funding_outpoint.hash)) return std::nullopt;
    if (!ReadUint32(data, pos, backup.funding_outpoint.n)) return std::nullopt;

    std::vector<uint8_t> node_bytes;
    if (!ReadBytes(data, pos, node_bytes)) return std::nullopt;
    backup.remote_node_id = wallet::CPubKey(node_bytes);

    if (!ReadUint64(data, pos, backup.local_commitment_number)) return std::nullopt;
    if (!ReadHash(data, pos, backup.local_per_commitment_secret_seed)) return std::nullopt;

    uint32_t script_len;
    if (!ReadUint32(data, pos, script_len)) return std::nullopt;
    if (pos + script_len > data.size()) return std::nullopt;
    backup.local_shutdown_script = CScript(data.begin() + pos, data.begin() + pos + script_len);

    return backup;
}

std::vector<uint8_t> ChannelBackup::Encrypt(const std::string& password) const {
    crypto::SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(password.data()), password.size()));
    auto key = hasher.Finalize();

    auto plaintext = Serialize();

    std::vector<uint8_t> ciphertext;
    ciphertext.reserve(plaintext.size() + 16);

    std::array<uint8_t, 16> nonce;
    crypto::GetRandomBytes(crypto::MutableByteSpan(nonce));
    ciphertext.insert(ciphertext.end(), nonce.begin(), nonce.end());

    crypto::SHA3_256 stream_hasher;
    stream_hasher.Update(std::span<const uint8_t>(key.data(), key.size()));
    stream_hasher.Update(std::span<const uint8_t>(nonce.data(), nonce.size()));
    auto stream = stream_hasher.Finalize();

    for (size_t i = 0; i < plaintext.size(); i++) {
        ciphertext.push_back(plaintext[i] ^ stream[i % 32]);
    }

    return ciphertext;
}

std::optional<ChannelBackup> ChannelBackup::Decrypt(const std::vector<uint8_t>& encrypted,
                                                     const std::string& password) {
    if (encrypted.size() < 16) return std::nullopt;

    crypto::SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(password.data()), password.size()));
    auto key = hasher.Finalize();

    std::array<uint8_t, 16> nonce;
    std::copy(encrypted.begin(), encrypted.begin() + 16, nonce.begin());

    crypto::SHA3_256 stream_hasher;
    stream_hasher.Update(std::span<const uint8_t>(key.data(), key.size()));
    stream_hasher.Update(std::span<const uint8_t>(nonce.data(), nonce.size()));
    auto stream = stream_hasher.Finalize();

    std::vector<uint8_t> plaintext;
    for (size_t i = 16; i < encrypted.size(); i++) {
        plaintext.push_back(encrypted[i] ^ stream[(i - 16) % 32]);
    }

    return Deserialize(plaintext);
}

// ============================================================================
// SCBManager
// ============================================================================

bool SCBManager::Initialize(const std::filesystem::path& path, const std::string& password) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_path = path;
    m_password = password;
    return LoadBackups();
}

bool SCBManager::AddChannelBackup(const ChannelBackup& backup) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_backups[backup.channel_id] = backup;
    return SaveBackups();
}

bool SCBManager::RemoveChannelBackup(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_backups.erase(channel_id);
    return SaveBackups();
}

std::vector<ChannelBackup> SCBManager::LoadAllBackups() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<ChannelBackup> result;
    for (const auto& [_, backup] : m_backups) {
        result.push_back(backup);
    }
    return result;
}

bool SCBManager::ExportBackups(const std::filesystem::path& export_path) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint8_t> all_data;
    WriteUint32(all_data, static_cast<uint32_t>(m_backups.size()));

    for (const auto& [_, backup] : m_backups) {
        auto encrypted = backup.Encrypt(m_password);
        WriteBytes(all_data, encrypted.data(), encrypted.size());
    }

    std::ofstream file(export_path, std::ios::binary);
    if (!file.is_open()) return false;
    file.write(reinterpret_cast<const char*>(all_data.data()), all_data.size());
    return file.good();
}

bool SCBManager::ImportBackups(const std::filesystem::path& import_path) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::ifstream file(import_path, std::ios::binary);
    if (!file.is_open()) return false;

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    size_t pos = 0;

    uint32_t count;
    if (!ReadUint32(data, pos, count)) return false;

    for (uint32_t i = 0; i < count; i++) {
        std::vector<uint8_t> encrypted;
        if (!ReadBytes(data, pos, encrypted)) return false;

        auto backup = ChannelBackup::Decrypt(encrypted, m_password);
        if (backup) {
            m_backups[backup->channel_id] = *backup;
        }
    }

    return SaveBackups();
}

bool SCBManager::SaveBackups() {
    std::vector<uint8_t> all_data;
    WriteUint32(all_data, static_cast<uint32_t>(m_backups.size()));

    for (const auto& [_, backup] : m_backups) {
        auto encrypted = backup.Encrypt(m_password);
        WriteBytes(all_data, encrypted.data(), encrypted.size());
    }

    std::ofstream file(m_path, std::ios::binary);
    if (!file.is_open()) return false;
    file.write(reinterpret_cast<const char*>(all_data.data()), all_data.size());
    return file.good();
}

bool SCBManager::LoadBackups() {
    if (!std::filesystem::exists(m_path)) {
        return true;
    }

    std::ifstream file(m_path, std::ios::binary);
    if (!file.is_open()) return false;

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    size_t pos = 0;

    uint32_t count;
    if (!ReadUint32(data, pos, count)) return false;

    for (uint32_t i = 0; i < count; i++) {
        std::vector<uint8_t> encrypted;
        if (!ReadBytes(data, pos, encrypted)) return false;

        auto backup = ChannelBackup::Decrypt(encrypted, m_password);
        if (backup) {
            m_backups[backup->channel_id] = *backup;
        }
    }

    return true;
}

} // namespace lightning
