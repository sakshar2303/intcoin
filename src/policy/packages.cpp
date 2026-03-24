// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <policy/packages.h>

#include <crypto/crypto.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <iterator>
#include <numeric>
#include <random>

namespace policy {

// ============================================================================
// Salt Generation for Hashers
// ============================================================================

namespace {

/**
 * Generate a random salt for hash table operations.
 *
 * This salt is generated once per process and used to prevent
 * hash collision attacks on unordered containers.
 */
uint64_t GetSalt() {
    static const uint64_t salt = [] {
        // Use random bytes from crypto RNG
        std::array<uint8_t, 8> bytes;
        crypto::GetRandomBytes(crypto::MutableByteSpan{bytes.data(), bytes.size()});
        uint64_t result;
        std::memcpy(&result, bytes.data(), sizeof(result));
        return result;
    }();
    return salt;
}

/**
 * SipHash-2-4 for hash table key hashing.
 *
 * Provides good distribution and DoS resistance when combined with
 * a per-process random salt.
 */
uint64_t SipHash24(uint64_t k0, uint64_t k1, const uint8_t* data, size_t len) {
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;

    auto sipround = [&]() {
        v0 += v1; v1 = (v1 << 13) | (v1 >> 51); v1 ^= v0;
        v0 = (v0 << 32) | (v0 >> 32);
        v2 += v3; v3 = (v3 << 16) | (v3 >> 48); v3 ^= v2;
        v0 += v3; v3 = (v3 << 21) | (v3 >> 43); v3 ^= v0;
        v2 += v1; v1 = (v1 << 17) | (v1 >> 47); v1 ^= v2;
        v2 = (v2 << 32) | (v2 >> 32);
    };

    // Process 8-byte blocks
    size_t blocks = len / 8;
    for (size_t i = 0; i < blocks; ++i) {
        uint64_t m;
        std::memcpy(&m, data + i * 8, 8);
        v3 ^= m;
        sipround();
        sipround();
        v0 ^= m;
    }

    // Process remaining bytes with length encoding
    uint64_t b = static_cast<uint64_t>(len) << 56;
    const uint8_t* tail = data + blocks * 8;
    size_t remaining = len & 7;

    switch (remaining) {
        case 7: b |= static_cast<uint64_t>(tail[6]) << 48; [[fallthrough]];
        case 6: b |= static_cast<uint64_t>(tail[5]) << 40; [[fallthrough]];
        case 5: b |= static_cast<uint64_t>(tail[4]) << 32; [[fallthrough]];
        case 4: b |= static_cast<uint64_t>(tail[3]) << 24; [[fallthrough]];
        case 3: b |= static_cast<uint64_t>(tail[2]) << 16; [[fallthrough]];
        case 2: b |= static_cast<uint64_t>(tail[1]) << 8;  [[fallthrough]];
        case 1: b |= static_cast<uint64_t>(tail[0]);       [[fallthrough]];
        case 0: break;
    }

    v3 ^= b;
    sipround();
    sipround();
    v0 ^= b;

    // Finalization
    v2 ^= 0xff;
    sipround();
    sipround();
    sipround();
    sipround();

    return v0 ^ v1 ^ v2 ^ v3;
}

} // anonymous namespace

// ============================================================================
// Salted Hashers Implementation
// ============================================================================

size_t SaltedTxidHasher::operator()(const uint256& txid) const noexcept {
    uint64_t salt = GetSalt();
    return SipHash24(salt, salt, txid.begin(), 32);
}

size_t SaltedOutpointHasher::operator()(const COutPoint& outpoint) const noexcept {
    uint64_t salt = GetSalt();
    // Hash the txid first
    uint64_t h = SipHash24(salt, salt, outpoint.hash.begin(), 32);
    // Mix in the output index
    h ^= static_cast<uint64_t>(outpoint.n) * 0x9e3779b97f4a7c15ULL;
    return h;
}

// ============================================================================
// Transaction Weight
// ============================================================================

int64_t GetTransactionWeight(const CTransaction& tx) {
    // INTcoin has no witness discount - weight = serialized size * 4
    // This matches the WITNESS_SCALE_FACTOR used in mining
    return static_cast<int64_t>(GetSerializeSize(tx)) * 4;
}

// ============================================================================
// Topological Sort Check
// ============================================================================

bool IsTopoSortedPackage(const Package& txns,
                         std::unordered_set<uint256, SaltedTxidHasher>& later_txids) {
    // Precondition: later_txids should contain exactly the txids of txns
    assert(txns.size() == later_txids.size());

    // later_txids always contains the txids of this transaction and those
    // that come later in the package. If any input spends a tx in that set,
    // we've found a parent placed later than its child (invalid order).
    for (const auto& tx : txns) {
        for (const auto& input : tx->vin) {
            if (later_txids.count(input.prevout.hash) > 0) {
                // The parent is a subsequent transaction in the package
                return false;
            }
        }
        // Remove this tx from the set (it's no longer "later")
        [[maybe_unused]] size_t erased = later_txids.erase(tx->GetHash());
        assert(erased == 1);  // Should have been in the set
    }

    // All txids should have been removed
    assert(later_txids.empty());
    return true;
}

bool IsTopoSortedPackage(const Package& txns) {
    std::unordered_set<uint256, SaltedTxidHasher> later_txids;
    std::transform(txns.cbegin(), txns.cend(),
                   std::inserter(later_txids, later_txids.end()),
                   [](const auto& tx) { return tx->GetHash(); });

    return IsTopoSortedPackage(txns, later_txids);
}

// ============================================================================
// Consistency Check
// ============================================================================

bool IsConsistentPackage(const Package& txns) {
    // Track all inputs we've seen across all transactions
    std::unordered_set<COutPoint, SaltedOutpointHasher> inputs_seen;

    for (const auto& tx : txns) {
        // Transactions with no inputs cannot be validated for conflicts
        // (and non-coinbase transactions must have inputs anyway)
        if (tx->vin.empty()) {
            return false;
        }

        // Check each input against previously seen inputs
        for (const auto& input : tx->vin) {
            if (inputs_seen.count(input.prevout) > 0) {
                // This input is already spent by another tx in the package
                return false;
            }
        }

        // Batch-add all inputs for this tx
        // Note: We add after checking to avoid false positives from
        // duplicate inputs within a single tx (that's a consensus error
        // checked elsewhere, not a package-level conflict)
        std::transform(tx->vin.cbegin(), tx->vin.cend(),
                       std::inserter(inputs_seen, inputs_seen.end()),
                       [](const auto& input) { return input.prevout; });
    }

    return true;
}

// ============================================================================
// Well-Formed Package Check
// ============================================================================

bool IsWellFormedPackage(const Package& txns, PackageValidationState& state) {
    const size_t package_count = txns.size();

    // Check 1: Package size limit
    if (package_count > MAX_PACKAGE_COUNT) {
        return state.Invalid(PackageValidationResult::PCKG_POLICY,
                             "package-too-many-transactions");
    }

    // Check 2: Package weight limit
    // Skip for single-tx packages (better to report as individual tx policy)
    const int64_t total_weight = std::accumulate(
        txns.cbegin(), txns.cend(), int64_t{0},
        [](int64_t sum, const auto& tx) {
            return sum + GetTransactionWeight(*tx);
        });

    if (package_count > 1 && total_weight > MAX_PACKAGE_WEIGHT) {
        return state.Invalid(PackageValidationResult::PCKG_POLICY,
                             "package-too-large");
    }

    // Build txid set for duplicate and sorting checks
    std::unordered_set<uint256, SaltedTxidHasher> later_txids;
    std::transform(txns.cbegin(), txns.cend(),
                   std::inserter(later_txids, later_txids.end()),
                   [](const auto& tx) { return tx->GetHash(); });

    // Check 3: No duplicate transactions
    if (later_txids.size() != txns.size()) {
        return state.Invalid(PackageValidationResult::PCKG_POLICY,
                             "package-contains-duplicates");
    }

    // Check 4: Topologically sorted
    // An unsorted package would fail on missing-inputs anyway, but it's
    // better to reject early with a clear error message
    if (!IsTopoSortedPackage(txns, later_txids)) {
        return state.Invalid(PackageValidationResult::PCKG_POLICY,
                             "package-not-sorted");
    }

    // Check 5: No conflicting transactions
    if (!IsConsistentPackage(txns)) {
        return state.Invalid(PackageValidationResult::PCKG_POLICY,
                             "conflict-in-package");
    }

    return true;
}

// ============================================================================
// Child-with-Parents Check
// ============================================================================

bool IsChildWithParents(const Package& package) {
    // Precondition: all transactions are non-null
    assert(std::all_of(package.cbegin(), package.cend(),
                       [](const auto& tx) { return tx != nullptr; }));

    // Need at least 2 transactions (1 child + at least 1 parent)
    if (package.size() < 2) {
        return false;
    }

    // Package is expected to be sorted, so the last transaction is the child
    const auto& child = package.back();

    // Collect all txids that the child spends from
    std::unordered_set<uint256, SaltedTxidHasher> input_txids;
    std::transform(child->vin.cbegin(), child->vin.cend(),
                   std::inserter(input_txids, input_txids.end()),
                   [](const auto& input) { return input.prevout.hash; });

    // Every transaction except the child must be a parent of the child
    // (i.e., the child must spend from each of them)
    return std::all_of(
        package.cbegin(), package.cend() - 1,
        [&input_txids](const auto& ptx) {
            return input_txids.count(ptx->GetHash()) > 0;
        });
}

bool IsChildWithParentsTree(const Package& package) {
    // First check basic child-with-parents structure
    if (!IsChildWithParents(package)) {
        return false;
    }

    // Collect parent txids
    std::unordered_set<uint256, SaltedTxidHasher> parent_txids;
    std::transform(package.cbegin(), package.cend() - 1,
                   std::inserter(parent_txids, parent_txids.end()),
                   [](const auto& ptx) { return ptx->GetHash(); });

    // Check that no parent depends on another parent
    // (i.e., no parent's input references another parent's txid)
    return std::all_of(
        package.cbegin(), package.cend() - 1,
        [&parent_txids](const auto& ptx) {
            for (const auto& input : ptx->vin) {
                if (parent_txids.count(input.prevout.hash) > 0) {
                    return false;  // Parent depends on another parent
                }
            }
            return true;
        });
}

// ============================================================================
// Combined Validation
// ============================================================================

bool CheckPackage(const Package& package, PackageValidationState& state) {
    return IsWellFormedPackage(package, state);
}

// ============================================================================
// Package Hash
// ============================================================================

uint256 GetPackageHash(const std::vector<CTransactionRef>& transactions) {
    // Collect all txids
    std::vector<uint256> txids;
    txids.reserve(transactions.size());
    std::transform(transactions.cbegin(), transactions.cend(),
                   std::back_inserter(txids),
                   [](const auto& tx) { return tx->GetHash(); });

    // Sort in ascending numeric order (treating as little-endian numbers)
    // This is done by reverse-iterating through bytes for comparison
    std::sort(txids.begin(), txids.end(),
              [](const uint256& lhs, const uint256& rhs) {
                  // Compare as little-endian: start from the high byte
                  // (which is at the end of the array in memory)
                  return std::lexicographical_compare(
                      std::make_reverse_iterator(lhs.end()),
                      std::make_reverse_iterator(lhs.begin()),
                      std::make_reverse_iterator(rhs.end()),
                      std::make_reverse_iterator(rhs.begin()));
              });

    // Concatenate sorted txids and hash with SHA3-256
    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();

    for (const auto& txid : txids) {
        hasher->Update(crypto::ByteSpan{txid.begin(), 32});
    }

    crypto::HashBytes result = hasher->Finalize();

    // Convert to uint256
    uint256 hash;
    std::memcpy(hash.begin(), result.data(), 32);
    return hash;
}

} // namespace policy
