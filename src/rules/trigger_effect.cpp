#include "rules/trigger_effect.hpp"
#include "rules/morale.hpp"
#include <algorithm>

namespace ew4::rules {
std::vector<std::int32_t> apply_trigger_effect(CombatSnapshot& position, const CombatDefinitions& definitions,
                                              const TriggerEventSnapshot& event, std::int32_t country,
                                              BattleRandom& random) {
    std::vector<std::int32_t> changed;
    if (event.effect >= 0 && event.effect <= 3) {
        const int value = event.effect == 0 ? 1 : -event.effect;
        for (const int id : position.countries.at(country).territory_order) {
            auto& unit = position.tiles.at(static_cast<std::size_t>(id)).unit;
            if (unit) {
                set_morale(*unit,definitions,value);
                changed.push_back(id);
            }
        }
    } else if (event.effect == 5) {
        const int center = event.target_tile;
        if (center < 0 || center >= position.grid.tile_count()) return changed;
        const auto ignite = [&](int id, int intensity) {
            auto& tile = position.tiles.at(static_cast<std::size_t>(id));
            if (tile.terrain_id != 1) tile.fire = std::max(tile.fire,intensity);
        };
        ignite(center,3);
        for (const int neighbor : position.grid.neighbors(center)) {
            if (neighbor < 0) continue;
            const int roll = random.draw(100);
            if (roll <= 29) ignite(neighbor,2);
            else if (roll <= 59) ignite(neighbor,1);
        }
    }
    return changed;
}
}
