// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/widgets/encryptionstatusindicator.h>
#include <qt/guiconstants.h>
#include <qt/nodeinterface.h>

#include <node/node.h>
#include <wallet/walletmanager.h>

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>

namespace gui {

EncryptionStatusIndicator::EncryptionStatusIndicator(QWidget* parent)
    : QWidget(parent)
{
    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->setSpacing(4);

    m_iconLabel = new QLabel(this);
    m_iconLabel->setFixedSize(icons::SIZE_STATUS, icons::SIZE_STATUS);
    layout->addWidget(m_iconLabel);

    m_textLabel = new QLabel(this);
    layout->addWidget(m_textLabel);

    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Click to manage wallet encryption"));

    updateDisplay();
}

void EncryptionStatusIndicator::setStatus(Status status)
{
    if (m_status != status) {
        m_status = status;
        updateDisplay();
    }
}

void EncryptionStatusIndicator::updateFromNode(::node::Node* node)
{
    if (!node || !node->HasWallet()) {
        setStatus(Status::NOT_ENCRYPTED);
        return;
    }

    auto* walletMgr = node->GetWalletManager();
    if (!walletMgr) {
        setStatus(Status::NOT_ENCRYPTED);
        return;
    }

    auto state = walletMgr->GetState();
    switch (state) {
        case wallet::WalletState::LOCKED:
            setStatus(Status::LOCKED);
            break;
        case wallet::WalletState::UNLOCKED:
            setStatus(Status::UNLOCKED);
            break;
        case wallet::WalletState::UNENCRYPTED:
        default:
            setStatus(Status::NOT_ENCRYPTED);
            break;
    }
}

void EncryptionStatusIndicator::updateFromInterface(INodeInterface* nodeInterface)
{
    if (!nodeInterface || !nodeInterface->HasWallet()) {
        setStatus(Status::NOT_ENCRYPTED);
        return;
    }

    auto state = nodeInterface->GetWalletState();
    switch (state) {
        case wallet::WalletState::LOCKED:
            setStatus(Status::LOCKED);
            break;
        case wallet::WalletState::UNLOCKED:
            setStatus(Status::UNLOCKED);
            break;
        case wallet::WalletState::UNENCRYPTED:
        default:
            setStatus(Status::NOT_ENCRYPTED);
            break;
    }
}

void EncryptionStatusIndicator::updateDisplay()
{
    QString iconChar;
    QString text;
    QString color;
    QString tooltip;

    switch (m_status) {
        case Status::NOT_ENCRYPTED:
            iconChar = QString::fromUtf8("\xF0\x9F\x94\x93");  // Open lock emoji
            text = tr("Not Encrypted");
            color = colors::WARNING;
            tooltip = tr("Wallet is not encrypted. Click to encrypt.");
            break;

        case Status::LOCKED:
            iconChar = QString::fromUtf8("\xF0\x9F\x94\x92");  // Locked emoji
            text = tr("Locked");
            color = colors::SUCCESS;
            tooltip = tr("Wallet is encrypted and locked. Click to unlock.");
            break;

        case Status::UNLOCKED:
            iconChar = QString::fromUtf8("\xF0\x9F\x94\x93");  // Open lock emoji
            text = tr("Unlocked");
            color = colors::INFO;
            tooltip = tr("Wallet is encrypted and unlocked. Click to lock.");
            break;
    }

    m_iconLabel->setText(iconChar);
    m_textLabel->setText(text);
    m_textLabel->setStyleSheet(QString("QLabel { color: %1; }").arg(color));
    setToolTip(tooltip);
}

void EncryptionStatusIndicator::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        Q_EMIT clicked();
    }
    QWidget::mousePressEvent(event);
}

void EncryptionStatusIndicator::enterEvent(QEnterEvent* event)
{
    // Could add hover effect here
    QWidget::enterEvent(event);
}

void EncryptionStatusIndicator::leaveEvent(QEvent* event)
{
    QWidget::leaveEvent(event);
}

} // namespace gui
