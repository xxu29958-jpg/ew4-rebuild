#include "rules/unit_progression.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>

namespace ew4::rules {
namespace {

struct VeteranLevel {
    std::int32_t healing;
    std::int32_t experience;
};

// Frozen 1.4.50 x86_64 0x22c1c0 / ARM64 0x20c198, row fields +8/+12.
constexpr std::array<VeteranLevel, 6> levels{{
    {0, 0}, {10, 100}, {20, 150}, {30, 220}, {40, 300}, {50, 400}
}};

void require_unit_strength(const CombatUnitSnapshot& unit) {
    // Original loading can retain a zero-strength unit. Presence/removal is
    // decided by the tile's consumer, not inferred from its current strength.
    if (unit.strength < 0 || unit.maximum_strength <= 0 || unit.strength > unit.maximum_strength) {
        throw std::invalid_argument("Unit progression requires valid strength");
    }
}

} // namespace

std::int32_t promote_veteran(CombatUnitSnapshot& unit) {
    require_unit_strength(unit);
    if (unit.veteran_level < 0 || unit.veteran_level > 5) throw std::invalid_argument("Invalid veteran training level");
    if (unit.veteran_level == 5) return 0;
    const auto healing = std::min(levels.at(unit.veteran_level + 1).healing, unit.maximum_strength - unit.strength);
    ++unit.veteran_level;
    unit.strength += healing;
    return healing;
}

bool apply_strength_damage(CombatUnitSnapshot& unit, std::int32_t damage) {
    require_unit_strength(unit);
    if (damage < 0) throw std::invalid_argument("Incoming damage must be nonnegative");
    unit.strength = std::max(0, unit.strength - damage);
    return unit.strength == 0;
}

std::optional<VeteranUpgrade> award_damage_experience(CombatUnitSnapshot& unit,
                                                     const CombatDefinitions& definitions,
                                                     std::int32_t calculated_damage) {
    require_unit_strength(unit);
    if (calculated_damage < 0) throw std::invalid_argument("Credited damage must be nonnegative");
    const auto& definition = definitions.armies.at(unit.definition_index);
    const auto category = static_cast<std::int32_t>(definition.category);
    if (category < 0 || category > 4) throw std::invalid_argument("Invalid army category for veteran progression");

    // Both binaries add a 32-bit word before testing the level. Keep the exact
    // wrap without signed C++ overflow, including at the level cap.
    const auto total = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(unit.damage_experience)
                                                + static_cast<std::uint32_t>(calculated_damage));
    std::optional<VeteranUpgrade> upgrade;
    if (unit.veteran_level >= 0 && unit.veteran_level < 5) {
        const auto& next = levels.at(static_cast<std::size_t>(unit.veteran_level + 1));
        auto threshold = next.experience;
        if (unit.commander) threshold = threshold * 3 / 2;
        if (definition.category == ArmyCategory::navy) threshold *= 2;
        if (total >= threshold) {
            const auto healing = std::min(next.healing, unit.maximum_strength - unit.strength);
            upgrade = VeteranUpgrade{unit.veteran_level, unit.veteran_level + 1, threshold, healing};
        }
    }
    unit.damage_experience = total;
    if (upgrade) {
        unit.damage_experience -= upgrade->experience_spent;
        promote_veteran(unit);
    }
    return upgrade;
}

} // namespace ew4::rules
