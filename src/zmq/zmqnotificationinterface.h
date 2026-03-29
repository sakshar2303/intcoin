// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_ZMQ_ZMQNOTIFICATIONINTERFACE_H
#define INTCOIN_ZMQ_ZMQNOTIFICATIONINTERFACE_H

#ifdef USE_ZMQ

#include <primitives/block.h>
#include <primitives/transaction.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace zmq_notify {

/**
 * Individual ZMQ notification publisher.
 *
 * Each notifier publishes on a specific topic (e.g., "hashblock")
 * to a configured address (e.g., "tcp://127.0.0.1:28332").
 */
struct Notifier {
    std::string address;   // ZMQ endpoint (e.g., "tcp://127.0.0.1:28332")
    std::string topic;     // Topic prefix (e.g., "hashblock")
    void* socket{nullptr}; // ZMQ PUB socket
    uint32_t sequence{0};  // Per-notifier sequence counter
};

/**
 * ZMQ Notification Interface.
 *
 * Publishes blockchain events to ZMQ subscribers. Events include:
 *
 * - hashblock:  32-byte block hash when a block is connected
 * - hashtx:     32-byte tx hash when a tx enters the mempool
 * - rawblock:   Serialized block data when a block is connected
 * - rawtx:      Serialized transaction when a tx enters the mempool
 * - sequence:   Sequence notifications for block/tx add/remove events
 *
 * Each message has a 4-byte little-endian sequence number appended
 * after the payload data, allowing subscribers to detect gaps.
 *
 * Configuration is via command-line flags:
 *   -zmqpubhashblock=<address>
 *   -zmqpubhashtx=<address>
 *   -zmqpubrawblock=<address>
 *   -zmqpubrawtx=<address>
 *   -zmqpubsequence=<address>
 */
class CZMQNotificationInterface {
public:
    CZMQNotificationInterface();
    ~CZMQNotificationInterface();

    // Non-copyable
    CZMQNotificationInterface(const CZMQNotificationInterface&) = delete;
    CZMQNotificationInterface& operator=(const CZMQNotificationInterface&) = delete;

    /**
     * Create a notification interface from configuration.
     *
     * Reads zmqpub* settings from util::Config and creates notifiers
     * for each configured topic. Returns nullptr if no ZMQ options
     * are configured.
     *
     * @return Notification interface, or nullptr if not configured
     */
    static std::unique_ptr<CZMQNotificationInterface> Create();

    /**
     * Initialize ZMQ context and sockets.
     *
     * @return true on success
     */
    bool Initialize();

    /**
     * Shutdown ZMQ context and close sockets.
     */
    void Shutdown();

    /**
     * Notify that a block was connected to the active chain.
     *
     * @param block  The connected block
     * @param height Block height
     */
    void BlockConnected(const CBlock& block, int height);

    /**
     * Notify that a block was disconnected from the active chain.
     *
     * @param block  The disconnected block
     * @param height Block height (before disconnection)
     */
    void BlockDisconnected(const CBlock& block, int height);

    /**
     * Notify that a transaction was added to the mempool.
     *
     * @param tx The added transaction
     */
    void TransactionAddedToMempool(const CTransactionRef& tx);

    /**
     * Notify that a transaction was removed from the mempool.
     *
     * @param tx The removed transaction
     */
    void TransactionRemovedFromMempool(const CTransactionRef& tx);

    /**
     * Check if any notifiers are active.
     */
    bool IsActive() const { return !m_notifiers.empty() && m_context != nullptr; }

private:
    /**
     * Send a multi-part ZMQ message.
     *
     * Message format: [topic][data][sequence]
     * - topic: string topic name
     * - data: binary payload
     * - sequence: 4-byte little-endian counter
     *
     * @param notifier  The notifier to send on
     * @param data      Payload data
     * @param dataSize  Size of payload
     * @return true on success
     */
    bool SendMessage(Notifier& notifier, const void* data, size_t dataSize);

    /**
     * Send a sequence notification.
     *
     * Sequence messages encode:
     * - 32-byte hash
     * - 1-byte label: 'C' (block connect), 'D' (block disconnect),
     *   'A' (tx added), 'R' (tx removed)
     *
     * @param hash   Object hash (block or transaction)
     * @param label  Event label character
     */
    void SendSequenceMessage(const uint256& hash, char label);

    void* m_context{nullptr};
    std::vector<Notifier> m_notifiers;
    mutable std::mutex m_mutex;
};

} // namespace zmq_notify

#endif // USE_ZMQ

#endif // INTCOIN_ZMQ_ZMQNOTIFICATIONINTERFACE_H
