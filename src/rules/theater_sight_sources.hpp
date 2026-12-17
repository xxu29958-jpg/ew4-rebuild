#pragma once

#include "rules/ai_allegiance.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace ew4::rules::belief_detail {

// Sight propagation reads power and location only. National flags are
// predicates on sources. They must never be treated as another tile.
template<class Visit>
void visit_sight_sources(const CombatSnapshot& board, const CombatDefinitions& defs, int observer, Visit source) {
    for (const auto& [id, nation] : board.countries) {
        if (id != observer && !countries_allied(board, observer, id)) continue;
        const auto inspect = [&](int tile) {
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
        };
        for (int tile : nation.territory_order) inspect(tile);
        visit_guest_posts(board, id, inspect);
    }
}

// A digest is useful for downstream telemetry but cannot certify a right
// to see a location. Preserve the exact input to the common propagator.
struct SightInput {
    struct Source {
        int tile;
        int radius;
        bool operator==(const Source&) const = default;
    };
    HexGrid grid{};
    int count{};
    int observer{-1};
    std::vector<Source> sources;
    bool operator==(const SightInput&) const = default;

    void read(const CombatSnapshot& board, const CombatDefinitions& defs, int country) {
        grid = board.grid;
        count = static_cast<int>(board.tiles.size());
        observer = country;
        sources.clear();
        visit_sight_sources(board, defs, country, [&](int tile, int radius) {
            sources.push_back({tile, radius});
        });
    }
    std::vector<std::uint8_t> expand() const;
};

} // namespace ew4::rules::belief_detail
