// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <net/txrequest.h>
#include <primitives/transaction_identifier.h>
#include <primitives/uint256.h>
#include <test/util/setup_common.h>

#include <chrono>
#include <random>
#include <set>
#include <vector>

using namespace std::chrono_literals;

namespace {

// Helper to create a GenTxid from a simple integer (for testing)
GenTxid MakeGenTxid(uint64_t val, bool is_wtxid = false)
{
    uint256 hash;
    std::memset(hash.begin(), 0, 32);
    std::memcpy(hash.begin(), &val, sizeof(val));
    if (is_wtxid) {
        return GenTxid{Wtxid::FromUint256(hash)};
    }
    return GenTxid{Txid::FromUint256(hash)};
}

// Extract the uint256 hash from a GenTxid
uint256 GetHash(const GenTxid& gtxid)
{
    return gtxid.ToUint256();
}

// Time helper
std::chrono::microseconds MakeTime(int64_t seconds)
{
    return std::chrono::microseconds(seconds * 1000000);
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(txrequest_tests, BasicTestingSetup)

// ============================================================================
// Basic Functionality Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_empty_tracker)
{
    net::TxRequestTracker tracker(true);  // deterministic for testing

    // Empty tracker
    BOOST_CHECK_EQUAL(tracker.Size(), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(1), 0u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(1), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(1), 0u);

    // GetRequestable on empty tracker returns empty
    auto requestable = tracker.GetRequestable(1, MakeTime(0));
    BOOST_CHECK(requestable.empty());

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_single_announcement)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    // Add announcement
    tracker.ReceivedInv(peer, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 1u);
    BOOST_CHECK_EQUAL(tracker.Count(peer), 1u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 1u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer), 0u);

    // Before reqtime - not requestable
    auto requestable = tracker.GetRequestable(peer, MakeTime(99));
    BOOST_CHECK(requestable.empty());

    // At reqtime - requestable
    requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);
    BOOST_CHECK_EQUAL(GetHash(requestable[0]), GetHash(gtxid));

    tracker.SanityCheck();
    tracker.PostGetRequestableSanityCheck(reqtime);
}

BOOST_AUTO_TEST_CASE(txrequest_request_and_response)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    // Add and request
    tracker.ReceivedInv(peer, gtxid, false, reqtime);
    tracker.GetRequestable(peer, reqtime);  // Advance time
    tracker.RequestedTx(peer, GetHash(gtxid), expiry);

    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer), 1u);

    // Receive response
    tracker.ReceivedResponse(peer, GetHash(gtxid));

    // After response, announcement should be cleaned up (only COMPLETED left = deleted)
    BOOST_CHECK_EQUAL(tracker.Size(), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_request_expiry)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    // Add announcements from two peers
    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    // Request from peer1
    tracker.GetRequestable(peer1, reqtime);
    tracker.RequestedTx(peer1, GetHash(gtxid), expiry);

    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer1), 1u);

    // Before expiry - peer2's tx is not requestable (peer1 has outstanding request)
    auto requestable = tracker.GetRequestable(peer2, MakeTime(150));
    BOOST_CHECK(requestable.empty());

    // After expiry - peer2's tx becomes requestable
    std::vector<std::pair<net::NodeId, GenTxid>> expired;
    requestable = tracker.GetRequestable(peer2, MakeTime(201), &expired);

    // Check that peer1's request expired
    BOOST_CHECK_EQUAL(expired.size(), 1u);
    BOOST_CHECK_EQUAL(expired[0].first, peer1);

    // Now peer2 should be able to request
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

// ============================================================================
// Preferredness Tests (Anti-Censorship)
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_preferred_peer_priority)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId preferred_peer = 1;
    net::NodeId regular_peer = 2;
    auto reqtime = MakeTime(100);

    // Add from both peers - preferred first
    tracker.ReceivedInv(preferred_peer, gtxid, true, reqtime);   // preferred
    tracker.ReceivedInv(regular_peer, gtxid, false, reqtime);    // not preferred

    // Preferred peer should get priority
    auto requestable = tracker.GetRequestable(preferred_peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    requestable = tracker.GetRequestable(regular_peer, reqtime);
    BOOST_CHECK(requestable.empty());  // Not selected, preferred peer is better

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_preferred_peer_priority_order_independent)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId preferred_peer = 1;
    net::NodeId regular_peer = 2;
    auto reqtime = MakeTime(100);

    // Add from both peers - regular first this time
    tracker.ReceivedInv(regular_peer, gtxid, false, reqtime);    // not preferred
    tracker.ReceivedInv(preferred_peer, gtxid, true, reqtime);   // preferred

    // Preferred peer should still get priority
    auto requestable = tracker.GetRequestable(preferred_peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    requestable = tracker.GetRequestable(regular_peer, reqtime);
    BOOST_CHECK(requestable.empty());

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_deterministic_tiebreaking)
{
    // Test that with deterministic=true, the same priority is computed
    net::TxRequestTracker tracker1(true);
    net::TxRequestTracker tracker2(true);

    uint256 txhash;
    std::memset(txhash.begin(), 0xab, 32);

    // Same priority should be computed
    auto prio1 = tracker1.ComputePriority(txhash, 1, false);
    auto prio2 = tracker2.ComputePriority(txhash, 1, false);
    BOOST_CHECK_EQUAL(prio1, prio2);

    // Preferred bit is the high bit
    auto prio_preferred = tracker1.ComputePriority(txhash, 1, true);
    BOOST_CHECK(prio_preferred > prio1);
    BOOST_CHECK(prio_preferred & (uint64_t{1} << 63));
}

// ============================================================================
// Multiple Transaction Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_multiple_transactions)
{
    net::TxRequestTracker tracker(true);

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    // Add 5 transactions
    for (uint64_t i = 1; i <= 5; i++) {
        tracker.ReceivedInv(peer, MakeGenTxid(i), false, reqtime);
    }

    BOOST_CHECK_EQUAL(tracker.Size(), 5u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 5u);

    // All should be requestable
    auto requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 5u);

    // Request them
    for (const auto& gtxid : requestable) {
        tracker.RequestedTx(peer, GetHash(gtxid), MakeTime(200));
    }

    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer), 5u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_announcement_order_preserved)
{
    net::TxRequestTracker tracker(true);

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    // Add in specific order
    std::vector<uint64_t> order = {3, 1, 4, 1, 5, 9, 2, 6};  // Some duplicates
    std::set<uint64_t> unique_order;
    for (auto val : order) {
        if (unique_order.insert(val).second) {
            tracker.ReceivedInv(peer, MakeGenTxid(val), false, reqtime);
        }
    }

    auto requestable = tracker.GetRequestable(peer, reqtime);

    // Should be returned in announcement (sequence) order
    BOOST_CHECK_EQUAL(requestable.size(), unique_order.size());

    // First announced should be first in result
    std::vector<uint64_t> expected_first;
    for (auto val : order) {
        if (std::find(expected_first.begin(), expected_first.end(), val) == expected_first.end()) {
            expected_first.push_back(val);
        }
    }

    for (size_t i = 0; i < requestable.size() && i < expected_first.size(); i++) {
        uint64_t actual_val;
        std::memcpy(&actual_val, GetHash(requestable[i]).begin(), sizeof(actual_val));
        BOOST_CHECK_EQUAL(actual_val, expected_first[i]);
    }

    tracker.SanityCheck();
}

// ============================================================================
// Peer Disconnect Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_disconnected_peer)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);

    // Both peers announce
    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    // Disconnect peer1
    tracker.DisconnectedPeer(peer1);

    BOOST_CHECK_EQUAL(tracker.Size(), 1u);
    BOOST_CHECK_EQUAL(tracker.Count(peer1), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(peer2), 1u);

    // peer2 should now be able to request
    auto requestable = tracker.GetRequestable(peer2, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_disconnected_peer_with_inflight)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    // Both peers announce
    tracker.ReceivedInv(peer1, gtxid, true, reqtime);   // preferred
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    // Request from peer1
    tracker.GetRequestable(peer1, reqtime);
    tracker.RequestedTx(peer1, GetHash(gtxid), expiry);

    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer1), 1u);

    // Disconnect peer1 while request is in flight
    tracker.DisconnectedPeer(peer1);

    // peer2 should now be the best candidate
    auto requestable = tracker.GetRequestable(peer2, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

// ============================================================================
// ForgetTxHash Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_forget_txhash)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);

    // Both peers announce
    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    // Forget the txhash
    tracker.ForgetTxHash(GetHash(gtxid));

    BOOST_CHECK_EQUAL(tracker.Size(), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(peer1), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(peer2), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_forget_txhash_partial)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid1 = MakeGenTxid(1);
    GenTxid gtxid2 = MakeGenTxid(2);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    // Announce two transactions
    tracker.ReceivedInv(peer, gtxid1, false, reqtime);
    tracker.ReceivedInv(peer, gtxid2, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    // Forget only one
    tracker.ForgetTxHash(GetHash(gtxid1));

    BOOST_CHECK_EQUAL(tracker.Size(), 1u);
    BOOST_CHECK_EQUAL(tracker.Count(peer), 1u);

    // Other tx should still be requestable
    auto requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);
    BOOST_CHECK_EQUAL(GetHash(requestable[0]), GetHash(gtxid2));

    tracker.SanityCheck();
}

// ============================================================================
// GetCandidatePeers Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_get_candidate_peers)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    net::NodeId peer3 = 3;
    auto reqtime = MakeTime(100);

    // Multiple peers announce
    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);
    tracker.ReceivedInv(peer3, gtxid, false, reqtime);

    std::vector<net::NodeId> candidates;
    tracker.GetCandidatePeers(GetHash(gtxid), candidates);

    BOOST_CHECK_EQUAL(candidates.size(), 3u);

    // All three peers should be in the list
    std::set<net::NodeId> candidate_set(candidates.begin(), candidates.end());
    BOOST_CHECK(candidate_set.count(peer1));
    BOOST_CHECK(candidate_set.count(peer2));
    BOOST_CHECK(candidate_set.count(peer3));

    tracker.SanityCheck();
}

// ============================================================================
// Duplicate Announcement Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_duplicate_announcement_ignored)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime1 = MakeTime(100);
    auto reqtime2 = MakeTime(200);

    // First announcement
    tracker.ReceivedInv(peer, gtxid, false, reqtime1);
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    // Duplicate announcement - should be ignored
    tracker.ReceivedInv(peer, gtxid, true, reqtime2);  // even with different preferred/reqtime
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    // Original reqtime should be preserved
    auto requestable = tracker.GetRequestable(peer, reqtime1);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_wtxid_vs_txid_same_hash)
{
    // If wtxid and txid have the same hash value, only one should be tracked
    net::TxRequestTracker tracker(true);

    uint256 hash;
    std::memset(hash.begin(), 0xab, 32);

    GenTxid gtxid = GenTxid{Txid::FromUint256(hash)};
    GenTxid gwtxid = GenTxid{Wtxid::FromUint256(hash)};

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    // First as txid
    tracker.ReceivedInv(peer, gtxid, false, reqtime);
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    // Then as wtxid - should be ignored (same hash)
    tracker.ReceivedInv(peer, gwtxid, false, reqtime);
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    tracker.SanityCheck();
}

// ============================================================================
// Time Going Backwards Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_time_backwards)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer, gtxid, false, reqtime);

    // First, advance time past reqtime
    auto requestable = tracker.GetRequestable(peer, MakeTime(150));
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    // Now go backwards - should still handle correctly
    requestable = tracker.GetRequestable(peer, MakeTime(50));
    BOOST_CHECK(requestable.empty());  // Back to not ready

    // Forward again
    requestable = tracker.GetRequestable(peer, MakeTime(150));
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
    tracker.PostGetRequestableSanityCheck(MakeTime(150));
}

// ============================================================================
// Stress / Edge Case Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_many_peers_one_tx)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    auto reqtime = MakeTime(100);

    // 100 peers announce the same tx
    for (net::NodeId peer = 1; peer <= 100; peer++) {
        tracker.ReceivedInv(peer, gtxid, peer <= 10, reqtime);  // First 10 are preferred
    }

    BOOST_CHECK_EQUAL(tracker.Size(), 100u);

    // Get candidate peers
    std::vector<net::NodeId> candidates;
    tracker.GetCandidatePeers(GetHash(gtxid), candidates);
    BOOST_CHECK_EQUAL(candidates.size(), 100u);

    // Only one peer should be selected (CANDIDATE_BEST)
    int best_count = 0;
    for (net::NodeId peer = 1; peer <= 100; peer++) {
        auto requestable = tracker.GetRequestable(peer, reqtime);
        if (!requestable.empty()) {
            best_count++;
            // Should be a preferred peer
            BOOST_CHECK(peer <= 10);
        }
    }
    BOOST_CHECK_EQUAL(best_count, 1);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_many_txs_one_peer)
{
    net::TxRequestTracker tracker(true);

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    // 1000 transactions from same peer
    for (uint64_t i = 1; i <= 1000; i++) {
        tracker.ReceivedInv(peer, MakeGenTxid(i), false, reqtime);
    }

    BOOST_CHECK_EQUAL(tracker.Size(), 1000u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 1000u);

    auto requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1000u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_request_without_announcement)
{
    net::TxRequestTracker tracker(true);

    uint256 txhash;
    std::memset(txhash.begin(), 0xab, 32);

    // Request without announcement - should be no-op
    tracker.RequestedTx(1, txhash, MakeTime(200));

    BOOST_CHECK_EQUAL(tracker.Size(), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(1), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_response_without_request)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    // Announce but don't request
    tracker.ReceivedInv(peer, gtxid, false, reqtime);

    // Receive response anyway (e.g., unsolicited tx)
    tracker.ReceivedResponse(peer, GetHash(gtxid));

    // Should have been cleaned up
    BOOST_CHECK_EQUAL(tracker.Size(), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_rotation_after_failure)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    // Both announce, peer1 is preferred
    tracker.ReceivedInv(peer1, gtxid, true, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    // Request from peer1
    tracker.GetRequestable(peer1, reqtime);
    tracker.RequestedTx(peer1, GetHash(gtxid), expiry);

    // peer1 fails (times out)
    std::vector<std::pair<net::NodeId, GenTxid>> expired;
    tracker.GetRequestable(peer1, MakeTime(201), &expired);
    BOOST_CHECK_EQUAL(expired.size(), 1u);

    // Now peer2 should be selectable
    auto requestable = tracker.GetRequestable(peer2, MakeTime(201));
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

// ============================================================================
// Priority Computation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(txrequest_priority_preferred_always_higher)
{
    net::TxRequestTracker tracker(true);

    uint256 txhash;
    for (int i = 0; i < 100; i++) {
        // Generate different txhashes
        std::memset(txhash.begin(), i, 32);

        for (net::NodeId peer = 1; peer <= 10; peer++) {
            auto prio_normal = tracker.ComputePriority(txhash, peer, false);
            auto prio_preferred = tracker.ComputePriority(txhash, peer, true);

            // Preferred should always be higher
            BOOST_CHECK(prio_preferred > prio_normal);
        }
    }
}

BOOST_AUTO_TEST_CASE(txrequest_nondeterministic_mode)
{
    // In non-deterministic mode, different trackers should have different priorities
    // (with high probability)
    net::TxRequestTracker tracker1(false);
    net::TxRequestTracker tracker2(false);

    uint256 txhash;
    std::memset(txhash.begin(), 0xab, 32);

    // Very unlikely to be equal with random salts
    auto prio1 = tracker1.ComputePriority(txhash, 1, false);
    auto prio2 = tracker2.ComputePriority(txhash, 1, false);

    // This could theoretically fail with probability 2^-63, but practically never
    BOOST_CHECK(prio1 != prio2);
}

BOOST_AUTO_TEST_SUITE_END()
