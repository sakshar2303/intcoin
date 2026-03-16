// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_INTCOINADDRESSVALIDATOR_H
#define INTCOIN_QT_INTCOINADDRESSVALIDATOR_H

#include <QValidator>

/**
 * INTcoin address input validator.
 *
 * Validates Bech32 addresses as they are typed:
 * - Mainnet addresses start with "int1q" (P2PKH) or "int1s" (P2SH)
 * - Testnet addresses start with "tint1q" (P2PKH) or "tint1s" (P2SH)
 *
 * Returns:
 * - Acceptable: Complete valid address
 * - Intermediate: Partial input that could become valid
 * - Invalid: Input that cannot become a valid address
 */
class INTcoinAddressValidator : public QValidator
{
    Q_OBJECT

public:
    explicit INTcoinAddressValidator(QObject* parent = nullptr);

    /**
     * Validate address input.
     *
     * @param input The input string (may be modified)
     * @param pos Cursor position (may be modified)
     * @return Validation state
     */
    State validate(QString& input, int& pos) const override;

private:
    bool isValidPrefix(const QString& input) const;
    bool isValidCharacter(QChar c) const;
};

/**
 * INTcoin amount entry widget validator.
 *
 * Validates monetary amounts as they are typed:
 * - Allows digits, decimal point
 * - Enforces maximum decimal places (4 for INT)
 * - Enforces maximum value (MAX_MONEY)
 */
class INTcoinAmountValidator : public QValidator
{
    Q_OBJECT

public:
    explicit INTcoinAmountValidator(QObject* parent = nullptr);

    /**
     * Validate amount input.
     */
    State validate(QString& input, int& pos) const override;

    /**
     * Fix up input by removing trailing zeros.
     */
    void fixup(QString& input) const override;

private:
    static constexpr int MAX_DECIMALS = 4;  // COIN = 10000
};

#endif // INTCOIN_QT_INTCOINADDRESSVALIDATOR_H
