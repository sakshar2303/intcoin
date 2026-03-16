// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MININGPAGE_H
#define INTCOIN_QT_MININGPAGE_H

#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>
#include <primitives/uint256.h>

#include <QWidget>

#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace gui {

class AddressTableModel;

/**
 * Mining configuration and status page.
 *
 * Provides UI for:
 * - Starting/stopping mining
 * - Selecting mining address (from wallet or generate new)
 * - Configuring thread count
 * - Monitoring hash rate and blocks found
 * - Detecting chain tip changes
 */
class MiningPage : public QWidget {
    Q_OBJECT

public:
    explicit MiningPage(QWidget* parent = nullptr);
    ~MiningPage() override = default;

    /**
     * Set the address model for wallet address iteration.
     */
    void SetAddressTableModel(AddressTableModel* model);

    /**
     * Set the display unit for amounts.
     */
    void SetDisplayUnit(UnitDisplayType unit);

public Q_SLOTS:
    /**
     * Update mining status from backend.
     *
     * @param mining True if currently mining
     * @param hashRate Current hash rate in H/s
     * @param blocksFound Number of blocks found this session
     */
    void SetMiningStatus(bool mining, double hashRate, int blocksFound);

    /**
     * Update chain tip information for tip change detection.
     *
     * @param height Current chain height
     * @param hash Current tip block hash
     * @param time Tip block timestamp
     */
    void SetChainTip(int height, const uint256& hash, int64_t time);

    /**
     * Update network hash rate estimate.
     *
     * @param networkHashRate Network-wide hash rate in H/s
     */
    void SetNetworkHashRate(double networkHashRate);

    /**
     * Update total mined amount.
     *
     * @param totalMined Total INT mined by this wallet
     */
    void SetTotalMined(CAmount totalMined);

    /**
     * Refresh the address list from wallet.
     */
    void RefreshAddresses();

    /**
     * Update IBD (Initial Block Download) state.
     *
     * When in IBD, mining is disabled to prevent mining on an outdated chain.
     *
     * @param inIBD True if node is syncing, false when caught up
     */
    void SetIBDState(bool inIBD);

Q_SIGNALS:
    /**
     * Emitted when user requests to start/stop mining.
     *
     * @param enable True to start mining, false to stop
     * @param address Mining reward address
     * @param threads Number of threads to use
     */
    void miningRequested(bool enable, const QString& address, int threads);

    /**
     * Emitted when user requests to generate a new address.
     */
    void generateAddressRequested();

    /**
     * Emitted when chain tip changes (for template refresh).
     */
    void tipChanged(int height, const uint256& hash);

private Q_SLOTS:
    void OnStartStopClicked();
    void OnGenerateAddressClicked();
    void OnAddressSelected(int index);
    void OnThreadCountChanged(int value);
    void OnTipCheckTimer();

private:
    void SetupUI();
    void UpdateUI();
    void UpdateHashRateDisplay();
    void UpdateEstimatedEarnings();
    void PopulateAddressCombo();
    QString FormatHashRate(double hashRate) const;
    QString FormatAmount(CAmount amount) const;

    // UI elements
    QVBoxLayout* mainLayout_{nullptr};

    // Address selection section
    QLabel* addressLabel_{nullptr};
    QComboBox* addressCombo_{nullptr};
    QPushButton* generateAddressBtn_{nullptr};

    // Thread configuration
    QLabel* threadsLabel_{nullptr};
    QSpinBox* threadSpinBox_{nullptr};
    QLabel* cpuCountLabel_{nullptr};

    // Control buttons
    QPushButton* startStopBtn_{nullptr};

    // IBD warning
    QLabel* ibdWarningLabel_{nullptr};

    // Status display
    QLabel* statusLabel_{nullptr};
    QLabel* hashRateLabel_{nullptr};
    QLabel* networkHashRateLabel_{nullptr};
    QLabel* blocksFoundLabel_{nullptr};
    QLabel* totalMinedLabel_{nullptr};
    QLabel* estimatedEarningsLabel_{nullptr};

    // Chain tip display (for tip change detection)
    QLabel* tipHeightLabel_{nullptr};
    QLabel* tipHashLabel_{nullptr};
    QLabel* tipTimeLabel_{nullptr};
    QLabel* tipChangeIndicator_{nullptr};

    // Progress display
    QProgressBar* miningProgress_{nullptr};

    // Tip change detection timer
    QTimer* tipCheckTimer_{nullptr};

    // Models
    AddressTableModel* addressModel_{nullptr};

    // State
    bool isMining_{false};
    bool inIBD_{true};  // Assume IBD until told otherwise
    double currentHashRate_{0.0};
    double networkHashRate_{0.0};
    int blocksFound_{0};
    CAmount totalMined_{0};
    UnitDisplayType displayUnit_{UnitDisplayType::INT};

    // Chain tip tracking for change detection
    int lastTipHeight_{-1};
    uint256 lastTipHash_;
    int tipChangeCount_{0};

    // Available addresses from wallet
    std::vector<QString> walletAddresses_;
};

} // namespace gui

#endif // INTCOIN_QT_MININGPAGE_H
