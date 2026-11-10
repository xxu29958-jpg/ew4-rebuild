#pragma once

#include "rules/ai_execution.hpp"
#include <string>

namespace ew4::runtime {
// One owned simulation state, passed to the existing rules by reference.
// The renderer observes it; persistence restores it without reinitializing
// units, reattaching commanders or reseeding either random stream.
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

    bool operator==(const GameState &other) const {
        return content_id == other.content_id && position == other.position && battle == other.battle &&
               turn == other.turn && headquarters == other.headquarters && ai == other.ai &&
               bounds == other.bounds && battle_random.state() == other.battle_random.state() &&
               platform_random.state() == other.platform_random.state();
    }
};
} // namespace ew4::runtime
