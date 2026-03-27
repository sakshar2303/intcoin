// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_CLOSECHANNELDIALOG_H
#define INTCOIN_QT_DIALOGS_CLOSECHANNELDIALOG_H

#include <qt/nodeinterface.h>

#include <QDialog>

class QCheckBox;
class QLabel;
class QPushButton;
class QRadioButton;

namespace gui {

class INodeInterface;

/**
 * Dialog for closing a Lightning channel.
 *
 * Supports both cooperative and force close options.
 */
class CloseChannelDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CloseChannelDialog(INodeInterface* nodeInterface,
                                 const LightningChannel& channel,
                                 QWidget* parent = nullptr);
    ~CloseChannelDialog() override = default;

Q_SIGNALS:
    /** Emitted when channel close is initiated */
    void channelClosed(const QString& channelId, const QString& closingTxId);

private Q_SLOTS:
    void onCloseChannel();
    void updateWarnings();

private:
    void setupUI();

    INodeInterface* m_nodeInterface{nullptr};
    LightningChannel m_channel;

    // UI elements
    QLabel* m_channelInfoLabel{nullptr};
    QLabel* m_balanceLabel{nullptr};
    QRadioButton* m_cooperativeRadio{nullptr};
    QRadioButton* m_forceRadio{nullptr};
    QLabel* m_warningLabel{nullptr};
    QPushButton* m_closeBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_CLOSECHANNELDIALOG_H
