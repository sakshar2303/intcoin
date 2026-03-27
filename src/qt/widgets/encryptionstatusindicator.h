// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WIDGETS_ENCRYPTIONSTATUSINDICATOR_H
#define INTCOIN_QT_WIDGETS_ENCRYPTIONSTATUSINDICATOR_H

#include <QWidget>

class QLabel;

namespace node { class Node; }

namespace gui {

class INodeInterface;

/**
 * Widget showing wallet encryption/lock status in status bar.
 *
 * Shows a lock icon indicating:
 * - Open lock: Wallet is not encrypted
 * - Closed lock: Wallet is encrypted and locked
 * - Open lock with key: Wallet is encrypted and unlocked
 */
class EncryptionStatusIndicator : public QWidget
{
    Q_OBJECT

public:
    enum class Status {
        NOT_ENCRYPTED,  // No encryption
        LOCKED,         // Encrypted and locked
        UNLOCKED        // Encrypted and unlocked
    };

    explicit EncryptionStatusIndicator(QWidget* parent = nullptr);
    ~EncryptionStatusIndicator() override = default;

    /** Set the current status */
    void setStatus(Status status);

    /** Get the current status */
    Status status() const { return m_status; }

    /** Update status from node */
    void updateFromNode(::node::Node* node);

    /** Update status from node interface (supports both local and RPC modes) */
    void updateFromInterface(INodeInterface* nodeInterface);

Q_SIGNALS:
    /** Emitted when user clicks the indicator */
    void clicked();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void updateDisplay();

    Status m_status{Status::NOT_ENCRYPTED};
    QLabel* m_iconLabel{nullptr};
    QLabel* m_textLabel{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_WIDGETS_ENCRYPTIONSTATUSINDICATOR_H
