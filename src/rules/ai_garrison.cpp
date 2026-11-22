#include "rules/ai_garrison.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_combat_forecast.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include "rules/trade.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <tuple>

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
bool enemy_can_enter(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile) {
    const auto& stronghold = position.tiles.at(tile);
    if (!stronghold.country) return false;
    const int group = group_of(position, stronghold);
    const auto neighbors = position.grid.neighbors(tile);
    for (int edge = 0; edge < 6; ++edge) {
        if (neighbors[edge] < 0) continue;
        const auto& neighbor = position.tiles[neighbors[edge]];
        if (!neighbor.unit || !hostile(group, group_of(position, neighbor))) continue;
        const auto& unit = *neighbor.unit;
        const auto type = definitions.armies.at(unit.definition_index).category;
        if (type == ArmyCategory::fort) continue;
        // Test entry after our garrison leaves. A ship offshore cannot occupy an inland objective.
        if (movement_entry_cost(position, definitions, tile, edge, type, unit.transported, false,
                                {*neighbor.country, false, -1}) >= 0) return true;
    }
    return false;
}
} // namespace

int threatened_objective(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile, bool world_front) {
    const auto& site = position.tiles.at(tile);
    const int value = objective_value(site);
    if (value) return enemy_can_enter(position,definitions,tile) ? value : 0;
    if (!world_front || !site.country || !market_available(position,*site.country,tile,2) ||
        !enemy_can_enter(position,definitions,tile)) return 0;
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

CityGuard assign_city_guard(const CombatSnapshot& position, const CombatDefinitions& definitions,
                            int country, int target, bool must_arrive_now, std::uint64_t assigned_reserve) {
    const auto& city = position.tiles.at(target);
    CityGuard guard;
    if (city.country != country || !city.construction || city.terrain_id == 1) return guard;
    if (city.unit) guard.holder = target;
    int best = 0;
    for (int tile : position.countries.at(country).territory_order) {
        const auto& site = position.tiles[tile];
        if (tile == target || !site.unit || site.terrain_id == 1) continue;
        const auto& unit = *site.unit;
        if (assigned_reserve && assigned_reserve != unit.identity) continue;
        const auto category = definitions.armies.at(unit.definition_index).category;
        const int distance = position.grid.distance(tile,target);
        if (distance > 12 || category == ArmyCategory::fort || category == ArmyCategory::navy ||
            std::int64_t{unit.strength} * 2 < unit.maximum_strength || reserve_ai_garrison(position,definitions,tile,true)) continue;
        // A depleted or immobile occupying unit can still receive relief. Prefer a healthy,
        // nearby field unit. Its task persists even after it spends its movement this turn.
        const int priority = 100 - 6*distance + static_cast<int>(std::int64_t{20}*unit.strength/std::max(1,unit.maximum_strength));
        if (priority <= best) continue;
        if (must_arrive_now) {
            if (unit.movement <= 0 || unit.morale == -3 || unit.behavior < 0 || unit.behavior > 2 ||
                (city.unit && unit.strength <= city.unit->strength)) continue;
            // Friendly occupied cells can be traversed. The city becomes a legal destination
            // once the holder leaves; the next command checks the resulting board again.
            if (query_movement(position,definitions,tile,{country,true,-1}).path_to(target).empty()) continue;
        }
        best = priority;
        guard.relief = tile;
    }
    return guard;
}

static int relief_shelter(const CombatSnapshot& position, const CombatDefinitions& definitions,
                          int country, int city, AiSearchBounds bounds) {
    const auto& holder = *position.tiles[city].unit;
    const auto retreat = query_movement(position,definitions,city,{country,true,-1});
    const int siege_pressure = ai_nearby_threat(position,definitions,city,bounds);
    int best = 0;
    int shelter = -1;
    for (int tile : retreat.destinations) {
        const auto& site = position.tiles[tile];
        if (site.country != country || site.terrain_id == 1 || site.fire > 0) continue;
        const int pressure = ai_nearby_threat(position,definitions,tile,bounds);
        if (pressure >= siege_pressure) continue;
        const int recovery = std::min(holder.maximum_strength-holder.strength,construction_supply(site,definitions));
        const int value = siege_pressure - pressure + 2 * recovery;
        if (value > best) {
            best = value;
            shelter = tile;
        }
    }
    return shelter;
}

std::optional<AiPlan> relieve_besieged_city(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                           int country, int city, AiSearchBounds bounds, std::uint64_t assigned_reserve) {
    const auto& stronghold = position.tiles.at(city);
    if (stronghold.country != country || !stronghold.construction) return {};
    const auto& holder = stronghold.unit;
    // Regular 1805 garrisons have a standing hold order (3). The theater may
    // rotate one out after heavy losses. Timed scenario orders stay in force.
    if (holder && (std::int64_t{holder->strength} * 100 > std::int64_t{holder->maximum_strength} * 35 ||
                   holder->movement <= 0 || holder->morale == -3 || holder->behavior < 0 || holder->behavior > 3 ||
                   holder->behavior_round > 0 ||
                   definitions.armies.at(holder->definition_index).category == ArmyCategory::fort)) return {};
    const bool threatened = assigned_reserve ? enemy_can_enter(position,definitions,city)
                                             : threatened_objective(position,definitions,city,true) > 0;
    if (!threatened) return {};
    const auto guard = assign_city_guard(position,definitions,country,city,true,assigned_reserve);
    if (guard.relief < 0) return {};
    if (!holder) return AiPlan{-1,guard.relief,city,-1,AiPlanKind::move_or_wait};

    const int shelter = relief_shelter(position,definitions,country,city,bounds);
    if (shelter < 0) return {};
    return AiPlan{-1,city,shelter,-1,AiPlanKind::move_or_wait};
}

std::optional<AiPlan> mobilize_city_guard(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                         int country, int city, AiSearchBounds bounds) {
    const auto& town = position.tiles.at(city);
    if (!town.construction || town.construction->type != 0 || town.country != country ||
        !enemy_can_enter(position,definitions,city)) return {};
    const auto& holder = town.unit;
    if (holder && (holder->movement <= 0 || holder->behavior < 0 || holder->behavior > 3 ||
                   holder->behavior_round > 0 || holder->morale == -3 ||
                   definitions.armies.at(holder->definition_index).category == ArmyCategory::fort)) return {};

    // Model the next enemy response from its existing firing positions. An enemy that
    // already fired this turn can attack again after refresh. A cooling fort cannot.
    std::vector<int> enemies;
    const auto group = position.countries.at(country).relationship_group;
    for (const auto& [seat,nation] : position.countries) {
        if (!hostile(group,nation.relationship_group)) continue;
        for (int id : nation.territory_order) {
            const auto& enemy = position.tiles[id].unit;
            if (!enemy || enemy->morale == -3 || enemy->fort_cooldown > 1) continue;
            const auto& army = definitions.armies.at(enemy->definition_index);
            const int range = position.grid.distance(city,id);
            if (range >= army.minimum_range && range <= army.maximum_range) enemies.push_back(id);
        }
    }
    if (enemies.empty()) return {};
    const int incumbent = garrison_survival_percent(position,definitions,city,enemies);
    if (incumbent >= 50) return {};
    const int shelter = holder ? relief_shelter(position,definitions,country,city,bounds) : -1;
    if (holder && shelter < 0) return {};

    // Price newly mustered units by actually recruiting on the prospective vacant
    // city. A field formation that can reach it competes for the same post for free.
    auto vacancy = position;
    if (holder) std::swap(vacancy.tiles[city].unit,vacancy.tiles[shelter].unit);
    const auto relief = assign_city_guard(position,definitions,country,city,true);
    int best = incumbent;
    std::optional<AiPlan> plan;
    if (relief.relief >= 0) {
        auto& field = vacancy.tiles[relief.relief].unit;
        std::swap(field,vacancy.tiles[city].unit);
        const int chance = garrison_survival_percent(vacancy,definitions,city,enemies);
        std::swap(field,vacancy.tiles[city].unit);
        if (chance >= 50) {
            best = chance;
            plan = AiPlan{-1, holder ? city : relief.relief, holder ? shelter : city, -1,AiPlanKind::move_or_wait};
        }
    }
    if (best == 100) return plan;
    // At equal odds prefer the cheaper defense. Once a formation survives every
    // sample, dearer offers do not need another trial on the full game board.
    std::vector<std::tuple<int,int,int>> offers;
    for (const auto& [id,card] : definitions.cards) {
        if (card.kind == CardKind::recruit && can_play_card(vacancy,definitions,country,id,city)) {
            const auto cost = card_cost(definitions,id,&vacancy.tiles[city]);
            offers.emplace_back(cost.money,cost.industry,id);
        }
    }
    std::sort(offers.begin(),offers.end());
    for (const auto& [money,industry,id] : offers) {
        auto candidate = vacancy;
        const auto purchase = execute_card_purchase(candidate,definitions,country,id,city);
        if (!purchase.recruited) continue;
        const int chance = garrison_survival_percent(candidate,definitions,city,enemies);
        if (chance < 50 || chance <= best) continue;
        best = chance;
        plan = AiPlan{id,city,holder ? shelter : city,city,holder ? AiPlanKind::move_card : AiPlanKind::card};
        if (best == 100) break;
    }
    return plan;
}

bool reserve_ai_garrison(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile, bool world_front) {
    const auto& unit = position.tiles.at(tile).unit;
    if (!unit) return false;
    if (unit->behavior == 3 || threatened_objective(position, definitions, tile, world_front) > 0) return true;
    const auto& origin = position.tiles.at(tile);
    return origin.country && unit->commander && commander_income_multiplier(*unit, definitions) > 1 &&
           garrison_income(origin, *unit, position.countries.at(*origin.country), definitions) > 0;
}

} // namespace ew4::rules
