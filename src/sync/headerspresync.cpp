// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/headerspresync.h>

#include <cstring>

namespace blocksync {

// ============================================================================
// PresyncResult String Conversion
// ============================================================================

const char* PresyncResultToString(PresyncResult result) {
    switch (result) {
        case PresyncResult::CONTINUE_PRESYNC:
            return "CONTINUE_PRESYNC";
        case PresyncResult::PRESYNC_COMPLETE:
            return "PRESYNC_COMPLETE";
        case PresyncResult::INVALID_HEADER:
            return "INVALID_HEADER";
        case PresyncResult::INSUFFICIENT_WORK:
            return "INSUFFICIENT_WORK";
        case PresyncResult::MEMORY_LIMIT:
            return "MEMORY_LIMIT";
        default:
            return "UNKNOWN";
    }
}

// ============================================================================
// PresyncHeader Implementation
// ============================================================================

PresyncHeader::PresyncHeader(const CBlockHeader& header)
    : hash(header.GetHash()),
      prevHash(header.hashPrevBlock),
      nBits(header.nBits) {}

// ============================================================================
// HeadersPresync Implementation
// ============================================================================

HeadersPresync::HeadersPresync() = default;
HeadersPresync::~HeadersPresync() = default;

void HeadersPresync::Initialize(const uint256& minWork, const uint256& genesisHash) {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_minWork = minWork;
    m_genesisHash = genesisHash;
    m_tipHash = genesisHash;
    m_currentWork = uint256();
    m_height = 0;
    m_headers.clear();
    m_complete = false;
    m_initialized = true;
}

PresyncResult HeadersPresync::ProcessHeader(const CBlockHeader& header) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return PresyncResult::INVALID_HEADER;
    }

    // Already complete - shouldn't be processing more headers
    if (m_complete) {
        return PresyncResult::PRESYNC_COMPLETE;
    }

    // Check memory limit
    if (m_headers.size() >= MAX_PRESYNC_HEADERS) {
        return PresyncResult::MEMORY_LIMIT;
    }

    // Validate basic header properties
    if (!ValidateHeader(header)) {
        return PresyncResult::INVALID_HEADER;
    }

    uint256 hash = header.GetHash();

    // Check if we already have this header
    if (m_headers.count(hash) > 0) {
        // Already have it - not an error, just skip
        return PresyncResult::CONTINUE_PRESYNC;
    }

    // Check that it connects to our chain
    // Must connect to tip or genesis (for first header)
    bool connectsToTip = (header.hashPrevBlock == m_tipHash);
    bool connectsToGenesis = (m_height == 0 && header.hashPrevBlock == m_genesisHash);

    if (!connectsToTip && !connectsToGenesis) {
        // Check if it connects to a known header (allows out-of-order headers)
        if (m_headers.count(header.hashPrevBlock) == 0) {
            return PresyncResult::INVALID_HEADER;
        }
    }

    // Calculate work for this header
    uint256 headerWork = CalculateWork(header.nBits);

    // Add to presync chain
    PresyncHeader presyncHeader(header);
    m_headers[hash] = presyncHeader;

    // Update chain state if this extends the tip
    if (connectsToTip || connectsToGenesis) {
        m_tipHash = hash;
        m_height++;

        // Add work
        uint256 newWork;
        AddWork(newWork, m_currentWork, headerWork);
        m_currentWork = newWork;
    }

    // Check if we've accumulated enough work
    if (m_currentWork >= m_minWork) {
        m_complete = true;
        return PresyncResult::PRESYNC_COMPLETE;
    }

    return PresyncResult::CONTINUE_PRESYNC;
}

PresyncResult HeadersPresync::ProcessHeaders(const std::vector<CBlockHeader>& headers,
                                              size_t& accepted) {
    accepted = 0;
    PresyncResult lastResult = PresyncResult::CONTINUE_PRESYNC;

    for (const auto& header : headers) {
        lastResult = ProcessHeader(header);

        if (lastResult == PresyncResult::CONTINUE_PRESYNC) {
            accepted++;
        } else if (lastResult == PresyncResult::PRESYNC_COMPLETE) {
            accepted++;
            break;
        } else {
            // Error - stop processing
            break;
        }
    }

    return lastResult;
}

const uint256& HeadersPresync::GetRequiredWork() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_minWork;
}

const uint256& HeadersPresync::GetCurrentWork() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_currentWork;
}

bool HeadersPresync::IsPresyncComplete() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_complete;
}

double HeadersPresync::GetPresyncProgress() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized || m_minWork.IsNull()) {
        return 0.0;
    }

    if (m_complete) {
        return 1.0;
    }

    // Approximate progress by comparing byte values
    // Find the first differing byte from MSB
    const uint8_t* current = m_currentWork.begin();
    const uint8_t* required = m_minWork.begin();

    // Work values are stored little-endian, so compare from end
    double currentVal = 0.0;
    double requiredVal = 0.0;

    // Use most significant 8 bytes for approximation
    for (int i = 31; i >= 24; i--) {
        currentVal = currentVal * 256.0 + static_cast<double>(current[i]);
        requiredVal = requiredVal * 256.0 + static_cast<double>(required[i]);
    }

    if (requiredVal <= 0.0) {
        return 0.0;
    }

    double progress = currentVal / requiredVal;
    return std::min(1.0, std::max(0.0, progress));
}

size_t HeadersPresync::GetHeaderCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_headers.size();
}

uint256 HeadersPresync::GetTipHash() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_tipHash;
}

int HeadersPresync::GetHeight() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_height;
}

void HeadersPresync::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_headers.clear();
    m_tipHash = m_genesisHash;
    m_currentWork = uint256();
    m_height = 0;
    m_complete = false;
    // Keep m_initialized, m_minWork, and m_genesisHash
}

bool HeadersPresync::IsInitialized() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_initialized;
}

HeadersPresync::Stats HeadersPresync::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    Stats stats;
    stats.initialized = m_initialized;
    stats.complete = m_complete;
    stats.headerCount = m_headers.size();
    stats.height = m_height;
    stats.tipHash = m_tipHash;
    stats.currentWork = m_currentWork;
    stats.requiredWork = m_minWork;

    // Calculate progress without lock (already locked)
    if (m_initialized && !m_minWork.IsNull()) {
        if (m_complete) {
            stats.progress = 1.0;
        } else {
            const uint8_t* current = m_currentWork.begin();
            const uint8_t* required = m_minWork.begin();

            double currentVal = 0.0;
            double requiredVal = 0.0;

            for (int i = 31; i >= 24; i--) {
                currentVal = currentVal * 256.0 + static_cast<double>(current[i]);
                requiredVal = requiredVal * 256.0 + static_cast<double>(required[i]);
            }

            if (requiredVal > 0.0) {
                stats.progress = std::min(1.0, std::max(0.0, currentVal / requiredVal));
            }
        }
    }

    return stats;
}

uint256 HeadersPresync::CalculateWork(uint32_t nBits) const {
    // Decode compact target (nBits) to full target
    // Format: 0x[exp][mantissa]
    int nSize = nBits >> 24;
    uint32_t nWord = nBits & 0x007fffff;

    // Negative flag check
    if (nWord != 0 && (nBits & 0x00800000) != 0) {
        return uint256();  // Invalid negative target
    }

    uint256 target;
    if (nSize <= 3) {
        nWord >>= 8 * (3 - nSize);
        target = uint256(nWord);
    } else {
        target = uint256(nWord);
        // Shift left by (nSize - 3) bytes
        for (int i = 0; i < nSize - 3; i++) {
            uint64_t carry = 0;
            for (int j = 0; j < 32; j++) {
                uint64_t val = static_cast<uint64_t>(target.begin()[j]) * 256 + carry;
                target.begin()[j] = static_cast<uint8_t>(val & 0xff);
                carry = val >> 8;
            }
        }
    }

    if (target.IsNull()) {
        return uint256();
    }

    // Work = 2^256 / (target + 1)
    // Approximation: use ~target (bitwise inverse) as work estimate
    // This is sufficient for presync comparison purposes
    uint256 work;
    std::array<uint8_t, 32> inverted;
    for (size_t i = 0; i < 32; i++) {
        inverted[i] = ~target.begin()[i];
    }
    std::memcpy(work.begin(), inverted.data(), 32);

    return work;
}

void HeadersPresync::AddWork(uint256& result, const uint256& a, const uint256& b) const {
    uint16_t carry = 0;
    for (size_t i = 0; i < 32; i++) {
        uint16_t sum = static_cast<uint16_t>(a.begin()[i]) +
                       static_cast<uint16_t>(b.begin()[i]) + carry;
        result.begin()[i] = static_cast<uint8_t>(sum & 0xff);
        carry = sum >> 8;
    }
}

bool HeadersPresync::ValidateHeader(const CBlockHeader& header) const {
    // Basic validation - full PoW validation happens during full sync

    // Version must be positive
    if (header.nVersion <= 0) {
        return false;
    }

    // nBits must be non-zero
    if (header.nBits == 0) {
        return false;
    }

    // Timestamp must be non-zero
    if (header.nTime == 0) {
        return false;
    }

    return true;
}

} // namespace blocksync
