# PST API Reference

This document describes the PST (Partially Signed Transaction) APIs for multi-party signing, hardware wallet integration, and offline transaction workflows.

## Table of Contents

1. [PST Overview](#pst-overview)
2. [PST Structure](#pst-structure)
3. [Creating PSTs](#creating-psts)
4. [Updating PSTs](#updating-psts)
5. [Signing PSTs](#signing-psts)
6. [Combining PSTs](#combining-psts)
7. [Finalizing PSTs](#finalizing-psts)
8. [Serialization](#serialization)
9. [Analysis](#analysis)

---

## PST Overview

PST (Partially Signed Transaction) is INTcoin's format for passing unsigned or partially-signed transactions between parties. Based on the same concepts as BIP-174 but adapted for Dilithium5 post-quantum signatures.

### Workflow Roles

1. **Creator** - Creates PST structure from inputs/outputs
2. **Updater** - Adds UTXO info and derivation paths
3. **Signer** - Signs inputs with available keys
4. **Combiner** - Merges PSTs from different signers
5. **Finalizer** - Creates final scriptSig from signatures
6. **Extractor** - Extracts signed transaction for broadcast

**Header:** `<pst/pst.h>`

---

## PST Structure

### `pst::PartiallySignedTransaction`

```cpp
struct PartiallySignedTransaction {
    CMutableTransaction tx;          // Unsigned transaction
    std::vector<PSTInput> inputs;    // Per-input data
    std::vector<PSTOutput> outputs;  // Per-output data
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> unknown; // Unknown fields

    // Serialization
    std::string ToBase64() const;
    std::string ToHex() const;
    static std::optional<PartiallySignedTransaction> FromBase64(const std::string& str);
    static std::optional<PartiallySignedTransaction> FromHex(const std::string& str);

    // Check if complete
    bool IsComplete() const;

    // Merge with another PST
    bool Merge(const PartiallySignedTransaction& other);
};
```

### `pst::PSTInput`

```cpp
struct PSTInput {
    // UTXO information
    std::optional<CTxOut> utxo;                    // Non-witness UTXO output
    std::optional<CTransaction> non_witness_utxo;  // Full previous transaction

    // Signatures
    std::map<wallet::CPubKey, std::vector<uint8_t>> partial_sigs;

    // Scripts
    std::optional<CScript> redeem_script;     // P2SH redeem script
    std::optional<CScript> final_script_sig;  // Final scriptSig

    // HD derivation paths
    std::map<wallet::CPubKey, HDKeyPath> hd_keypaths;

    // Sighash type
    std::optional<int> sighash_type;

    // Unknown fields
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> unknown;

    // Check state
    bool IsSigned() const;
    bool IsFinalized() const;
};
```

### `pst::PSTOutput`

```cpp
struct PSTOutput {
    // Scripts
    std::optional<CScript> redeem_script;

    // HD derivation paths
    std::map<wallet::CPubKey, HDKeyPath> hd_keypaths;

    // Unknown fields
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> unknown;
};
```

### `pst::HDKeyPath`

```cpp
struct HDKeyPath {
    std::array<uint8_t, 4> fingerprint;  // Master key fingerprint
    std::vector<uint32_t> path;          // Derivation path

    std::string ToString() const;  // "m/44'/2210'/0'/0/0"
};
```

---

## Creating PSTs

### `pst::CreatePST`

```cpp
PartiallySignedTransaction CreatePST(
    const std::vector<COutPoint>& inputs,
    const std::vector<CTxOut>& outputs,
    uint32_t nLockTime = 0);
```

**Example:**

```cpp
#include <pst/pst.h>

// Define inputs
std::vector<COutPoint> inputs = {
    COutPoint(prevTxid1, 0),
    COutPoint(prevTxid2, 1)
};

// Define outputs
std::vector<CTxOut> outputs = {
    CTxOut(10 * COIN, destScript),
    CTxOut(5 * COIN, changeScript)
};

// Create PST
auto pst = pst::CreatePST(inputs, outputs);
```

### From Existing Transaction

```cpp
// Convert raw transaction to PST
PartiallySignedTransaction ConvertToPST(
    const CMutableTransaction& tx,
    bool permitsigdata = false);
```

---

## Updating PSTs

### `pst::UpdatePSTInput`

Add UTXO information to an input.

```cpp
void UpdatePSTInput(
    PartiallySignedTransaction& pst,
    size_t inputIndex,
    const CTxOut& utxo,
    const std::optional<CScript>& redeemScript = std::nullopt,
    const std::map<wallet::CPubKey, HDKeyPath>& keypaths = {});
```

**Example:**

```cpp
// Fetch UTXO from chain
CTxOut utxo;
utxoSet.GetCoin(pst.tx.vin[0].prevout, utxo);

// Add HD keypath
std::map<wallet::CPubKey, pst::HDKeyPath> keypaths;
keypaths[pubkey] = pst::HDKeyPath{fingerprint, {44 | 0x80000000, 2210 | 0x80000000, 0, 0, 0}};

// Update input
pst::UpdatePSTInput(pst, 0, utxo, std::nullopt, keypaths);
```

### `pst::UpdatePSTOutput`

Add derivation paths to outputs (for change addresses).

```cpp
void UpdatePSTOutput(
    PartiallySignedTransaction& pst,
    size_t outputIndex,
    const std::map<wallet::CPubKey, HDKeyPath>& keypaths);
```

---

## Signing PSTs

### `pst::SigningProvider`

Interface for key access.

```cpp
class SigningProvider {
public:
    virtual bool GetKey(const CKeyID& keyid, wallet::CKey& key) const = 0;
    virtual bool GetPubKey(const CKeyID& keyid, wallet::CPubKey& pubkey) const = 0;
    virtual bool HaveKey(const CKeyID& keyid) const = 0;
};
```

### `pst::WalletSigningProvider`

```cpp
class WalletSigningProvider : public SigningProvider {
public:
    explicit WalletSigningProvider(wallet::WalletManager* wallet);

    bool GetKey(const CKeyID& keyid, wallet::CKey& key) const override;
    bool GetPubKey(const CKeyID& keyid, wallet::CPubKey& pubkey) const override;
    bool HaveKey(const CKeyID& keyid) const override;
};
```

### `pst::SignPST`

Sign inputs with available keys.

```cpp
size_t SignPST(
    PartiallySignedTransaction& pst,
    const SigningProvider& provider,
    int sighash_type = SIGHASH_ALL);
```

Returns number of inputs signed.

**Example:**

```cpp
#include <pst/pst_wallet.h>

// Create signing provider from wallet
pst::WalletSigningProvider provider(&wallet);

// Sign all possible inputs
size_t signed_count = pst::SignPST(pst, provider, SIGHASH_ALL);
LogPrintf("Signed %d inputs\n", signed_count);

// Check if fully signed
if (pst.IsComplete()) {
    // Ready for finalization
}
```

### `pst::SignPSTInput`

Sign a specific input.

```cpp
bool SignPSTInput(
    PartiallySignedTransaction& pst,
    size_t inputIndex,
    const SigningProvider& provider,
    int sighash_type = SIGHASH_ALL);
```

---

## Combining PSTs

### `pst::CombinePSTs`

Merge multiple PSTs for the same transaction.

```cpp
std::optional<PartiallySignedTransaction> CombinePSTs(
    const std::vector<PartiallySignedTransaction>& psts);
```

**Example:**

```cpp
// PSTs from different signers
PartiallySignedTransaction pst_signer1 = ...;
PartiallySignedTransaction pst_signer2 = ...;

// Combine
auto combined = pst::CombinePSTs({pst_signer1, pst_signer2});
if (!combined) {
    LogPrintf("Failed to combine PSTs: incompatible transactions\n");
}
```

### `pst::JoinPSTs`

Join PSTs for CoinJoin-style transactions.

```cpp
std::optional<PartiallySignedTransaction> JoinPSTs(
    const std::vector<PartiallySignedTransaction>& psts);
```

Combines inputs and outputs from multiple PSTs into a single transaction.

---

## Finalizing PSTs

### `pst::FinalizePST`

Create final scriptSig from partial signatures.

```cpp
bool FinalizePST(PartiallySignedTransaction& pst);
```

### `pst::FinalizePSTInput`

Finalize a specific input.

```cpp
bool FinalizePSTInput(
    PartiallySignedTransaction& pst,
    size_t inputIndex);
```

### `pst::ExtractTransaction`

Extract signed transaction for broadcast.

```cpp
std::optional<CTransactionRef> ExtractTransaction(
    const PartiallySignedTransaction& pst);
```

**Example:**

```cpp
// Finalize PST
if (!pst::FinalizePST(pst)) {
    LogPrintf("Failed to finalize PST\n");
    return;
}

// Extract transaction
auto tx = pst::ExtractTransaction(pst);
if (!tx) {
    LogPrintf("Failed to extract transaction\n");
    return;
}

// Broadcast
node.BroadcastTransaction(*tx);
```

---

## Serialization

### Format

- **Magic bytes:** `pst\xff\x00`
- **Structure:** Key-value map with typed fields
- **Base64 prefix:** `cHN0` (when base64 encoded)

### Field Types

| Type | Key | Description |
|------|-----|-------------|
| Global | 0x00 | Unsigned transaction |
| Input | 0x00 | Non-witness UTXO |
| Input | 0x01 | Witness UTXO |
| Input | 0x02 | Partial signature |
| Input | 0x03 | Sighash type |
| Input | 0x04 | Redeem script |
| Input | 0x05 | HD keypath |
| Input | 0x07 | Final scriptSig |
| Output | 0x00 | Redeem script |
| Output | 0x02 | HD keypath |

### Encoding/Decoding

```cpp
// To Base64
std::string base64 = pst.ToBase64();

// From Base64
auto decoded = pst::PartiallySignedTransaction::FromBase64(base64);

// To Hex
std::string hex = pst.ToHex();

// From Hex
auto decoded = pst::PartiallySignedTransaction::FromHex(hex);
```

---

## Analysis

### `pst::AnalyzePST`

Analyze PST signing status.

```cpp
struct PSTAnalysis {
    size_t inputs_total;
    size_t inputs_signed;
    size_t inputs_finalized;

    bool is_complete;       // All inputs finalized
    bool is_signable;       // Has enough info to sign

    std::vector<size_t> missing_utxo;    // Inputs missing UTXO info
    std::vector<size_t> missing_sigs;    // Inputs missing signatures
    std::vector<size_t> missing_keys;    // Inputs with unknown keys

    std::optional<CAmount> fee;  // Fee if all UTXOs known

    std::string next_step;  // Human-readable next action
};

PSTAnalysis AnalyzePST(const PartiallySignedTransaction& pst);
```

**Example:**

```cpp
auto analysis = pst::AnalyzePST(pst);

LogPrintf("PST Analysis:\n");
LogPrintf("  Inputs: %d total, %d signed, %d finalized\n",
    analysis.inputs_total, analysis.inputs_signed, analysis.inputs_finalized);
LogPrintf("  Complete: %s, Signable: %s\n",
    analysis.is_complete ? "yes" : "no",
    analysis.is_signable ? "yes" : "no");

if (analysis.fee) {
    LogPrintf("  Fee: %s INT\n", FormatMoney(*analysis.fee));
}

LogPrintf("  Next step: %s\n", analysis.next_step);
```

---

## RPC Commands

### createpst

Create an unsigned PST.

```bash
intcoin-cli createpst '[{"txid":"...", "vout":0}]' '[{"address":1.0}]'
```

### walletcreatefundedpst

Create and fund PST from wallet.

```bash
intcoin-cli walletcreatefundedpst '[]' '[{"int1q...":1.0}]' 0 '{"changeAddress":"int1q..."}'
```

### walletprocesspst

Update and sign PST with wallet.

```bash
intcoin-cli walletprocesspst "cHN0..." true
```

### signpst

Sign PST with wallet keys.

```bash
intcoin-cli signpst "cHN0..."
```

### decodepst

Decode PST to JSON.

```bash
intcoin-cli decodepst "cHN0..."
```

### analyzepst

Analyze PST status.

```bash
intcoin-cli analyzepst "cHN0..."
```

### combinepst

Combine multiple PSTs.

```bash
intcoin-cli combinepst '["cHN0...", "cHN0..."]'
```

### finalizepst

Finalize and optionally extract.

```bash
intcoin-cli finalizepst "cHN0..." true
```

### utxoupdatepst

Update PST with UTXO info from chain.

```bash
intcoin-cli utxoupdatepst "cHN0..."
```

### sendpst

Finalize and broadcast complete PST.

```bash
intcoin-cli sendpst "cHN0..."
```

---

## Wallet PST Functions

### `pst::FillPSTFromWallet`

Fill PST inputs with UTXO data from the wallet.

```cpp
size_t FillPSTFromWallet(
    PartiallySignedTransaction& pst,
    wallet::WalletManager& wallet,
    int currentHeight);
```

`currentHeight` is required for correct coinbase maturity and confirmation count calculations.

### `pst::CreatePSTFromWallet`

Create a funded PST from wallet UTXOs.

```cpp
std::optional<PartiallySignedTransaction> CreatePSTFromWallet(
    wallet::WalletManager& wallet,
    const std::vector<wallet::Recipient>& recipients,
    int currentHeight,
    const wallet::CTxDestination& change_dest = {},
    CAmount fee_rate = DEFAULT_FEE_PER_KB,
    std::string* error = nullptr,
    int* change_pos = nullptr);
```

**Example:**

```cpp
#include <pst/pst_wallet.h>

int height = chainman.ActiveHeight();
auto pst = pst::CreatePSTFromWallet(wallet, recipients, height);
if (pst) {
    pst::FillPSTFromWallet(*pst, wallet, height);
    size_t signed_count = pst::SignPSTWithWallet(*pst, wallet);
}
```

---

## Complete Workflow Example

```cpp
#include <pst/pst.h>
#include <pst/pst_wallet.h>

// 1. Creator: Create PST
std::vector<COutPoint> inputs = {{prevTxid, 0}};
std::vector<CTxOut> outputs = {{10 * COIN, destScript}};
auto pst = pst::CreatePST(inputs, outputs);

// 2. Updater: Add UTXO info
CTxOut utxo;
utxoSet.GetCoin(inputs[0], utxo);
pst::UpdatePSTInput(pst, 0, utxo);

// 3. Serialize and send to signer (e.g., hardware wallet)
std::string base64 = pst.ToBase64();
// Transfer base64 string to offline signer...

// 4. Signer: Sign with keys
auto pst2 = pst::PartiallySignedTransaction::FromBase64(received_base64);
pst::WalletSigningProvider provider(&hwWallet);
pst::SignPST(*pst2, provider);

// 5. Combiner: Merge if multi-sig
auto combined = pst::CombinePSTs({pst_signer1, pst_signer2});

// 6. Finalizer: Create final scriptSig
pst::FinalizePST(*combined);

// 7. Extractor: Get transaction
auto tx = pst::ExtractTransaction(*combined);

// 8. Broadcast
node.BroadcastTransaction(*tx);
```
