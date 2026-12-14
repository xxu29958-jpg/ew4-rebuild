#pragma once
#include "rules/theater_reachability.hpp"
#include "rules/theater_forward_model.hpp"
#include "rules/theater_ismcts.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_connectivity.hpp"
#include "rules/theater_surge_entry.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_front.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace ew4::rules::theater_joint_detail {
using namespace ew4::rules::theater_search;

using OwnUnitEntity = ScsaOwnUnit;
using EnemyUnitEntity = ScsaEnemyUnit;
using FriendlyCityEntity = ScsaFriendlyCity;
using ScoredTargetEntity = ScsaTargetSite;

inline int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

using CommitmentKey = std::tuple<int, FrontMission, int, int, int, int, int, int, int, int,
                                 std::vector<std::uint64_t>, std::map<std::uint64_t, int>, std::optional<SurgeIntent>>;

inline std::vector<CommitmentKey> commitment_signature(const JointCandidate& candidate) {
    std::vector<CommitmentKey> signature;
    signature.reserve(candidate.directives.size());
    for (const auto& d : candidate.directives) {
        signature.emplace_back(d.sector, d.mission, d.target, d.priority,
                               d.budget_floor.money, d.budget_floor.industry, d.budget_floor.food,
                               d.committed_round, d.reviewed_round, d.lead_commander_id,
                               d.assigned_reserves, d.reserve_departures,
                               candidate.surge && candidate.surge->sector == d.sector ? candidate.surge : std::nullopt);
    }
    std::sort(signature.begin(), signature.end());
    return signature;
}

inline bool insert_unique_root_candidate(std::vector<JointCandidate>& candidates,
                                         std::map<std::vector<CommitmentKey>, std::size_t>& root_plans,
                                         JointCandidate&& plan) {
    auto sig = commitment_signature(plan);
    const auto [it, inserted] = root_plans.try_emplace(std::move(sig), candidates.size());
    if (!inserted) {
        auto& existing = candidates[it->second];
        if (!existing.feasible && plan.feasible) {
            plan.id = existing.id;
            existing = std::move(plan);
            return true;
        }
        return false;
    }
    plan.id = static_cast<int>(candidates.size());
    candidates.push_back(std::move(plan));
    return true;
}

inline int resolve_unit_sector(const CombatSnapshot& board, int tile, const CombatUnitSnapshot& unit) {
    return unit.command_sector >= 0 ? unit.command_sector : site_sector(board, tile);
}

inline std::map<std::uint64_t, ReserveUnit> index_reserves(const std::vector<ReserveUnit>& pool) {
    std::map<std::uint64_t, ReserveUnit> by_id;
    for (const auto& r : pool) by_id.emplace(r.identity, r);
    return by_id;
}

bool populate_sector_scsa_subfronts(const CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp,
                                    const SeaTopology& sea_topo,
                                    const std::vector<OwnUnitEntity>& sec_own_units,
                                    const std::vector<FriendlyCityEntity>& sec_cities,
                                    const std::vector<EnemyUnitEntity>& sec_enemies,
                                    const std::vector<ScoredTargetEntity>& sec_targets,
                                    const std::vector<ScsaAlliedUnit>& sec_allies, ReachabilityCache& routes,
                                    SectorData& sec, bool split_player_sector = false);

std::vector<ReserveUnit> collect_reserve_pool(const CombatSnapshot& board, const CombatDefinitions& defs,
                                              int country, const std::vector<std::uint8_t>& visible,
                                              const std::map<int, TheaterDirective>& prior_directives);

void collect_coalition_objectives(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                  int round, const std::vector<std::uint8_t>& visible,
                                  ReachabilityCache& routes,
                                  const std::vector<std::vector<OwnUnitEntity>>& own,
                                  const std::vector<std::vector<EnemyUnitEntity>>& enemies,
                                  std::vector<SectorData>& sectors);

std::vector<SectorData> build_sector_summaries(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const std::vector<ReserveUnit>& reserve_pool,
                                               const std::vector<std::uint8_t>& visible,
                                               const TheaterBeliefState& belief, ReachabilityCache& routes,
                                               const TheaterConnectivity& connectivity,
                                               bool split_player_sector = false,
                                               int only_sector = -1);

// Evaluate readiness only from the deciding country's available observations.
inline bool panic_blocks_support(const CombatUnitSnapshot& unit, int country) {
    return CandidateDecision::active(country) && unit.morale == -3;
}

// A present garrison can hold its own site without having to depart.
const char* reserve_departure_error(const CombatUnitSnapshot& unit, int country);

// Assignment policy only. Route and shared resource checks still belong to the full proposal.
const char* reserve_assignment_error(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                     int source, int target);

void validate_candidate_feasibility(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                    const std::vector<std::uint8_t>& visible,
                                    const std::map<std::uint64_t, ReserveUnit>& by_id,
                                    ReachabilityCache& reach_cache, const JointSearchConfig& config,
                                    JointCandidate& cand);

// Each proposal completes its original allocations before spending any
// recovered probes. Only a matching issued objective can claim an addition.
struct ReserveBackfill {
    struct Extra {
        int sector;
        int target;
        std::uint64_t id;
    };
    std::vector<Extra> extras;

    void claim(int sector, int target, std::vector<std::uint64_t>& units, std::set<std::uint64_t>& committed,
               std::size_t total_limit) const;
    void claim(JointCandidate& plan, std::set<std::uint64_t>& committed, std::size_t total_limit) const;
};

std::vector<std::uint64_t> pick_reachable_reserves(const CombatSnapshot& board,
                                                   const std::vector<ReserveUnit>& pool,
                                                   ReachabilityCache& reach_cache, int target_tile, int sector,
                                                   std::size_t limit,
                                                   std::set<std::uint64_t>& already_committed,
                                                   const CombatDefinitions* defs = nullptr,
                                                   int country = -1, ReserveBackfill* deferred = nullptr);

// Checks a fresh assignment. The execution path may already have moved the vanguard.
bool surge_role_available(const CombatCountrySnapshot&, int sector, int target, std::uint64_t id);
std::optional<JointCandidate> propose_joint_surge(const SurgeBoard&, const std::vector<JointCandidate>&,
                                                 const std::vector<ReserveUnit>&);

// Cost of restoring one ruined supply source under a cut-off formation, by paying sector.
std::map<int, ResourceAmounts> isolated_hub_costs(const CombatSnapshot& board, int country);
void request_hub_funding(const CombatCountrySnapshot& nation, const std::map<int, ResourceAmounts>& costs,
                         JointCandidate& candidate);

ResourceAmounts capped_floor(const CombatSnapshot& board, int country, int sector,
                             ResourceAmounts& remaining_budget, int money_wish, int industry_wish);

} // namespace ew4::rules::theater_joint_detail
