#pragma once

#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace ew4::rules::theater_joint_detail {

// The first maximum is the order that gets the national front binding.
// Among equal priorities, reordering directives can change that binding.
inline auto lead_directive(const JointCandidate& candidate) {
    return std::ranges::max_element(candidate.directives, {}, &TheaterDirective::priority);
}

using DirectiveKey = std::tuple<int, FrontMission, int, int, int, int, int, int, int, int,
                                std::vector<std::uint64_t>, std::map<std::uint64_t, int>>;
using CommitmentKey = std::tuple<std::vector<DirectiveKey>, std::optional<SurgeIntent>, int>;

inline CommitmentKey commitment_signature(const JointCandidate& candidate) {
    std::vector<DirectiveKey> directives;
    directives.reserve(candidate.directives.size());
    for (const auto& d : candidate.directives) {
        directives.emplace_back(d.sector, d.mission, d.target, d.priority,
                                d.budget_floor.money, d.budget_floor.industry, d.budget_floor.food,
                                d.committed_round, d.reviewed_round, d.lead_commander_id,
                                d.assigned_reserves, d.reserve_departures);
    }
    std::sort(directives.begin(), directives.end());
    const auto lead = lead_directive(candidate);
    // Retain the existing ordering of different plans. Only break ties
    // once the complete directive set and optional entry intent match.
    return {std::move(directives), candidate.surge, lead == candidate.directives.end() ? -1 : lead->sector};
}
// Use the same sector order and first-maximum lead as commitment identity.
// A level constrains the entire joint offer, never independent per-sector sums.
inline int common_commitment_prefix(const CommitmentKey& a, const CommitmentKey& b) {
    const auto& [left, surge_a, lead_a] = a;
    const auto& [right, surge_b, lead_b] = b;
    if (lead_a != lead_b) return 0;
    if (left.size() != right.size()) return 1;
    int matched = 5;
    for (std::size_t i = 0; i < left.size(); ++i) {
        const auto& x = left[i];
        const auto& y = right[i];
        if (std::get<0>(x) != std::get<0>(y) || std::get<1>(x) != std::get<1>(y)) return 1;
        if (std::get<2>(x) != std::get<2>(y)) matched = 2;
        else if (matched > 2 && std::get<10>(x) != std::get<10>(y)) matched = 3;
        else if (matched > 4 && x != y) matched = 4;
    }
    return matched == 5 && surge_a != surge_b ? 4 : matched;
}
} // namespace ew4::rules::theater_joint_detail
