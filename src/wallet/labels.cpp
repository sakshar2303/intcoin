// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/labels.h>
#include <wallet/walletmanager.h>
#include <wallet/walletdb.h>
#include <util/logging.h>

#include <fstream>
#include <sstream>

namespace wallet {
namespace labels {

std::string LabelTypeToString(LabelType type) {
    switch (type) {
        case LabelType::TX: return "tx";
        case LabelType::ADDR: return "addr";
        case LabelType::PUBKEY: return "pubkey";
        case LabelType::INPUT: return "input";
        case LabelType::OUTPUT: return "output";
        case LabelType::XPUB: return "xpub";
        default: return "unknown";
    }
}

std::optional<LabelType> ParseLabelType(const std::string& str) {
    if (str == "tx") return LabelType::TX;
    if (str == "addr") return LabelType::ADDR;
    if (str == "pubkey") return LabelType::PUBKEY;
    if (str == "input") return LabelType::INPUT;
    if (str == "output") return LabelType::OUTPUT;
    if (str == "xpub") return LabelType::XPUB;
    return std::nullopt;
}

// Simple JSON string escaping
static std::string EscapeJSON(const std::string& str) {
    std::string result;
    result.reserve(str.size() + 10);
    for (char c : str) {
        switch (c) {
            case '"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\b': result += "\\b"; break;
            case '\f': result += "\\f"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                    result += buf;
                } else {
                    result += c;
                }
        }
    }
    return result;
}

// Simple JSON string unescaping
static std::string UnescapeJSON(const std::string& str) {
    std::string result;
    result.reserve(str.size());
    size_t i = 0;
    while (i < str.size()) {
        if (str[i] == '\\' && i + 1 < str.size()) {
            char next = str[i + 1];
            if (next == '"') { result += '"'; i += 2; }
            else if (next == '\\') { result += '\\'; i += 2; }
            else if (next == 'b') { result += '\b'; i += 2; }
            else if (next == 'f') { result += '\f'; i += 2; }
            else if (next == 'n') { result += '\n'; i += 2; }
            else if (next == 'r') { result += '\r'; i += 2; }
            else if (next == 't') { result += '\t'; i += 2; }
            else if (next == 'u' && i + 5 < str.size()) {
                // Parse \uXXXX
                std::string hex = str.substr(i + 2, 4);
                try {
                    int codepoint = std::stoi(hex, nullptr, 16);
                    if (codepoint < 128) {
                        result += static_cast<char>(codepoint);
                    }
                    i += 6;
                } catch (...) {
                    result += str[i];
                    ++i;
                }
            } else {
                result += str[i];
                ++i;
            }
        } else {
            result += str[i];
            ++i;
        }
    }
    return result;
}

// Extract JSON string value for a key
static std::optional<std::string> ExtractJSONString(const std::string& json, const std::string& key) {
    std::string searchKey = "\"" + key + "\"";
    size_t keyPos = json.find(searchKey);
    if (keyPos == std::string::npos) return std::nullopt;

    // Find colon after key
    size_t colonPos = json.find(':', keyPos + searchKey.size());
    if (colonPos == std::string::npos) return std::nullopt;

    // Find opening quote
    size_t startQuote = json.find('"', colonPos + 1);
    if (startQuote == std::string::npos) return std::nullopt;

    // Find closing quote (handle escapes)
    size_t endQuote = startQuote + 1;
    while (endQuote < json.size()) {
        if (json[endQuote] == '"' && json[endQuote - 1] != '\\') {
            break;
        }
        ++endQuote;
    }
    if (endQuote >= json.size()) return std::nullopt;

    // Bounds check to prevent integer underflow (endQuote initialized to startQuote+1, only increases)
    // Need endQuote > startQuote + 1 to have at least 0 characters between quotes
    if (endQuote <= startQuote + 1) {
        // Empty string case: quotes are adjacent
        if (endQuote == startQuote + 1) {
            return UnescapeJSON("");
        }
        return std::nullopt;
    }

    // Safe: endQuote > startQuote + 1 guaranteed, so (endQuote - 1) > startQuote
    // and endQuote - startQuote - 1 >= 1
    size_t contentStart = startQuote + 1;
    // lgtm[cpp/integer-overflow]: endQuote > startQuote + 1 = contentStart verified above
    size_t contentLen = endQuote - contentStart;
    return UnescapeJSON(json.substr(contentStart, contentLen));
}

// Extract JSON boolean value for a key
static std::optional<bool> ExtractJSONBool(const std::string& json, const std::string& key) {
    std::string searchKey = "\"" + key + "\"";
    size_t keyPos = json.find(searchKey);
    if (keyPos == std::string::npos) return std::nullopt;

    size_t colonPos = json.find(':', keyPos + searchKey.size());
    if (colonPos == std::string::npos) return std::nullopt;

    // Skip whitespace
    size_t valueStart = colonPos + 1;
    while (valueStart < json.size() && std::isspace(json[valueStart])) ++valueStart;

    if (json.substr(valueStart, 4) == "true") return true;
    if (json.substr(valueStart, 5) == "false") return false;
    return std::nullopt;
}

std::string LabelRecord::ToJSON() const {
    std::ostringstream ss;
    ss << "{\"type\":\"" << LabelTypeToString(type) << "\","
       << "\"ref\":\"" << EscapeJSON(ref) << "\","
       << "\"label\":\"" << EscapeJSON(label) << "\"";

    if (origin) {
        ss << ",\"origin\":\"" << EscapeJSON(*origin) << "\"";
    }
    if (spendable) {
        ss << ",\"spendable\":" << (*spendable ? "true" : "false");
    }

    ss << "}";
    return ss.str();
}

std::optional<LabelRecord> LabelRecord::FromJSON(const std::string& json) {
    // Extract required fields
    auto typeStr = ExtractJSONString(json, "type");
    auto ref = ExtractJSONString(json, "ref");
    auto label = ExtractJSONString(json, "label");

    if (!typeStr || !ref || !label) {
        return std::nullopt;
    }

    auto type = ParseLabelType(*typeStr);
    if (!type) {
        return std::nullopt;
    }

    LabelRecord record;
    record.type = *type;
    record.ref = *ref;
    record.label = *label;

    // Extract optional fields
    record.origin = ExtractJSONString(json, "origin");
    record.spendable = ExtractJSONBool(json, "spendable");

    return record;
}

bool LabelRecord::IsValid() const {
    if (ref.empty()) return false;
    // Label can be empty (used to clear labels)

    switch (type) {
        case LabelType::TX:
            // Should be 64 hex chars (txid)
            return ref.size() == 64;
        case LabelType::ADDR:
            // Non-empty address
            return !ref.empty();
        case LabelType::PUBKEY:
            // Hex encoded pubkey (Dilithium5 is 2592 bytes = 5184 hex chars)
            return ref.size() > 0 && ref.size() <= 5200;
        case LabelType::INPUT:
        case LabelType::OUTPUT:
            // txid:vout format
            return ref.find(':') != std::string::npos;
        case LabelType::XPUB:
            // ixpub encoded extended key
            return ref.substr(0, 4) == "ixpu" || ref.substr(0, 4) == "xpub";
        default:
            return false;
    }
}

bool ExportLabels(WalletManager& wallet, std::vector<LabelRecord>& records, ExportStats& stats) {
    records.clear();
    stats = ExportStats{};

    // Export address labels from address book
    auto addresses = wallet.ListAddresses();
    for (const auto& addrInfo : addresses) {
        if (!addrInfo.label.empty()) {
            LabelRecord record;
            record.type = LabelType::ADDR;
            record.ref = addrInfo.address;
            record.label = addrInfo.label;
            records.push_back(record);
            ++stats.addr_count;
        }
    }

    // Export transaction labels
    auto txs = wallet.ListTransactions(10000, 0);  // Get all transactions
    for (const auto& tx : txs) {
        if (!tx.label.empty()) {
            LabelRecord record;
            record.type = LabelType::TX;
            record.ref = tx.txid.ToString();
            record.label = tx.label;
            records.push_back(record);
            ++stats.tx_count;
        }
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "labels.cpp:ExportLabels",
        "BIP329: Exported " + std::to_string(stats.Total()) + " labels (" +
        std::to_string(stats.addr_count) + " addr, " + std::to_string(stats.tx_count) + " tx)");

    return true;
}

std::string ExportToJSONLines(const std::vector<LabelRecord>& records) {
    std::ostringstream ss;
    for (const auto& record : records) {
        ss << record.ToJSON() << "\n";
    }
    return ss.str();
}

bool ExportLabelsToFile(WalletManager& wallet, const std::string& filepath, ExportStats& stats) {
    std::vector<LabelRecord> records;
    if (!ExportLabels(wallet, records, stats)) {
        return false;
    }

    std::ofstream file(filepath);
    if (!file.is_open()) {
        logging::GetLogger().Warning(logging::Category::WALLET, "labels.cpp:ExportLabelsToFile",
            "BIP329: Failed to open file for writing: " + filepath);
        return false;
    }

    file << ExportToJSONLines(records);
    file.close();

    logging::GetLogger().Debug(logging::Category::WALLET, "labels.cpp:ExportLabelsToFile",
        "BIP329: Exported " + std::to_string(stats.Total()) + " labels to " + filepath);
    return true;
}

bool ParseJSONLines(const std::string& jsonlines, std::vector<LabelRecord>& records, std::vector<std::string>& errors) {
    records.clear();
    errors.clear();

    std::istringstream ss(jsonlines);
    std::string line;
    int lineNum = 0;

    while (std::getline(ss, line)) {
        ++lineNum;

        // Skip empty lines
        if (line.empty() || line.find_first_not_of(" \t\r\n") == std::string::npos) {
            continue;
        }

        auto record = LabelRecord::FromJSON(line);
        if (!record) {
            errors.push_back("Line " + std::to_string(lineNum) + ": Failed to parse JSON");
            continue;
        }

        if (!record->IsValid()) {
            errors.push_back("Line " + std::to_string(lineNum) + ": Invalid record");
            continue;
        }

        records.push_back(*record);
    }

    return !records.empty();
}

bool ImportLabels(WalletManager& wallet, const std::vector<LabelRecord>& records, ImportStats& stats) {
    stats = ImportStats{};

    for (const auto& record : records) {
        bool success = false;

        switch (record.type) {
            case LabelType::ADDR:
                // Import address label
                success = (wallet.SetAddressLabel(record.ref, record.label) == WalletError::OK);
                break;

            case LabelType::TX:
                // Import transaction label
                // Note: This requires the transaction to exist in the wallet
                {
                    uint256 txid;
                    txid.SetHex(record.ref);
                    success = wallet.SetTransactionLabel(txid, record.label);
                }
                break;

            case LabelType::PUBKEY:
            case LabelType::INPUT:
            case LabelType::OUTPUT:
            case LabelType::XPUB:
                // These types are not directly supported yet
                // Skip with a note
                stats.error_messages.push_back(
                    "Skipping unsupported type: " + LabelTypeToString(record.type));
                ++stats.skipped;
                continue;
        }

        if (success) {
            ++stats.imported;
        } else {
            ++stats.errors;
            stats.error_messages.push_back(
                "Failed to import " + LabelTypeToString(record.type) + ": " + record.ref);
        }
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "labels.cpp:ImportLabels",
        "BIP329: Imported " + std::to_string(stats.imported) + " labels, skipped " +
        std::to_string(stats.skipped) + ", errors " + std::to_string(stats.errors));

    return stats.imported > 0;
}

bool ImportLabelsFromFile(WalletManager& wallet, const std::string& filepath, ImportStats& stats) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        stats.error_messages.push_back("Failed to open file: " + filepath);
        return false;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    file.close();

    std::vector<LabelRecord> records;
    std::vector<std::string> parseErrors;

    if (!ParseJSONLines(buffer.str(), records, parseErrors)) {
        stats.error_messages = parseErrors;
        return false;
    }

    // Add parse errors to stats
    for (const auto& err : parseErrors) {
        stats.error_messages.push_back(err);
        ++stats.errors;
    }

    return ImportLabels(wallet, records, stats);
}

} // namespace labels
} // namespace wallet
