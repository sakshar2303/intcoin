// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/clientmodel.h>
#include <qt/nodeinterface.h>
#include <qt/guiutil.h>

#include <QDir>
#include <QTimer>

ClientModel::ClientModel(gui::INodeInterface* node, QObject* parent)
    : QObject(parent)
    , m_node(node)
{
    // Connect node signals to model slots
    if (m_node) {
        connect(m_node, &gui::INodeInterface::blockConnected,
                this, &ClientModel::onBlockConnected);
        connect(m_node, &gui::INodeInterface::peersChanged,
                this, &ClientModel::onPeersChanged);
        connect(m_node, &gui::INodeInterface::ibdStateChanged,
                this, &ClientModel::onIBDStateChanged);
    }

    // Set up periodic update timer
    m_updateTimer = new QTimer(this);
    connect(m_updateTimer, &QTimer::timeout, this, &ClientModel::updateTimer);
    m_updateTimer->start(1000);  // Update every second

    // Initial update
    updateTimer();
}

ClientModel::~ClientModel()
{
    // Stop timer to prevent callbacks after destruction begins
    if (m_updateTimer) {
        m_updateTimer->stop();
    }
}

// ============================================================================
// Blockchain State (thread-safe accessors)
// ============================================================================

int ClientModel::getNumBlocks() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedNumBlocks;
}

int ClientModel::getNumHeaders() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedNumHeaders;
}

QString ClientModel::getBestBlockHash() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedBestBlockHash;
}

QDateTime ClientModel::getLastBlockDate() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedBlockDate;
}

double ClientModel::getVerificationProgress() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedProgress;
}

bool ClientModel::isInInitialBlockDownload() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedInIBD;
}

// ============================================================================
// Network State (thread-safe accessors)
// ============================================================================

int ClientModel::getNumConnections() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedNumConnections;
}

int ClientModel::getNumConnectionsIn() const
{
    if (!m_node) return 0;

    auto result = m_node->GetNetworkInfo();
    if (!result) return 0;

    return result->connectionsIn;
}

int ClientModel::getNumConnectionsOut() const
{
    if (!m_node) return 0;

    auto result = m_node->GetNetworkInfo();
    if (!result) return 0;

    return result->connectionsOut;
}

bool ClientModel::isNetworkActive() const
{
    if (!m_node) return false;

    auto result = m_node->GetNetworkInfo();
    if (!result) return false;

    return result->networkActive;
}

QString ClientModel::getNetworkName() const
{
    if (!m_node) return "unknown";

    switch (m_node->GetNetwork()) {
        case gui::NetworkType::MAINNET: return "main";
        case gui::NetworkType::TESTNET: return "test";
        case gui::NetworkType::SIGNET: return "signet";
        case gui::NetworkType::REGTEST: return "regtest";
    }
    return "unknown";
}

// ============================================================================
// Mempool State (thread-safe accessors)
// ============================================================================

size_t ClientModel::getMempoolSize() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedMempoolSize;
}

size_t ClientModel::getMempoolBytes() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cachedMempoolBytes;
}

double ClientModel::getMempoolMinFee() const
{
    if (!m_node) return 0.0;

    auto result = m_node->GetMempoolInfo();
    if (!result) return 0.0;

    return result->minFeeRate;
}

// ============================================================================
// Data Directory
// ============================================================================

QString ClientModel::getDataDir() const
{
    return gui::GetDataDir();
}

QString ClientModel::getBlocksDir() const
{
    return gui::CombinePaths(gui::GetDataDir(), "blocks");
}

// ============================================================================
// Slots
// ============================================================================

void ClientModel::updateTimer()
{
    if (!m_node || !m_node->IsConnected()) return;

    // Update blockchain info
    auto bcInfo = m_node->GetBlockchainInfo();
    if (bcInfo) {
        bool blocksChanged = false;
        bool ibdChanged = false;
        int numBlocks;
        QDateTime blockDate;
        double progress;
        bool inIBD;

        {
            QMutexLocker locker(&m_cacheMutex);
            blocksChanged = (bcInfo->blocks != m_cachedNumBlocks);
            ibdChanged = (bcInfo->initialBlockDownload != m_cachedInIBD);

            m_cachedNumBlocks = bcInfo->blocks;
            m_cachedNumHeaders = bcInfo->headers;
            m_cachedBestBlockHash = bcInfo->bestBlockHash;
            m_cachedProgress = bcInfo->verificationProgress;
            m_cachedInIBD = bcInfo->initialBlockDownload;

            numBlocks = m_cachedNumBlocks;
            blockDate = m_cachedBlockDate;
            progress = m_cachedProgress;
            inIBD = m_cachedInIBD;
        }

        if (blocksChanged) {
            Q_EMIT numBlocksChanged(numBlocks, blockDate, progress, inIBD);
        }

        if (ibdChanged) {
            Q_EMIT ibdStateChanged(inIBD);
        }
    }

    // Update connection count
    auto connResult = m_node->GetConnectionCount();
    if (connResult) {
        int newCount = *connResult;
        bool changed = false;

        {
            QMutexLocker locker(&m_cacheMutex);
            if (newCount != m_cachedNumConnections) {
                m_cachedNumConnections = newCount;
                changed = true;
            }
        }

        if (changed) {
            Q_EMIT numConnectionsChanged(newCount);
        }
    }

    // Update mempool info
    auto mpInfo = m_node->GetMempoolInfo();
    if (mpInfo) {
        bool mpChanged = false;
        size_t size, bytes;

        {
            QMutexLocker locker(&m_cacheMutex);
            mpChanged = (mpInfo->size != m_cachedMempoolSize ||
                              mpInfo->bytes != m_cachedMempoolBytes);

            m_cachedMempoolSize = mpInfo->size;
            m_cachedMempoolBytes = mpInfo->bytes;

            size = m_cachedMempoolSize;
            bytes = m_cachedMempoolBytes;
        }

        if (mpChanged) {
            Q_EMIT mempoolSizeChanged(size, bytes);
        }
    }
}

void ClientModel::onBlockConnected(int height, const QString& hash)
{
    QDateTime blockDate;
    double progress;
    bool inIBD;

    {
        QMutexLocker locker(&m_cacheMutex);
        m_cachedNumBlocks = height;
        m_cachedBestBlockHash = hash;
        m_cachedBlockDate = QDateTime::currentDateTime();

        blockDate = m_cachedBlockDate;
        progress = m_cachedProgress;
        inIBD = m_cachedInIBD;
    }

    Q_EMIT numBlocksChanged(height, blockDate, progress, inIBD);
}

void ClientModel::onPeersChanged(int count)
{
    {
        QMutexLocker locker(&m_cacheMutex);
        m_cachedNumConnections = count;
    }
    Q_EMIT numConnectionsChanged(count);
}

void ClientModel::onIBDStateChanged(bool inIBD)
{
    bool changed = false;

    {
        QMutexLocker locker(&m_cacheMutex);
        if (m_cachedInIBD != inIBD) {
            m_cachedInIBD = inIBD;
            changed = true;
        }
    }

    if (changed) {
        Q_EMIT ibdStateChanged(inIBD);
    }
}
