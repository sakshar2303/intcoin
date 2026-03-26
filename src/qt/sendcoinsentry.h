// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SENDCOINSENTRY_H
#define INTCOIN_QT_SENDCOINSENTRY_H

#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>

#include <QWidget>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;
class QDoubleSpinBox;
class QValidatedLineEdit;
class WalletModel;

namespace gui {

class AddressTableModel;

/**
 * Recipient data for a send transaction.
 */
struct SendCoinsRecipient {
    QString address;
    QString label;
    CAmount amount{0};
    QString message;        // Optional payment message
    bool subtractFee{false}; // Subtract fee from amount

    bool IsValid() const {
        return !address.isEmpty() && amount > 0;
    }
};

/**
 * Single entry widget for a send recipient.
 *
 * Used by SendCoinsPage to allow sending to multiple recipients.
 */
class SendCoinsEntry : public QWidget {
    Q_OBJECT

public:
    explicit SendCoinsEntry(QWidget* parent = nullptr);
    ~SendCoinsEntry() override = default;

    /**
     * Set the address book model for address autocomplete.
     */
    void SetAddressTableModel(AddressTableModel* model);

    /**
     * Set the wallet model for address book dialog.
     */
    void SetWalletModel(::WalletModel* model);

    /**
     * Set the display unit for amounts.
     */
    void SetDisplayUnit(UnitDisplayType unit);

    /**
     * Get the recipient data.
     */
    SendCoinsRecipient GetRecipient() const;

    /**
     * Set the recipient data.
     */
    void SetRecipient(const SendCoinsRecipient& recipient);

    /**
     * Clear all input fields.
     */
    void Clear();

    /**
     * Validate the current input.
     *
     * @return true if valid
     */
    bool Validate();

    /**
     * Set focus to the address field.
     */
    void SetFocus();

    /**
     * Check if all fields are empty.
     */
    bool IsEmpty() const;

Q_SIGNALS:
    /**
     * Emitted when the remove button is clicked.
     */
    void removeEntry(SendCoinsEntry* entry);

    /**
     * Emitted when the amount changes.
     */
    void amountChanged();

    /**
     * Emitted when the address is changed.
     */
    void addressChanged();

private Q_SLOTS:
    void OnAddressChanged();
    void OnAmountChanged();
    void OnRemoveClicked();
    void OnAddressBookClicked();
    void OnPasteClicked();

private:
    void SetupUI();
    void UpdateAddressLabel();

    // UI elements
    QValidatedLineEdit* addressEdit_{nullptr};
    QLabel* addressLabel_{nullptr};
    QLineEdit* labelEdit_{nullptr};
    QDoubleSpinBox* amountSpinBox_{nullptr};
    QLabel* unitLabel_{nullptr};
    QPushButton* removeButton_{nullptr};
    QPushButton* addressBookButton_{nullptr};
    QPushButton* pasteButton_{nullptr};

    // Data
    AddressTableModel* addressModel_{nullptr};
    ::WalletModel* walletModel_{nullptr};
    UnitDisplayType displayUnit_{UnitDisplayType::INT};
};

} // namespace gui

#endif // INTCOIN_QT_SENDCOINSENTRY_H
