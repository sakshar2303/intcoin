// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <util/config.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace util {

// Sensitive keys that should not be logged
const std::set<std::string> Config::SENSITIVE_KEYS = {
    "rpcpassword",
    "rpcauth",
    "wallet_passphrase",
    "passphrase",
};

// Global configuration instance
static Config g_config;

Config& GetConfig() {
    return g_config;
}

Config::Config() {
    // Register multi-value keys
    m_multiValueKeys = {
        "addnode",
        "connect",
        "seednode",
        "whitelist",
        "ban",
        "rpcallowip",
        "rpcbind",
        "bind",
        "externalip",
        "onlynet",
        "includeconf",
        "wallet",
        "loadblock",
        "uacomment",
    };
}

bool Config::ParseFile(const std::filesystem::path& path,
                       const std::string& network,
                       std::vector<std::string>& errors) {
    return ParseFileInternal(path, network, errors, 0);
}

bool Config::ParseFileInternal(const std::filesystem::path& path,
                               const std::string& network,
                               std::vector<std::string>& errors,
                               int depth) {
    if (depth > MAX_INCLUDE_DEPTH) {
        errors.push_back("Maximum include depth exceeded at: " + path.string());
        return false;
    }

    // CodeQL cpp/PT: path validated by caller
    // - Initial call from InitConfig() validates path is canonicalized and within datadir
    // - Recursive calls from includeconf handling validate path (lines 146-178 above)
    // codeql[cpp/path-injection]
    std::ifstream file(path);
    if (!file.is_open()) {
        if (depth == 0) {
            // Missing main config file is not an error (use defaults)
            return true;
        }
        errors.push_back("Cannot open config file: " + path.string());
        return false;
    }

    std::string line;
    int lineNum = 0;
    std::string currentSection;

    while (std::getline(file, line)) {
        lineNum++;

        // Trim whitespace
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        line = line.substr(start, end - start + 1);

        // Skip empty lines and comments
        if (line.empty() || line[0] == '#') continue;

        // Check for section header
        if (line[0] == '[' && line.back() == ']') {
            currentSection = line.substr(1, line.size() - 2);
            // Convert to lowercase for comparison
            std::transform(currentSection.begin(), currentSection.end(),
                           currentSection.begin(), ::tolower);
            continue;
        }

        // Skip lines in wrong network section
        // Global settings (before any section) are always read
        // Network-specific settings are only read if section matches
        if (!currentSection.empty() && !network.empty() && currentSection != network) {
            continue;
        }

        // Parse key=value
        size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            errors.push_back(path.string() + ":" + std::to_string(lineNum) +
                             ": Missing '=' in line: " + line);
            continue;
        }

        std::string key = line.substr(0, eqPos);
        std::string value = line.substr(eqPos + 1);

        // Trim key and value
        start = key.find_first_not_of(" \t");
        end = key.find_last_not_of(" \t");
        if (start != std::string::npos) {
            key = key.substr(start, end - start + 1);
        }

        start = value.find_first_not_of(" \t");
        end = value.find_last_not_of(" \t");
        if (start != std::string::npos) {
            value = value.substr(start, end - start + 1);
        }

        // Remove quotes from value
        if (value.size() >= 2 &&
            ((value.front() == '"' && value.back() == '"') ||
             (value.front() == '\'' && value.back() == '\''))) {
            value = value.substr(1, value.size() - 2);
        }

        // Convert key to lowercase
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);

        // Handle includeconf specially
        if (key == "includeconf") {
            std::filesystem::path includePath = value;

            // Security: prevent path traversal - check raw value and normalized path
            if (value.find("..") != std::string::npos) {
                errors.push_back(path.string() + ":" + std::to_string(lineNum) +
                                 ": Path traversal not allowed in includeconf");
                continue;
            }

            // Resolve relative paths from config file directory
            if (includePath.is_relative()) {
                includePath = path.parent_path() / includePath;
            }

            // Security: canonicalize and verify path stays within allowed directory
            std::error_code ec;
            auto canonicalPath = std::filesystem::weakly_canonical(includePath, ec);
            if (ec) {
                errors.push_back(path.string() + ":" + std::to_string(lineNum) +
                                 ": Invalid include path: " + value);
                continue;
            }

            // Verify canonical path doesn't escape config directory via symlinks
            auto configDir = std::filesystem::weakly_canonical(path.parent_path(), ec);
            if (ec) {
                errors.push_back(path.string() + ":" + std::to_string(lineNum) +
                                 ": Cannot verify include path safety");
                continue;
            }
            std::string canonicalStr = canonicalPath.string();
            std::string configDirStr = configDir.string();
            if (canonicalStr.find(configDirStr) != 0) {
                errors.push_back(path.string() + ":" + std::to_string(lineNum) +
                                 ": Include path escapes config directory");
                continue;
            }

            // Recursively parse included file
            // Security: Path is validated above - checked for ".." traversal (line 146),
            // canonicalized (line 159), and verified to be within config directory (line 175)
            if (!ParseFileInternal(canonicalPath, network, errors, depth + 1)) {
                errors.push_back(path.string() + ":" + std::to_string(lineNum) +
                                 ": Failed to include: " + value);
            }
            continue;
        }

        // Validate key if enabled
        if (m_warnUnknownKeys) {
            std::string warning;
            if (!ValidateKey(key, warning)) {
                errors.push_back(path.string() + ":" + std::to_string(lineNum) +
                                 ": " + warning);
            }
        }

        // Create config value
        ConfigValue cv;
        cv.value = value;
        cv.source = ConfigSource::CONFIG_FILE;
        cv.sourceFile = path.string();
        cv.sourceLine = lineNum;

        // Add to values (multi-value or single)
        if (m_multiValueKeys.count(key)) {
            m_values[key].push_back(cv);
        } else {
            // Single-value: replace if from same or lower priority source
            auto& vals = m_values[key];
            if (vals.empty() || vals[0].source <= ConfigSource::CONFIG_FILE) {
                vals.clear();
                vals.push_back(cv);
            }
        }

        // Configuration loaded (logging deferred - may not be initialized yet)
    }

    return errors.empty() || depth > 0;  // Allow warnings in main file
}

bool Config::ParseCommandLine(int argc, char** argv,
                              std::vector<std::string>& errors) {
    // Intentional: i is advanced inside loop body to consume the next argument as a value
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];

        // Must start with -
        if (arg.empty() || arg[0] != '-') {
            // Positional argument (e.g., command for CLI)
            continue;
        }

        // Remove leading dashes
        size_t dashCount = 0;
        while (dashCount < arg.size() && arg[dashCount] == '-') {
            dashCount++;
        }
        if (dashCount > 2) {
            errors.push_back("Invalid argument: " + arg);
            continue;
        }
        arg = arg.substr(dashCount);

        // Check for negation (nokey)
        bool negated = false;
        if (arg.size() > 2 && arg.substr(0, 2) == "no") {
            // Check if rest is a known boolean key
            std::string maybeKey = arg.substr(2);
            std::transform(maybeKey.begin(), maybeKey.end(),
                           maybeKey.begin(), ::tolower);
            // Assume negation for now
            negated = true;
            arg = maybeKey;
        }

        // Split on =
        std::string key, value;
        size_t eqPos = arg.find('=');
        if (eqPos != std::string::npos) {
            key = arg.substr(0, eqPos);
            value = arg.substr(eqPos + 1);
        } else {
            key = arg;
            // Check if next arg is value (not starting with -)
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                value = argv[++i];
            } else {
                // Boolean flag
                value = negated ? "0" : "1";
            }
        }

        // Convert key to lowercase
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);

        if (negated && value != "0") {
            // Negated flag should be false
            value = "0";
        }

        // Validate key if enabled
        if (m_warnUnknownKeys) {
            std::string warning;
            if (!ValidateKey(key, warning)) {
                errors.push_back(warning);
            }
        }

        // Create config value
        ConfigValue cv;
        cv.value = value;
        cv.source = ConfigSource::COMMAND_LINE;

        // Add to values (command line has highest priority)
        if (m_multiValueKeys.count(key)) {
            m_values[key].push_back(cv);
        } else {
            m_values[key].clear();
            m_values[key].push_back(cv);
        }

        // Configuration loaded from command line (logging deferred)
    }

    return true;
}

void Config::Set(const std::string& key, const std::string& value,
                 ConfigSource source) {
    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);

    ConfigValue cv;
    cv.value = value;
    cv.source = source;

    if (m_multiValueKeys.count(lowerKey)) {
        m_values[lowerKey].push_back(cv);
    } else {
        m_values[lowerKey].clear();
        m_values[lowerKey].push_back(cv);
    }
}

std::optional<std::string> Config::Get(const std::string& key) const {
    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);

    auto it = m_values.find(lowerKey);
    if (it == m_values.end() || it->second.empty()) {
        return std::nullopt;
    }

    // Return highest priority value (last one for multi-value, first for single)
    if (m_multiValueKeys.count(lowerKey)) {
        return it->second.back().value;
    }
    return it->second[0].value;
}

std::string Config::GetOr(const std::string& key, const std::string& defaultValue) const {
    auto value = Get(key);
    return value.value_or(defaultValue);
}

bool Config::GetBool(const std::string& key, bool defaultValue) const {
    auto value = Get(key);
    if (!value) return defaultValue;

    std::string v = *value;
    std::transform(v.begin(), v.end(), v.begin(), ::tolower);

    if (v == "1" || v == "true" || v == "yes" || v == "on") {
        return true;
    }
    if (v == "0" || v == "false" || v == "no" || v == "off") {
        return false;
    }

    return defaultValue;
}

int64_t Config::GetInt(const std::string& key, int64_t defaultValue) const {
    auto value = Get(key);
    if (!value) return defaultValue;

    try {
        return std::stoll(*value);
    } catch (...) {
        return defaultValue;
    }
}

std::vector<std::string> Config::GetMulti(const std::string& key) const {
    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);

    std::vector<std::string> result;
    auto it = m_values.find(lowerKey);
    if (it != m_values.end()) {
        for (const auto& cv : it->second) {
            result.push_back(cv.value);
        }
    }
    return result;
}

bool Config::HasKey(const std::string& key) const {
    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);
    return m_values.count(lowerKey) > 0 && !m_values.at(lowerKey).empty();
}

std::vector<std::string> Config::GetKeys() const {
    std::vector<std::string> keys;
    for (const auto& [key, _] : m_values) {
        if (!m_values.at(key).empty()) {
            keys.push_back(key);
        }
    }
    return keys;
}

std::optional<ConfigValue> Config::GetWithSource(const std::string& key) const {
    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);

    auto it = m_values.find(lowerKey);
    if (it == m_values.end() || it->second.empty()) {
        return std::nullopt;
    }
    return it->second[0];
}

void Config::Clear() {
    m_values.clear();
}

void Config::ClearSource(ConfigSource source) {
    for (auto& [key, values] : m_values) {
        values.erase(
            std::remove_if(values.begin(), values.end(),
                           [source](const ConfigValue& cv) {
                               return cv.source == source;
                           }),
            values.end());
    }
}

void Config::RegisterKey(const std::string& key, bool multiValue) {
    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);
    m_knownKeys.insert(lowerKey);
    if (multiValue) {
        m_multiValueKeys.insert(lowerKey);
    }
}

bool Config::ValidateKey(const std::string& key, std::string& warning) const {
    if (m_knownKeys.empty()) {
        return true;  // No validation if no keys registered
    }

    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);

    if (m_knownKeys.count(lowerKey) == 0) {
        warning = "Unknown configuration option: " + key;
        return false;
    }
    return true;
}

bool Config::IsSensitive(const std::string& key) const {
    std::string lowerKey = key;
    std::transform(lowerKey.begin(), lowerKey.end(), lowerKey.begin(), ::tolower);
    return SENSITIVE_KEYS.count(lowerKey) > 0;
}

std::filesystem::path Config::GetDefaultConfigPath(
    const std::filesystem::path& datadir) {
    return datadir / "intcoin.conf";
}

bool Config::WriteSampleConfig(const std::filesystem::path& path,
                               const std::string& network) {
    std::ofstream file(path);
    if (!file) return false;

    file << "# INTcoin Configuration File\n";
    file << "# Generated sample configuration\n";
    file << "#\n";
    file << "# Lines starting with # are comments.\n";
    file << "# Network sections: [main], [test], [signet], [regtest]\n";
    file << "\n";

    file << "# Network\n";
    file << "#port=2210\n";
    file << "#maxconnections=125\n";
    file << "#addnode=<ip:port>\n";
    file << "#connect=<ip:port>\n";
    file << "\n";

    file << "# RPC Server\n";
    file << "#server=1\n";
    file << "#rpcbind=127.0.0.1\n";
    file << "#rpcport=2211\n";
    file << "#rpcuser=<username>\n";
    file << "#rpcpassword=<password>\n";
    file << "#rpcallowip=127.0.0.1\n";
    file << "\n";

    file << "# Mempool\n";
    file << "#maxmempool=300\n";
    file << "#mempoolexpiry=336\n";
    file << "#minrelaytxfee=0.00001000\n";
    file << "\n";

    file << "# Mining\n";
    file << "#gen=0\n";
    file << "#genproclimit=1\n";
    file << "\n";

    file << "# Debug\n";
    file << "#debug=0\n";
    file << "#debuglogfile=debug.log\n";
    file << "\n";

    if (!network.empty() && network != "main") {
        file << "# Network-specific settings\n";
        file << "[" << network << "]\n";
        if (network == "test") {
            file << "#port=12210\n";
            file << "#rpcport=12211\n";
        } else if (network == "regtest") {
            file << "#port=22210\n";
            file << "#rpcport=22211\n";
        }
        file << "\n";
    }

    return file.good();
}

std::filesystem::path Config::GetDataDir() const {
    if (!m_dataDir.empty()) {
        return m_dataDir;
    }

    auto value = Get("datadir");
    if (value) {
        return std::filesystem::path(*value);
    }

    return {};
}

void Config::SetDataDir(const std::filesystem::path& path) {
    m_dataDir = path;
}

bool InitConfig(int argc, char* argv[],
                const std::filesystem::path& defaultDataDir,
                std::vector<std::string>& errors) {
    Config& config = GetConfig();
    config.Clear();

    // First pass: get datadir from command line
    config.ParseCommandLine(argc, argv, errors);

    // Determine data directory
    std::filesystem::path dataDir = config.GetDataDir();
    if (dataDir.empty()) {
        dataDir = defaultDataDir;
    }
    config.SetDataDir(dataDir);

    // Determine network
    std::string network = "main";
    if (config.GetBool("testnet")) {
        network = "test";
    } else if (config.GetBool("regtest")) {
        network = "regtest";
    } else if (config.GetBool("signet")) {
        network = "signet";
    }

    // Parse config file
    std::filesystem::path configPath = Config::GetDefaultConfigPath(dataDir);
    if (auto customPath = config.Get("conf")) {
        std::filesystem::path customConfigPath = *customPath;

        // Security: Validate custom config path to prevent path injection
        // Reject paths with traversal sequences
        if (customPath->find("..") != std::string::npos) {
            errors.push_back("Path traversal not allowed in -conf path");
            return false;
        }

        // Resolve relative paths from data directory
        if (customConfigPath.is_relative()) {
            customConfigPath = dataDir / customConfigPath;
        }

        // Canonicalize and verify the path is accessible
        std::error_code ec;
        if (std::filesystem::exists(customConfigPath)) {
            customConfigPath = std::filesystem::canonical(customConfigPath, ec);
        } else {
            customConfigPath = std::filesystem::weakly_canonical(customConfigPath, ec);
        }
        if (ec) {
            errors.push_back("Invalid config file path: " + *customPath);
            return false;
        }

        // Security: Verify canonicalized path is under data directory
        // This prevents symlink attacks and path traversal after canonicalization
        std::filesystem::path canonicalDataDir;
        if (std::filesystem::exists(dataDir)) {
            canonicalDataDir = std::filesystem::canonical(dataDir, ec);
        } else {
            canonicalDataDir = std::filesystem::weakly_canonical(dataDir, ec);
        }
        if (ec) {
            errors.push_back("Invalid data directory path");
            return false;
        }

        std::string configPathStr = customConfigPath.string();
        std::string dataDirStr = canonicalDataDir.string();
        if (configPathStr.find(dataDirStr) != 0) {
            errors.push_back("Config file must be within data directory: " + *customPath);
            return false;
        }

        configPath = customConfigPath;
    }

    // Path has been validated above (canonicalized, verified under datadir)
    // codeql[cpp/path-injection] - False positive: path is canonicalized and verified above
    config.ParseFile(configPath, network, errors);

    // Re-parse command line (to override config file)
    config.ParseCommandLine(argc, argv, errors);

    return true;
}

void RegisterAllConfigKeys(Config& config) {
    // Network
    config.RegisterKey("port");
    config.RegisterKey("bind");
    config.RegisterKey("maxconnections");
    config.RegisterKey("maxoutbound");
    config.RegisterKey("addnode", true);
    config.RegisterKey("connect", true);
    config.RegisterKey("seednode", true);
    config.RegisterKey("dnsseed");
    config.RegisterKey("listen");
    config.RegisterKey("discover");
    config.RegisterKey("upnp");
    config.RegisterKey("natpmp");
    config.RegisterKey("externalip", true);
    config.RegisterKey("onlynet", true);
    config.RegisterKey("proxy");
    config.RegisterKey("onion");
    config.RegisterKey("i2psam");
    config.RegisterKey("torcontrol");
    config.RegisterKey("torpassword");
    config.RegisterKey("whitelist", true);
    config.RegisterKey("whitebind", true);
    config.RegisterKey("ban", true);
    config.RegisterKey("bantime");
    config.RegisterKey("timeout");
    config.RegisterKey("peerbloomfilters");
    config.RegisterKey("asmap");  // ASMAP file for AS-aware peer selection

    // RPC
    config.RegisterKey("server");
    config.RegisterKey("rpcbind", true);
    config.RegisterKey("rpcport");
    config.RegisterKey("rpcuser");
    config.RegisterKey("rpcpassword");
    config.RegisterKey("rpcauth", true);
    config.RegisterKey("rpcallowip", true);
    config.RegisterKey("rpcthreads");
    config.RegisterKey("rpcworkqueue");
    config.RegisterKey("rpccookiefile");

    // Mempool
    config.RegisterKey("maxmempool");
    config.RegisterKey("mempoolexpiry");
    config.RegisterKey("minrelaytxfee");
    config.RegisterKey("limitfreerelay");
    config.RegisterKey("relaypriority");
    config.RegisterKey("permitbaremultisig");
    config.RegisterKey("datacarrier");
    config.RegisterKey("datacarriersize");
    config.RegisterKey("mempoolreplacement");
    config.RegisterKey("persistmempool");

    // Mining
    config.RegisterKey("gen");
    config.RegisterKey("genproclimit");
    config.RegisterKey("blockmaxsize");
    config.RegisterKey("blockmintxfee");
    config.RegisterKey("blockprioritysize");

    // Wallet
    config.RegisterKey("wallet", true);
    config.RegisterKey("disablewallet");
    config.RegisterKey("walletdir");
    config.RegisterKey("walletbroadcast");
    config.RegisterKey("keypool");
    config.RegisterKey("paytxfee");
    config.RegisterKey("mintxfee");
    config.RegisterKey("maxtxfee");
    config.RegisterKey("spendzeroconfchange");
    config.RegisterKey("walletnotify");
    config.RegisterKey("zapwallettxes");
    config.RegisterKey("salvagewallet");

    // Chain selection
    config.RegisterKey("testnet");
    config.RegisterKey("regtest");
    config.RegisterKey("signet");
    config.RegisterKey("chain");

    // Paths
    config.RegisterKey("datadir");
    config.RegisterKey("conf");
    config.RegisterKey("pid");
    config.RegisterKey("loadblock", true);
    config.RegisterKey("reindex");
    config.RegisterKey("reindex-chainstate");
    config.RegisterKey("txindex");
    config.RegisterKey("prune");

    // Debug
    config.RegisterKey("debug");
    config.RegisterKey("debuglogfile");
    config.RegisterKey("shrinkdebugfile");
    config.RegisterKey("printtoconsole");
    config.RegisterKey("logtimestamps");
    config.RegisterKey("logips");
    config.RegisterKey("logtimemicros");

    // Misc
    config.RegisterKey("daemon");
    config.RegisterKey("version");
    config.RegisterKey("help");
    config.RegisterKey("alertnotify");
    config.RegisterKey("blocknotify");
    config.RegisterKey("checkblocks");
    config.RegisterKey("checklevel");
    config.RegisterKey("par");
    config.RegisterKey("dbcache");
    config.RegisterKey("maxorphantx");
    config.RegisterKey("assumevalid");
    config.RegisterKey("minimumchainwork");

    config.SetWarnUnknownKeys(true);
}

} // namespace util
