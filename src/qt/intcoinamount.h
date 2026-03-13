// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_INTCOINAMOUNT_H
#define INTCOIN_QT_INTCOINAMOUNT_H

#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>

#include <QString>
#include <QLocale>

#include <cstdint>
#include <optional>

namespace gui {

/**
 * INTcoin amount formatting and parsing for Qt GUI.
 *
 * Handles conversion between CAmount (base units) and formatted
 * display strings in various unit types.
 */
class INTcoinAmount {
public:
    /**
     * Format an amount for display.
     *
     * @param amount Amount in base units
     * @param unit Display unit type
     * @param separators Use thousands separators
     * @param justify Right-justify with spaces
     * @return Formatted string
     */
    static QString Format(CAmount amount,
                         UnitDisplayType unit = UnitDisplayType::INT,
                         bool separators = true,
                         bool justify = false);

    /**
     * Format an amount with the unit suffix.
     *
     * @param amount Amount in base units
     * @param unit Display unit type
     * @param separators Use thousands separators
     * @return Formatted string with unit suffix
     */
    static QString FormatWithUnit(CAmount amount,
                                  UnitDisplayType unit = UnitDisplayType::INT,
                                  bool separators = true);

    /**
     * Format an amount as HTML with colored +/- prefix.
     *
     * @param amount Amount in base units
     * @param unit Display unit type
     * @param sign Show +/- sign
     * @return HTML formatted string
     */
    static QString FormatHtmlWithUnit(CAmount amount,
                                      UnitDisplayType unit = UnitDisplayType::INT,
                                      bool sign = true);

    /**
     * Parse a user-entered amount string.
     *
     * @param text Input string
     * @param unit Expected unit type
     * @return Parsed amount in base units, or nullopt on error
     */
    static std::optional<CAmount> Parse(const QString& text,
                                        UnitDisplayType unit = UnitDisplayType::INT);

    /**
     * Check if a string is a valid amount.
     *
     * @param text Input string
     * @param unit Expected unit type
     * @return true if valid
     */
    static bool IsValidAmount(const QString& text,
                             UnitDisplayType unit = UnitDisplayType::INT);

    /**
     * Get the maximum number of base units.
     */
    static CAmount MaxMoney() { return MAX_MONEY; }

    /**
     * Get the base unit factor (COIN).
     */
    static CAmount Coin() { return COIN; }

    /**
     * Get the number of decimal places for INT display.
     */
    static int Decimals() { return 4; }

    /**
     * Convert between unit types.
     *
     * @param amount Amount in base units
     * @param fromUnit Source unit (must be BaseUnits)
     * @param toUnit Target unit
     * @return Amount in target unit as double
     */
    static double ConvertToDisplay(CAmount amount, UnitDisplayType toUnit);

    /**
     * Convert from display unit to base units.
     *
     * @param displayAmount Amount in display units
     * @param fromUnit Display unit type
     * @return Amount in base units
     */
    static CAmount ConvertFromDisplay(double displayAmount, UnitDisplayType fromUnit);

    /**
     * Get the factor for a unit type.
     */
    static int64_t Factor(UnitDisplayType unit);

    /**
     * Get the decimal places for a unit type.
     */
    static int UnitDecimals(UnitDisplayType unit);

private:
    static QLocale locale_;
};

} // namespace gui

#endif // INTCOIN_QT_INTCOINAMOUNT_H
