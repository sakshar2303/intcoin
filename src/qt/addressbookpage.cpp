// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/addressbookpage.h>
#include <qt/addresstablemodel.h>
#include <qt/csvmodelwriter.h>
#include <qt/editaddressdialog.h>
#include <qt/guiutil.h>
#include <qt/platformstyle.h>
#include <qt/qrcodedialog.h>
#include <qt/walletmodel.h>

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QTextStream>
#include <QVBoxLayout>

AddressBookPage::AddressBookPage(const gui::PlatformStyle* platformStyle, Mode mode,
                                Tabs tab, QWidget* parent)
    : QDialog(parent)
    , m_mode(mode)
    , m_tab(tab)
    , m_platformStyle(platformStyle)
{
    setWindowTitle(tab == ReceivingTab ? tr("Receiving Addresses") : tr("Sending Addresses"));
    setMinimumSize(640, 400);

    createUI();
    createActions();
}

AddressBookPage::~AddressBookPage() = default;

void AddressBookPage::createUI()
{
    auto* mainLayout = new QVBoxLayout(this);

    // Explanation label
    m_labelExplanation = new QLabel(this);
    if (m_tab == ReceivingTab) {
        m_labelExplanation->setText(
            tr("These are your INTcoin addresses for receiving payments. "
               "Use the 'New' button to generate a new address. "
               "Share these addresses with others so they can send you INT."));
    } else {
        m_labelExplanation->setText(
            tr("These are your saved sending addresses. "
               "Add addresses you frequently send to using the 'New' button."));
    }
    m_labelExplanation->setWordWrap(true);
    mainLayout->addWidget(m_labelExplanation);

    // Search box
    auto* searchLayout = new QHBoxLayout();
    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(tr("Search addresses or labels..."));
    searchLayout->addWidget(m_searchEdit);
    mainLayout->addLayout(searchLayout);

    // Table view
    m_tableView = new QTableView(this);
    m_tableView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tableView->setSortingEnabled(true);
    m_tableView->setAlternatingRowColors(true);
    m_tableView->setShowGrid(false);
    m_tableView->verticalHeader()->hide();
    m_tableView->horizontalHeader()->setStretchLastSection(true);
    m_tableView->setContextMenuPolicy(Qt::CustomContextMenu);
    mainLayout->addWidget(m_tableView, 1);

    // Button row
    auto* buttonLayout = new QHBoxLayout();

    m_newAddressButton = new QPushButton(tr("&New"), this);
    m_newAddressButton->setToolTip(tr("Create a new address"));
    buttonLayout->addWidget(m_newAddressButton);

    m_copyAddressButton = new QPushButton(tr("&Copy"), this);
    m_copyAddressButton->setToolTip(tr("Copy address to clipboard"));
    m_copyAddressButton->setEnabled(false);
    buttonLayout->addWidget(m_copyAddressButton);

    if (m_tab == SendingTab) {
        m_deleteAddressButton = new QPushButton(tr("&Delete"), this);
        m_deleteAddressButton->setToolTip(tr("Delete the selected address"));
        m_deleteAddressButton->setEnabled(false);
        buttonLayout->addWidget(m_deleteAddressButton);
    }

    m_showQRCodeButton = new QPushButton(tr("&Show QR"), this);
    m_showQRCodeButton->setToolTip(tr("Show QR code for address"));
    m_showQRCodeButton->setEnabled(false);
    buttonLayout->addWidget(m_showQRCodeButton);

    m_exportButton = new QPushButton(tr("&Export"), this);
    m_exportButton->setToolTip(tr("Export addresses to CSV file"));
    buttonLayout->addWidget(m_exportButton);

    buttonLayout->addStretch();

    m_closeButton = new QPushButton(
        m_mode == ForSelection ? tr("&Choose") : tr("&Close"), this);
    buttonLayout->addWidget(m_closeButton);

    mainLayout->addLayout(buttonLayout);

    // Connect signals
    connect(m_newAddressButton, &QPushButton::clicked,
            this, &AddressBookPage::on_newAddress_clicked);
    connect(m_copyAddressButton, &QPushButton::clicked,
            this, &AddressBookPage::on_copyAddress_clicked);
    if (m_deleteAddressButton) {
        connect(m_deleteAddressButton, &QPushButton::clicked,
                this, &AddressBookPage::on_deleteAddress_clicked);
    }
    connect(m_showQRCodeButton, &QPushButton::clicked,
            this, &AddressBookPage::on_showQRCode_clicked);
    connect(m_exportButton, &QPushButton::clicked,
            this, &AddressBookPage::on_exportButton_clicked);
    connect(m_closeButton, &QPushButton::clicked, [this]() {
        if (m_mode == ForSelection) {
            accept();
        } else {
            close();
        }
    });
    connect(m_tableView, &QTableView::customContextMenuRequested,
            this, &AddressBookPage::contextualMenu);
    connect(m_tableView, &QTableView::doubleClicked,
            this, &AddressBookPage::onDoubleClicked);
    connect(m_searchEdit, &QLineEdit::textChanged, [this](const QString& text) {
        if (m_proxyModel) {
            m_proxyModel->setFilterFixedString(text);
        }
    });
}

void AddressBookPage::createActions()
{
    m_contextMenu = new QMenu(this);

    auto* copyAction = m_contextMenu->addAction(tr("&Copy Address"));
    connect(copyAction, &QAction::triggered, this, &AddressBookPage::on_copyAddress_clicked);

    auto* editAction = m_contextMenu->addAction(tr("&Edit"));
    connect(editAction, &QAction::triggered, [this]() {
        auto selection = getSelectedRows();
        if (!selection.isEmpty()) {
            onDoubleClicked(selection.first());
        }
    });

    if (m_tab == SendingTab) {
        auto* deleteAction = m_contextMenu->addAction(tr("&Delete"));
        connect(deleteAction, &QAction::triggered, this, &AddressBookPage::on_deleteAddress_clicked);
    }

    m_contextMenu->addSeparator();

    auto* qrAction = m_contextMenu->addAction(tr("Show &QR Code"));
    connect(qrAction, &QAction::triggered, this, &AddressBookPage::on_showQRCode_clicked);
}

void AddressBookPage::setModel(WalletModel* model)
{
    m_model = model;
    if (!m_model) return;

    m_addressModel = m_model->getAddressTableModel();
    if (!m_addressModel) return;

    // Create proxy model for filtering
    m_proxyModel = new QSortFilterProxyModel(this);
    m_proxyModel->setSourceModel(m_addressModel);
    m_proxyModel->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxyModel->setFilterKeyColumn(-1); // Search all columns
    m_proxyModel->setSortCaseSensitivity(Qt::CaseInsensitive);

    // Filter by tab type
    QString typeFilter = (m_tab == ReceivingTab) ?
        gui::AddressTableModel::Receive : gui::AddressTableModel::Send;
    // Note: AddressTableModel would need to provide type column filtering

    m_tableView->setModel(m_proxyModel);
    m_tableView->sortByColumn(gui::AddressTableModel::Label, Qt::AscendingOrder);

    // Set column widths
    m_tableView->horizontalHeader()->setSectionResizeMode(
        gui::AddressTableModel::Label, QHeaderView::Stretch);
    m_tableView->horizontalHeader()->setSectionResizeMode(
        gui::AddressTableModel::Address, QHeaderView::ResizeToContents);

    // Connect selection changed
    if (auto* sm = m_tableView->selectionModel()) {
        connect(sm, &QItemSelectionModel::selectionChanged,
                this, &AddressBookPage::onSelectionChanged);
    }

    // Select new addresses automatically
    connect(m_addressModel, &gui::AddressTableModel::rowsInserted,
            this, &AddressBookPage::selectNewAddress);
}

void AddressBookPage::on_newAddress_clicked()
{
    if (!m_model) return;

    EditAddressDialog::Mode dialogMode = (m_tab == ReceivingTab) ?
        EditAddressDialog::NewReceivingAddress :
        EditAddressDialog::NewSendingAddress;

    EditAddressDialog dlg(dialogMode, this);
    dlg.setModel(m_model->getAddressTableModel());

    if (dlg.exec() == QDialog::Accepted) {
        // Address was added, will be selected via rowsInserted signal
    }
}

void AddressBookPage::on_copyAddress_clicked()
{
    auto* sm = m_tableView ? m_tableView->selectionModel() : nullptr;
    if (!sm) return;

    auto selection = sm->selectedRows(gui::AddressTableModel::Address);
    if (!selection.isEmpty()) {
        QString address = selection.first().data(Qt::EditRole).toString();
        gui::CopyToClipboardWithAutoClear(address, 30000, this);
    }
}

void AddressBookPage::on_deleteAddress_clicked()
{
    if (!m_model || m_tab != SendingTab) return;

    auto selection = getSelectedRows();
    if (selection.isEmpty()) return;

    QString address = selection.first().data(gui::AddressTableModel::Address).toString();

    if (QMessageBox::question(this, tr("Delete Address"),
            tr("Are you sure you want to delete the address '%1'?").arg(address),
            QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
        m_proxyModel->removeRow(selection.first().row());
    }
}

void AddressBookPage::on_showQRCode_clicked()
{
    auto* sm = m_tableView ? m_tableView->selectionModel() : nullptr;
    if (!sm) return;

    auto selection = sm->selectedRows(gui::AddressTableModel::Address);
    if (!selection.isEmpty()) {
        QString address = selection.first().data(Qt::EditRole).toString();
        QString label = sm->selectedRows(gui::AddressTableModel::Label)
                            .first().data(Qt::EditRole).toString();

        QRCodeDialog dlg(this);
        dlg.setInfo(address, label);
        dlg.exec();
    }
}

void AddressBookPage::on_exportButton_clicked()
{
    exportClicked();
}

void AddressBookPage::exportClicked()
{
    if (!m_proxyModel) {
        QMessageBox::warning(this, tr("Exporting Failed"),
            tr("No address data available to export."));
        return;
    }

    QString filename = QFileDialog::getSaveFileName(this,
        tr("Export Address List"),
        QString(),
        tr("Comma separated file (*.csv)"));

    if (filename.isEmpty()) return;

    // Add .csv extension if not present
    if (!filename.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive)) {
        filename += QLatin1String(".csv");
    }

    gui::CSVModelWriter writer(filename, this);
    writer.setModel(m_proxyModel);

    // Add columns to export
    writer.addColumn(tr("Label"), gui::AddressTableModel::Label, Qt::EditRole);
    writer.addColumn(tr("Address"), gui::AddressTableModel::Address, Qt::EditRole);

    if (writer.write()) {
        QMessageBox::information(this, tr("Export Successful"),
            tr("Address list was successfully exported to %1.").arg(filename));
    } else {
        QMessageBox::warning(this, tr("Exporting Failed"),
            tr("There was an error trying to save the address list to %1.\n"
               "Please check that you have write access to this location.").arg(filename));
    }
}

void AddressBookPage::onSelectionChanged(const QItemSelection& selected,
                                          const QItemSelection& deselected)
{
    Q_UNUSED(deselected);
    updateButtons();

    // Update return value for selection mode
    if (m_mode == ForSelection && !selected.indexes().isEmpty()) {
        auto idx = selected.indexes().first();
        m_returnValue = m_proxyModel->data(
            m_proxyModel->index(idx.row(), gui::AddressTableModel::Address)).toString();
    }
}

void AddressBookPage::onDoubleClicked(const QModelIndex& index)
{
    if (m_mode == ForSelection) {
        // Return selected address
        m_returnValue = m_proxyModel->data(
            m_proxyModel->index(index.row(), gui::AddressTableModel::Address)).toString();
        accept();
    } else {
        // Edit address
        if (!m_model) return;

        EditAddressDialog::Mode dialogMode = (m_tab == ReceivingTab) ?
            EditAddressDialog::EditReceivingAddress :
            EditAddressDialog::EditSendingAddress;

        EditAddressDialog dlg(dialogMode, this);
        dlg.setModel(m_model->getAddressTableModel());

        QModelIndex sourceIdx = m_proxyModel->mapToSource(index);
        dlg.loadRow(sourceIdx.row());

        dlg.exec();
    }
}

void AddressBookPage::contextualMenu(const QPoint& point)
{
    QModelIndex index = m_tableView->indexAt(point);
    if (index.isValid()) {
        m_contextMenu->exec(m_tableView->viewport()->mapToGlobal(point));
    }
}

void AddressBookPage::selectNewAddress(const QModelIndex& parent, int start, int end)
{
    Q_UNUSED(parent);
    Q_UNUSED(end);

    // Select the newly added row
    QModelIndex idx = m_proxyModel->mapFromSource(
        m_addressModel->index(start, 0));
    if (idx.isValid()) {
        m_tableView->selectRow(idx.row());
        m_tableView->scrollTo(idx);
    }
}

void AddressBookPage::updateButtons()
{
    auto* sm = m_tableView ? m_tableView->selectionModel() : nullptr;
    bool hasSelection = sm && sm->hasSelection();
    m_copyAddressButton->setEnabled(hasSelection);
    m_showQRCodeButton->setEnabled(hasSelection);
    if (m_deleteAddressButton) {
        m_deleteAddressButton->setEnabled(hasSelection);
    }
}

QModelIndexList AddressBookPage::getSelectedRows() const
{
    if (!m_tableView) return {};
    auto* sm = m_tableView->selectionModel();
    if (!sm) return {};
    return sm->selectedRows();
}
