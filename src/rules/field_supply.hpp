#pragma once
#include "rules/combat_inputs.hpp"
#include <span>

namespace ew4::rules {
inline constexpr int theater_land_supply_limit = 8;
inline constexpr int theater_sea_supply_limit = 16;
inline constexpr int next_isolation(int previous, bool connected) {
    return connected ? 0 : previous >= 3 ? 4 : previous + 1;
}
inline constexpr std::array field_equipment{OrdnanceId::gribeauval_carriage,OrdnanceId::siege_mortar,
    OrdnanceId::rifled_carbine,OrdnanceId::heavy_cuirass,OrdnanceId::copper_sheathing};
bool can_develop(const CombatSnapshot& board, int country, int tile, ReformTrack track);
bool develop_country(CombatSnapshot& board, int country, int tile, ReformTrack track);
int field_industry_cost(const CombatCountrySnapshot& nation, OrdnanceId item);
bool fits_field_unit(OrdnanceId item, ArmyCategory category);
bool can_manufacture(const CombatSnapshot& board, int country, int tile, OrdnanceId item);
bool order_manufacture(CombatSnapshot& board, int country, int tile, OrdnanceId item, int round);
// Returns a route from a friendly stockpile to this unit. Hostile control or a missing
// port breaks the chain. No money is charged for supplies that are already in stock.
std::vector<int> find_supply_route(const CombatSnapshot& board, int country, int target, OrdnanceId item);
bool dispatch_equipment(CombatSnapshot& board, const CombatDefinitions& defs, int country, int target,
                        OrdnanceId item);
int interrupted_link(const CombatSnapshot& board, const Consignment& cargo);
int interrupted_link(const CombatSnapshot& board, const Consignment& cargo,
                     std::span<const std::uint8_t> visible);
void settle_theater_support(CombatSnapshot& board, const CombatDefinitions& definitions, int country);
void settle_field_supply(CombatSnapshot& board, const CombatDefinitions& defs, int country, int round);
} // namespace ew4::rules
