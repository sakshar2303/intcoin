// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_WALLET_H
#define INTCOIN_RPC_WALLET_H

#include <rpc/server.h>
#include <wallet/wallet.h>
#include <wallet/txbuilder.h>
#include <wallet/walletdb.h>
#include <wallet/walletmanager.h>

#include <memory>

// Forward declaration (in global namespace)
namespace node { class Node; }

namespace rpc {

// Forward declarations
class RPCServer;

/**
 * Wallet context for RPC commands.
 *
 * Provides access to wallet functionality for RPC handlers.
 */
struct WalletContext {
    wallet::WalletDB* walletdb{nullptr};
    wallet::WalletUTXOSet* utxoset{nullptr};
    wallet::WalletManager* manager{nullptr};  // Full wallet manager (BIP 329 labels, etc.)
    std::function<int()> getChainHeight;
    std::function<wallet::CTxDestination()> getChangeAddress;

    // Key management
    std::map<wallet::CKeyID, wallet::CKey>* keys{nullptr};
    std::map<wallet::CKeyID, wallet::CPubKey>* pubkeys{nullptr};

    bool IsValid() const { return walletdb != nullptr; }
    bool HasManager() const { return manager != nullptr; }
};

/**
 * Set the wallet context for RPC commands.
 */
void SetWalletContext(WalletContext* ctx);

/**
 * Get the wallet context.
 */
WalletContext* GetWalletContext();

/**
 * Set the node pointer for wallet RPC commands.
 * Required for createwallet to access wallet directory and create new wallets.
 */
void SetWalletNode(node::Node* node);

/**
 * Get the node pointer.
 */
node::Node* GetWalletNode();

// ============================================================================
// Wallet RPC Commands
// ============================================================================

/**
 * getnewaddress - Generate a new address.
 *
 * Arguments:
 *   1. label    (string, optional) Label for the address
 *   2. type     (string, optional) Address type: "p2pkh" (default)
 *
 * Returns: (string) The new address
 */
JSONValue getnewaddress(const JSONRPCRequest& request);

/**
 * getaddressinfo - Get information about an address.
 *
 * Arguments:
 *   1. address  (string, required) The address to query
 *
 * Returns: (object) Address information
 */
JSONValue getaddressinfo(const JSONRPCRequest& request);

/**
 * listaddresses - List all addresses in the wallet.
 *
 * Returns: (array) Array of address objects
 */
JSONValue listaddresses(const JSONRPCRequest& request);

/**
 * getbalance - Get wallet balance.
 *
 * Arguments:
 *   1. minconf  (number, optional) Minimum confirmations (default: 1)
 *
 * Returns: (number) Balance in INT
 */
JSONValue getbalance(const JSONRPCRequest& request);

/**
 * getunconfirmedbalance - Get unconfirmed balance.
 *
 * Returns: (number) Unconfirmed balance in INT
 */
JSONValue getunconfirmedbalance(const JSONRPCRequest& request);

/**
 * listunspent - List unspent transaction outputs.
 *
 * Arguments:
 *   1. minconf    (number, optional) Minimum confirmations (default: 1)
 *   2. maxconf    (number, optional) Maximum confirmations (default: 9999999)
 *   3. addresses  (array, optional) Filter by addresses
 *
 * Returns: (array) Array of unspent outputs
 */
JSONValue listunspent(const JSONRPCRequest& request);

/**
 * sendtoaddress - Send INT to an address.
 *
 * Arguments:
 *   1. address       (string, required) Destination address
 *   2. amount        (number, required) Amount in INT
 *   3. comment       (string, optional) Comment for tx
 *   4. subtractfee   (bool, optional) Subtract fee from amount (default: false)
 *
 * Returns: (string) Transaction ID
 */
JSONValue sendtoaddress(const JSONRPCRequest& request);

/**
 * sendmany - Send to multiple addresses.
 *
 * Arguments:
 *   1. amounts       (object, required) {"address": amount, ...}
 *   2. minconf       (number, optional) Minimum confirmations (default: 1)
 *   3. comment       (string, optional) Comment for tx
 *   4. subtractfee   (array, optional) Addresses to subtract fee from
 *
 * Returns: (string) Transaction ID
 */
JSONValue sendmany(const JSONRPCRequest& request);

/**
 * gettransaction - Get transaction details from wallet.
 *
 * Arguments:
 *   1. txid         (string, required) Transaction ID
 *   2. verbose      (bool, optional) Include decoded tx (default: false)
 *
 * Returns: (object) Transaction details
 */
JSONValue gettransaction(const JSONRPCRequest& request);

/**
 * listtransactions - List wallet transactions.
 *
 * Arguments:
 *   1. count        (number, optional) Number to return (default: 10)
 *   2. skip         (number, optional) Number to skip (default: 0)
 *
 * Returns: (array) Array of transactions
 */
JSONValue listtransactions(const JSONRPCRequest& request);

/**
 * signmessage - Sign a message with a private key.
 *
 * Arguments:
 *   1. address      (string, required) Address to sign with
 *   2. message      (string, required) Message to sign
 *
 * Returns: (string) Base64-encoded signature
 */
JSONValue signmessage(const JSONRPCRequest& request);

/**
 * verifymessage - Verify a signed message.
 *
 * Arguments:
 *   1. address      (string, required) Address that signed
 *   2. signature    (string, required) Base64-encoded signature
 *   3. message      (string, required) Original message
 *
 * Returns: (bool) True if signature is valid
 */
JSONValue verifymessage(const JSONRPCRequest& request);

/**
 * dumpprivkey - Dump private key for an address.
 *
 * Arguments:
 *   1. address      (string, required) Address to dump key for
 *
 * Returns: (string) Hex-encoded private key
 */
JSONValue dumpprivkey(const JSONRPCRequest& request);

/**
 * importprivkey - Import a private key.
 *
 * Arguments:
 *   1. privkey      (string, required) Hex-encoded private key
 *   2. label        (string, optional) Label for the key
 *   3. rescan       (bool, optional) Rescan blockchain (default: true)
 *
 * Returns: (null)
 */
JSONValue importprivkey(const JSONRPCRequest& request);

/**
 * getwalletinfo - Get wallet state info.
 *
 * Returns: (object) Wallet information
 */
JSONValue getwalletinfo(const JSONRPCRequest& request);

// ============================================================================
// Payment Codes (IIP-47)
// ============================================================================

/**
 * createpaymentcode - Create a reusable payment code.
 *
 * Generates a Kyber1024-based payment code for receiving payments
 * without address reuse.
 *
 * Returns: (object) Payment code information
 */
JSONValue createpaymentcode(const JSONRPCRequest& request);

/**
 * getpaymentcode - Get the wallet's reusable payment code.
 *
 * Returns: (object) Payment code information
 */
JSONValue getpaymentcode(const JSONRPCRequest& request);

/**
 * decodepaymentcode - Decode a payment code string.
 *
 * Arguments:
 *   1. paymentcode  (string, required) Payment code to decode
 *
 * Returns: (object) Decoded payment code information
 */
JSONValue decodepaymentcode(const JSONRPCRequest& request);

/**
 * listpaymentcodenotifications - List payment code notifications.
 *
 * Returns: (array) All notifications received from senders
 */
JSONValue listpaymentcodenotifications(const JSONRPCRequest& request);

/**
 * getpaymentcodeaddress - Derive payment address from notification.
 *
 * Arguments:
 *   1. identifier  (string, required) 4-byte sender identifier (hex)
 *   2. index       (number, required) Address index (0, 1, 2, ...)
 *
 * Returns: (object) Address information
 */
JSONValue getpaymentcodeaddress(const JSONRPCRequest& request);

/**
 * sendfaucet - Send faucet coins (testnet/signet only).
 *
 * Arguments:
 *   1. address  (string, required) Destination address
 *
 * Returns: (string) Transaction ID
 */
JSONValue sendfaucet(const JSONRPCRequest& request);

/**
 * Register wallet RPC commands with the server.
 */
void RegisterWalletRPCCommands(RPCServer& server);

/**
 * Stop the wallet auto-lock timer thread.
 * Should be called during node shutdown.
 */
void StopAutoLockThread();

} // namespace rpc

#endif // INTCOIN_RPC_WALLET_H
