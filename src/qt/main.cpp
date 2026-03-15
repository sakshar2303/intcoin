// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/intcoingui.h>
#include <qt/platformstyle.h>
#include <qt/transactiontablemodel.h>

#include <QApplication>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QTranslator>

#include <exception>
#include <iostream>

// Initialize Qt resources (compiled from intcoin.qrc)
void InitResources() {
    Q_INIT_RESOURCE(intcoin);
}

/**
 * INTcoin Qt GUI application entry point.
 */
int main(int argc, char* argv[])
{
    // Enable high DPI scaling
    QApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);

    // Initialize Qt resources
    InitResources();

    // Set application metadata
    app.setApplicationName(gui::APP_NAME);
    app.setApplicationVersion(gui::APP_VERSION);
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
        // Create models
        gui::AddressTableModel addressModel;
        gui::TransactionTableModel txModel;

        // Create main window
        gui::INTcoinGUI mainWindow;
        mainWindow.SetModels(&addressModel, &txModel);

        // Add some demo data for testing
        addressModel.AddAddress("My Wallet", "int1qtest1234567890abcdefghijklmnopqrstuvwxyz",
                               gui::AddressTableModel::AddressType::Receiving);
        addressModel.AddAddress("Savings", "int1qsave1234567890abcdefghijklmnopqrstuvwxyz",
                               gui::AddressTableModel::AddressType::Receiving);
        addressModel.AddAddress("Alice", "int1qalice234567890abcdefghijklmnopqrstuvwxyz",
                               gui::AddressTableModel::AddressType::Sending);

        // Add demo transactions
        gui::TransactionRecord tx1;
        tx1.txid = "1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef";
        tx1.time = QDateTime::currentSecsSinceEpoch() - 3600;
        tx1.type = gui::TransactionRecord::Type::RecvWithAddress;
        tx1.address = "int1qtest1234567890abcdefghijklmnopqrstuvwxyz";
        tx1.label = "My Wallet";
        tx1.amount = 1000000;  // 100 INT
        tx1.status.status = gui::TransactionStatus::Confirmed;
        tx1.status.depth = 10;
        txModel.AddTransaction(tx1);

        gui::TransactionRecord tx2;
        tx2.txid = "abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890";
        tx2.time = QDateTime::currentSecsSinceEpoch() - 1800;
        tx2.type = gui::TransactionRecord::Type::SendToAddress;
        tx2.address = "int1qalice234567890abcdefghijklmnopqrstuvwxyz";
        tx2.label = "Alice";
        tx2.amount = -50000;  // -5 INT
        tx2.fee = 100;
        tx2.status.status = gui::TransactionStatus::Confirmed;
        tx2.status.depth = 5;
        txModel.AddTransaction(tx2);

        gui::TransactionRecord tx3;
        tx3.txid = "fedcba0987654321fedcba0987654321fedcba0987654321fedcba0987654321";
        tx3.time = QDateTime::currentSecsSinceEpoch() - 600;
        tx3.type = gui::TransactionRecord::Type::Generated;
        tx3.address = "int1qtest1234567890abcdefghijklmnopqrstuvwxyz";
        tx3.label = "Mining Reward";
        tx3.amount = 500000;  // 50 INT
        tx3.status.status = gui::TransactionStatus::Confirming;
        tx3.status.depth = 2;
        txModel.AddTransaction(tx3);

        // Set demo balance
        mainWindow.UpdateBalance(1450000, 500000, 0);  // 145 + 50 pending
        mainWindow.UpdateNetworkInfo(8, 3, 5);
        mainWindow.UpdateSyncProgress(100, 0);

        // Show main window
        mainWindow.show();

        // Run event loop
        return app.exec();

    } catch (const std::exception& e) {
        QMessageBox::critical(nullptr, "Error",
            QString("A fatal error occurred: %1").arg(e.what()));
        return 1;
    }
}
