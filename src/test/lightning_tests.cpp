// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <lightning/channel.h>
#include <lightning/channeldb.h>
#include <lightning/commitment.h>
#include <lightning/htlc.h>
#include <lightning/invoice.h>
#include <lightning/keys.h>
#include <lightning/messages.h>
#include <lightning/node.h>
#include <lightning/onion.h>
#include <lightning/router.h>
#include <lightning/watchtower.h>
#include <crypto/crypto.h>
#include <crypto/sha3.h>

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

    // Format should be "block:tx:output"
    BOOST_CHECK(!str.empty());
    BOOST_CHECK(str.find(':') != std::string::npos);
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
    htlc.direction = lightning::HTLCDirection::OFFERED;
    htlc.state = lightning::HTLCState::PENDING;

    BOOST_CHECK_EQUAL(htlc.id, 1ULL);
    BOOST_CHECK_EQUAL(htlc.amount_mint, 1000000);
    BOOST_CHECK(!htlc.payment_hash.IsNull());
    BOOST_CHECK_EQUAL(htlc.cltv_expiry, 500100U);
    BOOST_CHECK(htlc.direction == lightning::HTLCDirection::OFFERED);
    BOOST_CHECK(htlc.state == lightning::HTLCState::PENDING);
}

BOOST_AUTO_TEST_CASE(htlc_manager_add_remove)
{
    lightning::HtlcManager manager;

    uint256 hash1 = RandomHash();
    uint256 hash2 = RandomHash();

    // Add HTLCs
    auto id1 = manager.AddOfferedHtlc(1000000, hash1, 500100);
    auto id2 = manager.AddOfferedHtlc(2000000, hash2, 500200);

    BOOST_CHECK(id1.has_value());
    BOOST_CHECK(id2.has_value());
    BOOST_CHECK(*id1 != *id2);

    // Check counts
    BOOST_CHECK_EQUAL(manager.GetPendingHtlcCount(), 2U);

    // Fulfill one
    BOOST_CHECK(manager.FulfillHtlc(*id1, RandomHash()));
    BOOST_CHECK_EQUAL(manager.GetPendingHtlcCount(), 1U);

    // Fail the other
    BOOST_CHECK(manager.FailHtlc(*id2, {}));
    BOOST_CHECK_EQUAL(manager.GetPendingHtlcCount(), 0U);
}

// ============================================================================
// Channel Config Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(channel_config_defaults)
{
    lightning::ChannelConfig config;

    // Check defaults are reasonable
    BOOST_CHECK(config.dust_limit > 0);
    BOOST_CHECK(config.reserve_balance >= 0);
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
    config.dust_limit = 546;
    config.reserve_balance = 10000;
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
    uint64_t obscured = lightning::ComputeCommitmentNumberObscuringFactor(
        bp1.payment, bp2.payment);

    BOOST_CHECK(obscured != 0);

    // Should be deterministic
    uint64_t obscured2 = lightning::ComputeCommitmentNumberObscuringFactor(
        bp1.payment, bp2.payment);
    BOOST_CHECK_EQUAL(obscured, obscured2);

    // Order matters
    uint64_t obscured_reverse = lightning::ComputeCommitmentNumberObscuringFactor(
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
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.vin.emplace_back(COutPoint(RandomHash(), 0), CScript());
    mtx.vout.emplace_back(1000000, CScript() << OP_TRUE);

    CTransaction tx(mtx);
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
        lightning::MessageTypeName(lightning::MessageType::INIT),
        "init");
    BOOST_CHECK_EQUAL(
        lightning::MessageTypeName(lightning::MessageType::OPEN_CHANNEL),
        "open_channel");
    BOOST_CHECK_EQUAL(
        lightning::MessageTypeName(lightning::MessageType::COMMITMENT_SIGNED),
        "commitment_signed");
    BOOST_CHECK_EQUAL(
        lightning::MessageTypeName(lightning::MessageType::UPDATE_ADD_HTLC),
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

    // Should have post-quantum features
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::OPTION_POST_QUANTUM));
    BOOST_CHECK(lightning::FeatureBits::HasFeature(features, lightning::FeatureBits::OPTION_KYBER_TRANSPORT));
}

// ============================================================================
// Channel Manager Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(channel_manager_create_channel)
{
    lightning::ChannelManager manager;
    auto seed = TestSeed();

    lightning::ChannelConfig config;
    config.dust_limit = 546;
    config.reserve_balance = 10000;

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
    payment.fee_mint = 1000;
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

BOOST_AUTO_TEST_SUITE_END()
