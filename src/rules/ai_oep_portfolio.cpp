#include "rules/ai_oep_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/combat_factors.hpp"
#include "rules/damage_formula.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/field_supply.hpp"
#include "rules/movement_access.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ew4::rules::oep_detail {


SimUnit make_sim_unit(const CombatSnapshot& board, const CombatDefinitions& defs,
                      int world_tile, std::int8_t local_idx,
                      const CombatUnitSnapshot& u, int owner_country,
                      bool is_friendly_side, bool garrison_reserved, bool theater_rollout) {
    SimUnit su{};
    const auto& army = defs.armies.at(u.definition_index);
    const std::size_t cat_idx = static_cast<std::size_t>(army.category);
    su.tile_idx = local_idx;
    su.start_tile_idx = local_idx;
    su.strength = static_cast<std::int16_t>(std::clamp(u.strength, 0, 32000));
    su.max_strength = static_cast<std::int16_t>(std::clamp(std::max(1, u.maximum_strength), 1, 32000));
    su.movement = static_cast<std::int16_t>(std::clamp(u.movement, 0, 120));
    su.reference_movement = static_cast<std::int16_t>(std::clamp(unit_max_movement_value(defs, u), 0, 120));
    su.max_movement = su.reference_movement;
    if (theater_rollout) {
        // Theater supply settles at each actor's own turn END. The observed
        // opponent resets first. Our baseline assumes supply. A disconnection
        // certificate at the end of ply one can change our future reset.
        const int reset = is_friendly_side ? supplied_movement(u, defs) : refreshed_movement(u, defs);
        su.max_movement = static_cast<std::int16_t>(std::clamp(reset, 0, 120));
        if (is_friendly_side) {
            su.recovery_requested = u.recovery_requested;
            const int lost = movement_after_isolation(reset, next_isolation(u.turns_isolated, false));
            su.isolated_reset = static_cast<std::int16_t>(std::clamp(lost, 0, 120));
        }
    }
    su.morale = static_cast<std::int8_t>(std::clamp(u.morale, -3, 3));
    su.base_morale = static_cast<std::int8_t>(std::clamp(u.base_morale, -3, 3));
    su.morale_duration = static_cast<std::int8_t>(std::clamp(u.morale_duration, 0, 10));
    su.morale_situation = static_cast<std::int8_t>(std::clamp(u.morale_situation, 0, 2));
    // Strict P3 fog safety: in city_industry mode only inspect own country's morale_pressure.
    if (is_friendly_side || !board.city_industry) {
        if (const auto cit = board.countries.find(owner_country); cit != board.countries.end()) {
            su.morale_pressure = static_cast<std::int8_t>(std::clamp(cit->second.morale_pressure, 0, 4));
            if (!board.city_industry && cit->second.ai_controlled) {
                su.is_ai_defense_bonus_active = true;
                su.country_defense_bonus = cit->second.defense_bonus;
            }
        }
    }
    su.fort_cooldown = static_cast<std::int8_t>(std::clamp(u.fort_cooldown, 0, 10));
    su.veteran_level = static_cast<std::int8_t>(std::clamp(u.veteran_level, 0, 10));
    su.grade = static_cast<std::int8_t>(std::clamp(army.grade, 0, 2));
    su.army_type = static_cast<std::int8_t>(std::clamp(army.type, 0, 63));
    su.category = army.category;
    su.weapon = static_cast<std::int8_t>(std::clamp(army.weapon, 0, 5));
    su.min_range = static_cast<std::int8_t>(std::clamp(army.minimum_range, 0, 8));
    su.max_range = static_cast<std::int8_t>(std::clamp(army.maximum_range, 1, 8));

    const auto faces = damage_detail::attack_faces(defs, u, army);
    su.has_steady_skill = faces.steady;
    su.min_attack = static_cast<std::int16_t>(std::clamp<std::int64_t>(faces.minimum, 0, 30000));
    su.max_attack = static_cast<std::int16_t>(std::clamp<std::int64_t>(faces.maximum, 0, 30000));
    if (u.commander) {
        su.has_commander = true;
        su.cmd_cat_ability = static_cast<std::int16_t>(u.commander->abilities[cat_idx]);
    }
    su.equip_attack = static_cast<std::int16_t>(equipment_bonus_safe(defs, u, 11, army.category));
    su.equip_defense = static_cast<std::int16_t>(equipment_bonus_safe(defs, u, 10, army.category));
    su.equipment = u.equipment;
    su.alive = u.strength > 0;
    su.attack_blocked = u.attack_blocked;
    su.transported = u.transported;
    su.is_objective = (u.objective == 1);
    su.use_full_strength_rolls = damage_detail::full_rolls(defs, u, army.category);
    su.has_skill_3 = commander_has_skill(defs, u, 3);
    su.has_skill_4 = commander_has_skill(defs, u, 4);
    su.has_skill_16 = commander_has_skill(defs, u, 16);
    su.has_skill_17_or_item12 = commander_has_skill(defs, u, 17) || commander_has_item_function(defs, u, 12);
    su.has_skill_22 = commander_has_skill(defs, u, 22);
    su.has_skill_29 = commander_has_skill(defs, u, 29);
    su.has_skill_31 = commander_has_skill(defs, u, 31);
    su.has_skill_32 = commander_has_skill(defs, u, 32);
    su.ignores_terrain = damage_detail::ignores_terrain(defs, u, army.category);
    su.geography = commander_has_skill(defs, u, 1) || commander_has_item_function(defs, u, 0);
    su.is_garrison_reserved = garrison_reserved;
    su.turns_isolated = static_cast<std::int8_t>(std::clamp(u.turns_isolated, 0, 20));
    su.behavior = static_cast<std::int8_t>(std::clamp(u.behavior, 0, 10));
    (void)world_tile;
    return su;
}

// All other occupants stay in place. Opening one blocked destination cannot
// change the ordered traversal before its first entry, so the existing march
// already contains every possible predecessor with its final balance. A full
// queue is the exception: the insertion order there also determines admission.
static bool reachable_after_clear(const CombatSnapshot& board, const CombatDefinitions& defs,
                                  int country, std::span<const std::uint8_t> vis, const SimUnit& unit,
                                  const MovementSearch& march, int target) {
    if (march.nodes.empty()) return false;
    const auto& root = march.nodes.front();
    if (march.capacity_reached || march.nodes.size() == movement_detail::search_capacity) {
        const MovementOccupancy cleared{target, std::nullopt};
        const auto detour = query_movement(board, defs, root.tile,
            {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible, {&cleared, 1}});
        return std::ranges::find(detour.destinations, target) != detour.destinations.end();
    }
    const auto& tile = board.tiles[target];
    const auto neighbors = board.grid.neighbors(target);
    const int bridges = tile.bridge_edges[0] | tile.bridge_edges[1] | tile.bridge_edges[2];
    for (int edge = 0; edge < 6; ++edge) {
        const int before = neighbors[edge];
        if (before < 0) continue;
        const auto prev = std::ranges::find(march.nodes, before, &MovementNode::tile);
        if (prev == march.nodes.end()) continue;
        const int cost = movement_entry_cost(board, defs, target, edge, unit.category, unit.transported,
                                             unit.geography, {country, false, -1, vis});
        const bool shore = unit.transported && movement_detail::sea(board.tiles[before]) != movement_detail::sea(tile);
        const movement_detail::MovementStep step{root.remaining, prev->remaining, before == root.tile};
        if (step.enter(cost, edge, tile.river_edges, bridges, shore)) return true;
    }
    return false;
}

void build_unit_portfolio(ClusterContext& ctx, int u_slot,
                          const CombatSnapshot& position,
                          const CombatDefinitions& definitions,
                          int country,
                          std::span<const std::uint8_t> vis,
                          int max_actions,
                          const MovementSearch* cached_reach) {
    auto& st = ctx.initial_state;
    const auto& su = st.friendlies[static_cast<std::size_t>(u_slot)];
    const int src_world = ctx.friendly_world_tiles[static_cast<std::size_t>(u_slot)];
    const std::int8_t src_idx = su.tile_idx;
    const bool can_move = ctx.friendly_can_move[static_cast<std::size_t>(u_slot)];
    const bool can_attack = ctx.friendly_can_attack[static_cast<std::size_t>(u_slot)];
    const bool is_pivotal = (ctx.friendly_tiers[static_cast<std::size_t>(u_slot)] == UnitAbstractionTier::pivotal);

    auto& act_arr = ctx.actions[static_cast<std::size_t>(u_slot)];
    int& act_cnt = ctx.action_counts[static_cast<std::size_t>(u_slot)];
    act_cnt = 0;

    auto add_action = [&](const OepAction& cand) -> bool {
        for (int i = 0; i < act_cnt; ++i) {
            auto& ex = act_arr[static_cast<std::size_t>(i)];
            if (ex.kind == cand.kind && ex.landing_idx == cand.landing_idx && ex.target_idx == cand.target_idx) {
                // One landing can serve several doctrines. Keep the first prior
                // and slot, including when the portfolio is already full.
                if (ctx.theater_rollout && ex.kind == OepActionKind::move_only) {
                    ex.is_retreat |= cand.is_retreat;
                    ex.is_objective_capture |= cand.is_objective_capture;
                    ex.is_amphibious_stage |= cand.is_amphibious_stage;
                    ex.creates_pincer |= cand.creates_pincer;
                    ex.is_standoff_screen |= cand.is_standoff_screen;
                }
                return false;
            }
        }
        if (act_cnt >= max_actions) return false;
        act_arr[static_cast<std::size_t>(act_cnt++)] = cand;
        return true;
    };

    // Action 0 is always WAIT (safe anchor / hold walls / screen).
    add_action(OepAction{OepActionKind::wait, src_idx, -1, -1, -1, false, false, false, false, false, false, 0});

    LandingPreview preview(ctx, st, 1, u_slot);
    auto score_attack_prior = [&](std::int8_t land_idx, int es, bool& out_pincer, bool& out_standoff,
                                  bool allow_setup) -> std::optional<int> {
        const auto& eu = st.enemies[static_cast<std::size_t>(es)];
        const auto& et = st.tiles[static_cast<std::size_t>(eu.tile_idx)];
        const auto& lt = st.tiles[static_cast<std::size_t>(land_idx)];
        const int d = ctx.grid.distance(lt.world_tile, et.world_tile);

        const auto exchange = preview.forecast(land_idx, eu.tile_idx, allow_setup);
        if (!exchange) return {};
        const auto [dealt, counter] = *exchange;
        const int eff_dealt = std::min(static_cast<int>(eu.strength), dealt);
        const int eff_counter = std::min(static_cast<int>(su.strength), counter);
        int sc = static_cast<int>(eff_dealt * 1.4f) - static_cast<int>(eff_counter * 1.15f);
        if (ctx.mission_weight > 0 && eu.tile_idx == ctx.objective_idx &&
            (ctx.directive_mission == FrontMission::advance || ctx.directive_mission == FrontMission::restore_supply)) {
            sc += 70 + eff_dealt;
        }
        if (eff_dealt >= eu.strength) {
            sc += unit_kill_value(eu);
            if (su.category == ArmyCategory::cavalry && eff_counter < su.strength) sc += 32;
        }
        if (et.city_value > 0) sc += 30;
        if (ctx.dynamic_battlefield &&
            (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy || su.army_type == 5)) {
            if ((et.construction_type >= 0 && et.construction_durability >= 30) ||
                (et.installation >= 0 && et.installation_durability >= 30)) {
                sc += 28;
            }
        }
        out_pincer = d == 1 && !sim_is_connected_trench(ctx, st, eu.tile_idx) &&
                     sim_flank_support(ctx, st, eu.tile_idx, land_idx, src_idx, 2);
        if (out_pincer) sc += 22;
        out_standoff = false;
        if ((su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) && d >= 2) {
            out_standoff = true;
            sc += 12;
        }
        return sc;
    };

    // 1. Stationary attack_only candidates (up to 3 for Pivotal, top 1 for Active).
    std::vector<OepAction> attack_only_cands;
    if (can_attack) {
        for (int es = 0; es < st.enemy_count; ++es) {
            const auto& eu = st.enemies[static_cast<std::size_t>(es)];
            if (!eu.alive || eu.tile_idx < 0) continue;
            const int ew = st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile;
            if (!attack_range_allows(position, definitions, src_world, src_world, ew)) continue;
            bool pincer = false, standoff = false;
            const auto score = score_attack_prior(src_idx, es, pincer, standoff, false);
            if (!score) continue;
            const int sc = *score;
            attack_only_cands.push_back({
                OepActionKind::attack_only, src_idx, eu.tile_idx, static_cast<std::int8_t>(es),
                -1, false, false, false, false, pincer, standoff, static_cast<std::int16_t>(std::clamp(sc, -30000, 30000))
            });
        }
        std::sort(attack_only_cands.begin(), attack_only_cands.end(), [](const OepAction& a, const OepAction& b) {
            if (a.prior_score != b.prior_score) return a.prior_score > b.prior_score;
            return a.target_idx < b.target_idx;
        });
    }

    // 2. Reachable landings (vacant + swap/unblock friendly-occupied + clearable enemy-occupied!).
    struct CandidateLanding {
        int world_tile = -1;
        std::int8_t local_idx = -1;
        std::int8_t via_idx = -1;
        bool requires_vacant = false;
        bool is_friendly_swap = false;
        bool is_enemy_clear = false;
    };
    std::vector<CandidateLanding> cand_landings;
    auto& vacant_worlds = ctx.legal_vacant_world_landings[static_cast<std::size_t>(u_slot)];
    vacant_worlds.clear();

    // One primary action per unit. Only a peer can clear a hostile
    // landing before this unit moves. Cavalry follow-ups are separate.
    bool can_follow_clear = !ctx.theater_rollout;
    for (int f = 0; f < st.friendly_count && !can_follow_clear; ++f)
        can_follow_clear = f != u_slot && ctx.friendly_can_attack[static_cast<std::size_t>(f)];
    const bool can_blitz = su.category == ArmyCategory::cavalry && can_attack;

    if (can_move) {
        MovementSearch local_reach;
        const MovementSearch& reach = cached_reach
            ? *cached_reach
            : (local_reach = query_movement(position, definitions, src_world,
                  {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible}));
        for (int dst_w : reach.destinations) {
            if (position.tiles[static_cast<std::size_t>(dst_w)].unit) continue;
            vacant_worlds.push_back(dst_w);
            const std::int8_t li = ctx.tile_map.find(dst_w);
            if (li >= 0) {
                cand_landings.push_back({dst_w, li, -1, false, false, false});
            }
        }
        // Friendly-occupied reachable nodes (for swap/unblock choreography!).
        for (const auto& node : reach.nodes) {
            if (node.tile == src_world) continue;
            const std::int8_t li = ctx.tile_map.find(node.tile);
            if (li < 0) continue;
            const auto& lt = st.tiles[static_cast<std::size_t>(li)];
            if (lt.occupant_side == 1 && ctx.friendly_can_move[static_cast<std::size_t>(lt.occupant_slot)]) {
                cand_landings.push_back({node.tile, li, -1, true, true, false});
            }
        }
        // Clear->Occupy enemy-occupied tiles (strictly restrict_to_visible + only when a visible enemy sits on a reachable site/choke!).
        if (st.enemy_count > 0 && (can_follow_clear || can_blitz)) {
            bool has_clearable_target_near = false;
            const int mrad = std::max(1, estimate_move_hex_radius(position, definitions, src_world,
                *position.tiles[static_cast<std::size_t>(src_world)].unit));
            for (int es = 0; es < st.enemy_count; ++es) {
                const auto& eu = st.enemies[static_cast<std::size_t>(es)];
                if (!eu.alive || eu.tile_idx < 0) continue;
                const auto& et = st.tiles[static_cast<std::size_t>(eu.tile_idx)];
                if ((et.city_value > 0 || et.choke_val >= 8 || eu.tile_idx == ctx.objective_idx) &&
                    ctx.grid.distance(src_world, et.world_tile) <= mrad + 1) {
                    has_clearable_target_near = true;
                    break;
                }
            }
            if (has_clearable_target_near) {
                const auto reach_clear = query_movement(position, definitions, src_world,
                    {country, false, -1, vis, MovementVisibilityMode::restrict_to_visible});
                for (const auto& node : reach_clear.nodes) {
                    if (node.tile == src_world) continue;
                    const std::int8_t li = ctx.tile_map.find(node.tile);
                    if (li < 0) continue;
                    const auto& lt = st.tiles[static_cast<std::size_t>(li)];
                    if (lt.occupant_side != 2) continue;
                    const auto path = reach_clear.path_to(node.tile);
                    if (path.size() < 2) continue;
                    int enemy_blockers = 0;
                    std::int8_t via_idx = -1;
                    for (std::size_t pi = 1; pi + 1 < path.size(); ++pi) {
                        const std::int8_t mid = ctx.tile_map.find(path[pi]);
                        if (mid < 0) { enemy_blockers = 99; break; }
                        // An occupant outside the actor set cannot be removed by an earlier action.
                        const auto& via = st.tiles[static_cast<std::size_t>(mid)];
                        const auto side = via.occupant_side;
                        if (side == SimTile::static_foe ||
                            (side == SimTile::bystander && !(ctx.passage.rights[via.force].transit & 1u))) {
                            // The unit-free search found a blocked shortcut. Only clear
                            // the proposed endpoint, keeping the real occupancy en route.
                            const MovementOccupancy cleared{node.tile, std::nullopt};
                            const auto detour = query_movement(position, definitions, src_world,
                                {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible, {&cleared, 1}});
                            const auto& legal = detour.destinations;
                            enemy_blockers = std::find(legal.begin(), legal.end(), node.tile) != legal.end() ? 0 : 2;
                            via_idx = -1;
                            break;
                        }
                        if (side == 2) {
                            ++enemy_blockers;
                            via_idx = mid;
                        }
                    }
                    if (ctx.theater_rollout && enemy_blockers == 1 &&
                        reachable_after_clear(position, definitions, country, vis, su, reach, node.tile))
                        via_idx = -1;
                    if (enemy_blockers <= 1) {
                        cand_landings.push_back({node.tile, li, via_idx, true, false, true});
                    }
                }
            }
        }
    }

    // 3. Build diverse move_attack candidates.
    std::vector<OepAction> move_attack_cands;
    if (can_move && can_attack && !cand_landings.empty() && st.enemy_count > 0) {
        for (const auto& cl : cand_landings) {
            if (cl.is_enemy_clear) continue; // Cannot move onto enemy-occupied tile AND attack from it on same move.
            const auto& lt = st.tiles[static_cast<std::size_t>(cl.local_idx)];
            if (lt.fire > 0) continue;
            for (int es = 0; es < st.enemy_count; ++es) {
                const auto& eu = st.enemies[static_cast<std::size_t>(es)];
                if (!eu.alive || eu.tile_idx < 0) continue;
                const int ew = st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile;
                const int d = ctx.grid.distance(cl.world_tile, ew);
                if (d < su.min_range || d > su.max_range) continue;
                bool pincer = false, standoff = false;
                const auto score = score_attack_prior(cl.local_idx, es, pincer, standoff,
                                                      cl.requires_vacant || can_follow_clear);
                if (!score) continue;
                int sc = *score;
                if (lt.city_value > 0 && lt.owner_side == 2) sc += lt.city_value / 2;
                if (ctx.dynamic_battlefield && lt.installation >= 0 && lt.installation_durability >= 30 &&
                    (lt.owner_side == 1 || lt.owner_side == 3)) {
                    sc += 10;
                }
                if (cl.is_friendly_swap) sc += 14; // Encourage chokepoint swap-attack diversity!
                move_attack_cands.push_back({
                    OepActionKind::move_attack, cl.local_idx, eu.tile_idx, static_cast<std::int8_t>(es),
                    cl.via_idx, cl.requires_vacant, false, (lt.city_value > 0 && lt.owner_side == 2),
                    false, pincer, standoff, static_cast<std::int16_t>(std::clamp(sc, -30000, 30000))
                });
            }
        }
        std::sort(move_attack_cands.begin(), move_attack_cands.end(), [](const OepAction& a, const OepAction& b) {
            if (a.prior_score != b.prior_score) return a.prior_score > b.prior_score;
            if (a.landing_idx != b.landing_idx) return a.landing_idx < b.landing_idx;
            return a.target_idx < b.target_idx;
        });
    }

    // 4. Build move_only candidates: objective captures (including clear->occupy & swap/unblock),
    //    pincer/screen/advance/amphibious stage, and retreat/shelter/step-aside.
    std::vector<OepAction> obj_move_cands;
    std::optional<OepAction> best_tactical_move;
    int best_tactical_score = std::numeric_limits<int>::min();
    std::optional<OepAction> best_retreat_move;
    int best_retreat_score = std::numeric_limits<int>::min();
    const bool coord_oep_relief = definitions.ai_ablation.operator_trial.coord_oep_relief(country);
    std::optional<OepAction> best_relief_move;
    int best_relief_val = -1;

    // Check whether this unit is blocking an ally behind it (enables step-aside choreography!).
    bool has_blocked_ally_behind = false;
    for (int f = 0; f < st.friendly_count; ++f) {
        if (f == u_slot || !ctx.friendly_can_move[static_cast<std::size_t>(f)]) continue;
        const auto& other = st.friendlies[static_cast<std::size_t>(f)];
        if (ctx.grid.distance(src_world, st.tiles[static_cast<std::size_t>(other.tile_idx)].world_tile) <= 2 &&
            other.strength > su.strength + 15) {
            has_blocked_ally_behind = true;
            break;
        }
    }

    const auto enemy_threat_reach = [](const SimUnit& eu) -> int {
        const int mv_hex = (eu.reference_movement > 0 && eu.category != ArmyCategory::fort)
            ? std::max(1, (static_cast<int>(eu.reference_movement) + 1) / 2)
            : 0;
        return std::max(2, mv_hex + static_cast<int>(eu.max_range));
    };

    const int src_choke = st.tiles[static_cast<std::size_t>(src_idx)].choke_val;
    int src_enemy_lanes = 0;
    for (int es = 0; es < st.enemy_count; ++es) {
        const auto& eu = st.enemies[static_cast<std::size_t>(es)];
        const int d = ctx.grid.distance(src_world, st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile);
        if (d <= enemy_threat_reach(eu)) ++src_enemy_lanes;
    }

    for (const auto& cl : cand_landings) {
        if (cl.is_enemy_clear && !can_follow_clear) continue;
        const auto& lt = st.tiles[static_cast<std::size_t>(cl.local_idx)];
        if (lt.fire > 0) continue;

        if (coord_oep_relief && !cl.requires_vacant && lt.city_value >= 60 && lt.owner_side == 1 &&
            lt.occupant_side == 0 && lt.initial_site_threat != SiteThreat::none &&
            city_entry_threatened(position, definitions, cl.world_tile, vis)) {
            const int rval = static_cast<int>(lt.city_value);
            if (rval > best_relief_val) {
                best_relief_val = rval;
                OepAction ra{};
                ra.kind = OepActionKind::move_only;
                ra.landing_idx = cl.local_idx;
                ra.is_city_relief = true;
                best_relief_move = ra;
            }
        }

        // 4a. Objective / city / chokepoint swap-unblock capture move_only.
        const bool hostile_obj = (lt.city_value > 0 && lt.owner_side == 2);
        const bool swap_choke = cl.is_friendly_swap && (lt.choke_val >= 6 || lt.city_value > 0 || lt.installation >= 0);
        const bool mission_landing = ctx.mission_weight > 0 && cl.local_idx == ctx.objective_idx &&
                                     ctx.directive_mission != FrontMission::regroup;
        if (hostile_obj || cl.is_enemy_clear || swap_choke || mission_landing) {
            int osc = lt.city_value + (cl.is_enemy_clear ? 25 : 40) + (swap_choke ? 45 : 0);
            if (ctx.directive_target >= 0 && cl.world_tile == ctx.directive_target) osc += 80;
            if (su.transported && lt.is_coastal && hostile_obj) osc += 90;
            obj_move_cands.push_back({
                OepActionKind::move_only, cl.local_idx, -1, -1, cl.via_idx,
                cl.requires_vacant, false, true, false, false, false,
                static_cast<std::int16_t>(std::clamp(osc, -30000, 30000))
            });
        }

        if (cl.requires_vacant) continue; // Tactical/retreat moves must be currently vacant.

        // 4b. Tactical screen / pincer-envelopment / directive advance / amphibious offshore stage.
        int tsc = 0;
        bool creates_pincer = false;
        bool is_amph_stage = false;
        bool is_screen = false;

        // Opposite-hex pincer check around any visible cluster enemy.
        for (int es = 0; es < st.enemy_count; ++es) {
            const auto& eu = st.enemies[static_cast<std::size_t>(es)];
            const auto& et = st.tiles[static_cast<std::size_t>(eu.tile_idx)];
            if (ctx.grid.distance(cl.world_tile, et.world_tile) == 1 &&
                !sim_is_connected_trench(ctx, st, eu.tile_idx) &&
                sim_flank_support(ctx, st, eu.tile_idx, cl.local_idx, src_idx, 2)) {
                creates_pincer = true;
                tsc += 55;
            }
        }
        // Artillery screening: melee unit stepping between friendly artillery and hostile cavalry/melee!
        if (su.category == ArmyCategory::infantry || su.category == ArmyCategory::cavalry) {
            bool adj_own_art = false;
            for (int nb : lt.nbr) {
                if (nb >= 0 && st.tiles[static_cast<std::size_t>(nb)].occupant_side == 1 &&
                    st.tiles[static_cast<std::size_t>(nb)].occupant_slot != u_slot &&
                    st.friendlies[static_cast<std::size_t>(st.tiles[static_cast<std::size_t>(nb)].occupant_slot)].category ==
                        ArmyCategory::artillery) {
                    adj_own_art = true;
                    break;
                }
            }
            if (adj_own_art) {
                tsc += 28 + lt.choke_val;
                is_screen = true;
            }
        }
        // Amphibious safe offshore staging hex adjacent to hostile coastal city.
        if ((su.transported || su.category == ArmyCategory::navy) && lt.terrain_id == 1) {
            for (int i = 0; i < st.tile_count; ++i) {
                const auto& ct = st.tiles[static_cast<std::size_t>(i)];
                if (ct.city_value > 0 && ct.owner_side == 2 && ct.is_coastal) {
                    const int d_before = ctx.grid.distance(src_world, ct.world_tile);
                    const int d_after = ctx.grid.distance(cl.world_tile, ct.world_tile);
                    if (d_after == 1 && d_before > 1) {
                        tsc += 48;
                        is_amph_stage = true;
                    } else if (d_after < d_before) {
                        tsc += (d_before - d_after) * 14;
                        is_amph_stage = true;
                    }
                }
            }
        }
        if (ctx.mission_weight > 0) {
            tsc += mission_progress(ctx, su, src_idx, cl.local_idx);
        } else if (ctx.directive_target >= 0) {
            const int d0 = ctx.order_distance[static_cast<std::size_t>(src_idx)];
            const int d1 = ctx.order_distance[static_cast<std::size_t>(cl.local_idx)];
            if (d1 < d0) tsc += (d0 - d1) * 12;
        }
        if (lt.installation >= 0 && lt.installation_durability >= 30 && (lt.owner_side == 1 || lt.owner_side == 3)) {
            tsc += 16;
        }
        if (lt.choke_val >= 8) tsc += lt.choke_val;

        if (tsc > best_tactical_score) {
            best_tactical_score = tsc;
            best_tactical_move = OepAction{
                OepActionKind::move_only, cl.local_idx, -1, -1, -1, false,
                false, false, is_amph_stage, creates_pincer, is_screen,
                static_cast<std::int16_t>(std::clamp(tsc, -30000, 30000))
            };
        }

        // 4c. Retreat / supply shelter / safe step-aside (crucial for wounded choke unblock & artillery safety!).
        int lanes = 0;
        int min_foe_d = 99;
        for (int es = 0; es < st.enemy_count; ++es) {
            const auto& eu = st.enemies[static_cast<std::size_t>(es)];
            const int d = ctx.grid.distance(cl.world_tile, st.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile);
            min_foe_d = std::min(min_foe_d, d);
            if (d <= enemy_threat_reach(eu)) ++lanes;
        }
        int rsc = (src_enemy_lanes - lanes) * 32 + (lanes == 0 ? 45 : 0) + std::min(min_foe_d, 5) * 10;
        if (preserving_force(ctx)) rsc += mission_progress(ctx, su, src_idx, cl.local_idx);
        if (ctx.passage.supplies_our_force(lt)) {
            rsc += static_cast<int>(lt.supply_value) * 2;
        }
        if (has_blocked_ally_behind && (src_choke >= 6 || src_enemy_lanes > 0)) {
            rsc += 22; // Stepping off chokepoint to let fresh ally step in!
        }
        if (su.category == ArmyCategory::artillery) {
            // Artillery prefers stepping behind an adjacent friendly melee screen!
            for (int nb : lt.nbr) {
                if (nb >= 0 && st.tiles[static_cast<std::size_t>(nb)].occupant_side == 1 &&
                    st.tiles[static_cast<std::size_t>(nb)].occupant_slot != u_slot) {
                    const auto cat = st.friendlies[static_cast<std::size_t>(
                        st.tiles[static_cast<std::size_t>(nb)].occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) {
                        rsc += 24;
                        break;
                    }
                }
            }
        }
        if (rsc > best_retreat_score) {
            best_retreat_score = rsc;
            best_retreat_move = OepAction{
                OepActionKind::move_only, cl.local_idx, -1, -1, -1, false,
                true, false, false, false, false,
                static_cast<std::int16_t>(std::clamp(rsc, -30000, 30000))
            };
        }
    }

    std::sort(obj_move_cands.begin(), obj_move_cands.end(), [](const OepAction& a, const OepAction& b) {
        if (a.prior_score != b.prior_score) return a.prior_score > b.prior_score;
        return a.landing_idx < b.landing_idx;
    });

    // Retain an executable order endpoint even when the rich attack portfolio fills its cap.
    if (ctx.mission_weight > 0 && !obj_move_cands.empty() && obj_move_cands.front().landing_idx == ctx.objective_idx) {
        add_action(obj_move_cands.front());
    }
    if (preserving_force(ctx) && vulnerable_corps(su) && best_retreat_move) add_action(*best_retreat_move);
    if (is_pivotal) {
        // Paper #6 Pivotal 12-action rich portfolio:
        // - Up to 3 attack_only
        for (int i = 0; i < std::min<int>(3, static_cast<int>(attack_only_cands.size())); ++i) {
            add_action(attack_only_cands[static_cast<std::size_t>(i)]);
        }
        // - Up to 5 diverse move_attack:
        //   (1) best raw exchange, (2) best pincer, (3) best standoff/screen,
        //   (4) best swap/fortified choke, (5) best secondary WTA target, then fill up to 5.
        int ma_added = 0;
        if (!move_attack_cands.empty()) {
            const int primary_target = move_attack_cands[0].target_enemy_slot;
            if (add_action(move_attack_cands[0])) ++ma_added;

            auto pick_first = [&](auto pred) {
                if (ma_added >= 5) return;
                for (const auto& c : move_attack_cands) {
                    if (pred(c)) {
                        if (add_action(c)) ++ma_added;
                        break;
                    }
                }
            };
            pick_first([](const OepAction& c) { return c.creates_pincer; });
            pick_first([](const OepAction& c) { return c.is_standoff_screen; });
            pick_first([&](const OepAction& c) {
                return c.requires_vacant_landing || st.tiles[static_cast<std::size_t>(c.landing_idx)].installation >= 0 ||
                       st.tiles[static_cast<std::size_t>(c.landing_idx)].choke_val >= 8;
            });
            pick_first([&](const OepAction& c) { return c.target_enemy_slot != primary_target; });
            for (const auto& c : move_attack_cands) {
                if (ma_added >= 5) break;
                if (add_action(c)) ++ma_added;
            }
        }
        // - Up to 2 move_only objective captures / clear->occupy / swap-unblock.
        for (int i = 0; i < std::min<int>(2, static_cast<int>(obj_move_cands.size())); ++i) {
            add_action(obj_move_cands[static_cast<std::size_t>(i)]);
        }
        // - 1 tactical screen / pincer / advance / amphibious stage.
        if (best_tactical_move) add_action(*best_tactical_move);
        // - 1 retreat / shelter / step-aside.
        if (best_retreat_move) add_action(*best_retreat_move);
        // - If still under cap (12) and no enemies (e.g. A3N disabled on rear unit), fill with diverse vacant moves.
        if (act_cnt < max_actions && !cand_landings.empty()) {
            for (const auto& cl : cand_landings) {
                if (act_cnt >= max_actions) break;
                if (cl.requires_vacant) continue;
                add_action({OepActionKind::move_only, cl.local_idx, -1, -1, -1, false, false, false, false, false, false, 0, false, true});
            }
        }
        // - Non-emergency vacant own-city relief admitted without displacing or reordering ordinary options:
        //   if already present in the portfolio, tag in-place; else append if under cap or replace final BFS filler.
        if (best_relief_move) {
            bool tagged = false;
            for (int i = 0; i < act_cnt; ++i) {
                auto& ex = act_arr[static_cast<std::size_t>(i)];
                if (ex.kind == OepActionKind::move_only && ex.landing_idx == best_relief_move->landing_idx) {
                    ex.is_city_relief = true;
                    tagged = true;
                    break;
                }
            }
            if (!tagged) {
                if (act_cnt < max_actions) {
                    add_action(*best_relief_move);
                } else if (act_cnt > 0 && act_arr[static_cast<std::size_t>(act_cnt - 1)].is_filler) {
                    act_arr[static_cast<std::size_t>(act_cnt - 1)] = *best_relief_move;
                }
            }
        }
    } else {
        // Paper #6 Active 4-action compact helper portfolio:
        // [0] wait, [1] best attack/move_attack, [2] best objective/tactical move, [3] retreat (or 2nd best attack).
        std::optional<OepAction> best_atk;
        if (!attack_only_cands.empty()) best_atk = attack_only_cands[0];
        if (!move_attack_cands.empty() &&
            (!best_atk || move_attack_cands[0].prior_score > best_atk->prior_score)) {
            best_atk = move_attack_cands[0];
        }
        if (best_atk) add_action(*best_atk);

        if (!obj_move_cands.empty()) add_action(obj_move_cands[0]);
        else if (best_tactical_move) add_action(*best_tactical_move);

        const bool wounded = static_cast<int>(su.strength) * 100 <= static_cast<int>(su.max_strength) * 45;
        if ((wounded || has_blocked_ally_behind) && best_retreat_move) {
            add_action(*best_retreat_move);
        } else if (best_tactical_move) {
            add_action(*best_tactical_move);
        } else if (best_retreat_move) {
            add_action(*best_retreat_move);
        }
        // Admit non-emergency relief on Active units only by tagging an existing entry or filling a spare slot (<= 4).
        if (best_relief_move) {
            bool tagged = false;
            for (int i = 0; i < act_cnt; ++i) {
                auto& ex = act_arr[static_cast<std::size_t>(i)];
                if (ex.kind == OepActionKind::move_only && ex.landing_idx == best_relief_move->landing_idx) {
                    ex.is_city_relief = true;
                    tagged = true;
                    break;
                }
            }
            if (!tagged && act_cnt < max_actions) add_action(*best_relief_move);
        }
    }

    // 5. Build Cavalry Blitz follow-up table (up to 4 options: [0] none, [1..2] occupy vacated/adjacent city, [3] 2nd attack).
    auto& b_arr = ctx.blitz_options[static_cast<std::size_t>(u_slot)];
    int& b_cnt = ctx.blitz_counts[static_cast<std::size_t>(u_slot)];
    b_cnt = 0;
    b_arr[static_cast<std::size_t>(b_cnt++)] = {OepActionKind::wait, -1, -1};
    if (can_blitz) {
        // Prefer stepping into adjacent enemy-held city/objective (vacated by stationary blitz kill!).
        for (const auto& cl : cand_landings) {
            if (b_cnt >= kMaxBlitzOptions - 1) break;
            const auto& lt = st.tiles[static_cast<std::size_t>(cl.local_idx)];
            if (lt.city_value > 0 && lt.owner_side == 2 &&
                ctx.grid.distance(src_world, cl.world_tile) <= 2) {
                b_arr[static_cast<std::size_t>(b_cnt++)] = {OepActionKind::move_only, cl.local_idx, -1, cl.via_idx};
            }
        }
        // Also allow a second attack on another adjacent visible enemy!
        for (const auto& ac : attack_only_cands) {
            if (b_cnt >= kMaxBlitzOptions) break;
            b_arr[static_cast<std::size_t>(b_cnt++)] = {OepActionKind::attack_only, ac.target_idx, ac.target_enemy_slot};
        }
    }
}

} // namespace ew4::rules::oep_detail
