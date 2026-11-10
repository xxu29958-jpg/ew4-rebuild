#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {
// A commander has one owner: an occupied unit while deployed, otherwise this
// reserve. The roster stores IDs only, never a second copy of combat attributes.
struct HeadquartersState {
    bool operator==(const HeadquartersState &) const = default;
    std::int32_t medals = 0;
    std::int32_t refresh_progress = 0;
    std::vector<std::int32_t> commander_roster{};
    std::map<std::int32_t, CommanderSnapshot> reserve_commanders{};
};

bool owns_commander(const HeadquartersState &headquarters, int id);
// Returns false for an unregistered/duplicated owner, without changing state.
bool return_headquarters_commander(CombatUnitSnapshot &unit, HeadquartersState *headquarters);
void validate_commander_ownership(const CombatSnapshot &position, const HeadquartersState &headquarters);
} // namespace ew4::rules
