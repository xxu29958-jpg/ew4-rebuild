#include "rules/ai_engagement.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/territory.hpp"
#include "rules/ai_influence.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_combat_forecast.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/attack_targets.hpp"
#include "rules/card_action.hpp"
#include "rules/unit_turn.hpp"
#include "rules/country_turn.hpp"
#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <cstdint>

namespace ew4::rules {

namespace {

bool permits(const AiUnitRequest& request, AiCategory category) {
    return std::find(request.categories.begin(), request.categories.end(), category) != request.categories.end();
}

struct NearbyEnemy {
    int tile;
    int minimum_range;
    int maximum_range;
    std::optional<int> supporting_damage{};
};

int hostile_fire_lanes(const HexGrid& grid, int tile, const std::vector<NearbyEnemy>& enemies) {
    int count = 0;
    for (const auto& enemy : enemies) {
        const int distance = grid.distance(tile, enemy.tile);
        if (distance >= enemy.minimum_range && distance <= enemy.maximum_range) ++count;
    }
    return count;
}

} // namespace

std::optional<AiPlan> plan_ai_engagement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                        int country, AiSearchBounds bounds, const AiUnitRequest& request,
                                        const FrontOrder* order, std::span<const std::uint8_t> visible_in,
                                        const TheaterBeliefState* belief) {
    const int source = request.source;
    const auto& origin = position.tiles.at(source);
    const auto& unit = origin.unit.value();
    const auto& owner = position.countries.at(country);
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible_in;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    const bool coord_handoff = definitions.ai_ablation.operator_trial.coord_handoff(country);
    const bool garrison = order && reserve_ai_garrison(position, definitions, source, true, vis);
    FrontOrder relief_order;
    const bool reserve_city_friendly =
        order && order->reserve_city >= 0 && order->reserve_city < position.grid.tile_count() &&
        (position.tiles[static_cast<std::size_t>(order->reserve_city)].country == country ||
         (coord_handoff && position.tiles[static_cast<std::size_t>(order->reserve_city)].country &&
          (position.tiles[static_cast<std::size_t>(order->reserve_city)].terrain_id != 1 ||
           position.tiles[static_cast<std::size_t>(order->reserve_city)].construction.has_value()) &&
          countries_allied(position, country, *position.tiles[static_cast<std::size_t>(order->reserve_city)].country)));
    const bool reserve = order && order->reserve_unit!=0 && order->reserve_unit==unit.identity &&
        reserve_city_friendly && (!garrison || source==order->reserve_city);
    if (reserve) {
        relief_order=*order;
        relief_order.target=order->reserve_city;
        relief_order.mission=FrontMission::defend;
        order=&relief_order;
    }
    const bool directed = order && !garrison;
    const bool can_move = permits(request, AiCategory::tactical_move);
    const bool can_attack = permits(request, AiCategory::attack) && unit.morale != -3;
    const bool can_wait = permits(request, AiCategory::wait);
    if (!can_move && !can_attack) return {};
    const DoctrineWeightProfile wp = position.city_industry
        ? resolve_doctrine_profile(definitions, owner, country)
        : DoctrineWeightProfile{};
    const int wounded_pct = position.city_industry
        ? std::clamp(35 + (wp.depth_defense - wp.offense_tempo) / 8, 22, 48)
        : 35;
    const bool wounded = std::int64_t{unit.strength} * 100 <= std::int64_t{unit.maximum_strength} * wounded_pct;
    std::vector<int> landings{source};
    if (can_move) {
        const auto movement = query_movement(position, definitions, source,
            {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
        for (int tile : movement.destinations)
            if (!position.tiles[tile].unit) landings.push_back(tile);
    }
    std::optional<CoastalAssignment> coastal;
    if (directed) coastal = coastal_assignment(position, definitions, country, source, *order, landings, vis, belief);
    const int coastal_destination = coastal.value_or(CoastalAssignment{-1, -1}).destination;
    if (coastal && coastal->embark_transport && definitions.cards.contains(46) &&
        can_play_card(position, definitions, country, 46, source)) {
        return AiPlan{46, source, source, source, AiPlanKind::card};
    }
    const bool holding = order && order->mission == FrontMission::defend &&
        position.grid.distance(source,order->target) <= 12;
    // A wounded holder may vacate now only for a replacement we can
    // actually move. Long-term assignments may still await a later turn.
    const bool rotate_now = holding && wounded && source == order->target && CandidateDecision::active(country);
    const auto guard = holding ? assign_city_guard(position, definitions, country, order->target, rotate_now, 0, vis)
                               : CityGuard{};
    const bool covers_city = source == guard.holder;
    const bool relieves_city = reserve || source == guard.relief;
    const int cover_range = relieves_city && guard.holder >= 0
        ? std::max(1, definitions.armies.at(unit.definition_index).maximum_range) : 0;
    const auto relief_gap = [&](int tile) {
        return std::max(0, position.grid.distance(tile, order->target) - cover_range);
    };
    const int initial_gap = relieves_city ? relief_gap(source) : 0;
    int relief_waypoint=-1;
    if (reserve && can_move && !covers_city && unit.movement>0) {
        const auto& army=definitions.armies.at(unit.definition_index);
        const auto march = query_movement(position, definitions, source,
            {country, true, 3 * army.movement, vis, MovementVisibilityMode::fog_mask_units});
        const auto route=march.path_to(order->target);
        // A passable formation may not be a destination. A detour needs a
        // closer stop on this route plus a usable next leg, not just a path
        // through the occupants of a guarded city.
        const bool enhanced = CandidateDecision::active(country);
        bool closer_stop = !enhanced;
        for (auto step = route.rbegin(); step != route.rend() && *step != source; ++step) {
            if (!closer_stop && relief_gap(*step) < initial_gap &&
                std::find(march.destinations.begin(), march.destinations.end(), *step) != march.destinations.end())
                closer_stop = true;
            if (!closer_stop || std::find(landings.begin(), landings.end(), *step) == landings.end()) continue;
            if (enhanced && relief_gap(*step) >= initial_gap) {
                const int budget = refreshed_movement(unit, definitions);
                if (budget <= 0) break;
                const auto next = query_movement(position, definitions, *step, unit,
                    {country, true, budget, vis, MovementVisibilityMode::fog_mask_units});
                if (std::find_first_of(route.rbegin(), step, next.destinations.begin(), next.destinations.end()) == step)
                    break;
            }
            relief_waypoint = *step;
            break;
        }
    }
    if (covers_city) {
        // A designated holder fires from inside the city. Only relinquish the hex to a
        // ready replacement when the occupying formation needs to recover.
        bool relief_ready = false;
        if (wounded && guard.relief >= 0) {
            const auto& relief = *position.tiles[guard.relief].unit;
            if (relief.movement > 0 && relief.morale != -3 && position.grid.distance(source,guard.relief) == 1) {
                const auto reach = query_movement(position, definitions, guard.relief,
                    {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
                relief_ready=reach.path_to(source).size()==2;
            }
        }
        if (!relief_ready) landings.resize(1);
    }
    std::int64_t max_landing_dist = 0;
    for (int tile : landings) {
        max_landing_dist = std::max<std::int64_t>(max_landing_dist, position.grid.distance(source, tile));
    }
    std::int64_t weapon_range = 1;
    for (const auto& army : definitions.armies) {
        weapon_range = std::max<std::int64_t>(weapon_range, army.maximum_range);
    }
    const int width = position.grid.width, height = position.grid.height, x = source % width, y = source / width;
    const std::int64_t raw_radius = max_landing_dist + weapon_range;
    const std::int64_t board_span = static_cast<std::int64_t>(width) + static_cast<std::int64_t>(height);
    const std::int64_t radius64 = std::min<std::int64_t>(raw_radius, board_span);
    const int row_lo = static_cast<int>(std::max<std::int64_t>(bounds.top, static_cast<std::int64_t>(y) - radius64));
    const int row_hi =
        static_cast<int>(std::min<std::int64_t>(bounds.bottom, static_cast<std::int64_t>(y) + radius64 + 1));
    // Two-tier epistemic enemy lists:
    // - `enemies`: STRICTLY directly visible enemies (legal for attack/move_attack & live combat forecast).
    // - `danger_enemies`: visible enemies + high-confidence DBN belief fire-lanes (danger aversion ONLY).
    std::vector<NearbyEnemy> enemies;
    std::vector<NearbyEnemy> danger_enemies;
    auto inspect_tile = [&](int id) {
        if (!position.city_industry) {
            const auto& tile = position.tiles.at(id);
            if (!tile.unit || !tile_hostile_to(position, country, tile)) return;
            const auto& enemy = definitions.armies.at(tile.unit->definition_index);
            enemies.push_back({id, enemy.minimum_range, enemy.maximum_range});
            danger_enemies.push_back({id, enemy.minimum_range, enemy.maximum_range});
            return;
        }
        if (is_tile_directly_visible(position, vis, id)) {
            const auto& tile = position.tiles.at(id);
            if (!tile.unit || !tile_hostile_to(position, country, tile)) return;
            const auto& enemy = definitions.armies.at(tile.unit->definition_index);
            enemies.push_back({id, enemy.minimum_range, enemy.maximum_range});
            danger_enemies.push_back({id, enemy.minimum_range, enemy.maximum_range});
        } else {
            const auto ev = query_epistemic_tile(position, definitions, country, vis, belief, id);
            if (ev.has_hostile_unit && ev.presence_prob_permille >= 350) {
                danger_enemies.push_back({id, ev.min_range, ev.max_range});
            }
        }
    };
    if (position.grid.wrap_east_west) {
        const bool full_row = radius64 * 2 + 3 >= width;
        for (int row = row_lo; row < row_hi; ++row) {
            if (full_row) {
                for (int col = bounds.left; col < bounds.right; ++col) {
                    const int id = row * width + col;
                    if (static_cast<std::int64_t>(position.grid.distance(source, id)) > raw_radius) continue;
                    inspect_tile(id);
                }
            } else {
                const int scan_r = static_cast<int>(radius64);
                for (int dx = -scan_r - 1; dx <= scan_r + 1; ++dx) {
                    const int col = ((x + dx) % width + width) % width;
                    if (col < bounds.left || col >= bounds.right) continue;
                    const int id = row * width + col;
                    if (static_cast<std::int64_t>(position.grid.distance(source, id)) > raw_radius) continue;
                    inspect_tile(id);
                }
            }
        }
    } else {
        const int col_lo =
            static_cast<int>(std::max<std::int64_t>(bounds.left, static_cast<std::int64_t>(x) - radius64));
        const int col_hi =
            static_cast<int>(std::min<std::int64_t>(bounds.right, static_cast<std::int64_t>(x) + radius64 + 1));
        for (int row = row_lo; row < row_hi; ++row) {
            for (int col = col_lo; col < col_hi; ++col) {
                inspect_tile(row * width + col);
            }
        }
    }
    const int initial_pressure = hostile_fire_lanes(position.grid, source, danger_enemies);
    const int guard_value = std::max(covers_city ? 100 : 0,
                                     threatened_objective(position, definitions, country, source, order != nullptr, vis));
    const auto& src_army = definitions.armies.at(unit.definition_index);
    const bool eligible_cav_scout =
        src_army.category == ArmyCategory::cavalry && !covers_city && !relieves_city && !reserve && !garrison && !wounded;
    const bool eligible_navy_scout =
        src_army.category == ArmyCategory::navy && !coastal && !wounded &&
        (src_army.type == 14 || src_army.type == 15 || enemies.empty());
    bool has_active_war = !position.city_industry;
    if (position.city_industry) {
        const bool small_synthetic = position.countries.size() <= 2;
        for (const auto& [cid, nat] : position.countries) {
            (void)nat;
            if (cid != country && (small_synthetic || !country_is_defeated_unchecked(position, cid)) &&
                countries_hostile(position, country, cid)) {
                has_active_war = true;
                break;
            }
        }
    }
    const bool active_scout = position.city_industry && has_active_war &&
                              !definitions.ai_ablation.active_recon_disabled(country) &&
                              belief != nullptr && (eligible_cav_scout || eligible_navy_scout);
    const bool target_is_hostile = [&]() {
        if (!directed || order->target < 0 || order->target >= position.grid.tile_count()) return false;
        const auto& tcell = position.tiles[static_cast<std::size_t>(order->target)];
        const bool tvis = !position.city_industry || vis.empty() ||
                          (static_cast<std::size_t>(order->target) < vis.size() &&
                           vis[static_cast<std::size_t>(order->target)] > 0);
        if (tvis) return tile_hostile_to(position, country, tcell);
        return (tcell.terrain_id != 1 || tcell.construction.has_value()) && tcell.country.has_value() &&
               countries_hostile(position, country, *tcell.country);
    }();
    const bool target_is_friendly = [&]() {
        if (!directed || order->target < 0 || order->target >= position.grid.tile_count()) return false;
        const auto& tcell = position.tiles[static_cast<std::size_t>(order->target)];
        if (tcell.country == country) return true;
        if (!coord_handoff) return false;
        const bool known_owner = !position.city_industry || vis.empty() ||
                                 is_tile_directly_visible(position, vis, order->target) ||
                                 tcell.terrain_id != 1 || tcell.construction.has_value();
        return known_owner && tcell.country.has_value() && countries_allied(position, country, *tcell.country);
    }();
    const bool target_is_threatened =
        target_is_friendly &&
        ai_nearby_threat(position, definitions, order->target, bounds, vis) > 0;
    const bool target_needs_garrison =
        target_is_friendly && order->mission == FrontMission::defend &&
        (!coord_handoff || !position.city_industry || vis.empty() ||
         position.tiles[static_cast<std::size_t>(order->target)].country == country ||
         is_tile_directly_visible(position, vis, order->target)) &&
        !position.tiles[static_cast<std::size_t>(order->target)].unit;
    const bool target_defend_staging =
        coord_handoff && target_is_friendly && order->mission == FrontMission::defend &&
        (reserve || position.grid.distance(source, order->target) > 2);
    const bool directed_active =
        !position.city_industry || target_is_hostile || target_is_threatened || target_needs_garrison ||
        target_defend_staging;
    const bool art_can_reach_siege_r2 =
        src_army.category == ArmyCategory::artillery && order &&
        order->mission == FrontMission::advance && order->target >= 0 &&
        std::any_of(landings.begin(), landings.end(), [&](int l) {
            return position.grid.distance(l, order->target) <= 2;
        });
    const bool can_recover = wounded && owner.morale_pressure == 0 && !unit.attack_blocked && unit.fort_cooldown <= 0;
    const auto recovery = [&](int tile) {
        if (!can_recover || position.tiles[tile].fire > 0) return 0;
        const auto& site = position.tiles[tile];
        const int station = station_supply(position, site, definitions);
        if (position.city_industry && unit.turns_isolated > 0 && site.country == country && station > 0)
            return std::min(unit.maximum_strength - unit.strength, station) + 3 * unit.turns_isolated;
        return std::min(unit.maximum_strength - unit.strength, station);
    };
    const AiPlan wait{-1, source, source, -1, AiPlanKind::move_or_wait};
    const bool earns_income = unit.commander && commander_income_multiplier(unit, definitions) > 1;
    const int income_here = earns_income ? garrison_income(origin, unit, owner, definitions) : 0;
    const int origin_supply = recovery(source);
    std::optional<AiPlan> best;
    int best_score = 0;
    if ((coastal && coastal_destination == source && can_wait) || guard_value > 0 || (can_wait && (origin_supply > 0 || income_here > 0))) {
        best = wait;
        best_score = 2 * origin_supply + (coastal && coastal_destination == source ? 20 : 0);
    }
    const auto consider = [&](int score, const AiPlan& plan) {
        if (score > best_score) {
            best_score = score;
            best = plan;
        }
    };
    bool encountered = false;
    for (int landing : landings) {
        const bool moving = landing != source;
        const auto& tile = position.tiles[landing];
        const int danger = moving ? hostile_fire_lanes(position.grid, landing, danger_enemies) : initial_pressure;
        const int exposure_gain = initial_pressure - danger;
        int position_gain = 0;
        bool art_screen_applied = false;
        if (moving) {
            const bool enemy_tile = !tile.country || tile_hostile_to(position, country, tile);
            const int enemy_obj_val = enemy_tile ? objective_value(tile) : 0;
            const int own_threat_val = (!enemy_tile && tile.country == country)
                ? threatened_objective(position, definitions, country, landing, order != nullptr, vis)
                : 0;
            if (enemy_tile)
                position_gain = enemy_obj_val;
            else if (tile.country == country)
                position_gain = own_threat_val;
            position_gain -= guard_value;
            if (position.dynamic_battlefield && !definitions.ai_ablation.combined_disabled(country) && !enemies.empty()) {
                const auto cat = src_army.category;
                position_gain += trench_position_value(position, country, landing, cat);
                const bool hold_terrain = tile.installation.has_value() ||
                                          (order && order->mission == FrontMission::defend);
                if (!covers_city && !relieves_city && !reserve && !coastal && hold_terrain) {
                    position_gain += chokepoint_value(position, definitions, landing) / 2;
                    if (!art_can_reach_siege_r2) {
                        position_gain +=
                            (tile.installation.has_value()
                                 ? artillery_screen_value(position, definitions, country, landing, cat, vis) / 2
                                 : (weapon_range >= 2
                                        ? std::max(0, artillery_screen_value(position, definitions, country, landing, cat, vis)) / 2
                                        : 0));
                        art_screen_applied = (cat == ArmyCategory::artillery);
                    }
                } else if (!covers_city && !relieves_city && !reserve && !coastal &&
                           cat == ArmyCategory::artillery && weapon_range >= 2 && !art_can_reach_siege_r2) {
                    position_gain += std::max(0, artillery_screen_value(position, definitions, country, landing, cat, vis)) / 2;
                    art_screen_applied = true;
                }
            }
            if (coastal) {
                if (landing == coastal_destination) position_gain += 52;
                if (coastal_destination == source) position_gain -= 20;
            } else if (directed && directed_active) {
                const int before = position.grid.distance(source,order->target);
                const int after = position.grid.distance(landing,order->target);
                // Nearby units converge. Distant garrisons and unrelated overseas commands keep local initiative.
                if (before <= 22 && after < before)
                    position_gain += (before-after) * (order->mission == FrontMission::defend ? 14 : 10);
                if (before <= 6 && after > before) position_gain -= 10*(after-before);
            }
            if (relieves_city) {
                // Cover a still-occupied city from outside its hex. A vacant city needs the relief inside.
                position_gain += 16 * (initial_gap - relief_gap(landing));
                if (landing == order->target) position_gain += 64;
                if (landing == relief_waypoint) position_gain += 32;
            }
            int income_there = income_here;
            if (earns_income) {
                const bool will_own = tile.country == country || !tile.country || tile_hostile_to(position, country, tile);
                income_there = will_own ? garrison_income(tile, unit, owner, definitions) : 0;
                position_gain += income_there - income_here;
            }
            int delta_recon = 0;
            const bool scout_front_relevant =
                position.countries.size() <= 2 ||
                (directed && (target_is_hostile || target_is_threatened) &&
                 position.grid.distance(source, order->target) <= 20 &&
                 position.grid.distance(landing, order->target) <= position.grid.distance(source, order->target));
            if (active_scout && danger == 0 && scout_front_relevant) {
                delta_recon = compute_scout_recon_delta(position, vis, *belief, source, landing, 6);
                position_gain += std::clamp(delta_recon, 0, 18);
            }
            bool allow_move = position_gain > 0;
            if (allow_move && position.city_industry && enemies.empty()) {
                const bool capturing_enemy_tile = enemy_tile && enemy_obj_val > 0;
                const bool covering_or_relieving =
                    covers_city || relieves_city || (reserve && directed_active) || own_threat_val > 0;
                const bool on_coastal_or_exp = coastal.has_value() ||
                    (order && unit.identity != 0 &&
                     (unit.identity == order->expedition_ship || unit.identity == order->expedition_transport));
                const bool income_upgrade = earns_income && income_there > income_here;
                const bool recovering_hp = recovery(landing) > origin_supply;
                if (!capturing_enemy_tile && !covering_or_relieving && !on_coastal_or_exp &&
                    !recovering_hp && !income_upgrade) {
                    const bool strictly_closer_hostile =
                        directed && directed_active && order->target >= 0 &&
                        position.grid.distance(landing, order->target) < position.grid.distance(source, order->target);
                    const bool active_recon_push =
                        active_scout && danger == 0 && scout_front_relevant &&
                        delta_recon >= (position.countries.size() <= 2 ? 1 : 6);
                    if (!active_recon_push && (position_gain < 6 || !strictly_closer_hostile)) {
                        allow_move = false;
                    }
                }
            }
            if (allow_move)
                consider(position_gain - 5 * danger, {-1, source, landing, -1, AiPlanKind::move_or_wait});
            if (wounded && (!tile.country || countries_allied(position, country, *tile.country)) && exposure_gain >= 0) {
                const int supply = recovery(landing);
                // The prospect of a shelter still admits the move. Only the
                // immediate recovery component requires uninterrupted service.
                if (supply > origin_supply || exposure_gain > 0) {
                    const bool interrupted = supply && CandidateDecision::active(country) &&
                        transfer_disrupts_industry(position.city_industry, tile) && tile.country != country &&
                        can_claim_territory(position, country, tile);
                    const int available = interrupted ? 0 : supply;
                    consider(position_gain + 16 * exposure_gain + available * 2 - 1,
                             {-1, source, landing, -1, AiPlanKind::move_or_wait});
                }
            }
        }
        if (!can_attack) continue;
        const TileRelocation landing_reloc{source, landing, country, can_claim_territory(position, country, tile)};
        const TileRelocation* reloc_ptr = moving ? &landing_reloc : nullptr;
        for (auto& enemy : enemies) {
            if (!attack_range_allows(position, definitions, source, landing, enemy.tile)) continue;
            encountered = true;
            if (!enemy.supporting_damage)
                enemy.supporting_damage = definitions.ai_ablation.combined_disabled(country)
                                              ? 0
                                              : ready_support_damage(position, definitions, country, source, enemy.tile, vis);
            const int value = exchange_value(position, definitions, landing, enemy.tile,
                                             owner.relationship_group, *enemy.supporting_damage, vis, reloc_ptr);
            const bool diversion = coastal && unit.transported && origin.terrain_id == 1 && tile.terrain_id == 1 &&
                definitions.armies.at(unit.definition_index).category != ArmyCategory::navy && enemy.tile != coastal->objective;
            // A transport may take a profitable shot en route, but a side
            // engagement must pay for its own losses before the landing.
            const int initiative = diversion ? 0 : (wounded ? 8 : 24);
            const int objective_fire = coastal && enemy.tile == coastal->objective ? 36 : 0;
            const int defense_fire = (covers_city || relieves_city) &&
                position.grid.distance(enemy.tile,order->target) == 1 ? 24 : 0;
            const auto cat = definitions.armies.at(unit.definition_index).category;
            const auto& enemy_tile = position.tiles[enemy.tile];
            const bool strongpoint_fight = enemy_tile.installation.has_value() ||
                                           tile.installation.has_value();
            int dynamic_bonus = 0;
            if (position.dynamic_battlefield && !definitions.ai_ablation.combined_disabled(country) &&
                !covers_city && !relieves_city && !reserve && !coastal) {
                if (strongpoint_fight) {
                    const int env = envelopment_bonus(position, country, landing, enemy.tile, reloc_ptr);
                    dynamic_bonus += (env * wp.flank_maneuver) / 100;
                    if (!art_screen_applied && !art_can_reach_siege_r2) {
                        dynamic_bonus += artillery_screen_value(position, definitions, country, landing, cat, vis, reloc_ptr) / 2;
                    }
                } else if (!art_screen_applied && !art_can_reach_siege_r2 &&
                           cat == ArmyCategory::artillery && weapon_range >= 2) {
                    dynamic_bonus += std::max(0, artillery_screen_value(position, definitions, country, landing, cat, vis, reloc_ptr)) / 2;
                }
            }
            const int score = initiative + value + position_gain + objective_fire + defense_fire + dynamic_bonus
                            + 5 * std::clamp(exposure_gain, -3, 3);
            if (moving)
                consider(score, {-1, source, landing, enemy.tile, AiPlanKind::move_attack});
            else
                consider(score, {-1, source, enemy.tile, -1, AiPlanKind::attack});
        }
    }
    // A free economic commander can also set out for an empty friendly building
    // just beyond this turn's reach. Recheck the route and occupancy every turn.
    if (!best && !encountered && can_move && earns_income && income_here == 0 &&
        guard_value == 0 && unit.movement > 0) {
        const auto march = query_movement(position, definitions, source,
            {country, true, 2 * unit.movement, vis, MovementVisibilityMode::fog_mask_units});
        for (int destination : march.destinations) {
            const auto& site = position.tiles[destination];
            const bool seen_unit = (!position.city_industry || is_tile_directly_visible(position, vis, destination)) &&
                                   site.unit.has_value();
            if (site.country != country || !site.construction || seen_unit) continue;
            if (std::find(landings.begin(), landings.end(), destination) != landings.end()) continue;
            const int income = garrison_income(site, unit, owner, definitions);
            if (income <= 0) continue;
            const auto path = march.path_to(destination);
            for (auto step = path.rbegin(); step != path.rend(); ++step) {
                if (*step == source || std::find(landings.begin(), landings.end(), *step) == landings.end())
                    continue;
                const int danger = hostile_fire_lanes(position.grid, *step, danger_enemies);
                if (danger == 0) consider(income, {-1, source, *step, -1, AiPlanKind::move_or_wait});
                break;
            }
        }
    }
    if (!best && encountered && can_wait) return wait;
    if (best && (best->kind == AiPlanKind::attack || best->kind == AiPlanKind::move_attack)) {
        const bool moving = best->kind == AiPlanKind::move_attack;
        const int landing = moving ? best->intermediate : source;
        const int target = moving ? best->destination : best->intermediate;
        const TileRelocation best_reloc{source, landing, country,
            moving && can_claim_territory(position, country, position.tiles[landing])};
        if (auto opening = better_opening_shot(position, definitions,
                                              country, source, landing, target, vis,
                                              moving ? &best_reloc : nullptr)) return opening;
    }
    if (!best && position.city_industry && !has_active_war && enemies.empty() && can_wait) {
        return wait;
    }
    return best;
}
} // namespace ew4::rules
