#pragma once
#include "rules/ai_tactics.hpp"

namespace ew4::rules {

int garrison_income(const CombatTileSnapshot& tile, const CombatUnitSnapshot& unit,
                    const CombatCountrySnapshot& country, const CombatDefinitions& definitions);
int objective_value(const CombatTileSnapshot& tile);
bool city_entry_threatened(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile,
                           std::span<const std::uint8_t> visible = {});
int threatened_objective(const CombatSnapshot& position, const CombatDefinitions& definitions, int observer, int tile,
                         bool world_front, std::span<const std::uint8_t> visible = {});
// Named by tile so that a casualty or a move immediately changes the available relief.
struct CityGuard {
    int holder = -1;
    int relief = -1;
};
CityGuard assign_city_guard(const CombatSnapshot& position, const CombatDefinitions& definitions,
                            int country, int target, bool must_arrive_now = false,
                            std::uint64_t assigned_reserve = 0,
                            std::span<const std::uint8_t> visible = {});
std::optional<AiPlan> relieve_besieged_city(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                           int country, int city, AiSearchBounds bounds,
                                           std::uint64_t assigned_reserve = 0,
                                           std::span<const std::uint8_t> visible = {});
bool reserve_ai_garrison(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile,
                         bool world_front, std::span<const std::uint8_t> visible = {});

} // namespace ew4::rules
