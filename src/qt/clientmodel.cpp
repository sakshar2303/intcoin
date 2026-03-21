// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
    QTimer* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &ClientModel::updateTimer);
    timer->start(1000);  // Update every second

    // Initial update
    updateTimer();
}

ClientModel::~ClientModel() = default;

// ============================================================================
// Blockchain State
// ============================================================================

int ClientModel::getNumBlocks() const
{
    return m_cachedNumBlocks;
}

int ClientModel::getNumHeaders() const
{
    return m_cachedNumHeaders;
}

QString ClientModel::getBestBlockHash() const
{
    return m_cachedBestBlockHash;
}

QDateTime ClientModel::getLastBlockDate() const
{
    return m_cachedBlockDate;
}

double ClientModel::getVerificationProgress() const
{
    return m_cachedProgress;
}

bool ClientModel::isInInitialBlockDownload() const
{
    return m_cachedInIBD;
}

// ============================================================================
// Network State
// ============================================================================

int ClientModel::getNumConnections() const
{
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
// Mempool State
// ============================================================================

size_t ClientModel::getMempoolSize() const
{
    return m_cachedMempoolSize;
}

size_t ClientModel::getMempoolBytes() const
{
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
        bool blocksChanged = (bcInfo->blocks != m_cachedNumBlocks);
        bool ibdChanged = (bcInfo->initialBlockDownload != m_cachedInIBD);

        m_cachedNumBlocks = bcInfo->blocks;
        m_cachedNumHeaders = bcInfo->headers;
        m_cachedBestBlockHash = bcInfo->bestBlockHash;
        m_cachedProgress = bcInfo->verificationProgress;
        m_cachedInIBD = bcInfo->initialBlockDownload;

        if (blocksChanged) {
            Q_EMIT numBlocksChanged(m_cachedNumBlocks, m_cachedBlockDate,
                                    m_cachedProgress, m_cachedInIBD);
        }

        if (ibdChanged) {
            Q_EMIT ibdStateChanged(m_cachedInIBD);
        }
    }

    // Update connection count
    auto connResult = m_node->GetConnectionCount();
    if (connResult && *connResult != m_cachedNumConnections) {
        m_cachedNumConnections = *connResult;
        Q_EMIT numConnectionsChanged(m_cachedNumConnections);
    }

    // Update mempool info
    auto mpInfo = m_node->GetMempoolInfo();
    if (mpInfo) {
        bool mpChanged = (mpInfo->size != m_cachedMempoolSize ||
                          mpInfo->bytes != m_cachedMempoolBytes);

        m_cachedMempoolSize = mpInfo->size;
        m_cachedMempoolBytes = mpInfo->bytes;

        if (mpChanged) {
            Q_EMIT mempoolSizeChanged(m_cachedMempoolSize, m_cachedMempoolBytes);
        }
    }
}

void ClientModel::onBlockConnected(int height, const QString& hash)
{
    m_cachedNumBlocks = height;
    m_cachedBestBlockHash = hash;
    m_cachedBlockDate = QDateTime::currentDateTime();

    Q_EMIT numBlocksChanged(height, m_cachedBlockDate, m_cachedProgress, m_cachedInIBD);
}

void ClientModel::onPeersChanged(int count)
{
    m_cachedNumConnections = count;
    Q_EMIT numConnectionsChanged(count);
}

void ClientModel::onIBDStateChanged(bool inIBD)
{
    if (m_cachedInIBD != inIBD) {
        m_cachedInIBD = inIBD;
        Q_EMIT ibdStateChanged(inIBD);
    }
}
