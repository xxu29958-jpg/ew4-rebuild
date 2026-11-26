#pragma once

#include "runtime/battle_messages.hpp"
#include "rules/combat_inputs.hpp"
#include <algorithm>
#include <stdexcept>

namespace ew4::test_theater {
using namespace rules;
inline void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

inline CombatDefinitions make_defs() {
    CombatDefinitions d;
    // 0: infantry (type 0, mov 8, sight 4)
    d.armies.push_back({0, ArmyCategory::infantry, 0, 20, 26, 0, 1, 1, 160, 8, 5});
    // 1: cavalry (type 6, mov 12, sight 6)
    d.armies.push_back({6, ArmyCategory::cavalry, 0, 24, 30, 0, 1, 1, 180, 12, 6});
    // 2: artillery (type 11, mov 6, range 1..2)
    d.armies.push_back({11, ArmyCategory::artillery, 0, 26, 34, 0, 1, 2, 150, 6, 4});
    // 3: navy (type 14, mov 10, range 1..2)
    d.armies.push_back({14, ArmyCategory::navy, 0, 32, 40, 0, 1, 2, 220, 10, 6});
    // 4: fort (type 19, mov 0)
    d.armies.push_back({19, ArmyCategory::fort, 0, 18, 22, 0, 1, 2, 200, 0, 3});

    d.terrain_type_by_id[0] = 0; // plains
    d.terrain_type_by_id[1] = 1; // sea
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_penalties[1] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.terrain_movement[1] = 2;
    d.installation_penalties[0] = {15, 15, 25};
    d.installation_penalties[1] = {15, 15, 10};
    d.installation_penalties[2] = {20, 20, 30};

    d.construction_avoid[0] = {10, 15, 20, 25, 30, 35};
    d.construction_avoid[3] = {5, 10, 15};
    d.construction_avoid[4] = {0, 0, 0, 0, 0, 0};
    d.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    d.construction_supply[3] = {5, 10, 15};
    d.construction_supply[4] = {0, 0, 0, 0, 0, 0};
    d.construction_maximum_level[0] = 6;
    d.construction_maximum_level[3] = 3;
    d.construction_maximum_level[4] = 6;
    d.construction_recruits[0] = {{{0, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}, {{0, 0}, {6, 0}}};
    d.construction_recruits[3] = {{{14, 0}}, {{14, 0}}, {{14, 0}}};
    d.construction_income[0] = {{20, 4, 0}, {30, 8, 0}, {45, 12, 0}, {60, 16, 0}, {75, 20, 0}, {90, 24, 0}};
    d.construction_income[3] = {{15, 5, 0}, {25, 10, 0}, {35, 15, 0}};
    d.construction_income[4] = {{0, 0, 4}, {0, 0, 8}, {0, 0, 12}, {0, 0, 16}, {0, 0, 20}, {0, 0, 24}};
    d.capital_tax[0] = 40;

    for (int cid = 0; cid <= 36; ++cid) {
        d.cards[cid] = {CardKind::recruit, 0, 0, 60, 15, 0};
    }
    d.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    d.cards[17] = {CardKind::recruit, 6, 0, 60, 15, 0};
    d.cards[18] = {CardKind::recruit, 6, 1, 80, 20, 0};
    d.cards[27] = {CardKind::recruit, 11, 0, 80, 25, 0};
    d.cards[33] = {CardKind::recruit, 14, 0, 90, 30, 0};
    for (int cid = 37; cid <= 40; ++cid) {
        d.cards[cid] = {CardKind::fortress, 18 + (cid - 37), 0, 75, 25, 0};
    }
    d.cards[41] = {CardKind::installation, -1, 0, 30, 10, 0};
    d.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    d.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    d.cards[44] = {CardKind::special, 0, 0, 50, 20, 0};
    d.cards[45] = {CardKind::special, 0, 0, 40, 10, 0};
    d.cards[46] = {CardKind::special, 0, 0, 40, 10, 0};
    d.commanders[1] = CommanderDefinition{};
    d.items[0] = ItemDefinition{0, 0, -1};

    for (const char* cname : {"fra", "por", "others"}) {
        d.army_sets[cname][{0, 0}] = {0};
        d.army_sets[cname][{6, 0}] = {1};
        d.army_sets[cname][{11, 0}] = {2};
        d.army_sets[cname][{14, 0}] = {3};
        for (int ft = 18; ft <= 21; ++ft) d.army_sets[cname][{ft, 0}] = {4};
    }
    return d;
}

inline runtime::GameState make_grid_state(int width, int height, std::vector<int> centers, bool ai_controlled = true) {
    runtime::GameState s;
    s.content_id = "belief-ismcts-test/v1";
    s.position.grid = {width, height};
    s.position.tiles.resize(static_cast<std::size_t>(width * height));
    s.position.city_industry = true;
    s.position.dynamic_battlefield = true;
    s.position.ruleset = BattleRuleset::steady;
    s.battle = {2, 2, 50, 0, {}};
    s.turn.current_country = 0;
    s.battle.command_centers = std::move(centers);
    s.position.player_sector = -1;
    s.bounds = {0, 0, width, height};

    CombatCountrySnapshot c0{1, ai_controlled, 0.0f};
    c0.name = "fra";
    c0.army_country_name = "fra";
    c0.resources = {600, 200, 600};
    CombatCountrySnapshot c1{2, true, 0.0f};
    c1.name = "aus";
    c1.army_country_name = "others";
    c1.resources = {500, 180, 600};
    s.position.countries.emplace(0, c0);
    s.position.countries.emplace(1, c1);

    s.position.geographic_sectors.resize(static_cast<std::size_t>(width * height));
    for (int i = 0; i < width * height; ++i) {
        auto& tile = s.position.tiles[static_cast<std::size_t>(i)];
        tile.active = true;
        tile.terrain_id = 0;
        tile.movement_cost = 2;
        int best_sec = 0;
        int best_d = 999999;
        for (std::size_t k = 0; k < s.battle.command_centers.size(); ++k) {
            const int d = s.position.grid.distance(i, s.battle.command_centers[k]);
            if (d < best_d) {
                best_d = d;
                best_sec = static_cast<int>(k);
            }
        }
        s.position.geographic_sectors[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(best_sec);
    }
    return s;
}

inline std::uint64_t place_unit(runtime::GameState& s, int country, int tile, std::size_t def_idx, int strength, int sector,
                         bool transported = false) {
    auto& cell = s.position.tiles.at(static_cast<std::size_t>(tile));
    if (!cell.country) {
        cell.country = country;
        auto& order = s.position.countries.at(country).territory_order;
        if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
    } else if (*cell.country != country) {
        set_guest_country(s.position, tile, country);
    }
    CombatUnitSnapshot u{};
    u.definition_index = def_idx;
    u.strength = strength;
    u.maximum_strength = strength;
    u.movement = def_idx == 1 ? 12 : (def_idx == 3 ? 10 : (def_idx == 2 ? 6 : (def_idx == 4 ? 0 : 8)));
    u.identity = allocate_unit_identity(s.position);
    u.command_sector = sector;
    u.transported = transported;
    cell.unit = u;
    return u.identity;
}

inline void place_city(runtime::GameState& s, int country, int tile, int type, int level, int capital_id = -1,
                int objective = 0, int facility = 0) {
    auto& cell = s.position.tiles.at(static_cast<std::size_t>(tile));
    cell.country = country;
    ConstructionSnapshot c{type, level, capital_id, false, facility};
    cell.construction = c;
    cell.objective = objective;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
}

}
