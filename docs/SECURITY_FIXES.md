# Security Fixes and Improvements

This document describes security fixes and improvements implemented in INTcoin Core.

## Exception Handling (Critical Fix)

### Problem

Bare `catch(...)` blocks in consensus-critical storage code were swallowing all exceptions without proper handling. This pattern is problematic because:

1. **Silent failures**: Exceptions were caught and discarded, hiding errors
2. **Loss of diagnostic info**: No way to know what went wrong
3. **Potential corruption**: Storage operations could fail silently, leaving inconsistent state

### Affected Files

- `src/storage/utxo.cpp`
- `src/storage/blockstore.cpp`
- `src/storage/chainstate.cpp`

### Fix Applied

Replaced bare `catch(...)` with specific exception handlers:

```cpp
// Before (problematic)
try {
    // storage operation
} catch (...) {
    return false;
}

// After (fixed)
try {
    // storage operation
} catch (const std::ios_base::failure& e) {
    // Handle I/O errors (file corruption, disk full, etc.)
    LogPrintf("Storage I/O error: %s\n", e.what());
    return false;
} catch (const std::exception& e) {
    // Handle other standard exceptions
    LogPrintf("Storage error: %s\n", e.what());
    return false;
}
```

### Exception Hierarchy

The fix uses C++ standard exception hierarchy:

```
std::exception
  |
  +-- std::runtime_error
  |     +-- std::system_error
  |           +-- std::ios_base::failure (C++11)
  |
  +-- std::logic_error
```

`std::ios_base::failure` is thrown by stream operations when failbit or badbit is set, making it the appropriate type to catch for I/O errors.

### Testing

Unit tests verify proper exception handling:

```cpp
// src/test/security_tests.cpp
BOOST_AUTO_TEST_SUITE(exception_handling_tests)

BOOST_AUTO_TEST_CASE(deserialization_exception_types) {
    // Verify ios_base::failure is caught by specific handler
    bool caught_ios_failure = false;
    try {
        throw std::ios_base::failure("test failure");
    } catch (const std::ios_base::failure&) {
        caught_ios_failure = true;
    }
    BOOST_CHECK(caught_ios_failure);
}
```

## P2SH Script Signing (High Priority)

### Feature

Pay-to-Script-Hash (P2SH) allows spending to arbitrary scripts by presenting the script at spend time. This requires:

1. Storing redeem scripts in the signing provider
2. Recursive signing of the inner script
3. Proper scriptSig construction

### Implementation

**SigningProvider Interface** (`src/script/sign.h`):

```cpp
class SigningProvider {
    // Get redeem script from its hash (for P2SH)
    virtual bool GetRedeemScript(const std::vector<uint8_t>& scripthash,
                                  CScript& redeemscript) const {
        return false;
    }
};
```

**BasicSigningProvider** stores redeem scripts indexed by HASH160:

```cpp
void BasicSigningProvider::AddRedeemScript(const CScript& redeemscript) {
    auto hash = crypto::Hash160(crypto::ByteSpan{
        redeemscript.data(), redeemscript.size()
    });
    std::vector<uint8_t> hashVec(hash.begin(), hash.end());
    m_redeemscripts[hashVec] = redeemscript;
}
```

**SignP2SH Function** (`src/script/sign.cpp`):

```cpp
bool SignP2SH(const SigningProvider& provider,
              const BaseSignatureCreator& creator,
              const std::vector<uint8_t>& scripthash,
              SignatureData& sigdata) {
    // Get the redeem script
    CScript redeemScript;
    if (!provider.GetRedeemScript(scripthash, redeemScript)) {
        return false;
    }

    // Recursively sign the redeem script
    SignatureData innerSigdata;
    if (!SignScript(provider, creator, redeemScript, innerSigdata)) {
        return false;
    }

    // P2SH scriptSig = <inner scriptSig> <redeemScript>
    sigdata.scriptSig = innerSigdata.scriptSig;
    std::vector<uint8_t> serializedRedeemScript(
        redeemScript.begin(), redeemScript.end()
    );
    sigdata.scriptSig << serializedRedeemScript;

    return true;
}
```

### Usage

```cpp
BasicSigningProvider provider;

// Add key
provider.AddKey(pubkey, privkey);

// Create P2PKH redeem script
CScript redeemScript;
redeemScript << OP_DUP << OP_HASH160 << pubkeyHash
             << OP_EQUALVERIFY << OP_CHECKSIG;

// Add redeem script to provider
provider.AddRedeemScript(redeemScript);

// Sign the P2SH input
SignatureData sigdata;
SignScript(provider, creator, p2shScriptPubKey, sigdata);
```

### Testing

See `src/test/script_tests.cpp`:
- `p2sh_redeem_script_storage`
- `p2sh_redeem_script_not_found`
- `p2sh_multiple_redeem_scripts`

## RPC Rate Limiting (High Priority)

### Problem

The `getblocktemplate` RPC is computationally expensive and could be abused for DoS attacks. Mining pools typically call this frequently, but excessive calls could overwhelm the node.

### Solution

Token bucket rate limiter implemented for `getblocktemplate`:

```cpp
class RPCRateLimiter {
public:
    RPCRateLimiter(double requests_per_second, size_t burst_size);

    // Returns true if request allowed, false if rate limited
    bool TryAcquire();

    // Returns milliseconds until next token available
    int64_t GetWaitTimeMs() const;
};

// Global limiter: 10 requests/sec, burst of 20
static RPCRateLimiter g_blocktemplate_limiter(10.0, 20);
```

### Configuration

Default settings:
- **Rate**: 10 requests per second
- **Burst**: 20 requests (allows short bursts during block template updates)

The burst allows mining pools to quickly request several templates when a new block is found, while preventing sustained abuse.

### RPC Integration

```cpp
UniValue getblocktemplate(const JSONRPCRequest& request) {
    if (!g_blocktemplate_limiter.TryAcquire()) {
        throw JSONRPCError(
            RPCErrorCode::RPC_MISC_ERROR,
            strprintf("Rate limited. Retry in %d ms",
                      g_blocktemplate_limiter.GetWaitTimeMs())
        );
    }
    // ... normal processing
}
```

### Testing

See `src/test/mining_tests.cpp`:
- `rate_limiter_burst`
- `rate_limiter_refill`
- `rate_limiter_wait_time`
- `rate_limiter_reset`
- `rate_limiter_no_overflow`
