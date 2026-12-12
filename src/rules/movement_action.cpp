#include "rules/movement_action.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_progression.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/morale.hpp"
#include "rules/theater_belief.hpp"
#include "rules/trigger_effect.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>
#include <utility>

namespace ew4::rules {
namespace {
bool sea(const CombatTileSnapshot& tile) { return tile.terrain_id == 1; }

bool expansion_allowed(const CombatTileSnapshot& tile) {
    return tile.active && !sea(tile) && !tile.unit && tile.objective == 0
           && (!tile.construction || tile.construction->type == 4);
}

void change_owner(CombatSnapshot& position, int id, std::optional<int> owner,
                  std::vector<TerritoryChange>& changes) {
    const auto change = change_territory_owner(position,id,owner);
    if (change) changes.push_back(*change);
}

bool capture_event(CombatSnapshot& position, const CombatDefinitions& definitions, int destination,
                   int former_owner, int active_country, BattleRulesContext& battle,
                   BattleRandom& random, MovementResult& result) {
    auto& tile = position.tiles.at(static_cast<std::size_t>(destination));
    if (tile.capture_event < 0 || (uses_theater_diplomacy(position)
        ? !countries_hostile(position, former_owner, active_country)
        : position.countries.at(former_owner).relationship_group == position.countries.at(active_country).relationship_group))
        return false;
    const auto found = std::find_if(battle.events.begin(),battle.events.end(),
        [&](const auto& event) { return event.id == tile.capture_event; });
    bool executed = false;
    if (found != battle.events.end() && !found->consumed) {
        // The display consumer resolves this ID through its dialogue catalog.
        // Effects occur immediately, before the original dialogue is dismissed.
        if (found->dialogue_id >= 0) result.dialogue_requests.push_back(found->dialogue_id);
        const int affected_country = found->effect == 0 ? active_country : former_owner;
        const auto changes = apply_trigger_effect(position,definitions,*found,affected_country,random);
        result.morale_changes.insert(result.morale_changes.end(),changes.begin(),changes.end());
        found->consumed = true;
        result.consumed_events.push_back(found->id);
        executed = true;
    }
    tile.capture_event = -1;
    return executed;
}

void capture_followup(CombatSnapshot& position, int destination, int former_owner, int active_country,
                      bool event_executed, bool instant, int game_mode, BattleRandom& random,
                      PlatformRandom& platform_random, MovementResult& result) {
    auto& former = position.countries.at(former_owner);
    const auto& active = position.countries.at(active_country);
    const auto& tile = position.tiles.at(static_cast<std::size_t>(destination));
    if (!uses_theater_diplomacy(position) && tile.construction && tile.construction->type != 4 &&
        !active.ai_controlled && former.ai_controlled) {
        const bool allied = former.relationship_group == active.relationship_group;
        if (allied || former.relationship_group == 4) {
            int notice = allied ? 0 : 2;
            if (!former.capture_warning_issued) {
                if (!event_executed) former.capture_warning_issued = true;
            } else if (allied) {
                if (random.draw(100) <= 29) {
                    former.relationship_group = 4;
                    former.capture_warning_issued = false;
                    notice = 1;
                }
            } else if (random.draw(100) <= 49) {
                const int shift = random.draw(100) <= 49 ? 1 : 2;
                int group = active.relationship_group + shift;
                if (group >= 4) group -= 3;
                former.relationship_group = group;
                notice = 3;
            }
            if (!event_executed) {
                result.diplomacy_notice = notice;
                if (auto quote = diplomacy_quote(position, former_owner, active_country, notice, platform_random))
                    result.quotes.push_back(*quote);
            }
            return;
        }
    }
    if (event_executed || instant || !tile.unit->commander || !tile.construction) return;
    const auto& building = *tile.construction;
    const bool major = (building.type == 0 && building.level > 3)
                       || (building.type == 1 && building.level > 2)
                       || (building.type == 2 && building.level > 1);
    if (major && random.draw(100) <= 19) {
        result.commander_quote = tile.unit->commander->definition_id;
        // The trigger roll still occurs in tutorials; country 5a4b0 then
        // suppresses the shared rand draw and SceneTalk in modes 3/4.
        if (game_mode != 3 && game_mode != 4)
            result.quotes.push_back({CommanderQuoteKind::capture, active_country,
                                     *result.commander_quote, platform_random.draw(6) + 1});
    }
}
}

MovementResult execute_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                                int active_country, int source, int destination,
                                BattleRulesContext& battle, BattleRandom& random, PlatformRandom& platform_random,
                                bool instant, HeadquartersState* headquarters, std::span<const std::uint8_t> visible_path) {
    validate_territory_order(position);
    position.grid.require_tile(source);
    position.grid.require_tile(destination);
    if (!position.countries.contains(active_country)) throw std::invalid_argument("Unknown active country");
    const auto& origin = position.tiles.at(static_cast<std::size_t>(source));
    const auto& target = position.tiles.at(static_cast<std::size_t>(destination));
    if (!origin.active || !target.active) return {MovementStatus::inactive_tile};
    if (!origin.unit) return {MovementStatus::no_unit};
    if (!commands_unit(position, active_country, source)) return {MovementStatus::wrong_country};
    if (origin.unit->movement <= 0) return {MovementStatus::exhausted};
    if (origin.unit->morale == -3) return {MovementStatus::panic};
    if (target.unit) return {MovementStatus::occupied};
    const auto search = query_movement(position, definitions, source, {active_country, true, -1, visible_path});
    const auto path = search.path_to(destination);
    if (path.empty()) return {MovementStatus::unreachable};

    // Stage the entire transition: unresolved arrival effects or invalid
    // downstream definitions must never leave a moved unit/half-owned route.
    CombatSnapshot next = position;
    next.countries.at(active_country).last_command_instant = instant;
    auto next_headquarters = headquarters ? *headquarters : HeadquartersState{};
    auto next_battle = battle;
    auto next_random = random;
    auto next_platform = platform_random;
    MovementResult result{MovementStatus::applied, path};
    auto moving = std::move(*next.tiles.at(static_cast<std::size_t>(source)).unit);
    std::optional<int> first_departure_sector;
    if (next.city_industry && moving.identity != 0) {
        for (auto& [sector, dir] : next.countries.at(active_country).theater_directives) {
            if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), moving.identity) != dir.assigned_reserves.end()) {
                if (dir.reserve_departures.try_emplace(moving.identity, source).second) first_departure_sector = sector;
                break;
            }
        }
    }
    if (!instant) {
        // Original animated movement publishes facing for every path segment.
        // Screen X includes the odd-row half-cell offset while respecting East-West
        // wraparound on cylindrical grids.
        for (std::size_t step = 1; step < path.size(); ++step) {
            const int prev = path[step - 1];
            const int curr = path[step];
            const auto dx_half = 2LL * next.grid.wrapped_column_delta(prev, curr)
                + ((curr / next.grid.width) & 1) - ((prev / next.grid.width) & 1);
            if (dx_half != 0) moving.facing_positive = dx_half > 0;
        }
    }
    auto& departure = next.tiles.at(static_cast<std::size_t>(source));
    const auto previous_guest = departure.guest_country;
    departure.unit.reset();
    set_guest_country(next, source, std::nullopt);
    if (!previous_guest && sea(departure) && !departure.construction) {
        change_owner(next, source, {}, result.territory_changes);
    }
    result.morale_changes = update_neighbor_morale(next, definitions, source);
    for (std::size_t step = 1; step + 1 < path.size(); ++step) {
        const int intermediate = path[step];
        if (sea(next.tiles.at(static_cast<std::size_t>(intermediate)))) continue;
        // Original visits the intermediate tile first, then directions 0..5.
        // Destination can therefore become owned before the arrival consumer.
        std::vector<int> candidates{intermediate};
        for (const int id : next.grid.neighbors(intermediate)) if (id >= 0) candidates.push_back(id);
        for (const int id : candidates) {
            const auto& tile = next.tiles.at(static_cast<std::size_t>(id));
            if (!expansion_allowed(tile) || tile.country == active_country || !can_claim_territory(next, active_country, tile)) continue;
            if (moving.commander && moving.commander->headquarters_owned && tile.construction && battle.game_mode != 3) {
                if (!headquarters || !owns_commander(next_headquarters,moving.commander->definition_id))
                    return {MovementStatus::commander_capture_required, path, {}, {}, id};
                credit_commander_capture(moving,definitions,*tile.construction,battle.game_mode);
            }
            change_owner(next, id, active_country, result.territory_changes);
        }
    }
    auto& arrival = next.tiles.at(static_cast<std::size_t>(destination));
    const auto former_owner = arrival.country;
    const bool captured = former_owner != active_country && can_claim_territory(next, active_country, arrival);
    bool undo_allowed = !instant && !next.countries.at(active_country).ai_controlled;
    if (captured && arrival.construction && arrival.construction->type != 4)
        undo_allowed = false;
    if (captured && former_owner && arrival.capture_event >= 0 &&
        next.countries.at(*former_owner).relationship_group !=
            next.countries.at(active_country).relationship_group)
        undo_allowed = false;
    MovementUndo undo{active_country, source, destination, {}};
    undo.source_guest = previous_guest;
    undo.first_departure_sector = first_departure_sector;
    if (captured && moving.commander && moving.commander->headquarters_owned
        && arrival.construction && battle.game_mode != 3) {
        if (!headquarters || !owns_commander(next_headquarters,moving.commander->definition_id))
            return {MovementStatus::commander_capture_required, path, {}, {}, destination};
        credit_commander_capture(moving,definitions,*arrival.construction,battle.game_mode);
    }
    moving.movement = 0;
    // Keep the last supply settlement, including its sea range. Landing
    // does not confer another turn of replacements or isolation.
    arrival.unit = std::move(moving);
    if (!captured) set_guest_country(next, destination, active_country);
    if (captured) {
        change_owner(next,destination,active_country,result.territory_changes);
        if (next.dynamic_battlefield) {
            apply_city_capture_effects(next.tiles.at(static_cast<std::size_t>(destination)));
        }
        // Only original 4dcc0 ownership writes enter the undo list; source sea
        // release and defeated-country transfer use separate writers.
        undo.territory_changes = result.territory_changes;
        bool defeated = false;
        if (former_owner && country_is_defeated(next,*former_owner)) {
            for(int id:formation_tiles(next, *former_owner)) {
                auto& unit=next.tiles.at(id).unit;
                if(unit && !return_headquarters_commander(*unit,headquarters ? &next_headquarters : nullptr))
                    return {MovementStatus::commander_capture_required,path,{}, {},id};
            }
            const auto transfer = transfer_defeated_country(next,*former_owner,active_country);
            result.removed_units = transfer.removed_units;
            result.territory_changes.insert(result.territory_changes.end(),transfer.territory_changes.begin(),
                                             transfer.territory_changes.end());
            defeated = true;
        }
        result.battle_ended = refresh_battle_result(next,next_battle);
        if (result.battle_ended) {
            (void)settle_hegemony_achievement(next, next_battle);
            undo_allowed = false;
        }
        if (!result.battle_ended && former_owner) {
            const bool event_executed = capture_event(next,definitions,destination,*former_owner,
                                                       active_country,next_battle,next_random,result);
            if (next_battle.game_mode != 3 && !defeated) {
                capture_followup(next,destination,*former_owner,active_country,event_executed,instant,
                                 next_battle.game_mode,next_random,next_platform,result);
            }
        }
        if (next.city_industry && former_owner && countries_hostile(next, active_country, *former_owner)) {
            auto& dest_tile = next.tiles.at(static_cast<std::size_t>(destination));
            if (dest_tile.construction && dest_tile.construction->type != 4 && dest_tile.unit &&
                dest_tile.unit->cities_captured < 65535u) {
                ++dest_tile.unit->cities_captured;
            }
            if (dest_tile.construction &&
                (dest_tile.objective == 1 || dest_tile.construction->capital_id >= 0 ||
                 (dest_tile.construction->type == 0 && dest_tile.construction->level >= 2))) {
                const int cap_points =
                    dest_tile.construction->capital_id >= 0 ? 22 : (dest_tile.objective == 1 ? 18 : 12);
                const int cmd_id =
                    (dest_tile.unit && dest_tile.unit->commander) ? dest_tile.unit->commander->definition_id : -1;
                const std::uint64_t unit_id = dest_tile.unit ? dest_tile.unit->identity : 0;
                if (record_war_merit(next, MeritEntry{
                        next_battle.round, active_country, cmd_id, unit_id, MeritEventKind::objective_captured,
                        destination, cap_points,
                        "cap:" + std::to_string(active_country) + ":" + std::to_string(destination),
                        site_sector(next, destination), *former_owner, -1})) {
                    evaluate_national_honors(next, active_country, next_battle.round);
                }
            }
        }
    } else
        undo.territory_changes = result.territory_changes;
    // Emergent Narrative v26: fighting withdrawal (`force_preserved`) when a wounded commanded or
    // veteran (>=2) formation extracts from >=2 visible hostile fire-lanes onto a friendly supplied
    // city, fort, or intact trench/bunker tile.
    if (next.city_industry) {
        const auto& dest_tile = next.tiles.at(static_cast<std::size_t>(destination));
        if (dest_tile.unit && dest_tile.unit->identity != 0 &&
            (dest_tile.unit->commander.has_value() || dest_tile.unit->veteran_level >= 2) &&
            std::int64_t{dest_tile.unit->strength} * 100 <= std::int64_t{dest_tile.unit->maximum_strength} * 40) {
            const bool friendly_dest =
                dest_tile.country == active_country ||
                (dest_tile.country && countries_allied(next, active_country, *dest_tile.country));
            const bool supplied_or_fortified =
                construction_supply(dest_tile, definitions) > 0 ||
                (dest_tile.installation.has_value() &&
                 (!next.dynamic_battlefield || dest_tile.installation_durability >= 30));
            if (friendly_dest && supplied_or_fortified) {
                const auto vis_before = compute_theater_visibility(position, definitions, active_country);
                std::int64_t max_wrange = 1;
                for (const auto& a : definitions.armies) max_wrange = std::max<std::int64_t>(max_wrange, a.maximum_range);
                int threat_country = -1;
                auto count_visible_threats = [&](const CombatSnapshot& snap,
                                                 std::span<const std::uint8_t> vis, int center) {
                    int cnt = 0;
                    const int w = snap.grid.width;
                    const int h = snap.grid.height;
                    const int cx = center % w;
                    const int cy = center / w;
                    const std::int64_t scan_r64 = std::min<std::int64_t>(max_wrange, static_cast<std::int64_t>(w) + h);
                    const int row_lo = static_cast<int>(std::max<std::int64_t>(0, static_cast<std::int64_t>(cy) - scan_r64));
                    const int row_hi =
                        static_cast<int>(std::min<std::int64_t>(h - 1, static_cast<std::int64_t>(cy) + scan_r64));
                    const bool full_row = snap.grid.wrap_east_west && scan_r64 * 2 + 3 >= w;
                    auto check_threat = [&](int row, int col) {
                        const int tid = row * w + col;
                        const int d = snap.grid.distance(center, tid);
                        if (d <= 0 || static_cast<std::int64_t>(d) > max_wrange) return;
                        if (!is_tile_directly_visible(snap, vis, tid)) return;
                        const auto& nt = snap.tiles[static_cast<std::size_t>(tid)];
                        if (!nt.active || !nt.unit || !tile_hostile_to(snap, active_country, nt)) return;
                        const auto& ea = definitions.armies.at(nt.unit->definition_index);
                        if (d >= ea.minimum_range && d <= ea.maximum_range) {
                            ++cnt;
                            if (threat_country < 0 && nt.force_country()) threat_country = *nt.force_country();
                        }
                    };
                    for (int row = row_lo; row <= row_hi; ++row) {
                        if (full_row) {
                            for (int col = 0; col < w; ++col) check_threat(row, col);
                        } else {
                            const int scan_r = static_cast<int>(scan_r64);
                            for (int dc = -scan_r - 1; dc <= scan_r + 1; ++dc) {
                                int col = cx + dc;
                                if (snap.grid.wrap_east_west) col = ((col % w) + w) % w;
                                if (col < 0 || col >= w) continue;
                                check_threat(row, col);
                            }
                        }
                    }
                    return cnt;
                };
                const int danger_before = count_visible_threats(position, vis_before, source);
                if (danger_before >= 2) {
                    const auto vis_after = compute_theater_visibility(next, definitions, active_country);
                    const int danger_after = count_visible_threats(next, vis_after, destination);
                    if (danger_after < danger_before) {
                        const int cmd_id = dest_tile.unit->commander ? dest_tile.unit->commander->definition_id : -1;
                        const std::uint64_t unit_id = dest_tile.unit->identity;
                        if (record_war_merit(next, MeritEntry{
                                next_battle.round, active_country, cmd_id, unit_id, MeritEventKind::force_preserved,
                                destination, 10,
                                "preserve:" + std::to_string(active_country) + ":" + std::to_string(unit_id) +
                                    ":r" + std::to_string(next_battle.round),
                                site_sector(next, destination), threat_country, -1})) {
                            evaluate_national_honors(next, active_country, next_battle.round);
                            undo_allowed = false;
                        }
                    }
                }
            }
        }
    }
    std::erase_if(undo.territory_changes, [source](const auto& change) { return change.tile == source; });
    // Original arrival 4f74a publishes this unit's attack indicator before the
    // final neighborhood morale update. Do not refresh other countries here.
    // Defeated-country transfer replaces the position storage, so reacquire
    // the arrived unit instead of retaining the pre-transfer tile reference.
    auto& settled_unit = *next.tiles.at(static_cast<std::size_t>(destination)).unit;
    settled_unit.attack_available_cached = !attack_targets(next, definitions, destination).empty();
    const auto arrival_morale = update_neighbor_morale(next, definitions, destination);
    result.morale_changes.insert(result.morale_changes.end(), arrival_morale.begin(), arrival_morale.end());
    // An intercepted consignment has changed into local stock. Like taking
    // a city, this commits a consequence outside the movement undo record.
    if (next.consignments.size() != position.consignments.size()) undo_allowed = false;
    validate_territory_order(next);
    position = std::move(next);
    battle = std::move(next_battle);
    random = next_random;
    platform_random = next_platform;
    if(headquarters) *headquarters=std::move(next_headquarters);
    if (undo_allowed)
        result.undo = std::move(undo);
    return result;
}

bool undo_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                   int active_country, const MovementUndo& undo) {
    position.grid.require_tile(undo.source);
    position.grid.require_tile(undo.destination);
    if (undo.country != active_country || undo.source == undo.destination ||
        !position.countries.contains(active_country))
        return false;
    const auto& origin = position.tiles.at(undo.source);
    const auto& destination = position.tiles.at(undo.destination);
    if (!origin.active || !destination.active || origin.unit || !destination.unit ||
        destination.force_country() != active_country)
        return false;
    for (const auto& change : undo.territory_changes) {
        position.grid.require_tile(change.tile);
        if (position.tiles.at(change.tile).country != change.after)
            return false;
    }
    auto next = position;
    auto& returned = next.tiles.at(undo.source);
    returned.unit = std::move(next.tiles.at(undo.destination).unit);
    next.tiles.at(undo.destination).unit.reset();
    set_guest_country(next, undo.destination, std::nullopt);
    set_guest_country(next, undo.source, undo.source_guest);
    if (!undo.source_guest && sea(returned))
        change_territory_owner(next, undo.source, active_country);
    auto& unit = *returned.unit;
    if (undo.first_departure_sector) {
        auto& directives = next.countries.at(active_country).theater_directives;
        const auto dir = directives.find(*undo.first_departure_sector);
        if (dir != directives.end()) dir->second.reserve_departures.erase(unit.identity);
    }
    unit.movement = definitions.armies.at(unit.definition_index).movement;
    if (unit.movement > 0)
        unit.movement = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(unit.movement) +
                       static_cast<std::uint32_t>(commander_movement_bonus(unit, definitions)));
    for (const auto& change : undo.territory_changes)
        change_territory_owner(next, change.tile, change.before);
    update_neighbor_morale(next, definitions, undo.destination);
    update_neighbor_morale(next, definitions, undo.source);
    validate_territory_order(next);
    position = std::move(next);
    return true;
}
} // namespace ew4::rules
