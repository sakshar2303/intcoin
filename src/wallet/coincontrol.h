// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_COINCONTROL_H
#define INTCOIN_WALLET_COINCONTROL_H

#include <policy/feerate.h>
#include <primitives/transaction.h>
#include <wallet/wallet.h>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace wallet {

/** Default minimum confirmation depth for coin selection */
constexpr int DEFAULT_MIN_DEPTH = 0;

/** Default maximum confirmation depth for coin selection */
constexpr int DEFAULT_MAX_DEPTH = 9999999;

/** Default transaction version */
constexpr int32_t DEFAULT_WALLET_TX_VERSION = CTransaction::CURRENT_VERSION;

/** Default for -avoidpartialspends */
constexpr bool DEFAULT_AVOIDPARTIALSPENDS = false;

/**
 * Output type for change address generation.
 */
enum class OutputType {
    LEGACY,    //!< P2PKH (pay-to-pubkey-hash)
    P2SH,      //!< P2SH (pay-to-script-hash)
    // Note: INTcoin uses Dilithium5 signatures, so no SegWit types
};

/**
 * Fee estimation mode.
 */
enum class FeeEstimateMode {
    UNSET,         //!< Use default settings based on policy
    ECONOMICAL,    //!< Low priority, willing to wait longer
    CONSERVATIVE,  //!< Higher priority, pay more for faster confirmation
};

/**
 * A preselected input for coin control.
 *
 * This class stores information about an input that has been manually
 * selected for inclusion in a transaction, including optional metadata
 * for accurate fee calculation.
 */
class PreselectedInput {
private:
    //! The previous output being spent by this input
    std::optional<CTxOut> m_txout;
    //! The input weight for spending this input (for fee calculation)
    std::optional<int64_t> m_weight;
    //! The sequence number for this input
    std::optional<uint32_t> m_sequence;
    //! The position in the inputs vector for this input
    std::optional<unsigned int> m_pos;

public:
    /**
     * Set the previous output for this input.
     * Only necessary if the input is expected to be an external input.
     */
    void SetTxOut(const CTxOut& txout);

    /** Retrieve the previous output for this input. */
    CTxOut GetTxOut() const;

    /** Return whether the previous output is set for this input. */
    bool HasTxOut() const;

    /** Set the weight for this input (for fee calculation). */
    void SetInputWeight(int64_t weight);

    /** Retrieve the input weight for this input. */
    std::optional<int64_t> GetInputWeight() const;

    /** Set the sequence for this input. */
    void SetSequence(uint32_t sequence);

    /** Retrieve the sequence for this input. */
    std::optional<uint32_t> GetSequence() const;

    /** Store the position of this input. */
    void SetPosition(unsigned int pos);

    /** Retrieve the position of this input. */
    std::optional<unsigned int> GetPosition() const;
};

/**
 * Coin Control Features.
 *
 * CCoinControl provides fine-grained control over transaction construction,
 * allowing users to:
 * - Select specific UTXOs to spend
 * - Override change address
 * - Set custom fee rates
 * - Control confirmation depth requirements
 * - Enable/disable RBF signaling
 *
 * This is used by wallet RPCs like fundrawtransaction, sendtoaddress, etc.
 */
class CCoinControl {
public:
    //! Custom change destination, if not set an address is generated
    CTxDestination destChange = std::monostate{};

    //! Override the default change type if set, ignored if destChange is set
    std::optional<OutputType> m_change_type;

    //! If false, only safe (confirmed) inputs will be used
    bool m_include_unsafe_inputs = false;

    //! If true, the selection process can add extra unselected inputs from
    //! the wallet while requiring all selected inputs be used
    bool m_allow_other_inputs = true;

    //! If true, automatic input selection is enabled (add unselected inputs)
    //! This controls whether the wallet can add inputs beyond preselected ones
    bool m_add_inputs = true;

    //! Override automatic min/max checks on fee, m_feerate must be set if true
    bool fOverrideFeeRate = false;

    //! Override the wallet's fee rate if set
    std::optional<CFeeRate> m_feerate;

    //! Override the default confirmation target if set
    std::optional<unsigned int> m_confirm_target;

    //! Override the wallet's RBF signaling preference if set
    std::optional<bool> m_signal_bip125_rbf;

    //! Avoid partial use of funds sent to a given address
    bool m_avoid_partial_spends = DEFAULT_AVOIDPARTIALSPENDS;

    //! Forbids inclusion of dirty (previously used) addresses
    bool m_avoid_address_reuse = false;

    //! Fee estimation mode to control arguments to fee estimator
    FeeEstimateMode m_fee_mode = FeeEstimateMode::UNSET;

    //! Minimum chain depth value for coin availability
    int m_min_depth = DEFAULT_MIN_DEPTH;

    //! Maximum chain depth value for coin availability
    int m_max_depth = DEFAULT_MAX_DEPTH;

    //! Transaction version
    uint32_t m_version = DEFAULT_WALLET_TX_VERSION;

    //! Optional locktime
    std::optional<uint32_t> m_locktime;

    //! Caps weight of resulting tx (optional)
    std::optional<int> m_max_tx_weight;

    CCoinControl();

    /**
     * Returns true if there are pre-selected inputs.
     */
    bool HasSelected() const;

    /**
     * Returns true if the given output is pre-selected.
     */
    bool IsSelected(const COutPoint& outpoint) const;

    /**
     * Returns true if the given output is selected as an external input.
     */
    bool IsExternalSelected(const COutPoint& outpoint) const;

    /**
     * Returns the external output for the given outpoint if it exists.
     */
    std::optional<CTxOut> GetExternalOutput(const COutPoint& outpoint) const;

    /**
     * Lock-in the given output for spending.
     * The output will be included in the transaction even if it's not
     * the most optimal choice.
     */
    PreselectedInput& Select(const COutPoint& outpoint);

    /**
     * Unselects the given output.
     */
    void UnSelect(const COutPoint& outpoint);

    /**
     * Unselects all outputs.
     */
    void UnSelectAll();

    /**
     * List the selected inputs.
     */
    std::vector<COutPoint> ListSelected() const;

    /**
     * Set an input's weight for accurate fee calculation.
     */
    void SetInputWeight(const COutPoint& outpoint, int64_t weight);

    /**
     * Returns the input weight if set.
     */
    std::optional<int64_t> GetInputWeight(const COutPoint& outpoint) const;

    /**
     * Retrieve the sequence for an input.
     */
    std::optional<uint32_t> GetSequence(const COutPoint& outpoint) const;

    /**
     * Returns true if there is a selection order.
     */
    bool HasSelectedOrder() const {
        return m_selection_pos > 0;
    }

    /**
     * Get the selection position of an input.
     */
    std::optional<unsigned int> GetSelectionPos(const COutPoint& outpoint) const {
        const auto it = m_selected.find(outpoint);
        if (it == m_selected.end()) {
            return std::nullopt;
        }
        return it->second.GetPosition();
    }

private:
    //! Selected inputs (inputs that will be used, regardless of optimality)
    std::map<COutPoint, PreselectedInput> m_selected;

    //! Counter for selection order
    unsigned int m_selection_pos{0};
};

} // namespace wallet

#endif // INTCOIN_WALLET_COINCONTROL_H
