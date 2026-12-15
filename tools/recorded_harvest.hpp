#pragma once

#include "rules/combat_inputs.hpp"

#include <istream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>

namespace ew4::harvest {

// Compare the twelve stable columns shared with historical DuelRecord snapshots.
// Sum actual forces by owner, including allied units on foreign territory.
inline void check_round(std::istream& ledger, int round, const rules::CombatSnapshot& position,
                        const rules::CombatDefinitions& defs) {
    struct Force { int count = 0, ships = 0, strength = 0; };
    std::map<int, Force> force;
    for (const auto& tile : position.tiles) {
        if (!tile.unit) continue;
        if (const auto owner = tile.force_country()) {
            auto& f = force[*owner];
            ++f.count;
            f.ships += defs.armies.at(tile.unit->definition_index).category == rules::ArmyCategory::navy;
            f.strength += tile.unit->strength;
        }
    }
    for (const auto& [id, nation] : position.countries) {
        const auto& balance = nation.resources;
        int cities = 0, ports = 0;
        for (const auto index : nation.territory_order) {
            const auto& site = position.tiles.at(static_cast<std::size_t>(index)).construction;
            cities += site && site->type == 0;
            ports += site && site->type == 3;
        }
        const auto& f = force[id];
        std::ostringstream expected;
        expected << round << '\t' << id << '\t' << nation.name << '\t' << balance.money << '\t'
                 << balance.industry << '\t' << balance.food << '\t' << nation.territory_order.size() << '\t'
                 << cities << '\t' << ports << '\t' << f.count << '\t' << f.ships << '\t' << f.strength << '\t';
        std::string row;
        if (!std::getline(ledger, row) || !row.starts_with(expected.str())) {
            throw std::runtime_error("Harvest round mismatch, country " + std::to_string(id));
        }
    }
}

} // namespace ew4::harvest
