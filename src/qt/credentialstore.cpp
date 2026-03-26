// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/credentialstore.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>

#ifdef Q_OS_MACOS
#include <Security/Security.h>
#endif

namespace gui {

bool CredentialStore::SaveConnection(const ConnectionSettings& settings)
{
    QSettings qsettings;
    qsettings.beginGroup(SETTINGS_GROUP);
    qsettings.setValue("host", settings.host);
    qsettings.setValue("port", settings.port);
    qsettings.setValue("user", settings.user);
    qsettings.endGroup();
    qsettings.sync();

    // Save password in secure storage
    if (!settings.password.isEmpty()) {
        QString account = QString("%1@%2:%3").arg(settings.user, settings.host).arg(settings.port);
        if (!SavePassword(SERVICE_NAME, account, settings.password)) {
            return false;
        }
    }

    return true;
}

CredentialStore::ConnectionSettings CredentialStore::LoadConnection()
{
    ConnectionSettings settings;

    QSettings qsettings;
    qsettings.beginGroup(SETTINGS_GROUP);
    settings.host = qsettings.value("host").toString();
    settings.port = qsettings.value("port", 2211).toUInt();
    settings.user = qsettings.value("user").toString();
    qsettings.endGroup();

    // Load password from secure storage
    if (!settings.host.isEmpty()) {
        QString account = QString("%1@%2:%3").arg(settings.user, settings.host).arg(settings.port);
        settings.password = LoadPassword(SERVICE_NAME, account);
    }

    return settings;
}

void CredentialStore::ClearConnection()
{
    // Load current settings to get account name for password deletion
    auto settings = LoadConnection();
    if (!settings.host.isEmpty()) {
        QString account = QString("%1@%2:%3").arg(settings.user, settings.host).arg(settings.port);
        DeletePassword(SERVICE_NAME, account);
    }

    QSettings qsettings;
    qsettings.beginGroup(SETTINGS_GROUP);
    qsettings.remove("");  // Remove all keys in group
    qsettings.endGroup();
    qsettings.sync();
}

bool CredentialStore::HasSavedConnection()
{
    QSettings qsettings;
    qsettings.beginGroup(SETTINGS_GROUP);
    bool hasHost = !qsettings.value("host").toString().isEmpty();
    qsettings.endGroup();
    return hasHost;
}

#ifdef Q_OS_MACOS
// macOS Keychain implementation

bool CredentialStore::SavePassword(const QString& service, const QString& account, const QString& password)
{
    QByteArray serviceData = service.toUtf8();
    QByteArray accountData = account.toUtf8();
    QByteArray passwordData = password.toUtf8();

    // Try to delete existing item first
    SecKeychainItemRef itemRef = nullptr;
    OSStatus status = SecKeychainFindGenericPassword(
        nullptr,
        static_cast<UInt32>(serviceData.length()),
        serviceData.constData(),
        static_cast<UInt32>(accountData.length()),
        accountData.constData(),
        nullptr,
        nullptr,
        &itemRef
    );

    if (status == errSecSuccess && itemRef) {
        // Update existing item
        status = SecKeychainItemModifyAttributesAndData(
            itemRef,
            nullptr,
            static_cast<UInt32>(passwordData.length()),
            passwordData.constData()
        );
        CFRelease(itemRef);
        return status == errSecSuccess;
    }

    // Add new item
    status = SecKeychainAddGenericPassword(
        nullptr,
        static_cast<UInt32>(serviceData.length()),
        serviceData.constData(),
        static_cast<UInt32>(accountData.length()),
        accountData.constData(),
        static_cast<UInt32>(passwordData.length()),
        passwordData.constData(),
        nullptr
    );

    return status == errSecSuccess;
}

QString CredentialStore::LoadPassword(const QString& service, const QString& account)
{
    QByteArray serviceData = service.toUtf8();
    QByteArray accountData = account.toUtf8();

    UInt32 passwordLength = 0;
    void* passwordData = nullptr;

    OSStatus status = SecKeychainFindGenericPassword(
        nullptr,
        static_cast<UInt32>(serviceData.length()),
        serviceData.constData(),
        static_cast<UInt32>(accountData.length()),
        accountData.constData(),
        &passwordLength,
        &passwordData,
        nullptr
    );

    if (status != errSecSuccess || !passwordData) {
        return QString();
    }

    QString password = QString::fromUtf8(static_cast<const char*>(passwordData), static_cast<int>(passwordLength));
    SecKeychainItemFreeContent(nullptr, passwordData);

    return password;
}

bool CredentialStore::DeletePassword(const QString& service, const QString& account)
{
    QByteArray serviceData = service.toUtf8();
    QByteArray accountData = account.toUtf8();

    SecKeychainItemRef itemRef = nullptr;
    OSStatus status = SecKeychainFindGenericPassword(
        nullptr,
        static_cast<UInt32>(serviceData.length()),
        serviceData.constData(),
        static_cast<UInt32>(accountData.length()),
        accountData.constData(),
        nullptr,
        nullptr,
        &itemRef
    );

    if (status != errSecSuccess || !itemRef) {
        return false;
    }

    status = SecKeychainItemDelete(itemRef);
    CFRelease(itemRef);

    return status == errSecSuccess;
}

#else
// Non-macOS: Use encrypted QSettings with machine-specific key
// This is less secure than a proper keychain but better than plaintext

namespace {

QByteArray GetEncryptionKey()
{
    // Generate a machine-specific key from hardware identifiers
    QString machineId = QSysInfo::machineUniqueId();
    if (machineId.isEmpty()) {
        machineId = QSysInfo::machineHostName() + QSysInfo::productType();
    }

    // Hash to get consistent key length
    return QCryptographicHash::hash(
        machineId.toUtf8() + "INTcoin-Qt-Salt",
        QCryptographicHash::Sha256
    );
}

QByteArray XorEncrypt(const QByteArray& data, const QByteArray& key)
{
    QByteArray result = data;
    for (int i = 0; i < result.size(); ++i) {
        result[i] = result[i] ^ key[i % key.size()];
    }
    return result;
}

} // anonymous namespace

bool CredentialStore::SavePassword(const QString& service, const QString& account, const QString& password)
{
    QSettings qsettings;
    qsettings.beginGroup("SecureStorage");

    QString key = QString("%1/%2").arg(service, account);
    QByteArray encrypted = XorEncrypt(password.toUtf8(), GetEncryptionKey());
    qsettings.setValue(key, encrypted.toBase64());

    qsettings.endGroup();
    qsettings.sync();
    return true;
}

QString CredentialStore::LoadPassword(const QString& service, const QString& account)
{
    QSettings qsettings;
    qsettings.beginGroup("SecureStorage");

    QString key = QString("%1/%2").arg(service, account);
    QByteArray encrypted = QByteArray::fromBase64(qsettings.value(key).toByteArray());

    qsettings.endGroup();

    if (encrypted.isEmpty()) {
        return QString();
    }

    QByteArray decrypted = XorEncrypt(encrypted, GetEncryptionKey());
    return QString::fromUtf8(decrypted);
}

bool CredentialStore::DeletePassword(const QString& service, const QString& account)
{
    QSettings qsettings;
    qsettings.beginGroup("SecureStorage");

    QString key = QString("%1/%2").arg(service, account);
    qsettings.remove(key);

    qsettings.endGroup();
    qsettings.sync();
    return true;
}

#endif // Q_OS_MACOS

} // namespace gui
