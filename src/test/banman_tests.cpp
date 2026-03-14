// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/banman.h>
#include <net/netaddress.h>

#include <boost/test/unit_test.hpp>

#include <ctime>
#include <thread>

BOOST_AUTO_TEST_SUITE(banman_tests)

// ============================================================================
// BanEntry tests
// ============================================================================

BOOST_AUTO_TEST_CASE(ban_entry_defaults)
{
    net::BanEntry entry;
    BOOST_CHECK_EQUAL(entry.nBanUntil, 0);
    BOOST_CHECK_EQUAL(entry.nCreateTime, 0);
    BOOST_CHECK(entry.banReason == net::BanReason::UNKNOWN);
}

BOOST_AUTO_TEST_CASE(ban_entry_constructor)
{
    int64_t banUntil = std::time(nullptr) + 3600;  // 1 hour from now
    net::BanEntry entry(banUntil, net::BanReason::MANUAL);

    BOOST_CHECK_EQUAL(entry.nBanUntil, banUntil);
    BOOST_CHECK(entry.nCreateTime > 0);
    BOOST_CHECK(entry.banReason == net::BanReason::MANUAL);
}

BOOST_AUTO_TEST_CASE(ban_entry_expired)
{
    int64_t now = std::time(nullptr);

    // Future ban - not expired
    net::BanEntry future(now + 3600, net::BanReason::MANUAL);
    BOOST_CHECK(!future.IsExpired(now));

    // Past ban - expired
    net::BanEntry past(now - 3600, net::BanReason::MANUAL);
    BOOST_CHECK(past.IsExpired(now));

    // Zero (permanent) - never expires
    net::BanEntry permanent;
    permanent.nBanUntil = 0;
    BOOST_CHECK(!permanent.IsExpired(now));
}

// ============================================================================
// BanReason tests
// ============================================================================

BOOST_AUTO_TEST_CASE(ban_reason_to_string)
{
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::UNKNOWN), "unknown");
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::MANUAL), "manual");
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::NODE_MISBEHAVING), "misbehaving");
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::INVALID_BLOCK), "invalid-block");
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::INVALID_TX), "invalid-tx");
    BOOST_CHECK_EQUAL(net::BanReasonToString(net::BanReason::DOS_ATTACK), "dos-attack");
}

BOOST_AUTO_TEST_CASE(ban_reason_parse)
{
    BOOST_CHECK(net::ParseBanReason("manual") == net::BanReason::MANUAL);
    BOOST_CHECK(net::ParseBanReason("misbehaving") == net::BanReason::NODE_MISBEHAVING);
    BOOST_CHECK(net::ParseBanReason("invalid") == net::BanReason::UNKNOWN);
}

// ============================================================================
// BanMan tests
// ============================================================================

BOOST_AUTO_TEST_CASE(banman_initial_empty)
{
    net::BanMan banman;
    BOOST_CHECK_EQUAL(banman.Size(), 0u);

    auto banned = banman.GetBanned();
    BOOST_CHECK(banned.empty());
}

BOOST_AUTO_TEST_CASE(banman_ban_address)
{
    net::BanMan banman;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("192.168.1.100"));

    banman.Ban(addr, net::BanReason::MANUAL, 3600);

    BOOST_CHECK(banman.IsBanned(addr));
    BOOST_CHECK_EQUAL(banman.Size(), 1u);
}

BOOST_AUTO_TEST_CASE(banman_ban_subnet)
{
    net::BanMan banman;

    net::CSubNet subnet;
    BOOST_REQUIRE(subnet.SetFromString("192.168.1.0/24"));

    banman.Ban(subnet, net::BanReason::NODE_MISBEHAVING, 3600);

    BOOST_CHECK(banman.IsBanned(subnet));
    BOOST_CHECK_EQUAL(banman.Size(), 1u);

    // Address in subnet should be banned
    net::CNetAddr addrInSubnet;
    BOOST_REQUIRE(addrInSubnet.SetFromString("192.168.1.50"));
    BOOST_CHECK(banman.IsBanned(addrInSubnet));

    // Address outside subnet should not be banned
    net::CNetAddr addrOutside;
    BOOST_REQUIRE(addrOutside.SetFromString("192.168.2.50"));
    BOOST_CHECK(!banman.IsBanned(addrOutside));
}

BOOST_AUTO_TEST_CASE(banman_unban_address)
{
    net::BanMan banman;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("10.0.0.1"));

    banman.Ban(addr, net::BanReason::MANUAL);
    BOOST_CHECK(banman.IsBanned(addr));

    BOOST_CHECK(banman.Unban(addr));
    BOOST_CHECK(!banman.IsBanned(addr));
    BOOST_CHECK_EQUAL(banman.Size(), 0u);
}

BOOST_AUTO_TEST_CASE(banman_unban_nonexistent)
{
    net::BanMan banman;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("172.16.0.1"));

    // Unban something that's not banned
    BOOST_CHECK(!banman.Unban(addr));
}

BOOST_AUTO_TEST_CASE(banman_clear_banned)
{
    net::BanMan banman;

    net::CNetAddr addr1, addr2;
    BOOST_REQUIRE(addr1.SetFromString("1.2.3.4"));
    BOOST_REQUIRE(addr2.SetFromString("5.6.7.8"));

    banman.Ban(addr1, net::BanReason::MANUAL);
    banman.Ban(addr2, net::BanReason::INVALID_TX);

    BOOST_CHECK_EQUAL(banman.Size(), 2u);

    banman.ClearBanned();

    BOOST_CHECK_EQUAL(banman.Size(), 0u);
    BOOST_CHECK(!banman.IsBanned(addr1));
    BOOST_CHECK(!banman.IsBanned(addr2));
}

BOOST_AUTO_TEST_CASE(banman_get_ban_entry)
{
    net::BanMan banman;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("8.8.8.8"));

    banman.Ban(addr, net::BanReason::DOS_ATTACK, 7200);

    net::BanEntry entry;
    BOOST_CHECK(banman.GetBanEntry(addr, entry));
    BOOST_CHECK(entry.banReason == net::BanReason::DOS_ATTACK);
    BOOST_CHECK(entry.nBanUntil > std::time(nullptr));
}

BOOST_AUTO_TEST_CASE(banman_get_banned)
{
    net::BanMan banman;

    net::CNetAddr addr1, addr2;
    BOOST_REQUIRE(addr1.SetFromString("1.1.1.1"));
    BOOST_REQUIRE(addr2.SetFromString("2.2.2.2"));

    banman.Ban(addr1, net::BanReason::MANUAL);
    banman.Ban(addr2, net::BanReason::INVALID_BLOCK);

    auto banned = banman.GetBanned();
    BOOST_CHECK_EQUAL(banned.size(), 2u);
}

BOOST_AUTO_TEST_CASE(banman_sweep_expired)
{
    net::BanMan banman;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("9.9.9.9"));

    // Ban for 1 second
    banman.Ban(addr, net::BanReason::MANUAL, 1);

    BOOST_CHECK(banman.IsBanned(addr));

    // Wait for ban to expire
    std::this_thread::sleep_for(std::chrono::seconds(2));

    // Sweep expired bans
    banman.SweepBanned();

    BOOST_CHECK(!banman.IsBanned(addr));
    BOOST_CHECK_EQUAL(banman.Size(), 0u);
}

BOOST_AUTO_TEST_CASE(banman_dirty_flag)
{
    net::BanMan banman;

    BOOST_CHECK(!banman.IsDirty());

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("10.10.10.10"));

    banman.Ban(addr, net::BanReason::MANUAL);
    BOOST_CHECK(banman.IsDirty());

    banman.ClearDirty();
    BOOST_CHECK(!banman.IsDirty());
}

// ============================================================================
// MisbehaviorTracker tests
// ============================================================================

BOOST_AUTO_TEST_CASE(misbehavior_initial_score)
{
    net::MisbehaviorTracker tracker;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("192.168.1.1"));

    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 0);
}

BOOST_AUTO_TEST_CASE(misbehavior_accumulate)
{
    net::MisbehaviorTracker tracker;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("192.168.1.2"));

    // Add some misbehavior points
    tracker.Misbehaving(addr, 10);
    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 10);

    tracker.Misbehaving(addr, 20);
    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 30);
}

BOOST_AUTO_TEST_CASE(misbehavior_ban_threshold)
{
    net::MisbehaviorTracker tracker;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("192.168.1.3"));

    // Add points below threshold
    BOOST_CHECK(!tracker.Misbehaving(addr, 50));
    BOOST_CHECK(!tracker.Misbehaving(addr, 49));

    // Cross threshold
    BOOST_CHECK(tracker.Misbehaving(addr, 1));  // Total: 100
}

BOOST_AUTO_TEST_CASE(misbehavior_clear_score)
{
    net::MisbehaviorTracker tracker;

    net::CNetAddr addr;
    BOOST_REQUIRE(addr.SetFromString("192.168.1.4"));

    tracker.Misbehaving(addr, 50);
    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 50);

    tracker.ClearScore(addr);
    BOOST_CHECK_EQUAL(tracker.GetScore(addr), 0);
}

BOOST_AUTO_TEST_CASE(misbehavior_clear_all)
{
    net::MisbehaviorTracker tracker;

    net::CNetAddr addr1, addr2;
    BOOST_REQUIRE(addr1.SetFromString("192.168.1.5"));
    BOOST_REQUIRE(addr2.SetFromString("192.168.1.6"));

    tracker.Misbehaving(addr1, 30);
    tracker.Misbehaving(addr2, 40);

    tracker.ClearAll();

    BOOST_CHECK_EQUAL(tracker.GetScore(addr1), 0);
    BOOST_CHECK_EQUAL(tracker.GetScore(addr2), 0);
}

BOOST_AUTO_TEST_SUITE_END()
