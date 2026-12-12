#include "rules/ai_surge_execution.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_belief.hpp"
#include "rules/ai_allegiance.hpp"
#include <algorithm>

namespace ew4::rules {
namespace {
bool in_bounds(const HexGrid& grid, AiSearchBounds bounds, int tile) {
    return tile >= 0 && tile % grid.width >= bounds.left && tile % grid.width < bounds.right &&
           tile / grid.width >= bounds.top && tile / grid.width < bounds.bottom;
}
void observe(const SurgeBoard& view, const SurgeIntent& intent, int actor, PlanObservation* obs) {
    if (!obs) return;
    const auto& front = view.board.countries.at(intent.country).front;
    obs->receive("sector_surge", &front, actor, true);
    obs->planner_owner = "second_echelon_surge";
}
}

std::optional<AiPlan> plan_surge_continuation(const SurgeBoard& view, AiSearchBounds bounds, PlanObservation* obs) {
    const auto binding = selected_surge(view);
    if (!binding || binding->target < 0 || !in_bounds(view.board.grid, bounds, binding->target) ||
        !view.visible[binding->target]) return {};
    const auto& i = *binding;
    const auto& city = view.board.tiles[i.target];
    const int v = surge_role_tile(view, i.vanguard);
    if (v < 0) return {};
    const bool screen = city.unit && city.force_country() == i.country && city.unit->identity == i.vanguard;
    if (city.unit && !screen) return {};
    const auto& directive = view.board.countries.at(i.country).theater_directives.at(i.sector);
    if (!directive.reserve_departures.contains(i.vanguard)) {
        // A stationary cavalry kill preserves movement. Capturing is a separate live movement transaction.
        const auto& cell = view.board.tiles[v];
        if (city.unit || !city.country || !countries_hostile(view.board, i.country, *city.country) ||
            !in_bounds(view.board.grid, bounds, v) || !commands_unit(view.board, i.country, v) ||
            view.defs.armies.at(cell.unit->definition_index).category != ArmyCategory::cavalry ||
            cell.unit->movement <= 0 || cell.unit->morale == -3 || cell.unit->attack_blocked ||
            cell.unit->behavior < 0 || cell.unit->behavior > 2 || cell.unit->transported ||
            (!view.board.countries.at(i.country).ai_controlled && view.board.player_sector >= 0 &&
             (view.board.player_sector == cell.unit->command_sector || !view.board.delegated_turn)))
            return {};
        const auto reach = query_movement(view.board, view.defs, v, {i.country, true, -1, view.visible});
        if (std::ranges::find(reach.destinations, i.target) == reach.destinations.end()) return {};
        observe(view, i, v, obs);
        return AiPlan{-1, v, i.target, -1, AiPlanKind::move_or_wait};
    }
    auto propose = [&](int landing) -> std::optional<AiPlan> {
        if (!in_bounds(view.board.grid, bounds, landing)) return {};
        const auto proof = can_complete_second_echelon_entry(SettledEntry{view}, i, landing);
        if (!proof || !in_bounds(view.board.grid, bounds, proof.source)) return {};
        observe(view, i, proof.source, obs);
        note_operator(view.country, "u_verified");
        AiPlan plan{-1, proof.source, landing, -1, AiPlanKind::move_or_wait};
        plan.entry_guard = EntryGuard{i, proof.source, landing, screen ? SurgeLanding::screen : SurgeLanding::capture};
        return plan;
    };
    if (!screen) return propose(i.target);
    if (auto p = propose(i.approach)) return p;
    for (int f : view.board.grid.neighbors(i.target)) if (f >= 0 && f != i.approach)
        if (auto p = propose(f)) return p;
    return {};
}

std::optional<EntryGuard> restored_entry_guard(const CombatSnapshot& board, int round, const AiCommand& cmd) {
    // v28 already saves the city assignment, ordered real IDs, first departures and review contacts.
    // A pending entry has exactly one mover and an actual vanguard departure.
    if (cmd.kind != AiCommandKind::move || !board.countries.contains(cmd.country)) return {};
    const auto& nation = board.countries.at(cmd.country);
    const auto& front = nation.front;
    const auto it = nation.theater_directives.find(front.sector);
    if (!front.reserve_unit || front.reserve_city != front.target || front.mission != FrontMission::advance ||
        front.reviewed_round != round || it == nation.theater_directives.end()) return {};
    const auto& d = it->second;
    if (d.mission != front.mission || d.target != front.target || d.reviewed_round != round ||
        (d.assigned_reserves.size() != 2 && d.assigned_reserves.size() != 3) ||
        d.assigned_reserves[1] != front.reserve_unit || d.reserve_departures.contains(front.reserve_unit) ||
        cmd.source < 0 || static_cast<std::size_t>(cmd.source) >= board.tiles.size()) return {};
    const auto valid_tile = [&](int t) { return t >= 0 && static_cast<std::size_t>(t) < board.tiles.size(); };
    if (board.grid.width <= 0 || board.grid.height <= 0 || !valid_tile(d.target) || !valid_tile(cmd.target)) return {};
    const auto dep = d.reserve_departures.find(d.assigned_reserves[0]);
    const auto& source = board.tiles[cmd.source];
    if (dep == d.reserve_departures.end() || !source.unit || source.unit->identity != front.reserve_unit) return {};
    const bool screen = cmd.target != d.target;
    if (screen && (board.grid.distance(cmd.target, d.target) != 1 || !board.tiles[d.target].unit ||
                   board.tiles[d.target].unit->identity != d.assigned_reserves[0])) return {};
    SurgeIntent i{cmd.country, round, d.sector, d.target, dep->second, 0, d.assigned_reserves[0], front.reserve_unit};
    if (d.assigned_reserves.size() == 3) i.prep = d.assigned_reserves[2];
    for (const auto& [id, c] : nation.observed_contacts) if (c.last_tile == i.target && c.seen_round == round) {
        if (i.defender) return {};
        i.defender = id;
    }
    return EntryGuard{i, cmd.source, cmd.target, screen ? SurgeLanding::screen : SurgeLanding::capture};
}

void retire_surge(CombatSnapshot& board, const SurgeIntent& i) {
    auto& nation = board.countries.at(i.country);
    auto& f = nation.front;
    const auto it = nation.theater_directives.find(i.sector);
    if (it != nation.theater_directives.end() && it->second.target == i.target &&
        it->second.assigned_reserves.size() >= 2 && it->second.assigned_reserves[0] == i.vanguard &&
        f.reserve_unit == i.reserve && f.reserve_city == i.target && f.reviewed_round == i.round) {
        f.reserve_unit = 0;
        f.reserve_city = -1;
    }
}

void finish_surge_attack(CombatSnapshot& board, const CombatDefinitions& defs, int round, int country,
                         std::uint64_t actor, int target) {
    const auto& nation = board.countries.at(country);
    if (!nation.front.reserve_unit || nation.front.reserve_city != target) return;
    auto mask = compute_theater_visibility(board, defs, country);
    SurgeBoard view{board, defs, country, round, mask};
    auto i = selected_surge(view);
    if (!i) return;
    if (!actor || (actor != i->vanguard && actor != i->prep)) {
        // A secondary hit can fall outside this country's current sight.
        if (target >= 0 && static_cast<std::size_t>(target) < mask.size() && mask[target] &&
            !board.tiles[target].unit) {
            note_operator(country, "u_cancel_independent_clear");
            retire_surge(board, *i);
        }
        return;
    }

    // A preparatory artillery shot that weakens (without killing) the defender must NOT silently retire
    // the sequence before the vanguard acts. Revalidate live fog-legal feasibility for (vanguard, reserve).
    if (actor == i->prep) {
        if (!surge_defender_matches(SurgeStrike::preparation, board.tiles[target].unit.has_value())) {
            note_operator(country, "u_cancel_prep_cleared");
            retire_surge(board, *i);
            return;
        }
        const int p_tile = surge_role_tile(view, i->prep);
        const int v_tile = surge_role_tile(view, i->vanguard);
        bool still_feasible = false;
        if (p_tile >= 0 && board.tiles[static_cast<std::size_t>(p_tile)].unit &&
            board.tiles[static_cast<std::size_t>(p_tile)].unit->strength > 0 &&
            board.tiles[static_cast<std::size_t>(p_tile)].unit->morale != -3 &&
            v_tile >= 0 && v_tile == i->approach && board.tiles[static_cast<std::size_t>(v_tile)].unit &&
            !board.tiles[static_cast<std::size_t>(v_tile)].unit->attack_blocked) {
            SurgeIntent check = *i;
            check.prep = 0; // prep has already fired this round; revalidate remaining (vanguard, reserve) legs.
            const auto v_cat = defs.armies.at(board.tiles[static_cast<std::size_t>(v_tile)].unit->definition_index).category;
            if (v_cat == ArmyCategory::cavalry &&
                can_complete_second_echelon_entry(ForecastEntry{view, target}, check, i->approach)) {
                still_feasible = true;
            }
            if (!still_feasible) {
                for (int b : board.grid.neighbors(target)) {
                    if (b < 0 || !mask[static_cast<std::size_t>(b)] || b == v_tile || board.tiles[static_cast<std::size_t>(b)].unit) continue;
                    if (can_complete_second_echelon_entry(ForecastEntry{view, b}, check, target)) {
                        still_feasible = true;
                        break;
                    }
                }
            }
        }
        if (still_feasible) {
            note_operator(country, "u_prep_kept");
            return;
        }
        note_operator(country, "u_cancel_prep_invalidated");
        retire_surge(board, *i);
        return;
    }

    const auto entry = can_complete_second_echelon_entry(SettledEntry{view}, *i, target);
    note_operator(country, entry ? "u_after_attack_open" : "u_after_attack_closed");
    if (surge_role_tile(view, i->vanguard) < 0) {
        note_operator(country, "u_cancel_vanguard_lost");
        retire_surge(board, *i);
    } else if (!surge_defender_matches(SurgeStrike::vanguard, board.tiles[target].unit.has_value())) {
        note_operator(country, "u_cancel_defender_survived");
        retire_surge(board, *i);
    } else {
        const auto dit = nation.theater_directives.find(i->sector);
        const bool v_departed = (dit != nation.theater_directives.end() && dit->second.reserve_departures.contains(i->vanguard));
        if (v_departed && !entry) {
            note_operator(country, "u_cancel_entry_closed");
            retire_surge(board, *i);
        }
    }
}
} // namespace ew4::rules
