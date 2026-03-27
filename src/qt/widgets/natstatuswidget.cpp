// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/widgets/natstatuswidget.h>
#include <qt/guiconstants.h>
#include <qt/nodeinterface.h>

#include <net/pcp.h>
#include <node/node.h>
#include <util/logging.h>

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>

namespace gui {

NATStatusWidget::NATStatusWidget(QWidget* parent)
    : QWidget(parent)
{
    setupUI();
    LOG_DEBUG(logging::Category::NET, "NATStatusWidget initialized");
}

void NATStatusWidget::setupUI()
{
    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 0, 4, 0);
    layout->setSpacing(4);

    m_iconLabel = new QLabel(this);
    m_iconLabel->setFixedSize(16, 16);
    layout->addWidget(m_iconLabel);

    m_textLabel = new QLabel(this);
    layout->addWidget(m_textLabel);

    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Click for NAT traversal details"));

    updateDisplay();
}

void NATStatusWidget::updateFromNode(::node::Node* node)
{
    // Check if PCP client is initialized
    auto& pcpClient = net::GetPCPClient();

    if (!pcpClient.IsInitialized()) {
        setStatus(false, false, QString(), 0);
        return;
    }

    // Get mappings
    auto mappings = pcpClient.GetMappings();
    bool hasMappings = !mappings.empty();

    // Get external address
    QString externalAddr;
    auto extAddr = pcpClient.GetExternalAddress();
    if (extAddr.has_value()) {
        externalAddr = QString::fromStdString(extAddr->ToStringAddr());
        // If we have mappings, add the port
        if (hasMappings && !mappings.empty()) {
            externalAddr += QString(":%1").arg(mappings[0].externalAddr.GetPort());
        }
    }

    setStatus(true, hasMappings, externalAddr, static_cast<int>(mappings.size()));
}

void NATStatusWidget::updateFromInterface(INodeInterface* nodeInterface)
{
    if (!nodeInterface) {
        setStatus(false, false, QString(), 0);
        return;
    }

    // NAT/PCP status is only available in local mode
    // In RPC mode, we don't have access to the local PCP client
    if (!nodeInterface->IsLocal()) {
        // In RPC mode, hide or show as unavailable
        setStatus(false, false, QString(), 0);
        return;
    }

    // For local mode, use the global PCP client
    auto& pcpClient = net::GetPCPClient();

    if (!pcpClient.IsInitialized()) {
        setStatus(false, false, QString(), 0);
        return;
    }

    // Get mappings
    auto mappings = pcpClient.GetMappings();
    bool hasMappings = !mappings.empty();

    // Get external address
    QString externalAddr;
    auto extAddr = pcpClient.GetExternalAddress();
    if (extAddr.has_value()) {
        externalAddr = QString::fromStdString(extAddr->ToStringAddr());
        // If we have mappings, add the port
        if (hasMappings && !mappings.empty()) {
            externalAddr += QString(":%1").arg(mappings[0].externalAddr.GetPort());
        }
    }

    setStatus(true, hasMappings, externalAddr, static_cast<int>(mappings.size()));
}

void NATStatusWidget::setStatus(bool enabled, bool success, const QString& externalAddr, int mappingCount)
{
    m_enabled = enabled;
    m_success = success;
    m_externalAddress = externalAddr;
    m_mappingCount = mappingCount;
    updateDisplay();
}

void NATStatusWidget::updateDisplay()
{
    QString iconChar;
    QString color;
    QString text;
    QString tooltip;

    if (!m_enabled) {
        // NAT traversal disabled
        iconChar = QString::fromUtf8("\xE2\x9D\x8C");  // Cross mark
        color = "#9ca3af";  // Gray
        text = tr("NAT disabled");
        tooltip = tr("NAT traversal (PCP/NAT-PMP) is disabled.\n"
                     "Inbound connections may not work behind NAT.");
    } else if (m_success && !m_externalAddress.isEmpty()) {
        // Port mapping successful
        iconChar = QString::fromUtf8("\xE2\x9C\x93");  // Check mark
        color = colors::SUCCESS;
        text = tr("NAT: %1").arg(m_externalAddress);
        tooltip = tr("Port mapping successful.\n"
                     "External address: %1\n"
                     "Active mappings: %2\n\n"
                     "Inbound connections should work.")
                     .arg(m_externalAddress)
                     .arg(m_mappingCount);
    } else if (m_success && m_mappingCount > 0) {
        // Mappings exist but no external address known yet
        iconChar = QString::fromUtf8("\xE2\x9C\x93");
        color = colors::SUCCESS;
        text = tr("NAT mapped");
        tooltip = tr("Port mapping successful.\n"
                     "Active mappings: %1\n\n"
                     "Inbound connections should work.")
                     .arg(m_mappingCount);
    } else {
        // NAT traversal enabled but no mappings yet or failed
        iconChar = QString::fromUtf8("\xE2\x9A\xA0");  // Warning sign
        color = colors::WARNING;
        text = tr("NAT pending");
        tooltip = tr("NAT traversal is enabled but no port mappings are active.\n"
                     "This may indicate:\n"
                     "- Router doesn't support PCP/NAT-PMP\n"
                     "- Port mapping is in progress\n"
                     "- Connection to gateway failed\n\n"
                     "Inbound connections may not work.");
    }

    m_iconLabel->setText(iconChar);
    m_iconLabel->setStyleSheet(QString("color: %1; font-weight: bold;").arg(color));
    m_textLabel->setText(text);
    m_textLabel->setStyleSheet(QString("color: %1;").arg(color));
    setToolTip(tooltip);

    LOG_DEBUG(logging::Category::NET,
        logging::FormatLogMessage("NAT status updated: enabled=%d, success=%d, external=%s, mappings=%d",
            m_enabled, m_success, m_externalAddress.toStdString().c_str(), m_mappingCount));
}

void NATStatusWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        Q_EMIT clicked();
    }
    QWidget::mousePressEvent(event);
}

void NATStatusWidget::enterEvent(QEnterEvent* event)
{
    // Could add hover effect here
    QWidget::enterEvent(event);
}

void NATStatusWidget::leaveEvent(QEvent* event)
{
    // Could remove hover effect here
    QWidget::leaveEvent(event);
}

} // namespace gui
