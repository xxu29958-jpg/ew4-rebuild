#pragma once

#include "rules/ai_allegiance.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/movement_step.hpp"

#include <stdexcept>

namespace ew4::rules::movement_detail {

inline constexpr std::size_t search_capacity = 4000;
inline bool sea(const CombatTileSnapshot& tile) { return tile.terrain_id == 1; }

inline std::optional<int> occupant(const CombatTileSnapshot& cell, int tile, const MovementQuery& q, bool theater) {
    for (const auto& change : q.occupancy) if (change.tile == tile) return change.force_country;
    if (!cell.unit) return {};
    if (!cell.country) throw std::invalid_argument("Occupied movement tile has no country");
    return theater ? cell.force_country() : cell.country;
}

inline void require_view(const CombatSnapshot& board, std::span<const std::uint8_t> view) {
    if (view.size() != board.tiles.size() || view.size() != static_cast<std::size_t>(board.grid.tile_count()))
        throw std::invalid_argument("A movement observation must cover the entire grid");
}

inline void check_query(const CombatSnapshot& board, const MovementQuery& q) {
    if (q.visibility_mode > MovementVisibilityMode::fog_mask_units)
        throw std::invalid_argument("Unknown movement visibility mode");
    if (!q.visible.empty()) require_view(board, q.visible);
}

inline bool observes(const CombatSnapshot& board, const MovementQuery& q, int id) {
    if (q.visibility_mode == MovementVisibilityMode::unrestricted) return true;
    if (!q.visible.empty()) return q.visible[static_cast<std::size_t>(id)] > 0;
    // Empty default queries are used for settlement. An explicit theater
    // forecast without observations has only the public map.
    return !board.city_industry || q.visibility_mode != MovementVisibilityMode::fog_mask_units;
}

// The unit may have a different owner than its host. Both the single-edge
// and prepared lookups go through this rule, with the same observation mask.
template<class Allows, class BasicCost>
int entry(const CombatSnapshot& board, const MovementQuery& q, int destination, int direction,
          ArmyCategory category, bool transported, bool geography, bool theater, bool forecast,
          Allows allows, BasicCost basic_cost) {
    if (!q.active_country) return -1;
    const auto& tile = board.tiles[static_cast<std::size_t>(destination)];
    const bool observed = observes(board, q, destination);
    if (!observed && q.visibility_mode == MovementVisibilityMode::restrict_to_visible) return -1;
    if (observed && q.check_units) {
        if (forecast && tile.unit && !tile.country) return -1;
        if (const auto owner = occupant(tile, destination, q, theater); owner && !allows(*owner, false)) return -1;
    }
    if (theater && (!sea(tile) || tile.construction) && tile.country && !allows(*tile.country, true)) return -1;
    if (!permits_terrain_entry(category, transported, sea(tile))) return -1;
    if (sea(tile)) return (tile.sea_blocked_edges & (1U << direction)) ? -1 : 1;
    const int delay = observed && tile.installation
                          ? fortification_movement_penalty(board, destination, *q.active_country, category) : 0;
    const int base = category == ArmyCategory::infantry || geography ? basic_cost() : tile.movement_cost;
    return terrain_plus_delay(base, delay);
}

// Bound to one immutable position, actor and observation. The query's spans
// must outlive this search. Does not store or own a position.
struct Access {
    MovementQuery query{};
    ArmyCategory category{};
    bool transported{}, geography{}, theater{}, forecast{};
    int basic_cost{};
    std::vector<std::uint8_t> passage, territory;

    Access() = default;
    Access(const CombatSnapshot& board, const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
           MovementQuery q, bool planning)
        : query(q), category(definitions.armies.at(unit.definition_index).category), transported(unit.transported),
          geography(commander_has_skill(definitions, unit, 1) || commander_has_item_function(definitions, unit, 0)),
          theater(uses_theater_diplomacy(board)), forecast(planning), basic_cost(definitions.terrain_movement.at(0)) {
        if (!q.active_country) return;
        const int actor = *q.active_country;
        const int group = board.countries.at(actor).relationship_group;
        const int highest = std::max(0, board.countries.rbegin()->first);
        passage.resize(static_cast<std::size_t>(highest) + 1);
        territory.resize(passage.size());
        for (const auto& [id, country] : board.countries) {
            if (id < 0) continue;
            const bool allowed = theater ? countries_can_pass(board, actor, id) : country.relationship_group == group;
            passage[id] = allowed;
            territory[id] = !theater || allowed || countries_hostile(board, actor, id);
        }
    }

    int cost(const CombatSnapshot& board, int target, int direction) const {
        return entry(board, query, target, direction, category, transported, geography, theater, forecast,
                     [&](int owner, bool land) {
                         return static_cast<std::size_t>(owner) < passage.size() && (land ? territory : passage)[owner];
                     }, [&] { return basic_cost; });
    }
    bool can_stop(const CombatSnapshot& board, int id) const {
        if (!query.check_units || !observes(board, query, id)) return true;
        const auto& cell = board.tiles[static_cast<std::size_t>(id)];
        return forecast ? !cell.unit : !occupant(cell, id, query, theater);
    }
    int allowance(const CombatSnapshot& board, int origin, int budget) const {
        return transported && sea(board.tiles[static_cast<std::size_t>(origin)]) ? 2 : budget;
    }
};

bool expand(const CombatSnapshot& board, int source, int budget, const Access& access,
            std::vector<MovementNode>& nodes);

} // namespace ew4::rules::movement_detail
