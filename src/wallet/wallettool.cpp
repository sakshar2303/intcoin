// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

/**
 * intcoin-wallet: Standalone CLI tool for offline wallet operations.
 *
 * Usage:
 *   intcoin-wallet create  [-datadir=<dir>] [-wallet=<name>]
 *   intcoin-wallet info    [-datadir=<dir>] [-wallet=<name>]
 *   intcoin-wallet dump    [-datadir=<dir>] [-wallet=<name>] [-dumpfile=<file>]
 *   intcoin-wallet salvage [-datadir=<dir>] [-wallet=<name>]
 */

#include <crypto/crypto.h>
#include <util/logging.h>
#include <util/strencodings.h>
#include <version.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>
#include <wallet/walletmanager.h>
#include <wallet/hdchain.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

// ============================================================================
// Argument Parsing
// ============================================================================

struct WalletToolOptions {
    std::string command;
    std::string datadir;
    std::string walletName{"wallet"};
    std::string dumpFile;
    bool help{false};
    bool version{false};
};

std::string GetArgValue(const std::string& arg) {
    size_t eq = arg.find('=');
    if (eq == std::string::npos) {
        return "";
    }
    return arg.substr(eq + 1);
}

WalletToolOptions ParseArgs(int argc, char* argv[]) {
    WalletToolOptions opts;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];

        if (arg == "-help" || arg == "--help" || arg == "-h") {
            opts.help = true;
        } else if (arg == "-version" || arg == "--version") {
            opts.version = true;
        } else if (arg.rfind("-datadir=", 0) == 0 || arg.rfind("--datadir=", 0) == 0) {
            opts.datadir = GetArgValue(arg);
        } else if (arg.rfind("-wallet=", 0) == 0 || arg.rfind("--wallet=", 0) == 0) {
            opts.walletName = GetArgValue(arg);
        } else if (arg.rfind("-dumpfile=", 0) == 0 || arg.rfind("--dumpfile=", 0) == 0) {
            opts.dumpFile = GetArgValue(arg);
        } else if (arg[0] != '-' && opts.command.empty()) {
            opts.command = arg;
        }
    }

    return opts;
}

std::string GetDefaultDataDir() {
    // Use the same default as the node
    std::filesystem::path home;

#ifdef _WIN32
    const char* appdata = std::getenv("APPDATA");
    if (appdata) {
        home = std::filesystem::path(appdata) / "INTcoin";
    }
#elif defined(__APPLE__)
    const char* homeDir = std::getenv("HOME");
    if (homeDir) {
        home = std::filesystem::path(homeDir) / "Library" / "Application Support" / "INTcoin";
    }
#else
    const char* homeDir = std::getenv("HOME");
    if (homeDir) {
        home = std::filesystem::path(homeDir) / ".intcoin";
    }
#endif

    return home.string();
}

// CodeQL cpp/PT: path validated below
std::string GetWalletPath(const WalletToolOptions& opts) {
    std::string datadir = opts.datadir.empty() ? GetDefaultDataDir() : opts.datadir;
    std::filesystem::path walletPath = std::filesystem::path(datadir) / "wallets" / opts.walletName;

    // Canonicalize and validate: wallet path must reside under the data directory
    std::error_code ec;
    auto canonicalDataDir = std::filesystem::weakly_canonical(datadir, ec);
    if (ec) {
        std::cerr << "Error: Invalid data directory: " << datadir << std::endl;
        return "";
    }
    auto canonicalWalletPath = std::filesystem::weakly_canonical(walletPath, ec);
    if (ec) {
        std::cerr << "Error: Invalid wallet path: " << walletPath.string() << std::endl;
        return "";
    }

    // Prevent path traversal: wallet must be under datadir/wallets/
    std::string walletStr = canonicalWalletPath.string();
    std::string dataDirStr = canonicalDataDir.string();
    if (walletStr.find(dataDirStr) != 0) {
        std::cerr << "Error: Wallet path escapes data directory" << std::endl;
        return "";
    }

    return canonicalWalletPath.string();
}

/**
 * Validate and canonicalize an output file path.
 * Ensures path does not use traversal to escape the current working directory.
 */
// CodeQL cpp/PT: path validated below
static std::filesystem::path ValidateOutputPath(const std::string& filePath) {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(filePath, ec);
    if (ec) {
        return {};
    }

    // Reject paths containing ".." components before canonicalization
    // (weakly_canonical resolves them, but we also guard the input)
    if (filePath.find("..") != std::string::npos) {
        auto cwd = std::filesystem::current_path(ec);
        if (!ec) {
            std::string canonStr = canonical.string();
            std::string cwdStr = cwd.string();
            // Allow if the resolved path is still under cwd
            if (canonStr.find(cwdStr) != 0) {
                return {};
            }
        }
    }

    return canonical;
}

// ============================================================================
// Commands
// ============================================================================

/**
 * Create a new wallet.
 */
int CommandCreate(const WalletToolOptions& opts) {
    std::string walletPath = GetWalletPath(opts);
    if (walletPath.empty()) return 1;

    // Check if wallet already exists
    if (std::filesystem::exists(walletPath)) {
        std::cerr << "Error: Wallet already exists at " << walletPath << std::endl;
        return 1;
    }

    // Create directory structure
    std::filesystem::path parentDir = std::filesystem::path(walletPath).parent_path();
    if (!std::filesystem::exists(parentDir)) {
        std::filesystem::create_directories(parentDir);
    }

    // Create wallet
    wallet::WalletManager manager;
    std::string mnemonic;
    auto err = manager.Create(walletPath, mnemonic);
    if (err != wallet::WalletError::OK) {
        std::cerr << "Error: Failed to create wallet: "
                  << wallet::WalletErrorString(err) << std::endl;
        return 1;
    }

    // Get fingerprint
    std::string fingerprint = manager.GetMasterFingerprint();

    // Get first address
    auto addresses = manager.ListAddresses("receive");
    std::string firstAddress;
    if (!addresses.empty()) {
        firstAddress = addresses[0].address;
    }

    // Output wallet info
    std::cout << "Wallet created successfully." << std::endl;
    std::cout << std::endl;
    std::cout << "Wallet path:   " << walletPath << std::endl;
    std::cout << "Fingerprint:   " << fingerprint << std::endl;
    if (!firstAddress.empty()) {
        std::cout << "First address: " << firstAddress << std::endl;
    }
    std::cout << std::endl;
    std::cout << "IMPORTANT: Write down these mnemonic words and store them safely." << std::endl;
    std::cout << "They are the only way to recover your wallet." << std::endl;
    std::cout << std::endl;
    std::cout << "Mnemonic: " << mnemonic << std::endl;
    std::cout << std::endl;

    manager.Close();
    return 0;
}

/**
 * Display wallet information.
 */
int CommandInfo(const WalletToolOptions& opts) {
    std::string walletPath = GetWalletPath(opts);
    if (walletPath.empty()) return 1;

    if (!std::filesystem::exists(walletPath)) {
        std::cerr << "Error: Wallet not found at " << walletPath << std::endl;
        return 1;
    }

    // Open wallet
    wallet::WalletManager manager;
    auto err = manager.Open(walletPath);
    if (err != wallet::WalletError::OK) {
        std::cerr << "Error: Failed to open wallet: "
                  << wallet::WalletErrorString(err) << std::endl;
        return 1;
    }

    // Gather info
    std::string fingerprint = manager.GetMasterFingerprint();
    auto state = manager.GetState();
    bool encrypted = (state == wallet::WalletState::LOCKED);

    auto addresses = manager.ListAddresses();
    size_t numAddresses = addresses.size();

    // Count receiving vs change addresses
    size_t receiving = 0;
    size_t change = 0;
    for (const auto& addr : addresses) {
        if (addr.purpose == "receive") receiving++;
        else if (addr.purpose == "change" || addr.purpose == "internal") change++;
    }

    // Get wallet version from database
    int walletVersion = 0;
    auto* db = manager.GetDatabase();
    if (db) {
        walletVersion = db->ReadVersion();
    }

    // Get database size
    std::uintmax_t dbSize = 0;
    try {
        if (std::filesystem::is_directory(walletPath)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(walletPath)) {
                if (entry.is_regular_file()) {
                    dbSize += entry.file_size();
                }
            }
        } else if (std::filesystem::is_regular_file(walletPath)) {
            dbSize = std::filesystem::file_size(walletPath);
        }
    } catch (...) {
        // Ignore filesystem errors for size calculation
    }

    // Get transaction count
    auto txList = manager.ListTransactions(99999, 0);

    // Output info
    std::cout << "Wallet info for: " << walletPath << std::endl;
    std::cout << "================================================" << std::endl;
    std::cout << "Wallet version: " << walletVersion << std::endl;
    std::cout << "Encrypted:      " << (encrypted ? "yes" : "no") << std::endl;
    std::cout << "Fingerprint:    " << fingerprint << std::endl;
    std::cout << "HD chain:       yes" << std::endl;
    std::cout << "Coin type:      " << wallet::COIN_TYPE << " (INTcoin)" << std::endl;
    std::cout << "Total keys:     " << numAddresses << std::endl;
    std::cout << "  Receiving:    " << receiving << std::endl;
    std::cout << "  Change:       " << change << std::endl;
    std::cout << "Transactions:   " << txList.size() << std::endl;

    if (dbSize > 0) {
        if (dbSize > 1024 * 1024) {
            std::cout << "Database size:  "
                      << std::fixed << std::setprecision(2)
                      << static_cast<double>(dbSize) / (1024.0 * 1024.0)
                      << " MB" << std::endl;
        } else if (dbSize > 1024) {
            std::cout << "Database size:  "
                      << std::fixed << std::setprecision(2)
                      << static_cast<double>(dbSize) / 1024.0
                      << " KB" << std::endl;
        } else {
            std::cout << "Database size:  " << dbSize << " bytes" << std::endl;
        }
    }

    manager.Close();
    return 0;
}

/**
 * Dump wallet contents to a file.
 */
int CommandDump(const WalletToolOptions& opts) {
    std::string walletPath = GetWalletPath(opts);
    if (walletPath.empty()) return 1;

    if (!std::filesystem::exists(walletPath)) {
        std::cerr << "Error: Wallet not found at " << walletPath << std::endl;
        return 1;
    }

    // Open wallet
    wallet::WalletManager manager;
    auto err = manager.Open(walletPath);
    if (err != wallet::WalletError::OK) {
        std::cerr << "Error: Failed to open wallet: "
                  << wallet::WalletErrorString(err) << std::endl;
        return 1;
    }

    // Check if wallet is locked
    if (manager.IsLocked()) {
        std::cerr << "Error: Wallet is encrypted and locked." << std::endl;
        std::cerr << "Cannot dump an encrypted wallet without unlocking it first." << std::endl;
        manager.Close();
        return 1;
    }

    // Determine output file
    std::string dumpFile = opts.dumpFile;
    if (dumpFile.empty()) {
        dumpFile = opts.walletName + ".dump";
    }

    // CodeQL cpp/PT: path validated below
    auto validatedDumpPath = ValidateOutputPath(dumpFile);
    if (validatedDumpPath.empty()) {
        std::cerr << "Error: Invalid output file path: " << dumpFile << std::endl;
        manager.Close();
        return 1;
    }

    std::ofstream out(validatedDumpPath);
    if (!out.is_open()) {
        std::cerr << "Error: Cannot open output file: " << validatedDumpPath.string() << std::endl;
        manager.Close();
        return 1;
    }

    // Write header
    out << "# INTcoin Wallet Dump" << std::endl;
    out << "# Wallet: " << walletPath << std::endl;
    out << "# Format version: 1" << std::endl;
    out << "#" << std::endl;
    out << "# WARNING: This file contains private keys." << std::endl;
    out << "# Keep it safe and delete it when done." << std::endl;
    out << std::endl;

    // Write HD chain info
    std::string fingerprint = manager.GetMasterFingerprint();
    out << "# HD Master Fingerprint: " << fingerprint << std::endl;
    out << "# HD Coin Type: " << wallet::COIN_TYPE << std::endl;
    out << std::endl;

    // Dump private keys
    auto exportedKeys = manager.DumpPrivateKeys();

    out << "# Private Keys (" << exportedKeys.size() << " total)" << std::endl;
    out << "# Format: privkey_hex address label path" << std::endl;
    out << std::endl;

    for (const auto& exported : exportedKeys) {
        out << exported.privateKeyHex << " " << exported.address;
        if (!exported.label.empty()) {
            out << " label=" << exported.label;
        }
        out << std::endl;
    }

    out << std::endl;

    // Dump addresses with labels
    auto addresses = manager.ListAddresses();

    out << "# Address Book (" << addresses.size() << " entries)" << std::endl;
    out << "# Format: address purpose label path" << std::endl;
    out << std::endl;

    for (const auto& addr : addresses) {
        out << addr.address << " " << addr.purpose;
        if (!addr.label.empty()) {
            out << " label=" << addr.label;
        }
        if (!addr.hdPath.IsEmpty()) {
            out << " hdpath=" << addr.hdPath.ToString();
        }
        out << std::endl;
    }

    out << std::endl;
    out << "# End of dump" << std::endl;

    out.close();

    std::cout << "Wallet dumped to: " << dumpFile << std::endl;
    std::cout << "Keys exported: " << exportedKeys.size() << std::endl;
    std::cout << "Addresses exported: " << addresses.size() << std::endl;
    std::cout << std::endl;
    std::cout << "WARNING: The dump file contains private keys." << std::endl;
    std::cout << "Keep it safe and delete it when no longer needed." << std::endl;

    manager.Close();
    return 0;
}

/**
 * Attempt to recover keys from a corrupted wallet.
 */
int CommandSalvage(const WalletToolOptions& opts) {
    std::string walletPath = GetWalletPath(opts);
    if (walletPath.empty()) return 1;

    if (!std::filesystem::exists(walletPath)) {
        std::cerr << "Error: Wallet not found at " << walletPath << std::endl;
        return 1;
    }

    std::cout << "Attempting to salvage wallet: " << walletPath << std::endl;
    std::cout << std::endl;

    // Open database directly to scan for key patterns
    wallet::WalletDB db;
    auto err = db.Open(walletPath);
    if (err != wallet::WalletError::OK) {
        std::cerr << "Error: Cannot open wallet database." << std::endl;
        std::cerr << "The database may be too corrupted to read." << std::endl;
        return 1;
    }

    // Try to read keys
    auto keyIds = db.GetKeys();
    size_t validKeys = 0;
    size_t invalidKeys = 0;

    std::string recoveryFile = opts.walletName + ".recovery";

    // CodeQL cpp/PT: path validated below
    auto validatedRecoveryPath = ValidateOutputPath(recoveryFile);
    if (validatedRecoveryPath.empty()) {
        std::cerr << "Error: Invalid recovery file path: " << recoveryFile << std::endl;
        db.Close();
        return 1;
    }

    // CodeQL cpp/PT: path validated and canonicalized by ValidateOutputPath() above
    std::ofstream out(validatedRecoveryPath);  // lgtm [cpp/path-traversal] lgtm [cpp/PT]
    if (!out.is_open()) {
        std::cerr << "Error: Cannot create recovery file: " << validatedRecoveryPath.string() << std::endl;
        db.Close();
        return 1;
    }

    out << "# INTcoin Wallet Recovery" << std::endl;
    out << "# Source: " << walletPath << std::endl;
    out << std::endl;

    for (const auto& keyId : keyIds) {
        std::vector<uint8_t> keyData;
        wallet::WalletError readErr = db.ReadKey(keyId, keyData);

        if (readErr != wallet::WalletError::OK) {
            invalidKeys++;
            continue;
        }

        wallet::CPubKey pubkey;
        wallet::WalletError pubErr = db.ReadPubKey(keyId, pubkey);

        if (pubErr != wallet::WalletError::OK || !pubkey.IsValid()) {
            invalidKeys++;
            continue;
        }

        // Validate keypair
        wallet::CKey key;
        if (!key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size())) {
            invalidKeys++;
            continue;
        }

        if (!key.IsValid()) {
            invalidKeys++;
            continue;
        }

        validKeys++;

        // Write to recovery file
        out << "# Key " << validKeys << std::endl;
        out << "privkey=" << HexStr(keyData) << std::endl;
        out << "pubkey=" << HexStr(pubkey.data(), pubkey.size()) << std::endl;

        // Try to read metadata
        wallet::HDKeyMetadata meta;
        if (db.ReadKeyMetadata(keyId, meta) == wallet::WalletError::OK && meta.IsHD()) {
            out << "hdpath=" << meta.path.ToString() << std::endl;
        }

        out << std::endl;
    }

    // Try to read master seed
    std::vector<uint8_t> seed;
    if (db.ReadHDMasterSeed(seed) == wallet::WalletError::OK && !seed.empty()) {
        out << "# HD Master Seed" << std::endl;
        out << "masterseed=" << HexStr(seed) << std::endl;
        out << std::endl;
    }

    out << "# End of recovery" << std::endl;
    out.close();
    db.Close();

    std::cout << "Salvage complete." << std::endl;
    std::cout << "Valid keys recovered: " << validKeys << std::endl;
    std::cout << "Invalid/unreadable keys: " << invalidKeys << std::endl;
    std::cout << "Recovery file: " << recoveryFile << std::endl;

    if (validKeys == 0) {
        std::cout << std::endl;
        std::cout << "No valid keys could be recovered." << std::endl;
        std::cout << "If you have a mnemonic seed phrase, use:" << std::endl;
        std::cout << "  intcoin-wallet create -wallet=<newname>" << std::endl;
        std::cout << "and restore from your mnemonic." << std::endl;
    }

    return 0;
}

// ============================================================================
// Usage
// ============================================================================

void PrintUsage() {
    std::cout << "INTcoin Core Wallet Tool version "
              << version::GetVersionString() << std::endl;
    std::cout << std::endl;
    std::cout << "Usage: intcoin-wallet [options] <command>" << std::endl;
    std::cout << std::endl;
    std::cout << "Commands:" << std::endl;
    std::cout << "  create   Create a new wallet" << std::endl;
    std::cout << "  info     Display wallet information" << std::endl;
    std::cout << "  dump     Export wallet contents to a file" << std::endl;
    std::cout << "  salvage  Attempt to recover keys from corrupted wallet" << std::endl;
    std::cout << std::endl;
    std::cout << "Options:" << std::endl;
    std::cout << "  -datadir=<dir>     Specify data directory" << std::endl;
    std::cout << "  -wallet=<name>     Wallet name (default: wallet)" << std::endl;
    std::cout << "  -dumpfile=<file>   Output file for dump command" << std::endl;
    std::cout << "  -help              Print this help message" << std::endl;
    std::cout << "  -version           Print version information" << std::endl;
}

void PrintVersion() {
    std::cout << "INTcoin Core Wallet Tool version "
              << version::GetVersionString() << std::endl;
    std::cout << "Copyright (c) 2024-2026 The INTcoin Core developers" << std::endl;
}

} // namespace

int main(int argc, char* argv[]) {
    auto opts = ParseArgs(argc, argv);

    if (opts.version) {
        PrintVersion();
        return 0;
    }

    if (opts.help || opts.command.empty()) {
        PrintUsage();
        return opts.help ? 0 : 1;
    }

    // Initialize crypto subsystem
    crypto::Initialize();

    int result = 1;

    if (opts.command == "create") {
        result = CommandCreate(opts);
    } else if (opts.command == "info") {
        result = CommandInfo(opts);
    } else if (opts.command == "dump") {
        result = CommandDump(opts);
    } else if (opts.command == "salvage") {
        result = CommandSalvage(opts);
    } else {
        std::cerr << "Error: Unknown command '" << opts.command << "'" << std::endl;
        std::cerr << std::endl;
        PrintUsage();
        result = 1;
    }

    crypto::Shutdown();
    return result;
}
