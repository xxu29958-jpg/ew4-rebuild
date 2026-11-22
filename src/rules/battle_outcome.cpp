#include "rules/battle_outcome.hpp"
#include "rules/ai_allegiance.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace ew4::rules {

BattleObjectiveMarkers battle_objective_markers(const CombatTileSnapshot& tile) {
    return {tile.objective == 1, tile.unit.has_value() && tile.unit->objective == 1};
}

namespace {
bool defeated(const CombatSnapshot& position, const CombatCountrySnapshot& country) {
    const bool units_sustain_country = country.survival_mode == 1 || country.survival_mode == 2;
    const bool buildings_sustain_country = country.survival_mode == 0 || country.survival_mode == 2;
    for (const int id : country.territory_order) {
        const auto& tile = position.tiles.at(static_cast<std::size_t>(id));
        if (units_sustain_country && tile.unit) return false;
        if (buildings_sustain_country && tile.construction && tile.construction->type != 4) return false;
    }
    return true;
}
int objectives(const CombatSnapshot& position, const CombatCountrySnapshot& country) {
    int result = 0;
    for (const int id : country.territory_order) {
        const auto& tile = position.tiles.at(static_cast<std::size_t>(id));
        const auto markers = battle_objective_markers(tile);
        if (markers.area) ++result;
        if (markers.unit) ++result;
    }
    return result;
}
}
bool country_is_defeated(const CombatSnapshot& position, int country) {
    validate_territory_order(position);
    return defeated(position, position.countries.at(country));
}
int country_objective_count(const CombatSnapshot& position, int country) {
    validate_territory_order(position);
    return objectives(position, position.countries.at(country));
}
CountryDefeatResult transfer_defeated_country(CombatSnapshot& position, int country, std::optional<int> recipient) {
    validate_territory_order(position);
    if (recipient == country) throw std::invalid_argument("Defeated country cannot receive its own transfer");
    if (recipient && !position.countries.contains(*recipient)) throw std::invalid_argument("Unknown defeat recipient");
    const auto ordered = position.countries.at(country).territory_order;
    auto next = position;
    CountryDefeatResult result;
    for (const int id : ordered) {
        auto& tile = next.tiles.at(static_cast<std::size_t>(id));
        if (tile.unit) {
            if(tile.unit->commander && tile.unit->commander->headquarters_owned)
                throw std::invalid_argument("HQ commander must return to reserve before country transfer");
            result.removed_units.push_back(id);
            tile.unit.reset();
        }
        auto owner = recipient;
        if (tile.terrain_id == 1 && !tile.construction) owner.reset();
        const auto change = change_territory_owner(next, id, owner);
        if (change) result.territory_changes.push_back(*change);
    }
    validate_territory_order(next);
    position = std::move(next);
    return result;
}
int BattleStanding::opponents(const std::array<int,4>& counts, int group) const {
    int total = 0;
    for (int side = 1; side <= 3; ++side)
        if (side != group) total += counts[side];
    return total;
}

BattleStanding battle_standing(const CombatSnapshot& position) {
    validate_territory_order(position);
    BattleStanding standing;
    // Country IDs are record ordinals; do not reorder by relationship group.
    for (const auto& [id,country] : position.countries) {
        (void)id;
        const int group = country.relationship_group;
        const bool alive = !defeated(position, country);
        if (!country.ai_controlled) {
            standing.player_group = group; // Includes eliminated human countries.
            if (country.local_player) standing.local_group = group;
            if (alive) ++standing.human_total;
        } else if (alive) {
            ++standing.ai_total;
        }
        if (alive && group >= 1 && group <= 3) {
            const auto index = static_cast<std::size_t>(group);
            if (country.ai_controlled) ++standing.ai[index];
            else ++standing.human[index];
            standing.objectives[index] += objectives(position, country);
        }
    }
    return standing;
}
bool refresh_battle_result(const CombatSnapshot& position, BattleRulesContext& context) {
    const auto finish = [&](bool won) {
        context.player_won = won;
        return true;
    };
    if ((context.game_mode == 1 || context.game_mode == 2) && context.round > context.round_limit) {
        validate_territory_order(position);
        return finish(false);
    }
    const auto standing = battle_standing(position);
    if (context.game_mode == 3) {
        const int local_group = standing.local_group;
        if (local_group < 1 || local_group > 3) return finish(false);
        if (standing.human[local_group] == 0) return finish(false);
        if (standing.opponents(standing.human, local_group) > 0) return false;
        return finish(true);
    }
    if (standing.human_total == 0) return finish(false);
    if (standing.ai_total == 0) return finish(true);
    if (uses_theater_diplomacy(position)) {
        std::vector<int> alive_humans;
        std::vector<int> alive_ais;
        for (const auto& [id, country] : position.countries) {
            if (defeated(position, country)) continue;
            if (!country.ai_controlled) alive_humans.push_back(id);
            else alive_ais.push_back(id);
        }
        int hostile_ai = 0;
        for (int ai_id : alive_ais) {
            const bool at_war = std::any_of(alive_humans.begin(), alive_humans.end(), [&](int h) {
                return countries_hostile(position, h, ai_id);
            });
            if (at_war) ++hostile_ai;
        }
        if (context.victory_mode != 0) {
            if (hostile_ai == 0) return finish(true);
            return false;
        }
        int alliance_objectives = 0;
        int unallied_objectives = 0;
        for (const auto& [id, country] : position.countries) {
            if (defeated(position, country)) continue;
            const bool on_human_side = !country.ai_controlled || std::any_of(
                alive_humans.begin(), alive_humans.end(), [&](int h) { return countries_allied(position, h, id); });
            const int obj = objectives(position, country);
            if (on_human_side) alliance_objectives += obj;
            else unallied_objectives += obj;
        }
        if (unallied_objectives == 0) return finish(true);
        if (alliance_objectives == 0) return finish(false);
        return false;
    }
    const int last_human_group = standing.player_group;
    if (last_human_group < 1 || last_human_group > 3) return false;
    if (standing.opponents(standing.ai,last_human_group) == 0) return finish(true);
    if (context.victory_mode != 0) return false;
    if (standing.opponents(standing.objectives,last_human_group) == 0) return finish(true);
    if (standing.objectives[last_human_group] == 0) return finish(false);
    return false;
}
} // namespace ew4::rules
