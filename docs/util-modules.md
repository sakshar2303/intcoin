# Utility Modules

This document describes the utility modules in `src/util/` that provide common functionality across the codebase.

## FeeFrac: Overflow-Safe Fee/Size Ratios

**Header:** `src/util/feefrac.h`
**Implementation:** `src/util/feefrac.cpp`

### Overview

`FeeFrac` represents a fee and size pair for computing feerates without division. This avoids precision loss and allows exact ordering of transactions by feerate.

### Key Features

- **Division-free comparison**: Uses cross-multiplication (`fee1 * size2` vs `fee2 * size1`)
- **128-bit arithmetic**: Uses `__int128` when available for overflow protection
- **Total ordering**: Empty (0,0) sorts last; ties broken by size (larger first)
- **Type-safe wrappers**: `FeePerVSize` and `FeePerWeight` prevent unit confusion

### Usage

```cpp
#include <util/feefrac.h>

// Create a feefrac
util::FeeFrac ff1(1000, 250);  // 1000 base units, 250 vbytes = 4 base/vB
util::FeeFrac ff2(2000, 400);  // 2000 base units, 400 vbytes = 5 base/vB

// Compare feerates (no division needed)
if (ff1 << ff2) {
    // ff1 has strictly lower feerate
}

// Total ordering comparison
if (ff1 < ff2) {
    // ff1 is "worse" (lower feerate, or same rate but smaller)
}

// Arithmetic
util::FeeFrac combined = ff1 + ff2;

// Fee evaluation at different size
int64_t feeAt100 = ff1.EvaluateFeeUp(100);   // ceil(1000 * 100 / 250)
int64_t feeAt100Down = ff1.EvaluateFeeDown(100);  // floor(...)

// Type-safe units
util::FeePerVSize fpv(1000, 250);
util::FeePerWeight fpw(1000, 1000);
// fpv and fpw cannot be accidentally mixed
```

### Feerate Comparison Operators

| Operator | Meaning |
|----------|---------|
| `<<` | Strictly lower feerate (ignores size) |
| `>>` | Strictly higher feerate (ignores size) |
| `<` | Total ordering (feerate, then size) |
| `>` | Total ordering (inverse) |
| `==` | Exact equality (fee and size) |

### Chunk Diagram Comparison

```cpp
// Compare two fee diagrams for RBF evaluation
std::vector<util::FeeFrac> diagram1 = {{100, 100}, {200, 50}};
std::vector<util::FeeFrac> diagram2 = {{150, 100}, {150, 50}};
int result = util::CompareChunks(diagram1, diagram2);
// result > 0: diagram1 better
// result < 0: diagram2 better
// result == 0: equal or incomparable
```

---

## Result<T>: Unified Error Handling

**Header:** `src/util/result.h`

### Overview

`Result<T>` provides a monadic error handling type similar to Rust's `Result`. It holds either a success value of type `T` or an error message.

### Key Features

- **Move-only semantics**: Efficient, prevents accidental copies
- **std::optional-compatible API**: `has_value()`, `value()`, `operator*`, `operator->`
- **void specialization**: `Result<void>` for functions that only return errors
- **Helper functions**: `Ok()`, `Error<T>()`

### Usage

```cpp
#include <util/result.h>

// Function returning a result
util::Result<int> ParseAmount(const std::string& str) {
    if (str.empty()) {
        return util::Error<int>("Empty string");
    }
    try {
        return std::stoi(str);
    } catch (...) {
        return util::Error<int>("Invalid number format");
    }
}

// Using the result
auto result = ParseAmount("1000");
if (result) {
    int amount = *result;
    // Use amount...
} else {
    std::string error = ErrorString(result);
    // Handle error...
}

// Value with default
int amount = result.value_or(0);

// Void result for operations that can fail
util::Result<void> SaveToFile(const std::string& path) {
    if (/* error */) {
        return util::Error<void>("Write failed");
    }
    return util::Ok();
}
```

---

## Safe Arithmetic

**Header:** `src/util/overflow.h`

### Overview

Safe arithmetic functions that detect overflow instead of invoking undefined behavior.

### Functions

```cpp
#include <util/overflow.h>

// Addition with overflow detection
int64_t result;
if (util::AddOverflow(a, b, result)) {
    // Overflow occurred
}

// Subtraction with overflow detection
if (util::SubOverflow(a, b, result)) {
    // Overflow occurred
}

// Multiplication with overflow detection
if (util::MulOverflow(a, b, result)) {
    // Overflow occurred
}

// Saturating arithmetic (clamps to max/min on overflow)
int64_t sat = util::SaturatingAdd(a, b);
```

---

## FastRange: Division-Free Modulo

**Header:** `src/util/fastrange.h`

### Overview

Fast range reduction without division, useful for hash table indexing.

### Usage

```cpp
#include <util/fastrange.h>

// Map 32-bit value to range [0, range) without division
uint32_t hash = GetHash();
uint32_t index = util::FastRange32(hash, tableSize);

// 64-bit version
uint64_t hash64 = GetHash64();
uint64_t index64 = util::FastRange64(hash64, tableSize);
```

### Performance

FastRange uses multiplication and bit shifting instead of modulo:
- `FastRange32`: `(uint64_t(word) * range) >> 32`
- `FastRange64`: Uses 128-bit multiplication when available

This is approximately 5-10x faster than modulo on most architectures.

---

## Best Practices

1. **Use FeeFrac for feerate comparisons** - Avoid `fee / size` which loses precision
2. **Prefer Result<T> over exceptions** - Explicit error handling at API boundaries
3. **Use overflow-safe arithmetic** - For user-supplied or cumulative values
4. **Use FastRange for hash tables** - Significant performance improvement
