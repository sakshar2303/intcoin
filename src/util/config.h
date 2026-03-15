// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_CONFIG_H
#define INTCOIN_UTIL_CONFIG_H

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace util {

/**
 * Configuration source type.
 */
enum class ConfigSource {
    DEFAULT,        // Built-in default value
    CONFIG_FILE,    // From configuration file
    COMMAND_LINE,   // From command line argument
    RPC,            // Set via RPC at runtime
};

/**
 * Configuration value with source tracking.
 */
struct ConfigValue {
    std::string value;
    ConfigSource source{ConfigSource::DEFAULT};
    std::string sourceFile;  // File path if CONFIG_FILE
    int sourceLine{0};       // Line number if CONFIG_FILE
};

/**
 * Configuration file parser and manager.
 *
 * Parses INTcoin configuration files (intcoin.conf) and manages
 * configuration values from multiple sources with proper precedence:
 * 1. Command line (highest priority)
 * 2. Configuration file
 * 3. Default values (lowest priority)
 *
 * File format:
 * - Lines starting with # are comments
 * - Empty lines are ignored
 * - key=value pairs (whitespace around = is trimmed)
 * - Network sections: [main], [test], [signet], [regtest]
 * - Include directive: includeconf=<path>
 *
 * Security:
 * - Path traversal protection for includeconf
 * - Maximum include depth to prevent infinite loops
 * - Sensitive values (rpcpassword) are not logged
 */
class Config {
public:
    Config();
    ~Config() = default;

    // Non-copyable
    Config(const Config&) = delete;
    Config& operator=(const Config&) = delete;

    /**
     * Parse a configuration file.
     *
     * @param path Path to configuration file
     * @param network Network section to apply (empty for all)
     * @param errors Vector to collect error messages
     * @return true if parsing succeeded (may have warnings in errors)
     */
    bool ParseFile(const std::filesystem::path& path,
                   const std::string& network,
                   std::vector<std::string>& errors);

    /**
     * Parse command line arguments.
     *
     * Supports both -key=value and -key value formats.
     * Boolean flags can be -key (true) or -nokey (false).
     *
     * @param argc Argument count
     * @param argv Argument values
     * @param errors Vector to collect error messages
     * @return true if parsing succeeded
     */
    bool ParseCommandLine(int argc, char* argv[],
                          std::vector<std::string>& errors);

    /**
     * Set a configuration value.
     *
     * @param key Configuration key
     * @param value Configuration value
     * @param source Value source
     */
    void Set(const std::string& key, const std::string& value,
             ConfigSource source = ConfigSource::DEFAULT);

    /**
     * Get a configuration value.
     *
     * @param key Configuration key
     * @return Value if set, nullopt otherwise
     */
    std::optional<std::string> Get(const std::string& key) const;

    /**
     * Get a configuration value with default.
     *
     * @param key Configuration key
     * @param defaultValue Default if not set
     * @return Value or default
     */
    std::string GetOr(const std::string& key, const std::string& defaultValue) const;

    /**
     * Get a boolean configuration value.
     */
    bool GetBool(const std::string& key, bool defaultValue = false) const;

    /**
     * Get an integer configuration value.
     */
    int64_t GetInt(const std::string& key, int64_t defaultValue = 0) const;

    /**
     * Get a list of values for a multi-value key.
     *
     * Some keys (like addnode, connect) can appear multiple times.
     */
    std::vector<std::string> GetMulti(const std::string& key) const;

    /**
     * Check if a key is set.
     */
    bool HasKey(const std::string& key) const;

    /**
     * Get all configuration keys.
     */
    std::vector<std::string> GetKeys() const;

    /**
     * Get the configuration value with source information.
     */
    std::optional<ConfigValue> GetWithSource(const std::string& key) const;

    /**
     * Clear all configuration values.
     */
    void Clear();

    /**
     * Clear values from a specific source.
     */
    void ClearSource(ConfigSource source);

    /**
     * Register a valid configuration key.
     *
     * If validation is enabled, unknown keys will produce warnings.
     */
    void RegisterKey(const std::string& key, bool multiValue = false);

    /**
     * Enable/disable unknown key warnings.
     */
    void SetWarnUnknownKeys(bool warn) { m_warnUnknownKeys = warn; }

    /**
     * Get default configuration file path.
     *
     * @param datadir Data directory
     * @return Path to intcoin.conf
     */
    static std::filesystem::path GetDefaultConfigPath(
        const std::filesystem::path& datadir);

    /**
     * Write a sample configuration file.
     *
     * @param path Output path
     * @param network Network type
     * @return true on success
     */
    static bool WriteSampleConfig(const std::filesystem::path& path,
                                  const std::string& network = "main");

    /**
     * Get the data directory from config/command line.
     *
     * Handles -datadir argument specially since it affects
     * where the config file is loaded from.
     */
    std::filesystem::path GetDataDir() const;

    /**
     * Set the data directory.
     */
    void SetDataDir(const std::filesystem::path& path);

private:
    /**
     * Parse a single configuration file (internal).
     */
    bool ParseFileInternal(const std::filesystem::path& path,
                           const std::string& network,
                           std::vector<std::string>& errors,
                           int depth);

    /**
     * Parse a single line.
     */
    bool ParseLine(const std::string& line, int lineNum,
                   const std::string& currentSection,
                   const std::filesystem::path& file,
                   std::vector<std::string>& errors);

    /**
     * Validate a configuration key.
     */
    bool ValidateKey(const std::string& key, std::string& warning) const;

    /**
     * Check if value should be redacted in logs.
     */
    bool IsSensitive(const std::string& key) const;

    // Configuration values (key -> list of values for multi-value support)
    std::map<std::string, std::vector<ConfigValue>> m_values;

    // Multi-value keys
    std::set<std::string> m_multiValueKeys;

    // Known keys for validation
    std::set<std::string> m_knownKeys;
    bool m_warnUnknownKeys{false};

    // Sensitive keys (values redacted in logs)
    static const std::set<std::string> SENSITIVE_KEYS;

    // Include depth limit
    static constexpr int MAX_INCLUDE_DEPTH = 10;

    // Data directory (special handling)
    std::filesystem::path m_dataDir;
};

/**
 * Global configuration instance.
 */
Config& GetConfig();

/**
 * Initialize configuration from command line and config file.
 *
 * @param argc Command line argument count
 * @param argv Command line argument values
 * @param defaultDataDir Default data directory
 * @param errors Vector to collect error messages
 * @return true if initialization succeeded
 */
bool InitConfig(int argc, char* argv[],
                const std::filesystem::path& defaultDataDir,
                std::vector<std::string>& errors);

/**
 * Register all known configuration keys.
 *
 * Called during initialization to enable unknown key warnings.
 */
void RegisterAllConfigKeys(Config& config);

} // namespace util

#endif // INTCOIN_UTIL_CONFIG_H
