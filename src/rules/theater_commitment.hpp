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
} // namespace ew4::rules::theater_joint_detail
