// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/addresstablemodel.h>
#include <qt/coincontroldialog.h>
#include <qt/guiconstants.h>
#include <qt/intcoingui.h>
#include <qt/nodemanager.h>
#include <qt/paymentserver.h>
#include <qt/platformstyle.h>
#include <qt/startupdialog.h>
#include <qt/transactiontablemodel.h>
#include <qt/walletcontroller.h>
#include <qt/walletmodel.h>

#include <QAbstractButton>
#include <QApplication>
#include <QFileOpenEvent>
#include <QCommandLineParser>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QSplashScreen>
#include <QTimer>
#include <QTranslator>

#include <crypto/crypto.h>

#include <exception>
#include <iostream>

// Initialize Qt resources (compiled from intcoin.qrc)
void InitResources() {
    Q_INIT_RESOURCE(intcoin);
}

/**
 * Parse command line arguments.
 */
struct CommandLineOptions {
    gui::NetworkType network{gui::NetworkType::MAINNET};
    gui::StartupMode startupMode{gui::StartupMode::AUTO_DETECT};
    QString dataDir;
    QString rpcConnect;
    QString rpcUser;
    QString rpcPassword;
    bool testnet{false};
    bool signet{false};
    bool regtest{false};
};

CommandLineOptions ParseCommandLine(const QApplication& app)
{
    QCommandLineParser parser;
    parser.setApplicationDescription("INTcoin Core - Post-Quantum Cryptocurrency");
    parser.addHelpOption();
    parser.addVersionOption();

    // Network options
    QCommandLineOption testnetOption("testnet", "Use testnet network");
    QCommandLineOption signetOption("signet", "Use signet network");
    QCommandLineOption regtestOption("regtest", "Use regtest network");
    parser.addOption(testnetOption);
    parser.addOption(signetOption);
    parser.addOption(regtestOption);

    // Data directory
    QCommandLineOption datadirOption("datadir", "Data directory path", "path");
    parser.addOption(datadirOption);

    // RPC connection
    QCommandLineOption rpcconnectOption("rpcconnect", "Connect to RPC server", "host");
    QCommandLineOption rpcuserOption("rpcuser", "RPC username", "user");
    QCommandLineOption rpcpasswordOption("rpcpassword", "RPC password", "password");
    parser.addOption(rpcconnectOption);
    parser.addOption(rpcuserOption);
    parser.addOption(rpcpasswordOption);

    // Startup mode
    QCommandLineOption embeddedOption("embedded", "Force embedded node mode");
    QCommandLineOption rpcOnlyOption("rpconly", "RPC client only (no embedded node)");
    parser.addOption(embeddedOption);
    parser.addOption(rpcOnlyOption);

    parser.process(app);

    CommandLineOptions opts;

    // Network
    if (parser.isSet(testnetOption)) {
        opts.network = gui::NetworkType::TESTNET;
        opts.testnet = true;
    } else if (parser.isSet(signetOption)) {
        opts.network = gui::NetworkType::SIGNET;
        opts.signet = true;
    } else if (parser.isSet(regtestOption)) {
        opts.network = gui::NetworkType::REGTEST;
        opts.regtest = true;
    }

    // Data directory
    if (parser.isSet(datadirOption)) {
        opts.dataDir = parser.value(datadirOption);
    }

    // RPC
    if (parser.isSet(rpcconnectOption)) {
        opts.rpcConnect = parser.value(rpcconnectOption);
    }
    if (parser.isSet(rpcuserOption)) {
        opts.rpcUser = parser.value(rpcuserOption);
    }
    if (parser.isSet(rpcpasswordOption)) {
        opts.rpcPassword = parser.value(rpcpasswordOption);
    }

    // Startup mode
    if (parser.isSet(embeddedOption)) {
        opts.startupMode = gui::StartupMode::EMBEDDED_ONLY;
    } else if (parser.isSet(rpcOnlyOption)) {
        opts.startupMode = gui::StartupMode::RPC_ONLY;
    } else if (!opts.rpcConnect.isEmpty()) {
        opts.startupMode = gui::StartupMode::RPC_ONLY;
    }

    return opts;
}

/**
 * Application class that handles startup and node management.
 */
/**
 * Event filter to handle macOS file open events (intcoin: URIs).
 */
class OpenURIEventFilter : public QObject {
    Q_OBJECT

public:
    explicit OpenURIEventFilter(PaymentServer* server, QObject* parent = nullptr)
        : QObject(parent)
        , m_paymentServer(server)
    {}

protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (event->type() == QEvent::FileOpen) {
            QFileOpenEvent* fileEvent = static_cast<QFileOpenEvent*>(event);
            if (!fileEvent->url().isEmpty()) {
                m_paymentServer->handleURIOrFile(fileEvent->url().toString());
            } else if (!fileEvent->file().isEmpty()) {
                m_paymentServer->handleURIOrFile(fileEvent->file());
            }
            return true;
        }
        return QObject::eventFilter(obj, event);
    }

private:
    PaymentServer* m_paymentServer;
};

/**
 * Application class that handles startup and node management.
 */
class INTcoinApplication : public QObject {
    Q_OBJECT

public:
    INTcoinApplication(const CommandLineOptions& opts, QObject* parent = nullptr)
        : QObject(parent)
        , m_opts(opts)
        , m_nodeManager(new gui::NodeManager(this))
        , m_addressModel(new gui::AddressTableModel(this))
        , m_txModel(new gui::TransactionTableModel(this))
        , m_paymentServer(new PaymentServer(this))
    {
        // Install event filter for macOS file open events
        qApp->installEventFilter(new OpenURIEventFilter(m_paymentServer, this));

        // Connect payment server signals
        connect(m_paymentServer, &PaymentServer::receivedPaymentRequest,
                this, &INTcoinApplication::OnPaymentRequest);
        // Configure node manager
        m_nodeManager->SetNetwork(opts.network);
        m_nodeManager->SetStartupMode(opts.startupMode);

        if (!opts.dataDir.isEmpty()) {
            m_nodeManager->SetDataDir(opts.dataDir);
        }

        if (!opts.rpcUser.isEmpty()) {
            m_nodeManager->SetRpcCredentials(opts.rpcUser, opts.rpcPassword);
        }

        // Connect signals
        connect(m_nodeManager, &gui::NodeManager::initialized,
                this, &INTcoinApplication::OnNodeInitialized);
        connect(m_nodeManager, &gui::NodeManager::initFailed,
                this, &INTcoinApplication::OnNodeInitFailed);
        connect(m_nodeManager, &gui::NodeManager::detectedNodes,
                this, &INTcoinApplication::OnNodesDetected);
        connect(m_nodeManager, &gui::NodeManager::noNodesFound,
                this, &INTcoinApplication::OnNoNodesFound);
        connect(m_nodeManager, &gui::NodeManager::progress,
                this, &INTcoinApplication::OnProgress);
        connect(m_nodeManager, &gui::NodeManager::balanceChanged,
                this, &INTcoinApplication::OnBalanceChanged);
        connect(m_nodeManager, &gui::NodeManager::blockConnected,
                this, &INTcoinApplication::OnBlockConnected);
        connect(m_nodeManager, &gui::NodeManager::peersChanged,
                this, &INTcoinApplication::OnPeersChanged);
        connect(m_nodeManager, &gui::NodeManager::walletCreated,
                this, &INTcoinApplication::OnWalletCreated);
        connect(m_nodeManager, &gui::NodeManager::miningStatusChanged,
                this, &INTcoinApplication::OnMiningStatusChanged);
    }

    ~INTcoinApplication()
    {
        // Save coin control locked coins before shutdown
        CoinControlState::SaveLocked();

        // Ensure proper shutdown order
        // 1. Delete main window first (stops UI updates)
        if (m_mainWindow) {
            delete m_mainWindow;
            m_mainWindow = nullptr;
        }

        // 2. Delete wallet controller (manages wallet models)
        if (m_walletController) {
            m_walletController->closeAllWallets();
            delete m_walletController;
            m_walletController = nullptr;
        }

        // 3. Delete wallet model (disconnects from node)
        if (m_walletModel) {
            delete m_walletModel;
            m_walletModel = nullptr;
        }

        // 4. NodeManager will be deleted by Qt parent-child mechanism
        // and will call Shutdown() in its destructor
    }

    void Start()
    {
        // Start payment server IPC for single-instance detection
        m_paymentServer->startLocalServer();

        // Show startup dialog or auto-detect
        if (m_opts.startupMode == gui::StartupMode::USER_CHOICE ||
            m_opts.startupMode == gui::StartupMode::AUTO_DETECT) {

            m_startupDialog = new gui::StartupDialog();
            m_startupDialog->SetNetwork(m_opts.network);

            connect(m_startupDialog, &gui::StartupDialog::connectRequested,
                    this, [this](const gui::DetectedNode& node) {
                        m_nodeManager->ConnectToNode(node);
                    });
            connect(m_startupDialog, &gui::StartupDialog::embeddedRequested,
                    this, [this]() {
                        m_nodeManager->StartEmbeddedNode();
                    });
            connect(m_startupDialog, &gui::StartupDialog::cancelRequested,
                    this, []() {
                        QApplication::quit();
                    });
            connect(m_nodeManager, &gui::NodeManager::progress,
                    m_startupDialog, &gui::StartupDialog::ShowProgress);

            m_startupDialog->show();
        }

        // Start node detection/initialization
        m_nodeManager->Initialize();
    }

private Q_SLOTS:
    void OnNodeInitialized()
    {
        // Close startup dialog
        if (m_startupDialog) {
            m_startupDialog->accept();
            m_startupDialog->deleteLater();
            m_startupDialog = nullptr;
        }

        // Create wallet controller for multi-wallet management
        m_walletController = new WalletController(m_nodeManager->GetNode(), nullptr, this);

        // Create wallet model for the default/first wallet
        m_walletModel = new WalletModel(m_nodeManager->GetNode(), nullptr, this);

        // Load coin control locked coins from previous session
        CoinControlState::LoadLocked();

        // Create and show main window
        m_mainWindow = new gui::INTcoinGUI();

        // Set up wallet controller (for multi-wallet support)
        m_mainWindow->setWalletController(m_walletController);

        m_mainWindow->SetWalletModel(m_walletModel);
        m_mainWindow->SetModels(m_addressModel, m_txModel);
        m_mainWindow->SetNodeInterface(m_nodeManager->GetNode());

        // Add the initial wallet to the controller
        m_walletController->addWallet(m_walletModel);

        // Update initial state (loads addresses into model)
        UpdateFromNode();

        // Refresh mining page addresses after model is populated
        m_mainWindow->RefreshMiningAddresses();

        m_mainWindow->show();
    }

    void OnNodeInitFailed(const QString& error)
    {
        if (m_startupDialog) {
            m_startupDialog->ShowError(error);
        } else {
            QMessageBox::critical(nullptr, tr("Initialization Failed"), error);
            QApplication::quit();
        }
    }

    void OnNodesDetected(const std::vector<gui::DetectedNode>& nodes)
    {
        if (m_startupDialog) {
            m_startupDialog->SetDetectedNodes(nodes);
        }
    }

    void OnNoNodesFound()
    {
        if (m_startupDialog && m_opts.startupMode == gui::StartupMode::USER_CHOICE) {
            m_startupDialog->SetDetectedNodes({});
        }
    }

    void OnProgress(double percent, const QString& message)
    {
        if (m_startupDialog) {
            m_startupDialog->ShowProgress(percent, message);
        }
    }

    void OnBalanceChanged(const gui::WalletBalance& balance)
    {
        if (m_mainWindow) {
            m_mainWindow->UpdateBalance(balance.confirmed, balance.unconfirmed, balance.immature);
        }
    }

    void OnBlockConnected(int height, const QString& hash)
    {
        Q_UNUSED(hash);
        if (m_mainWindow && m_nodeManager->GetNode()) {
            auto node = m_nodeManager->GetNode();
            auto info = node->GetBlockchainInfo();
            if (info) {
                int percent = static_cast<int>(info->verificationProgress * 100);
                int remaining = info->headers - info->blocks;
                m_mainWindow->UpdateSyncProgress(percent, remaining);

                // Update network hashrate on new blocks (for mining page)
                auto networkHashPS = node->GetNetworkHashPS(120);
                if (networkHashPS) {
                    m_mainWindow->UpdateNetworkHashRate(*networkHashPS);
                }
            }
        }
    }

    void OnPeersChanged(int count)
    {
        if (m_mainWindow && m_nodeManager->GetNode()) {
            // Get inbound/outbound split from network info
            auto node = m_nodeManager->GetNode();
            auto netInfo = node->GetNetworkInfo();
            if (netInfo) {
                m_mainWindow->UpdateNetworkInfo(count, netInfo->connectionsIn, netInfo->connectionsOut);
            } else {
                m_mainWindow->UpdateNetworkInfo(count, 0, count);
            }
        }
    }

    void OnWalletCreated(const QString& mnemonic)
    {
        // Format mnemonic as numbered list
        QStringList words = mnemonic.split(' ', Qt::SkipEmptyParts);
        QString numberedList;
        for (int i = 0; i < words.size(); ++i) {
            numberedList += QString("%1.  %2\n").arg(i + 1, 2).arg(words[i]);
        }

        // Show mnemonic seed phrase in a dialog
        QMessageBox msgBox;
        msgBox.setIcon(QMessageBox::Warning);
        msgBox.setWindowTitle(tr("New Wallet Created - SAVE YOUR SEED PHRASE"));
        msgBox.setText(tr("<b>IMPORTANT: Write down your recovery seed phrase!</b><br><br>"
                         "This is the <b>ONLY</b> time it will be shown.<br>"
                         "Anyone with this phrase can access your funds.<br>"
                         "Store it safely offline."));
        msgBox.setInformativeText(numberedList);
        msgBox.setStandardButtons(QMessageBox::Ok);

        // Make the dialog wider to show the seed phrase clearly
        msgBox.setStyleSheet("QLabel{min-width: 400px; font-family: monospace;}");

        msgBox.exec();
    }

    void OnPaymentRequest(const SendCoinsRecipient& recipient)
    {
        // Handle payment request - open send page with recipient data
        if (m_mainWindow) {
            m_mainWindow->ShowSendPage(recipient);
        }
    }

    void OnMiningStatusChanged(bool mining, double hashRate, int blocksFound)
    {
        if (m_mainWindow) {
            m_mainWindow->UpdateMiningStatus(mining, hashRate, blocksFound);

            // Also update network hashrate for mining page estimated earnings
            if (m_nodeManager && m_nodeManager->GetNode()) {
                auto networkHashPS = m_nodeManager->GetNode()->GetNetworkHashPS(120);
                if (networkHashPS) {
                    m_mainWindow->UpdateNetworkHashRate(*networkHashPS);
                }
            }
        }
    }

private:
    void UpdateFromNode()
    {
        if (!m_nodeManager->GetNode()) return;

        auto node = m_nodeManager->GetNode();

        // Update blockchain info
        auto chainInfo = node->GetBlockchainInfo();
        if (chainInfo) {
            int percent = static_cast<int>(chainInfo->verificationProgress * 100);
            int remaining = chainInfo->headers - chainInfo->blocks;
            m_mainWindow->UpdateSyncProgress(percent, remaining);
        }

        // Update network info with inbound/outbound split
        auto netInfo = node->GetNetworkInfo();
        if (netInfo) {
            m_mainWindow->UpdateNetworkInfo(netInfo->connections, netInfo->connectionsIn, netInfo->connectionsOut);
        }

        // Update network hashrate for mining page
        auto networkHashPS = node->GetNetworkHashPS(120);
        if (networkHashPS) {
            m_mainWindow->UpdateNetworkHashRate(*networkHashPS);
        }

        // Update wallet balance
        if (node->HasWallet()) {
            auto balance = node->GetBalance();
            if (balance) {
                m_mainWindow->UpdateBalance(balance->confirmed, balance->unconfirmed, balance->immature);
            }

            // Load addresses
            auto addresses = node->ListAddresses();
            if (addresses) {
                for (const auto& addr : *addresses) {
                    auto obj = addr.toObject();
                    QString address = obj["address"].toString();
                    QString label = obj["label"].toString();
                    bool isReceiving = obj["purpose"].toString() == "receive";
                    m_addressModel->AddAddress(label, address,
                        isReceiving ? gui::AddressTableModel::AddressType::Receiving
                                    : gui::AddressTableModel::AddressType::Sending);
                }
            }

            // Load transactions
            auto txs = node->ListTransactions(50, 0);
            if (txs) {
                for (const auto& wtx : *txs) {
                    gui::TransactionRecord record;
                    record.txid = wtx.txid;
                    record.time = wtx.time;
                    record.amount = wtx.amount;
                    record.fee = wtx.fee;
                    record.address = wtx.address;
                    record.label = wtx.label;

                    if (wtx.category == "send") {
                        record.type = gui::TransactionRecord::Type::SendToAddress;
                    } else if (wtx.category == "receive") {
                        record.type = gui::TransactionRecord::Type::RecvWithAddress;
                    } else if (wtx.category == "generate" || wtx.category == "immature") {
                        record.type = gui::TransactionRecord::Type::Generated;
                    }

                    record.status.depth = wtx.confirmations;
                    if (wtx.confirmations >= 6) {
                        record.status.status = gui::TransactionStatus::Confirmed;
                    } else if (wtx.confirmations > 0) {
                        record.status.status = gui::TransactionStatus::Confirming;
                    } else {
                        record.status.status = gui::TransactionStatus::Unconfirmed;
                    }

                    m_txModel->AddTransaction(record);
                }
            }
        }
    }

    CommandLineOptions m_opts;
    gui::NodeManager* m_nodeManager{nullptr};
    gui::StartupDialog* m_startupDialog{nullptr};
    gui::INTcoinGUI* m_mainWindow{nullptr};
    gui::AddressTableModel* m_addressModel{nullptr};
    gui::TransactionTableModel* m_txModel{nullptr};
    WalletModel* m_walletModel{nullptr};
    WalletController* m_walletController{nullptr};
    PaymentServer* m_paymentServer{nullptr};
};

/**
 * INTcoin Qt GUI application entry point.
 */
int main(int argc, char* argv[])
{
    // Parse command line for intcoin: URIs before creating QApplication
    // (must be done before QApplication to handle single-instance properly)
    PaymentServer::ipcParseCommandLine(argc, argv);

    // Enable high DPI scaling
    QApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);

    // Check if another instance is already running and send URIs to it
    if (PaymentServer::ipcSendCommandLine()) {
        // URIs were sent to existing instance, exit this one
        return 0;
    }

    // Initialize Qt resources
    InitResources();

    // Set application metadata
    app.setApplicationName(gui::APP_NAME);
    app.setApplicationVersion(gui::APP_VERSION());
    app.setOrganizationName(gui::ORG_NAME);
    app.setOrganizationDomain(gui::ORG_DOMAIN);

    // Set application icon
    app.setWindowIcon(QIcon(":/icons/icons/intcoin.png"));

    // Set application style
    app.setStyle("Fusion");

    // Apply platform stylesheet
    const gui::PlatformStyle* style = gui::PlatformStyle::Instance();
    app.setStyleSheet(style->GenerateStylesheet());

    try {
        // Initialize crypto library (required for key generation)
        if (crypto::Initialize() != crypto::CryptoError::OK) {
            QMessageBox::critical(nullptr, "Error",
                "Failed to initialize cryptographic library");
            return 1;
        }

        // Parse command line
        CommandLineOptions opts = ParseCommandLine(app);

        // Create application controller
        INTcoinApplication intcoinApp(opts);
        intcoinApp.Start();

        // Run event loop
        return app.exec();

    } catch (const std::exception& e) {
        QMessageBox::critical(nullptr, "Error",
            QString("A fatal error occurred: %1").arg(e.what()));
        return 1;
    }
}

#include "main.moc"
