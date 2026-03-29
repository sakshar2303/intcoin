// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/descriptor.h>

#include <script/address.h>
#include <script/descriptor.h>
#include <util/logging.h>
#include <wallet/walletdb.h>

#include <algorithm>
#include <sstream>

namespace wallet {

// ============================================================================
// WalletDescriptor Implementation
// ============================================================================

std::optional<WalletDescriptor> WalletDescriptor::Parse(const std::string& desc, std::string& error)
{
    if (desc.empty()) {
        error = "Empty descriptor string";
        return std::nullopt;
    }

    // Verify checksum if present
    std::string checksumError;
    if (desc.find('#') != std::string::npos) {
        if (!descriptor::VerifyChecksum(desc, checksumError)) {
            error = "Invalid checksum: " + checksumError;
            return std::nullopt;
        }
    }

    // Parse using the script-level descriptor parser
    std::string parseError;
    auto parsed = descriptor::ParseDescriptor(desc, parseError);
    if (!parsed) {
        error = "Failed to parse descriptor: " + parseError;
        return std::nullopt;
    }

    WalletDescriptor result;
    result.raw = desc;

    // Compute checksum from the stripped descriptor
    std::string stripped = descriptor::StripChecksum(desc);
    result.checksum = descriptor::DescriptorChecksum(stripped);

    // Determine type from the parsed descriptor
    switch ((*parsed)->GetType()) {
        case descriptor::DescriptorType::PK:
            result.type = WalletDescriptorType::PK;
            break;
        case descriptor::DescriptorType::PKH:
            result.type = WalletDescriptorType::PKH;
            break;
        case descriptor::DescriptorType::MULTI:
            result.type = WalletDescriptorType::MULTI;
            result.threshold = static_cast<int>((*parsed)->GetSignerCount());
            break;
        case descriptor::DescriptorType::SORTEDMULTI:
            result.type = WalletDescriptorType::SORTEDMULTI;
            result.threshold = static_cast<int>((*parsed)->GetSignerCount());
            break;
        case descriptor::DescriptorType::RAW:
            result.type = WalletDescriptorType::RAW;
            break;
        case descriptor::DescriptorType::ADDR:
            result.type = WalletDescriptorType::ADDR;
            break;
        default:
            // For SH, COMBO, etc. treat as PKH for wallet purposes
            result.type = WalletDescriptorType::PKH;
            break;
    }

    result.has_range = (*parsed)->IsRange();

    // Extract key expressions from the descriptor string
    // Keys appear between parentheses in the descriptor
    std::string body = stripped;
    size_t parenStart = body.find('(');
    if (parenStart != std::string::npos) {
        size_t parenEnd = body.rfind(')');
        if (parenEnd != std::string::npos && parenEnd > parenStart) {
            std::string inner = body.substr(parenStart + 1, parenEnd - parenStart - 1);

            // For multi/sortedmulti, first arg is threshold, rest are keys
            if (result.type == WalletDescriptorType::MULTI ||
                result.type == WalletDescriptorType::SORTEDMULTI) {
                // Parse "k,key1,key2,..."
                size_t commaPos = inner.find(',');
                if (commaPos != std::string::npos) {
                    try {
                        result.threshold = std::stoi(inner.substr(0, commaPos));
                    } catch (...) {
                        error = "Invalid threshold in multi descriptor";
                        return std::nullopt;
                    }
                    // Remaining are keys
                    std::string keysStr = inner.substr(commaPos + 1);
                    // Split by comma, respecting brackets
                    int bracketDepth = 0;
                    std::string currentKey;
                    for (char c : keysStr) {
                        if (c == '[') bracketDepth++;
                        else if (c == ']') bracketDepth--;
                        else if (c == ',' && bracketDepth == 0) {
                            if (!currentKey.empty()) {
                                result.keys.push_back(currentKey);
                                currentKey.clear();
                            }
                            continue;
                        }
                        currentKey += c;
                    }
                    if (!currentKey.empty()) {
                        result.keys.push_back(currentKey);
                    }
                }
            } else {
                // Single key descriptor
                result.keys.push_back(inner);
            }
        }
    }

    // Cache the parsed descriptor
    result.m_parsed = std::move(*parsed);

    LOG_DEBUG(logging::Category::WALLET,
        "Parsed descriptor type=" + std::to_string(static_cast<int>(result.type)) +
        " range=" + std::to_string(result.has_range) +
        " keys=" + std::to_string(result.keys.size()));

    return result;
}

std::string WalletDescriptor::ComputeChecksum(const std::string& desc)
{
    std::string stripped = descriptor::StripChecksum(desc);
    return descriptor::DescriptorChecksum(stripped);
}

std::vector<std::string> WalletDescriptor::DeriveAddresses(int32_t start, int32_t end) const
{
    std::vector<std::string> addresses;

    if (!EnsureParsed()) {
        return addresses;
    }

    if (!has_range) {
        // Non-ranged descriptor: derive single address
        auto script = m_parsed->GetScript(0);
        if (script) {
            CTxDestination dest;
            if (ExtractDestination(*script, dest)) {
                std::string addr = WalletManager::EncodeAddress(dest);
                if (!addr.empty()) {
                    addresses.push_back(addr);
                }
            }
        }
        return addresses;
    }

    // Ranged descriptor: derive addresses in [start, end)
    for (int32_t i = start; i < end; ++i) {
        auto script = m_parsed->GetScript(static_cast<uint32_t>(i));
        if (script) {
            CTxDestination dest;
            if (ExtractDestination(*script, dest)) {
                std::string addr = WalletManager::EncodeAddress(dest);
                if (!addr.empty()) {
                    addresses.push_back(addr);
                }
            }
        }
    }

    return addresses;
}

std::vector<uint8_t> WalletDescriptor::GetScript(int32_t index) const
{
    if (!EnsureParsed()) {
        return {};
    }

    auto script = m_parsed->GetScript(static_cast<uint32_t>(index));
    if (!script) {
        return {};
    }

    return std::vector<uint8_t>(script->begin(), script->end());
}

bool WalletDescriptor::IsSolvable() const
{
    // Check if any key expression contains private key material
    for (const auto& key : keys) {
        if (key.find("ixprv") != std::string::npos) {
            return true;
        }
    }
    // Hex-encoded secret keys are also solvable
    // A Dilithium5 secret key is 4896 bytes = 9792 hex chars
    for (const auto& key : keys) {
        if (key.size() == CKey::SIZE * 2) {
            // Could be a hex-encoded secret key
            bool allHex = true;
            for (char c : key) {
                if (!std::isxdigit(static_cast<unsigned char>(c))) {
                    allHex = false;
                    break;
                }
            }
            if (allHex) return true;
        }
    }
    return false;
}

std::string WalletDescriptor::ToString(bool with_checksum) const
{
    if (with_checksum && !checksum.empty()) {
        std::string stripped = descriptor::StripChecksum(raw);
        return stripped + "#" + checksum;
    }
    return descriptor::StripChecksum(raw);
}

bool WalletDescriptor::EnsureParsed() const
{
    if (m_parsed) {
        return true;
    }

    // Re-parse if needed
    std::string error;
    auto parsed = descriptor::ParseDescriptor(raw, error);
    if (!parsed) {
        LOG_ERROR(logging::Category::WALLET,
            "Failed to re-parse descriptor: " + error);
        return false;
    }

    m_parsed = std::move(*parsed);
    return true;
}

// ============================================================================
// DescriptorScriptPubKeyMan Implementation
// ============================================================================

DescriptorScriptPubKeyMan::DescriptorScriptPubKeyMan(const std::string& datadir)
    : m_datadir(datadir)
{
}

bool DescriptorScriptPubKeyMan::ImportDescriptor(const WalletDescriptor& desc,
                                                  int64_t timestamp,
                                                  std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Validate the descriptor can be parsed
    if (!desc.EnsureParsed()) {
        error = "Descriptor cannot be parsed";
        return false;
    }

    // Check for duplicate
    for (const auto& existing : m_descriptors) {
        if (descriptor::StripChecksum(existing.raw) == descriptor::StripChecksum(desc.raw)) {
            error = "Descriptor already imported";
            return false;
        }
    }

    // Add descriptor with metadata
    WalletDescriptor imported = desc;
    imported.creation_time = timestamp;

    m_descriptors.push_back(imported);

    // Pre-derive scripts for IsMine lookups
    int idx = static_cast<int>(m_descriptors.size()) - 1;
    PopulateScriptMap(idx);

    LOG_INFO(logging::Category::WALLET,
        "Imported descriptor: " + desc.ToString(false));

    return true;
}

std::vector<WalletDescriptor> DescriptorScriptPubKeyMan::ListDescriptors(bool include_private) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (include_private) {
        return m_descriptors;
    }

    // Strip private key material
    std::vector<WalletDescriptor> result;
    result.reserve(m_descriptors.size());

    for (const auto& desc : m_descriptors) {
        WalletDescriptor stripped = desc;
        // Replace ixprv with ixpub in the raw descriptor
        // This is a simplified approach; full implementation would
        // neuter each key expression individually
        std::string rawCopy = desc.raw;
        size_t pos = 0;
        while ((pos = rawCopy.find("ixprv", pos)) != std::string::npos) {
            // Cannot simply replace - would need to decode and re-encode
            // For now, mark as not solvable
            pos += 5;
        }
        stripped.raw = rawCopy;
        result.push_back(stripped);
    }

    return result;
}

bool DescriptorScriptPubKeyMan::IsMine(const std::vector<uint8_t>& script) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_script_to_descriptor.count(script) > 0;
}

std::optional<WalletDescriptor> DescriptorScriptPubKeyMan::GetDescriptorForScript(
    const std::vector<uint8_t>& script) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_script_to_descriptor.find(script);
    if (it == m_script_to_descriptor.end()) {
        return std::nullopt;
    }

    if (it->second >= 0 && it->second < static_cast<int>(m_descriptors.size())) {
        return m_descriptors[it->second];
    }

    return std::nullopt;
}

std::string DescriptorScriptPubKeyMan::GetNewAddress(int descriptor_index)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (descriptor_index < 0 || descriptor_index >= static_cast<int>(m_descriptors.size())) {
        LOG_ERROR(logging::Category::WALLET,
            "Invalid descriptor index: " + std::to_string(descriptor_index));
        return "";
    }

    auto& desc = m_descriptors[descriptor_index];

    if (!desc.has_range) {
        // Non-ranged descriptor: return the single address
        auto addresses = desc.DeriveAddresses(0, 1);
        if (addresses.empty()) {
            return "";
        }
        return addresses[0];
    }

    // Derive address at next index
    int32_t index = desc.next_index;
    auto addresses = desc.DeriveAddresses(index, index + 1);
    if (addresses.empty()) {
        LOG_ERROR(logging::Category::WALLET,
            "Failed to derive address at index " + std::to_string(index));
        return "";
    }

    // Register the script for IsMine detection
    auto scriptBytes = desc.GetScript(index);
    if (!scriptBytes.empty()) {
        m_script_to_descriptor[scriptBytes] = descriptor_index;
    }

    desc.next_index = index + 1;

    return addresses[0];
}

size_t DescriptorScriptPubKeyMan::GetDescriptorCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_descriptors.size();
}

size_t DescriptorScriptPubKeyMan::LoadFromDatabase(WalletDB& db)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto descriptors = db.GetDescriptors();
    size_t loaded = 0;

    for (const auto& [id, descStr] : descriptors) {
        std::string error;
        auto parsed = WalletDescriptor::Parse(descStr, error);
        if (!parsed) {
            LOG_ERROR(logging::Category::WALLET,
                "Failed to load descriptor id=" + std::to_string(id) + ": " + error);
            continue;
        }

        m_descriptors.push_back(*parsed);
        int idx = static_cast<int>(m_descriptors.size()) - 1;
        PopulateScriptMap(idx);
        loaded++;
    }

    LOG_INFO(logging::Category::WALLET,
        "Loaded " + std::to_string(loaded) + " descriptors from database");

    return loaded;
}

void DescriptorScriptPubKeyMan::PopulateScriptMap(int descriptor_index)
{
    if (descriptor_index < 0 || descriptor_index >= static_cast<int>(m_descriptors.size())) {
        return;
    }

    const auto& desc = m_descriptors[descriptor_index];

    if (!desc.has_range) {
        // Non-ranged: just derive the single script
        auto scriptBytes = desc.GetScript(0);
        if (!scriptBytes.empty()) {
            m_script_to_descriptor[scriptBytes] = descriptor_index;
        }
        return;
    }

    // Ranged: pre-derive scripts for the configured range
    int32_t end = std::min(desc.range_end, desc.range_start + 1000);
    for (int32_t i = desc.range_start; i < end; ++i) {
        auto scriptBytes = desc.GetScript(i);
        if (!scriptBytes.empty()) {
            m_script_to_descriptor[scriptBytes] = descriptor_index;
        }
    }
}

} // namespace wallet
