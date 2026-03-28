// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PAGES_LIGHTNINGPAGE_H
#define INTCOIN_QT_PAGES_LIGHTNINGPAGE_H

#include <QWidget>

class QLabel;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTableView;

namespace gui {

class INodeInterface;
class LightningChannelModel;
class LightningPaymentModel;
class LightningPeerModel;

/**
 * Main Lightning Network page.
 *
 * Provides interface for managing Lightning channels, sending payments,
 * and creating/viewing invoices.
 */
class LightningPage : public QWidget
{
    Q_OBJECT

public:
    explicit LightningPage(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~LightningPage() override;

    /** Refresh all Lightning data */
    void refresh();

Q_SIGNALS:
    /** Emitted when Lightning status changes */
    void lightningStatusChanged(bool enabled);

private Q_SLOTS:
    void onOpenChannel();
    void onCloseChannel();
    void onChannelContextMenu(const QPoint& pos);
    void onChannelDoubleClicked(const QModelIndex& index);

    void onCreateInvoice();
    void onPayInvoice();
    void onPaymentContextMenu(const QPoint& pos);

    void onConnectPeer();
    void onDisconnectPeer();

    void onLightningStateChanged(bool enabled);

private:
    void setupUI();
    void setupOverviewTab(QWidget* tab);
    void setupChannelsTab(QWidget* tab);
    void setupPaymentsTab(QWidget* tab);
    void setupPeersTab(QWidget* tab);
    void updateOverview();
    void updatePeerList();

    INodeInterface* m_nodeInterface{nullptr};

    // Main layout
    QStackedWidget* m_stack{nullptr};
    QWidget* m_disabledPage{nullptr};
    QWidget* m_mainPage{nullptr};
    QTabWidget* m_tabs{nullptr};

    // Overview tab
    QLabel* m_nodeIdLabel{nullptr};
    QLabel* m_aliasLabel{nullptr};
    QLabel* m_syncedLabel{nullptr};
    QLabel* m_channelsLabel{nullptr};
    QLabel* m_localBalanceLabel{nullptr};
    QLabel* m_remoteBalanceLabel{nullptr};
    QLabel* m_capacityLabel{nullptr};

    // Channels tab
    QTableView* m_channelTable{nullptr};
    LightningChannelModel* m_channelModel{nullptr};
    QPushButton* m_openChannelBtn{nullptr};
    QPushButton* m_closeChannelBtn{nullptr};

    // Payments tab
    QTableView* m_paymentTable{nullptr};
    LightningPaymentModel* m_paymentModel{nullptr};
    QPushButton* m_createInvoiceBtn{nullptr};
    QPushButton* m_payInvoiceBtn{nullptr};

    // Peers tab
    QTableView* m_peerTable{nullptr};
    LightningPeerModel* m_peerModel{nullptr};
    QPushButton* m_connectPeerBtn{nullptr};
    QPushButton* m_disconnectPeerBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_PAGES_LIGHTNINGPAGE_H
