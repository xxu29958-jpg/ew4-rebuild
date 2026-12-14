#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules::damage_detail {

// Both clients supply only the direction, participants and terrain they can
// represent. Ownership, cover, visibility and random draws stay at the caller.
struct Site {
    int construction; // -1 for no structure
    bool sea;
    bool vegetation;
};

struct Source {
    ArmyCategory category;
    int weapon;
    int type;
    OrdnanceId equipment;
    bool maritime_training;
    bool fort_bonus;
};

struct Target {
    ArmyCategory category;
    OrdnanceId equipment;
    bool naval_defense;
};

inline float direction_factor(const Source& source, const Target& target,
                              const Site& from, const Site& to, bool counterattack) noexcept {
    constexpr std::array<std::array<float, 5>, 6> weapon_factors{{
        {1.0f, 1.0f, 1.0f, 0.9f, 0.8f},
        {1.0f, 1.0f, 1.0f, 1.25f, 1.2f},
        {1.3f, 1.45f, 1.0f, 0.9f, 0.8f},
        {0.95f, 0.85f, 0.95f, 1.25f, 1.2f},
        {1.1f, 1.2f, 1.0f, 1.5f, 1.5f},
        {1.0f, 1.0f, 1.0f, 0.9f, 0.8f}
    }};
    float factor = weapon_factors[static_cast<std::size_t>(source.weapon)]
                                 [static_cast<std::size_t>(target.category)];
    if (from.sea && source.category != ArmyCategory::navy && !source.maritime_training) factor *= 0.8f;
    const bool fort = target.category == ArmyCategory::fort;
    if (source.equipment == OrdnanceId::gribeauval_carriage) factor *= 1.14f;
    if (source.equipment == OrdnanceId::siege_mortar && (to.construction >= 0 || fort)) factor *= 1.45f;
    if (source.equipment == OrdnanceId::rifled_carbine && (from.vegetation || from.construction >= 0))
        factor *= 1.18f;
    if (source.equipment == OrdnanceId::heavy_cuirass) factor *= 1.12f;
    if (target.equipment == OrdnanceId::heavy_cuirass) factor *= 0.82f;
    if (target.category == ArmyCategory::navy && target.naval_defense) factor *= 0.9f;
    if (fort && source.fort_bonus) factor *= 1.5f;
    if (source.type == 12) {
        if (fort) factor *= 1.8f;
        else if (to.construction >= 0) {
            // The counterattack checks the source type after checking that
            // the target has a building. Preserve the original asymmetry.
            if ((counterattack ? from : to).construction != 4) factor *= 1.4f;
        }
    }
    if (source.type == 21) {
        if (target.category == ArmyCategory::navy) factor += factor;
        else if (!to.sea) factor *= 0.5f;
    }
    return factor;
}

struct AttackFaces {
    std::int64_t minimum, maximum;
    bool steady;
};

inline AttackFaces attack_faces(const CombatDefinitions& defs, const CombatUnitSnapshot& unit,
                                const ArmyDefinition& type) {
    const auto category = static_cast<std::size_t>(type.category);
    AttackFaces faces{type.minimum_attack, type.maximum_attack, false};
    if (category < 3) {
        constexpr std::array<int, 3> minimum_skills{13, 11, 7};
        constexpr std::array<int, 3> maximum_skills{12, 10, 8};
        faces.steady = commander_has_skill(defs, unit, minimum_skills[category]);
        if (faces.steady) ++faces.minimum;
        if (commander_has_skill(defs, unit, maximum_skills[category])) ++faces.maximum;
    }
    return faces;
}

inline bool full_rolls(const CombatDefinitions& defs, const CombatUnitSnapshot& unit, ArmyCategory category) {
    return (category == ArmyCategory::infantry && commander_has_skill(defs, unit, 15))
        || commander_has_item_function(defs, unit, 4);
}

inline bool ignores_terrain(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                            ArmyCategory category) {
    if (category == ArmyCategory::infantry) return commander_has_skill(definitions, unit, 14);
    if (category == ArmyCategory::cavalry) return commander_has_skill(definitions, unit, 9);
    if (category == ArmyCategory::artillery) return commander_has_skill(definitions, unit, 5);
    return false;
}

} // namespace ew4::rules::damage_detail
