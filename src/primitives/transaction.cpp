// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <primitives/transaction.h>
#include <crypto/impl/sha3/sha3.h>

#include <sstream>
#include <iomanip>

using crypto::SHA3_256;

// COutPoint implementation

std::string COutPoint::ToString() const {
    std::ostringstream ss;
    ss << "COutPoint(" << hash.GetHex().substr(0, 10) << ", " << n << ")";
    return ss.str();
}

// CTxIn implementation

std::string CTxIn::ToString() const {
    std::ostringstream ss;
    ss << "CTxIn(" << prevout.ToString();
    if (!scriptSig.empty()) {
        ss << ", scriptSig=" << scriptSig.size() << " bytes";
    }
    if (nSequence != SEQUENCE_FINAL) {
        ss << ", nSequence=" << nSequence;
    }
    ss << ")";
    return ss.str();
}

// CTxOut implementation

std::string CTxOut::ToString() const {
    std::ostringstream ss;
    ss << "CTxOut(nValue=" << nValue << ", scriptPubKey=" << scriptPubKey.size() << " bytes)";
    return ss.str();
}

// CTransaction implementation

CTransaction::CTransaction()
    : vin{}, vout{}, nVersion{CURRENT_VERSION}, nLockTime{0} {}

CTransaction::CTransaction(std::vector<CTxIn> vinIn, std::vector<CTxOut> voutIn,
                           int32_t nVersionIn, uint32_t nLockTimeIn)
    : vin{std::move(vinIn)}, vout{std::move(voutIn)},
      nVersion{nVersionIn}, nLockTime{nLockTimeIn} {}

CTransaction::CTransaction(const CTransaction& other)
    : vin(other.vin), vout(other.vout), nVersion(other.nVersion),
      nLockTime(other.nLockTime)
{
    // Copy the cached hash. The once_flag is default-initialized (not called).
    // We'll set it up so GetHash() returns the copied hash immediately.
    // Force computation of source hash if not yet computed, then copy it.
    hash = other.GetHash();
    // Now call_once on our flag to mark as computed
    std::call_once(m_hash_flag, [](){});
}

// Note: The const_cast here is safe because:
// 1. Move constructors are only called with non-const rvalue references
// 2. The source object (other) is non-const, it just has const members
// 3. After the move, 'other' is in a valid but unspecified state
// The const members are a design choice to make CTransaction immutable after
// construction, but the move constructor is part of construction itself.
CTransaction::CTransaction(CTransaction&& other) noexcept
    : vin(std::move(const_cast<std::vector<CTxIn>&>(other.vin))),
      vout(std::move(const_cast<std::vector<CTxOut>&>(other.vout))),
      nVersion(other.nVersion), nLockTime(other.nLockTime)
{
    // Move the hash. Force computation first if needed.
    hash = other.GetHash();
    std::call_once(m_hash_flag, [](){});
}

uint256 CTransaction::ComputeHash() const {
    // Serialize the transaction
    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer);

    // Hash with SHA3-256
    SHA3_256 hasher;
    hasher.Update(data);
    auto result = hasher.Finalize();

    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

const uint256& CTransaction::GetHash() const {
    // Thread-safe lazy hash computation using std::call_once.
    // This guarantees the hash is computed exactly once, even under
    // concurrent access, with no data races on the hash member.
    std::call_once(m_hash_flag, [this]() {
        hash = ComputeHash();
    });
    return hash;
}

std::string CTransaction::ToString() const {
    std::ostringstream ss;
    ss << "CTransaction(hash=" << GetHash().GetHex().substr(0, 10)
       << ", ver=" << nVersion
       << ", vin.size=" << vin.size()
       << ", vout.size=" << vout.size()
       << ", nLockTime=" << nLockTime << ")";
    return ss.str();
}

// CMutableTransaction implementation

CMutableTransaction::CMutableTransaction()
    : nVersion{CTransaction::CURRENT_VERSION}, nLockTime{0} {}

CMutableTransaction::CMutableTransaction(const CTransaction& tx)
    : vin{tx.vin}, vout{tx.vout}, nVersion{tx.nVersion}, nLockTime{tx.nLockTime} {}

uint256 CMutableTransaction::GetHash() const {
    // Serialize the transaction
    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer);

    // Hash with SHA3-256
    SHA3_256 hasher;
    hasher.Update(data);
    auto result = hasher.Finalize();

    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}
