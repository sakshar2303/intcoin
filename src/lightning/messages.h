// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_MESSAGES_H
#define INTCOIN_LIGHTNING_MESSAGES_H

#include <lightning/channel.h>
#include <lightning/keys.h>
#include <consensus/amount.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lightning {

/**
 * BOLT #1 message types.
 */
enum class MessageType : uint16_t {
    // Setup & Control (0-31)
    INIT = 16,
    MSG_ERROR = 17,  // Named MSG_ERROR to avoid conflict with system ERROR macro
    WARNING = 1,
    PING = 18,
    PONG = 19,

    // Channel (32-127)
    OPEN_CHANNEL = 32,
    ACCEPT_CHANNEL = 33,
    FUNDING_CREATED = 34,
    FUNDING_SIGNED = 35,
    CHANNEL_READY = 36,        // Formerly funding_locked
    SHUTDOWN = 38,
    CLOSING_SIGNED = 39,

    // Commitment (128-255)
    UPDATE_ADD_HTLC = 128,
    UPDATE_FULFILL_HTLC = 130,
    UPDATE_FAIL_HTLC = 131,
    UPDATE_FAIL_MALFORMED_HTLC = 135,
    COMMITMENT_SIGNED = 132,
    REVOKE_AND_ACK = 133,
    UPDATE_FEE = 134,

    // Channel reestablishment (136)
    CHANNEL_REESTABLISH = 136,

    // Splicing (experimental, per BOLT #2 extension)
    SPLICE_INIT = 80,
    SPLICE_ACK = 82,
    SPLICE_LOCKED = 84,

    // Dual-funding / Interactive-tx (experimental)
    TX_ADD_INPUT = 66,
    TX_ADD_OUTPUT = 67,
    TX_REMOVE_INPUT = 68,
    TX_REMOVE_OUTPUT = 69,
    TX_COMPLETE = 70,
    TX_SIGNATURES = 71,
    TX_INIT_RBF = 72,
    TX_ACK_RBF = 73,
    TX_ABORT = 74,

    // Routing (256+)
    CHANNEL_ANNOUNCEMENT = 256,
    NODE_ANNOUNCEMENT = 257,
    CHANNEL_UPDATE = 258,
    ANNOUNCEMENT_SIGNATURES = 259,
    QUERY_SHORT_CHANNEL_IDS = 261,
    REPLY_SHORT_CHANNEL_IDS_END = 262,
    QUERY_CHANNEL_RANGE = 263,
    REPLY_CHANNEL_RANGE = 264,
    GOSSIP_TIMESTAMP_FILTER = 265,

    // Onion Messages (BOLT #12)
    ONION_MESSAGE = 513,

    // Custom/extension messages (32768+)
    CUSTOM = 32768
};

/**
 * Feature bits per BOLT #9.
 */
enum class FeatureBit : uint16_t {
    // Core features
    OPTION_DATA_LOSS_PROTECT = 0,
    INITIAL_ROUTING_SYNC = 3,
    OPTION_UPFRONT_SHUTDOWN_SCRIPT = 4,
    GOSSIP_QUERIES = 6,
    VAR_ONION_OPTIN = 8,
    GOSSIP_QUERIES_EX = 10,
    OPTION_STATIC_REMOTEKEY = 12,
    PAYMENT_SECRET = 14,
    BASIC_MPP = 16,
    OPTION_SUPPORT_LARGE_CHANNEL = 18,
    OPTION_ANCHORS = 20,
    OPTION_ROUTE_BLINDING = 24,
    OPTION_SHUTDOWN_ANYSEGWIT = 26,
    OPTION_CHANNEL_TYPE = 44,
    OPTION_SCID_ALIAS = 46,
    OPTION_PAYMENT_METADATA = 48,
    OPTION_ZEROCONF = 50,
    OPTION_DUAL_FUND = 28,
    OPTION_SPLICING = 62,
    OPTION_TRAMPOLINE_ROUTING = 56
};

/**
 * Feature flag set.
 */
class Features {
public:
    Features() = default;

    void SetFeature(FeatureBit bit, bool compulsory = false);
    bool HasFeature(FeatureBit bit) const;
    bool HasCompulsory(FeatureBit bit) const;
    bool HasOptional(FeatureBit bit) const;

    /**
     * Check compatibility with another feature set.
     * Returns false if required features are missing.
     */
    bool IsCompatible(const Features& other) const;

    /**
     * Serialize to bytes.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from bytes.
     */
    static Features Deserialize(const std::vector<uint8_t>& data);

    /**
     * Get default features for INTcoin.
     */
    static Features Default();

private:
    std::vector<uint8_t> m_flags;
};

// ============================================================================
// Message Base
// ============================================================================

/**
 * Base class for all Lightning messages.
 */
struct Message {
    virtual ~Message() = default;
    virtual MessageType GetType() const = 0;
    virtual std::vector<uint8_t> Serialize() const = 0;
    virtual bool Deserialize(const std::vector<uint8_t>& data) = 0;
};

// ============================================================================
// Setup & Control Messages
// ============================================================================

/**
 * Init message - sent when connection established.
 */
struct InitMessage : Message {
    Features global_features;
    Features features;
    std::vector<uint8_t> init_tlv;  // TLV extension data

    MessageType GetType() const override { return MessageType::INIT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Error message - report protocol error.
 */
struct ErrorMessage : Message {
    ChannelId channel_id;  // All zeros for connection-level error
    std::string message;

    MessageType GetType() const override { return MessageType::MSG_ERROR; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Warning message - non-fatal warning.
 */
struct WarningMessage : Message {
    ChannelId channel_id;
    std::string message;

    MessageType GetType() const override { return MessageType::WARNING; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Ping message - keepalive/liveness check.
 */
struct PingMessage : Message {
    uint16_t num_pong_bytes{0};
    std::vector<uint8_t> ignored;

    MessageType GetType() const override { return MessageType::PING; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Pong message - response to ping.
 */
struct PongMessage : Message {
    std::vector<uint8_t> ignored;

    MessageType GetType() const override { return MessageType::PONG; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

// ============================================================================
// Channel Messages
// ============================================================================

/**
 * Open channel message.
 */
struct OpenChannelMessage : Message {
    uint256 chain_hash;              // Chain identifier
    ChannelId temporary_channel_id;  // Temporary channel ID
    CAmount funding_mint{0};     // Total channel funding
    CAmount push_mint{0};            // Initial remote balance
    CAmount dust_limit_mint{0};  // Minimum output value
    CAmount max_htlc_value_in_flight_mint{0};
    CAmount channel_reserve_mint{0};
    CAmount htlc_minimum_mint{0};
    uint32_t feerate_per_kw{0};
    uint16_t to_self_delay{0};       // CSV delay for local outputs
    uint16_t max_accepted_htlcs{0};

    // Keys (Dilithium5)
    wallet::CPubKey funding_pubkey;
    wallet::CPubKey revocation_basepoint;
    wallet::CPubKey payment_basepoint;
    wallet::CPubKey delayed_payment_basepoint;
    wallet::CPubKey htlc_basepoint;
    uint256 first_per_commitment_point;

    // Flags
    uint8_t channel_flags{0};  // Bit 0: announce_channel

    // Optional TLV
    std::optional<CScript> upfront_shutdown_script;
    std::vector<uint8_t> channel_type;

    MessageType GetType() const override { return MessageType::OPEN_CHANNEL; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Accept channel message.
 */
struct AcceptChannelMessage : Message {
    ChannelId temporary_channel_id;
    CAmount dust_limit_mint{0};
    CAmount max_htlc_value_in_flight_mint{0};
    CAmount channel_reserve_mint{0};
    CAmount htlc_minimum_mint{0};
    uint32_t minimum_depth{0};
    uint16_t to_self_delay{0};
    uint16_t max_accepted_htlcs{0};

    // Keys
    wallet::CPubKey funding_pubkey;
    wallet::CPubKey revocation_basepoint;
    wallet::CPubKey payment_basepoint;
    wallet::CPubKey delayed_payment_basepoint;
    wallet::CPubKey htlc_basepoint;
    uint256 first_per_commitment_point;

    // Optional TLV
    std::optional<CScript> upfront_shutdown_script;
    std::vector<uint8_t> channel_type;

    MessageType GetType() const override { return MessageType::ACCEPT_CHANNEL; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Funding created message.
 */
struct FundingCreatedMessage : Message {
    ChannelId temporary_channel_id;
    uint256 funding_txid;
    uint16_t funding_output_index{0};
    std::vector<uint8_t> signature;  // Dilithium5 signature

    MessageType GetType() const override { return MessageType::FUNDING_CREATED; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Funding signed message.
 */
struct FundingSignedMessage : Message {
    ChannelId channel_id;
    std::vector<uint8_t> signature;

    MessageType GetType() const override { return MessageType::FUNDING_SIGNED; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Channel ready message (formerly funding_locked).
 */
struct ChannelReadyMessage : Message {
    ChannelId channel_id;
    uint256 second_per_commitment_point;

    // Optional TLV
    std::optional<uint64_t> short_channel_id;

    MessageType GetType() const override { return MessageType::CHANNEL_READY; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Shutdown message.
 */
struct ShutdownMessage : Message {
    ChannelId channel_id;
    CScript scriptpubkey;  // Where to send funds

    MessageType GetType() const override { return MessageType::SHUTDOWN; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Closing signed message.
 */
struct ClosingSignedMessage : Message {
    ChannelId channel_id;
    CAmount fee_mint{0};
    std::vector<uint8_t> signature;

    // Optional TLV
    std::optional<CAmount> min_fee_mint;
    std::optional<CAmount> max_fee_mint;

    MessageType GetType() const override { return MessageType::CLOSING_SIGNED; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

// ============================================================================
// Splicing Messages
// ============================================================================

/**
 * Splice init message - initiates channel splice.
 */
struct SpliceInitMessage : Message {
    ChannelId channel_id;
    int64_t relative_mint{0};  // Positive = splice-in, negative = splice-out
    uint32_t funding_feerate_perkw{0};
    uint32_t locktime{0};
    wallet::CPubKey funding_pubkey;

    // For splice-in: require confirmed inputs
    bool require_confirmed_inputs{false};

    MessageType GetType() const override { return MessageType::SPLICE_INIT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Splice ack message - accepts splice request.
 */
struct SpliceAckMessage : Message {
    ChannelId channel_id;
    int64_t relative_mint{0};  // Their contribution
    wallet::CPubKey funding_pubkey;

    bool require_confirmed_inputs{false};

    MessageType GetType() const override { return MessageType::SPLICE_ACK; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Splice locked message - splice funding confirmed.
 */
struct SpliceLockedMessage : Message {
    ChannelId channel_id;
    uint256 splice_txid;

    MessageType GetType() const override { return MessageType::SPLICE_LOCKED; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

// ============================================================================
// Dual-Funding / Interactive-TX Messages
// ============================================================================

/**
 * Serial ID for interactive transaction construction.
 * Odd = initiator, Even = acceptor
 */
using SerialId = uint64_t;

/**
 * TX add input message - adds an input to the interactive tx.
 */
struct TxAddInputMessage : Message {
    ChannelId channel_id;
    SerialId serial_id{0};
    std::vector<uint8_t> prevtx;  // Serialized previous transaction
    uint32_t prevtx_vout{0};
    uint32_t sequence{0xFFFFFFFD};  // RBF-enabled by default

    MessageType GetType() const override { return MessageType::TX_ADD_INPUT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX add output message - adds an output to the interactive tx.
 */
struct TxAddOutputMessage : Message {
    ChannelId channel_id;
    SerialId serial_id{0};
    CAmount mint{0};
    CScript script;

    MessageType GetType() const override { return MessageType::TX_ADD_OUTPUT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX remove input message.
 */
struct TxRemoveInputMessage : Message {
    ChannelId channel_id;
    SerialId serial_id{0};

    MessageType GetType() const override { return MessageType::TX_REMOVE_INPUT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX remove output message.
 */
struct TxRemoveOutputMessage : Message {
    ChannelId channel_id;
    SerialId serial_id{0};

    MessageType GetType() const override { return MessageType::TX_REMOVE_OUTPUT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX complete message - signals done adding inputs/outputs.
 */
struct TxCompleteMessage : Message {
    ChannelId channel_id;

    MessageType GetType() const override { return MessageType::TX_COMPLETE; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX signatures message - provides signatures for inputs.
 */
struct TxSignaturesMessage : Message {
    ChannelId channel_id;
    uint256 txid;
    std::vector<std::vector<uint8_t>> witnesses;  // Witness stack per input

    MessageType GetType() const override { return MessageType::TX_SIGNATURES; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX init RBF message - initiates RBF of pending tx.
 */
struct TxInitRbfMessage : Message {
    ChannelId channel_id;
    uint32_t locktime{0};
    uint32_t feerate{0};
    int64_t funding_output_contribution{0};

    bool require_confirmed_inputs{false};

    MessageType GetType() const override { return MessageType::TX_INIT_RBF; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX ack RBF message - acknowledges RBF request.
 */
struct TxAckRbfMessage : Message {
    ChannelId channel_id;
    int64_t funding_output_contribution{0};

    bool require_confirmed_inputs{false};

    MessageType GetType() const override { return MessageType::TX_ACK_RBF; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * TX abort message - aborts interactive tx construction.
 */
struct TxAbortMessage : Message {
    ChannelId channel_id;
    std::vector<uint8_t> data;  // Optional error data

    MessageType GetType() const override { return MessageType::TX_ABORT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

// ============================================================================
// HTLC Messages
// ============================================================================

/**
 * Update add HTLC message.
 *
 * The onion_routing_packet size depends on post-quantum mode:
 * - Classic: 1366 bytes (33-byte secp256k1 ephemeral key)
 * - Post-quantum: 4096 bytes (1568-byte Kyber1024 ephemeral key)
 *
 * INTcoin uses post-quantum mode by default.
 */
struct UpdateAddHtlcMessage : Message {
    ChannelId channel_id;
    uint64_t htlc_id{0};
    CAmount amount_mint{0};
    uint256 payment_hash;
    uint32_t cltv_expiry{0};
    std::vector<uint8_t> onion_routing_packet;  // 4096 bytes (post-quantum)

    MessageType GetType() const override { return MessageType::UPDATE_ADD_HTLC; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Update fulfill HTLC message.
 */
struct UpdateFulfillHtlcMessage : Message {
    ChannelId channel_id;
    uint64_t htlc_id{0};
    uint256 payment_preimage;

    MessageType GetType() const override { return MessageType::UPDATE_FULFILL_HTLC; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Update fail HTLC message.
 */
struct UpdateFailHtlcMessage : Message {
    ChannelId channel_id;
    uint64_t htlc_id{0};
    std::vector<uint8_t> reason;  // Encrypted onion error

    MessageType GetType() const override { return MessageType::UPDATE_FAIL_HTLC; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Update fail malformed HTLC message.
 */
struct UpdateFailMalformedHtlcMessage : Message {
    ChannelId channel_id;
    uint64_t htlc_id{0};
    uint256 sha256_of_onion;
    uint16_t failure_code{0};

    MessageType GetType() const override { return MessageType::UPDATE_FAIL_MALFORMED_HTLC; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Commitment signed message.
 */
struct CommitmentSignedMessage : Message {
    ChannelId channel_id;
    std::vector<uint8_t> signature;
    std::vector<std::vector<uint8_t>> htlc_signatures;

    MessageType GetType() const override { return MessageType::COMMITMENT_SIGNED; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Revoke and ack message.
 */
struct RevokeAndAckMessage : Message {
    ChannelId channel_id;
    uint256 per_commitment_secret;
    uint256 next_per_commitment_point;

    MessageType GetType() const override { return MessageType::REVOKE_AND_ACK; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Update fee message.
 */
struct UpdateFeeMessage : Message {
    ChannelId channel_id;
    uint32_t feerate_per_kw{0};

    MessageType GetType() const override { return MessageType::UPDATE_FEE; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

// ============================================================================
// Gossip Messages
// ============================================================================

/**
 * Channel announcement message.
 */
struct ChannelAnnouncementMessage : Message {
    std::vector<uint8_t> node_signature_1;
    std::vector<uint8_t> node_signature_2;
    std::vector<uint8_t> bitcoin_signature_1;
    std::vector<uint8_t> bitcoin_signature_2;
    Features features;
    uint256 chain_hash;
    uint64_t short_channel_id{0};
    wallet::CPubKey node_id_1;
    wallet::CPubKey node_id_2;
    wallet::CPubKey bitcoin_key_1;
    wallet::CPubKey bitcoin_key_2;

    MessageType GetType() const override { return MessageType::CHANNEL_ANNOUNCEMENT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Node announcement message.
 */
struct NodeAnnouncementMessage : Message {
    std::vector<uint8_t> signature;
    Features features;
    uint32_t timestamp{0};
    wallet::CPubKey node_id;
    std::array<uint8_t, 3> rgb_color{};
    std::array<uint8_t, 32> alias{};
    std::vector<uint8_t> addresses;

    MessageType GetType() const override { return MessageType::NODE_ANNOUNCEMENT; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Channel update message.
 */
struct ChannelUpdateMessage : Message {
    std::vector<uint8_t> signature;
    uint256 chain_hash;
    uint64_t short_channel_id{0};
    uint32_t timestamp{0};
    uint8_t message_flags{0};
    uint8_t channel_flags{0};
    uint16_t cltv_expiry_delta{0};
    CAmount htlc_minimum_mint{0};
    uint32_t fee_base_mint{0};
    uint32_t fee_proportional_millionths{0};
    std::optional<CAmount> htlc_maximum_mint;

    MessageType GetType() const override { return MessageType::CHANNEL_UPDATE; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

// ============================================================================
// Message Codec
// ============================================================================

/**
 * Message encoder/decoder.
 */
class MessageCodec {
public:
    /**
     * Encode a message to bytes.
     */
    static std::vector<uint8_t> Encode(const Message& msg);

    /**
     * Decode bytes to a message.
     * Returns nullptr if decoding fails.
     */
    static std::unique_ptr<Message> Decode(const std::vector<uint8_t>& data);

    /**
     * Get message type from raw bytes.
     */
    static std::optional<MessageType> GetMessageType(const std::vector<uint8_t>& data);

    /**
     * Get message type name.
     */
    static const char* GetMessageTypeName(MessageType type);
};

// ============================================================================
// TLV Utilities
// ============================================================================

/**
 * TLV (Type-Length-Value) record.
 */
struct TLVRecord {
    uint64_t type{0};
    std::vector<uint8_t> value;
};

/**
 * TLV stream for extension data.
 */
class TLVStream {
public:
    TLVStream() = default;
    explicit TLVStream(const std::vector<uint8_t>& data);

    /**
     * Add a TLV record.
     */
    void Add(uint64_t type, const std::vector<uint8_t>& value);

    /**
     * Get a TLV record by type.
     */
    std::optional<std::vector<uint8_t>> Get(uint64_t type) const;

    /**
     * Check if record exists.
     */
    bool Has(uint64_t type) const;

    /**
     * Get all records.
     */
    const std::vector<TLVRecord>& GetRecords() const { return m_records; }

    /**
     * Serialize to bytes.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from bytes.
     */
    bool Deserialize(const std::vector<uint8_t>& data);

private:
    std::vector<TLVRecord> m_records;
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_MESSAGES_H
