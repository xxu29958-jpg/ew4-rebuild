#include "rules/theater_joint_internal.hpp"
#include "rules/attack_targets.hpp"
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
        if (lead->mission != FrontMission::advance || t < 0 || !view.visible[t] ||
            !board.tiles[t].construction || board.tiles[t].construction->type != 0 ||
            !board.tiles[t].unit || !tile_hostile_to(board, view.country, board.tiles[t]) ||
            board.tiles[t].terrain_id == 1) continue;
        const auto& existing = nation.theater_directives;
        auto available = [&](const ReserveUnit& x) {
            if (bound_elsewhere(base, lead->sector, x.identity)) return false;
            for (const auto& [sec, d] : existing) {
                if (std::ranges::find(d.assigned_reserves, x.identity) != d.assigned_reserves.end() &&
                    (sec != lead->sector || d.target != t || d.mission != lead->mission ||
                     d.reserve_departures.contains(x.identity))) return false;
            }
            return x.identity != nation.front.expedition_ship && x.identity != nation.front.expedition_transport;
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
                        attack_range_allows(board, view.defs, p.tile, p.tile, t)) { i.prep = p.identity; break; }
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
                    d.assigned_reserves = {i.vanguard, i.reserve};
                    if (i.prep) d.assigned_reserves.push_back(i.prep);
                    d.committed_round = view.round;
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
    return {};
}
} // namespace ew4::rules::theater_joint_detail
