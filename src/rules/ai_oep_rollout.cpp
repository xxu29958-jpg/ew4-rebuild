#include "search/adversary.hpp"
#include "search/risk.hpp"
#include "rules/ai_oep_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/damage_formula.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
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

std::uint64_t compute_genome_signature(const OepGenome& g, int n_units) noexcept {
    SplitMix64 h;
    for (int i = 0; i < n_units; ++i) {
        h.mix(static_cast<std::uint64_t>(g.order[static_cast<std::size_t>(i)] & 0xff) |
              (static_cast<std::uint64_t>(g.action_idx[static_cast<std::size_t>(i)] & 0xff) << 8) |
              (static_cast<std::uint64_t>(g.blitz_idx[static_cast<std::size_t>(i)] & 0xff) << 16));
    }
    return h.state;
}


// Only commanded units collected by the cluster builder can join the local
// simulation. Retain their turn flags and never displace a selected actor.
static auto include_spent_defenders(LocalClusterState& state) noexcept {
    std::array<std::int8_t, kMaxClusterSpentFriendly> sources{};
    const int first = state.friendly_count;
    for (int sf = 0; sf < state.spent_friendly_count && state.friendly_count < kMaxClusterFriendly; ++sf) {
        const auto& unit = state.spent_friendlies[sf];
        if (!unit.alive || unit.tile_idx < 0 || unit.tile_idx >= state.tile_count) continue;
        auto& tile = state.tiles[unit.tile_idx];
        if (tile.occupant_side != 3) continue;
        const int slot = state.friendly_count++;
        sources[slot - first] = static_cast<std::int8_t>(sf);
        tile.occupant_side = 1;
        tile.occupant_slot = static_cast<std::int8_t>(slot);
        state.friendlies[slot] = unit;
    }
    // Nothing left to refresh from an earlier snapshot after taking damage.
    state.spent_friendly_count = 0;
    return sources;
}

int projected_station_recovery(const ClusterContext& ctx, const SimUnit& u, const SimTile& site) noexcept {
    if (!u.alive || u.tile_idx < 0 || u.tile_idx >= ctx.initial_state.tile_count) return 0;
    if (ctx.theater_rollout) {
        if (u.morale_pressure || !resting_for_recovery(u.fort_cooldown, u.attack_blocked, u.recovery_requested))
            return 0;
        // Compare hosts at the landing, never the origin. During this
        // first ply all acting formations are ours. A prior friendly
        // capture still interrupts service even if its mover has left.
        if (site.transfer_disrupts && ctx.initial_state.tiles[u.tile_idx].host != site.host) return 0;
    }
    return std::min(static_cast<int>(u.max_strength - u.strength), static_cast<int>(site.supply_value));
}

Ply1SimMetrics simulate_ply1_genome(const ClusterContext& ctx, const OepGenome& g,
                                    LocalClusterState& out_state) noexcept {
    out_state = ctx.initial_state;
    Ply1SimMetrics m{};
    const int n = out_state.friendly_count;
    // The genome still controls just the original n actors. Other defenders
    // can suffer splash now and be targeted during the opposing turn.
    std::array<std::int8_t, kMaxClusterSpentFriendly> defenders{};
    if (ctx.theater_rollout && out_state.spent_friendly_count)
        defenders = include_spent_defenders(out_state);
    // A cancelled operation stays cancelled even if an independent action
    // subsequently empties the target. Only the conditional entry depends on it.
    bool retired = false;
    bool opened_by_vanguard = false;
    const auto& s = ctx.surge;
    auto settle_strike = [&](int actor, int target) {
        if (s.entry_action < 0 || target != s.target || (actor != s.prep && actor != s.vanguard)) return;
        const bool prep = actor == s.prep;
        const auto strike = prep ? SurgeStrike::preparation : SurgeStrike::vanguard;
        const auto& v = out_state.friendlies[s.vanguard];
        const auto& u = out_state.friendlies[actor];
        if (!surge_defender_matches(strike, out_state.tiles[target].occupant_side != 0) ||
            !u.alive || u.morale == -3 || !v.alive ||
            (prep && (v.tile_idx != s.approach || v.attack_blocked)) ||
            (!prep && v.tile_idx != s.approach && !surge_path_open(ctx, out_state)))
            retired = true;
        else if (!prep)
            opened_by_vanguard = true;
    };

    for (int step = 0; step < n; ++step) {
        const std::int8_t u_slot = g.order[static_cast<std::size_t>(step)];
        if (u_slot < 0 || u_slot >= n) continue;
        auto& u = out_state.friendlies[static_cast<std::size_t>(u_slot)];
        if (!u.alive || u.tile_idx < 0) continue;

        const int a_cnt = ctx.action_counts[static_cast<std::size_t>(u_slot)];
        const int a_idx = std::clamp<int>(g.action_idx[static_cast<std::size_t>(u_slot)], 0, std::max(0, a_cnt - 1));
        const auto& act = ctx.actions[static_cast<std::size_t>(u_slot)][static_cast<std::size_t>(a_idx)];

        if (act.kind == OepActionKind::wait) {
            continue;
        }

        const auto route_open = [&](std::int8_t via) {
            return via < 0 || !out_state.tiles[via].hostile_occupant();
        };

        if (act.surge_entry && (retired || !opened_by_vanguard || !surge_path_open(ctx, out_state))) {
            ++m.illegal_wait_degrades;
            continue;
        }

        if (act.kind == OepActionKind::move_only) {
            if (!route_open(act.via_tile_idx) ||
                !sim_execute_move(ctx, out_state, 1, u_slot, act.landing_idx)) {
                ++m.illegal_wait_degrades;
            }
            continue;
        }

        if (act.kind == OepActionKind::move_attack) {
            if (!route_open(act.via_tile_idx) ||
                !sim_execute_move(ctx, out_state, 1, u_slot, act.landing_idx)) {
                ++m.illegal_wait_degrades;
                continue;
            }
        }

        // Execute attack (either attack_only or post-move attack of move_attack).
        const auto res = sim_execute_attack(ctx, out_state, 1, u_slot, act.target_idx);
        if (!res.executed) {
            ++m.illegal_wait_degrades;
            continue;
        }
        settle_strike(u_slot, act.target_idx);
        m.durability_tiers_breached += res.durability_tiers_breached;
        m.friendly_splash_pen += res.friendly_splash_damage * 3;

        // Exact Cavalry Blitz follow-up (attack_action.cpp:188-191):
        // If stationary attack_only killed enemy, movement is still > 0 AND !attack_blocked!
        // If move_attack killed enemy, movement == 0 but !attack_blocked allows a 2nd attack!
        if (res.blitz_triggered && u.alive) {
            ++m.blitz_kills;
            const int b_cnt = ctx.blitz_counts[static_cast<std::size_t>(u_slot)];
            if (b_cnt > 1) {
                const int b_sel = std::clamp<int>(g.blitz_idx[static_cast<std::size_t>(u_slot)], 0, b_cnt - 1);
                const auto& bopt = ctx.blitz_options[static_cast<std::size_t>(u_slot)][static_cast<std::size_t>(b_sel)];
                if (bopt.kind == OepActionKind::move_only && u.movement > 0 &&
                    (!ctx.theater_rollout || route_open(bopt.via_tile_idx))) {
                    (void)sim_execute_move(ctx, out_state, 1, u_slot, bopt.dest_idx);
                } else if (bopt.kind == OepActionKind::attack_only && !u.attack_blocked) {
                    const auto bres = sim_execute_attack(ctx, out_state, 1, u_slot, bopt.dest_idx);
                    if (bres.executed) {
                        settle_strike(u_slot, bopt.dest_idx);
                        m.durability_tiers_breached += bres.durability_tiers_breached;
                        m.friendly_splash_pen += bres.friendly_splash_damage * 3;
                    }
                }
            }
        }
    }

    // Score S_0 -> S_1 using DoctrineWeightProfile.
    const auto& s0 = ctx.initial_state;
    const auto& s1 = out_state;
    double score = objective_value(ctx, s1) - objective_value(ctx, s0);

    // 1. Material & casualties.
    for (int e = 0; e < s1.enemy_count; ++e) {
        const auto& e0 = s0.enemies[static_cast<std::size_t>(e)];
        const auto& e1 = s1.enemies[static_cast<std::size_t>(e)];
        const int dmg = std::max(0, static_cast<int>(e0.strength) - static_cast<int>(e1.strength));
        score += static_cast<double>(dmg) * 1.25 * ctx.w_off;
        if (e0.alive && !e1.alive) {
            score += static_cast<double>(unit_kill_value(e0)) * ctx.w_off;
        } else if (e1.alive) {
            if (e1.morale_situation > e0.morale_situation) {
                score += static_cast<double>((e1.morale_situation - e0.morale_situation) * 18) * ctx.w_flank;
            }
        }
    }
    for (int f = 0; f < s1.friendly_count; ++f) {
        const auto& f0 = f < n ? s0.friendlies[f] : s0.spent_friendlies[defenders[f - n]];
        const auto& f1 = s1.friendlies[static_cast<std::size_t>(f)];
        const int lost = std::max(0, static_cast<int>(f0.strength) - static_cast<int>(f1.strength));
        double loss_mult = 1.20 * ctx.w_def;
        if (preserving_force(ctx) && vulnerable_corps(f0)) loss_mult *= 1.45;
        if (f0.strength * 3 <= f0.max_strength) loss_mult *= 1.30;
        score -= static_cast<double>(lost) * loss_mult;
        if (f0.alive && !f1.alive) {
            score -= static_cast<double>(unit_kill_value(f0) + 12) * ctx.w_def;
            if (f0.has_commander) score -= 50.0 * ctx.w_def;
        }
    }

    // 2. City / port / objective control & durability breaches.
    for (int i = 0; i < s1.tile_count; ++i) {
        const auto& t0 = s0.tiles[static_cast<std::size_t>(i)];
        const auto& t1 = s1.tiles[static_cast<std::size_t>(i)];
        if (t0.city_value > 0) {
            if (t0.owner_side == 2 && t1.owner_side == 1) {
                double cap_bonus = static_cast<double>(t0.city_value) * ctx.w_off;
                if (t0.is_coastal && t1.occupant_side == 1 &&
                    s1.friendlies[static_cast<std::size_t>(t1.occupant_slot)].transported) {
                    cap_bonus *= (0.75 + 0.25 * ctx.w_amph);
                }
                score += cap_bonus;
            }
            // Count vacancy exposure separately from combat losses under fire.
            if (t0.initial_site_threat == SiteThreat::possible_entry &&
                t0.occupant_side == 1 && t1.occupant_side != 1) {
                score -= static_cast<double>(std::max(140, static_cast<int>(t0.city_value))) * ctx.w_def;
            }
        }
        // Durability drop on still-hostile cities/forts under dynamic_battlefield.
        if (ctx.dynamic_battlefield && t1.owner_side == 2) {
            // Offshore fire into an unrelated inland garrison cannot finish a breach
            // without a landing force. Its actual casualties still count in full.
            const double siege = ctx.mission_weight > 0 && !ctx.has_assault_corps &&
                t1.terrain_id != 1 && i != ctx.objective_idx ? 0.25 * ctx.w_siege : ctx.w_siege;
            if (t0.construction_type >= 0 && t1.construction_durability < t0.construction_durability) {
                score += static_cast<double>(t0.construction_durability - t1.construction_durability) * 0.45 * siege;
            }
            if (t0.installation >= 0) {
                const int d1 = t1.installation >= 0 ? static_cast<int>(t1.installation_durability) : 0;
                if (d1 < t0.installation_durability) {
                    score += static_cast<double>(t0.installation_durability - d1) * 0.30 * siege;
                }
            }
        }
    }
    score += static_cast<double>(m.durability_tiers_breached * 24) * ctx.w_siege;
    score += static_cast<double>(m.blitz_kills * 16) * ctx.w_off;
    score -= static_cast<double>(m.friendly_splash_pen);

    // 3. Positional quality (envelopment, trenches, chokepoints, screens, supply, directive, epistemic danger).
    for (int f = 0; f < n; ++f) {
        const auto& f0 = s0.friendlies[static_cast<std::size_t>(f)];
        const auto& f1 = s1.friendlies[static_cast<std::size_t>(f)];
        if (!f1.alive || f1.tile_idx < 0) continue;
        const auto& t1 = s1.tiles[static_cast<std::size_t>(f1.tile_idx)];
        const auto& t0 = s0.tiles[static_cast<std::size_t>(f0.start_tile_idx)];

        if (f1.morale_situation == 1) score -= 18.0 * ctx.w_def;
        else if (f1.morale_situation == 2) score -= 42.0 * ctx.w_def;

        if (t1.fire > 0) score -= 18.0 * t1.fire;

        if (ctx.dynamic_battlefield && f1.category != ArmyCategory::navy && f1.category != ArmyCategory::fort) {
            if (t1.installation >= 0 && t1.installation_durability >= 30 &&
                (t1.owner_side == 1 || t1.owner_side == 3)) {
                score += (sim_is_connected_trench(ctx, s1, f1.tile_idx) ? 12.0 : 6.0) * ctx.w_def;
            }
            if (t1.choke_val >= 8 && t1.choke_val > t0.choke_val) {
                score += static_cast<double>(t1.choke_val) * 0.65 * ctx.w_def;
            }
        }

        // Artillery local screen check (moderate weight in Ply-1; Ply-2 resolves true multi-hex cavalry threat).
        if (ctx.dynamic_battlefield && f1.category == ArmyCategory::artillery) {
            int adj_screen = (sim_is_trench_or_bunker(t1.installation) && t1.installation_durability >= 30) ? 1 : 0;
            int adj_foe_melee = 0;
            for (int nb : t1.nbr) {
                if (nb < 0) continue;
                const auto& nt = s1.tiles[static_cast<std::size_t>(nb)];
                if (nt.occupant_side == 1) {
                    const auto cat = s1.friendlies[static_cast<std::size_t>(nt.occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) ++adj_screen;
                } else if (nt.occupant_side == 3) {
                    const auto cat = s1.static_allies[static_cast<std::size_t>(nt.occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) ++adj_screen;
                } else if (nt.occupant_side == 2) {
                    const auto cat = s1.enemies[static_cast<std::size_t>(nt.occupant_slot)].category;
                    if (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) ++adj_foe_melee;
                }
            }
            if (adj_foe_melee > 0 && adj_screen == 0) score -= 14.0 * ctx.w_def;
            else if (adj_foe_melee == 0 && adj_screen >= 1) score += 8.0 * ctx.w_def;
        }

        // Wounded shelter & supply recovery.
        const bool wounded = static_cast<int>(f1.strength) * 100 <= static_cast<int>(f1.max_strength) * 40;
        const bool supplied = ctx.passage.supplies_our_force(t1);
        if (wounded && t1.fire == 0 && supplied) {
            const int rec = projected_station_recovery(ctx, f1, t1);
            score += static_cast<double>(rec) * 1.4 * ctx.w_def;
            // Reward wounded unit moving away from adjacent enemies.
            int adj_e0 = 0, adj_e1 = 0;
            for (int d = 0; d < 6; ++d) {
                if (sim_dir_has_enemy_unit(ctx, s0, f0.start_tile_idx, d, 1)) ++adj_e0;
                if (sim_dir_has_enemy_unit(ctx, s1, f1.tile_idx, d, 1)) ++adj_e1;
            }
            if (adj_e1 < adj_e0) score += static_cast<double>((adj_e0 - adj_e1) * 14) * ctx.w_def;
        }

        // Directive advance progress.
        if (ctx.mission_weight > 0) {
            score += mission_progress(ctx, f0, f0.start_tile_idx, f1.tile_idx);
            const bool shelter = ctx.passage.theater_diplomacy ? supplied : t1.owner_side != 2;
            if (preserving_force(ctx) && vulnerable_corps(f0) && shelter) {
                score += std::min(15, static_cast<int>(t1.supply_value)) * ctx.w_def;
            }
        } else if (ctx.directive_target >= 0 && f1.tile_idx != f0.start_tile_idx) {
            const int d0 = ctx.order_distance[static_cast<std::size_t>(f0.start_tile_idx)];
            const int d1 = ctx.order_distance[static_cast<std::size_t>(f1.tile_idx)];
            if (d0 <= 16 && d1 < d0) {
                score += static_cast<double>((d0 - d1) * 6) * ctx.w_off;
            }
        }

        // Economy-of-motion tie-breaker: when stationary standoff fire achieves the exact same
        // tactical outcome as shifting sideways to an identical open tile, prefer stationary fire.
        if (f1.tile_idx != f0.start_tile_idx && t1.city_value == 0 && t1.installation < 0 && t1.choke_val < 8) {
            score -= 2.0;
        }

        // Epistemic unseen-contact danger (never leaks hidden truth).
        for (int ep = 0; ep < ctx.epistemic_threat_count; ++ep) {
            const auto& et = ctx.epistemic_threats[static_cast<std::size_t>(ep)];
            const int d = ctx.grid.distance(t1.world_tile, et.tile);
            if (d >= et.min_range && d <= et.max_range) {
                score -= (8.0 * static_cast<double>(et.prob_permille) / 1000.0) * ctx.w_def;
            }
        }
    }

    // Small penalty for degraded/illegal moves so evolution strongly favors valid execution order.
    score -= static_cast<double>(m.illegal_wait_degrades * 6);

    m.score = static_cast<int>(std::lround(score));
    return m;
}

// -----------------------------------------------------------------------------
// Paper #5 — Ply-2 Opponent Counter-Turn Rollout (S_1 -> S_2)
// -----------------------------------------------------------------------------

bool ply2_has_active_threat(const ClusterContext& ctx, const LocalClusterState& s1) noexcept {
    for (int e = 0; e < s1.enemy_count; ++e) {
        const auto& eu = s1.enemies[static_cast<std::size_t>(e)];
        if (!eu.alive || eu.tile_idx < 0 || eu.morale == -3) continue;
        const int e_world = s1.tiles[static_cast<std::size_t>(eu.tile_idx)].world_tile;
        // A temporary slowdown must not suppress an existing reply review.
        const int budget = std::max(eu.reference_movement, eu.max_movement);
        const int reach = (budget > 0 ? std::max(1, (budget + 1) / 2) : 0) +
                          static_cast<int>(eu.max_range) + 1;
        for (int f = 0; f < s1.friendly_count; ++f) {
            const auto& fu = s1.friendlies[static_cast<std::size_t>(f)];
            if (!fu.alive || fu.tile_idx < 0) continue;
            if (ctx.grid.distance(e_world, s1.tiles[static_cast<std::size_t>(fu.tile_idx)].world_tile) <= reach) {
                return true;
            }
        }
        for (int i = 0; i < s1.tile_count; ++i) {
            const auto& t = s1.tiles[static_cast<std::size_t>(i)];
            if (t.city_value > 0 && t.owner_side == 1 && ctx.grid.distance(e_world, t.world_tile) <= reach) {
                return true;
            }
        }
    }
    return false;
}

bool ply3_has_continuation_opportunity(const ClusterContext& ctx, const LocalClusterState& s2) noexcept {
    int alive_friendly = 0;
    for (int f = 0; f < s2.friendly_count; ++f) {
        if (s2.friendlies[static_cast<std::size_t>(f)].alive) ++alive_friendly;
    }
    for (int sf = 0; sf < s2.spent_friendly_count; ++sf) {
        if (s2.spent_friendlies[static_cast<std::size_t>(sf)].alive) ++alive_friendly;
    }
    if (alive_friendly == 0) return false;
    for (int e = 0; e < s2.enemy_count; ++e) {
        if (s2.enemies[static_cast<std::size_t>(e)].alive) return true;
    }
    for (int i = 0; i < s2.tile_count; ++i) {
        const auto& t = s2.tiles[static_cast<std::size_t>(i)];
        if (t.city_value > 0 && t.owner_side == 2) {
            for (int f = 0; f < s2.friendly_count; ++f) {
                const auto& fu = s2.friendlies[static_cast<std::size_t>(f)];
                if (!fu.alive || fu.tile_idx < 0) continue;
                if (ctx.grid.distance(s2.tiles[static_cast<std::size_t>(fu.tile_idx)].world_tile, t.world_tile) <= 4) {
                    return true;
                }
            }
            for (int sf = 0; sf < s2.spent_friendly_count; ++sf) {
                const auto& su = s2.spent_friendlies[static_cast<std::size_t>(sf)];
                if (!su.alive || su.tile_idx < 0) continue;
                if (ctx.grid.distance(s2.tiles[static_cast<std::size_t>(su.tile_idx)].world_tile, t.world_tile) <= 4) {
                    return true;
                }
            }
        }
    }
    return false;
}

namespace {
void occupy_after_blitz(const ClusterContext& ctx, LocalClusterState& state,
                        std::int8_t side, std::int8_t slot, std::int8_t target,
                        std::array<std::int8_t, kMaxClusterTiles>& reachable) noexcept {
    const auto& mover = side == 1 ? state.friendlies[slot] : state.enemies[slot];
    if (!mover.alive || mover.movement <= 0 || target < 0) return;
    const auto& site = state.tiles[target];
    if (site.occupant_side || site.city_value <= 0 ||
        ctx.grid.distance(state.tiles[mover.tile_idx].world_tile, site.world_tile) != 1) return;
    if (ctx.theater_rollout) {
        // The pre-attack search saw a garrison. Recompute on the cleared
        // board, including transport, blocked sea edges and access rights.
        const int n = sim_reachable_vacant_tiles(ctx, state, mover, side, reachable);
        if (std::find(reachable.begin(), reachable.begin() + n, target) == reachable.begin() + n) return;
    }
    (void)sim_execute_move(ctx, state, side, slot, target);
}
} // namespace

int simulate_ply2_opponent_turn(const ClusterContext& ctx, const LocalClusterState& s1,
                                LocalClusterState& s2, SupplyMemo* memo) noexcept {
    prepare_opponent_state(ctx, s1, s2, memo);

    // 1. Refresh surviving enemies for opponent's turn.
    std::array<std::int8_t, kMaxClusterEnemy> enemy_order{};
    int active_enemies = 0;
    for (int e = 0; e < s2.enemy_count; ++e) {
        auto& eu = s2.enemies[static_cast<std::size_t>(e)];
        if (!eu.alive || eu.tile_idx < 0) continue;
        if (eu.fort_cooldown > 0) --eu.fort_cooldown;
        eu.attack_blocked = false;
        eu.movement = (eu.morale == -3 || eu.category == ArmyCategory::fort) ? 0 : eu.max_movement;
        if (eu.morale != -3) {
            enemy_order[static_cast<std::size_t>(active_enemies++)] = static_cast<std::int8_t>(e);
        }
    }

    // Respect the public country rotation before ordering units within each turn.
    const auto earlier = [&](std::int8_t a, std::int8_t b) {
        if (ctx.enemy_turn[a] != ctx.enemy_turn[b]) return ctx.enemy_turn[a] < ctx.enemy_turn[b];
        const auto& ua = s2.enemies[static_cast<std::size_t>(a)];
        const auto& ub = s2.enemies[static_cast<std::size_t>(b)];
        auto prio = [](const SimUnit& u) {
            if (u.category == ArmyCategory::artillery || u.category == ArmyCategory::navy) return 3;
            if (u.category == ArmyCategory::cavalry) return 2;
            return 1;
        };
        const int pa = prio(ua);
        const int pb = prio(ub);
        if (pa != pb) return pa > pb;
        return ua.strength > ub.strength;
    };
    // The cluster producer caps this prefix at twelve. As on the friendly
    // turn, preserve the original scan order for exactly equal priorities.
    for (int i = 1; i < active_enemies; ++i) {
        for (int j = i; j > 0 && earlier(enemy_order[j], enemy_order[j - 1]); --j)
            std::swap(enemy_order[j], enemy_order[j - 1]);
    }

    std::array<std::int8_t, kMaxClusterTiles> reach_buf{};

    // 2. Greedy adversarial enemy actions on S_2.
    for (int oi = 0; oi < active_enemies; ++oi) {
        const std::int8_t eslot = enemy_order[static_cast<std::size_t>(oi)];
        auto& eu = s2.enemies[static_cast<std::size_t>(eslot)];
        if (!eu.alive || eu.tile_idx < 0 || eu.morale == -3) continue;

        const std::int8_t orig_idx = eu.tile_idx;
        const int vacated = ctx.theater_rollout ? orig_idx : -1;
        const bool hold_own_city = (s2.tiles[static_cast<std::size_t>(orig_idx)].city_value >= 100 &&
                                    s2.tiles[static_cast<std::size_t>(orig_idx)].owner_side == 2);

        int reach_count = 0;
        if (eu.movement > 0 && !hold_own_city) {
            reach_count = sim_reachable_vacant_tiles(ctx, s2, eu, 2, reach_buf);
        }

        // Candidate list: staying at orig_idx plus all reachable vacant tiles.
        int best_score = 0; // Wait = 0
        OepActionKind best_kind = OepActionKind::wait;
        std::int8_t best_land = orig_idx;
        std::int8_t best_tgt = -1;

        LandingPreview preview(ctx, s2, 2, eslot);
        auto eval_enemy_shot = [&](std::int8_t from_idx, std::int8_t f_idx, int land_bonus) {
            const auto& ft = s2.tiles[static_cast<std::size_t>(f_idx)];
            if (ft.occupant_side != 1 || ft.occupant_slot < 0) return;
            const auto& fu = s2.friendlies[static_cast<std::size_t>(ft.occupant_slot)];
            if (!fu.alive) return;
            const int d = ctx.grid.distance(s2.tiles[static_cast<std::size_t>(from_idx)].world_tile, ft.world_tile);
            if (d < eu.min_range || d > eu.max_range) return;

            const auto exchange = preview.forecast(from_idx, f_idx);
            if (!exchange) return;
            const auto [dealt, counter] = *exchange;
            const int eff_dealt = std::min(static_cast<int>(fu.strength), dealt);
            const int eff_counter = std::min(static_cast<int>(eu.strength), counter);

            int sc = land_bonus + eff_dealt * 2 - eff_counter;
            if (eff_dealt >= fu.strength) {
                sc += unit_kill_value(fu) + 35;
                // Huge priority to kill a weak unit sitting in a city so another enemy (or blitz) recaptures it!
                if (ft.city_value > 0) sc += ft.city_value;
            }
            if (fu.category == ArmyCategory::artillery) sc += 65; // Cavalry/melee raids love exposed artillery!
            if (eff_counter >= eu.strength && eff_dealt < fu.strength) sc -= 80;
            // Bonus if from_idx creates opposed flank on fu.
            if (d == 1 && sim_flank_support(ctx, s2, f_idx, from_idx, vacated, 1)) sc += 32;
            if (sc > best_score) {
                best_score = sc;
                best_kind = (from_idx == orig_idx) ? OepActionKind::attack_only : OepActionKind::move_attack;
                best_land = from_idx;
                best_tgt = f_idx;
            }
        };

        // 2a. Stationary attacks from orig_idx.
        for (int f = 0; f < s2.friendly_count; ++f) {
            const auto& fu = s2.friendlies[static_cast<std::size_t>(f)];
            if (fu.alive && fu.tile_idx >= 0) eval_enemy_shot(orig_idx, fu.tile_idx, 0);
        }

        // 2b. Moves & move-attacks from reachable vacant tiles.
        for (int ri = 0; ri < reach_count; ++ri) {
            const std::int8_t land = reach_buf[static_cast<std::size_t>(ri)];
            const auto& lt = s2.tiles[static_cast<std::size_t>(land)];
            if (lt.fire > 0) continue;

            int land_bonus = 0;
            if (lt.city_value > 0 && lt.owner_side == 1) {
                land_bonus += lt.city_value + 85; // Recapture our city!
            }
            // Bonus for stepping onto a tile that surrounds or flanks a friendly salient!
            for (int nb : lt.nbr) {
                if (nb < 0) continue;
                const auto& nt = s2.tiles[static_cast<std::size_t>(nb)];
                if (nt.occupant_side != 1) continue;
                if (sim_flank_support(ctx, s2, nb, land, vacated, 1)) land_bonus += 38;
            }
            if (land_bonus > best_score) {
                best_score = land_bonus;
                best_kind = OepActionKind::move_only;
                best_land = land;
                best_tgt = -1;
            }
            for (int f = 0; f < s2.friendly_count; ++f) {
                const auto& fu = s2.friendlies[static_cast<std::size_t>(f)];
                if (fu.alive && fu.tile_idx >= 0) eval_enemy_shot(land, fu.tile_idx, land_bonus);
            }
        }

        if (best_kind == OepActionKind::move_only) {
            (void)sim_execute_move(ctx, s2, 2, eslot, best_land);
        } else if (best_kind == OepActionKind::attack_only) {
            const auto res = sim_execute_attack(ctx, s2, 2, eslot, best_tgt);
            if (res.blitz_triggered) occupy_after_blitz(ctx, s2, 2, eslot, best_tgt, reach_buf);
        } else if (best_kind == OepActionKind::move_attack) {
            if (sim_execute_move(ctx, s2, 2, eslot, best_land)) {
                (void)sim_execute_attack(ctx, s2, 2, eslot, best_tgt);
            }
        }
    }

    // 3. Evaluate S_1 -> S_2 delta from friendly perspective.
    double delta = objective_value(ctx, s2) - objective_value(ctx, s1);
    for (int f = 0; f < s2.friendly_count; ++f) {
        const auto& f1 = s1.friendlies[static_cast<std::size_t>(f)];
        const auto& f2 = s2.friendlies[static_cast<std::size_t>(f)];
        if (!f1.alive) continue;
        const int hp_lost = std::max(0, static_cast<int>(f1.strength) - static_cast<int>(f2.strength));
        double loss_weight = 1.35 * ctx.w_def;
        if (preserving_force(ctx) && vulnerable_corps(f1)) loss_weight *= 1.45;
        if (f1.category == ArmyCategory::artillery) loss_weight *= 1.35; // Protect artillery from counter-raids!
        delta -= static_cast<double>(hp_lost) * loss_weight;
        if (!f2.alive) {
            delta -= static_cast<double>(unit_kill_value(f1) + 18) * ctx.w_def;
            if (f1.category == ArmyCategory::artillery) delta -= 55.0 * ctx.w_def;
        } else if (f2.tile_idx >= 0) {
            // Encirclement, opposed flank, and isolated salient supply-cut penalties on S_2.
            if (f2.morale_situation == 2) {
                delta -= 58.0 * ctx.w_def;
            } else if (f2.morale_situation == 1 && f1.morale_situation == 0) {
                delta -= 26.0 * ctx.w_def;
            }
            const auto& ft2 = s2.tiles[static_cast<std::size_t>(f2.tile_idx)];
            int adj_foes = 0;
            int adj_allies = 0;
            for (int d = 0; d < 6; ++d) {
                if (sim_dir_has_enemy_unit(ctx, s2, f2.tile_idx, d, 1)) ++adj_foes;
                const int nb = ft2.nbr[static_cast<std::size_t>(d)];
                if (nb >= 0) {
                    const auto occ = s2.tiles[static_cast<std::size_t>(nb)].occupant_side;
                    if (occ == 1 || occ == 3) ++adj_allies;
                } else if ((ft2.ext_friendly_unit_mask & static_cast<std::uint8_t>(1u << d)) != 0) {
                    ++adj_allies;
                }
            }
            if (adj_foes >= 2 && adj_allies == 0 && ft2.city_value == 0) {
                delta -= 36.0 * ctx.w_def; // Isolated salient cut off from friendly support!
            }
            if (f2.category == ArmyCategory::artillery && adj_foes >= 1 && adj_allies == 0) {
                delta -= 35.0 * ctx.w_def; // Unscreened artillery pinned by enemy melee!
            }
        }
    }

    // Credit counterattack damage inflicted on enemies during Ply-2.
    for (int e = 0; e < s2.enemy_count; ++e) {
        const auto& e1 = s1.enemies[static_cast<std::size_t>(e)];
        const auto& e2 = s2.enemies[static_cast<std::size_t>(e)];
        if (!e1.alive) continue;
        const int e_lost = std::max(0, static_cast<int>(e1.strength) - static_cast<int>(e2.strength));
        delta += static_cast<double>(e_lost) * 0.80 * ctx.w_off;
        if (!e2.alive) delta += 42.0 * ctx.w_off;
        if (preserving_force(ctx)) delta += 0.55 * e_lost;
    }

    // Penalize cities/ports/objectives recaptured by opponent during Ply-2!
    for (int i = 0; i < s2.tile_count; ++i) {
        const auto& t1 = s1.tiles[static_cast<std::size_t>(i)];
        const auto& t2 = s2.tiles[static_cast<std::size_t>(i)];
        if (t1.city_value > 0 && t1.owner_side == 1 && t2.owner_side == 2) {
            delta -= static_cast<double>(t1.city_value) * 1.15 * ctx.w_def;
        }
    }

    return static_cast<int>(std::lround(delta));
}

// -----------------------------------------------------------------------------
// Paper #5 — Ply-3 Friendly Turn-2 Continuation Rollout (S_2 -> S_3)
// Rewards Turn-1 siege wall breaches, artillery screening, and amphibious staging!
// -----------------------------------------------------------------------------

int simulate_ply3_friendly_continuation(const ClusterContext& ctx, const LocalClusterState& s2,
                                        LeafEndpoints* leaf) noexcept {
    LocalClusterState s3 = s2;

    // The historical path first models spent units on the next friendly turn.
    if (s3.spent_friendly_count) include_spent_defenders(s3);

    std::array<std::int16_t, kMaxClusterFriendly> pre_turn2_hp{};
    std::array<bool, kMaxClusterFriendly> pre_turn2_alive{};
    std::array<std::int8_t, kMaxClusterFriendly> order{};
    int active_f = 0;
    for (int f = 0; f < s3.friendly_count; ++f) {
        auto& fu = s3.friendlies[static_cast<std::size_t>(f)];
        pre_turn2_hp[static_cast<std::size_t>(f)] = fu.strength;
        pre_turn2_alive[static_cast<std::size_t>(f)] = fu.alive;
        if (!fu.alive || fu.tile_idx < 0) continue;
        if (fu.fort_cooldown > 0) --fu.fort_cooldown;
        fu.attack_blocked = false;
        fu.movement = (fu.morale == -3 || fu.category == ArmyCategory::fort || fu.behavior == 3) ? 0 : fu.max_movement;
        if (fu.morale != -3) {
            order[static_cast<std::size_t>(active_f++)] = static_cast<std::int8_t>(f);
        }
    }
    if (active_f == 0) {
        if (leaf) *leaf = leaf_endpoints(ctx.root_potential, s3, 3);
        return 0;
    }

    // Napoleonic Turn-2 order: Siege/Artillery/Navy -> Sappers/Infantry -> Cavalry -> Embarked Transports.
    const auto earlier = [&](std::int8_t a, std::int8_t b) {
        const auto& ua = s3.friendlies[static_cast<std::size_t>(a)];
        const auto& ub = s3.friendlies[static_cast<std::size_t>(b)];
        auto prio = [](const SimUnit& u) {
            if (u.category == ArmyCategory::artillery || u.category == ArmyCategory::navy) return 4;
            if (u.army_type == 5 || u.has_skill_4) return 3;
            if (u.transported) return 0; // Disembark & occupy AFTER escort clears port!
            if (u.category == ArmyCategory::infantry) return 2;
            return 1;
        };
        const int pa = prio(ua);
        const int pb = prio(ub);
        if (pa != pb) return pa > pb;
        return ua.strength > ub.strength;
    };
    // This queue contains at most eight slots. Preserve scan order on ties.
    for (int i = 1; i < active_f; ++i) {
        for (int j = i; j > 0 && earlier(order[j], order[j - 1]); --j)
            std::swap(order[j], order[j - 1]);
    }

    std::array<std::int8_t, kMaxClusterTiles> reach_buf{};
    int ply3_breaches = 0;

    for (int oi = 0; oi < active_f; ++oi) {
        const std::int8_t fslot = order[static_cast<std::size_t>(oi)];
        auto& fu = s3.friendlies[static_cast<std::size_t>(fslot)];
        if (!fu.alive || fu.tile_idx < 0 || fu.morale == -3) continue;

        const std::int8_t orig_idx = fu.tile_idx;
        int reach_count = 0;
        if (fu.movement > 0 && !fu.is_garrison_reserved) {
            reach_count = sim_reachable_vacant_tiles(ctx, s3, fu, 1, reach_buf);
        }

        int best_sc = 0;
        OepActionKind best_kind = OepActionKind::wait;
        std::int8_t best_land = orig_idx;
        std::int8_t best_tgt = -1;

        LandingPreview preview(ctx, s3, 1, fslot);
        auto eval_friendly_shot = [&](std::int8_t from_idx, std::int8_t e_idx, int move_bonus) {
            const auto& et = s3.tiles[static_cast<std::size_t>(e_idx)];
            if (et.occupant_side != 2 || et.occupant_slot < 0) return;
            const auto& eu = s3.enemies[static_cast<std::size_t>(et.occupant_slot)];
            if (!eu.alive) return;
            const int d = ctx.grid.distance(s3.tiles[static_cast<std::size_t>(from_idx)].world_tile, et.world_tile);
            if (d < fu.min_range || d > fu.max_range) return;

            const auto exchange = preview.forecast(from_idx, e_idx);
            if (!exchange) return;
            const auto [dealt, counter] = *exchange;
            const int eff_dealt = std::min(static_cast<int>(eu.strength), dealt);
            const int eff_counter = std::min(static_cast<int>(fu.strength), counter);

            int sc = move_bonus + static_cast<int>(eff_dealt * 1.4f) - static_cast<int>(eff_counter * 1.25f);
            if (eff_dealt >= eu.strength) {
                sc += unit_kill_value(eu);
                if (et.city_value > 0 && et.owner_side == 2) sc += et.city_value;
            }
            if (eff_counter >= fu.strength && eff_dealt < eu.strength) sc -= 95;
            if ((fu.category == ArmyCategory::artillery || fu.category == ArmyCategory::navy) &&
                et.construction_type >= 0 && et.construction_durability >= 30) {
                sc += 28;
            }
            if (sc > best_sc) {
                best_sc = sc;
                best_kind = (from_idx == orig_idx) ? OepActionKind::attack_only : OepActionKind::move_attack;
                best_land = from_idx;
                best_tgt = e_idx;
            }
        };

        // Stationary attacks first.
        for (int e = 0; e < s3.enemy_count; ++e) {
            const auto& eu = s3.enemies[static_cast<std::size_t>(e)];
            if (eu.alive && eu.tile_idx >= 0) eval_friendly_shot(orig_idx, eu.tile_idx, 0);
        }

        // Vacant hostile city captures & move_attacks.
        for (int ri = 0; ri < reach_count; ++ri) {
            const std::int8_t land = reach_buf[static_cast<std::size_t>(ri)];
            const auto& lt = s3.tiles[static_cast<std::size_t>(land)];
            if (lt.fire > 0) continue;
            int mb = 0;
            if (lt.city_value > 0 && lt.owner_side == 2) {
                mb += lt.city_value + 40;
            }
            if (mb > best_sc) {
                best_sc = mb;
                best_kind = OepActionKind::move_only;
                best_land = land;
                best_tgt = -1;
            }
            for (int e = 0; e < s3.enemy_count; ++e) {
                const auto& eu = s3.enemies[static_cast<std::size_t>(e)];
                if (eu.alive && eu.tile_idx >= 0) eval_friendly_shot(land, eu.tile_idx, mb);
            }
        }

        if (best_kind == OepActionKind::move_only) {
            (void)sim_execute_move(ctx, s3, 1, fslot, best_land);
        } else if (best_kind == OepActionKind::attack_only) {
            const auto res = sim_execute_attack(ctx, s3, 1, fslot, best_tgt);
            ply3_breaches += res.durability_tiers_breached;
            if (res.blitz_triggered) occupy_after_blitz(ctx, s3, 1, fslot, best_tgt, reach_buf);
        } else if (best_kind == OepActionKind::move_attack) {
            if (sim_execute_move(ctx, s3, 1, fslot, best_land)) {
                const auto res = sim_execute_attack(ctx, s3, 1, fslot, best_tgt);
                ply3_breaches += res.durability_tiers_breached;
            }
        }
    }

    // Compute S_2 -> S_3 continuation gain.
    double gain = objective_value(ctx, s3) - objective_value(ctx, s2);
    for (int e = 0; e < s3.enemy_count; ++e) {
        const auto& e2 = s2.enemies[static_cast<std::size_t>(e)];
        const auto& e3 = s3.enemies[static_cast<std::size_t>(e)];
        if (!e2.alive) continue;
        const int dmg = std::max(0, static_cast<int>(e2.strength) - static_cast<int>(e3.strength));
        gain += static_cast<double>(dmg) * 1.20 * ctx.w_off;
        if (!e3.alive) gain += static_cast<double>(unit_kill_value(e2)) * ctx.w_off;
    }
    for (int f = 0; f < s3.friendly_count; ++f) {
        if (!pre_turn2_alive[static_cast<std::size_t>(f)]) continue;
        const auto& f3 = s3.friendlies[static_cast<std::size_t>(f)];
        const int lost = std::max(0, static_cast<int>(pre_turn2_hp[static_cast<std::size_t>(f)]) - static_cast<int>(f3.strength));
        gain -= static_cast<double>(lost) * 1.25 * ctx.w_def;
        if (!f3.alive) gain -= static_cast<double>(unit_kill_value(f3) + 15) * ctx.w_def;
    }
    for (int i = 0; i < s3.tile_count; ++i) {
        const auto& t2 = s2.tiles[static_cast<std::size_t>(i)];
        const auto& t3 = s3.tiles[static_cast<std::size_t>(i)];
        if (t2.city_value > 0 && t2.owner_side == 2) {
            if (t3.owner_side == 1) {
                gain += static_cast<double>(t2.city_value) * ctx.w_off;
            } else if (t2.occupant_side == 2 && t3.occupant_side == 0) {
                // City garrison cleared on Turn 2 with adjacent surviving friendly ready to walk in!
                bool adj_f = false;
                for (int nb : t3.nbr) {
                    if (nb >= 0 && s3.tiles[static_cast<std::size_t>(nb)].occupant_side == 1) {
                        adj_f = true;
                        break;
                    }
                }
                if (adj_f) gain += static_cast<double>(t2.city_value) * 0.55 * ctx.w_off;
            }
        }
    }
    if (leaf) *leaf = leaf_endpoints(ctx.root_potential, s3, 3);
    gain += static_cast<double>(ply3_breaches * 15) * ctx.w_siege;
    return std::max(0, static_cast<int>(std::lround(gain)));
}

void evaluate_flexible_horizon(const ClusterContext& ctx, OepGenome& g,
                               const LocalClusterState& s1,
                               bool allow_flex,
                               OepClusterDiagnostics* diag, OepContinuation* previous) noexcept {
    LeafEndpoints leaf{};
    const auto& field = ctx.root_potential;
    const auto extend = [&](int base) {
        return search::extend_horizon(base, s1, allow_flex, 0.85, 0.45,
            [&](const auto& first, auto& next) -> std::optional<int> {
                if (!ply2_has_active_threat(ctx, first)) return {};
                return simulate_ply2_opponent_turn(ctx, first, next, previous ? &previous->supply : nullptr);
            },
            [&](const auto& next) -> std::optional<int> {
                if (!ply3_has_continuation_opportunity(ctx, next)) return {};
                return simulate_ply3_friendly_continuation(ctx, next, field.weight_sum ? &leaf : nullptr);
            },
            [&](const auto& state, int horizon) {
                if (field.weight_sum) leaf = leaf_endpoints(field, state, horizon);
            });
    };
    const bool cache = previous && allow_flex;
    const auto result = cache ? previous->evaluate(s1, leaf, g.ply1_score, extend) : extend(g.ply1_score);
    g.ply2_delta = result.response;
    g.ply3_gain = result.followup;
    g.has_ply2 = result.has_response;
    g.has_ply3 = result.has_followup;
    g.total_score = search::narrow_score(result.score);
    g.rank_key = result.score;
    if (diag && cache && previous->reused()) {
        ++diag->reused_horizons;
    } else if (diag && (g.has_ply2 || g.has_ply3)) {
        diag->used_flexible_horizon = true;
        if (g.has_ply2) ++diag->total_ply2_evals;
        if (g.has_ply3) {
            diag->used_ply3_continuation = true;
            ++diag->total_ply3_evals;
        }
    }
    if (field.weight_sum) rank_wavefront_leaf(field, g, leaf);
}

// -----------------------------------------------------------------------------
// Cluster Builder & A3N Portfolio Generator
// -----------------------------------------------------------------------------

} // namespace ew4::rules::oep_detail
