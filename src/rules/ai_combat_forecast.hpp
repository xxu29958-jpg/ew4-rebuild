#pragma once
#include "rules/ai_tactics.hpp"

namespace ew4::rules {

std::optional<SteadyAttack> preferred_ai_attack(const DamageExchangeInput& exchange);
int ready_support_damage(const CombatSnapshot& position, const CombatDefinitions& definitions,
                         int country, int lead, int target,
                         std::span<const std::uint8_t> visible = {});
int exchange_value(const CombatSnapshot& position, const CombatDefinitions& definitions,
                   int from, int target, int own_group, int supporting_damage,
                   std::span<const std::uint8_t> visible = {},
                   const TileRelocation* reloc = nullptr);
std::optional<AiPlan> better_opening_shot(const CombatSnapshot& current,
                                        const CombatDefinitions& definitions, int country, int lead,
                                        int landing, int target,
                                        std::span<const std::uint8_t> visible = {},
                                        const TileRelocation* lead_reloc = nullptr);

inline std::optional<AiPlan> better_opening_shot(const CombatSnapshot& current,
                                                 const CombatSnapshot& firing_board,
                                                 const CombatDefinitions& definitions, int country, int lead,
                                                 int landing, int target,
                                                 std::span<const std::uint8_t> visible = {}) {
    (void)firing_board;
    const TileRelocation reloc{lead, landing, country,
                               lead != landing && landing >= 0 &&
                                   static_cast<std::size_t>(landing) < current.tiles.size() &&
                                   current.tiles[static_cast<std::size_t>(landing)].country != country};
    return better_opening_shot(current, definitions, country, lead, landing, target, visible,
                               lead != landing ? &reloc : nullptr);
}

} // namespace ew4::rules
