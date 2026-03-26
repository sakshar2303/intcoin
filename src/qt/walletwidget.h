// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WALLETWIDGET_H
#define INTCOIN_QT_WALLETWIDGET_H

#include <QWidget>
#include <consensus/amount.h>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace node {
class Node;
}

namespace gui {

/**
 * Widget showing wallet balance and addresses.
 */
class WalletWidget : public QWidget {
    Q_OBJECT

public:
    explicit WalletWidget(node::Node* node, QWidget* parent = nullptr);
    ~WalletWidget() override = default;

    void updateDisplay();
    void generateNewAddress();

private Q_SLOTS:
    void onCopyAddress();
    void onAddressSelected();

private:
    void setupUI();
    void loadAddresses();

    node::Node* m_node{nullptr};

    // Balance display
    QLabel* m_balanceLabel{nullptr};
    QLabel* m_pendingLabel{nullptr};
    QLabel* m_immatureLabel{nullptr};
    QLabel* m_totalLabel{nullptr};

    // Address section
    QLineEdit* m_currentAddress{nullptr};
    QPushButton* m_copyBtn{nullptr};
    QPushButton* m_newAddrBtn{nullptr};
    QListWidget* m_addressList{nullptr};

    CAmount m_lastBalance{0};
};

} // namespace gui

#endif // INTCOIN_QT_WALLETWIDGET_H
