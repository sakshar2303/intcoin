// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/intcoinaddressvalidator.h>

#include <QLocale>

// Bech32 character set (lowercase, no 1, b, i, o)
static const QString BECH32_CHARS = "023456789acdefghjklmnpqrstuvwxyz";

// Valid INTcoin address prefixes
static const QStringList MAINNET_PREFIXES = {"int1q", "int1s"};
static const QStringList TESTNET_PREFIXES = {"tint1q", "tint1s"};

// ============================================================================
// INTcoinAddressValidator
// ============================================================================

INTcoinAddressValidator::INTcoinAddressValidator(QObject* parent)
    : QValidator(parent)
{
}

QValidator::State INTcoinAddressValidator::validate(QString& input, int& pos) const
{
    Q_UNUSED(pos);

    // Empty input is intermediate
    if (input.isEmpty()) {
        return Intermediate;
    }

    // Convert to lowercase for consistency
    QString lower = input.toLower();
    if (lower != input) {
        input = lower;
    }

    // Check if input could be a valid prefix start
    if (lower.length() <= 5) {
        // Check against all possible prefixes
        for (const QString& prefix : MAINNET_PREFIXES + TESTNET_PREFIXES) {
            if (prefix.startsWith(lower) || lower.startsWith(prefix)) {
                return Intermediate;
            }
        }
        return Invalid;
    }

    // Check that we have a valid prefix
    if (!isValidPrefix(lower)) {
        return Invalid;
    }

    // Check all characters after prefix
    QString data = lower.mid(5);  // After "int1q" or "tint1"
    for (QChar c : data) {
        if (!isValidCharacter(c)) {
            return Invalid;
        }
    }

    // A complete address is typically 62-90 characters for Bech32
    // With Dilithium keys (20 bytes hash160), ~38 chars for data portion
    // Total: int1q + ~38 = ~43 chars minimum for mainnet
    // Total: tint1q + ~38 = ~44 chars minimum for testnet
    int minLength = lower.startsWith("tint") ? 44 : 43;
    int maxLength = 100;  // Reasonable upper bound

    if (lower.length() < minLength) {
        return Intermediate;
    }

    if (lower.length() > maxLength) {
        return Invalid;
    }

    // Full validation would check the Bech32 checksum
    // For now, accept addresses of appropriate length
    return Acceptable;
}

bool INTcoinAddressValidator::isValidPrefix(const QString& input) const
{
    for (const QString& prefix : MAINNET_PREFIXES + TESTNET_PREFIXES) {
        if (input.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}

bool INTcoinAddressValidator::isValidCharacter(QChar c) const
{
    return BECH32_CHARS.contains(c);
}

// ============================================================================
// INTcoinAmountValidator
// ============================================================================

INTcoinAmountValidator::INTcoinAmountValidator(QObject* parent)
    : QValidator(parent)
{
}

QValidator::State INTcoinAmountValidator::validate(QString& input, int& pos) const
{
    Q_UNUSED(pos);

    if (input.isEmpty()) {
        return Intermediate;
    }

    // Allow leading zeros to be typed
    QString trimmed = input.trimmed();
    if (trimmed.isEmpty()) {
        return Intermediate;
    }

    // Check for invalid characters
    bool hasDecimal = false;
    int decimalPos = -1;

    for (int i = 0; i < trimmed.length(); ++i) {
        QChar c = trimmed[i];

        if (c.isDigit()) {
            continue;
        }

        // Allow decimal separator (locale-aware)
        QString decSep = QLocale::system().decimalPoint();
        if (c == '.' || decSep.contains(c)) {
            if (hasDecimal) {
                return Invalid;  // Multiple decimals
            }
            hasDecimal = true;
            decimalPos = i;
            continue;
        }

        return Invalid;  // Invalid character
    }

    // Check decimal places
    if (hasDecimal && decimalPos >= 0) {
        int decimals = trimmed.length() - decimalPos - 1;
        if (decimals > MAX_DECIMALS) {
            return Invalid;
        }
    }

    // Check for reasonable value (MAX_MONEY check)
    bool ok;
    double value = trimmed.toDouble(&ok);
    if (!ok) {
        return Intermediate;
    }

    // MAX_MONEY = 221 trillion INT
    if (value > 221000000000000.0) {
        return Invalid;
    }

    if (value < 0) {
        return Invalid;
    }

    return Acceptable;
}

void INTcoinAmountValidator::fixup(QString& input) const
{
    // Remove trailing zeros after decimal point
    if (input.contains('.')) {
        while (input.endsWith('0')) {
            input.chop(1);
        }
        if (input.endsWith('.')) {
            input.chop(1);
        }
    }

    // Remove leading zeros (except for "0.xxx")
    while (input.length() > 1 && input.startsWith('0') && input[1] != '.') {
        input.remove(0, 1);
    }
}
