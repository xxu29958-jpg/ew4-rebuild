#include "algorithms/allocation.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/decision_observer.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_diplomacy.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ew4::rules {
using namespace theater_search;
using namespace theater_joint_detail;

static void release_invalid_reserves(TheaterDirective& dir, const CombatSnapshot& board,
                                     const CombatDefinitions& defs, const std::map<std::uint64_t, ReserveUnit>& by_id,
                                     ReachabilityCache& routes) {
    std::erase_if(dir.assigned_reserves, [&](std::uint64_t id) {
        if (renewable_reserve(board, defs, by_id, routes, id, dir.target)) return false;
        dir.reserve_departures.erase(id);
        return true;
    });
}

search::ConditionalPath<5> JointDecisionTrace::conditioned(int slot) const {
    if (adjudicated.basis != search::Comparison::shared) return {};
    const auto reference = commitment_signature(candidates.at(slot));
    return search::condition<5>(*this, slot, [&](const JointCandidate&, const JointCandidate& c) {
        return common_commitment_prefix(reference, commitment_signature(c));
    });
}

const JointCandidate* JointDecisionTrace::chosen() const {
    for (const auto& c : candidates) {
        if (c.id == chosen_candidate_id) return &c;
    }
    return nullptr;
}

namespace {
// Single-use lifetime is the invalidation boundary. Visibility, route memoization,
// contacts and summaries are valid only for this immutable seat and ruleset.
// Paths borrow visible, so a prepared decision is deliberately nonmovable.
struct PreparedDecision {
    const CombatSnapshot& board;
    const CombatDefinitions& defs;
    const BattleRulesContext& battle;
    const int country;
    const JointSearchConfig config;
    const std::vector<std::uint8_t> visible;
    const TheaterBeliefState belief;
    const std::vector<ReserveUnit> reserve_pool;
    const std::map<std::uint64_t, ReserveUnit> by_id;
    ReachabilityCache reach_cache;
    const std::shared_ptr<const TheaterConnectivity> connectivity;
    const std::vector<SectorData> sector_data;
    std::optional<AbstractTheaterWorld> initial;
    JointEvaluationBatch* counters;

    PreparedDecision(const CombatSnapshot& position, const CombatDefinitions& catalog, const BattleRulesContext& turn,
                     int seat, JointSearchConfig options, JointEvaluationBatch* stats = nullptr)
        : board(position), defs(catalog), battle(turn), country(seat), config([&] {
              options.max_adversary_responses = std::max(0, options.max_adversary_responses);
              return options;
          }()),
          visible(compute_theater_visibility(board, defs, country)),
          belief(build_theater_belief_state(board, defs, battle, country, visible)),
          reserve_pool(collect_reserve_pool(board, defs, country, visible, board.countries.at(country).theater_directives)),
          by_id(index_reserves(reserve_pool)), reach_cache(board, defs, visible, config.reserve_reach_turns),
          connectivity(theater_connectivity(board)),
          sector_data(build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief,
                                             reach_cache, *connectivity)), counters(stats) {
        if (counters) ++counters->preparations;
    }
    PreparedDecision(const PreparedDecision&) = delete;
    PreparedDecision& operator=(const PreparedDecision&) = delete;

    JointDecisionTrace report() const {
        JointDecisionTrace trace;
        trace.country = country;
        trace.round = battle.round;
        trace.contacts = belief.updated_contacts;
        trace.sector_posture_priors = belief.updated_sector_posture_priors;
        trace.info_set_hash = belief.info_set_hash;
        for (const auto& s : sector_data) trace.summaries.push_back(s.summary);
        return trace;
    }

    JointDecisionTrace resolve(JointDecisionTrace trace, std::size_t canonical_count) {
        if (!initial) {
            initial.emplace(build_initial_world(board, defs, country, sector_data,
                                                {connectivity, &connectivity->land}));
            if (counters) ++counters->initial_world_builds;
        }
        search_theater_actions(board, defs, battle.round, country, visible, belief, sector_data, reserve_pool, by_id,
                               reach_cache, config, canonical_count, trace, *initial);
        if (!trace.chosen()) {
            trace.fell_back_to_local = true;
            trace.fallback_reason = "no_feasible_joint_candidate";
        }
        return trace;
    }
    // External proposals contain intent only. The caller cannot grant itself
    // an earlier departure, a second allocation, or a successful forecast.
    const char* invalid_proposal(const JointCandidate& c) const {
        if (c.directives.empty()) return "empty_directives";
        std::set<int> sectors;
        const auto& previous = board.countries.at(country).theater_directives;
        for (const auto& d : c.directives) {
            if (d.sector < 0 || static_cast<std::size_t>(d.sector) >= battle.command_centers.size())
                return "unknown_sector";
            if (!sectors.insert(d.sector).second) return "duplicate_sector";
            if (d.target < -1 || d.target >= board.grid.tile_count() ||
                (d.target >= 0 && !board.tiles[d.target].active)) return "invalid_target";
            if (d.mission != FrontMission::advance && d.mission != FrontMission::defend &&
                d.mission != FrontMission::regroup && d.mission != FrontMission::restore_supply)
                return "invalid_mission";
            if (d.committed_round < 0 || d.reviewed_round < d.committed_round || d.reviewed_round > battle.round)
                return "invalid_directive_round";
            if (d.lead_commander_id != -1 && !defs.commanders.contains(d.lead_commander_id))
                return "unknown_commander";
            const auto& floor = d.budget_floor;
            if (floor.money > 1000000 || floor.industry > 1000000 || floor.food > 1000000)
                return "invalid_budget_floor";
            for (const auto& [id, tile] : d.reserve_departures) {
                const auto old = previous.find(d.sector);
                if (tile < 0 || tile >= board.grid.tile_count() ||
                    std::ranges::find(d.assigned_reserves, id) == d.assigned_reserves.end() ||
                    old == previous.end() || old->second.mission != d.mission || old->second.target != d.target ||
                    !old->second.reserve_departures.contains(id) || old->second.reserve_departures.at(id) != tile)
                    return "invalid_reserve_departure";
            }
        }
        if (!c.surge) return nullptr;
        const auto& i = *c.surge;
        const auto& lead = *lead_directive(c);
        const auto& roles = lead.assigned_reserves;
        if (lead.mission != FrontMission::advance || lead.sector != i.sector || lead.target != i.target ||
            i.target < 0 || roles.size() != (i.prep ? 3U : 2U) || roles[0] != i.vanguard || roles[1] != i.reserve ||
            (i.prep && roles[2] != i.prep)) return "unbound_surge";
        for (const auto id : roles)
            if (!surge_role_available(board.countries.at(country), i.sector, i.target, id))
                return "unavailable_surge_role";
        const SurgeBoard view{board, defs, country, battle.round, visible};
        if (can_complete_second_echelon_entry(ForecastEntry{view, i.target}, i, i.approach)) return nullptr;
        for (int b : board.grid.neighbors(i.target)) {
            if (b >= 0 && visible[b] && !board.tiles[b].unit &&
                can_complete_second_echelon_entry(ForecastEntry{view, b}, i, i.target)) return nullptr;
        }
        return "unverified_surge";
    }

    void validate_proposal(JointCandidate& c) {
        if (const auto* reason = invalid_proposal(c)) {
            c.feasible = false;
            c.infeasibility_reason = reason;
            return;
        }
        validate_candidate_feasibility(board, defs, country, visible, by_id, reach_cache, config, c);
    }

    JointDecisionTrace generate();
    JointDecisionTrace supplied(std::vector<JointCandidate> candidates, std::size_t canonical_count);
};

JointDecisionTrace PreparedDecision::generate() {
    auto trace = report();
    if (defs.ai_ablation.joint_tree_disabled(country)) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "ablate_joint_tree";
        return trace;
    }
    const auto& nation = board.countries.at(country);

    // The prepared summaries own the observation lists for the entire decision.
    // Sort references only, leaving the context and its source order intact.
    std::vector<const SectorData*> ai_sectors;
    ai_sectors.reserve(sector_data.size());
    for (const auto& s : sector_data) {
        if (!s.summary.player_owned) ai_sectors.push_back(&s);
    }
    std::sort(ai_sectors.begin(), ai_sectors.end(), [](const SectorData* a, const SectorData* b) {
        return std::tie(b->summary.urgency, a->summary.sector) < std::tie(a->summary.urgency, b->summary.sector);
    });
    if (ai_sectors.empty()) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "no_active_ai_theater";
        return trace;
    }

    if (config.max_node_budget <= 1) {
        trace.nodes_evaluated = 0;
        trace.fell_back_to_local = true;
        trace.fallback_reason = "node_budget_exhausted";
        return trace;
    }

    const auto& primary = *ai_sectors[0];
    const auto* secondary = ai_sectors.size() > 1 ? ai_sectors[1] : nullptr;

    auto make_directive = [&](const SectorData& s, FrontMission mission, int target, int prio,
                              ResourceAmounts budget, std::vector<std::uint64_t> reserves) {
        TheaterDirective d;
        d.sector = s.summary.sector;
        d.lead_commander_id = s.commander.lead_commander_id;
        d.mission = mission;
        d.target = target;
        d.priority = prio;
        d.budget_floor = budget;
        d.reviewed_round = battle.round;
        d.committed_round = battle.round;
        if (const auto prev = nation.theater_directives.find(d.sector); prev != nation.theater_directives.end()) {
            if (prev->second.mission == d.mission && prev->second.target == d.target &&
                (defs.ai_ablation.legacy_eval(country) ? (prev->second.assigned_reserves == reserves) : true)) {
                d.committed_round = prev->second.committed_round;
            }
        }
        d.assigned_reserves = std::move(reserves);
        return d;
    };

    auto pick_res = [&](int target_tile, int sector_id, std::size_t limit, std::set<std::uint64_t>& committed,
                        ReserveBackfill* deferred = nullptr) {
        ReserveBackfill single;
        auto units = pick_reachable_reserves(board, reserve_pool, reach_cache, target_tile, sector_id, limit,
                                             committed, &defs, country, deferred ? deferred : &single);
        if (!deferred) single.claim(sector_id, target_tile, units, committed, reserve_pool.size());
        return units;
    };

    auto fallback_hold = [](const SectorData& sec) -> std::pair<FrontMission, int> {
        if (sec.best_defend_city >= 0) return {FrontMission::defend, sec.best_defend_city};
        if (sec.summary.key_city >= 0) return {FrontMission::defend, sec.summary.key_city};
        if (sec.summary.target_tile < 0 && sec.summary.suggested_mission == FrontMission::advance) {
            return {FrontMission::defend, -1};
        }
        return {sec.summary.suggested_mission, sec.summary.target_tile};
    };

    // Hierarchical Portfolio Search [P04]: unthreatened tertiary/colonial theaters (i >= 2) whose organic forces
    // were NOT stripped into primary/secondary reserves retain autonomous offensive initiative.
    auto local_initiative_or_hold = [&fallback_hold, this](
                                        const SectorData& sec,
                                        const std::set<std::uint64_t>& committed_ids) -> std::pair<FrontMission, int> {
        if (sec.best_defend_city >= 0 || sec.has_interrupted_link) {
            return fallback_hold(sec);
        }
        std::int64_t stripped = 0;
        for (const auto rid : committed_ids) {
            const auto it = by_id.find(rid);
            if (it != by_id.end() && it->second.home_sector == sec.summary.sector) {
                stripped += std::max(0, it->second.strength);
            }
        }
        const std::int64_t rem_own = std::max<std::int64_t>(0, static_cast<std::int64_t>(sec.summary.own_strength) - stripped);
        const std::int64_t eff_local = rem_own + sec.allied_sector_strength / 2;
        const std::int64_t foe = sec.summary.enemy_threat;
        const bool offshore_naval = !sec.has_land_force && sec.has_naval_force && rem_own > 0 && sec.best_attack_target >= 0;
        if (sec.best_attack_target >= 0 &&
            (offshore_naval || (eff_local >= 75 && eff_local * 4 >= std::max<std::int64_t>(1, foe) * 5))) {
            return {FrontMission::advance, sec.best_attack_target};
        }
        return fallback_hold(sec);
    };

    std::vector<JointCandidate> candidates;
    std::map<CommitmentKey, std::size_t> root_plans;
    const bool distinct_search = board.city_industry && !defs.ai_ablation.ismcts_disabled(country) &&
                                 !defs.ai_ablation.legacy_eval(country) && !defs.ai_ablation.ply1_only(country);
    // Retain rejected rows and their IDs for diagnostics. Limit replacement work
    // even on maps where every alternative is rejected.
    const bool active = distinct_search && CandidateDecision::active(country);
    const bool reclaim = active || (distinct_search && defs.ai_ablation.operator_trial.legal_slots(country));
    std::size_t legal_count = 0;
    const auto ordinary = search::AdmissionLimit::ordinary(config.max_candidates, reclaim);
    const auto ordinary_full = [&] { return ordinary.full(candidates.size(), legal_count); };
    auto add_candidate = [&](JointCandidate&& plan) {
        bool legal = false;
        auto validate = [&]() -> JointCandidate&& {
            if (reclaim) {
                // A variation can inherit a rejection on an objective it just replaced.
                plan.feasible = true;
                plan.infeasibility_reason.clear();
            }
            validate_candidate_feasibility(board, defs, country, visible, by_id, reach_cache, config, plan);
            legal = plan.feasible;
            return std::move(plan);
        };
        if (distinct_search) {
            const bool inserted = search::insert_on_demand(candidates, root_plans, commitment_signature(plan), validate);
            // A usable replacement counts exactly once, retaining the original position.
            if (inserted && legal) ++legal_count;
            return inserted && (!reclaim || legal);
        }
        auto&& checked = validate();
        checked.id = static_cast<int>(candidates.size());
        candidates.push_back(std::move(checked));
        return true;
    };
    std::optional<std::size_t> split_root;
    int blocked_target = -1;
    ReserveBackfill concentration;
    std::size_t original_primary_size = 0;
    // COA 0: Concentrate primary urgent theater (multiple reserves if available) while holding secondary.
    {
        JointCandidate c;
        c.id = 0;
        c.label = "concentrate_primary_defend_secondary";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const std::size_t primary_cap = std::max<std::size_t>(2, reserve_pool.size());
        auto res0 = pick_res(primary.summary.target_tile, primary.summary.sector, primary_cap, committed, &concentration);
        original_primary_size = res0.size();
        concentration.claim(primary.summary.sector, primary.summary.target_tile, res0, committed, reserve_pool.size());
        const int money_wish = std::max(0, std::min(120, avail.money / 2));
        const int ind_wish = std::max(0, std::min(40, avail.industry / 2));
        c.directives.push_back(make_directive(
            primary, primary.summary.suggested_mission, primary.summary.target_tile, 100,
            capped_floor(board, country, primary.summary.sector, avail, money_wish, ind_wish), std::move(res0)));
        for (std::size_t i = 1; i < ai_sectors.size(); ++i) {
            const auto& sec = *ai_sectors[i];
            const auto [miss, tgt] = i == 1 ? fallback_hold(sec) : local_initiative_or_hold(sec, committed);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(10, 60 - 15 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 40, 15), {}));
        }
        add_candidate(std::move(c));
    }

    // COA 1: Multi-theater parallel allocation (distribute distinct reserves across top-2 theaters;
    // in a controlled single-reserve scenario, allocate the reserve to secondary to prove opportunity cost).
    if (secondary && !ordinary_full()) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "multi_theater_split_reserves";
        std::set<std::uint64_t> committed;
        ReserveBackfill fill;
        ResourceAmounts avail = nation.resources;
        std::vector<std::uint64_t> res0;
        std::vector<std::uint64_t> res1;
        if (reserve_pool.size() >= 2) {
            const std::size_t share0 = (reserve_pool.size() + 1) / 2;
            res0 = pick_res(primary.summary.target_tile, primary.summary.sector, share0, committed, &fill);
            res1 = pick_res(secondary->summary.target_tile, secondary->summary.sector,
                            reserve_pool.size() - res0.size(), committed, &fill);
        } else if (reserve_pool.size() == 1) {
            res1 = pick_res(secondary->summary.target_tile, secondary->summary.sector, 1, committed, &fill);
        }
        fill.claim(primary.summary.sector, primary.summary.target_tile, res0, committed, reserve_pool.size());
        fill.claim(secondary->summary.sector, secondary->summary.target_tile, res1, committed, reserve_pool.size());
        const bool secondary_got_sole_reserve = res0.empty() && !res1.empty();
        const bool bias_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && secondary->summary.sector == nation.strategic_bias_sector &&
            primary.best_defend_city < 0 && primary.summary.suggested_mission == FrontMission::advance &&
            secondary->summary.suggested_mission == FrontMission::advance &&
            (primary.summary.urgency - secondary->summary.urgency <= 15);
        const int pri_prio = secondary_got_sole_reserve ? 80 : (bias_leads_secondary ? 84 : 88);
        const int sec_prio = secondary_got_sole_reserve
                                 ? 85
                                 : (bias_leads_secondary
                                        ? 90
                                        : ((secondary->summary.suggested_mission == FrontMission::defend &&
                                            secondary->summary.enemy_threat == 0)
                                               ? 60
                                               : 82));
        const bool res0_empty = res0.empty();
        c.directives.push_back(make_directive(
            primary, res0_empty && primary.best_defend_city >= 0 ? FrontMission::defend : primary.summary.suggested_mission,
            res0_empty && primary.best_defend_city >= 0 ? primary.best_defend_city : primary.summary.target_tile, pri_prio,
            capped_floor(board, country, primary.summary.sector, avail, 80, 25), std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, secondary->summary.suggested_mission, secondary->summary.target_tile, sec_prio,
            capped_floor(board, country, secondary->summary.sector, avail, 80, 25), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(*ai_sectors[i], committed);
            c.directives.push_back(make_directive(*ai_sectors[i], miss, tgt, 35, ResourceAmounts{}, {}));
        }
        const auto index = candidates.size();
        const bool added = add_candidate(std::move(c));
        if (active && added && candidates.size() > index) split_root = index;
    }

    // COA 2: Flank diversion / push attacking theater nearest strategic reward while holding primary defendable city.
    if (secondary && (secondary->best_attack_target >= 0 || secondary->summary.enemy_threat > 0) &&
        !ordinary_full()) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "flank_diversion_hold_primary";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const auto sec_tgt = secondary->best_attack_target >= 0 ? secondary->best_attack_target : secondary->summary.target_tile;
        auto res1 = pick_res(sec_tgt, secondary->summary.sector,
                             std::max<std::size_t>(1, reserve_pool.size()), committed);
        const auto [pri_miss, pri_tgt] = fallback_hold(primary);
        c.directives.push_back(make_directive(primary, pri_miss, pri_tgt, 65,
                                              capped_floor(board, country, primary.summary.sector, avail, 50, 20), {}));
        c.directives.push_back(make_directive(
            *secondary, secondary->best_attack_target >= 0 ? FrontMission::advance : secondary->summary.suggested_mission,
            sec_tgt, 95, capped_floor(board, country, secondary->summary.sector, avail, 100, 35), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(*ai_sectors[i], committed);
            c.directives.push_back(make_directive(*ai_sectors[i], miss, tgt, 30, ResourceAmounts{}, {}));
        }
        add_candidate(std::move(c));
    }

    // COA 3: Supply & rear consolidation (protect capitals, preserve treasury, keep offshore naval engagements).
    if (!ordinary_full()) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "consolidate_supply_and_rear";
        std::set<std::uint64_t> committed;
        ReserveBackfill fill;
        ResourceAmounts avail = nation.resources;
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = *ai_sectors[i];
            const auto [hold_miss, hold_tgt] = fallback_hold(sec);
            const bool offshore_naval =
                !sec.has_land_force && sec.has_naval_force && sec.best_defend_city < 0 && sec.summary.key_city < 0 &&
                sec.best_attack_target >= 0;
            const auto miss = sec.has_interrupted_link
                                  ? FrontMission::restore_supply
                                  : ((sec.best_defend_city >= 0 || sec.summary.key_city >= 0)
                                         ? FrontMission::defend
                                         : (offshore_naval ? FrontMission::advance : FrontMission::regroup));
            const int tgt = sec.has_interrupted_link ? sec.interrupted_link_tile : (offshore_naval ? sec.best_attack_target : hold_tgt);
            (void)hold_miss;
            auto res = (sec.best_defend_city >= 0 || sec.has_interrupted_link || offshore_naval ||
                        (miss == FrontMission::defend && sec.summary.enemy_threat > 0 && tgt >= 0))
                           ? pick_res(tgt, sec.summary.sector, 1, committed, &fill)
                           : std::vector<std::uint64_t>{};
            c.directives.push_back(make_directive(
                sec, miss, tgt, std::max(10, 85 - 20 * static_cast<int>(i)),
                capped_floor(board, country, sec.summary.sector, avail, 30, 10), std::move(res)));
        }
        fill.claim(c, committed, reserve_pool.size());
        add_candidate(std::move(c));
    }

    // COA 4: Operational reserve retention across multi-theater states (commit up to N-1 reserves, keeping 1 for Ply 3 counteraction).
    if (secondary && reserve_pool.size() >= 2 && !ordinary_full()) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "balanced_keep_operational_reserve";
        std::set<std::uint64_t> committed;
        ReserveBackfill fill;
        ResourceAmounts avail = nation.resources;
        const std::size_t total_commit = reserve_pool.size() - 1;
        const std::size_t pri_limit = secondary && total_commit >= 2 ? (total_commit + 1) / 2 : total_commit;
        auto res0 = pick_res(primary.summary.target_tile, primary.summary.sector, pri_limit, committed, &fill);
        c.directives.push_back(make_directive(
            primary, primary.summary.suggested_mission, primary.summary.target_tile, 85,
            capped_floor(board, country, primary.summary.sector, avail, 80, 25), std::move(res0)));
        if (secondary) {
            const std::size_t sec_limit = total_commit > committed.size() ? total_commit - committed.size() : 0;
            const auto [miss, tgt] = fallback_hold(*secondary);
            const int reserve_target = secondary->best_attack_target >= 0 ? secondary->best_attack_target : tgt;
            const int search_target = CandidateDecision::active(country) ? reserve_target : secondary->summary.target_tile;
            auto res1 = sec_limit > 0 ? pick_res(search_target, secondary->summary.sector, sec_limit, committed, &fill)
                                      : std::vector<std::uint64_t>{};
            fill.claim(primary.summary.sector, primary.summary.target_tile, c.directives[0].assigned_reserves,
                       committed, total_commit);
            fill.claim(secondary->summary.sector, reserve_target, res1, committed, total_commit);
            const bool can_push = secondary->best_attack_target >= 0 && !res1.empty();
            const auto sec_miss = can_push ? FrontMission::advance
                                           : (miss == FrontMission::advance && tgt < 0 ? FrontMission::defend : miss);
            const int sec_tgt = can_push ? secondary->best_attack_target : tgt;
            c.directives.push_back(make_directive(
                *secondary, sec_miss, sec_tgt, 75,
                capped_floor(board, country, secondary->summary.sector, avail, 60, 20), std::move(res1)));
        }
        for (std::size_t i = secondary ? 2 : 1; i < ai_sectors.size(); ++i) {
            const auto& sec = *ai_sectors[i];
            const auto [miss, tgt] = i >= 2 ? local_initiative_or_hold(sec, committed) : fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(20, 65 - 12 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 40, 15), {}));
        }
        add_candidate(std::move(c));
    }

    // COA 5: Preserve still-live existing directives if prior plan exists; replace completed (`!hostile`) targets
    // cleanly while retaining operational reserve allocations rather than dropping reserves to empty.
    if (!nation.theater_directives.empty() && !ordinary_full()) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "maintain_prior_commitments";
        std::set<std::uint64_t> committed;
        ReserveBackfill fill;
        std::vector<bool> stale_refresh(ai_sectors.size(), false);
        std::vector<TheaterDirective> renewals(ai_sectors.size());
        const bool stale_ownership_guard =
            defs.ai_ablation.operator_trial.coord_stale_objective_ownership_guard(country);
        // A sector without a prior order is a new task. Do not substitute a
        // defensive city for the proposed advance or interrupted supply link.
        const auto proposed_target = [stale_ownership_guard](const SectorData& sec) {
            if (stale_ownership_guard && sec.summary.suggested_mission != FrontMission::defend)
                return sec.summary.target_tile;
            return sec.best_defend_city >= 0 ? sec.best_defend_city : sec.summary.target_tile;
        };
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = *ai_sectors[i];
            if (const auto prev = nation.theater_directives.find(sec.summary.sector);
                prev != nation.theater_directives.end()) {
                const bool stale_completed_advance =
                    !defs.ai_ablation.legacy_eval(country) && prev->second.mission == FrontMission::advance &&
                    (prev->second.target < 0 || prev->second.target >= board.grid.tile_count() ||
                     (is_target_known_non_hostile(board, country, visible, prev->second.target) &&
                      battle.round - prev->second.committed_round >= 2));
                const bool stale_ownership =
                    stale_ownership_guard &&
                    validate_directive_objective_ownership(board, country, visible, prev->second.mission,
                                                           prev->second.target) !=
                        StaleObjectiveOwnershipStatus::valid;
                stale_refresh[i] = stale_completed_advance || stale_ownership;
                if (!stale_refresh[i]) {
                    auto& pending = renewals[i];
                    pending = prev->second;
                    if (CandidateDecision::active(country))
                        release_invalid_reserves(pending, board, defs, by_id, reach_cache);
                    committed.insert(pending.assigned_reserves.begin(), pending.assigned_reserves.end());
                }
            }
        }
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = *ai_sectors[i];
            if (const auto prev = nation.theater_directives.find(sec.summary.sector);
                prev != nation.theater_directives.end()) {
                if (!stale_refresh[i]) {
                    auto copy = std::move(renewals[i]);
                    copy.reviewed_round = battle.round;
                    c.directives.push_back(std::move(copy));
                } else {
                    const int tgt = proposed_target(sec);
                    const bool needs_reserves =
                        sec.summary.suggested_mission == FrontMission::advance || sec.best_defend_city >= 0 ||
                        sec.has_interrupted_link || sec.summary.enemy_threat > 0;
                    const std::size_t desired = std::max<std::size_t>(1, prev->second.assigned_reserves.size());
                    auto refreshed_res =
                        needs_reserves ? pick_res(tgt, sec.summary.sector, desired, committed, &fill)
                                       : std::vector<std::uint64_t>{};
                    c.directives.push_back(
                        make_directive(sec, sec.summary.suggested_mission, tgt, prev->second.priority,
                                       prev->second.budget_floor, std::move(refreshed_res)));
                }
            } else {
                const int tgt = proposed_target(sec);
                c.directives.push_back(make_directive(sec, sec.summary.suggested_mission, tgt, 35, ResourceAmounts{}, {}));
            }
        }
        fill.claim(c, committed, reserve_pool.size());
        add_candidate(std::move(c));
    }

    // Vary a concrete objective while retaining other theaters' commitments.
    // The portfolio changes with observed sites and units and their reachable corridors.
    for (const auto* selected_sector : ai_sectors) {
        const auto& sector = *selected_sector;
        if (ordinary_full() || candidates.empty()) break;
        auto ranked = sector.scored_targets;
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [score, tile] : ranked) {
            (void)score;
            if (tile == sector.summary.target_tile) continue;
            auto variation = candidates.front();
            // An observed objective must first get its original choice of unit.
            // Reapply the template's extras only after that unit is committed.
            if (!concentration.extras.empty())
                variation.directives.front().assigned_reserves.resize(original_primary_size);
            auto selected = std::find_if(variation.directives.begin(), variation.directives.end(),
                [&](const auto& d) { return d.sector == sector.summary.sector; });
            if (selected == variation.directives.end()) break;
            std::set<std::uint64_t> used;
            for (const auto& other : variation.directives)
                if (other.sector != selected->sector)
                    used.insert(other.assigned_reserves.begin(), other.assigned_reserves.end());
            // This loop stops at the first admitted target. Do not let extra
            // probes replace an existing objective with an earlier empty one.
            auto actors = pick_reachable_reserves(board, reserve_pool, reach_cache, tile, selected->sector, 1, used,
                                                  &defs, country);
            if (actors.empty()) {
                if (split_root && blocked_target < 0 && selected == variation.directives.begin() + 1 &&
                    used.size() == reserve_pool.size() &&
                    primary.summary.target_tile == sector.summary.target_tile &&
                    candidates[*split_root].directives[1].target != tile)
                    blocked_target = tile;
                continue;
            }
            // A new objective cannot inherit the template's progress clock.
            if ((CandidateDecision::active(country) || defs.ai_ablation.operator_trial.fresh_objective(country)) &&
                (selected->mission != FrontMission::advance || selected->target != tile)) {
                selected->committed_round = battle.round;
                selected->reviewed_round = battle.round;
            }
            selected->mission = FrontMission::advance;
            selected->target = tile;
            selected->assigned_reserves = std::move(actors);
            if (!concentration.extras.empty()) {
                concentration.claim(variation, used, reserve_pool.size());
                for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
                    auto& other = variation.directives[i];
                    if (other.sector == selected->sector) continue;
                    const auto [miss, tgt] = local_initiative_or_hold(*ai_sectors[i], used);
                    other = make_directive(*ai_sectors[i], miss, tgt, other.priority, other.budget_floor, {});
                }
            }
            variation.id = static_cast<int>(candidates.size());
            variation.label = "observed_objective_" + std::to_string(tile);
            if (add_candidate(std::move(variation)) || ordinary_full()) break;
        }
    }

    // COA 6 (Situation-Driven): Converging multi-theater pincer assault when top-2 theaters both have reachable
    // offensive targets and sufficient combined force. Within a balanced operational indifference band
    // (no endangered key city and urgency gap <= 15), bounded-floor `strategic_bias_sector` designates main effort.
    if (secondary && primary.best_attack_target >= 0 && secondary->best_attack_target >= 0 &&
        !ordinary_full()) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "converging_pincer_assault";
        std::set<std::uint64_t> committed;
        ReserveBackfill fill;
        ResourceAmounts avail = nation.resources;
        const bool bias_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && secondary->summary.sector == nation.strategic_bias_sector &&
            primary.best_defend_city < 0 && (primary.summary.urgency - secondary->summary.urgency <= 15);
        const bool breakthrough_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && !defs.ai_ablation.lanchester_uncalibrated(country) &&
            primary.summary.suggested_mission != FrontMission::advance &&
            secondary->summary.suggested_mission == FrontMission::advance;
        const bool lead_secondary = bias_leads_secondary || breakthrough_leads_secondary;
        const std::size_t share_lead = reserve_pool.size() >= 2 ? (reserve_pool.size() + 1) / 2 : reserve_pool.size();
        std::vector<std::uint64_t> res0;
        std::vector<std::uint64_t> res1;
        if (lead_secondary) {
            res1 = pick_res(secondary->best_attack_target, secondary->summary.sector, share_lead, committed, &fill);
            res0 = pick_res(primary.best_attack_target, primary.summary.sector,
                            reserve_pool.size() > committed.size() ? reserve_pool.size() - committed.size() : 0, committed, &fill);
        } else {
            res0 = pick_res(primary.best_attack_target, primary.summary.sector, share_lead, committed, &fill);
            res1 = pick_res(secondary->best_attack_target, secondary->summary.sector,
                            reserve_pool.size() > committed.size() ? reserve_pool.size() - committed.size() : 0, committed, &fill);
        }
        auto claim_side = [&](const SectorData& sector, auto& units) {
            fill.claim(sector.summary.sector, sector.best_attack_target, units, committed, reserve_pool.size());
        };
        if (lead_secondary) claim_side(*secondary, res1);
        claim_side(primary, res0);
        if (!lead_secondary) claim_side(*secondary, res1);
        c.directives.push_back(make_directive(
            primary, FrontMission::advance, primary.best_attack_target, lead_secondary ? 89 : 92,
            capped_floor(board, country, primary.summary.sector, avail, lead_secondary ? 80 : 85,
                         lead_secondary ? 26 : 28),
            std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, FrontMission::advance, secondary->best_attack_target, lead_secondary ? 93 : 88,
            capped_floor(board, country, secondary->summary.sector, avail, lead_secondary ? 85 : 80,
                         lead_secondary ? 28 : 26),
            std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(*ai_sectors[i], committed);
            c.directives.push_back(make_directive(*ai_sectors[i], miss, tgt, 35, ResourceAmounts{}, {}));
        }
        add_candidate(std::move(c));
    }

    // COA Doctrine (Bounded-Floor Historical Dice Survival, V3.2 §5.2-5.3):
    // When StrategyRandom selected a concrete tertiary/maritime theater (`i >= 2`, beyond `primary` COA 0 and
    // `secondary` COA 2) and `primary` is not under existential capital siege, generate an explicit doctrine-aligned
    // COA so historical dice priors survive candidate generation across multi-theater empires.
    if (!defs.ai_ablation.legacy_eval(country) && ai_sectors.size() >= 3 &&
        !ordinary_full()) {
        const bool primary_capital_siege =
            primary.best_defend_city >= 0 && board.tiles[primary.best_defend_city].construction &&
            (board.tiles[primary.best_defend_city].construction->capital_id >= 0 ||
             board.tiles[primary.best_defend_city].objective == 1);
        if (!primary_capital_siege) {
            std::size_t doc_idx = ai_sectors.size();
            for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
                const auto& sec = *ai_sectors[i];
                if (sec.best_attack_target < 0) continue;
                if (sec.summary.sector == nation.strategic_bias_sector ||
                    (nation.opening_doctrine == OpeningDoctrine::maritime_flank && sec.has_naval_force)) {
                    doc_idx = i;
                    break;
                }
            }
            if (doc_idx < ai_sectors.size()) {
                JointCandidate c;
                c.id = static_cast<int>(candidates.size());
                c.label = "doctrine_axis_focus";
                std::set<std::uint64_t> committed;
                ResourceAmounts avail = nation.resources;
                const auto& doc_sec = *ai_sectors[doc_idx];
                auto res_doc = pick_res(doc_sec.best_attack_target, doc_sec.summary.sector,
                                        std::max<std::size_t>(1, (reserve_pool.size() + 1) / 2), committed);
                c.directives.push_back(make_directive(
                    doc_sec, FrontMission::advance, doc_sec.best_attack_target, 96,
                    capped_floor(board, country, doc_sec.summary.sector, avail, 95, 32), std::move(res_doc)));
                for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
                    if (i == doc_idx) continue;
                    const auto& sec = *ai_sectors[i];
                    const auto [miss, tgt] = i == 0 ? fallback_hold(sec) : local_initiative_or_hold(sec, committed);
                    c.directives.push_back(make_directive(
                        sec, miss, tgt, std::max(15, 72 - 14 * static_cast<int>(i)),
                        capped_floor(board, country, sec.summary.sector, avail, 45, 16), {}));
                }
                add_candidate(std::move(c));
            }
        }
    }

    // COA 7 (Situation-Driven): Elastic depth defense with mobile counter-punch reserve when primary theater is heavily pressured.
    if (primary.depth_fallback_tile >= 0 && primary.summary.enemy_threat > 0 &&
        !ordinary_full()) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "elastic_depth_counterpunch";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const int depth_tgt = primary.best_defend_city >= 0 ? primary.best_defend_city : primary.depth_fallback_tile;
        const std::size_t keep_one = reserve_pool.size() > 1 ? reserve_pool.size() - 1 : reserve_pool.size();
        auto res0 = pick_res(depth_tgt, primary.summary.sector, keep_one, committed);
        c.directives.push_back(make_directive(
            primary, FrontMission::defend, depth_tgt, 95,
            capped_floor(board, country, primary.summary.sector, avail, 75, 28), std::move(res0)));
        for (std::size_t i = 1; i < ai_sectors.size(); ++i) {
            const auto& sec = *ai_sectors[i];
            const auto [miss, tgt] = fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(15, 65 - 15 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 35, 12), {}));
        }
        add_candidate(std::move(c));
    }

    // A concentration plan can already own every actor. In a spare slot
    // only, try the same observed alternative from the existing split plan.
    // Keep both allocations intact. No transfer from a different sector.
    if (blocked_target >= 0 && split_root && !ordinary_full()) {
        auto variation = candidates[*split_root];
        auto& flank = variation.directives[1];
        if (flank.mission == FrontMission::advance && !flank.assigned_reserves.empty() &&
            std::ranges::all_of(flank.assigned_reserves, [&](auto id) {
                const auto it = by_id.find(id);
                return it != by_id.end() && !reserve_assignment_error(board, defs, country, it->second.tile, blocked_target) &&
                       reach_cache.can_send_reserve(it->second.tile, blocked_target);
            })) {
            flank.target = blocked_target;
            flank.committed_round = flank.reviewed_round = battle.round;
            flank.reserve_departures.clear();
            variation.label = "split_objective_" + std::to_string(blocked_target);
            add_candidate(std::move(variation));
        }
    }

    // Freeze the ordinary shortlisted canonical candidates before considering experimental U proposals
    // so enabling U never removes or reorders any ordinary shortlisted candidate prior to evaluation.
    trace.ordinary_shortlist_count = static_cast<int>(candidates.size());
    if (defs.ai_ablation.operator_trial.surge(country)) {
        trace.surge_considered = true;
        if (config.max_candidates > 0) {
            if (auto surge = propose_joint_surge({board, defs, country, battle.round, visible}, candidates, reserve_pool)) {
                add_candidate(std::move(*surge));
                trace.surge_admitted = std::ranges::any_of(candidates, [](const auto& c) {
                    return c.surge && c.feasible;
                });
            }
        } else {
            note_operator(country, "u_no_slot");
        }
    }

    const size_t canonical_count = candidates.size();
    // Widen the root portfolio with actual reachable reserve allocations and legal mission targets.
    if (secondary && config.max_candidates > 1 && config.max_node_budget >= 64 &&
        !defs.ai_ablation.ismcts_disabled(country) && !defs.ai_ablation.legacy_eval(country) &&
        !defs.ai_ablation.ply1_only(country)) {
        const auto options = [&](const SectorData& sec) {
            std::vector<std::pair<FrontMission, int>> choices;
            for (auto choice : {std::pair{sec.summary.suggested_mission, sec.summary.target_tile}, fallback_hold(sec),
                                std::pair{FrontMission::advance, sec.best_attack_target},
                                std::pair{FrontMission::restore_supply, sec.interrupted_link_tile},
                                std::pair{sec.coalition.mission, sec.coalition.target}}) {
                if (choice.second >= 0 && std::find(choices.begin(), choices.end(), choice) == choices.end())
                    choices.push_back(choice);
            }
            return choices;
        };
        const auto primary_options = options(primary);
        const auto secondary_options = options(*secondary);
        const auto widening = search::AdmissionLimit::widening(
            config.max_node_budget, canonical_count, legal_count, reclaim);
        const auto widening_full = [&] { return widening.full(candidates.size(), legal_count); };
        for (auto [m0, t0] : primary_options) for (auto [m1, t1] : secondary_options) {
            for (int assignment = 0; assignment < 3 && !widening_full(); ++assignment) {
                std::set<std::uint64_t> assigned;
                ReserveBackfill fill;
                auto funds = nation.resources;
                auto c = candidates.front();
                c.id = static_cast<int>(candidates.size());
                c.label = "joint_missions_" + std::to_string(c.id);
                c.from_widening = true;
                c.directives[0] = make_directive(primary, m0, t0, 95, capped_floor(board, country, primary.summary.sector, funds, 85, 30),
                    pick_res(t0, primary.summary.sector,
                             assignment == 0 ? reserve_pool.size() : assignment == 1 ? 1 : 0, assigned, &fill));
                c.directives[1] = make_directive(*secondary, m1, t1, 82, capped_floor(board, country, secondary->summary.sector, funds, 55, 20),
                    pick_res(t1, secondary->summary.sector,
                             assignment == 0 ? 0 : reserve_pool.size(), assigned, &fill));
                fill.claim(c, assigned, reserve_pool.size());
                for (size_t i = 2; i < c.directives.size(); ++i) {
                    const auto& sector = *ai_sectors[i];
                    const auto [mission, target] = local_initiative_or_hold(sector, assigned);
                    c.directives[i] = make_directive(sector, mission, target, 40,
                        capped_floor(board, country, sector.summary.sector, funds, 35, 12), {});
                }
                if (distinct_search || std::none_of(candidates.begin(), candidates.end(),
                    [&](const JointCandidate& existing) { return existing.directives == c.directives; })) {
                    add_candidate(std::move(c));
                }
            }
        }
    }
    trace.candidates = std::move(candidates);
    return resolve(std::move(trace), canonical_count);
}

JointDecisionTrace PreparedDecision::supplied(std::vector<JointCandidate> candidates, std::size_t canonical_count) {
    auto trace = report();
    std::map<CommitmentKey, std::size_t> distinct;
    for (std::size_t idx = 0; idx < candidates.size(); ++idx) {
        auto& c = candidates[idx];
        c.id = static_cast<int>(idx);
        c.feasible = true;
        c.infeasibility_reason.clear();
        c.reset_assessment();
        c.adversary_penalty = 0;
        c.counter_mitigation_bonus = 0;
        c.switch_penalty = 0;
        c.anticipated_counter = OpponentResponse{};
        c.counter_mitigation_sectors.clear();
        c.counteraction_kind.clear();
        c.counter_unit_id = 0;
        c.counter_from_tile = -1;
        c.counter_to_tile = -1;
        c.counter_eta_rounds = 0;
        c.counter_path.clear();
        c.execution_bindings.clear();
        c.projected_cities_held_delta = 0;
        c.projected_supply_delta = 0;
        c.doctrine_tag.clear();
        c.commander_attribution.clear();
        c.binding_determinization.clear();
        validate_proposal(c);
        // External duplicates keep their diagnostic rows but cannot buy
        // extra screens or move the automatic allocator across its boundary.
        if (c.feasible && CandidateDecision::active(country)) {
            const auto [it, unique] = distinct.try_emplace(commitment_signature(c), idx);
            if (!unique) {
                if (c.from_widening) candidates[it->second].from_widening = true;
                c.feasible = false;
                c.infeasibility_reason = "duplicate_proposal";
            }
        }
        if (c.surge) {
            trace.surge_considered = true;
            if (c.feasible) trace.surge_admitted = true;
        } else if (idx < canonical_count) {
            // Match generate(): U keeps its canonical slot but must not
            // increase the ordinary width used to choose the scheduler.
            ++trace.ordinary_shortlist_count;
        }
    }
    trace.candidates = std::move(candidates);
    const auto prefix = std::min(canonical_count, trace.candidates.size());
    return resolve(std::move(trace), prefix);
}

JointDecisionTrace unavailable(const BattleRulesContext& battle, int country, const char* reason) {
    JointDecisionTrace trace;
    trace.country = country;
    trace.round = battle.round;
    trace.fell_back_to_local = true;
    trace.fallback_reason = reason;
    return trace;
}
} // namespace

JointDecisionTrace evaluate_theater_joint_tree(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const JointSearchConfig& config) {
    if (battle.command_centers.empty() || !board.countries.contains(country))
        return unavailable(battle, country, "no_command_centers");
    return PreparedDecision(board, defs, battle, country, config).generate();
}

JointDecisionTrace evaluate_theater_joint_candidates(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                     const BattleRulesContext& battle, int country,
                                                     std::vector<JointCandidate> candidates,
                                                     std::size_t canonical_count,
                                                     const JointSearchConfig& config) {
    if (battle.command_centers.empty() || !board.countries.contains(country) || candidates.empty())
        return unavailable(battle, country, "no_candidates");
    if (config.max_node_budget <= 0) return unavailable(battle, country, "node_budget_exhausted");
    return PreparedDecision(board, defs, battle, country, config).supplied(std::move(candidates), canonical_count);
}

JointEvaluationBatch evaluate_theater_joint_batch(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                  const BattleRulesContext& battle, int country,
                                                  bool include_generated, std::vector<JointCandidatePool> pools,
                                                  const JointSearchConfig& config) {
    JointEvaluationBatch result;
    const bool valid = !battle.command_centers.empty() && board.countries.contains(country);
    std::optional<PreparedDecision> prepared;
    auto get = [&]() -> PreparedDecision& {
        if (!prepared) prepared.emplace(board, defs, battle, country, config, &result);
        return *prepared;
    };
    if (include_generated)
        result.generated = valid ? get().generate() : unavailable(battle, country, "no_command_centers");
    result.supplied.reserve(pools.size());
    for (auto& pool : pools) {
        if (!valid || pool.roots.empty())
            result.supplied.push_back(unavailable(battle, country, "no_candidates"));
        else if (config.max_node_budget <= 0)
            result.supplied.push_back(unavailable(battle, country, "node_budget_exhausted"));
        else
            result.supplied.push_back(get().supplied(std::move(pool.roots), pool.canonical_count));
    }
    return result;
}

static void commit_decision(CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const JointDecisionTrace& trace,
                                    const JointCandidate* chosen_override, PreparedDecision* prepared) {
    if (!board.city_industry || battle.command_centers.empty() || !board.countries.contains(country)) {
        return;
    }
    auto& nation = board.countries.at(country);
    nation.observed_contacts = trace.contacts;
    // All queries in one active turn have the same incoming distribution.
    // The new posture belongs to the next turn. Saving it here would
    // advance the Markov clock once more at the first tactical lookup.
    if (!CandidateDecision::active(country) || defs.ai_ablation.dbn_disabled(country))
        nation.sector_posture_prior = trace.sector_posture_priors;
    const auto fresh = prepared ? std::vector<std::uint8_t>{} : compute_theater_visibility(board, defs, country);
    const auto& visible = prepared ? prepared->visible : fresh;
    const auto* chosen = chosen_override ? chosen_override : trace.chosen();
    const bool use_candidate = (chosen_override != nullptr) || (!trace.fell_back_to_local && chosen != nullptr);
    if (use_candidate && chosen != nullptr) {
        auto previous = std::move(nation.theater_directives);
        nation.theater_directives.clear();
        const auto first = lead_directive(*chosen);
        for (const auto& dir : chosen->directives) {
            auto [it, inserted] = nation.theater_directives.emplace(dir.sector, dir);
            (void)inserted;
            const auto old = previous.find(dir.sector);
            if (old != previous.end() && old->second.target == dir.target && old->second.mission == dir.mission) {
                for (const auto id : dir.assigned_reserves) {
                    const auto departure = old->second.reserve_departures.find(id);
                    if (departure != old->second.reserve_departures.end())
                        it->second.reserve_departures.insert(*departure);
                }
            }
        }
        if (first != chosen->directives.end()) {
            const auto* lead = &nation.theater_directives.at(first->sector);
            const FrontOrder prior_front = nation.front;
            auto& order = nation.front;
            order.expedition_ship = 0;
            order.expedition_transport = 0;
            if (order.mission != lead->mission || order.target != lead->target) {
                order.issued_round = battle.round;
                order.stalled = 0;
            }
            order.mission = lead->mission;
            order.target = lead->target;
            order.sector = lead->target < 0 ? -1 : lead->sector;
            order.reviewed_round = battle.round;
            std::span<const std::uint64_t> surge_roles;
            if (chosen->surge && chosen->surge->sector == lead->sector) {
                surge_roles = lead->assigned_reserves;
                order.reserve_city = lead->target;
                order.reserve_unit = chosen->surge->reserve;
            } else if (!lead->assigned_reserves.empty() && lead->target >= 0 &&
                board.tiles[lead->target].country == country) {
                order.reserve_city = lead->target;
                order.reserve_unit = lead->assigned_reserves.front();
            } else {
                order.reserve_city = -1;
                order.reserve_unit = 0;
            }
            if (order.target >= 0 && order.target < board.grid.tile_count()) {
                const bool sea_tgt = board.tiles[order.target].terrain_id == 1;
                const bool protect_human = !nation.ai_controlled && board.player_sector >= 0;
                int nearest = board.grid.tile_count();
                for (int id : formation_tiles(board, country)) {
                    const auto& cell = board.tiles[id];
                    if (!cell.unit) continue;
                    if (protect_human && resolve_unit_sector(board, id, *cell.unit) == board.player_sector) continue;
                    // A transport upgrade does not embark a formation. Progress
                    // towards a land target still excludes units currently at sea.
                    bool can_occupy;
                    if (CandidateDecision::active(country)) {
                        can_occupy = (sea_tgt || cell.terrain_id != 1) &&
                                     unit_can_execute_directive(board, defs, *cell.unit, order.target);
                    } else {
                        const auto cat = defs.armies.at(cell.unit->definition_index).category;
                        can_occupy = cat != ArmyCategory::fort &&
                                     (sea_tgt ? (cat == ArmyCategory::navy || cell.unit->transported)
                                              : (cat != ArmyCategory::navy && !cell.unit->transported &&
                                                 cell.terrain_id != 1));
                    }
                    if (can_occupy) nearest = std::min(nearest, board.grid.distance(id, order.target));
                }
                order.approach = nearest;
                if (prior_front.mission == order.mission && prior_front.target == order.target) {
                    order.stalled = nearest < prior_front.approach
                                        ? 0
                                        : prior_front.stalled + (battle.round != prior_front.reviewed_round ? 1 : 0);
                }
                if (!board.delegated_turn && order.mission == FrontMission::advance) {
                    assign_overseas_expedition(board, defs, country, prior_front, order, visible, nullptr, surge_roles);
                }
            } else {
                order.approach = 0;
            }
        }
    } else {
        // Fallback preserves still-valid defending directives before handing off to enhanced local front planner.
        if (CandidateDecision::active(country) && !nation.theater_directives.empty()) {
            const auto release = [&](const auto& roster, ReachabilityCache& routes) {
                for (auto& entry : nation.theater_directives)
                    release_invalid_reserves(entry.second, board, defs, roster, routes);
            };
            if (prepared && prepared->config.reserve_reach_turns == JointSearchConfig{}.reserve_reach_turns) {
                release(prepared->by_id, prepared->reach_cache);
            } else {
                ReachabilityCache routes(board, defs, visible, JointSearchConfig{}.reserve_reach_turns);
                release(index_reserves(collect_reserve_pool(board, defs, country, visible, nation.theater_directives)), routes);
            }
        }
        for (auto it = nation.theater_directives.begin(); it != nation.theater_directives.end();) {
            const bool valid_defense = it->second.mission == FrontMission::defend && it->second.target >= 0 &&
                                       it->second.target < board.grid.tile_count() &&
                                       board.tiles[it->second.target].country == country &&
                                       (!CandidateDecision::active(country) ||
                                        validate_directive_objective_ownership(board, country, visible, it->second.mission,
                                                                               it->second.target) == StaleObjectiveOwnershipStatus::valid);
            if (valid_defense) {
                it->second.reviewed_round = battle.round;
                ++it;
            } else {
                it = nation.theater_directives.erase(it);
            }
        }
        if (!board.delegated_turn) {
            const FrontOrder prior_front = nation.front;
            const TheaterSummary* best = nullptr;
            for (const auto& summary : trace.summaries) {
                if (CandidateDecision::active(country) &&
                    (summary.player_owned || summary.target_tile < 0 || summary.target_tile >= board.grid.tile_count() ||
                     !board.tiles[summary.target_tile].active ||
                     validate_directive_objective_ownership(board, country, visible, summary.suggested_mission,
                                                           summary.target_tile) != StaleObjectiveOwnershipStatus::valid)) continue;
                if (!best || summary.urgency > best->urgency) best = &summary;
            }
            FrontOrder local{};
            if (best && best->target_tile >= 0) {
                local.target = best->target_tile;
                local.sector = best->sector;
                local.mission = best->suggested_mission;
            }
            local.issued_round = local.reviewed_round = battle.round;
            if (local.target >= 0 && local.mission == FrontMission::advance) {
                local.approach = board.grid.tile_count();
                assign_overseas_expedition(board, defs, country, prior_front, local, visible);
            }
            nation.front = local;
        }
    }
    // Unconditional FrontOrder expedition/reserve invariant guard across all branches (including delegated_turn).
    if (nation.front.target < 0 || nation.front.mission != FrontMission::advance) {
        nation.front.expedition_ship = 0;
        nation.front.expedition_transport = 0;
    }
    if (nation.front.expedition_ship == nation.front.reserve_unit) nation.front.expedition_ship = 0;
    if (nation.front.expedition_transport == nation.front.reserve_unit ||
        nation.front.expedition_transport == nation.front.expedition_ship) {
        nation.front.expedition_transport = 0;
    }
    if (nation.front.target < 0) {
        nation.front.sector = -1;
        nation.front.reserve_city = -1;
        nation.front.reserve_unit = 0;
    }
}

void commit_theater_joint_candidate(CombatSnapshot& board, const CombatDefinitions& defs,
                                     const BattleRulesContext& battle, int country, const JointDecisionTrace& trace,
                                    const JointCandidate* chosen_override) {
    if (!board.city_industry || battle.command_centers.empty() || !board.countries.contains(country)) return;
    const bool unbound = trace.country == -1 && trace.round == 0 && trace.candidates.empty() && chosen_override;
    if (!unbound && (trace.country != country || trace.round != battle.round)) return;
    PreparedDecision live(board, defs, battle, country, {});
    if (trace.info_set_hash && trace.info_set_hash != live.belief.info_set_hash) return;
    const auto* choice = chosen_override ? chosen_override : trace.chosen();
    auto current = live.report();
    if (choice) {
        if (!choice->feasible || (!chosen_override && trace.fell_back_to_local)) return;
        auto checked = *choice;
        live.validate_proposal(checked);
        if (!checked.feasible) return;
        commit_decision(board, defs, battle, country, current, &checked, &live);
    } else if (trace.fell_back_to_local) {
        current.fell_back_to_local = true;
        commit_decision(board, defs, battle, country, current, nullptr, &live);
    }
}

JointDecisionTrace apply_theater_joint_plan(CombatSnapshot& board, const CombatDefinitions& defs,
                                            const BattleRulesContext& battle, int country,
                                            const JointSearchConfig& config) {
    if (battle.command_centers.empty() || !board.countries.contains(country))
        return unavailable(battle, country, "no_command_centers");
    PreparedDecision prepared(board, defs, battle, country, config);
    auto trace = prepared.generate();
    commit_decision(board, defs, battle, country, trace, nullptr, &prepared);
    return trace;
}

std::optional<FrontOrder> directive_front_order(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                int country, const CombatUnitSnapshot& unit,
                                                const TheaterDirective** consumed) {
    if (consumed) *consumed = nullptr;
    const auto found_country = board.countries.find(country);
    if (found_country == board.countries.end()) return std::nullopt;
    const auto& nation = found_country->second;
    if (nation.theater_directives.empty()) return std::nullopt;
    const TheaterDirective* governing = nullptr;
    bool assigned_as_reserve = false;
    const bool enforce_stationary_guard =
        defs.ai_ablation.operator_trial.coord_stationary_reserve_guard(country);
    if (unit.identity != 0) {
        for (const auto& [sector, dir] : nation.theater_directives) {
            (void)sector;
            if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), unit.identity) !=
                dir.assigned_reserves.end()) {
                // A prior binding may be stale after loading or rotating a garrison.
                // Look up own formations lazily without inspecting an unseen target.
                if (enforce_stationary_guard && reserve_departure_error(unit, country)) {
                    int unit_tile = -1;
                    for (int tile : formation_tiles(board, country)) {
                        const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
                        if (cell.unit && cell.unit->identity == unit.identity) {
                            unit_tile = tile;
                            break;
                        }
                    }
                    if (!unit_can_take_reserve_assignment(unit, unit_tile, dir.target, country)) continue;
                }
                governing = &dir;
                assigned_as_reserve = true;
                break;
            }
        }
        if (!assigned_as_reserve && nation.front.mission == FrontMission::advance && nation.front.target >= 0 &&
            (unit.identity == nation.front.expedition_ship || unit.identity == nation.front.expedition_transport)) {
            return nation.front;
        }
    }
    if (!governing && unit.command_sector >= 0) {
        if (const auto found = nation.theater_directives.find(unit.command_sector);
            found != nation.theater_directives.end()) {
            governing = &found->second;
        }
    }
    if (!governing || governing->target < 0 || governing->target >= board.grid.tile_count()) return std::nullopt;
    // A local order can guide a mixed group even when its anchor is not
    // the formation which can occupy the objective. Check actual reserve obligations.
    const auto& trial = defs.ai_ablation.operator_trial;
    if (trial.coord_reserve_eligibility(country) && (assigned_as_reserve || !trial.reserve_scope_only(country))) {
        if (!unit_can_execute_directive(board, defs, unit, governing->target)) {
            return std::nullopt;
        }
    } else {
        const auto cat = defs.armies.at(unit.definition_index).category;
        if (cat == ArmyCategory::navy && board.tiles[governing->target].terrain_id != 1) {
            // A sector objective can guide a coastal support group without
            // assigning occupation or reporting a reserve arrival on land.
            if (assigned_as_reserve || !CandidateDecision::active(country)) return std::nullopt;
            const auto adjacent = board.grid.neighbors(governing->target);
            if (!std::any_of(adjacent.begin(), adjacent.end(), [&](int tile) {
                    return tile >= 0 && board.tiles[tile].active && board.tiles[tile].terrain_id == 1;
                })) return std::nullopt;
        }
    }
    if (consumed) *consumed = governing;
    FrontOrder order;
    order.mission = governing->mission;
    order.target = governing->target;
    order.sector = governing->sector;
    order.issued_round = governing->committed_round;
    order.reviewed_round = governing->reviewed_round;
    if (order.mission == FrontMission::advance && order.target == nation.front.target) {
        order.approach = nation.front.approach;
        order.expedition_ship = nation.front.expedition_ship;
        order.expedition_transport = nation.front.expedition_transport;
    }
    const bool coord_handoff = defs.ai_ablation.operator_trial.coord_handoff(country);
    if (assigned_as_reserve && governing->mission == FrontMission::defend && governing->target >= 0 &&
        governing->target < board.grid.tile_count()) {
        const auto& tcell = board.tiles[static_cast<std::size_t>(governing->target)];
        const bool friendly_defend =
            tcell.country == country ||
            (coord_handoff && tcell.country && (tcell.terrain_id != 1 || tcell.construction.has_value()) &&
             countries_allied(board, country, *tcell.country));
        if (friendly_defend) {
            order.reserve_city = governing->target;
            order.reserve_unit = unit.identity;
        }
    }
    return order;
}

const char* theater_reserve_status(const TheaterDirective& directive, std::uint64_t identity, int tile) {
    const auto start = directive.reserve_departures.find(identity);
    const bool known = start != directive.reserve_departures.end();
    switch (algorithms::measure_progress(tile, directive.target, known ? start->second : -1, known)) {
    case algorithms::Progress::unavailable: return "unavailable";
    case algorithms::Progress::arrived: return "arrived";
    case algorithms::Progress::in_transit: return "in_transit";
    case algorithms::Progress::committed: return "committed";
    }
    return "unavailable";
}

bool has_tactical_reserve_assignment(const CombatSnapshot& board, const CombatDefinitions& defs,
                                     int country, int tile, const TheaterDirective* directive) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return false;
    const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
    if (!cell.unit || !cell.unit->identity) return false;
    const auto& unit = *cell.unit;
    const auto& trial = defs.ai_ablation.operator_trial;
    const auto matches = [&](const TheaterDirective& dir) {
        const auto& ids = dir.assigned_reserves;
        if (std::find(ids.begin(), ids.end(), unit.identity) == ids.end()) return false;
        if (!trial.coord_stationary_reserve_guard(country))
            return !trial.reserve_scope_only(country) || unit_can_execute_directive(board, defs, unit, dir.target);
        return unit_can_take_reserve_assignment(unit, tile, dir.target, country) &&
               (!trial.coord_reserve_eligibility(country) ||
                unit_can_execute_directive(board, defs, unit, dir.target));
    };
    if (directive) return matches(*directive);
    const auto& directives = board.countries.at(country).theater_directives;
    return std::any_of(directives.begin(), directives.end(), [&](const auto& item) { return matches(item.second); });
}

ObservedCityOwnership classify_observed_city_ownership(const CombatSnapshot& board, int country,
                                                       std::span<const std::uint8_t> visible, int target) {
    if (target < 0 || target >= board.grid.tile_count()) return ObservedCityOwnership::non_city;
    const auto& cell = board.tiles[static_cast<std::size_t>(target)];
    if (!cell.construction || cell.construction->type == 4 || cell.construction->type == 255) {
        return ObservedCityOwnership::non_city;
    }
    const bool directly_vis = is_tile_directly_visible(board, visible, target);
    // A static city is public even if its occupant is hidden.
    if (!cell.country) return ObservedCityOwnership::unknown;
    const int owner = *cell.country;
    if (!board.countries.contains(owner)) return ObservedCityOwnership::unknown;
    if (directly_vis && cell.unit && cell.force_country() &&
        countries_hostile(board, country, *cell.force_country())) {
        return ObservedCityOwnership::foreign;
    }
    if (owner == country || countries_allied(board, country, owner)) {
        return ObservedCityOwnership::friendly;
    }
    return ObservedCityOwnership::foreign;
}

StaleObjectiveOwnershipStatus validate_directive_objective_ownership(const CombatSnapshot& board, int country,
                                                                     std::span<const std::uint8_t> visible,
                                                                     FrontMission mission, int target) {
    const auto ownership = classify_observed_city_ownership(board, country, visible, target);
    if (ownership == ObservedCityOwnership::non_city || ownership == ObservedCityOwnership::unknown) {
        return StaleObjectiveOwnershipStatus::valid;
    }
    if (mission == FrontMission::defend && ownership == ObservedCityOwnership::foreign) {
        return StaleObjectiveOwnershipStatus::stale_foreign_defend_city;
    }
    if (mission == FrontMission::advance && ownership == ObservedCityOwnership::friendly) {
        return StaleObjectiveOwnershipStatus::completed_friendly_advance_city;
    }
    return StaleObjectiveOwnershipStatus::valid;
}

bool unit_reserved_in_directives(const CombatCountrySnapshot& nation, std::uint64_t identity) {
    if (identity == 0) return false;
    for (const auto& [sector, dir] : nation.theater_directives) {
        (void)sector;
        if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), identity) !=
            dir.assigned_reserves.end()) {
            return true;
        }
    }
    return false;
}

bool is_enemy_unit_known_at(const CombatSnapshot& board, int country, const std::vector<std::uint8_t>& visible,
                            int tile) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return false;
    if (!board.city_industry) return true;
    if (static_cast<std::size_t>(tile) < visible.size() && visible[tile] > 0) return true;
    const auto it = board.countries.find(country);
    if (it == board.countries.end()) return false;
    for (const auto& [cid, last] : it->second.observed_contacts) {
        (void)cid;
        if (last.last_tile == tile && countries_hostile(board, country, last.owner)) return true;
    }
    return false;
}

int query_epistemic_enemy_unit_strength(const CombatSnapshot& board, int country,
                                        const std::vector<std::uint8_t>& visible, int tile, int current_round) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return 0;
    if (!board.city_industry) {
        const auto& cell = board.tiles[tile];
        return (cell.unit && tile_hostile_to(board, country, cell)) ? cell.unit->strength : 0;
    }
    if (static_cast<std::size_t>(tile) < visible.size() && visible[tile] > 0) {
        const auto& cell = board.tiles[tile];
        return (cell.unit && tile_hostile_to(board, country, cell)) ? cell.unit->strength : 0;
    }
    const auto it = board.countries.find(country);
    if (it == board.countries.end()) return 0;
    int total = 0;
    for (const auto& [cid, last] : it->second.observed_contacts) {
        (void)cid;
        if (last.last_tile != tile || !countries_hostile(board, country, last.owner)) continue;
        const std::int64_t age =
            current_round > 0 ? std::max<std::int64_t>(1, static_cast<std::int64_t>(current_round) - last.seen_round) : 1;
        total = sat_add_int(total, static_cast<std::int64_t>(std::max(0, last.strength)) / (1 + age));
    }
    return total;
}

std::vector<SubFrontFeatureSample> extract_theater_combat_samples(
    const CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country,
    std::optional<FrontMission> override_mission, int override_sector) {
    std::vector<SubFrontFeatureSample> samples;
    if (battle.command_centers.empty() || !board.countries.contains(country)) return samples;
    const auto& nation = board.countries.at(country);
    const auto visible = compute_theater_visibility(board, defs, country);
    const auto belief = build_theater_belief_state(board, defs, battle, country, visible);
    const auto reserve_pool = collect_reserve_pool(board, defs, country, visible, nation.theater_directives);
    ReachabilityCache routes(board, defs, visible, 2);
    const auto connectivity = theater_connectivity(board);
    const auto sector_data =
        build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief, routes, *connectivity);

    for (const auto& sec : sector_data) {
        if (sec.summary.player_owned) continue;
        if (override_sector >= 0 && sec.summary.sector != override_sector) continue;
        const int n_sf = std::clamp(sec.summary.subfront_count, 1, 2);
        const int pri_idx = std::clamp(sec.summary.primary_subfront, 0, n_sf - 1);
        const auto dir_it = nation.theater_directives.find(sec.summary.sector);

        int cmd_atk = 0;
        int cmd_def = 0;
        if (sec.commander.lead_commander_id >= 0) {
            cmd_atk = static_cast<int>(sec.commander.traits.risk_appetite) * 6 + sec.commander.command_alignment / 3;
            cmd_def = static_cast<int>(sec.commander.traits.retreat_threshold) * 5 + sec.commander.experience_stability / 2;
        }

        for (int k = 0; k < n_sf; ++k) {
            const auto& sf = sec.summary.subfronts[static_cast<std::size_t>(k)];
            if (sf.own_strength <= 0) continue;
            const bool contested =
                sf.enemy_strength > 0 || (sf.target_tile >= 0 && sf.best_target_distance <= 10) || sf.city_threatened;
            if (!contested) continue;

            FrontMission miss = sf.suggested_mission;
            if (override_mission.has_value() && k == pri_idx) {
                miss = *override_mission;
            } else if (dir_it != nation.theater_directives.end() && k == pri_idx) {
                miss = dir_it->second.mission;
            }

            const int hex_speed = std::max(2, sec.leaders.field.movement / 2);
            const int march_turns = std::max(1, (sf.best_target_distance + hex_speed - 1) / hex_speed);
            const int other_foe =
                (n_sf == 2) ? sec.summary.subfronts[static_cast<std::size_t>(1 - k)].enemy_strength : 0;
            const int prior_foe = sec.subfront_target_unobserved_prior[static_cast<std::size_t>(k)];
            const bool sup_cut = sec.has_interrupted_link && (k == pri_idx);

            SubFrontFeatureSample sample{};
            sample.sector = sec.summary.sector;
            sample.subfront_index = k;
            sample.primary_subfront = pri_idx;
            sample.own_strength = sf.own_strength;
            sample.enemy_strength = sf.enemy_strength;
            sample.target_tile = sf.target_tile;
            sample.key_city_tile = sf.key_city_tile;
            sample.city_threatened = sf.city_threatened;
            sample.mission = miss;
            sample.depth_fallback_tile = sf.geometry.depth_fallback_tile;
            if (sf.target_tile >= 0 && sf.target_tile < board.grid.tile_count()) {
                const auto& tc = board.tiles[static_cast<std::size_t>(sf.target_tile)];
                sample.target_was_hostile_city =
                    tc.construction.has_value() && tc.construction->type != 4 && tc.country.has_value() &&
                    countries_hostile(board, country, *tc.country);
                sample.initial_target_owner = sample.target_was_hostile_city ? *tc.country : -1;
                sample.target_was_hostile_unit =
                    is_tile_directly_visible(board, visible, sf.target_tile) && tc.unit.has_value() &&
                    tc.force_country().has_value() && countries_hostile(board, country, *tc.force_country());
            }
            sample.features = build_subfront_combat_features(
                sf, miss, (k == pri_idx ? cmd_atk : 0), (k == pri_idx ? cmd_def : 0), march_turns, sup_cut,
                sec.subfront_isolated_units[static_cast<std::size_t>(k)], n_sf, other_foe, prior_foe);

            const bool land_target =
                sf.target_tile >= 0 && sf.target_tile < board.grid.tile_count() &&
                board.tiles[static_cast<std::size_t>(sf.target_tile)].terrain_id != 1;
            const bool pure_naval_vs_land =
                miss == FrontMission::advance && land_target && sf.own_arms.total_land_strength() <= 0 &&
                sf.own_arms.navy_strength > 0;
            const auto lanch = compute_legacy_lanchester_pred(sf, miss, prior_foe, march_turns, pure_naval_vs_land);
            sample.lanch_p_cap = lanch.p_cap;
            sample.lanch_p_hold = lanch.p_hold;
            sample.lanch_own_loss = lanch.own_loss;
            sample.lanch_foe_loss = lanch.foe_loss;
            sample.own_units = sec.subfront_own_unit_ids[static_cast<std::size_t>(k)];
            sample.enemy_units = sec.subfront_visible_enemy_ids[static_cast<std::size_t>(k)];
            sample.initial_owned_cities = sec.subfront_owned_cities[static_cast<std::size_t>(k)];
            samples.push_back(std::move(sample));
        }
    }
    return samples;
}

} // namespace ew4::rules
