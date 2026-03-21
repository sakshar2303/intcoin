// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SCRIPT_SIGN_H
#define INTCOIN_SCRIPT_SIGN_H

// GCC 14 false positive: std::map with vector keys triggers spurious warning
// in lexicographical_compare_three_way when optimizing. Safe to ignore.
#if defined(__GNUC__) && __GNUC__ >= 14
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overread"
#endif

#include <script/script.h>
#include <script/interpreter.h>
#include <primitives/transaction.h>

#include <cstdint>
#include <vector>

/**
 * Interface for signing providers.
 *
 * Provides access to private keys and public keys for signing transactions.
 */
class SigningProvider {
public:
    virtual ~SigningProvider() = default;

    /**
     * Get private key for a public key.
     *
     * @param pubkey The public key (2592 bytes for ML-DSA-87)
     * @param key Output: the private key (4896 bytes)
     * @return true if key was found
     */
    virtual bool GetKey(const std::vector<uint8_t>& pubkey,
                        std::vector<uint8_t>& key) const = 0;

    /**
     * Check if we have a private key for this public key.
     */
    virtual bool HaveKey(const std::vector<uint8_t>& pubkey) const = 0;

    /**
     * Get public key from hash (for P2PKH).
     *
     * @param hash The 20-byte public key hash
     * @param pubkey Output: the full public key
     * @return true if found
     */
    virtual bool GetPubKeyByHash(const std::vector<uint8_t>& hash,
                                  std::vector<uint8_t>& pubkey) const {
        return false;
    }

    /**
     * Get redeem script from its hash (for P2SH).
     *
     * @param scripthash The 20-byte script hash (HASH160 of redeem script)
     * @param redeemscript Output: the full redeem script
     * @return true if found
     */
    virtual bool GetRedeemScript(const std::vector<uint8_t>& scripthash,
                                  CScript& redeemscript) const {
        return false;
    }
};

/**
 * Simple signing provider with in-memory keys.
 */
class BasicSigningProvider : public SigningProvider {
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> m_keys;  // pubkey -> privkey
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> m_pubkey_by_hash;  // hash -> pubkey
    std::map<std::vector<uint8_t>, CScript> m_redeemscripts;  // scripthash -> redeemscript

public:
    /**
     * Add a key pair.
     */
    void AddKey(const std::vector<uint8_t>& pubkey, const std::vector<uint8_t>& privkey);

    /**
     * Add a redeem script (for P2SH).
     * The script is automatically indexed by its HASH160.
     */
    void AddRedeemScript(const CScript& redeemscript);

    bool GetKey(const std::vector<uint8_t>& pubkey,
                std::vector<uint8_t>& key) const override;

    bool HaveKey(const std::vector<uint8_t>& pubkey) const override;

    bool GetPubKeyByHash(const std::vector<uint8_t>& hash,
                          std::vector<uint8_t>& pubkey) const override;

    bool GetRedeemScript(const std::vector<uint8_t>& scripthash,
                          CScript& redeemscript) const override;
};

/**
 * Sign a single input of a transaction.
 *
 * @param provider Key provider
 * @param creator Signature creator (provides sighash computation)
 * @param scriptPubKey The output script being spent
 * @param result Output: the signature script (scriptSig)
 * @param sigdata Additional signature data (for witness, etc.)
 * @return true if signing succeeded
 */
struct SignatureData {
    CScript scriptSig;
    std::vector<std::vector<uint8_t>> witness;

    void MergeSignatureData(SignatureData sigdata) {
        if (scriptSig.empty()) scriptSig = std::move(sigdata.scriptSig);
        if (witness.empty()) witness = std::move(sigdata.witness);
    }
};

/**
 * Abstract base class for signature creators.
 */
class BaseSignatureCreator {
public:
    virtual ~BaseSignatureCreator() = default;

    virtual const BaseSignatureChecker& Checker() const = 0;

    /**
     * Create a signature for a public key.
     *
     * @param provider Key provider
     * @param signature Output: the signature
     * @param pubkey The public key to sign with
     * @param scriptCode The script being signed
     * @param sigversion Signature version
     * @return true if signature was created
     */
    virtual bool CreateSig(const SigningProvider& provider,
                           std::vector<uint8_t>& signature,
                           const std::vector<uint8_t>& pubkey,
                           const CScript& scriptCode,
                           uint32_t nHashType = SIGHASH_ALL) const = 0;
};

/**
 * Signature creator for transaction signing.
 */
class TransactionSignatureCreator : public BaseSignatureCreator {
    const CTransaction* m_tx;
    unsigned int m_nIn;
    int64_t m_amount;
    [[maybe_unused]] uint32_t m_nHashType;  // Stored for future extension
    const TransactionSignatureChecker m_checker;

public:
    TransactionSignatureCreator(const CTransaction* tx, unsigned int nIn,
                                 int64_t amount, uint32_t nHashType = SIGHASH_ALL);

    const BaseSignatureChecker& Checker() const override { return m_checker; }

    bool CreateSig(const SigningProvider& provider,
                   std::vector<uint8_t>& signature,
                   const std::vector<uint8_t>& pubkey,
                   const CScript& scriptCode,
                   uint32_t nHashType = SIGHASH_ALL) const override;
};

/**
 * Signature creator for mutable transactions.
 */
class MutableTransactionSignatureCreator : public TransactionSignatureCreator {
    CTransaction m_txTo;

public:
    MutableTransactionSignatureCreator(const CMutableTransaction* tx, unsigned int nIn,
                                        int64_t amount, uint32_t nHashType = SIGHASH_ALL);
};

/**
 * Produce a script that can claim a P2PK output.
 */
bool SignP2PK(const SigningProvider& provider,
              const BaseSignatureCreator& creator,
              const std::vector<uint8_t>& pubkey,
              SignatureData& sigdata);

/**
 * Produce a script that can claim a P2PKH output.
 */
bool SignP2PKH(const SigningProvider& provider,
               const BaseSignatureCreator& creator,
               const std::vector<uint8_t>& pubkeyhash,
               SignatureData& sigdata);

/**
 * Produce a script that can claim a P2SH output.
 *
 * The redeem script must be available in the provider.
 * The redeem script is signed recursively (supports P2SH-P2PK, P2SH-P2PKH, etc.)
 */
bool SignP2SH(const SigningProvider& provider,
              const BaseSignatureCreator& creator,
              const std::vector<uint8_t>& scripthash,
              SignatureData& sigdata);

/**
 * Sign a transaction input.
 *
 * @param provider Key provider
 * @param creator Signature creator
 * @param scriptPubKey The output script being spent
 * @param sigdata Output: signature data
 * @return true if signing succeeded
 */
bool SignScript(const SigningProvider& provider,
                const BaseSignatureCreator& creator,
                const CScript& scriptPubKey,
                SignatureData& sigdata);

/**
 * Sign all inputs of a transaction.
 *
 * @param provider Key provider
 * @param mtx The transaction to sign (modified in place)
 * @param prevOutputs Previous outputs being spent
 * @param nHashType Hash type flags
 * @return true if all inputs were signed
 */
bool SignTransaction(const SigningProvider& provider,
                     CMutableTransaction& mtx,
                     const std::vector<CTxOut>& prevOutputs,
                     uint32_t nHashType = SIGHASH_ALL);

/**
 * Create a standard P2PK (pay to public key) script.
 */
CScript GetP2PKScript(const std::vector<uint8_t>& pubkey);

/**
 * Create a standard P2PKH (pay to public key hash) script.
 */
CScript GetP2PKHScript(const std::vector<uint8_t>& pubkeyhash);

/**
 * Create a standard P2SH (pay to script hash) script.
 */
CScript GetP2SHScript(const std::vector<uint8_t>& scripthash);

/**
 * Create an OP_RETURN data carrier script.
 */
CScript GetNullDataScript(const std::vector<uint8_t>& data);

#if defined(__GNUC__) && __GNUC__ >= 14
#pragma GCC diagnostic pop
#endif

#endif // INTCOIN_SCRIPT_SIGN_H
