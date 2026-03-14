# Logging System

This document describes INTcoin's logging infrastructure.

## Overview

The logging system provides structured, filterable, and extensible logging with multiple output destinations (sinks).

## Features

- **Severity Levels**: TRACE, DEBUG, INFO, WARNING, ERROR, CRITICAL
- **Categories**: NET, MEMPOOL, VALIDATION, MINING, WALLET, RPC, SYNC, FORK, CONSENSUS, DB, LOCK, POW
- **Multiple Sinks**: Console, file, and custom callbacks
- **Filtering**: By level and category
- **Thread-safe**: Concurrent logging from multiple threads
- **Printf-style formatting**: Familiar format strings

## Quick Start

```cpp
#include <util/logging.h>

// Initialize (usually at startup)
logging::GetLogger().Initialize(
    logging::Level::INFO,       // Minimum level
    logging::Category::ALL      // Enabled categories
);

// Log messages
logging::GetLogger().Info(logging::Category::NET, __FILE__, "Connected to peer");
logging::GetLogger().Warning(logging::Category::FORK, __FILE__, "Reorg detected");

// Or use convenience macros
LOG_INFO(logging::Category::NET, "Message");
LogFork(logging::Level::WARNING, "Reorg depth: " + std::to_string(depth));

// Shutdown
logging::GetLogger().Shutdown();
```

## Log Levels

| Level | Use Case |
|-------|----------|
| TRACE | Detailed tracing, disabled in release |
| DEBUG | Debug information |
| INFO | General operational messages |
| WARNING | Warning conditions |
| ERROR | Error conditions |
| CRITICAL | Critical failures |

## Categories

| Category | Description |
|----------|-------------|
| NET | Network/P2P |
| MEMPOOL | Transaction mempool |
| VALIDATION | Block/tx validation |
| MINING | Mining operations |
| WALLET | Wallet operations |
| RPC | RPC requests |
| SYNC | Block synchronization |
| FORK | Fork protection/reorg |
| CONSENSUS | Consensus rules |
| DB | Database operations |
| LOCK | Lock acquisition |
| POW | Proof of work |
| ALL | All categories |

## Sinks

### Console Sink

Outputs to stderr with optional ANSI colors:

```cpp
auto console = std::make_shared<logging::ConsoleSink>();
console->SetColorEnabled(true);  // Enable colors
logging::GetLogger().AddSink(console);
```

### File Sink

Writes to a log file with rotation support:

```cpp
auto file = std::make_shared<logging::FileSink>("/var/log/intcoin.log");
logging::GetLogger().AddSink(file);

// Rotate when file exceeds 10MB
file->RotateIfNeeded(10 * 1024 * 1024);
```

### Callback Sink

Custom handling via callback:

```cpp
auto callback = std::make_shared<logging::CallbackSink>(
    [](const logging::LogEntry& entry) {
        // Send to monitoring system, etc.
        monitoring.Send(entry.message);
    }
);
logging::GetLogger().AddSink(callback);
```

## Filtering

### By Level

```cpp
logging::GetLogger().SetMinLevel(logging::Level::WARNING);
// Only WARNING, ERROR, CRITICAL will pass
```

### By Category

```cpp
// Enable only specific categories
logging::GetLogger().SetEnabledCategories(
    logging::Category::FORK | logging::Category::CONSENSUS
);

// Enable/disable individual categories
logging::GetLogger().EnableCategory(logging::Category::NET);
logging::GetLogger().DisableCategory(logging::Category::MEMPOOL);

// Check if enabled
if (logging::GetLogger().IsCategoryEnabled(logging::Category::FORK)) {
    // Category is enabled
}
```

## Message Formatting

### Printf-style

```cpp
std::string msg = logging::FormatLogMessage(
    "Block %d at height %d with %zu transactions",
    blockHash.GetHex().c_str(),
    height,
    txCount
);
logging::GetLogger().Info(logging::Category::VALIDATION, __FILE__, msg);
```

### Convenience Macros

```cpp
// Category-specific macros
LogFork(logging::Level::INFO, "Checkpoint added at " + std::to_string(height));
LogNet(logging::Level::DEBUG, "Peer disconnected: " + addr.ToString());
LogValidation(logging::Level::ERROR, "Invalid block: " + reason);
LogMining(logging::Level::INFO, "Block found: " + hash.GetHex());

// General macros
LOG_INFO(logging::Category::WALLET, "Transaction sent");
LOG_WARNING(logging::Category::DB, "Database compaction needed");
LOG_ERROR(logging::Category::RPC, "Request failed: " + error);
```

## Fork Protection Logging

The fork protection system uses structured logging:

```cpp
#define LogForkInfo(fmt, ...) \
    logging::GetLogger().Info(logging::Category::FORK, __FILE__, \
        logging::FormatLogMessage(fmt, ##__VA_ARGS__))

// Example output:
// 2026-03-14 10:30:45.123 [INFO] [FORK] Reorg completed - depth 3
// 2026-03-14 10:31:00.456 [WARN] [FORK] Deep reorg detected (depth 15, max 10)
```

## Log Entry Structure

```cpp
struct LogEntry {
    std::chrono::system_clock::time_point timestamp;
    Level level;
    Category category;
    std::string source;     // File:line
    std::string message;
};
```

## Output Format

Default format:
```
YYYY-MM-DD HH:MM:SS.mmm [LEVEL] [CATEGORY] message
```

Example:
```
2026-03-14 10:30:45.123 [INFO] [FORK] Added checkpoint at height 50000
2026-03-14 10:30:45.456 [WARN] [CONSENSUS] Block timestamp in future
2026-03-14 10:30:45.789 [ERROR] [NET] Connection refused: 192.168.1.1
```

## Thread Safety

The logging system is thread-safe:
- Sink operations are serialized per sink
- Log count is atomic
- Level/category checks are lock-free

## Statistics

```cpp
uint64_t count = logging::GetLogger().GetLogCount();
```

## Best Practices

1. **Choose appropriate levels**: Use INFO for normal operations, WARNING for concerning conditions, ERROR for failures
2. **Be specific with categories**: Helps with filtering in production
3. **Include context**: Add relevant IDs, hashes, heights
4. **Avoid hot-path logging**: TRACE/DEBUG should be disabled in production
5. **Rotate log files**: Prevent disk space exhaustion
6. **Flush before exit**: Call `Shutdown()` to ensure all logs are written

## Configuration

At startup:

```cpp
// Production configuration
logging::GetLogger().Initialize(logging::Level::INFO, logging::Category::ALL);
logging::GetLogger().ClearSinks();
logging::GetLogger().AddSink(std::make_shared<logging::FileSink>(logPath));

// Development configuration
logging::GetLogger().Initialize(logging::Level::DEBUG, logging::Category::ALL);
// Console sink is added by default
```

## Performance

- Log calls below minimum level: ~10ns (level check only)
- Log calls with disabled category: ~10ns (category check only)
- Full log with file sink: ~1μs
- Full log with console sink: ~5μs (I/O bound)
