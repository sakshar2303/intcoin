// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_GUICONSTANTS_H
#define INTCOIN_QT_GUICONSTANTS_H

#include <version.h>

#include <chrono>
#include <cstdint>
#include <string>

namespace gui {

// Application info (version defined in version.h)
static constexpr const char* APP_NAME = version::CLIENT_NAME;
static constexpr const char* ORG_NAME = "INTcoin";
static constexpr const char* ORG_DOMAIN = "international-coin.org";

// Version string helper for Qt (cannot use constexpr std::string)
inline const char* APP_VERSION() {
    static std::string ver = version::GetVersionString();
    return ver.c_str();
}

// Window dimensions
static constexpr int DEFAULT_WINDOW_WIDTH = 1024;
static constexpr int DEFAULT_WINDOW_HEIGHT = 680;
static constexpr int MIN_WINDOW_WIDTH = 800;
static constexpr int MIN_WINDOW_HEIGHT = 500;

// UI update intervals (milliseconds)
static constexpr int MODEL_UPDATE_DELAY_MS = 250;
static constexpr int BALANCE_UPDATE_INTERVAL_MS = 10000;
static constexpr int PEER_UPDATE_INTERVAL_MS = 30000;
static constexpr int BLOCK_UPDATE_INTERVAL_MS = 1000;

// Transaction table
static constexpr int TRANSACTION_PAGE_SIZE = 100;
static constexpr int MAX_RECENT_TRANSACTIONS = 10;

// Address table
static constexpr int MAX_ADDRESS_LABEL_LENGTH = 128;

// Colors (hex RGB)
namespace colors {
    // Brand colors
    static constexpr const char* CYAN = "#00d4ff";
    static constexpr const char* BLUE = "#0084ff";
    static constexpr const char* PURPLE = "#6b4ce6";
    static constexpr const char* PURPLE_DARK = "#4c1d95";
    static constexpr const char* PURPLE_LIGHT = "#8b5cf6";

    // Status colors
    static constexpr const char* SUCCESS = "#10b981";
    static constexpr const char* SUCCESS_BG = "#d1fae5";  // Light success background
    static constexpr const char* SUCCESS_TEXT = "#059669"; // Dark green for text
    static constexpr const char* WARNING = "#f59e0b";
    static constexpr const char* WARNING_BG = "#fef3c7";  // Light warning background
    static constexpr const char* WARNING_TEXT = "#d97706"; // Dark amber for text
    static constexpr const char* COLOR_ERROR = "#ef4444";  // Renamed to avoid Windows ERROR macro
    static constexpr const char* ERROR_BG = "#fee2e2";    // Light error background
    static constexpr const char* ERROR_TEXT = "#dc2626";  // Dark red for text
    static constexpr const char* INFO = "#3b82f6";
    static constexpr const char* INFO_BG = "#dbeafe";     // Light info background
    static constexpr const char* INFO_TEXT = "#2563eb";   // Dark blue for text

    // Transaction status
    static constexpr const char* TX_CONFIRMED = "#10b981";
    static constexpr const char* TX_PENDING = "#f59e0b";
    static constexpr const char* TX_CONFLICTED = "#ef4444";

    // Background colors
    static constexpr const char* BG_LIGHT = "#ffffff";
    static constexpr const char* BG_DARK = "#1a1a2e";
    static constexpr const char* BG_CARD_LIGHT = "#f8fafc";
    static constexpr const char* BG_CARD_DARK = "#2d2d3f";
    static constexpr const char* BG_HOVER_LIGHT = "#f1f5f9";
    static constexpr const char* BG_HOVER_DARK = "#374151";

    // Text colors
    static constexpr const char* TEXT_LIGHT = "#0f172a";
    static constexpr const char* TEXT_DARK = "#e4e4e7";
    static constexpr const char* TEXT_MUTED_LIGHT = "#64748b";
    static constexpr const char* TEXT_MUTED_DARK = "#9ca3af";

    // Border colors
    static constexpr const char* BORDER_LIGHT = "#e2e8f0";
    static constexpr const char* BORDER_DARK = "#4b5563";
}

// Font sizes (points)
namespace fonts {
    static constexpr int SIZE_SMALL = 10;
    static constexpr int SIZE_NORMAL = 12;
    static constexpr int SIZE_LARGE = 14;
    static constexpr int SIZE_TITLE = 18;
    static constexpr int SIZE_HEADER = 24;
    static constexpr int SIZE_BALANCE = 32;
}

// Icon sizes
namespace icons {
    static constexpr int SIZE_SMALL = 16;
    static constexpr int SIZE_NORMAL = 24;
    static constexpr int SIZE_LARGE = 32;
    static constexpr int SIZE_TOOLBAR = 24;
    static constexpr int SIZE_STATUS = 16;
}

// Confirmations
static constexpr int RECOMMENDED_CONFIRMATIONS = 6;
static constexpr int MIN_CONFIRMATIONS_SECURE = 3;

// Monetary constants
static constexpr int64_t COIN = 10000;                    // 4 decimal places
static constexpr int64_t MAX_MONEY = 2210000000000000000LL; // 221 trillion INT in base units

// Fee constants
static constexpr int FEE_SLIDER_STEPS = 10;
static constexpr int DEFAULT_FEE_LEVEL = 5;
static constexpr int64_t DEFAULT_FEE_PER_KB = 10000;      // 0.0001 INT/KB minimum relay fee
static constexpr int64_t MIN_RELAY_FEE_PER_KB = 10000;    // 0.0001 INT/KB
static constexpr int64_t MAX_FEE = 10000000;              // 1000 INT max fee (protection against fee bombs)
static constexpr int64_t DUST_THRESHOLD = 546;            // Minimum economically spendable output

// Confirmation targets for fee estimation
static constexpr int FEE_TARGET_FAST = 2;                 // 2 blocks (~60 min)
static constexpr int FEE_TARGET_NORMAL = 6;               // 6 blocks (~3 hours)
static constexpr int FEE_TARGET_SLOW = 25;                // 25 blocks (~12 hours)

} // namespace gui

// Message box style flags (compatible with QMessageBox)
static constexpr unsigned int GUI_MBMASK = 0xFFFF;  // Message type mask

#endif // INTCOIN_QT_GUICONSTANTS_H
