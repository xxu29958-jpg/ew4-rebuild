#include "rules/decision_observer.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/trade.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>

namespace ew4::rules {

// Only the extra income attributable to this garrison belongs to its placement decision.
int garrison_income(const CombatTileSnapshot& tile, const CombatUnitSnapshot& unit,
                    const CombatCountrySnapshot& country, const CombatDefinitions& definitions) {
    if (!tile.construction || !unit.commander) return 0;
    auto empty = tile;
    empty.unit.reset();
    const auto base = tile_income(empty, definitions);
    empty.unit = unit;
    const auto staffed = tile_income(empty, definitions);
    const int money = staffed.money - base.money;
    const int industry = staffed.industry - base.industry;
    const int food = staffed.food - base.food;
    return static_cast<int>((money + industry) * country.income_multiplier) +
           food * (country.morale_pressure > 0 ? 2 : 1);
}

int objective_value(const CombatTileSnapshot& tile) {
    if (battle_objective_markers(tile).area) return 190;
    if (tile.construction && tile.construction->capital_id >= 0) return 125;
    return 0;
}

namespace {
bool enemy_can_enter(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile,
                     std::span<const std::uint8_t> visible) {
    const auto& stronghold = position.tiles.at(tile);
    if (!stronghold.country) return false;
    const int owner_country = *stronghold.country;
    const auto neighbors = position.grid.neighbors(tile);
    for (int edge = 0; edge < 6; ++edge) {
        if (neighbors[edge] < 0) continue;
        if (position.city_industry && !is_tile_directly_visible(position, visible, neighbors[edge])) continue;
        const auto& neighbor = position.tiles[neighbors[edge]];
        if (!neighbor.unit || !neighbor.country || !countries_hostile(position, owner_country, *neighbor.force_country())) continue;
        const auto& unit = *neighbor.unit;
        const auto type = definitions.armies.at(unit.definition_index).category;
        if (type == ArmyCategory::fort) continue;
        // Test entry after our garrison leaves. A ship offshore cannot occupy an inland objective.
        if (movement_entry_cost(position, definitions, tile, edge, type, unit.transported, false,
                                {*neighbor.force_country(), false, -1}) >= 0) return true;
    }
    return false;
}
} // namespace

bool city_entry_threatened(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile,
                           std::span<const std::uint8_t> visible) {
    return enemy_can_enter(position, definitions, tile, visible);
}

namespace {
// Only the middle test depends on having a unit in the site. When a
// rotation relies on the same anonymous appraisal on the following tick,
// check its independent triggers with the current authorised information.
int site_threat(const CombatSnapshot& position, const CombatDefinitions& definitions, int observer, int tile,
                bool world_front, std::span<const std::uint8_t> visible, bool include_holder) {
    const auto& site = position.tiles.at(tile);
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    const bool own_view = CandidateDecision::active(observer);
    const int perspective = own_view ? observer : site.country.value_or(-1);
    if (position.city_industry && vis.empty() && position.countries.contains(perspective)) {
        local_vis = compute_theater_visibility(position, definitions, perspective);
        vis = local_vis;
    }
    const int value = objective_value(site);
    if (value) return enemy_can_enter(position, definitions, tile, vis) ? value : 0;
    const bool holder_is_non_artillery =
        site.unit && definitions.armies.at(site.unit->definition_index).category != ArmyCategory::artillery;
    const bool key_city_or_port = site.construction &&
        (site.construction->type == 3 || (site.construction->type == 0 && site.construction->level >= 3));
    if (include_holder && holder_is_non_artillery && key_city_or_port && position.city_industry && position.dynamic_battlefield &&
        site.country && enemy_can_enter(position, definitions, tile, vis)) {
        const int owner = *site.country;
        int own_mobile_units = 0, own_near_str = 0, foe_near_str = 0;
        const int w = position.grid.width, h = position.grid.height;
        const int tx = tile % w, ty = tile / w;
        for (int row = std::max(0, ty - 2); row <= std::min(h - 1, ty + 2); ++row) {
            for (int dc = -3; dc <= 3; ++dc) {
                const int raw_col = tx + dc;
                if (!position.grid.wrap_east_west && (raw_col < 0 || raw_col >= w)) continue;
                const int col = ((raw_col % w) + w) % w;
                const int nid = row * w + col;
                if (position.grid.distance(tile, nid) > 2) continue;
                if (!is_tile_directly_visible(position, vis, nid)) continue;
                const auto& nt = position.tiles[nid];
                if (!nt.unit || !nt.force_country()) continue;
                const auto& n_army = definitions.armies.at(nt.unit->definition_index);
                if (n_army.category == ArmyCategory::fort) continue;
                if (*nt.force_country() == owner) {
                    if (nt.terrain_id != 1 && n_army.category != ArmyCategory::navy) {
                        ++own_mobile_units;
                        own_near_str += nt.unit->strength;
                    }
                } else if (countries_hostile(position, owner, *nt.force_country())) {
                    foe_near_str += nt.unit->strength;
                }
            }
        }
        if (own_mobile_units <= 1 || foe_near_str >= own_near_str) {
            return 52 + 10 * site.construction->level + (site.construction->type == 3 ? 12 : 0);
        }
    }
    // Access grants the guest a posting, not the host's treasury, upkeep or market network.
    if (!world_front || !site.country || (own_view && site.country != observer) ||
        !market_available(position,*site.country,tile,2) ||
        !enemy_can_enter(position, definitions, tile, vis)) return 0;
    const int country = *site.country;
    const auto& nation = position.countries.at(country);
    const int upkeep = country_food_consumption(position,definitions,country);
    // A stocked army can release the garrison for its normal four-turn operation.
    if (nation.resources.food >= 4LL*upkeep || country_income(position,definitions,country).food >= upkeep) return 0;
    for (int other : nation.territory_order)
        if (other != tile && market_available(position,country,other,2)) return 0;
    // Losing the sole place to import grain would expose the whole field army.
    return 125;
}

// A possible replacement must be available under the orders already
// issued. A general sector posting is not an exclusive claim. Releasing
// or reassigning the formation changes the answer on the next query.
bool available_to_cover(const CombatSnapshot& board, const CombatDefinitions& defs,
                        int country, int source, int target) {
    const auto& unit = *board.tiles[source].unit;
    if (!unit.identity) return true;
    const auto& nation = board.countries.at(country);
    for (const auto& [area, duty] : nation.theater_directives) {
        (void)area;
        if (duty.mission == FrontMission::defend && duty.target == target) continue;
        if (has_tactical_reserve_assignment(board, defs, country, source, &duty)) return false;
    }
    const auto& front = nation.front;
    if (front.mission == FrontMission::advance && front.target >= 0 &&
        (unit.identity == front.expedition_ship || unit.identity == front.expedition_transport)) return false;
    return unit.identity != front.reserve_unit || front.reserve_city < 0 || front.reserve_city == target;
}
} // namespace

int threatened_objective(const CombatSnapshot& position, const CombatDefinitions& definitions, int observer, int tile,
                         bool world_front, std::span<const std::uint8_t> visible) {
    return site_threat(position, definitions, observer, tile, world_front, visible, true);
}

CityGuard assign_city_guard(const CombatSnapshot& position, const CombatDefinitions& definitions,
                            int country, int target, bool must_arrive_now, std::uint64_t assigned_reserve,
                            std::span<const std::uint8_t> visible) {
    const auto& city = position.tiles.at(target);
    CityGuard guard;
    if (city.country != country || !city.construction || city.terrain_id == 1) return guard;
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty() && position.countries.contains(country)) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    if (city.unit && city.force_country() == country) guard.holder = target;
    const bool immediate = must_arrive_now && CandidateDecision::active(country);
    if (immediate && city.unit && !commands_unit(position, country, target)) return guard;
    int best = 0;
    for (int tile : formation_tiles(position, country)) {
        const auto& site = position.tiles[tile];
        if (tile == target || !site.unit || site.terrain_id == 1 ||
            (must_arrive_now && !commands_unit(position, country, tile))) continue;
        const auto& unit = *site.unit;
        if (assigned_reserve && assigned_reserve != unit.identity) continue;
        const auto category = definitions.armies.at(unit.definition_index).category;
        const int distance = position.grid.distance(tile,target);
        if (distance > 12 || category == ArmyCategory::fort || category == ArmyCategory::navy ||
            std::int64_t{unit.strength} * 2 < unit.maximum_strength || reserve_ai_garrison(position,definitions,tile,true,vis)) continue;
        // A depleted or immobile occupying unit can still receive relief. Prefer a healthy,
        // nearby field unit. Its task persists even after it spends its movement this turn.
        const int priority = 100 - 6*distance + static_cast<int>(std::int64_t{20}*unit.strength/std::max(1,unit.maximum_strength));
        if (priority <= best) continue;
        if (must_arrive_now) {
            if (unit.movement <= 0 || unit.morale == -3 || unit.behavior < 0 || unit.behavior > 2 ||
                (city.unit && unit.strength <= city.unit->strength)) continue;
            if (immediate && !available_to_cover(position, definitions, country, tile, target)) continue;
            // Check an actual stopping place in the conditional vacancy.
            // Friendly traffic through it alone is not a certificate of entry.
            const MovementOccupancy vacancy{target, std::nullopt};
            MovementQuery query{country,true,-1,vis,MovementVisibilityMode::restrict_to_visible};
            if (immediate && city.unit) query.occupancy = std::span(&vacancy,1);
            const auto reach = query_movement(position,definitions,tile,query);
            if (immediate) {
                if (std::find(reach.destinations.begin(), reach.destinations.end(), target) == reach.destinations.end())
                    continue;
            } else if (reach.path_to(target).empty()) continue;
        }
        best = priority;
        guard.relief = tile;
    }
    return guard;
}

std::optional<AiPlan> relieve_besieged_city(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                           int country, int city, AiSearchBounds bounds, std::uint64_t assigned_reserve,
                                           std::span<const std::uint8_t> visible) {
    const auto& stronghold = position.tiles.at(city);
    if (stronghold.country != country || stronghold.guest_country || !stronghold.construction) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty() && position.countries.contains(country)) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    const auto& holder = stronghold.unit;
    // Regular 1805 garrisons have a standing hold order (3). The theater may
    // rotate one out after heavy losses. Timed scenario orders stay in force.
    if (holder && (std::int64_t{holder->strength} * 100 > std::int64_t{holder->maximum_strength} * 35 ||
                   holder->movement <= 0 || holder->morale == -3 || holder->behavior < 0 || holder->behavior > 3 ||
                   holder->behavior_round > 0 ||
                   definitions.armies.at(holder->definition_index).category == ArmyCategory::fort)) return {};
    const bool coord_pre_oep_relief =
        definitions.ai_ablation.operator_trial.coord_pre_oep_non_emerg_relief(country);
    const bool non_farm_land = stronghold.terrain_id != 1 && stronghold.construction->type != 4;
    // The automatic rotation pre-empts ordinary planning. An anonymous
    // call cannot rely on a trigger that its own first step removes.
    // Named calls use their own re-entry rule. The planner still checks
    // every assignment, including after an interruption or a cold load.
    const bool needs_vacancy = holder && CandidateDecision::active(country);
    const bool threatened =
        (assigned_reserve || (coord_pre_oep_relief && non_farm_land))
            ? enemy_can_enter(position,definitions,city,vis)
            : site_threat(position,definitions,country,city,true,vis,!needs_vacancy) > 0;
    if (!threatened) return {};
    const auto guard = assign_city_guard(position,definitions,country,city,true,assigned_reserve,vis);
    if (guard.relief < 0) return {};
    if (!holder) {
        if (decision_observer) decision_observer->relief_moves(std::span(&city,1));
        return AiPlan{-1,guard.relief,city,-1,AiPlanKind::move_or_wait};
    }

    const auto retreat = query_movement(position,definitions,city,{country,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
    const int siege_pressure = ai_nearby_threat(position,definitions,city,bounds,vis);
    int best = 0;
    int shelter = -1;
    std::vector<int> eligible_shelters;
    for (int tile : retreat.destinations) {
        const auto& site = position.tiles[tile];
        if (site.country != country || site.terrain_id == 1 || site.fire > 0) continue;
        const int pressure = ai_nearby_threat(position,definitions,tile,bounds,vis);
        if (pressure >= siege_pressure) continue;
        const bool denied = position.city_industry && CandidateDecision::active(country) &&
            (position.countries.at(country).morale_pressure ||
             !resting_for_recovery(holder->fort_cooldown, holder->attack_blocked, holder->recovery_requested));
        const int recovery = denied ? 0 : std::min(holder->maximum_strength - holder->strength,
                                                   station_supply(position, site, definitions));
        const int value = siege_pressure - pressure + 2 * recovery;
        if (decision_observer && value > 0) eligible_shelters.push_back(tile);
        if (value > best) {
            best = value;
            shelter = tile;
        }
    }
    if (shelter < 0) return {};
    if (decision_observer) decision_observer->relief_moves(eligible_shelters);
    return AiPlan{-1,city,shelter,-1,AiPlanKind::move_or_wait};
}

bool reserve_ai_garrison(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile,
                         bool world_front, std::span<const std::uint8_t> visible) {
    const auto& origin = position.tiles.at(tile);
    const auto& unit = origin.unit;
    if (!unit) return false;
    const int observer = origin.force_country().value_or(-1);
    if (unit->behavior == 3 || threatened_objective(position, definitions, observer, tile, world_front, visible) > 0)
        return true;
    if (origin.guest_country) return false; // Visiting commanders cannot boost host income.
    return origin.country && unit->commander && commander_income_multiplier(*unit, definitions) > 1 &&
           garrison_income(origin, *unit, position.countries.at(*origin.country), definitions) > 0;
}

} // namespace ew4::rules
