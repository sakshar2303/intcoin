// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/router.h>
#include <crypto/interface/random.h>

#include <algorithm>
#include <ctime>
#include <cmath>
#include <limits>
#include <queue>

namespace lightning {

// ============================================================================
// NetworkGraph
// ============================================================================

bool NetworkGraph::AddChannel(const ChannelInfo& channel) {
    if (channel.short_channel_id.IsNull()) {
        return false;
    }

    uint64_t key = channel.short_channel_id.id;
    m_channels[key] = channel;

    // Update node channel indexes
    auto node1_key = std::vector<uint8_t>(channel.node1.begin(), channel.node1.end());
    auto node2_key = std::vector<uint8_t>(channel.node2.begin(), channel.node2.end());

    m_node_channels[node1_key].insert(key);
    m_node_channels[node2_key].insert(key);

    // Create node entries if they don't exist
    if (m_nodes.find(node1_key) == m_nodes.end()) {
        NodeInfo node;
        node.node_id = channel.node1;
        m_nodes[node1_key] = node;
    }
    m_nodes[node1_key].channels.insert(channel.short_channel_id);

    if (m_nodes.find(node2_key) == m_nodes.end()) {
        NodeInfo node;
        node.node_id = channel.node2;
        m_nodes[node2_key] = node;
    }
    m_nodes[node2_key].channels.insert(channel.short_channel_id);

    return true;
}

bool NetworkGraph::UpdatePolicy(const ChannelPolicy& policy) {
    auto it = m_channels.find(policy.short_channel_id.id);
    if (it == m_channels.end()) {
        return false;
    }

    ChannelInfo& channel = it->second;

    // Determine which direction this policy is for
    if (policy.node_id == channel.node1) {
        channel.policy1_to_2 = policy;
    } else if (policy.node_id == channel.node2) {
        channel.policy2_to_1 = policy;
    } else {
        return false;  // Policy node not part of channel
    }

    return true;
}

bool NetworkGraph::AddNode(const NodeInfo& node) {
    if (!node.node_id.IsValid()) {
        return false;
    }

    auto key = std::vector<uint8_t>(node.node_id.begin(), node.node_id.end());
    auto it = m_nodes.find(key);

    if (it == m_nodes.end()) {
        m_nodes[key] = node;
    } else {
        // Update existing node but preserve channel list
        auto channels = it->second.channels;
        m_nodes[key] = node;
        m_nodes[key].channels = channels;
    }

    return true;
}

void NetworkGraph::RemoveChannel(ShortChannelId scid) {
    auto it = m_channels.find(scid.id);
    if (it == m_channels.end()) {
        return;
    }

    const ChannelInfo& channel = it->second;

    // Remove from node indexes
    auto node1_key = std::vector<uint8_t>(channel.node1.begin(), channel.node1.end());
    auto node2_key = std::vector<uint8_t>(channel.node2.begin(), channel.node2.end());

    m_node_channels[node1_key].erase(scid.id);
    m_node_channels[node2_key].erase(scid.id);

    if (auto node_it = m_nodes.find(node1_key); node_it != m_nodes.end()) {
        node_it->second.channels.erase(scid);
    }
    if (auto node_it = m_nodes.find(node2_key); node_it != m_nodes.end()) {
        node_it->second.channels.erase(scid);
    }

    m_channels.erase(it);
}

const ChannelInfo* NetworkGraph::GetChannel(ShortChannelId scid) const {
    auto it = m_channels.find(scid.id);
    return (it != m_channels.end()) ? &it->second : nullptr;
}

const NodeInfo* NetworkGraph::GetNode(const wallet::CPubKey& node_id) const {
    auto key = std::vector<uint8_t>(node_id.begin(), node_id.end());
    auto it = m_nodes.find(key);
    return (it != m_nodes.end()) ? &it->second : nullptr;
}

std::vector<const ChannelInfo*> NetworkGraph::GetNodeChannels(const wallet::CPubKey& node_id) const {
    std::vector<const ChannelInfo*> result;

    auto key = std::vector<uint8_t>(node_id.begin(), node_id.end());
    auto it = m_node_channels.find(key);
    if (it == m_node_channels.end()) {
        return result;
    }

    for (uint64_t scid : it->second) {
        auto chan_it = m_channels.find(scid);
        if (chan_it != m_channels.end()) {
            result.push_back(&chan_it->second);
        }
    }

    return result;
}

std::vector<const ChannelInfo*> NetworkGraph::GetAllChannels() const {
    std::vector<const ChannelInfo*> result;
    result.reserve(m_channels.size());
    for (const auto& [_, channel] : m_channels) {
        result.push_back(&channel);
    }
    return result;
}

std::vector<const NodeInfo*> NetworkGraph::GetAllNodes() const {
    std::vector<const NodeInfo*> result;
    result.reserve(m_nodes.size());
    for (const auto& [_, node] : m_nodes) {
        result.push_back(&node);
    }
    return result;
}

size_t NetworkGraph::PruneStaleChannels(uint32_t max_age_seconds) {
    uint32_t now = static_cast<uint32_t>(std::time(nullptr));
    uint32_t cutoff = now - max_age_seconds;

    std::vector<ShortChannelId> to_remove;

    for (const auto& [_, channel] : m_channels) {
        uint32_t latest_update = 0;
        if (channel.policy1_to_2) {
            latest_update = std::max(latest_update, channel.policy1_to_2->timestamp);
        }
        if (channel.policy2_to_1) {
            latest_update = std::max(latest_update, channel.policy2_to_1->timestamp);
        }

        if (latest_update > 0 && latest_update < cutoff) {
            to_remove.push_back(channel.short_channel_id);
        }
    }

    for (const auto& scid : to_remove) {
        RemoveChannel(scid);
    }

    return to_remove.size();
}

bool NetworkGraph::HasPath(const wallet::CPubKey& source, const wallet::CPubKey& dest) const {
    if (source == dest) return true;

    // BFS to check connectivity
    std::set<std::vector<uint8_t>> visited;
    std::queue<wallet::CPubKey> queue;

    queue.push(source);
    visited.insert(std::vector<uint8_t>(source.begin(), source.end()));

    while (!queue.empty()) {
        wallet::CPubKey current = queue.front();
        queue.pop();

        auto channels = GetNodeChannels(current);
        for (const auto* channel : channels) {
            wallet::CPubKey neighbor = channel->GetOtherNode(current);
            auto neighbor_key = std::vector<uint8_t>(neighbor.begin(), neighbor.end());

            if (neighbor == dest) {
                return true;
            }

            if (visited.find(neighbor_key) == visited.end()) {
                visited.insert(neighbor_key);
                queue.push(neighbor);
            }
        }
    }

    return false;
}

// ============================================================================
// MissionControl
// ============================================================================

void MissionControl::RecordAttempt(const PaymentAttempt& attempt) {
    auto& stats = m_channel_stats[attempt.channel.id];

    if (attempt.success) {
        stats.success_count++;
    } else {
        stats.failure_count++;
        stats.last_failure = attempt.timestamp;
        stats.last_error = attempt.error_code;

        // Track node failures
        auto node_key = std::vector<uint8_t>(attempt.node.begin(), attempt.node.end());
        m_node_failures[node_key]++;
    }
}

double MissionControl::GetChannelProbability(ShortChannelId scid, const wallet::CPubKey& node) const {
    auto it = m_channel_stats.find(scid.id);
    if (it == m_channel_stats.end()) {
        return 0.9;  // Default probability for untried channels
    }

    const ChannelStats& stats = it->second;
    int total = stats.success_count + stats.failure_count;
    if (total == 0) {
        return 0.9;
    }

    // Calculate base probability
    double prob = static_cast<double>(stats.success_count) / total;

    // Apply time decay to recent failures
    if (stats.last_failure > 0) {
        int64_t now = std::time(nullptr);
        int64_t age = now - stats.last_failure;

        if (age < FAILURE_PENALTY_DURATION) {
            // Recent failure - heavily penalize
            prob *= 0.1;
        } else {
            // Decay penalty over time
            double decay = 1.0 - std::exp(-static_cast<double>(age) / PENALTY_HALF_LIFE);
            prob = prob * decay + (1.0 - decay) * 0.5;
        }
    }

    return std::clamp(prob, 0.01, 0.99);
}

double MissionControl::GetNodeProbability(const wallet::CPubKey& node) const {
    auto key = std::vector<uint8_t>(node.begin(), node.end());
    auto it = m_node_failures.find(key);
    if (it == m_node_failures.end()) {
        return 1.0;
    }

    // Exponential decay based on failure count
    return std::exp(-0.1 * it->second);
}

void MissionControl::ResetChannel(ShortChannelId scid) {
    m_channel_stats.erase(scid.id);
}

void MissionControl::PruneOldAttempts(int64_t max_age_seconds) {
    int64_t cutoff = std::time(nullptr) - max_age_seconds;

    for (auto it = m_channel_stats.begin(); it != m_channel_stats.end(); ) {
        if (it->second.last_failure > 0 && it->second.last_failure < cutoff) {
            // Reset old failures
            it->second.failure_count = 0;
            it->second.last_failure = 0;
        }
        ++it;
    }
}

bool MissionControl::IsChannelPenalized(ShortChannelId scid, const wallet::CPubKey& node) const {
    auto it = m_channel_stats.find(scid.id);
    if (it == m_channel_stats.end()) {
        return false;
    }

    const ChannelStats& stats = it->second;
    if (stats.last_failure == 0) {
        return false;
    }

    int64_t age = std::time(nullptr) - stats.last_failure;
    return age < FAILURE_PENALTY_DURATION;
}

// ============================================================================
// PaymentRouter
// ============================================================================

PaymentRouter::PaymentRouter(const NetworkGraph& graph, MissionControl& mission_control)
    : m_graph(graph), m_mission_control(mission_control) {}

PathfindingResult PaymentRouter::FindRoute(
    const wallet::CPubKey& source,
    const wallet::CPubKey& dest,
    CAmount amount_mint,
    uint32_t final_cltv_delta,
    const std::vector<RouteHint>& route_hints,
    const RouteScoreParams& params)
{
    PathfindingResult result;

    if (source == dest) {
        result.error = "Source and destination are the same";
        return result;
    }

    if (amount_mint <= 0) {
        result.error = "Amount must be positive";
        return result;
    }

    // Create temporary channel map with route hints
    std::map<uint64_t, ChannelInfo> temp_channels;
    ApplyRouteHints(route_hints, temp_channels);

    // Dijkstra's algorithm from destination to source (reverse search)
    // This allows us to properly accumulate fees and CLTVs
    std::map<std::vector<uint8_t>, PathNode> path_nodes;
    std::priority_queue<PathNode, std::vector<PathNode>, std::greater<PathNode>> pq;

    // Initialize destination node
    PathNode dest_node;
    dest_node.node = dest;
    dest_node.score = 0;
    dest_node.amount_mint = amount_mint;
    dest_node.fees_mint = 0;
    dest_node.cltv = m_current_height + final_cltv_delta;

    auto dest_key = std::vector<uint8_t>(dest.begin(), dest.end());
    path_nodes[dest_key] = dest_node;
    pq.push(dest_node);

    while (!pq.empty()) {
        PathNode current = pq.top();
        pq.pop();

        auto current_key = std::vector<uint8_t>(current.node.begin(), current.node.end());

        // Check if we've already found a better path to this node
        auto it = path_nodes.find(current_key);
        if (it != path_nodes.end() && it->second.score < current.score) {
            continue;
        }

        // Check if we reached the source
        if (current.node == source) {
            result.success = true;
            result.total_fees_mint = current.fees_mint;
            result.total_cltv = current.cltv - m_current_height;
            result.total_score = current.score;
            result.route = BuildRoute(source, dest, path_nodes, amount_mint, final_cltv_delta);
            return result;
        }

        // Explore neighbors (incoming channels)
        auto channels = m_graph.GetNodeChannels(current.node);

        // Also check temp channels from route hints
        for (const auto& [_, temp_chan] : temp_channels) {
            if (temp_chan.node1 == current.node || temp_chan.node2 == current.node) {
                channels.push_back(&temp_chan);
            }
        }

        for (const auto* channel : channels) {
            wallet::CPubKey neighbor = channel->GetOtherNode(current.node);

            // Get policy for routing FROM neighbor TO current
            const ChannelPolicy* policy = channel->GetPolicy(neighbor);
            if (!policy || policy->disabled) {
                continue;
            }

            // Check if channel can route this amount
            if (!policy->CanRoute(current.amount_mint)) {
                continue;
            }

            // Check capacity
            if (channel->capacity_mint > 0 && current.amount_mint > channel->capacity_mint) {
                continue;
            }

            // Check if channel is penalized
            if (m_mission_control.IsChannelPenalized(channel->short_channel_id, neighbor)) {
                continue;
            }

            // Calculate fee for this hop
            CAmount hop_fee = policy->CalculateFee(current.amount_mint);
            CAmount neighbor_amount = current.amount_mint + hop_fee;
            uint32_t neighbor_cltv = current.cltv + policy->cltv_expiry_delta;

            // Check CLTV limit
            if (neighbor_cltv - m_current_height > params.max_total_cltv) {
                continue;
            }

            // Calculate hop score
            double hop_score = CalculateHopScore(*policy, current.amount_mint, params);

            // Apply mission control probability
            double prob = m_mission_control.GetChannelProbability(channel->short_channel_id, neighbor);
            hop_score += -std::log(prob) * 1000;  // Convert to additive penalty

            double neighbor_score = current.score + hop_score;

            // Check if this is a better path
            auto neighbor_key = std::vector<uint8_t>(neighbor.begin(), neighbor.end());
            auto neighbor_it = path_nodes.find(neighbor_key);
            if (neighbor_it == path_nodes.end() || neighbor_it->second.score > neighbor_score) {
                PathNode neighbor_node;
                neighbor_node.node = neighbor;
                neighbor_node.score = neighbor_score;
                neighbor_node.amount_mint = neighbor_amount;
                neighbor_node.fees_mint = current.fees_mint + hop_fee;
                neighbor_node.cltv = neighbor_cltv;
                neighbor_node.incoming_channel = channel->short_channel_id;

                path_nodes[neighbor_key] = neighbor_node;
                pq.push(neighbor_node);
            }
        }
    }

    result.error = "No route found";
    return result;
}

MPPResult PaymentRouter::FindMultiPathRoute(
    const wallet::CPubKey& source,
    const wallet::CPubKey& dest,
    CAmount total_amount_mint,
    size_t max_parts,
    uint32_t final_cltv_delta,
    const std::vector<RouteHint>& route_hints,
    const RouteScoreParams& params)
{
    MPPResult result;

    if (max_parts == 0 || max_parts > 16) {
        result.error = "Invalid max_parts (must be 1-16)";
        return result;
    }

    // Generate payment secret
    std::vector<uint8_t> secret_bytes(32);
    crypto::GetRandomBytes(crypto::MutableByteSpan(secret_bytes));
    result.payment_secret = uint256(std::span<const uint8_t>(secret_bytes.data(), secret_bytes.size()));

    // Start with single path
    auto single_result = FindRoute(source, dest, total_amount_mint, final_cltv_delta, route_hints, params);
    if (single_result.success) {
        result.success = true;
        result.parts.push_back(single_result.route);
        result.total_fees_mint = single_result.total_fees_mint;
        return result;
    }

    // If single path fails, try splitting
    CAmount remaining = total_amount_mint;
    CAmount min_part_size = 10000;  // Minimum 1 INT per part

    // lgtm[cpp/loop-variable-changed] - Intentional retry pattern: decrement i to retry with smaller amount
    for (size_t i = 0; i < max_parts && remaining > 0; i++) {
        CAmount part_amount = remaining;

        // For non-final parts, try progressively smaller amounts
        if (i < max_parts - 1 && remaining > min_part_size * 2) {
            part_amount = remaining / (max_parts - i);
            part_amount = std::max(part_amount, min_part_size);
        }

        auto part_result = FindRoute(source, dest, part_amount, final_cltv_delta, route_hints, params);
        if (part_result.success) {
            result.parts.push_back(part_result.route);
            result.total_fees_mint += part_result.total_fees_mint;
            remaining -= part_amount;
        } else {
            // Try smaller amount
            part_amount /= 2;
            if (part_amount < min_part_size) {
                break;
            }
            --i;  // Retry this iteration with smaller amount
        }
    }

    if (remaining == 0) {
        result.success = true;
    } else if (!result.parts.empty()) {
        result.error = "Could only route partial amount";
    } else {
        result.error = "No route found for any amount";
    }

    return result;
}

void PaymentRouter::ProcessPaymentResult(
    const PaymentRoute& route,
    bool success,
    size_t failing_hop,
    OnionErrorCode error_code)
{
    for (size_t i = 0; i < route.hops.size(); i++) {
        PaymentAttempt attempt;
        attempt.channel = route.hops[i].short_channel_id;
        attempt.node = route.hops[i].pubkey;
        attempt.timestamp = std::time(nullptr);

        if (success) {
            attempt.success = true;
        } else if (i < failing_hop) {
            // Hops before failure succeeded
            attempt.success = true;
        } else if (i == failing_hop) {
            // This hop failed
            attempt.success = false;
            attempt.error_code = error_code;
        } else {
            // Hops after failure are unknown
            break;
        }

        m_mission_control.RecordAttempt(attempt);
    }
}

std::optional<CAmount> PaymentRouter::EstimateFees(
    const wallet::CPubKey& source,
    const wallet::CPubKey& dest,
    CAmount amount_mint)
{
    auto result = FindRoute(source, dest, amount_mint, 40, {}, RouteScoreParams{});
    if (result.success) {
        return result.total_fees_mint;
    }
    return std::nullopt;
}

double PaymentRouter::CalculateHopScore(
    const ChannelPolicy& policy,
    CAmount amount_mint,
    const RouteScoreParams& params) const
{
    // Fee component
    CAmount fee = policy.CalculateFee(amount_mint);
    double fee_score = static_cast<double>(fee) * params.fee_weight;

    // CLTV component (time value of locked funds)
    double cltv_score = policy.cltv_expiry_delta * params.cltv_weight;

    // CLTV risk (risk of funds being locked)
    double cltv_risk = amount_mint * policy.cltv_expiry_delta * params.cltv_risk_factor;

    return fee_score + cltv_score + cltv_risk;
}

PaymentRoute PaymentRouter::BuildRoute(
    const wallet::CPubKey& source,
    const wallet::CPubKey& dest,
    const std::map<std::vector<uint8_t>, PathNode>& path_nodes,
    CAmount amount_mint,
    uint32_t final_cltv_delta)
{
    PaymentRoute route;
    route.total_amount_mint = amount_mint;

    // Trace path from source to destination
    wallet::CPubKey current = source;
    auto source_key = std::vector<uint8_t>(source.begin(), source.end());

    while (current != dest) {
        auto current_key = std::vector<uint8_t>(current.begin(), current.end());
        auto it = path_nodes.find(current_key);
        if (it == path_nodes.end()) {
            break;  // Shouldn't happen
        }

        const PathNode& node = it->second;

        // Find the channel and next hop
        const ChannelInfo* channel = m_graph.GetChannel(node.incoming_channel);
        if (!channel) {
            break;
        }

        wallet::CPubKey next_hop = channel->GetOtherNode(current);
        const ChannelPolicy* policy = channel->GetPolicy(current);

        RouteHop hop;
        hop.pubkey = next_hop;
        hop.short_channel_id = node.incoming_channel;

        if (policy) {
            // Calculate fee for this hop based on amount being forwarded
            auto next_key = std::vector<uint8_t>(next_hop.begin(), next_hop.end());
            auto next_it = path_nodes.find(next_key);
            if (next_it != path_nodes.end()) {
                hop.fee_mint = policy->CalculateFee(next_it->second.amount_mint);
            }
            hop.cltv_expiry_delta = policy->cltv_expiry_delta;
        }

        route.hops.push_back(hop);
        route.total_fees_mint += hop.fee_mint;

        current = next_hop;
    }

    // Set final CLTV
    route.total_cltv_expiry = m_current_height + final_cltv_delta;
    for (const auto& hop : route.hops) {
        route.total_cltv_expiry += hop.cltv_expiry_delta;
    }

    return route;
}

void PaymentRouter::ApplyRouteHints(
    const std::vector<RouteHint>& hints,
    std::map<uint64_t, ChannelInfo>& temp_channels) const
{
    for (const auto& hint : hints) {
        ChannelInfo channel;
        channel.short_channel_id = hint.short_channel_id;
        channel.node1 = hint.node_id;
        // node2 would be the destination (needs to be filled by caller context)
        channel.capacity_mint = std::numeric_limits<CAmount>::max();  // Unknown

        ChannelPolicy policy;
        policy.node_id = hint.node_id;
        policy.short_channel_id = hint.short_channel_id;
        policy.base_fee_mint = hint.base_fee_mint;
        policy.fee_rate_ppm = hint.fee_rate_ppm;
        policy.cltv_expiry_delta = hint.cltv_expiry_delta;
        policy.disabled = false;

        channel.policy1_to_2 = policy;

        temp_channels[hint.short_channel_id.id] = channel;
    }
}

// ============================================================================
// RouteBuilder
// ============================================================================

std::optional<PaymentPath> RouteBuilder::Build(
    const PaymentRoute& route,
    const uint256& payment_hash,
    const uint256& payment_secret,
    uint32_t current_height)
{
    if (!route.IsValid()) {
        return std::nullopt;
    }

    PaymentPath path;

    // Calculate CLTVs for each hop
    std::vector<uint32_t> cltv_values;
    cltv_values.resize(route.hops.size());

    uint32_t cltv = current_height + 40;  // Final CLTV delta
    for (int i = static_cast<int>(route.hops.size()) - 1; i >= 0; i--) {
        cltv_values[i] = cltv;
        cltv += route.hops[i].cltv_expiry_delta;
    }

    // Build the path with hop data
    if (!path.Build(route.hops, payment_hash, cltv_values.back(), payment_secret, route.total_amount_mint)) {
        return std::nullopt;
    }

    return path;
}

std::vector<PaymentPath> RouteBuilder::BuildMPP(
    const std::vector<PaymentRoute>& parts,
    const uint256& payment_hash,
    const uint256& payment_secret,
    CAmount total_amount,
    uint32_t current_height)
{
    std::vector<PaymentPath> paths;
    paths.reserve(parts.size());

    for (const auto& route : parts) {
        auto path = Build(route, payment_hash, payment_secret, current_height);
        if (path) {
            paths.push_back(std::move(*path));
        }
    }

    return paths;
}

} // namespace lightning
