// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/mainwindow.h>
#include <qt/setupwizard.h>
#include <qt/guiconstants.h>
#include <qt/platformstyle.h>
#include <qt/crashhandler.h>
#include <qt/qtloghandler.h>
#include <qt/nodeinterface.h>
#include <qt/localnodeinterface.h>
#include <qt/remotenodeinterface.h>
#include <qt/dialogs/rpcconnectiondialog.h>

#include <node/node.h>
#include <crypto/crypto.h>
#include <net/params.h>
#include <primitives/block.h>
#include <util/logging.h>
#include <wallet/walletmanager.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QMessageBox>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QTimer>

#include <memory>
#include <iostream>

namespace {

// Get default data directory
QString GetDefaultDataDir()
{
#ifdef Q_OS_WIN
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/INTcoin";
#elif defined(Q_OS_MAC)
    return QDir::homePath() + "/Library/Application Support/INTcoin";
#else
    return QDir::homePath() + "/.intcoin";
#endif
}

// Check if wallet exists
bool WalletExists(const QString& dataDir)
{
    QDir walletDir(dataDir + "/wallets/default");
    return walletDir.exists() && walletDir.exists("CURRENT");
}

} // namespace

int main(int argc, char* argv[])
{
    // Enable high DPI scaling
    QApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);

    // Set application metadata
    app.setApplicationName("INTcoin");
    app.setApplicationVersion("1.0.0");
    app.setOrganizationName("INTcoin");
    app.setOrganizationDomain("international-coin.org");
    app.setWindowIcon(QIcon(":/icons/icons/intcoin.png"));
    app.setStyle("Fusion");

    // Parse command line
    QCommandLineParser parser;
    parser.setApplicationDescription("INTcoin Wallet - Post-Quantum Cryptocurrency");
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption testnetOption("testnet", "Use testnet");
    QCommandLineOption dataOption("datadir", "Data directory", "dir");
    QCommandLineOption rpcOption("rpc", "Connect to RPC server instead of embedded node");
    QCommandLineOption rpcHostOption("rpcconnect", "RPC host", "host", "127.0.0.1");
    QCommandLineOption rpcPortOption("rpcport", "RPC port", "port", "2211");

    parser.addOption(testnetOption);
    parser.addOption(dataOption);
    parser.addOption(rpcOption);
    parser.addOption(rpcHostOption);
    parser.addOption(rpcPortOption);
    parser.process(app);

    // Determine network and data directory
    bool testnet = parser.isSet(testnetOption);
    bool useRpc = parser.isSet(rpcOption);

    QString dataDir = parser.isSet(dataOption)
        ? parser.value(dataOption)
        : GetDefaultDataDir();

    if (testnet) {
        dataDir += "/testnet";
    }

    // Create data directory if needed
    QDir().mkpath(dataDir);

    // Apply platform stylesheet
    const gui::PlatformStyle* style = gui::PlatformStyle::Instance();
    app.setStyleSheet(style->GenerateStylesheet());

    // Install crash handler early
    gui::CrashHandler::Install(nullptr);  // Node pointer added later

    // Install Qt log handler to integrate with INTcoin logging
    gui::InstallQtLogHandler();

    // Initialize crypto library
    if (crypto::Initialize() != crypto::CryptoError::OK) {
        QMessageBox::critical(nullptr, "Error",
            "Failed to initialize cryptographic library");
        return 1;
    }

    int result = 0;

    if (useRpc) {
        // ============ RPC MODE ============
        LOG_INFO(logging::Category::NET, "Starting in RPC mode");

        // Get RPC connection parameters
        QString rpcHost = parser.value(rpcHostOption);
        uint16_t rpcPort = static_cast<uint16_t>(parser.value(rpcPortOption).toInt());

        // If host/port not specified on command line, show connection dialog
        if (!parser.isSet(rpcHostOption)) {
            gui::RpcConnectionDialog dialog;
            if (dialog.exec() != QDialog::Accepted) {
                return 0;  // User cancelled
            }
            rpcHost = dialog.getHost();
            rpcPort = dialog.getPort();
        }

        // Create remote node interface
        auto remoteNode = std::make_unique<gui::RemoteNodeInterface>(
            rpcHost.toStdString(), rpcPort,
            "", ""  // Credentials handled by dialog or cookie
        );

        // Show connecting dialog
        QProgressDialog connectDialog("Connecting to intcoind...", "Cancel", 0, 0);
        connectDialog.setWindowModality(Qt::WindowModal);
        connectDialog.setMinimumDuration(0);

        bool connected = false;
        bool cancelled = false;

        QObject::connect(remoteNode.get(), &gui::RemoteNodeInterface::connected, [&]() {
            connected = true;
            connectDialog.close();
        });

        QObject::connect(remoteNode.get(), &gui::RemoteNodeInterface::connectionError,
            [&](const QString& error) {
            connectDialog.close();
            QMessageBox::critical(nullptr, "Connection Failed",
                QString("Failed to connect to intcoind:\n%1").arg(error));
        });

        QObject::connect(&connectDialog, &QProgressDialog::canceled, [&]() {
            cancelled = true;
        });

        // Start connection
        remoteNode->Connect();
        connectDialog.exec();

        if (cancelled || !connected) {
            LOG_WARNING(logging::Category::NET, "RPC connection cancelled or failed");
            gui::UninstallQtLogHandler();
            gui::CrashHandler::Uninstall();
            return 1;
        }

        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Connected to intcoind at %s:%d",
                rpcHost.toStdString().c_str(), rpcPort));

        // Create main window with remote node interface
        gui::MainWindow mainWindow(remoteNode.get());
        mainWindow.show();

        // Run event loop
        result = app.exec();

    } else {
        // ============ EMBEDDED NODE MODE ============
        LOG_INFO(logging::Category::WALLET, "Starting in embedded node mode");

        // Check if we need to run setup wizard
        bool needsSetup = !WalletExists(dataDir);

        if (needsSetup) {
            // Show setup wizard
            gui::SetupWizard wizard;
            wizard.setDataDir(dataDir);

            if (wizard.exec() != QDialog::Accepted) {
                gui::UninstallQtLogHandler();
                gui::CrashHandler::Uninstall();
                return 0;  // User cancelled
            }
        }

        // Create and configure embedded node
        auto node = std::make_unique<node::Node>();

        node::NodeConfig config;
        config.network = testnet ? net::ChainType::TESTNET : net::ChainType::MAINNET;
        config.datadir = dataDir.toStdString();
        config.port = testnet ? 12210 : 2210;
        config.disableWallet = false;
        config.enableMining = false;
        config.enableExplorer = false;

        // Initialize node
        if (!node->Initialize(config)) {
            QMessageBox::critical(nullptr, "Error",
                "Failed to initialize node. Check data directory permissions.");
            gui::UninstallQtLogHandler();
            gui::CrashHandler::Uninstall();
            return 1;
        }

        // Start node (begins P2P connections and sync)
        if (!node->Start()) {
            QMessageBox::critical(nullptr, "Error",
                "Failed to start node. Port may be in use.");
            gui::UninstallQtLogHandler();
            gui::CrashHandler::Uninstall();
            return 1;
        }

        // Create local node interface
        auto nodeInterface = std::make_unique<gui::LocalNodeInterface>(node.get());

        // Create main window with local node interface
        gui::MainWindow mainWindow(nodeInterface.get());
        mainWindow.show();

        // Run event loop
        result = app.exec();

        // Shutdown node
        node->Shutdown();
    }

    // Uninstall handlers
    gui::UninstallQtLogHandler();
    gui::CrashHandler::Uninstall();

    return result;
}
