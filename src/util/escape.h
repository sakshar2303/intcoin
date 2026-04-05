// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_ESCAPE_H
#define INTCOIN_UTIL_ESCAPE_H

#include <string>

namespace util {

std::string EscapeJson(const std::string& str);
std::string EscapeHtml(const std::string& str);
std::string EscapeCsv(const std::string& str);

} // namespace util

#endif // INTCOIN_UTIL_ESCAPE_H
