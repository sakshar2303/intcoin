// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/pages/addressbookpage.h>
#include <qt/models/addresstablemodel.h>
#include <qt/dialogs/editaddressdialog.h>
#include <qt/qrcodedialog.h>
#include <qt/guiutil.h>
#include <qt/guiconstants.h>

#include <qt/nodeinterface.h>
#include <util/logging.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>

namespace gui {

AddressBookPage::AddressBookPage(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
    refresh();
}

void AddressBookPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(15);
    mainLayout->setContentsMargins(20, 20, 20, 20);

    // Title
    QLabel* title = new QLabel(tr("Address Book"), this);
    QFont titleFont = title->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    title->setFont(titleFont);
    mainLayout->addWidget(title);

    // Filter row
    QHBoxLayout* filterLayout = new QHBoxLayout();

    m_typeFilter = new QComboBox(this);
    m_typeFilter->addItem(tr("All Addresses"), static_cast<int>(AddressTableModel::AddressType::All));
    m_typeFilter->addItem(tr("Receiving"), static_cast<int>(AddressTableModel::AddressType::Receiving));
    m_typeFilter->addItem(tr("Sending"), static_cast<int>(AddressTableModel::AddressType::Sending));
    connect(m_typeFilter, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &AddressBookPage::onTypeFilterChanged);
    filterLayout->addWidget(m_typeFilter);

    filterLayout->addStretch();

    QLabel* searchLabel = new QLabel(tr("Search:"), this);
    filterLayout->addWidget(searchLabel);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(tr("Filter by address or label..."));
    m_searchEdit->setMinimumWidth(250);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &AddressBookPage::onSearchChanged);
    filterLayout->addWidget(m_searchEdit);

    mainLayout->addLayout(filterLayout);

    // Table
    m_model = new AddressTableModel(m_nodeInterface, this);

    m_tableView = new QTableView(this);
    m_tableView->setModel(m_model);
    m_tableView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tableView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tableView->setSortingEnabled(true);
    m_tableView->verticalHeader()->hide();

    // Column sizing
    m_tableView->horizontalHeader()->setSectionResizeMode(AddressTableModel::Label, QHeaderView::Stretch);
    m_tableView->horizontalHeader()->setSectionResizeMode(AddressTableModel::Address, QHeaderView::ResizeToContents);
    m_tableView->horizontalHeader()->setSectionResizeMode(AddressTableModel::Type, QHeaderView::ResizeToContents);

    // Use monospace font for address column
    m_tableView->setFont(font());

    connect(m_tableView->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &AddressBookPage::onSelectionChanged);
    connect(m_tableView, &QTableView::doubleClicked, this, &AddressBookPage::onDoubleClicked);
    connect(m_tableView, &QWidget::customContextMenuRequested, this, &AddressBookPage::onContextMenu);

    mainLayout->addWidget(m_tableView, 1);

    // Button row
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_newReceivingBtn = new QPushButton(tr("New Receiving"), this);
    m_newReceivingBtn->setToolTip(tr("Generate a new receiving address"));
    connect(m_newReceivingBtn, &QPushButton::clicked, this, &AddressBookPage::onNewReceiving);
    buttonLayout->addWidget(m_newReceivingBtn);

    m_newSendingBtn = new QPushButton(tr("New Contact"), this);
    m_newSendingBtn->setToolTip(tr("Add a new contact address"));
    connect(m_newSendingBtn, &QPushButton::clicked, this, &AddressBookPage::onNewSending);
    buttonLayout->addWidget(m_newSendingBtn);

    buttonLayout->addStretch();

    m_editBtn = new QPushButton(tr("Edit"), this);
    m_editBtn->setEnabled(false);
    connect(m_editBtn, &QPushButton::clicked, this, &AddressBookPage::onEdit);
    buttonLayout->addWidget(m_editBtn);

    m_deleteBtn = new QPushButton(tr("Delete"), this);
    m_deleteBtn->setEnabled(false);
    connect(m_deleteBtn, &QPushButton::clicked, this, &AddressBookPage::onDelete);
    buttonLayout->addWidget(m_deleteBtn);

    m_copyBtn = new QPushButton(tr("Copy"), this);
    m_copyBtn->setEnabled(false);
    connect(m_copyBtn, &QPushButton::clicked, this, &AddressBookPage::onCopy);
    buttonLayout->addWidget(m_copyBtn);

    m_qrBtn = new QPushButton(tr("QR Code"), this);
    m_qrBtn->setEnabled(false);
    connect(m_qrBtn, &QPushButton::clicked, this, &AddressBookPage::onShowQR);
    buttonLayout->addWidget(m_qrBtn);

    mainLayout->addLayout(buttonLayout);

    // Count label
    m_countLabel = new QLabel(this);
    mainLayout->addWidget(m_countLabel);

    setLayout(mainLayout);
}

QString AddressBookPage::selectedAddress() const
{
    QModelIndexList selection = m_tableView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return QString();
    return m_model->addressAt(selection.first().row());
}

void AddressBookPage::refresh()
{
    m_model->refresh();
    m_countLabel->setText(tr("%1 addresses").arg(m_model->rowCount()));
}

void AddressBookPage::onNewReceiving()
{
    EditAddressDialog dialog(EditAddressDialog::Mode::NewReceiving, m_nodeInterface, this);
    if (dialog.exec() == QDialog::Accepted) {
        QString addr = dialog.address();
        QString label = dialog.label();

        m_model->addAddress(addr, label, AddressEntry::Type::Receiving);
        m_countLabel->setText(tr("%1 addresses").arg(m_model->rowCount()));

        LOG_INFO(logging::Category::WALLET, "New receiving address added via UI: " + addr.toStdString());
    }
}

void AddressBookPage::onNewSending()
{
    EditAddressDialog dialog(EditAddressDialog::Mode::NewSending, m_nodeInterface, this);
    if (dialog.exec() == QDialog::Accepted) {
        QString addr = dialog.address();
        QString label = dialog.label();

        if (m_model->addAddress(addr, label, AddressEntry::Type::Sending)) {
            m_countLabel->setText(tr("%1 addresses").arg(m_model->rowCount()));
            LOG_INFO(logging::Category::WALLET, "New sending address added via UI: " + addr.toStdString());
        } else {
            QMessageBox::warning(this, tr("Error"),
                tr("Could not add address. It may already exist."));
        }
    }
}

void AddressBookPage::onEdit()
{
    QModelIndexList selection = m_tableView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    int row = selection.first().row();
    QString addr = m_model->addressAt(row);
    QString label = m_model->getLabel(addr);

    EditAddressDialog dialog(EditAddressDialog::Mode::Edit, m_nodeInterface, this);
    dialog.setData(addr, label);

    if (dialog.exec() == QDialog::Accepted) {
        m_model->updateLabel(addr, dialog.label());
    }
}

void AddressBookPage::onDelete()
{
    QModelIndexList selection = m_tableView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    int row = selection.first().row();
    QString addr = m_model->addressAt(row);
    AddressEntry::Type type = m_model->typeAt(row);

    if (type == AddressEntry::Type::Receiving) {
        QMessageBox::information(this, tr("Cannot Delete"),
            tr("Receiving addresses cannot be deleted. You can only edit their labels."));
        return;
    }

    QMessageBox::StandardButton reply = QMessageBox::question(this, tr("Delete Address"),
        tr("Are you sure you want to delete this address from your address book?\n\n%1").arg(addr),
        QMessageBox::Yes | QMessageBox::No);

    if (reply == QMessageBox::Yes) {
        m_model->removeAddress(addr);
        m_countLabel->setText(tr("%1 addresses").arg(m_model->rowCount()));
    }
}

void AddressBookPage::onCopy()
{
    QString addr = selectedAddress();
    if (!addr.isEmpty()) {
        QApplication::clipboard()->setText(addr);
        LOG_DEBUG(logging::Category::WALLET, "Address copied to clipboard: " + addr.toStdString());
    }
}

void AddressBookPage::onShowQR()
{
    QString addr = selectedAddress();
    if (addr.isEmpty()) return;

    QRCodeDialog dialog(this);
    dialog.setInfo(addr, m_model->getLabel(addr));
    dialog.exec();
}

void AddressBookPage::onSelectionChanged()
{
    updateButtons();
}

void AddressBookPage::onDoubleClicked(const QModelIndex& index)
{
    if (!index.isValid()) return;

    QString addr = m_model->addressAt(index.row());
    QString label = m_model->getLabel(addr);

    Q_EMIT addressSelected(addr, label);
}

void AddressBookPage::onTypeFilterChanged(int index)
{
    auto type = static_cast<AddressTableModel::AddressType>(m_typeFilter->currentData().toInt());
    m_model->setTypeFilter(type);
    m_countLabel->setText(tr("%1 addresses").arg(m_model->rowCount()));
}

void AddressBookPage::onSearchChanged(const QString& text)
{
    m_model->setSearchFilter(text);
    m_countLabel->setText(tr("%1 addresses").arg(m_model->rowCount()));
}

void AddressBookPage::onContextMenu(const QPoint& pos)
{
    QModelIndex index = m_tableView->indexAt(pos);
    if (!index.isValid()) return;

    QString addr = m_model->addressAt(index.row());
    AddressEntry::Type type = m_model->typeAt(index.row());

    QMenu menu(this);

    QAction* copyAction = menu.addAction(tr("Copy Address"));
    connect(copyAction, &QAction::triggered, this, &AddressBookPage::onCopy);

    QAction* qrAction = menu.addAction(tr("Show QR Code"));
    connect(qrAction, &QAction::triggered, this, &AddressBookPage::onShowQR);

    menu.addSeparator();

    QAction* editAction = menu.addAction(tr("Edit Label"));
    connect(editAction, &QAction::triggered, this, &AddressBookPage::onEdit);

    if (type == AddressEntry::Type::Sending) {
        QAction* deleteAction = menu.addAction(tr("Delete"));
        connect(deleteAction, &QAction::triggered, this, &AddressBookPage::onDelete);
    }

    menu.exec(m_tableView->viewport()->mapToGlobal(pos));
}

void AddressBookPage::updateButtons()
{
    bool hasSelection = !m_tableView->selectionModel()->selectedRows().isEmpty();

    m_editBtn->setEnabled(hasSelection);
    m_copyBtn->setEnabled(hasSelection);
    m_qrBtn->setEnabled(hasSelection);

    // Delete only enabled for sending addresses
    if (hasSelection) {
        int row = m_tableView->selectionModel()->selectedRows().first().row();
        AddressEntry::Type type = m_model->typeAt(row);
        m_deleteBtn->setEnabled(type == AddressEntry::Type::Sending);
    } else {
        m_deleteBtn->setEnabled(false);
    }
}

} // namespace gui
