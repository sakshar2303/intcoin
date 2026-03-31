// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/wallet.h>

#include <consensus/amount.h>
#include <crypto/crypto.h>
#include <net/params.h>
#include <node/node.h>
#include <policy/rbf.h>
#include <primitives/address.h>
#include <pst/pst.h>
#include <script/interpreter.h>
#include <util/logging.h>
#include <wallet/hdchain.h>
#include <wallet/labels.h>
#include <wallet/paymentcode.h>
#include <wallet/txbuilder.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <chrono>
#include <iomanip>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

namespace rpc {

// Global wallet context with thread-safe access
static WalletContext* g_wallet_ctx = nullptr;
static std::mutex g_wallet_ctx_mutex;

// Node pointer for wallet creation
static node::Node* g_wallet_node = nullptr;

// Auto-lock timer state
static std::atomic<bool> g_autolock_running{false};
static std::atomic<int64_t> g_autolock_deadline{0};  // Unix timestamp when wallet should lock
static std::thread g_autolock_thread;
static std::mutex g_autolock_mutex;

/**
 * Background thread that monitors the auto-lock deadline.
 * Locks the wallet when the deadline is reached.
 */
static void AutoLockThread()
{
    while (g_autolock_running.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));

        int64_t deadline = g_autolock_deadline.load();
        if (deadline > 0) {
            auto now = std::chrono::system_clock::now();
            int64_t currentTime = std::chrono::duration_cast<std::chrono::seconds>(
                now.time_since_epoch()).count();

            if (currentTime >= deadline) {
                // Time to lock
                std::lock_guard<std::mutex> lock(g_wallet_ctx_mutex);
                if (g_wallet_ctx && g_wallet_ctx->manager) {
                    g_wallet_ctx->manager->Lock();
                    LOG_INFO(logging::Category::WALLET, "Wallet auto-locked after timeout");
                }
                g_autolock_deadline.store(0);
            }
        }
    }
}

/**
 * Start the auto-lock timer thread if not already running.
 */
static void StartAutoLockThread()
{
    std::lock_guard<std::mutex> lock(g_autolock_mutex);
    if (!g_autolock_running.load()) {
        g_autolock_running.store(true);
        g_autolock_thread = std::thread(AutoLockThread);
    }
}

/**
 * Stop the auto-lock timer thread.
 */
void StopAutoLockThread()
{
    if (g_autolock_running.load()) {
        g_autolock_running.store(false);
        if (g_autolock_thread.joinable()) {
            g_autolock_thread.join();
        }
    }
}

/**
 * Schedule wallet auto-lock after the specified number of seconds.
 */
static void ScheduleAutoLock(int64_t timeoutSeconds)
{
    StartAutoLockThread();

    auto now = std::chrono::system_clock::now();
    int64_t deadline = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count() + timeoutSeconds;

    g_autolock_deadline.store(deadline);
}

/**
 * Cancel any pending auto-lock.
 */
static void CancelAutoLock()
{
    g_autolock_deadline.store(0);
}

// Sets the global wallet context for RPC operations.
// Note: The context object must outlive all RPC calls (typically program lifetime).
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
void SetWalletContext(WalletContext* ctx)
{
    std::lock_guard<std::mutex> lock(g_wallet_ctx_mutex);
    g_wallet_ctx = ctx; // lgtm [cpp/stack-address-escape] - ctx owned by caller, not stack
}

WalletContext* GetWalletContext()
{
    std::lock_guard<std::mutex> lock(g_wallet_ctx_mutex);
    return g_wallet_ctx;
}

// Sets the global node pointer for wallet RPC operations.
// Note: The node object must outlive all RPC calls (typically program lifetime).
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
void SetWalletNode(node::Node* node)
{
    g_wallet_node = node; // lgtm [cpp/stack-address-escape] - node owned by caller, not stack
}

node::Node* GetWalletNode()
{
    return g_wallet_node;
}

static WalletContext& EnsureWalletContext()
{
    std::lock_guard<std::mutex> lock(g_wallet_ctx_mutex);
    if (!g_wallet_ctx || !g_wallet_ctx->IsValid()) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not loaded");
    }
    return *g_wallet_ctx;
}

// ============================================================================
// Helper functions
// ============================================================================

static std::string EncodeAddress(const wallet::CTxDestination& dest)
{
    const auto& params = net::GetChainParams(net::GetSelectedChain());
    const std::string& hrp = params.bech32_hrp;

    if (std::holds_alternative<wallet::CKeyID>(dest)) {
        const auto& keyId = std::get<wallet::CKeyID>(dest);
        return EncodeHash160(keyId, hrp + "1q");
    }
    if (std::holds_alternative<wallet::CScriptID>(dest)) {
        const auto& scriptId = std::get<wallet::CScriptID>(dest);
        return EncodeHash160(scriptId, hrp + "1s");
    }
    return "";
}

static bool DecodeAddress(const std::string& str, wallet::CTxDestination& dest)
{
    uint160 hash;
    bool isPubkeyHash;
    if (!DecodeHash160(str, hash, isPubkeyHash)) {
        return false;
    }
    if (isPubkeyHash) {
        dest = wallet::CKeyID(hash);
    } else {
        dest = wallet::CScriptID(hash);
    }
    return true;
}

static std::string HexEncode(const uint8_t* data, size_t len)
{
    std::ostringstream ss;
    for (size_t i = 0; i < len; ++i) {
        ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(data[i]);
    }
    return ss.str();
}

static std::optional<std::vector<uint8_t>> HexDecode(const std::string& hex)
{
    // Reject odd-length strings
    if (hex.length() % 2 != 0) {
        return std::nullopt;
    }

    std::vector<uint8_t> result;
    result.reserve(hex.length() / 2);

    for (size_t i = 0; i < hex.length(); i += 2) {
        uint8_t byte = 0;
        for (int j = 0; j < 2; ++j) {
            char c = hex[i + j];
            byte <<= 4;
            if (c >= '0' && c <= '9') {
                byte |= (c - '0');
            } else if (c >= 'a' && c <= 'f') {
                byte |= (c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                byte |= (c - 'A' + 10);
            } else {
                // Invalid hex character
                return std::nullopt;
            }
        }
        result.push_back(byte);
    }
    return result;
}

// Base64 encoding for signatures
static const char* BASE64_CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string Base64Encode(const std::vector<uint8_t>& data)
{
    std::string result;
    int val = 0;
    int valb = -6;

    for (uint8_t c : data) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            result.push_back(BASE64_CHARS[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }

    if (valb > -6) {
        result.push_back(BASE64_CHARS[((val << 8) >> (valb + 8)) & 0x3F]);
    }

    while (result.size() % 4) {
        result.push_back('=');
    }

    return result;
}

static std::optional<std::vector<uint8_t>> Base64Decode(const std::string& encoded)
{
    std::vector<uint8_t> result;
    int val = 0;
    int valb = -8;

    for (char c : encoded) {
        if (c == '=') break;  // Padding

        const char* p = std::strchr(BASE64_CHARS, c);
        if (!p) {
            // Security: Invalid character - return error instead of skipping
            return std::nullopt;
        }
        val = (val << 6) + static_cast<int>(p - BASE64_CHARS);
        valb += 6;
        if (valb >= 0) {
            result.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return result;
}

// ============================================================================
// getnewaddress
// ============================================================================

// Security: Maximum label size to prevent resource exhaustion
static constexpr size_t MAX_LABEL_SIZE = 256;

JSONValue getnewaddress(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getnewaddress",
        "Entering getnewaddress");

    auto& ctx = EnsureWalletContext();

    std::string label;
    if (request.paramCount() >= 1 && request.getParam(0).isString()) {
        label = request.getParam(0).getString();
        // Security: Limit label size
        if (label.size() > MAX_LABEL_SIZE) {
            logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getnewaddress",
                "Label too long: size=" + std::to_string(label.size()));
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Label exceeds maximum length of " + std::to_string(MAX_LABEL_SIZE) + " characters");
        }
    }

    // Generate new key
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getnewaddress",
        "Generating new key pair");
    wallet::CKey key;
    if (!key.MakeNewKey()) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getnewaddress",
            "Key generation failed");
        throw JSONRPCError(RPCErrorCode::WALLET_KEYPOOL_RAN_OUT, "Failed to generate key");
    }

    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyId(pubkey);

    // Store key in wallet context
    if (ctx.keys) {
        (*ctx.keys)[keyId] = std::move(key);
    }
    if (ctx.pubkeys) {
        (*ctx.pubkeys)[keyId] = pubkey;
    }

    // Store in database
    if (ctx.walletdb) {
        std::vector<uint8_t> keyData(key.begin(), key.end());
        auto writeResult = ctx.walletdb->WriteKey(keyId, keyData, pubkey);
        if (writeResult != wallet::WalletError::OK) {
            logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getnewaddress",
                "Failed to write key to database: error=" + std::string(wallet::WalletErrorString(writeResult)));
        }

        wallet::CTxDestination dest = keyId;
        if (!label.empty()) {
            ctx.walletdb->WriteAddressLabel(dest, label);
        }
        ctx.walletdb->WriteAddressPurpose(dest, "receive");
    }

    std::string address = EncodeAddress(keyId);
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getnewaddress",
        "Generated new address: " + address.substr(0, 20) + "...");
    return JSONValue{address};
}

// ============================================================================
// getaddressinfo
// ============================================================================

JSONValue getaddressinfo(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing address parameter");
    }

    auto& ctx = EnsureWalletContext();
    std::string addrStr = request.getParam(0).getString();

    wallet::CTxDestination dest;
    if (!DecodeAddress(addrStr, dest)) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    JSONObject result;
    result.emplace_back("address", JSONValue{addrStr});

    bool ismine = false;
    bool iswatchonly = false;
    std::string scriptType = "unknown";

    if (std::holds_alternative<wallet::CKeyID>(dest)) {
        const auto& keyId = std::get<wallet::CKeyID>(dest);
        scriptType = "pubkeyhash";

        if (ctx.keys && ctx.keys->count(keyId)) {
            ismine = true;
        } else if (ctx.walletdb && ctx.walletdb->HaveKey(keyId)) {
            ismine = true;
        }
    } else if (std::holds_alternative<wallet::CScriptID>(dest)) {
        scriptType = "scripthash";
    }

    result.emplace_back("scriptPubKey", JSONValue{wallet::GetScriptForDestination(dest).ToString()});
    result.emplace_back("ismine", JSONValue{ismine});
    result.emplace_back("iswatchonly", JSONValue{iswatchonly});
    result.emplace_back("isscript", JSONValue{std::holds_alternative<wallet::CScriptID>(dest)});
    result.emplace_back("type", JSONValue{scriptType});

    // Get label from address book
    if (ctx.walletdb) {
        auto addressBook = ctx.walletdb->GetAddressBook();
        for (const auto& entry : addressBook) {
            if (entry.dest == dest) {
                result.emplace_back("label", JSONValue{entry.label});
                result.emplace_back("purpose", JSONValue{entry.purpose});
                break;
            }
        }
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// listaddresses
// ============================================================================

JSONValue listaddresses(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    JSONArray result;

    if (ctx.walletdb) {
        auto keys = ctx.walletdb->GetKeys();
        auto addressBook = ctx.walletdb->GetAddressBook();

        for (const auto& keyId : keys) {
            JSONObject addrObj;
            wallet::CTxDestination dest = keyId;
            addrObj.emplace_back("address", JSONValue{EncodeAddress(dest)});

            // Find label/purpose
            for (const auto& entry : addressBook) {
                if (entry.dest == dest) {
                    addrObj.emplace_back("label", JSONValue{entry.label});
                    addrObj.emplace_back("purpose", JSONValue{entry.purpose});
                    break;
                }
            }

            result.push_back(JSONValue{std::move(addrObj)});
        }
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getbalance
// ============================================================================

JSONValue getbalance(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getbalance",
        "Entering getbalance");

    auto& ctx = EnsureWalletContext();

    int minconf = 1;
    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        minconf = static_cast<int>(request.getParam(0).getInt());
    }

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getbalance",
        "Calculating balance: minconf=" + std::to_string(minconf));

    if (!ctx.utxoset || !ctx.getChainHeight) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getbalance",
            "UTXO set not available");
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    int chainHeight = ctx.getChainHeight();
    CAmount balance = 0;
    size_t coinCount = 0;

    ctx.utxoset->ForEachCoin([&](const wallet::Coin& coin) {
        int conf = chainHeight - coin.nHeight + 1;
        if (conf >= minconf && coin.IsSpendable(chainHeight)) {
            balance += coin.GetValue();
            coinCount++;
        }
    });

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:getbalance",
        "Balance calculated: balance=" + std::to_string(balance) +
        " coins=" + std::to_string(coinCount) +
        " chain_height=" + std::to_string(chainHeight));

    return JSONValue{static_cast<double>(balance) / COIN};
}

// ============================================================================
// getunconfirmedbalance
// ============================================================================

JSONValue getunconfirmedbalance(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    if (!ctx.utxoset || !ctx.getChainHeight) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    int chainHeight = ctx.getChainHeight();
    CAmount unconfirmed = 0;

    ctx.utxoset->ForEachCoin([&](const wallet::Coin& coin) {
        if (coin.nHeight < 0 || coin.nHeight > chainHeight) {
            unconfirmed += coin.GetValue();
        }
    });

    return JSONValue{static_cast<double>(unconfirmed) / COIN};
}

// ============================================================================
// listunspent
// ============================================================================

JSONValue listunspent(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    int minconf = 1;
    int maxconf = 9999999;

    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        minconf = static_cast<int>(request.getParam(0).getInt());
    }
    if (request.paramCount() >= 2 && request.getParam(1).isInt()) {
        maxconf = static_cast<int>(request.getParam(1).getInt());
    }

    if (!ctx.utxoset || !ctx.getChainHeight) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    int chainHeight = ctx.getChainHeight();
    JSONArray result;

    ctx.utxoset->ForEachCoin([&](const wallet::Coin& coin) {
        int conf = coin.nHeight < 0 ? 0 : chainHeight - coin.nHeight + 1;

        if (conf >= minconf && conf <= maxconf) {
            JSONObject utxo;
            utxo.emplace_back("txid", JSONValue{coin.outpoint.hash.ToString()});
            utxo.emplace_back("vout", JSONValue{static_cast<int64_t>(coin.outpoint.n)});
            utxo.emplace_back("amount", JSONValue{static_cast<double>(coin.GetValue()) / COIN});
            utxo.emplace_back("confirmations", JSONValue{conf});
            utxo.emplace_back("spendable", JSONValue{coin.IsSpendable(chainHeight)});
            utxo.emplace_back("solvable", JSONValue{true});
            utxo.emplace_back("safe", JSONValue{conf > 0});

            result.push_back(JSONValue{std::move(utxo)});
        }
    });

    return JSONValue{std::move(result)};
}

// ============================================================================
// sendtoaddress
// ============================================================================

JSONValue sendtoaddress(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
        "Entering sendtoaddress");

    if (request.paramCount() < 2) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "Invalid params: param_count=" + std::to_string(request.paramCount()));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing address or amount");
    }

    auto& ctx = EnsureWalletContext();

    if (!request.getParam(0).isString()) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "Invalid address parameter type");
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid address");
    }
    std::string addrStr = request.getParam(0).getString();

    wallet::CTxDestination dest;
    if (!DecodeAddress(addrStr, dest)) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "Failed to decode address: " + addrStr);
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    CAmount amount = 0;
    if (request.getParam(1).isInt()) {
        int64_t rawAmount = request.getParam(1).getInt();
        // Security: Check for overflow before multiplication
        if (rawAmount < 0 || rawAmount > MAX_MONEY / COIN) {
            logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
                "Amount overflow: raw=" + std::to_string(rawAmount));
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Amount out of range");
        }
        amount = rawAmount * COIN;
    } else if (request.getParam(1).isDouble()) {
        double rawAmount = request.getParam(1).getDouble();
        // Security: Validate range before conversion
        if (rawAmount < 0 || rawAmount > static_cast<double>(MAX_MONEY / COIN)) {
            logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
                "Amount overflow: raw=" + std::to_string(rawAmount));
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Amount out of range");
        }
        amount = static_cast<CAmount>(rawAmount * COIN);
    } else {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "Invalid amount parameter type");
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid amount");
    }

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
        "Sending: address=" + addrStr.substr(0, 20) + "... amount=" + std::to_string(amount));

    if (amount <= 0) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "Amount must be positive: " + std::to_string(amount));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Amount must be positive");
    }
    if (!MoneyRange(amount)) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "Amount out of valid money range: " + std::to_string(amount));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Amount out of valid money range");
    }

    bool subtractFee = false;
    if (request.paramCount() >= 4 && request.getParam(3).isBool()) {
        subtractFee = request.getParam(3).getBool();
    }

    if (!ctx.utxoset || !ctx.getChainHeight) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "UTXO set or chain height not available");
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    // Get spendable coins
    int chainHeight = ctx.getChainHeight();
    auto coins = ctx.utxoset->GetSpendableCoins(chainHeight);

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
        "Found spendable coins: count=" + std::to_string(coins.size()) +
        " chain_height=" + std::to_string(chainHeight));

    if (coins.empty()) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "No spendable coins available");
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS, "No spendable coins");
    }

    // Create signing provider
    class WalletSigningProvider : public wallet::SigningProvider {
    public:
        WalletSigningProvider(WalletContext& ctx) : m_ctx(ctx) {}

        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override {
            // Note: CKey is non-copyable, so we always read from DB
            // even if the key is in the in-memory cache
            if (m_ctx.walletdb) {
                std::vector<uint8_t> keyData;
                if (m_ctx.walletdb->ReadKey(keyId, keyData) == wallet::WalletError::OK) {
                    wallet::CPubKey pubkey;
                    if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                        wallet::CKey key;
                        if (key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size())) {
                            return key;
                        }
                    }
                }
            }
            return std::nullopt;
        }

        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.pubkeys && m_ctx.pubkeys->count(keyId)) {
                return m_ctx.pubkeys->at(keyId);
            }
            if (m_ctx.walletdb) {
                wallet::CPubKey pubkey;
                if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                    return pubkey;
                }
            }
            return std::nullopt;
        }

        bool HaveKey(const wallet::CTxDestination& dest) const override {
            if (std::holds_alternative<wallet::CKeyID>(dest)) {
                const auto& keyId = std::get<wallet::CKeyID>(dest);
                if (m_ctx.keys && m_ctx.keys->count(keyId)) return true;
                if (m_ctx.walletdb) return m_ctx.walletdb->HaveKey(keyId);
            }
            return false;
        }

    private:
        WalletContext& m_ctx;
    };

    WalletSigningProvider provider(ctx);

    // Build recipient
    wallet::Recipient recipient{dest, amount, subtractFee};

    // Get change address
    wallet::CTxDestination changeAddr;
    if (ctx.getChangeAddress) {
        changeAddr = ctx.getChangeAddress();
    } else {
        // Use first available address as change
        if (ctx.walletdb) {
            auto keys = ctx.walletdb->GetKeys();
            if (!keys.empty()) {
                changeAddr = keys[0];
            }
        }
    }

    wallet::TransactionBuildOptions options;
    options.changeAddress = changeAddr;
    options.sign = true;

    // Build transaction
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
        "Building transaction with sign=" + std::string(options.sign ? "true" : "false"));

    auto result = wallet::TransactionBuilder::Build({recipient}, coins, provider, options);

    if (!result.success) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
            "Transaction build failed: " + result.error);
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, result.error);
    }

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:sendtoaddress",
        "Transaction built: txid=" + result.tx->GetHash().ToString().substr(0, 16) + "..." +
        " used_coins=" + std::to_string(result.usedCoins.size()) +
        " fee=" + std::to_string(result.fee));

    // Mark used coins as spent
    for (const auto& coin : result.usedCoins) {
        ctx.utxoset->SpendCoin(coin.outpoint);
    }

    return JSONValue{result.tx->GetHash().ToString()};
}

// ============================================================================
// sendmany
// ============================================================================

JSONValue sendmany(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isObject()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing amounts object");
    }

    auto& ctx = EnsureWalletContext();

    const auto& amounts = request.getParam(0).getObject();
    std::vector<wallet::Recipient> recipients;

    for (const auto& [addrStr, value] : amounts) {
        wallet::CTxDestination dest;
        if (!DecodeAddress(addrStr, dest)) {
            throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address: " + addrStr);
        }

        CAmount amount = 0;
        if (value.isInt()) {
            int64_t rawAmount = value.getInt();
            // Security: Check for overflow before multiplication
            if (rawAmount < 0 || rawAmount > MAX_MONEY / COIN) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Amount out of range for " + addrStr);
            }
            amount = rawAmount * COIN;
        } else if (value.isDouble()) {
            double rawAmount = value.getDouble();
            // Security: Validate range before conversion
            if (rawAmount < 0 || rawAmount > static_cast<double>(MAX_MONEY / COIN)) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Amount out of range for " + addrStr);
            }
            amount = static_cast<CAmount>(rawAmount * COIN);
        }

        if (amount <= 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid amount for " + addrStr);
        }
        if (!MoneyRange(amount)) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Amount out of valid money range for " + addrStr);
        }

        recipients.emplace_back(dest, amount, false);
    }

    if (recipients.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "No recipients");
    }

    // Similar to sendtoaddress, build and sign transaction
    if (!ctx.utxoset || !ctx.getChainHeight) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    int chainHeight = ctx.getChainHeight();
    auto coins = ctx.utxoset->GetSpendableCoins(chainHeight);

    if (coins.empty()) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS, "No spendable coins");
    }

    // Simple signing provider using DB
    class SimpleSigningProvider : public wallet::SigningProvider {
    public:
        SimpleSigningProvider(WalletContext& ctx) : m_ctx(ctx) {}
        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.walletdb) {
                std::vector<uint8_t> keyData;
                if (m_ctx.walletdb->ReadKey(keyId, keyData) == wallet::WalletError::OK) {
                    wallet::CPubKey pubkey;
                    if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                        wallet::CKey key;
                        key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size());
                        return key;
                    }
                }
            }
            return std::nullopt;
        }
        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.walletdb) {
                wallet::CPubKey pubkey;
                if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                    return pubkey;
                }
            }
            return std::nullopt;
        }
        bool HaveKey(const wallet::CTxDestination& dest) const override {
            if (std::holds_alternative<wallet::CKeyID>(dest)) {
                return m_ctx.walletdb && m_ctx.walletdb->HaveKey(std::get<wallet::CKeyID>(dest));
            }
            return false;
        }
    private:
        WalletContext& m_ctx;
    };

    SimpleSigningProvider provider(ctx);

    wallet::CTxDestination changeAddr;
    if (ctx.getChangeAddress) {
        changeAddr = ctx.getChangeAddress();
    }

    wallet::TransactionBuildOptions options;
    options.changeAddress = changeAddr;
    options.sign = true;

    auto result = wallet::TransactionBuilder::Build(recipients, coins, provider, options);

    if (!result.success) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, result.error);
    }

    for (const auto& coin : result.usedCoins) {
        ctx.utxoset->SpendCoin(coin.outpoint);
    }

    return JSONValue{result.tx->GetHash().ToString()};
}

// ============================================================================
// gettransaction
// ============================================================================

JSONValue gettransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid");
    }

    auto& ctx = EnsureWalletContext();

    uint256 txid;
    txid.SetHex(request.getParam(0).getString());

    if (!ctx.walletdb) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet database not available");
    }

    wallet::WalletTx wtx;
    if (ctx.walletdb->ReadTx(txid, wtx) != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Transaction not found");
    }

    int chainHeight = ctx.getChainHeight ? ctx.getChainHeight() : 0;

    JSONObject result;
    result.emplace_back("txid", JSONValue{txid.ToString()});
    result.emplace_back("confirmations", JSONValue{wtx.GetDepthInMainChain(chainHeight)});

    if (wtx.IsConfirmed()) {
        result.emplace_back("blockhash", JSONValue{wtx.blockHash.ToString()});
        result.emplace_back("blockheight", JSONValue{wtx.blockHeight});
        result.emplace_back("blockindex", JSONValue{wtx.blockIndex});
    }

    result.emplace_back("time", JSONValue{wtx.timeReceived});
    result.emplace_back("timereceived", JSONValue{wtx.timeReceived});

    CAmount netAmount = wtx.credit - wtx.debit;
    result.emplace_back("amount", JSONValue{static_cast<double>(netAmount) / COIN});
    result.emplace_back("fee", JSONValue{static_cast<double>(wtx.fee) / COIN});

    return JSONValue{std::move(result)};
}

// ============================================================================
// listtransactions
// ============================================================================

JSONValue listtransactions(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    int count = 10;
    int skip = 0;

    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        count = static_cast<int>(request.getParam(0).getInt());
    }
    if (request.paramCount() >= 2 && request.getParam(1).isInt()) {
        skip = static_cast<int>(request.getParam(1).getInt());
    }

    if (!ctx.walletdb) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet database not available");
    }

    auto txids = ctx.walletdb->GetTxIds();
    int chainHeight = ctx.getChainHeight ? ctx.getChainHeight() : 0;

    JSONArray result;
    int processed = 0;

    for (size_t i = skip; i < txids.size() && processed < count; ++i, ++processed) {
        wallet::WalletTx wtx;
        if (ctx.walletdb->ReadTx(txids[i], wtx) != wallet::WalletError::OK) {
            continue;
        }

        JSONObject txObj;
        txObj.emplace_back("txid", JSONValue{txids[i].ToString()});
        txObj.emplace_back("confirmations", JSONValue{wtx.GetDepthInMainChain(chainHeight)});

        CAmount netAmount = wtx.credit - wtx.debit;
        txObj.emplace_back("amount", JSONValue{static_cast<double>(netAmount) / COIN});
        txObj.emplace_back("fee", JSONValue{static_cast<double>(wtx.fee) / COIN});
        txObj.emplace_back("time", JSONValue{wtx.timeReceived});

        std::string category = wtx.fromMe ? "send" : "receive";
        txObj.emplace_back("category", JSONValue{category});

        result.push_back(JSONValue{std::move(txObj)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// signmessage
// ============================================================================

JSONValue signmessage(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
        "Entering signmessage");

    if (request.paramCount() < 2) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Invalid params: param_count=" + std::to_string(request.paramCount()));
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing address or message");
    }

    auto& ctx = EnsureWalletContext();

    std::string addrStr = request.getParam(0).getString();
    std::string message = request.getParam(1).getString();

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
        "Signing message: address=" + addrStr.substr(0, 20) + "... msg_len=" + std::to_string(message.size()));

    wallet::CTxDestination dest;
    if (!DecodeAddress(addrStr, dest)) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Failed to decode address: " + addrStr);
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    if (!std::holds_alternative<wallet::CKeyID>(dest)) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Address is not P2PKH type");
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "Address must be a P2PKH address");
    }

    wallet::CKeyID keyId = std::get<wallet::CKeyID>(dest);

    // Get private key
    std::vector<uint8_t> keyData;
    wallet::CPubKey pubkey;

    if (!ctx.walletdb) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Wallet database not available");
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Private key not available");
    }

    auto readKeyResult = ctx.walletdb->ReadKey(keyId, keyData);
    if (readKeyResult != wallet::WalletError::OK) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Failed to read private key: " + std::string(wallet::WalletErrorString(readKeyResult)));
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Private key not available");
    }

    auto readPubKeyResult = ctx.walletdb->ReadPubKey(keyId, pubkey);
    if (readPubKeyResult != wallet::WalletError::OK) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Failed to read public key: " + std::string(wallet::WalletErrorString(readPubKeyResult)));
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Private key not available");
    }

    wallet::CKey key;
    if (!key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size())) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Failed to set key from data: sk_size=" + std::to_string(keyData.size()) +
            " pk_size=" + std::to_string(pubkey.size()));
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to load key");
    }

    // Sign message with prefix
    std::string prefixedMessage = "INTcoin Signed Message:\n" + message;
    std::vector<uint8_t> sig;

    if (!key.SignData(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(prefixedMessage.data()),
            prefixedMessage.size()), sig)) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
            "Signing operation failed");
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Signing failed");
    }

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:signmessage",
        "Message signed successfully: sig_size=" + std::to_string(sig.size()));

    return JSONValue{Base64Encode(sig)};
}

// ============================================================================
// verifymessage
// ============================================================================

JSONValue verifymessage(const JSONRPCRequest& request)
{
    if (request.paramCount() < 3) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing parameters");
    }

    std::string addrStr = request.getParam(0).getString();
    std::string sigBase64 = request.getParam(1).getString();
    std::string message = request.getParam(2).getString();

    wallet::CTxDestination dest;
    if (!DecodeAddress(addrStr, dest)) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    if (!std::holds_alternative<wallet::CKeyID>(dest)) {
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "Address must be a P2PKH address");
    }

    wallet::CKeyID keyId = std::get<wallet::CKeyID>(dest);

    // Get public key
    auto& ctx = EnsureWalletContext();
    wallet::CPubKey pubkey;

    if (!ctx.walletdb || ctx.walletdb->ReadPubKey(keyId, pubkey) != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Public key not found");
    }

    // Decode signature
    auto sigOpt = Base64Decode(sigBase64);
    if (!sigOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid Base64 encoding in signature");
    }
    const std::vector<uint8_t>& sig = *sigOpt;

    // Verify
    std::string prefixedMessage = "INTcoin Signed Message:\n" + message;

    bool valid = pubkey.VerifyData(
        std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(prefixedMessage.data()),
            prefixedMessage.size()),
        std::span<const uint8_t>(sig.data(), sig.size()));

    return JSONValue{valid};
}

// ============================================================================
// dumpprivkey
// ============================================================================

JSONValue dumpprivkey(const JSONRPCRequest& request)
{
    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
        "Entering dumpprivkey");

    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
            "Invalid params: missing address");
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing address");
    }

    auto& ctx = EnsureWalletContext();
    std::string addrStr = request.getParam(0).getString();

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
        "Dumping private key for address: " + addrStr.substr(0, 20) + "...");

    wallet::CTxDestination dest;
    if (!DecodeAddress(addrStr, dest)) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
            "Failed to decode address");
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    if (!std::holds_alternative<wallet::CKeyID>(dest)) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
            "Address is not P2PKH type");
        throw JSONRPCError(RPCErrorCode::TYPE_ERROR, "Address must be a P2PKH address");
    }

    wallet::CKeyID keyId = std::get<wallet::CKeyID>(dest);

    std::vector<uint8_t> keyData;
    if (!ctx.walletdb) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
            "Wallet database not available");
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Private key not available");
    }

    auto readResult = ctx.walletdb->ReadKey(keyId, keyData);
    if (readResult != wallet::WalletError::OK) {
        logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
            "Failed to read key: " + std::string(wallet::WalletErrorString(readResult)));
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Private key not available");
    }

    logging::GetLogger().Debug(logging::Category::RPC, "wallet.cpp:dumpprivkey",
        "Private key exported: size=" + std::to_string(keyData.size()));

    return JSONValue{HexEncode(keyData.data(), keyData.size())};
}

// ============================================================================
// importprivkey
// ============================================================================

JSONValue importprivkey(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing private key");
    }

    // Ensure wallet is loaded (validates context even though we can't import)
    [[maybe_unused]] auto& ctx = EnsureWalletContext();
    std::string keyHex = request.getParam(0).getString();

    std::string label;
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        label = request.getParam(1).getString();
    }

    // Decode hex key
    auto keyDataOpt = HexDecode(keyHex);
    if (!keyDataOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid hex encoding in private key");
    }
    const std::vector<uint8_t>& keyData = *keyDataOpt;

    if (keyData.size() != wallet::CKey::SIZE) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid private key length");
    }

    // We need the public key too - for Dilithium5 we can't derive it
    // This is a limitation - importprivkey needs both sk and pk
    throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
        "Dilithium5 keys cannot be imported without public key. "
        "Use importpubkey with both keys.");
}

// ============================================================================
// importaddress - Watch-only address import
// ============================================================================

/**
 * importaddress - Import an address as watch-only.
 *
 * Watch-only addresses are tracked for balance/transactions but cannot be spent.
 */
JSONValue importaddress(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing address parameter");
    }

    auto& ctx = EnsureWalletContext();
    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    std::string address = request.getParam(0).getString();

    std::string label;
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        label = request.getParam(1).getString();
    }

    // Validate address format
    auto dest = wallet::WalletManager::ParseAddress(address);
    if (!dest) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    // Import as watch-only
    auto err = ctx.manager->ImportWatchOnlyAddress(address, label);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            std::string("Failed to import address: ") + wallet::WalletErrorString(err));
    }

    return JSONValue{JSONObject{
        {"success", JSONValue{true}},
        {"address", JSONValue{address}},
        {"iswatchonly", JSONValue{true}},
    }};
}

/**
 * listwatchonly - List all watch-only addresses.
 */
JSONValue listwatchonly(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();
    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    auto addresses = ctx.manager->ListWatchOnlyAddresses();

    JSONArray result;
    for (const auto& info : addresses) {
        result.push_back(JSONValue{JSONObject{
            {"address", JSONValue{info.address}},
            {"label", JSONValue{info.label}},
            {"iswatchonly", JSONValue{true}},
        }});
    }

    return JSONValue{std::move(result)};
}

/**
 * removewatchonly - Remove a watch-only address.
 */
JSONValue removewatchonly(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing address parameter");
    }

    auto& ctx = EnsureWalletContext();
    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    std::string address = request.getParam(0).getString();

    auto err = ctx.manager->RemoveWatchOnlyAddress(address);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            std::string("Failed to remove watch-only address: ") + wallet::WalletErrorString(err));
    }

    return JSONValue{JSONObject{
        {"success", JSONValue{true}},
        {"removed", JSONValue{address}},
    }};
}

// ============================================================================
// getwalletinfo
// ============================================================================

JSONValue getwalletinfo(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    JSONObject result;
    result.emplace_back("walletname", JSONValue{"default"});
    result.emplace_back("walletversion", JSONValue{wallet::WALLET_DB_VERSION});

    // Get balance
    CAmount balance = 0;
    CAmount unconfirmed = 0;
    CAmount immature = 0;
    size_t txcount = 0;

    if (ctx.utxoset && ctx.getChainHeight) {
        int chainHeight = ctx.getChainHeight();
        balance = ctx.utxoset->GetBalance(chainHeight);
        immature = ctx.utxoset->GetImmatureBalance(chainHeight);
    }

    if (ctx.walletdb) {
        txcount = ctx.walletdb->GetTxIds().size();
    }

    result.emplace_back("balance", JSONValue{static_cast<double>(balance) / COIN});
    result.emplace_back("unconfirmed_balance", JSONValue{static_cast<double>(unconfirmed) / COIN});
    result.emplace_back("immature_balance", JSONValue{static_cast<double>(immature) / COIN});
    result.emplace_back("txcount", JSONValue{static_cast<int64_t>(txcount)});

    // Key pool info
    size_t keypoolsize = 0;
    if (ctx.walletdb) {
        keypoolsize = ctx.walletdb->GetKeys().size();
    }
    result.emplace_back("keypoolsize", JSONValue{static_cast<int64_t>(keypoolsize)});

    result.emplace_back("unlocked_until", JSONValue{0});
    result.emplace_back("paytxfee", JSONValue{static_cast<double>(DEFAULT_FEE_PER_KB) / COIN});
    result.emplace_back("private_keys_enabled", JSONValue{true});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Wallet Management
// ============================================================================

/**
 * listwallets - List loaded wallets.
 *
 * INTcoin uses a single wallet model, so this always returns ["default"].
 */
static JSONValue listwallets(const JSONRPCRequest& request)
{
    JSONArray wallets;
    wallets.push_back(JSONValue{"default"});
    return JSONValue{std::move(wallets)};
}

/**
 * listwalletdir - List wallets in the wallet directory.
 *
 * INTcoin uses a single wallet model.
 */
static JSONValue listwalletdir(const JSONRPCRequest& request)
{
    JSONArray wallets;
    JSONObject wallet;
    wallet.emplace_back("name", JSONValue{"default"});
    wallets.push_back(JSONValue{std::move(wallet)});

    JSONObject result;
    result.emplace_back("wallets", JSONValue{std::move(wallets)});
    return JSONValue{std::move(result)};
}

/**
 * createwallet - Create a new wallet.
 *
 * Creates the default wallet and returns the recovery mnemonic.
 * The mnemonic is only returned ONCE at creation time for security.
 *
 * Returns:
 *   name: "default"
 *   mnemonic: "word1 word2 ... word24" (24-word BIP39 recovery phrase)
 *   warning: Instructions to write down the mnemonic
 */
static JSONValue createwallet(const JSONRPCRequest& request)
{
    // Check if wallet already exists
    auto* ctx = GetWalletContext();
    if (ctx && ctx->IsValid()) {
        JSONObject result;
        result.emplace_back("name", JSONValue{"default"});
        result.emplace_back("warning", JSONValue{"Wallet already exists. INTcoin uses a single wallet model."});
        return JSONValue{std::move(result)};
    }

    // Get node to create wallet
    node::Node* node = GetWalletNode();
    if (!node) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Node not available for wallet creation");
    }

    // Create the wallet
    std::string mnemonic;
    std::string error;
    if (!node->CreateWallet(mnemonic, error)) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, error);
    }

    // Return mnemonic to user - this is the ONLY time it will be shown
    JSONObject result;
    result.emplace_back("name", JSONValue{"default"});
    result.emplace_back("mnemonic", JSONValue{mnemonic});
    result.emplace_back("warning", JSONValue{
        "IMPORTANT: Write down these 24 words and store them safely. "
        "This recovery phrase is the ONLY way to restore your wallet. "
        "It will NOT be shown again."
    });

    return JSONValue{std::move(result)};
}

/**
 * loadwallet - Load a wallet.
 *
 * INTcoin wallet is always loaded on startup.
 */
static JSONValue loadwallet(const JSONRPCRequest& request)
{
    auto* ctx = GetWalletContext();
    if (ctx && ctx->IsValid()) {
        JSONObject result;
        result.emplace_back("name", JSONValue{"default"});
        result.emplace_back("warning", JSONValue{"Wallet is already loaded."});
        return JSONValue{std::move(result)};
    }

    throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not available");
}

/**
 * unloadwallet - Unload a wallet.
 *
 * INTcoin does not support unloading the wallet.
 */
static JSONValue unloadwallet(const JSONRPCRequest& request)
{
    throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
        "Cannot unload wallet. INTcoin uses a single wallet that remains loaded.");
}

// ============================================================================
// Fee Bumping (RBF)
// ============================================================================

/**
 * bumpfee - Bump the fee of an unconfirmed transaction.
 *
 * Creates a replacement transaction with a higher fee using RBF.
 */
static JSONValue bumpfee(const JSONRPCRequest& request) {
    auto& ctx = EnsureWalletContext();

    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "bumpfee requires txid parameter");
    }

    // Parse txid
    std::string txid_str = request.getParam(0).getString();
    auto txid_opt = uint256::FromHex(txid_str);
    if (!txid_opt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid transaction ID");
    }
    uint256 txid = *txid_opt;

    // Parse options
    CAmount target_fee_rate = 0;  // int/vB, 0 means use default increment
    bool replaceable = true;
    CAmount total_fee = 0;

    if (request.paramCount() > 1 && request.getParam(1).isObject()) {
        auto options = request.getParam(1).getObject();
        for (const auto& [key, val] : options) {
            if (key == "fee_rate" && (val.isDouble() || val.isInt())) {
                // fee_rate is in base units per virtual byte (int/vB)
                target_fee_rate = val.isDouble()
                    ? static_cast<CAmount>(val.getDouble())
                    : static_cast<CAmount>(val.getInt());
            } else if (key == "replaceable" && val.isBool()) {
                replaceable = val.getBool();
            } else if (key == "totalFee" && val.isInt()) {
                total_fee = val.getInt();
            }
        }
    }

    // Find the original transaction in wallet
    if (!ctx.walletdb) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet database not available");
    }

    // Get the original transaction
    wallet::WalletTx wtx;
    if (ctx.walletdb->ReadTx(txid, wtx) != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Transaction not found in wallet");
    }

    int chainHeight = ctx.getChainHeight ? ctx.getChainHeight() : 0;

    // Check it's unconfirmed
    if (wtx.GetDepthInMainChain(chainHeight) > 0) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Transaction is already confirmed and cannot be bumped");
    }

    // Check if transaction signals RBF (any input with nSequence < MAX-1)
    bool signals_rbf = false;
    for (const auto& txin : wtx.tx->vin) {
        if (txin.nSequence < 0xfffffffe) {
            signals_rbf = true;
            break;
        }
    }
    if (!signals_rbf) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Transaction does not signal RBF (BIP125). Cannot be fee-bumped.");
    }

    // Calculate original transaction size and fee
    DataStream ss;
    ss << *wtx.tx;
    size_t tx_size = ss.size();

    // Get input values from UTXO set to calculate original fee
    CAmount input_total = 0;
    for (const auto& txin : wtx.tx->vin) {
        if (ctx.utxoset) {
            auto coin = ctx.utxoset->GetCoin(txin.prevout);
            if (coin) {
                input_total += coin->txout.nValue;
            }
        }
    }

    CAmount output_total = 0;
    for (const auto& txout : wtx.tx->vout) {
        output_total += txout.nValue;
    }

    // NOLINTNEXTLINE(readability-simplify-boolean-expr): original_fee can be < 0 if inputs unknown
    CAmount original_fee = input_total - output_total;
    if (original_fee < 0) {
        // Can't determine original fee without UTXO data
        original_fee = 0;
    }

    // Calculate minimum new fee (original + incremental relay fee)
    // lgtm[cpp/integer-overflow]: original_fee is non-negative after check above
    CAmount min_new_fee = original_fee + MIN_RELAY_FEE_PER_KB;

    // Calculate target fee based on options
    CAmount new_fee = min_new_fee;
    if (total_fee > 0) {
        new_fee = total_fee;
    } else if (target_fee_rate > 0) {
        // target_fee_rate is in base units per byte, tx_size is in bytes
        new_fee = target_fee_rate * static_cast<CAmount>(tx_size);
    }

    if (new_fee < min_new_fee) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER,
            "Insufficient fee: new fee must be at least " + std::to_string(min_new_fee) +
            " (original fee " + std::to_string(original_fee) + " + relay fee)");
    }

    // Find the change output to reduce
    // The change output is typically the one going back to our wallet
    int change_index = -1;
    CAmount change_amount = 0;
    for (size_t i = 0; i < wtx.tx->vout.size(); ++i) {
        const auto& txout = wtx.tx->vout[i];
        // Check if this output is to our wallet (change)
        wallet::CTxDestination dest;
        CScript script(txout.scriptPubKey.begin(), txout.scriptPubKey.end());
        if (ExtractDestination(script, dest)) {
            if (ctx.walletdb && ctx.walletdb->HaveKey(std::get<wallet::CKeyID>(dest))) {
                change_index = static_cast<int>(i);
                change_amount = txout.nValue;
                break;
            }
        }
    }

    CAmount fee_increase = new_fee - original_fee;
    if (change_index < 0 || change_amount < fee_increase) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS,
            "Cannot bump fee: no change output or change insufficient to cover fee increase");
    }

    // Create replacement transaction
    CMutableTransaction new_tx(*wtx.tx);
    new_tx.vout[change_index].nValue -= fee_increase;

    // Ensure new tx signals RBF if requested
    if (replaceable) {
        for (auto& txin : new_tx.vin) {
            if (txin.nSequence >= 0xfffffffe) {
                txin.nSequence = 0xfffffffd;  // Signal RBF
            }
        }
    }

    // Sign the new transaction - use local class for signing provider
    class BumpFeeSigningProvider : public wallet::SigningProvider {
    public:
        explicit BumpFeeSigningProvider(WalletContext& ctx) : m_ctx(ctx) {}

        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override {
            // Note: CKey is non-copyable, so we always read from DB
            if (m_ctx.walletdb) {
                std::vector<uint8_t> keyData;
                if (m_ctx.walletdb->ReadKey(keyId, keyData) == wallet::WalletError::OK) {
                    wallet::CPubKey pubkey;
                    if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                        wallet::CKey key;
                        if (key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size())) {
                            return key;
                        }
                    }
                }
            }
            return std::nullopt;
        }

        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.pubkeys && m_ctx.pubkeys->count(keyId)) {
                return m_ctx.pubkeys->at(keyId);
            }
            if (m_ctx.walletdb) {
                wallet::CPubKey pubkey;
                if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                    return pubkey;
                }
            }
            return std::nullopt;
        }

        bool HaveKey(const wallet::CTxDestination& dest) const override {
            if (std::holds_alternative<wallet::CKeyID>(dest)) {
                const auto& keyId = std::get<wallet::CKeyID>(dest);
                if (m_ctx.keys && m_ctx.keys->count(keyId)) return true;
                if (m_ctx.walletdb) return m_ctx.walletdb->HaveKey(keyId);
            }
            return false;
        }

    private:
        WalletContext& m_ctx;
    };

    BumpFeeSigningProvider provider(ctx);

    // Sign each input
    for (size_t i = 0; i < new_tx.vin.size(); ++i) {
        const auto& txin = new_tx.vin[i];

        // Get the scriptPubKey from the UTXO
        CScript scriptPubKey;
        CAmount amount = 0;
        if (ctx.utxoset) {
            auto coin = ctx.utxoset->GetCoin(txin.prevout);
            if (coin) {
                scriptPubKey = CScript(coin->txout.scriptPubKey.begin(), coin->txout.scriptPubKey.end());
                amount = coin->txout.nValue;
            }
        }

        if (scriptPubKey.empty()) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
                "Cannot find UTXO for input " + std::to_string(i));
        }

        // Extract key ID and sign
        wallet::CTxDestination dest;
        if (!ExtractDestination(scriptPubKey, dest)) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
                "Cannot extract destination from input " + std::to_string(i));
        }

        auto keyId = std::get<wallet::CKeyID>(dest);
        auto keyOpt = provider.GetKey(keyId);
        if (!keyOpt) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
                "Cannot find key for input " + std::to_string(i));
        }

        // Compute signature hash (convert mutable tx to const for hashing)
        CTransactionRef temp_tx_ref = MakeTransactionRef(new_tx);
        uint256 sighash = SignatureHash(scriptPubKey, *temp_tx_ref, i, SIGHASH_ALL, amount);

        // Sign with Dilithium5
        std::vector<uint8_t> sig;
        if (!keyOpt->Sign(sighash, sig)) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
                "Failed to sign input " + std::to_string(i));
        }
        sig.push_back(static_cast<uint8_t>(SIGHASH_ALL));

        // Build scriptSig
        CScript scriptSig;
        scriptSig << sig << std::vector<uint8_t>(keyOpt->GetPubKey().begin(), keyOpt->GetPubKey().end());
        new_tx.vin[i].scriptSig = scriptSig;
    }

    // Create the new transaction reference
    CTransactionRef new_tx_ref = MakeTransactionRef(new_tx);
    uint256 new_txid = new_tx_ref->GetHash();

    // Store the new transaction in wallet
    wallet::WalletTx new_wtx;
    new_wtx.tx = new_tx_ref;
    new_wtx.blockHash.SetNull();
    new_wtx.blockHeight = -1;
    new_wtx.blockIndex = -1;
    new_wtx.timeReceived = static_cast<int64_t>(std::time(nullptr));
    new_wtx.fromMe = true;
    ctx.walletdb->WriteTx(new_wtx);

    // Mark original as abandoned (it will be replaced by the new tx)
    wtx.abandoned = true;
    ctx.walletdb->WriteTx(wtx);

    JSONObject result;
    result.emplace_back("txid", JSONValue{new_txid.GetHex()});
    result.emplace_back("origfee", JSONValue{original_fee});
    result.emplace_back("fee", JSONValue{new_fee});
    result.emplace_back("errors", JSONValue{JSONArray{}});

    JSONArray warnings;
    if (!replaceable) {
        warnings.push_back(JSONValue{"New transaction is not replaceable"});
    }
    result.emplace_back("warnings", JSONValue{std::move(warnings)});

    return JSONValue{std::move(result)};
}

/**
 * psbtbumpfee - Create a PST to bump the fee of a transaction.
 *
 * Similar to bumpfee but returns a PST for external signing.
 */
static JSONValue psbtbumpfee(const JSONRPCRequest& request) {
    auto& ctx = EnsureWalletContext();

    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "psbtbumpfee requires txid parameter");
    }

    // Parse txid
    std::string txid_str = request.getParam(0).getString();
    auto txid_opt = uint256::FromHex(txid_str);
    if (!txid_opt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid transaction ID");
    }
    uint256 txid = *txid_opt;

    // Get the original transaction from wallet
    if (!ctx.walletdb) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet not available");
    }

    wallet::WalletTx wtx;
    if (ctx.walletdb->ReadTx(txid, wtx) != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY,
            "Transaction not found in wallet");
    }

    if (!wtx.tx) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Invalid transaction data");
    }

    // Check if transaction is confirmed
    if (wtx.blockHeight >= 0) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Cannot bump fee of confirmed transaction");
    }

    // Check if already abandoned
    if (wtx.abandoned) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Cannot bump fee of abandoned transaction");
    }

    // Calculate original fee using UTXO data
    CAmount original_fee = 0;
    CAmount total_input_value = 0;
    std::vector<std::pair<CScript, CAmount>> input_scripts;  // For PST UTXO info

    for (const auto& txin : wtx.tx->vin) {
        if (ctx.utxoset) {
            auto coin = ctx.utxoset->GetCoin(txin.prevout);
            if (coin) {
                total_input_value += coin->txout.nValue;
                input_scripts.push_back({
                    CScript(coin->txout.scriptPubKey.begin(), coin->txout.scriptPubKey.end()),
                    coin->txout.nValue
                });
            } else {
                throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
                    "Cannot find UTXO for input - transaction may already be confirmed");
            }
        }
    }

    CAmount total_output_value = 0;
    for (const auto& txout : wtx.tx->vout) {
        total_output_value += txout.nValue;
    }
    original_fee = total_input_value - total_output_value;

    // Parse optional fee rate from options
    CAmount fee_rate = 10;  // Default: 10 int/vB
    if (request.paramCount() > 1 && request.getParam(1).isObject()) {
        auto opts = request.getParam(1).getObject();
        for (const auto& [key, val] : opts) {
            if (key == "fee_rate" && val.isDouble()) {
                fee_rate = static_cast<CAmount>(val.getDouble());
            } else if (key == "fee_rate" && val.isInt()) {
                fee_rate = static_cast<CAmount>(val.getInt());
            }
        }
    }

    // Calculate new fee (at least 1 int/vB higher than original)
    int64_t tx_vsize = 0;
    {
        DataStream ss;
        ss << *wtx.tx;
        tx_vsize = static_cast<int64_t>(ss.size());
    }
    CAmount new_fee = std::max(original_fee + tx_vsize, fee_rate * tx_vsize);

    // Find change output (output going back to our wallet)
    int change_index = -1;
    CAmount change_amount = 0;
    for (size_t i = 0; i < wtx.tx->vout.size(); ++i) {
        const auto& txout = wtx.tx->vout[i];
        wallet::CTxDestination dest;
        CScript script(txout.scriptPubKey.begin(), txout.scriptPubKey.end());
        if (ExtractDestination(script, dest)) {
            if (ctx.walletdb && ctx.walletdb->HaveKey(std::get<wallet::CKeyID>(dest))) {
                change_index = static_cast<int>(i);
                change_amount = txout.nValue;
                break;
            }
        }
    }

    CAmount fee_increase = new_fee - original_fee;
    if (change_index < 0 || change_amount < fee_increase) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS,
            "Cannot bump fee: no change output or change insufficient to cover fee increase");
    }

    // Create replacement transaction (unsigned)
    CMutableTransaction new_tx(*wtx.tx);
    new_tx.vout[change_index].nValue -= fee_increase;

    // Signal RBF on all inputs
    for (auto& txin : new_tx.vin) {
        if (txin.nSequence >= 0xfffffffe) {
            txin.nSequence = 0xfffffffd;  // Signal RBF
        }
    }

    // Clear scriptSig (for PST, inputs should be unsigned)
    for (auto& txin : new_tx.vin) {
        txin.scriptSig.clear();
    }

    // Create PST from the unsigned transaction
    pst::PartiallySignedTransaction pstx(new_tx);

    // Add UTXO information to each input
    for (size_t i = 0; i < input_scripts.size() && i < pstx.inputs.size(); ++i) {
        // Create a CTxOut for the witness UTXO
        CTxOut utxo_out;
        utxo_out.nValue = input_scripts[i].second;
        utxo_out.scriptPubKey = std::vector<uint8_t>(
            input_scripts[i].first.begin(),
            input_scripts[i].first.end()
        );
        pstx.inputs[i].witness_utxo = utxo_out;

        // Extract key ID for key path info
        wallet::CTxDestination dest;
        if (ExtractDestination(input_scripts[i].first, dest)) {
            if (auto* keyId = std::get_if<wallet::CKeyID>(&dest)) {
                // Get pubkey and HD path if available
                if (ctx.pubkeys) {
                    auto pubkeyIt = ctx.pubkeys->find(*keyId);
                    if (pubkeyIt != ctx.pubkeys->end()) {
                        wallet::HDKeyMetadata meta;
                        if (ctx.walletdb && ctx.walletdb->ReadKeyMetadata(*keyId, meta) == wallet::WalletError::OK) {
                            pst::KeyOriginInfo origin;
                            // Copy first 4 bytes of master fingerprint
                            std::memcpy(origin.fingerprint, meta.masterFingerprint.data(), 4);
                            // Convert HDPath to vector of indices
                            for (const auto& comp : meta.path.Components()) {
                                origin.path.push_back(comp.ToIndex());
                            }
                            pstx.inputs[i].hd_keypaths[pubkeyIt->second] = origin;
                        }
                    }
                }
            }
        }
    }

    // Serialize PST to base64
    std::string pst_base64 = pstx.ToBase64();

    JSONObject result;
    result.emplace_back("pst", JSONValue{pst_base64});
    result.emplace_back("origfee", JSONValue{original_fee});
    result.emplace_back("fee", JSONValue{new_fee});
    result.emplace_back("errors", JSONValue{JSONArray{}});

    return JSONValue{std::move(result)};
}

// ============================================================================
// BIP 329: Wallet Labels Export/Import
// ============================================================================

/**
 * exportlabels ( "filename" )
 *
 * Export wallet labels in BIP 329 format.
 *
 * Arguments:
 *   1. filename  (string, optional) Output file path. If omitted, returns data directly.
 *
 * Returns: (object) Export result with labels data and statistics.
 */
JSONValue exportlabels(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    if (!ctx.HasManager()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    // Get optional filename parameter
    std::optional<std::string> filename;
    if (request.paramCount() > 0 && request.getParam(0).isString()) {
        filename = request.getParam(0).getString();
    }

    // Export labels using the labels module
    std::vector<wallet::labels::LabelRecord> records;
    wallet::labels::ExportStats stats;

    if (!wallet::labels::ExportLabels(*ctx.manager, records, stats)) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to export labels");
    }

    // Convert to JSON Lines format
    std::string jsonlines = wallet::labels::ExportToJSONLines(records);

    // If filename provided, write to file
    if (filename) {
        std::ofstream file(*filename);
        if (!file.is_open()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Cannot open file for writing: " + *filename);
        }
        file << jsonlines;
        file.close();

        if (file.fail()) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
                "Failed to write labels file: " + *filename);
        }
    }

    // Build result
    JSONObject result;
    if (filename) {
        result.emplace_back("file", JSONValue{*filename});
    } else {
        result.emplace_back("labels", JSONValue{jsonlines});
    }
    result.emplace_back("count", JSONValue{static_cast<int64_t>(stats.Total())});

    JSONObject counts;
    counts.emplace_back("tx", JSONValue{static_cast<int64_t>(stats.tx_count)});
    counts.emplace_back("addr", JSONValue{static_cast<int64_t>(stats.addr_count)});
    counts.emplace_back("pubkey", JSONValue{static_cast<int64_t>(stats.pubkey_count)});
    counts.emplace_back("input", JSONValue{static_cast<int64_t>(stats.input_count)});
    counts.emplace_back("output", JSONValue{static_cast<int64_t>(stats.output_count)});
    counts.emplace_back("xpub", JSONValue{static_cast<int64_t>(stats.xpub_count)});
    result.emplace_back("counts", JSONValue{std::move(counts)});

    return JSONValue{std::move(result)};
}

/**
 * importlabels "labels" | "filename"
 *
 * Import wallet labels from BIP 329 format.
 *
 * Arguments:
 *   1. input  (string, required) JSON Lines string or file path
 *
 * Returns: (object) Import result with statistics.
 */
JSONValue importlabels(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    if (!ctx.HasManager()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing labels parameter");
    }

    if (!request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Labels must be a string");
    }

    std::string input = request.getParam(0).getString();
    std::string jsonlines;

    // Check if input is a file path or raw JSON Lines data
    // If it starts with '{' or '[', treat as raw data; otherwise try as file
    if (!input.empty() && input[0] != '{' && input[0] != '[') {
        // Try to read as file
        std::ifstream file(input);
        if (file.is_open()) {
            std::stringstream buffer;
            buffer << file.rdbuf();
            jsonlines = buffer.str();
            file.close();
        } else {
            // Not a valid file, treat as raw JSON Lines
            jsonlines = input;
        }
    } else {
        jsonlines = input;
    }

    // Parse JSON Lines
    std::vector<wallet::labels::LabelRecord> records;
    std::vector<std::string> parseErrors;
    if (!wallet::labels::ParseJSONLines(jsonlines, records, parseErrors)) {
        if (!parseErrors.empty()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Failed to parse labels: " + parseErrors[0]);
        }
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Failed to parse labels");
    }

    // Import labels
    wallet::labels::ImportStats stats;
    bool success = wallet::labels::ImportLabels(*ctx.manager, records, stats);

    // Build result
    JSONObject result;
    result.emplace_back("success", JSONValue{success && stats.errors == 0});
    result.emplace_back("imported", JSONValue{static_cast<int64_t>(stats.imported)});
    result.emplace_back("skipped", JSONValue{static_cast<int64_t>(stats.skipped)});
    result.emplace_back("errors", JSONValue{static_cast<int64_t>(stats.errors)});

    if (!stats.error_messages.empty()) {
        JSONArray errorArray;
        for (const auto& msg : stats.error_messages) {
            errorArray.push_back(JSONValue{msg});
        }
        result.emplace_back("error_messages", JSONValue{std::move(errorArray)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// Payment Codes (IIP-47)
// ============================================================================

JSONValue createpaymentcode(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    // Check if payment code already exists
    if (ctx.walletdb->HasPaymentCode()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Payment code already exists. Use getpaymentcode to retrieve it.");
    }

    // Need HD master key to generate payment code
    std::vector<uint8_t> masterSeed;
    auto err = ctx.walletdb->ReadHDMasterSeed(masterSeed);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "No HD master seed found. Create an HD wallet first.");
    }

    // Create master key from seed
    wallet::HDMasterKey master;
    master.SetSeed(masterSeed);

    // Generate payment code
    wallet::PaymentCode paymentCode;
    if (!paymentCode.Generate(master)) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to generate payment code");
    }

    // Serialize and store
    auto serialized = paymentCode.Serialize();
    err = ctx.walletdb->WritePaymentCode(serialized);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::DATABASE_ERROR, "Failed to store payment code");
    }

    // Return encoded payment code
    bool mainnet = net::GetSelectedChain() == net::ChainType::MAINNET;
    std::string encoded = paymentCode.Encode(mainnet);

    JSONObject result;
    result.emplace_back("paymentcode", JSONValue{encoded});
    result.emplace_back("notification_address", JSONValue{paymentCode.GetNotificationAddress(mainnet)});

    auto identifier = paymentCode.GetIdentifier();
    result.emplace_back("identifier", JSONValue{HexEncode(identifier.data(), identifier.size())});

    return JSONValue{std::move(result)};
}

JSONValue getpaymentcode(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    std::vector<uint8_t> data;
    auto err = ctx.walletdb->ReadPaymentCode(data);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "No payment code found. Use createpaymentcode to generate one.");
    }

    wallet::PaymentCode paymentCode;
    if (!paymentCode.Deserialize(data)) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to deserialize payment code");
    }

    bool mainnet = net::GetSelectedChain() == net::ChainType::MAINNET;
    std::string encoded = paymentCode.Encode(mainnet);

    JSONObject result;
    result.emplace_back("paymentcode", JSONValue{encoded});
    result.emplace_back("notification_address", JSONValue{paymentCode.GetNotificationAddress(mainnet)});
    result.emplace_back("has_private", JSONValue{paymentCode.HasPrivate()});

    auto identifier = paymentCode.GetIdentifier();
    result.emplace_back("identifier", JSONValue{HexEncode(identifier.data(), identifier.size())});

    return JSONValue{std::move(result)};
}

JSONValue decodepaymentcode(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Payment code string required");
    }

    std::string codeStr = request.getParam(0).getString();
    auto paymentCode = wallet::PaymentCode::Decode(codeStr);

    if (!paymentCode) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid payment code");
    }

    bool mainnet = codeStr.substr(0, 4) == "pay1";

    JSONObject result;
    result.emplace_back("valid", JSONValue{true});
    result.emplace_back("version", JSONValue{static_cast<int64_t>(paymentCode->GetVersion())});
    result.emplace_back("features", JSONValue{static_cast<int64_t>(paymentCode->GetFeatures())});
    result.emplace_back("notification_address", JSONValue{paymentCode->GetNotificationAddress(mainnet)});

    auto identifier = paymentCode->GetIdentifier();
    result.emplace_back("identifier", JSONValue{HexEncode(identifier.data(), identifier.size())});

    // Public key hash for reference
    const auto& pubkey = paymentCode->GetKyberPubKey();
    if (!pubkey.empty()) {
        result.emplace_back("kyber_pubkey_size", JSONValue{static_cast<int64_t>(pubkey.size())});
    }

    return JSONValue{std::move(result)};
}

JSONValue listpaymentcodenotifications(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    auto identifiers = ctx.walletdb->GetNotificationIdentifiers();

    // Determine network for address prefix
    bool mainnet = net::GetSelectedChain() == net::ChainType::MAINNET;

    JSONArray notifications;
    for (const auto& identifier : identifiers) {
        std::vector<uint8_t> data;
        if (ctx.walletdb->ReadNotification(identifier, data) != wallet::WalletError::OK) {
            continue;
        }

        // Deserialize notification data
        // Layout: sharedSecret(32) + chainCode(32) + lastIndex(8) + timestamp(8) = 80 bytes
        if (data.size() < 80) {
            continue; // Invalid data
        }

        JSONObject notif;
        notif.emplace_back("identifier", JSONValue{HexEncode(identifier.data(), identifier.size())});

        // Extract shared secret (bytes 0-31)
        crypto::SharedSecretBytes sharedSecret;
        std::memcpy(sharedSecret.data(), data.data(), 32);

        // Extract chain code (bytes 32-63)
        std::array<uint8_t, 32> chainCode;
        std::memcpy(chainCode.data(), data.data() + 32, 32);
        notif.emplace_back("chain_code", JSONValue{HexEncode(chainCode.data(), chainCode.size())});

        // Extract last used index (bytes 64-71)
        uint64_t lastIndex = 0;
        std::memcpy(&lastIndex, data.data() + 64, 8);
        notif.emplace_back("last_used_index", JSONValue{static_cast<int64_t>(lastIndex)});

        // Extract timestamp (bytes 72-79)
        int64_t timestamp = 0;
        std::memcpy(&timestamp, data.data() + 72, 8);
        notif.emplace_back("timestamp", JSONValue{timestamp});

        // Derive next address using lastIndex + 1
        std::string nextAddress = wallet::PaymentCode::DerivePaymentAddress(
            sharedSecret, chainCode, lastIndex + 1, mainnet);
        notif.emplace_back("next_address", JSONValue{nextAddress});

        notifications.push_back(JSONValue{std::move(notif)});
    }

    return JSONValue{std::move(notifications)};
}

JSONValue getpaymentcodeaddress(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Required: identifier (hex) and index");
    }

    auto& ctx = EnsureWalletContext();

    // Parse identifier
    std::string identifierHex = request.getParam(0).getString();
    auto identifierOpt = HexDecode(identifierHex);
    if (!identifierOpt || identifierOpt->size() != 4) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid identifier (must be 4 bytes hex)");
    }
    std::array<uint8_t, 4> identifier;
    std::memcpy(identifier.data(), identifierOpt->data(), 4);

    // Parse index
    uint64_t index = 0;
    if (request.getParam(1).isNumber()) {
        index = static_cast<uint64_t>(request.getParam(1).getInt());
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Index must be a number");
    }

    // Read notification data
    std::vector<uint8_t> data;
    auto err = ctx.walletdb->ReadNotification(identifier, data);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Notification not found for identifier");
    }

    // Extract shared secret and chain code
    if (data.size() < 64) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Invalid notification data");
    }

    crypto::SharedSecretBytes sharedSecret;
    std::memcpy(sharedSecret.data(), data.data(), 32);

    std::array<uint8_t, 32> chainCode;
    std::memcpy(chainCode.data(), data.data() + 32, 32);

    bool mainnet = net::GetSelectedChain() == net::ChainType::MAINNET;
    std::string address = wallet::PaymentCode::DerivePaymentAddress(sharedSecret, chainCode, index, mainnet);

    JSONObject result;
    result.emplace_back("address", JSONValue{address});
    result.emplace_back("identifier", JSONValue{identifierHex});
    result.emplace_back("index", JSONValue{static_cast<int64_t>(index)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Wallet Encryption
// ============================================================================

JSONValue encryptwallet(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Passphrase required");
    }

    auto& ctx = EnsureWalletContext();
    std::string passphrase = request.getParam(0).getString();

    if (passphrase.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Passphrase cannot be empty");
    }

    if (passphrase.length() < 8) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Passphrase must be at least 8 characters");
    }

    // Check if already encrypted
    if (ctx.manager->IsEncrypted()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ALREADY_UNLOCKED,
            "Wallet is already encrypted. Use walletpassphrasechange to change passphrase.");
    }

    auto err = ctx.manager->Encrypt(passphrase);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to encrypt wallet");
    }

    return JSONValue{std::string("Wallet encrypted successfully. "
        "You will need to unlock the wallet with walletpassphrase before "
        "performing operations that require private keys.")};
}

JSONValue walletlock(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    if (!ctx.manager->IsEncrypted()) {
        throw JSONRPCError(RPCErrorCode::WALLET_WRONG_ENC_STATE,
            "Wallet is not encrypted. Use encryptwallet first.");
    }

    // Cancel any pending auto-lock timer
    CancelAutoLock();

    ctx.manager->Lock();
    LOG_INFO(logging::Category::WALLET, "Wallet locked");

    return JSONValue{JSONObject{}};
}

JSONValue walletpassphrase(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Passphrase required");
    }

    auto& ctx = EnsureWalletContext();
    std::string passphrase = request.getParam(0).getString();

    // Get optional timeout (default: 300 seconds = 5 minutes)
    int64_t timeout = 300;
    if (request.paramCount() >= 2 && request.getParam(1).isNumber()) {
        timeout = request.getParam(1).getInt();
        if (timeout <= 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Timeout must be positive");
        }
    }

    if (!ctx.manager->IsEncrypted()) {
        throw JSONRPCError(RPCErrorCode::WALLET_WRONG_ENC_STATE,
            "Wallet is not encrypted");
    }

    auto err = ctx.manager->Unlock(passphrase);
    if (err != wallet::WalletError::OK) {
        if (err == wallet::WalletError::ENCRYPTION_ERROR) {
            throw JSONRPCError(RPCErrorCode::WALLET_PASSPHRASE_INCORRECT, "Incorrect passphrase");
        }
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to unlock wallet");
    }

    // Schedule auto-lock after timeout
    ScheduleAutoLock(timeout);
    LOG_INFO(logging::Category::WALLET, "Wallet unlocked, auto-lock in " + std::to_string(timeout) + " seconds");

    return JSONValue{JSONObject{}};
}

JSONValue walletpassphrasechange(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Required: old_passphrase new_passphrase");
    }

    if (!request.getParam(0).isString() || !request.getParam(1).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Both passphrases must be strings");
    }

    auto& ctx = EnsureWalletContext();
    std::string oldPassphrase = request.getParam(0).getString();
    std::string newPassphrase = request.getParam(1).getString();

    if (newPassphrase.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "New passphrase cannot be empty");
    }

    if (newPassphrase.length() < 8) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "New passphrase must be at least 8 characters");
    }

    if (!ctx.manager->IsEncrypted()) {
        throw JSONRPCError(RPCErrorCode::WALLET_WRONG_ENC_STATE,
            "Wallet is not encrypted. Use encryptwallet first.");
    }

    auto err = ctx.manager->ChangePassphrase(oldPassphrase, newPassphrase);
    if (err != wallet::WalletError::OK) {
        if (err == wallet::WalletError::ENCRYPTION_ERROR) {
            throw JSONRPCError(RPCErrorCode::WALLET_PASSPHRASE_INCORRECT, "Incorrect old passphrase");
        }
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to change passphrase");
    }

    return JSONValue{JSONObject{}};
}

// ============================================================================
// Wallet Operations
// ============================================================================

JSONValue abandontransaction(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Transaction ID required");
    }

    auto& ctx = EnsureWalletContext();
    std::string txidStr = request.getParam(0).getString();

    auto hashOpt = uint256::FromHex(txidStr);
    if (!hashOpt) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid transaction ID");
    }

    if (!ctx.manager->AbandonTransaction(*hashOpt)) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Transaction cannot be abandoned. It may be confirmed or not in the wallet.");
    }

    return JSONValue{JSONObject{}};
}

// Global flag for rescan abort
static std::atomic<bool> g_rescan_abort{false};

JSONValue abortrescan(const JSONRPCRequest& request)
{
    g_rescan_abort = true;
    return JSONValue{true};
}

JSONValue rescanblockchain(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    int startHeight = 0;
    int stopHeight = -1;

    if (request.paramCount() >= 1 && request.getParam(0).isNumber()) {
        startHeight = static_cast<int>(request.getParam(0).getInt());
        if (startHeight < 0) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Start height must be non-negative");
        }
    }

    if (request.paramCount() >= 2 && request.getParam(1).isNumber()) {
        stopHeight = static_cast<int>(request.getParam(1).getInt());
    }

    g_rescan_abort = false;

    // Get block callback from node
    auto* node = GetWalletNode();
    if (!node) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "Node not available for rescan");
    }

    auto getBlock = [node](int height, CBlock& block) -> bool {
        return node->GetBlockByHeight(height, block);
    };

    size_t scanned = ctx.manager->RescanBlockchain(getBlock, startHeight, stopHeight);

    int32_t chainHeight = node->GetChainState().ActiveHeight();
    JSONObject result;
    result.emplace_back("start_height", JSONValue{static_cast<int64_t>(startHeight)});
    result.emplace_back("stop_height", JSONValue{static_cast<int64_t>(stopHeight == -1 ?
        chainHeight : stopHeight)});
    result.emplace_back("scanned_transactions", JSONValue{static_cast<int64_t>(scanned)});

    return JSONValue{std::move(result)};
}

JSONValue lockunspent(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isBool()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Required: unlock (boolean) [transactions (array)]");
    }

    auto& ctx = EnsureWalletContext();
    bool unlock = request.getParam(0).getBool();

    // If no transactions specified, unlock all (only valid for unlock=true)
    if (request.paramCount() < 2) {
        if (unlock) {
            ctx.manager->UnlockAllCoins();
            return JSONValue{true};
        }
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Transaction array required when locking");
    }

    if (!request.getParam(1).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Second argument must be array");
    }

    const auto& txArray = request.getParam(1).getArray();
    for (const auto& txObj : txArray) {
        if (!txObj.isObject()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Array elements must be objects");
        }

        const auto& obj = txObj.getObject();

        std::string txid;
        int vout = 0;

        for (const auto& [key, val] : obj) {
            if (key == "txid" && val.isString()) {
                txid = val.getString();
            } else if (key == "vout" && val.isNumber()) {
                vout = static_cast<int>(val.getInt());
            }
        }

        if (txid.empty()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing txid in transaction object");
        }

        auto hashOpt = uint256::FromHex(txid);
        if (!hashOpt) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid txid: " + txid);
        }

        COutPoint outpoint(*hashOpt, static_cast<uint32_t>(vout));

        if (unlock) {
            ctx.manager->UnlockCoin(outpoint);
        } else {
            ctx.manager->LockCoin(outpoint);
        }
    }

    return JSONValue{true};
}

JSONValue listlockunspent(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();
    auto lockedCoins = ctx.manager->GetLockedCoins();

    JSONArray result;
    for (const auto& outpoint : lockedCoins) {
        JSONObject obj;
        obj.emplace_back("txid", JSONValue{outpoint.hash.ToString()});
        obj.emplace_back("vout", JSONValue{static_cast<int64_t>(outpoint.n)});
        result.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(result)};
}

JSONValue getbalances(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    auto* node = GetWalletNode();
    int chainHeight = node ? static_cast<int>(node->GetChainState().ActiveHeight()) : 0;

    auto balance = ctx.manager->GetBalance(chainHeight, 1);

    JSONObject mine;
    mine.emplace_back("trusted", JSONValue{static_cast<double>(balance.confirmed) / COIN});
    mine.emplace_back("untrusted_pending", JSONValue{static_cast<double>(balance.unconfirmed) / COIN});
    mine.emplace_back("immature", JSONValue{static_cast<double>(balance.immature) / COIN});

    // For watch-only addresses
    JSONObject watchonly;
    watchonly.emplace_back("trusted", JSONValue{0.0});
    watchonly.emplace_back("untrusted_pending", JSONValue{0.0});
    watchonly.emplace_back("immature", JSONValue{0.0});

    JSONObject result;
    result.emplace_back("mine", JSONValue{std::move(mine)});
    result.emplace_back("watchonly", JSONValue{std::move(watchonly)});

    return JSONValue{std::move(result)};
}

JSONValue backupwallet(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Destination path required");
    }

    auto& ctx = EnsureWalletContext();
    std::string destination = request.getParam(0).getString();

    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet manager not available");
    }

    auto err = ctx.manager->BackupWallet(destination);
    if (err != wallet::WalletError::OK) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Failed to backup wallet: " + std::string(wallet::WalletErrorString(err)));
    }

    return JSONValue{JSONObject{}};
}

JSONValue validateaddress(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Address required");
    }

    std::string address = request.getParam(0).getString();
    wallet::CTxDestination dest;
    bool isValid = DecodeAddress(address, dest);

    JSONObject result;
    result.emplace_back("isvalid", JSONValue{isValid});

    if (isValid) {
        result.emplace_back("address", JSONValue{address});

        if (std::holds_alternative<wallet::CKeyID>(dest)) {
            result.emplace_back("scriptPubKey", JSONValue{
                "OP_DUP OP_HASH160 " + std::get<wallet::CKeyID>(dest).ToString() +
                " OP_EQUALVERIFY OP_CHECKSIG_DILITHIUM"});
            result.emplace_back("isscript", JSONValue{false});
            result.emplace_back("iswitness", JSONValue{true});
        } else if (std::holds_alternative<wallet::CScriptID>(dest)) {
            result.emplace_back("isscript", JSONValue{true});
            result.emplace_back("iswitness", JSONValue{true});
        }
    }

    return JSONValue{std::move(result)};
}

JSONValue getrawchangeaddress(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    // Generate a new change address (internal chain)
    std::string address = ctx.manager->GetNewChangeAddress();
    if (address.empty()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to generate change address");
    }

    return JSONValue{address};
}

// ============================================================================
// send - Modern unified send interface
// ============================================================================

JSONValue send(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isArray()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Required: outputs (array of {\"address\": amount} or [\"address\", amount])");
    }

    auto& ctx = EnsureWalletContext();

    // Parse outputs array
    const auto& outputsArr = request.getParam(0).getArray();
    std::vector<wallet::Recipient> recipients;

    for (const auto& output : outputsArr) {
        std::string addrStr;
        CAmount amount = 0;

        if (output.isObject()) {
            // Format: {"address": amount}
            const auto& obj = output.getObject();
            if (obj.size() != 1) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                    "Each output must have exactly one address:amount pair");
            }
            addrStr = obj[0].first;
            const auto& val = obj[0].second;
            if (val.isInt()) {
                amount = val.getInt() * COIN;
            } else if (val.isDouble()) {
                amount = static_cast<CAmount>(val.getDouble() * COIN);
            } else {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid amount type");
            }
        } else if (output.isArray()) {
            // Format: ["address", amount]
            const auto& arr = output.getArray();
            if (arr.size() != 2) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                    "Array output must be [address, amount]");
            }
            addrStr = arr[0].getString();
            if (arr[1].isInt()) {
                amount = arr[1].getInt() * COIN;
            } else if (arr[1].isDouble()) {
                amount = static_cast<CAmount>(arr[1].getDouble() * COIN);
            }
        } else {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid output format");
        }

        wallet::CTxDestination dest;
        if (!DecodeAddress(addrStr, dest)) {
            throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address: " + addrStr);
        }

        if (amount <= 0 || !MoneyRange(amount)) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid amount for " + addrStr);
        }

        recipients.emplace_back(dest, amount, false);
    }

    if (recipients.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "No outputs specified");
    }

    // Parse options (optional second parameter)
    // Note: These options are parsed but not yet fully utilized - infrastructure for future enhancements
    [[maybe_unused]] int confTarget = 6;
    [[maybe_unused]] bool addToWallet = true;
    [[maybe_unused]] bool includeUnsafe = false;
    [[maybe_unused]] CAmount feeRate = 0;

    if (request.paramCount() >= 2 && request.getParam(1).isObject()) {
        const auto& options = request.getParam(1).getObject();
        for (const auto& [key, val] : options) {
            if (key == "conf_target" && val.isInt()) {
                confTarget = static_cast<int>(val.getInt());
            } else if (key == "add_to_wallet" && val.isBool()) {
                addToWallet = val.getBool();
            } else if (key == "include_unsafe" && val.isBool()) {
                includeUnsafe = val.getBool();
            } else if (key == "fee_rate" && (val.isInt() || val.isDouble())) {
                feeRate = val.isInt() ? val.getInt() : static_cast<CAmount>(val.getDouble());
            }
        }
    }

    // Build transaction similar to sendtoaddress
    if (!ctx.utxoset || !ctx.getChainHeight) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    int chainHeight = ctx.getChainHeight();
    auto coins = ctx.utxoset->GetSpendableCoins(chainHeight);

    if (coins.empty()) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS, "No spendable coins");
    }

    // Simple signing provider
    class SimpleSigningProvider : public wallet::SigningProvider {
    public:
        SimpleSigningProvider(WalletContext& ctx) : m_ctx(ctx) {}
        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.walletdb) {
                std::vector<uint8_t> keyData;
                if (m_ctx.walletdb->ReadKey(keyId, keyData) == wallet::WalletError::OK) {
                    wallet::CPubKey pubkey;
                    if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                        wallet::CKey key;
                        key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size());
                        return key;
                    }
                }
            }
            return std::nullopt;
        }
        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.walletdb) {
                wallet::CPubKey pubkey;
                if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                    return pubkey;
                }
            }
            return std::nullopt;
        }
        bool HaveKey(const wallet::CTxDestination& dest) const override {
            if (std::holds_alternative<wallet::CKeyID>(dest)) {
                return m_ctx.walletdb && m_ctx.walletdb->HaveKey(std::get<wallet::CKeyID>(dest));
            }
            return false;
        }
    private:
        WalletContext& m_ctx;
    };

    SimpleSigningProvider provider(ctx);

    wallet::CTxDestination changeAddr;
    if (ctx.getChangeAddress) {
        changeAddr = ctx.getChangeAddress();
    }

    wallet::TransactionBuildOptions options;
    options.changeAddress = changeAddr;
    options.sign = true;

    auto result = wallet::TransactionBuilder::Build(recipients, coins, provider, options);

    if (!result.success) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, result.error);
    }

    // Mark used coins as spent
    for (const auto& coin : result.usedCoins) {
        ctx.utxoset->SpendCoin(coin.outpoint);
    }

    JSONObject response;
    response.emplace_back("txid", JSONValue{result.tx->GetHash().ToString()});
    response.emplace_back("complete", JSONValue{true});

    return JSONValue{std::move(response)};
}

// ============================================================================
// sendall - Sweep all funds to an address
// ============================================================================

JSONValue sendall(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Required: recipients (array of addresses)");
    }

    auto& ctx = EnsureWalletContext();

    // Parse recipients array (addresses to send to)
    std::vector<std::string> recipients;
    if (request.getParam(0).isArray()) {
        for (const auto& addr : request.getParam(0).getArray()) {
            if (!addr.isString()) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Recipients must be addresses");
            }
            recipients.push_back(addr.getString());
        }
    } else if (request.getParam(0).isString()) {
        recipients.push_back(request.getParam(0).getString());
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid recipients format");
    }

    if (recipients.empty()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "No recipients specified");
    }

    // Validate addresses
    std::vector<wallet::CTxDestination> destinations;
    for (const auto& addrStr : recipients) {
        wallet::CTxDestination dest;
        if (!DecodeAddress(addrStr, dest)) {
            throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address: " + addrStr);
        }
        destinations.push_back(dest);
    }

    // Get all spendable coins
    if (!ctx.utxoset || !ctx.getChainHeight) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    int chainHeight = ctx.getChainHeight();
    auto coins = ctx.utxoset->GetSpendableCoins(chainHeight);

    if (coins.empty()) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS, "No spendable coins");
    }

    // Calculate total available
    CAmount totalAvailable = 0;
    for (const auto& coin : coins) {
        totalAvailable += coin.txout.nValue;
    }

    // Estimate fee (rough estimate: 10000 sat per input + 5000 per output)
    CAmount estimatedFee = coins.size() * 10000 + destinations.size() * 5000;
    CAmount sendableAmount = totalAvailable - estimatedFee;

    if (sendableAmount <= 0) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS,
            "Total balance too small to cover fees");
    }

    // Split evenly among recipients
    CAmount amountPerRecipient = sendableAmount / static_cast<CAmount>(destinations.size());
    CAmount remainder = sendableAmount % static_cast<CAmount>(destinations.size());

    std::vector<wallet::Recipient> sendRecipients;
    for (size_t i = 0; i < destinations.size(); ++i) {
        CAmount amount = amountPerRecipient;
        if (i == 0) amount += remainder;  // First recipient gets remainder
        sendRecipients.emplace_back(destinations[i], amount, false);
    }

    // Build transaction
    class SimpleSigningProvider : public wallet::SigningProvider {
    public:
        SimpleSigningProvider(WalletContext& ctx) : m_ctx(ctx) {}
        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.walletdb) {
                std::vector<uint8_t> keyData;
                if (m_ctx.walletdb->ReadKey(keyId, keyData) == wallet::WalletError::OK) {
                    wallet::CPubKey pubkey;
                    if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                        wallet::CKey key;
                        key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size());
                        return key;
                    }
                }
            }
            return std::nullopt;
        }
        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.walletdb) {
                wallet::CPubKey pubkey;
                if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                    return pubkey;
                }
            }
            return std::nullopt;
        }
        bool HaveKey(const wallet::CTxDestination& dest) const override {
            if (std::holds_alternative<wallet::CKeyID>(dest)) {
                return m_ctx.walletdb && m_ctx.walletdb->HaveKey(std::get<wallet::CKeyID>(dest));
            }
            return false;
        }
    private:
        WalletContext& m_ctx;
    };

    SimpleSigningProvider provider(ctx);

    wallet::TransactionBuildOptions options;
    options.sign = true;
    // No change address needed for sendall - we're sweeping everything

    auto result = wallet::TransactionBuilder::Build(sendRecipients, coins, provider, options);

    if (!result.success) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, result.error);
    }

    // Mark all coins as spent
    for (const auto& coin : result.usedCoins) {
        ctx.utxoset->SpendCoin(coin.outpoint);
    }

    JSONObject response;
    response.emplace_back("txid", JSONValue{result.tx->GetHash().ToString()});
    response.emplace_back("complete", JSONValue{true});

    // Calculate actual fee
    CAmount actualFee = totalAvailable;
    for (const auto& output : result.tx->vout) {
        actualFee -= output.nValue;
    }
    response.emplace_back("fee", JSONValue{static_cast<double>(actualFee) / COIN});

    return JSONValue{std::move(response)};
}

// ============================================================================
// setlabel - Set label for an address
// ============================================================================

JSONValue setlabel(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Required: address label");
    }

    if (!request.getParam(0).isString() || !request.getParam(1).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "address and label must be strings");
    }

    auto& ctx = EnsureWalletContext();
    std::string address = request.getParam(0).getString();
    std::string label = request.getParam(1).getString();

    // Validate address
    wallet::CTxDestination dest;
    if (!DecodeAddress(address, dest)) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    // Set the label using WalletManager
    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    ctx.manager->SetAddressLabel(address, label);

    return JSONValue{JSONObject{}};
}

// ============================================================================
// getaddressesbylabel - Get addresses with a specific label
// ============================================================================

JSONValue getaddressesbylabel(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Required: label");
    }

    auto& ctx = EnsureWalletContext();
    std::string targetLabel = request.getParam(0).getString();

    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    // Get all addresses with this label
    auto addresses = ctx.manager->GetAddressesByLabel(targetLabel);

    JSONObject result;
    for (const auto& addr : addresses) {
        JSONObject addrInfo;
        addrInfo.emplace_back("purpose", JSONValue{"receive"});
        result.emplace_back(addr, JSONValue{std::move(addrInfo)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// listlabels - List all labels
// ============================================================================

JSONValue listlabels(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    // Optional purpose filter
    std::string purpose;
    if (request.paramCount() >= 1 && request.getParam(0).isString()) {
        purpose = request.getParam(0).getString();
    }

    auto labels = ctx.manager->GetAllLabels();

    JSONArray result;
    for (const auto& label : labels) {
        result.push_back(JSONValue{label});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// listreceivedbyaddress - List amounts received by address
// ============================================================================

JSONValue listreceivedbyaddress(const JSONRPCRequest& request)
{
    auto& ctx = EnsureWalletContext();

    // Parse parameters
    int minconf = 1;
    bool includeEmpty = false;
    bool includeWatchonly = false;

    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        minconf = static_cast<int>(request.getParam(0).getInt());
    }
    if (request.paramCount() >= 2 && request.getParam(1).isBool()) {
        includeEmpty = request.getParam(1).getBool();
    }
    if (request.paramCount() >= 3 && request.getParam(2).isBool()) {
        includeWatchonly = request.getParam(2).getBool();
    }

    if (!ctx.manager) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Wallet manager not available");
    }

    // Get received amounts per address
    auto received = ctx.manager->GetReceivedByAddress(minconf);

    JSONArray result;
    for (const auto& [address, info] : received) {
        // Skip empty addresses unless requested
        if (!includeEmpty && info.amount == 0) {
            continue;
        }

        // Skip watch-only addresses unless requested
        if (info.isWatchonly && !includeWatchonly) {
            continue;
        }

        JSONObject entry;
        entry.emplace_back("address", JSONValue{address});
        entry.emplace_back("amount", JSONValue{static_cast<double>(info.amount) / COIN});
        entry.emplace_back("confirmations", JSONValue{static_cast<int64_t>(info.confirmations)});
        entry.emplace_back("label", JSONValue{info.label});

        JSONArray txids;
        for (const auto& txid : info.txids) {
            txids.push_back(JSONValue{txid});
        }
        entry.emplace_back("txids", JSONValue{std::move(txids)});

        // Include involvesWatchonly field if applicable
        if (info.isWatchonly) {
            entry.emplace_back("involvesWatchonly", JSONValue{true});
        }

        result.push_back(JSONValue{std::move(entry)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// listreceivedbyaddress info struct (defined in walletmanager.h)
// ============================================================================

// ============================================================================
// sendfaucet
// ============================================================================

// Faucet amount: 1.0 INT (testnet/signet only)
static constexpr CAmount FAUCET_AMOUNT = 1 * COIN;

// Minimum seconds between faucet requests per address
static constexpr int64_t FAUCET_COOLDOWN_SECS = 3600;  // 1 hour

// Track recent faucet claims: address -> last claim timestamp
static std::mutex g_faucet_mutex;
static std::map<std::string, int64_t> g_faucet_claims;

JSONValue sendfaucet(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required address parameter");
    }

    // Reject on mainnet
    auto chain = net::GetSelectedChain();
    if (chain == net::ChainType::MAINNET) {
        throw JSONRPCError(RPCErrorCode::MISC_ERROR, "sendfaucet is only available on testnet and signet");
    }

    std::string addrStr = request.getParam(0).getString();

    // Validate address
    wallet::CTxDestination dest;
    if (!DecodeAddress(addrStr, dest)) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid address");
    }

    // Rate limiting per address
    {
        std::lock_guard<std::mutex> lock(g_faucet_mutex);
        auto now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();

        auto it = g_faucet_claims.find(addrStr);
        if (it != g_faucet_claims.end()) {
            int64_t elapsed = now - it->second;
            if (elapsed < FAUCET_COOLDOWN_SECS) {
                int64_t remaining = FAUCET_COOLDOWN_SECS - elapsed;
                throw JSONRPCError(RPCErrorCode::MISC_ERROR,
                    "Rate limited. Try again in " + std::to_string(remaining) + " seconds");
            }
        }
        g_faucet_claims[addrStr] = now;
    }

    // Send via wallet
    auto& ctx = EnsureWalletContext();

    if (!ctx.utxoset || !ctx.getChainHeight) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "UTXO set not available");
    }

    int chainHeight = ctx.getChainHeight();
    auto coins = ctx.utxoset->GetSpendableCoins(chainHeight);
    if (coins.empty()) {
        throw JSONRPCError(RPCErrorCode::WALLET_INSUFFICIENT_FUNDS, "Faucet wallet has no spendable coins");
    }

    // Build signing provider (same pattern as sendtoaddress)
    class FaucetSigningProvider : public wallet::SigningProvider {
    public:
        FaucetSigningProvider(WalletContext& ctx) : m_ctx(ctx) {}

        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.walletdb) {
                std::vector<uint8_t> keyData;
                if (m_ctx.walletdb->ReadKey(keyId, keyData) == wallet::WalletError::OK) {
                    wallet::CPubKey pubkey;
                    if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                        wallet::CKey key;
                        if (key.Set(keyData.data(), keyData.size(), pubkey.data(), pubkey.size())) {
                            return key;
                        }
                    }
                }
            }
            return std::nullopt;
        }

        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (m_ctx.pubkeys && m_ctx.pubkeys->count(keyId)) {
                return m_ctx.pubkeys->at(keyId);
            }
            if (m_ctx.walletdb) {
                wallet::CPubKey pubkey;
                if (m_ctx.walletdb->ReadPubKey(keyId, pubkey) == wallet::WalletError::OK) {
                    return pubkey;
                }
            }
            return std::nullopt;
        }

        bool HaveKey(const wallet::CTxDestination& dest) const override {
            // Faucet has access to all wallet keys
            return true;
        }

    private:
        WalletContext& m_ctx;
    };

    FaucetSigningProvider provider(ctx);

    wallet::Recipient recipient{dest, FAUCET_AMOUNT, /*subtractFee=*/false};

    wallet::CTxDestination changeAddr;
    if (ctx.getChangeAddress) {
        changeAddr = ctx.getChangeAddress();
    } else if (ctx.walletdb) {
        auto keys = ctx.walletdb->GetKeys();
        if (!keys.empty()) {
            changeAddr = keys[0];
        }
    }

    wallet::TransactionBuildOptions options;
    options.changeAddress = changeAddr;
    options.sign = true;

    auto result = wallet::TransactionBuilder::Build({recipient}, coins, provider, options);
    if (!result.success) {
        // Undo rate limit on failure
        std::lock_guard<std::mutex> lock(g_faucet_mutex);
        g_faucet_claims.erase(addrStr);
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, result.error);
    }

    for (const auto& coin : result.usedCoins) {
        ctx.utxoset->SpendCoin(coin.outpoint);
    }

    LOG_INFO(logging::Category::WALLET, "Faucet sent " + std::to_string(FAUCET_AMOUNT) +
        " to " + addrStr.substr(0, 20) + "...");

    return JSONValue{result.tx->GetHash().ToString()};
}

// ============================================================================
// Registration
// ============================================================================

/**
 * Register wallet RPC commands with the server.
 * Commands include: getnewaddress, getaddressinfo, listaddresses, getbalance,
 * getunconfirmedbalance, listunspent, sendtoaddress, sendmany, gettransaction,
 * listtransactions, signmessage, verifymessage, dumpprivkey, dumpwallet,
 * importprivkey, getwalletinfo, listwallets, keypoolrefill, walletpassphrase,
 * walletlock, encryptwallet, walletpassphrasechange.
 */
void RegisterWalletRPCCommands(RPCServer& server)  // lgtm[cpp/poorly-documented-function]
{
    std::vector<RPCCommand> commands = {
        {
            "getnewaddress",
            RPCCategory::WALLET,
            "Generate a new INTcoin address.",
            {
                {"label", RPCArg::Type::STR, RPCArg::Flags::OPT, "Label for address"},
            },
            {RPCResult::Type::STR, "address"},
            {"getnewaddress", "getnewaddress \"myaddress\""},
            getnewaddress
        },
        {
            "getaddressinfo",
            RPCCategory::WALLET,
            "Get information about an address.",
            {{"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "The address to query"}},
            {RPCResult::Type::OBJ, "address info"},
            {"getaddressinfo \"int1q...\""},
            getaddressinfo
        },
        {
            "listaddresses",
            RPCCategory::WALLET,
            "List all addresses in the wallet.",
            {},
            {RPCResult::Type::ARR, "addresses"},
            {"listaddresses"},
            listaddresses
        },
        {
            "getbalance",
            RPCCategory::WALLET,
            "Get the wallet balance.",
            {{"minconf", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Minimum confirmations", "1"}},
            {RPCResult::Type::NUM, "balance"},
            {"getbalance", "getbalance 6"},
            getbalance
        },
        {
            "getunconfirmedbalance",
            RPCCategory::WALLET,
            "Get the unconfirmed balance.",
            {},
            {RPCResult::Type::NUM, "balance"},
            {"getunconfirmedbalance"},
            getunconfirmedbalance
        },
        {
            "listunspent",
            RPCCategory::WALLET,
            "List unspent transaction outputs.",
            {
                {"minconf", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Minimum confirmations", "1"},
                {"maxconf", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Maximum confirmations", "9999999"},
            },
            {RPCResult::Type::ARR, "unspent outputs"},
            {"listunspent", "listunspent 6 9999999"},
            listunspent
        },
        {
            "sendtoaddress",
            RPCCategory::WALLET,
            "Send INT to an address.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Destination address"},
                {"amount", RPCArg::Type::AMOUNT, RPCArg::Flags::NONE, "Amount in INT"},
                {"comment", RPCArg::Type::STR, RPCArg::Flags::OPT, "Comment"},
                {"subtractfee", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Subtract fee from amount", "false"},
            },
            {RPCResult::Type::STR_HEX, "txid"},
            {"sendtoaddress \"int1q...\" 0.1"},
            sendtoaddress
        },
        {
            "sendmany",
            RPCCategory::WALLET,
            "Send to multiple addresses.",
            {
                {"amounts", RPCArg::Type::OBJ, RPCArg::Flags::NONE, "{\"address\": amount, ...}"},
                {"minconf", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Minimum confirmations", "1"},
                {"comment", RPCArg::Type::STR, RPCArg::Flags::OPT, "Comment"},
            },
            {RPCResult::Type::STR_HEX, "txid"},
            {"sendmany \"{\\\"int1q...\\\": 0.1, \\\"int1q...\\\": 0.2}\""},
            sendmany
        },
        {
            "gettransaction",
            RPCCategory::WALLET,
            "Get detailed information about a wallet transaction.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID"},
                {"verbose", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include decoded tx", "false"},
            },
            {RPCResult::Type::OBJ, "transaction details"},
            {"gettransaction \"txid\""},
            gettransaction
        },
        {
            "listtransactions",
            RPCCategory::WALLET,
            "List wallet transactions.",
            {
                {"count", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number to return", "10"},
                {"skip", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number to skip", "0"},
            },
            {RPCResult::Type::ARR, "transactions"},
            {"listtransactions", "listtransactions 20 0"},
            listtransactions
        },
        {
            "signmessage",
            RPCCategory::WALLET,
            "Sign a message with a private key.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address to sign with"},
                {"message", RPCArg::Type::STR, RPCArg::Flags::NONE, "Message to sign"},
            },
            {RPCResult::Type::STR, "signature"},
            {"signmessage \"int1q...\" \"hello world\""},
            signmessage
        },
        {
            "verifymessage",
            RPCCategory::WALLET,
            "Verify a signed message.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address that signed"},
                {"signature", RPCArg::Type::STR, RPCArg::Flags::NONE, "Signature"},
                {"message", RPCArg::Type::STR, RPCArg::Flags::NONE, "Message"},
            },
            {RPCResult::Type::BOOL, "valid"},
            {"verifymessage \"int1q...\" \"signature\" \"hello world\""},
            verifymessage
        },
        {
            "dumpprivkey",
            RPCCategory::WALLET,
            "Dump private key for an address.",
            {{"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address"}},
            {RPCResult::Type::STR_HEX, "private key"},
            {"dumpprivkey \"int1q...\""},
            dumpprivkey
        },
        {
            "importprivkey",
            RPCCategory::WALLET,
            "Import a private key.",
            {
                {"privkey", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Private key"},
                {"label", RPCArg::Type::STR, RPCArg::Flags::OPT, "Label"},
                {"rescan", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Rescan blockchain", "true"},
            },
            {RPCResult::Type::NONE, ""},
            {"importprivkey \"privkey\""},
            importprivkey
        },
        {
            "importaddress",
            RPCCategory::WALLET,
            "Import an address as watch-only.\n"
            "Watch-only addresses are tracked for transactions but cannot be spent.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address to import"},
                {"label", RPCArg::Type::STR, RPCArg::Flags::OPT, "Label for the address"},
            },
            {RPCResult::Type::OBJ, "import result"},
            {"importaddress \"int1q...\"", "importaddress \"int1q...\" \"My watch-only\""},
            importaddress
        },
        {
            "listwatchonly",
            RPCCategory::WALLET,
            "List all watch-only addresses.",
            {},
            {RPCResult::Type::ARR, "watch-only addresses"},
            {"listwatchonly"},
            listwatchonly
        },
        {
            "removewatchonly",
            RPCCategory::WALLET,
            "Remove a watch-only address.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address to remove"},
            },
            {RPCResult::Type::OBJ, "removal result"},
            {"removewatchonly \"int1q...\""},
            removewatchonly
        },
        {
            "getwalletinfo",
            RPCCategory::WALLET,
            "Get wallet state info.",
            {},
            {RPCResult::Type::OBJ, "wallet info"},
            {"getwalletinfo"},
            getwalletinfo
        },
        {
            "listwallets",
            RPCCategory::WALLET,
            "List loaded wallets.\n"
            "INTcoin uses a single wallet model.",
            {},
            {RPCResult::Type::ARR, "wallet names"},
            {"listwallets"},
            listwallets
        },
        {
            "listwalletdir",
            RPCCategory::WALLET,
            "List wallets in the wallet directory.",
            {},
            {RPCResult::Type::OBJ, "wallets"},
            {"listwalletdir"},
            listwalletdir
        },
        {
            "createwallet",
            RPCCategory::WALLET,
            "Create a new wallet.\n"
            "INTcoin uses a single wallet that is auto-created on startup.",
            {
                {"wallet_name", RPCArg::Type::STR, RPCArg::Flags::NONE, "Wallet name (ignored)"},
                {"disable_private_keys", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Disable private keys (ignored)"},
                {"blank", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Create blank wallet (ignored)"},
                {"passphrase", RPCArg::Type::STR, RPCArg::Flags::OPT, "Passphrase (ignored)"},
            },
            {RPCResult::Type::OBJ, "wallet info"},
            {"createwallet \"mywallet\""},
            createwallet
        },
        {
            "loadwallet",
            RPCCategory::WALLET,
            "Load a wallet.\n"
            "INTcoin wallet is always loaded on startup.",
            {
                {"filename", RPCArg::Type::STR, RPCArg::Flags::NONE, "Wallet name (ignored)"},
            },
            {RPCResult::Type::OBJ, "wallet info"},
            {"loadwallet \"default\""},
            loadwallet
        },
        {
            "unloadwallet",
            RPCCategory::WALLET,
            "Unload a wallet.\n"
            "Not supported - INTcoin uses a single wallet model.",
            {
                {"wallet_name", RPCArg::Type::STR, RPCArg::Flags::OPT, "Wallet name (ignored)"},
            },
            {RPCResult::Type::OBJ, "result"},
            {"unloadwallet"},
            unloadwallet
        },
        // Wallet Encryption
        {
            "encryptwallet",
            RPCCategory::WALLET,
            "Encrypt the wallet with a passphrase.\n"
            "After encryption, any operations requiring private keys will need the wallet to be unlocked first.",
            {
                {"passphrase", RPCArg::Type::STR, RPCArg::Flags::NONE, "Passphrase (minimum 8 characters)"},
            },
            {RPCResult::Type::STR, "success message"},
            {"encryptwallet \"my secure passphrase\""},
            encryptwallet
        },
        {
            "walletlock",
            RPCCategory::WALLET,
            "Lock the wallet.\n"
            "Removes the encryption key from memory, requiring walletpassphrase to unlock.",
            {},
            {RPCResult::Type::NONE, ""},
            {"walletlock"},
            walletlock
        },
        {
            "walletpassphrase",
            RPCCategory::WALLET,
            "Unlock the wallet for a specified time.\n"
            "Required before signing transactions or accessing private keys.",
            {
                {"passphrase", RPCArg::Type::STR, RPCArg::Flags::NONE, "The wallet passphrase"},
                {"timeout", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Seconds to keep unlocked (default: 300)", "300"},
            },
            {RPCResult::Type::NONE, ""},
            {"walletpassphrase \"my passphrase\" 60"},
            walletpassphrase
        },
        {
            "walletpassphrasechange",
            RPCCategory::WALLET,
            "Change the wallet passphrase.",
            {
                {"oldpassphrase", RPCArg::Type::STR, RPCArg::Flags::NONE, "Current passphrase"},
                {"newpassphrase", RPCArg::Type::STR, RPCArg::Flags::NONE, "New passphrase (minimum 8 characters)"},
            },
            {RPCResult::Type::NONE, ""},
            {"walletpassphrasechange \"old\" \"new\""},
            walletpassphrasechange
        },
        // Wallet Operations
        {
            "abandontransaction",
            RPCCategory::WALLET,
            "Mark an unconfirmed transaction as abandoned.\n"
            "This allows the inputs to be respent. Only works on transactions not in the mempool.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID to abandon"},
            },
            {RPCResult::Type::NONE, ""},
            {"abandontransaction \"txid\""},
            abandontransaction
        },
        {
            "abortrescan",
            RPCCategory::WALLET,
            "Abort a running wallet rescan.",
            {},
            {RPCResult::Type::BOOL, "whether abort was successful"},
            {"abortrescan"},
            abortrescan
        },
        {
            "rescanblockchain",
            RPCCategory::WALLET,
            "Rescan the blockchain for wallet transactions.\n"
            "Use after importing keys or if transactions are missing.",
            {
                {"start_height", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Starting block height", "0"},
                {"stop_height", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Ending block height (default: chain tip)"},
            },
            {RPCResult::Type::OBJ, "rescan result"},
            {"rescanblockchain", "rescanblockchain 100000 200000"},
            rescanblockchain
        },
        {
            "lockunspent",
            RPCCategory::WALLET,
            "Lock or unlock unspent outputs.\n"
            "Locked outputs are not selected for spending.",
            {
                {"unlock", RPCArg::Type::BOOL, RPCArg::Flags::NONE, "true to unlock, false to lock"},
                {"transactions", RPCArg::Type::ARR, RPCArg::Flags::OPT, "Array of {txid, vout} objects"},
            },
            {RPCResult::Type::BOOL, "success"},
            {"lockunspent false \"[{\\\"txid\\\":\\\"...\\\",\\\"vout\\\":0}]\""},
            lockunspent
        },
        {
            "listlockunspent",
            RPCCategory::WALLET,
            "List all locked unspent outputs.",
            {},
            {RPCResult::Type::ARR, "array of locked outputs"},
            {"listlockunspent"},
            listlockunspent
        },
        {
            "getbalances",
            RPCCategory::WALLET,
            "Get detailed balance information.\n"
            "Returns balances for both owned and watch-only addresses.",
            {},
            {RPCResult::Type::OBJ, "balances"},
            {"getbalances"},
            getbalances
        },
        {
            "backupwallet",
            RPCCategory::WALLET,
            "Backup the wallet to a file.",
            {
                {"destination", RPCArg::Type::STR, RPCArg::Flags::NONE, "Destination file path"},
            },
            {RPCResult::Type::NONE, ""},
            {"backupwallet \"/path/to/backup.dat\""},
            backupwallet
        },
        {
            "validateaddress",
            RPCCategory::WALLET,
            "Validate an INTcoin address.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address to validate"},
            },
            {RPCResult::Type::OBJ, "validation result"},
            {"validateaddress \"int1q...\""},
            validateaddress
        },
        {
            "getrawchangeaddress",
            RPCCategory::WALLET,
            "Get a new change address.\n"
            "For use with raw transactions.",
            {},
            {RPCResult::Type::STR, "change address"},
            {"getrawchangeaddress"},
            getrawchangeaddress
        },
        {
            "bumpfee",
            RPCCategory::WALLET,
            "Bump the fee of an unconfirmed transaction using RBF.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID to bump"},
                {"options", RPCArg::Type::OBJ, RPCArg::Flags::OPT, "Options object"},
            },
            {RPCResult::Type::OBJ, "bump result"},
            {"bumpfee \"txid\"", "bumpfee \"txid\" {\"fee_rate\": 10}"},
            bumpfee
        },
        {
            "psbtbumpfee",
            RPCCategory::WALLET,
            "Create a PST to bump the fee of a transaction.",
            {
                {"txid", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Transaction ID to bump"},
                {"options", RPCArg::Type::OBJ, RPCArg::Flags::OPT, "Options object"},
            },
            {RPCResult::Type::OBJ, "PST bump result"},
            {"psbtbumpfee \"txid\""},
            psbtbumpfee
        },
        // BIP 329: Wallet Labels
        {
            "exportlabels",
            RPCCategory::WALLET,
            "Export wallet labels in BIP 329 format.\n"
            "Returns JSON Lines format with label records for addresses and transactions.",
            {
                {"filename", RPCArg::Type::STR, RPCArg::Flags::OPT, "Output file path (if omitted, returns data directly)"},
            },
            {RPCResult::Type::OBJ, "export result"},
            {"exportlabels", "exportlabels \"/path/to/labels.jsonl\""},
            exportlabels
        },
        {
            "importlabels",
            RPCCategory::WALLET,
            "Import wallet labels from BIP 329 format.\n"
            "Accepts JSON Lines string or file path.",
            {
                {"input", RPCArg::Type::STR, RPCArg::Flags::NONE, "JSON Lines string or file path"},
            },
            {RPCResult::Type::OBJ, "import result"},
            {"importlabels \"{\\\"type\\\":\\\"addr\\\",...}\"", "importlabels \"/path/to/labels.jsonl\""},
            importlabels
        },
        // IIP-47: Reusable Payment Codes
        {
            "createpaymentcode",
            RPCCategory::WALLET,
            "Create a reusable payment code (IIP-47).\n"
            "Generates a Kyber1024-based payment code for receiving payments without address reuse.",
            {},
            {RPCResult::Type::OBJ, "payment code info"},
            {"createpaymentcode"},
            createpaymentcode
        },
        {
            "getpaymentcode",
            RPCCategory::WALLET,
            "Get the wallet's reusable payment code (IIP-47).",
            {},
            {RPCResult::Type::OBJ, "payment code info"},
            {"getpaymentcode"},
            getpaymentcode
        },
        {
            "decodepaymentcode",
            RPCCategory::WALLET,
            "Decode a payment code string.\n"
            "Returns information about a Bech32m-encoded payment code.",
            {
                {"paymentcode", RPCArg::Type::STR, RPCArg::Flags::NONE, "Payment code to decode"},
            },
            {RPCResult::Type::OBJ, "decoded payment code"},
            {"decodepaymentcode \"pay1...\""},
            decodepaymentcode
        },
        {
            "listpaymentcodenotifications",
            RPCCategory::WALLET,
            "List all payment code notifications received.\n"
            "Shows senders who have established payment channels with this wallet.",
            {},
            {RPCResult::Type::ARR, "notifications"},
            {"listpaymentcodenotifications"},
            listpaymentcodenotifications
        },
        {
            "getpaymentcodeaddress",
            RPCCategory::WALLET,
            "Derive a payment address from a notification.\n"
            "Returns the address at the given index for a sender identified by their payment code identifier.",
            {
                {"identifier", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "4-byte sender identifier (hex)"},
                {"index", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Address index (0, 1, 2, ...)"},
            },
            {RPCResult::Type::OBJ, "address info"},
            {"getpaymentcodeaddress \"01234567\" 0"},
            getpaymentcodeaddress
        },
        // Modern send interface
        {
            "send",
            RPCCategory::WALLET,
            "Send INT to multiple addresses with advanced options.\n"
            "Modern unified interface for creating transactions.",
            {
                {"outputs", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                    "Array of outputs: [{\"address\": amount}, ...] or [[\"address\", amount], ...]"},
                {"options", RPCArg::Type::OBJ, RPCArg::Flags::OPT, "Options object (conf_target, fee_rate, etc.)"},
            },
            {RPCResult::Type::OBJ, "{txid, complete}"},
            {"send \"[{\\\"int1q...\\\": 0.1}]\"", "send \"[[\\\"int1q...\\\", 0.1]]\" \"{\\\"conf_target\\\": 6}\""},
            send
        },
        {
            "sendall",
            RPCCategory::WALLET,
            "Sweep all funds to specified recipients.\n"
            "Sends entire wallet balance minus fees.",
            {
                {"recipients", RPCArg::Type::ARR, RPCArg::Flags::NONE,
                    "Array of recipient addresses or single address"},
                {"options", RPCArg::Type::OBJ, RPCArg::Flags::OPT, "Options object"},
            },
            {RPCResult::Type::OBJ, "{txid, complete, fee}"},
            {"sendall \"[\\\"int1q...\\\"]\"", "sendall \"int1q...\""},
            sendall
        },
        // Label management
        {
            "setlabel",
            RPCCategory::WALLET,
            "Set the label for an address.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "The address to label"},
                {"label", RPCArg::Type::STR, RPCArg::Flags::NONE, "The label to assign"},
            },
            {RPCResult::Type::NONE, ""},
            {"setlabel \"int1q...\" \"donations\""},
            setlabel
        },
        {
            "getaddressesbylabel",
            RPCCategory::WALLET,
            "Get all addresses with the specified label.",
            {
                {"label", RPCArg::Type::STR, RPCArg::Flags::NONE, "The label to search for"},
            },
            {RPCResult::Type::OBJ, "Map of addresses to address info"},
            {"getaddressesbylabel \"donations\""},
            getaddressesbylabel
        },
        {
            "listlabels",
            RPCCategory::WALLET,
            "List all labels in the wallet.",
            {
                {"purpose", RPCArg::Type::STR, RPCArg::Flags::OPT, "Filter by purpose (receive/send)"},
            },
            {RPCResult::Type::ARR, "Array of label strings"},
            {"listlabels", "listlabels \"receive\""},
            listlabels
        },
        {
            "listreceivedbyaddress",
            RPCCategory::WALLET,
            "List amounts received by each address.",
            {
                {"minconf", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Minimum confirmations", "1"},
                {"include_empty", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include addresses with 0 received", "false"},
                {"include_watchonly", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Include watch-only addresses", "false"},
            },
            {RPCResult::Type::ARR, "Array of {address, amount, confirmations, label, txids}"},
            {"listreceivedbyaddress", "listreceivedbyaddress 6 true"},
            listreceivedbyaddress
        },
        // Faucet (testnet/signet only)
        {
            "sendfaucet",
            RPCCategory::WALLET,
            "Send faucet coins to an address (testnet/signet only). Rate limited to once per hour per address.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "The address to send faucet coins to"},
            },
            {RPCResult::Type::STR, "txid"},
            {"sendfaucet \"int1q...\""},
            sendfaucet
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
