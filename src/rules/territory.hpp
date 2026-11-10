#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {
struct TerritoryChange {
    std::int32_t tile;
    std::optional<std::int32_t> before;
    std::optional<std::int32_t> after;
    bool operator==(const TerritoryChange&) const = default;
};

void validate_territory_order(const CombatSnapshot& position);

// Writer used inside a command's staged position. Same owner is a no-op;
// changing owner erases the old index and appends to the new country's list.
std::optional<TerritoryChange> change_territory_owner(CombatSnapshot& position,
                                                     std::int32_t tile,
                                                     std::optional<std::int32_t> owner);
} // namespace ew4::rules
