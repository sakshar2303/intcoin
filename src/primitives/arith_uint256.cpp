// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <primitives/arith_uint256.h>
#include <primitives/uint256.h>

#include <cstring>

uint256 ArithToUint256(const arith_uint256& a) {
    uint256 b;
    for (int i = 0; i < 8; i++) {
        // Write each 32-bit word as little-endian bytes
        uint32_t word = a.pn[i];
        b.data()[i * 4 + 0] = static_cast<uint8_t>(word);
        b.data()[i * 4 + 1] = static_cast<uint8_t>(word >> 8);
        b.data()[i * 4 + 2] = static_cast<uint8_t>(word >> 16);
        b.data()[i * 4 + 3] = static_cast<uint8_t>(word >> 24);
    }
    return b;
}

arith_uint256 UintToArith256(const uint256& a) {
    arith_uint256 b;
    for (int i = 0; i < 8; i++) {
        // Read each 32-bit word from little-endian bytes
        b.pn[i] = static_cast<uint32_t>(a.data()[i * 4 + 0]) |
                  (static_cast<uint32_t>(a.data()[i * 4 + 1]) << 8) |
                  (static_cast<uint32_t>(a.data()[i * 4 + 2]) << 16) |
                  (static_cast<uint32_t>(a.data()[i * 4 + 3]) << 24);
    }
    return b;
}

// Explicit template instantiation
template class base_uint<256>;
