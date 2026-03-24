// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/startupdialog.h>
#include <qt/guiconstants.h>

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace gui {

StartupDialog::StartupDialog(QWidget* parent)
    : QDialog(parent)
{
    SetupUI();
}

StartupDialog::~StartupDialog() = default;

void StartupDialog::SetDetectedNodes(const std::vector<DetectedNode>& nodes)
{
    m_detectedNodes = nodes;

    m_detectedCombo->clear();

    if (nodes.empty()) {
        m_detectedCombo->addItem(tr("No running nodes found"));
        m_detectedCombo->setEnabled(false);
        m_detectRadio->setEnabled(false);

        // Default to embedded mode
        m_embeddedRadio->setChecked(true);
    } else {
        for (const auto& node : nodes) {
            m_detectedCombo->addItem(node.DisplayString());
        }
        m_detectedCombo->setEnabled(true);
        m_detectRadio->setEnabled(true);
        m_detectRadio->setChecked(true);
    }

    OnModeChanged();
}

void StartupDialog::SetNetwork(NetworkType network)
{
    m_network = network;

    uint16_t defaultPort = NodeDetector::GetDefaultRpcPort(network);
    m_portEdit->setText(QString::number(defaultPort));
}

void StartupDialog::ShowProgress(double percent, const QString& message)
{
    m_stack->setCurrentWidget(m_progressPage);

    m_progressBar->setValue(static_cast<int>(percent));
    m_progressMessage->setText(message);
}

void StartupDialog::ShowError(const QString& error)
{
    m_stack->setCurrentWidget(m_selectionPage);

    m_progressLabel->setText(QString("<span style='color: %1;'>%2</span>")
                              .arg(colors::COLOR_ERROR, error));
}

DetectedNode StartupDialog::GetSelectedNode() const
{
    if (m_detectRadio->isChecked()) {
        int idx = m_detectedCombo->currentIndex();
        if (idx >= 0 && idx < static_cast<int>(m_detectedNodes.size())) {
            return m_detectedNodes[idx];
        }
    } else if (m_customRadio->isChecked()) {
        DetectedNode node;
        node.host = m_hostEdit->text().trimmed();
        node.rpcPort = m_portEdit->text().toUShort();
        node.rpcUser = m_userEdit->text();
        node.rpcPassword = m_passwordEdit->text();
        node.network = m_network;
        return node;
    }

    return DetectedNode();
}

EmbeddedNodeConfig StartupDialog::GetEmbeddedConfig() const
{
    EmbeddedNodeConfig config;
    config.network = m_network;
    config.port = NodeDetector::GetDefaultP2PPort(m_network);
    config.rpcPort = NodeDetector::GetDefaultRpcPort(m_network);
    return config;
}

void StartupDialog::SetupUI()
{
    setWindowTitle(tr("INTcoin - Startup"));
    setMinimumWidth(500);
    setModal(true);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Logo/title
    QLabel* titleLabel = new QLabel(tr("INTcoin Core"), this);
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    titleLabel->setAlignment(Qt::AlignCenter);
    mainLayout->addWidget(titleLabel);

    QLabel* subtitleLabel = new QLabel(tr("Post-Quantum Cryptocurrency"), this);
    subtitleLabel->setAlignment(Qt::AlignCenter);
    subtitleLabel->setStyleSheet(QString("color: %1;").arg(colors::INFO));
    mainLayout->addWidget(subtitleLabel);

    mainLayout->addSpacing(20);

    // Stacked widget for pages
    m_stack = new QStackedWidget(this);
    mainLayout->addWidget(m_stack);

    SetupSelectionPage();
    SetupProgressPage();

    m_stack->setCurrentWidget(m_selectionPage);
}

void StartupDialog::SetupSelectionPage()
{
    m_selectionPage = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_selectionPage);

    // Status label for errors
    m_progressLabel = new QLabel(this);
    m_progressLabel->setWordWrap(true);
    layout->addWidget(m_progressLabel);

    // === Detected Nodes Option ===
    m_detectRadio = new QRadioButton(tr("Connect to running node"), m_selectionPage);
    m_detectRadio->setToolTip(tr("Connect to an INTcoin node already running on your network"));
    layout->addWidget(m_detectRadio);

    QWidget* detectWidget = new QWidget(m_selectionPage);
    QVBoxLayout* detectLayout = new QVBoxLayout(detectWidget);
    detectLayout->setContentsMargins(30, 5, 0, 10);

    m_detectedCombo = new QComboBox(detectWidget);
    m_detectedCombo->addItem(tr("Scanning for nodes..."));
    m_detectedCombo->setEnabled(false);
    connect(m_detectedCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &StartupDialog::OnDetectedNodeChanged);
    detectLayout->addWidget(m_detectedCombo);

    m_detectedInfoLabel = new QLabel(detectWidget);
    m_detectedInfoLabel->setStyleSheet(QString("color: %1; font-size: 10pt;").arg(colors::INFO));
    detectLayout->addWidget(m_detectedInfoLabel);

    layout->addWidget(detectWidget);

    // === Custom Connection Option ===
    m_customRadio = new QRadioButton(tr("Connect to custom node"), m_selectionPage);
    m_customRadio->setToolTip(tr("Enter connection details for a remote node"));
    layout->addWidget(m_customRadio);

    QWidget* customWidget = new QWidget(m_selectionPage);
    QFormLayout* customLayout = new QFormLayout(customWidget);
    customLayout->setContentsMargins(30, 5, 0, 10);

    m_hostEdit = new QLineEdit("127.0.0.1", customWidget);
    customLayout->addRow(tr("Host:"), m_hostEdit);

    m_portEdit = new QLineEdit("2211", customWidget);
    m_portEdit->setMaximumWidth(80);
    customLayout->addRow(tr("Port:"), m_portEdit);

    m_userEdit = new QLineEdit(customWidget);
    m_userEdit->setPlaceholderText(tr("Leave empty for cookie auth"));
    customLayout->addRow(tr("User:"), m_userEdit);

    m_passwordEdit = new QLineEdit(customWidget);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    customLayout->addRow(tr("Password:"), m_passwordEdit);

    layout->addWidget(customWidget);

    // === Embedded Node Option ===
    m_embeddedRadio = new QRadioButton(tr("Start standalone full node"), m_selectionPage);
    m_embeddedRadio->setToolTip(tr("Run a full INTcoin node within this application"));
    layout->addWidget(m_embeddedRadio);

    QLabel* embeddedInfo = new QLabel(
        tr("This will download the blockchain and participate in the network. "
           "Requires disk space and network bandwidth."),
        m_selectionPage);
    embeddedInfo->setWordWrap(true);
    embeddedInfo->setStyleSheet(QString("color: %1; font-size: 10pt; margin-left: 30px;").arg(colors::INFO));
    layout->addWidget(embeddedInfo);

    layout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_cancelBtn = new QPushButton(tr("Cancel"), m_selectionPage);
    connect(m_cancelBtn, &QPushButton::clicked, this, [this]() {
        m_result = Result::CANCELLED;
        Q_EMIT cancelRequested();
        reject();
    });
    buttonLayout->addWidget(m_cancelBtn);

    buttonLayout->addStretch();

    m_connectBtn = new QPushButton(tr("Connect"), m_selectionPage);
    m_connectBtn->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 4px; padding: 8px 20px; }"
        "QPushButton:hover { background: %2; }"
        "QPushButton:disabled { background: #666; }"
    ).arg(colors::PURPLE, colors::CYAN));
    connect(m_connectBtn, &QPushButton::clicked, this, &StartupDialog::OnConnectClicked);
    buttonLayout->addWidget(m_connectBtn);

    m_startBtn = new QPushButton(tr("Start Node"), m_selectionPage);
    m_startBtn->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 4px; padding: 8px 20px; }"
        "QPushButton:hover { background: %2; }"
    ).arg(colors::SUCCESS, colors::INFO));
    connect(m_startBtn, &QPushButton::clicked, this, &StartupDialog::OnStartClicked);
    buttonLayout->addWidget(m_startBtn);

    layout->addLayout(buttonLayout);

    // Connect radio buttons
    connect(m_detectRadio, &QRadioButton::toggled, this, &StartupDialog::OnModeChanged);
    connect(m_customRadio, &QRadioButton::toggled, this, &StartupDialog::OnModeChanged);
    connect(m_embeddedRadio, &QRadioButton::toggled, this, &StartupDialog::OnModeChanged);

    // Set default
    m_detectRadio->setChecked(true);
    OnModeChanged();

    m_stack->addWidget(m_selectionPage);
}

void StartupDialog::SetupProgressPage()
{
    m_progressPage = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_progressPage);
    layout->setAlignment(Qt::AlignCenter);

    QLabel* spinnerLabel = new QLabel(tr("Initializing..."), m_progressPage);
    spinnerLabel->setAlignment(Qt::AlignCenter);
    QFont font = spinnerLabel->font();
    font.setPointSize(14);
    spinnerLabel->setFont(font);
    layout->addWidget(spinnerLabel);

    layout->addSpacing(20);

    m_progressBar = new QProgressBar(m_progressPage);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setMinimumWidth(300);
    layout->addWidget(m_progressBar);

    m_progressMessage = new QLabel(m_progressPage);
    m_progressMessage->setAlignment(Qt::AlignCenter);
    m_progressMessage->setStyleSheet(QString("color: %1;").arg(colors::INFO));
    layout->addWidget(m_progressMessage);

    layout->addSpacing(20);

    m_progressCancelBtn = new QPushButton(tr("Cancel"), m_progressPage);
    connect(m_progressCancelBtn, &QPushButton::clicked, this, [this]() {
        m_result = Result::CANCELLED;
        Q_EMIT cancelRequested();
        reject();
    });
    layout->addWidget(m_progressCancelBtn, 0, Qt::AlignCenter);

    m_stack->addWidget(m_progressPage);
}

void StartupDialog::OnModeChanged()
{
    bool detectMode = m_detectRadio->isChecked();
    bool customMode = m_customRadio->isChecked();
    bool embeddedMode = m_embeddedRadio->isChecked();

    // Enable/disable controls
    m_detectedCombo->setEnabled(detectMode && !m_detectedNodes.empty());
    m_hostEdit->setEnabled(customMode);
    m_portEdit->setEnabled(customMode);
    m_userEdit->setEnabled(customMode);
    m_passwordEdit->setEnabled(customMode);

    // Show/hide buttons
    m_connectBtn->setVisible(detectMode || customMode);
    m_startBtn->setVisible(embeddedMode);

    UpdateConnectButton();
}

void StartupDialog::OnConnectClicked()
{
    DetectedNode node = GetSelectedNode();

    if (node.host.isEmpty()) {
        ShowError(tr("Please enter a valid host address"));
        return;
    }

    m_result = Result::CONNECT_RPC;
    ShowProgress(0, tr("Connecting to %1:%2...").arg(node.host).arg(node.rpcPort));
    Q_EMIT connectRequested(node);
}

void StartupDialog::OnStartClicked()
{
    m_result = Result::START_EMBEDDED;
    ShowProgress(0, tr("Starting embedded node..."));
    Q_EMIT embeddedRequested();
}

void StartupDialog::OnDetectedNodeChanged(int index)
{
    if (index < 0 || index >= static_cast<int>(m_detectedNodes.size())) {
        m_detectedInfoLabel->clear();
        return;
    }

    const auto& node = m_detectedNodes[index];
    m_detectedInfoLabel->setText(
        tr("Height: %1 | Response: %2ms")
            .arg(node.blockHeight)
            .arg(node.responseTimeMs));
}

void StartupDialog::UpdateConnectButton()
{
    bool canConnect = false;

    if (m_detectRadio->isChecked()) {
        canConnect = !m_detectedNodes.empty() && m_detectedCombo->currentIndex() >= 0;
    } else if (m_customRadio->isChecked()) {
        canConnect = !m_hostEdit->text().trimmed().isEmpty();
    }

    m_connectBtn->setEnabled(canConnect);
}

} // namespace gui
