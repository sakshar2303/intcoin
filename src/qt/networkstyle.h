// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NETWORKSTYLE_H
#define INTCOIN_QT_NETWORKSTYLE_H

#include <QIcon>
#include <QPixmap>
#include <QString>

#include <memory>

namespace net {
enum class ChainType;
}

namespace gui {

/**
 * Network-specific style information (icon, colors, title suffix).
 * Provides visual distinction between mainnet, testnet, and other networks.
 */
class NetworkStyle
{
public:
    /**
     * Create a network style for the given chain type.
     * @param chainType The network type (MAINNET, TESTNET, etc.)
     * @return Network style instance, or nullptr if invalid chain type.
     */
    static std::unique_ptr<NetworkStyle> Create(net::ChainType chainType);

    //! Get the app name (e.g., "INTcoin Core" or "INTcoin Core [testnet]")
    const QString& GetAppName() const { return m_appName; }

    //! Get the title suffix (e.g., "" or "[testnet]")
    const QString& GetTitleSuffix() const { return m_titleSuffix; }

    //! Get the tray/dock icon
    const QIcon& GetTrayIcon() const { return m_trayIcon; }

    //! Get the application icon
    const QIcon& GetAppIcon() const { return m_appIcon; }

    //! Check if this is a testnet-like network (requires visual warning)
    bool IsTestNet() const { return m_isTestNet; }

    //! Get the network name (e.g., "mainnet", "testnet")
    const QString& GetNetworkId() const { return m_networkId; }

private:
    NetworkStyle(const QString& appName, const QString& titleSuffix,
                 const QIcon& trayIcon, const QIcon& appIcon,
                 bool isTestNet, const QString& networkId);

    //! Transform an icon for testnet display (hue shift)
    static QIcon TransformIcon(const QIcon& icon, int hueShift, int saturationReduction);
    static QPixmap TransformPixmap(const QPixmap& pixmap, int hueShift, int saturationReduction);

    QString m_appName;
    QString m_titleSuffix;
    QIcon m_trayIcon;
    QIcon m_appIcon;
    bool m_isTestNet;
    QString m_networkId;
};

} // namespace gui

#endif // INTCOIN_QT_NETWORKSTYLE_H
