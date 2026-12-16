#pragma once
#include "rules/ai_allegiance.hpp"
#include "rules/field_supply.hpp"
#include "rules/supply_projection.hpp"
#include "rules/territory.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace ew4::rules {
void previous_support(CombatSnapshot&, const CombatDefinitions&, int);
}

namespace probe229 {
using namespace ew4::rules;
extern std::string name;

inline void remove_unit(CombatSnapshot& b, int tile) {
    if (b.tiles[tile].guest_country) set_guest_country(b, tile, std::nullopt);
    b.tiles[tile].unit.reset();
}

inline void settle(CombatSnapshot& b, const CombatDefinitions& defs, int who) {
    auto old = b;
    previous_support(old, defs, who);
    settle_theater_support(b, defs, who);
    if (!(old == b)) throw std::logic_error("settlement drift " + name);
}

inline void judge(const CombatSnapshot& b, const CombatDefinitions& defs, int who,
                  const std::vector<std::uint8_t>& visible, int sector, int target,
                  const std::vector<supply::Restoration>& alternatives) {
    // Independent offline copies. The observer's array is already final.
    // Neither the full position nor a correction enters planning.
    auto projected = b;
    for (int i = 0; i < b.grid.tile_count(); ++i) {
        if (visible[i]) continue;
        auto& t = projected.tiles[i];
        remove_unit(projected, i);
        if (t.terrain_id == 1 && !t.construction && t.country)
            change_territory_owner(projected, i, std::nullopt);
        t.fire = 0;
        t.industry_disrupted = false;
        if (t.construction) t.construction->durability = 100;
    }
    auto cost = [&](const CombatSnapshot& world, int clear) {
        auto copy = world;
        if (clear >= 0) {
            auto& t = copy.tiles[clear];
            if (!visible[clear] || t.terrain_id == 1 || t.fire || !t.active)
                throw std::logic_error("unobserved option");
            if (t.unit && t.force_country() && countries_hostile(copy, who, *t.force_country()))
                remove_unit(copy, clear);
            if (t.country && countries_hostile(copy, who, *t.country))
                change_territory_owner(copy, clear, who);
        }
        validate_territory_order(copy);
        settle(copy, defs, who);
        return copy.tiles.at(target).unit.value().supply_cost;
    };
    for (const auto& r : alternatives) {
        const int view = cost(projected, r.clear_tile);
        const int actual = cost(b, r.clear_tile);
        std::cerr << name << "\tcost\t" << sector << '\t' << target << '\t' << r.clear_tile << '\t'
                  << r.cost << '\t' << view << '\t' << actual << '\n';
    }
}
} // namespace probe229
