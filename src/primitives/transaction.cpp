// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
    // Thread-safe lazy hash computation using acquire-release semantics.
    // Multiple threads may compute the hash concurrently, but the result
    // is deterministic so this is safe. The atomic ensures visibility.
    if (!fHashCached.load(std::memory_order_acquire)) {
        hash = ComputeHash();
        fHashCached.store(true, std::memory_order_release);
    }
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
