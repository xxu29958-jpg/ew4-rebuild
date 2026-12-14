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

void rank_oep_parents(const ClusterContext& ctx, std::span<const OepGenome> population,
                      const OepEvaluationCache* cache, OepIdentity identity,
                      std::span<OepParent> parents, int elites, int pool) noexcept {
    parents = parents.first(population.size());
    bool changed = false;
    for (std::size_t i = 0; i < population.size(); ++i) {
        const auto& g = population[i];
        auto& p = parents[i];
        p = {&g, g.rank_key};
        if (!cache) continue;
        p.key = evaluation_key(ctx, g, identity);
        if (g.has_ply2 || g.has_ply3) continue;
        if (const auto* known = cache->lookup(p.key)) {
            p.rank = known->rank_key;
            changed |= p.rank != g.rank_key;
        }
    }
    if (!changed) return;

    // Sharing a good reply can lift many copies at once. Keep at least as
    // many different actions in each prefix as this generation already had.
    const auto unseen = [&](const OepParent& p, int end) {
        return std::none_of(parents.begin(), parents.begin() + end,
                            [&](const OepParent& earlier) { return earlier.key == p.key; });
    };
    int elite_actions = 0, pool_actions = 0;
    for (int i = 0; i < pool; ++i) {
        if (!unseen(parents[i], i)) continue;
        if (i < elites) ++elite_actions;
        ++pool_actions;
    }
    std::sort(parents.begin(), parents.end());
    int distinct = 0;
    for (int i = 0; i < pool; ++i) {
        if (!unseen(parents[i], i)) {
            const int end = i < elites ? elites : pool;
            const int goal = i < elites ? elite_actions : pool_actions;
            if (end - i > goal - distinct) continue;
            // Every remaining seat needs a fresh key. One must exist:
            // the original prefix had more keys than we have used so far.
            const auto next = std::find_if(parents.begin() + i + 1, parents.end(),
                                            [&](const OepParent& p) { return unseen(p, i); });
            std::rotate(parents.begin() + i, next, next + 1);
        }
        ++distinct;
    }
}

void repair_genome_choreography(const ClusterContext& ctx, OepGenome& g, SplitMix64& rng) noexcept {
    const int n = ctx.initial_state.friendly_count;
    if (n <= 1) return;

    // Pass 1: If an earlier unit attacks a hostile city/objective target T (or vacates a tile V),
    // promote a later eligible unit's action to occupy T (or step into V).
    // Pass 2: If an earlier unit has requires_vacant_landing on tile X while a later unit
    // attacks/vacates X, swap their positions in g.order!
    for (int i = 0; i < n; ++i) {
        const std::int8_t ui = g.order[static_cast<std::size_t>(i)];
        const auto& act_i = ctx.actions[static_cast<std::size_t>(ui)][static_cast<std::size_t>(g.action_idx[static_cast<std::size_t>(ui)])];

        if (act_i.requires_vacant_landing && act_i.landing_idx >= 0) {
            for (int j = i + 1; j < n; ++j) {
                const std::int8_t uj = g.order[static_cast<std::size_t>(j)];
                const auto& act_j = ctx.actions[static_cast<std::size_t>(uj)][static_cast<std::size_t>(g.action_idx[static_cast<std::size_t>(uj)])];
                const bool j_clears_i =
                    ((act_j.kind == OepActionKind::attack_only || act_j.kind == OepActionKind::move_attack) &&
                     act_j.target_idx == act_i.landing_idx) ||
                    ((act_j.kind == OepActionKind::move_only || act_j.kind == OepActionKind::move_attack) &&
                     ctx.initial_state.friendlies[static_cast<std::size_t>(uj)].start_tile_idx == act_i.landing_idx &&
                     act_j.landing_idx != act_i.landing_idx);
                if (j_clears_i) {
                    std::swap(g.order[static_cast<std::size_t>(i)], g.order[static_cast<std::size_t>(j)]);
                    break;
                }
            }
        }
    }

    // Auto-promote follow-up clear->occupy / swap-unblock when an earlier unit clears a city or vacates a choke.
    for (int i = 0; i < n - 1; ++i) {
        const std::int8_t ui = g.order[static_cast<std::size_t>(i)];
        const auto& act_i = ctx.actions[static_cast<std::size_t>(ui)][static_cast<std::size_t>(g.action_idx[static_cast<std::size_t>(ui)])];
        std::int8_t cleared_tile = -1;
        if ((act_i.kind == OepActionKind::attack_only || act_i.kind == OepActionKind::move_attack) &&
            act_i.target_idx >= 0 &&
            ctx.initial_state.tiles[static_cast<std::size_t>(act_i.target_idx)].city_value > 0) {
            cleared_tile = act_i.target_idx;
        } else if (act_i.kind == OepActionKind::move_only && act_i.is_retreat &&
                   act_i.landing_idx != ctx.initial_state.friendlies[static_cast<std::size_t>(ui)].start_tile_idx) {
            cleared_tile = ctx.initial_state.friendlies[static_cast<std::size_t>(ui)].start_tile_idx;
        }
        if (cleared_tile < 0) continue;

        // Promote at most ONE follow-up unit (scanning from last to first so earlier assault units keep attacking!).
        for (int j = n - 1; j > i; --j) {
            const std::int8_t uj = g.order[static_cast<std::size_t>(j)];
            const int cnt = ctx.action_counts[static_cast<std::size_t>(uj)];
            bool promoted = false;
            for (int a = 1; a < cnt; ++a) {
                const auto& cand = ctx.actions[static_cast<std::size_t>(uj)][static_cast<std::size_t>(a)];
                if (cand.requires_vacant_landing && cand.landing_idx == cleared_tile) {
                    if (rng.chance(60)) {
                        g.action_idx[static_cast<std::size_t>(uj)] = static_cast<std::int8_t>(a);
                    }
                    promoted = true;
                    break;
                }
            }
            if (promoted) break;
        }
    }
}

OepGenome make_baseline_greedy_genome(const ClusterContext& ctx) noexcept {
    OepGenome g{};
    const int n = ctx.initial_state.friendly_count;
    for (int i = 0; i < n; ++i) g.order[static_cast<std::size_t>(i)] = static_cast<std::int8_t>(i);
    // Exact territory_order permutation!
    std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
        return ctx.friendly_territory_rank[static_cast<std::size_t>(a)] <
               ctx.friendly_territory_rank[static_cast<std::size_t>(b)];
    });
    for (int u = 0; u < n; ++u) {
        int best_a = 0;
        int best_sc = -1;
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        for (int a = 0; a < cnt; ++a) {
            const auto& act = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
            if (act.requires_vacant_landing) continue; // Myopic single-unit greedy ignores blocked/occupied landings.
            if (act.prior_score > best_sc) {
                best_sc = act.prior_score;
                best_a = a;
            }
        }
        g.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(best_a);
        g.blitz_idx[static_cast<std::size_t>(u)] = 0;
    }
    g.signature = compute_genome_signature(g, n);
    return g;
}

OepGenome make_doctrinal_genome(const ClusterContext& ctx, int doctrine_seed, SplitMix64& rng) noexcept {
    OepGenome g{};
    const int n = ctx.initial_state.friendly_count;
    for (int i = 0; i < n; ++i) g.order[static_cast<std::size_t>(i)] = static_cast<std::int8_t>(i);

    auto has_pincer_action = [&](int u) {
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        for (int a = 1; a < cnt; ++a) {
            if (ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)].creates_pincer) return true;
        }
        return false;
    };
    auto has_clear_occupy = [&](int u) {
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        for (int a = 1; a < cnt; ++a) {
            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
            if (ac.requires_vacant_landing && ac.is_objective_capture) return true;
        }
        return false;
    };

    if (doctrine_seed == 1) {
        // Napoleonic Combined-Arms: Artillery/Navy -> Sappers -> Flanker Infantry -> Assault Infantry -> Cavalry -> Transports.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            auto role = [&](int u) {
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                if (su.category == ArmyCategory::artillery || su.category == ArmyCategory::navy) return 6;
                if (su.army_type == 5 || su.has_skill_4) return 5;
                if (su.transported) return 1;
                if (su.category == ArmyCategory::infantry) return has_pincer_action(u) ? 4 : 3;
                if (su.category == ArmyCategory::cavalry) return 2;
                return 0;
            };
            const int ra = role(a), rb = role(b);
            if (ra != rb) return ra > rb;
            return a < b;
        });
    } else if (doctrine_seed == 2) {
        // City-Capture / Amphibious Clear-Then-Occupy: Escorts/Ranged Clearers -> High-Dmg Attackers -> Occupiers/Transports.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            auto role = [&](int u) {
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                if (su.category == ArmyCategory::navy || su.category == ArmyCategory::artillery) return 5;
                if (su.transported || has_clear_occupy(u)) return 1;
                return 3;
            };
            const int ra = role(a), rb = role(b);
            if (ra != rb) return ra > rb;
            return a < b;
        });
    } else if (doctrine_seed == 3) {
        // Preservation / Unblock / Counter-Defense: Wounded/Blockers vacate first -> Screen/Trench -> Artillery -> Attackers.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            auto role = [&](int u) {
                const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
                const bool wounded = static_cast<int>(su.strength) * 100 <= static_cast<int>(su.max_strength) * 45;
                if (wounded) return 5;
                if (su.category == ArmyCategory::artillery) return 3;
                return 2;
            };
            const int ra = role(a), rb = role(b);
            if (ra != rb) return ra > rb;
            return a < b;
        });
    } else if (doctrine_seed == 4) {
        // Pincer-First Envelopment: Flankers FIRST -> Artillery -> Assault -> Cavalry.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            const int pa = has_pincer_action(a) ? 1 : 0;
            const int pb = has_pincer_action(b) ? 1 : 0;
            if (pa != pb) return pa > pb;
            return a < b;
        });
    } else if (doctrine_seed == 5) {
        // Blitz / Soften-then-Stationary-Cavalry-Kill.
        std::sort(g.order.begin(), g.order.begin() + n, [&](std::int8_t a, std::int8_t b) {
            const auto ca = ctx.initial_state.friendlies[static_cast<std::size_t>(a)].category;
            const auto cb = ctx.initial_state.friendlies[static_cast<std::size_t>(b)].category;
            const int pa = (ca == ArmyCategory::cavalry) ? 1 : 2;
            const int pb = (cb == ArmyCategory::cavalry) ? 1 : 2;
            if (pa != pb) return pa > pb;
            return a < b;
        });
    }

    // Identify the dedicated occupier slot (last eligible unit in execution order, e.g. transport or final cavalry).
    int dedicated_occupier = -1;
    if (n >= 2 && (doctrine_seed == 1 || doctrine_seed == 2)) {
        for (int pos = n - 1; pos >= 1; --pos) {
            const int u = g.order[static_cast<std::size_t>(pos)];
            if (ctx.initial_state.friendlies[static_cast<std::size_t>(u)].transported || has_clear_occupy(u)) {
                dedicated_occupier = u;
                break;
            }
        }
    }

    const bool coord_oep_relief =
        ctx.defs != nullptr && ctx.defs->ai_ablation.operator_trial.coord_oep_relief(ctx.country);
    std::array<bool, kMaxClusterTiles> relief_claimed{};
    for (int u = 0; u < n; ++u) {
        const auto& su = ctx.initial_state.friendlies[static_cast<std::size_t>(u)];
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        int pick = 0;
        const bool wounded = static_cast<int>(su.strength) * 100 <= static_cast<int>(su.max_strength) * 45;

        if (doctrine_seed == 3 && wounded) {
            for (int a = 1; a < cnt; ++a) {
                if (ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)].is_retreat) {
                    pick = a;
                    break;
                }
            }
        } else if (doctrine_seed == 3) {
            bool picked_relief = false;
            if (coord_oep_relief && n <= 3) {
                for (int a = 1; a < cnt; ++a) {
                    const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                    if (ac.is_city_relief && ac.landing_idx >= 0 &&
                        !relief_claimed[static_cast<std::size_t>(ac.landing_idx)]) {
                        pick = a;
                        relief_claimed[static_cast<std::size_t>(ac.landing_idx)] = true;
                        picked_relief = true;
                        break;
                    }
                }
            }
            if (!picked_relief) {
                // Look for swap/unblock or screened standoff or hold!
                int best_s = 0;
                for (int a = 1; a < cnt; ++a) {
                    const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                    int s = ac.prior_score;
                    if (ac.requires_vacant_landing) s += 45;
                    if (ac.is_standoff_screen) s += 35;
                    if (su.category == ArmyCategory::artillery && ac.is_retreat) s += 40;
                    if (s > best_s) { best_s = s; pick = a; }
                }
            }
        } else if ((doctrine_seed == 1 || doctrine_seed == 2) && u == dedicated_occupier) {
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.is_objective_capture && ac.kind == OepActionKind::move_only) {
                    pick = a;
                    break;
                }
            }
        } else if (doctrine_seed == 1 || doctrine_seed == 2) {
            // Clearers / breachers / assault units pick their best attack (avoiding premature blocked move_only!).
            int best_s = std::numeric_limits<int>::min();
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.requires_vacant_landing) continue;
                int s = ac.prior_score;
                if (ac.kind == OepActionKind::attack_only) s += 20;
                else if (ac.kind == OepActionKind::move_attack) s += 10;
                if (s > best_s) { best_s = s; pick = a; }
            }
            if (best_s < -20) pick = 0;
        } else if (doctrine_seed == 4 && has_pincer_action(u)) {
            int best_s = std::numeric_limits<int>::min();
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.creates_pincer && ac.prior_score > best_s) {
                    best_s = ac.prior_score;
                    pick = a;
                }
            }
        } else if (doctrine_seed == 5 && su.category == ArmyCategory::cavalry) {
            // Prefer stationary attack_only to preserve movement for blitz capture!
            int best_s = std::numeric_limits<int>::min();
            for (int a = 1; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.kind == OepActionKind::attack_only && ac.prior_score > best_s) {
                    best_s = ac.prior_score;
                    pick = a;
                }
            }
            if (pick == 0 && cnt > 1) pick = 1;
        } else {
            int best_s = -10;
            for (int a = 0; a < cnt; ++a) {
                const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                if (ac.requires_vacant_landing) continue;
                int s = ac.prior_score + (ac.is_objective_capture ? 25 : 0);
                if (s > best_s) { best_s = s; pick = a; }
            }
        }
        g.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(pick);
        const int bcnt = ctx.blitz_counts[static_cast<std::size_t>(u)];
        g.blitz_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(bcnt > 1 ? 1 : 0);
    }
    repair_genome_choreography(ctx, g, rng);
    g.signature = compute_genome_signature(g, n);
    return g;
}

OepGenome crossover_and_mutate(const ClusterContext& ctx, const OepGenome& pa, const OepGenome& pb,
                               SplitMix64& rng) noexcept {
    OepGenome child{};
    const int n = ctx.initial_state.friendly_count;

    // 1. Order Crossover (OX1) on execution permutation.
    if (n <= 1) {
        child.order[0] = 0;
    } else {
        int c1 = rng.next_int(n);
        int c2 = rng.next_int(n);
        if (c1 > c2) std::swap(c1, c2);
        std::array<bool, kMaxClusterFriendly> used{};
        for (int i = c1; i <= c2; ++i) {
            const std::int8_t v = pa.order[static_cast<std::size_t>(i)];
            child.order[static_cast<std::size_t>(i)] = v;
            used[static_cast<std::size_t>(v)] = true;
        }
        int write_pos = (c2 + 1) % n;
        for (int step = 0; step < n; ++step) {
            const std::int8_t v = pb.order[static_cast<std::size_t>((c2 + 1 + step) % n)];
            if (!used[static_cast<std::size_t>(v)]) {
                child.order[static_cast<std::size_t>(write_pos)] = v;
                used[static_cast<std::size_t>(v)] = true;
                write_pos = (write_pos + 1) % n;
            }
        }
    }

    // 2. Step-by-step legal-preserving uniform action crossover.
    for (int u = 0; u < n; ++u) {
        const bool from_a = rng.chance(50);
        child.action_idx[static_cast<std::size_t>(u)] = from_a
            ? pa.action_idx[static_cast<std::size_t>(u)]
            : pb.action_idx[static_cast<std::size_t>(u)];
        child.blitz_idx[static_cast<std::size_t>(u)] = from_a
            ? pa.blitz_idx[static_cast<std::size_t>(u)]
            : pb.blitz_idx[static_cast<std::size_t>(u)];
    }

    // 3a. Mutation Operator 1: Action / Blitz Mutation (p = 0.55).
    if (rng.chance(55)) {
        const int u = rng.next_int(n);
        const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
        if (cnt > 1) {
            child.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(cnt));
        }
        const int bcnt = ctx.blitz_counts[static_cast<std::size_t>(u)];
        if (bcnt > 1 && rng.chance(50)) {
            child.blitz_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(rng.next_int(bcnt));
        }
    }

    // 3b. Mutation Operator 2: Sequence Swap Mutation (p = 0.45).
    if (n >= 2 && rng.chance(45)) {
        const int i = rng.next_int(n);
        int j = rng.next_int(n - 1);
        if (j >= i) ++j;
        std::swap(child.order[static_cast<std::size_t>(i)], child.order[static_cast<std::size_t>(j)]);
    }

    // 3c. Mutation Operator 3: WTA Target-Redistribution Mutation (p = 0.30).
    if (n >= 2 && ctx.initial_state.enemy_count >= 2 && rng.chance(30)) {
        std::array<int, kMaxClusterEnemy> target_hits{};
        for (int u = 0; u < n; ++u) {
            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(child.action_idx[static_cast<std::size_t>(u)])];
            if (ac.target_enemy_slot >= 0 && ac.target_enemy_slot < ctx.initial_state.enemy_count) {
                ++target_hits[static_cast<std::size_t>(ac.target_enemy_slot)];
            }
        }
        for (int u = 0; u < n; ++u) {
            const auto& ac = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(child.action_idx[static_cast<std::size_t>(u)])];
            if (ac.target_enemy_slot >= 0 && target_hits[static_cast<std::size_t>(ac.target_enemy_slot)] >= 2) {
                const int cnt = ctx.action_counts[static_cast<std::size_t>(u)];
                for (int a = 1; a < cnt; ++a) {
                    const auto& alt = ctx.actions[static_cast<std::size_t>(u)][static_cast<std::size_t>(a)];
                    if ((alt.target_enemy_slot >= 0 && alt.target_enemy_slot != ac.target_enemy_slot) ||
                        alt.is_objective_capture) {
                        child.action_idx[static_cast<std::size_t>(u)] = static_cast<std::int8_t>(a);
                        break;
                    }
                }
                break;
            }
        }
    }

    // 4. Automatic Clear->Occupy & Unblock Tactical Repair.
    repair_genome_choreography(ctx, child, rng);
    child.signature = compute_genome_signature(child, n);
    return child;
}

std::uint64_t compute_oep_seed(const ClusterContext& ctx, int round) noexcept {
    SplitMix64 h;
    h.mix(static_cast<std::uint64_t>(ctx.country));
    h.mix(static_cast<std::uint64_t>(round));
    h.mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(ctx.directive_target) + 1000));
    h.mix(static_cast<std::uint64_t>(static_cast<int>(ctx.directive_mission)));

    const auto& st = ctx.initial_state;
    // Strictly own cluster units + directly visible enemies + visible cluster tile terrain/durability.
    // NEVER hashes unit.identity, next_unit_identity, or unseen tiles!
    for (int f = 0; f < st.friendly_count; ++f) {
        const auto& u = st.friendlies[static_cast<std::size_t>(f)];
        h.mix(static_cast<std::uint64_t>(ctx.friendly_world_tiles[static_cast<std::size_t>(f)]));
        h.mix((static_cast<std::uint64_t>(u.strength) << 16) |
              (static_cast<std::uint64_t>(u.movement) << 8) |
              static_cast<std::uint64_t>(u.army_type & 0xff));
        h.mix((static_cast<std::uint64_t>(u.morale + 8) << 8) |
              (u.transported ? 1ULL : 0ULL) |
              (u.attack_blocked ? 2ULL : 0ULL));
    }
    for (int e = 0; e < st.enemy_count; ++e) {
        const auto& u = st.enemies[static_cast<std::size_t>(e)];
        h.mix(static_cast<std::uint64_t>(st.tiles[static_cast<std::size_t>(u.tile_idx)].world_tile));
        h.mix((static_cast<std::uint64_t>(u.strength) << 16) |
              static_cast<std::uint64_t>(u.army_type & 0xff));
    }
    return h.state;
}

std::optional<AiPlan> action_to_live_plan(const ClusterContext& ctx,
                                          const CombatSnapshot& position,
                                          const CombatDefinitions& definitions,
                                          int country,
                                          std::span<const std::uint8_t> vis,
                                          int u_slot,
                                          const OepAction& act) {
    const int src_world = ctx.friendly_world_tiles[static_cast<std::size_t>(u_slot)];
    if (!commands_unit(position, country, src_world)) return std::nullopt;

    // This genome member is a hypothetical later action. Only a fresh settled root can submit it.
    if (act.surge_entry) return std::nullopt;
    if (act.kind == OepActionKind::wait) {
        return AiPlan{-1, src_world, src_world, -1, AiPlanKind::move_or_wait};
    }

    const auto is_vacant_reachable = [&](int dst_w) -> bool {
        if (dst_w == src_world || !is_tile_directly_visible(position, vis, dst_w)) return false;
        if (position.tiles[static_cast<std::size_t>(dst_w)].unit) return false;
        const auto& vl = ctx.legal_vacant_world_landings[static_cast<std::size_t>(u_slot)];
        return std::find(vl.begin(), vl.end(), dst_w) != vl.end();
    };

    if (act.kind == OepActionKind::move_only) {
        if (act.landing_idx < 0) return std::nullopt;
        const int dst_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.landing_idx)].world_tile;
        if (!is_vacant_reachable(dst_world)) return std::nullopt;
        return AiPlan{-1, src_world, dst_world, -1, AiPlanKind::move_or_wait};
    }

    if (act.kind == OepActionKind::attack_only) {
        if (act.target_idx < 0) return std::nullopt;
        const int tgt_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.target_idx)].world_tile;
        if (!is_tile_directly_visible(position, vis, tgt_world)) return std::nullopt;
        const auto& tt = position.tiles[static_cast<std::size_t>(tgt_world)];
        if (!tt.unit || !tile_hostile_to(position, country, tt)) return std::nullopt;
        if (!attack_range_allows(position, definitions, src_world, src_world, tgt_world)) return std::nullopt;
        return AiPlan{-1, src_world, tgt_world, -1, AiPlanKind::attack};
    }

    if (act.kind == OepActionKind::move_attack) {
        if (act.landing_idx < 0 || act.target_idx < 0) return std::nullopt;
        const int land_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.landing_idx)].world_tile;
        const int tgt_world = ctx.initial_state.tiles[static_cast<std::size_t>(act.target_idx)].world_tile;
        if (land_world == src_world || !is_vacant_reachable(land_world)) return std::nullopt;
        if (!is_tile_directly_visible(position, vis, tgt_world)) return std::nullopt;
        const auto& tt = position.tiles[static_cast<std::size_t>(tgt_world)];
        if (!tt.unit || !tile_hostile_to(position, country, tt)) return std::nullopt;
        if (!attack_range_allows(position, definitions, src_world, land_world, tgt_world)) return std::nullopt;
        return AiPlan{-1, src_world, land_world, tgt_world, AiPlanKind::move_attack};
    }

    return std::nullopt;
}

} // namespace ew4::rules::oep_detail
