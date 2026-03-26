// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_CREDENTIALSTORE_H
#define INTCOIN_QT_CREDENTIALSTORE_H

#include <QString>

namespace gui {

/**
 * Secure credential storage for RPC connection details.
 *
 * On macOS: Uses Keychain
 * On other platforms: Uses encrypted QSettings (AES-256)
 *
 * Connection settings (host, port, user) are stored in QSettings.
 * Password is stored securely in the platform's credential store.
 */
class CredentialStore {
public:
    /**
     * RPC connection settings.
     */
    struct ConnectionSettings {
        QString host;
        uint16_t port{2211};
        QString user;
        QString password;
        bool isValid() const { return !host.isEmpty(); }
    };

    /**
     * Save connection settings.
     * Password is stored in secure storage, other fields in QSettings.
     */
    static bool SaveConnection(const ConnectionSettings& settings);

    /**
     * Load saved connection settings.
     * Returns invalid settings if none saved.
     */
    static ConnectionSettings LoadConnection();

    /**
     * Clear saved connection settings.
     */
    static void ClearConnection();

    /**
     * Check if saved connection exists.
     */
    static bool HasSavedConnection();

private:
    // Platform-specific password storage
    static bool SavePassword(const QString& service, const QString& account, const QString& password);
    static QString LoadPassword(const QString& service, const QString& account);
    static bool DeletePassword(const QString& service, const QString& account);

    static constexpr const char* SERVICE_NAME = "INTcoin-Qt";
    static constexpr const char* SETTINGS_GROUP = "RPC";
};

} // namespace gui

#endif // INTCOIN_QT_CREDENTIALSTORE_H
