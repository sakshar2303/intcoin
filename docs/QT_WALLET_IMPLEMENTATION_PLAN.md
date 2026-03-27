# INTcoin Qt Wallet - Complete Implementation Plan

## Executive Summary

This document outlines the complete implementation plan for the INTcoin Qt wallet, transforming it from a basic embedded node wallet into a full-featured application supporting both standalone and RPC modes.

**Current State:** Basic embedded full node with balance display and address generation only.

**Target State:** Full-featured wallet with send/receive, mining, RPC mode, comprehensive debugging, and all standard cryptocurrency wallet features.

---

## Table of Contents

1. [Phase 1: Core Security & Functionality](#phase-1-core-security--functionality)
2. [Phase 2: User Experience](#phase-2-user-experience)
3. [Phase 3: Advanced Features](#phase-3-advanced-features)
4. [Phase 4: Safety & Polish](#phase-4-safety--polish)
5. [Phase 5: User-Friendly Debugging](#phase-5-user-friendly-debugging)
6. [Supporting Work](#supporting-work)
7. [Implementation Timeline](#implementation-timeline)

---

## Phase 1: Core Security & Functionality

### 1.1 Wallet Encryption/Password Protection

**Goal:** Secure wallet with encryption and password-based unlocking.

**New Files:**
```
src/qt/dialogs/
├── encryptwalletdialog.h/.cpp      # Initial encryption setup
├── changepassphrasedialog.h/.cpp   # Change password
└── unlockdialog.h/.cpp             # Unlock for operations

src/qt/widgets/
└── encryptionstatusindicator.h/.cpp # Lock icon in status bar
```

**Modify:**
- `mainwindow.h/.cpp` - Add Settings → Encrypt Wallet, lock/unlock menu items
- `walletwidget.h/.cpp` - Disable send when locked

**Backend APIs:**
- `WalletManager::Encrypt(passphrase)` → `bool`
- `WalletManager::Unlock(passphrase, timeout)` → `bool`
- `WalletManager::Lock()` → `void`
- `WalletManager::IsLocked()` → `bool`
- `WalletManager::ChangePassphrase(old, new)` → `bool`

**Debug Logging:**
```cpp
LOG_INFO(Category::WALLET, "Wallet encryption initiated");
LOG_DEBUG(Category::WALLET, "Wallet unlock attempt");
LOG_WARNING(Category::WALLET, "Wallet unlock failed - incorrect passphrase");
LOG_INFO(Category::WALLET, "Wallet locked by user request");
```

**User-Facing Errors:**
| Error | User Message |
|-------|--------------|
| Wrong password | "Incorrect passphrase. Please try again." |
| Already encrypted | "Wallet is already encrypted." |
| Encryption failed | "Failed to encrypt wallet. Please check disk space and try again." |

**Complexity:** M

---

### 1.2 Send Tab with Transaction Builder

**Goal:** Full transaction sending capability with fee estimation.

**New Files:**
```
src/qt/pages/
└── sendpage.h/.cpp                 # Main send page

src/qt/widgets/
├── sendcoinsentry.h/.cpp           # Single recipient row
└── feeestimationwidget.h/.cpp      # Fee slider with estimates

src/qt/dialogs/
└── confirmsendcoinsdialog.h/.cpp   # Confirmation before broadcast

src/qt/models/
└── sendcoinsrecipient.h            # Recipient data structure
```

**Modify:**
- `mainwindow.cpp` - Add "Send" tab
- `guiutil.h/.cpp` - Implement `ParseINTcoinURI()`

**Backend APIs:**
- `WalletManager::CreateTransaction(recipients, feeRate)` → `CTransaction`
- `WalletManager::SignTransaction(tx)` → `bool`
- `WalletManager::GetBalance()` → `Balance`
- `WalletManager::ListUnspent()` → `vector<UTXO>`
- `Mempool::EstimateFee(confirmTarget)` → `CFeeRate`
- `Node::AcceptAndRelayTransaction(tx)` → `bool`

**Debug Logging:**
```cpp
LOG_INFO(Category::WALLET, FormatLogMessage("Creating transaction: %d recipients, total=%s INT",
    recipients.size(), FormatAmount(total)));
LOG_DEBUG(Category::WALLET, FormatLogMessage("Selected %d UTXOs, total input=%s",
    inputs.size(), FormatAmount(inputTotal)));
LOG_INFO(Category::WALLET, FormatLogMessage("Transaction signed: txid=%s", txid.ToString()));
LOG_INFO(Category::NET, FormatLogMessage("Broadcasting transaction: txid=%s", txid.ToString()));
LOG_ERROR(Category::WALLET, FormatLogMessage("Transaction creation failed: %s", error));
```

**User-Facing Errors:**
| Error | User Message |
|-------|--------------|
| Insufficient funds | "Insufficient funds. Available: X INT, Required: Y INT (including fee)" |
| Invalid address | "Invalid recipient address. Please check and try again." |
| Fee too low | "Fee rate too low. Minimum: X sat/vB" |
| Wallet locked | "Wallet is locked. Please unlock to send transactions." |
| Broadcast failed | "Failed to broadcast transaction. Please check your network connection." |

**Complexity:** L

---

### 1.3 Transaction History Table

**Goal:** Paginated, filterable transaction history with details view.

**New Files:**
```
src/qt/pages/
└── historypage.h/.cpp              # Transaction list page

src/qt/models/
└── transactiontablemodel.h/.cpp    # Qt model for transactions

src/qt/dialogs/
└── transactiondetailsdialog.h/.cpp # Detailed tx view

src/qt/widgets/
└── transactionfilterwidget.h/.cpp  # Date/type/amount filters
```

**Modify:**
- `mainwindow.cpp` - Add "Transactions" tab
- `guiconstants.h` - Add transaction status colors

**Backend APIs:**
- `WalletManager::ListTransactions(from, count)` → `vector<WalletTx>`
- `WalletManager::GetTransaction(txid)` → `WalletTx`
- `WalletManager::AbandonTransaction(txid)` → `bool`
- `WalletManager::SetTransactionCallback(cb)` - Real-time updates

**Table Columns:**
| Column | Description |
|--------|-------------|
| Status | Icon (pending/confirmed/abandoned) |
| Date | Timestamp |
| Type | Send/Receive/Coinbase |
| Address | To/From address |
| Amount | +/- with color |
| Confirmations | Number or "Pending" |

**Debug Logging:**
```cpp
LOG_DEBUG(Category::WALLET, FormatLogMessage("Loading transactions: offset=%d, count=%d", from, count));
LOG_INFO(Category::WALLET, FormatLogMessage("New transaction detected: txid=%s, type=%s, amount=%s",
    txid.ToString(), TypeToString(type), FormatAmount(amount)));
LOG_DEBUG(Category::WALLET, FormatLogMessage("Transaction %s confirmed at height %d",
    txid.ToString(), height));
```

**Complexity:** L

---

### 1.4 NAT Traversal (PCP/UPnP) Integration

**Goal:** Automatic port mapping for inbound connections.

**New Files:**
```
src/qt/widgets/
└── natstatuswidget.h/.cpp          # NAT status indicator

src/qt/dialogs/
└── natconfigdialog.h/.cpp          # NAT settings
```

**Modify:**
- `mainwindow.cpp` - Add NAT indicator to status bar
- `debugwindow.cpp` - Add NAT info to Network tab
- `src/node/node.h` - Add `enablePCP` to NodeConfig
- `src/node/node.cpp` - Initialize PCP in node startup

**New RPC Commands:**
```cpp
// src/rpc/net.cpp
JSONValue getnatinfo(const JSONRPCRequest& request);
JSONValue addportmapping(const JSONRPCRequest& request);
JSONValue removeportmapping(const JSONRPCRequest& request);
```

**Debug Logging:**
```cpp
LOG_INFO(Category::NET, "Initializing NAT traversal (PCP/NAT-PMP)");
LOG_DEBUG(Category::NET, FormatLogMessage("Discovered gateway: %s", gateway.ToString()));
LOG_INFO(Category::NET, FormatLogMessage("Port mapping successful: external=%s:%d, lifetime=%ds",
    externalIP.ToString(), externalPort, lifetime));
LOG_WARNING(Category::NET, FormatLogMessage("Port mapping failed: %s", PCPErrorToString(error)));
LOG_INFO(Category::NET, FormatLogMessage("External IP discovered: %s", externalIP.ToString()));
```

**User-Facing Status:**
| Status | Display |
|--------|---------|
| Success | "Port mapped: [external IP]:[port]" with green indicator |
| Failed | "Port mapping unavailable" with yellow indicator |
| Disabled | "NAT traversal disabled" with gray indicator |

**Complexity:** M

---

## Phase 2: User Experience

### 2.1 Settings/Preferences Dialog

**Goal:** Comprehensive settings with categories.

**New Files:**
```
src/qt/dialogs/
└── settingsdialog.h/.cpp           # Main settings dialog

src/qt/settings/
├── generalsettingspage.h/.cpp      # Startup, language, notifications
├── networksettingspage.h/.cpp      # Proxy, connections, NAT
├── walletsettingspage.h/.cpp       # Fees, coin control defaults
└── displaysettingspage.h/.cpp      # Theme, units, decimals

src/qt/
└── optionsmodel.h/.cpp             # Settings model with persistence
```

**Modify:**
- `mainwindow.cpp` - Add Settings menu item
- `platformstyle.cpp` - Connect theme changes dynamically

**Settings Categories:**

**General:**
- Start on login (checkbox)
- Minimize to system tray (checkbox)
- Language selection (dropdown)
- Enable notifications (checkbox)

**Network:**
- Enable PCP/UPnP (checkbox)
- Max connections (spinbox, 1-125)
- Proxy settings (host:port, SOCKS5)
- Tor/I2P enable (checkbox)

**Wallet:**
- Default fee rate (slider)
- Enable coin control (checkbox)
- Spend unconfirmed change (checkbox)
- Enable RBF (checkbox)

**Display:**
- Theme (Light/Dark/System)
- Unit (INT/mINT/μINT)
- Decimal places (0-4)

**Debug Logging:**
```cpp
LOG_DEBUG(Category::WALLET, FormatLogMessage("Settings changed: %s = %s", key, value));
LOG_INFO(Category::NET, FormatLogMessage("Proxy configured: %s", proxyAddr));
```

**Complexity:** L

---

### 2.2 QR Code Integration

**Goal:** Wire existing QR code dialog into receive flow.

**Existing Files (no changes needed):**
- `qrcodedialog.h/.cpp` - Already functional
- `qrimagewidget.h/.cpp` - Already functional

**Modify:**
- `walletwidget.cpp` - Add "Show QR Code" button next to address
- `sendpage.cpp` - Add "Scan QR" button (optional camera integration)

**Debug Logging:**
```cpp
LOG_DEBUG(Category::WALLET, FormatLogMessage("QR code generated for address: %s", address));
```

**Complexity:** S

---

### 2.3 Address Book with Labels

**Goal:** Manage receiving and sending addresses with labels.

**New Files:**
```
src/qt/pages/
└── addressbookpage.h/.cpp          # Address book page

src/qt/models/
└── addresstablemodel.h/.cpp        # Qt table model

src/qt/dialogs/
└── editaddressdialog.h/.cpp        # Add/edit address
```

**Modify:**
- `mainwindow.cpp` - Add "Address Book" tab
- `sendpage.cpp` - Address picker from book

**Address Types:**
| Type | Purpose |
|------|---------|
| Receiving | Own addresses with labels |
| Sending | Contact addresses for quick send |
| Watch-only | Tracked addresses without keys |

**Backend APIs:**
- `WalletManager::SetAddressLabel(address, label)` → `bool`
- `WalletManager::GetAddressLabel(address)` → `string`
- `WalletManager::ListAddresses(type)` → `vector<AddressInfo>`

**Debug Logging:**
```cpp
LOG_INFO(Category::WALLET, FormatLogMessage("Address label updated: %s = '%s'", address, label));
LOG_DEBUG(Category::WALLET, FormatLogMessage("Loading %d addresses from wallet", count));
```

**Complexity:** M

---

### 2.4 Coin Control Dialog

**Goal:** Advanced UTXO selection for transactions.

**New Files:**
```
src/qt/dialogs/
└── coincontroldialog.h/.cpp        # Main coin control dialog

src/qt/models/
└── coincontrolmodel.h/.cpp         # Tree model for UTXOs

src/qt/widgets/
└── coincontroltreewidget.h/.cpp    # Custom tree widget
```

**Modify:**
- `sendpage.cpp` - Add "Coin Control" button (when enabled in settings)

**Features:**
- Tree view grouped by address
- Columns: Address, Label, Amount, Confirmations, Date
- Checkbox selection for spending
- Lock/unlock individual UTXOs
- Summary: Selected total, change, fee

**Backend APIs:**
- `WalletManager::ListUnspent()` → `vector<UTXO>`
- `WalletManager::LockCoin(outpoint)` → `void`
- `WalletManager::UnlockCoin(outpoint)` → `void`
- `WalletManager::ListLockedCoins()` → `vector<COutPoint>`

**Debug Logging:**
```cpp
LOG_DEBUG(Category::WALLET, FormatLogMessage("Coin control: selected %d UTXOs, total=%s",
    selected.size(), FormatAmount(total)));
LOG_INFO(Category::WALLET, FormatLogMessage("UTXO locked: %s:%d", txid.ToString(), vout));
```

**Complexity:** L

---

## Phase 3: Advanced Features

### 3.1 RPC Mode (Connect to External intcoind)

**Goal:** Allow wallet to operate via RPC to a remote daemon.

**New Files:**
```
src/qt/
├── nodeinterface.h                 # Abstract node interface
├── localnodeinterface.h/.cpp       # Embedded node implementation
├── remotenodeinterface.h/.cpp      # RPC-based implementation
└── rpcclient.h/.cpp                # JSON-RPC client

src/qt/dialogs/
└── rpcconnectiondialog.h/.cpp      # Connection settings
```

**Modify:**
- `main.cpp` - Implement `--rpc` flag
- `mainwindow.h/.cpp` - Use `INodeInterface` abstraction
- All pages - Use interface instead of direct `node::Node*`

**Architecture:**
```
INodeInterface (abstract)
├── GetBlockchainInfo() → BlockchainInfo
├── GetPeerInfo() → vector<PeerInfo>
├── GetWalletBalance() → Balance
├── SendTransaction(tx) → txid
├── GetTransaction(txid) → WalletTx
└── ... (all node operations)

LocalNodeInterface : INodeInterface
└── node::Node* m_node;  // Direct access

RemoteNodeInterface : INodeInterface
└── RpcClient* m_client;  // Via JSON-RPC
```

**RPC Client Features:**
- Cookie and password authentication
- Automatic reconnection with exponential backoff
- Request batching for efficiency
- Connection status indicator in UI

**Debug Logging:**
```cpp
LOG_INFO(Category::RPC, FormatLogMessage("RPC connecting to %s:%d", host, port));
LOG_DEBUG(Category::RPC, FormatLogMessage("RPC request: %s", method));
LOG_WARNING(Category::RPC, FormatLogMessage("RPC connection failed: %s", error));
LOG_INFO(Category::RPC, "RPC connection established");
```

**User-Facing Errors:**
| Error | User Message |
|-------|--------------|
| Connection refused | "Cannot connect to intcoind at [host]:[port]. Is it running?" |
| Auth failed | "Authentication failed. Check RPC credentials." |
| Timeout | "Request timed out. The server may be overloaded." |

**Complexity:** XL

---

### 3.2 Mining Tab with Controls

**Goal:** Integrated CPU mining with real-time statistics.

**New Files:**
```
src/qt/pages/
└── miningpage.h/.cpp               # Mining control page

src/qt/widgets/
├── hashratewidget.h/.cpp           # Real-time hashrate chart
└── miningstatuswidget.h/.cpp       # Mining status display
```

**Modify:**
- `mainwindow.cpp` - Add "Mining" tab
- `src/node/node.h` - Enable mining in embedded mode
- `src/qt/main.cpp` - Set `config.enableMining = true` when mining tab used

**New RPC Commands:**
```cpp
// src/rpc/mining.cpp
JSONValue startmining(const JSONRPCRequest& request);   // threads, address
JSONValue stopmining(const JSONRPCRequest& request);
JSONValue getminingstatus(const JSONRPCRequest& request);  // active, hashrate, blocks
```

**Mining Page Layout:**
```
┌─────────────────────────────────────────────────┐
│  Mining Status: [ACTIVE/INACTIVE]               │
├─────────────────────────────────────────────────┤
│  Mining Address: [dropdown of wallet addresses] │
│  Threads: [slider 1-16] Currently: 4            │
│                                                 │
│  [START MINING]  [STOP]                         │
├─────────────────────────────────────────────────┤
│  Hashrate: 125.4 H/s                            │
│  [========== hashrate chart ==========]         │
│                                                 │
│  Blocks Found: 3                                │
│  Last Block: 2 hours ago                        │
│  Network Difficulty: 1,234,567                  │
│  Network Hashrate: 45.2 KH/s                    │
└─────────────────────────────────────────────────┘
```

**Debug Logging:**
```cpp
LOG_INFO(Category::MINING, FormatLogMessage("Mining started: threads=%d, address=%s",
    threads, address));
LOG_DEBUG(Category::MINING, FormatLogMessage("Current hashrate: %.2f H/s", hashrate));
LOG_INFO(Category::MINING, FormatLogMessage("Block found! height=%d, hash=%s",
    height, hash.ToString()));
LOG_INFO(Category::MINING, "Mining stopped by user");
```

**Complexity:** L

---

### 3.3 Debug/RPC Console

**Goal:** Interactive RPC command console.

**New Files:**
```
src/qt/
└── rpcconsole.h/.cpp               # RPC console widget

src/qt/widgets/
└── commandlineedit.h/.cpp          # Command line with history
```

**Modify:**
- `debugwindow.cpp` - Add "Console" tab

**Features:**
- Command input with history (up/down arrows)
- Tab completion for command names
- Syntax highlighting for JSON output
- Clear button
- Copy output button
- Help on `command ?` suffix

**Console UI:**
```
┌─────────────────────────────────────────────────┐
│ > getblockchaininfo                             │
│ {                                               │
│   "chain": "main",                              │
│   "blocks": 12345,                              │
│   "headers": 12345,                             │
│   ...                                           │
│ }                                               │
│ > getpeerinfo                                   │
│ [...]                                           │
│                                                 │
├─────────────────────────────────────────────────┤
│ > [cursor]                          [Clear]     │
└─────────────────────────────────────────────────┘
```

**Debug Logging:**
```cpp
LOG_DEBUG(Category::RPC, FormatLogMessage("Console command: %s", command));
```

**Complexity:** M

---

### 3.4 Detailed Peer Table with Ban Management

**Goal:** Full peer information with connection management.

**New Files:**
```
src/qt/models/
└── peertablemodel.h/.cpp           # Peer table model

src/qt/dialogs/
├── peerdetailsdialog.h/.cpp        # Peer details view
└── banlistdialog.h/.cpp            # Ban list management
```

**Modify:**
- `debugwindow.cpp` - Replace simple peer count with full table

**Peer Table Columns:**
| Column | Description |
|--------|-------------|
| ID | Node ID |
| Address | IP:port |
| Direction | In/Out icon |
| Version | Protocol version |
| Subversion | User agent |
| Height | Best block |
| Ping | Latency (ms) |
| Sent/Recv | Bytes |
| Time | Connection duration |

**Context Menu Actions:**
- Disconnect peer
- Ban (1 hour / 24 hours / 1 week / Permanent)
- Copy address
- View details

**New RPC Command:**
```cpp
// src/rpc/net.cpp
JSONValue getpeerdetails(const JSONRPCRequest& request);  // Extended peer info
```

**Debug Logging:**
```cpp
LOG_DEBUG(Category::NET, FormatLogMessage("Peer table updated: %d peers", count));
LOG_INFO(Category::NET, FormatLogMessage("Peer disconnected by user: %s", address));
LOG_INFO(Category::NET, FormatLogMessage("Peer banned: %s, duration=%ds", address, duration));
```

**Complexity:** L

---

## Phase 4: Safety & Polish

### 4.1 Backup/Export Dialogs

**Goal:** Wallet backup and key export functionality.

**New Files:**
```
src/qt/dialogs/
├── backupwalletdialog.h/.cpp       # Backup wallet file
├── exportkeysdialog.h/.cpp         # Export private keys
└── exporttransactionsdialog.h/.cpp # Export tx history (CSV)
```

**Modify:**
- `mainwindow.cpp` - Add File menu items

**File Menu:**
- Backup Wallet... → Copy wallet.dat
- Export Private Keys... → Text file with keys
- Export Transactions... → CSV file

**Security Warnings:**
- "Your private keys will be visible. Keep this file secure!"
- "Anyone with this backup can spend your coins!"

**Debug Logging:**
```cpp
LOG_INFO(Category::WALLET, FormatLogMessage("Wallet backup created: %s", path));
LOG_WARNING(Category::WALLET, "Private keys exported - security sensitive operation");
LOG_INFO(Category::WALLET, FormatLogMessage("Exported %d transactions to CSV", count));
```

**Complexity:** M

---

### 4.2 Message Signing Dialogs

**Goal:** Sign and verify messages with addresses.

**New Files:**
```
src/qt/dialogs/
├── signmessagedialog.h/.cpp        # Sign message
└── verifymessagedialog.h/.cpp      # Verify signature
```

**Modify:**
- `mainwindow.cpp` - Add Tools menu

**Backend APIs:**
- `WalletManager::SignMessage(address, message)` → `signature`
- `WalletManager::VerifyMessage(address, signature, message)` → `bool`

**Debug Logging:**
```cpp
LOG_DEBUG(Category::WALLET, FormatLogMessage("Message signed with address: %s", address));
LOG_DEBUG(Category::WALLET, FormatLogMessage("Signature verification: %s", result ? "valid" : "invalid"));
```

**Complexity:** S

---

### 4.3 Notification System

**Goal:** Desktop notifications for wallet events.

**New Files:**
```
src/qt/
└── notificator.h/.cpp              # Cross-platform notifications
```

**Modify:**
- `mainwindow.cpp` - Connect wallet callbacks to notificator
- `optionsmodel.h/.cpp` - Add notification settings

**Events:**
- Incoming transaction received
- Transaction confirmed (configurable threshold)
- Sync completed
- Mining block found
- Wallet unlocked/locked

**Platform Implementation:**
```cpp
#ifdef Q_OS_MAC
    // NSUserNotification
#elif defined(Q_OS_WIN)
    // WinToast or system tray
#else
    // libnotify or Qt system tray fallback
#endif
```

**Debug Logging:**
```cpp
LOG_DEBUG(Category::WALLET, FormatLogMessage("Notification sent: %s", title));
```

**Complexity:** M

---

### 4.4 Theme Completion

**Goal:** Complete light/dark theme support.

**New Files:**
```
src/qt/res/themes/
├── light.qss                       # Light theme (enhance existing)
└── dark.qss                        # Dark theme (enhance existing)
```

**Modify:**
- `platformstyle.cpp` - Dynamic theme generation
- `guiconstants.h` - Complete color palette for both themes
- `displaysettingspage.cpp` - Theme selector

**Theme Variables:**
```cpp
// guiconstants.h
namespace Colors {
    // Light theme
    namespace Light {
        constexpr QColor Background("#ffffff");
        constexpr QColor Text("#1a1a2e");
        constexpr QColor Primary("#6b4ce6");
        constexpr QColor Success("#10b981");
        constexpr QColor Warning("#f59e0b");
        constexpr QColor Error("#ef4444");
    }
    // Dark theme
    namespace Dark {
        constexpr QColor Background("#1a1a2e");
        constexpr QColor Text("#e4e4e7");
        // ...
    }
}
```

**Complexity:** M

---

## Phase 5: User-Friendly Debugging

### 5.1 Qt Logging Integration

**Goal:** Integrate Qt logging with INTcoin logging framework.

**New Files:**
```
src/qt/
└── qtloghandler.h/.cpp             # Qt message handler
```

**New Category:**
```cpp
// src/util/logging.h - Add to Category enum
QT = (1 << 12),   // Qt/GUI operations
```

**Implementation:**
```cpp
// qtloghandler.cpp
void QtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg) {
    logging::Level level;
    switch (type) {
        case QtDebugMsg:    level = logging::Level::DBG; break;
        case QtInfoMsg:     level = logging::Level::INFO; break;
        case QtWarningMsg:  level = logging::Level::WARNING; break;
        case QtCriticalMsg: level = logging::Level::ERR; break;
        case QtFatalMsg:    level = logging::Level::CRITICAL; break;
    }

    std::string source = FormatLogMessage("%s:%d", context.file, context.line);
    logging::GetLogger().Log(level, logging::Category::QT, source, msg.toStdString());
}

void InstallQtLogHandler() {
    qInstallMessageHandler(QtMessageHandler);
}
```

---

### 5.2 Debug Information Dialog

**Goal:** Collect diagnostic information for bug reports.

**New Files:**
```
src/qt/dialogs/
└── debuginfodialog.h/.cpp          # Diagnostic info collection
```

**Collected Information:**
```
=== INTcoin Debug Information ===
Generated: 2026-03-26 14:30:00 UTC

[System]
OS: macOS 15.3 (Darwin 25.3.0)
Qt Version: 6.6.0
Application: INTcoin Qt 1.0.0

[Node]
Mode: Embedded
Network: mainnet
Chain Height: 12345
Headers: 12345
Sync Progress: 100%
Best Block: 0x1234...abcd
Best Block Time: 2026-03-26 14:29:00

[Network]
Connections: 8 (In: 2, Out: 6)
Banned Peers: 0
NAT Status: Mapped (external: 1.2.3.4:2210)
Protocol Version: 70003

[Mempool]
Size: 234 transactions
Bytes: 156,234

[Wallet]
Encrypted: Yes
Locked: No
Addresses: 15
UTXOs: 42
Balance: 1234.5678 INT

[Recent Errors]
2026-03-26 14:25:00 [NET:WARNING] Peer timeout: 192.168.1.1:2210
2026-03-26 14:20:00 [WALLET:ERROR] Transaction broadcast failed: insufficient fee

[Configuration]
datadir: /Users/user/Library/Application Support/INTcoin
enablePCP: true
maxConnections: 125
```

**UI:**
- "Help → Debug Information" menu item
- Copy to Clipboard button
- Save to File button
- Auto-redact sensitive data (keys, seeds)

---

### 5.3 Error Reporting Dialog

**Goal:** User-friendly error display with reporting capability.

**New Files:**
```
src/qt/dialogs/
└── errorreportdialog.h/.cpp        # Error report dialog
```

**Features:**
- Shows user-friendly error message
- "Show Details" expandable section with technical info
- "Copy Report" button
- Link to GitHub issues
- Option to include debug info

**Error Report Format:**
```
=== Error Report ===
Time: 2026-03-26 14:30:00 UTC
Version: INTcoin Qt 1.0.0

Error: Transaction broadcast failed

Details:
- Error Code: TX_MEMPOOL_REJECT
- Reason: Fee rate too low
- Required: 1.0 sat/vB
- Provided: 0.5 sat/vB

Context:
- Transaction: 0xabcd...1234
- Amount: 10.0000 INT
- Recipients: 1

Stack:
qt/pages/sendpage.cpp:234 SendPage::onSendClicked()
wallet/walletmanager.cpp:567 WalletManager::SendTransaction()
mempool/mempool.cpp:123 Mempool::AcceptTransaction()
```

---

### 5.4 Log Viewer Enhancement

**Goal:** Enhanced log viewer in Debug Window.

**Modify:** `debugwindow.cpp`

**Features:**
- Category filter checkboxes (NET, WALLET, MINING, etc.)
- Level filter (Debug, Info, Warning, Error)
- Search/filter text box
- Auto-scroll toggle
- Export log button
- Clear with confirmation
- Color-coded by level
- Timestamp display options

**Log Viewer UI:**
```
┌─────────────────────────────────────────────────┐
│ Filter: [________] Level: [All ▼]               │
│ Categories: ☑NET ☑WALLET ☑MINING ☐RPC ☐SYNC    │
├─────────────────────────────────────────────────┤
│ 14:30:00 [NET:INFO] Connected to peer 1.2.3.4  │
│ 14:30:01 [WALLET:DEBUG] Balance updated        │
│ 14:30:05 [NET:WARNING] Peer timeout            │
│ 14:30:10 [MINING:INFO] Block found!            │
│                                                 │
├─────────────────────────────────────────────────┤
│ [Export] [Clear]              ☑ Auto-scroll    │
└─────────────────────────────────────────────────┘
```

---

### 5.5 Critical Debug Points

**All Qt files must include logging at these points:**

**Startup/Shutdown:**
```cpp
LOG_INFO(Category::QT, "Qt application starting");
LOG_INFO(Category::QT, FormatLogMessage("Data directory: %s", dataDir));
LOG_INFO(Category::QT, FormatLogMessage("Network: %s", network));
LOG_INFO(Category::QT, "Main window initialized");
LOG_INFO(Category::QT, "Qt application shutting down");
```

**User Actions:**
```cpp
LOG_DEBUG(Category::QT, "User clicked: Send button");
LOG_DEBUG(Category::QT, FormatLogMessage("User input: amount=%s", amount));
LOG_INFO(Category::QT, "User requested wallet backup");
```

**State Changes:**
```cpp
LOG_INFO(Category::WALLET, FormatLogMessage("Balance changed: %s → %s", old, new));
LOG_INFO(Category::NET, FormatLogMessage("Connection count: %d → %d", old, new));
LOG_INFO(Category::SYNC, FormatLogMessage("Sync progress: %.1f%%", progress * 100));
```

**Errors:**
```cpp
LOG_ERROR(Category::WALLET, FormatLogMessage("Send failed: %s", error));
LOG_ERROR(Category::NET, FormatLogMessage("Connection failed: %s", error));
LOG_ERROR(Category::QT, FormatLogMessage("UI error: %s", error));
```

---

### 5.6 Crash Handler

**Goal:** Capture crash information for debugging.

**New Files:**
```
src/qt/
└── crashhandler.h/.cpp             # Crash handler
```

**Features:**
- Catch unhandled exceptions
- Generate crash report with stack trace (where possible)
- Save to file before exit
- Show dialog on next startup if crash detected

**Crash Report:**
```
=== Crash Report ===
Time: 2026-03-26 14:30:00 UTC
Version: INTcoin Qt 1.0.0

Signal: SIGSEGV (11)
Address: 0x00007fff12345678

Stack Trace:
#0 0x00007fff12345678 in ???
#1 0x00000001abcdef00 in MainWindow::updateStatus()
#2 0x00000001abcdef10 in QTimer::timeout()
...

Last Log Entries:
14:29:59 [NET:INFO] Processing message from peer
14:29:59 [WALLET:DEBUG] Updating balance
14:30:00 [QT:DEBUG] Timer fired: updateStatus
```

---

## Supporting Work

### New RPC Commands Summary

| Command | Category | Description |
|---------|----------|-------------|
| `getnatinfo` | network | NAT mapping status and external IP |
| `addportmapping` | network | Manually add port mapping |
| `removeportmapping` | network | Remove port mapping |
| `startmining` | mining | Start mining with thread count |
| `stopmining` | mining | Stop mining |
| `getminingstatus` | mining | Current mining state and hashrate |
| `getpeerdetails` | network | Extended peer information |
| `encryptwallet` | wallet | Encrypt wallet with passphrase |
| `walletpassphrase` | wallet | Unlock wallet |
| `walletlock` | wallet | Lock wallet |
| `walletpassphrasechange` | wallet | Change wallet passphrase |

### CLI Enhancements

**File:** `src/intcoin-cli.cpp`

- Add `--stdin` for password input (no echo)
- Add `--format=json|text` output formatting
- Add progress indicators for long operations
- Color output for status indicators

### Documentation Updates

**New Files:**
| File | Content |
|------|---------|
| `docs/QT_WALLET_USER_GUIDE.md` | End-user guide with screenshots |
| `docs/QT_DEVELOPMENT.md` | Qt development guide for contributors |
| `docs/DEBUGGING.md` | Debug logging guide |
| `docs/api/rpc-nat.md` | NAT RPC commands |
| `docs/api/rpc-mining-control.md` | Mining control commands |

**Update Files:**
| File | Changes |
|------|---------|
| `docs/RPC.md` | Add all new RPC commands |
| `docs/QT_WALLET.md` | Complete feature documentation |
| `CLAUDE.md` | Add Qt patterns section |
| `README.md` | Update feature list |

### CLAUDE.md Updates

Add new section:

```markdown
## Qt Development Patterns

### File Organization
- Pages: `src/qt/pages/` - Full-page widgets (sendpage, historypage)
- Dialogs: `src/qt/dialogs/` - Modal dialogs
- Widgets: `src/qt/widgets/` - Reusable components
- Models: `src/qt/models/` - Qt data models
- Settings: `src/qt/settings/` - Settings pages

### Debug Logging in Qt
All Qt code must use the logging framework:
```cpp
#include <util/logging.h>

// Use QT category for GUI-specific logs
LOG_INFO(logging::Category::QT, "Widget initialized");
LOG_DEBUG(logging::Category::QT, FormatLogMessage("User input: %s", value));
LOG_ERROR(logging::Category::QT, FormatLogMessage("Operation failed: %s", error));

// Use appropriate category for domain operations
LOG_INFO(logging::Category::WALLET, "Transaction created");
LOG_INFO(logging::Category::NET, "Peer connected");
```

### Error Handling
Always show user-friendly errors:
```cpp
try {
    // operation
} catch (const std::exception& e) {
    LOG_ERROR(logging::Category::QT, FormatLogMessage("Operation failed: %s", e.what()));
    QMessageBox::critical(this, tr("Error"),
        tr("Could not complete operation.\n\nDetails: %1").arg(e.what()));
}
```

### Thread Safety
- Use `QtConcurrent::run()` for wallet operations
- Emit signals from callbacks to marshal to main thread
- Never block UI thread with network/disk operations
```

---

## Implementation Timeline

### Phase 1: Core (Weeks 1-6)
| Week | Tasks |
|------|-------|
| 1 | 1.1 Wallet Encryption dialogs |
| 2-3 | 1.2 Send tab, fee estimation |
| 3-4 | 1.3 Transaction history table |
| 4-5 | 1.4 NAT traversal integration |
| 6 | Testing, bug fixes |

### Phase 2: UX (Weeks 7-10)
| Week | Tasks |
|------|-------|
| 7 | 2.1 Settings dialog |
| 7 | 2.2 QR code wiring |
| 8-9 | 2.3 Address book |
| 9-10 | 2.4 Coin control |

### Phase 3: Advanced (Weeks 11-16)
| Week | Tasks |
|------|-------|
| 11-13 | 3.1 RPC mode (largest task) |
| 13-14 | 3.2 Mining tab |
| 14-15 | 3.3 RPC console |
| 15-16 | 3.4 Peer management |

### Phase 4: Polish (Weeks 17-19)
| Week | Tasks |
|------|-------|
| 17 | 4.1 Backup dialogs |
| 17 | 4.2 Message signing |
| 18 | 4.3 Notifications |
| 18-19 | 4.4 Theme completion |

### Phase 5: Debug (Throughout + Weeks 20-21)
| Week | Tasks |
|------|-------|
| All | 5.1 Logging integration (add as each feature built) |
| 20 | 5.2-5.3 Debug info & error dialogs |
| 20 | 5.4 Log viewer enhancement |
| 21 | 5.5-5.6 Crash handler, final testing |

### Documentation (Week 22)
- Complete all documentation
- Update CLAUDE.md
- Create user guide with screenshots

---

## Dependencies Graph

```
Phase 1
├── 1.1 Encryption (independent)
├── 1.2 Send ← depends on 1.1 (unlock)
├── 1.3 History (independent)
└── 1.4 NAT (independent)

Phase 2
├── 2.1 Settings (independent)
├── 2.2 QR (independent)
├── 2.3 Address Book ← integrates with 1.2
└── 2.4 Coin Control ← integrates with 1.2

Phase 3
├── 3.1 RPC Mode ← all other features use INodeInterface
├── 3.2 Mining ← needs 2.1 settings
├── 3.3 Console ← can use 3.1 RPC client
└── 3.4 Peers (independent)

Phase 4
├── 4.1 Backup ← needs 1.3 export
├── 4.2 Signing (independent)
├── 4.3 Notifications ← needs 2.1 settings
└── 4.4 Themes ← needs 2.1 settings

Phase 5
└── 5.* Debugging ← integrated throughout all phases
```

---

## File Count Summary

| Category | New Files | Modified Files |
|----------|-----------|----------------|
| Phase 1 | 12 | 6 |
| Phase 2 | 10 | 4 |
| Phase 3 | 12 | 8 |
| Phase 4 | 8 | 4 |
| Phase 5 | 4 | 3 |
| RPC | - | 3 |
| Docs | 5 | 4 |
| **Total** | **51** | **32** |

---

## Success Criteria

### Functional Requirements
- [ ] Wallet can run standalone without external intcoind
- [ ] Wallet can connect to external intcoind via RPC
- [ ] All standard wallet operations (send/receive) work
- [ ] Mining integrated and functional
- [ ] NAT traversal enables inbound connections
- [ ] Full debug logging throughout

### User Experience Requirements
- [ ] All error messages are user-friendly
- [ ] Debug information easily accessible
- [ ] Bug reports can be generated with one click
- [ ] Settings persist across restarts
- [ ] Theme switching works without restart

### Quality Requirements
- [ ] All operations have appropriate logging
- [ ] No UI freezes during operations
- [ ] Crash handler captures all unhandled errors
- [ ] Documentation complete and accurate
