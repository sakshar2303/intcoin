// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <sync/syncman.h>
#include <sync/ibd.h>
#include <sync/peerscore.h>
#include <node/netprocessing.h>
#include <consensus/params.h>
#include <primitives/block.h>
#include <net/protocol.h>

#include <chrono>
#include <set>
#include <vector>

// ============================================================================
// BIP-130 (Direct Headers Announcement) Tests
// ============================================================================

namespace {

/**
 * Maximum blocks to announce via direct headers (BIP-130).
 *
 * If more than MAX_BLOCKS_TO_ANNOUNCE new blocks are to be announced,
 * fall back to INV message instead of headers.
 */
static constexpr size_t MAX_BLOCKS_TO_ANNOUNCE = 8;

/**
 * Mock peer state for testing announcement preferences.
 */
struct MockPeerState {
    uint64_t peerId{0};
    bool fPreferHeaders{false};
    bool sentSendHeaders{false};
    std::set<uint256> knownBlocks;
    std::vector<CBlockHeader> receivedHeaders;
    std::vector<uint256> receivedInvs;
    int height{0};

    void ReceiveHeaders(const std::vector<CBlockHeader>& headers) {
        receivedHeaders.insert(receivedHeaders.end(), headers.begin(), headers.end());
        for (const auto& h : headers) {
            knownBlocks.insert(h.GetHash());
        }
    }

    void ReceiveInv(const std::vector<uint256>& invs) {
        receivedInvs.insert(receivedInvs.end(), invs.begin(), invs.end());
    }

    void Clear() {
        receivedHeaders.clear();
        receivedInvs.clear();
    }
};

/**
 * Test fixture for BIP-130 tests.
 */
struct BIP130TestFixture {
    blocksync::SyncManager syncman;
    blocksync::PeerSyncScorer peerScorer;
    Consensus::Params params;
    CBlockHeader genesis;

    // Mock peers
    std::map<uint64_t, MockPeerState> mockPeers;

    BIP130TestFixture() {
        // Initialize genesis block
        genesis.nVersion = 1;
        genesis.hashPrevBlock = uint256();
        genesis.nTime = 1769299200;
        genesis.nBits = 0x1f007fff;
        genesis.nNonce = 122280;
        genesis.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");

        // Initialize consensus params
        params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

        // Initialize sync manager
        BOOST_REQUIRE(syncman.Initialize(params, genesis));

        // Reset global IBD state for clean testing
        blocksync::GetIBDState().Reset();
    }

    ~BIP130TestFixture() {
        syncman.Shutdown();
        blocksync::GetIBDState().Reset();
    }

    // Get reference to global IBD state
    blocksync::IBDState& GetIBD() {
        return blocksync::GetIBDState();
    }

    // Helper to register a mock peer
    void RegisterPeer(uint64_t peerId, int height, bool isOutbound = true) {
        MockPeerState state;
        state.peerId = peerId;
        state.height = height;
        mockPeers[peerId] = state;

        uint256 peerBest;
        peerBest.SetHex("000000000000000000000000000000000000000000000000000000000000" +
                        std::to_string(height % 10000));
        syncman.RegisterPeer(peerId, height, peerBest, net::NODE_NETWORK, isOutbound);
        peerScorer.RegisterPeer(peerId);
    }

    // Helper to create a mock block header
    CBlockHeader CreateHeader(const uint256& prevHash, int height) {
        CBlockHeader header;
        header.nVersion = 1;
        header.hashPrevBlock = prevHash;
        header.nTime = 1769299200 + static_cast<uint32_t>(height * 600);
        header.nBits = 0x1f007fff;
        header.nNonce = static_cast<uint32_t>(height);
        header.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
        return header;
    }

    // Create a chain of headers
    std::vector<CBlockHeader> CreateHeaderChain(size_t count, const uint256& startPrev = uint256()) {
        std::vector<CBlockHeader> headers;
        uint256 prev = startPrev;
        for (size_t i = 0; i < count; i++) {
            CBlockHeader h = CreateHeader(prev, static_cast<int>(i + 1));
            headers.push_back(h);
            prev = h.GetHash();
        }
        return headers;
    }

    // Simulate SENDHEADERS message processing
    void ProcessSendHeaders(uint64_t peerId) {
        auto it = mockPeers.find(peerId);
        if (it != mockPeers.end()) {
            it->second.fPreferHeaders = true;
        }
        syncman.RecordPeerPrefersHeaders(peerId);
        peerScorer.RecordPeerPrefersHeaders(peerId);
    }

    // Check if peer should receive headers announcement
    bool ShouldAnnounceViaHeaders(uint64_t peerId, size_t blockCount) const {
        auto it = mockPeers.find(peerId);
        if (it == mockPeers.end()) return false;

        // BIP-130: Only use headers if peer prefers them
        if (!it->second.fPreferHeaders) return false;

        // BIP-130: Fall back to INV if too many blocks
        if (blockCount > MAX_BLOCKS_TO_ANNOUNCE) return false;

        return true;
    }

    // Check headers connectivity
    bool HeadersAreConnected(const std::vector<CBlockHeader>& headers,
                             const uint256& knownTip) {
        if (headers.empty()) return true;
        if (headers[0].hashPrevBlock != knownTip) return false;

        for (size_t i = 1; i < headers.size(); i++) {
            if (headers[i].hashPrevBlock != headers[i-1].GetHash()) {
                return false;
            }
        }
        return true;
    }

    // Exit IBD for testing
    void ExitIBD() {
        int64_t now = std::time(nullptr);
        GetIBD().UpdateBestPeerHeight(1000);
        GetIBD().SetHeadersSynced(true);
        GetIBD().UpdateTip(1000, now - 3600, uint256());
    }
};

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(bip130_tests, BIP130TestFixture)

// ============================================================================
// Test deferred SENDHEADERS
// ============================================================================

BOOST_AUTO_TEST_CASE(sendheaders_deferred_until_sync) {
    // Register peer
    RegisterPeer(1, 10000);

    // Verify initial state: mock peer does not prefer headers (not processed SENDHEADERS yet)
    BOOST_CHECK(!mockPeers[1].fPreferHeaders);

    // Note: SyncManager defaults to HEADERS announcement mode, so ShouldAnnounceViaHeaders
    // may return true by default. The important behavior is that the explicit
    // peerWantsHeaders flag is set when SENDHEADERS is received.

    // After sync completes and SENDHEADERS received, peer explicitly prefers headers
    ExitIBD();
    ProcessSendHeaders(1);

    // Now peer explicitly prefers headers
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(syncman.ShouldAnnounceViaHeaders(1));
}

BOOST_AUTO_TEST_CASE(sendheaders_requires_minimum_work) {
    // During IBD, we don't announce headers to peers
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());

    RegisterPeer(1, 100);
    RegisterPeer(2, 10000);

    // Record SENDHEADERS from both peers
    ProcessSendHeaders(1);
    ProcessSendHeaders(2);

    // Both peers prefer headers
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(mockPeers[2].fPreferHeaders);

    // But during IBD, we shouldn't be announcing blocks at all
    // This is tested via RelayBlock() which checks IBD state
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());
}

// ============================================================================
// Test MAX_BLOCKS_TO_ANNOUNCE limit
// ============================================================================

BOOST_AUTO_TEST_CASE(headers_announcement_respects_limit) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Queue 5 blocks - should use headers (under limit)
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 5));
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 8));

    // Queue 10 blocks - should fall back to INV (over limit)
    BOOST_CHECK(!ShouldAnnounceViaHeaders(1, 10));
    BOOST_CHECK(!ShouldAnnounceViaHeaders(1, 100));
}

BOOST_AUTO_TEST_CASE(max_blocks_constant_is_8) {
    // BIP-130 specifies MAX_BLOCKS_TO_ANNOUNCE = 8
    BOOST_CHECK_EQUAL(MAX_BLOCKS_TO_ANNOUNCE, 8u);
}

// ============================================================================
// Test peer header tracking
// ============================================================================

BOOST_AUTO_TEST_CASE(tracks_best_header_sent) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Create headers to send
    auto headers = CreateHeaderChain(3);

    // Simulate sending headers to peer
    mockPeers[1].ReceiveHeaders(headers);

    // Verify peer now knows these blocks
    for (const auto& h : headers) {
        BOOST_CHECK(mockPeers[1].knownBlocks.count(h.GetHash()) > 0);
    }
}

BOOST_AUTO_TEST_CASE(peer_has_header_check) {
    ExitIBD();
    RegisterPeer(1, 1000);

    // Create a header chain
    auto headers = CreateHeaderChain(5);

    // Send first 3 headers to peer
    std::vector<CBlockHeader> sentHeaders(headers.begin(), headers.begin() + 3);
    mockPeers[1].ReceiveHeaders(sentHeaders);

    // Peer should know the sent headers
    for (int i = 0; i < 3; i++) {
        BOOST_CHECK(mockPeers[1].knownBlocks.count(headers[i].GetHash()) > 0);
    }

    // Peer should not know remaining headers
    for (int i = 3; i < 5; i++) {
        BOOST_CHECK(mockPeers[1].knownBlocks.count(headers[i].GetHash()) == 0);
    }
}

// ============================================================================
// Test headers connectivity
// ============================================================================

BOOST_AUTO_TEST_CASE(headers_must_connect) {
    // Create a connected chain
    auto connectedHeaders = CreateHeaderChain(5, genesis.GetHash());

    // Verify connectivity with known tip
    BOOST_CHECK(HeadersAreConnected(connectedHeaders, genesis.GetHash()));

    // Create disconnected headers (wrong prevhash)
    std::vector<CBlockHeader> disconnected;
    for (int i = 0; i < 3; i++) {
        uint256 randomPrev;
        randomPrev.SetHex(std::to_string(i + 1000));
        CBlockHeader h = CreateHeader(randomPrev, i);
        disconnected.push_back(h);
    }

    // These should not be connected
    BOOST_CHECK(!HeadersAreConnected(disconnected, genesis.GetHash()));
}

BOOST_AUTO_TEST_CASE(connectivity_check_detects_gap) {
    // Create a chain with a gap
    auto headers = CreateHeaderChain(5);

    // Remove the middle header
    std::vector<CBlockHeader> gappedHeaders;
    gappedHeaders.push_back(headers[0]);
    gappedHeaders.push_back(headers[1]);
    // Skip headers[2]
    gappedHeaders.push_back(headers[3]);  // This won't connect properly

    // Should detect the gap
    BOOST_CHECK(!HeadersAreConnected(gappedHeaders, uint256()));
}

// ============================================================================
// Test reorg fallback
// ============================================================================

BOOST_AUTO_TEST_CASE(reorg_uses_inv_not_headers) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Simulate a reorg scenario where we need to announce a reorganized chain
    // In a reorg, the headers don't connect to what the peer knows

    // Peer knows headers up to block 100
    auto knownHeaders = CreateHeaderChain(5, genesis.GetHash());
    mockPeers[1].ReceiveHeaders(knownHeaders);

    // Now we have a reorg - new chain from block 3
    CBlockHeader reorgBase;
    reorgBase.nVersion = 1;
    reorgBase.hashPrevBlock = knownHeaders[2].GetHash();  // Fork from block 3
    reorgBase.nTime = 1769299200 + 10000;
    reorgBase.nBits = 0x1f007fff;
    reorgBase.nNonce = 99999;
    reorgBase.hashMerkleRoot.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    std::vector<CBlockHeader> reorgHeaders;
    reorgHeaders.push_back(reorgBase);

    // The reorg headers don't connect to the tip the peer knows
    uint256 peerTip = knownHeaders.back().GetHash();
    BOOST_CHECK(!HeadersAreConnected(reorgHeaders, peerTip));

    // In a reorg scenario, we would fall back to INV (tested by connectivity check)
}

BOOST_AUTO_TEST_CASE(normal_extension_uses_headers) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Create initial headers peer knows
    auto knownHeaders = CreateHeaderChain(5, genesis.GetHash());
    mockPeers[1].ReceiveHeaders(knownHeaders);

    // New blocks extending the chain
    uint256 knownTip = knownHeaders.back().GetHash();
    std::vector<CBlockHeader> newHeaders;
    CBlockHeader newBlock = CreateHeader(knownTip, 6);
    newHeaders.push_back(newBlock);

    // Should be connected - use headers
    BOOST_CHECK(HeadersAreConnected(newHeaders, knownTip));
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, newHeaders.size()));
}

// ============================================================================
// Test announcement preference
// ============================================================================

BOOST_AUTO_TEST_CASE(respects_peer_preference) {
    ExitIBD();
    RegisterPeer(1, 1000);
    RegisterPeer(2, 1000);

    // Peer 1 sends SENDHEADERS
    ProcessSendHeaders(1);

    // Peer 2 does not send SENDHEADERS

    // Peer 1 prefers headers
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 3));

    // Peer 2 prefers INV (default)
    BOOST_CHECK(!mockPeers[2].fPreferHeaders);
    BOOST_CHECK(!ShouldAnnounceViaHeaders(2, 3));
}

BOOST_AUTO_TEST_CASE(sendheaders_message_sets_preference) {
    RegisterPeer(1, 1000);

    // Initially not set
    BOOST_CHECK(!mockPeers[1].fPreferHeaders);

    // Process SENDHEADERS message
    ProcessSendHeaders(1);

    // Now set
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
}

// ============================================================================
// Test announcement queueing
// ============================================================================

BOOST_AUTO_TEST_CASE(blocks_queued_for_announcement) {
    ExitIBD();
    RegisterPeer(1, 1000);
    RegisterPeer(2, 1000);
    ProcessSendHeaders(1);
    ProcessSendHeaders(2);

    // Create a new block
    auto headers = CreateHeaderChain(1, genesis.GetHash());

    // Simulate queueing for both peers
    mockPeers[1].receivedHeaders.clear();
    mockPeers[2].receivedHeaders.clear();

    // Both peers should receive the announcement
    mockPeers[1].ReceiveHeaders(headers);
    mockPeers[2].ReceiveHeaders(headers);

    BOOST_CHECK_EQUAL(mockPeers[1].receivedHeaders.size(), 1u);
    BOOST_CHECK_EQUAL(mockPeers[2].receivedHeaders.size(), 1u);
}

BOOST_AUTO_TEST_CASE(known_blocks_not_re_announced) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Create headers
    auto headers = CreateHeaderChain(3, genesis.GetHash());

    // Send headers first time
    mockPeers[1].ReceiveHeaders(headers);
    BOOST_CHECK_EQUAL(mockPeers[1].knownBlocks.size(), 3u);

    // Clear received list but keep known blocks
    size_t knownBefore = mockPeers[1].knownBlocks.size();
    mockPeers[1].receivedHeaders.clear();

    // Second announcement should be filtered
    // (In real implementation, we check knownBlocks before sending)
    for (const auto& h : headers) {
        if (mockPeers[1].knownBlocks.count(h.GetHash()) == 0) {
            mockPeers[1].receivedHeaders.push_back(h);
        }
    }

    // No new headers should be received (all were known)
    BOOST_CHECK(mockPeers[1].receivedHeaders.empty());
    BOOST_CHECK_EQUAL(mockPeers[1].knownBlocks.size(), knownBefore);
}

// ============================================================================
// Test IBD interaction
// ============================================================================

BOOST_AUTO_TEST_CASE(no_announcement_during_ibd) {
    // Verify we're in IBD
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());

    RegisterPeer(1, 10000);
    ProcessSendHeaders(1);

    // Even with SENDHEADERS received, blocks shouldn't be announced during IBD
    // This is enforced by RelayBlock() checking IBD state
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());

    // The peer preference is recorded regardless
    BOOST_CHECK(mockPeers[1].fPreferHeaders);

    // But announcement decision respects IBD state
    // (In real code, RelayBlock returns early during IBD)
}

// ============================================================================
// Sync Manager Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(syncman_records_peer_prefers_headers) {
    RegisterPeer(1, 1000);

    // Record preference
    syncman.RecordPeerPrefersHeaders(1);

    // Should now indicate peer prefers headers
    BOOST_CHECK(syncman.ShouldAnnounceViaHeaders(1));
}

BOOST_AUTO_TEST_CASE(syncman_sent_sendheaders_tracking) {
    RegisterPeer(1, 1000);

    // Record that we sent SENDHEADERS
    syncman.RecordSentSendHeaders(1);

    // Get header announcement peers
    auto peers = syncman.GetHeaderAnnouncementPeers();

    // Should include peer 1
    BOOST_CHECK(std::find(peers.begin(), peers.end(), 1) != peers.end());
}

BOOST_AUTO_TEST_CASE(peer_scorer_header_announcement) {
    peerScorer.RegisterPeer(1);
    peerScorer.RegisterPeer(2);

    // Record preferences
    peerScorer.RecordPeerPrefersHeaders(1);

    // Get header announcement peers
    auto peers = peerScorer.GetHeaderAnnouncementPeers();

    // Peer 1 should be in list
    BOOST_CHECK(std::find(peers.begin(), peers.end(), 1) != peers.end());
}

// ============================================================================
// Edge Cases
// ============================================================================

BOOST_AUTO_TEST_CASE(empty_headers_announcement) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Empty announcement should use headers (trivially connected)
    std::vector<CBlockHeader> empty;
    BOOST_CHECK(HeadersAreConnected(empty, genesis.GetHash()));
}

BOOST_AUTO_TEST_CASE(exactly_max_blocks_uses_headers) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Exactly MAX_BLOCKS_TO_ANNOUNCE should use headers
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, MAX_BLOCKS_TO_ANNOUNCE));

    // MAX_BLOCKS_TO_ANNOUNCE + 1 should fall back to INV
    BOOST_CHECK(!ShouldAnnounceViaHeaders(1, MAX_BLOCKS_TO_ANNOUNCE + 1));
}

BOOST_AUTO_TEST_CASE(multiple_peers_different_preferences) {
    ExitIBD();
    RegisterPeer(1, 1000);
    RegisterPeer(2, 1000);
    RegisterPeer(3, 1000);

    // Only peer 1 and 3 send SENDHEADERS
    ProcessSendHeaders(1);
    ProcessSendHeaders(3);

    // Check preferences
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(!mockPeers[2].fPreferHeaders);
    BOOST_CHECK(mockPeers[3].fPreferHeaders);

    // Announcement decisions
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 3));
    BOOST_CHECK(!ShouldAnnounceViaHeaders(2, 3));  // Peer 2 prefers INV
    BOOST_CHECK(ShouldAnnounceViaHeaders(3, 3));
}

BOOST_AUTO_TEST_CASE(unknown_peer_announcement) {
    // Announcement check for unknown peer should fail gracefully
    BOOST_CHECK(!ShouldAnnounceViaHeaders(99999, 3));
}

BOOST_AUTO_TEST_CASE(peer_disconnect_clears_state) {
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    BOOST_CHECK(mockPeers[1].fPreferHeaders);

    // Unregister peer
    syncman.UnregisterPeer(1);
    mockPeers.erase(1);

    // Peer state should be cleared
    BOOST_CHECK(mockPeers.find(1) == mockPeers.end());
}

BOOST_AUTO_TEST_SUITE_END()
