# Script Engine API Reference

## Namespace: Global (no namespace prefix)

Script engine functions are in the global namespace.

---

## Script Opcodes

### Push Operations

| Opcode | Value | Description |
|--------|-------|-------------|
| `OP_0` / `OP_FALSE` | 0x00 | Push empty value (false) |
| `OP_PUSHDATA1` | 0x4c | Next byte is data length |
| `OP_PUSHDATA2` | 0x4d | Next 2 bytes are data length |
| `OP_PUSHDATA4` | 0x4e | Next 4 bytes are data length |
| `OP_1NEGATE` | 0x4f | Push -1 |
| `OP_1` - `OP_16` | 0x51-0x60 | Push 1-16 |

### Control Flow

| Opcode | Value | Description |
|--------|-------|-------------|
| `OP_NOP` | 0x61 | Do nothing |
| `OP_IF` | 0x63 | If top stack value is true, execute following statements |
| `OP_NOTIF` | 0x64 | If top stack value is false, execute following statements |
| `OP_ELSE` | 0x67 | Execute if preceding IF/NOTIF was not executed |
| `OP_ENDIF` | 0x68 | End IF/ELSE block |
| `OP_VERIFY` | 0x69 | Fail if top stack value is false |
| `OP_RETURN` | 0x6a | Mark transaction output as provably unspendable |

### Stack Operations

| Opcode | Value | Description |
|--------|-------|-------------|
| `OP_DUP` | 0x76 | Duplicate top stack item |
| `OP_DROP` | 0x75 | Remove top stack item |
| `OP_SWAP` | 0x7c | Swap top two stack items |
| `OP_ROT` | 0x7b | Rotate top three stack items |
| `OP_OVER` | 0x78 | Copy second-to-top item to top |
| `OP_DEPTH` | 0x74 | Push stack size |

### Bitwise/Comparison

| Opcode | Value | Description |
|--------|-------|-------------|
| `OP_EQUAL` | 0x87 | Push 1 if top two items are equal, 0 otherwise |
| `OP_EQUALVERIFY` | 0x88 | OP_EQUAL + OP_VERIFY |

### Numeric Operations

| Opcode | Value | Description |
|--------|-------|-------------|
| `OP_1ADD` | 0x8b | Add 1 to top item |
| `OP_1SUB` | 0x8c | Subtract 1 from top item |
| `OP_NEGATE` | 0x8f | Negate top item |
| `OP_ABS` | 0x90 | Absolute value |
| `OP_ADD` | 0x93 | Add top two items |
| `OP_SUB` | 0x94 | Subtract top two items |
| `OP_MIN` | 0xa3 | Push minimum of top two items |
| `OP_MAX` | 0xa4 | Push maximum of top two items |

### Crypto Operations

| Opcode | Value | Description |
|--------|-------|-------------|
| `OP_HASH160` | 0xa9 | Hash top item with SHA3-256, truncate to 20 bytes |
| `OP_HASH256` | 0xaa | Hash top item with SHA3-256 |
| `OP_CHECKSIG` | 0xac | Verify ML-DSA-87 signature |
| `OP_CHECKSIGVERIFY` | 0xad | OP_CHECKSIG + OP_VERIFY |
| `OP_CHECKSIG_DILITHIUM` | 0xc0 | Explicit ML-DSA-87 signature verification |

### Locktime

| Opcode | Value | Description |
|--------|-------|-------------|
| `OP_CHECKLOCKTIMEVERIFY` | 0xb1 | Fail if locktime not satisfied |
| `OP_CHECKSEQUENCEVERIFY` | 0xb2 | Fail if relative locktime not satisfied |

---

## Class: CScript

Script container, extends `std::vector<uint8_t>`.

### Constructors

```cpp
CScript();
CScript(const_iterator begin, const_iterator end);
CScript(const uint8_t* begin, const uint8_t* end);
explicit CScript(std::vector<uint8_t> data);
```

### Push Operators

```cpp
CScript& operator<<(opcodetype opcode);
CScript& operator<<(int64_t n);
CScript& operator<<(const std::vector<uint8_t>& data);
```

**Example:**
```cpp
CScript script;
script << OP_DUP << OP_HASH160 << pubkeyHash << OP_EQUALVERIFY << OP_CHECKSIG;
```

### Type Detection

```cpp
bool IsPayToPublicKey() const;     // P2PK with ML-DSA-87 pubkey
bool IsPayToPublicKeyHash() const; // P2PKH (OP_DUP OP_HASH160 <20> OP_EQUALVERIFY OP_CHECKSIG)
bool IsPayToScriptHash() const;    // P2SH (OP_HASH160 <20> OP_EQUAL)
bool IsUnspendable() const;        // Starts with OP_RETURN
bool IsPushOnly() const;           // Contains only push operations
```

---

## Class: CScriptNum

Script-encoded integer with minimal encoding.

### Constructor

```cpp
explicit CScriptNum(int64_t n);
explicit CScriptNum(const std::vector<uint8_t>& vch,
                    bool fRequireMinimal = false,
                    size_t nMaxNumSize = 4);
```

### Methods

```cpp
int getint() const;           // Get as int (clamped to int range)
int64_t GetInt64() const;     // Get as int64_t
std::vector<uint8_t> getvch() const;  // Get minimal encoding
```

### Operators

```cpp
CScriptNum operator+(int64_t rhs) const;
CScriptNum operator-(int64_t rhs) const;
CScriptNum operator-() const;
bool operator<(int64_t rhs) const;
bool operator>(int64_t rhs) const;
bool operator==(int64_t rhs) const;
```

---

## Class: BaseSignatureChecker

Abstract interface for signature verification.

### Methods

```cpp
virtual bool CheckSignature(const std::vector<uint8_t>& signature,
                            const std::vector<uint8_t>& pubkey,
                            const uint256& sighash) const = 0;

virtual bool CheckLockTime(int64_t nLockTime) const;
virtual bool CheckSequence(int64_t nSequence) const;
```

---

## Class: TransactionSignatureChecker

Signature checker for transaction verification.

### Constructor

```cpp
TransactionSignatureChecker(const CTransaction* tx, unsigned int nIn, int64_t amount);
```

**Parameters:**
- `tx`: Transaction being verified
- `nIn`: Input index
- `amount`: Value of input being spent

---

## Function: EvalScript

Evaluate a script.

```cpp
bool EvalScript(std::vector<std::vector<uint8_t>>& stack,
                const CScript& script,
                uint32_t flags,
                const BaseSignatureChecker& checker,
                ScriptError* serror = nullptr);
```

**Parameters:**
- `stack`: Working stack (modified in place)
- `script`: Script to evaluate
- `flags`: Verification flags (see below)
- `checker`: Signature checker
- `serror`: Output error code (optional)

**Returns:** `true` if script executed successfully

---

## Function: VerifyScript

Verify a script pair (scriptSig + scriptPubKey).

```cpp
bool VerifyScript(const CScript& scriptSig,
                  const CScript& scriptPubKey,
                  uint32_t flags,
                  const BaseSignatureChecker& checker,
                  ScriptError* serror = nullptr);
```

**Parameters:**
- `scriptSig`: Unlocking script (from input)
- `scriptPubKey`: Locking script (from output being spent)
- `flags`: Verification flags
- `checker`: Signature checker
- `serror`: Output error code

**Returns:** `true` if verification succeeds

---

## Function: SignatureHash

Compute signature hash for a transaction input.

```cpp
uint256 SignatureHash(const CScript& scriptCode,
                      const CTransaction& tx,
                      unsigned int nIn,
                      uint32_t nHashType,
                      int64_t amount);
```

**Parameters:**
- `scriptCode`: Script being signed (after OP_CODESEPARATOR)
- `tx`: Transaction
- `nIn`: Input index
- `nHashType`: Hash type flags (SIGHASH_ALL, etc.)
- `amount`: Input value

**Returns:** 256-bit signature hash

---

## Function: GetOp

Parse next opcode from script.

```cpp
bool GetOp(CScript::const_iterator& pc,
           CScript::const_iterator pend,
           opcodetype& opcode,
           std::vector<uint8_t>* data = nullptr);
```

**Parameters:**
- `pc`: Current position (updated to next op)
- `pend`: End of script
- `opcode`: Output opcode
- `data`: Output pushed data (optional)

**Returns:** `true` if opcode was read

---

## Verification Flags

```cpp
enum : uint32_t {
    SCRIPT_VERIFY_NONE = 0,
    SCRIPT_VERIFY_STRICTENC = (1U << 0),        // Strict signature encoding
    SCRIPT_VERIFY_MINIMALDATA = (1U << 1),      // Require minimal push encodings
    SCRIPT_VERIFY_NULLFAIL = (1U << 2),         // Empty sig must fail CHECKSIG
    SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY = (1U << 3),
    SCRIPT_VERIFY_CHECKSEQUENCEVERIFY = (1U << 4),
    SCRIPT_VERIFY_DILITHIUM = (1U << 5),        // Enable OP_CHECKSIG_DILITHIUM

    SCRIPT_VERIFY_STANDARD = SCRIPT_VERIFY_STRICTENC |
                             SCRIPT_VERIFY_MINIMALDATA |
                             SCRIPT_VERIFY_NULLFAIL |
                             SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY |
                             SCRIPT_VERIFY_CHECKSEQUENCEVERIFY |
                             SCRIPT_VERIFY_DILITHIUM,
};
```

---

## Hash Type Constants

```cpp
enum : uint32_t {
    SIGHASH_ALL = 1,           // Sign all inputs and outputs
    SIGHASH_NONE = 2,          // Sign all inputs, no outputs
    SIGHASH_SINGLE = 3,        // Sign all inputs, only matching output
    SIGHASH_ANYONECANPAY = 0x80,  // Only sign current input
};
```

---

## Script Error Codes

```cpp
enum class ScriptError {
    OK = 0,
    UNKNOWN_ERROR,
    EVAL_FALSE,                // Script finished with false on stack
    OP_RETURN,                 // Hit OP_RETURN
    SCRIPT_SIZE,               // Script too large
    PUSH_SIZE,                 // Push value too large
    OP_COUNT,                  // Too many operations
    STACK_SIZE,                // Stack too large
    SIG_SIZE,                  // Signature too large
    PUBKEY_SIZE,               // Public key too large
    SIG_VERIFY,                // Signature verification failed
    SIG_NULLFAIL,              // Non-empty signature must succeed
    SIG_BADLENGTH,             // Invalid signature length
    PUBKEY_BADLENGTH,          // Invalid public key length
    MINIMALDATA,               // Push is not minimal
    BAD_OPCODE,                // Unknown opcode
    DISABLED_OPCODE,           // Opcode is disabled
    INVALID_STACK_OPERATION,   // Stack underflow
    INVALID_ALTSTACK_OPERATION,
    UNBALANCED_CONDITIONAL,    // IF/ELSE/ENDIF mismatch
    UNSATISFIED_LOCKTIME,
    NEGATIVE_LOCKTIME,
    VERIFY,                    // OP_VERIFY failed
    EQUALVERIFY,               // OP_EQUALVERIFY failed
    NUMEQUALVERIFY,            // OP_NUMEQUALVERIFY failed
};
```

### `const char* ScriptErrorString(ScriptError err)`

Convert error code to human-readable string.

---

## Class: SigningProvider

Abstract interface for key storage.

```cpp
class SigningProvider {
public:
    virtual bool GetKey(const std::vector<uint8_t>& pubkey,
                        std::vector<uint8_t>& key) const = 0;
    virtual bool HaveKey(const std::vector<uint8_t>& pubkey) const = 0;
    virtual bool GetPubKeyByHash(const std::vector<uint8_t>& hash,
                                  std::vector<uint8_t>& pubkey) const;
};
```

---

## Class: BasicSigningProvider

Simple in-memory key storage.

```cpp
class BasicSigningProvider : public SigningProvider {
public:
    void AddKey(const std::vector<uint8_t>& pubkey,
                const std::vector<uint8_t>& privkey);
};
```

---

## Standard Script Helpers

### `CScript GetP2PKScript(const std::vector<uint8_t>& pubkey)`

Create P2PK script: `<pubkey> OP_CHECKSIG`

### `CScript GetP2PKHScript(const std::vector<uint8_t>& pubkeyhash)`

Create P2PKH script: `OP_DUP OP_HASH160 <20> OP_EQUALVERIFY OP_CHECKSIG`

### `CScript GetP2SHScript(const std::vector<uint8_t>& scripthash)`

Create P2SH script: `OP_HASH160 <20> OP_EQUAL`

### `CScript GetNullDataScript(const std::vector<uint8_t>& data)`

Create OP_RETURN script: `OP_RETURN <data>`

---

## Transaction Signing

### Function: SignTransaction

```cpp
bool SignTransaction(const SigningProvider& provider,
                     CMutableTransaction& mtx,
                     const std::vector<CTxOut>& prevOutputs,
                     uint32_t nHashType = SIGHASH_ALL);
```

**Parameters:**
- `provider`: Key provider
- `mtx`: Transaction to sign (modified in place)
- `prevOutputs`: Outputs being spent
- `nHashType`: Hash type

**Returns:** `true` if all inputs were signed

---

## Constants

```cpp
// Maximum script element size (ML-DSA-87 signatures: 4627 bytes)
static constexpr size_t MAX_SCRIPT_ELEMENT_SIZE = 5000;

// Maximum script size
static constexpr size_t MAX_SCRIPT_SIZE = 10000;

// Maximum operations per script
static constexpr int MAX_OPS_PER_SCRIPT = 201;

// Maximum stack size
static constexpr size_t MAX_STACK_SIZE = 1000;

// ML-DSA-87 sizes
constexpr size_t DILITHIUM5_PUBKEY_SIZE = 2592;
constexpr size_t DILITHIUM5_SIGNATURE_SIZE = 4627;
```
