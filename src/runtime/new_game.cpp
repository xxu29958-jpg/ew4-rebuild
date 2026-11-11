#include "runtime/new_game.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/morale.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace ew4::runtime {
bool restore_initial_country_commanders(GameState& game, const reference::BattleData& initial,
                                       const reference::WorldMap& world, const content::CombatCatalog& catalog) {
    if (std::none_of(game.position.countries.begin(), game.position.countries.end(),
                     [](const auto& entry) { return !entry.second.initial_commanders; })) return false;
    const auto position = content::initialize_combat_snapshot(initial, world, catalog);
    if (initial.kind != reference::PayloadKind::scenario || position.grid.width != game.position.grid.width ||
        position.grid.height != game.position.grid.height || position.countries.size() != game.position.countries.size() ||
        game.bounds.left != initial.header.origin_x() || game.bounds.top != initial.header.origin_y() ||
        game.bounds.right != initial.header.origin_x() + initial.header.width() ||
        game.bounds.bottom != initial.header.origin_y() + initial.header.height())
        throw std::invalid_argument("Initial commander roster scenario does not match saved battle");
    for (const auto& [id, country] : game.position.countries) {
        const auto& source = position.countries.at(id);
        if (country.name != source.name || country.army_country_name != source.army_country_name)
            throw std::invalid_argument("Initial commander roster country identity does not match");
    }
    for (auto& [id, country] : game.position.countries)
        if (!country.initial_commanders) country.initial_commanders = position.countries.at(id).initial_commanders;
    return true;
}
std::string select_battle_music(GameState &game) {
    return "battle" + std::to_string(game.platform_random.draw(4) + 1) + ".mp3";
}
void prepare_battle_entry_random(GameState &game) {
    game.platform_random.draw(24);
    const auto seed = static_cast<std::uint32_t>(game.platform_random.next());
    game.platform_random = rules::PlatformRandom(seed);
}
void restore_battle_entry_units(GameState& game, const rules::CombatDefinitions& definitions) {
    auto position = game.position;
    for (auto& tile : position.tiles) {
        if (!tile.unit) continue;
        auto& unit = *tile.unit;
        if (unit.commander && unit.commander->headquarters_owned) {
            rules::rebind_headquarters_commander(unit, definitions, unit.commander);
        } else {
            const int id = unit.commander ? unit.commander->definition_id : -1;
            rules::attach_scenario_commander(unit, definitions, id);
            unit.movement = std::max(0, unit.movement);
        }
        unit.morale_situation = 0;
        rules::recalculate_morale(unit, definitions, position.countries.at(tile.country.value()));
    }
    game.position = std::move(position);
}
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   std::uint32_t seed, const CampaignTechnologyLevels *technology) {
    return new_game(battle, world, catalog, std::move(content_id), mode, chosen_country,
                    GameRandom{rules::BattleRandom(std::bit_cast<std::int32_t>(seed)),
                               rules::PlatformRandom(seed)}, technology);
}
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   GameRandom random, const CampaignTechnologyLevels *technology) {
    if (mode != 1 && mode != 2 && mode != 4)
        throw std::invalid_argument("Only offline scenario modes are supported");
    GameState next;
    next.content_id = std::move(content_id);
    next.position = content::initialize_combat_snapshot(battle, world, catalog);
    next.battle = content::initialize_battle_rules(battle, mode, 1);
    if (mode == 2) {
        if (!next.position.countries.contains(chosen_country))
            throw std::invalid_argument("Select a country");
        for (auto &[id, country] : next.position.countries)
            country.ai_controlled = id != chosen_country;
        next.turn.current_country = chosen_country;
    } else {
        const auto found = std::find_if(next.position.countries.begin(), next.position.countries.end(),
                                        [](const auto &country) { return !country.second.ai_controlled; });
        if (found == next.position.countries.end())
            throw std::invalid_argument("Scenario has no supported local player");
        next.turn.current_country = found->first;
    }
    if (technology)
        apply_campaign_technology(next, *technology);
    next.bounds = {battle.header.origin_x(), battle.header.origin_y(),
                   battle.header.origin_x() + battle.header.width(),
                   battle.header.origin_y() + battle.header.height()};
    next.battle_random = random.battle;
    next.platform_random = random.platform;
    rules::begin_battle_turn(next.position, catalog.definitions, next.battle, next.turn, next.battle_random);
    return next;
}
} // namespace ew4::runtime
