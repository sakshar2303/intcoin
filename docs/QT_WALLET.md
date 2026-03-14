# INTcoin Qt Desktop Wallet

**Version**: 1.5.2
**Last Updated**: February 28, 2026

This document describes the INTcoin Qt desktop wallet features and usage.

---

## Overview

The INTcoin Qt wallet provides a full-featured graphical interface for:
- Sending and receiving transactions
- Managing multiple wallets
- Fee estimation and coin control
- Transaction fee bumping (RBF and CPFP)
- Lightning Network integration
- Mining operations

---

## New Features in v1.5.3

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
- Raw transaction data
- Fee bump options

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

## Files

| File | Description |
|------|-------------|
| `src/qt/sendcoinspage.cpp` | Send page with fee estimation |
| `src/qt/widgets/feeestimationwidget.cpp` | Fee estimation widget |
| `src/qt/widgets/coincontrolwidget.cpp` | Coin control widget |
| `src/qt/dialogs/feebumpdialog.cpp` | RBF and CPFP dialogs |
| `src/qt/transactions/transactiondetails.cpp` | Transaction details panel |
| `src/qt/widgets/encryptionstatusindicator.cpp` | Encryption status widget |
| `src/qt/wallet/walletswitcher.cpp` | Multi-wallet switcher |

---

## Related Documentation

- [MEMPOOL.md](MEMPOOL.md) - Mempool and RBF policy
- [RPC.md](RPC.md) - RPC commands for fee bumping
- [LIGHTNING.md](LIGHTNING.md) - Lightning Network integration
- [WALLET.md](WALLET.md) - Wallet internals
