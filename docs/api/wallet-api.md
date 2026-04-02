# Wallet API Reference

This document describes the wallet APIs for key management, HD derivation, transaction building, and coin selection.

## Table of Contents

1. [Key Management](#key-management)
2. [HD Wallet](#hd-wallet)
3. [Transaction Building](#transaction-building)
4. [Coin Selection](#coin-selection)
5. [Message Signing](#message-signing)
6. [Labels](#labels)

---

## Key Management

**Header:** `<wallet/key.h>`

### `wallet::CKey`

Private key container for Dilithium5 keys.

```cpp
class CKey {
public:
    // Generate new random key pair
    void MakeNewKey();

    // Check if key is valid
    bool IsValid() const;

    // Get the public key
    CPubKey GetPubKey() const;

    // Sign a hash
    std::vector<uint8_t> Sign(const uint256& hash) const;

    // Set from raw data (secret key + public key)
    void Set(const uint8_t* sk, size_t skLen,
             const uint8_t* pk, size_t pkLen);

    // Get raw secret key
    std::span<const uint8_t> GetSecretKey() const;

    // Clear and zero memory
    void Clear();
};
```

**Key Sizes:**
- Secret key: 4896 bytes
- Public key: 2592 bytes
- Signature: 4627 bytes

**Example:**
```cpp
wallet::CKey key;
key.MakeNewKey();

wallet::CPubKey pubkey = key.GetPubKey();
std::vector<uint8_t> sig = key.Sign(hash);
```

---

### `wallet::CPubKey`

Public key container.

```cpp
class CPubKey {
public:
    // Check validity
    bool IsValid() const;

    // Verify signature
    bool Verify(const uint256& hash, const std::vector<uint8_t>& sig) const;

    // Get key ID (HASH160 of pubkey)
    CKeyID GetID() const;

    // Set from raw data
    void Set(const uint8_t* data, size_t len);

    // Get raw bytes
    std::span<const uint8_t> GetData() const;

    // Size in bytes
    static constexpr size_t SIZE = 2592;
};
```

---

## HD Wallet

**Header:** `<wallet/hdchain.h>`

### `wallet::HDMasterKey`

HD master key for deterministic derivation.

```cpp
class HDMasterKey {
public:
    // Set seed (generates master key)
    void SetSeed(const std::vector<uint8_t>& seed);

    // Derive child key at path
    bool DeriveKey(const HDPath& path, CKey& keyOut) const;

    // Get master public key
    CExtPubKey GetExtPubKey() const;

    // Check if initialized
    bool IsValid() const;
};
```

---

### `wallet::HDPath`

HD derivation path (BIP44-style).

```cpp
class HDPath {
public:
    // BIP44 path: m/44'/2210'/account'/change/index
    static HDPath BIP44(uint32_t account, uint32_t change, uint32_t index);

    // Parse from string "m/44'/2210'/0'/0/0"
    static std::optional<HDPath> Parse(const std::string& str);

    // Convert to string
    std::string ToString() const;

    // Get path components
    const std::vector<uint32_t>& GetPath() const;
};
```

**Example:**
```cpp
wallet::HDMasterKey master;
master.SetSeed(seedBytes);

auto path = wallet::HDPath::BIP44(0, 0, 0);  // First receiving address
wallet::CKey key;
master.DeriveKey(path, key);
```

---

### `wallet::CExtKey` / `wallet::CExtPubKey`

Extended keys with chain code.

```cpp
class CExtKey {
public:
    // Set from seed
    void SetMaster(const std::vector<uint8_t>& seed);

    // Derive child
    bool Derive(CExtKey& out, uint32_t index) const;

    // Encode as ixprv string
    std::string Encode(bool mainnet = true) const;

    // Decode from ixprv string
    static std::optional<CExtKey> Decode(const std::string& str);

    // Get public extended key
    CExtPubKey GetExtPubKey() const;
};

class CExtPubKey {
public:
    // Encode as ixpub string
    std::string Encode(bool mainnet = true) const;

    // Decode from ixpub string
    static std::optional<CExtPubKey> Decode(const std::string& str);

    // Note: Cannot derive child pubkeys (Dilithium limitation)
};
```

---

## Transaction Building

**Header:** `<wallet/txbuilder.h>`

### `wallet::TransactionBuilder`

Build and sign transactions.

```cpp
class TransactionBuilder {
public:
    // Add input
    void AddInput(const COutPoint& outpoint, const CTxOut& prevOut);

    // Add output
    void AddOutput(const CScript& scriptPubKey, CAmount amount);

    // Set change address
    void SetChangeAddress(const CScript& changeScript);

    // Set fee rate (base units/vB)
    void SetFeeRate(double feeRate);

    // Build transaction (selects coins, adds change)
    util::Result<CTransactionRef> Build(WalletManager& wallet);

    // Sign all inputs
    bool SignAllInputs(WalletManager& wallet);

    // Get unsigned transaction
    CMutableTransaction GetTransaction() const;

    // Get estimated fee
    CAmount GetEstimatedFee() const;

    // Get estimated size
    size_t GetEstimatedSize() const;
};
```

**Example:**
```cpp
wallet::TransactionBuilder builder;
builder.AddOutput(destScript, 10 * COIN);
builder.SetFeeRate(1.0);  // 1 base unit/vB
builder.SetChangeAddress(changeScript);

auto result = builder.Build(wallet);
if (result) {
    CTransactionRef tx = *result;
    // Broadcast tx
}
```

---

## Coin Selection

**Header:** `<wallet/coinselection.h>`

### `wallet::CoinSelector`

Select UTXOs for spending.

```cpp
class CoinSelector {
public:
    // Add available coin
    void AddCoin(const COutPoint& outpoint, const Coin& coin);

    // Select coins for target amount
    util::Result<std::vector<COutPoint>> Select(
        CAmount target,
        CAmount feeRate,
        const CScript& changeScript);

    // Selection strategies
    enum class Strategy {
        MINIMIZE_CHANGE,    // Prefer exact match
        MINIMIZE_INPUTS,    // Fewer inputs
        OLDEST_FIRST,       // Spend oldest UTXOs
        PRIVACY_OPTIMIZED   // Mix ages
    };

    void SetStrategy(Strategy strategy);
};
```

### Selection Result

```cpp
struct SelectionResult {
    std::vector<COutPoint> inputs;
    CAmount inputTotal;
    CAmount fee;
    CAmount change;
    bool hasChange;
};
```

---

## Message Signing

**Header:** `<wallet/signmessage.h>`

### Functions

```cpp
namespace wallet {

// Sign a message with address's private key
util::Result<std::string> SignMessage(
    const CKey& key,
    const std::string& message);

// Verify a signed message
bool VerifyMessage(
    const CPubKey& pubkey,
    const std::string& message,
    const std::string& signature);

// Recover address from signed message
std::optional<std::string> RecoverAddress(
    const std::string& message,
    const std::string& signature);

} // namespace wallet
```

**Signature Format:**
- Base64-encoded Dilithium5 signature
- Includes message hash prefix for domain separation

---

## Labels

**Header:** `<wallet/labels.h>`

### Label Management (IIP-329)

```cpp
namespace wallet::labels {

enum class LabelType {
    TX,      // Transaction
    ADDR,    // Address
    PUBKEY,  // Public key
    INPUT,   // Transaction input
    OUTPUT,  // Transaction output
    XPUB     // Extended public key
};

struct LabelRecord {
    LabelType type;
    std::string ref;
    std::string label;

    std::string ToJSON() const;
    static std::optional<LabelRecord> FromJSON(const std::string& json);
};

// Export all labels
bool ExportLabels(WalletManager& wallet,
                  std::vector<LabelRecord>& records,
                  ExportStats& stats);

// Export to file
bool ExportLabelsToFile(WalletManager& wallet,
                        const std::string& filepath,
                        ExportStats& stats);

// Import from file
bool ImportLabelsFromFile(WalletManager& wallet,
                          const std::string& filepath,
                          ImportStats& stats);

} // namespace wallet::labels
```

---

## Wallet Manager

**Header:** `<wallet/walletmanager.h>`

### `wallet::WalletManager`

High-level wallet operations.

```cpp
class WalletManager {
public:
    // Create new wallet with mnemonic
    WalletError Create(const std::string& path, std::string& mnemonicOut);

    // Open existing wallet
    WalletError Open(const std::string& path);

    // Close wallet
    void Close();

    // Check if open
    bool IsOpen() const;

    // Get new address
    std::string GetNewAddress(const std::string& label = "");

    // Get balance
    CAmount GetBalance() const;
    CAmount GetUnconfirmedBalance() const;

    // List transactions
    std::vector<WalletTx> ListTransactions(size_t count = 10, size_t skip = 0);

    // Send to address
    util::Result<uint256> SendToAddress(const std::string& address,
                                        CAmount amount,
                                        const std::string& comment = "");

    // Get key for address
    std::optional<CKey> GetKey(const std::string& address) const;

    // Lock/unlock
    bool Lock();
    bool Unlock(const std::string& passphrase);
    bool IsLocked() const;
};
```
