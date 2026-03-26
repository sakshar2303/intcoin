// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/editaddressdialog.h>
#include <qt/addresstablemodel.h>
#include <qt/intcoinaddressvalidator.h>
#include <qt/qvalidatedlineedit.h>

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QVBoxLayout>

EditAddressDialog::EditAddressDialog(Mode mode, QWidget* parent)
    : QDialog(parent)
    , m_mode(mode)
{
    switch (m_mode) {
    case NewReceivingAddress:
        setWindowTitle(tr("New Receiving Address"));
        break;
    case NewSendingAddress:
        setWindowTitle(tr("New Sending Address"));
        break;
    case EditReceivingAddress:
        setWindowTitle(tr("Edit Receiving Address"));
        break;
    case EditSendingAddress:
        setWindowTitle(tr("Edit Sending Address"));
        break;
    }

    createUI();
}

EditAddressDialog::~EditAddressDialog() = default;

void EditAddressDialog::createUI()
{
    auto* mainLayout = new QVBoxLayout(this);

    // Form layout for fields
    auto* formLayout = new QFormLayout();

    m_labelLabel = new QLabel(tr("&Label:"), this);
    m_labelEdit = new QLineEdit(this);
    m_labelEdit->setPlaceholderText(tr("Enter a label for this address"));
    m_labelLabel->setBuddy(m_labelEdit);
    formLayout->addRow(m_labelLabel, m_labelEdit);

    m_addressLabel = new QLabel(tr("&Address:"), this);
    m_addressEdit = new QValidatedLineEdit(this);
    m_addressLabel->setBuddy(m_addressEdit);

    // Address is read-only for receiving addresses, editable for sending
    if (m_mode == NewReceivingAddress || m_mode == EditReceivingAddress) {
        m_addressEdit->setReadOnly(true);
        m_addressEdit->setPlaceholderText(tr("Address will be generated automatically"));
    } else {
        m_addressEdit->setPlaceholderText(tr("Enter the INTcoin address"));
        // Set validator for sending addresses
        m_addressEdit->setCheckValidator(new INTcoinAddressValidator(this));
    }

    formLayout->addRow(m_addressLabel, m_addressEdit);
    mainLayout->addLayout(formLayout);

    // Button box
    m_buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(m_buttonBox, &QDialogButtonBox::accepted, this, &EditAddressDialog::accept);
    connect(m_buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(m_buttonBox);

    // Set initial focus
    if (m_mode == NewSendingAddress) {
        m_addressEdit->setFocus();
    } else {
        m_labelEdit->setFocus();
    }
}

void EditAddressDialog::setModel(gui::AddressTableModel* model)
{
    m_model = model;
}

void EditAddressDialog::loadRow(int row)
{
    if (!m_model) return;

    m_editRow = row;

    QModelIndex labelIdx = m_model->index(row, gui::AddressTableModel::Label);
    QModelIndex addrIdx = m_model->index(row, gui::AddressTableModel::Address);

    m_labelEdit->setText(labelIdx.data(Qt::EditRole).toString());
    m_addressEdit->setText(addrIdx.data(Qt::EditRole).toString());
    m_address = addrIdx.data(Qt::EditRole).toString();
}

QString EditAddressDialog::getAddress() const
{
    return m_address;
}

void EditAddressDialog::accept()
{
    if (!m_model) {
        QDialog::reject();
        return;
    }

    if (!saveCurrentRow()) {
        return;
    }

    QDialog::accept();
}

bool EditAddressDialog::saveCurrentRow()
{
    if (!m_model) return false;

    QString label = m_labelEdit->text().trimmed();
    QString address = m_addressEdit->text().trimmed();

    switch (m_mode) {
    case NewReceivingAddress:
    case NewSendingAddress: {
        // For sending addresses, validate the address
        if (m_mode == NewSendingAddress && address.isEmpty()) {
            QMessageBox::warning(this, tr("Invalid Address"),
                tr("Please enter a valid INTcoin address."));
            m_addressEdit->setFocus();
            return false;
        }

        // Add new address
        QString type = (m_mode == NewReceivingAddress) ?
            gui::AddressTableModel::Receive : gui::AddressTableModel::Send;

        QString newAddress = m_model->addRow(type, label, address);

        if (newAddress.isEmpty()) {
            // Check the error
            switch (m_model->getEditStatus()) {
            case gui::AddressTableModel::OK:
                // Should not happen
                break;
            case gui::AddressTableModel::NO_CHANGES:
                // Not an error
                break;
            case gui::AddressTableModel::INVALID_ADDRESS:
                QMessageBox::warning(this, tr("Invalid Address"),
                    tr("The entered address '%1' is not a valid INTcoin address.").arg(address));
                m_addressEdit->setFocus();
                return false;
            case gui::AddressTableModel::DUPLICATE_ADDRESS:
                QMessageBox::warning(this, tr("Duplicate Address"),
                    tr("The address '%1' already exists in the address book.").arg(address));
                m_addressEdit->setFocus();
                return false;
            case gui::AddressTableModel::WALLET_UNLOCK_FAILURE:
                QMessageBox::warning(this, tr("Wallet Locked"),
                    tr("Cannot generate new address while wallet is locked."));
                return false;
            case gui::AddressTableModel::KEY_GENERATION_FAILURE:
                QMessageBox::warning(this, tr("Key Generation Failed"),
                    tr("Failed to generate a new address."));
                return false;
            }
            return false;
        }

        m_address = newAddress;
        break;
    }

    case EditReceivingAddress:
    case EditSendingAddress: {
        if (m_editRow < 0) return false;

        // Update the label (address cannot be changed for receiving)
        QModelIndex labelIdx = m_model->index(m_editRow, gui::AddressTableModel::Label);
        m_model->setData(labelIdx, label, Qt::EditRole);

        // For sending addresses, also update the address
        if (m_mode == EditSendingAddress) {
            if (address.isEmpty()) {
                QMessageBox::warning(this, tr("Invalid Address"),
                    tr("Please enter a valid INTcoin address."));
                m_addressEdit->setFocus();
                return false;
            }

            QModelIndex addrIdx = m_model->index(m_editRow, gui::AddressTableModel::Address);
            if (!m_model->setData(addrIdx, address, Qt::EditRole)) {
                // Check error
                if (m_model->getEditStatus() == gui::AddressTableModel::INVALID_ADDRESS) {
                    QMessageBox::warning(this, tr("Invalid Address"),
                        tr("The entered address '%1' is not a valid INTcoin address.").arg(address));
                    m_addressEdit->setFocus();
                    return false;
                }
                if (m_model->getEditStatus() == gui::AddressTableModel::DUPLICATE_ADDRESS) {
                    QMessageBox::warning(this, tr("Duplicate Address"),
                        tr("The address '%1' already exists in the address book.").arg(address));
                    m_addressEdit->setFocus();
                    return false;
                }
            }
        }

        m_address = address;
        break;
    }
    }

    return true;
}
