#include "rules/commander_assignment.hpp"
#include "rules/resources.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace ew4::rules {
namespace {
int checked_int(std::int64_t value, const char* field) {
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
        throw std::invalid_argument(std::string("Unsupported overflow in ") + field);
    }
    return static_cast<int>(value);
}

void rescale_strength(CombatUnitSnapshot& unit, int maximum) {
    if (unit.maximum_strength <= 0 || maximum <= 0 || unit.strength < 0) {
        throw std::invalid_argument("Invalid strength for original load conversion");
    }
    if (unit.maximum_strength != maximum) {
        unit.strength = checked_int(std::int64_t{unit.strength} * maximum, "strength conversion")
                      / unit.maximum_strength;
        unit.maximum_strength = maximum;
    }
    unit.strength = std::min(unit.strength, maximum);
}

void validate_count(const TavernSnapshot& tavern) {
    if (tavern.count < 0 || tavern.count > static_cast<int>(tavern.offers.size())) {
        throw std::invalid_argument("Invalid tavern offer count");
    }
}
} // namespace

CommanderSnapshot make_scenario_commander(const CombatDefinitions& definitions, int id) {
    const auto& profile = definitions.commander_profiles.at(id);
    const auto& skills = definitions.commanders.at(id).skills;
    const auto active = static_cast<int>(std::count_if(skills.begin(), skills.end(), [](int skill) { return skill >= 0; }));
    // Count nonnegative slots, then let the original skill consumers inspect
    // only that prefix. Noncontiguous skills are deliberately not compacted.
    return {id, profile.abilities, active, profile.items, profile.rank, profile.nobility_rank, false, profile.training};
}

CommanderSnapshot make_headquarters_commander(const CombatDefinitions& definitions, int id) {
    auto commander = make_scenario_commander(definitions,id);
    commander.items = {-1,-1};
    commander.headquarters_owned = true;
    return commander;
}

void reconcile_headquarters_deployments(CombatCountrySnapshot& country, const HeadquartersState& headquarters) {
    if (!country.headquarters_deployments) return;
    std::erase_if(*country.headquarters_deployments,
                  [&](int id) { return !owns_commander(headquarters, id); });
}

bool attach_headquarters_commander(CombatUnitSnapshot& unit,const CombatDefinitions& definitions,
                                   HeadquartersState& headquarters,int id) {
    const auto found = headquarters.reserve_commanders.find(id);
    if(unit.commander || !owns_commander(headquarters,id) || found==headquarters.reserve_commanders.end()) return false;
    auto next = unit;
    const auto& army = definitions.armies.at(unit.definition_index);
    rescale_strength(next,army.base_strength);
    next.commander = found->second;
    rescale_strength(next,checked_int(std::int64_t{army.base_strength}+commander_strength_bonus(next),"commander HP"));
    if(next.movement>0) {
        next.movement=army.movement;
        if(next.movement>0) next.movement=checked_int(std::int64_t{next.movement}+commander_movement_bonus(next,definitions),"unit movement");
    }
    headquarters.reserve_commanders.erase(found);
    unit=std::move(next);
    return true;
}

void rebind_headquarters_commander(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                                  std::optional<CommanderSnapshot> commander) {
    if ((unit.commander && !unit.commander->headquarters_owned) ||
        (commander && !commander->headquarters_owned))
        throw std::invalid_argument("HQ rebind cannot replace a scenario commander");
    auto next = unit;
    const auto& army = definitions.armies.at(next.definition_index);
    next.commander.reset();
    rescale_strength(next, army.base_strength);
    next.commander = std::move(commander);
    if (next.commander)
        rescale_strength(next, checked_int(std::int64_t{army.base_strength} + commander_strength_bonus(next),
                                          "resumed commander HP"));
    if (next.movement > 0) {
        next.movement = army.movement;
        if (next.movement > 0 && next.commander)
            next.movement = checked_int(std::int64_t{next.movement} + commander_movement_bonus(next, definitions),
                                        "resumed commander movement");
    }
    next.movement = std::max(0, next.movement);
    unit = std::move(next);
}

void attach_scenario_commander(CombatUnitSnapshot& unit, const CombatDefinitions& definitions, int id) {
    if (unit.commander && unit.commander->headquarters_owned) {
        throw std::invalid_argument("HQ commander attachment is not implemented");
    }
    auto next = unit;
    next.commander.reset();
    const auto& army = definitions.armies.at(unit.definition_index);
    rescale_strength(next, army.base_strength);
    if (id >= 0) {
        next.commander = make_scenario_commander(definitions, id);
        rescale_strength(next, checked_int(std::int64_t{army.base_strength} + commander_strength_bonus(next), "commander HP"));
    }
    if (next.movement > 0) {
        next.movement = army.movement;
        if (next.movement > 0 && next.commander) {
            next.movement = checked_int(std::int64_t{next.movement} + commander_movement_bonus(next, definitions), "unit movement");
        }
    }
    unit = next;
}

int ready_tavern_offers(const TavernSnapshot& tavern, int round) {
    validate_count(tavern);
    return static_cast<int>(std::count_if(tavern.offers.begin(), tavern.offers.begin() + tavern.count,
        [round](const auto& offer) { return round >= offer.available_round; }));
}

bool can_purchase_tavern_commander(const CombatSnapshot& position, const BattleRulesContext& battle,
                                  const HeadquartersState& headquarters, int target, int offer_index) {
    position.grid.require_tile(target);
    const auto& tile = position.tiles.at(target);
    if (!tile.construction || !tile.unit || tile.construction->facility != 3 || !tile.country) return false;
    if (!commands_unit(position, *tile.country, target)) return false;
    const auto found = std::find_if(battle.taverns.begin(), battle.taverns.end(),
        [target](const auto& tavern) { return tavern.tile == target; });
    if (found == battle.taverns.end()) return false;
    validate_count(*found);
    if (offer_index < 0 || offer_index >= found->count) return false;
    const auto offer = found->offers[offer_index];
    const auto& country = position.countries.at(*tile.country);
    if (battle.round < offer.available_round || offer.money < 0 || offer.industry < 0 || offer.medals < 0) return false;
    const auto funds = sector_funds(position,*tile.country,tile.unit->command_sector);
    if ((!country.ai_controlled || position.city_industry) &&
        (funds.money < offer.money || funds.industry < offer.industry)) return false;
    if (!country.ai_controlled && headquarters.medals < offer.medals) return false;
    if (tile.unit->commander) return false;
    return true;
}

bool execute_tavern_purchase(CombatSnapshot& position, const CombatDefinitions& definitions,
                            BattleRulesContext& battle, HeadquartersState& headquarters,
                            int target, int offer_index) {
    if (!can_purchase_tavern_commander(position, battle, headquarters, target, offer_index)) return false;
    auto& tile = position.tiles.at(target);
    auto& country = position.countries.at(*tile.country);
    const auto found = std::find_if(battle.taverns.begin(), battle.taverns.end(),
        [target](const auto& tavern) { return tavern.tile == target; });
    const auto offer = found->offers[offer_index];

    // Resolve all content/attachment errors before committing any resource or
    // offer mutation. The owned battle/profile values remain the sole authority.
    auto assigned = *tile.unit;
    attach_scenario_commander(assigned, definitions, offer.commander);
    if (!country.ai_controlled || position.city_industry) {
        const auto before = country.resources;
        country.resources.money = adjust_resource_balance(country.resources.money, -offer.money);
        country.resources.industry = adjust_resource_balance(country.resources.industry, -offer.industry);
        book_sector_transaction(position,*tile.country,tile.unit->command_sector,before);
    }
    if (!country.ai_controlled) headquarters.medals -= offer.medals;
    tile.unit = assigned;
    for (int index = offer_index; index + 1 < found->count; ++index) found->offers[index] = found->offers[index + 1];
    found->offers[--found->count].commander = -1; // Native leaves trailing prices/round unchanged.
    return true;
}
} // namespace ew4::rules
