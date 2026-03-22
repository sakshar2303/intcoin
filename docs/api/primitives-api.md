# Primitives API Reference

This document describes the core primitive types used throughout INTcoin: hashes, transactions, blocks, and serialization.

## Table of Contents

1. [Hash Types](#hash-types)
2. [Transactions](#transactions)
3. [Blocks](#blocks)
4. [Scripts](#scripts)
5. [Serialization](#serialization)
6. [Amounts](#amounts)

---

## Hash Types

**Header:** `<primitives/uint256.h>`

### `uint256`

256-bit unsigned integer, used for block hashes and transaction IDs.

```cpp
class uint256 {
public:
    // Constructors
    uint256();
    explicit uint256(const std::vector<uint8_t>& data);
    explicit uint256(const std::string& hex);

    // Comparison
    bool operator==(const uint256& other) const;
    bool operator!=(const uint256& other) const;
    bool operator<(const uint256& other) const;
    int Compare(const uint256& other) const;

    // Check if null/zero
    bool IsNull() const;
    void SetNull();

    // Access raw data
    uint8_t* begin();
    uint8_t* end();
    const uint8_t* begin() const;
    const uint8_t* end() const;
    size_t size() const;  // Always 32

    // Conversion
    std::string GetHex() const;
    std::string ToString() const;
    void SetHex(const std::string& hex);

    // Arithmetic (for difficulty)
    uint256& operator++();
    uint256 operator~() const;
};
```

### `uint160`

160-bit unsigned integer, used for key IDs (HASH160 of pubkey).

```cpp
class uint160 {
public:
    // Same interface as uint256
    bool IsNull() const;
    void SetNull();
    std::string GetHex() const;
    size_t size() const;  // Always 20
};
```

### `arith_uint256`

256-bit integer with arithmetic operations (for difficulty calculations).

```cpp
class arith_uint256 {
public:
    // Arithmetic
    arith_uint256 operator+(const arith_uint256& other) const;
    arith_uint256 operator-(const arith_uint256& other) const;
    arith_uint256 operator*(uint32_t multiplier) const;
    arith_uint256 operator/(const arith_uint256& divisor) const;
    arith_uint256 operator<<(int shift) const;
    arith_uint256 operator>>(int shift) const;

    // Compact target conversion
    arith_uint256& SetCompact(uint32_t nCompact, bool* pfNegative = nullptr,
                               bool* pfOverflow = nullptr);
    uint32_t GetCompact(bool fNegative = false) const;

    // Conversion
    static arith_uint256 FromUint256(const uint256& hash);
    uint256 GetUint256() const;
};
```

**Example:**

```cpp
// Create from hex
uint256 hash("0000000000000000000000000000000000000000000000000000000000000000");

// Compare hashes
if (blockHash < targetHash) {
    // Valid proof of work
}

// Difficulty calculation
arith_uint256 target;
target.SetCompact(header.nBits);
arith_uint256 hashValue = arith_uint256::FromUint256(blockHash);
```

---

## Transactions

**Header:** `<primitives/transaction.h>`

### `COutPoint`

Reference to a specific output of a previous transaction.

```cpp
struct COutPoint {
    uint256 hash;  // Transaction ID
    uint32_t n;    // Output index

    COutPoint();
    COutPoint(const uint256& hashIn, uint32_t nIn);

    bool IsNull() const;
    void SetNull();

    bool operator<(const COutPoint& other) const;
    bool operator==(const COutPoint& other) const;

    SERIALIZE_METHODS(COutPoint, obj) {
        READWRITE(obj.hash, obj.n);
    }
};
```

### `CTxIn`

Transaction input.

```cpp
struct CTxIn {
    COutPoint prevout;   // Previous output being spent
    CScript scriptSig;   // Unlocking script (signature)
    uint32_t nSequence;  // Sequence number (for RBF, locktime)

    CTxIn();
    CTxIn(const COutPoint& prevoutIn, CScript scriptSigIn = CScript(),
          uint32_t nSequenceIn = SEQUENCE_FINAL);

    // RBF signaling
    static constexpr uint32_t SEQUENCE_FINAL = 0xffffffff;
    static constexpr uint32_t SEQUENCE_RBF_ENABLED = 0xfffffffe;
    bool IsRBFEnabled() const;

    SERIALIZE_METHODS(CTxIn, obj) {
        READWRITE(obj.prevout, obj.scriptSig, obj.nSequence);
    }
};
```

### `CTxOut`

Transaction output.

```cpp
struct CTxOut {
    CAmount nValue;          // Amount in base units
    CScript scriptPubKey;    // Locking script

    CTxOut();
    CTxOut(CAmount nValueIn, CScript scriptPubKeyIn);

    bool IsNull() const;
    void SetNull();

    SERIALIZE_METHODS(CTxOut, obj) {
        READWRITE(obj.nValue, obj.scriptPubKey);
    }
};
```

### `CTransaction`

Immutable transaction (for hashing and verification).

```cpp
class CTransaction {
public:
    const int32_t nVersion;
    const std::vector<CTxIn> vin;
    const std::vector<CTxOut> vout;
    const uint32_t nLockTime;

    // Construct from mutable
    explicit CTransaction(const CMutableTransaction& tx);
    CTransaction(CTransaction&& tx);

    // Transaction ID
    const uint256& GetHash() const;

    // Value calculations
    CAmount GetValueOut() const;

    // Check if coinbase
    bool IsCoinBase() const;

    // Size
    size_t GetTotalSize() const;

    bool operator==(const CTransaction& other) const;
};

// Shared pointer type
using CTransactionRef = std::shared_ptr<const CTransaction>;

// Create from mutable
CTransactionRef MakeTransactionRef(CMutableTransaction&& mtx);
```

### `CMutableTransaction`

Mutable transaction (for building and signing).

```cpp
struct CMutableTransaction {
    int32_t nVersion;
    std::vector<CTxIn> vin;
    std::vector<CTxOut> vout;
    uint32_t nLockTime;

    CMutableTransaction();
    explicit CMutableTransaction(const CTransaction& tx);

    uint256 GetHash() const;

    SERIALIZE_METHODS(CMutableTransaction, obj) {
        READWRITE(obj.nVersion, obj.vin, obj.vout, obj.nLockTime);
    }
};
```

**Example:**

```cpp
// Build transaction
CMutableTransaction mtx;
mtx.nVersion = 2;
mtx.nLockTime = 0;

// Add input
mtx.vin.emplace_back(COutPoint(prevTxid, 0));
mtx.vin[0].nSequence = CTxIn::SEQUENCE_RBF_ENABLED;

// Add outputs
mtx.vout.emplace_back(10 * COIN, destScript);
mtx.vout.emplace_back(5 * COIN, changeScript);

// Sign input
uint256 sighash = SignatureHash(prevScript, mtx, 0, SIGHASH_ALL, prevAmount);
std::vector<uint8_t> sig = key.Sign(sighash);
mtx.vin[0].scriptSig = CScript() << sig << ToByteVector(pubkey);

// Finalize
CTransactionRef tx = MakeTransactionRef(std::move(mtx));
```

---

## Blocks

**Header:** `<primitives/block.h>`

### `CBlockHeader`

Block header (80 bytes for mining).

```cpp
class CBlockHeader {
public:
    int32_t nVersion;        // Block version
    uint256 hashPrevBlock;   // Previous block hash
    uint256 hashMerkleRoot;  // Merkle root of transactions
    uint32_t nTime;          // Block timestamp
    uint32_t nBits;          // Difficulty target (compact form)
    uint32_t nNonce;         // Mining nonce

    CBlockHeader();
    void SetNull();
    bool IsNull() const;

    uint256 GetHash() const;  // Block hash
    int64_t GetBlockTime() const;

    SERIALIZE_METHODS(CBlockHeader, obj) {
        READWRITE(obj.nVersion, obj.hashPrevBlock, obj.hashMerkleRoot,
                  obj.nTime, obj.nBits, obj.nNonce);
    }
};
```

### `CBlock`

Full block with transactions.

```cpp
class CBlock : public CBlockHeader {
public:
    std::vector<CTransactionRef> vtx;  // Transactions

    CBlock();
    CBlock(const CBlockHeader& header);

    void SetNull();

    // Get block header
    CBlockHeader GetBlockHeader() const;

    // Compute merkle root
    uint256 ComputeMerkleRoot() const;

    SERIALIZE_METHODS(CBlock, obj) {
        READWRITEAS(CBlockHeader, obj);
        READWRITE(obj.vtx);
    }
};
```

### `CBlockIndex`

Block metadata stored in memory.

```cpp
class CBlockIndex {
public:
    // Block identification
    uint256 phashBlock;      // Pointer to block hash
    CBlockIndex* pprev;      // Previous block index
    int nHeight;             // Height in chain

    // Block header data
    int32_t nVersion;
    uint256 hashMerkleRoot;
    uint32_t nTime;
    uint32_t nBits;
    uint32_t nNonce;

    // Chain state
    int32_t nChainTx;        // Total transactions up to this block
    arith_uint256 nChainWork; // Total work up to this block
    uint32_t nStatus;         // Validation status flags

    // Disk position
    int nFile;
    unsigned int nDataPos;
    unsigned int nUndoPos;

    // Accessors
    uint256 GetBlockHash() const;
    CBlockHeader GetBlockHeader() const;
    int64_t GetBlockTime() const;

    // Chain queries
    CBlockIndex* GetAncestor(int height);
    bool IsValid(enum BlockStatus upTo = BLOCK_VALID_TRANSACTIONS) const;
};
```

**Example:**

```cpp
// Create new block
CBlock block;
block.nVersion = 0x20000000;
block.hashPrevBlock = chainTip->GetBlockHash();
block.nTime = GetAdjustedTime();
block.nBits = GetNextWorkRequired(chainTip, &block, params);
block.nNonce = 0;

// Add coinbase
CMutableTransaction coinbase;
coinbase.vin.emplace_back();
coinbase.vin[0].scriptSig = CScript() << chainTip->nHeight + 1;
coinbase.vout.emplace_back(GetBlockSubsidy(chainTip->nHeight + 1, params), minerScript);
block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));

// Add transactions from mempool
for (const auto& entry : mempool) {
    block.vtx.push_back(entry.tx);
}

// Compute merkle root
block.hashMerkleRoot = block.ComputeMerkleRoot();
```

---

## Scripts

**Header:** `<script/script.h>`

### `CScript`

Bitcoin-style script.

```cpp
class CScript : public std::vector<uint8_t> {
public:
    CScript();
    CScript(const CScript& script);
    CScript(std::vector<uint8_t>::const_iterator begin,
            std::vector<uint8_t>::const_iterator end);

    // Push data
    CScript& operator<<(int64_t n);
    CScript& operator<<(opcodetype opcode);
    CScript& operator<<(const std::vector<uint8_t>& data);
    CScript& operator<<(const CScript& script);

    // Script type detection
    bool IsPayToScriptHash() const;
    bool IsPayToPubKeyHash() const;
    bool IsPushOnly() const;

    // Extract pubkey hash
    bool GetPubKeyHash(uint160& hash) const;

    // Sigop counting
    unsigned int GetSigOpCount(bool fAccurate) const;
};
```

### Common Script Patterns

```cpp
// P2PKH (Pay to Public Key Hash)
CScript p2pkh = CScript()
    << OP_DUP
    << OP_HASH160
    << ToByteVector(pubkeyHash)  // 20 bytes
    << OP_EQUALVERIFY
    << OP_CHECKSIG_DILITHIUM;

// P2SH (Pay to Script Hash)
CScript p2sh = CScript()
    << OP_HASH160
    << ToByteVector(scriptHash)  // 20 bytes
    << OP_EQUAL;

// Multisig (2-of-3)
CScript multisig = CScript()
    << OP_2
    << ToByteVector(pubkey1)
    << ToByteVector(pubkey2)
    << ToByteVector(pubkey3)
    << OP_3
    << OP_CHECKMULTISIG_DILITHIUM;
```

---

## Serialization

**Header:** `<serialize.h>`

### SERIALIZE_METHODS Macro

```cpp
struct MyStruct {
    uint32_t a;
    uint256 b;
    std::vector<uint8_t> c;

    SERIALIZE_METHODS(MyStruct, obj) {
        READWRITE(obj.a, obj.b, obj.c);
    }
};
```

### Serialization Streams

```cpp
// DataStream - byte vector stream
DataStream ss;
ss << myStruct;
std::vector<uint8_t> data(ss.begin(), ss.end());

// Deserialize
DataStream ss2(data);
MyStruct loaded;
ss2 >> loaded;
```

### Variable-Length Integers

```cpp
// Compact size (1-9 bytes)
READWRITE(COMPACTSIZE(count));

// Variable-length integer (1-5 bytes)
READWRITE(VARINT(value));
```

### Versioned Serialization

```cpp
SERIALIZE_METHODS(MyStruct, obj) {
    READWRITE(obj.version);
    READWRITE(obj.data);
    if (obj.version >= 2) {
        READWRITE(obj.newField);
    }
}
```

---

## Amounts

**Header:** `<amount.h>`

### `CAmount`

Monetary amount in base units.

```cpp
using CAmount = int64_t;

// Constants
constexpr CAmount COIN = 10000;       // 1 INT = 10000 base units
constexpr CAmount MAX_MONEY = 2210000000000000000LL;  // 221 billion INT

// Validation
bool MoneyRange(CAmount value);  // 0 <= value <= MAX_MONEY

// Formatting
std::string FormatMoney(CAmount amount);  // "123.4567"
bool ParseMoney(const std::string& str, CAmount& amount);
```

**Example:**

```cpp
// Create amounts
CAmount ten_int = 10 * COIN;      // 10 INT
CAmount half_int = COIN / 2;       // 0.5 INT

// Validate
if (!MoneyRange(amount)) {
    return error("Amount out of range");
}

// Display
std::string display = FormatMoney(amount);  // "10.0000"

// Parse user input
CAmount parsed;
if (ParseMoney("123.45", parsed)) {
    // parsed = 1234500
}
```

---

## Key IDs

**Header:** `<primitives/pubkey.h>`

### `CKeyID`

Key identifier (HASH160 of public key).

```cpp
class CKeyID : public uint160 {
public:
    CKeyID();
    explicit CKeyID(const uint160& hash);
};
```

### `CScriptID`

Script identifier (HASH160 of script).

```cpp
class CScriptID : public uint160 {
public:
    CScriptID();
    explicit CScriptID(const CScript& script);
    explicit CScriptID(const uint160& hash);
};
```

**Example:**

```cpp
// Get key ID from pubkey
wallet::CPubKey pubkey = key.GetPubKey();
CKeyID keyid = pubkey.GetID();

// Create P2PKH script
CScript script = GetScriptForDestination(keyid);

// Get script ID
CScriptID scriptid(script);
```
