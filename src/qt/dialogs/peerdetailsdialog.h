// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_PEERDETAILSDIALOG_H
#define INTCOIN_QT_DIALOGS_PEERDETAILSDIALOG_H

#include <QDialog>

class QLabel;
class QTimer;

namespace gui {

class INodeInterface;

struct PeerInfo;

/**
 * Dialog showing detailed information about a connected peer.
 */
class PeerDetailsDialog : public QDialog {
    Q_OBJECT

public:
    explicit PeerDetailsDialog(INodeInterface* nodeInterface, int64_t peerId, QWidget* parent = nullptr);
    ~PeerDetailsDialog() override;

private Q_SLOTS:
    void updateDetails();
    void onDisconnect();
    void onBan();
    void onCopyAddress();

private:
    void setupUI();
    QString formatBytes(int64_t bytes) const;

    INodeInterface* m_nodeInterface{nullptr};
    int64_t m_peerId{0};
    QTimer* m_updateTimer{nullptr};

    // Labels for updating
    QLabel* m_idLabel{nullptr};
    QLabel* m_addressLabel{nullptr};
    QLabel* m_localAddressLabel{nullptr};
    QLabel* m_directionLabel{nullptr};
    QLabel* m_networkLabel{nullptr};
    QLabel* m_versionLabel{nullptr};
    QLabel* m_userAgentLabel{nullptr};
    QLabel* m_servicesLabel{nullptr};
    QLabel* m_startingHeightLabel{nullptr};
    QLabel* m_syncedHeadersLabel{nullptr};
    QLabel* m_syncedBlocksLabel{nullptr};
    QLabel* m_pingLabel{nullptr};
    QLabel* m_pingWaitLabel{nullptr};
    QLabel* m_bytesSentLabel{nullptr};
    QLabel* m_bytesRecvLabel{nullptr};
    QLabel* m_connTimeLabel{nullptr};
    QLabel* m_lastSendLabel{nullptr};
    QLabel* m_lastRecvLabel{nullptr};
    QLabel* m_banScoreLabel{nullptr};
    QLabel* m_permissionsLabel{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_PEERDETAILSDIALOG_H
