// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WIDGETS_NATSTATUSWIDGET_H
#define INTCOIN_QT_WIDGETS_NATSTATUSWIDGET_H

#include <QWidget>
#include <QString>

class QLabel;

namespace node { class Node; }

namespace gui {

class INodeInterface;

/**
 * NAT status indicator widget for the status bar.
 *
 * Shows the current NAT traversal status:
 * - Port mapping successful (external IP:port)
 * - Port mapping in progress
 * - Port mapping failed
 * - NAT traversal disabled
 */
class NATStatusWidget : public QWidget
{
    Q_OBJECT

public:
    explicit NATStatusWidget(QWidget* parent = nullptr);
    ~NATStatusWidget() override = default;

    /** Update status from node/PCP client */
    void updateFromNode(::node::Node* node);

    /** Update status from node interface (supports both local and RPC modes) */
    void updateFromInterface(INodeInterface* nodeInterface);

    /** Manually set status (for when PCP client is accessed directly) */
    void setStatus(bool enabled, bool success, const QString& externalAddr, int mappingCount);

    /** Getters for current state */
    bool isEnabled() const { return m_enabled; }
    bool isSuccess() const { return m_success; }
    QString externalAddress() const { return m_externalAddress; }
    int mappingCount() const { return m_mappingCount; }

Q_SIGNALS:
    /** Emitted when the widget is clicked */
    void clicked();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void setupUI();
    void updateDisplay();

    QLabel* m_iconLabel{nullptr};
    QLabel* m_textLabel{nullptr};

    // Current state
    bool m_enabled{false};
    bool m_success{false};
    QString m_externalAddress;
    int m_mappingCount{0};
};

} // namespace gui

#endif // INTCOIN_QT_WIDGETS_NATSTATUSWIDGET_H
