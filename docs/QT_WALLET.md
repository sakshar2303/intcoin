# INTcoin Qt Desktop Wallet

**Version**: 1.0.0
**Last Updated**: March 27, 2026

This document describes the INTcoin Qt desktop wallet features and usage.

---

## Overview

The INTcoin Qt wallet (`intcoin-qt`) is a **full-featured graphical wallet with an embedded full node**. Unlike many cryptocurrency wallets that require a separate daemon, intcoin-qt runs its own node internally with complete P2P networking, blockchain sync, and wallet management.

**Current Features:**
- Embedded full node with P2P networking
- Wallet creation/restore via BIP39 mnemonic
- Send transactions with fee estimation
- Transaction history with filtering and export
- Balance display (confirmed/pending/immature)
- Address generation and management
- Address book with receiving/sending addresses
- Wallet encryption with passphrase protection
- Debug window with node info and logging
- QR code generation for addresses
- NAT traversal status indicator with details dialog (PCP/NAT-PMP)
- Settings/preferences dialog (General, Network, Wallet, Display)
- Coin control for advanced UTXO selection
- Transaction details with raw transaction hex display

**Current Features (continued):**
- RPC Console in Debug Window
- Integrated mining controls with thread management
- Peer table with ban management
- Message signing and verification
- Wallet backup and private key export
- Transaction history CSV export
- Desktop notifications (cross-platform)
- RPC mode for connecting to external intcoind
- Debug information dialog for bug reports
- Error reporting dialog with GitHub integration
- Enhanced log viewer with filtering and export
- Crash handler with automatic report generation

**Planned Features:**
- RBF/CPFP fee bumping
- Lightning Network GUI integration

---

## Features

### Dynamic Fee Estimation

The wallet now includes intelligent fee estimation based on mempool analytics:

**Features:**
- Confirmation target selection (1 block to 144 blocks)
- Real-time fee rate updates from mempool
- Custom fee rate option with warnings
- Visual confidence indicators

**Usage:**
When sending a transaction, select your desired confirmation target:
- **Next Block**: Highest priority (~5 minutes)
- **6 Blocks**: Normal priority (~30 minutes)
- **1 Hour**: Lower fee (~12 blocks)
- **1 Day**: Economy (~144 blocks)

The wallet will automatically calculate the recommended fee rate based on current mempool conditions.

### Coin Control (UTXO Selection)

Manually select which unspent outputs to use in a transaction:

**Features:**
- Tree view of all wallet UTXOs
- Filter by address, label, or amount
- Sort by amount, confirmations, or date
- Lock/unlock UTXOs to prevent automatic selection
- Shows total selected amount vs. required amount

**Usage:**
1. Click "Select Inputs..." on the Send page
2. Check the boxes for UTXOs you want to use
3. Click "Use Selected Coins" to confirm

**When to use coin control:**
- Privacy: Avoid combining coins from different sources
- Fee optimization: Select larger UTXOs to reduce input count
- UTXO management: Consolidate dust outputs

### Fee Bumping (RBF)

Replace an unconfirmed transaction with a higher-fee version:

**Requirements:**
- Transaction must signal RBF (enabled by default)
- Transaction must be unconfirmed
- You must own the inputs

**Usage:**
1. Open Transaction Details for an unconfirmed transaction
2. Click "Bump Fee (RBF)"
3. Select new fee rate
4. Confirm the replacement

The original transaction will be invalidated and the new transaction broadcast.

### Fee Bumping (CPFP)

Child-Pays-For-Parent: Speed up confirmation by creating a high-fee child transaction:

**Requirements:**
- Transaction must have an unspent output to your wallet
- Sufficient balance in that output to cover child fee

**Usage:**
1. Open Transaction Details for an unconfirmed transaction
2. Click "Bump Fee (CPFP)"
3. Select target package fee rate
4. Confirm child transaction creation

The child transaction will be broadcast, incentivizing miners to include both parent and child.

**When to use CPFP vs RBF:**
- Use **RBF** when you sent the original transaction and it signals RBF
- Use **CPFP** when you received a stuck payment or the original doesn't signal RBF

### Encryption Status Indicator

A status bar widget showing wallet encryption state:

**States:**
| Icon | State | Description |
|------|-------|-------------|
| Open padlock (red) | Not Encrypted | Wallet private keys are unprotected |
| Closed padlock (green) | Locked | Wallet is encrypted and secure |
| Open padlock (yellow) | Unlocked | Wallet is unlocked for transactions |
| Pick (blue) | Mining Only | Unlocked for mining only |

**Actions:**
- Click when locked to unlock
- Click when unlocked to lock
- Hover for detailed tooltip

### NAT Status Indicator

A status bar widget showing NAT traversal (PCP/NAT-PMP) status:

**States:**
| Icon | Color | State | Description |
|------|-------|-------|-------------|
| Check mark | Green | Mapped | Port mapping successful, shows external IP:port |
| Warning | Yellow | Pending | NAT enabled but no active mappings |
| Cross | Gray | Disabled | NAT traversal is disabled |

**Click to View Details:**
Clicking the NAT status indicator shows a detailed dialog with:
- Current status (Active, Pending, or Disabled)
- External address and port (when mapped)
- Number of active mappings
- Troubleshooting information for failed mappings
- Protocol information (PCP/NAT-PMP)

**Benefits of NAT traversal:**
- Enables inbound peer connections
- Improves network connectivity
- Allows your node to serve blocks to others

**Requirements:**
- Router must support PCP (RFC 6887) or NAT-PMP (RFC 6886)
- PCP is preferred (IPv4/IPv6, more features)
- NAT-PMP is used as fallback (IPv4 only)

---

## Wallet Switcher

The wallet supports multiple wallets with quick switching:

**Features:**
- Dropdown selector for loaded wallets
- Balance preview on hover
- Quick actions (lock, close, info)
- Visual indicators for wallet state

**Usage:**
1. Use the wallet selector dropdown in the toolbar
2. Click wallet name to switch
3. Use menu button for additional actions

---

## Address Book

Manage receiving and sending addresses with labels:

**Address Types:**
| Type | Description |
|------|-------------|
| Receiving | Your own wallet addresses with optional labels |
| Sending | Contact addresses for quick send operations |

**Features:**
- Filter by address type (All, Receiving, Sending)
- Search by address or label
- Generate new receiving addresses
- Add contact (sending) addresses
- Edit labels on any address
- Delete contact addresses
- Copy address to clipboard
- Show QR code for any address
- Double-click to send to address

**Send Integration:**
When you double-click an address in the address book, the wallet automatically:
1. Switches to the Send tab
2. Fills in the recipient address and label
3. Sets focus for entering the amount

---

## Send Page

### Recipient Fields

| Field | Description |
|-------|-------------|
| Pay To | INTcoin address (int1...) |
| Label | Optional label saved to address book |
| Amount | Amount in INT to send |

### Fee Options

| Option | Description |
|--------|-------------|
| Recommended Fee | Dynamic estimation based on confirmation target |
| Custom Fee | Manual fee rate in int/vB |
| Request RBF | Allow replacing this transaction with higher fee |
| Subtract Fee | Deduct fee from amount (send exact remaining) |

---

## Receive Page

### Address Generation

- Generate new receiving addresses
- Show QR code for easy sharing
- Copy address to clipboard
- Add label for organization

### Payment Requests

Create detailed payment requests with:
- Amount
- Label/description
- Expiration date
- QR code containing full payment URI

---

## Transaction History

### Filtering

- Filter by type (Sent, Received, Mined)
- Search by address, label, or transaction ID
- Date range filtering

### Export

Export transaction history to CSV:
1. Apply desired filters
2. Click "Export"
3. Choose save location

### Transaction Details

Double-click any transaction for detailed view:
- Transaction ID (clickable to copy)
- Confirmation status
- Input/output breakdown
- Fee analysis
- Raw transaction hex (full hex-encoded transaction, copyable to clipboard)
- Fee bump options
- Abandon transaction option (for unconfirmed transactions)

---

## Settings

### Network

| Setting | Description |
|---------|-------------|
| Proxy | Configure Tor/I2P proxy |
| Network | Mainnet/Testnet selection |
| Peer connections | Maximum inbound/outbound |

### Wallet

| Setting | Description |
|---------|-------------|
| Spend unconfirmed | Allow spending unconfirmed change |
| Coin control | Enable manual UTXO selection |
| Enable RBF | Signal RBF by default on new transactions |

### Display

| Setting | Description |
|---------|-------------|
| Language | Interface language |
| Theme | Light/Dark mode |
| Decimal places | INT decimal display precision |

---

## Mining Tab

Integrated CPU mining controls with real-time statistics.

### Controls
- **Mining Address**: Select a wallet address for mining rewards
- **Threads**: Slider to control CPU thread count (1 to max available)
- **Start/Stop**: Begin or halt mining operations

### Statistics
- Real-time hashrate display
- Blocks found counter
- Network difficulty
- Network hashrate

---

## Message Signing

Sign and verify messages to prove address ownership.

### Sign Message (Tools > Sign Message)
1. Select a wallet address
2. Enter the message to sign
3. Click "Sign Message"
4. Copy the resulting signature

### Verify Message (Tools > Verify Message)
1. Enter the signer's address
2. Enter the original message
3. Paste the signature
4. Click "Verify Message"

Useful for proving ownership of addresses without sending transactions.

---

## Backup & Export

### Backup Wallet (File > Backup Wallet)
Creates a copy of your wallet.dat file.

**Important**: The backup contains all private keys. Store securely!

### Export Private Keys (File > Export Private Keys)
Exports all private keys as hex strings to a text file.

**Warning**: Anyone with this file can spend your coins. Use only for:
- Secure cold storage backup
- Migration to another wallet
- Emergency recovery

### Export Transactions (File > Export Transactions)
Exports transaction history to CSV format.

**Options:**
- Filter by transaction type (sent/received/mined)
- Filter by date range
- Includes: Date, Type, Address, Amount, Fee, Confirmations, TxID

---

## Peer Management

### Peer Table (Debug Window > Peers tab)
Shows all connected peers with detailed information:
- Node ID and address
- Direction (inbound/outbound)
- Network type (IPv4/IPv6/Tor/I2P)
- Sync height
- Ping latency
- Data transferred
- Connection time

### Context Menu Actions
- **View Details**: Full peer information dialog
- **Copy Address**: Copy peer address to clipboard
- **Disconnect**: Disconnect from peer
- **Ban**: Ban peer for 1 hour / 24 hours / 1 week / permanently

### Ban List (Debug Window > View Ban List)
Manage banned addresses:
- View all currently banned addresses
- Remove individual bans
- Clear all bans
- Add new bans manually

---

## Keyboard Shortcuts

| Shortcut | Action |
|----------|--------|
| Ctrl+N | New address |
| Ctrl+S | Send page |
| Ctrl+R | Receive page |
| Ctrl+T | Transactions page |
| Ctrl+L | Lock wallet |
| Ctrl+U | Unlock wallet |
| Ctrl+Q | Quit |
| F5 | Refresh |

---

## Troubleshooting

### Transaction Stuck

If a transaction is not confirming:

1. **Check mempool**: High-fee-rate environment may require higher fee
2. **Try RBF**: If transaction signals RBF, bump the fee
3. **Try CPFP**: If you received a stuck payment, use CPFP
4. **Wait**: Economy transactions may take 24+ hours

### Wallet Not Syncing

1. Check network connection
2. Verify peer connections in Network tab
3. Check debug log for errors
4. Try restarting the wallet

### Cannot Send Transaction

1. Check balance (including unconfirmed)
2. Verify address format
3. Check for locked UTXOs
4. Ensure wallet is unlocked (if encrypted)

---

## Architecture

The Qt wallet uses an embedded `node::Node` instance that provides full node functionality:

```
intcoin-qt
├── node::Node (embedded full node)
│   ├── P2P networking
│   ├── Blockchain sync
│   ├── Mempool
│   └── WalletManager
├── GUI Layer
│   ├── MainWindow
│   ├── Pages (Overview, Send, Transactions, Address Book, Mining)
│   ├── Dialogs (Encrypt, Unlock, Confirm, TxDetails, EditAddress, Settings, PeerDetails, BanList, Backup, Export, SignMessage)
│   ├── Widgets (status indicators, entries, filters)
│   └── Models (transaction table, address table, recipients)
└── Qt Framework (Qt6)
```

## Files

### Core Files

| File | Description |
|------|-------------|
| `src/qt/main.cpp` | Application entry point |
| `src/qt/mainwindow.cpp` | Main window with tabs and menus |
| `src/qt/setupwizard.cpp` | Wallet creation/restore wizard |
| `src/qt/walletwidget.cpp` | Overview tab (balance, addresses) |
| `src/qt/debugwindow.cpp` | Debug window (node info, logs) |
| `src/qt/rpcconsole.cpp` | RPC command console |

### Pages

| File | Description |
|------|-------------|
| `src/qt/pages/sendpage.cpp` | Send transactions page |
| `src/qt/pages/historypage.cpp` | Transaction history page with filtering |
| `src/qt/pages/addressbookpage.cpp` | Address book for receiving/sending addresses |
| `src/qt/pages/miningpage.cpp` | Mining controls with hashrate display |

### Dialogs

| File | Description |
|------|-------------|
| `src/qt/dialogs/encryptwalletdialog.cpp` | Wallet encryption dialog |
| `src/qt/dialogs/unlockdialog.cpp` | Wallet unlock dialog |
| `src/qt/dialogs/changepassphrasedialog.cpp` | Change passphrase dialog |
| `src/qt/dialogs/confirmsendcoinsdialog.cpp` | Transaction confirmation dialog |
| `src/qt/dialogs/transactiondetailsdialog.cpp` | Transaction details dialog |
| `src/qt/dialogs/settingsdialog.cpp` | Settings/preferences dialog |
| `src/qt/dialogs/editaddressdialog.cpp` | Add/edit address book entry |
| `src/qt/dialogs/coincontroldialog.cpp` | Advanced UTXO selection dialog |
| `src/qt/dialogs/peerdetailsdialog.cpp` | Peer details and management |
| `src/qt/dialogs/banlistdialog.cpp` | Ban list management |
| `src/qt/dialogs/backupwalletdialog.cpp` | Wallet backup dialog |
| `src/qt/dialogs/exportkeysdialog.cpp` | Private key export dialog |
| `src/qt/dialogs/exporttransactionsdialog.cpp` | Transaction CSV export dialog |
| `src/qt/dialogs/signmessagedialog.cpp` | Message signing dialog |
| `src/qt/dialogs/verifymessagedialog.cpp` | Message verification dialog |
| `src/qt/dialogs/debuginfodialog.cpp` | Debug information collection dialog |
| `src/qt/dialogs/errorreportdialog.cpp` | Bug/error reporting dialog |
| `src/qt/dialogs/rpcconnectiondialog.cpp` | RPC connection settings dialog |

### Settings Pages

| File | Description |
|------|-------------|
| `src/qt/settings/generalsettingspage.cpp` | General settings (startup, language) |
| `src/qt/settings/networksettingspage.cpp` | Network settings (NAT, proxy, privacy) |
| `src/qt/settings/walletsettingspage.cpp` | Wallet settings (fees, RBF) |
| `src/qt/settings/displaysettingspage.cpp` | Display settings (theme, units) |
| `src/qt/optionsmodel.cpp` | Settings persistence model |

### Widgets

| File | Description |
|------|-------------|
| `src/qt/widgets/encryptionstatusindicator.cpp` | Status bar encryption indicator |
| `src/qt/widgets/sendcoinsentry.cpp` | Single recipient entry widget |
| `src/qt/widgets/feeestimationwidget.cpp` | Fee slider with estimation |
| `src/qt/widgets/transactionfilterwidget.cpp` | Transaction filter controls |
| `src/qt/widgets/natstatuswidget.cpp` | NAT traversal status indicator |

### Models

| File | Description |
|------|-------------|
| `src/qt/models/sendcoinsrecipient.h` | Recipient data structure |
| `src/qt/models/transactiontablemodel.cpp` | Transaction table model for Qt views |
| `src/qt/models/addresstablemodel.cpp` | Address book table model for Qt views |
| `src/qt/models/coincontrolmodel.cpp` | Coin control tree model for UTXO selection |
| `src/qt/models/peertablemodel.cpp` | Peer table model for debug window |

### Utilities

| File | Description |
|------|-------------|
| `src/qt/guiutil.cpp` | GUI utilities (clipboard, validation) |
| `src/qt/guiconstants.h` | Colors, dimensions, constants |
| `src/qt/intcoinamount.cpp` | Amount formatting/parsing |
| `src/qt/platformstyle.cpp` | Cross-platform styling |
| `src/qt/crashhandler.cpp` | Cross-platform crash handler |
| `src/qt/qtloghandler.cpp` | Qt message handler integration |
| `src/qt/notificator.cpp` | Desktop notification system |

### Node Interface (RPC Mode)

| File | Description |
|------|-------------|
| `src/qt/nodeinterface.h` | Abstract interface for node operations |
| `src/qt/localnodeinterface.cpp` | Embedded node implementation |
| `src/qt/remotenodeinterface.cpp` | Remote RPC node implementation |
| `src/qt/rpcclient.cpp` | JSON-RPC client with Qt networking |

---

## RPC Mode

Connect the Qt wallet to an external intcoind instead of running an embedded node.

### Starting in RPC Mode

```bash
# With command line options
intcoin-qt --rpc --rpcconnect=192.168.1.100 --rpcport=2211

# Or just --rpc to show connection dialog
intcoin-qt --rpc
```

### Connection Dialog

When starting in RPC mode without command-line credentials:

1. Enter host and port (default: 127.0.0.1:2211)
2. Choose authentication method:
   - **Cookie file**: Use `.cookie` file generated by intcoind (more secure)
   - **Username/Password**: Use rpcuser/rpcpassword from intcoin.conf
3. Click "Test Connection" to verify
4. Click "Connect" when test succeeds

### Cookie Authentication

The cookie file is automatically created by intcoind at startup:
- **macOS**: `~/Library/Application Support/INTcoin/.cookie`
- **Linux**: `~/.intcoin/.cookie`
- **Windows**: `%APPDATA%\INTcoin\.cookie`

Cookie authentication is preferred because:
- No password stored in config files
- Automatically rotated on daemon restart
- More secure than static credentials

### RPC Mode Limitations

In RPC mode, certain features require the remote intcoind to be configured appropriately:
- Mining requires `-server` and mining RPC enabled
- Wallet operations require `-server` and wallet loaded
- Some debug information may be unavailable

---

## Debug Tools

### Debug Information Dialog (Help > Debug Information)

Collects comprehensive system and node information for troubleshooting:

**Information Categories:**
- **System**: OS, Qt version, CPU, memory
- **Node**: Version, network, datadir, uptime
- **Network**: Connections, protocol, NAT status
- **Blockchain**: Height, headers, verification progress
- **Mempool**: Size, bytes, min fee
- **Wallet**: Name, balance, transaction count
- **Configuration**: Key settings, command-line options

**Actions:**
- **Copy to Clipboard**: Copy all info as text
- **Save to File**: Export to `.txt` file

### Error Reporting Dialog (Help > Report Issue)

User-friendly interface for reporting bugs:

**Fields:**
- **Summary**: Brief description of the issue
- **Description**: Detailed explanation
- **Steps to Reproduce**: How to trigger the bug

**Options:**
- **Include Debug Info**: Attach system/node information
- **Include Recent Logs**: Attach last 100 log lines

**Preview Tab**: Review the full report before sending

**Actions:**
- **Open GitHub**: Opens issue page in browser
- **Copy Report**: Copy to clipboard for pasting
- **Save Report**: Save to file

---

## Crash Handler

Automatic crash detection and reporting system.

### Crash Detection

The wallet catches fatal errors:
- **SIGSEGV**: Memory access violation
- **SIGABRT**: Abnormal termination
- **SIGFPE**: Floating point exception
- **SIGILL**: Illegal instruction
- **SIGBUS**: Bus error
- **Unhandled C++ exceptions**: Via std::terminate handler

### Crash Report

When a crash occurs, a report is generated containing:
- Timestamp and signal type
- Stack backtrace (when available)
- System information (OS, version)
- Recent log entries

### Crash Report Location

Reports are saved to the data directory:
- **macOS**: `~/Library/Application Support/INTcoin/crash_reports/`
- **Linux**: `~/.intcoin/crash_reports/`
- **Windows**: `%APPDATA%\INTcoin\crash_reports\`

### Crash Dialog

After a crash, the next launch may show a dialog with:
- Previous crash details
- Option to view full report
- Option to report the issue

---

## Log Viewer

Enhanced logging in the Debug Window (Help > Debug Window > Information tab).

### Features

- **Category Filter**: Filter logs by category (All, Wallet, Network, Mining, etc.)
- **Search**: Real-time text search within logs
- **Auto-scroll**: Toggle automatic scrolling to latest entries
- **Export**: Save filtered logs to file

### Log Categories

| Category | Description |
|----------|-------------|
| All | Show all log entries |
| Wallet | Wallet operations (send, receive, encrypt) |
| Network | P2P connections and messaging |
| Mining | Block template and mining operations |
| Mempool | Transaction pool updates |
| Validation | Block and transaction validation |
| Sync | Blockchain synchronization |
| Database | LevelDB operations |

### Keyboard Shortcuts

| Shortcut | Action |
|----------|--------|
| Ctrl+F | Focus search box |
| Ctrl+E | Export logs |
| Ctrl+L | Clear log display |

---

## Related Documentation

- [MEMPOOL.md](MEMPOOL.md) - Mempool and RBF policy
- [RPC.md](RPC.md) - RPC commands for fee bumping
- [LIGHTNING.md](LIGHTNING.md) - Lightning Network integration
- [WALLET.md](WALLET.md) - Wallet internals
