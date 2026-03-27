// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_SENDCOINSRECIPIENT_H
#define INTCOIN_QT_MODELS_SENDCOINSRECIPIENT_H

#include <consensus/amount.h>

#include <QString>

/**
 * Data structure for a transaction recipient.
 * Used by SendPage and ConfirmSendCoinsDialog.
 */
struct SendCoinsRecipient
{
    QString address;         // Recipient address
    QString label;           // Optional label/name
    CAmount amount{0};       // Amount in base units
    QString message;         // Optional message (for payment protocol)
    QString authenticatedMerchant; // For payment protocol

    // Used for payment requests
    QString paymentRequest;
    bool fSubtractFeeFromAmount{false};

    // Validation state
    bool isValid() const {
        return !address.isEmpty() && amount > 0;
    }

    void clear() {
        address.clear();
        label.clear();
        amount = 0;
        message.clear();
        authenticatedMerchant.clear();
        paymentRequest.clear();
        fSubtractFeeFromAmount = false;
    }
};

#endif // INTCOIN_QT_MODELS_SENDCOINSRECIPIENT_H
