#pragma once

#include "rules/ai_allegiance.hpp"

#include <algorithm>

namespace ew4::rules::belief_detail {

// The tactical cache and the actual sight expansion must use identical observers,
// including allied posts, guest forces and owned tiles without a scout.
template<class VisitCountry, class VisitSource>
void visit_sight_sources(const CombatSnapshot& board, const CombatDefinitions& defs, int observer,
                         VisitCountry country, VisitSource source) {
    for (const auto& [id, nation] : board.countries) {
        (void)nation;
        if (id != observer && !countries_allied(board, observer, id)) continue;
        country(id);
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
            int radius = cell.country == id && cell.construction && cell.construction->type != 4
                             ? (id == observer ? 4 : 3)
                             : 0;
            if (cell.unit && cell.force_country() == id) {
                const auto category = defs.armies.at(cell.unit->definition_index).category;
                const bool scout = category == ArmyCategory::cavalry || category == ArmyCategory::navy;
                radius = std::max(radius, scout ? (id == observer ? 6 : 5) : 4);
            }
            source(tile, radius);
        }
    }
}

} // namespace ew4::rules::belief_detail
