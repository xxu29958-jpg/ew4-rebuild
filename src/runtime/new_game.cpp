#include "runtime/new_game.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace ew4::runtime {
std::string select_battle_music(GameState &game) {
    return "battle" + std::to_string(game.platform_random.draw(4) + 1) + ".mp3";
}
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   std::uint32_t seed, const CampaignTechnologyLevels *technology) {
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
    next.battle_random.seed(std::bit_cast<std::int32_t>(seed));
    next.platform_random = rules::PlatformRandom(seed);
    rules::begin_battle_turn(next.position, catalog.definitions, next.battle, next.turn, next.battle_random);
    return next;
}
} // namespace ew4::runtime
