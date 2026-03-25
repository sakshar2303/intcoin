// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/transport.h>

#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/hash.h>
#include <crypto/interface/kem.h>
#include <util/logging.h>
#include <util/memory_safety.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace net {

// ============================================================================
// V2Transport - Post-quantum encrypted transport (ONLY supported transport)
// ============================================================================

V2Transport::V2Transport(const std::array<uint8_t, 4>& magic, bool initiator)
    : m_magic{magic}
    , m_state{TransportState::AWAITING_KEY}
    , m_handshake{}
{
    m_handshake.isInitiator = initiator;

    // Create AEAD ciphers
    m_sendCipher = crypto::CreateFSChaCha20Poly1305();
    m_recvCipher = crypto::CreateFSChaCha20Poly1305();
}

V2Transport::~V2Transport()
{
    // Securely clear sensitive handshake data before destruction
    // This helps prevent use-after-free issues
    if (!m_handshake.ourSecretKey.empty()) {
        memory_safety::SecureZero(m_handshake.ourSecretKey.data(), m_handshake.ourSecretKey.size());
    }
    if (!m_handshake.ourPublicKey.empty()) {
        memory_safety::SecureZero(m_handshake.ourPublicKey.data(), m_handshake.ourPublicKey.size());
    }
    if (!m_handshake.peerPublicKey.empty()) {
        memory_safety::SecureZero(m_handshake.peerPublicKey.data(), m_handshake.peerPublicKey.size());
    }
    memory_safety::SecureZero(m_handshake.initiatorSecret.data(), m_handshake.initiatorSecret.size());
    memory_safety::SecureZero(m_handshake.responderSecret.data(), m_handshake.responderSecret.size());
    memory_safety::SecureZero(m_handshake.sendKey.data(), m_handshake.sendKey.size());
    memory_safety::SecureZero(m_handshake.recvKey.data(), m_handshake.recvKey.size());
    memory_safety::SecureZero(m_handshake.sessionId.data(), m_handshake.sessionId.size());

    // Reset state
    m_state = TransportState::FAILED;
}

std::array<uint8_t, 32> V2Transport::GetSessionId() const
{
    if (m_state == TransportState::ESTABLISHED) {
        return m_handshake.sessionId;
    }
    return {};
}

TransportResult V2Transport::GenerateEphemeralKey()
{
    auto kem = crypto::CreateKyber1024();
    if (!kem) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:GenerateEphemeralKey",
            "Failed to create Kyber1024 KEM instance");
        return TransportResult::HANDSHAKE_FAILED;
    }

    auto err = kem->GenerateKeyPair(m_handshake.ourSecretKey, m_handshake.ourPublicKey);
    if (err != crypto::CryptoError::OK) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:GenerateEphemeralKey",
            "Kyber1024 key generation failed: error=" + std::to_string(static_cast<int>(err)));
        return TransportResult::HANDSHAKE_FAILED;
    }

    logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:GenerateEphemeralKey",
        "Generated Kyber1024 ephemeral keypair: pk=" + std::to_string(m_handshake.ourPublicKey.size()) +
        " bytes, sk=" + std::to_string(m_handshake.ourSecretKey.size()) + " bytes");

    return TransportResult::SUCCESS;
}

TransportResult V2Transport::ProcessPeerPublicKey(crypto::ByteSpan data, size_t& consumed)
{
    if (data.size() < transport::V2_PUBKEY_SIZE) {
        consumed = 0;
        logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:ProcessPeerPublicKey",
            "Need more data: have " + std::to_string(data.size()) + " bytes, need " +
            std::to_string(transport::V2_PUBKEY_SIZE) + " for pubkey");
        return TransportResult::NEED_MORE_DATA;
    }

    // Validate public key
    auto kem = crypto::CreateKyber1024();
    if (!kem->ValidatePublicKey(data.subspan(0, transport::V2_PUBKEY_SIZE))) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessPeerPublicKey",
            "Invalid Kyber public key received");
        return TransportResult::HANDSHAKE_FAILED;
    }

    // Store peer's public key
    m_handshake.peerPublicKey.assign(data.begin(), data.begin() + transport::V2_PUBKEY_SIZE);
    consumed = transport::V2_PUBKEY_SIZE;

    logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:ProcessPeerPublicKey",
        "Received valid " + std::to_string(transport::V2_PUBKEY_SIZE) + " byte Kyber pubkey");

    return TransportResult::SUCCESS;
}

TransportResult V2Transport::CreateCiphertext(std::vector<uint8_t>& ct)
{
    auto kem = crypto::CreateKyber1024();

    // Encapsulate to peer's public key
    crypto::SharedSecretBytes ss;
    auto err = kem->Encapsulate(
        crypto::ByteSpan{m_handshake.peerPublicKey.data(), m_handshake.peerPublicKey.size()},
        ct,
        ss);

    if (err != crypto::CryptoError::OK) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:CreateCiphertext",
            "Kyber1024 encapsulation failed: error=" + std::to_string(static_cast<int>(err)));
        return TransportResult::HANDSHAKE_FAILED;
    }

    // Store our shared secret
    if (m_handshake.isInitiator) {
        m_handshake.initiatorSecret = ss;
    } else {
        m_handshake.responderSecret = ss;
    }

    logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:CreateCiphertext",
        "Created " + std::to_string(ct.size()) + " byte ciphertext (as " +
        (m_handshake.isInitiator ? "initiator" : "responder") + ")");

    return TransportResult::SUCCESS;
}

TransportResult V2Transport::ProcessPeerCiphertext(crypto::ByteSpan data, size_t& consumed)
{
    if (data.size() < transport::V2_CIPHERTEXT_SIZE) {
        consumed = 0;
        logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:ProcessPeerCiphertext",
            "Need more data: have " + std::to_string(data.size()) + " bytes, need " +
            std::to_string(transport::V2_CIPHERTEXT_SIZE) + " for ciphertext");
        return TransportResult::NEED_MORE_DATA;
    }

    auto kem = crypto::CreateKyber1024();

    // Validate ciphertext
    if (!kem->ValidateCiphertext(data.subspan(0, transport::V2_CIPHERTEXT_SIZE))) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessPeerCiphertext",
            "Invalid Kyber ciphertext received");
        return TransportResult::HANDSHAKE_FAILED;
    }

    // Decapsulate
    crypto::SharedSecretBytes ss;
    auto err = kem->Decapsulate(
        crypto::ByteSpan{m_handshake.ourSecretKey.data(), m_handshake.ourSecretKey.size()},
        data.subspan(0, transport::V2_CIPHERTEXT_SIZE),
        ss);

    if (err != crypto::CryptoError::OK) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessPeerCiphertext",
            "Kyber decapsulation failed: error=" + std::to_string(static_cast<int>(err)));
        return TransportResult::DECRYPTION_FAILED;
    }

    // Store shared secret from peer's encapsulation
    if (m_handshake.isInitiator) {
        m_handshake.responderSecret = ss;
    } else {
        m_handshake.initiatorSecret = ss;
    }

    logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:ProcessPeerCiphertext",
        "Processed " + std::to_string(transport::V2_CIPHERTEXT_SIZE) + " byte ciphertext (as " +
        (m_handshake.isInitiator ? "initiator" : "responder") + ")");

    consumed = transport::V2_CIPHERTEXT_SIZE;
    return TransportResult::SUCCESS;
}

TransportResult V2Transport::DeriveSessionKeys()
{
    // Key derivation includes:
    // - Both shared secrets (from KEM encapsulation)
    // - Network magic (prevents cross-network attacks)
    // - Both public keys (binds session to specific key exchange)
    // - Label string (domain separation)

    auto hasher = crypto::GetHasher();

    // Derive session ID: H(magic || initiator_pk || responder_pk || secrets || "session_id")
    hasher->Update(crypto::ByteSpan{m_magic.data(), m_magic.size()});
    if (m_handshake.isInitiator) {
        hasher->Update(crypto::ByteSpan{m_handshake.ourPublicKey.data(), m_handshake.ourPublicKey.size()});
        hasher->Update(crypto::ByteSpan{m_handshake.peerPublicKey.data(), m_handshake.peerPublicKey.size()});
    } else {
        hasher->Update(crypto::ByteSpan{m_handshake.peerPublicKey.data(), m_handshake.peerPublicKey.size()});
        hasher->Update(crypto::ByteSpan{m_handshake.ourPublicKey.data(), m_handshake.ourPublicKey.size()});
    }
    hasher->Update(crypto::ByteSpan{m_handshake.initiatorSecret.data(), 32});
    hasher->Update(crypto::ByteSpan{m_handshake.responderSecret.data(), 32});
    hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>("session_id"), 10});
    auto sessionId = hasher->Finalize();
    std::copy(sessionId.begin(), sessionId.end(), m_handshake.sessionId.begin());

    // Derive send key: H(magic || secrets || label)
    hasher->Init();
    hasher->Update(crypto::ByteSpan{m_magic.data(), m_magic.size()});
    hasher->Update(crypto::ByteSpan{m_handshake.initiatorSecret.data(), 32});
    hasher->Update(crypto::ByteSpan{m_handshake.responderSecret.data(), 32});
    if (m_handshake.isInitiator) {
        hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>("initiator_send"), 14});
    } else {
        hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>("responder_send"), 14});
    }
    auto sendKey = hasher->Finalize();
    std::copy(sendKey.begin(), sendKey.end(), m_handshake.sendKey.begin());

    // Derive recv key (opposite direction)
    hasher->Init();
    hasher->Update(crypto::ByteSpan{m_magic.data(), m_magic.size()});
    hasher->Update(crypto::ByteSpan{m_handshake.initiatorSecret.data(), 32});
    hasher->Update(crypto::ByteSpan{m_handshake.responderSecret.data(), 32});
    if (m_handshake.isInitiator) {
        hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>("responder_send"), 14});
    } else {
        hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>("initiator_send"), 14});
    }
    auto recvKey = hasher->Finalize();
    std::copy(recvKey.begin(), recvKey.end(), m_handshake.recvKey.begin());

    // Initialize ciphers
    m_sendCipher->Initialize(crypto::ByteSpan{m_handshake.sendKey.data(), 32});
    m_recvCipher->Initialize(crypto::ByteSpan{m_handshake.recvKey.data(), 32});

    // SECURITY: Wipe ephemeral key material from memory
    // The session keys in m_handshake.sendKey/recvKey are still needed
    // but shared secrets and secret keys are no longer needed
    memory_safety::SecureZero(m_handshake.ourSecretKey.data(), m_handshake.ourSecretKey.size());
    memory_safety::SecureZero(m_handshake.initiatorSecret.data(), m_handshake.initiatorSecret.size());
    memory_safety::SecureZero(m_handshake.responderSecret.data(), m_handshake.responderSecret.size());

    logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:DeriveSessionKeys",
        "V2 session established, session_id=" +
        std::string(reinterpret_cast<const char*>(m_handshake.sessionId.data()), 8).substr(0, 8));

    return TransportResult::SUCCESS;
}

TransportResult V2Transport::InitiateHandshake(std::vector<uint8_t>& data)
{
    if (!m_handshake.isInitiator) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:InitiateHandshake",
            "Cannot initiate handshake on responder transport");
        return TransportResult::INVALID_STATE;
    }

    // Generate our ephemeral Kyber1024 keypair
    auto result = GenerateEphemeralKey();
    if (result != TransportResult::SUCCESS) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:InitiateHandshake",
            "Failed to generate ephemeral Kyber1024 keypair");
        m_state = TransportState::FAILED;
        return result;
    }

    // Send our public key (1568 bytes)
    data = m_handshake.ourPublicKey;
    m_state = TransportState::KEY_SENT;

    logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:InitiateHandshake",
        "V2 handshake initiated, sending " + std::to_string(data.size()) + " byte pubkey");

    return TransportResult::SUCCESS;
}

TransportResult V2Transport::ProcessHandshake(
    crypto::ByteSpan data,
    size_t& bytesConsumed,
    std::vector<uint8_t>& response)
{
    bytesConsumed = 0;
    response.clear();

    if (m_state == TransportState::ESTABLISHED) {
        return TransportResult::SUCCESS;
    }

    if (m_state == TransportState::FAILED) {
        logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:ProcessHandshake",
            "Handshake already failed");
        return TransportResult::HANDSHAKE_FAILED;
    }

    if (m_handshake.isInitiator) {
        // Initiator flow:
        // 1. KEY_SENT -> receive responder's public key -> AWAITING_CIPHERTEXT
        // 2. AWAITING_CIPHERTEXT -> receive responder's ciphertext -> send our ciphertext -> ESTABLISHED

        if (m_state == TransportState::KEY_SENT) {
            // Waiting for responder's public key
            auto result = ProcessPeerPublicKey(data, bytesConsumed);
            if (result != TransportResult::SUCCESS) {
                if (result == TransportResult::NEED_MORE_DATA) return result;
                m_state = TransportState::FAILED;
                return result;
            }

            // Create and send our ciphertext
            result = CreateCiphertext(response);
            if (result != TransportResult::SUCCESS) {
                m_state = TransportState::FAILED;
                return result;
            }

            m_state = TransportState::AWAITING_CIPHERTEXT;
            return TransportResult::SUCCESS;
        }

        if (m_state == TransportState::AWAITING_CIPHERTEXT) {
            // Waiting for responder's ciphertext
            auto result = ProcessPeerCiphertext(data, bytesConsumed);
            if (result != TransportResult::SUCCESS) {
                if (result == TransportResult::NEED_MORE_DATA) return result;
                logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessHandshake",
                    "Initiator: failed to process responder ciphertext");
                m_state = TransportState::FAILED;
                return result;
            }

            // Derive session keys
            result = DeriveSessionKeys();
            if (result != TransportResult::SUCCESS) {
                logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessHandshake",
                    "Initiator: failed to derive session keys");
                m_state = TransportState::FAILED;
                return result;
            }

            m_state = TransportState::ESTABLISHED;
            logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:ProcessHandshake",
                "Initiator: V2 handshake complete");
            return TransportResult::SUCCESS;
        }
    } else {
        // Responder flow:
        // 1. AWAITING_KEY -> receive initiator's public key -> generate our key, send it -> KEY_SENT
        // 2. KEY_SENT -> receive initiator's ciphertext -> send our ciphertext -> ESTABLISHED

        if (m_state == TransportState::AWAITING_KEY) {
            // Generate our keypair first
            auto result = GenerateEphemeralKey();
            if (result != TransportResult::SUCCESS) {
                m_state = TransportState::FAILED;
                return result;
            }

            // Receive initiator's public key
            result = ProcessPeerPublicKey(data, bytesConsumed);
            if (result != TransportResult::SUCCESS) {
                if (result == TransportResult::NEED_MORE_DATA) return result;
                m_state = TransportState::FAILED;
                return result;
            }

            // Send our public key
            response = m_handshake.ourPublicKey;
            m_state = TransportState::KEY_SENT;
            return TransportResult::SUCCESS;
        }

        if (m_state == TransportState::KEY_SENT) {
            // Receive initiator's ciphertext
            auto result = ProcessPeerCiphertext(data, bytesConsumed);
            if (result != TransportResult::SUCCESS) {
                if (result == TransportResult::NEED_MORE_DATA) return result;
                logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessHandshake",
                    "Responder: failed to process initiator ciphertext");
                m_state = TransportState::FAILED;
                return result;
            }

            // Create and send our ciphertext
            result = CreateCiphertext(response);
            if (result != TransportResult::SUCCESS) {
                logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessHandshake",
                    "Responder: failed to create ciphertext");
                m_state = TransportState::FAILED;
                return result;
            }

            // Derive session keys
            result = DeriveSessionKeys();
            if (result != TransportResult::SUCCESS) {
                logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessHandshake",
                    "Responder: failed to derive session keys");
                m_state = TransportState::FAILED;
                return result;
            }

            m_state = TransportState::ESTABLISHED;
            logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:ProcessHandshake",
                "Responder: V2 handshake complete, sending " + std::to_string(response.size()) + " byte ciphertext");
            return TransportResult::SUCCESS;
        }
    }

    logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:ProcessHandshake",
        "Invalid handshake state: " + std::to_string(static_cast<int>(m_state)));
    return TransportResult::INVALID_STATE;
}

TransportResult V2Transport::EncryptMessage(
    const CNetMessage& msg,
    std::vector<uint8_t>& data)
{
    if (m_state != TransportState::ESTABLISHED) {
        logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:EncryptMessage",
            "Cannot encrypt: transport not established (state=" +
            std::to_string(static_cast<int>(m_state)) + ")");
        return TransportResult::INVALID_STATE;
    }

    // Serialize the message
    auto plaintext = msg.Serialize();

    if (plaintext.size() > transport::V2_MAX_CONTENTS) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:EncryptMessage",
            "Message too large: " + std::to_string(plaintext.size()) + " > " +
            std::to_string(transport::V2_MAX_CONTENTS));
        return TransportResult::MESSAGE_TOO_LARGE;
    }

    // V2 encrypted message format:
    // [3 bytes: encrypted length] [ciphertext] [16 bytes: tag]

    // Prepare length bytes (little-endian, 3 bytes)
    std::array<uint8_t, 3> lengthBytes;
    uint32_t len = static_cast<uint32_t>(plaintext.size());
    lengthBytes[0] = static_cast<uint8_t>(len & 0xFF);
    lengthBytes[1] = static_cast<uint8_t>((len >> 8) & 0xFF);
    lengthBytes[2] = static_cast<uint8_t>((len >> 16) & 0xFF);

    // Encrypt length
    std::vector<uint8_t> encryptedLength(3 + transport::V2_TAG_SIZE);
    auto err = m_sendCipher->Encrypt(
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{lengthBytes.data(), 3},
        crypto::MutableByteSpan{encryptedLength.data(), encryptedLength.size()});

    if (err != crypto::CryptoError::OK) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:EncryptMessage",
            "Length encryption failed: error=" + std::to_string(static_cast<int>(err)) +
            " counter=" + std::to_string(m_sendCipher->GetCounter()));
        return TransportResult::PROTOCOL_ERROR;
    }

    // Encrypt content
    std::vector<uint8_t> encryptedContent(plaintext.size() + transport::V2_TAG_SIZE);
    err = m_sendCipher->Encrypt(
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{plaintext.data(), plaintext.size()},
        crypto::MutableByteSpan{encryptedContent.data(), encryptedContent.size()});

    if (err != crypto::CryptoError::OK) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:EncryptMessage",
            "Content encryption failed: error=" + std::to_string(static_cast<int>(err)) +
            " counter=" + std::to_string(m_sendCipher->GetCounter()));
        return TransportResult::PROTOCOL_ERROR;
    }

    // Combine: encrypted_length || encrypted_content
    data.clear();
    data.reserve(encryptedLength.size() + encryptedContent.size());
    data.insert(data.end(), encryptedLength.begin(), encryptedLength.end());
    data.insert(data.end(), encryptedContent.begin(), encryptedContent.end());

    return TransportResult::SUCCESS;
}

TransportResult V2Transport::DecryptMessage(
    crypto::ByteSpan data,
    size_t& bytesConsumed,
    CNetMessage& msg)
{
    bytesConsumed = 0;

    if (m_state != TransportState::ESTABLISHED) {
        logging::GetLogger().Debug(logging::Category::NET, "transport.cpp:DecryptMessage",
            "Cannot decrypt: transport not established (state=" +
            std::to_string(static_cast<int>(m_state)) + ")");
        return TransportResult::INVALID_STATE;
    }

    // Need at least encrypted length (3 + 16 = 19 bytes)
    constexpr size_t encryptedLengthSize = 3 + transport::V2_TAG_SIZE;
    if (data.size() < encryptedLengthSize) {
        return TransportResult::NEED_MORE_DATA;
    }

    uint32_t contentLen;

    // Check if we've already decrypted the length for this message
    // (waiting for more data to arrive for the content)
    if (m_lengthDecrypted) {
        contentLen = m_pendingContentLen;
    } else {
        // Decrypt length
        std::array<uint8_t, 3> lengthBytes;
        auto err = m_recvCipher->Decrypt(
            crypto::ByteSpan{},
            data.subspan(0, encryptedLengthSize),
            crypto::MutableByteSpan{lengthBytes.data(), 3});

        if (err != crypto::CryptoError::OK) {
            logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:DecryptMessage",
                "Length decryption failed: counter=" + std::to_string(m_recvCipher->GetCounter()) +
                " initiator=" + (m_handshake.isInitiator ? "yes" : "no"));
            return TransportResult::DECRYPTION_FAILED;
        }

        // Parse length (little-endian, 3 bytes)
        contentLen = static_cast<uint32_t>(lengthBytes[0]) |
                     (static_cast<uint32_t>(lengthBytes[1]) << 8) |
                     (static_cast<uint32_t>(lengthBytes[2]) << 16);

        if (contentLen > transport::V2_MAX_CONTENTS) {
            return TransportResult::MESSAGE_TOO_LARGE;
        }
    }

    // Calculate total encrypted content size
    size_t encryptedContentSize = contentLen + transport::V2_TAG_SIZE;
    size_t totalSize = encryptedLengthSize + encryptedContentSize;

    if (data.size() < totalSize) {
        // Not enough data yet - cache the decrypted length to avoid re-decrypting
        // (which would fail due to counter desync)
        if (!m_lengthDecrypted) {
            m_lengthDecrypted = true;
            m_pendingContentLen = contentLen;
        }
        return TransportResult::NEED_MORE_DATA;
    }

    // Decrypt content
    std::vector<uint8_t> plaintext(contentLen);
    auto err = m_recvCipher->Decrypt(
        crypto::ByteSpan{},
        data.subspan(encryptedLengthSize, encryptedContentSize),
        crypto::MutableByteSpan{plaintext.data(), plaintext.size()});

    if (err != crypto::CryptoError::OK) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:DecryptMessage",
            "Content decryption failed: error=" + std::to_string(static_cast<int>(err)) +
            " counter=" + std::to_string(m_recvCipher->GetCounter()) +
            " contentLen=" + std::to_string(contentLen));
        // Content decryption failed - reset length state
        m_lengthDecrypted = false;
        m_pendingContentLen = 0;
        return TransportResult::DECRYPTION_FAILED;
    }

    // Successfully decrypted - reset partial state
    m_lengthDecrypted = false;
    m_pendingContentLen = 0;

    // Parse decrypted message
    if (plaintext.size() < MESSAGE_HEADER_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:DecryptMessage",
            "Protocol error - plaintext too small (" + std::to_string(plaintext.size()) +
            " < " + std::to_string(MESSAGE_HEADER_SIZE) + ")");
        return TransportResult::PROTOCOL_ERROR;
    }

    // Parse header
    std::memcpy(msg.header.pchMagic.data(), plaintext.data(), 4);
    std::memcpy(msg.header.pchCommand.data(), plaintext.data() + 4, MESSAGE_COMMAND_SIZE);
    std::memcpy(&msg.header.nPayloadLength, plaintext.data() + 16, 4);
    std::memcpy(msg.header.pchChecksum.data(), plaintext.data() + 20, 4);

    // Validate
    if (!msg.header.IsValid(m_magic)) {
        char buf[256];
        snprintf(buf, sizeof(buf),
            "Protocol error - invalid header. Magic: %02x%02x%02x%02x (expected %02x%02x%02x%02x), "
            "Command: %.12s, PayloadLen: %u",
            msg.header.pchMagic[0], msg.header.pchMagic[1],
            msg.header.pchMagic[2], msg.header.pchMagic[3],
            m_magic[0], m_magic[1], m_magic[2], m_magic[3],
            msg.header.pchCommand.data(), msg.header.nPayloadLength);
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:DecryptMessage", buf);
        return TransportResult::PROTOCOL_ERROR;
    }

    // Extract payload
    if (plaintext.size() < MESSAGE_HEADER_SIZE + msg.header.nPayloadLength) {
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:DecryptMessage",
            "Protocol error - payload size mismatch (plaintext " + std::to_string(plaintext.size()) +
            " < header+payload " + std::to_string(MESSAGE_HEADER_SIZE + msg.header.nPayloadLength) + ")");
        return TransportResult::PROTOCOL_ERROR;
    }

    msg.payload.assign(
        plaintext.begin() + MESSAGE_HEADER_SIZE,
        plaintext.begin() + MESSAGE_HEADER_SIZE + msg.header.nPayloadLength);

    // Verify checksum
    if (!msg.VerifyChecksum()) {
        auto expected = ComputeChecksum(msg.payload);
        char buf[256];
        snprintf(buf, sizeof(buf),
            "Protocol error - checksum mismatch for '%s'. Got: %02x%02x%02x%02x, Expected: %02x%02x%02x%02x",
            msg.header.GetCommand().c_str(),
            msg.header.pchChecksum[0], msg.header.pchChecksum[1],
            msg.header.pchChecksum[2], msg.header.pchChecksum[3],
            expected[0], expected[1], expected[2], expected[3]);
        logging::GetLogger().Warning(logging::Category::NET, "transport.cpp:DecryptMessage", buf);
        return TransportResult::PROTOCOL_ERROR;
    }

    bytesConsumed = totalSize;
    return TransportResult::SUCCESS;
}

size_t V2Transport::BytesNeeded() const
{
    switch (m_state) {
        case TransportState::AWAITING_KEY:
        case TransportState::KEY_SENT:
            return transport::V2_PUBKEY_SIZE;

        case TransportState::AWAITING_CIPHERTEXT:
        case TransportState::CIPHERTEXT_SENT:
            return transport::V2_CIPHERTEXT_SIZE;

        case TransportState::ESTABLISHED:
            // Minimum: encrypted length
            return 3 + transport::V2_TAG_SIZE;

        case TransportState::FAILED:
            return 0;
    }
    return 0;
}

// ============================================================================
// Factory function
// ============================================================================

std::unique_ptr<ITransport> CreateTransport(
    const std::array<uint8_t, 4>& magic,
    bool initiator)
{
    return std::make_unique<V2Transport>(magic, initiator);
}

} // namespace net
