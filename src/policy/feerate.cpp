// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <policy/feerate.h>

#include <cstdio>
#include <sstream>

CFeeRate::CFeeRate(CAmount nFeePaid, uint32_t nVSize) {
    if (nVSize > 0) {
        // Compute fee per kvB: (fee * 1000) / size
        nSatoshisPerK = (nFeePaid * 1000) / nVSize;
    } else {
        nSatoshisPerK = 0;
    }
}

CFeeRate::CFeeRate(const mining::FeePerVSize& fpvs) {
    if (fpvs.vsize > 0) {
        // Convert fee/vsize to fee per 1000 vB
        nSatoshisPerK = (fpvs.fee * 1000) / fpvs.vsize;
    } else {
        nSatoshisPerK = 0;
    }
}

CAmount CFeeRate::GetFee(uint32_t nVSize) const {
    // Compute fee: (rate * size) / 1000, rounded up
    // fee = ceil((nSatoshisPerK * nVSize) / 1000)
    //     = (nSatoshisPerK * nVSize + 999) / 1000

    int64_t nFee = static_cast<int64_t>(nSatoshisPerK) * nVSize;

    // Round up: add 999 before integer division
    if (nFee > 0) {
        nFee = (nFee + 999) / 1000;
    } else if (nFee < 0) {
        // For negative rates, round toward zero
        nFee = nFee / 1000;
    } else {
        nFee = 0;
    }

    return nFee;
}

std::string CFeeRate::ToString(FeeRateFormat format) const {
    std::ostringstream ss;

    switch (format) {
        case FeeRateFormat::INT_KVB: {
            // Format as INT per kvB (e.g., "0.1000 INT/kvB")
            // COIN = 10000, so we have 4 decimal places
            double intPerKvB = static_cast<double>(nSatoshisPerK) / COIN;
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.4f %s/kvB", intPerKvB, CURRENCY_UNIT);
            ss << buf;
            break;
        }

        case FeeRateFormat::INT_VB: {
            // Format as base units per vB (e.g., "1 int/vB")
            // fee per vB = fee per kvB / 1000
            double intPerVB = static_cast<double>(nSatoshisPerK) / 1000.0;
            char buf[64];
            if (intPerVB == static_cast<int64_t>(intPerVB)) {
                // Whole number
                std::snprintf(buf, sizeof(buf), "%lld %s/vB",
                              static_cast<long long>(intPerVB), CURRENCY_ATOM);
            } else {
                // Decimal
                std::snprintf(buf, sizeof(buf), "%.3f %s/vB", intPerVB, CURRENCY_ATOM);
            }
            ss << buf;
            break;
        }
    }

    return ss.str();
}
