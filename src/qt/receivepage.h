// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_RECEIVEPAGE_H
#define INTCOIN_QT_RECEIVEPAGE_H

#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class QDoubleSpinBox;

class WalletModel;

namespace gui {

class AddressTableModel;

/**
 * Request payment information.
 */
struct PaymentRequest {
    QString address;
    QString label;
    CAmount amount{0};
    QString message;

    /**
     * Generate a payment URI.
     */
    QString ToUri() const;

    /**
     * Parse a payment URI.
     */
    static PaymentRequest FromUri(const QString& uri);
};

/**
 * Receive page widget.
 *
 * Shows receiving addresses and allows creating payment requests.
 */
class ReceivePage : public QWidget {
    Q_OBJECT

public:
    explicit ReceivePage(QWidget* parent = nullptr);
    ~ReceivePage() override = default;

    /**
     * Set the wallet model for address generation.
     */
    void SetWalletModel(::WalletModel* model);

    /**
     * Set the address book model.
     */
    void SetAddressTableModel(AddressTableModel* model);

    /**
     * Set the display unit.
     */
    void SetDisplayUnit(UnitDisplayType unit);

public Q_SLOTS:
    /**
     * Generate a new receiving address.
     */
    void GenerateNewAddress();

    /**
     * Create a payment request.
     */
    void CreatePaymentRequest();

    /**
     * Show address details.
     */
    void ShowAddressDetails(const QString& address);

Q_SIGNALS:
    /**
     * Emitted when a new address is generated.
     */
    void newAddressGenerated(const QString& address);

    /**
     * Emitted when a payment request is created.
     */
    void paymentRequestCreated(const PaymentRequest& request);

private Q_SLOTS:
    void OnGenerateAddressClicked();
    void OnCreateRequestClicked();
    void OnCopyAddressClicked();
    void OnShowQRClicked();
    void OnDeleteAddressClicked();
    void OnAddressSelected(const QModelIndex& index);
    void OnAddressContextMenu(const QPoint& pos);

private:
    void SetupUI();
    void UpdateCurrentAddress();
    void InitializeCurrentAddress();

    // UI elements - Request section
    QLineEdit* labelEdit_{nullptr};
    QDoubleSpinBox* amountSpinBox_{nullptr};
    QLineEdit* messageEdit_{nullptr};
    QPushButton* createRequestButton_{nullptr};

    // UI elements - Current address
    QLabel* currentAddressLabel_{nullptr};
    QLineEdit* addressDisplay_{nullptr};
    QPushButton* copyButton_{nullptr};
    QPushButton* showQRButton_{nullptr};
    QPushButton* generateButton_{nullptr};

    // UI elements - Address list
    QTableView* addressTable_{nullptr};
    QPushButton* deleteButton_{nullptr};

    // Data
    ::WalletModel* walletModel_{nullptr};
    AddressTableModel* addressModel_{nullptr};
    UnitDisplayType displayUnit_{UnitDisplayType::INT};
    QString currentAddress_;
};

} // namespace gui

#endif // INTCOIN_QT_RECEIVEPAGE_H
