#pragma once

#include "rules/ai_execution.hpp"
#include "rules/strategy_random.hpp"
#include "runtime/item_stock.hpp"
#include <string>

namespace ew4::runtime {
// One owned simulation state, passed to the existing rules by reference.
// The renderer observes it; persistence restores it without reinitializing
// units, reattaching commanders or reseeding the saved random states.
struct GameState {
    // Immutable content manifest ID supplied by the content loader. Saves
    // require an exact match; definition indices are not portable across packs.
    std::string content_id;
    rules::CombatSnapshot position{};
    rules::BattleRulesContext battle{};
    rules::BattleTurnCursor turn{};
    rules::HeadquartersState headquarters{};
    rules::AiExecutionState ai{};
    rules::AiSearchBounds bounds{};
    rules::BattleRandom battle_random{};
    rules::PlatformRandom platform_random{};
    rules::StrategyRandom strategy_random{};
    // Missing only in older independent saves, which could not trade here.
    // An initialized empty vector means this battle has no stocked shops.
    std::optional<std::vector<BattleItemShop>> item_shops = std::vector<BattleItemShop>{};

    bool operator==(const GameState &other) const {
        return content_id == other.content_id && position == other.position && battle == other.battle &&
               turn == other.turn && headquarters == other.headquarters && ai == other.ai &&
               bounds == other.bounds && battle_random.state() == other.battle_random.state() &&
               platform_random.state() == other.platform_random.state() &&
               strategy_random.state() == other.strategy_random.state() && item_shops == other.item_shops;
    }
};
} // namespace ew4::runtime
