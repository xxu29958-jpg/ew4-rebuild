#pragma once

#include "content/combat_position.hpp"
#include "runtime/campaign_technology.hpp"
#include "runtime/game_state.hpp"

namespace ew4::runtime {
// Shared by Android and the content integration runner. This opens an offline
// scenario; original profile unlocks and HQ deployment are still separate work.
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   std::uint32_t seed, const CampaignTechnologyLevels *technology = nullptr);
// Call once when entering a newly created or disk-loaded battle, after carrying
// the career random state. Pause/settings/lifecycle resumes do not enter again.
std::string select_battle_music(GameState &game);
// Upgrade only absent metadata from its exact frozen scenario. Never inspect
// surviving units to guess the original roster or overwrite an existing cache.
bool restore_initial_country_commanders(GameState& game, const reference::BattleData& initial,
                                       const reference::WorldMap& world, const content::CombatCatalog& catalog);
} // namespace ew4::runtime
