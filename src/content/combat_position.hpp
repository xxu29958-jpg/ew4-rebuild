#pragma once

#include "content/combat_catalog.hpp"
#include "reference/battle_data.hpp"
#include "rules/battle_outcome.hpp"

namespace ew4::content {

// Materializes the verified combat/movement subset of a parsed BTL or save.
// Country keys are record ordinals, never relationship groups. Input records
// remain untouched, including unresolved fields. This is not a complete saved
// game restoration: events, economy, HQ progression and action state are absent.
// A unit requiring an HQ commander is rejected until that source is supported.
rules::CombatSnapshot initialize_combat_snapshot(const reference::BattleData& battle,
                                                const reference::WorldMap& world,
                                                const CombatCatalog& catalog);

// Mode/round belong to the surrounding scenario/save session, not BTL terrain.
rules::BattleRulesContext initialize_battle_rules(const reference::BattleData& battle,
                                                 std::int32_t game_mode, std::int32_t round);
} // namespace ew4::content
