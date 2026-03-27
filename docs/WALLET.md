# INTcoin Wallet System

**Version**: 1.0.0
**Last Updated**: March 2026
**Status**: Production Release

## v1.0.0 Features

### Database Safety
- **Column Access Null Guards**: `GetInt()`, `GetDouble()`, `IsNull()`, and `GetColumnCount()` check for null `stmt_`
- **Step() Null Safety**: `SQLiteStatement::Step()` checks `Prepare()` result before calling `sqlite3_step()`
- **Auto-Rollback on Commit Failure**: `CommitTransaction()` automatically rolls back if commit fails
- **GetStatement() Error Handling**: Failed statement preparation throws exception and cleans up
- **Thread Safety**: SQLiteWalletBackend uses `std::shared_mutex` for concurrent read/exclusive write
- **IsOpen Guards**: Comprehensive validation ensures database is open before any operation

### Wallet Verification & Recovery
- **Wallet Verification**: `verifywallet` RPC method checks database integrity, key derivation, and address validity
- **Wallet Recovery**: `recoverwallet` RPC method re-derives addresses from HD seed and rescans blockchain
- **Recovery Export**: `exportrecoverydata` RPC method exports mnemonic and addresses for emergency recovery
- **Enhanced Backup Security**: Backup path validation uses `realpath()` to prevent symlink attacks

### Enhanced RPC Methods
- **Enhanced `sendtoaddress`**: Parameters for `subtractfeefromamount`, `replaceable`, `conf_target`
- **Enhanced `listunspent`**: Full filtering with `minconf`, `maxconf`, `addresses`, `include_unsafe`, `query_options`
- **Wallet Flags**: `setwalletflag` method for configuring wallet behaviors (avoid_reuse for privacy)
- **Wallet Migration**: `migratewallet` method for migrating to descriptor format
- **Amount Validation**: All INT amounts validated against overflow and maximum supply

### Institutional Features
- Multi-party approval, spending limits, audit logging
- Multi-Wallet Management: createwallet, loadwallet, unloadwallet, listwallets
- Compact Block Filters: BIP 157/158 for lightweight clients
- Fee Bumping: RBF with bumpfee and pstbumpfee methods
- Advanced Coin Selection: Branch & Bound, Single Random Draw, Knapsack algorithms
- Mobile Wallets: Native iOS and Android SPV wallets
- Cross-Chain: Atomic swap and bridge support

---

## Table of Contents

1. [Overview](#overview)
2. [Quick Start: Create Your Wallet](#quick-start-create-your-wallet)
3. [HD Wallet Architecture](#hd-wallet-architecture)
4. [BIP39 Mnemonic Generation](#bip39-mnemonic-generation)
5. [BIP32/BIP44 Key Derivation](#bip32bip44-key-derivation)
6. [Wallet Operations](#wallet-operations)
7. [Address Management](#address-management)
8. [Transaction Management](#transaction-management)
9. [UTXO Management](#utxo-management)
10. [Database Storage](#database-storage)
11. [Encryption](#encryption)
12. [Backup and Recovery](#backup-and-recovery)
13. [API Reference](#api-reference)
14. [Security Considerations](#security-considerations)

---

## Overview

The INTcoin wallet implements a hierarchical deterministic (HD) wallet based on BIP32, BIP39, and BIP44 standards, adapted for post-quantum cryptography using CRYSTALS-Dilithium5 signatures.

### Wallet Types

INTcoin v1.0.0 offers three wallet implementations:

1. **Desktop Qt Wallet** - Full-featured GUI wallet with Lightning Network support
2. **Mobile Wallets** - iOS and Android SPV wallets for on-the-go usage
3. **CLI Wallet** - Command-line interface for advanced users and automation

### Key Features

- **HD Wallet**: Deterministic key derivation from a single seed
- **BIP39 Mnemonic**: 12/24-word recovery phrases
- **BIP44 Derivation**: Standard derivation paths (m/44'/2210'/0'/...)
- **Post-Quantum Keys**: Dilithium5 signatures (NIST Level 5)
- **SPV Support (Mobile)**: Lightweight verification with Bloom filters
- **RocksDB Storage**: Persistent, fast key-value storage
- **Encryption**: Optional wallet encryption with passphrase
- **Backup/Restore**: Full wallet backup and recovery
- **Cross-Chain**: Atomic swaps and bridge operations

### Related Documentation

- **Mobile Wallets**: See [MOBILE_WALLET.md](MOBILE_WALLET.md) for iOS/Android usage
- **Mobile Development**: See [MOBILE_SDK.md](MOBILE_SDK.md) for SDK documentation
- **SPV Technical Details**: See [SPV_AND_BLOOM_FILTERS.md](SPV_AND_BLOOM_FILTERS.md)
- **Qt Desktop Wallet**: See [QT_WALLET_GUIDE.md](QT_WALLET_GUIDE.md)

### Architecture

```
┌─────────────────────────────────────────────────────┐
│                   Wallet Core                       │
│  - Create/Load/Close                                │
│  - Encrypt/Unlock/Lock                              │
│  - Address Generation                               │
│  - Transaction Creation & Signing                   │
└─────────────────────────────────────────────────────┘
                        │
        ┌───────────────┼───────────────┐
        │               │               │
┌───────▼──────┐ ┌──────▼─────┐ ┌──────▼──────┐
│  HD Key      │ │  Wallet    │ │  UTXO       │
│  Derivation  │ │  Database  │ │  Manager    │
│              │ │            │ │             │
│ • BIP39      │ │ • Addresses│ │ • Track UTXOs│
│ • BIP32/44   │ │ • Txs      │ │ • Balances  │
│ • Dilithium5 │ │ • Metadata │ │ • Coin Select│
└──────────────┘ └────────────┘ └─────────────┘
```

---

## Quick Start: Create Your Wallet

This section provides the fastest way to create a wallet and obtain an address.

### Option 1: Desktop Qt Wallet (GUI)

1. **Launch** the INTcoin Qt wallet: `intcoin-qt`
2. **Create wallet**: File → Create New Wallet
3. **Write down** your 24-word recovery phrase (CRITICAL!)
4. **Get address**: Click "Receive" tab → "Request payment"

Your address will start with:
- `int1` (mainnet)
- `tint1` (testnet)
- `rint1` (regtest)

### Option 2: Command Line (intcoin-cli)

```bash
# Ensure intcoind is running
intcoind -daemon

# Create a new wallet
intcoin-cli createwallet "mywallet"

# Generate a receiving address
intcoin-cli getnewaddress
# Returns: int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh

# List all your addresses
intcoin-cli listaddresses

# Check your balance
intcoin-cli getbalance
```

### Option 3: Standalone wallet-tool

For air-gapped or offline wallet creation:

```bash
# Generate new wallet with 24-word mnemonic
./wallet-tool create --words 24 --output wallet.dat

# Display recovery phrase (BACK THIS UP!)
./wallet-tool show-mnemonic --wallet wallet.dat

# Generate receiving address
./wallet-tool new-address --wallet wallet.dat
```

### Option 4: RPC API

For programmatic wallet creation:

```bash
# Create wallet via JSON-RPC
curl -X POST -H "Content-Type: application/json" \
  -d '{"jsonrpc":"1.0","method":"createwallet","params":["mywallet"],"id":1}' \
  http://user:pass@127.0.0.1:2211

# Get new address
curl -X POST -H "Content-Type: application/json" \
  -d '{"jsonrpc":"1.0","method":"getnewaddress","params":[],"id":1}' \
  http://user:pass@127.0.0.1:2211
```

### Address Formats

| Network | Prefix | Example |
|---------|--------|---------|
| Mainnet | `int1` | `int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh` |
| Testnet | `tint1` | `tint1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh` |
| Regtest | `rint1` | `rint1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh` |

---

## HD Wallet Architecture

### Hierarchical Deterministic (HD) Wallets

INTcoin uses HD wallets to generate a tree of key pairs from a single seed, providing:

1. **Single Backup**: One mnemonic phrase backs up all keys
2. **Organized Structure**: Logical key organization (accounts, change, etc.)
3. **Privacy**: Generate new addresses without exposing master key
4. **Deterministic**: Same seed always generates same keys

### Key Components

#### 1. Master Seed (64 bytes)
- Derived from BIP39 mnemonic phrase + passphrase
- Used to generate master extended key
- Never leaves the wallet

#### 2. Extended Keys
- **Private Extended Key (xprv)**: Contains private key + chain code
- **Public Extended Key (xpub)**: Contains public key + chain code (watch-only)

#### 3. Derivation Path (BIP44)
```
m / purpose' / coin_type' / account' / change / address_index

m/44'/2210'/0'/0/0  → First receiving address (account 0)
m/44'/2210'/0'/0/1  → Second receiving address
m/44'/2210'/0'/1/0  → First change address
```

**Hardened Derivation** (`'`):
- Uses private key in derivation
- Cannot derive child keys from public key alone
- Used for purpose, coin_type, and account levels

**Non-Hardened Derivation**:
- Uses public key in derivation
- Allows watch-only address generation
- Used for change and address_index levels

---

## BIP39 Mnemonic Generation

### Overview

BIP39 defines a standard for generating human-readable recovery phrases (mnemonics) from entropy.

### Mnemonic Generation Process

```cpp
// 1. Generate entropy (128-256 bits)
auto entropy = RandomGenerator::GetRandomBytes(16);  // 128 bits = 12 words

// 2. Calculate checksum
auto hash = SHA3::Hash(entropy);
size_t checksum_bits = entropy.size() * 8 / 32;  // First few bits of hash

// 3. Append checksum to entropy
// entropy || checksum = 132 bits (12 words)

// 4. Split into 11-bit groups (2048 word dictionary)
// 132 bits / 11 bits = 12 words

// 5. Map to mnemonic words
auto words = Mnemonic::Generate(12);  // Returns vector of 12 words
```

### Mnemonic to Seed Derivation

INTcoin uses PBKDF2-HMAC-SHA3-256 (INTcoin variant for post-quantum alignment):

```cpp
// BIP39-style seed derivation using PBKDF2-HMAC-SHA3-256
std::string mnemonic = "abandon ability able about above absent...";
std::string passphrase = "my_optional_passphrase";

// Uses wallet::bip39::MnemonicToSeed internally
// Salt = "mnemonic" + passphrase
// PBKDF2 with 2048 rounds, 64-byte output
auto seed = wallet::bip39::MnemonicToSeed(mnemonic, passphrase);
// seed is now a 512-bit (64-byte) master seed
```

**Note:** INTcoin uses HMAC-SHA3-256 instead of HMAC-SHA512 for post-quantum security alignment. Seeds are **not compatible** with standard BIP39 implementations.

### Supported Word Counts

| Entropy | Checksum | Total Bits | Mnemonic Length |
|---------|----------|------------|-----------------|
| 128 bits | 4 bits | 132 bits | 12 words |
| 160 bits | 5 bits | 165 bits | 15 words |
| 192 bits | 6 bits | 198 bits | 18 words |
| 224 bits | 7 bits | 231 bits | 21 words |
| 256 bits | 8 bits | 264 bits | 24 words |

**Recommended**: 12 words (128-bit entropy) or 24 words (256-bit entropy)

### Mnemonic Checksum Validation

**Status**: ✅ Complete (100%)

INTcoin implements comprehensive mnemonic validation to ensure recovery phrases are valid and haven't been corrupted.

#### Validation Process

```cpp
// Source: src/util/util.cpp:384-477

Result<void> Mnemonic::Validate(const std::vector<std::string>& words) {
    // 1. Check word count is valid (12, 15, 18, 21, or 24 words)
    if (words.size() != 12 && words.size() != 15 && words.size() != 18 &&
        words.size() != 21 && words.size() != 24) {
        return Result<void>::Error("Invalid mnemonic length");
    }

    // 2. Check all words exist in BIP39 word list
    for (const auto& word : words) {
        bool found = false;
        for (const auto& bip39_word : BIP39_WORDLIST) {
            if (word == bip39_word) {
                found = true;
                break;
            }
        }
        if (!found) {
            return Result<void>::Error("Invalid word in mnemonic");
        }
    }

    // 3. Convert words to entropy + checksum
    std::vector<bool> bits;
    for (const auto& word : words) {
        // Find word index (0-2047)
        size_t index = std::find(BIP39_WORDLIST.begin(),
                                  BIP39_WORDLIST.end(),
                                  word) - BIP39_WORDLIST.begin();

        // Each word = 11 bits
        for (int i = 10; i >= 0; i--) {
            bits.push_back((index >> i) & 1);
        }
    }

    // 4. Separate entropy and checksum
    size_t checksum_bits = bits.size() / 33;  // Last 1/33 of bits
    size_t entropy_bits = bits.size() - checksum_bits;

    std::vector<uint8_t> entropy;
    for (size_t i = 0; i < entropy_bits; i += 8) {
        uint8_t byte = 0;
        for (size_t j = 0; j < 8; j++) {
            byte = (byte << 1) | bits[i + j];
        }
        entropy.push_back(byte);
    }

    // 5. Calculate expected checksum from entropy
    auto hash = SHA3::Hash(entropy);

    std::vector<bool> expected_checksum_bits;
    for (size_t i = 0; i < checksum_bits; i++) {
        expected_checksum_bits.push_back((hash[i / 8] >> (7 - (i % 8))) & 1);
    }

    // 6. Compare actual checksum with expected checksum
    for (size_t i = 0; i < checksum_bits; i++) {
        if (bits[entropy_bits + i] != expected_checksum_bits[i]) {
            return Result<void>::Error("Invalid mnemonic checksum");
        }
    }

    return Result<void>::Ok();
}
```

#### Checksum Calculation

The BIP39 checksum ensures data integrity of the mnemonic phrase:

```
Entropy Size → Checksum Size
128 bits (12 words) → 4-bit checksum
160 bits (15 words) → 5-bit checksum
192 bits (18 words) → 6-bit checksum
224 bits (21 words) → 7-bit checksum
256 bits (24 words) → 8-bit checksum

Formula: checksum_bits = entropy_bits / 32
```

**Example: 12-word mnemonic**
```
1. Entropy: 128 bits (16 bytes)
2. Hash entropy with SHA3-256
3. Take first 4 bits of hash as checksum
4. Append checksum to entropy: 128 + 4 = 132 bits
5. Split into 11-bit groups: 132 / 11 = 12 words
```

#### API Usage

```cpp
#include "intcoin/util.h"

// Validate mnemonic before using it
std::vector<std::string> words = {
    "abandon", "ability", "able", "about", "above", "absent",
    "absorb", "abstract", "absurd", "abuse", "access", "accident"
};

auto validation_result = Mnemonic::Validate(words);

if (validation_result.IsOk()) {
    std::cout << "✓ Mnemonic is valid\n";

    // Safe to use for wallet creation
    auto seed_result = Mnemonic::ToSeed(words, "");
} else {
    std::cerr << "✗ Invalid mnemonic: " << validation_result.error << "\n";
    // Common errors:
    // - "Invalid mnemonic length" (not 12/15/18/21/24 words)
    // - "Invalid word in mnemonic" (word not in BIP39 list)
    // - "Invalid mnemonic checksum" (corrupted/mistyped phrase)
}
```

#### Error Detection

The checksum can detect common errors:

| Error Type | Detection Rate | Example |
|-----------|----------------|---------|
| Single word error | 100% | Changed "about" to "above" |
| Transposed words | ~96% | Swapped "abandon" and "ability" |
| Missing word | 100% | Only 11 words instead of 12 |
| Extra word | 100% | 13 words instead of 12 |
| Random string | 100% | Not from BIP39 word list |

**Note**: The 4-bit checksum (12 words) has a 1/16 chance of false positive if you substitute random valid BIP39 words. For security, always validate the entire mnemonic.

---

## Base58Check Address Serialization

**Status**: ✅ Complete (100%)

INTcoin implements Base58Check encoding for wallet address serialization in database storage, providing compatibility with industry-standard address encoding.

### Overview

Base58Check is a binary-to-text encoding used to encode wallet addresses with built-in error detection. It uses a 58-character alphabet (no 0, O, I, l to avoid confusion) and includes a 4-byte checksum.

**Alphabet**: `123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz`

### Implementation

**Source**: [src/wallet/wallet.cpp:51-158](../src/wallet/wallet.cpp#L51-L158)

```cpp
namespace Base58 {

const char* BASE58_ALPHABET =
    "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

// Encode binary data to Base58
std::string Encode(const std::vector<uint8_t>& data) {
    // Count leading zeros
    size_t leading_zeros = 0;
    for (auto byte : data) {
        if (byte == 0) {
            leading_zeros++;
        } else {
            break;
        }
    }

    // Convert to big integer representation
    std::vector<uint8_t> big_int(data.begin() + leading_zeros, data.end());

    // Perform base conversion (256 → 58)
    std::string result;
    while (!big_int.empty()) {
        uint32_t remainder = 0;
        std::vector<uint8_t> quotient;

        for (auto byte : big_int) {
            uint32_t temp = remainder * 256 + byte;
            quotient.push_back(temp / 58);
            remainder = temp % 58;
        }

        result = BASE58_ALPHABET[remainder] + result;

        // Remove leading zeros from quotient
        while (!quotient.empty() && quotient[0] == 0) {
            quotient.erase(quotient.begin());
        }

        big_int = quotient;
    }

    // Add '1' for each leading zero byte
    result.insert(0, leading_zeros, '1');

    return result;
}

// Decode Base58 string to binary data
std::vector<uint8_t> Decode(const std::string& str) {
    // Count leading '1' characters
    size_t leading_ones = 0;
    for (char c : str) {
        if (c == '1') {
            leading_ones++;
        } else {
            break;
        }
    }

    // Convert from base 58
    std::vector<uint8_t> result;
    for (size_t i = leading_ones; i < str.size(); i++) {
        // Find character index
        const char* pos = strchr(BASE58_ALPHABET, str[i]);
        if (!pos) {
            return {};  // Invalid character
        }

        uint32_t digit = pos - BASE58_ALPHABET;

        // Multiply result by 58 and add digit
        uint32_t carry = digit;
        for (auto& byte : result) {
            carry += byte * 58;
            byte = carry & 0xFF;
            carry >>= 8;
        }

        while (carry > 0) {
            result.push_back(carry & 0xFF);
            carry >>= 8;
        }
    }

    // Add leading zero bytes
    result.insert(result.begin(), leading_ones, 0);

    // Reverse (big-endian)
    std::reverse(result.begin(), result.end());

    return result;
}

} // namespace Base58

// Base58Check encoding (with 4-byte checksum)
std::string Base58CheckEncode(const std::vector<uint8_t>& data) {
    // Calculate double SHA3-256 checksum
    auto hash1 = SHA3::Hash(data);
    auto hash2 = SHA3::Hash(hash1);

    // Append first 4 bytes of checksum
    std::vector<uint8_t> data_with_checksum = data;
    data_with_checksum.insert(data_with_checksum.end(),
                               hash2.begin(),
                               hash2.begin() + 4);

    // Encode with Base58
    return Base58::Encode(data_with_checksum);
}

// Base58Check decoding (verifies checksum)
Result<std::vector<uint8_t>> Base58CheckDecode(const std::string& str) {
    // Decode from Base58
    auto decoded = Base58::Decode(str);

    if (decoded.size() < 4) {
        return Result<std::vector<uint8_t>>::Error("Invalid Base58Check string");
    }

    // Split data and checksum
    std::vector<uint8_t> data(decoded.begin(), decoded.end() - 4);
    std::vector<uint8_t> checksum(decoded.end() - 4, decoded.end());

    // Calculate expected checksum
    auto hash1 = SHA3::Hash(data);
    auto hash2 = SHA3::Hash(hash1);

    // Verify checksum
    for (size_t i = 0; i < 4; i++) {
        if (checksum[i] != hash2[i]) {
            return Result<std::vector<uint8_t>>::Error("Base58Check checksum mismatch");
        }
    }

    return Result<std::vector<uint8_t>>::Ok(data);
}
```

### Use Cases

Base58Check is used in INTcoin for:

1. **Database Keys**: Serializing address data in RocksDB
2. **Address Interchange**: Importing/exporting addresses
3. **Legacy Compatibility**: Supporting Base58Check address formats

**Example**:
```cpp
// Serialize address for database storage
WalletAddress addr;
addr.address = "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh";

// Convert to bytes
auto address_bytes = Bech32::Decode(addr.address);

// Encode with Base58Check for storage
std::string db_key = "addr_" + Base58CheckEncode(address_bytes.value.value());

// Store in database
wallet_db.Put(db_key, SerializeAddress(addr));

// Later: Decode from Base58Check
auto decoded_result = Base58CheckDecode(db_key.substr(5));  // Remove "addr_" prefix
if (decoded_result.IsOk()) {
    auto original_bytes = decoded_result.value.value();
    // Use for address lookup
}
```

### Security Features

1. **Checksum Protection**: 4-byte checksum detects ~99.999999% of errors
2. **No Ambiguous Characters**: Eliminates 0, O, I, l to prevent confusion
3. **Compact Representation**: More efficient than hex encoding
4. **Double Hash**: Uses double SHA3-256 for checksum security

---

## BIP32/BIP44 Key Derivation

### BIP32 Master Key Generation

```cpp
// Generate master extended key from seed
auto seed = Mnemonic::ToSeed(words, passphrase);
auto master_result = HDKeyDerivation::GenerateMaster(seed);

ExtendedKey master = master_result.value.value();
// master.private_key = Dilithium5 secret key (4896 bytes)
// master.public_key = Dilithium5 public key (2592 bytes)
// master.chain_code = 32 bytes (for child derivation)
```

### Post-Quantum Adaptation

**Challenge**: Traditional BIP32 uses ECDSA where `pubkey = privkey * G` (elliptic curve math). Dilithium5 doesn't have this property - public keys cannot be derived from private keys alone.

**Solution**: Generate keypairs deterministically using HMAC output as seed:

```cpp
Result<ExtendedKey> HDKeyDerivation::DeriveChild(
    const ExtendedKey& parent,
    uint32_t index,
    bool hardened
) {
    // 1. Prepare derivation data
    std::vector<uint8_t> data;
    if (hardened) {
        data.push_back(0x00);
        data.insert(data.end(), parent.private_key.begin(), parent.private_key.end());
    } else {
        data.insert(data.end(), parent.public_key.begin(), parent.public_key.end());
    }

    // 2. Append child index
    uint32_t child_index = hardened ? (index | 0x80000000) : index;
    data.push_back((child_index >> 24) & 0xFF);
    data.push_back((child_index >> 16) & 0xFF);
    data.push_back((child_index >> 8) & 0xFF);
    data.push_back(child_index & 0xFF);

    // 3. Derive child using HMAC
    auto hmac = HMAC_SHA256(parent.chain_code, data);

    // 4. Generate deterministic keypair from HMAC
    auto keypair = DilithiumCrypto::GenerateDeterministicKeyPair(hmac);

    child.private_key = keypair.secret_key;
    child.public_key = keypair.public_key;
    std::copy_n(hmac.begin(), 32, child.chain_code.begin());

    return Result<ExtendedKey>::Ok(child);
}
```

### BIP44 Derivation Path

INTcoin follows BIP44 standard with **coin type 2210**:

```
m / 44' / 2210' / account' / change / address_index
```

**Levels**:
- **Purpose (44')**: BIP44 standard (hardened)
- **Coin Type (2210')**: INTcoin identifier (hardened)
- **Account (0'-2147483647')**: Separate accounts (hardened)
- **Change (0/1)**: 0=receive, 1=change (non-hardened)
- **Address Index (0-2147483647)**: Sequential addresses (non-hardened)

**Example Paths**:
```
m/44'/2210'/0'/0/0    → Account 0, first receiving address
m/44'/2210'/0'/0/1    → Account 0, second receiving address
m/44'/2210'/0'/1/0    → Account 0, first change address
m/44'/2210'/1'/0/0    → Account 1, first receiving address
```

---

## Wallet Operations

### Creating a New Wallet

```cpp
#include "intcoin/wallet.h"

// 1. Configure wallet
WalletConfig config;
config.data_dir = "/path/to/wallet";
config.coin_type = 2210;  // INTcoin
config.keypool_size = 100;  // Pre-generate 100 addresses

// 2. Generate mnemonic
auto mnemonic_result = Mnemonic::Generate(12);  // 12-word phrase
std::vector<std::string> words = mnemonic_result.value.value();

// Print mnemonic for user to back up
std::cout << "IMPORTANT: Write down these 12 words:\n";
for (size_t i = 0; i < words.size(); i++) {
    std::cout << (i + 1) << ". " << words[i] << "\n";
}

// 3. Create wallet
Wallet wallet(config);
std::string passphrase = "";  // Optional BIP39 passphrase
auto create_result = wallet.Create(words, passphrase);

if (create_result.IsOk()) {
    std::cout << "Wallet created successfully!\n";
} else {
    std::cerr << "Error: " << create_result.error << "\n";
}
```

### Loading an Existing Wallet

```cpp
WalletConfig config;
config.data_dir = "/path/to/wallet";

Wallet wallet(config);
auto load_result = wallet.Load();

if (load_result.IsOk()) {
    std::cout << "Wallet loaded successfully!\n";

    // Get wallet info
    auto info_result = wallet.GetInfo();
    if (info_result.IsOk()) {
        auto info = info_result.value.value();
        std::cout << "Balance: " << info.balance << " INTS\n";
        std::cout << "Addresses: " << info.address_count << "\n";
        std::cout << "Transactions: " << info.transaction_count << "\n";
    }
} else {
    std::cerr << "Error: " << load_result.error << "\n";
}
```

### Encrypting a Wallet

```cpp
// Encrypt wallet with passphrase
std::string passphrase = "my_secure_passphrase_2025";
auto encrypt_result = wallet.Encrypt(passphrase);

if (encrypt_result.IsOk()) {
    std::cout << "Wallet encrypted. It will be locked on next load.\n";
}

// Wallet is now encrypted and locked
assert(wallet.IsEncrypted());
assert(wallet.IsLocked());
```

### Unlocking an Encrypted Wallet

```cpp
// Unlock wallet for 300 seconds (5 minutes)
std::string passphrase = "my_secure_passphrase_2025";
uint32_t timeout_seconds = 300;

auto unlock_result = wallet.Unlock(passphrase, timeout_seconds);

if (unlock_result.IsOk()) {
    std::cout << "Wallet unlocked for 5 minutes\n";

    // Can now perform operations requiring private keys
    auto addr_result = wallet.GetNewAddress("Shopping");
    // ...
} else {
    std::cerr << "Incorrect passphrase\n";
}
```

### Configuring Wallet Flags

Wallet flags control various behaviors and privacy settings. Use the `setwalletflag` RPC method to configure them.

```bash
# Enable avoid_reuse flag for improved privacy
intcoin-cli setwalletflag "avoid_reuse" true

# Disable the flag
intcoin-cli setwalletflag "avoid_reuse" false
```

**JSON-RPC:**

```bash
curl -X POST -H "Content-Type: application/json" \
  -d '{"jsonrpc":"1.0","method":"setwalletflag","params":["avoid_reuse", true],"id":1}' \
  http://user:pass@127.0.0.1:2211
```

**Response:**

```json
{
  "flag_name": "avoid_reuse",
  "flag_state": true,
  "warnings": ""
}
```

**Supported Wallet Flags:**

| Flag | Description |
|------|-------------|
| `avoid_reuse` | Avoid address reuse for improved privacy (marks previously used addresses as unsafe) |

### Migrating Wallet Format

INTcoin wallets use descriptor format by default, but older wallets or imported wallets may use legacy format. Use `migratewallet` to migrate or check status.

```bash
# Migrate currently loaded wallet
intcoin-cli migratewallet

# Migrate specific wallet with optional passphrase
intcoin-cli migratewallet "legacy_wallet" "mypassphrase"
```

**JSON-RPC:**

```bash
curl -X POST -H "Content-Type: application/json" \
  -d '{"jsonrpc":"1.0","method":"migratewallet","params":[],"id":1}' \
  http://user:pass@127.0.0.1:2211
```

**Response (Migration successful):**

```json
{
  "wallet_name": "wallet.dat",
  "watchonly_name": "wallet_watchonly.dat",
  "solvables_name": "wallet_solvables.dat",
  "backup_path": "/path/to/backup/wallet.dat.bak"
}
```

**Response (Already in descriptor format):**

```json
{
  "status": "already-migrated"
}
```

**Important notes:**

- INTcoin descriptor format provides improved security through explicit output script descriptors
- Migration creates automatic backups of original wallet files
- Complex scripts may result in separate watchonly and solvables wallets
- Wallet must be loaded before migration (or specify wallet name)

---

## Address Management

### Generating New Addresses

```cpp
// Generate new receiving address
auto addr_result = wallet.GetNewAddress("Donation Address");

if (addr_result.IsOk()) {
    std::string address = addr_result.value.value();
    std::cout << "New address: " << address << "\n";
    // Example: int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh
}

// Generate change address (internal use)
auto change_result = wallet.GetNewChangeAddress();
std::string change_addr = change_result.value.value();
```

### Address Structure

```cpp
struct WalletAddress {
    std::string address;                    // Bech32 address (int1...)
    PublicKey public_key;                   // Dilithium5 public key (2592 bytes)
    DerivationPath path;                    // BIP44 path
    std::string label;                      // User-defined label
    uint64_t creation_time;                 // Unix timestamp
    uint64_t last_used_time;                // Last used in transaction
    bool is_change;                         // Internal change address?

    uint32_t GetIndex() const;              // Get address index from path
};
```

### Listing Addresses

```cpp
// Get all wallet addresses
auto addresses_result = wallet.GetAddresses();

if (addresses_result.IsOk()) {
    auto addresses = addresses_result.value.value();

    std::cout << "Wallet Addresses (" << addresses.size() << "):\n";
    for (const auto& addr : addresses) {
        std::cout << addr.address;
        if (!addr.label.empty()) {
            std::cout << " [" << addr.label << "]";
        }
        if (addr.is_change) {
            std::cout << " (change)";
        }
        std::cout << "\n";
    }
}
```

### Address Labels

```cpp
// Set label for address
std::string address = "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh";
wallet.SetAddressLabel(address, "Exchange Deposit");

// Get label
auto label_result = wallet.GetAddressLabel(address);
std::string label = label_result.value.value();  // "Exchange Deposit"
```

---

## Transaction Management

### Transaction Creation

The wallet provides comprehensive transaction creation with automatic coin selection, fee estimation, and change handling.

#### Recipient Structure

```cpp
struct Recipient {
    std::string address;   // Bech32 destination address
    uint64_t amount;       // Amount in ints (1 INT = 1,000,000 ints)
};
```

#### Coin Selection Strategies

```cpp
enum class CoinSelectionStrategy {
    GREEDY,          // Minimize inputs (default)
    BRANCH_AND_BOUND, // Optimal selection with pruning
    SINGLE_RANDOM,   // Privacy-focused random selection
    KNAPSACK         // Approximate subset matching
};
```

#### Creating a Transaction

```cpp
// Define recipients
std::vector<Recipient> recipients = {
    {"int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh", 50000000},  // 50 INT
    {"int1q5v5c4d3wk4qx2xvjfg7h8j9k0l1m2n3p4q5r6s7t", 25000000}  // 25 INT
};

// Fee rate: 0 = auto-estimate based on mempool
uint64_t fee_rate = 0;
std::string comment = "Payment for services";

// Create with specific coin selection strategy
auto tx_result = wallet.CreateTransaction(
    recipients,
    fee_rate,
    comment,
    CoinSelectionStrategy::BRANCH_AND_BOUND
);

if (tx_result.IsOk()) {
    Transaction unsigned_tx = tx_result.GetValue();

    std::cout << "Created transaction:\n";
    std::cout << "  Inputs: " << unsigned_tx.inputs.size() << "\n";
    std::cout << "  Outputs: " << unsigned_tx.outputs.size() << "\n";
    std::cout << "  Size: " << unsigned_tx.GetSerializedSize() << " bytes\n";
}
```

#### Error Handling

```cpp
auto tx_result = wallet.CreateTransaction(recipients, fee_rate);

if (!tx_result.IsOk()) {
    std::string error = tx_result.GetError();
    // Possible errors:
    // - "Insufficient funds" - not enough balance
    // - "Invalid address" - malformed recipient address
    // - "Dust output" - amount below dust threshold (546 ints)
    // - "Wallet locked" - unlock required for coin selection
}
```

### Transaction Signing

INTcoin uses **Dilithium5** (NIST Level 5) post-quantum digital signatures. Each signature is 4,627 bytes, providing 256-bit security against both classical and quantum attacks.

#### Signing Process

```cpp
// Sign transaction with wallet's private keys
auto signed_result = wallet.SignTransaction(unsigned_tx);

if (signed_result.IsOk()) {
    Transaction signed_tx = signed_result.GetValue();

    // Verify all inputs are signed
    for (size_t i = 0; i < signed_tx.inputs.size(); ++i) {
        const auto& input = signed_tx.inputs[i];

        // Dilithium5 signature: exactly 4627 bytes
        assert(input.signature.size() == 4627);

        // Public key: exactly 2592 bytes
        assert(input.public_key.size() == 2592);

        std::cout << "Input " << i << " signed\n";
    }
}
```

#### Signature Verification

```cpp
// Verify a signed transaction
for (const auto& input : signed_tx.inputs) {
    // Extract signing data (SIGHASH)
    std::vector<uint8_t> sighash = ComputeSigHash(signed_tx, input);

    // Verify Dilithium5 signature
    bool valid = crypto::Dilithium5::Verify(
        input.public_key,
        sighash,
        input.signature
    );

    if (!valid) {
        std::cerr << "Invalid signature!\n";
    }
}
```

#### Partial Signing (Multisig/Hardware Wallets)

For multisig or hardware wallet workflows, use PST (Partially Signed Transactions):

```cpp
// Create PST for external signing
PST pst(unsigned_tx);

// Sign with available keys (may be partial)
auto pst_result = wallet.ProcessPST(pst);

if (pst_result.IsOk()) {
    PST signed_pst = pst_result.GetValue();

    if (signed_pst.IsComplete()) {
        // All signatures collected - finalize
        Transaction final_tx = signed_pst.Finalize();
    } else {
        // Export for additional signers
        std::string base64 = signed_pst.ToBase64();
        // Share base64 with other signers...
    }
}
```

### Broadcasting Transaction

```cpp
// Send signed transaction to network
Blockchain& blockchain = GetBlockchain();  // From node

auto send_result = wallet.SendTransaction(signed_tx, blockchain);

if (send_result.IsOk()) {
    uint256 txid = send_result.value.value();
    std::cout << "Transaction broadcast: " << ToHex(txid) << "\n";
}
```

### Transaction History

```cpp
// Get all wallet transactions
auto txs_result = wallet.GetTransactions();

if (txs_result.IsOk()) {
    auto transactions = txs_result.value.value();

    std::cout << "Transaction History (" << transactions.size() << "):\n";
    for (const auto& wtx : transactions) {
        std::cout << "TXID: " << ToHex(wtx.txid) << "\n";
        std::cout << "Amount: " << wtx.amount << " INTS\n";
        std::cout << "Fee: " << wtx.fee << " INTS\n";
        std::cout << "Confirmations: " << (wtx.block_height == 0 ? 0 : blockchain.GetHeight() - wtx.block_height + 1) << "\n";
        if (!wtx.comment.empty()) {
            std::cout << "Comment: " << wtx.comment << "\n";
        }
        std::cout << "---\n";
    }
}
```

---

## PST (Partially Signed Transactions)

Coming soon

INTcoin implements BIP 174-style PSTs adapted for post-quantum cryptography, enabling:

- **Hardware Wallet Workflows**: Create transactions on hot wallet, sign on cold wallet
- **Multisig Coordination**: Collect signatures from multiple parties
- **Air-Gapped Signing**: Transfer unsigned transactions via QR codes or files

### PST Structure

```cpp
#include "intcoin/pst.h"

// Create PST from unsigned transaction
Transaction unsigned_tx;
// ... populate inputs and outputs ...

auto pst_result = pst::PST::FromTransaction(unsigned_tx);
if (pst_result.IsOk()) {
    pst::PST pst = pst_result.GetValue();

    // Add UTXO information for inputs
    for (size_t i = 0; i < pst.InputCount(); i++) {
        pst.UpdateInputUTXO(i, utxo_info);
    }
}
```

### PST Workflow Example

```cpp
// 1. Creator: Create unsigned PST
auto pst = pst::PST::FromTransaction(unsigned_tx);

// 2. Updater: Add UTXO and HD path information
pst.UpdateInputUTXO(0, prev_txout);
pst.AddInputHDPath(0, pubkey, fingerprint, derivation_path);

// 3. Signer: Sign inputs with available keys
pst.SignInput(0, secret_key, pubkey);

// 4. Combiner: Merge PSTs from multiple signers
auto combined = pst::PST::Combine({pst1, pst2});

// 5. Finalizer: Create final scriptSig
combined.FinalizeAll();

// 6. Extractor: Get signed transaction
auto final_tx = combined.Extract();
```

### PST RPC Methods

| Method | Description |
|--------|-------------|
| `createpst` | Create unsigned PST from inputs/outputs |
| `decodepst` | Decode and display PST contents |
| `analyzepst` | Analyze signing progress |
| `combinepst` | Combine multiple PSTs |
| `finalizepst` | Finalize and extract raw transaction |
| `walletprocesspst` | Sign PST with wallet keys |

### Key Sizes (Dilithium5)

| Component | Size |
|-----------|------|
| Public Key | 2,592 bytes |
| Signature | 4,627 bytes |
| Secret Key | 4,896 bytes |

---

## Output Descriptors

Coming soon

Output descriptors provide a human-readable format for describing how addresses are derived.

### Supported Descriptor Types

| Type | Syntax | Description |
|------|--------|-------------|
| `dil5()` | `dil5(KEY)` | Dilithium5 P2PKH |
| `multi()` | `multi(K,KEY,...)` | K-of-N multisig |
| `sortedmulti()` | `sortedmulti(K,KEY,...)` | Sorted K-of-N multisig |
| `sh()` | `sh(EXPR)` | P2SH wrapper |
| `after()` | `after(TIME)` | Absolute timelock |
| `older()` | `older(BLOCKS)` | Relative timelock |

### Key Expressions

```
KEY := <xpub>/path/* | <xprv>/path/* | <hex_pubkey>

Examples:
  dil5(xpub.../44'/2210'/0'/0/*)           # Ranged receive addresses
  multi(2,dil5(xpub1/*),dil5(xpub2/*))     # 2-of-2 multisig
  sh(multi(2,KEY1,KEY2,KEY3))              # P2SH-wrapped multisig
```

### Descriptor Usage

```cpp
#include "intcoin/descriptor.h"

// Parse a descriptor
std::string desc_str = "dil5(xpub.../44'/2210'/0'/0/*)#checksum";
auto parse_result = descriptor::Descriptor::Parse(desc_str);

if (parse_result.IsOk()) {
    auto desc = parse_result.GetValue();

    // Check if descriptor has wildcards
    if (desc.IsRanged()) {
        // Derive addresses at specific indices
        for (uint32_t i = 0; i < 10; i++) {
            auto addr_result = desc.DeriveAddress(i, false);
            if (addr_result.IsOk()) {
                std::cout << "Address " << i << ": " << addr_result.GetValue() << "\n";
            }
        }
    }
}
```

### Checksum Validation

Descriptors include an 8-character Bech32-style checksum:

```
dil5([fingerprint/44'/2210'/0']xpub.../0/*)#abcd1234
                                          ^^^^^^^^^
                                          checksum
```

### Descriptor RPC Methods

| Method | Description |
|--------|-------------|
| `getdescriptorinfo` | Analyze descriptor, compute checksum |
| `deriveaddresses` | Derive addresses from ranged descriptor |
| `importdescriptors` | Import descriptors to wallet |
| `listdescriptors` | List all wallet descriptors |

---

## BSMS (Bitcoin Secure Multisig Setup)

BSMS provides a standardized protocol for coordinating multisig wallet setup between multiple parties. INTcoin implements BSMS adapted for Dilithium5 post-quantum signatures.

### INTcoin-Specific Considerations

Since INTcoin uses Dilithium5 signatures which don't support native `OP_CHECKMULTISIG`, multisig workflows use PST (Partially Signed Transactions) for coordination:

1. **No Native Multisig**: Dilithium5 is a single-signer scheme; each participant signs independently
2. **PST Coordination**: Transactions are passed between signers using PST format
3. **Watch-Only Tracking**: BSMS addresses are imported as watch-only for balance monitoring
4. **Extended Keys**: Uses `ixpub` (INTcoin extended public key) format with ~3600 Bech32 characters

### BSMS Workflow

```
┌─────────────────────────────────────────────────────────────┐
│                    COORDINATOR                               │
├─────────────────────────────────────────────────────────────┤
│  1. Initialize session with M-of-N parameters               │
│  2. Generate TOKEN for session authentication               │
│  3. Distribute TOKEN to signers                              │
└─────────────────────────────────────────────────────────────┘
                           │
                           ▼
┌─────────────────────────────────────────────────────────────┐
│                 ROUND 1: KEY COLLECTION                      │
├─────────────────────────────────────────────────────────────┤
│  Signers → Coordinator:                                      │
│  • Signer derives extended key at BIP48 path                 │
│    (m/48'/2210'/account'/scriptType')                        │
│  • Generates KeyRecord with ixpub, fingerprint, path         │
│  • Encrypts and sends to coordinator                         │
└─────────────────────────────────────────────────────────────┘
                           │
                           ▼
┌─────────────────────────────────────────────────────────────┐
│                 ROUND 2: DESCRIPTOR DISTRIBUTION             │
├─────────────────────────────────────────────────────────────┤
│  Coordinator → Signers:                                      │
│  • Builds descriptor from all KeyRecords                     │
│  • Derives first address for verification                    │
│  • Encrypts DescriptorRecord and distributes                 │
│  • Signers verify first address matches                      │
└─────────────────────────────────────────────────────────────┘
                           │
                           ▼
┌─────────────────────────────────────────────────────────────┐
│                    IMPORT TO WALLET                          │
├─────────────────────────────────────────────────────────────┤
│  Each signer:                                                │
│  • Imports first address as watch-only                       │
│  • Stores descriptor for PST signing workflow                │
│  • Can now monitor balance and create PST transactions       │
└─────────────────────────────────────────────────────────────┘
```

### BSMS Address Format

BSMS multisig addresses use the `int1m` prefix to distinguish them from regular addresses:

| Type | Prefix | Description |
|------|--------|-------------|
| Regular P2PKH | `int1q` | Single-signature address |
| Script Hash | `int1s` | P2SH address |
| **BSMS Multisig** | `int1m` | Multisig verification address |

### Session Types

```cpp
enum class MultisigType {
    MULTI,              // multi(K, KEY, KEY, ...)
    SORTED_MULTI,       // sortedmulti(K, KEY, KEY, ...)
    WSH_SORTED_MULTI    // wsh(sortedmulti(K, KEY, KEY, ...))
};
```

### BSMS RPC Commands

#### Coordinator Commands

| Command | Description |
|---------|-------------|
| `bsms_coordinator_init <m> <n> [name]` | Initialize M-of-N coordination session |
| `bsms_coordinator_addkey <session_id> <descriptor>` | Add signer's key record |
| `bsms_coordinator_generate <session_id>` | Generate final multisig descriptor |
| `bsms_coordinator_status <session_id>` | Get coordination session status |

#### Signer Commands

| Command | Description |
|---------|-------------|
| `bsms_signer_init [name]` | Initialize signer identity |
| `bsms_signer_export` | Export signer's ixpub for coordinator |
| `bsms_signer_import <descriptor_record>` | Import final multisig descriptor |
| `bsms_signer_confirm <session_id>` | Confirm participation in multisig |

### Code Example: BSMS Session

```cpp
#include <wallet/bsms_session.h>

// === COORDINATOR SIDE ===
wallet::bsms::CoordinatorSession coordinator;

// Initialize 2-of-3 multisig
coordinator.Initialize(
    wallet::bsms::MultisigType::SORTED_MULTI,
    2,  // threshold
    3   // total signers
);

// Get TOKEN for signers
std::string token = coordinator.GetToken();
// Distribute token to signers securely

// Add key records from each signer
for (const auto& encryptedRecord : signerRecords) {
    coordinator.AddKeyRecord(encryptedRecord);
}

// Generate descriptor when all keys received
if (coordinator.IsRound1Complete()) {
    auto descriptorOpt = coordinator.GenerateDescriptorRecord();
    // Distribute encrypted descriptor to signers
    auto encryptedDesc = coordinator.GetEncryptedDescriptor();
}

// === SIGNER SIDE ===
wallet::bsms::SignerSession signer;

// Initialize with wallet and TOKEN
signer.Initialize(&wallet, token);

// Generate key record at BIP48 multisig path
auto keyRecord = signer.GenerateKeyRecord(
    "Alice",                      // Signer name
    "m/48'/2210'/0'/2'"          // BIP48 native SegWit path
);

// Send encrypted key record to coordinator
auto encryptedKey = signer.GetEncryptedKeyRecord();

// Later: receive and process descriptor
signer.ProcessDescriptorRecord(encryptedDescriptor);

// Verify first address matches
if (signer.VerifyFirstAddress(expectedAddress)) {
    signer.ConfirmSetup();
    signer.ImportToWallet();  // Import as watch-only
}
```

### Extended Key Derivation

BSMS signers export extended public keys at BIP48 paths for multisig:

```
Path: m/48'/2210'/account'/scriptType'

Where:
  - 48' = BIP48 purpose (multisig)
  - 2210' = INTcoin coin type
  - account' = Account index (usually 0')
  - scriptType' = 1' for P2SH-P2WSH, 2' for native P2WSH
```

The wallet derives the extended key using `DeriveExtPubKey()`:

```cpp
// Derive extended public key at BIP48 path
auto path = HDPath::Parse("m/48'/2210'/0'/2'");
auto extPubOpt = wallet.DeriveExtPubKey(*path);

if (extPubOpt) {
    // Encode as ixpub (INTcoin extended public key)
    std::string ixpub = extPubOpt->Encode(true);  // mainnet
    // Result: ~3600 character Bech32 string starting with "ixpub1..."
}
```

---

## UTXO Management

### UTXO Structure

```cpp
struct OutPoint {
    uint256 txid;        // Transaction ID
    uint32_t index;      // Output index
};

struct TxOut {
    uint64_t value;          // Amount in INTS
    PublicKey public_key;    // Recipient public key
    std::string address;     // Bech32 address
};
```

### Getting Wallet UTXOs

The wallet provides two methods for retrieving UTXOs: a simple method for basic queries and `ListUnspent` for advanced filtering.

#### Basic UTXO Retrieval

```cpp
// Get all unspent transaction outputs
auto utxos_result = wallet.GetUTXOs();

if (utxos_result.IsOk()) {
    auto utxos = utxos_result.GetValue();

    uint64_t total = 0;
    for (const auto& utxo : utxos) {
        total += utxo.value;
    }

    std::cout << "Total UTXOs: " << utxos.size() << "\n";
    std::cout << "Total Value: " << total << " ints\n";
}
```

#### Advanced UTXO Listing (ListUnspent)

```cpp
// UnspentOutput provides detailed UTXO information
struct UnspentOutput {
    uint256 txid;            // Transaction hash
    uint32_t vout;           // Output index
    std::string address;     // Output address
    uint64_t amount;         // Amount in ints
    uint64_t confirmations;  // Number of confirmations
    bool isLocked;           // Locked for coin control
    bool isWatchOnly;        // Watch-only output
    uint64_t blockHeight;    // Block height (0 if mempool)
    std::string scriptType;  // Script type (P2PKH, P2SH, etc.)
};

// List with filters
uint32_t min_conf = 1;     // Minimum confirmations (0 = include mempool)
uint32_t max_conf = 9999999;
bool include_locked = false;

auto list_result = wallet.ListUnspent(min_conf, max_conf, include_locked);

if (list_result.IsOk()) {
    auto outputs = list_result.GetValue();

    for (const auto& utxo : outputs) {
        std::cout << "UTXO: " << ToHex(utxo.txid) << ":" << utxo.vout << "\n";
        std::cout << "  Amount: " << utxo.amount << " ints\n";
        std::cout << "  Address: " << utxo.address << "\n";
        std::cout << "  Confirmations: " << utxo.confirmations << "\n";
        if (utxo.isLocked) std::cout << "  [LOCKED]\n";
    }
}
```

#### Coin Locking (Coin Control)

```cpp
// Lock a specific UTXO to exclude from automatic coin selection
OutPoint outpoint{txid, vout};
wallet.LockCoin(outpoint);

// Check if locked
if (wallet.IsLocked(outpoint)) {
    std::cout << "UTXO is locked\n";
}

// Get all locked coins
auto locked = wallet.GetLockedCoins();
std::cout << "Locked UTXOs: " << locked.size() << "\n";

// Unlock specific coin
wallet.UnlockCoin(outpoint);

// Unlock all
wallet.UnlockAllCoins();
```

### Updating UTXO Set

The wallet tracks UTXOs by scanning the blockchain for transactions involving wallet addresses.

#### Blockchain Scanning

```cpp
// Scan blockchain for wallet UTXOs
Blockchain& blockchain = GetBlockchain();

auto update_result = wallet.UpdateUTXOs(blockchain);

if (update_result.IsOk()) {
    std::cout << "UTXO set synchronized with blockchain\n";

    // Get updated balance
    auto balance_result = wallet.GetBalance();
    if (balance_result.IsOk()) {
        uint64_t balance = balance_result.GetValue();
        std::cout << "Confirmed balance: " << balance << " ints\n";
    }
}
```

#### When Updates Occur

UTXO updates are triggered automatically by:
- **New blocks**: When the wallet receives block notifications
- **New transactions**: When transactions involving wallet addresses are seen
- **Wallet load**: Initial scan on wallet startup

Manual updates are useful after:
- Importing new keys/addresses
- Recovering from backup
- Resynchronizing with blockchain

---

## Database Storage

### RocksDB Backend

INTcoin wallet uses RocksDB for persistent storage:

```
wallet.db/
├── addr_int1qxy...   → Serialized WalletAddress
├── addr_int1q5v...   → Serialized WalletAddress
├── tx_abc123...      → Serialized WalletTransaction
├── tx_def456...      → Serialized WalletTransaction
├── master_key        → Encrypted master seed
├── meta_version      → Wallet version
├── meta_coin_type    → Coin type (2210)
└── label_int1qxy...  → Address label
```

### Key Prefixes

| Prefix | Description | Value Type |
|--------|-------------|------------|
| `addr_` | Wallet addresses | WalletAddress |
| `tx_` | Transactions | WalletTransaction |
| `master_key` | Master seed | Encrypted bytes |
| `meta_` | Metadata | String |
| `label_` | Address labels | String |

### Database Operations

```cpp
// Write address
WalletDB db("/path/to/wallet.db");
db.Open();

WalletAddress addr;
addr.address = "int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh";
// ... set other fields ...

db.WriteAddress(addr);

// Read address
auto addr_result = db.ReadAddress("int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh");
WalletAddress loaded = addr_result.value.value();

// Read all addresses
auto all_addrs = db.ReadAllAddresses();

db.Close();
```

---

## Encryption

### Kyber1024 Hybrid Wallet Encryption 

INTcoin wallets use **hybrid post-quantum encryption** combining:
- **Kyber1024** (ML-KEM-1024) for key encapsulation
- **PBKDF2-SHA256** (310,000 iterations) for passphrase derivation
- **AES-256-GCM** for authenticated encryption
- **HKDF-SHA256** for hybrid key combination

This provides **defense-in-depth**: if either PBKDF2 or Kyber1024 is compromised, the other still protects the wallet encryption key.

#### Encryption Versions

| Version | Algorithm | Post-Quantum |
|---------|-----------|--------------|
| 1 (Legacy) | PBKDF2 + AES-256-GCM | No |
| 2 (Kyber) | Kyber1024 + PBKDF2 + AES-256-GCM | Yes |

#### Key Derivation Flow

```
1. kyber_seed = SHA3-256(bip39_seed || "kyber-wallet-encryption")
2. kyber_keypair = KyberCrypto::GenerateDeterministicKeyPair(kyber_seed)
3. (kyber_ss, kyber_ct) = KyberCrypto::Encapsulate(kyber_keypair.public_key)
4. pbkdf2_key = PBKDF2-SHA256(passphrase, salt, 310000)
5. hybrid_key = HKDF-SHA256(pbkdf2_key || kyber_ss, "", "INTcoin Wallet v2")
6. encrypted_seed = AES-256-GCM(hybrid_key, iv, seed)
```

#### Encrypt Wallet

```cpp
#include "intcoin/wallet_encryption.h"

using namespace intcoin::wallet;

// Get BIP39 seed from wallet
auto seed = wallet.GetMasterSeed();

// Derive Kyber keypair from seed (deterministic)
auto keypair_result = HybridKeyDerivation::DeriveKyberKeyPair(seed);
auto& keypair = keypair_result.GetValue();

// Encrypt with hybrid scheme
std::string passphrase = "my_secure_passphrase_2026";
auto encrypt_result = EncryptSeedHybrid(seed, passphrase, keypair.public_key);

// Serialize for storage
auto encrypted = encrypt_result.GetValue();
auto serialized = encrypted.Serialize();  // Contains magic "INT2" + version + data
```

#### Decrypt Wallet

```cpp
// Deserialize encrypted data
auto data_result = EncryptedWalletData::Deserialize(serialized);
auto& data = data_result.GetValue();

// Derive Kyber keypair from seed (need seed temporarily for decryption bootstrap)
auto keypair_result = HybridKeyDerivation::DeriveKyberKeyPair(temp_seed);
auto& keypair = keypair_result.GetValue();

// Decrypt with hybrid scheme
auto decrypt_result = DecryptSeedHybrid(data, passphrase, keypair.secret_key);
auto decrypted_seed = decrypt_result.GetValue();
```

#### Check Encryption Status

```cpp
// Via RPC
auto info = rpc.Call("getwalletencryptioninfo");
// Returns: {
//   "encrypted": true,
//   "locked": false,
//   "encryption_version": 2,
//   "algorithm": "Kyber1024-PBKDF2-AES256GCM",
//   "pbkdf2_iterations": 310000,
//   "post_quantum": true,
//   "needs_upgrade": false
// }
```

#### Upgrade Legacy Wallet to Kyber1024

```cpp
// Via RPC - upgrade v1 wallet to v2 (Kyber hybrid)
auto result = rpc.Call("upgradewalletencryption", {"current_passphrase"});
// Returns: {
//   "success": true,
//   "previous_version": 1,
//   "new_version": 2,
//   "algorithm": "Kyber1024-PBKDF2-AES256GCM",
//   "post_quantum": true
// }
```

### Unlock Mechanism

```cpp
// Unlock wallet temporarily
wallet.Unlock(passphrase, 300);  // 300 seconds

// Private keys accessible for 5 minutes
// Kyber secret key also available during unlock
// Automatically locks after timeout

// Manual lock (clears Kyber secret key from memory)
wallet.Lock();
```

---

## Backup and Recovery

### Mnemonic Backup

**CRITICAL**: Users must back up their 12/24-word mnemonic phrase.

```cpp
// Export mnemonic (requires unlocked wallet)
auto mnemonic_result = wallet.GetMnemonic();

if (mnemonic_result.IsOk()) {
    auto words = mnemonic_result.value.value();

    std::cout << "BACKUP YOUR MNEMONIC PHRASE:\n";
    std::cout << "==============================\n";
    for (size_t i = 0; i < words.size(); i++) {
        std::cout << std::setw(2) << (i + 1) << ". " << words[i] << "\n";
    }
    std::cout << "==============================\n";
    std::cout << "Store in a safe place. Never share online.\n";
}
```

### Database Backup

```cpp
// Backup entire wallet database
std::string backup_path = "/path/to/backups/";
auto backup_result = wallet.BackupWallet(backup_path);

if (backup_result.IsOk()) {
    std::cout << "Wallet backed up to: " << backup_path << "\n";
}
```

### Wallet Recovery

```cpp
// Recover from mnemonic
std::vector<std::string> words = {
    "abandon", "ability", "able", "about", "above", "absent",
    "absorb", "abstract", "absurd", "abuse", "access", "accident"
};

WalletConfig config;
config.data_dir = "/path/to/new_wallet";

Wallet recovered_wallet(config);
auto create_result = recovered_wallet.Create(words, "");

if (create_result.IsOk()) {
    // Rescan blockchain to find transactions
    auto rescan_result = recovered_wallet.Rescan(blockchain, 0);

    std::cout << "Wallet recovered and rescanned\n";
}
```

### Wallet Integrity Verification 

Verify wallet database and key integrity:

```cpp
// Verify wallet integrity
auto verify_result = wallet.VerifyIntegrity();

if (verify_result.IsOk()) {
    const auto& result = verify_result.GetValue();

    std::cout << "Wallet verification:\n";
    std::cout << "  Database OK: " << (result.database_ok ? "Yes" : "No") << "\n";
    std::cout << "  Keys OK: " << (result.keys_ok ? "Yes" : "No") << "\n";
    std::cout << "  Addresses OK: " << (result.addresses_ok ? "Yes" : "No") << "\n";
    std::cout << "  Transactions OK: " << (result.transactions_ok ? "Yes" : "No") << "\n";

    if (!result.issues.empty()) {
        std::cout << "Issues found:\n";
        for (const auto& issue : result.issues) {
            std::cout << "  - " << issue << "\n";
        }
    }
}
```

**Via RPC:**
```bash
./intcoin-cli verifywallet
```

### Recover From Seed 

Rebuild wallet addresses and transactions from HD seed:

```cpp
// Recovery options
Wallet::WalletRecoveryOptions options;
options.address_lookahead = 500;      // Derive 500 addresses
options.rebuild_addresses = true;      // Regenerate addresses from seed
options.rebuild_transactions = true;   // Rescan blockchain for transactions
options.vacuum_database = true;        // Compact database after repair

auto recovery_result = wallet.RecoverFromSeed(options, blockchain);

if (recovery_result.IsOk()) {
    const auto& result = recovery_result.GetValue();

    std::cout << "Recovery completed:\n";
    std::cout << "  Addresses recovered: " << result.addresses_recovered << "\n";
    std::cout << "  Transactions found: " << result.transactions_recovered << "\n";
    std::cout << "  Duration: " << result.duration.count() << "ms\n";
}
```

**Via RPC:**
```bash
# Recover with 500 address lookahead
./intcoin-cli recoverwallet 500 true true
```

### Export Recovery Data 

Export mnemonic and addresses for emergency recovery:

```cpp
// Export recovery data to file
auto export_result = wallet.ExportRecoveryData("/secure/recovery.txt", "");

if (export_result.IsOk()) {
    std::cout << "Recovery data exported.\n";
    std::cout << "WARNING: Contains sensitive information - store securely!\n";
}
```

**Via RPC:**
```bash
./intcoin-cli exportrecoverydata "/secure/wallet-recovery.txt"
```

**Recovery file format:**
```
# INTcoin Wallet Recovery Data
# Generated: 1709481600
# WARNING: Keep this file secure! Contains wallet recovery data.

[mnemonic]
abandon ability able about above absent absorb abstract absurd abuse access accident

[addresses]
int1q2w3e4r5t6y7u8i9o0p # Main receiving
int1a2s3d4f5g6h7j8k9l0z # Change
...
```

---

## API Reference

### Wallet Class

```cpp
class Wallet {
public:
    Wallet(const WalletConfig& config);
    ~Wallet();

    // Lifecycle
    Result<void> Create(const std::vector<std::string>& mnemonic,
                       const std::string& passphrase = "");
    Result<void> Load();
    Result<void> Close();
    bool IsLoaded() const;

    // Encryption
    Result<void> Encrypt(const std::string& passphrase);
    Result<void> Unlock(const std::string& passphrase, uint32_t timeout_seconds);
    Result<void> Lock();
    bool IsEncrypted() const;
    bool IsLocked() const;
    Result<void> ChangePassphrase(const std::string& old_pass,
                                  const std::string& new_pass);

    // Address Management
    Result<std::string> GetNewAddress(const std::string& label = "");
    Result<std::string> GetNewChangeAddress();
    Result<std::vector<WalletAddress>> GetAddresses() const;
    Result<void> SetAddressLabel(const std::string& address,
                                  const std::string& label);
    Result<std::string> GetAddressLabel(const std::string& address) const;

    // Balance
    Result<uint64_t> GetBalance() const;
    Result<uint64_t> GetUnconfirmedBalance() const;
    Result<uint64_t> GetAddressBalance(const std::string& address) const;

    // Transactions
    Result<std::vector<WalletTransaction>> GetTransactions() const;
    Result<WalletTransaction> GetTransaction(const uint256& txid) const;
    Result<Transaction> CreateTransaction(const std::vector<Recipient>& recipients,
                                         uint64_t fee_rate,
                                         const std::string& comment = "");
    Result<Transaction> SignTransaction(const Transaction& tx);
    Result<uint256> SendTransaction(const Transaction& tx, Blockchain& blockchain);

    // UTXO Management
    Result<std::vector<TxOut>> GetUTXOs() const;
    Result<void> UpdateUTXOs(Blockchain& blockchain);

    // Backup/Recovery
    Result<std::vector<std::string>> GetMnemonic() const;
    Result<void> BackupWallet(const std::string& backup_path);
    Result<void> RestoreFromBackup(const std::string& backup_path);
    Result<void> Rescan(Blockchain& blockchain, uint64_t start_height = 0);

    // Info
    Result<WalletInfo> GetInfo() const;
};
```

### Mnemonic Class

```cpp
class Mnemonic {
public:
    // Generate new mnemonic (12, 15, 18, 21, or 24 words)
    static Result<std::vector<std::string>> Generate(size_t word_count = 12);

    // Convert mnemonic to seed
    static Result<std::vector<uint8_t>> ToSeed(
        const std::vector<std::string>& words,
        const std::string& passphrase = "");

    // Validate mnemonic
    static Result<void> Validate(const std::vector<std::string>& words);

    // Get BIP39 wordlist
    static const std::vector<std::string>& GetWordList();
};
```

### HDKeyDerivation Class

```cpp
class HDKeyDerivation {
public:
    // Generate master key from seed
    static Result<ExtendedKey> GenerateMaster(const std::vector<uint8_t>& seed);

    // Derive child key
    static Result<ExtendedKey> DeriveChild(const ExtendedKey& parent,
                                          uint32_t index,
                                          bool hardened);

    // Derive from full path
    static Result<ExtendedKey> DerivePath(const ExtendedKey& master,
                                         const DerivationPath& path);

    // Remove private key (create xpub)
    static Result<ExtendedKey> Neuter(const ExtendedKey& private_key);
};
```

---

## Security Considerations

### Mnemonic Security

1. **Write Down**: Users must write down mnemonic on paper
2. **Never Digital**: Don't store in files, screenshots, cloud, or emails
3. **Offline Storage**: Keep in safe, safety deposit box, or secure location
4. **No Photos**: Don't take photos of mnemonic
5. **Verify Backup**: Test recovery before depositing large amounts

### Passphrase Best Practices

1. **Strong Passphrases**: Minimum 16 characters, mix of letters/numbers/symbols
2. **Unique**: Don't reuse passphrases from other services
3. **Not Stored**: Never store passphrase with mnemonic
4. **BIP39 Passphrase**: Optional 25th word for additional security

### Operational Security

1. **Encrypted Wallets**: Always encrypt wallets with strong passphrase
2. **Auto-Lock**: Set short unlock timeout (5-10 minutes)
3. **Secure Backups**: Encrypt database backups
4. **Regular Backups**: Backup after generating new addresses
5. **Test Recovery**: Verify backup restoration works

### Post-Quantum Security

INTcoin wallet provides quantum-resistant security through:

1. **Dilithium5 Signatures**: NIST Level 5 post-quantum signatures
2. **SHA3-256**: Quantum-resistant hash function
3. **Future-Proof**: Protected against Shor's algorithm attacks

**Note**: Wallet encryption currently uses classical AES-256. Future versions will integrate Kyber1024 for post-quantum key encapsulation.

---

## Implementation Status

### Completed ✅

- BIP39 mnemonic generation and validation
- BIP32/BIP44 key derivation adapted for Dilithium5
- Wallet database (RocksDB) with address/transaction storage
- Address generation (receive and change)
- Basic balance tracking
- Wallet encryption/unlock/lock infrastructure
- Hardware wallet integration (Ledger Nano S/X/S Plus)

### In Progress 🔄

- Transaction creation (UTXO selection, fee calculation)
- Transaction signing with Dilithium5
- UTXO management and blockchain scanning
- Full wallet encryption with Kyber1024

### Implemented in v1.4.0+ ✅

- ✅ PST (Partially Signed Transactions) for multisig workflows
- ✅ Output Descriptors (`dil5()`, `multi()`, `sortedmulti()`)
- ✅ Watch-only wallet support (xpub only)
- ✅ Coin control (manual UTXO selection)
- ✅ Replace-by-fee (RBF)

---

## References

- [BIP32: Hierarchical Deterministic Wallets](https://github.com/bitcoin/bips/blob/master/bip-0032.mediawiki)
- [BIP39: Mnemonic Code for Generating Deterministic Keys](https://github.com/bitcoin/bips/blob/master/bip-0039.mediawiki)
- [BIP44: Multi-Account Hierarchy for Deterministic Wallets](https://github.com/bitcoin/bips/blob/master/bip-0044.mediawiki)
- [NIST FIPS 204: ML-DSA (Dilithium)](https://csrc.nist.gov/publications/detail/fips/204/final)

---

**Last Updated**: March 1, 2026
**Version**: 1.5.4
