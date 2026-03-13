// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_UNITDISPLAYTYPE_H
#define INTCOIN_QT_UNITDISPLAYTYPE_H

#include <QString>
#include <array>
#include <cstdint>

namespace gui {

/**
 * Unit display types for INTcoin amounts.
 *
 * INTcoin uses 4 decimal places (COIN = 10000).
 */
enum class UnitDisplayType : int {
    INT = 0,        // Full INT (1.0000 INT)
    mINT = 1,       // Milli-INT (1000.0 mINT = 1 INT)
    uINT = 2,       // Micro-INT (1000000 uINT = 1 INT)
    BaseUnits = 3,  // Base units (10000 = 1 INT)

    COUNT           // Number of unit types
};

/**
 * Unit information structure.
 */
struct UnitInfo {
    UnitDisplayType type;
    const char* name;
    const char* description;
    int64_t factor;     // How many base units per 1 of this unit
    int decimals;       // Decimal places to display
};

/**
 * Get unit information for a display type.
 */
inline const UnitInfo& GetUnitInfo(UnitDisplayType type) {
    static constexpr std::array<UnitInfo, 4> units = {{
        {UnitDisplayType::INT, "INT", "INTcoin", 10000, 4},
        {UnitDisplayType::mINT, "mINT", "Milli-INTcoin (1/1000)", 10, 1},
        {UnitDisplayType::uINT, "uINT", "Micro-INTcoin (1/1000000)", 1, 0},
        {UnitDisplayType::BaseUnits, "base", "Base units", 1, 0},
    }};

    int index = static_cast<int>(type);
    if (index < 0 || index >= static_cast<int>(units.size())) {
        index = 0;
    }
    return units[index];
}

/**
 * Get the number of available unit types.
 */
inline int GetUnitCount() {
    return static_cast<int>(UnitDisplayType::COUNT);
}

/**
 * Get unit type by index.
 */
inline UnitDisplayType GetUnitByIndex(int index) {
    if (index < 0 || index >= static_cast<int>(UnitDisplayType::COUNT)) {
        return UnitDisplayType::INT;
    }
    return static_cast<UnitDisplayType>(index);
}

/**
 * Get unit name as QString.
 */
inline QString GetUnitName(UnitDisplayType type) {
    return QString::fromUtf8(GetUnitInfo(type).name);
}

/**
 * Get unit description as QString.
 */
inline QString GetUnitDescription(UnitDisplayType type) {
    return QString::fromUtf8(GetUnitInfo(type).description);
}

} // namespace gui

#endif // INTCOIN_QT_UNITDISPLAYTYPE_H
