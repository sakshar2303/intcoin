// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/cookie.h>

#include <util/logging.h>

#include <openssl/rand.h>

#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace rpc {

// Track whether we generated the cookie (to know if we should delete it)
static bool g_cookie_generated = false;

/**
 * Generate cryptographically secure random bytes.
 */
static bool GetSecureRandomBytes(unsigned char* buf, size_t len)
{
    // Use OpenSSL's CSPRNG which seeds from /dev/urandom or equivalent
    return RAND_bytes(buf, static_cast<int>(len)) == 1;
}

/**
 * Convert bytes to hex string.
 */
static std::string BytesToHex(const unsigned char* data, size_t len)
{
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len; ++i) {
        ss << std::setw(2) << static_cast<unsigned int>(data[i]);
    }
    return ss.str();
}

/**
 * Set file permissions to 0600 (owner read/write only).
 * This prevents other users on the system from reading the cookie.
 */
static bool SetSecureFilePermissions(const std::filesystem::path& path)
{
#ifdef _WIN32
    // On Windows, restrict access to the current user
    HANDLE hFile = CreateFileW(
        path.wstring().c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    // Get current user SID
    HANDLE hToken;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        CloseHandle(hFile);
        return false;
    }

    DWORD dwSize = 0;
    GetTokenInformation(hToken, TokenUser, nullptr, 0, &dwSize);
    std::vector<BYTE> userInfo(dwSize);
    if (!GetTokenInformation(hToken, TokenUser, userInfo.data(), dwSize, &dwSize)) {
        CloseHandle(hToken);
        CloseHandle(hFile);
        return false;
    }
    CloseHandle(hToken);

    TOKEN_USER* pUser = reinterpret_cast<TOKEN_USER*>(userInfo.data());

    // Create DACL with only owner access
    EXPLICIT_ACCESS ea = {};
    ea.grfAccessPermissions = GENERIC_READ | GENERIC_WRITE;
    ea.grfAccessMode = SET_ACCESS;
    ea.grfInheritance = NO_INHERITANCE;
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_USER;
    ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(pUser->User.Sid);

    PACL pACL = nullptr;
    if (SetEntriesInAcl(1, &ea, nullptr, &pACL) != ERROR_SUCCESS) {
        CloseHandle(hFile);
        return false;
    }

    bool success = SetSecurityInfo(
        hFile,
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        pACL,
        nullptr) == ERROR_SUCCESS;

    LocalFree(pACL);
    CloseHandle(hFile);
    return success;
#else
    // On Unix-like systems, use chmod
    return chmod(path.c_str(), S_IRUSR | S_IWUSR) == 0;
#endif
}

std::filesystem::path GetCookieFilePath(
    const std::filesystem::path& datadir,
    const std::string& cookie_file)
{
    return datadir / cookie_file;
}

GenerateAuthCookieResult GenerateAuthCookie(
    const std::filesystem::path& datadir,
    const std::string& cookie_file,
    std::string& user_out,
    std::string& password_out)
{
    // Generate random bytes for the cookie
    unsigned char rand_bytes[COOKIE_SIZE];
    if (!GetSecureRandomBytes(rand_bytes, COOKIE_SIZE)) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "cookie.cpp:GenerateAuthCookie",
            "Failed to generate random bytes for auth cookie");
        return GenerateAuthCookieResult::ERR;
    }

    // Convert to hex string
    std::string password_hex = BytesToHex(rand_bytes, COOKIE_SIZE);

    // Ensure data directory exists
    std::error_code ec;
    std::filesystem::create_directories(datadir, ec);
    if (ec) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "cookie.cpp:GenerateAuthCookie",
            "Failed to create data directory: " + ec.message());
        return GenerateAuthCookieResult::ERR;
    }

    // Write to temporary file first, then rename (atomic operation)
    std::filesystem::path filepath = GetCookieFilePath(datadir, cookie_file);
    std::filesystem::path filepath_tmp = filepath;
    filepath_tmp += ".tmp";

    // Write cookie to temp file
    std::ofstream file(filepath_tmp, std::ios::out | std::ios::trunc);
    if (!file.is_open()) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "cookie.cpp:GenerateAuthCookie",
            "Unable to open cookie file for writing: " + filepath_tmp.string());
        return GenerateAuthCookieResult::ERR;
    }

    file << COOKIE_AUTH_USER << ":" << password_hex;
    file.close();

    if (file.fail()) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "cookie.cpp:GenerateAuthCookie",
            "Failed to write cookie file: " + filepath_tmp.string());
        std::filesystem::remove(filepath_tmp, ec);
        return GenerateAuthCookieResult::ERR;
    }

    // Set secure permissions on temp file before rename
    if (!SetSecureFilePermissions(filepath_tmp)) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "cookie.cpp:GenerateAuthCookie",
            "Unable to set secure permissions on cookie file: " + filepath_tmp.string());
        std::filesystem::remove(filepath_tmp, ec);
        return GenerateAuthCookieResult::ERR;
    }

    // Atomic rename
    std::filesystem::rename(filepath_tmp, filepath, ec);
    if (ec) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "cookie.cpp:GenerateAuthCookie",
            "Unable to rename cookie file: " + ec.message());
        std::filesystem::remove(filepath_tmp, ec);
        return GenerateAuthCookieResult::ERR;
    }

    g_cookie_generated = true;

    logging::GetLogger().Info(
        logging::Category::RPC,
        "cookie.cpp:GenerateAuthCookie",
        "Generated RPC authentication cookie: " + filepath.string());

    user_out = COOKIE_AUTH_USER;
    password_out = password_hex;

    // Clear sensitive data from stack
    std::memset(rand_bytes, 0, sizeof(rand_bytes));

    return GenerateAuthCookieResult::OK;
}

GenerateAuthCookieResult GenerateAuthCookie(
    const std::filesystem::path& datadir,
    std::string& user_out,
    std::string& password_out)
{
    return GenerateAuthCookie(datadir, COOKIE_FILE_NAME, user_out, password_out);
}

std::optional<std::string> GetAuthCookie(
    const std::filesystem::path& datadir,
    const std::string& cookie_file)
{
    std::filesystem::path filepath = GetCookieFilePath(datadir, cookie_file);

    std::ifstream file(filepath);
    if (!file.is_open()) {
        return std::nullopt;
    }

    std::string cookie;
    std::getline(file, cookie);
    file.close();

    if (cookie.empty()) {
        return std::nullopt;
    }

    return cookie;
}

void DeleteAuthCookie(
    const std::filesystem::path& datadir,
    const std::string& cookie_file)
{
    // Only delete if we generated it
    if (!g_cookie_generated) {
        return;
    }

    std::filesystem::path filepath = GetCookieFilePath(datadir, cookie_file);

    std::error_code ec;
    if (std::filesystem::remove(filepath, ec)) {
        logging::GetLogger().Info(
            logging::Category::RPC,
            "cookie.cpp:DeleteAuthCookie",
            "Deleted RPC authentication cookie: " + filepath.string());
    } else if (ec) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "cookie.cpp:DeleteAuthCookie",
            "Unable to delete cookie file: " + filepath.string() + ": " + ec.message());
    }

    g_cookie_generated = false;
}

bool CheckCookieAuth(
    const std::filesystem::path& datadir,
    const std::string& user,
    const std::string& password)
{
    // Cookie username must be __cookie__
    if (user != COOKIE_AUTH_USER) {
        return false;
    }

    auto cookie = GetAuthCookie(datadir);
    if (!cookie) {
        return false;
    }

    // Cookie format is __cookie__:password
    size_t colonPos = cookie->find(':');
    if (colonPos == std::string::npos) {
        return false;
    }

    std::string stored_user = cookie->substr(0, colonPos);
    std::string stored_password = cookie->substr(colonPos + 1);

    // Constant-time comparison to prevent timing attacks
    if (stored_user.size() != user.size() ||
        stored_password.size() != password.size()) {
        return false;
    }

    volatile uint8_t user_diff = 0;
    for (size_t i = 0; i < stored_user.size(); ++i) {
        user_diff |= static_cast<uint8_t>(user[i] ^ stored_user[i]);
    }

    volatile uint8_t pass_diff = 0;
    for (size_t i = 0; i < stored_password.size(); ++i) {
        pass_diff |= static_cast<uint8_t>(password[i] ^ stored_password[i]);
    }

    return (user_diff == 0) && (pass_diff == 0);
}

bool IsCookieAuthEnabled(const std::string& rpcuser, const std::string& rpcpassword)
{
    // Cookie auth is used when no explicit credentials are configured
    return rpcuser.empty() && rpcpassword.empty();
}

} // namespace rpc
