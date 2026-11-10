#include "rules/item_action.hpp"
#include "rules/morale.hpp"
#include "rules/unit_turn.hpp"

namespace ew4::rules {
bool can_use_item(const CombatUnitSnapshot &unit, const CombatDefinitions &definitions, int item) {
    if (unit.movement <= 0 && (unit.fort_cooldown > 0 || unit.attack_blocked))
        return false;
    const auto found = definitions.items.find(item);
    if (found == definitions.items.end())
        return false;
    switch (found->second.function) {
    case 6:
        return unit.morale <= 0;
    case 7:
        return unit.morale < 0;
    case 8:
        return unit.strength != unit.maximum_strength;
    default:
        return false;
    }
}
bool use_item(CombatUnitSnapshot &unit, const CombatDefinitions &definitions, int item) {
    if (!can_use_item(unit, definitions, item))
        return false;
    auto next = unit;
    const auto &definition = definitions.items.at(item);
    if (definition.function == 8)
        restore_unit_strength(next, definition.value);
    else
        set_morale(next, definitions, definition.function == 6 ? 1 : 0);
    next.movement = 0;
    next.attack_blocked = true;
    unit = std::move(next);
    return true;
}
} // namespace ew4::rules
