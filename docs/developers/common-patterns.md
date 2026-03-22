# Common Code Patterns

Quick reference for frequently used patterns in INTcoin development.

## Error Handling

### util::Result Pattern

```cpp
#include <util/result.h>

// Function returning result
util::Result<int> ComputeValue(int input) {
    if (input < 0) {
        return util::Error<int>("Input must be non-negative");
    }
    return input * 2;
}

// Using the result
auto result = ComputeValue(5);
if (result) {
    int value = *result;  // Access value
} else {
    std::string error = ErrorString(result);  // Get error message
}
```

### Validation State

```cpp
#include <consensus/validation.h>

TxValidationState state;
if (!CheckTransaction(tx, state)) {
    if (state.IsInvalid()) {
        // Consensus violation
        LogPrintf("Invalid tx: %s\n", state.ToString());
    } else if (state.IsError()) {
        // Internal error
    }
}
```

## Serialization

### Basic Types

```cpp
#include <serialize.h>

struct MyData {
    uint32_t version;
    uint256 hash;
    std::vector<uint8_t> data;

    SERIALIZE_METHODS(MyData, obj) {
        READWRITE(obj.version, obj.hash, obj.data);
    }
};

// Serialize to bytes
DataStream ss;
ss << myData;
std::vector<uint8_t> bytes(ss.begin(), ss.end());

// Deserialize
DataStream ss2(bytes);
MyData loaded;
ss2 >> loaded;
```

### Versioned Serialization

```cpp
SERIALIZE_METHODS(MyData, obj) {
    READWRITE(obj.version);
    READWRITE(obj.hash);
    if (obj.version >= 2) {
        READWRITE(obj.newField);
    }
}
```

## Threading

### Mutex Protection

```cpp
#include <sync.h>

class MyClass {
    mutable Mutex m_mutex;
    int m_value GUARDED_BY(m_mutex);

public:
    int GetValue() const {
        LOCK(m_mutex);
        return m_value;
    }

    void SetValue(int v) {
        LOCK(m_mutex);
        m_value = v;
    }
};
```

### Multiple Locks (Deadlock Prevention)

```cpp
// Always lock in consistent order
LOCK2(cs_main, m_mutex);

// Or use AssertLockHeld for documentation
void InternalMethod() EXCLUSIVE_LOCKS_REQUIRED(m_mutex) {
    AssertLockHeld(m_mutex);
    // ...
}
```

## Network Messages

### Sending Messages

```cpp
#include <net/connman.h>

// Send to specific peer
connman.PushMessage(&peer, CNetMsgMaker(peer.GetCommonVersion())
    .Make(MSG_GETDATA, vInv));

// Broadcast to all peers
connman.ForEachNode([&](CNode* pnode) {
    connman.PushMessage(pnode, CNetMsgMaker(pnode->GetCommonVersion())
        .Make(MSG_INV, vInv));
});
```

### Processing Messages

```cpp
void ProcessMessage(CNode& peer, const std::string& msg_type, DataStream& vRecv) {
    if (msg_type == MSG_TX) {
        CTransactionRef tx;
        vRecv >> tx;

        // Validate and process
        if (!AcceptToMempool(tx)) {
            Misbehaving(peer, 10);
            return;
        }
    }
}
```

## Database Operations

### LevelDB Access

```cpp
#include <storage/database.h>

auto db = storage::CreateDatabase("leveldb");
db->Open(path, opts);

// Write
db->Write(key, value);

// Read
std::string value;
if (db->Read(key, value)) {
    // Found
}

// Batch writes
auto batch = db->CreateBatch();
batch->Write(key1, value1);
batch->Write(key2, value2);
batch->Delete(key3);
db->WriteBatch(*batch);
```

### UTXO Access

```cpp
#include <storage/utxoset.h>

storage::UTXOSet utxos;
utxos.Open(datadir);

// Lookup
Coin coin;
if (utxos.GetCoin(outpoint, coin)) {
    CAmount value = coin.GetAmount();
}

// Add/Remove (via cache)
storage::CCoinsViewCache cache(&utxos);
cache.AddCoin(outpoint, coin);
cache.SpendCoin(outpoint);
cache.Flush();
```

## Wallet Operations

### Key Generation

```cpp
#include <wallet/key.h>
#include <wallet/hdchain.h>

// Generate random key
wallet::CKey key;
key.MakeNewKey();

// HD derivation
wallet::HDMasterKey master;
master.SetSeed(seedBytes);

auto path = wallet::HDPath::BIP44(0, 0, 0);  // m/44'/2210'/0'/0/0
wallet::CKey derivedKey;
master.DeriveKey(path, derivedKey);
```

### Transaction Building

```cpp
#include <wallet/transaction_builder.h>

wallet::TransactionBuilder builder;
builder.AddInput(outpoint, prevTxOut);
builder.AddOutput(destScript, amount);
builder.SetFeeRate(feeRate);

auto result = builder.Build(wallet);
if (result) {
    CTransactionRef tx = *result;
}
```

## Script Operations

### Script Building

```cpp
#include <script/script.h>

// P2PKH
CScript p2pkh = CScript()
    << OP_DUP << OP_HASH160
    << ToByteVector(pubkeyHash)
    << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;

// P2SH
CScript p2sh = CScript()
    << OP_HASH160
    << ToByteVector(scriptHash)
    << OP_EQUAL;
```

### Script Verification

```cpp
#include <script/interpreter.h>

TransactionSignatureChecker checker(&tx, inputIndex, amount);
ScriptError error;

bool valid = VerifyScript(
    scriptSig,
    scriptPubKey,
    SCRIPT_VERIFY_ALL,
    checker,
    &error);

if (!valid) {
    LogPrintf("Script error: %s\n", ScriptErrorString(error));
}
```

## Consensus Checks

### Block Validation

```cpp
#include <consensus/validation.h>

BlockValidationState state;

// Header checks
if (!CheckBlockHeader(block.GetBlockHeader(), state, params)) {
    return false;
}

// Full block checks
if (!CheckBlock(block, state, params)) {
    return false;
}

// Contextual checks (needs chainstate)
if (!ContextualCheckBlock(block, state, params, pindexPrev)) {
    return false;
}
```

### Transaction Validation

```cpp
TxValidationState state;

// Basic checks
if (!CheckTransaction(tx, state)) {
    return false;
}

// Context checks (needs UTXO set)
if (!CheckTxInputs(tx, state, view, height)) {
    return false;
}

// Script verification
if (!VerifyAllScripts(tx, view, flags)) {
    return false;
}
```

## RPC Patterns

### Argument Parsing

```cpp
UniValue mycommand(const JSONRPCRequest& request) {
    RPCHelpMan{"mycommand",
        "My command description",
        {
            {"arg1", RPCArg::Type::STR, RPCArg::Optional::NO, "Required string"},
            {"arg2", RPCArg::Type::NUM, RPCArg::Default{10}, "Optional number"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {
            {RPCResult::Type::STR, "result", "The result"},
        }},
        RPCExamples{
            HelpExampleCli("mycommand", "\"value\"")
        },
    }.Check(request);

    std::string arg1 = request.params[0].get_str();
    int arg2 = request.params[1].isNull() ? 10 : request.params[1].getInt<int>();

    UniValue result(UniValue::VOBJ);
    result.pushKV("result", "success");
    return result;
}
```

## Memory Management

### Shared Pointers

```cpp
// Transaction references
CTransactionRef tx = MakeTransactionRef(mtx);

// Block references
std::shared_ptr<const CBlock> pblock = std::make_shared<CBlock>(block);
```

### Object Lifetimes

```cpp
// RAII for cleanup
class ScopedResource {
    Resource* m_resource;
public:
    ScopedResource() : m_resource(Acquire()) {}
    ~ScopedResource() { Release(m_resource); }

    // Non-copyable
    ScopedResource(const ScopedResource&) = delete;
    ScopedResource& operator=(const ScopedResource&) = delete;
};
```
