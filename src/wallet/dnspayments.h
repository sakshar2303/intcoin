// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_DNSPAYMENTS_H
#define INTCOIN_WALLET_DNSPAYMENTS_H

/**
 * BIP 353: DNS Payment Instructions
 *
 * Enables human-readable payment addresses using DNS TXT records.
 * Users can receive payments to addresses like "user@domain.com" which
 * resolve via DNS to an INTcoin payment URI.
 *
 * DNS Record Format:
 * _intpayment.<user>.<domain> TXT "int:<address>?amount=<amount>&label=<label>"
 *
 * Example:
 * _intpayment.alice.example.com TXT "int:int1q...?label=Alice"
 *
 * Security:
 * - DNSSEC validation recommended but not required
 * - TLS certificates provide some validation
 * - Users should verify addresses before sending large amounts
 *
 * Reference: https://github.com/bitcoin/bips/blob/master/bip-0353.mediawiki
 */

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wallet {
namespace dnspayments {

/**
 * DNS payment lookup result.
 */
struct PaymentInfo {
    std::string address;          // INTcoin address
    std::string uri;              // Full payment URI
    std::string label;            // Optional label
    std::optional<int64_t> amount; // Optional amount in base units
    bool dnssec_validated{false}; // Was DNSSEC validation successful?

    /**
     * Check if this is a valid result.
     */
    bool IsValid() const { return !address.empty(); }
};

/**
 * DNS lookup error codes.
 */
enum class DNSError {
    OK,
    INVALID_FORMAT,      // Invalid user@domain format
    DNS_FAILED,          // DNS lookup failed
    NO_RECORD,           // No TXT record found
    INVALID_URI,         // TXT record doesn't contain valid URI
    DNSSEC_FAILED,       // DNSSEC validation failed
    NETWORK_ERROR        // Network error
};

/**
 * Convert DNS error to string.
 */
std::string DNSErrorToString(DNSError error);

/**
 * Parse a human-readable payment address.
 *
 * Format: user@domain.com
 *
 * @param address  Human-readable address (e.g., "alice@example.com")
 * @param user     Output: user portion
 * @param domain   Output: domain portion
 * @return true if valid format
 */
bool ParsePaymentAddress(
    const std::string& address,
    std::string& user,
    std::string& domain);

/**
 * Build DNS query name for payment lookup.
 *
 * @param user    User portion of address
 * @param domain  Domain portion
 * @return DNS name to query (e.g., "_intpayment.alice.example.com")
 */
std::string BuildDNSQueryName(
    const std::string& user,
    const std::string& domain);

/**
 * Resolve a payment address via DNS.
 *
 * Looks up the TXT record at _intpayment.<user>.<domain> and parses
 * the payment URI.
 *
 * @param address        Human-readable address (e.g., "alice@example.com")
 * @param info           Output: payment information
 * @param require_dnssec Whether to require DNSSEC validation
 * @return DNS error code
 */
DNSError ResolvePaymentAddress(
    const std::string& address,
    PaymentInfo& info,
    bool require_dnssec = false);

/**
 * Parse a payment URI from DNS TXT record.
 *
 * @param uri   URI string (e.g., "int:int1q...?amount=100")
 * @param info  Output: parsed payment info
 * @return true if valid
 */
bool ParsePaymentURI(
    const std::string& uri,
    PaymentInfo& info);

/**
 * Validate an INTcoin address.
 */
bool ValidateAddress(const std::string& address);

/**
 * Check if a string looks like a DNS payment address.
 *
 * @param str  String to check
 * @return true if it matches user@domain format
 */
bool LooksLikeDNSPaymentAddress(const std::string& str);

} // namespace dnspayments
} // namespace wallet

#endif // INTCOIN_WALLET_DNSPAYMENTS_H
