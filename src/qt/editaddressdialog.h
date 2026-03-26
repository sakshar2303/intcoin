// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_EDITADDRESSDIALOG_H
#define INTCOIN_QT_EDITADDRESSDIALOG_H

#include <QDialog>

namespace gui {
class AddressTableModel;
}

class QValidatedLineEdit;

QT_BEGIN_NAMESPACE
class QDialogButtonBox;
class QLabel;
class QLineEdit;
QT_END_NAMESPACE

/**
 * Dialog for editing an address book entry.
 *
 * Supports creating new receiving/sending addresses and editing existing ones.
 */
class EditAddressDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * Dialog modes.
     */
    enum Mode {
        NewReceivingAddress,    // Create new receiving address
        NewSendingAddress,      // Create new sending address (contact)
        EditReceivingAddress,   // Edit existing receiving address
        EditSendingAddress      // Edit existing sending address
    };

    explicit EditAddressDialog(Mode mode, QWidget* parent = nullptr);
    ~EditAddressDialog();

    /**
     * Set the model for address operations.
     */
    void setModel(gui::AddressTableModel* model);

    /**
     * Load data from a row in the model.
     *
     * @param row Row index to load
     */
    void loadRow(int row);

    /**
     * Get the entered address.
     */
    QString getAddress() const;

public Q_SLOTS:
    void accept() override;

private:
    Mode m_mode;
    gui::AddressTableModel* m_model{nullptr};
    int m_editRow{-1};

    // UI elements
    QLabel* m_labelLabel{nullptr};
    QLineEdit* m_labelEdit{nullptr};
    QLabel* m_addressLabel{nullptr};
    QValidatedLineEdit* m_addressEdit{nullptr};
    QDialogButtonBox* m_buttonBox{nullptr};

    QString m_address;

    void createUI();
    bool saveCurrentRow();
};

#endif // INTCOIN_QT_EDITADDRESSDIALOG_H
