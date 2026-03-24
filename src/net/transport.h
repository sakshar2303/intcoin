// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_TRANSPORT_H
#define INTCOIN_NET_TRANSPORT_H

#include <crypto/interface/aead.h>
#include <crypto/interface/types.h>
#include <net/netmessage.h>
#include <net/protocol.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace net {

/**
 * Transport protocol type.
 * INTcoin uses V2 (post-quantum encrypted) transport exclusively.
 * V1 (unencrypted) is NOT supported - all connections require Kyber1024 key exchange.
 */
enum class TransportVersion {
    V2 = 2,  // Post-quantum encrypted (Kyber1024 + ChaCha20-Poly1305) - ONLY supported version
};

/**
 * Transport session state.
 */
enum class TransportState {
    AWAITING_KEY,           // Waiting for peer's ephemeral public key
    KEY_SENT,               // Sent our ephemeral public key
    AWAITING_CIPHERTEXT,    // Waiting for peer's KEM ciphertext
    CIPHERTEXT_SENT,        // Sent KEM ciphertext
    ESTABLISHED,            // Session keys derived, ready for encrypted communication
    FAILED,                 // Handshake failed
};

/**
 * Result of a transport operation.
 */
enum class TransportResult {
    SUCCESS,
    NEED_MORE_DATA,         // Need more bytes to complete operation
    INVALID_STATE,          // Operation not valid in current state
    HANDSHAKE_FAILED,       // Handshake failed (authentication error)
    DECRYPTION_FAILED,      // Message decryption failed
    MESSAGE_TOO_LARGE,      // Message exceeds maximum size
    PROTOCOL_ERROR,         // Protocol violation
};

/**
 * V2 transport handshake keys and state.
 *
 * The V2 handshake uses Kyber1024 for post-quantum key exchange:
 *
 * Initiator (client):                    Responder (server):
 * 1. Generate ephemeral keypair
 * 2. Send public key (1568 bytes)  -->
 *                                        3. Generate ephemeral keypair
 *                                        4. Send public key (1568 bytes)
 *                                   <--
 * 5. Encapsulate to server's pk
 * 6. Send ciphertext (1568 bytes)  -->
 *                                        7. Decapsulate ciphertext
 *                                        8. Encapsulate to client's pk
 *                                        9. Send ciphertext (1568 bytes)
 *                                   <--
 * 10. Decapsulate ciphertext
 * 11. Derive session keys from both shared secrets
 *
 * Both parties derive identical session keys from the two shared secrets.
 */
struct V2HandshakeState {
    // Our ephemeral keypair
    crypto::SecretKeyBytes ourSecretKey;
    crypto::PublicKeyBytes ourPublicKey;

    // Peer's ephemeral public key
    crypto::PublicKeyBytes peerPublicKey;

    // Shared secrets from both directions
    crypto::SharedSecretBytes initiatorSecret{};  // From initiator encapsulating to responder
    crypto::SharedSecretBytes responderSecret{};  // From responder encapsulating to initiator

    // Whether we initiated the connection
    bool isInitiator{false};

    // Session keys derived from shared secrets
    std::array<uint8_t, 32> sendKey{};
    std::array<uint8_t, 32> recvKey{};

    // Session ID (hash of both public keys, for verification)
    std::array<uint8_t, 32> sessionId{};

    // Default constructor
    V2HandshakeState() = default;

    // Non-copyable to prevent accidental copies
    V2HandshakeState(const V2HandshakeState&) = delete;
    V2HandshakeState& operator=(const V2HandshakeState&) = delete;

    // Movable
    V2HandshakeState(V2HandshakeState&&) = default;
    V2HandshakeState& operator=(V2HandshakeState&&) = default;

    // Destructor - clear sensitive data
    ~V2HandshakeState() {
        // Clear vector data before destruction to help with debugging
        ourSecretKey.clear();
        ourPublicKey.clear();
        peerPublicKey.clear();
    }
};

/**
 * Abstract transport interface for sending/receiving messages.
 *
 * INTcoin uses V2 post-quantum encrypted transport exclusively.
 * All connections use Kyber1024 + ChaCha20-Poly1305.
 */
class ITransport {
public:
    virtual ~ITransport() = default;

    /**
     * Get transport version.
     */
    virtual TransportVersion Version() const = 0;

    /**
     * Get current state.
     */
    virtual TransportState State() const = 0;

    /**
     * Check if transport is ready for message exchange.
     */
    virtual bool IsReady() const = 0;

    /**
     * Get session ID (derived from handshake).
     */
    virtual std::array<uint8_t, 32> GetSessionId() const = 0;

    /**
     * Process incoming handshake data.
     *
     * @param[in]  data  Raw bytes received from peer
     * @param[out] bytesConsumed  Number of bytes consumed
     * @param[out] response  Data to send back (if any)
     * @return TransportResult indicating success or what's needed
     */
    virtual TransportResult ProcessHandshake(
        crypto::ByteSpan data,
        size_t& bytesConsumed,
        std::vector<uint8_t>& response) = 0;

    /**
     * Get initial handshake data to send (for initiator).
     *
     * @param[out] data  Handshake data to send
     * @return TransportResult::SUCCESS or error
     */
    virtual TransportResult InitiateHandshake(std::vector<uint8_t>& data) = 0;

    /**
     * Encrypt and frame a message for sending.
     *
     * @param[in]  msg  Message to send
     * @param[out] data  Encrypted/framed data
     * @return TransportResult::SUCCESS or error
     */
    virtual TransportResult EncryptMessage(
        const CNetMessage& msg,
        std::vector<uint8_t>& data) = 0;

    /**
     * Decrypt and parse received data into messages.
     *
     * @param[in]  data  Raw bytes received
     * @param[out] bytesConsumed  Number of bytes consumed
     * @param[out] msg  Decrypted message (if complete)
     * @return TransportResult indicating success or what's needed
     */
    virtual TransportResult DecryptMessage(
        crypto::ByteSpan data,
        size_t& bytesConsumed,
        CNetMessage& msg) = 0;

    /**
     * Get bytes needed to complete current operation.
     */
    virtual size_t BytesNeeded() const = 0;
};

/**
 * V2 Transport - Post-quantum encrypted (ONLY supported transport).
 *
 * Uses Kyber1024 for key exchange and ChaCha20-Poly1305 for message encryption.
 * Provides confidentiality, integrity, and forward secrecy.
 */
class V2Transport : public ITransport {
public:
    /**
     * Create V2 transport.
     *
     * @param magic  Network magic bytes
     * @param initiator  true if we're initiating the connection
     */
    V2Transport(const std::array<uint8_t, 4>& magic, bool initiator);

    /**
     * Destructor - ensures proper cleanup of handshake state.
     */
    ~V2Transport() override;

    // Non-copyable
    V2Transport(const V2Transport&) = delete;
    V2Transport& operator=(const V2Transport&) = delete;

    // Non-movable (transport is tied to a specific connection)
    V2Transport(V2Transport&&) = delete;
    V2Transport& operator=(V2Transport&&) = delete;

    TransportVersion Version() const override { return TransportVersion::V2; }
    TransportState State() const override { return m_state; }
    bool IsReady() const override { return m_state == TransportState::ESTABLISHED; }
    std::array<uint8_t, 32> GetSessionId() const override;

    TransportResult ProcessHandshake(
        crypto::ByteSpan data,
        size_t& bytesConsumed,
        std::vector<uint8_t>& response) override;

    TransportResult InitiateHandshake(std::vector<uint8_t>& data) override;

    TransportResult EncryptMessage(
        const CNetMessage& msg,
        std::vector<uint8_t>& data) override;

    TransportResult DecryptMessage(
        crypto::ByteSpan data,
        size_t& bytesConsumed,
        CNetMessage& msg) override;

    size_t BytesNeeded() const override;

    /**
     * Get peer's ephemeral public key (for logging/debugging).
     */
    const crypto::PublicKeyBytes& GetPeerPublicKey() const { return m_handshake.peerPublicKey; }

private:
    std::array<uint8_t, 4> m_magic;
    TransportState m_state;
    V2HandshakeState m_handshake;

    // Encryption state
    std::unique_ptr<crypto::IForwardSecretAEAD> m_sendCipher;
    std::unique_ptr<crypto::IForwardSecretAEAD> m_recvCipher;

    // Receive buffer
    std::vector<uint8_t> m_recvBuffer;

    // Partial message state: tracks when we've decrypted the length but
    // are waiting for more data for the content. This prevents counter
    // desync when DecryptMessage is called multiple times for one message.
    bool m_lengthDecrypted{false};
    uint32_t m_pendingContentLen{0};

    // Internal handshake methods
    TransportResult GenerateEphemeralKey();
    TransportResult ProcessPeerPublicKey(crypto::ByteSpan data, size_t& consumed);
    TransportResult ProcessPeerCiphertext(crypto::ByteSpan data, size_t& consumed);
    TransportResult DeriveSessionKeys();
    TransportResult CreateCiphertext(std::vector<uint8_t>& ct);
};

/**
 * Create V2 transport (post-quantum encrypted).
 *
 * INTcoin only supports V2 (Kyber1024 + ChaCha20-Poly1305) transport.
 * All connections use post-quantum encryption.
 *
 * @param magic  Network magic bytes
 * @param initiator  Whether we're initiating the connection
 */
std::unique_ptr<ITransport> CreateTransport(
    const std::array<uint8_t, 4>& magic,
    bool initiator);

/**
 * Transport-layer constants.
 */
namespace transport {
    // V2 handshake message sizes
    constexpr size_t V2_PUBKEY_SIZE = crypto::KYBER1024_PUBKEY_SIZE;      // 1568 bytes
    constexpr size_t V2_CIPHERTEXT_SIZE = crypto::KYBER1024_CIPHERTEXT_SIZE;  // 1568 bytes

    // V2 encrypted message overhead
    constexpr size_t V2_HEADER_SIZE = 3;  // 3 bytes: encrypted length
    constexpr size_t V2_TAG_SIZE = crypto::CHACHA20POLY1305_TAG_SIZE;  // 16 bytes
    constexpr size_t V2_OVERHEAD = V2_HEADER_SIZE + V2_TAG_SIZE;  // 19 bytes per message

    // Maximum decrypted message content
    constexpr size_t V2_MAX_CONTENTS = 4096 * 1024;  // 4MB max message
}

} // namespace net

#endif // INTCOIN_NET_TRANSPORT_H
