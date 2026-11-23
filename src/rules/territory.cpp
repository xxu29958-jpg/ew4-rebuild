#include "rules/territory.hpp"
#include "rules/ai_allegiance.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>

namespace ew4::rules {
void validate_territory_order(const CombatSnapshot& position) {
    if (position.tiles.size() != static_cast<std::size_t>(position.grid.tile_count())) {
        throw std::invalid_argument("Territory index requires a complete grid");
    }
    std::vector<bool> seen(position.tiles.size(), false);
    for (const auto& [country, state] : position.countries) {
        for (const int id : state.territory_order) {
            position.grid.require_tile(id);
            const auto index = static_cast<std::size_t>(id);
            if (seen[index] || position.tiles[index].country != country) {
                throw std::invalid_argument("Duplicate or stale territory index at tile " + std::to_string(id));
            }
            seen[index] = true;
        }
    }
    for (std::size_t id = 0; id < position.tiles.size(); ++id) {
        const auto& tile = position.tiles[id];
        if (tile.country && !seen[id]) throw std::invalid_argument("Missing territory index at tile " + std::to_string(id));
        if (tile.unit && !tile.country) throw std::invalid_argument("Stationary unit without country at tile " + std::to_string(id));
        if (tile.guest_country && (!position.city_industry || !tile.unit || *tile.guest_country == tile.country ||
            !position.countries.contains(*tile.guest_country) || !position.guest_tiles.contains(static_cast<int>(id))))
            throw std::invalid_argument("Invalid guest formation at tile " + std::to_string(id));
    }
    for (int id : position.guest_tiles)
        if (!position.tiles.at(id).guest_country) throw std::invalid_argument("Invalid guest formation index");
}

std::optional<TerritoryChange> change_territory_owner(CombatSnapshot& position, int id, std::optional<int> owner) {
    position.grid.require_tile(id);
    auto& tile = position.tiles.at(static_cast<std::size_t>(id));
    if (tile.country == owner) return {};
    if (owner && !position.countries.contains(*owner)) throw std::invalid_argument("Unknown territory recipient");
    const TerritoryChange change{id,tile.country,owner};
    if (tile.country) std::erase(position.countries.at(*tile.country).territory_order,id);
    tile.country = owner;
    if (tile.guest_country && tile.guest_country == owner) set_guest_country(position, id, std::nullopt);
    if (position.city_industry && tile.construction && tile.construction->type != 255)
        tile.industry_disrupted = true;
    if (owner && !position.consignments.empty()) {
        std::erase_if(position.consignments,[&](const Consignment& cargo) {
            if (cargo.tile != id || !countries_hostile(position, cargo.country, *owner)) return false;
            ++position.depots[id].stock.at(static_cast<int>(cargo.item));
            return true;
        });
    }
    if (owner) position.countries.at(*owner).territory_order.push_back(id);
    return change;
}
} // namespace ew4::rules
