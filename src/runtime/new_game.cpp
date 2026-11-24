#include <sstream>
#include "rules/ai_front.hpp"
#include "rules/city_simulation.hpp"
#include "runtime/new_game.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/morale.hpp"
#include "rules/theater_diplomacy.hpp"
#include "reference/binary.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace ew4::runtime {
namespace {
std::vector<BattleItemShop> initial_item_shops(const reference::BattleData &initial,
                                             const rules::CombatSnapshot &position,
                                             const rules::CombatDefinitions &definitions) {
    std::vector<BattleItemShop> shops;
    for (const auto &raw : initial.item_store_records) {
        BattleItemShop shop;
        shop.tile = reference::binary::i32(raw, 112);
        position.grid.require_tile(shop.tile);
        if (!position.tiles.at(shop.tile).active)
            throw std::invalid_argument("Battle shop outside active map");
        for (std::size_t i = 0; i < shop.offers.size(); ++i) {
            auto &offer = shop.offers[i];
            offer = {reference::binary::i32(raw, i * 8), reference::binary::i32(raw, i * 8 + 4)};
            if (!((offer.item == -1 && offer.quantity == 0) ||
                  (definitions.items.contains(offer.item) && offer.quantity >= 0 && offer.quantity <= 1)))
                throw std::invalid_argument("Invalid battle shop offer");
        }
        auto existing = std::find_if(shops.begin(), shops.end(),
                                     [&](const auto &entry) { return entry.tile == shop.tile; });
        if (existing == shops.end()) shops.push_back(shop);
        else *existing = shop;
    }
    return shops;
}
} // namespace
bool restore_initial_battle_content(GameState& game, const reference::BattleData& initial,
                                       const reference::WorldMap& world, const content::CombatCatalog& catalog) {
    if (game.item_shops && std::none_of(game.position.countries.begin(), game.position.countries.end(),
                     [](const auto& entry) {
                         return !entry.second.initial_commanders || !entry.second.headquarters_deployment_capacity;
                     })) return false;
    const auto position = content::initialize_combat_snapshot(initial, world, catalog);
    if (initial.kind != reference::PayloadKind::scenario || position.grid.width != game.position.grid.width ||
        position.grid.height != game.position.grid.height || position.countries.size() != game.position.countries.size() ||
        game.bounds.left != initial.header.origin_x() || game.bounds.top != initial.header.origin_y() ||
        game.bounds.right != initial.header.origin_x() + initial.header.width() ||
        game.bounds.bottom != initial.header.origin_y() + initial.header.height())
        throw std::invalid_argument("Initial scenario does not match saved battle");
    for (const auto& [id, country] : game.position.countries) {
        const auto& source = position.countries.at(id);
        if (country.name != source.name || country.army_country_name != source.army_country_name)
            throw std::invalid_argument("Initial scenario country identity does not match");
    }
    // Populate only an explicitly absent pre-shop schema. Never restock a
    // current save or infer inventory from the battle's surviving units.
    if (!game.item_shops)
        game.item_shops = initial_item_shops(initial, position, catalog.definitions);
    for (auto& [id, country] : game.position.countries) {
        if (!country.initial_commanders) country.initial_commanders = position.countries.at(id).initial_commanders;
        if (!country.headquarters_deployment_capacity)
            country.headquarters_deployment_capacity = position.countries.at(id).headquarters_deployment_capacity;
    }
    return true;
}
static std::string battle_music(rules::PlatformRandom& random) {
    return "battle" + std::to_string(random.draw(4) + 1) + ".mp3";
}
std::string resumed_world_music(const GameState& game) {
    auto visual = game.platform_random;
    return battle_music(visual);
}
std::string select_battle_music(GameState &game) {
    return battle_music(game.platform_random);
}
void enable_world_markets(GameState& state) {
    // Capitals and established ports are trading hubs in the 1805 game economy.
    // Preserve other scenario facilities and all prices, ownership and purchasing rules.
    for (auto& tile:state.position.tiles) {
        if (!tile.construction || tile.construction->facility!=0) continue;
        auto& site=*tile.construction;
        if ((site.type==0 && site.capital_id>=0) || (site.type==3 && site.level>=2)) site.facility=1;
    }
}
void assign_theater_commands(GameState& state, std::string_view roster, const rules::CombatDefinitions& definitions) {
    auto& board = state.position;
    const auto& centers = state.battle.command_centers;
    board.city_industry = true;
    if (centers.empty() || board.player_sector >= 0) throw std::invalid_argument("Expected a new theater opening");
    std::istringstream input{std::string(roster)};
    const auto valid_sector = [&](int sector) { return sector >= 0 && static_cast<size_t>(sector) < centers.size(); };
    for (const auto& [id, country] : board.countries) {
        int home;
        if (!(input >> home) || !valid_sector(home)) throw std::invalid_argument("Invalid home theater");
        if (!country.ai_controlled) board.player_sector = home;
    }
    if (board.player_sector < 0) throw std::invalid_argument("Theater opening has no human commander");
    int country, tile, sector;
    while (input >> country) {
        if (!(input >> tile >> sector) || !valid_sector(sector)) throw std::invalid_argument("Invalid corps roster");
        board.grid.require_tile(tile);
        auto& cell = board.tiles.at(tile);
        if (!cell.unit || cell.country != country || cell.unit->command_sector >= 0)
            throw std::invalid_argument("Corps roster disagrees with opening army");
        cell.unit->command_sector = sector;
    }
    if (!input.eof()) throw std::invalid_argument("Invalid corps roster entry");
    for (int i = 0; i < board.grid.tile_count(); ++i) {
        if (board.tiles[i].unit && board.tiles[i].unit->command_sector < 0)
            throw std::invalid_argument("Opening unit has no theater");
        board.geographic_sectors.push_back(static_cast<std::uint8_t>(rules::nearest_sector(board.grid, centers, i)));
    }
    for (const auto& [country,nation] : board.countries)
        rules::allocate_theater_income(board,definitions,country,nation.resources,true);
    rules::initialize_theater_diplomacy(board, definitions, state.battle, state.strategy_random);
    rules::initialize_theater_hegemony(board, state.battle, state.battle.victory_mode != 0);
    rules::initialize_dynamic_battlefield(board, definitions);
}

void prepare_world_command(GameState& state, std::string_view centers) {
    std::istringstream input{std::string(centers)};
    std::vector<int> result;
    for (int tile; input >> tile;) {
        if (tile < 0 || tile >= state.position.grid.tile_count() ||
            std::find(result.begin(),result.end(),tile) != result.end())
            throw std::invalid_argument("Invalid 1805 theater center");
        result.push_back(tile);
    }
    if (!input.eof() || result.size() != 19) throw std::invalid_argument("Expected the 19 world theaters");
    state.battle.command_centers = std::move(result);
    enable_world_markets(state);
}

void prepare_battle_entry_random(GameState &game) {
    game.platform_random.draw(24);
    const auto seed = static_cast<std::uint32_t>(game.platform_random.next());
    game.platform_random = rules::PlatformRandom(seed);
}
void restore_battle_entry_units(GameState& game, const rules::CombatDefinitions& definitions) {
    auto position = game.position;
    for (auto& [id, country] : position.countries)
        rules::reconcile_headquarters_deployments(country, game.headquarters);
    if (position.ruleset == rules::BattleRuleset::steady) {
        // Independent saves already contain resolved commanders and unit actions.
        // Detaching and reattaching a wounded general here rounds its HP down on every load.
        game.position = std::move(position);
        return;
    }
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
                   std::uint32_t seed, const CampaignTechnologyLevels *technology, rules::BattleRuleset ruleset) {
    return new_game(battle, world, catalog, std::move(content_id), mode, chosen_country,
                    GameRandom{rules::BattleRandom(std::bit_cast<std::int32_t>(seed)),
                               rules::PlatformRandom(seed),
                               rules::StrategyRandom(seed)}, technology, ruleset);
}
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   GameRandom random, const CampaignTechnologyLevels *technology, rules::BattleRuleset ruleset) {
    if (mode != 1 && mode != 2 && mode != 4)
        throw std::invalid_argument("Only offline scenario modes are supported");
    GameState next;
    next.content_id = std::move(content_id);
    next.position = content::initialize_combat_snapshot(battle, world, catalog);
    next.position.ruleset = rules::offline_battle_rules(mode, ruleset);
    next.item_shops = initial_item_shops(battle, next.position, catalog.definitions);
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
    next.strategy_random = random.strategy;
    rules::begin_battle_turn(next.position, catalog.definitions, next.battle, next.turn, next.battle_random,
                             &next.strategy_random);
    return next;
}
} // namespace ew4::runtime
