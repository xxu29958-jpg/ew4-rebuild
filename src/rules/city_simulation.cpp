#include "rules/city_simulation.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/resources.hpp"

#include <algorithm>

namespace ew4::rules {
namespace {

bool is_coastal_tile(const CombatSnapshot& board, int tile_id) {
    for (const int nid : board.grid.neighbors(tile_id)) {
        if (nid < 0) continue;
        const auto& n = board.tiles.at(static_cast<std::size_t>(nid));
        if (n.active && n.terrain_id == 1) return true;
    }
    return false;
}

} // namespace

int prosperity_tier(int prosperity) {
    if (prosperity < 30) return 0; // depressed
    if (prosperity < 70) return 1; // standard
    return 2;                      // thriving
}

int durability_tier(int durability) {
    if (durability < 30) return 0; // ruined
    if (durability < 70) return 1; // damaged
    return 2;                      // intact
}

int city_income_permille(const ConstructionSnapshot& building) {
    const int clamped_pros = std::clamp(building.prosperity, 0, 100);
    const int pros_permille = 500 + clamped_pros * 10; // 50 -> 1000‰
    const int dur_permille = building.durability >= 70 ? 1000 : (building.durability >= 30 ? 650 : 0);
    return (pros_permille * dur_permille) / 1000;
}

int durability_supply_permille(const ConstructionSnapshot& building) {
    if (building.durability >= 70) return 1000;
    if (building.durability >= 30) return 650;
    return 0;
}

void initialize_dynamic_battlefield(CombatSnapshot& board, const CombatDefinitions& definitions) {
    (void)definitions;
    board.dynamic_battlefield = true;
    for (auto& tile : board.tiles) {
        if (!tile.active) continue;
        tile.installation_durability = 100;
        tile.battlefield_scars = 0;
        if (!tile.construction) continue;
        auto& b = *tile.construction;
        b.durability = 100;
        if (b.type == 0) {
            b.population = 120 + std::max(1, b.level) * 95 + (b.capital_id >= 0 ? 180 : 0);
            b.prosperity = b.capital_id >= 0 ? 68 : 50;
        } else if (b.type >= 1 && b.type <= 3) {
            b.population = 60 + std::max(1, b.level) * 45;
            b.prosperity = 50;
        } else {
            b.population = 30;
            b.prosperity = 50;
        }
    }
}

int recruit_manpower_cost(ArmyCategory category) {
    switch (category) {
    case ArmyCategory::infantry: return 35;
    case ArmyCategory::cavalry: return 45;
    case ArmyCategory::artillery: return 40;
    case ArmyCategory::navy: return 50;
    case ArmyCategory::fort: return 20;
    }
    return 35;
}

bool can_city_recruit_dynamic(const ConstructionSnapshot& building, ArmyCategory category) {
    if (building.durability < 30) return false;
    const int cost = recruit_manpower_cost(category);
    if (building.type == 0) return building.population >= 80 + cost / 2;
    return building.population >= 40;
}

void consume_recruit_manpower(ConstructionSnapshot& building, ArmyCategory category) {
    const int floor_pop = building.type == 0 ? 80 : 25;
    building.population = std::max(floor_pop, building.population - recruit_manpower_cost(category));
}

void advance_city_turn(CombatSnapshot& board, const CombatDefinitions& definitions, int country_id, int round) {
    (void)definitions;
    if (!board.dynamic_battlefield || !board.countries.contains(country_id)) return;
    for (const int tile_id : board.countries.at(country_id).territory_order) {
        auto& tile = board.tiles.at(static_cast<std::size_t>(tile_id));
        if (!tile.active) continue;
        tile.battlefield_scars &= static_cast<std::uint8_t>(~0x04u); // Clear previous turn's fresh_muster.
        if (!tile.construction) continue;

        auto& b = *tile.construction;
        int hostile_adj = 0;
        bool sea_blockaded = false;
        const bool coastal = b.type == 3 || (b.type == 0 && is_coastal_tile(board, tile_id));
        for (const int nid : board.grid.neighbors(tile_id)) {
            if (nid < 0) continue;
            const auto& n = board.tiles.at(static_cast<std::size_t>(nid));
            if (!n.active || !n.unit || !n.force_country()) continue;
            if (!countries_hostile(board, country_id, *n.force_country())) continue;
            if (n.terrain_id == 1) {
                if (coastal) sea_blockaded = true;
            } else {
                ++hostile_adj;
            }
        }

        if (hostile_adj > 0 || tile.fire > 0) {
            const int pop_loss = 6 * hostile_adj + (tile.fire > 0 ? 10 : 0);
            const int pros_loss = 3 * hostile_adj + (tile.fire > 0 ? 5 : 0);
            b.population = std::max(50, b.population - pop_loss);
            b.prosperity = std::max(0, b.prosperity - pros_loss);
        } else if (sea_blockaded) {
            b.prosperity = std::max(0, b.prosperity - 2);
        } else if (round > 1 && b.durability >= 30) {
            const int pop_cap = b.type == 0
                ? (150 + std::max(1, b.level) * 120 + (b.capital_id >= 0 ? 220 : 0))
                : (b.type == 4 ? 50 : 80 + std::max(1, b.level) * 55);
            const int pop_gain = b.type == 0
                ? (6 + std::max(1, b.level) * 2 + (b.durability >= 70 ? 4 : 0))
                : (3 + std::max(1, b.level));
            if (b.population < pop_cap) b.population = std::min(pop_cap, b.population + pop_gain);

            const int pros_cap = b.durability >= 70 ? 100 : 50;
            if (b.prosperity < pros_cap) {
                const int gain = (b.durability >= 70 && b.level >= 4) ? 2 : 1;
                b.prosperity = std::min(pros_cap, b.prosperity + gain);
            }
        }
    }
}

void apply_city_bombardment(CombatTileSnapshot& target_tile, const ArmyDefinition& attacker_army, int dealt_damage) {
    if (!target_tile.construction) return;
    auto& b = *target_tile.construction;
    if (attacker_army.category == ArmyCategory::artillery || attacker_army.category == ArmyCategory::navy) {
        const int dur_loss = std::clamp(10 + dealt_damage / 4, 12, 32);
        b.durability = std::max(0, b.durability - dur_loss);
        b.prosperity = std::max(0, b.prosperity - 3);
        b.population = std::max(50, b.population - 4);
        target_tile.battlefield_scars |=
            static_cast<std::uint8_t>(attacker_army.category == ArmyCategory::artillery ? 0x03u : 0x02u);
    } else {
        const int dur_loss = std::clamp(4 + dealt_damage / 8, 4, 12);
        b.durability = std::max(0, b.durability - dur_loss);
        b.prosperity = std::max(0, b.prosperity - 1);
        if (b.durability < 30) target_tile.battlefield_scars |= std::uint8_t{0x02u};
    }
}

void apply_city_capture_effects(CombatTileSnapshot& captured_tile) {
    if (!captured_tile.construction) return;
    auto& b = *captured_tile.construction;
    // A09 invariant: capture preserves building durability; applies only bounded shock to prosperity/population.
    b.prosperity = std::max(15, b.prosperity - 8);
    b.population = std::max(50, b.population - std::max(3, (b.population * 3) / 100));
}

ResourceAmounts repair_construction_cost(const ConstructionSnapshot& building) {
    const int lvl = std::max(1, building.level);
    return {25 + lvl * 10, 15 + lvl * 6, 0};
}

bool can_repair_construction(const CombatSnapshot& board, int country_id, int tile_id) {
    if (!board.dynamic_battlefield) return false;
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= board.tiles.size()) return false;
    if (!board.countries.contains(country_id)) return false;
    const auto& tile = board.tiles.at(static_cast<std::size_t>(tile_id));
    if (!tile.active || !tile.construction) return false;
    if (!commands_site(board, country_id, tile_id)) return false;
    const auto& b = *tile.construction;
    if (b.used || b.durability >= 100) return false;
    const auto cost = repair_construction_cost(b);
    const auto& nation = board.countries.at(country_id);
    if (nation.resources.money < cost.money || nation.resources.industry < cost.industry) return false;
    if (board.city_industry) {
        const auto funds = sector_funds(board, country_id, site_sector(board, tile_id));
        if (funds.money < cost.money || funds.industry < cost.industry) return false;
    }
    return true;
}

bool execute_repair_construction(CombatSnapshot& board, int country_id, int tile_id) {
    if (!can_repair_construction(board, country_id, tile_id)) return false;
    auto& tile = board.tiles.at(static_cast<std::size_t>(tile_id));
    auto& b = *tile.construction;
    auto& nation = board.countries.at(country_id);
    const auto cost = repair_construction_cost(b);
    const auto before = nation.resources;
    nation.resources.money = adjust_resource_balance(nation.resources.money, -cost.money);
    nation.resources.industry = adjust_resource_balance(nation.resources.industry, -cost.industry);
    book_sector_transaction(board, country_id, site_sector(board, tile_id), before);
    b.durability = std::min(100, b.durability + 35);
    b.used = true;
    tile.fire = 0;
    if (b.durability >= 70) {
        tile.battlefield_scars &= static_cast<std::uint8_t>(~0x02u);
    }
    return true;
}

} // namespace ew4::rules
