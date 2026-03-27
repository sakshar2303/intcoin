// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_OPENCHANNELDIALOG_H
#define INTCOIN_QT_DIALOGS_OPENCHANNELDIALOG_H

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace gui {

class INodeInterface;

/**
 * Dialog for opening a new Lightning channel.
 *
 * Allows user to specify peer, funding amount, push amount, and privacy settings.
 */
class OpenChannelDialog : public QDialog
{
    Q_OBJECT

public:
    explicit OpenChannelDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~OpenChannelDialog() override = default;

    /** Pre-fill peer node ID */
    void setNodeId(const QString& nodeId);

Q_SIGNALS:
    /** Emitted when channel is successfully opened */
    void channelOpened(const QString& channelId);

private Q_SLOTS:
    void onOpenChannel();
    void onPeerSelected(int index);
    void updateOpenButtonState();

private:
    void setupUI();
    void loadConnectedPeers();

    INodeInterface* m_nodeInterface{nullptr};

    // UI elements
    QComboBox* m_peerCombo{nullptr};
    QLineEdit* m_nodeIdEdit{nullptr};
    QDoubleSpinBox* m_amountSpin{nullptr};
    QDoubleSpinBox* m_pushAmountSpin{nullptr};
    QCheckBox* m_privateCheck{nullptr};
    QLabel* m_balanceLabel{nullptr};
    QLabel* m_errorLabel{nullptr};
    QPushButton* m_openBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_OPENCHANNELDIALOG_H
