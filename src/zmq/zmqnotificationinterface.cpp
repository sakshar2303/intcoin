// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifdef USE_ZMQ

#include <zmq/zmqnotificationinterface.h>
#include <zmq/zmqconfig.h>

#include <util/config.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <cstring>

namespace zmq_notify {

CZMQNotificationInterface::CZMQNotificationInterface() = default;

CZMQNotificationInterface::~CZMQNotificationInterface()
{
    Shutdown();
}

std::unique_ptr<CZMQNotificationInterface> CZMQNotificationInterface::Create()
{
    auto& config = util::GetConfig();

    // Mapping of config keys to topic names
    struct TopicConfig {
        const char* configKey;
        const char* topic;
    };

    static const TopicConfig topics[] = {
        {"zmqpubhashblock",  ZMQ_TOPIC_HASHBLOCK},
        {"zmqpubhashtx",     ZMQ_TOPIC_HASHTX},
        {"zmqpubrawblock",   ZMQ_TOPIC_RAWBLOCK},
        {"zmqpubrawtx",      ZMQ_TOPIC_RAWTX},
        {"zmqpubsequence",   ZMQ_TOPIC_SEQUENCE},
    };

    std::vector<Notifier> notifiers;

    for (const auto& tc : topics) {
        auto address = config.Get(tc.configKey);
        if (address && !address->empty()) {
            Notifier n;
            n.address = *address;
            n.topic = tc.topic;
            notifiers.push_back(std::move(n));
            LOG_INFO(logging::Category::NET,
                logging::FormatLogMessage("ZMQ: Configured %s at %s", tc.topic, address->c_str()));
        }
    }

    if (notifiers.empty()) {
        return nullptr;  // No ZMQ notifications configured
    }

    auto iface = std::make_unique<CZMQNotificationInterface>();
    iface->m_notifiers = std::move(notifiers);
    return iface;
}

bool CZMQNotificationInterface::Initialize()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    m_context = zmq_ctx_new();
    if (!m_context) {
        LOG_ERROR(logging::Category::NET, "ZMQ: Failed to create context");
        return false;
    }

    for (auto& notifier : m_notifiers) {
        notifier.socket = zmq_socket(m_context, ZMQ_PUB);
        if (!notifier.socket) {
            LOG_ERROR(logging::Category::NET,
                logging::FormatLogMessage("ZMQ: Failed to create socket for %s: %s",
                    notifier.topic.c_str(), zmq_strerror(zmq_errno())));
            Shutdown();
            return false;
        }

        // Set high water mark
        int hwm = ZMQ_DEFAULT_HWM;
        int rc = zmq_setsockopt(notifier.socket, ZMQ_SNDHWM, &hwm, sizeof(hwm));
        if (rc != 0) {
            LOG_WARNING(logging::Category::NET,
                logging::FormatLogMessage("ZMQ: Failed to set HWM for %s: %s",
                    notifier.topic.c_str(), zmq_strerror(zmq_errno())));
        }

        // Bind socket
        rc = zmq_bind(notifier.socket, notifier.address.c_str());
        if (rc != 0) {
            LOG_ERROR(logging::Category::NET,
                logging::FormatLogMessage("ZMQ: Failed to bind %s to %s: %s",
                    notifier.topic.c_str(), notifier.address.c_str(),
                    zmq_strerror(zmq_errno())));
            Shutdown();
            return false;
        }

        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("ZMQ: Bound %s to %s",
                notifier.topic.c_str(), notifier.address.c_str()));
    }

    LOG_INFO(logging::Category::NET,
        logging::FormatLogMessage("ZMQ: Initialized with %zu notifier(s)", m_notifiers.size()));
    return true;
}

void CZMQNotificationInterface::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& notifier : m_notifiers) {
        if (notifier.socket) {
            zmq_close(notifier.socket);
            notifier.socket = nullptr;
        }
    }

    if (m_context) {
        zmq_ctx_destroy(m_context);
        m_context = nullptr;
    }

    LOG_INFO(logging::Category::NET, "ZMQ: Shutdown complete");
}

bool CZMQNotificationInterface::SendMessage(Notifier& notifier,
                                              const void* data, size_t dataSize)
{
    // Message part 1: topic
    zmq_msg_t topicMsg;
    zmq_msg_init_size(&topicMsg, notifier.topic.size());
    std::memcpy(zmq_msg_data(&topicMsg), notifier.topic.data(), notifier.topic.size());

    int rc = zmq_msg_send(&topicMsg, notifier.socket, ZMQ_SNDMORE);
    if (rc == -1) {
        zmq_msg_close(&topicMsg);
        LOG_WARNING(logging::Category::NET,
            logging::FormatLogMessage("ZMQ: Failed to send topic for %s: %s",
                notifier.topic.c_str(), zmq_strerror(zmq_errno())));
        return false;
    }

    // Message part 2: data
    zmq_msg_t dataMsg;
    zmq_msg_init_size(&dataMsg, dataSize);
    std::memcpy(zmq_msg_data(&dataMsg), data, dataSize);

    rc = zmq_msg_send(&dataMsg, notifier.socket, ZMQ_SNDMORE);
    if (rc == -1) {
        zmq_msg_close(&dataMsg);
        LOG_WARNING(logging::Category::NET,
            logging::FormatLogMessage("ZMQ: Failed to send data for %s: %s",
                notifier.topic.c_str(), zmq_strerror(zmq_errno())));
        return false;
    }

    // Message part 3: sequence number (4-byte little-endian)
    uint32_t seq = notifier.sequence++;
    uint8_t seqBytes[4];
    seqBytes[0] = static_cast<uint8_t>(seq & 0xFF);
    seqBytes[1] = static_cast<uint8_t>((seq >> 8) & 0xFF);
    seqBytes[2] = static_cast<uint8_t>((seq >> 16) & 0xFF);
    seqBytes[3] = static_cast<uint8_t>((seq >> 24) & 0xFF);

    zmq_msg_t seqMsg;
    zmq_msg_init_size(&seqMsg, sizeof(seqBytes));
    std::memcpy(zmq_msg_data(&seqMsg), seqBytes, sizeof(seqBytes));

    rc = zmq_msg_send(&seqMsg, notifier.socket, 0);
    if (rc == -1) {
        zmq_msg_close(&seqMsg);
        LOG_WARNING(logging::Category::NET,
            logging::FormatLogMessage("ZMQ: Failed to send sequence for %s: %s",
                notifier.topic.c_str(), zmq_strerror(zmq_errno())));
        return false;
    }

    return true;
}

void CZMQNotificationInterface::SendSequenceMessage(const uint256& hash, char label)
{
    for (auto& notifier : m_notifiers) {
        if (notifier.topic == ZMQ_TOPIC_SEQUENCE && notifier.socket) {
            // Sequence payload: 32-byte hash + 1-byte label
            uint8_t payload[33];
            std::memcpy(payload, hash.begin(), 32);
            payload[32] = static_cast<uint8_t>(label);

            SendMessage(notifier, payload, sizeof(payload));
        }
    }
}

void CZMQNotificationInterface::BlockConnected(const CBlock& block, int height)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_context) return;

    uint256 hash = block.GetHash();

    for (auto& notifier : m_notifiers) {
        if (!notifier.socket) continue;

        if (notifier.topic == ZMQ_TOPIC_HASHBLOCK) {
            SendMessage(notifier, hash.begin(), hash.size());
        } else if (notifier.topic == ZMQ_TOPIC_RAWBLOCK) {
            DataStream ss;
            ss << block;
            SendMessage(notifier, ss.data(), ss.size());
        }
    }

    // Send sequence notification: 'C' for block connect
    SendSequenceMessage(hash, 'C');

    LOG_DEBUG(logging::Category::NET,
        logging::FormatLogMessage("ZMQ: Block connected notification at height %d", height));
}

void CZMQNotificationInterface::BlockDisconnected(const CBlock& block, int height)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_context) return;

    uint256 hash = block.GetHash();

    // Send sequence notification: 'D' for block disconnect
    SendSequenceMessage(hash, 'D');

    LOG_DEBUG(logging::Category::NET,
        logging::FormatLogMessage("ZMQ: Block disconnected notification at height %d", height));
}

void CZMQNotificationInterface::TransactionAddedToMempool(const CTransactionRef& tx)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_context) return;

    uint256 hash = tx->GetHash();

    for (auto& notifier : m_notifiers) {
        if (!notifier.socket) continue;

        if (notifier.topic == ZMQ_TOPIC_HASHTX) {
            SendMessage(notifier, hash.begin(), hash.size());
        } else if (notifier.topic == ZMQ_TOPIC_RAWTX) {
            DataStream ss;
            ss << *tx;
            SendMessage(notifier, ss.data(), ss.size());
        }
    }

    // Send sequence notification: 'A' for tx added
    SendSequenceMessage(hash, 'A');
}

void CZMQNotificationInterface::TransactionRemovedFromMempool(const CTransactionRef& tx)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_context) return;

    uint256 hash = tx->GetHash();

    // Send sequence notification: 'R' for tx removed
    SendSequenceMessage(hash, 'R');
}

} // namespace zmq_notify

#endif // USE_ZMQ
