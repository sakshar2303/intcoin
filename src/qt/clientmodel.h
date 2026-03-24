// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_CLIENTMODEL_H
#define INTCOIN_QT_CLIENTMODEL_H

#include <QObject>
#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <QTimer>

#include <atomic>
#include <cstdint>
#include <memory>

namespace gui {
class INodeInterface;
}

/**
 * Model for network/client state.
 *
 * Provides a Qt model layer over the node interface for network-related
 * data. Separates network state (blocks, peers, sync) from wallet state.
 *
 * This follows the Model-View-Controller pattern where:
 * - ClientModel is the Model for network state
 * - Various widgets are Views
 * - User interactions trigger Controller logic
 */
class ClientModel : public QObject
{
    Q_OBJECT

public:
    explicit ClientModel(gui::INodeInterface* node, QObject* parent = nullptr);
    ~ClientModel();

    // =========================================================================
    // Blockchain State
    // =========================================================================

    /**
     * Get the current block count (chain height).
     */
    int getNumBlocks() const;

    /**
     * Get the number of headers we have.
     */
    int getNumHeaders() const;

    /**
     * Get the hash of the best block.
     */
    QString getBestBlockHash() const;

    /**
     * Get the timestamp of the best block.
     */
    QDateTime getLastBlockDate() const;

    /**
     * Get verification progress (0.0 - 1.0).
     */
    double getVerificationProgress() const;

    /**
     * Check if we're in Initial Block Download.
     */
    bool isInInitialBlockDownload() const;

    // =========================================================================
    // Network State
    // =========================================================================

    /**
     * Get total number of connections.
     */
    int getNumConnections() const;

    /**
     * Get number of inbound connections.
     */
    int getNumConnectionsIn() const;

    /**
     * Get number of outbound connections.
     */
    int getNumConnectionsOut() const;

    /**
     * Check if network is active.
     */
    bool isNetworkActive() const;

    /**
     * Get the network name (main, test, signet, regtest).
     */
    QString getNetworkName() const;

    // =========================================================================
    // Mempool State
    // =========================================================================

    /**
     * Get number of transactions in mempool.
     */
    size_t getMempoolSize() const;

    /**
     * Get mempool memory usage in bytes.
     */
    size_t getMempoolBytes() const;

    /**
     * Get minimum fee rate to enter mempool.
     */
    double getMempoolMinFee() const;

    // =========================================================================
    // Data Directory
    // =========================================================================

    /**
     * Get the data directory path.
     */
    QString getDataDir() const;

    /**
     * Get blocks directory path.
     */
    QString getBlocksDir() const;

    // =========================================================================
    // Node Interface
    // =========================================================================

    /**
     * Get the underlying node interface.
     */
    gui::INodeInterface* node() const { return m_node; }

public Q_SLOTS:
    /**
     * Update cached values from node.
     * Called periodically by a timer.
     */
    void updateTimer();

    /**
     * Handle new block notification.
     */
    void onBlockConnected(int height, const QString& hash);

    /**
     * Handle peer count change.
     */
    void onPeersChanged(int count);

    /**
     * Handle IBD state change.
     */
    void onIBDStateChanged(bool inIBD);

Q_SIGNALS:
    /**
     * Emitted when block count changes.
     */
    void numBlocksChanged(int count, const QDateTime& blockDate, double progress, bool inIBD);

    /**
     * Emitted when connection count changes.
     */
    void numConnectionsChanged(int count);

    /**
     * Emitted when network becomes active/inactive.
     */
    void networkActiveChanged(bool active);

    /**
     * Emitted when mempool state changes.
     */
    void mempoolSizeChanged(size_t count, size_t bytes);

    /**
     * Emitted on any alert (network issues, etc.).
     */
    void alertsChanged(const QString& warnings);

    /**
     * Emitted when IBD state changes.
     */
    void ibdStateChanged(bool inIBD);

private:
    gui::INodeInterface* m_node;
    QTimer* m_updateTimer{nullptr};

    // Mutex for thread-safe cache access
    mutable QMutex m_cacheMutex;

    // Cached state (protected by m_cacheMutex)
    int m_cachedNumBlocks{-1};
    int m_cachedNumHeaders{-1};
    QString m_cachedBestBlockHash;
    QDateTime m_cachedBlockDate;
    double m_cachedProgress{0.0};
    bool m_cachedInIBD{true};
    int m_cachedNumConnections{0};
    size_t m_cachedMempoolSize{0};
    size_t m_cachedMempoolBytes{0};
};

#endif // INTCOIN_QT_CLIENTMODEL_H
