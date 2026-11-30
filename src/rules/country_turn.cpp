#include "rules/country_turn.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/city_simulation.hpp"
#include "rules/field_supply.hpp"
#include "rules/attack_targets.hpp"
#include "rules/resources.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace ew4::rules {
namespace {
int add_word(int left, int right) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
}
int scale_income(int value, float multiplier) {
    const float product = static_cast<float>(value) * multiplier;
    // Out-of-range conversion differs across original ABIs; never invoke C++ UB
    // or disguise an unsupported value as zero income.
    if (!std::isfinite(product) || product < -2147483648.0f || product >= 2147483648.0f) {
        throw std::overflow_error("Income conversion exceeds signed 32-bit range");
    }
    return static_cast<int>(product);
}
int technology_income(int level, int step) {
    return level >= 1 && level <= 3 ? level * step : 0;
}
void consume_food(CombatCountrySnapshot& country, int consumption) {
    const int food = country.resources.food;
    if (consumption <= food) {
        country.resources.food = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(food) - static_cast<std::uint32_t>(consumption));
        country.morale_pressure = 0;
        return;
    }
    const float supplied = static_cast<float>(food) / static_cast<float>(consumption);
    if (supplied >= 0.75f) country.morale_pressure = 1;
    else if (supplied >= 0.5f) country.morale_pressure = 2;
    else if (supplied >= 0.25f) country.morale_pressure = 3;
    else country.morale_pressure = 4;
    country.resources.food = 0;
}
bool expands(const CombatTileSnapshot& tile) {
    if (!tile.construction) return false;
    const auto& building = *tile.construction;
    return (building.type == 0 && building.level > 3)
        || (building.type == 1 && building.level > 2)
        || (building.type == 2 && building.level > 1);
}
} // namespace

float commander_income_multiplier(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions) {
    if (!unit.commander) return 1.0f;
    float multiplier = 1.0f;
    if (commander_has_skill(definitions,unit,24)) multiplier = 1.8f;
    else if (commander_has_skill(definitions,unit,23)) multiplier = 1.4f;
    // Original chooses the greatest matching equipment value, then max with
    // the skill multiplier. The business ability and target category are unused.
    for (const int id : unit.commander->items) {
        if (id < 0) continue;
        const auto& item = definitions.items.at(id);
        if (item.function == 3) multiplier = std::max(multiplier,static_cast<float>(item.value) / 100.0f);
    }
    return multiplier;
}

ResourceAmounts tile_income(const CombatTileSnapshot& tile, const CombatDefinitions& definitions, bool dynamic_battlefield) {
    ResourceAmounts result{};
    if (tile.industry_disrupted) return result;
    if (tile.construction) {
        const auto& building = *tile.construction;
        const auto& levels = definitions.construction_income.at(building.type);
        if (building.level > 0 && static_cast<std::size_t>(building.level) <= levels.size()) {
            result = levels.at(static_cast<std::size_t>(building.level - 1));
        }
        if (building.type == 0 && building.capital_id >= 0) {
            const auto capital = definitions.capital_tax.find(building.capital_id);
            if (capital != definitions.capital_tax.end()) result.money = capital->second;
        }
        if (dynamic_battlefield) {
            const int permille = city_income_permille(building);
            result.money = static_cast<int>((static_cast<std::int64_t>(result.money) * permille) / 1000);
            result.industry = static_cast<int>((static_cast<std::int64_t>(result.industry) * permille) / 1000);
            result.food = static_cast<int>((static_cast<std::int64_t>(result.food) * permille) / 1000);
        }
    }
    if (!tile.guest_country && tile.unit && tile.unit->commander) {
        const float multiplier = commander_income_multiplier(*tile.unit,definitions);
        result.money = scale_income(result.money,multiplier);
        result.industry = scale_income(result.industry,multiplier);
        result.food = scale_income(result.food,multiplier);
    }
    return result;
}

ResourceAmounts country_income(const CombatSnapshot& position, const CombatDefinitions& definitions, int country_id) {
    const auto& country = position.countries.at(country_id);
    ResourceAmounts result{};
    for (int id : country.territory_order) {
        const auto income = tile_income(position.tiles.at(static_cast<std::size_t>(id)), definitions, position.dynamic_battlefield);
        result.money = add_word(result.money,income.money);
        result.industry = add_word(result.industry,income.industry);
        result.food = add_word(result.food,income.food);
    }
    result.money = add_word(scale_income(result.money,country.income_multiplier),technology_income(country.income_technology.money,20));
    result.industry = add_word(scale_income(result.industry,country.income_multiplier),technology_income(country.income_technology.industry,10));
    result.food = add_word(result.food,technology_income(country.income_technology.food,10));
    const int administration = country.reform_level(ReformTrack::admin_mob);
    result.money = add_word(result.money,technology_income(administration,10));
    result.industry = add_word(result.industry,technology_income(administration,6));
    result.food = add_word(result.food,technology_income(administration,6));
    return result;
}

int country_food_consumption(const CombatSnapshot& position, const CombatDefinitions& definitions, int country_id) {
    int total = 0;
    for (int id : formation_tiles(position, country_id)) {
        const auto& unit = position.tiles.at(static_cast<std::size_t>(id)).unit;
        if (unit) total = add_word(total,ordnance_spec(unit->equipment).extra_food_draw);
        if (unit && !commander_has_skill(definitions,*unit,22)) {
            total = add_word(total,definitions.armies.at(unit->definition_index).consumption);
        }
    }
    return total;
}

void allocate_theater_income(CombatSnapshot& board, const CombatDefinitions& definitions, int country,
                             ResourceAmounts credited, bool opening) {
    auto& nation = board.countries.at(country);
    std::map<int,ResourceAmounts> weights;
    std::map<int,int> need;
    ResourceAmounts total{};
    for (int id : nation.territory_order) {
        const auto& tile = board.tiles[id];
        if (tile.construction && tile.construction->type != 255) {
            auto& local = weights[board.geographic_sectors.at(id)];
            const auto income = tile_income(tile, definitions, board.dynamic_battlefield);
            local.money += income.money;
            local.industry += income.industry;
            total.money += income.money;
            total.industry += income.industry;
        }
    }
    for (int id : formation_tiles(board, country)) {
        const auto& unit = *board.tiles[id].unit;
        const auto& army = definitions.armies.at(unit.definition_index);
        need[unit.command_sector] += 1 + (unit.maximum_strength - unit.strength) / 10;
        if (opening) {
            const int weight = std::max(1, army.consumption);
            auto& local = weights[unit.command_sector];
            local.money += weight;
            local.industry += weight;
            total.money += weight;
            total.industry += weight;
        }
    }
    // The following amounts are claims on the one credited national balance.
    // Tax and rounding remainders stay in the national reserve.
    ResourceAmounts reserve = nation.resources;
    for (const auto& [sector,weight] : weights) {
        auto& local = nation.sector_budgets[sector];
        if (total.money && credited.money > 0) local.money += int(3LL * credited.money * weight.money / (4LL * total.money));
        if (total.industry && credited.industry > 0) local.industry += int(3LL * credited.industry * weight.industry / (4LL * total.industry));
    }
    if (!opening) {
        // Prevent quiet colonial/interior AI sectors (and extreme late-game overflow in player_sector above a generous
        // 1100g / 550i war chest) from locking national treasury up to the 9999 cap and starving sister theaters/markets.
        for (auto& [sector, local] : nation.sector_budgets) {
            if (!nation.ai_controlled && sector == board.player_sector) {
                if (local.money > 1100) local.money = 1100;
                if (local.industry > 550) local.industry = 550;
                continue;
            }
            if (local.money > 380) local.money = 380;
            if (local.industry > 170) local.industry = 170;
        }
    }
    for (const auto& [sector,local] : nation.sector_budgets) {
        reserve.money -= local.money;
        reserve.industry -= local.industry;
    }
    if (reserve.money < 0 || reserve.industry < 0) throw std::logic_error("Theater claims exceed national balance");
    nation.support_sector = -1;
    nation.support_grant = {};
    int best = 0;
    for (const auto& [sector,pressure] : need) {
        const auto funds = sector_funds(board,country,sector);
        int directive_bonus = nation.front.sector == sector ? 5 : 0;
        if (const auto found = nation.theater_directives.find(sector); found != nation.theater_directives.end()) {
            directive_bonus = found->second.priority / 12 + (found->second.mission == FrontMission::defend ? 6 : 2);
        }
        const int value = pressure + directive_bonus - funds.industry / 8;
        if (value > best) { best = value; nation.support_sector = sector; }
    }
    if (nation.support_sector >= 0) {
        auto& recipient = nation.sector_budgets[nation.support_sector];
        nation.support_grant.money = std::min(reserve.money, 12 + best);
        nation.support_grant.industry = std::min(reserve.industry, 3 + best / 2);
        recipient.money += nation.support_grant.money;
        recipient.industry += nation.support_grant.industry;
        reserve.money -= nation.support_grant.money;
        reserve.industry -= nation.support_grant.industry;
    }
    if (!opening) {
        // Retain a bounded diplomatic/contingency national reserve; disburse surplus idle treasury into active sectors
        // and directive floors so long campaigns fund multi-theater recruitment instead of hoarding gold.
        const int keep_money = std::min(reserve.money, 140);
        const int keep_industry = std::min(reserve.industry, 45);
        int extra_money = std::max(0, reserve.money - keep_money);
        int extra_industry = std::max(0, reserve.industry - keep_industry);
        for (const auto& [sector, dir] : nation.theater_directives) {
            if (!nation.ai_controlled && sector == board.player_sector) continue;
            auto& local = nation.sector_budgets[sector];
            if (local.money < dir.budget_floor.money && extra_money > 0) {
                const int grant_m = std::min(extra_money, dir.budget_floor.money - local.money);
                local.money += grant_m;
                extra_money -= grant_m;
            }
            if (local.industry < dir.budget_floor.industry && extra_industry > 0) {
                const int grant_i = std::min(extra_industry, dir.budget_floor.industry - local.industry);
                local.industry += grant_i;
                extra_industry -= grant_i;
            }
        }
        if (extra_money > 0) {
            // Ensure grain-importing markets (facility == 1) in low-unit rear sectors have liquid funds scaled to
            // actual multi-batch ration shortfall (up to 5x250 food trades = 800 gold), preventing gold-rich empires
            // with 100+ regiments (e.g. Qing China, Portugal, Britain) from starving.
            const int upkeep = country_food_consumption(board, definitions, country);
            const int post_upkeep_food = std::max(0, nation.resources.food - upkeep);
            const int ration_target = (nation.resources.money >= 600 ? 3 : 2) * upkeep;
            if (upkeep > 0 && post_upkeep_food < ration_target) {
                const int deficit = ration_target - post_upkeep_food;
                const int needed_trades = std::clamp((deficit + 249) / 250, 1, 5);
                const int target_market_money = needed_trades * 160;
                int market_sec = -1;
                for (int id : nation.territory_order) {
                    const auto& tile = board.tiles[id];
                    if (!tile.active || !tile.construction || tile.construction->facility != 1) continue;
                    const int sec = board.geographic_sectors.at(id);
                    if (!nation.ai_controlled && sec == board.player_sector && market_sec >= 0) continue;
                    market_sec = sec;
                    if (nation.ai_controlled || sec != board.player_sector) break;
                }
                if (market_sec >= 0) {
                    auto& m_local = nation.sector_budgets[market_sec];
                    const int needed_m = std::max(0, target_market_money - m_local.money);
                    const int grant_m = std::min(extra_money, needed_m);
                    m_local.money += grant_m;
                    extra_money -= grant_m;
                }
            }
        }
        if ((extra_money > 0 || extra_industry > 0) && !need.empty()) {
            std::int64_t total_need = 0;
            for (const auto& [sector, n] : need) {
                (void)sector;
                total_need += std::max(1, n);
            }
            if (total_need > 0) {
                const int pool_m = extra_money;
                const int pool_i = extra_industry;
                for (const auto& [sector, n] : need) {
                    const int w = std::max(1, n);
                    auto& local = nation.sector_budgets[sector];
                    const int dm = std::min(extra_money, static_cast<int>(1LL * pool_m * w / total_need));
                    const int di = std::min(extra_industry, static_cast<int>(1LL * pool_i * w / total_need));
                    local.money += dm;
                    local.industry += di;
                    extra_money -= dm;
                    extra_industry -= di;
                }
            }
        }
    }
}

CountryTurnStart begin_country_turn(CombatSnapshot& position, const CombatDefinitions& definitions, int country_id, int round) {
    validate_territory_order(position);
    auto next = position;
    auto& country = next.countries.at(country_id);
    CountryTurnStart result;
    if (next.ruleset == BattleRuleset::steady) country.last_food_paid = 0;
    country.turn_started = true;
    country.turn_flag78 = false;
    if (!next.depots.empty() || !next.consignments.empty()) settle_field_supply(next,definitions,country_id,round);
    if (next.dynamic_battlefield) advance_city_turn(next, definitions, country_id, round);
    if (round > 1) {
        const auto before_income = country.resources;
        result.income = country_income(next,definitions,country_id);
        country.resources.money = adjust_resource_balance(country.resources.money,result.income.money);
        country.resources.industry = adjust_resource_balance(country.resources.industry,result.income.industry);
        country.resources.food = adjust_resource_balance(country.resources.food,result.income.food);
        if (next.city_industry) {
            const ResourceAmounts credited{country.resources.money - before_income.money,
                country.resources.industry - before_income.industry, 0};
            allocate_theater_income(next,definitions,country_id,credited,false);
        }
        result.food_consumed = country_food_consumption(next,definitions,country_id);
        const int food_before = country.resources.food;
        consume_food(country,result.food_consumed);
        if (next.ruleset == BattleRuleset::steady) country.last_food_paid = food_before - country.resources.food;
    }
    // Never hold an iterator into territory_order while expansion appends to it.
    for (std::size_t cursor = 0; cursor < country.territory_order.size(); ++cursor) {
        const int id = country.territory_order[cursor];
        auto& tile = next.tiles.at(static_cast<std::size_t>(id));
        if (expands(tile)) {
            for (int neighbor : next.grid.neighbors(id)) {
                if (neighbor < 0) continue;
                const auto& adjacent = next.tiles.at(static_cast<std::size_t>(neighbor));
                if (!adjacent.active || adjacent.terrain_id == 1 || adjacent.unit || adjacent.objective != 0) continue;
                if (adjacent.construction && adjacent.construction->type != 4) continue;
                if (uses_theater_diplomacy(next) && adjacent.country) continue;
                if (const auto change = change_territory_owner(next,neighbor,country_id)) {
                    result.territory_changes.push_back(*change);
                }
            }
        }
        if (tile.construction) tile.construction->used = false;
    }
    for (int id : formation_tiles(next, country_id)) {
        result.refreshed_units.emplace_back(id,begin_unit_turn(*next.tiles[id].unit,definitions,country,round));
    }
    refresh_country_attack_cache(next,definitions,country_id);
    position = std::move(next);
    return result;
}

void finish_country_turn(CombatSnapshot& position, const CombatDefinitions& definitions, int country_id, BattleRandom& random) {
    validate_territory_order(position);
    auto next = position;
    auto next_random = random;
    auto& country = next.countries.at(country_id);
    if (next.city_industry) settle_theater_support(next,definitions,country_id);
    for (int id : country.territory_order) {
        finish_tile_turn(next,definitions,id,next_random,country_id);
        next.tiles.at(id).industry_disrupted = false;
    }
    for (int id : next.guest_tiles)
        if (next.tiles[id].guest_country == country_id) finish_tile_turn(next,definitions,id,next_random,country_id);
    for (auto& cooldown : country.card_cooldowns) if (cooldown > 0) --cooldown;
    country.turn_started = false;
    position = std::move(next);
    random = next_random;
}

} // namespace ew4::rules
