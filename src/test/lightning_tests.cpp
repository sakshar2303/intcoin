// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <lightning/channel.h>
#include <lightning/channeldb.h>
#include <lightning/chainmonitor.h>
#include <lightning/commitment.h>
#include <lightning/dnsbootstrap.h>
#include <lightning/gossipsync.h>
#include <lightning/htlc.h>
#include <lightning/invoice.h>
#include <lightning/keys.h>
#include <lightning/messages.h>
#include <lightning/node.h>
#include <lightning/offers.h>
#include <lightning/onion.h>
#include <lightning/router.h>
#include <lightning/watchtower.h>
#include <crypto/crypto.h>
#include <crypto/interface/hash.h>

#include <cstring>
#include <random>

namespace {

// Test fixture for Lightning tests
struct LightningTestFixture {
    LightningTestFixture() {
        crypto::Initialize();
    }
    ~LightningTestFixture() {
        crypto::Shutdown();
    }

    // Generate random bytes for testing
    static void GetRandomBytes(uint8_t* buf, size_t len) {
        static std::random_device rd;
        static std::mt19937 gen(rd());
        static std::uniform_int_distribution<uint8_t> dist(0, 255);
        for (size_t i = 0; i < len; ++i) {
            buf[i] = dist(gen);
        }
    }

    // Generate a random uint256
    static uint256 RandomHash() {
        uint256 hash;
        GetRandomBytes(hash.begin(), 32);
        return hash;
    }

    // Generate a test seed
    static std::vector<uint8_t> TestSeed() {
        std::vector<uint8_t> seed(32);
        GetRandomBytes(seed.data(), seed.size());
        return seed;
    }
};

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(lightning_tests, LightningTestFixture)

// ============================================================================
// Short Channel ID Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(short_channel_id_encoding)
{
    // Test encoding: block 500000, tx 1234, output 1
    lightning::ShortChannelId scid(500000, 1234, 1);

    BOOST_CHECK_EQUAL(scid.GetBlockHeight(), 500000U);
    BOOST_CHECK_EQUAL(scid.GetTxIndex(), 1234U);
    BOOST_CHECK_EQUAL(scid.GetOutputIndex(), 1U);

    // Test round-trip
    uint64_t encoded = scid.id;
    lightning::ShortChannelId decoded(encoded);
    BOOST_CHECK_EQUAL(decoded.GetBlockHeight(), 500000U);
    BOOST_CHECK_EQUAL(decoded.GetTxIndex(), 1234U);
    BOOST_CHECK_EQUAL(decoded.GetOutputIndex(), 1U);
}

BOOST_AUTO_TEST_CASE(short_channel_id_string)
{
    lightning::ShortChannelId scid(500000, 1234, 1);
    std::string str = scid.ToString();

    // Format should be "blockxTxxOutput" per Lightning Network spec
    BOOST_CHECK(!str.empty());
    BOOST_CHECK(str.find('x') != std::string::npos);
}

// ============================================================================
// Channel Key Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(channel_key_derivation)
{
    auto seed = TestSeed();

    lightning::ChannelKeyManager km1;
    BOOST_CHECK(km1.Initialize(seed, 0));

    lightning::ChannelKeyManager km2;
    BOOST_CHECK(km2.Initialize(seed, 1));

    // Different channel indices should produce different keys
    auto bp1 = km1.GetBasepoints();
    auto bp2 = km2.GetBasepoints();

    BOOST_CHECK(bp1.funding != bp2.funding);
    BOOST_CHECK(bp1.revocation != bp2.revocation);
    BOOST_CHECK(bp1.payment != bp2.payment);
    BOOST_CHECK(bp1.delayed_payment != bp2.delayed_payment);
    BOOST_CHECK(bp1.htlc != bp2.htlc);
}

BOOST_AUTO_TEST_CASE(per_commitment_point_derivation)
{
    auto seed = TestSeed();

    lightning::ChannelKeyManager km;
    BOOST_CHECK(km.Initialize(seed, 0));

    // Get per-commitment points for different indices
    auto point0 = km.GetPerCommitmentPoint(0);
    auto point1 = km.GetPerCommitmentPoint(1);
    auto point2 = km.GetPerCommitmentPoint(2);

    // All should be different
    BOOST_CHECK(point0 != point1);
    BOOST_CHECK(point1 != point2);
    BOOST_CHECK(point0 != point2);

    // Same index should give same point
    auto point0_again = km.GetPerCommitmentPoint(0);
    BOOST_CHECK(point0 == point0_again);
}

BOOST_AUTO_TEST_CASE(per_commitment_secret_derivation)
{
    auto seed = TestSeed();

    lightning::ChannelKeyManager km;
    BOOST_CHECK(km.Initialize(seed, 0));

    // Get secrets
    auto secret0 = km.GetPerCommitmentSecret(0);
    auto secret1 = km.GetPerCommitmentSecret(1);

    BOOST_CHECK(secret0 != secret1);
    BOOST_CHECK(!secret0.IsNull());
    BOOST_CHECK(!secret1.IsNull());
}

// ============================================================================
// HTLC Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(htlc_creation)
{
    lightning::HTLC htlc;
    htlc.id = 1;
    htlc.amount_mint = 1000000;  // 1 INT in milli-INT
    htlc.payment_hash = RandomHash();
    htlc.cltv_expiry = 500100;
    htlc.direction = lightning::HtlcDirection::OFFERED;
    htlc.state = lightning::HtlcState::LOCAL_PROPOSED;

    BOOST_CHECK_EQUAL(htlc.id, 1ULL);
    BOOST_CHECK_EQUAL(htlc.amount_mint, 1000000);
    BOOST_CHECK(!htlc.payment_hash.IsNull());
    BOOST_CHECK_EQUAL(htlc.cltv_expiry, 500100U);
    BOOST_CHECK(htlc.direction == lightning::HtlcDirection::OFFERED);
    BOOST_CHECK(htlc.state == lightning::HtlcState::LOCAL_PROPOSED);
}

BOOST_AUTO_TEST_CASE(htlc_manager_add_remove)
{
    lightning::HtlcManager manager;

    // Generate preimage and compute payment hash
    uint256 preimage1 = lightning::HtlcScriptBuilder::GeneratePreimage();
    uint256 hash1 = lightning::HtlcScriptBuilder::ComputePaymentHash(preimage1);
    uint256 hash2 = RandomHash();  // Second one will be failed, no preimage needed

    // Add HTLCs
    auto id1 = manager.AddOutgoingHtlc(1000000, hash1, 500100);
    auto id2 = manager.AddOutgoingHtlc(2000000, hash2, 500200);

    BOOST_CHECK(id1.has_value());
    BOOST_CHECK(id2.has_value());
    BOOST_CHECK(*id1 != *id2);

    // Check counts
    BOOST_CHECK_EQUAL(manager.GetPendingCount(), 2U);

    // Fulfill one with the correct preimage
    BOOST_CHECK(manager.FulfillHtlc(*id1, preimage1));
    BOOST_CHECK_EQUAL(manager.GetPendingCount(), 1U);

    // Fail the other
    BOOST_CHECK(manager.FailHtlc(*id2, {}));
    BOOST_CHECK_EQUAL(manager.GetPendingCount(), 0U);
}

// ============================================================================
// Channel Config Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(channel_config_defaults)
{
    lightning::ChannelConfig config;

    // Check defaults are reasonable
    BOOST_CHECK(config.dust_limit_mint > 0);
    BOOST_CHECK(config.channel_reserve_mint >= 0);
    BOOST_CHECK(config.to_self_delay > 0);
    BOOST_CHECK(config.max_accepted_htlcs > 0);
    BOOST_CHECK(config.max_accepted_htlcs <= 483);  // BOLT limit
}

// ============================================================================
// Channel State Machine Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(channel_initialization)
{
    auto seed = TestSeed();
    lightning::ChannelConfig config;
    config.dust_limit_mint = 546;
    config.channel_reserve_mint = 10000;
    config.to_self_delay = 144;
    config.max_accepted_htlcs = 30;

    lightning::Channel channel;

    // Initialize as opener
    auto result = channel.InitializeAsOpener(seed, 0, config, 10000000, 0);
    BOOST_CHECK(result == lightning::ChannelResult::OK);
    BOOST_CHECK(channel.GetState() == lightning::ChannelState::INIT_SENT);
    BOOST_CHECK(channel.IsOpener());
}

BOOST_AUTO_TEST_CASE(channel_id_from_outpoint)
{
    COutPoint outpoint;
    outpoint.hash = RandomHash();
    outpoint.n = 0;

    auto channel_id = lightning::ChannelId::FromFundingOutpoint(outpoint);
    BOOST_CHECK(!channel_id.IsNull());

    // Same outpoint should produce same ID
    auto channel_id2 = lightning::ChannelId::FromFundingOutpoint(outpoint);
    BOOST_CHECK(channel_id == channel_id2);

    // Different outpoint should produce different ID
    COutPoint outpoint2;
    outpoint2.hash = RandomHash();
    outpoint2.n = 1;
    auto channel_id3 = lightning::ChannelId::FromFundingOutpoint(outpoint2);
    BOOST_CHECK(channel_id != channel_id3);
}

BOOST_AUTO_TEST_CASE(temporary_channel_id)
{
    auto temp_id1 = lightning::ChannelId::GenerateTemporary();
    auto temp_id2 = lightning::ChannelId::GenerateTemporary();

    BOOST_CHECK(!temp_id1.IsNull());
    BOOST_CHECK(!temp_id2.IsNull());
    BOOST_CHECK(temp_id1 != temp_id2);
}

// ============================================================================
// Commitment Transaction Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(commitment_number_obscuring)
{
    auto seed1 = TestSeed();
    auto seed2 = TestSeed();

    lightning::ChannelKeyManager km1, km2;
    km1.Initialize(seed1, 0);
    km2.Initialize(seed2, 0);

    auto bp1 = km1.GetBasepoints();
    auto bp2 = km2.GetBasepoints();

    // Compute obscuring factor
    uint64_t obscured = lightning::LightningKeyDerivation::ComputeCommitmentObscuringFactor(
        bp1.payment, bp2.payment);

    BOOST_CHECK(obscured != 0);

    // Should be deterministic
    uint64_t obscured2 = lightning::LightningKeyDerivation::ComputeCommitmentObscuringFactor(
        bp1.payment, bp2.payment);
    BOOST_CHECK_EQUAL(obscured, obscured2);

    // Order matters
    uint64_t obscured_reverse = lightning::LightningKeyDerivation::ComputeCommitmentObscuringFactor(
        bp2.payment, bp1.payment);
    BOOST_CHECK(obscured != obscured_reverse);
}

// ============================================================================
// Invoice Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(invoice_creation)
{
    uint256 payment_hash = RandomHash();

    auto invoice = lightning::Invoice::Create(
        lightning::InvoiceNetwork::MAINNET,
        payment_hash,
        "Test payment",
        1000000,  // 1 INT in milli-INT
        lightning::InvoiceExpiry{3600});

    BOOST_CHECK(invoice.GetPaymentHash() == payment_hash);
    BOOST_CHECK_EQUAL(invoice.GetDescription(), "Test payment");
    BOOST_CHECK(invoice.GetAmountMint().has_value());
    BOOST_CHECK_EQUAL(*invoice.GetAmountMint(), 1000000);
    BOOST_CHECK_EQUAL(invoice.GetExpiry(), 3600U);
    BOOST_CHECK(!invoice.IsExpired());
}

BOOST_AUTO_TEST_CASE(invoice_amount_formatting)
{
    // Test amount formatting
    std::string formatted = lightning::Invoice::FormatAmount(1000000000);  // 100 INT
    BOOST_CHECK(!formatted.empty());

    // Test parsing
    auto parsed = lightning::Invoice::ParseAmount("100");
    BOOST_CHECK(parsed.has_value());
}

// ============================================================================
// Onion Routing Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(hop_payload_serialization)
{
    lightning::HopPayload payload;
    payload.amt_to_forward = 1000000;
    payload.outgoing_cltv_value = 500100;
    payload.short_channel_id = lightning::ShortChannelId(500000, 100, 0);

    auto serialized = payload.Serialize();
    BOOST_CHECK(!serialized.empty());

    auto deserialized = lightning::HopPayload::Deserialize(serialized);
    BOOST_CHECK(deserialized.has_value());
    BOOST_CHECK_EQUAL(deserialized->amt_to_forward, 1000000);
    BOOST_CHECK_EQUAL(deserialized->outgoing_cltv_value, 500100U);
    BOOST_CHECK(deserialized->short_channel_id.has_value());
    BOOST_CHECK_EQUAL(deserialized->short_channel_id->id, payload.short_channel_id->id);
}

BOOST_AUTO_TEST_CASE(payment_route_validation)
{
    lightning::PaymentRoute route;

    // Empty route is invalid
    BOOST_CHECK(!route.IsValid());

    // Add hops
    for (int i = 0; i < 5; ++i) {
        lightning::RouteHop hop;
        hop.short_channel_id = lightning::ShortChannelId(500000 + i, 100, 0);
        hop.fee_mint = 1000;
        hop.cltv_expiry_delta = 40;
        route.hops.push_back(hop);
    }

    route.total_amount_mint = 1000000;
    route.total_fees_mint = 5000;
    route.total_cltv_expiry = 200;

    BOOST_CHECK(route.IsValid());

    // Too many hops
    for (int i = 0; i < 20; ++i) {
        lightning::RouteHop hop;
        route.hops.push_back(hop);
    }
    BOOST_CHECK(!route.IsValid());  // Exceeds MAX_HOPS
}

// ============================================================================
// Router Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(channel_policy_fee_calculation)
{
    lightning::ChannelPolicy policy;
    policy.base_fee_mint = 1000;      // 1 INT base fee
    policy.fee_rate_ppm = 100;        // 0.01% proportional

    // Calculate fee for 1M mint (100 INT)
    CAmount fee = policy.CalculateFee(1000000);

    // Expected: 1000 + (1000000 * 100 / 1000000) = 1000 + 100 = 1100
    BOOST_CHECK_EQUAL(fee, 1100);
}

BOOST_AUTO_TEST_CASE(channel_policy_routing_check)
{
    lightning::ChannelPolicy policy;
    policy.disabled = false;
    policy.htlc_minimum_mint = 1000;
    policy.htlc_maximum_mint = 10000000;

    // Within limits
    BOOST_CHECK(policy.CanRoute(5000));
    BOOST_CHECK(policy.CanRoute(1000));
    BOOST_CHECK(policy.CanRoute(10000000));

    // Below minimum
    BOOST_CHECK(!policy.CanRoute(500));

    // Above maximum
    BOOST_CHECK(!policy.CanRoute(20000000));

    // Disabled channel
    policy.disabled = true;
    BOOST_CHECK(!policy.CanRoute(5000));
}

// ============================================================================
// Watchtower Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(watchtower_client_initialization)
{
    lightning::WatchtowerClient client;
    lightning::WatchtowerClientConfig config;
    config.max_states_per_channel = 100;
    config.auto_broadcast = true;

    BOOST_CHECK(client.Initialize(config));
    BOOST_CHECK_EQUAL(client.GetMonitoredChannelCount(), 0U);
    BOOST_CHECK_EQUAL(client.GetTotalStateCount(), 0U);

    client.Shutdown();
}

BOOST_AUTO_TEST_CASE(watchtower_channel_registration)
{
    lightning::WatchtowerClient client;
    lightning::WatchtowerClientConfig config;
    client.Initialize(config);

    auto seed = TestSeed();
    lightning::ChannelKeyManager km;
    km.Initialize(seed, 0);

    auto channel_id = lightning::ChannelId::GenerateTemporary();
    auto basepoints = km.GetBasepoints();

    CScript penalty_script;
    penalty_script << OP_TRUE;

    BOOST_CHECK(client.RegisterChannel(channel_id, basepoints, basepoints, penalty_script));
    BOOST_CHECK_EQUAL(client.GetMonitoredChannelCount(), 1U);

    // Can't register same channel twice
    BOOST_CHECK(!client.RegisterChannel(channel_id, basepoints, basepoints, penalty_script));

    // Unregister
    client.UnregisterChannel(channel_id);
    BOOST_CHECK_EQUAL(client.GetMonitoredChannelCount(), 0U);

    client.Shutdown();
}

BOOST_AUTO_TEST_CASE(watchtower_txid_hint)
{
    std::vector<CTxIn> vin;
    std::vector<CTxOut> vout;
    vin.emplace_back(COutPoint(RandomHash(), 0), CScript());
    vout.emplace_back(1000000, CScript() << OP_TRUE);

    CTransaction tx(std::move(vin), std::move(vout), 2, 0);
    auto hint = lightning::WatchtowerState::ComputeTxidHint(tx);

    BOOST_CHECK_EQUAL(hint.size(), 16U);

    // Same tx should produce same hint
    auto hint2 = lightning::WatchtowerState::ComputeTxidHint(tx);
    BOOST_CHECK(hint == hint2);
}

// ============================================================================
// Message Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(message_type_names)
{
    BOOST_CHECK_EQUAL(
        lightning::MessageCodec::GetMessageTypeName(lightning::MessageType::INIT),
        "init");
    BOOST_CHECK_EQUAL(
        lightning::MessageCodec::GetMessageTypeName(lightning::MessageType::OPEN_CHANNEL),
        "open_channel");
    BOOST_CHECK_EQUAL(
        lightning::MessageCodec::GetMessageTypeName(lightning::MessageType::COMMITMENT_SIGNED),
        "commitment_signed");
    BOOST_CHECK_EQUAL(
        lightning::MessageCodec::GetMessageTypeName(lightning::MessageType::UPDATE_ADD_HTLC),
        "update_add_htlc");
}

// ============================================================================
// Feature Bits Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(feature_bits_operations)
{
    uint64_t features = 0;

    // Set optional feature
    lightning::FeatureBits::SetOptional(features, lightning::FeatureBits::OPTION_DATA_LOSS_PROTECT);
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::OPTION_DATA_LOSS_PROTECT));
    BOOST_CHECK(!lightning::FeatureBits::IsCompulsory(features, lightning::FeatureBits::OPTION_DATA_LOSS_PROTECT));

    // Set compulsory feature
    lightning::FeatureBits::SetCompulsory(features, lightning::FeatureBits::VAR_ONION_OPTIN);
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::VAR_ONION_OPTIN));
    BOOST_CHECK(lightning::FeatureBits::IsCompulsory(features, lightning::FeatureBits::VAR_ONION_OPTIN));
}

BOOST_AUTO_TEST_CASE(default_features)
{
    uint64_t features = lightning::FeatureBits::GetDefaultFeatures();

    // Should have basic features (bit positions < 64)
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::OPTION_DATA_LOSS_PROTECT + 1));  // Optional
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::OPTION_STATIC_REMOTEKEY + 1));  // Optional
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::PAYMENT_SECRET + 1));  // Optional
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::BASIC_MPP + 1));  // Optional

    // Note: OPTION_POST_QUANTUM and OPTION_KYBER_TRANSPORT have bit positions >= 64,
    // which exceeds uint64_t capacity. These features require extended feature handling.
}

// ============================================================================
// Channel Manager Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(channel_manager_create_channel)
{
    lightning::ChannelManager manager;
    auto seed = TestSeed();

    lightning::ChannelConfig config;
    config.dust_limit_mint = 546;
    config.channel_reserve_mint = 10000;

    auto channel = manager.CreateChannel(seed, config, 10000000, 0);
    BOOST_CHECK(channel != nullptr);

    auto channels = manager.GetAllChannels();
    BOOST_CHECK_EQUAL(channels.size(), 1U);

    // Can retrieve by temp ID
    auto temp_id = channel->GetTempChannelId();
    auto retrieved = manager.GetChannel(temp_id);
    BOOST_CHECK(retrieved != nullptr);
}

// ============================================================================
// Invoice Data Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(invoice_data_serialization)
{
    lightning::InvoiceData inv;
    inv.payment_hash = RandomHash();
    inv.payment_secret = RandomHash();
    inv.amount_mint = 1000000;
    inv.description = "Test invoice";
    inv.created_time = 1700000000;
    inv.expiry = 3600;
    inv.status = lightning::InvoiceData::Status::UNPAID;

    auto serialized = inv.Serialize();
    BOOST_CHECK(!serialized.empty());

    auto deserialized = lightning::InvoiceData::Deserialize(serialized);
    BOOST_CHECK(deserialized.has_value());
    BOOST_CHECK(deserialized->payment_hash == inv.payment_hash);
    BOOST_CHECK_EQUAL(deserialized->amount_mint, inv.amount_mint);
    BOOST_CHECK_EQUAL(deserialized->description, inv.description);
    BOOST_CHECK(deserialized->status == lightning::InvoiceData::Status::UNPAID);
}

// ============================================================================
// Payment Data Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(payment_data_serialization)
{
    lightning::PaymentData payment;
    payment.payment_hash = RandomHash();
    payment.amount_mint = 5000000;
    payment.fees_mint = 1000;
    payment.status = lightning::PaymentData::Status::SUCCEEDED;
    payment.destination = "testnode123";
    payment.description = "Test payment";
    payment.created_time = 1700000000;
    payment.settled_time = 1700000010;

    auto serialized = payment.Serialize();
    BOOST_CHECK(!serialized.empty());

    auto deserialized = lightning::PaymentData::Deserialize(serialized);
    BOOST_CHECK(deserialized.has_value());
    BOOST_CHECK(deserialized->payment_hash == payment.payment_hash);
    BOOST_CHECK_EQUAL(deserialized->amount_mint, payment.amount_mint);
    BOOST_CHECK(deserialized->status == lightning::PaymentData::Status::SUCCEEDED);
}

// ============================================================================
// Lightning Node Config Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(lightning_node_config_defaults)
{
    lightning::LightningNodeConfig config;

    // Check reasonable defaults
    BOOST_CHECK_EQUAL(config.listen_port, 9735U);
    BOOST_CHECK(config.min_channel_size > 0);
    BOOST_CHECK(config.max_channel_size > config.min_channel_size);
    BOOST_CHECK(config.to_self_delay > 0);
    BOOST_CHECK(config.max_accepted_htlcs > 0);
    BOOST_CHECK(config.max_accepted_htlcs <= 483);
}

// ============================================================================
// Route Score Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(route_score_params)
{
    lightning::RouteScoreParams params;

    // Defaults should be reasonable
    BOOST_CHECK(params.fee_weight > 0);
    BOOST_CHECK(params.cltv_weight >= 0);
    BOOST_CHECK(params.capacity_weight >= 0);
    BOOST_CHECK(params.max_total_cltv > 0);
}

// ============================================================================
// BOLT #5 - Chain Monitor Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(chain_deadline_urgency)
{
    lightning::ChainDeadline deadline;
    deadline.deadline_height = 1000;

    // Test urgency levels at different heights
    BOOST_CHECK(deadline.GetUrgency(994) == lightning::DeadlineUrgency::HIGH);      // 6 blocks
    BOOST_CHECK(deadline.GetUrgency(997) == lightning::DeadlineUrgency::CRITICAL);  // 3 blocks
    BOOST_CHECK(deadline.GetUrgency(900) == lightning::DeadlineUrgency::MEDIUM);    // 100 blocks
    BOOST_CHECK(deadline.GetUrgency(800) == lightning::DeadlineUrgency::LOW);       // 200 blocks
}

BOOST_AUTO_TEST_CASE(chain_deadline_blocks_remaining)
{
    lightning::ChainDeadline deadline;
    deadline.deadline_height = 1000;

    BOOST_CHECK_EQUAL(deadline.GetBlocksRemaining(990), 10);
    BOOST_CHECK_EQUAL(deadline.GetBlocksRemaining(1000), 0);
    BOOST_CHECK_EQUAL(deadline.GetBlocksRemaining(1001), 0);  // Past deadline
}

BOOST_AUTO_TEST_CASE(anchor_cpfp_fee_calculation)
{
    // Test child fee calculation for CPFP
    size_t parent_size = 500;
    CAmount parent_fee = 500;   // 1 sat/vB
    size_t child_size = 150;
    CAmount target_feerate = 10;  // 10 sat/vB

    CAmount child_fee = lightning::AnchorCpfpBuilder::CalculateChildFee(
        parent_size, parent_fee, child_size, target_feerate);

    // Package fee should be (500 + 150) * 10 = 6500
    // Child fee = 6500 - 500 = 6000
    BOOST_CHECK_EQUAL(child_fee, 6000);
}

BOOST_AUTO_TEST_CASE(chain_monitor_deadline_tracking)
{
    lightning::ChainMonitor monitor;

    lightning::ChainDeadline deadline1;
    deadline1.type = lightning::DeadlineType::HTLC_TIMEOUT;
    deadline1.channel_id = lightning::ChannelId(RandomHash());
    deadline1.txid = RandomHash();
    deadline1.vout = 0;
    deadline1.deadline_height = 1000;
    deadline1.amount = 50000;

    monitor.AddDeadline(deadline1);

    auto pending = monitor.GetPendingDeadlines();
    BOOST_CHECK_EQUAL(pending.size(), 1U);
    BOOST_CHECK(pending[0].txid == deadline1.txid);

    // Remove the deadline
    monitor.RemoveDeadline(deadline1.channel_id, deadline1.txid, deadline1.vout);
    pending = monitor.GetPendingDeadlines();
    BOOST_CHECK(pending.empty());
}

BOOST_AUTO_TEST_CASE(dust_limit_calculation)
{
    CScript simple_script;
    simple_script << OP_DUP << OP_HASH160;

    CAmount dust = lightning::GetDustLimit(simple_script);
    BOOST_CHECK(dust > 0);
    BOOST_CHECK(dust >= 5000);  // INTcoin has higher dust with Dilithium5
}

BOOST_AUTO_TEST_CASE(htlc_vsize_estimates)
{
    size_t timeout_vsize = lightning::EstimateHtlcTimeoutVsize();
    size_t success_vsize = lightning::EstimateHtlcSuccessVsize();

    // Both should be reasonable sizes for Dilithium5 (4627 byte signatures)
    BOOST_CHECK(timeout_vsize > 100);
    BOOST_CHECK(timeout_vsize <= 6000);  // Dilithium5 makes these larger
    BOOST_CHECK(success_vsize > 100);
    BOOST_CHECK(success_vsize >= timeout_vsize);  // Success has preimage
}

// ============================================================================
// BOLT #10 - DNS Bootstrap Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(dns_bootstrap_network_prefix)
{
    BOOST_CHECK_EQUAL(lightning::GetNetworkPrefix(lightning::LightningNetwork::MAINNET), "ln");
    BOOST_CHECK_EQUAL(lightning::GetNetworkPrefix(lightning::LightningNetwork::TESTNET), "lntest");
    BOOST_CHECK_EQUAL(lightning::GetNetworkPrefix(lightning::LightningNetwork::SIGNET), "lnsig");
}

BOOST_AUTO_TEST_CASE(dns_bootstrap_parse_network)
{
    auto mainnet = lightning::ParseNetworkPrefix("ln");
    BOOST_CHECK(mainnet.has_value());
    BOOST_CHECK(*mainnet == lightning::LightningNetwork::MAINNET);

    auto testnet = lightning::ParseNetworkPrefix("lntest");
    BOOST_CHECK(testnet.has_value());
    BOOST_CHECK(*testnet == lightning::LightningNetwork::TESTNET);

    auto invalid = lightning::ParseNetworkPrefix("invalid");
    BOOST_CHECK(!invalid.has_value());
}

BOOST_AUTO_TEST_CASE(tor_v3_address_validation)
{
    // Valid Tor v3 address (56 chars base32 + .onion)
    std::string valid = "x6sdsy7vfr2fllvsv44izjamzdnl6vxqx4l3gopye6rgirny6kb3hrqd.onion";
    BOOST_CHECK(lightning::IsValidTorV3Address(valid));

    // Invalid addresses
    BOOST_CHECK(!lightning::IsValidTorV3Address("short.onion"));
    BOOST_CHECK(!lightning::IsValidTorV3Address("notanonion"));
}

BOOST_AUTO_TEST_CASE(dns_default_seeds)
{
    auto mainnet_seeds = lightning::GetDefaultLNDNSSeeds(
        lightning::LightningNetwork::MAINNET);
    BOOST_CHECK(!mainnet_seeds.empty());

    auto testnet_seeds = lightning::GetDefaultLNDNSSeeds(
        lightning::LightningNetwork::TESTNET);
    BOOST_CHECK(!testnet_seeds.empty());

    // Regtest has no seeds
    auto regtest_seeds = lightning::GetDefaultLNDNSSeeds(
        lightning::LightningNetwork::REGTEST);
    BOOST_CHECK(regtest_seeds.empty());
}

BOOST_AUTO_TEST_CASE(node_address_codec_ipv4)
{
    lightning::LNNodeAddress addr;
    addr.type = lightning::LNAddressType::IPV4;
    addr.address = "192.168.1.1";
    addr.port = 9735;

    auto encoded = lightning::NodeAddressCodec::Encode(addr);
    BOOST_CHECK_EQUAL(encoded[0], 1);  // Type byte for IPv4
    BOOST_CHECK_EQUAL(encoded.size(), 7U);  // type + 4 bytes IP + 2 bytes port

    size_t offset = 0;
    auto decoded = lightning::NodeAddressCodec::Decode(encoded, offset);
    BOOST_CHECK(decoded.has_value());
    BOOST_CHECK(decoded->type == lightning::LNAddressType::IPV4);
    BOOST_CHECK_EQUAL(decoded->port, 9735U);
}

// ============================================================================
// BOLT #12 - Offers Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(offer_creation)
{
    wallet::CKey key;
    key.MakeNewKey();

    auto offer = lightning::Offer::CreateSendInvoice(
        key,
        "Test payment for coffee",
        10000000,  // 1 INT
        "INT");

    BOOST_CHECK(!offer.GetOfferId().IsNull());
    BOOST_CHECK_EQUAL(offer.GetDescription(), "Test payment for coffee");
    BOOST_CHECK(offer.GetAmountMint().has_value());
    BOOST_CHECK_EQUAL(*offer.GetAmountMint(), 10000000);
    BOOST_CHECK_EQUAL(offer.GetCurrency(), "INT");
}

BOOST_AUTO_TEST_CASE(offer_encoding_roundtrip)
{
    wallet::CKey key;
    key.MakeNewKey();

    auto original = lightning::Offer::CreateSendInvoice(
        key, "Test offer", 50000, "INT");

    std::string encoded = original.Encode();
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 4) == "lno1");  // Offer prefix

    auto decoded = lightning::Offer::Decode(encoded);
    BOOST_CHECK(decoded.has_value());
    BOOST_CHECK_EQUAL(decoded->GetDescription(), "Test offer");
}

BOOST_AUTO_TEST_CASE(offer_expiry)
{
    wallet::CKey key;
    key.MakeNewKey();

    auto offer = lightning::Offer::CreateSendInvoice(key, "Expiring offer");
    offer.SetAbsoluteExpiry(1);  // Expired in 1970

    BOOST_CHECK(offer.IsExpired());

    auto offer2 = lightning::Offer::CreateSendInvoice(key, "Future offer");
    offer2.SetAbsoluteExpiry(9999999999);  // Far future

    BOOST_CHECK(!offer2.IsExpired());
}

BOOST_AUTO_TEST_CASE(recurrence_config)
{
    lightning::Recurrence rec;
    rec.interval = lightning::RecurrenceInterval::MONTHS;
    rec.period = 1;
    rec.start = 1700000000;
    rec.limit = 12;

    // Should get next payment times
    auto time0 = rec.GetNextPaymentTime(0);
    BOOST_CHECK(time0.has_value());
    BOOST_CHECK_EQUAL(*time0, 1700000000U);

    auto time1 = rec.GetNextPaymentTime(1);
    BOOST_CHECK(time1.has_value());
    BOOST_CHECK(*time1 > *time0);

    // After limit, should return nullopt
    auto time12 = rec.GetNextPaymentTime(12);
    BOOST_CHECK(!time12.has_value());
}

BOOST_AUTO_TEST_CASE(invoice_request_creation)
{
    wallet::CKey payee_key;
    payee_key.MakeNewKey();

    wallet::CKey payer_key;
    payer_key.MakeNewKey();

    auto offer = lightning::Offer::CreateSendInvoice(
        payee_key, "Test offer", 100000);

    auto request = lightning::InvoiceRequest::Create(
        offer, payer_key, 100000);

    BOOST_CHECK(request.GetOfferId() == offer.GetOfferId());
    BOOST_CHECK(request.GetPayerId().IsValid());
    BOOST_CHECK(request.GetAmountMint().has_value());
}

BOOST_AUTO_TEST_CASE(bolt12_invoice_creation)
{
    wallet::CKey key;
    key.MakeNewKey();

    wallet::CKey payer_key;
    payer_key.MakeNewKey();

    auto offer = lightning::Offer::CreateSendInvoice(key, "Test", 100000);
    auto request = lightning::InvoiceRequest::Create(offer, payer_key, 100000);

    uint256 payment_hash = RandomHash();
    uint64_t created_at = 1700000000;

    auto invoice = lightning::Bolt12Invoice::Create(
        request, key, payment_hash, created_at);

    BOOST_CHECK(invoice.GetPaymentHash() == payment_hash);
    BOOST_CHECK_EQUAL(invoice.GetAmountMint(), 100000);
    BOOST_CHECK_EQUAL(invoice.GetCreatedAt(), created_at);
    BOOST_CHECK(!invoice.GetPaymentSecret().IsNull());
}

BOOST_AUTO_TEST_CASE(blinded_path_creation)
{
    wallet::CKey node1_key, node2_key;
    node1_key.MakeNewKey();
    node2_key.MakeNewKey();

    std::vector<wallet::CPubKey> path = {
        node1_key.GetPubKey(),
        node2_key.GetPubKey()
    };

    std::vector<uint8_t> session_key(32);
    GetRandomBytes(session_key.data(), session_key.size());

    auto blinded = lightning::BlindedPath::Create(path, session_key);

    BOOST_CHECK(blinded.IsValid());
    BOOST_CHECK_EQUAL(blinded.GetHopCount(), 2U);
    BOOST_CHECK(blinded.introduction_node_id == node1_key.GetPubKey());
}

// ============================================================================
// BOLT #7 - Gossip Sync Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(gossip_timestamp_filter_serialization)
{
    lightning::GossipTimestampFilterMessage msg;
    std::fill(msg.chain_hash.begin(), msg.chain_hash.end(), 0xAB);
    msg.first_timestamp = 1700000000;
    msg.timestamp_range = 86400;

    auto serialized = msg.Serialize();
    BOOST_CHECK_EQUAL(serialized.size(), 40U);  // 32 + 4 + 4

    lightning::GossipTimestampFilterMessage decoded;
    BOOST_CHECK(decoded.Deserialize(serialized));
    BOOST_CHECK(decoded.chain_hash == msg.chain_hash);
    BOOST_CHECK_EQUAL(decoded.first_timestamp, 1700000000U);
    BOOST_CHECK_EQUAL(decoded.timestamp_range, 86400U);
}

BOOST_AUTO_TEST_CASE(query_channel_range_serialization)
{
    lightning::QueryChannelRangeMessage msg;
    std::fill(msg.chain_hash.begin(), msg.chain_hash.end(), 0xCD);
    msg.first_blocknum = 500000;
    msg.number_of_blocks = 1000;
    msg.query_option_flags = lightning::QueryFlags::WANT_TIMESTAMPS;

    auto serialized = msg.Serialize();
    BOOST_CHECK(serialized.size() >= 40U);

    lightning::QueryChannelRangeMessage decoded;
    BOOST_CHECK(decoded.Deserialize(serialized));
    BOOST_CHECK_EQUAL(decoded.first_blocknum, 500000U);
    BOOST_CHECK_EQUAL(decoded.number_of_blocks, 1000U);
}

BOOST_AUTO_TEST_CASE(scid_encoding_compression)
{
    std::vector<lightning::ShortChannelId> scids;
    for (int i = 0; i < 100; ++i) {
        scids.emplace_back(500000 + i, i, 0);
    }

    auto encoded = lightning::EncodeShortChannelIds(scids, true);
    BOOST_CHECK(!encoded.empty());

    // Compressed should be smaller than raw (800 bytes for 100 SCIDs)
    BOOST_CHECK(encoded.size() < 800U);

    auto decoded = lightning::DecodeShortChannelIds(encoded);
    BOOST_CHECK_EQUAL(decoded.size(), 100U);
    BOOST_CHECK(decoded[0] == scids[0]);
    BOOST_CHECK(decoded[99] == scids[99]);
}

BOOST_AUTO_TEST_CASE(gossip_sync_manager_peer_registration)
{
    lightning::NetworkGraph graph;
    uint256 chain_hash;
    std::fill(chain_hash.begin(), chain_hash.end(), 0x01);

    lightning::GossipSyncManager manager(graph, chain_hash);

    manager.RegisterPeer(1);
    manager.RegisterPeer(2);

    auto peers = manager.GetPeers();
    BOOST_CHECK_EQUAL(peers.size(), 2U);

    auto state = manager.GetPeerState(1);
    BOOST_CHECK(state.has_value());
    BOOST_CHECK_EQUAL(state->peer_id, 1U);
    BOOST_CHECK(!state->initial_sync_complete);

    manager.UnregisterPeer(1);
    peers = manager.GetPeers();
    BOOST_CHECK_EQUAL(peers.size(), 1U);
}

BOOST_AUTO_TEST_CASE(gossip_checksum_calculation)
{
    lightning::ChannelPolicy policy;
    policy.short_channel_id = lightning::ShortChannelId(500000, 1, 0);
    policy.timestamp = 1700000000;
    policy.cltv_expiry_delta = 40;
    policy.htlc_minimum_mint = 1000;
    policy.base_fee_mint = 1000;
    policy.fee_rate_ppm = 1;

    uint32_t checksum = lightning::CalculateGossipChecksum(policy);
    BOOST_CHECK(checksum != 0);

    // Same policy should give same checksum
    uint32_t checksum2 = lightning::CalculateGossipChecksum(policy);
    BOOST_CHECK_EQUAL(checksum, checksum2);

    // Different timestamp should give different checksum
    policy.timestamp = 1700000001;
    uint32_t checksum3 = lightning::CalculateGossipChecksum(policy);
    BOOST_CHECK(checksum3 != checksum);
}

// ============================================================================
// Onion Packet Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(onion_packet_serialization)
{
    // Create a simple onion packet
    lightning::OnionPacket packet;
    packet.version = lightning::ONION_VERSION;
    packet.public_key.resize(32);
    GetRandomBytes(packet.public_key.data(), 32);
    packet.hop_payloads.resize(100);
    GetRandomBytes(packet.hop_payloads.data(), 100);
    GetRandomBytes(packet.hmac.data(), lightning::HMAC_SIZE);

    // Serialize
    auto serialized = packet.Serialize();
    BOOST_CHECK(!serialized.empty());

    // Deserialize
    auto deserialized = lightning::OnionPacket::Deserialize(serialized);
    BOOST_CHECK(deserialized.has_value());
    BOOST_CHECK_EQUAL(deserialized->version, packet.version);
    BOOST_CHECK(deserialized->public_key == packet.public_key);
    BOOST_CHECK(deserialized->hop_payloads == packet.hop_payloads);
    BOOST_CHECK(deserialized->hmac == packet.hmac);
}

BOOST_AUTO_TEST_CASE(onion_builder_session_key)
{
    // Generate multiple session keys
    auto key1 = lightning::OnionBuilder::GenerateSessionKey();
    auto key2 = lightning::OnionBuilder::GenerateSessionKey();

    // Keys should be 32 bytes
    BOOST_CHECK_EQUAL(key1.size(), 32U);
    BOOST_CHECK_EQUAL(key2.size(), 32U);

    // Keys should be different (random)
    BOOST_CHECK(key1 != key2);
}

BOOST_AUTO_TEST_CASE(onion_builder_shared_secret_derivation)
{
    // Generate test keys
    wallet::CKey key;
    key.MakeNewKey();
    wallet::CPubKey pubkey = key.GetPubKey();

    auto session_key = lightning::OnionBuilder::GenerateSessionKey();

    // Derive shared secret
    uint256 secret1 = lightning::OnionBuilder::DeriveSharedSecret(session_key, pubkey);
    BOOST_CHECK(!secret1.IsNull());

    // Same inputs should give same secret
    uint256 secret2 = lightning::OnionBuilder::DeriveSharedSecret(session_key, pubkey);
    BOOST_CHECK(secret1 == secret2);

    // Different session key should give different secret
    auto session_key2 = lightning::OnionBuilder::GenerateSessionKey();
    uint256 secret3 = lightning::OnionBuilder::DeriveSharedSecret(session_key2, pubkey);
    BOOST_CHECK(secret1 != secret3);
}

BOOST_AUTO_TEST_CASE(onion_builder_stream_generation)
{
    uint256 shared_secret = RandomHash();

    // Generate stream
    auto stream = lightning::OnionBuilder::GenerateStream(shared_secret, 100);
    BOOST_CHECK_EQUAL(stream.size(), 100U);

    // Same secret should give same stream
    auto stream2 = lightning::OnionBuilder::GenerateStream(shared_secret, 100);
    BOOST_CHECK(stream == stream2);

    // Different length should give different prefix match
    auto stream3 = lightning::OnionBuilder::GenerateStream(shared_secret, 200);
    BOOST_CHECK_EQUAL(stream3.size(), 200U);
    // First 100 bytes should match
    BOOST_CHECK(std::equal(stream.begin(), stream.end(), stream3.begin()));
}

BOOST_AUTO_TEST_CASE(onion_builder_hmac)
{
    uint256 shared_secret = RandomHash();
    std::vector<uint8_t> data(64);
    GetRandomBytes(data.data(), data.size());

    // Compute HMAC
    auto hmac1 = lightning::OnionBuilder::ComputeHMAC(shared_secret, data);
    BOOST_CHECK_EQUAL(hmac1.size(), lightning::HMAC_SIZE);

    // Same inputs should give same HMAC
    auto hmac2 = lightning::OnionBuilder::ComputeHMAC(shared_secret, data);
    BOOST_CHECK(hmac1 == hmac2);

    // Different data should give different HMAC
    data[0] ^= 0xFF;
    auto hmac3 = lightning::OnionBuilder::ComputeHMAC(shared_secret, data);
    BOOST_CHECK(hmac1 != hmac3);
}

BOOST_AUTO_TEST_CASE(onion_builder_key_blinding)
{
    auto ephemeral_key = lightning::OnionBuilder::GenerateSessionKey();
    uint256 shared_secret = RandomHash();

    // Blind the key
    auto blinded = lightning::OnionBuilder::BlindKey(ephemeral_key, shared_secret);
    BOOST_CHECK_EQUAL(blinded.size(), 32U);

    // Blinded key should be different from original
    BOOST_CHECK(blinded != ephemeral_key);

    // Same inputs should give same blinded key
    auto blinded2 = lightning::OnionBuilder::BlindKey(ephemeral_key, shared_secret);
    BOOST_CHECK(blinded == blinded2);
}

BOOST_AUTO_TEST_CASE(keysend_preimage_tlv)
{
    // Create a hop payload
    lightning::HopPayload payload;
    payload.amt_to_forward = 1000000;
    payload.outgoing_cltv_value = 500000;

    // Add keysend preimage
    uint256 preimage = RandomHash();
    payload.AddKeysendPreimage(preimage);

    // TLV records should not be empty
    BOOST_CHECK(!payload.tlv_records.empty());

    // Serialize the payload
    auto serialized = payload.Serialize();
    BOOST_CHECK(!serialized.empty());

    // Deserialize should succeed
    auto deserialized = lightning::HopPayload::Deserialize(serialized);
    BOOST_CHECK(deserialized.has_value());
    BOOST_CHECK_EQUAL(deserialized->amt_to_forward, payload.amt_to_forward);
    BOOST_CHECK_EQUAL(deserialized->outgoing_cltv_value, payload.outgoing_cltv_value);
}

BOOST_AUTO_TEST_CASE(payment_path_construction)
{
    // Create test keys for hops
    wallet::CKey key1, key2, key3;
    key1.MakeNewKey();
    key2.MakeNewKey();
    key3.MakeNewKey();

    // Build a 3-hop route
    std::vector<lightning::RouteHop> hops;

    lightning::RouteHop hop1;
    hop1.pubkey = key1.GetPubKey();
    hop1.short_channel_id = lightning::ShortChannelId(100, 1, 0);
    hop1.fee_mint = 1000;
    hop1.cltv_expiry_delta = 40;
    hops.push_back(hop1);

    lightning::RouteHop hop2;
    hop2.pubkey = key2.GetPubKey();
    hop2.short_channel_id = lightning::ShortChannelId(200, 2, 0);
    hop2.fee_mint = 500;
    hop2.cltv_expiry_delta = 20;
    hops.push_back(hop2);

    lightning::RouteHop hop3;
    hop3.pubkey = key3.GetPubKey();
    hop3.short_channel_id = lightning::ShortChannelId(300, 3, 0);
    hop3.fee_mint = 0;  // Final hop has no fee
    hop3.cltv_expiry_delta = 0;
    hops.push_back(hop3);

    // Build payment path
    lightning::PaymentPath path;
    uint256 payment_hash = RandomHash();
    uint256 payment_secret = RandomHash();

    bool built = path.Build(hops, payment_hash, 500144, payment_secret, 10000000);
    BOOST_CHECK(built);

    // Check onion packet was created
    const auto& onion = path.GetOnionPacket();
    BOOST_CHECK_EQUAL(onion.version, lightning::ONION_VERSION);
    BOOST_CHECK(!onion.public_key.empty());
    BOOST_CHECK(!onion.hop_payloads.empty());

    // Check shared secrets were created (one per hop)
    const auto& secrets = path.GetSharedSecrets();
    BOOST_CHECK_EQUAL(secrets.size(), 3U);

    // Check first hop amount/CLTV calculations
    CAmount first_hop_amount = path.GetFirstHopAmount();
    BOOST_CHECK(first_hop_amount > 10000000);  // Should include fees

    uint32_t first_hop_cltv = path.GetFirstHopCLTV();
    BOOST_CHECK(first_hop_cltv > 500144);  // Should include CLTV deltas
}

BOOST_AUTO_TEST_CASE(payment_path_with_keysend)
{
    // Create test key for single hop
    wallet::CKey key;
    key.MakeNewKey();

    std::vector<lightning::RouteHop> hops;
    lightning::RouteHop hop;
    hop.pubkey = key.GetPubKey();
    hop.short_channel_id = lightning::ShortChannelId(100, 1, 0);
    hop.fee_mint = 0;
    hop.cltv_expiry_delta = 0;
    hops.push_back(hop);

    // Build path with keysend preimage
    lightning::PaymentPath path;
    uint256 payment_hash = RandomHash();
    uint256 payment_secret = RandomHash();
    uint256 keysend_preimage = RandomHash();

    bool built = path.Build(hops, payment_hash, 500100, payment_secret,
                            10000000, keysend_preimage);
    BOOST_CHECK(built);

    // Verify onion packet was created
    const auto& onion = path.GetOnionPacket();
    BOOST_CHECK(!onion.hop_payloads.empty());
}

BOOST_AUTO_TEST_CASE(onion_error_serialization)
{
    lightning::OnionError error;
    error.code = lightning::OnionErrorCode::TEMPORARY_NODE_FAILURE;
    error.data = {0x01, 0x02, 0x03, 0x04};

    auto serialized = error.Serialize();
    BOOST_CHECK(!serialized.empty());

    // Should contain error code (2 bytes) + length (2 bytes) + data
    BOOST_CHECK(serialized.size() >= 8);
}

BOOST_AUTO_TEST_CASE(onion_error_encryption)
{
    lightning::OnionError error;
    error.code = lightning::OnionErrorCode::FEE_INSUFFICIENT;

    // Create shared secrets for encryption
    std::vector<uint256> secrets;
    secrets.push_back(RandomHash());
    secrets.push_back(RandomHash());

    auto encrypted = error.Encrypt(secrets);
    BOOST_CHECK(!encrypted.empty());

    // Encrypted should be larger than serialized
    BOOST_CHECK(encrypted.size() > error.Serialize().size());
}

BOOST_AUTO_TEST_CASE(onion_build_full_route)
{
    // Create keys for a 3-hop route
    wallet::CKey key1, key2, key3;
    key1.MakeNewKey();
    key2.MakeNewKey();
    key3.MakeNewKey();

    // Build payment route
    lightning::PaymentRoute route;
    route.total_amount_mint = 10000000;
    route.total_cltv_expiry = 500100;
    route.total_fees_mint = 1500;

    lightning::RouteHop hop1;
    hop1.pubkey = key1.GetPubKey();
    hop1.short_channel_id = lightning::ShortChannelId(100, 1, 0);
    hop1.fee_mint = 1000;
    hop1.cltv_expiry_delta = 40;
    route.hops.push_back(hop1);

    lightning::RouteHop hop2;
    hop2.pubkey = key2.GetPubKey();
    hop2.short_channel_id = lightning::ShortChannelId(200, 2, 0);
    hop2.fee_mint = 500;
    hop2.cltv_expiry_delta = 20;
    route.hops.push_back(hop2);

    lightning::RouteHop hop3;
    hop3.pubkey = key3.GetPubKey();
    hop3.short_channel_id = lightning::ShortChannelId(300, 3, 0);
    hop3.fee_mint = 0;
    hop3.cltv_expiry_delta = 0;
    route.hops.push_back(hop3);

    // Build onion packet
    uint256 payment_hash = RandomHash();
    auto session_key = lightning::OnionBuilder::GenerateSessionKey();

    auto [packet, secrets] = lightning::OnionBuilder::BuildOnion(
        route, payment_hash, session_key);

    // Verify packet was created
    BOOST_CHECK_EQUAL(packet.version, lightning::ONION_VERSION);
    BOOST_CHECK(!packet.public_key.empty());
    BOOST_CHECK(!packet.hop_payloads.empty());

    // Verify we got secrets for each hop
    BOOST_CHECK_EQUAL(secrets.size(), 3U);
    for (const auto& secret : secrets) {
        BOOST_CHECK(!secret.IsNull());
    }
}

BOOST_AUTO_TEST_SUITE_END()
