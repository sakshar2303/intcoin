// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/intcoinamount.h>

#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <cmath>

namespace gui {

QLocale INTcoinAmount::locale_ = QLocale::system();

QString INTcoinAmount::Format(CAmount amount, UnitDisplayType unit,
                              bool separators, bool justify)
{
    const auto& info = GetUnitInfo(unit);
    int64_t factor = info.factor;
    int decimals = info.decimals;

    // Handle negative amounts
    bool negative = amount < 0;
    if (negative) {
        amount = -amount;
    }

    // Split into integer and fractional parts
    int64_t intPart = amount / factor;
    int64_t fracPart = amount % factor;

    // Format integer part
    QString intStr = QString::number(intPart);

    // Add thousands separators if requested
    if (separators && intStr.length() > 3) {
        QString result;
        int pos = intStr.length() % 3;
        if (pos == 0) pos = 3;

        result = intStr.left(pos);
        for (int i = pos; i < intStr.length(); i += 3) {
            result += locale_.groupSeparator() + intStr.mid(i, 3);
        }
        intStr = result;
    }

    // Format fractional part
    QString fracStr;
    if (decimals > 0) {
        // Calculate the divisor for fractional part based on decimals
        int64_t fracDivisor = 1;
        for (int i = 0; i < decimals; ++i) {
            fracDivisor *= 10;
        }

        // Scale fracPart to have exactly 'decimals' digits
        int64_t scaledFrac = fracPart * fracDivisor / factor;
        fracStr = QString::number(scaledFrac).rightJustified(decimals, '0');

        // Trim trailing zeros but keep at least 2 decimal places for INT
        if (unit == UnitDisplayType::INT) {
            while (fracStr.length() > 2 && fracStr.endsWith('0')) {
                fracStr.chop(1);
            }
        }
    }

    // Combine parts
    QString result;
    if (negative) {
        result = "-";
    }
    result += intStr;
    if (!fracStr.isEmpty()) {
        result += locale_.decimalPoint() + fracStr;
    }

    // Right-justify if requested
    if (justify) {
        // Estimate max width: 15 digits + 4 decimals + separators + sign
        int maxWidth = 25;
        result = result.rightJustified(maxWidth, ' ');
    }

    return result;
}

QString INTcoinAmount::FormatWithUnit(CAmount amount, UnitDisplayType unit,
                                      bool separators)
{
    return Format(amount, unit, separators) + " " + GetUnitName(unit);
}

QString INTcoinAmount::FormatHtmlWithUnit(CAmount amount, UnitDisplayType unit,
                                          bool sign)
{
    QString str = FormatWithUnit(amount, unit, true);

    if (sign && amount != 0) {
        if (amount > 0) {
            str = QString("<span style='color:#10b981;'>+%1</span>").arg(str);
        } else {
            str = QString("<span style='color:#ef4444;'>%1</span>").arg(str);
        }
    }

    return str;
}

std::optional<CAmount> INTcoinAmount::Parse(const QString& text,
                                            UnitDisplayType unit)
{
    if (text.isEmpty()) {
        return std::nullopt;
    }

    // Clean up input: remove whitespace, currency symbols, unit names
    QString cleaned = text.trimmed();
    cleaned.remove(QRegularExpression("[^0-9.,+-]"));

    // Handle negative sign
    bool negative = cleaned.startsWith('-');
    if (negative || cleaned.startsWith('+')) {
        cleaned = cleaned.mid(1);
    }

    // Split on decimal point (handle both . and ,)
    QString decimalSep = QString(locale_.decimalPoint());
    QStringList parts = cleaned.split(QRegularExpression("[.,]"));

    if (parts.isEmpty() || parts.size() > 2) {
        return std::nullopt;
    }

    // Parse integer part (remove thousands separators)
    QString intPart = parts[0];
    intPart.remove(locale_.groupSeparator());

    bool ok = false;
    int64_t intValue = intPart.toLongLong(&ok);
    if (!ok) {
        return std::nullopt;
    }

    // Parse fractional part
    int64_t fracValue = 0;
    const auto& info = GetUnitInfo(unit);
    int64_t factor = info.factor;
    int maxDecimals = info.decimals;

    if (parts.size() == 2) {
        QString fracPart = parts[1];

        // Limit decimal places
        if (fracPart.length() > maxDecimals) {
            fracPart = fracPart.left(maxDecimals);
        }

        // Pad or convert based on decimal places
        while (fracPart.length() < maxDecimals) {
            fracPart += '0';
        }

        fracValue = fracPart.toLongLong(&ok);
        if (!ok) {
            return std::nullopt;
        }
    }

    // Combine into base units
    CAmount result = intValue * factor + fracValue;

    if (negative) {
        result = -result;
    }

    // Validate range
    if (!MoneyRange(result)) {
        return std::nullopt;
    }

    return result;
}

bool INTcoinAmount::IsValidAmount(const QString& text, UnitDisplayType unit)
{
    return Parse(text, unit).has_value();
}

double INTcoinAmount::ConvertToDisplay(CAmount amount, UnitDisplayType toUnit)
{
    const auto& info = GetUnitInfo(toUnit);
    return static_cast<double>(amount) / info.factor;
}

CAmount INTcoinAmount::ConvertFromDisplay(double displayAmount, UnitDisplayType fromUnit)
{
    const auto& info = GetUnitInfo(fromUnit);
    return static_cast<CAmount>(std::round(displayAmount * info.factor));
}

int64_t INTcoinAmount::Factor(UnitDisplayType unit)
{
    return GetUnitInfo(unit).factor;
}

int INTcoinAmount::UnitDecimals(UnitDisplayType unit)
{
    return GetUnitInfo(unit).decimals;
}

} // namespace gui
