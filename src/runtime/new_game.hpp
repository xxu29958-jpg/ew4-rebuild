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
// SceneLoading consumes one tip draw; Battle constructor reseeds platform rand
// from its next result. Called before loading units, then music is selected.
void prepare_battle_entry_random(GameState &game);
// Apply original unit loading once when entering a disk-loaded battle. Pure
// snapshot reads, pause/settings and foreground callbacks must not call this.
// HQ objects already contain the current authoritative profile, including edits
// made outside the battle. RNG, queued actions and saved unit flags are retained.
void restore_battle_entry_units(GameState& game, const rules::CombatDefinitions& definitions);
// Upgrade only absent metadata from its exact frozen scenario. Never inspect
// surviving units to guess the original roster or overwrite an existing cache.
bool restore_initial_country_commanders(GameState& game, const reference::BattleData& initial,
                                       const reference::WorldMap& world, const content::CombatCatalog& catalog);
} // namespace ew4::runtime
