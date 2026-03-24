// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_ROUTER_H
#define INTCOIN_LIGHTNING_ROUTER_H

#include <lightning/onion.h>
#include <primitives/uint256.h>
#include <consensus/amount.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <set>
#include <vector>

namespace lightning {

/**
 * Channel policy for routing.
 *
 * Contains fee and CLTV parameters as announced by channel endpoints.
 */
struct ChannelPolicy {
    wallet::CPubKey node_id;           // Node announcing this policy
    ShortChannelId short_channel_id;   // Channel this policy applies to

    // Routing parameters
    CAmount base_fee_mint{0};          // Base fee in milli-INT
    uint32_t fee_rate_ppm{0};          // Proportional fee in parts per million
    uint32_t cltv_expiry_delta{0};     // CLTV delta required
    CAmount htlc_minimum_mint{0};      // Minimum HTLC amount
    CAmount htlc_maximum_mint{0};      // Maximum HTLC amount (0 = no limit)

    // Timestamps
    uint32_t timestamp{0};             // Policy update timestamp

    // Flags
    bool disabled{false};              // Channel direction disabled

    /**
     * Calculate the fee for forwarding a given amount.
     */
    CAmount CalculateFee(CAmount amount_mint) const {
        return base_fee_mint + (amount_mint * fee_rate_ppm) / 1000000;
    }

    /**
     * Check if an amount is within channel limits.
     */
    bool CanRoute(CAmount amount_mint) const {
        if (disabled) return false;
        if (amount_mint < htlc_minimum_mint) return false;
        if (htlc_maximum_mint > 0 && amount_mint > htlc_maximum_mint) return false;
        return true;
    }
};

/**
 * Channel information from network graph.
 */
struct ChannelInfo {
    ShortChannelId short_channel_id;
    wallet::CPubKey node1;             // First node (lexicographically smaller)
    wallet::CPubKey node2;             // Second node
    CAmount capacity_mint{0};          // Total channel capacity

    // Policies for each direction
    std::optional<ChannelPolicy> policy1_to_2;  // node1 -> node2
    std::optional<ChannelPolicy> policy2_to_1;  // node2 -> node1

    // Channel features
    uint64_t features{0};

    /**
     * Get the policy for routing from source to destination.
     */
    const ChannelPolicy* GetPolicy(const wallet::CPubKey& from) const {
        if (from == node1 && policy1_to_2) return &*policy1_to_2;
        if (from == node2 && policy2_to_1) return &*policy2_to_1;
        return nullptr;
    }

    /**
     * Get the other node in the channel.
     */
    wallet::CPubKey GetOtherNode(const wallet::CPubKey& node) const {
        return (node == node1) ? node2 : node1;
    }
};

/**
 * Node information from network graph.
 */
struct NodeInfo {
    wallet::CPubKey node_id;
    std::string alias;
    uint32_t color{0};                 // RGB color (24-bit)
    std::vector<std::string> addresses; // Network addresses
    uint64_t features{0};              // Node features
    uint32_t timestamp{0};             // Last update

    // Connected channels
    std::set<ShortChannelId> channels;
};

/**
 * Route scoring parameters.
 *
 * Controls how routes are ranked during pathfinding.
 */
struct RouteScoreParams {
    // Fee weight (higher = prefer lower fees)
    double fee_weight{1.0};

    // CLTV weight (higher = prefer shorter timelocks)
    double cltv_weight{0.1};

    // Capacity weight (higher = prefer higher capacity channels)
    double capacity_weight{0.01};

    // Penalty for channels with low capacity relative to payment
    double low_capacity_penalty{100.0};

    // Penalty multiplier for untried channels
    double untried_penalty{1.0};

    // Maximum CLTV delta allowed for the entire route
    uint32_t max_total_cltv{2016};     // ~2 weeks

    // Risk factor for long timelocks (per block)
    double cltv_risk_factor{0.000001};
};

/**
 * Pathfinding result with route details.
 */
struct PathfindingResult {
    bool success{false};
    std::string error;

    // Found route
    PaymentRoute route;

    // Scoring details
    double total_score{0};
    CAmount total_fees_mint{0};
    uint32_t total_cltv{0};

    // Alternative routes (for backup)
    std::vector<PaymentRoute> alternatives;
};

/**
 * Multi-path payment result.
 */
struct MPPResult {
    bool success{false};
    std::string error;

    // Payment parts
    std::vector<PaymentRoute> parts;

    // Total fees across all parts
    CAmount total_fees_mint{0};

    // Payment secret for MPP
    uint256 payment_secret;
};

/**
 * Route hints from invoice.
 *
 * Private channels included in invoices to enable routing.
 */
struct RouteHint {
    wallet::CPubKey node_id;
    ShortChannelId short_channel_id;
    CAmount base_fee_mint{0};
    uint32_t fee_rate_ppm{0};
    uint32_t cltv_expiry_delta{0};
};

/**
 * Payment attempt record for pathfinding feedback.
 */
struct PaymentAttempt {
    ShortChannelId channel;
    wallet::CPubKey node;
    bool success{false};
    OnionErrorCode error_code{OnionErrorCode::TEMPORARY_NODE_FAILURE};
    int64_t timestamp{0};
};

/**
 * Network graph for Lightning routing.
 *
 * Stores channel and node information from gossip messages.
 */
class NetworkGraph {
public:
    NetworkGraph() = default;

    /**
     * Add or update a channel.
     */
    bool AddChannel(const ChannelInfo& channel);

    /**
     * Update channel policy.
     */
    bool UpdatePolicy(const ChannelPolicy& policy);

    /**
     * Add or update a node.
     */
    bool AddNode(const NodeInfo& node);

    /**
     * Remove a channel (closed).
     */
    void RemoveChannel(ShortChannelId scid);

    /**
     * Get channel by short channel ID.
     */
    const ChannelInfo* GetChannel(ShortChannelId scid) const;

    /**
     * Get node by public key.
     */
    const NodeInfo* GetNode(const wallet::CPubKey& node_id) const;

    /**
     * Get all channels for a node.
     */
    std::vector<const ChannelInfo*> GetNodeChannels(const wallet::CPubKey& node_id) const;

    /**
     * Get all channels in the graph.
     */
    std::vector<const ChannelInfo*> GetAllChannels() const;

    /**
     * Get all nodes in the graph.
     */
    std::vector<const NodeInfo*> GetAllNodes() const;

    /**
     * Get graph statistics.
     */
    size_t GetChannelCount() const { return m_channels.size(); }
    size_t GetNodeCount() const { return m_nodes.size(); }

    /**
     * Prune stale channels (not updated within timeout).
     */
    size_t PruneStaleChannels(uint32_t max_age_seconds);

    /**
     * Check if a path exists between two nodes.
     */
    bool HasPath(const wallet::CPubKey& source, const wallet::CPubKey& dest) const;

private:
    std::map<uint64_t, ChannelInfo> m_channels;  // Keyed by short_channel_id.id
    std::map<std::vector<uint8_t>, NodeInfo> m_nodes;  // Keyed by serialized pubkey

    // Index: node_id -> channel IDs
    std::map<std::vector<uint8_t>, std::set<uint64_t>> m_node_channels;
};

/**
 * Mission control for payment attempt tracking.
 *
 * Records success/failure of payment attempts to improve future routing.
 */
class MissionControl {
public:
    MissionControl() = default;

    /**
     * Record a payment attempt result.
     */
    void RecordAttempt(const PaymentAttempt& attempt);

    /**
     * Get the success probability for a channel.
     */
    double GetChannelProbability(ShortChannelId scid, const wallet::CPubKey& node) const;

    /**
     * Get the success probability for a node.
     */
    double GetNodeProbability(const wallet::CPubKey& node) const;

    /**
     * Reset statistics for a channel (e.g., after policy update).
     */
    void ResetChannel(ShortChannelId scid);

    /**
     * Prune old attempt records.
     */
    void PruneOldAttempts(int64_t max_age_seconds);

    /**
     * Check if a channel should be temporarily avoided.
     */
    bool IsChannelPenalized(ShortChannelId scid, const wallet::CPubKey& node) const;

private:
    struct ChannelStats {
        int success_count{0};
        int failure_count{0};
        int64_t last_failure{0};
        OnionErrorCode last_error{OnionErrorCode::TEMPORARY_NODE_FAILURE};
    };

    std::map<uint64_t, ChannelStats> m_channel_stats;
    std::map<std::vector<uint8_t>, int> m_node_failures;

    static constexpr int64_t PENALTY_HALF_LIFE = 3600;  // 1 hour
    static constexpr int64_t FAILURE_PENALTY_DURATION = 60;  // 1 minute
};

/**
 * Payment router.
 *
 * Finds optimal routes through the Lightning Network using Dijkstra's algorithm
 * with custom scoring based on fees, capacity, and reliability.
 */
class PaymentRouter {
public:
    /**
     * Initialize with network graph and mission control.
     */
    PaymentRouter(const NetworkGraph& graph, MissionControl& mission_control);

    /**
     * Find a route from source to destination.
     *
     * @param source Our node public key
     * @param dest Destination node public key
     * @param amount_mint Amount to send in milli-INT
     * @param final_cltv_delta Final CLTV delta for destination
     * @param route_hints Private channel hints from invoice
     * @param params Scoring parameters
     * @return Pathfinding result with best route
     */
    PathfindingResult FindRoute(
        const wallet::CPubKey& source,
        const wallet::CPubKey& dest,
        CAmount amount_mint,
        uint32_t final_cltv_delta,
        const std::vector<RouteHint>& route_hints = {},
        const RouteScoreParams& params = RouteScoreParams{});

    /**
     * Find multiple paths for multi-path payment.
     *
     * @param source Our node public key
     * @param dest Destination node public key
     * @param total_amount_mint Total amount to send
     * @param max_parts Maximum number of payment parts
     * @param final_cltv_delta Final CLTV delta for destination
     * @param route_hints Private channel hints from invoice
     * @param params Scoring parameters
     * @return MPP result with payment parts
     */
    MPPResult FindMultiPathRoute(
        const wallet::CPubKey& source,
        const wallet::CPubKey& dest,
        CAmount total_amount_mint,
        size_t max_parts,
        uint32_t final_cltv_delta,
        const std::vector<RouteHint>& route_hints = {},
        const RouteScoreParams& params = RouteScoreParams{});

    /**
     * Process payment result and update mission control.
     *
     * @param route The attempted route
     * @param success Whether payment succeeded
     * @param failing_hop Index of failing hop (if failed)
     * @param error_code Error code from failing hop
     */
    void ProcessPaymentResult(
        const PaymentRoute& route,
        bool success,
        size_t failing_hop = 0,
        OnionErrorCode error_code = OnionErrorCode::TEMPORARY_NODE_FAILURE);

    /**
     * Estimate fees for a payment.
     */
    std::optional<CAmount> EstimateFees(
        const wallet::CPubKey& source,
        const wallet::CPubKey& dest,
        CAmount amount_mint);

    /**
     * Set the current block height (for CLTV calculations).
     */
    void SetBlockHeight(uint32_t height) { m_current_height = height; }

private:
    const NetworkGraph& m_graph;
    MissionControl& m_mission_control;
    uint32_t m_current_height{0};

    /**
     * Internal pathfinding state.
     */
    struct PathNode {
        wallet::CPubKey node;
        double score{std::numeric_limits<double>::max()};
        CAmount amount_mint{0};        // Amount needed at this node
        CAmount fees_mint{0};          // Total fees from here to dest
        uint32_t cltv{0};              // CLTV at this node
        ShortChannelId incoming_channel;

        bool operator>(const PathNode& other) const {
            return score > other.score;
        }
    };

    /**
     * Calculate route score for a hop.
     */
    double CalculateHopScore(
        const ChannelPolicy& policy,
        CAmount amount_mint,
        const RouteScoreParams& params) const;

    /**
     * Build route from pathfinding result.
     */
    PaymentRoute BuildRoute(
        const wallet::CPubKey& source,
        const wallet::CPubKey& dest,
        const std::map<std::vector<uint8_t>, PathNode>& path_nodes,
        CAmount amount_mint,
        uint32_t final_cltv_delta);

    /**
     * Apply route hints to augment graph temporarily.
     */
    void ApplyRouteHints(
        const std::vector<RouteHint>& hints,
        std::map<uint64_t, ChannelInfo>& temp_channels) const;
};

/**
 * Route builder for constructing onion packets.
 *
 * Combines route information with onion packet construction.
 */
class RouteBuilder {
public:
    RouteBuilder() = default;

    /**
     * Build a complete payment path from router output.
     *
     * @param route Payment route from pathfinder
     * @param payment_hash Payment hash for the HTLC
     * @param payment_secret Payment secret for final hop
     * @param current_height Current block height
     * @return PaymentPath with onion packet
     */
    static std::optional<PaymentPath> Build(
        const PaymentRoute& route,
        const uint256& payment_hash,
        const uint256& payment_secret,
        uint32_t current_height);

    /**
     * Build multiple payment paths for MPP.
     *
     * @param parts Payment route parts
     * @param payment_hash Payment hash (same for all parts)
     * @param payment_secret Payment secret (same for all parts)
     * @param total_amount Total payment amount
     * @param current_height Current block height
     * @return Vector of PaymentPaths
     */
    static std::vector<PaymentPath> BuildMPP(
        const std::vector<PaymentRoute>& parts,
        const uint256& payment_hash,
        const uint256& payment_secret,
        CAmount total_amount,
        uint32_t current_height);
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_ROUTER_H
