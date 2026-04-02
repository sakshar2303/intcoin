// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/addrdb.h>

#include <crypto/interface/hash.h>
#include <net/addrman.h>
#include <net/banman.h>
#include <net/params.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <sstream>

#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace net {

namespace fs = std::filesystem;

// ============================================================================
// Helper: Compact Size Read/Write
// ============================================================================

template<typename Stream>
void WriteCompactSize(Stream& s, uint64_t n) {
    CompactSize cs(n);
    cs.Serialize(s);
}

template<typename Stream>
uint64_t ReadCompactSize(Stream& s) {
    CompactSize cs;
    cs.Unserialize(s);
    return cs.n;
}

// ============================================================================
// Helper: File Stream
// ============================================================================

/**
 * File stream wrapper supporting serialization operations.
 * Provides both read and write capabilities with automatic cleanup.
 */
class FileStream {
public:
    FileStream() = default;

    explicit FileStream(FILE* file) : m_file(file) {}

    ~FileStream() {
        if (m_file) {
            fclose(m_file);
        }
    }

    // Non-copyable
    FileStream(const FileStream&) = delete;
    FileStream& operator=(const FileStream&) = delete;

    // Moveable
    FileStream(FileStream&& other) noexcept : m_file(other.m_file) {
        other.m_file = nullptr;
    }

    FileStream& operator=(FileStream&& other) noexcept {
        if (this != &other) {
            if (m_file) fclose(m_file);
            m_file = other.m_file;
            other.m_file = nullptr;
        }
        return *this;
    }

    bool IsNull() const { return m_file == nullptr; }

    void write(const char* data, size_t len) {
        if (!m_file) {
            throw std::ios_base::failure("write to null file");
        }
        if (fwrite(data, 1, len, m_file) != len) {
            throw std::ios_base::failure("write failed");
        }
    }

    void read(char* data, size_t len) {
        if (!m_file) {
            throw std::ios_base::failure("read from null file");
        }
        if (fread(data, 1, len, m_file) != len) {
            throw std::ios_base::failure("read failed");
        }
    }

    bool Flush() {
        if (!m_file) return false;
        return fflush(m_file) == 0;
    }

    bool Sync() {
#ifdef _WIN32
        return Flush() && _commit(_fileno(m_file)) == 0;
#else
        return Flush() && fsync(fileno(m_file)) == 0;
#endif
    }

    int Close() {
        if (!m_file) return 0;
        int ret = fclose(m_file);
        m_file = nullptr;
        return ret;
    }

    FILE* Release() {
        FILE* f = m_file;
        m_file = nullptr;
        return f;
    }

    long Size() {
        if (!m_file) return -1;
        long pos = ftell(m_file);
        if (fseek(m_file, 0, SEEK_END) != 0) return -1;
        long size = ftell(m_file);
        fseek(m_file, pos, SEEK_SET);
        return size;
    }

private:
    FILE* m_file{nullptr};
};

// ============================================================================
// Helper: Hashing Stream Writer
// ============================================================================

/**
 * Stream wrapper that computes hash while writing.
 * Used to generate checksum for data files.
 */
class HashedStreamWriter {
public:
    explicit HashedStreamWriter(FileStream& stream)
        : m_stream(stream), m_hasher(crypto::CreateSHA3_256()) {
        m_hasher->Init();
    }

    void write(const char* data, size_t len) {
        m_stream.write(data, len);
        m_hasher->Update(crypto::ByteSpan{
            reinterpret_cast<const uint8_t*>(data), len});
    }

    crypto::HashBytes GetHash() {
        return m_hasher->Finalize();
    }

private:
    FileStream& m_stream;
    std::unique_ptr<crypto::IHashFunction> m_hasher;
};

/**
 * Stream wrapper that verifies hash while reading.
 */
class HashedStreamReader {
public:
    explicit HashedStreamReader(FileStream& stream)
        : m_stream(stream), m_hasher(crypto::CreateSHA3_256()) {
        m_hasher->Init();
    }

    void read(char* data, size_t len) {
        m_stream.read(data, len);
        m_hasher->Update(crypto::ByteSpan{
            reinterpret_cast<const uint8_t*>(data), len});
    }

    crypto::HashBytes GetHash() {
        return m_hasher->Finalize();
    }

private:
    FileStream& m_stream;
    std::unique_ptr<crypto::IHashFunction> m_hasher;
};

// ============================================================================
// Helper: Serialization with Checksum
// ============================================================================

namespace {

/**
 * Serialize data to file with header and checksum.
 *
 * Format:
 *   [4 bytes] Magic bytes (network-specific)
 *   [4 bytes] Format version
 *   [N bytes] Serialized data
 *   [32 bytes] SHA3-256 checksum of magic + version + data
 */
template<typename Data>
bool SerializeDB(FileStream& stream, const Data& data) {
    try {
        HashedStreamWriter writer(stream);

        // Write magic bytes
        const auto& params = GetActiveChainParams();
        writer.write(reinterpret_cast<const char*>(params.pchMessageStart.data()), 4);

        // Write version
        uint32_t version = ADDRDB_FORMAT_VERSION;
        ::Serialize(writer, version);

        // Write data
        ::Serialize(writer, data);

        // Write checksum
        auto hash = writer.GetHash();
        stream.write(reinterpret_cast<const char*>(hash.data()), hash.size());

        return true;
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            std::string("SerializeDB: ") + e.what());
        return false;
    }
}

/**
 * Serialize data to file atomically.
 *
 * Writes to a temporary file first, then renames to final path.
 * This prevents corruption if the process crashes during write.
 */
template<typename Data>
bool SerializeFileDB(const std::string& prefix, const fs::path& path, const Data& data) {
    // Generate random temp filename
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint16_t> dis(0, 0xFFFF);
    uint16_t randv = dis(gen);

    char tmpfn[64];
    snprintf(tmpfn, sizeof(tmpfn), "%s.%04x.tmp", prefix.c_str(), randv);

    fs::path tmpPath = path.parent_path() / tmpfn;

    // Open temp file with restricted permissions (0600 = owner read/write only)
    // Use FileStream RAII wrapper immediately to ensure proper cleanup
    FileStream stream;
#ifndef _WIN32
    // Use open() with explicit mode to avoid world-readable file creation
    int fd = open(tmpPath.string().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        LOG_ERROR(logging::Category::NET,
            "SerializeFileDB: Failed to open " + tmpPath.string());
        return false;
    }
    FILE* file = fdopen(fd, "wb"); // lgtm [cpp/missing-close] - FileStream RAII closes below
    if (!file) {
        close(fd); // fdopen failed, close the fd manually
        LOG_ERROR(logging::Category::NET,
            "SerializeFileDB: Failed to fdopen " + tmpPath.string());
        return false;
    }
    stream = FileStream(file); // RAII takes ownership immediately
#else
    FILE* file = fopen(tmpPath.string().c_str(), "wb"); // lgtm [cpp/missing-close] - FileStream RAII closes below
    if (!file) {
        LOG_ERROR(logging::Category::NET,
            "SerializeFileDB: Failed to open " + tmpPath.string());
        return false;
    }
    stream = FileStream(file); // RAII takes ownership immediately
#endif

    // Serialize data
    if (!SerializeDB(stream, data)) {
        stream.Close();
        fs::remove(tmpPath);
        return false;
    }

    // Sync and close
    if (!stream.Sync()) {
        LOG_ERROR(logging::Category::NET,
            "SerializeFileDB: Failed to sync " + tmpPath.string());
        stream.Close();
        fs::remove(tmpPath);
        return false;
    }

    if (stream.Close() != 0) {
        LOG_ERROR(logging::Category::NET,
            "SerializeFileDB: Failed to close " + tmpPath.string());
        fs::remove(tmpPath);
        return false;
    }

    // Atomic rename
    std::error_code ec;
    fs::rename(tmpPath, path, ec);
    if (ec) {
        LOG_ERROR(logging::Category::NET,
            "SerializeFileDB: Failed to rename " + tmpPath.string() + " to " + path.string());
        fs::remove(tmpPath);
        return false;
    }

    return true;
}

/**
 * Database file not found exception.
 */
class DbNotFoundError : public std::exception {
public:
    const char* what() const noexcept override {
        return "database file not found";
    }
};

/**
 * Invalid database version exception.
 */
class InvalidDbVersionError : public std::exception {
public:
    const char* what() const noexcept override {
        return "invalid database version";
    }
};

/**
 * Deserialize data from file with checksum verification.
 */
template<typename Data>
void DeserializeDB(FileStream& stream, Data& data, bool checkSum = true) {
    HashedStreamReader reader(stream);

    // Read and verify magic bytes
    const auto& params = GetActiveChainParams();
    std::array<uint8_t, 4> magic;
    reader.read(reinterpret_cast<char*>(magic.data()), 4);
    if (magic != params.pchMessageStart) {
        throw std::runtime_error("Invalid network magic number");
    }

    // Read and verify version
    uint32_t version;
    ::Unserialize(reader, version);
    if (version != ADDRDB_FORMAT_VERSION) {
        throw InvalidDbVersionError();
    }

    // Read data
    ::Unserialize(reader, data);

    // Verify checksum
    if (checkSum) {
        auto computedHash = reader.GetHash();

        std::array<uint8_t, 32> storedHash;
        stream.read(reinterpret_cast<char*>(storedHash.data()), 32);

        if (std::memcmp(computedHash.data(), storedHash.data(), 32) != 0) {
            throw std::runtime_error("Checksum mismatch, data corrupted");
        }
    }
}

/**
 * Deserialize data from file path.
 */
template<typename Data>
void DeserializeFileDB(const fs::path& path, Data& data) {
    if (!fs::exists(path)) {
        throw DbNotFoundError();
    }

    // Use FileStream RAII wrapper to ensure file is closed on all paths
    // lgtm [cpp/missing-close] - FileStream destructor calls fclose()
    FileStream stream([&path]() -> FileStream {
        FILE* file = fopen(path.string().c_str(), "rb");
        if (!file) {
            throw DbNotFoundError();
        }
        return FileStream(file);
    }());

    // Check file size limit
    long size = stream.Size();
    if (size < 0 || static_cast<size_t>(size) > MAX_ADDRDB_SIZE) {
        throw std::runtime_error("Database file too large");
    }

    DeserializeDB(stream, data);
}

} // anonymous namespace

// ============================================================================
// CBanDB Implementation
// ============================================================================

CBanDB::CBanDB(const fs::path& ban_list_path)
    : m_banlist_json(ban_list_path.string() + ".json") {}

bool CBanDB::Write(const banmap_t& banSet) {
    try {
        std::ofstream file(m_banlist_json);
        if (!file.is_open()) {
            LOG_ERROR(logging::Category::NET,
                "CBanDB::Write: Failed to open " + m_banlist_json.string());
            return false;
        }

        file << "{\n";
        file << "  \"" << JSON_KEY << "\": [\n";

        bool first = true;
        for (const auto& [subnet, entry] : banSet) {
            if (!first) {
                file << ",\n";
            }
            first = false;

            file << "    {\n";
            file << "      \"subnet\": \"" << subnet.ToString() << "\",\n";
            file << "      \"ban_until\": " << entry.nBanUntil << ",\n";
            file << "      \"create_time\": " << entry.nCreateTime << ",\n";
            file << "      \"reason\": \"" << BanReasonToString(entry.banReason) << "\"\n";
            file << "    }";
        }

        file << "\n  ]\n";
        file << "}\n";

        file.close();

        LOG_DEBUG(logging::Category::NET,
            "Wrote " + std::to_string(banSet.size()) + " bans to " + m_banlist_json.string());

        return true;
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            std::string("CBanDB::Write: ") + e.what());
        return false;
    }
}

bool CBanDB::Read(banmap_t& banSet) {
    try {
        if (!fs::exists(m_banlist_json)) {
            return false;
        }

        std::ifstream file(m_banlist_json);
        if (!file.is_open()) {
            LOG_WARNING(logging::Category::NET,
                "CBanDB::Read: Failed to open " + m_banlist_json.string());
            return false;
        }

        // Read entire file
        std::stringstream buffer;
        buffer << file.rdbuf();
        std::string json = buffer.str();
        file.close();

        banSet.clear();

        // Simple JSON parser for our specific format
        // Find banned_nets array
        size_t arrStart = json.find("\"" + std::string(JSON_KEY) + "\"");
        if (arrStart == std::string::npos) {
            LOG_WARNING(logging::Category::NET,
                "CBanDB::Read: Missing " + std::string(JSON_KEY) + " in " + m_banlist_json.string());
            return false;
        }

        arrStart = json.find('[', arrStart);
        if (arrStart == std::string::npos) {
            return false;
        }

        size_t arrEnd = json.find(']', arrStart);
        if (arrEnd == std::string::npos) {
            return false;
        }

        // Safe subtraction: arrEnd >= arrStart guaranteed since find starts at arrStart
        // Need arrEnd > arrStart to have content (empty array is valid)
        std::string arrContent;
        if (arrEnd > arrStart + 1) {
            size_t contentStart = arrStart + 1;
            size_t contentLen = arrEnd - contentStart;  // Safe: arrEnd > arrStart + 1 = contentStart
            arrContent = json.substr(contentStart, contentLen);
        }

        // Parse each entry
        size_t pos = 0;
        while ((pos = arrContent.find('{', pos)) != std::string::npos) {
            size_t entryEnd = arrContent.find('}', pos);
            if (entryEnd == std::string::npos) break;

            std::string entry = arrContent.substr(pos, entryEnd - pos + 1);

            // Parse subnet
            std::string subnet;
            size_t subnetStart = entry.find("\"subnet\"");
            if (subnetStart != std::string::npos) {
                subnetStart = entry.find('\"', subnetStart + 8);
                if (subnetStart != std::string::npos) {
                    subnetStart++;
                    size_t subnetEnd = entry.find('\"', subnetStart);
                    if (subnetEnd != std::string::npos) {
                        subnet = entry.substr(subnetStart, subnetEnd - subnetStart);
                    }
                }
            }

            // Parse ban_until
            int64_t banUntil = 0;
            size_t banUntilStart = entry.find("\"ban_until\"");
            if (banUntilStart != std::string::npos) {
                banUntilStart = entry.find(':', banUntilStart) + 1;
                while (banUntilStart < entry.size() && (entry[banUntilStart] == ' ' || entry[banUntilStart] == '\t')) {
                    banUntilStart++;
                }
                banUntil = std::stoll(entry.substr(banUntilStart));
            }

            // Parse create_time
            int64_t createTime = 0;
            size_t createTimeStart = entry.find("\"create_time\"");
            if (createTimeStart != std::string::npos) {
                createTimeStart = entry.find(':', createTimeStart) + 1;
                while (createTimeStart < entry.size() && (entry[createTimeStart] == ' ' || entry[createTimeStart] == '\t')) {
                    createTimeStart++;
                }
                createTime = std::stoll(entry.substr(createTimeStart));
            }

            // Parse reason
            std::string reasonStr = "unknown";
            size_t reasonStart = entry.find("\"reason\"");
            if (reasonStart != std::string::npos) {
                reasonStart = entry.find('\"', reasonStart + 8);
                if (reasonStart != std::string::npos) {
                    reasonStart++;
                    size_t reasonEnd = entry.find('\"', reasonStart);
                    if (reasonEnd != std::string::npos) {
                        reasonStr = entry.substr(reasonStart, reasonEnd - reasonStart);
                    }
                }
            }

            // Create subnet and ban entry
            if (!subnet.empty()) {
                CSubNet subnetObj;
                if (subnetObj.SetFromString(subnet)) {
                    BanEntry banEntry;
                    banEntry.nBanUntil = banUntil;
                    banEntry.nCreateTime = createTime;
                    banEntry.banReason = ParseBanReason(reasonStr);
                    banSet[subnetObj] = banEntry;
                }
            }

            pos = entryEnd + 1;
        }

        LOG_DEBUG(logging::Category::NET,
            "Loaded " + std::to_string(banSet.size()) + " bans from " + m_banlist_json.string());

        return true;
    } catch (const std::exception& e) {
        LOG_WARNING(logging::Category::NET,
            std::string("CBanDB::Read: ") + e.what());
        return false;
    }
}

// ============================================================================
// Peer Address Database Functions
// ============================================================================

bool DumpPeerAddresses(const fs::path& datadir, const AddrMan& addr) {
    // AddrMan has its own Save() method that handles serialization internally.
    // We need to ensure the AddrMan's config dataDir matches.

    auto start = std::chrono::steady_clock::now();

    LOG_DEBUG(logging::Category::NET,
        "Dumping " + std::to_string(addr.Size()) + " addresses to peers.dat");

    // Use AddrMan's internal Save() method
    bool result = addr.Save();

    auto elapsed = std::chrono::steady_clock::now() - start;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();

    if (result) {
        LOG_INFO(logging::Category::NET,
            "Flushed " + std::to_string(addr.Size()) + " addresses to peers.dat (" +
            std::to_string(ms) + "ms)");
    } else {
        LOG_ERROR(logging::Category::NET, "Failed to save peers.dat");
    }

    return result;
}

bool LoadAddrman(const fs::path& datadir, AddrMan& addr, std::string& error) {
    // AddrMan has its own Load() method that handles deserialization internally.

    auto start = std::chrono::steady_clock::now();

    // Use AddrMan's internal Load() method
    bool result = addr.Load();

    auto elapsed = std::chrono::steady_clock::now() - start;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();

    if (result) {
        LOG_INFO(logging::Category::NET,
            "Loaded " + std::to_string(addr.Size()) + " addresses from peers.dat (" +
            std::to_string(ms) + "ms)");
        return true;
    }

    // Load failed - could be missing file (first run) or corruption
    fs::path pathAddr = datadir / "peers.dat";

    if (!fs::exists(pathAddr)) {
        // No existing database - this is normal for first run
        LOG_INFO(logging::Category::NET,
            "No peers.dat found (first run or clean datadir)");
        return true;
    }

    // File exists but failed to load - could be version mismatch or corruption
    LOG_WARNING(logging::Category::NET,
        "peers.dat exists but failed to load, backing up and starting fresh");

    std::error_code ec;
    fs::path backupPath = pathAddr.string() + ".bak";
    fs::rename(pathAddr, backupPath, ec);
    if (ec) {
        error = "Failed to backup invalid peers.dat: " + ec.message();
        LOG_ERROR(logging::Category::NET, error);
        return false;
    }

    // Clear the AddrMan to start fresh
    addr.Clear();

    LOG_INFO(logging::Category::NET,
        "Backed up corrupted peers.dat to peers.dat.bak, starting with empty address database");

    return true;
}

// ============================================================================
// Anchor Peers Database Functions
// ============================================================================

void DumpAnchors(const fs::path& anchors_db_path, const std::vector<CAddress>& anchors) {
    LOG_INFO(logging::Category::NET,
        "Flushing " + std::to_string(anchors.size()) +
        " outbound block-relay-only peer addresses to anchors.dat");

    if (!SerializeFileDB("anchors", anchors_db_path, anchors)) {
        LOG_ERROR(logging::Category::NET,
            "Failed to write anchors.dat");
    }
}

std::vector<CAddress> ReadAnchors(const fs::path& anchors_db_path) {
    std::vector<CAddress> anchors;

    try {
        DeserializeFileDB(anchors_db_path, anchors);

        LOG_INFO(logging::Category::NET,
            "Loaded " + std::to_string(anchors.size()) +
            " addresses from anchors.dat");

    } catch (const std::exception& e) {
        // Expected on first run or after clean shutdown
        // (anchors.dat is deleted after reading)
        anchors.clear();
    }

    // Delete the file after reading to prevent reuse
    // after unclean shutdown (security measure)
    std::error_code ec;
    fs::remove(anchors_db_path, ec);
    if (ec && fs::exists(anchors_db_path)) {
        LOG_WARNING(logging::Category::NET,
            "Failed to remove anchors.dat: " + ec.message());
    }

    return anchors;
}

} // namespace net
