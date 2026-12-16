#pragma once

#include "rules/ai_allegiance.hpp"

namespace ew4::rules::supply {

// These are the local checks shared by settlement and the planning view.
// Callers decide what is observable. Only settlement owns the workshop
// ledger, source priority, replacements and the resulting unit state.
inline bool working_hub(const CombatTileSnapshot& t, bool dynamic, bool observed) {
    return t.construction && t.construction->type < 4 &&
           (!observed || (!t.industry_disrupted && t.fire <= 0 &&
                          (!dynamic || t.construction->durability >= 30)));
}

inline bool projects_screen(int morale, int cooldown, bool transported) {
    return morale != -3 && cooldown <= 0 && !transported;
}

inline bool screen_range(const CombatTileSnapshot& t, const CombatDefinitions& defs) {
    if (!t.unit) return false;
    const auto& army = defs.armies.at(t.unit->definition_index);
    return (t.terrain_id == 1 && army.category == ArmyCategory::navy) ||
           (army.minimum_range <= 1 && army.maximum_range >= 1);
}

inline bool screens(const CombatTileSnapshot& t, const CombatDefinitions& defs) {
    return t.unit && projects_screen(t.unit->morale, t.unit->fort_cooldown, t.unit->transported) &&
           screen_range(t, defs);
}

// Public physical crossing. No permission to traverse or claim is implied.
inline bool physical_crossing(const CombatTileSnapshot& a, const CombatTileSnapshot& b, int edge) {
    if (!b.active) return false;
    const bool sea = b.terrain_id == 1, from_sea = a.terrain_id == 1;
    if (sea && (b.sea_blocked_edges & (1u << ((edge + 3) % 6)))) return false;
    if (from_sea && (a.sea_blocked_edges & (1u << edge))) return false;
    if (sea == from_sea) return true;
    const auto& dock = sea ? b : a;
    return dock.construction && dock.construction->type == 3;
}

// Ownership and fire at the destination are separate. Never consult an
// open-sea country marker for transshipment.
inline bool permits_crossing(const CombatSnapshot& board, int country,
                             const CombatTileSnapshot& a, const CombatTileSnapshot& b, int edge) {
    if (!physical_crossing(a, b, edge)) return false;
    if ((a.terrain_id == 1) == (b.terrain_id == 1)) return true;
    const auto& dock = b.terrain_id == 1 ? b : a;
    if (!uses_theater_diplomacy(board))
        return group_of(board, dock) == board.countries.at(country).relationship_group;
    if constexpr (CandidateDecision::built)
        return dock.country && countries_can_pass(board, country, *dock.country);
    return dock.country && countries_share_supply_port(board, country, *dock.country);
}

inline int step(const CombatTileSnapshot& a, const CombatTileSnapshot& b, int edge,
                bool screened, bool hostile_fort) {
    if (b.terrain_id == 1) return 1 + (screened ? 3 : 0);
    const auto& bridges = a.bridge_edges;
    const auto crossing = a.river_edges & (1u << edge);
    const auto bridged = (bridges[0] | bridges[1] | bridges[2]) & (1u << edge);
    return 1 + (crossing && !bridged) + (b.terrain_id >= 2 && b.terrain_id <= 6) +
           (screened ? 2 : 0) + (hostile_fort ? 2 : 0);
}
} // namespace ew4::rules::supply
