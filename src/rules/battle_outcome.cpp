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
bool defeated(const CombatSnapshot& position, int country_id) {
    const auto& country = position.countries.at(country_id);
    const bool units_sustain_country = country.survival_mode == 1 || country.survival_mode == 2;
    const bool buildings_sustain_country = country.survival_mode == 0 || country.survival_mode == 2;
    for (const int id : country.territory_order) {
        const auto& tile = position.tiles.at(static_cast<std::size_t>(id));
        if (units_sustain_country && tile.unit && !tile.guest_country) return false;
        if (buildings_sustain_country && tile.construction && tile.construction->type != 4) return false;
    }
    if (units_sustain_country) {
        for (int tile : position.guest_tiles)
            if (position.tiles[tile].guest_country == country_id) return false;
    }
    return true;
}
int objectives(const CombatSnapshot& position, int country_id) {
    const auto& country = position.countries.at(country_id);
    int result = 0;
    for (const int id : country.territory_order) {
        const auto& tile = position.tiles.at(static_cast<std::size_t>(id));
        const auto markers = battle_objective_markers(tile);
        if (markers.area) ++result;
        if (markers.unit && !tile.guest_country) ++result;
    }
    for (int tile : position.guest_tiles) {
        const auto& cell = position.tiles[tile];
        if (cell.guest_country == country_id && cell.unit->objective == 1) ++result;
    }
    return result;
}
}
bool country_is_defeated_unchecked(const CombatSnapshot& position, int country) {
    return defeated(position, country);
}
bool country_is_defeated(const CombatSnapshot& position, int country) {
    validate_territory_order(position);
    return defeated(position, country);
}
int country_objective_count(const CombatSnapshot& position, int country) {
    validate_territory_order(position);
    return objectives(position, country);
}
CountryDefeatResult transfer_defeated_country(CombatSnapshot& position, int country, std::optional<int> recipient) {
    validate_territory_order(position);
    if (recipient == country) throw std::invalid_argument("Defeated country cannot receive its own transfer");
    if (recipient && !position.countries.contains(*recipient)) throw std::invalid_argument("Unknown defeat recipient");
    const auto ordered = position.countries.at(country).territory_order;
    auto next = position;
    CountryDefeatResult result;
    for (int id : formation_tiles(next, country)) {
        auto& tile = next.tiles[id];
        if(tile.unit->commander && tile.unit->commander->headquarters_owned)
            throw std::invalid_argument("HQ commander must return to reserve before country transfer");
        result.removed_units.push_back(id);
        tile.unit.reset();
        set_guest_country(next, id, std::nullopt);
    }
    for (int id : ordered) {
        auto& tile = next.tiles[id];
        auto owner = recipient;
        if (tile.terrain_id == 1 && !tile.construction) owner.reset();
        if (!owner && tile.guest_country) owner = tile.guest_country;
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
        const bool alive = !defeated(position, id);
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
            standing.objectives[index] += objectives(position, id);
        }
    }
    return standing;
}
void initialize_theater_hegemony(const CombatSnapshot& position, BattleRulesContext& context,
                                 bool global_conquest, std::int32_t hold_rounds_required) {
    if (global_conquest || context.victory_mode != 0) {
        context.entry_mode = ConquestEntryMode::global_conquest;
        context.hegemony = {};
        return;
    }
    context.entry_mode = ConquestEntryMode::hegemony_objectives;
    context.hegemony = {};
    context.hegemony.goal_version = 1;
    context.hegemony.hold_rounds_required = std::clamp(hold_rounds_required, 1, 20);
    context.hegemony.hold_rounds_current = 0;
    context.hegemony.last_checked_round = std::max(1, context.round);
    for (int id = 0; id < static_cast<int>(position.tiles.size()); ++id) {
        const auto& tile = position.tiles[static_cast<std::size_t>(id)];
        if (tile.active && tile.objective == 1) {
            context.hegemony.required_tiles.push_back(id);
        }
    }
    context.hegemony.required_allies_or_controlled =
        static_cast<std::int32_t>(context.hegemony.required_tiles.size());
}

HegemonyProgress evaluate_hegemony_progress(const CombatSnapshot& position, const BattleRulesContext& context) {
    HegemonyProgress prog{};
    const auto& h = context.hegemony;
    prog.total = static_cast<std::int32_t>(h.required_tiles.size());
    prog.hold_current = h.hold_rounds_current;
    prog.hold_required = h.hold_rounds_required;
    prog.achieved = h.achieved;
    prog.achieved_round = h.achieved_round;
    prog.continuing = h.continuing_after_victory;

    std::vector<int> alive_humans;
    for (const auto& [cid, country] : position.countries) {
        if (!country.ai_controlled && !defeated(position, cid)) {
            alive_humans.push_back(cid);
        }
    }
    for (const int tile_id : h.required_tiles) {
        if (tile_id < 0 || tile_id >= static_cast<int>(position.tiles.size())) continue;
        const auto& tile = position.tiles[static_cast<std::size_t>(tile_id)];
        if (!tile.country) continue;
        const int owner = *tile.country;
        if (!position.countries.contains(owner) || defeated(position, owner)) continue;
        const bool on_human_side = std::any_of(alive_humans.begin(), alive_humans.end(), [&](int hid) {
            return owner == hid || countries_allied(position, hid, owner);
        });
        if (on_human_side) ++prog.controlled;
    }
    prog.all_controlled = prog.total > 0 && prog.controlled >= prog.total;
    return prog;
}

bool continue_after_hegemony_victory(const CombatSnapshot& position, BattleRulesContext& context) {
    if (context.entry_mode != ConquestEntryMode::hegemony_objectives ||
        !context.hegemony.achieved || !context.player_won.value_or(false) ||
        context.hegemony.continuing_after_victory) {
        return false;
    }
    if (battle_standing(position).human_total <= 0) return false;
    context.hegemony.continuing_after_victory = true;
    context.hegemony.reward_settled = true;
    context.player_won.reset();
    return true;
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
    const bool strict_global_unification =
        context.entry_mode == ConquestEntryMode::global_conquest ||
        (context.entry_mode == ConquestEntryMode::hegemony_objectives &&
         context.hegemony.continuing_after_victory);
    if (strict_global_unification) {
        const bool any_other_country_holds_territory = std::any_of(
            position.countries.begin(), position.countries.end(),
            [](const auto& kv) {
                return kv.second.ai_controlled && !kv.second.territory_order.empty();
            });
        if (!any_other_country_holds_territory) return finish(true);
        return false;
    }
    if (standing.ai_total == 0) return finish(true);
    if (uses_theater_diplomacy(position)) {
        std::vector<int> alive_humans;
        std::vector<int> alive_ais;
        for (const auto& [id, country] : position.countries) {
            if (defeated(position, id)) continue;
            if (!country.ai_controlled) alive_humans.push_back(id);
            else alive_ais.push_back(id);
        }
        int hostile_or_truce_ai = 0;
        for (int ai_id : alive_ais) {
            const bool active_opponent = std::any_of(alive_humans.begin(), alive_humans.end(), [&](int h) {
                if (countries_hostile(position, h, ai_id)) return true;
                const auto it = position.diplomacy.find(make_diplomatic_key(h, ai_id));
                return it != position.diplomacy.end() && it->second.status == DiplomaticStatus::truce;
            });
            if (active_opponent) ++hostile_or_truce_ai;
        }
        if (context.entry_mode == ConquestEntryMode::hegemony_objectives) {
            const auto prog = evaluate_hegemony_progress(position, context);
            if (!prog.all_controlled) {
                context.hegemony.hold_rounds_current = 0;
                if (context.round > context.hegemony.last_checked_round) {
                    context.hegemony.last_checked_round = context.round;
                }
                return false;
            }
            if (context.round > context.hegemony.last_checked_round) {
                context.hegemony.hold_rounds_current =
                    std::min(context.hegemony.hold_rounds_required, context.hegemony.hold_rounds_current + 1);
                context.hegemony.last_checked_round = context.round;
            }
            if (context.hegemony.hold_rounds_current >= context.hegemony.hold_rounds_required) {
                context.hegemony.achieved = true;
                if (context.hegemony.achieved_round == 0) {
                    context.hegemony.achieved_round = context.round;
                }
                return finish(true);
            }
            return false;
        }
        if (context.victory_mode != 0) {
            if (hostile_or_truce_ai == 0) return finish(true);
            return false;
        }
        int alliance_objectives = 0;
        int unallied_objectives = 0;
        for (const auto& [id, country] : position.countries) {
            if (defeated(position, id)) continue;
            const bool on_human_side = !country.ai_controlled || std::any_of(
                alive_humans.begin(), alive_humans.end(), [&](int h) { return countries_allied(position, h, id); });
            const int obj = objectives(position, id);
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
