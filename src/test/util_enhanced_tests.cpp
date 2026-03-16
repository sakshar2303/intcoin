// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <boost/test/unit_test.hpp>

#include <util/result.h>
#include <util/feefrac.h>
#include <util/overflow.h>
#include <util/fastrange.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

// ============================================================================
// Result<T> Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(result_tests)

BOOST_AUTO_TEST_CASE(result_void_success)
{
    // Create a successful void result
    util::Result<void> result = util::Ok();

    BOOST_CHECK(result.has_value());
    BOOST_CHECK(static_cast<bool>(result));
    BOOST_CHECK(ErrorString(result).empty());
}

BOOST_AUTO_TEST_CASE(result_value_success)
{
    // Create a Result<int> with a value
    util::Result<int> result = 42;

    BOOST_CHECK(result.has_value());
    BOOST_CHECK(static_cast<bool>(result));
    BOOST_CHECK_EQUAL(result.value(), 42);
    BOOST_CHECK(ErrorString(result).empty());
}

BOOST_AUTO_TEST_CASE(result_error)
{
    // Create a Result with an error
    util::Result<int> result = util::ResultError("something went wrong");

    BOOST_CHECK(!result.has_value());
    BOOST_CHECK(!static_cast<bool>(result));
    BOOST_CHECK_EQUAL(ErrorString(result), "something went wrong");
}

BOOST_AUTO_TEST_CASE(result_has_value)
{
    // Test has_value() for both success and error cases
    util::Result<std::string> success = std::string("hello");
    util::Result<std::string> error = util::ResultError("error");

    BOOST_CHECK(success.has_value());
    BOOST_CHECK(!error.has_value());
}

BOOST_AUTO_TEST_CASE(result_value_or)
{
    // Test value_or() fallback behavior
    util::Result<int> success = 100;
    util::Result<int> error = util::ResultError("failed");

    BOOST_CHECK_EQUAL(success.value_or(0), 100);
    BOOST_CHECK_EQUAL(error.value_or(0), 0);
    BOOST_CHECK_EQUAL(error.value_or(-1), -1);
}

BOOST_AUTO_TEST_CASE(result_operators)
{
    // Test *, ->, and bool conversion
    struct TestStruct {
        int x;
        int getX() const { return x; }
    };

    util::Result<TestStruct> result = TestStruct{42};

    // Bool conversion
    BOOST_CHECK(static_cast<bool>(result));

    // Dereference operator
    BOOST_CHECK_EQUAL((*result).x, 42);

    // Arrow operator
    BOOST_CHECK_EQUAL(result->x, 42);
    BOOST_CHECK_EQUAL(result->getX(), 42);

    // Error case - bool conversion should be false
    util::Result<int> error = util::ResultError("err");
    BOOST_CHECK(!static_cast<bool>(error));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// FeeFrac Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(feefrac_tests)

BOOST_AUTO_TEST_CASE(feefrac_empty)
{
    // Empty feefrac (0,0) should sort last
    util::FeeFrac empty;
    util::FeeFrac nonEmpty{100, 10};

    BOOST_CHECK(empty.IsEmpty());
    BOOST_CHECK(!nonEmpty.IsEmpty());

    // Empty sorts after non-empty (greater in ordering)
    BOOST_CHECK(nonEmpty < empty);
    BOOST_CHECK(empty > nonEmpty);
}

BOOST_AUTO_TEST_CASE(feefrac_ordering)
{
    // Verify total ordering: higher feerate comes first
    util::FeeFrac low{10, 100};    // 0.1 sat/byte
    util::FeeFrac mid{10, 50};     // 0.2 sat/byte
    util::FeeFrac high{10, 20};    // 0.5 sat/byte

    // Higher feerate is "less" in ordering (comes first)
    BOOST_CHECK(high < mid);
    BOOST_CHECK(mid < low);
    BOOST_CHECK(high < low);

    // Same feerate, larger size comes first
    util::FeeFrac bigSize{20, 100};  // 0.2 sat/byte, size 100
    util::FeeFrac smallSize{10, 50}; // 0.2 sat/byte, size 50

    BOOST_CHECK(bigSize < smallSize);  // Same rate, bigger size first

    // Equality
    util::FeeFrac same1{100, 50};
    util::FeeFrac same2{100, 50};
    BOOST_CHECK(same1 == same2);
    BOOST_CHECK(!(same1 < same2));
    BOOST_CHECK(!(same1 > same2));
}

BOOST_AUTO_TEST_CASE(feefrac_arithmetic)
{
    util::FeeFrac a{100, 50};
    util::FeeFrac b{50, 25};

    // Addition
    util::FeeFrac sum = a + b;
    BOOST_CHECK_EQUAL(sum.fee, 150);
    BOOST_CHECK_EQUAL(sum.size, 75);

    // Subtraction
    util::FeeFrac diff = a - b;
    BOOST_CHECK_EQUAL(diff.fee, 50);
    BOOST_CHECK_EQUAL(diff.size, 25);

    // Compound assignment +=
    util::FeeFrac c{10, 5};
    c += b;
    BOOST_CHECK_EQUAL(c.fee, 60);
    BOOST_CHECK_EQUAL(c.size, 30);

    // Compound assignment -=
    util::FeeFrac d{100, 50};
    d -= b;
    BOOST_CHECK_EQUAL(d.fee, 50);
    BOOST_CHECK_EQUAL(d.size, 25);
}

BOOST_AUTO_TEST_CASE(feefrac_feerate_compare)
{
    // Test << (strictly lower feerate) and >> (strictly higher feerate)
    util::FeeFrac low{10, 100};   // 0.1 sat/byte
    util::FeeFrac high{50, 100};  // 0.5 sat/byte
    util::FeeFrac same1{20, 100}; // 0.2 sat/byte
    util::FeeFrac same2{10, 50};  // 0.2 sat/byte (same rate, different size)

    // << means strictly lower feerate
    BOOST_CHECK(low << high);
    BOOST_CHECK(!(high << low));

    // >> means strictly higher feerate
    BOOST_CHECK(high >> low);
    BOOST_CHECK(!(low >> high));

    // Same feerate should return false for both
    BOOST_CHECK(!(same1 << same2));
    BOOST_CHECK(!(same1 >> same2));

    // Empty cases
    util::FeeFrac empty;
    BOOST_CHECK(empty << low);    // Empty has lowest feerate
    BOOST_CHECK(!(low << empty)); // Non-empty not lower than empty
    BOOST_CHECK(low >> empty);    // Non-empty higher than empty
}

BOOST_AUTO_TEST_CASE(feefrac_evaluate_fee)
{
    // EvaluateFeeUp and EvaluateFeeDown
    util::FeeFrac ff{100, 10};  // 10 sat/byte

    // Evaluate at same size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(10), 100);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(10), 100);

    // Evaluate at double size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(20), 200);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(20), 200);

    // Evaluate at half size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(5), 50);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(5), 50);

    // Test rounding: 100 fee / 10 size = 10/byte, at 7 bytes = 70 exactly
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(7), 70);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(7), 70);

    // Non-exact case: 100 fee / 3 size = 33.33.../byte
    util::FeeFrac ff2{100, 3};
    // At size 1: 33.33... -> up=34, down=33
    BOOST_CHECK_EQUAL(ff2.EvaluateFeeUp(1), 34);
    BOOST_CHECK_EQUAL(ff2.EvaluateFeeDown(1), 33);

    // Edge case: zero size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(0), 0);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(0), 0);

    // Empty feefrac
    util::FeeFrac empty;
    BOOST_CHECK_EQUAL(empty.EvaluateFeeUp(100), 0);
    BOOST_CHECK_EQUAL(empty.EvaluateFeeDown(100), 0);
}

BOOST_AUTO_TEST_CASE(feefrac_overflow_safety)
{
    // Test with large values that could cause overflow
    // Max int64_t is ~9.2e18, max int32_t is ~2.1e9
    // Cross-multiplication could overflow: fee * size

    int64_t largeFee = 1000000000000LL;  // 1 trillion
    int32_t largeSize = 1000000;          // 1 million

    util::FeeFrac large{largeFee, largeSize};

    // Should handle comparison without overflow (uses __int128 when available)
    util::FeeFrac small{100, 100};

    // Large feerate (1e6 sat/byte) vs small (1 sat/byte)
    BOOST_CHECK(large >> small);
    BOOST_CHECK(small << large);

    // Arithmetic should work
    util::FeeFrac doubled = large + large;
    BOOST_CHECK_EQUAL(doubled.fee, largeFee * 2);
    BOOST_CHECK_EQUAL(doubled.size, largeSize * 2);

    // EvaluateFee with large values
    // 1 trillion / 1 million = 1 million per unit
    BOOST_CHECK_EQUAL(large.EvaluateFeeDown(1), 1000000);
    BOOST_CHECK_EQUAL(large.EvaluateFeeUp(1), 1000000);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Overflow Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(overflow_tests)

BOOST_AUTO_TEST_CASE(overflow_add_safe)
{
    // No overflow cases
    int64_t result;

    BOOST_CHECK(!util::AddOverflow(int64_t{100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, 300);

    BOOST_CHECK(!util::AddOverflow(int64_t{-100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, 100);

    BOOST_CHECK(!util::AddOverflow(int64_t{-100}, int64_t{-200}, &result));
    BOOST_CHECK_EQUAL(result, -300);

    // Unsigned
    uint64_t uresult;
    BOOST_CHECK(!util::AddOverflow(uint64_t{100}, uint64_t{200}, &uresult));
    BOOST_CHECK_EQUAL(uresult, 300);
}

BOOST_AUTO_TEST_CASE(overflow_add_overflow)
{
    int64_t result;

    // Positive overflow
    BOOST_CHECK(util::AddOverflow(std::numeric_limits<int64_t>::max(), int64_t{1}, &result));

    // Negative overflow
    BOOST_CHECK(util::AddOverflow(std::numeric_limits<int64_t>::min(), int64_t{-1}, &result));

    // Unsigned overflow
    uint64_t uresult;
    BOOST_CHECK(util::AddOverflow(std::numeric_limits<uint64_t>::max(), uint64_t{1}, &uresult));
}

BOOST_AUTO_TEST_CASE(overflow_sub_safe)
{
    int64_t result;

    BOOST_CHECK(!util::SubOverflow(int64_t{200}, int64_t{100}, &result));
    BOOST_CHECK_EQUAL(result, 100);

    BOOST_CHECK(!util::SubOverflow(int64_t{-100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, -300);

    BOOST_CHECK(!util::SubOverflow(int64_t{100}, int64_t{-200}, &result));
    BOOST_CHECK_EQUAL(result, 300);

    // Unsigned
    uint64_t uresult;
    BOOST_CHECK(!util::SubOverflow(uint64_t{200}, uint64_t{100}, &uresult));
    BOOST_CHECK_EQUAL(uresult, 100);
}

BOOST_AUTO_TEST_CASE(overflow_sub_underflow)
{
    int64_t result;

    // Positive overflow (subtracting negative)
    BOOST_CHECK(util::SubOverflow(std::numeric_limits<int64_t>::max(), int64_t{-1}, &result));

    // Negative overflow (subtracting positive from min)
    BOOST_CHECK(util::SubOverflow(std::numeric_limits<int64_t>::min(), int64_t{1}, &result));

    // Unsigned underflow
    uint64_t uresult;
    BOOST_CHECK(util::SubOverflow(uint64_t{0}, uint64_t{1}, &uresult));
    BOOST_CHECK(util::SubOverflow(uint64_t{100}, uint64_t{200}, &uresult));
}

BOOST_AUTO_TEST_CASE(overflow_mul_safe)
{
    int64_t result;

    BOOST_CHECK(!util::MulOverflow(int64_t{100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, 20000);

    BOOST_CHECK(!util::MulOverflow(int64_t{-100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, -20000);

    BOOST_CHECK(!util::MulOverflow(int64_t{-100}, int64_t{-200}, &result));
    BOOST_CHECK_EQUAL(result, 20000);

    // Zero multiplication
    BOOST_CHECK(!util::MulOverflow(int64_t{0}, std::numeric_limits<int64_t>::max(), &result));
    BOOST_CHECK_EQUAL(result, 0);

    // Multiply by 1
    BOOST_CHECK(!util::MulOverflow(std::numeric_limits<int64_t>::max(), int64_t{1}, &result));
    BOOST_CHECK_EQUAL(result, std::numeric_limits<int64_t>::max());

    // Unsigned
    uint64_t uresult;
    BOOST_CHECK(!util::MulOverflow(uint64_t{100}, uint64_t{200}, &uresult));
    BOOST_CHECK_EQUAL(uresult, 20000);
}

BOOST_AUTO_TEST_CASE(overflow_mul_overflow)
{
    int64_t result;

    // Large positive * positive
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::max(), int64_t{2}, &result));

    // Large positive * negative
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::max(), int64_t{-2}, &result));

    // min * -1 (special case: min cannot be negated)
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::min(), int64_t{-1}, &result));

    // min * 2
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::min(), int64_t{2}, &result));

    // Unsigned overflow
    uint64_t uresult;
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<uint64_t>::max(), uint64_t{2}, &uresult));
}

BOOST_AUTO_TEST_CASE(checked_operations)
{
    // CheckedAdd
    auto addResult = util::CheckedAdd(int64_t{100}, int64_t{200});
    BOOST_CHECK(addResult.has_value());
    BOOST_CHECK_EQUAL(*addResult, 300);

    auto addOverflow = util::CheckedAdd(std::numeric_limits<int64_t>::max(), int64_t{1});
    BOOST_CHECK(!addOverflow.has_value());

    // CheckedSub
    auto subResult = util::CheckedSub(int64_t{200}, int64_t{100});
    BOOST_CHECK(subResult.has_value());
    BOOST_CHECK_EQUAL(*subResult, 100);

    auto subOverflow = util::CheckedSub(std::numeric_limits<int64_t>::min(), int64_t{1});
    BOOST_CHECK(!subOverflow.has_value());

    // CheckedMul
    auto mulResult = util::CheckedMul(int64_t{100}, int64_t{200});
    BOOST_CHECK(mulResult.has_value());
    BOOST_CHECK_EQUAL(*mulResult, 20000);

    auto mulOverflow = util::CheckedMul(std::numeric_limits<int64_t>::max(), int64_t{2});
    BOOST_CHECK(!mulOverflow.has_value());
}

BOOST_AUTO_TEST_CASE(saturating_operations)
{
    // SaturatingAdd - signed
    BOOST_CHECK_EQUAL(util::SaturatingAdd(int64_t{100}, int64_t{200}), 300);
    BOOST_CHECK_EQUAL(util::SaturatingAdd(std::numeric_limits<int64_t>::max(), int64_t{1}),
                      std::numeric_limits<int64_t>::max());
    BOOST_CHECK_EQUAL(util::SaturatingAdd(std::numeric_limits<int64_t>::min(), int64_t{-1}),
                      std::numeric_limits<int64_t>::min());

    // SaturatingAdd - unsigned
    BOOST_CHECK_EQUAL(util::SaturatingAdd(uint64_t{100}, uint64_t{200}), uint64_t{300});
    BOOST_CHECK_EQUAL(util::SaturatingAdd(std::numeric_limits<uint64_t>::max(), uint64_t{1}),
                      std::numeric_limits<uint64_t>::max());

    // SaturatingSub - signed
    BOOST_CHECK_EQUAL(util::SaturatingSub(int64_t{200}, int64_t{100}), 100);
    BOOST_CHECK_EQUAL(util::SaturatingSub(std::numeric_limits<int64_t>::min(), int64_t{1}),
                      std::numeric_limits<int64_t>::min());
    BOOST_CHECK_EQUAL(util::SaturatingSub(std::numeric_limits<int64_t>::max(), int64_t{-1}),
                      std::numeric_limits<int64_t>::max());

    // SaturatingSub - unsigned (saturates to 0)
    BOOST_CHECK_EQUAL(util::SaturatingSub(uint64_t{200}, uint64_t{100}), uint64_t{100});
    BOOST_CHECK_EQUAL(util::SaturatingSub(uint64_t{0}, uint64_t{1}), uint64_t{0});
    BOOST_CHECK_EQUAL(util::SaturatingSub(uint64_t{100}, uint64_t{200}), uint64_t{0});

    // SaturatingMul - signed
    BOOST_CHECK_EQUAL(util::SaturatingMul(int64_t{100}, int64_t{200}), 20000);
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<int64_t>::max(), int64_t{2}),
                      std::numeric_limits<int64_t>::max());
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<int64_t>::max(), int64_t{-2}),
                      std::numeric_limits<int64_t>::min());
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<int64_t>::min(), int64_t{2}),
                      std::numeric_limits<int64_t>::min());

    // SaturatingMul - unsigned
    BOOST_CHECK_EQUAL(util::SaturatingMul(uint64_t{100}, uint64_t{200}), uint64_t{20000});
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<uint64_t>::max(), uint64_t{2}),
                      std::numeric_limits<uint64_t>::max());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// FastRange Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fastrange_tests)

BOOST_AUTO_TEST_CASE(fastrange32_basic)
{
    // Basic range mapping
    BOOST_CHECK_EQUAL(FastRange32(0, 100), 0);
    BOOST_CHECK_LT(FastRange32(UINT32_MAX, 100), 100);

    // Specific value checks
    // FastRange32(x, n) = (x * n) >> 32
    // When x = 2^31 (half of max), result should be approximately n/2
    uint32_t half = uint32_t{1} << 31;
    BOOST_CHECK_EQUAL(FastRange32(half, 100), 50);

    // Edge cases
    BOOST_CHECK_EQUAL(FastRange32(0, 1), 0);
    BOOST_CHECK_EQUAL(FastRange32(UINT32_MAX, 1), 0);  // Max input to range 1 = 0

    // Range of 2
    BOOST_CHECK_EQUAL(FastRange32(0, 2), 0);
    BOOST_CHECK_EQUAL(FastRange32(half, 2), 1);

    // Result is always less than n
    for (uint32_t n = 1; n <= 1000; ++n) {
        BOOST_CHECK_LT(FastRange32(UINT32_MAX, n), n);
    }
}

BOOST_AUTO_TEST_CASE(fastrange64_basic)
{
    // Basic range mapping
    BOOST_CHECK_EQUAL(FastRange64(0, 100), 0);
    BOOST_CHECK_LT(FastRange64(UINT64_MAX, 100), 100);

    // Half of max should map to approximately n/2
    uint64_t half = uint64_t{1} << 63;
    BOOST_CHECK_EQUAL(FastRange64(half, 100), 50);

    // Edge cases
    BOOST_CHECK_EQUAL(FastRange64(0, 1), 0);
    BOOST_CHECK_EQUAL(FastRange64(UINT64_MAX, 1), 0);

    // Result is always less than n
    for (uint64_t n = 1; n <= 1000; ++n) {
        BOOST_CHECK_LT(FastRange64(UINT64_MAX, n), n);
    }

    // Large range
    uint64_t largeRange = uint64_t{1} << 40;  // 1 trillion
    BOOST_CHECK_LT(FastRange64(UINT64_MAX, largeRange), largeRange);
    BOOST_CHECK_EQUAL(FastRange64(half, largeRange), largeRange / 2);
}

BOOST_AUTO_TEST_CASE(fastrange_distribution)
{
    // Verify reasonable distribution across buckets
    // Count how many inputs map to each bucket
    const uint32_t numBuckets = 10;
    std::vector<uint32_t> counts(numBuckets, 0);

    // Sample many evenly-spaced inputs
    const uint32_t numSamples = 100000;
    for (uint32_t i = 0; i < numSamples; ++i) {
        // Generate evenly spaced values across the 32-bit range
        uint32_t x = (static_cast<uint64_t>(i) * UINT32_MAX) / numSamples;
        uint32_t bucket = FastRange32(x, numBuckets);
        BOOST_REQUIRE(bucket < numBuckets);
        counts[bucket]++;
    }

    // Each bucket should have approximately numSamples/numBuckets items
    // Allow 10% deviation
    uint32_t expected = numSamples / numBuckets;
    uint32_t tolerance = expected / 10;

    for (uint32_t i = 0; i < numBuckets; ++i) {
        BOOST_CHECK_MESSAGE(counts[i] >= expected - tolerance,
            "Bucket " << i << " has too few items: " << counts[i]);
        BOOST_CHECK_MESSAGE(counts[i] <= expected + tolerance,
            "Bucket " << i << " has too many items: " << counts[i]);
    }

    // Test FastRange32to64 basic functionality
    BOOST_CHECK_EQUAL(FastRange32to64(0, 100), 0);
    BOOST_CHECK_LT(FastRange32to64(UINT32_MAX, 100), 100);

    // Large 64-bit range with 32-bit input
    uint64_t largeRange = uint64_t{1} << 40;
    BOOST_CHECK_LT(FastRange32to64(UINT32_MAX, largeRange), largeRange);
}

BOOST_AUTO_TEST_SUITE_END()
