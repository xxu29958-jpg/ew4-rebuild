#include "rules/theater_surge_entry.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"

#include <algorithm>
#include <array>

namespace ew4::rules {
namespace {
bool visible(const SurgeBoard& s, int tile) {
    return s.visible.size() == s.board.tiles.size() && tile >= 0 &&
           static_cast<std::size_t>(tile) < s.visible.size() && s.visible[tile] && s.board.tiles[tile].active;
}
bool owns_role(const SurgeBoard& s, const SurgeIntent& i, int tile) {
    if (!visible(s, tile) || !commands_unit(s.board, i.country, tile)) return false;
    const auto& nation = s.board.countries.at(i.country);
    const auto& unit = *s.board.tiles[tile].unit;
    const int home = unit.command_sector >= 0 ? unit.command_sector : site_sector(s.board, tile);
    if (!nation.ai_controlled && s.board.player_sector >= 0 &&
        (i.sector == s.board.player_sector || home == s.board.player_sector || !s.board.delegated_turn)) return false;
    for (const auto& [sector, directive] : nation.theater_directives) {
        if (sector == i.sector && directive.target == i.target && directive.mission == FrontMission::advance) continue;
        if (std::ranges::find(directive.assigned_reserves, unit.identity) != directive.assigned_reserves.end()) return false;
    }
    return unit.strength > 0 && unit.morale != -3;
}
bool may_march(const SurgeBoard& s, int tile) {
    const auto& cell = s.board.tiles[tile];
    const auto& u = *cell.unit;
    const auto& army = s.defs.armies.at(u.definition_index);
    // Transport capability persists on land. The movement query prices any domain change.
    return cell.terrain_id != 1 && u.movement > 0 && u.behavior >= 0 && u.behavior <= 2 &&
           army.movement > 0 && army.category != ArmyCategory::fort && army.category != ArmyCategory::navy &&
           !reserve_ai_garrison(s.board, s.defs, tile, true, s.visible);
}
bool candidate_destination(const MovementSearch& search, int tile) {
    return std::ranges::find(search.destinations, tile) != search.destinations.end();
}
SurgePath physical_path(const SurgeBoard& s, const SurgeIntent& i, int source, int landing,
                        std::span<const MovementOccupancy> overrides) {
    MovementQuery q{s.country, true, -1, s.visible, MovementVisibilityMode::restrict_to_visible, overrides};
    auto reach = query_movement(s.board, s.defs, source, q);
    if (!candidate_destination(reach, landing)) return {reach.capacity_reached ? EntryFailure::capacity : EntryFailure::path};
    auto path = reach.path_to(landing);
    if (path.size() < 2 || path.front() != source || path.back() != landing) return {EntryFailure::path};
    const auto node = std::ranges::find(reach.nodes, landing, &MovementNode::tile);
    return {EntryFailure::none, i.reserve, source, landing, node->remaining, std::move(path)};
}
SurgePath entry(const SurgeBoard& s, const SurgeIntent& i, int landing, std::optional<int> next_v) {
    if (s.country != i.country || s.round != i.round || !s.board.countries.contains(i.country) ||
        !visible(s, i.target) || !visible(s, landing) || !visible(s, i.approach) || !s.board.city_industry ||
        i.sector < 0 || !s.defs.ai_ablation.operator_trial.surge(i.country)) return {EntryFailure::mandate};
    if (!i.reserve || !i.vanguard || i.reserve == i.vanguard || i.prep == i.reserve || i.prep == i.vanguard)
        return {EntryFailure::identity};
    const int v = surge_role_tile(s, i.vanguard), e = surge_role_tile(s, i.reserve);
    if (!owns_role(s, i, v) || !owns_role(s, i, e) || (i.prep && !owns_role(s, i, surge_role_tile(s, i.prep))))
        return {EntryFailure::conflict};
    if (!may_march(s, e)) return {EntryFailure::immobile};
    const auto& target = s.board.tiles[i.target];
    if (!target.construction || target.construction->type != 0 || target.terrain_id == 1 ||
        s.board.tiles[landing].terrain_id == 1 || e == landing || !target.country) return {EntryFailure::target};
    const bool screen = landing != i.target;
    if (screen && s.board.grid.distance(landing, i.target) != 1) return {EntryFailure::target};
    const bool hostile = countries_hostile(s.board, i.country, *target.country);
    if (!next_v) {
        const auto binding = selected_surge(s);
        if (!binding || *binding != i) return {EntryFailure::mandate};
        if (s.board.tiles[i.approach].unit || s.board.tiles[v].terrain_id == 1 ||
            s.board.grid.distance(v, i.target) > 1)
            return {EntryFailure::prerequisite};
        if (screen ? (v != i.target || target.country != i.country) : (!hostile || target.unit))
            return {EntryFailure::prerequisite};
        return physical_path(s, i, e, landing, {});
    }

    const int b = *next_v;
    if (v != i.approach || !visible(s, b) || !target.unit || !hostile ||
        !tile_hostile_to(s.board, s.country, target) || !i.defender || target.unit->identity != i.defender ||
        !may_march(s, v) || b == v) return {EntryFailure::prerequisite};
    if (i.prep) {
        const int p = surge_role_tile(s, i.prep);
        if (!attack_range_allows(s.board, s.defs, p, p, i.target)) return {EntryFailure::prerequisite};
    }
    const bool takes_city = b == i.target;
    if (screen != takes_city || landing == b || s.board.tiles[b].terrain_id == 1 ||
        !attack_range_allows(s.board, s.defs, v, takes_city ? v : b, i.target))
        return {EntryFailure::prerequisite};
    MovementQuery march{s.country, true, -1, s.visible};
    std::array<MovementOccupancy, 3> changed{{{i.target, {}}, {v, {}}, {b, s.country}}};
    if (takes_city) {
        if (s.defs.armies.at(s.board.tiles[v].unit->definition_index).category != ArmyCategory::cavalry)
            return {EntryFailure::prerequisite};
        changed[0] = {v, {}};
        changed[1] = {i.target, {}};
        march.occupancy = std::span(changed).subspan(1, 1);
    }
    const auto available = query_movement(s.board, s.defs, v, march);
    if (!candidate_destination(available, b) || available.path_to(b).size() < 2) return {EntryFailure::prerequisite};
    if (takes_city) {
        // The vanguard now occupies T. Its former tile alone has become empty.
        changed[1] = {b, s.country};
        return physical_path(s, i, e, landing, std::span(changed).first(2));
    }
    return physical_path(s, i, e, landing, changed);
}
} // namespace

int surge_role_tile(const SurgeBoard& s, std::uint64_t id) {
    if (!id || !s.board.countries.contains(s.country)) return -1;
    auto match = [&](int tile) {
        if (!visible(s, tile)) return false;
        const auto& cell = s.board.tiles[tile];
        return cell.force_country() == s.country && cell.unit && cell.unit->identity == id;
    };
    for (int tile : s.board.countries.at(s.country).territory_order) if (match(tile)) return tile;
    for (int tile : s.board.guest_tiles) if (match(tile)) return tile;
    return -1;
}

std::optional<SurgeIntent> selected_surge(const SurgeBoard& s) {
    if (!s.board.countries.contains(s.country)) return {};
    const auto& nation = s.board.countries.at(s.country);
    const auto& front = nation.front;
    const auto it = nation.theater_directives.find(front.sector);
    if (!front.reserve_unit || front.reserve_city != front.target || front.mission != FrontMission::advance ||
        front.reviewed_round != s.round || it == nation.theater_directives.end()) return {};
    const auto& d = it->second;
    if (d.target != front.target || d.reviewed_round != s.round || d.mission != FrontMission::advance ||
        (d.assigned_reserves.size() != 2 && d.assigned_reserves.size() != 3) ||
        d.assigned_reserves[1] != front.reserve_unit || d.reserve_departures.contains(front.reserve_unit)) return {};
    SurgeIntent i{s.country, s.round, d.sector, d.target, -1, 0, d.assigned_reserves[0], front.reserve_unit};
    if (d.assigned_reserves.size() == 3) i.prep = d.assigned_reserves[2];
    const auto moved = d.reserve_departures.find(i.vanguard);
    i.approach = moved != d.reserve_departures.end() ? moved->second : surge_role_tile(s, i.vanguard);
    for (const auto& [identity, contact] : nation.observed_contacts)
        if (contact.last_tile == i.target && contact.seen_round == i.round) {
            if (i.defender) return {};
            i.defender = identity;
        }
    return i;
}

ConditionalEntry can_complete_second_echelon_entry(const ForecastEntry& f, const SurgeIntent& i, int landing) {
    auto path = entry(f.view, i, landing, f.vanguard_landing);
    const int eta = path ? 1 : 0;
    return {std::move(path), eta};
}
VerifiedEntry can_complete_second_echelon_entry(const SettledEntry& s, const SurgeIntent& i, int landing) {
    return {entry(s.view, i, landing, std::nullopt)};
}
} // namespace ew4::rules
