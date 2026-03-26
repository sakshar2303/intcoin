// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/walletview.h>
#include <qt/addressbookpage.h>
#include <qt/addresstablemodel.h>
#include <qt/askpassphrasedialog.h>
#include <qt/clientmodel.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>
#include <qt/optionsmodel.h>
#include <qt/overviewpage.h>
#include <qt/platformstyle.h>
#include <qt/receivepage.h>
#include <qt/sendcoinspage.h>
#include <qt/transactiondescdialog.h>
#include <qt/transactionview.h>
#include <qt/walletmodel.h>

#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QVBoxLayout>

WalletView::WalletView(QWidget* parent)
    : QStackedWidget(parent)
{
    setupUI();
}

WalletView::~WalletView()
{
}

void WalletView::setupUI()
{
    // Create pages
    m_overviewPage = new gui::OverviewPage(this);
    addWidget(m_overviewPage);

    m_sendCoinsPage = new gui::SendCoinsPage(this);
    addWidget(m_sendCoinsPage);

    m_receivePage = new gui::ReceivePage(this);
    addWidget(m_receivePage);

    m_transactionView = new gui::TransactionView(this);
    addWidget(m_transactionView);

    // Start on overview page
    setCurrentWidget(m_overviewPage);

    // Connect send page signals
    connect(m_sendCoinsPage, &gui::SendCoinsPage::sendCoins,
            this, [this](const QList<gui::SendCoinsRecipient>& recipients, int64_t fee) {
        if (m_walletModel) {
            // Convert gui::SendCoinsRecipient to SendCoinsRecipient
            QList<SendCoinsRecipient> sendRecipients;
            for (const auto& r : recipients) {
                SendCoinsRecipient sr;
                sr.address = r.address;
                sr.label = r.label;
                sr.amount = r.amount;
                sr.message = r.message;
                sr.subtractFeeFromAmount = r.subtractFee;
                sendRecipients.append(sr);
            }

            auto result = m_walletModel->sendCoins(sendRecipients);
            if (result == WalletModelStatus::OK) {
                m_sendCoinsPage->Clear();
                Q_EMIT coinsSent();
            } else {
                // Handle error
                QString error;
                switch (result) {
                    case WalletModelStatus::InvalidAddress:
                        error = tr("Invalid address");
                        break;
                    case WalletModelStatus::InvalidAmount:
                        error = tr("Invalid amount");
                        break;
                    case WalletModelStatus::AmountExceedsBalance:
                        error = tr("Amount exceeds balance");
                        break;
                    case WalletModelStatus::WalletLocked:
                        error = tr("Wallet is locked");
                        break;
                    default:
                        error = tr("Transaction creation failed");
                        break;
                }
                Q_EMIT message(tr("Send Error"), error, 0);
            }
        }
    });

    connect(m_sendCoinsPage, &gui::SendCoinsPage::cancelled,
            this, &WalletView::gotoOverviewPage);

    // Connect transaction view signals
    connect(m_transactionView, &gui::TransactionView::showDetailsRequested,
            this, &WalletView::showTransactionDetails);
}

void WalletView::setClientModel(ClientModel* clientModel)
{
    m_clientModel = clientModel;

    // Note: OverviewPage doesn't have setClientModel
    // TransactionView will be updated via setWalletModel
}

void WalletView::setWalletModel(WalletModel* walletModel)
{
    m_walletModel = walletModel;

    // Connect models to pages
    if (m_sendCoinsPage) {
        m_sendCoinsPage->SetAddressTableModel(walletModel ? walletModel->getAddressTableModel() : nullptr);
    }
    if (m_receivePage) {
        m_receivePage->SetWalletModel(walletModel);
        m_receivePage->SetAddressTableModel(walletModel ? walletModel->getAddressTableModel() : nullptr);
    }
    if (m_transactionView) {
        m_transactionView->SetModel(walletModel ? walletModel->getTransactionTableModel() : nullptr);
        m_transactionView->SetWalletModel(walletModel);
    }
    if (m_overviewPage && walletModel) {
        m_overviewPage->SetTransactionModel(walletModel->getTransactionTableModel());
    }

    // Connect wallet model signals
    if (walletModel) {
        connect(walletModel, &WalletModel::encryptionStatusChanged,
                this, &WalletView::encryptionStatusChanged);
        connect(walletModel, &WalletModel::requireUnlock,
                this, &WalletView::requireUnlock);
        connect(walletModel, &WalletModel::message,
                this, &WalletView::message);

        // Update balance display
        connect(walletModel, &WalletModel::balanceChanged,
                this, [this](const gui::WalletBalance& balance) {
            if (m_sendCoinsPage) {
                m_sendCoinsPage->SetBalance(balance.confirmed);
            }
        });

        // Initial balance update
        m_sendCoinsPage->SetBalance(walletModel->getConfirmedBalance());
    }
}

bool WalletView::handlePaymentRequest(const gui::SendCoinsRecipient& recipient)
{
    gotoSendCoinsPage();
    m_sendCoinsPage->SetRecipient(recipient);
    return true;
}

void WalletView::showOutOfSyncWarning(bool show)
{
    m_showingSyncWarning = show;

    // Create the warning label if it doesn't exist
    if (!m_syncWarningLabel) {
        createSyncWarningLabel();
    }

    if (m_syncWarningLabel) {
        m_syncWarningLabel->setVisible(show);
        // Bring to front when showing
        if (show) {
            m_syncWarningLabel->raise();
        }
    }
}

void WalletView::createSyncWarningLabel()
{
    m_syncWarningLabel = new QLabel(this);
    m_syncWarningLabel->setWordWrap(true);
    m_syncWarningLabel->setText(
        tr("<b>Warning:</b> Wallet is out of sync with the network. "
           "Displayed balance may be outdated. Wait for synchronization to complete "
           "before sending transactions."));
    m_syncWarningLabel->setStyleSheet(
        "QLabel {"
        "  background-color: #FFF3CD;"
        "  color: #856404;"
        "  border: 1px solid #FFEEBA;"
        "  border-radius: 4px;"
        "  padding: 12px;"
        "  margin: 10px;"
        "  font-size: 13px;"
        "}");
    m_syncWarningLabel->setAlignment(Qt::AlignCenter);
    m_syncWarningLabel->setCursor(Qt::PointingHandCursor);
    m_syncWarningLabel->setToolTip(tr("Click for more information"));

    // Position at top of the view
    m_syncWarningLabel->setGeometry(10, 10, width() - 20, 60);
    m_syncWarningLabel->setVisible(m_showingSyncWarning);

    // Connect click to emit signal
    connect(m_syncWarningLabel, &QLabel::linkActivated, this, [this]() {
        Q_EMIT outOfSyncWarningClicked();
    });
}

void WalletView::gotoOverviewPage()
{
    setCurrentWidget(m_overviewPage);
}

void WalletView::gotoSendCoinsPage(const QString& address)
{
    setCurrentWidget(m_sendCoinsPage);

    if (!address.isEmpty()) {
        m_sendCoinsPage->SetAddress(address);
    }
}

void WalletView::gotoReceiveCoinsPage()
{
    setCurrentWidget(m_receivePage);
}

void WalletView::gotoHistoryPage()
{
    setCurrentWidget(m_transactionView);
}

void WalletView::encryptWallet()
{
    if (!m_walletModel) return;

    gui::AskPassphraseDialog dlg(gui::AskPassphraseDialog::Mode::Encrypt, this);
    if (dlg.exec() == QDialog::Accepted) {
        if (m_walletModel->setWalletEncrypted(dlg.GetNewPassphrase())) {
            QMessageBox::information(this, tr("Wallet Encrypted"),
                tr("Wallet encrypted successfully. Remember your passphrase!"));
            Q_EMIT encryptionStatusChanged();
        } else {
            QMessageBox::critical(this, tr("Encryption Failed"),
                tr("Failed to encrypt wallet."));
        }
    }
}

void WalletView::backupWallet()
{
    QString filename = QFileDialog::getSaveFileName(this,
        tr("Backup Wallet"), QString(),
        tr("Wallet Data (*.dat);;All Files (*)"));

    if (!filename.isEmpty()) {
        gui::INodeInterface* node = m_walletModel ? m_walletModel->node() : nullptr;
        if (node && node->backupWallet(filename.toStdString())) {
            QMessageBox::information(this, tr("Backup Successful"),
                tr("Wallet backed up to %1").arg(filename));
        } else {
            QMessageBox::critical(this, tr("Backup Failed"),
                tr("Failed to backup wallet."));
        }
    }
}

void WalletView::changePassphrase()
{
    if (!m_walletModel) return;

    gui::AskPassphraseDialog dlg(gui::AskPassphraseDialog::Mode::ChangePass, this);
    if (dlg.exec() == QDialog::Accepted) {
        if (m_walletModel->changePassphrase(dlg.GetPassphrase(), dlg.GetNewPassphrase())) {
            QMessageBox::information(this, tr("Passphrase Changed"),
                tr("Wallet passphrase changed successfully."));
        } else {
            QMessageBox::critical(this, tr("Change Failed"),
                tr("Failed to change passphrase. Check your current passphrase."));
        }
    }
}

void WalletView::unlockWallet()
{
    if (!m_walletModel) return;

    if (m_walletModel->getEncryptionStatus() == WalletModel::Locked) {
        gui::AskPassphraseDialog dlg(gui::AskPassphraseDialog::Mode::Unlock, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_walletModel->setWalletLocked(false, dlg.GetPassphrase());
        }
    }
}

void WalletView::usedSendingAddresses()
{
    if (!m_walletModel) return;

    AddressBookPage* dlg = new AddressBookPage(
        gui::PlatformStyle::Instance(),
        AddressBookPage::ForEditing,
        AddressBookPage::SendingTab, this);
    dlg->setModel(m_walletModel);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}

void WalletView::usedReceivingAddresses()
{
    if (!m_walletModel) return;

    AddressBookPage* dlg = new AddressBookPage(
        gui::PlatformStyle::Instance(),
        AddressBookPage::ForEditing,
        AddressBookPage::ReceivingTab, this);
    dlg->setModel(m_walletModel);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}

void WalletView::updateDisplayUnit()
{
    if (m_walletModel && m_walletModel->getOptionsModel()) {
        // Update all pages with new display unit
        // This is handled via signals from options model
    }
}

void WalletView::showTransactionDetails(const QString& txid)
{
    if (!m_walletModel) return;

    gui::INodeInterface* node = m_walletModel->node();
    if (!node) {
        QMessageBox::warning(this, tr("Error"),
            tr("Not connected to node. Cannot fetch transaction details."));
        return;
    }

    // Get display unit from options model
    gui::UnitDisplayType unit = gui::UnitDisplayType::INT;
    if (m_walletModel->getOptionsModel()) {
        // Use default unit for now
        // In future, could get from options: unit = m_walletModel->getOptionsModel()->getDisplayUnit();
    }

    // Create and show the transaction details dialog
    TransactionDescDialog* dlg = new TransactionDescDialog(txid, node, unit, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}
