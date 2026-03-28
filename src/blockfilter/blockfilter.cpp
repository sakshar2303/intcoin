// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <blockfilter/blockfilter.h>

#include <crypto/interface/hash.h>
#include <util/serialize.h>

#include <algorithm>
#include <cstring>

namespace blockfilter {

// ============================================================================
// SipHash Implementation (used for GCS element hashing)
// ============================================================================

namespace {

/**
 * SipHash-2-4 implementation for GCS.
 *
 * BIP 158 specifies SipHash with k0/k1 derived from the block hash.
 */
class SipHasher {
public:
    SipHasher(uint64_t k0, uint64_t k1) {
        v0 = 0x736f6d6570736575ULL ^ k0;
        v1 = 0x646f72616e646f6dULL ^ k1;
        v2 = 0x6c7967656e657261ULL ^ k0;
        v3 = 0x7465646279746573ULL ^ k1;
    }

    SipHasher& Write(const uint8_t* data, size_t size) {
        uint64_t m;
        size_t i = 0;

        // Process full 8-byte blocks
        while (size - i >= 8) {
            m = ReadLE64(data + i);
            v3 ^= m;
            SipRound();
            SipRound();
            v0 ^= m;
            i += 8;
        }

        // Handle remaining bytes
        m = static_cast<uint64_t>(size) << 56;
        switch (size - i) {
            case 7: m |= static_cast<uint64_t>(data[i + 6]) << 48; [[fallthrough]];
            case 6: m |= static_cast<uint64_t>(data[i + 5]) << 40; [[fallthrough]];
            case 5: m |= static_cast<uint64_t>(data[i + 4]) << 32; [[fallthrough]];
            case 4: m |= static_cast<uint64_t>(data[i + 3]) << 24; [[fallthrough]];
            case 3: m |= static_cast<uint64_t>(data[i + 2]) << 16; [[fallthrough]];
            case 2: m |= static_cast<uint64_t>(data[i + 1]) << 8;  [[fallthrough]];
            case 1: m |= static_cast<uint64_t>(data[i + 0]);       [[fallthrough]];
            case 0: break;
        }

        v3 ^= m;
        SipRound();
        SipRound();
        v0 ^= m;

        return *this;
    }

    uint64_t Finalize() {
        v2 ^= 0xff;
        SipRound();
        SipRound();
        SipRound();
        SipRound();
        return v0 ^ v1 ^ v2 ^ v3;
    }

private:
    static uint64_t ReadLE64(const uint8_t* data) {
        return static_cast<uint64_t>(data[0]) |
               (static_cast<uint64_t>(data[1]) << 8) |
               (static_cast<uint64_t>(data[2]) << 16) |
               (static_cast<uint64_t>(data[3]) << 24) |
               (static_cast<uint64_t>(data[4]) << 32) |
               (static_cast<uint64_t>(data[5]) << 40) |
               (static_cast<uint64_t>(data[6]) << 48) |
               (static_cast<uint64_t>(data[7]) << 56);
    }

    static uint64_t RotL(uint64_t x, int b) {
        return (x << b) | (x >> (64 - b));
    }

    void SipRound() {
        v0 += v1;
        v1 = RotL(v1, 13);
        v1 ^= v0;
        v0 = RotL(v0, 32);
        v2 += v3;
        v3 = RotL(v3, 16);
        v3 ^= v2;
        v0 += v3;
        v3 = RotL(v3, 21);
        v3 ^= v0;
        v2 += v1;
        v1 = RotL(v1, 17);
        v1 ^= v2;
        v2 = RotL(v2, 32);
    }

    uint64_t v0, v1, v2, v3;
};

/**
 * Bitstream writer for Golomb-Rice encoding.
 */
class BitWriter {
public:
    void WriteBits(uint64_t value, int bits) {
        while (bits > 0) {
            int remaining = 8 - m_bitpos;
            if (bits >= remaining) {
                m_current |= static_cast<uint8_t>((value >> (bits - remaining)) & ((1 << remaining) - 1));
                m_data.push_back(m_current);
                m_current = 0;
                m_bitpos = 0;
                bits -= remaining;
            } else {
                m_current |= static_cast<uint8_t>((value & ((1ULL << bits) - 1)) << (remaining - bits));
                m_bitpos += bits;
                bits = 0;
            }
        }
    }

    void WriteUnary(uint64_t value) {
        // Write 'value' zeros followed by a one
        while (value > 0) {
            if (m_bitpos == 8) {
                m_data.push_back(m_current);
                m_current = 0;
                m_bitpos = 0;
            }
            m_bitpos++;
            value--;
        }
        // Write the terminating 1
        if (m_bitpos == 8) {
            m_data.push_back(m_current);
            m_current = 0;
            m_bitpos = 0;
        }
        m_current |= (1 << (7 - m_bitpos));
        m_bitpos++;
    }

    std::vector<uint8_t> Finalize() {
        if (m_bitpos > 0) {
            m_data.push_back(m_current);
        }
        return std::move(m_data);
    }

private:
    std::vector<uint8_t> m_data;
    uint8_t m_current{0};
    int m_bitpos{0};
};

/**
 * Bitstream reader for Golomb-Rice decoding.
 */
class BitReader {
public:
    explicit BitReader(const std::vector<uint8_t>& data)
        : m_data(data) {}

    uint64_t ReadBits(int bits) {
        uint64_t value = 0;
        while (bits > 0) {
            if (m_bytepos >= m_data.size()) {
                return value;  // End of stream
            }
            int remaining = 8 - m_bitpos;
            if (bits >= remaining) {
                value = (value << remaining) | (m_data[m_bytepos] & ((1 << remaining) - 1));
                m_bytepos++;
                m_bitpos = 0;
                bits -= remaining;
            } else {
                value = (value << bits) | ((m_data[m_bytepos] >> (remaining - bits)) & ((1 << bits) - 1));
                m_bitpos += bits;
                bits = 0;
            }
        }
        return value;
    }

    uint64_t ReadUnary() {
        uint64_t value = 0;
        while (m_bytepos < m_data.size()) {
            int remaining = 8 - m_bitpos;
            for (int i = 0; i < remaining; ++i) {
                if (m_data[m_bytepos] & (1 << (7 - m_bitpos - i))) {
                    m_bitpos += i + 1;
                    if (m_bitpos >= 8) {
                        m_bitpos = 0;
                        m_bytepos++;
                    }
                    return value + i;
                }
            }
            value += remaining;
            m_bitpos = 0;
            m_bytepos++;
        }
        return value;
    }

    bool AtEnd() const {
        return m_bytepos >= m_data.size();
    }

private:
    const std::vector<uint8_t>& m_data;
    size_t m_bytepos{0};
    int m_bitpos{0};
};

} // anonymous namespace

// ============================================================================
// GCSFilter Implementation
// ============================================================================

GCSFilter::GCSFilter(const Params& params,
                     const uint8_t* key,
                     const std::set<std::vector<uint8_t>>& elements)
    : m_params(params)
    , m_n(elements.size())
{
    if (m_n == 0) {
        m_f = 0;
        return;
    }

    m_f = m_n * m_params.m;

    // Build and sort hash list
    auto hashes = BuildHashList(key, elements);

    // Encode using Golomb-Rice
    Encode(hashes);
}

GCSFilter::GCSFilter(const Params& params,
                     const std::vector<uint8_t>& encoded,
                     uint64_t n)
    : m_params(params)
    , m_n(n)
    , m_f(n * params.m)
    , m_encoded(encoded)
{
}

uint64_t GCSFilter::HashElement(const uint8_t* key, const std::vector<uint8_t>& element) const {
    // Extract k0 and k1 from key
    uint64_t k0 = 0, k1 = 0;
    for (int i = 0; i < 8; ++i) {
        k0 |= static_cast<uint64_t>(key[i]) << (i * 8);
        k1 |= static_cast<uint64_t>(key[8 + i]) << (i * 8);
    }

    SipHasher hasher(k0, k1);
    hasher.Write(element.data(), element.size());
    uint64_t hash = hasher.Finalize();

    // Map to range [0, F)
    // FastRange: hash * F >> 64 approximates hash % F without division
    // For exact behavior: (hash * F) / 2^64 truncated
    __uint128_t product = static_cast<__uint128_t>(hash) * static_cast<__uint128_t>(m_f);
    return static_cast<uint64_t>(product >> 64);
}

std::vector<uint64_t> GCSFilter::BuildHashList(const uint8_t* key,
                                                const std::set<std::vector<uint8_t>>& elements) const {
    std::vector<uint64_t> hashes;
    hashes.reserve(elements.size());

    for (const auto& element : elements) {
        hashes.push_back(HashElement(key, element));
    }

    std::sort(hashes.begin(), hashes.end());
    return hashes;
}

void GCSFilter::Encode(const std::vector<uint64_t>& sortedHashes) {
    if (sortedHashes.empty()) {
        return;
    }

    BitWriter writer;

    // Golomb-Rice encode the sorted differences
    uint64_t prev = 0;
    for (uint64_t hash : sortedHashes) {
        uint64_t delta = hash - prev;
        prev = hash;

        // Split delta into quotient and remainder
        uint64_t q = delta >> m_params.p;
        uint64_t r = delta & ((1ULL << m_params.p) - 1);

        // Write quotient in unary
        writer.WriteUnary(q);

        // Write remainder in binary
        writer.WriteBits(r, m_params.p);
    }

    m_encoded = writer.Finalize();
}

std::vector<uint64_t> GCSFilter::Decode() const {
    std::vector<uint64_t> hashes;

    if (m_n == 0 || m_encoded.empty()) {
        return hashes;
    }

    hashes.reserve(m_n);
    BitReader reader(m_encoded);

    uint64_t value = 0;
    for (uint64_t i = 0; i < m_n && !reader.AtEnd(); ++i) {
        uint64_t q = reader.ReadUnary();
        uint64_t r = reader.ReadBits(m_params.p);
        uint64_t delta = (q << m_params.p) | r;
        value += delta;
        hashes.push_back(value);
    }

    return hashes;
}

bool GCSFilter::Match(const uint8_t* key, const std::vector<uint8_t>& element) const {
    if (m_n == 0) {
        return false;
    }

    uint64_t target = HashElement(key, element);

    // Decode and search
    auto hashes = Decode();
    return std::binary_search(hashes.begin(), hashes.end(), target);
}

bool GCSFilter::MatchAny(const uint8_t* key,
                         const std::set<std::vector<uint8_t>>& elements) const {
    if (m_n == 0 || elements.empty()) {
        return false;
    }

    // Build sorted list of query hashes
    std::vector<uint64_t> queryHashes;
    queryHashes.reserve(elements.size());
    for (const auto& element : elements) {
        queryHashes.push_back(HashElement(key, element));
    }
    std::sort(queryHashes.begin(), queryHashes.end());

    // Decode filter hashes
    auto filterHashes = Decode();

    // Merge-search for any match
    size_t fi = 0, qi = 0;
    while (fi < filterHashes.size() && qi < queryHashes.size()) {
        if (filterHashes[fi] == queryHashes[qi]) {
            return true;
        } else if (filterHashes[fi] < queryHashes[qi]) {
            ++fi;
        } else {
            ++qi;
        }
    }

    return false;
}

// ============================================================================
// BlockFilter Implementation
// ============================================================================

BlockFilter::BlockFilter(FilterType type,
                         const CBlock& block,
                         const std::vector<CScript>& undoData)
    : m_type(type)
    , m_blockHash(block.GetHash())
{
    DeriveKey();

    // Build elements based on filter type
    std::set<std::vector<uint8_t>> elements;
    if (type == FilterType::BASIC) {
        elements = BuildBasicFilterElements(block, undoData);
    }

    m_filter = GCSFilter(GetFilterParams(type), m_key, elements);
}

BlockFilter::BlockFilter(FilterType type,
                         const uint256& blockHash,
                         const std::vector<uint8_t>& encoded,
                         uint64_t n)
    : m_type(type)
    , m_blockHash(blockHash)
{
    DeriveKey();
    m_filter = GCSFilter(GetFilterParams(type), encoded, n);
}

void BlockFilter::DeriveKey() {
    // BIP 158: Key is first 16 bytes of block hash
    std::memcpy(m_key, m_blockHash.begin(), 16);
}

std::set<std::vector<uint8_t>> BlockFilter::BuildBasicFilterElements(
    const CBlock& block,
    const std::vector<CScript>& undoData) const
{
    std::set<std::vector<uint8_t>> elements;

    // Add output scriptPubKeys
    for (const auto& tx : block.vtx) {
        for (const auto& output : tx->vout) {
            CScript script(output.scriptPubKey.begin(), output.scriptPubKey.end());
            auto elem = GetFilterElement(script);
            if (!elem.empty()) {
                elements.insert(std::move(elem));
            }
        }
    }

    // Add spent scriptPubKeys (from undo data)
    for (const auto& script : undoData) {
        auto elem = GetFilterElement(script);
        if (!elem.empty()) {
            elements.insert(std::move(elem));
        }
    }

    return elements;
}

uint256 BlockFilter::ComputeFilterHash() const {
    auto hasher = crypto::CreateSHA3_256();

    // Hash: N (varint) || encoded_data
    std::vector<uint8_t> data;

    // Write N as compact size
    uint64_t n = m_filter.GetN();
    if (n < 253) {
        data.push_back(static_cast<uint8_t>(n));
    } else if (n <= 0xFFFF) {
        data.push_back(253);
        data.push_back(static_cast<uint8_t>(n & 0xFF));
        data.push_back(static_cast<uint8_t>((n >> 8) & 0xFF));
    } else if (n <= 0xFFFFFFFF) {
        data.push_back(254);
        for (int i = 0; i < 4; ++i) {
            data.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
        }
    } else {
        data.push_back(255);
        for (int i = 0; i < 8; ++i) {
            data.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
        }
    }

    // Append encoded filter
    const auto& encoded = m_filter.GetEncoded();
    data.insert(data.end(), encoded.begin(), encoded.end());

    auto hashResult = hasher->Hash(crypto::ByteSpan{data.data(), data.size()});

    uint256 result;
    std::copy(hashResult.begin(), hashResult.end(), result.begin());
    return result;
}

uint256 BlockFilter::ComputeHeader(const uint256& prevHeader) const {
    auto hasher = crypto::CreateSHA3_256();

    // FilterHeader = SHA3-256(FilterHash || PrevFilterHeader)
    // Note: INTcoin uses SHA3-256 instead of BIP 158's SHA256 for consistency
    // with the rest of the codebase. Both output 32 bytes.
    uint256 filterHash = ComputeFilterHash();

    std::vector<uint8_t> data(64);
    std::copy(filterHash.begin(), filterHash.end(), data.begin());
    std::copy(prevHeader.begin(), prevHeader.end(), data.begin() + 32);

    auto hashResult = hasher->Hash(crypto::ByteSpan{data.data(), data.size()});

    uint256 result;
    std::copy(hashResult.begin(), hashResult.end(), result.begin());
    return result;
}

bool BlockFilter::Match(const std::vector<uint8_t>& element) const {
    return m_filter.Match(m_key, element);
}

bool BlockFilter::MatchAny(const std::set<std::vector<uint8_t>>& elements) const {
    return m_filter.MatchAny(m_key, elements);
}

std::vector<uint8_t> BlockFilter::Serialize() const {
    std::vector<uint8_t> data;

    // Write N as compact size
    uint64_t n = m_filter.GetN();
    if (n < 253) {
        data.push_back(static_cast<uint8_t>(n));
    } else if (n <= 0xFFFF) {
        data.push_back(253);
        data.push_back(static_cast<uint8_t>(n & 0xFF));
        data.push_back(static_cast<uint8_t>((n >> 8) & 0xFF));
    } else if (n <= 0xFFFFFFFF) {
        data.push_back(254);
        for (int i = 0; i < 4; ++i) {
            data.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
        }
    } else {
        data.push_back(255);
        for (int i = 0; i < 8; ++i) {
            data.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
        }
    }

    // Append encoded filter
    const auto& encoded = m_filter.GetEncoded();
    data.insert(data.end(), encoded.begin(), encoded.end());

    return data;
}

BlockFilter BlockFilter::Deserialize(FilterType type,
                                     const uint256& blockHash,
                                     const std::vector<uint8_t>& data) {
    if (data.empty()) {
        return BlockFilter(type, blockHash, {}, 0);
    }

    // Read N from compact size
    uint64_t n = 0;
    size_t pos = 0;

    if (data[0] < 253) {
        n = data[0];
        pos = 1;
    } else if (data[0] == 253 && data.size() >= 3) {
        n = data[1] | (static_cast<uint64_t>(data[2]) << 8);
        pos = 3;
    } else if (data[0] == 254 && data.size() >= 5) {
        n = data[1] | (static_cast<uint64_t>(data[2]) << 8) |
            (static_cast<uint64_t>(data[3]) << 16) | (static_cast<uint64_t>(data[4]) << 24);
        pos = 5;
    } else if (data[0] == 255 && data.size() >= 9) {
        for (int i = 0; i < 8; ++i) {
            n |= static_cast<uint64_t>(data[1 + i]) << (i * 8);
        }
        pos = 9;
    } else {
        return BlockFilter(type, blockHash, {}, 0);
    }

    // Extract encoded filter data
    std::vector<uint8_t> encoded(data.begin() + pos, data.end());

    return BlockFilter(type, blockHash, encoded, n);
}

// ============================================================================
// BlockFilterIndex Implementation
// ============================================================================

BlockFilterIndex::BlockFilterIndex(FilterType type)
    : m_type(type)
{
}

bool BlockFilterIndex::AddFilter(int32_t height, const BlockFilter& filter) {
    // Validate height
    if (height < 0) {
        return false;
    }

    // Ensure we're adding in order
    if (static_cast<size_t>(height) != m_headers.size()) {
        return false;
    }

    FilterHeaderEntry entry;
    entry.filterHash = filter.ComputeFilterHash();

    // Compute header (chain from previous)
    uint256 prevHeader;
    if (!m_headers.empty()) {
        prevHeader = m_headers.back().header;
    }
    entry.header = filter.ComputeHeader(prevHeader);

    m_headers.push_back(entry);
    return true;
}

uint256 BlockFilterIndex::GetFilterHeader(int32_t height) const {
    if (height < 0 || static_cast<size_t>(height) >= m_headers.size()) {
        return uint256();
    }
    return m_headers[height].header;
}

uint256 BlockFilterIndex::GetFilterHash(int32_t height) const {
    if (height < 0 || static_cast<size_t>(height) >= m_headers.size()) {
        return uint256();
    }
    return m_headers[height].filterHash;
}

void BlockFilterIndex::Rewind(int32_t height) {
    if (height < 0) {
        m_headers.clear();
    } else if (static_cast<size_t>(height) < m_headers.size()) {
        m_headers.resize(height + 1);
    }
}

int32_t BlockFilterIndex::Height() const {
    return m_headers.empty() ? -1 : static_cast<int32_t>(m_headers.size()) - 1;
}

// ============================================================================
// Utility Functions
// ============================================================================

const char* GetFilterTypeName(FilterType type) {
    // lgtm[cpp/trivial-switch] - Switch designed for future filter type expansion (BIP 158)
    switch (type) {
        case FilterType::BASIC: return "basic";
        default: return "unknown";
    }
}

std::optional<FilterType> ParseFilterType(const std::string& name) {
    if (name == "basic" || name == "0") {
        return FilterType::BASIC;
    }
    return std::nullopt;
}

GCSFilter::Params GetFilterParams(FilterType type) {
    // lgtm[cpp/trivial-switch] - Switch designed for future filter type expansion (BIP 158)
    switch (type) {
        case FilterType::BASIC:
            return GCSFilter::Params::Basic();
        default:
            return GCSFilter::Params::Basic();
    }
}

std::vector<uint8_t> GetFilterElement(const CScript& script) {
    // Skip OP_RETURN scripts (unspendable)
    if (!script.empty() && script[0] == 0x6a) {  // OP_RETURN
        return {};
    }

    // Return script data as filter element
    return std::vector<uint8_t>(script.begin(), script.end());
}

} // namespace blockfilter
