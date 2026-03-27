// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <script/descriptor.h>
#include <script/address.h>
#include <script/script.h>
#include <script/sign.h>
#include <crypto/crypto.h>
#include <wallet/wallet.h>
#include <wallet/hdchain.h>

#include <algorithm>
#include <cassert>
#include <cctype>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace descriptor {

// BIP-380 checksum character set
static const char* CHECKSUM_CHARSET = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

// Input character set for descriptor checksum (mapping chars to 5-bit values)
// Groups of 32 characters per line
static const char* INPUT_CHARSET =
    "0123456789()[],'/*abcdefgh@:$%{}"
    "IJKLMNOPQRSTUVWXYZ&+-.;<=>?!^_|~"
    "ijklmnopqrstuvwxyzABCDEFGH`#\"\\ ";

/**
 * BIP-380 polymod for checksum computation.
 *
 * This is a GF(2^5) polynomial checksum using the generator polynomial
 * defined in BIP-380.
 */
uint64_t PolyMod(const std::vector<uint8_t>& c) {
    uint64_t c0 = 1;
    for (uint8_t d : c) {
        uint8_t c1 = c0 >> 35;
        c0 = ((c0 & 0x7ffffffff) << 5) ^ d;
        // XOR with generator polynomial coefficients
        if (c1 & 1) c0 ^= 0xf5dee51989;
        if (c1 & 2) c0 ^= 0xa9fdca3312;
        if (c1 & 4) c0 ^= 0x1bab10e32d;
        if (c1 & 8) c0 ^= 0x3706b1677a;
        if (c1 & 16) c0 ^= 0x644d626ffd;
    }
    return c0 ^ 1;
}

std::string DescriptorChecksum(const std::string& descriptor) {
    std::vector<uint8_t> data;
    data.reserve(descriptor.size());
    uint8_t group = 0;
    uint8_t groupCount = 0;

    for (char c : descriptor) {
        // Find character in input charset
        const char* pos = std::strchr(INPUT_CHARSET, c);
        if (pos == nullptr) {
            // Invalid character
            return "";
        }

        size_t idx = pos - INPUT_CHARSET;
        // Map to 5-bit group value
        // Characters are grouped by their position in the charset
        uint8_t v = static_cast<uint8_t>(idx & 31);
        uint8_t cls = static_cast<uint8_t>(idx >> 5);

        if (groupCount == 0) {
            group = cls;
            groupCount = 1;
        } else if (cls == group) {
            groupCount++;
        } else {
            // Group change - emit accumulated group info
            data.push_back(group * 3 + groupCount - 1);
            group = cls;
            groupCount = 1;
        }
        data.push_back(v);
    }

    // Emit final group
    if (groupCount > 0) {
        data.push_back(group * 3 + groupCount - 1);
    }

    // Add 8 zeros for checksum computation
    for (int i = 0; i < 8; i++) {
        data.push_back(0);
    }

    uint64_t polymod = PolyMod(data);

    std::string checksum;
    checksum.reserve(8);
    for (int i = 0; i < 8; i++) {
        checksum += CHECKSUM_CHARSET[(polymod >> (5 * (7 - i))) & 31];
    }
    return checksum;
}

bool VerifyChecksum(const std::string& descriptor, std::string& error) {
    size_t hashPos = descriptor.rfind('#');
    if (hashPos == std::string::npos) {
        // No checksum present - that's allowed
        return true;
    }

    if (hashPos + 9 != descriptor.size()) {
        error = "Invalid checksum length";
        return false;
    }

    std::string body = descriptor.substr(0, hashPos);
    std::string providedChecksum = descriptor.substr(hashPos + 1);
    std::string expectedChecksum = DescriptorChecksum(body);

    if (expectedChecksum.empty()) {
        error = "Invalid characters in descriptor";
        return false;
    }

    if (providedChecksum != expectedChecksum) {
        error = "Checksum mismatch";
        return false;
    }

    return true;
}

std::string StripChecksum(const std::string& descriptor) {
    size_t hashPos = descriptor.rfind('#');
    if (hashPos != std::string::npos) {
        return descriptor.substr(0, hashPos);
    }
    return descriptor;
}

std::string AddChecksum(const std::string& descriptor) {
    std::string stripped = StripChecksum(descriptor);
    std::string checksum = DescriptorChecksum(stripped);
    if (checksum.empty()) {
        return "";
    }
    return stripped + "#" + checksum;
}

// ============================================================================
// Key Origin
// ============================================================================

std::optional<KeyOrigin> KeyOrigin::Parse(const std::string& str) {
    // Format: fingerprint/path
    // Example: "01234567/44'/2210'/0'/0/0"

    if (str.empty()) {
        return std::nullopt;
    }

    KeyOrigin origin;

    // First 8 hex chars are fingerprint
    if (str.size() < 8) {
        return std::nullopt;
    }

    // Parse fingerprint (8 hex chars = 4 bytes)
    for (size_t i = 0; i < 8; i += 2) {
        if (!std::isxdigit(str[i]) || !std::isxdigit(str[i + 1])) {
            return std::nullopt;
        }
        unsigned int byte;
        std::stringstream ss;
        ss << std::hex << str.substr(i, 2);
        ss >> byte;
        origin.fingerprint[i / 2] = static_cast<uint8_t>(byte);
    }

    // Rest is path (optional)
    if (str.size() > 8) {
        if (str[8] != '/') {
            return std::nullopt;
        }

        auto path = wallet::HDPath::Parse("m" + str.substr(8));
        if (!path) {
            return std::nullopt;
        }
        origin.path = *path;
    }

    return origin;
}

std::string KeyOrigin::ToString() const {
    std::stringstream ss;

    // Fingerprint as hex
    ss << std::hex << std::setfill('0');
    for (int i = 0; i < 4; i++) {
        ss << std::setw(2) << static_cast<int>(fingerprint[i]);
    }

    // Path
    if (!path.Empty()) {
        std::string pathStr = path.ToString();
        // Remove the 'm' prefix
        if (pathStr.size() > 1 && pathStr[0] == 'm') {
            ss << pathStr.substr(1);
        }
    }

    return ss.str();
}

// ============================================================================
// PubKeyProvider implementations
// ============================================================================

LiteralKeyProvider::LiteralKeyProvider(const wallet::CPubKey& pk)
    : m_pubkey(pk) {}

std::optional<wallet::CPubKey> LiteralKeyProvider::GetPubKey(uint32_t /*pos*/) const {
    if (!m_pubkey.IsValid()) {
        return std::nullopt;
    }
    return m_pubkey;
}

std::string LiteralKeyProvider::ToString(bool normalized) const {
    (void)normalized;  // Literal keys are always in canonical form

    // Encode as hex
    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    for (size_t i = 0; i < m_pubkey.size(); i++) {
        ss << std::setw(2) << static_cast<int>(m_pubkey.data()[i]);
    }
    return ss.str();
}

bool LiteralKeyProvider::IsRange() const {
    return false;
}

size_t LiteralKeyProvider::GetSize() const {
    return wallet::CPubKey::SIZE;
}

ExtKeyProvider::ExtKeyProvider(const wallet::CExtPubKey& xpub,
                               const wallet::HDPath& derivePath,
                               bool isWildcard)
    : m_extPubKey(xpub), m_derivationPath(derivePath), m_isWildcard(isWildcard) {}

std::optional<wallet::CPubKey> ExtKeyProvider::GetPubKey(uint32_t pos) const {
    if (!m_extPubKey.IsValid()) {
        return std::nullopt;
    }

    // If not a wildcard, return the base key
    if (!m_isWildcard) {
        // Derive through the path
        wallet::CExtPubKey current = m_extPubKey;
        for (const auto& component : m_derivationPath.GetPath()) {
            wallet::CExtPubKey child;
            if (!current.Derive(child, component.GetIndex())) {
                return std::nullopt;
            }
            current = child;
        }
        return current.pubkey;
    }

    // Wildcard: derive through path, then derive at position
    wallet::CExtPubKey current = m_extPubKey;

    // Derive through non-wildcard path components
    for (const auto& component : m_derivationPath.GetPath()) {
        wallet::CExtPubKey child;
        if (!current.Derive(child, component.GetIndex())) {
            return std::nullopt;
        }
        current = child;
    }

    // Finally derive at the wildcard position
    wallet::CExtPubKey final;
    if (!current.Derive(final, pos)) {
        return std::nullopt;
    }

    return final.pubkey;
}

std::string ExtKeyProvider::ToString(bool normalized) const {
    (void)normalized;

    std::stringstream ss;

    // Encode the extended key
    ss << m_extPubKey.Encode();

    // Add derivation path
    std::string pathStr = m_derivationPath.ToString();
    if (pathStr.size() > 1 && pathStr[0] == 'm') {
        ss << pathStr.substr(1);
    }

    // Add wildcard indicator
    if (m_isWildcard) {
        ss << "/*";
    }

    return ss.str();
}

bool ExtKeyProvider::IsRange() const {
    return m_isWildcard;
}

size_t ExtKeyProvider::GetSize() const {
    return wallet::CPubKey::SIZE;
}

// ============================================================================
// Descriptor implementations
// ============================================================================

PKDescriptor::PKDescriptor(std::unique_ptr<PubKeyProvider> keyProv)
    : m_keyProvider(std::move(keyProv)) {}

std::optional<CScript> PKDescriptor::GetScript(uint32_t pos) const {
    auto pk = m_keyProvider->GetPubKey(pos);
    if (!pk || !pk->IsValid()) {
        return std::nullopt;
    }

    // P2PK: <pubkey> OP_CHECKSIG_DILITHIUM
    CScript script;
    script << pk->GetVch() << OP_CHECKSIG_DILITHIUM;
    return script;
}

std::string PKDescriptor::ToString(bool normalized) const {
    return "pk(" + m_keyProvider->ToString(normalized) + ")";
}

bool PKDescriptor::IsRange() const {
    return m_keyProvider->IsRange();
}

bool PKDescriptor::IsSolvable() const {
    return true;
}

DescriptorType PKDescriptor::GetType() const {
    return DescriptorType::PK;
}

size_t PKDescriptor::GetSignerCount() const {
    return 1;
}

PKHDescriptor::PKHDescriptor(std::unique_ptr<PubKeyProvider> keyProv)
    : m_keyProvider(std::move(keyProv)) {}

std::optional<CScript> PKHDescriptor::GetScript(uint32_t pos) const {
    auto pk = m_keyProvider->GetPubKey(pos);
    if (!pk || !pk->IsValid()) {
        return std::nullopt;
    }

    // Compute HASH160 of pubkey
    auto hash = crypto::Hash160(crypto::ByteSpan{pk->data(), pk->size()});

    // P2PKH: OP_DUP OP_HASH160 <pubkeyhash> OP_EQUALVERIFY OP_CHECKSIG_DILITHIUM
    CScript script;
    script << OP_DUP << OP_HASH160;
    script << std::vector<uint8_t>(hash.begin(), hash.end());
    script << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;
    return script;
}

std::string PKHDescriptor::ToString(bool normalized) const {
    return "pkh(" + m_keyProvider->ToString(normalized) + ")";
}

bool PKHDescriptor::IsRange() const {
    return m_keyProvider->IsRange();
}

bool PKHDescriptor::IsSolvable() const {
    return true;
}

DescriptorType PKHDescriptor::GetType() const {
    return DescriptorType::PKH;
}

size_t PKHDescriptor::GetSignerCount() const {
    return 1;
}

SHDescriptor::SHDescriptor(std::unique_ptr<Descriptor> innerDesc)
    : m_inner(std::move(innerDesc)) {}

std::optional<CScript> SHDescriptor::GetScript(uint32_t pos) const {
    auto redeemScript = m_inner->GetScript(pos);
    if (!redeemScript) {
        return std::nullopt;
    }

    // Compute HASH160 of redeem script
    auto hash = crypto::Hash160(crypto::ByteSpan{redeemScript->data(), redeemScript->size()});

    // P2SH: OP_HASH160 <scripthash> OP_EQUAL
    CScript script;
    script << OP_HASH160;
    script << std::vector<uint8_t>(hash.begin(), hash.end());
    script << OP_EQUAL;
    return script;
}

std::string SHDescriptor::ToString(bool normalized) const {
    return "sh(" + m_inner->ToString(normalized) + ")";
}

bool SHDescriptor::IsRange() const {
    return m_inner->IsRange();
}

bool SHDescriptor::IsSolvable() const {
    return m_inner->IsSolvable();
}

DescriptorType SHDescriptor::GetType() const {
    return DescriptorType::SH;
}

size_t SHDescriptor::GetSignerCount() const {
    return m_inner->GetSignerCount();
}

const Descriptor* SHDescriptor::GetInnerDescriptor() const {
    return m_inner.get();
}

MultisigDescriptor::MultisigDescriptor(size_t threshold,
                                       std::vector<std::unique_ptr<PubKeyProvider>> keyProvs,
                                       bool sorted)
    : m_threshold(threshold), m_keyProviders(std::move(keyProvs)), m_sorted(sorted) {}

std::optional<CScript> MultisigDescriptor::GetScript(uint32_t pos) const {
    // NOTE: INTcoin does not support OP_CHECKMULTISIG.
    // Multisig is only useful wrapped in P2SH for future compatibility.
    // The script will be valid but cannot be spent until threshold signatures
    // are implemented (likely via a soft fork).

    std::vector<wallet::CPubKey> pubkeys;
    pubkeys.reserve(m_keyProviders.size());

    for (const auto& provider : m_keyProviders) {
        auto pk = provider->GetPubKey(pos);
        if (!pk || !pk->IsValid()) {
            return std::nullopt;
        }
        pubkeys.push_back(*pk);
    }

    // Sort if requested
    if (m_sorted) {
        std::sort(pubkeys.begin(), pubkeys.end());
    }

    // Build multisig script:
    // <threshold> <pubkey1> ... <pubkeyn> <n> OP_CHECKMULTISIG
    // Note: This uses the legacy OP_CHECKMULTISIG which is not supported
    // for actual spending in INTcoin. It's included for descriptor
    // compatibility and future soft-fork potential.
    CScript script;
    script << static_cast<int64_t>(m_threshold);
    for (const auto& pk : pubkeys) {
        script << pk.GetVch();
    }
    script << static_cast<int64_t>(pubkeys.size());
    script << OP_CHECKMULTISIG;

    return script;
}

std::string MultisigDescriptor::ToString(bool normalized) const {
    std::stringstream ss;
    ss << (m_sorted ? "sortedmulti(" : "multi(");
    ss << m_threshold;
    for (const auto& provider : m_keyProviders) {
        ss << "," << provider->ToString(normalized);
    }
    ss << ")";
    return ss.str();
}

bool MultisigDescriptor::IsRange() const {
    for (const auto& provider : m_keyProviders) {
        if (provider->IsRange()) {
            return true;
        }
    }
    return false;
}

bool MultisigDescriptor::IsSolvable() const {
    // Multisig is not actually solvable in INTcoin (no OP_CHECKMULTISIG support)
    return false;
}

DescriptorType MultisigDescriptor::GetType() const {
    return m_sorted ? DescriptorType::SORTEDMULTI : DescriptorType::MULTI;
}

size_t MultisigDescriptor::GetSignerCount() const {
    return m_keyProviders.size();
}

size_t MultisigDescriptor::GetThreshold() const {
    return m_threshold;
}

RawDescriptor::RawDescriptor(const CScript& script)
    : m_script(script) {}

std::optional<CScript> RawDescriptor::GetScript(uint32_t /*pos*/) const {
    return m_script;
}

std::string RawDescriptor::ToString(bool /*normalized*/) const {
    std::stringstream ss;
    ss << "raw(";
    ss << std::hex << std::setfill('0');
    for (uint8_t b : m_script) {
        ss << std::setw(2) << static_cast<int>(b);
    }
    ss << ")";
    return ss.str();
}

bool RawDescriptor::IsRange() const {
    return false;
}

bool RawDescriptor::IsSolvable() const {
    // Raw scripts may or may not be solvable
    return false;
}

DescriptorType RawDescriptor::GetType() const {
    return DescriptorType::RAW;
}

size_t RawDescriptor::GetSignerCount() const {
    return 0;  // Unknown
}

AddrDescriptor::AddrDescriptor(const std::string& address)
    : m_address(address) {}

std::optional<CScript> AddrDescriptor::GetScript(uint32_t /*pos*/) const {
    // Decode the address to get the destination type
    auto dest = script::DecodeAddress(m_address);
    if (!dest) {
        return std::nullopt;
    }

    CScript script;

    if (std::holds_alternative<script::KeyIDWrapper>(*dest)) {
        // P2PKH: OP_DUP OP_HASH160 <pubkeyhash> OP_EQUALVERIFY OP_CHECKSIG_DILITHIUM
        const auto& keyId = std::get<script::KeyIDWrapper>(*dest);
        script << OP_DUP << OP_HASH160;
        script << std::vector<uint8_t>(keyId.hash.begin(), keyId.hash.end());
        script << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;
    } else if (std::holds_alternative<script::ScriptIDWrapper>(*dest)) {
        // P2SH: OP_HASH160 <scripthash> OP_EQUAL
        const auto& scriptId = std::get<script::ScriptIDWrapper>(*dest);
        script << OP_HASH160;
        script << std::vector<uint8_t>(scriptId.hash.begin(), scriptId.hash.end());
        script << OP_EQUAL;
    } else {
        return std::nullopt;
    }

    return script;
}

std::string AddrDescriptor::ToString(bool /*normalized*/) const {
    return "addr(" + m_address + ")";
}

bool AddrDescriptor::IsRange() const {
    return false;
}

bool AddrDescriptor::IsSolvable() const {
    return false;  // addr() descriptors are not solvable without key lookup
}

DescriptorType AddrDescriptor::GetType() const {
    return DescriptorType::ADDR;
}

size_t AddrDescriptor::GetSignerCount() const {
    return 0;  // Unknown
}

ComboDescriptor::ComboDescriptor(std::unique_ptr<PubKeyProvider> keyProv)
    : m_keyProvider(std::move(keyProv)) {}

std::optional<CScript> ComboDescriptor::GetScript(uint32_t pos) const {
    // combo() returns P2PKH by default (most common use case)
    auto pk = m_keyProvider->GetPubKey(pos);
    if (!pk || !pk->IsValid()) {
        return std::nullopt;
    }

    auto hash = crypto::Hash160(crypto::ByteSpan{pk->data(), pk->size()});

    CScript script;
    script << OP_DUP << OP_HASH160;
    script << std::vector<uint8_t>(hash.begin(), hash.end());
    script << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;
    return script;
}

std::string ComboDescriptor::ToString(bool normalized) const {
    return "combo(" + m_keyProvider->ToString(normalized) + ")";
}

bool ComboDescriptor::IsRange() const {
    return m_keyProvider->IsRange();
}

bool ComboDescriptor::IsSolvable() const {
    return true;
}

DescriptorType ComboDescriptor::GetType() const {
    return DescriptorType::COMBO;
}

size_t ComboDescriptor::GetSignerCount() const {
    return 1;
}

std::vector<std::pair<DescriptorType, CScript>> ComboDescriptor::GetAllScripts(uint32_t pos) const {
    std::vector<std::pair<DescriptorType, CScript>> scripts;

    auto pk = m_keyProvider->GetPubKey(pos);
    if (!pk || !pk->IsValid()) {
        return scripts;
    }

    // P2PK
    CScript p2pk;
    p2pk << pk->GetVch() << OP_CHECKSIG_DILITHIUM;
    scripts.emplace_back(DescriptorType::PK, p2pk);

    // P2PKH
    auto hash = crypto::Hash160(crypto::ByteSpan{pk->data(), pk->size()});
    CScript p2pkh;
    p2pkh << OP_DUP << OP_HASH160;
    p2pkh << std::vector<uint8_t>(hash.begin(), hash.end());
    p2pkh << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;
    scripts.emplace_back(DescriptorType::PKH, p2pkh);

    return scripts;
}

// ============================================================================
// Parsing
// ============================================================================

// Forward declarations
static std::optional<std::unique_ptr<Descriptor>> ParseDescriptorInternal(
    const std::string& str, size_t& pos, std::string& error);

/**
 * Skip whitespace in string.
 */
static void SkipWhitespace(const std::string& str, size_t& pos) {
    while (pos < str.size() && std::isspace(str[pos])) {
        pos++;
    }
}

/**
 * Parse a hex string to bytes.
 */
static std::optional<std::vector<uint8_t>> ParseHex(const std::string& str,
                                                    size_t& pos,
                                                    size_t expectedLen = 0) {
    std::vector<uint8_t> result;
    size_t start = pos;

    while (pos < str.size() && std::isxdigit(str[pos])) {
        pos++;
    }

    size_t hexLen = pos - start;
    if (hexLen == 0 || hexLen % 2 != 0) {
        return std::nullopt;
    }

    if (expectedLen > 0 && hexLen != expectedLen * 2) {
        return std::nullopt;
    }

    result.reserve(hexLen / 2);
    for (size_t i = start; i < pos; i += 2) {
        unsigned int byte;
        std::stringstream ss;
        ss << std::hex << str.substr(i, 2);
        ss >> byte;
        result.push_back(static_cast<uint8_t>(byte));
    }

    return result;
}

/**
 * Parse a key origin [fingerprint/path].
 */
static std::optional<KeyOrigin> ParseOrigin(const std::string& str, size_t& pos) {
    if (pos >= str.size() || str[pos] != '[') {
        return std::nullopt;
    }
    pos++;  // Skip '['

    size_t close = str.find(']', pos);
    if (close == std::string::npos) {
        return std::nullopt;
    }

    std::string originStr = str.substr(pos, close - pos);
    pos = close + 1;

    return KeyOrigin::Parse(originStr);
}

// Parse a key expression: [origin]key[/path][/wildcard]
static std::optional<std::unique_ptr<PubKeyProvider>> ParseKeyExpression(
    const std::string& str, size_t& pos, std::string& error) {

    SkipWhitespace(str, pos);

    // Optional origin
    std::optional<KeyOrigin> origin;
    if (pos < str.size() && str[pos] == '[') {
        origin = ParseOrigin(str, pos);
        if (!origin) {
            error = "Invalid key origin";
            return std::nullopt;
        }
    }

    // Check for extended key (ixpub/ixprv)
    if (pos + 5 <= str.size() &&
        (str.substr(pos, 5) == "ixpub" || str.substr(pos, 5) == "ixprv")) {

        // Find the end of the key (next delimiter)
        size_t keyEnd = pos;
        while (keyEnd < str.size() &&
               str[keyEnd] != ')' && str[keyEnd] != ',' &&
               str[keyEnd] != '/' && str[keyEnd] != '*') {
            keyEnd++;
        }

        std::string keyStr = str.substr(pos, keyEnd - pos);
        pos = keyEnd;

        // Decode extended key
        auto extKey = wallet::DecodeExtPubKey(keyStr);
        if (!extKey) {
            // Try as extended private key
            auto extPriv = wallet::DecodeExtKey(keyStr);
            if (!extPriv) {
                error = "Invalid extended key";
                return std::nullopt;
            }
            extKey = extPriv->Neuter();
        }

        // Parse derivation path
        wallet::HDPath derivePath;
        bool isWildcard = false;

        while (pos < str.size() && str[pos] == '/') {
            pos++;  // Skip '/'

            if (pos < str.size() && str[pos] == '*') {
                pos++;  // Skip '*'
                isWildcard = true;
                break;
            }

            // Parse path component
            size_t numStart = pos;
            while (pos < str.size() && std::isdigit(str[pos])) {
                pos++;
            }

            if (pos == numStart) {
                error = "Invalid path component";
                return std::nullopt;
            }

            uint32_t index = std::stoul(str.substr(numStart, pos - numStart));
            bool hardened = false;

            if (pos < str.size() && (str[pos] == '\'' || str[pos] == 'h' || str[pos] == 'H')) {
                hardened = true;
                pos++;
            }

            derivePath.Append(index, hardened);
        }

        auto provider = std::make_unique<ExtKeyProvider>(*extKey, derivePath, isWildcard);
        provider->SetOrigin(origin);
        return provider;
    }

    // Otherwise, parse as hex literal pubkey
    auto hexBytes = ParseHex(str, pos, wallet::CPubKey::SIZE);
    if (!hexBytes) {
        error = "Invalid public key (expected hex or extended key)";
        return std::nullopt;
    }

    wallet::CPubKey pk(hexBytes->data(), hexBytes->size());
    if (!pk.IsValid()) {
        error = "Invalid public key bytes";
        return std::nullopt;
    }

    auto provider = std::make_unique<LiteralKeyProvider>(pk);
    provider->SetOrigin(origin);
    return provider;
}

/**
 * Parse a descriptor function and its arguments.
 */
static std::optional<std::unique_ptr<Descriptor>> ParseDescriptorInternal(
    const std::string& str, size_t& pos, std::string& error) {

    SkipWhitespace(str, pos);

    if (pos >= str.size()) {
        error = "Empty descriptor";
        return std::nullopt;
    }

    // Find function name
    size_t funcStart = pos;
    while (pos < str.size() && str[pos] != '(' && str[pos] != '#') {
        pos++;
    }

    if (pos >= str.size() || str[pos] != '(') {
        error = "Expected '(' after function name";
        return std::nullopt;
    }

    std::string funcName = str.substr(funcStart, pos - funcStart);
    pos++;  // Skip '('

    std::unique_ptr<Descriptor> result;

    if (funcName == "pk") {
        auto keyProv = ParseKeyExpression(str, pos, error);
        if (!keyProv) return std::nullopt;
        result = std::make_unique<PKDescriptor>(std::move(*keyProv));
    }
    else if (funcName == "pkh") {
        auto keyProv = ParseKeyExpression(str, pos, error);
        if (!keyProv) return std::nullopt;
        result = std::make_unique<PKHDescriptor>(std::move(*keyProv));
    }
    else if (funcName == "combo") {
        auto keyProv = ParseKeyExpression(str, pos, error);
        if (!keyProv) return std::nullopt;
        result = std::make_unique<ComboDescriptor>(std::move(*keyProv));
    }
    else if (funcName == "sh") {
        auto inner = ParseDescriptorInternal(str, pos, error);
        if (!inner) return std::nullopt;
        result = std::make_unique<SHDescriptor>(std::move(*inner));
    }
    else if (funcName == "multi" || funcName == "sortedmulti") {
        bool sorted = (funcName == "sortedmulti");

        // Parse threshold
        SkipWhitespace(str, pos);
        size_t numStart = pos;
        while (pos < str.size() && std::isdigit(str[pos])) {
            pos++;
        }
        if (pos == numStart) {
            error = "Expected threshold number";
            return std::nullopt;
        }
        size_t threshold = std::stoul(str.substr(numStart, pos - numStart));

        // Parse keys
        std::vector<std::unique_ptr<PubKeyProvider>> keys;
        while (pos < str.size() && str[pos] == ',') {
            pos++;  // Skip ','
            auto keyProv = ParseKeyExpression(str, pos, error);
            if (!keyProv) return std::nullopt;
            keys.push_back(std::move(*keyProv));
        }

        if (keys.empty()) {
            error = "multi() requires at least one key";
            return std::nullopt;
        }

        if (threshold > keys.size() || threshold == 0) {
            error = "Invalid threshold";
            return std::nullopt;
        }

        result = std::make_unique<MultisigDescriptor>(threshold, std::move(keys), sorted);
    }
    else if (funcName == "raw") {
        // Parse hex script
        auto hexBytes = ParseHex(str, pos);
        if (!hexBytes) {
            error = "Invalid hex in raw()";
            return std::nullopt;
        }
        CScript script(hexBytes->begin(), hexBytes->end());
        result = std::make_unique<RawDescriptor>(script);
    }
    else if (funcName == "addr") {
        // Parse address string
        size_t addrStart = pos;
        while (pos < str.size() && str[pos] != ')') {
            pos++;
        }
        std::string address = str.substr(addrStart, pos - addrStart);
        result = std::make_unique<AddrDescriptor>(address);
    }
    else {
        error = "Unknown descriptor function: " + funcName;
        return std::nullopt;
    }

    // Expect closing ')'
    SkipWhitespace(str, pos);
    if (pos >= str.size() || str[pos] != ')') {
        error = "Expected ')' to close " + funcName + "()";
        return std::nullopt;
    }
    pos++;  // Skip ')'

    return result;
}

std::optional<std::unique_ptr<Descriptor>> ParseDescriptor(const std::string& str,
                                                           std::string& error) {
    // Verify and strip checksum
    if (!VerifyChecksum(str, error)) {
        return std::nullopt;
    }

    std::string desc = StripChecksum(str);
    size_t pos = 0;

    auto result = ParseDescriptorInternal(desc, pos, error);
    if (!result) {
        return std::nullopt;
    }

    // Check for trailing characters
    SkipWhitespace(desc, pos);
    if (pos < desc.size()) {
        error = "Unexpected characters after descriptor";
        return std::nullopt;
    }

    return result;
}

// ============================================================================
// Descriptor inference
// ============================================================================

std::optional<std::unique_ptr<Descriptor>> InferDescriptor(const CScript& script) {
    std::vector<std::vector<uint8_t>> solutions;
    TxoutType type = Solver(script, solutions);

    switch (type) {
        case TxoutType::PUBKEY: {
            wallet::CPubKey pk(solutions[0].data(), solutions[0].size());
            if (!pk.IsValid()) return std::nullopt;
            auto provider = std::make_unique<LiteralKeyProvider>(pk);
            return std::make_unique<PKDescriptor>(std::move(provider));
        }

        case TxoutType::PUBKEYHASH: {
            // We can't infer the full descriptor from P2PKH without the pubkey
            // Return a raw descriptor instead
            return std::make_unique<RawDescriptor>(script);
        }

        case TxoutType::SCRIPTHASH: {
            // We can't infer the inner descriptor without the redeem script
            return std::make_unique<RawDescriptor>(script);
        }

        case TxoutType::NULL_DATA:
        case TxoutType::NONSTANDARD:
        default:
            return std::make_unique<RawDescriptor>(script);
    }
}

// ============================================================================
// DescriptorCache
// ============================================================================

void DescriptorCache::CacheScript(uint32_t pos, const CScript& script) {
    m_scriptCache[pos] = script;
}

std::optional<CScript> DescriptorCache::GetCachedScript(uint32_t pos) const {
    auto it = m_scriptCache.find(pos);
    if (it != m_scriptCache.end()) {
        return it->second;
    }
    return std::nullopt;
}

void DescriptorCache::CachePubKey(uint32_t pos, const wallet::CPubKey& pk) {
    m_pubkeyCache[pos] = pk;
}

std::optional<wallet::CPubKey> DescriptorCache::GetCachedPubKey(uint32_t pos) const {
    auto it = m_pubkeyCache.find(pos);
    if (it != m_pubkeyCache.end()) {
        return it->second;
    }
    return std::nullopt;
}

void DescriptorCache::Clear() {
    m_scriptCache.clear();
    m_pubkeyCache.clear();
}

size_t DescriptorCache::GetScriptCacheSize() const {
    return m_scriptCache.size();
}

size_t DescriptorCache::GetPubKeyCacheSize() const {
    return m_pubkeyCache.size();
}

// ============================================================================
// Utility functions
// ============================================================================

std::string DescriptorTypeToString(DescriptorType type) {
    switch (type) {
        case DescriptorType::PK: return "pk";
        case DescriptorType::PKH: return "pkh";
        case DescriptorType::SH: return "sh";
        case DescriptorType::MULTI: return "multi";
        case DescriptorType::SORTEDMULTI: return "sortedmulti";
        case DescriptorType::COMBO: return "combo";
        case DescriptorType::RAW: return "raw";
        case DescriptorType::ADDR: return "addr";
        default: return "unknown";
    }
}

std::optional<DescriptorType> DescriptorTypeFromString(const std::string& str) {
    if (str == "pk") return DescriptorType::PK;
    if (str == "pkh") return DescriptorType::PKH;
    if (str == "sh") return DescriptorType::SH;
    if (str == "multi") return DescriptorType::MULTI;
    if (str == "sortedmulti") return DescriptorType::SORTEDMULTI;
    if (str == "combo") return DescriptorType::COMBO;
    if (str == "raw") return DescriptorType::RAW;
    if (str == "addr") return DescriptorType::ADDR;
    return std::nullopt;
}

} // namespace descriptor
