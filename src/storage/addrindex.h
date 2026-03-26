// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_STORAGE_ADDRINDEX_H
#define INTCOIN_STORAGE_ADDRINDEX_H

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <storage/db.h>
#include <util/serialize.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace storage {

/**
 * Entry in an address's transaction history.
 *
 * Represents a single occurrence of an address in a transaction,
 * either as an input (spending) or output (receiving).
 */
struct AddressHistoryEntry {
    uint256 txid;           // Transaction ID
    int32_t block_height;   // Block height (-1 for unconfirmed)
    int64_t timestamp;      // Block timestamp (Unix time)
    bool is_input;          // true if address was an input (spending), false if output (receiving)
    CAmount value;          // Amount sent/received in base units
    uint32_t vout_index;    // Output index in transaction (for outputs)

    AddressHistoryEntry() : block_height{-1}, timestamp{0}, is_input{false}, value{0}, vout_index{0} {}

    AddressHistoryEntry(const uint256& txidIn, int32_t heightIn, int64_t timestampIn,
                        bool isInputIn, CAmount valueIn, uint32_t voutIn = 0)
        : txid{txidIn}, block_height{heightIn}, timestamp{timestampIn},
          is_input{isInputIn}, value{valueIn}, vout_index{voutIn} {}

    template<typename Stream>
    void Serialize(Stream& s) const
    {
        ::Serialize(s, txid);
        ::Serialize(s, block_height);
        ::Serialize(s, timestamp);
        uint8_t flags = is_input ? 1 : 0;
        ::Serialize(s, flags);
        ::Serialize(s, value);
        ::Serialize(s, vout_index);
    }

    template<typename Stream>
    void Unserialize(Stream& s)
    {
        ::Unserialize(s, txid);
        ::Unserialize(s, block_height);
        ::Unserialize(s, timestamp);
        uint8_t flags;
        ::Unserialize(s, flags);
        is_input = (flags & 1) != 0;
        ::Unserialize(s, value);
        ::Unserialize(s, vout_index);
    }

    bool operator==(const AddressHistoryEntry& other) const {
        return txid == other.txid &&
               block_height == other.block_height &&
               is_input == other.is_input &&
               vout_index == other.vout_index;
    }
};

/**
 * Address balance summary.
 */
struct AddressBalance {
    CAmount total_received{0};    // Total amount received
    CAmount total_sent{0};        // Total amount sent
    uint64_t tx_count{0};         // Number of transactions involving this address

    CAmount GetBalance() const { return total_received - total_sent; }
};

/**
 * Address index statistics.
 */
struct AddressIndexStats {
    uint64_t address_count{0};    // Number of indexed addresses
    uint64_t entry_count{0};      // Total number of history entries
    int32_t best_height{-1};      // Best indexed block height
    uint256 best_block;           // Best indexed block hash
};

/**
 * Address Index.
 *
 * Maintains an index of address -> transaction history mappings for
 * efficient address lookups. Used by the block explorer to provide
 * address balance and transaction history queries.
 *
 * Database Key Format:
 *   'a' + <20-byte address hash> + <8-byte height (BE)> + <32-byte txid> + <1-byte is_input> + <4-byte vout>
 *
 * This key format allows efficient iteration by address and height range.
 *
 * Thread Safety:
 *   All public methods are thread-safe. Uses a mutex to protect
 *   internal state and database operations.
 */
class AddressIndex {
public:
    /**
     * Construct an address index.
     *
     * @param useMemoryDb  If true, use in-memory database (for testing).
     *                     If false, use LevelDB for persistent storage.
     */
    explicit AddressIndex(bool useMemoryDb = false);
    ~AddressIndex();

    // Non-copyable
    AddressIndex(const AddressIndex&) = delete;
    AddressIndex& operator=(const AddressIndex&) = delete;

    /**
     * Initialize the address index.
     *
     * @param datadir  Data directory path
     * @return true on success
     */
    bool Initialize(const std::filesystem::path& datadir);

    /**
     * Shutdown the address index.
     */
    void Shutdown();

    /**
     * Check if initialized.
     */
    bool IsInitialized() const;

    /**
     * Add a transaction to the index.
     *
     * Extracts all addresses from inputs and outputs and adds
     * corresponding entries to the index.
     *
     * @param tx           The transaction to index
     * @param block_height Block height containing the transaction
     * @param timestamp    Block timestamp
     * @param spent_outputs Map of spent outpoints to their previous outputs
     *                      (needed to determine input addresses)
     * @return true on success
     */
    bool AddTransaction(const CTransaction& tx, int32_t block_height, int64_t timestamp,
                        const std::function<std::optional<CTxOut>(const COutPoint&)>& getSpentOutput);

    /**
     * Remove a transaction from the index (for reorg handling).
     *
     * @param tx           The transaction to remove
     * @param block_height Block height that was reverted
     * @param getSpentOutput Callback to get the spent output for an input
     * @return true on success
     */
    bool RemoveTransaction(const CTransaction& tx, int32_t block_height,
                           const std::function<std::optional<CTxOut>(const COutPoint&)>& getSpentOutput);

    /**
     * Get transaction history for an address.
     *
     * @param address  Address string (Bech32 encoded)
     * @param limit    Maximum number of entries to return (0 = no limit)
     * @param offset   Number of entries to skip
     * @return Vector of history entries, ordered by height descending
     */
    std::vector<AddressHistoryEntry> GetAddressHistory(const std::string& address,
                                                       size_t limit = 0,
                                                       size_t offset = 0) const;

    /**
     * Get transaction history for an address hash.
     *
     * @param hash160  20-byte address hash (CKeyID or CScriptID)
     * @param limit    Maximum number of entries to return (0 = no limit)
     * @param offset   Number of entries to skip
     * @return Vector of history entries, ordered by height descending
     */
    std::vector<AddressHistoryEntry> GetAddressHistoryByHash(const uint160& hash160,
                                                             size_t limit = 0,
                                                             size_t offset = 0) const;

    /**
     * Get address balance summary.
     *
     * @param address  Address string (Bech32 encoded)
     * @return Balance summary, or nullopt if address not found
     */
    std::optional<AddressBalance> GetAddressBalance(const std::string& address) const;

    /**
     * Get address balance summary by hash.
     *
     * @param hash160  20-byte address hash
     * @return Balance summary, or nullopt if address not found
     */
    std::optional<AddressBalance> GetAddressBalanceByHash(const uint160& hash160) const;

    /**
     * Get transactions at a specific address and height.
     *
     * @param address      Address string
     * @param block_height Block height to query
     * @return Vector of history entries at that height
     */
    std::vector<AddressHistoryEntry> GetAddressTransactionsAtHeight(const std::string& address,
                                                                    int32_t block_height) const;

    /**
     * Set the best indexed block.
     *
     * @param hash   Block hash
     * @param height Block height
     */
    void SetBestBlock(const uint256& hash, int32_t height);

    /**
     * Get the best indexed block hash.
     */
    uint256 GetBestBlock() const;

    /**
     * Get the best indexed block height.
     */
    int32_t GetBestHeight() const;

    /**
     * Get index statistics.
     */
    AddressIndexStats GetStats() const;

    /**
     * Flush pending writes to disk.
     */
    void Flush();

private:
    // Database key prefixes
    static constexpr uint8_t DB_PREFIX_ADDR = 'a';    // Address history entries
    static constexpr uint8_t DB_PREFIX_BALANCE = 'b'; // Address balance cache
    static constexpr uint8_t DB_PREFIX_BEST = 'B';    // Best block info
    static constexpr uint8_t DB_PREFIX_STATS = 'S';   // Statistics

    /**
     * Make a database key for an address history entry.
     */
    std::vector<uint8_t> MakeHistoryKey(const uint160& hash160, int32_t height,
                                        const uint256& txid, bool is_input,
                                        uint32_t vout_index) const;

    /**
     * Make a prefix key for iterating all entries of an address.
     */
    std::vector<uint8_t> MakeAddressPrefix(const uint160& hash160) const;

    /**
     * Make a balance key for an address.
     */
    std::vector<uint8_t> MakeBalanceKey(const uint160& hash160) const;

    /**
     * Extract address hash from scriptPubKey.
     * @return Address hash, or nullopt if script is not a standard address type
     */
    std::optional<uint160> ExtractAddressHash(const std::vector<uint8_t>& scriptPubKey) const;

    /**
     * Update balance cache for an address.
     */
    void UpdateBalance(const uint160& hash160, CAmount delta, bool is_input);

    /**
     * Load and save best block info.
     */
    void LoadBestBlock();
    void SaveBestBlock();

    std::unique_ptr<IDatabase> m_db;
    mutable std::mutex m_mutex;
    bool m_initialized{false};
    bool m_useMemoryDb{false};

    // Best block tracking
    uint256 m_bestBlock;
    int32_t m_bestHeight{-1};
};

/**
 * Global address index instance.
 */
AddressIndex& GetAddressIndex();

/**
 * Initialize the global address index.
 */
bool InitializeAddressIndex(const std::filesystem::path& datadir, bool useMemoryDb = false);

/**
 * Shutdown the global address index.
 */
void ShutdownAddressIndex();

} // namespace storage

#endif // INTCOIN_STORAGE_ADDRINDEX_H
