// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/dnspayments.h>
#include <util/logging.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <regex>
#include <sstream>

// Platform-specific DNS includes
#ifdef _WIN32
#include <winsock2.h>
#include <windns.h>
#pragma comment(lib, "Dnsapi.lib")
#else
#include <arpa/nameser.h>
#include <netinet/in.h>
#include <resolv.h>
#include <netdb.h>
#endif

namespace wallet {
namespace dnspayments {

std::string DNSErrorToString(DNSError error) {
    switch (error) {
        case DNSError::OK: return "OK";
        case DNSError::INVALID_FORMAT: return "Invalid address format";
        case DNSError::DNS_FAILED: return "DNS lookup failed";
        case DNSError::NO_RECORD: return "No TXT record found";
        case DNSError::INVALID_URI: return "Invalid payment URI in TXT record";
        case DNSError::DNSSEC_FAILED: return "DNSSEC validation failed";
        case DNSError::NETWORK_ERROR: return "Network error";
        default: return "Unknown error";
    }
}

bool ParsePaymentAddress(
    const std::string& address,
    std::string& user,
    std::string& domain)
{
    // Find the @ separator
    size_t atPos = address.find('@');
    if (atPos == std::string::npos || atPos == 0 || atPos == address.size() - 1) {
        return false;
    }

    user = address.substr(0, atPos);
    domain = address.substr(atPos + 1);

    // Validate user part (alphanumeric, dots, hyphens, underscores)
    for (char c : user) {
        if (!std::isalnum(static_cast<unsigned char>(c)) &&
            c != '.' && c != '-' && c != '_') {
            return false;
        }
    }

    // Validate domain (must have at least one dot, valid chars)
    if (domain.find('.') == std::string::npos) {
        return false;
    }

    for (char c : domain) {
        if (!std::isalnum(static_cast<unsigned char>(c)) &&
            c != '.' && c != '-') {
            return false;
        }
    }

    // Domain can't start or end with dot or hyphen
    if (domain.front() == '.' || domain.front() == '-' ||
        domain.back() == '.' || domain.back() == '-') {
        return false;
    }

    return true;
}

std::string BuildDNSQueryName(
    const std::string& user,
    const std::string& domain)
{
    // BIP 353 format: _intpayment.<user>.<domain>
    return "_intpayment." + user + "." + domain;
}

bool LooksLikeDNSPaymentAddress(const std::string& str) {
    // Quick check: must contain @ and look like user@domain
    if (str.empty() || str.size() > 254) {  // Max email length
        return false;
    }

    size_t atPos = str.find('@');
    if (atPos == std::string::npos || atPos == 0 || atPos == str.size() - 1) {
        return false;
    }

    // Must have a dot after @
    std::string domain = str.substr(atPos + 1);
    if (domain.find('.') == std::string::npos) {
        return false;
    }

    // Must not start with "int1" (that's a native address)
    if (str.substr(0, 4) == "int1") {
        return false;
    }

    return true;
}

bool ValidateAddress(const std::string& address) {
    // INTcoin addresses start with "int1" (Bech32m encoding)
    if (address.size() < 5 || address.substr(0, 4) != "int1") {
        return false;
    }

    // Basic Bech32 character set validation
    static const std::string BECH32_CHARS = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
    for (size_t i = 4; i < address.size(); ++i) {
        char c = std::tolower(static_cast<unsigned char>(address[i]));
        if (BECH32_CHARS.find(c) == std::string::npos) {
            return false;
        }
    }

    return true;
}

// URL decode helper
static std::string UrlDecode(const std::string& str) {
    std::string result;
    result.reserve(str.size());

    size_t i = 0;
    while (i < str.size()) {
        if (str[i] == '%' && i + 2 < str.size()) {
            int hex;
            std::istringstream iss(str.substr(i + 1, 2));
            if (iss >> std::hex >> hex) {
                result += static_cast<char>(hex);
                i += 3;
            } else {
                result += str[i];
                ++i;
            }
        } else if (str[i] == '+') {
            result += ' ';
            ++i;
        } else {
            result += str[i];
            ++i;
        }
    }

    return result;
}

// Parse query string parameters
static std::map<std::string, std::string> ParseQueryString(const std::string& query) {
    std::map<std::string, std::string> params;

    std::istringstream iss(query);
    std::string pair;

    while (std::getline(iss, pair, '&')) {
        size_t eqPos = pair.find('=');
        if (eqPos != std::string::npos) {
            std::string key = UrlDecode(pair.substr(0, eqPos));
            std::string value = UrlDecode(pair.substr(eqPos + 1));
            params[key] = value;
        }
    }

    return params;
}

bool ParsePaymentURI(
    const std::string& uri,
    PaymentInfo& info)
{
    info = PaymentInfo{};

    // URI format: int:<address>?amount=<amount>&label=<label>
    if (uri.substr(0, 4) != "int:") {
        return false;
    }

    info.uri = uri;

    // Find query string
    size_t queryPos = uri.find('?');
    std::string addressPart;

    if (queryPos != std::string::npos) {
        addressPart = uri.substr(4, queryPos - 4);
        std::string queryString = uri.substr(queryPos + 1);

        auto params = ParseQueryString(queryString);

        // Extract label
        auto labelIt = params.find("label");
        if (labelIt != params.end()) {
            info.label = labelIt->second;
        }

        // Extract amount
        auto amountIt = params.find("amount");
        if (amountIt != params.end()) {
            try {
                // Amount is in INT (not base units)
                double amountFloat = std::stod(amountIt->second);
                info.amount = static_cast<int64_t>(amountFloat * 10000);  // COIN = 10000
            } catch (...) {
                // Invalid amount, ignore
            }
        }
    } else {
        addressPart = uri.substr(4);
    }

    // Validate address
    if (!ValidateAddress(addressPart)) {
        return false;
    }

    info.address = addressPart;
    return true;
}

#ifdef _WIN32
// Windows DNS lookup using DnsQuery
static DNSError LookupTXTRecord(const std::string& name, std::string& txtRecord) {
    PDNS_RECORD pDnsRecord = nullptr;
    DNS_STATUS status = DnsQuery_A(
        name.c_str(),
        DNS_TYPE_TEXT,
        DNS_QUERY_STANDARD,
        nullptr,
        &pDnsRecord,
        nullptr);

    if (status != ERROR_SUCCESS) {
        if (status == DNS_ERROR_RCODE_NAME_ERROR) {
            return DNSError::NO_RECORD;
        }
        return DNSError::DNS_FAILED;
    }

    // Find first TXT record
    for (PDNS_RECORD pRecord = pDnsRecord; pRecord != nullptr; pRecord = pRecord->pNext) {
        if (pRecord->wType == DNS_TYPE_TEXT && pRecord->Data.TXT.dwStringCount > 0) {
            txtRecord = pRecord->Data.TXT.pStringArray[0];
            DnsRecordListFree(pDnsRecord, DnsFreeRecordList);
            return DNSError::OK;
        }
    }

    DnsRecordListFree(pDnsRecord, DnsFreeRecordList);
    return DNSError::NO_RECORD;
}

#else
// POSIX DNS lookup using res_query
static DNSError LookupTXTRecord(const std::string& name, std::string& txtRecord) {
    unsigned char answer[4096];
    int answerLen = res_query(name.c_str(), ns_c_in, ns_t_txt, answer, sizeof(answer));

    if (answerLen < 0) {
        switch (h_errno) {
            case HOST_NOT_FOUND:
                return DNSError::NO_RECORD;
            case TRY_AGAIN:
            case NO_RECOVERY:
                return DNSError::DNS_FAILED;
            case NO_DATA:
                return DNSError::NO_RECORD;
            default:
                return DNSError::NETWORK_ERROR;
        }
    }

    // Parse DNS response
    ns_msg msg;
    if (ns_initparse(answer, answerLen, &msg) < 0) {
        return DNSError::DNS_FAILED;
    }

    int count = ns_msg_count(msg, ns_s_an);
    if (count == 0) {
        return DNSError::NO_RECORD;
    }

    // Get first TXT record
    ns_rr rr;
    for (int i = 0; i < count; ++i) {
        if (ns_parserr(&msg, ns_s_an, i, &rr) < 0) {
            continue;
        }

        if (ns_rr_type(rr) == ns_t_txt) {
            const unsigned char* rdata = ns_rr_rdata(rr);
            int rdlen = ns_rr_rdlen(rr);

            if (rdlen > 1) {
                // First byte is string length
                int txtLen = rdata[0];
                if (txtLen <= rdlen - 1) {
                    txtRecord.assign(reinterpret_cast<const char*>(rdata + 1), txtLen);
                    return DNSError::OK;
                }
            }
        }
    }

    return DNSError::NO_RECORD;
}
#endif

DNSError ResolvePaymentAddress(
    const std::string& address,
    PaymentInfo& info,
    bool require_dnssec)
{
    info = PaymentInfo{};

    // Parse user@domain
    std::string user, domain;
    if (!ParsePaymentAddress(address, user, domain)) {
        return DNSError::INVALID_FORMAT;
    }

    // Build DNS query name
    std::string queryName = BuildDNSQueryName(user, domain);

    logging::GetLogger().Debug(logging::Category::WALLET, "dnspayments.cpp:ResolvePaymentAddress",
        "BIP353: Looking up " + queryName);

    // Perform DNS lookup
    std::string txtRecord;
    DNSError dnsResult = LookupTXTRecord(queryName, txtRecord);

    if (dnsResult != DNSError::OK) {
        return dnsResult;
    }

    logging::GetLogger().Debug(logging::Category::WALLET, "dnspayments.cpp:ResolvePaymentAddress",
        "BIP353: Found TXT record: " + txtRecord);

    // Parse payment URI from TXT record
    if (!ParsePaymentURI(txtRecord, info)) {
        return DNSError::INVALID_URI;
    }

    // DNSSEC validation would happen in LookupTXTRecord
    // For now, we mark it as not validated
    info.dnssec_validated = false;

    if (require_dnssec && !info.dnssec_validated) {
        return DNSError::DNSSEC_FAILED;
    }

    return DNSError::OK;
}

} // namespace dnspayments
} // namespace wallet
