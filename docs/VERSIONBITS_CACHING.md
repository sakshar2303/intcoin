# Version Bits Caching System

This document describes the optimized caching system for BIP 9 version bits state queries.

## Overview

The version bits caching system provides O(1) state lookups for recent blocks by maintaining a two-level cache:

1. **Period Boundary Cache**: Stores deployment states at period boundaries (every 2016 blocks by default)
2. **Tip Cache**: Stores states for recently queried blocks

## Problem

Without caching, every state query requires walking from genesis to the current height, checking each period boundary. For a chain at height 1,000,000 with 2016-block periods, this means evaluating ~496 period boundaries per query.

## Solution

### Two-Level Cache Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                      Tip Cache                               │
│   (block_hash, deployment) → state                          │
│   Fast lookups for recent blocks                            │
└─────────────────────────────────────────────────────────────┘
                              ↓ cache miss
┌─────────────────────────────────────────────────────────────┐
│                  Period Boundary Cache                       │
│   (period_start_height, deployment) → state                 │
│   States at period boundaries                               │
└─────────────────────────────────────────────────────────────┘
                              ↓ cache miss
┌─────────────────────────────────────────────────────────────┐
│              Forward Computation                            │
│   From nearest cached period to current height              │
└─────────────────────────────────────────────────────────────┘
```

### Lookup Algorithm

1. Check tip cache for exact block match
2. If miss, find nearest cached period boundary
3. Compute forward from cached state to current period
4. Cache intermediate period boundaries and final state

## API

### Getting State

```cpp
DeploymentState state = VersionBitsState::GetState(
    pindexPrev,      // Block before target
    params,          // Consensus parameters
    deployment,      // Which deployment to check
    chainState       // Chain traversal interface
);
```

### Cache Management

```cpp
// Clear all cache entries
VersionBitsState::ClearCache();

// Invalidate entries above height (for reorg handling)
VersionBitsState::InvalidateCacheAboveHeight(height);

// Get cache statistics
auto stats = VersionBitsState::GetCacheStats();
// stats.period_cache_size
// stats.tip_cache_size
// stats.cache_hits
// stats.cache_misses
```

## Cache Statistics

Monitor cache performance:

```cpp
auto stats = VersionBitsState::GetCacheStats();
double hit_rate = static_cast<double>(stats.cache_hits) /
                  (stats.cache_hits + stats.cache_misses);
```

## Reorg Handling

When a reorganization occurs, cached states above the reorg height become invalid:

```cpp
// On reorg to height N
VersionBitsState::InvalidateCacheAboveHeight(N);
```

This:
- Clears the tip cache entirely (block hashes change)
- Removes period cache entries above the reorg height
- Preserves valid entries below the reorg point

## Performance

| Operation | Without Caching | With Caching |
|-----------|-----------------|--------------|
| First query at height 1M | O(500 periods) | O(500 periods) |
| Second query same block | O(500 periods) | O(1) |
| Query at height 1M+100 | O(500 periods) | O(1) |
| Query after reorg | O(500 periods) | O(reorg_depth / period) |

## Memory Usage

- Tip cache: ~100 bytes per entry (hash + deployment + state)
- Period cache: ~20 bytes per entry (height + deployment + state)
- Typical usage: <1MB for mature chain with few deployments

## Implementation Details

### Period Boundary Cache Key

```cpp
std::pair<int32_t, DeploymentPos>  // (period_start_height, deployment)
```

### Tip Cache Key

```cpp
std::pair<uint256, DeploymentPos>  // (block_hash, deployment)
```

### Cache Population

The cache is populated lazily on queries. Period boundaries are cached as they are computed during forward traversal.

## Thread Safety

The cache uses static storage with no explicit synchronization. For thread safety in multi-threaded environments, external locking should be applied or the cache should be made thread-local.

## Special Cases

### Always/Never Active Deployments

Deployments with `ALWAYS_ACTIVE` or `NEVER_ACTIVE` start times bypass the cache entirely:

```cpp
if (deployment.nStartTime == BIP9::ALWAYS_ACTIVE) {
    return DeploymentState::ACTIVE;  // No cache lookup
}
```

### Genesis Block

Queries with `pindexPrev == nullptr` return `DEFINED` immediately.

## Configuration

The cache has no configuration parameters. It automatically manages its size based on chain activity.

## Diagnostics

Log cache statistics periodically:

```cpp
auto stats = VersionBitsState::GetCacheStats();
LogInfo("VersionBits cache: %zu periods, %zu tips, %.1f%% hit rate",
        stats.period_cache_size,
        stats.tip_cache_size,
        100.0 * stats.cache_hits / (stats.cache_hits + stats.cache_misses + 1));
```
