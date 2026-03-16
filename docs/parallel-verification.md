# Parallel Verification

This document describes the `CCheckQueue` system for parallel script verification.

## CCheckQueue: Multi-Threaded Verification

**Header:** `src/script/checkqueue.h`

### Overview

`CCheckQueue<T>` provides a work-stealing queue for parallel verification of independent checks. It is primarily used for parallelizing signature verification during block validation.

### Architecture

```
                    +-----------------+
                    |  Main Thread    |
                    |  (coordinator)  |
                    +--------+--------+
                             |
              +--------------+--------------+
              |              |              |
        +-----v-----+  +-----v-----+  +-----v-----+
        | Worker 1  |  | Worker 2  |  | Worker N  |
        +-----------+  +-----------+  +-----------+
              |              |              |
              v              v              v
        [Check Queue with work-stealing]
```

### Key Components

1. **CCheckQueue<T>**: The main queue managing checks and worker threads
2. **CCheckQueueControl<T>**: RAII wrapper for managing a verification batch
3. **Check type T**: Must be callable with `bool operator()()` returning validity

### Usage

```cpp
#include <script/checkqueue.h>

// Define a check type
struct ScriptCheck {
    const CTransaction* tx;
    unsigned int nIn;
    unsigned int flags;
    
    bool operator()() const {
        // Verify signature for input nIn
        return VerifyScript(tx, nIn, flags);
    }
};

// Create and start the queue
script::CCheckQueue<ScriptCheck> queue;
queue.Start(4);  // 4 worker threads

// Process a block
{
    // RAII control object
    script::CCheckQueueControl<ScriptCheck> control(&queue);
    
    // Add checks for all transactions
    for (const auto& tx : block.vtx) {
        std::vector<ScriptCheck> checks;
        for (unsigned int i = 0; i < tx.vin.size(); i++) {
            checks.emplace_back(ScriptCheck{&tx, i, flags});
        }
        control.Add(std::move(checks));
    }
    
    // Wait for all checks to complete
    bool valid = control.Wait();
    if (!valid) {
        // At least one check failed
    }
}

// Shutdown
queue.Stop();
```

### Thread Safety

- **Queue operations**: Thread-safe via internal locking
- **Control object**: Single-threaded access only
- **Check execution**: Each check runs independently

### Work Stealing

Workers use a work-stealing approach:
1. Each worker has a local queue
2. When local queue is empty, steal from other workers
3. Minimizes contention and load imbalance

### Performance Considerations

```cpp
// Optimal batch size for adding checks
static constexpr size_t BATCH_SIZE = 128;

// Add checks in batches for better cache locality
std::vector<ScriptCheck> batch;
batch.reserve(BATCH_SIZE);
for (const auto& tx : block.vtx) {
    for (unsigned int i = 0; i < tx.vin.size(); i++) {
        batch.emplace_back(ScriptCheck{&tx, i, flags});
        if (batch.size() >= BATCH_SIZE) {
            control.Add(std::move(batch));
            batch.clear();
            batch.reserve(BATCH_SIZE);
        }
    }
}
if (!batch.empty()) {
    control.Add(std::move(batch));
}
```

### Error Handling

```cpp
// First failure stops all checks
script::CCheckQueueControl<ScriptCheck> control(&queue);
control.Add(checks);

if (!control.Wait()) {
    // A check failed - queue remembers failure state
    // All remaining checks may have been skipped
}

// Error is cleared for next control object
script::CCheckQueueControl<ScriptCheck> control2(&queue);
// Fresh start, previous error doesn't affect this batch
```

### Integration with Block Validation

```cpp
bool ValidateBlock(const CBlock& block, CCheckQueue<ScriptCheck>& scriptQueue) {
    CCheckQueueControl<ScriptCheck> control(&scriptQueue);
    
    CAmount totalFees = 0;
    
    for (size_t i = 1; i < block.vtx.size(); i++) {  // Skip coinbase
        const auto& tx = block.vtx[i];
        
        // Basic validation
        if (!CheckTransaction(tx)) {
            return false;
        }
        
        // Queue script checks for parallel verification
        std::vector<ScriptCheck> txChecks;
        for (unsigned int j = 0; j < tx.vin.size(); j++) {
            txChecks.emplace_back(ScriptCheck{&tx, j, SCRIPT_VERIFY_ALL});
        }
        control.Add(std::move(txChecks));
        
        totalFees += CalculateFees(tx);
    }
    
    // Coinbase validation
    if (!CheckCoinbase(block.vtx[0], totalFees)) {
        return false;
    }
    
    // Wait for all script checks
    return control.Wait();
}
```

### Configuration

```cpp
// Number of worker threads (default: hardware_concurrency - 1)
unsigned int nScriptCheckThreads = std::thread::hardware_concurrency() - 1;
if (nScriptCheckThreads < 1) nScriptCheckThreads = 1;

// Create queue with custom thread count
script::CCheckQueue<ScriptCheck> queue;
queue.Start(nScriptCheckThreads);
```

---

## Best Practices

1. **Use RAII control objects** - Ensures proper cleanup on exceptions
2. **Batch checks for efficiency** - Add multiple checks at once
3. **Match thread count to cores** - Leave 1-2 cores for main thread
4. **Handle failures gracefully** - Check `Wait()` return value
5. **Stop queue before destruction** - Call `Stop()` explicitly
