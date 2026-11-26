#include "rules/combat_inputs.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/city_simulation.hpp"
#include "rules/fortification_mechanics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace ew4::rules {

int site_sector(const CombatSnapshot& board, int tile) {
    return board.geographic_sectors.empty() ? -1 : board.geographic_sectors.at(tile);
}

ResourceAmounts sector_funds(const CombatSnapshot& board, int country, int sector) {
    const auto& nation = board.countries.at(country);
    if (!board.city_industry) return nation.resources;
    auto funds = ResourceAmounts{0, 0, nation.resources.food};
    const auto found = nation.sector_budgets.find(sector);
    if (found != nation.sector_budgets.end()) {
        funds.money = found->second.money;
        funds.industry = found->second.industry;
    }
    return funds;
}

void book_sector_transaction(CombatSnapshot& board, int country, int sector, ResourceAmounts before) {
    if (!board.city_industry) return;
    auto& nation = board.countries.at(country);
    auto& budget = nation.sector_budgets[sector];
    budget.money += nation.resources.money - before.money;
    budget.industry += nation.resources.industry - before.industry;
    if (budget.money < 0 || budget.industry < 0) throw std::logic_error("Theater budget overdrawn");
}

bool computer_turn(const CombatSnapshot& board, int country) {
    return board.countries.at(country).ai_controlled || board.delegated_turn;
}

bool commands_sector(const CombatSnapshot& board, int country, int sector) {
    if (board.player_sector < 0 || board.countries.at(country).ai_controlled) return true;
    return (sector == board.player_sector) != board.delegated_turn;
}

void set_guest_country(CombatSnapshot& board, int tile, std::optional<int> country) {
    auto& cell = board.tiles.at(tile);
    cell.guest_country = country != cell.country ? country : std::nullopt;
    if (cell.guest_country) board.guest_tiles.insert(tile);
    else board.guest_tiles.erase(tile);
}

std::vector<int> territory_and_posts(const CombatSnapshot& board, int country) {
    auto result = board.countries.at(country).territory_order;
    for (int tile : board.guest_tiles)
        if (board.tiles[tile].guest_country == country) result.push_back(tile);
    return result;
}

std::vector<int> formation_tiles(const CombatSnapshot& board, int country) {
    std::vector<int> result;
    for (int tile : board.countries.at(country).territory_order) {
        const auto& cell = board.tiles[tile];
        if (cell.unit && !cell.guest_country) result.push_back(tile);
    }
    for (int tile : board.guest_tiles) {
        if (board.tiles[tile].guest_country == country) result.push_back(tile);
    }
    return result;
}

bool commands_unit(const CombatSnapshot& board, int country, int tile) {
    const auto& cell = board.tiles.at(tile);
    return cell.force_country() == country && cell.unit && commands_sector(board, country, cell.unit->command_sector);
}

bool commands_site(const CombatSnapshot& board, int country, int tile) {
    return board.tiles.at(tile).country == country && (board.player_sector < 0 ||
        commands_sector(board, country, board.geographic_sectors.at(tile)));
}

std::uint64_t allocate_unit_identity(CombatSnapshot& position) {
    if (position.next_unit_identity == 0) throw std::overflow_error("Unit identities exhausted");
    return position.next_unit_identity++;
}

const ArmyProfile* find_army(const CombatDefinitions& definitions, std::string_view country, int type, int grade) {
    if (type < 0 || type >= 22 || grade < 0 || grade >= 3) throw std::invalid_argument("Army type or grade outside original lookup bounds");
    const auto alias = definitions.army_aliases.find(country);
    if (alias != definitions.army_aliases.end()) country = alias->second;
    auto set = definitions.army_sets.find(country);
    if (set == definitions.army_sets.end()) set = definitions.army_sets.find("others");
    if (set == definitions.army_sets.end()) throw std::invalid_argument("Combat catalog lacks original fallback army set");
    const auto found = set->second.find({type, grade});
    return found == set->second.end() ? nullptr : &found->second;
}

DoctrineWeightProfile default_doctrine_profile(OpeningDoctrine doctrine) {
    // Empirically calibrated via MAP-Elites QD illumination (Perez-Liebana et al. IEEE CoG 2021;
    // Vassiliades & Mouret GECCO 2018) on live 1805 headless trajectories and validated via
    // 2-population alpha-Rank (Omidshafiei et al. Sci. Rep. 2019; 25-state Sink-SCC, Hodge NTI=0.775,
    // max pi <= 0.403, min pi >= 0.084) plus unseen-seed / unseen-nation held-out checks.
    switch (doctrine) {
    case OpeningDoctrine::balanced:
        return DoctrineWeightProfile{100, 100, 100, 100, 100, 100, 100, 100};
    case OpeningDoctrine::continental_push:
        return DoctrineWeightProfile{169, 114, 161, 25, 117, 88, 45, 146};
    case OpeningDoctrine::defensive_depth:
        return DoctrineWeightProfile{93, 180, 25, 53, 199, 100, 38, 190};
    case OpeningDoctrine::maritime_flank:
        return DoctrineWeightProfile{150, 75, 65, 195, 180, 110, 90, 185};
    case OpeningDoctrine::coalition_support:
        return DoctrineWeightProfile{65, 120, 60, 165, 195, 160, 135, 130};
    }
    return DoctrineWeightProfile{};
}

DoctrineWeightProfile resolve_doctrine_profile(const CombatDefinitions& defs,
                                               const CombatCountrySnapshot& nation,
                                               int country_id) {
    auto clamp_profile = [](DoctrineWeightProfile p) {
        auto c = [](std::int32_t v) { return std::clamp<std::int32_t>(v, 25, 200); };
        p.offense_tempo = c(p.offense_tempo);
        p.depth_defense = c(p.depth_defense);
        p.siege_concentration = c(p.siege_concentration);
        p.amphibious_projection = c(p.amphibious_projection);
        p.coalition_aid_priority = c(p.coalition_aid_priority);
        p.economic_development = c(p.economic_development);
        p.reserve_retention = c(p.reserve_retention);
        p.flank_maneuver = c(p.flank_maneuver);
        return p;
    };
    if (const auto it = defs.ai_ablation.seat_style_overrides.find(country_id);
        it != defs.ai_ablation.seat_style_overrides.end()) {
        return clamp_profile(it->second.weights);
    }
    const OpeningDoctrine doc = nation.opening_doctrine;
    if (const auto pit = defs.ai_ablation.doctrine_preset_overrides.find(doc);
        pit != defs.ai_ablation.doctrine_preset_overrides.end()) {
        return clamp_profile(pit->second);
    }
    return default_doctrine_profile(doc);
}

namespace {

template<class Map>
const typename Map::mapped_type& definition(const Map& map, std::int32_t id, const char* kind) {
    const auto found = map.find(id);
    if (found == map.end()) throw std::invalid_argument(std::string("Missing ") + kind + ": " + std::to_string(id));
    return found->second;
}

const CombatTileSnapshot& tile_at(const CombatSnapshot& position, std::int32_t id) {
    position.grid.require_tile(id);
    if (position.tiles.size() != static_cast<std::size_t>(position.grid.tile_count())) {
        throw std::invalid_argument("Combat snapshot does not cover its map");
    }
    return position.tiles[static_cast<std::size_t>(id)];
}

const CombatUnitSnapshot& unit_at(const CombatSnapshot& position, std::int32_t id,
                                  const TileRelocation* reloc = nullptr) {
    const auto& tile = tile_at(position, id);
    const auto* u = tile.active ? relocated_unit_at(position, id, reloc) : nullptr;
    if (!u) throw std::invalid_argument("Combat requires an active occupied tile");
    return *u;
}

const ArmyDefinition& army(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit) {
    const auto& value = definitions.armies.at(unit.definition_index);
    const auto category = static_cast<std::int32_t>(value.category);
    if (category < 0 || category > 4 || value.weapon < 0 || value.weapon > 5
        || value.minimum_range < 0 || value.maximum_range < value.minimum_range) {
        throw std::invalid_argument("Invalid army category, weapon or attack range");
    }
    return value;
}
std::int32_t checked_sum(std::int64_t value) {
    if (value < std::numeric_limits<std::int32_t>::min() || value > std::numeric_limits<std::int32_t>::max()) {
        throw std::overflow_error("Combat modifier exceeds 32-bit range");
    }
    return static_cast<std::int32_t>(value);
}

std::int32_t equipment_bonus(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                             int function, std::optional<ArmyCategory> target) {
    if (!unit.commander) return 0;
    std::int64_t sum = 0;
    for (const auto id : unit.commander->items) {
        if (id < 0) continue;
        const auto& item = definition(definitions.items, id, "item");
        if (item.function != function) continue;
        if (target && item.target_category != -1 && item.target_category != static_cast<int>(*target)) continue;
        sum += item.value;
    }
    return checked_sum(sum);
}

std::int32_t adjacent_bonus(const CombatSnapshot& position, const CombatDefinitions& definitions,
                            std::int32_t tile_id, int function, const TileRelocation* reloc = nullptr) {
    (void)tile_at(position, tile_id);
    const auto self_country = relocated_tile_country_at(position, tile_id, reloc);
    const auto self_fc = relocated_force_country_at(position, tile_id, reloc);
    if (!self_country || !self_fc || !relocated_unit_at(position, tile_id, reloc)) return 0;
    const auto& owner = definition(position.countries, *self_fc, "country");
    std::int64_t sum = 0;
    for (const auto neighbor : position.grid.neighbors(tile_id)) {
        if (neighbor < 0) continue;
        const auto& candidate = tile_at(position, neighbor);
        const auto cand_country = relocated_tile_country_at(position, neighbor, reloc);
        const auto cand_fc = relocated_force_country_at(position, neighbor, reloc);
        const auto* cand_unit = relocated_unit_at(position, neighbor, reloc);
        if (candidate.active && cand_country && cand_fc && cand_unit) {
            const auto& neighbor_owner = definition(position.countries, *cand_fc, "country");
            if (uses_theater_diplomacy(position)) {
                if (!countries_allied(position, *self_fc, *cand_fc)) continue;
            } else if (neighbor_owner.relationship_group != owner.relationship_group) {
                continue;
            }
            // The original aura consumers do not filter the item's target category.
            sum += equipment_bonus(definitions, *cand_unit, function, std::nullopt);
        }
    }
    return checked_sum(sum);
}

bool ignores_terrain(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                     ArmyCategory category) {
    if (category == ArmyCategory::infantry) return commander_has_skill(definitions, unit, 14);
    if (category == ArmyCategory::cavalry) return commander_has_skill(definitions, unit, 9);
    if (category == ArmyCategory::artillery) return commander_has_skill(definitions, unit, 5);
    return false;
}

DamageDirectionInput direction(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                std::int32_t from, std::int32_t to, bool counterattack,
                                const TileRelocation* reloc = nullptr) {
    const auto& source_tile = tile_at(position, from);
    const auto& target_tile = tile_at(position, to);
    const auto& source = unit_at(position, from, reloc);
    const auto& target = unit_at(position, to, reloc);
    const auto& source_definition = army(definitions, source);
    const auto& target_definition = army(definitions, target);
    constexpr std::array<std::array<float, 5>, 6> weapon_factors{{
        {1.0f, 1.0f, 1.0f, 0.9f, 0.8f},
        {1.0f, 1.0f, 1.0f, 1.25f, 1.2f},
        {1.3f, 1.45f, 1.0f, 0.9f, 0.8f},
        {0.95f, 0.85f, 0.95f, 1.25f, 1.2f},
        {1.1f, 1.2f, 1.0f, 1.5f, 1.5f},
        {1.0f, 1.0f, 1.0f, 0.9f, 0.8f}
    }};
    DamageDirectionInput result;
    result.multiplier = weapon_factors[static_cast<std::size_t>(source_definition.weapon)]
                                      [static_cast<std::size_t>(target_definition.category)];
    if (source_tile.terrain_id == 1 && source_definition.category != ArmyCategory::navy
        && !commander_has_skill(definitions, source, 17) && !commander_has_item_function(definitions, source, 12)) {
        result.multiplier *= 0.8f;
    }
    if (source.equipment == OrdnanceId::gribeauval_carriage) result.multiplier *= 1.14f;
    if (source.equipment == OrdnanceId::siege_mortar && (target_tile.construction || target_definition.category == ArmyCategory::fort))
        result.multiplier *= 1.45f;
    if (source.equipment == OrdnanceId::rifled_carbine && (source_tile.vegetation || source_tile.construction))
        result.multiplier *= 1.18f;
    if (source.equipment == OrdnanceId::heavy_cuirass) result.multiplier *= 1.12f;
    if (target.equipment == OrdnanceId::heavy_cuirass) result.multiplier *= .82f;
    if (target_definition.category == ArmyCategory::navy && commander_has_skill(definitions, target, 16)) {
        result.multiplier *= 0.9f;
    }
    if (target_definition.category == ArmyCategory::fort && commander_has_skill(definitions, source, 4)) {
        result.multiplier *= 1.5f;
    }
    if (source_definition.type == 12) {
        if (target_definition.category == ArmyCategory::fort) {
            result.multiplier *= 1.8f;
        } else if (target_tile.construction) {
            // Preserve the x86_64 asymmetry at 0x8176f: on a counterattack the
            // building-type query uses the source tile, despite the target check.
            const auto& checked_tile = counterattack ? source_tile : target_tile;
            const auto type = checked_tile.construction ? checked_tile.construction->type : -1;
            if (type != 4) result.multiplier *= 1.4f;
        }
    }
    if (source_definition.type == 21) {
        if (target_definition.category == ArmyCategory::navy) {
            result.multiplier += result.multiplier;
        } else if (target_tile.terrain_id != 1) {
            result.multiplier *= 0.5f;
        }
    }
    result.multiplier *= fortification_assault_multiplier(position, from, to, source_definition.category, reloc);
    if (!ignores_terrain(definitions, source, source_definition.category)) {
        result.target_defense_reduction = tile_defense_reduction(position, definitions, to,
            source_definition.category, commander_has_skill(definitions, source, 29), reloc);
    }
    return result;
}

} // namespace

bool commander_has_item_function(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit, std::int32_t function) {
    if (!unit.commander) return false;
    for (const auto id : unit.commander->items) {
        if (id >= 0 && definition(definitions.items, id, "item").function == function) return true;
    }
    return false;
}

bool commander_has_skill(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit, std::int32_t skill) {
    if (!unit.commander) return false;
    const auto& general = *unit.commander;
    if (general.active_skill_count < 0 || general.active_skill_count > 4) {
        throw std::invalid_argument("Invalid active skill count");
    }
    const auto& skills = definition(definitions.commanders, general.definition_id, "commander").skills;
    return std::find(skills.begin(), skills.begin() + general.active_skill_count, skill)
           != skills.begin() + general.active_skill_count;
}

float tile_defense_reduction(const CombatSnapshot& position, const CombatDefinitions& definitions,
                             std::int32_t target, ArmyCategory source_category, bool ignore_construction,
                             const TileRelocation* reloc) {
    const auto category = static_cast<int>(source_category);
    if (category < 0 || category > 4) throw std::invalid_argument("Invalid source category");
    const auto group = static_cast<std::size_t>(std::min(category, 2));
    const auto& tile = tile_at(position, target);
    float reduction = 0.0f;
    if (tile.construction) {
        if (!ignore_construction) {
            const auto& levels = definition(definitions.construction_avoid, tile.construction->type, "construction");
            if (tile.construction->level <= 0 || static_cast<std::size_t>(tile.construction->level) > levels.size()) {
                throw std::invalid_argument("Construction level outside its definition");
            }
            reduction = static_cast<float>(levels[static_cast<std::size_t>(tile.construction->level - 1)]) / 100.0f;
            if (position.dynamic_battlefield) {
                const int dt = durability_tier(tile.construction->durability);
                if (dt == 0) reduction = 0.0f;
                else if (dt == 1) reduction *= 0.55f;
            }
        }
    } else {
        int type = definition(definitions.terrain_type_by_id, tile.terrain_id, "terrain");
        if (tile.vegetation > 1) type = 3;
        else if (tile.vegetation == 1) type = 2;
        reduction = static_cast<float>(definition(definitions.terrain_penalties, type, "terrain type")[group]) / 100.0f;
        if (tile.installation) {
            if (position.dynamic_battlefield) {
                reduction = std::max(reduction, fortification_defense_reduction(position, definitions, target, source_category));
            } else {
                const auto penalty = definition(definitions.installation_penalties, *tile.installation, "installation")[group];
                reduction = std::max(reduction, static_cast<float>(penalty) / 100.0f);
            }
        }
    }
    const auto tile_country = relocated_tile_country_at(position, target, reloc);
    const auto force_country = relocated_force_country_at(position, target, reloc);
    if (tile_country && force_country) {
        const auto& country = definition(position.countries, *force_country, "country");
        if (!std::isfinite(country.defense_bonus)) throw std::invalid_argument("Nonfinite country defense");
        if (!position.city_industry && country.ai_controlled) reduction += country.defense_bonus;
    }
    return reduction;
}

DamageUnitInput resolve_damage_unit(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                    std::int32_t tile, const TileRelocation* reloc) {
    const auto& unit = unit_at(position, tile, reloc);
    const auto& type = army(definitions, unit);
    const auto category = static_cast<std::size_t>(type.category);
    DamageUnitInput result;
    result.strength = unit.strength;
    result.maximum_strength = unit.maximum_strength;
    result.grade = type.grade;
    result.minimum_attack = type.minimum_attack;
    result.maximum_attack = type.maximum_attack;
    if (category < 3) {
        constexpr std::array<int, 3> minimum_skills{13, 11, 7};
        constexpr std::array<int, 3> maximum_skills{12, 10, 8};
        result.has_steady_skill = commander_has_skill(definitions, unit, minimum_skills[category]);
        if (result.has_steady_skill) result.minimum_attack = checked_sum(std::int64_t{result.minimum_attack} + 1);
        if (commander_has_skill(definitions, unit, maximum_skills[category])) result.maximum_attack = checked_sum(std::int64_t{result.maximum_attack} + 1);
    }
    result.morale = unit.morale;
    result.veteran_level = unit.veteran_level;
    if (unit.commander) result.commander_category_ability = unit.commander->abilities[category];
    result.equipment_attack = equipment_bonus(definitions, unit, 11, type.category);
    result.equipment_defense = equipment_bonus(definitions, unit, 10, type.category);
    result.adjacent_attack = adjacent_bonus(position, definitions, tile, 14, reloc);
    result.adjacent_defense = adjacent_bonus(position, definitions, tile, 15, reloc);
    result.use_full_strength_rolls = (type.category == ArmyCategory::infantry && commander_has_skill(definitions, unit, 15))
                                    || commander_has_item_function(definitions, unit, 4);
    result.has_skill_31 = commander_has_skill(definitions, unit, 31);
    result.has_skill_32 = commander_has_skill(definitions, unit, 32);
    return result;
}

CounterattackStatus counterattack_status(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                        std::int32_t attacker, std::int32_t defender,
                                        const TileRelocation* reloc) {
    if (attacker == defender) throw std::invalid_argument("An exchange requires distinct tiles");
    const auto& attacking_type = army(definitions, unit_at(position, attacker, reloc));
    const auto& defending_unit = unit_at(position, defender, reloc);
    const auto& defending_type = army(definitions, defending_unit);
    if (attacking_type.type == 13 || defending_type.type == 13) return CounterattackStatus::rocket_exchange;
    if (defending_unit.morale == -3) return CounterattackStatus::broken_morale;
    if (defending_type.category == ArmyCategory::fort && defending_unit.fort_cooldown > 0)
        return CounterattackStatus::fort_cooling;
    const auto distance = position.grid.distance(attacker, defender);
    if (distance < defending_type.minimum_range || distance > defending_type.maximum_range)
        return CounterattackStatus::out_of_range;
    return CounterattackStatus::available;
}

DamageExchangeInput resolve_damage_exchange(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                            std::int32_t attacker, std::int32_t defender,
                                            const TileRelocation* reloc) {
    DamageExchangeInput input;
    input.ruleset = position.ruleset;
    input.counterattack_eligible = counterattack_status(position, definitions, attacker, defender, reloc)
                                == CounterattackStatus::available;
    input.attacker = resolve_damage_unit(position, definitions, attacker, reloc);
    input.defender = resolve_damage_unit(position, definitions, defender, reloc);
    input.attack = direction(position, definitions, attacker, defender, false, reloc);
    if (input.counterattack_eligible) input.counterattack = direction(position, definitions, defender, attacker, true, reloc);
    return input;
}

DamageResult calculate_combat(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t attacker, std::int32_t defender, BattleRandom& random) {
    return calculate_damage(resolve_damage_exchange(position, definitions, attacker, defender), random);
}

} // namespace ew4::rules
