// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <script/sign.h>
#include <crypto/crypto.h>

// BasicSigningProvider implementation
void BasicSigningProvider::AddKey(const std::vector<uint8_t>& pubkey,
                                   const std::vector<uint8_t>& privkey) {
    m_keys[pubkey] = privkey;

    // Also store by hash for P2PKH lookup
    auto hash = crypto::Hash160(crypto::ByteSpan{pubkey.data(), pubkey.size()});
    std::vector<uint8_t> hashVec(hash.begin(), hash.end());
    m_pubkey_by_hash[hashVec] = pubkey;
}

bool BasicSigningProvider::GetKey(const std::vector<uint8_t>& pubkey,
                                   std::vector<uint8_t>& key) const {
    auto it = m_keys.find(pubkey);
    if (it != m_keys.end()) {
        key = it->second;
        return true;
    }
    return false;
}

bool BasicSigningProvider::HaveKey(const std::vector<uint8_t>& pubkey) const {
    return m_keys.count(pubkey) > 0;
}

bool BasicSigningProvider::GetPubKeyByHash(const std::vector<uint8_t>& hash,
                                            std::vector<uint8_t>& pubkey) const {
    auto it = m_pubkey_by_hash.find(hash);
    if (it != m_pubkey_by_hash.end()) {
        pubkey = it->second;
        return true;
    }
    return false;
}

void BasicSigningProvider::AddRedeemScript(const CScript& redeemscript) {
    // Store by HASH160 of the redeem script
    auto hash = crypto::Hash160(crypto::ByteSpan{redeemscript.data(), redeemscript.size()});
    std::vector<uint8_t> hashVec(hash.begin(), hash.end());
    m_redeemscripts[hashVec] = redeemscript;
}

bool BasicSigningProvider::GetRedeemScript(const std::vector<uint8_t>& scripthash,
                                            CScript& redeemscript) const {
    auto it = m_redeemscripts.find(scripthash);
    if (it != m_redeemscripts.end()) {
        redeemscript = it->second;
        return true;
    }
    return false;
}

// TransactionSignatureCreator implementation
TransactionSignatureCreator::TransactionSignatureCreator(const CTransaction* tx,
                                                          unsigned int nIn,
                                                          int64_t amount,
                                                          uint32_t nHashType)
    : m_tx(tx), m_nIn(nIn), m_amount(amount), m_nHashType(nHashType),
      m_checker(tx, nIn, amount) {}

bool TransactionSignatureCreator::CreateSig(const SigningProvider& provider,
                                             std::vector<uint8_t>& signature,
                                             const std::vector<uint8_t>& pubkey,
                                             const CScript& scriptCode,
                                             uint32_t nHashType) const {
    // Get the private key
    std::vector<uint8_t> privkey;
    if (!provider.GetKey(pubkey, privkey)) {
        return false;
    }

    // Use provided hash type, or fall back to stored default
    uint32_t hashType = (nHashType != SIGHASH_ALL) ? nHashType : m_nHashType;

    // Compute signature hash
    uint256 sighash = SignatureHash(scriptCode, *m_tx, m_nIn, hashType, m_amount);

    // Sign with Dilithium5
    auto& sig_scheme = crypto::GetSignatureScheme();
    crypto::SignatureBytes sig_bytes;

    crypto::CryptoError err = sig_scheme.Sign(
        crypto::ByteSpan{privkey.data(), privkey.size()},
        crypto::ByteSpan{sighash.data(), sighash.size()},
        sig_bytes
    );

    if (err != crypto::CryptoError::OK) {
        return false;
    }

    // Append hash type to signature
    signature = std::move(sig_bytes);
    signature.push_back(static_cast<uint8_t>(hashType));

    return true;
}

// MutableTransactionSignatureCreator implementation
MutableTransactionSignatureCreator::MutableTransactionSignatureCreator(
    const CMutableTransaction* tx, unsigned int nIn, int64_t amount, uint32_t nHashType)
    : TransactionSignatureCreator(&m_txTo, nIn, amount, nHashType),
      m_txTo(std::vector<CTxIn>(tx->vin), std::vector<CTxOut>(tx->vout),
             tx->nVersion, tx->nLockTime) {}

// Sign P2PK
bool SignP2PK(const SigningProvider& provider,
              const BaseSignatureCreator& creator,
              const std::vector<uint8_t>& pubkey,
              SignatureData& sigdata) {
    std::vector<uint8_t> sig;
    CScript scriptCode;
    scriptCode << pubkey << OP_CHECKSIG_DILITHIUM;

    if (!creator.CreateSig(provider, sig, pubkey, scriptCode)) {
        return false;
    }

    sigdata.scriptSig.clear();
    sigdata.scriptSig << sig;
    return true;
}

// Sign P2PKH
bool SignP2PKH(const SigningProvider& provider,
               const BaseSignatureCreator& creator,
               const std::vector<uint8_t>& pubkeyhash,
               SignatureData& sigdata) {
    // Get pubkey from hash
    std::vector<uint8_t> pubkey;
    if (!provider.GetPubKeyByHash(pubkeyhash, pubkey)) {
        return false;
    }

    std::vector<uint8_t> sig;
    CScript scriptCode;
    scriptCode << OP_DUP << OP_HASH160 << pubkeyhash << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;

    if (!creator.CreateSig(provider, sig, pubkey, scriptCode)) {
        return false;
    }

    sigdata.scriptSig.clear();
    sigdata.scriptSig << sig << pubkey;
    return true;
}

// Sign P2SH
bool SignP2SH(const SigningProvider& provider,
              const BaseSignatureCreator& creator,
              const std::vector<uint8_t>& scripthash,
              SignatureData& sigdata) {
    // Get the redeem script from the provider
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
    // The inner scriptSig contains the signatures/data needed to satisfy the redeem script
    sigdata.scriptSig = innerSigdata.scriptSig;

    // Append the serialized redeem script
    std::vector<uint8_t> serializedRedeemScript(redeemScript.begin(), redeemScript.end());
    sigdata.scriptSig << serializedRedeemScript;

    return true;
}

// Sign a script
bool SignScript(const SigningProvider& provider,
                const BaseSignatureCreator& creator,
                const CScript& scriptPubKey,
                SignatureData& sigdata) {
    std::vector<std::vector<uint8_t>> solutions;
    TxoutType whichType = Solver(scriptPubKey, solutions);

    switch (whichType) {
        case TxoutType::PUBKEY:
            return SignP2PK(provider, creator, solutions[0], sigdata);

        case TxoutType::PUBKEYHASH:
            return SignP2PKH(provider, creator, solutions[0], sigdata);

        case TxoutType::SCRIPTHASH:
            return SignP2SH(provider, creator, solutions[0], sigdata);

        case TxoutType::NULL_DATA:
            // Can't sign OP_RETURN
            return false;

        case TxoutType::NONSTANDARD:
        default:
            return false;
    }
}

// Sign all inputs
bool SignTransaction(const SigningProvider& provider,
                     CMutableTransaction& mtx,
                     const std::vector<CTxOut>& prevOutputs,
                     uint32_t nHashType) {
    if (mtx.vin.size() != prevOutputs.size()) {
        return false;
    }

    bool allSigned = true;

    for (size_t i = 0; i < mtx.vin.size(); i++) {
        // Create immutable transaction for signing
        CTransaction tx(std::vector<CTxIn>(mtx.vin),
                        std::vector<CTxOut>(mtx.vout),
                        mtx.nVersion, mtx.nLockTime);

        TransactionSignatureCreator creator(&tx, static_cast<unsigned int>(i),
                                             prevOutputs[i].nValue, nHashType);

        CScript scriptPubKey(prevOutputs[i].scriptPubKey.begin(),
                              prevOutputs[i].scriptPubKey.end());

        SignatureData sigdata;
        if (SignScript(provider, creator, scriptPubKey, sigdata)) {
            mtx.vin[i].scriptSig.assign(sigdata.scriptSig.begin(), sigdata.scriptSig.end());
        } else {
            allSigned = false;
        }
    }

    return allSigned;
}

// Standard script creators
CScript GetP2PKScript(const std::vector<uint8_t>& pubkey) {
    CScript script;
    script << pubkey << OP_CHECKSIG_DILITHIUM;
    return script;
}

CScript GetP2PKHScript(const std::vector<uint8_t>& pubkeyhash) {
    CScript script;
    script << OP_DUP << OP_HASH160 << pubkeyhash << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;
    return script;
}

CScript GetP2SHScript(const std::vector<uint8_t>& scripthash) {
    CScript script;
    script << OP_HASH160 << scripthash << OP_EQUAL;
    return script;
}

CScript GetNullDataScript(const std::vector<uint8_t>& data) {
    CScript script;
    script << OP_RETURN << data;
    return script;
}
