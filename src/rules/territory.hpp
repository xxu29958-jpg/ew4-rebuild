#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {
// Only applies on an actual ownership change. A visit keeps the host.
inline bool transfer_disrupts_industry(bool city_industry, const CombatTileSnapshot& site) noexcept {
    return city_industry && site.construction && site.construction->type != 255;
}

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
