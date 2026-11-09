#pragma once

#include "rules/combat_inputs.hpp"

#include <istream>
#include <string>
#include <string_view>
#include <utility>

namespace ew4::content {

struct ArmyProfile {
    std::size_t definition_index;
    std::int32_t base_strength;
    std::int32_t movement;
    std::int32_t consumption;
};

struct CommanderProfile {
    std::int32_t rank;
    std::int32_t nobility_rank;
    std::int32_t training;
    std::array<std::int32_t, 7> abilities;
    std::array<std::int32_t, 2> items;
};

// Verified combat content only. Scenario/HQ progression, graphics, events and
// economy still need their own consumers; this is not a whole-game catalog.
struct CombatCatalog {
    rules::CombatDefinitions definitions;
    using ArmySet = std::map<std::pair<std::int32_t, std::int32_t>, ArmyProfile>;
    std::map<std::string, ArmySet, std::less<>> army_sets;
    std::map<std::string, std::string, std::less<>> army_aliases;
    std::map<std::int32_t, CommanderProfile> commander_profiles;
    std::map<std::int32_t, std::int32_t> terrain_movement;
    // Map terrain ID -> tile variant -> original XML n (default 1).
    std::map<std::int32_t, std::vector<std::int32_t>> terrain_variant_counts;

    // An absent country uses "others", as in the original. A valid but absent
    // type/grade is null; it never falls back to another type or grade.
    const ArmyProfile* find_army(std::string_view country, std::int32_t type, std::int32_t grade) const;
    rules::CommanderSnapshot make_scenario_commander(std::int32_t id) const;
};

CombatCatalog read_combat_catalog(std::istream& stream);

} // namespace ew4::content
