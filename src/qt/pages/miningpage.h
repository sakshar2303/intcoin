// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PAGES_MININGPAGE_H
#define INTCOIN_QT_PAGES_MININGPAGE_H

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

namespace gui {

class INodeInterface;

/**
 * Mining control page for CPU mining.
 *
 * Features:
 * - Start/stop mining
 * - Thread count selection
 * - Mining address selection
 * - Real-time hashrate display
 * - Mining statistics
 */
class MiningPage : public QWidget {
    Q_OBJECT

public:
    explicit MiningPage(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~MiningPage() override = default;

private Q_SLOTS:
    void onStartMining();
    void onStopMining();
    void onThreadsChanged(int value);
    void updateStats();

private:
    void setupUI();
    void updateMiningState();
    void refreshAddresses();

    INodeInterface* m_nodeInterface{nullptr};
    QTimer* m_updateTimer{nullptr};

    // Mining controls
    QComboBox* m_addressCombo{nullptr};
    QSlider* m_threadsSlider{nullptr};
    QSpinBox* m_threadsSpin{nullptr};
    QPushButton* m_startBtn{nullptr};
    QPushButton* m_stopBtn{nullptr};

    // Status display
    QLabel* m_statusLabel{nullptr};
    QLabel* m_hashrateLabel{nullptr};
    QLabel* m_blocksFoundLabel{nullptr};
    QLabel* m_lastBlockLabel{nullptr};
    QLabel* m_networkDiffLabel{nullptr};
    QLabel* m_networkHashrateLabel{nullptr};

    // State
    bool m_isMining{false};
};

} // namespace gui

#endif // INTCOIN_QT_PAGES_MININGPAGE_H
