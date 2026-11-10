#pragma once

#include "content/combat_position.hpp"
#include "runtime/game_state.hpp"
#include "runtime/campaign_technology.hpp"

namespace ew4::runtime {
// Shared by Android and the content integration runner. This opens an offline
// scenario; original profile unlocks and HQ deployment are still separate work.
GameState new_game(const reference::BattleData &battle, const reference::WorldMap &world,
                   const content::CombatCatalog &catalog, std::string content_id, int mode, int chosen_country,
                   std::uint32_t seed, const CampaignTechnologyLevels* technology = nullptr);
} // namespace ew4::runtime
