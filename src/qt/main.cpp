// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/mainwindow.h>
#include <qt/setupwizard.h>
#include <qt/guiconstants.h>
#include <qt/platformstyle.h>

#include <node/node.h>
#include <crypto/crypto.h>
#include <net/params.h>
#include <primitives/block.h>
#include <wallet/walletmanager.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QMessageBox>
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
    // TODO: Implement RPC mode as alternative to embedded node
    (void)parser.isSet(rpcOption);  // For future use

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

    // Initialize crypto library
    if (crypto::Initialize() != crypto::CryptoError::OK) {
        QMessageBox::critical(nullptr, "Error",
            "Failed to initialize cryptographic library");
        return 1;
    }

    // Check if we need to run setup wizard
    bool needsSetup = !WalletExists(dataDir);

    if (needsSetup) {
        // Show setup wizard
        gui::SetupWizard wizard;
        wizard.setDataDir(dataDir);

        if (wizard.exec() != QDialog::Accepted) {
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
        return 1;
    }

    // Start node (begins P2P connections and sync)
    if (!node->Start()) {
        QMessageBox::critical(nullptr, "Error",
            "Failed to start node. Port may be in use.");
        return 1;
    }

    // Create main window
    gui::MainWindow mainWindow(node.get());
    mainWindow.show();

    // Run event loop
    int result = app.exec();

    // Shutdown node
    node->Shutdown();

    return result;
}
