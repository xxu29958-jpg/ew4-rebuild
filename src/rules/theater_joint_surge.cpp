#include "rules/theater_joint_internal.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"
#include "rules/theater_surge_entry.hpp"
#include "rules/decision_observer.hpp"

namespace ew4::rules::theater_joint_detail {
namespace {
bool bound_elsewhere(const JointCandidate& base, int sector, std::uint64_t id) {
    for (const auto& d : base.directives) {
        if (d.sector != sector && std::ranges::find(d.assigned_reserves, id) != d.assigned_reserves.end()) return true;
    }
    return false;
}

bool is_vis_hostile_occupied_land_city(const SurgeBoard& view, int t) {
    const auto& board = view.board;
    if (t < 0 || static_cast<std::size_t>(t) >= view.visible.size() || !view.visible[static_cast<std::size_t>(t)]) {
        return false;
    }
    const auto& cell = board.tiles[static_cast<std::size_t>(t)];
    return cell.active && cell.construction && cell.construction->type == 0 && cell.terrain_id != 1 &&
           cell.unit.has_value() && tile_hostile_to(board, view.country, cell);
}

// In-place fire alone cannot qualify a formation for an off-tile reserve order.
// Skip an ineligible optional role before it can suppress a legal pair.
bool can_prepare(const SurgeBoard& view, int source, int target) {
    return attack_range_allows(view.board, view.defs, source, source, target) &&
           !reserve_assignment_error(view.board, view.defs, view.country, source, target);
}

// Fresh roles have not departed. Renewal of an ordinary directive still
// keeps its own departure history, even if U also reaches the shortlist.
void assign_surge(TheaterDirective& d, const SurgeIntent& i) {
    d.assigned_reserves = {i.vanguard, i.reserve};
    if (i.prep) d.assigned_reserves.push_back(i.prep);
    d.reserve_departures.clear();
    d.committed_round = i.round;
}

} // namespace

bool surge_role_available(const CombatCountrySnapshot& nation, int sector, int target, std::uint64_t id) {
    if (!id || id == nation.front.expedition_ship || id == nation.front.expedition_transport) return false;
    for (const auto& [sec, d] : nation.theater_directives) {
        if (std::ranges::find(d.assigned_reserves, id) != d.assigned_reserves.end() &&
            (sec != sector || d.target != target || d.mission != FrontMission::advance ||
             d.reserve_departures.contains(id))) {
            return false;
        }
    }
    return true;
}

std::optional<JointCandidate> propose_joint_surge(const SurgeBoard& view, const std::vector<JointCandidate>& ordinary,
                                                 const std::vector<ReserveUnit>& pool) {
    const auto& board = view.board;
    note_operator(view.country, "u_considered");
    // Only the lead directive has a v28 national city/reserve binding. Keep the full ordinary COA intact.
    const auto& nation = board.countries.at(view.country);
    int attempts = 0;
    for (const auto& base : ordinary) {
        if (!base.feasible || base.directives.empty()) continue;
        const auto lead = std::ranges::max_element(base.directives, {}, &TheaterDirective::priority);
        const int t = lead->target;
        if (lead->mission != FrontMission::advance || !is_vis_hostile_occupied_land_city(view, t)) continue;
        auto available = [&](const ReserveUnit& x) {
            if (bound_elsewhere(base, lead->sector, x.identity)) return false;
            return surge_role_available(nation, lead->sector, t, x.identity);
        };
        for (const auto& v : pool) {
            if (v.category != ArmyCategory::infantry && v.category != ArmyCategory::cavalry) continue;
            if (board.grid.distance(v.tile, t) != 1 || !available(v)) continue;
            for (const auto& e : pool) {
                if (e.identity == v.identity || e.category == ArmyCategory::navy ||
                    std::int64_t{board.grid.distance(e.tile, t)} > std::int64_t{board.tiles[e.tile].unit->movement} + 1 ||
                    !available(e)) continue;
                SurgeIntent i{view.country, view.round, lead->sector, t, v.tile, board.tiles[t].unit->identity,
                              v.identity, e.identity};
                for (const auto& p : pool) {
                    if (p.identity != e.identity && p.category == ArmyCategory::artillery && available(p) &&
                        can_prepare(view, p.tile, t)) { i.prep = p.identity; break; }
                }
                auto try_opening = [&](int b, int landing) -> std::optional<JointCandidate> {
                    if (++attempts > 24) return {};
                    auto proof = can_complete_second_echelon_entry(ForecastEntry{view, b}, i, landing);
                    if (!proof && i.prep) {
                        auto without = i;
                        without.prep = 0;
                        proof = can_complete_second_echelon_entry(ForecastEntry{view, b}, without, landing);
                        if (proof) i = without;
                    }
                    if (!proof) return {};
                    JointCandidate c = base;
                    auto& d = c.directives[static_cast<std::size_t>(lead - base.directives.begin())];
                    // One ordered assignment per real formation. Both deployment and opportunity cost
                    // flow through the normal forward model. No conditional kill or city credit.
                    assign_surge(d, i);
                    c.surge = i;
                    c.label = "second_echelon_surge";
                    note_operator(view.country, "u_forecast");
                    return c;
                };
                if (v.category == ArmyCategory::cavalry) {
                    if (auto c = try_opening(t, v.tile)) return c;
                }
                for (int b : board.grid.neighbors(t)) {
                    if (b < 0 || !view.visible[b] || b == v.tile || board.tiles[b].unit) continue;
                    if (auto c = try_opening(b, t)) return c;
                    if (attempts >= 24) return {};
                }
            }
        }
    }

    // Step 3 (opt-in toggle): single coherent expansion relaxing main-attack-only (`lead->target` only)
    // to any fog-visible hostile occupied land city adjacent to an eligible vanguard in an AI-actionable sector,
    // without modifying any ordinary shortlisted candidate, changing weights, or accessing hidden state.
    if (!view.defs.ai_ablation.operator_trial.surge_expand(view.country) || attempts >= 24) return {};

    const bool protect_human = !nation.ai_controlled && board.player_sector >= 0;
    std::set<int> actionable_sectors;
    for (const auto& base : ordinary) {
        if (!base.feasible) continue;
        for (const auto& d : base.directives) {
            if (!protect_human || d.sector != board.player_sector) actionable_sectors.insert(d.sector);
        }
    }
    if (actionable_sectors.empty()) return {};

    struct TargetCand {
        int score = 0;
        int tile = -1;
        int sector = -1;
    };
    std::vector<TargetCand> targets;
    std::set<int> seen_targets;
    for (const auto& v : pool) {
        if (v.category != ArmyCategory::infantry && v.category != ArmyCategory::cavalry) continue;
        if (v.identity == nation.front.expedition_ship || v.identity == nation.front.expedition_transport) continue;
        const auto& vcell = board.tiles[static_cast<std::size_t>(v.tile)];
        if (!vcell.unit || vcell.unit->movement <= 0 || vcell.unit->attack_blocked || vcell.unit->morale == -3) continue;
        for (int t : board.grid.neighbors(v.tile)) {
            if (!seen_targets.insert(t).second) continue;
            if (!is_vis_hostile_occupied_land_city(view, t)) continue;
            const int sec = site_sector(board, t);
            if (sec < 0 || !actionable_sectors.contains(sec)) continue;
            if (protect_human && sec == board.player_sector) continue;
            // Rank purely by fog-visible public ripeness (site value, lower visible defender HP, objective/capital).
            const auto& tcell = board.tiles[static_cast<std::size_t>(t)];
            const int vis_hp = tcell.unit->strength;
            const int sval = (tcell.construction->capital_id >= 0 ? 180 : 0) +
                             (tcell.objective == 1 ? 140 : 0) + tcell.construction->level * 30;
            const int ripe = sval * 2 - vis_hp;
            targets.push_back({ripe, t, sec});
        }
    }
    std::sort(targets.begin(), targets.end(), [](const TargetCand& a, const TargetCand& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.tile < b.tile;
    });

    for (const auto& tc : targets) {
        if (attempts >= 24) break;
        const int t = tc.tile;
        const int sec = tc.sector;
        // Select a compatible feasible ordinary base without mutating `ordinary` (prefer one already advancing on `t`).
        const JointCandidate* chosen_base = nullptr;
        for (const auto& base : ordinary) {
            if (!base.feasible || base.directives.empty()) continue;
            for (const auto& d : base.directives) {
                if (d.sector == sec) {
                    if (!chosen_base) chosen_base = &base;
                    if (d.mission == FrontMission::advance && d.target == t) {
                        chosen_base = &base;
                        break;
                    }
                }
            }
        }
        if (!chosen_base) continue;

        auto available_exp = [&](const ReserveUnit& x) {
            return surge_role_available(nation, sec, t, x.identity);
        };

        for (const auto& v : pool) {
            if (attempts >= 24) break;
            if (v.category != ArmyCategory::infantry && v.category != ArmyCategory::cavalry) continue;
            if (board.grid.distance(v.tile, t) != 1 || !available_exp(v)) continue;
            const auto& vcell = board.tiles[static_cast<std::size_t>(v.tile)];
            if (!vcell.unit || vcell.unit->movement <= 0 || vcell.unit->attack_blocked || vcell.unit->morale == -3) continue;
            for (const auto& e : pool) {
                if (attempts >= 24) break;
                if (e.identity == v.identity || e.category == ArmyCategory::navy ||
                    std::int64_t{board.grid.distance(e.tile, t)} >
                        std::int64_t{board.tiles[static_cast<std::size_t>(e.tile)].unit->movement} + 1 ||
                    !available_exp(e)) continue;
                const auto& ecell = board.tiles[static_cast<std::size_t>(e.tile)];
                if (!ecell.unit || ecell.unit->movement <= 0 || ecell.unit->morale == -3) continue;
                SurgeIntent i{view.country, view.round, sec, t, v.tile,
                              board.tiles[static_cast<std::size_t>(t)].unit->identity, v.identity, e.identity};
                for (const auto& p : pool) {
                    if (p.identity != e.identity && p.identity != v.identity &&
                        p.category == ArmyCategory::artillery && available_exp(p) &&
                        can_prepare(view, p.tile, t)) {
                        i.prep = p.identity;
                        break;
                    }
                }
                auto try_opening_exp = [&](int b, int landing) -> std::optional<JointCandidate> {
                    if (++attempts > 24) return {};
                    auto proof = can_complete_second_echelon_entry(ForecastEntry{view, b}, i, landing);
                    if (!proof && i.prep) {
                        auto without = i;
                        without.prep = 0;
                        proof = can_complete_second_echelon_entry(ForecastEntry{view, b}, without, landing);
                        if (proof) i = without;
                    }
                    if (!proof) return {};
                    JointCandidate c = *chosen_base;
                    // Remove surge roles from any other sector's tentative reserve list on the copy `c`.
                    int max_other_prio = 0;
                    TheaterDirective* target_dir = nullptr;
                    for (auto& d : c.directives) {
                        if (d.sector == sec) {
                            target_dir = &d;
                        } else {
                            for (auto id : {i.vanguard, i.reserve, i.prep}) {
                                if (!id) continue;
                                std::erase(d.assigned_reserves, id);
                                d.reserve_departures.erase(id);
                            }
                            max_other_prio = std::max(max_other_prio, d.priority);
                        }
                    }
                    if (!target_dir) return {};
                    target_dir->mission = FrontMission::advance;
                    target_dir->target = t;
                    assign_surge(*target_dir, i);
                    if (target_dir->priority <= max_other_prio) {
                        target_dir->priority = max_other_prio + 1;
                    }
                    c.surge = i;
                    c.label = "second_echelon_surge_exp";
                    note_operator(view.country, "u_forecast");
                    return c;
                };
                if (v.category == ArmyCategory::cavalry) {
                    if (auto c = try_opening_exp(t, v.tile)) return c;
                }
                for (int b : board.grid.neighbors(t)) {
                    if (b < 0 || static_cast<std::size_t>(b) >= view.visible.size() ||
                        !view.visible[static_cast<std::size_t>(b)] || b == v.tile ||
                        board.tiles[static_cast<std::size_t>(b)].unit) continue;
                    if (auto c = try_opening_exp(b, t)) return c;
                    if (attempts >= 24) return {};
                }
            }
        }
    }
    return {};
}
} // namespace ew4::rules::theater_joint_detail
