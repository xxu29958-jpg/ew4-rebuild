#pragma once

#include "content/combat_position.hpp"
#include "runtime/campaign_technology.hpp"
#include "runtime/game_state.hpp"
#include <string_view>

namespace ew4::runtime {
std::string resumed_world_music(const GameState& game);
void enable_world_markets(GameState& state);
void assign_theater_commands(GameState& state, std::string_view roster, const rules::CombatDefinitions& definitions);
void prepare_world_command(GameState& state, std::string_view centers);
struct GameRandom {
    rules::BattleRandom battle;
    rules::PlatformRandom platform;
    rules::StrategyRandom strategy{1};
};
// Live scene changes carry both streams. A fresh process starts BattleRandom
// at 1; only the tutorial script explicitly seeds it again. Snapshots retain
// their streams for replay, separate from the player's process lifecycle.
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   GameRandom random, const CampaignTechnologyLevels *technology = nullptr,
                   rules::BattleRuleset ruleset = rules::BattleRuleset::steady);
// Explicit seed entry for controlled fixtures and isolated content trials.
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   std::uint32_t seed, const CampaignTechnologyLevels *technology = nullptr,
                   rules::BattleRuleset ruleset = rules::BattleRuleset::steady);
// Call once when entering a newly created or disk-loaded battle, after carrying
// the career random state. Pause/settings/lifecycle resumes do not enter again.
std::string select_battle_music(GameState &game);
// SceneLoading consumes one tip draw; Battle constructor reseeds platform rand
// from its next result. Called before loading units, then music is selected.
void prepare_battle_entry_random(GameState &game);
// Reconcile the HQ roster on disk entry. Revised battles retain the saved units;
// classic battles perform the original commander reattachment and morale refresh.
void restore_battle_entry_units(GameState& game, const rules::CombatDefinitions& definitions);
// Upgrade absent initial commander/store data from its exact frozen scenario.
// Older independent versions had no battle-shop purchase consumer. Existing
// shop stock, including sold-out slots, is never replaced during this upgrade.
bool restore_initial_battle_content(GameState& game, const reference::BattleData& initial,
                                       const reference::WorldMap& world, const content::CombatCatalog& catalog);
} // namespace ew4::runtime
