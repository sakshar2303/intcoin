// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WIDGETS_SENDCOINSENTRY_H
#define INTCOIN_QT_WIDGETS_SENDCOINSENTRY_H

#include <qt/models/sendcoinsrecipient.h>

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QCheckBox;

namespace gui {

/**
 * Single entry widget for a transaction recipient.
 *
 * Contains address, label, and amount fields with validation.
 * Multiple entries can be stacked for multi-recipient transactions.
 */
class SendCoinsEntry : public QWidget
{
    Q_OBJECT

public:
    explicit SendCoinsEntry(QWidget* parent = nullptr);
    ~SendCoinsEntry() override = default;

    /** Get the recipient data from this entry */
    SendCoinsRecipient getValue() const;

    /** Set the recipient data */
    void setValue(const SendCoinsRecipient& value);

    /** Clear all fields */
    void clear();

    /** Set focus to the address field */
    void setFocus();

    /** Check if inputs are valid */
    bool validate() const;

    /** Get the validation error message */
    QString getValidationError() const;

    /** Set whether this is the only entry (hides remove button) */
    void setRemovable(bool removable);

    /** Check if subtract fee from amount is enabled */
    bool getSubtractFeeFromAmount() const;

Q_SIGNALS:
    /** Emitted when the remove button is clicked */
    void removeEntry(SendCoinsEntry* entry);

    /** Emitted when any field changes */
    void dataChanged();

    /** Emitted when the pay-to address changes */
    void addressChanged(const QString& address);

private Q_SLOTS:
    void onRemoveClicked();
    void onAddressChanged();
    void onAmountChanged();
    void onPasteClicked();
    void onClearClicked();

private:
    void setupUI();
    void updateValidationState();
    bool validateAddress() const;
    bool validateAmount() const;

    // UI elements
    QLineEdit* m_payToEdit{nullptr};
    QLineEdit* m_labelEdit{nullptr};
    QLineEdit* m_amountEdit{nullptr};
    QLabel* m_amountUnitLabel{nullptr};
    QCheckBox* m_subtractFeeCheck{nullptr};
    QPushButton* m_pasteBtn{nullptr};
    QPushButton* m_clearBtn{nullptr};
    QPushButton* m_removeBtn{nullptr};

    // Validation
    QLabel* m_validationIcon{nullptr};
    QString m_validationError;
};

} // namespace gui

#endif // INTCOIN_QT_WIDGETS_SENDCOINSENTRY_H
