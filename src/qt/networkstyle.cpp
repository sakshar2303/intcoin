// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/networkstyle.h>
#include <qt/guiconstants.h>
#include <net/params.h>

#include <QApplication>
#include <QImage>
#include <QPainter>

namespace gui {

namespace {

// Network style configuration
struct NetworkStyleConfig {
    const char* networkId;
    const char* appNameSuffix;
    int hueShift;           // Hue rotation in degrees (0-360)
    int saturationReduction; // Percentage to reduce saturation (0-100)
    bool isTestNet;
};

// Style configurations per network type
const NetworkStyleConfig MAINNET_CONFIG = {"mainnet", "", 0, 0, false};
const NetworkStyleConfig TESTNET_CONFIG = {"testnet", " [testnet]", 70, 30, true};
const NetworkStyleConfig SIGNET_CONFIG = {"signet", " [signet]", 35, 15, true};
const NetworkStyleConfig REGTEST_CONFIG = {"regtest", " [regtest]", 160, 30, true};

} // anonymous namespace

NetworkStyle::NetworkStyle(const QString& appName, const QString& titleSuffix,
                           const QIcon& trayIcon, const QIcon& appIcon,
                           bool isTestNet, const QString& networkId)
    : m_appName(appName)
    , m_titleSuffix(titleSuffix)
    , m_trayIcon(trayIcon)
    , m_appIcon(appIcon)
    , m_isTestNet(isTestNet)
    , m_networkId(networkId)
{
}

std::unique_ptr<NetworkStyle> NetworkStyle::Create(net::ChainType chainType)
{
    const NetworkStyleConfig* config = nullptr;

    switch (chainType) {
        case net::ChainType::MAINNET:
            config = &MAINNET_CONFIG;
            break;
        case net::ChainType::TESTNET:
            config = &TESTNET_CONFIG;
            break;
        case net::ChainType::SIGNET:
            config = &SIGNET_CONFIG;
            break;
        case net::ChainType::REGTEST:
            config = &REGTEST_CONFIG;
            break;
        default:
            return nullptr;
    }

    // Load base icons from resources
    QIcon baseAppIcon(":/icons/icons/intcoin.png");
    QIcon baseTrayIcon(":/icons/icons/intcoin.png");

    // Transform icons for non-mainnet networks
    QIcon appIcon = baseAppIcon;
    QIcon trayIcon = baseTrayIcon;

    if (config->hueShift != 0 || config->saturationReduction != 0) {
        appIcon = TransformIcon(baseAppIcon, config->hueShift, config->saturationReduction);
        trayIcon = TransformIcon(baseTrayIcon, config->hueShift, config->saturationReduction);
    }

    QString appName = QString(APP_NAME) + QString::fromLatin1(config->appNameSuffix);
    QString titleSuffix = QString::fromLatin1(config->appNameSuffix);
    QString networkId = QString::fromLatin1(config->networkId);

    return std::unique_ptr<NetworkStyle>(new NetworkStyle(
        appName, titleSuffix, trayIcon, appIcon, config->isTestNet, networkId));
}

QIcon NetworkStyle::TransformIcon(const QIcon& icon, int hueShift, int saturationReduction)
{
    QIcon result;

    // Transform all available sizes
    for (const QSize& size : icon.availableSizes()) {
        QPixmap pixmap = icon.pixmap(size);
        result.addPixmap(TransformPixmap(pixmap, hueShift, saturationReduction));
    }

    // If no sizes available, transform default size
    if (result.availableSizes().isEmpty()) {
        QPixmap pixmap = icon.pixmap(256, 256);
        result.addPixmap(TransformPixmap(pixmap, hueShift, saturationReduction));
    }

    return result;
}

QPixmap NetworkStyle::TransformPixmap(const QPixmap& pixmap, int hueShift, int saturationReduction)
{
    if (pixmap.isNull()) {
        return pixmap;
    }

    QImage image = pixmap.toImage();
    if (image.isNull()) {
        return pixmap;
    }

    // Convert to ARGB32 for manipulation
    image = image.convertToFormat(QImage::Format_ARGB32);

    // Process each pixel
    for (int y = 0; y < image.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            QColor color = QColor::fromRgba(line[x]);

            // Skip fully transparent pixels
            if (color.alpha() == 0) {
                continue;
            }

            // Get HSL components
            int h, s, l, a;
            color.getHsl(&h, &s, &l);
            a = color.alpha();

            // Apply hue shift
            if (h >= 0) { // -1 means achromatic (gray)
                h = (h + hueShift) % 360;
                if (h < 0) h += 360;
            }

            // Apply saturation reduction
            s = s * (100 - saturationReduction) / 100;

            // Set modified color
            color.setHsl(h, s, l, a);
            line[x] = color.rgba();
        }
    }

    return QPixmap::fromImage(image);
}

} // namespace gui
