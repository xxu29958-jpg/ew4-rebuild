#include "rules/ai_oep_internal.hpp"
#include "algorithms/itinerary.hpp"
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
#include "rules/movement_step.hpp"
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

double objective_value(const ClusterContext& ctx, const LocalClusterState& state) noexcept {
    if (ctx.objective_idx < 0 || ctx.mission_weight == 0.0f) return 0;
    const auto& tile = state.tiles[static_cast<std::size_t>(ctx.objective_idx)];
    const auto& initial = ctx.initial_state.tiles[static_cast<std::size_t>(ctx.objective_idx)];
    const bool held = tile.owner_side == 1 || tile.owner_side == 3;
    const bool covered = tile.occupant_side == 1 || tile.occupant_side == 3;
    const bool enemy = tile.occupant_side == 2;
    // A sortie (or a fleet sailing off its reported hex) does not destroy the unit.
    const int garrison = initial.occupant_side == 2 ?
        state.enemies[static_cast<std::size_t>(initial.occupant_slot)].strength : 0;
    double value = 0;
    switch (ctx.directive_mission) {
    case FrontMission::advance:
        value = -0.85 * garrison;
        if (tile.terrain_id == 1 && tile.construction_type < 0) break;
        value += (held ? 115 : 0) - (enemy ? 42 : 0);
        if (!held && tile.construction_type >= 0) value -= 0.55 * tile.construction_durability * ctx.w_siege;
        if (!held && tile.installation >= 0) value -= 0.35 * tile.installation_durability * ctx.w_siege;
        break;
    case FrontMission::restore_supply:
        value = (held ? 150 : 0) - (enemy ? 105 : 0) - garrison;
        break;
    case FrontMission::defend:
        value = (held ? 120 : 0) + (covered ? 60 : 0) - (enemy ? 55 : 0);
        break;
    case FrontMission::regroup:
        break;
    }
    return ctx.mission_weight * value;
}

bool preserving_force(const ClusterContext& ctx) noexcept {
    return ctx.mission_weight > 0 && (ctx.directive_mission == FrontMission::defend ||
                                      ctx.directive_mission == FrontMission::regroup);
}

bool vulnerable_corps(const SimUnit& unit) noexcept {
    return unit.has_commander || unit.category == ArmyCategory::artillery ||
           unit.strength * 2 <= unit.max_strength || (unit.veteran_level > 0 && unit.strength * 3 <= unit.max_strength * 2);
}

int mission_progress(const ClusterContext& ctx, const SimUnit& unit, int source_idx, int landing_idx) noexcept {
    const int from = ctx.order_distance[static_cast<std::size_t>(source_idx)];
    const int to = ctx.order_distance[static_cast<std::size_t>(landing_idx)];
    if (from < 0 || from > 16 || from == to) return 0;
    const bool regroup = ctx.directive_mission == FrontMission::regroup;
    const int stand_off = regroup ? 0 : std::max(0, static_cast<int>(unit.max_range) - 1);
    const int gain = std::max(0, from - stand_off) - std::max(0, to - stand_off);
    const int weight = regroup && vulnerable_corps(unit) ? 27 : 15;
    return static_cast<int>(gain * weight * static_cast<double>(ctx.mission_weight));
}

int sim_damage_roll_count(const SimUnit& u) noexcept {
    constexpr std::array<int, 6> thresholds{5, 15, 30, 50, 65, 80};
    const int pct = u.use_full_strength_rolls
        ? 100
        : (static_cast<int>(u.strength) * 100) / std::max(1, static_cast<int>(u.max_strength));
    for (int idx = static_cast<int>(u.grade) + 3; idx >= 0; --idx) {
        if (pct > thresholds[static_cast<std::size_t>(idx)]) return idx + 2;
    }
    return 1;
}

int sim_effective_morale(const SimUnit& u) noexcept {
    int val = u.base_morale;
    if (u.morale_duration <= 2) {
        int pen = 0;
        if (u.morale_situation == 1) pen = -1;
        else if (u.morale_situation == 2) pen = -2;
        if (u.morale_pressure > 1 && !u.has_skill_22) {
            pen = std::max(-3, pen - static_cast<int>(u.morale_pressure) + 1);
        }
        val = std::max(-3, val + pen);
    }
    if (val < 0 && u.has_skill_3) val = 0;
    return val;
}

bool sim_is_trench_or_bunker(std::int8_t inst) noexcept {
    return inst == 0 || inst == 2;
}

bool sim_is_connected_trench(const ClusterContext& ctx, const LocalClusterState& st, int idx) noexcept {
    if (!ctx.dynamic_battlefield || idx < 0 || idx >= st.tile_count) return false;
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    const auto& access = ctx.passage;
    const bool pairs = access.theater_diplomacy;
    if (tile.terrain_id == 1 || !sim_is_trench_or_bunker(tile.installation) ||
        tile.installation_durability < 30 || (pairs ? !tile.host : !tile.owner_side)) return false;
    const bool friendly_trench = (tile.owner_side == 1 || tile.owner_side == 3);
    int connected = 0;
    for (int d = 0; d < 6; ++d) {
        const auto bit = static_cast<std::uint8_t>(1u << d);
        const bool linked = (ctx.relations.original_links[idx] & bit) != 0;
        const int nb = tile.nbr[d];
        if (nb >= 0) {
            const auto& nt = st.tiles[nb];
            if (nt.terrain_id == 1 || !sim_is_trench_or_bunker(nt.installation) ||
                nt.installation_durability < 30) continue;
            if (pairs) {
                if (access.allied_hosts(tile, nt, linked)) ++connected;
            } else if (nt.owner_side && (nt.owner_side == 1 || nt.owner_side == 3) == friendly_trench) {
                ++connected;
            }
        } else if (pairs) {
            const auto actors = access.rights[tile.host].actors;
            if (actors ? (actors & ctx.relations.at(idx, d).allies) != 0 : linked) ++connected;
        } else {
            const auto mask = friendly_trench ? tile.ext_friendly_trench_mask : tile.ext_hostile_trench_mask;
            if ((mask & bit) != 0) ++connected;
        }
    }
    return connected >= 2;
}

bool sim_dir_has_enemy_unit(const ClusterContext& ctx, const LocalClusterState& st, int idx, int dir, std::int8_t side) noexcept {
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    const int nb = tile.nbr[static_cast<std::size_t>(dir)];
    // Our side's mask already uses our perspective. Other actors need
    // their own opposition, including neutral-to-us and guest formations.
    if (ctx.passage.theater_diplomacy && side == 2) {
        const auto actors = ctx.passage.rights[tile.force].actors;
        if (nb < 0) return (ctx.relations.at(idx, dir).enemies & actors) != 0;
        const auto& adjacent = st.tiles[nb];
        return adjacent.occupant_side && (ctx.passage.rights[adjacent.force].hostile & actors);
    }
    const bool is_friendly = (side == 1 || side == 3);
    if (nb >= 0) {
        const auto& neighbor = st.tiles[static_cast<std::size_t>(nb)];
        return is_friendly ? neighbor.hostile_occupant()
                           : (neighbor.occupant_side == 1 || neighbor.occupant_side == 3);
    }
    const std::uint8_t mask = is_friendly ? tile.ext_hostile_unit_mask : tile.ext_friendly_unit_mask;
    return (mask & static_cast<std::uint8_t>(1u << dir)) != 0;
}

bool sim_flank_support(const ClusterContext& ctx, const LocalClusterState& st, int target, int approach,
                       int vacated, std::int8_t defender_side) noexcept {
    const auto& neighbors = st.tiles[target].nbr;
    for (int dir = 0; dir < 6; ++dir) {
        if (neighbors[dir] != approach) continue;
        const int opposite = (dir + 3) % 6;
        // This query precedes movement. The mover cannot cover both sides.
        if (vacated >= 0 && neighbors[opposite] == vacated) return false;
        return sim_dir_has_enemy_unit(ctx, st, target, opposite, defender_side);
    }
    return false;
}

bool sim_has_opposed_enemies(const ClusterContext& ctx, const LocalClusterState& st, int idx, std::int8_t side) noexcept {
    for (int d = 0; d < 3; ++d) {
        if (sim_dir_has_enemy_unit(ctx, st, idx, d, side) &&
            sim_dir_has_enemy_unit(ctx, st, idx, d + 3, side)) {
            return true;
        }
    }
    return false;
}

bool sim_is_surrounded(const ClusterContext& ctx, const LocalClusterState& st, int idx, std::int8_t side) noexcept {
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    if (tile.active_nbr_mask == 0) return false;
    for (int d = 0; d < 6; ++d) {
        if ((tile.active_nbr_mask & static_cast<std::uint8_t>(1u << d)) == 0) continue;
        if (!sim_dir_has_enemy_unit(ctx, st, idx, d, side)) return false;
    }
    return true;
}

void sim_update_unit_morale_at(const ClusterContext& ctx, LocalClusterState& st, int idx) noexcept {
    if (idx < 0 || idx >= st.tile_count) return;
    const auto& tile = st.tiles[static_cast<std::size_t>(idx)];
    if (tile.occupant_side != 1 && tile.occupant_side != 2) return;
    SimUnit& u = (tile.occupant_side == 1)
        ? st.friendlies[static_cast<std::size_t>(tile.occupant_slot)]
        : st.enemies[static_cast<std::size_t>(tile.occupant_slot)];
    if (!u.alive) return;

    std::int8_t sit = 0;
    if (sim_is_surrounded(ctx, st, idx, tile.occupant_side)) {
        sit = 2;
    } else if (sim_has_opposed_enemies(ctx, st, idx, tile.occupant_side) &&
               !sim_is_connected_trench(ctx, st, idx)) {
        sit = 1;
    }
    if (u.morale_situation != sit) {
        u.morale_situation = sit;
        u.morale = static_cast<std::int8_t>(sim_effective_morale(u));
    }
}

void sim_update_neighbor_morale(const ClusterContext& ctx, LocalClusterState& st, int center_idx) noexcept {
    if (center_idx < 0 || center_idx >= st.tile_count) return;
    sim_update_unit_morale_at(ctx, st, center_idx);
    const auto nbrs = st.tiles[static_cast<std::size_t>(center_idx)].nbr;
    for (int nb : nbrs) {
        if (nb >= 0) sim_update_unit_morale_at(ctx, st, nb);
    }
}

static int adjacent_support(const ClusterContext& ctx, const LocalClusterState& st,
                            int idx, const SimUnit& unit, int side, bool attack) noexcept {
    if (!ctx.support.any || unit.tile_idx < 0) return 0;
    const int actor = side == 2 ? st.tiles[unit.tile_idx].occupant_slot + 1 : 0;
    const unsigned bit = 1u << actor;
    int total = 0;
    auto add = [&](const LocalEquipmentSupport::Bonus& bonus) {
        if (bonus.recipients & bit) total += attack ? bonus.attack : bonus.defense;
    };
    for (int nb : st.tiles[idx].nbr) {
        // During candidate scoring idx can be a future landing. During
        // settlement the actor already occupies it.
        if (nb < 0 || (ctx.theater_rollout && nb == unit.tile_idx)) continue;
        const auto& t = st.tiles[nb];
        if (!t.occupant_side) continue;
        int origin = nb;
        if (t.occupant_side == 1) origin = st.friendlies[t.occupant_slot].start_tile_idx;
        if (t.occupant_side == 2) origin = st.enemies[t.occupant_slot].start_tile_idx;
        if (origin >= 0) add(ctx.support.by_origin[origin]);
    }
    for (const auto& entry : ctx.support.boundary)
        if (entry.destination == idx) add(entry.bonus);
    return total;
}

float sim_tile_defense_reduction(const ClusterContext& ctx, const LocalClusterState& st,
                                 int target_idx, ArmyCategory source_cat,
                                 bool ignore_construction, const SimUnit& defender) noexcept {
    const auto& tile = st.tiles[static_cast<std::size_t>(target_idx)];
    const std::size_t group = static_cast<std::size_t>(std::min(static_cast<int>(source_cat), 2));
    float reduction = 0.0f;
    if (tile.construction_type >= 0) {
        if (!ignore_construction && tile.construction_type < 8 &&
            tile.construction_level > 0 && tile.construction_level <= 8) {
            reduction = static_cast<float>(
                ctx.construction_avoid_table[static_cast<std::size_t>(tile.construction_type)]
                                            [static_cast<std::size_t>(tile.construction_level - 1)]) / 100.0f;
            if (ctx.dynamic_battlefield) {
                const int dur = tile.construction_durability;
                if (dur < 30) reduction = 0.0f;
                else if (dur < 70) reduction *= 0.55f;
            }
        }
    } else {
        int ttype = tile.terrain_type;
        if (tile.vegetation > 1) ttype = 3;
        else if (tile.vegetation == 1) ttype = 2;
        if (ttype >= 0 && ttype < 16) {
            reduction = static_cast<float>(ctx.terrain_pen_table[static_cast<std::size_t>(ttype)][group]) / 100.0f;
        }
        if (tile.installation >= 0 && tile.installation < 8) {
            const float base = static_cast<float>(
                ctx.inst_pen_table[static_cast<std::size_t>(tile.installation)][group]) / 100.0f;
            float fort_red = base;
            if (ctx.dynamic_battlefield) {
                const int dur = tile.installation_durability;
                if (dur < 30) {
                    fort_red = 0.0f;
                } else if (sim_is_trench_or_bunker(tile.installation)) {
                    const bool ranged = source_cat == ArmyCategory::artillery || source_cat == ArmyCategory::navy;
                    const float full = std::max(base, ranged ? 0.25f : 0.12f);
                    fort_red = dur >= 70 ? full : (full * 0.5f);
                    if (sim_is_connected_trench(ctx, st, target_idx)) fort_red += 0.05f;
                } else {
                    fort_red = dur >= 70 ? base : (base * 0.55f);
                }
            }
            reduction = std::max(reduction, fort_red);
        }
    }
    if (defender.is_ai_defense_bonus_active) {
        reduction += defender.country_defense_bonus;
    }
    return std::clamp(reduction, 0.0f, 0.90f);
}

int sim_expected_one_way_damage(const ClusterContext& ctx, const LocalClusterState& st,
                                int src_idx, int dst_idx,
                                const SimUnit& src, const SimUnit& dst,
                                std::int8_t src_side, std::int8_t dst_side,
                                bool is_counterattack) noexcept {
    const auto& src_tile = st.tiles[static_cast<std::size_t>(src_idx)];
    const auto& dst_tile = st.tiles[static_cast<std::size_t>(dst_idx)];

    const int src_rolls = sim_damage_roll_count(src);
    const int dst_rolls = sim_damage_roll_count(dst);

    // calculate_damage rolls these two effects for the primary attack only.
    const bool primary_skills = !is_counterattack || !ctx.defs ||
        !ctx.defs->ai_ablation.operator_trial.counter_skills(ctx.country);
    float expected_sum = 0.0f;
    if (src.max_attack <= src.min_attack) {
        expected_sum = static_cast<float>(src_rolls * src.min_attack);
    } else {
        const float half_max = 0.5f * static_cast<float>(src.max_attack);
        const float face_avg = primary_skills && src.has_skill_31
            ? (0.90f * half_max + 0.10f * static_cast<float>(src.max_attack))
            : half_max;
        expected_sum = static_cast<float>(src_rolls) * face_avg;
    }

    // Flat modifiers matching damage_formula.cpp verbatim.
    int src_morale_atk = 0;
    if (src.morale == 1) src_morale_atk = src_rolls;
    else if (src.morale == -1) src_morale_atk = -src_rolls;
    else if (src.morale < -1) src_morale_atk = -2 * src_rolls;

    int dst_morale_def = 0;
    if (dst.morale == -1) dst_morale_def = -dst_rolls;
    else if (dst.morale < -1) dst_morale_def = -2 * dst_rolls;

    const int src_adj_atk = adjacent_support(ctx, st, src_idx, src, src_side, true);
    const int dst_adj_def = adjacent_support(ctx, st, dst_idx, dst, dst_side, false);

    const int atk_flat = src_morale_atk
        + static_cast<int>(src.cmd_cat_ability) * std::min(src_rolls, 5)
        + static_cast<int>(src.equip_attack) + src_adj_atk;
    const int def_flat = dst_morale_def
        + static_cast<int>(dst.equip_defense) + dst_adj_def
        + 2 * std::min(static_cast<int>(dst.veteran_level), 5);

    const float raw = expected_sum + static_cast<float>(atk_flat - def_flat);

    // Direction multipliers matching combat_inputs.cpp:235-286 verbatim.
    float mult = kWeaponFactors[static_cast<std::size_t>(std::clamp<int>(src.weapon, 0, 5))]
                               [static_cast<std::size_t>(std::clamp<int>(static_cast<int>(dst.category), 0, 4))];
    if (src_tile.terrain_id == 1 && src.category != ArmyCategory::navy && !src.has_skill_17_or_item12) {
        mult *= 0.8f;
    }
    if (src.equipment == OrdnanceId::gribeauval_carriage) mult *= 1.14f;
    if (src.equipment == OrdnanceId::siege_mortar &&
        (dst_tile.construction_type >= 0 || dst.category == ArmyCategory::fort)) {
        mult *= 1.45f;
    }
    if (src.equipment == OrdnanceId::rifled_carbine &&
        (src_tile.vegetation > 0 || src_tile.construction_type >= 0)) {
        mult *= 1.18f;
    }
    if (src.equipment == OrdnanceId::heavy_cuirass) mult *= 1.12f;
    if (dst.equipment == OrdnanceId::heavy_cuirass) mult *= 0.82f;
    if (dst.category == ArmyCategory::navy && dst.has_skill_16) mult *= 0.9f;
    if (dst.category == ArmyCategory::fort && src.has_skill_4) mult *= 1.5f;
    if (src.army_type == 12) {
        if (dst.category == ArmyCategory::fort) {
            mult *= 1.8f;
        } else if (dst_tile.construction_type >= 0) {
            const auto& checked = is_counterattack ? src_tile : dst_tile;
            if (checked.construction_type != 4) mult *= 1.4f;
        }
    }
    if (src.army_type == 21) {
        if (dst.category == ArmyCategory::navy) mult += mult;
        else if (dst_tile.terrain_id != 1) mult *= 0.5f;
    }
    if (ctx.dynamic_battlefield &&
        (src.category == ArmyCategory::infantry || src.category == ArmyCategory::cavalry) &&
        sim_is_trench_or_bunker(dst_tile.installation) && dst_tile.installation_durability >= 30) {
        // Either actor may still be represented at the departure tile
        // during candidate scoring. A host never confers its affiliations.
        const bool allied = ctx.passage.theater_diplomacy
            ? src.tile_idx >= 0 && dst.tile_idx >= 0 &&
              ctx.passage.allied_forces(st.tiles[src.tile_idx], st.tiles[dst.tile_idx])
            : src_tile.owner_side && dst_tile.owner_side &&
              ((src_tile.owner_side == 1 || src_tile.owner_side == 3) ==
               (dst_tile.owner_side == 1 || dst_tile.owner_side == 3));
        const bool src_same_trench = sim_is_trench_or_bunker(src_tile.installation) && allied;
        if (!src_same_trench) {
            mult *= (dst_tile.installation_durability >= 70) ? 0.90f : 0.95f;
        }
    }

    float def_red = 0.0f;
    if (!src.ignores_terrain) {
        def_red = sim_tile_defense_reduction(ctx, st, dst_idx, src.category, src.has_skill_29, dst);
    }

    const float scaled_f = (1.0f - def_red) * mult * raw;
    int dmg = std::max(1, static_cast<int>(scaled_f));
    if (primary_skills && dst.has_skill_32) {
        dmg = std::max(1, static_cast<int>(std::lround(0.90 * static_cast<double>(dmg) + 0.10)));
    }
    return dmg;
}

bool sim_counterattack_eligible(const ClusterContext& ctx, const LocalClusterState& st,
                                int src_idx, int dst_idx,
                                const SimUnit& src, const SimUnit& dst) noexcept {
    if (src.army_type == 13 || dst.army_type == 13) return false;
    if (dst.morale == -3) return false;
    if (dst.category == ArmyCategory::fort && dst.fort_cooldown > 0) return false;
    const int d = ctx.grid.distance(st.tiles[static_cast<std::size_t>(src_idx)].world_tile,
                                    st.tiles[static_cast<std::size_t>(dst_idx)].world_tile);
    return d >= dst.min_range && d <= dst.max_range;
}

void sim_apply_structure_wear(const ClusterContext& ctx, SimTile& dst_tile,
                              const SimUnit& attacker, int dealt) noexcept {
    if (!ctx.dynamic_battlefield || dealt <= 0) return;
    if (dst_tile.construction_type >= 0) {
        int loss = 0;
        if (attacker.category == ArmyCategory::artillery || attacker.category == ArmyCategory::navy) {
            loss = std::clamp(10 + dealt / 4, 12, 32);
        } else {
            loss = std::clamp(4 + dealt / 8, 4, 12);
        }
        dst_tile.construction_durability = static_cast<std::int8_t>(
            std::max(0, static_cast<int>(dst_tile.construction_durability) - loss));
    } else if (dst_tile.installation >= 0) {
        int wear = 12;
        if (attacker.army_type == 5 || attacker.has_skill_4) {
            wear = 40;
        } else if (attacker.category == ArmyCategory::artillery || attacker.category == ArmyCategory::navy) {
            wear = std::clamp(28 + dealt / 5, 30, 45);
        }
        const int rem = std::max(0, static_cast<int>(dst_tile.installation_durability) - wear);
        if (rem == 0) {
            dst_tile.installation = -1;
            dst_tile.installation_durability = 100;
        } else {
            dst_tile.installation_durability = static_cast<std::int8_t>(rem);
        }
    }
}

bool sim_execute_move(const ClusterContext& ctx, LocalClusterState& st,
                      std::int8_t side, std::int8_t slot, std::int8_t dst_idx) noexcept {
    SimUnit& u = (side == 1)
        ? st.friendlies[static_cast<std::size_t>(slot)]
        : st.enemies[static_cast<std::size_t>(slot)];
    if (!u.alive || u.tile_idx < 0 || dst_idx < 0 || dst_idx >= st.tile_count) return false;
    if (dst_idx == u.tile_idx) return true;
    auto& dst_tile = st.tiles[static_cast<std::size_t>(dst_idx)];
    if (dst_tile.occupant_side != 0) return false;
    const auto& access = ctx.passage;
    const unsigned bit = side == 1 ? 1u : 1u << (slot + 1);
    if (!access.may_enter(dst_tile, bit)) return false;

    const int old_idx = u.tile_idx;
    auto& old_tile = st.tiles[static_cast<std::size_t>(old_idx)];
    old_tile.occupant_side = 0;
    old_tile.occupant_slot = -1;
    if (old_tile.terrain_id == 1 && old_tile.construction_type < 0) {
        old_tile.owner_side = 0;
    }
    sim_update_neighbor_morale(ctx, st, old_idx);

    dst_tile.occupant_side = side;
    dst_tile.occupant_slot = slot;
    dst_tile.force = old_tile.force;
    old_tile.force = 0;
    if (dst_tile.terrain_id != 1 || dst_tile.construction_type >= 0) {
        const bool claim = access.theater_diplomacy
            ? (!dst_tile.host || (access.rights[dst_tile.host].hostile & bit))
            : (dst_tile.owner_side != 3 || side == 2);
        if (claim) {
            dst_tile.host = dst_tile.force;
            dst_tile.owner_side = side;
        }
    }
    u.tile_idx = dst_idx;
    u.movement = 0;
    sim_update_neighbor_morale(ctx, st, dst_idx);
    return true;
}


namespace {
bool available_to_attack(const SimUnit& actor) noexcept {
    return actor.alive && actor.tile_idx >= 0 && !actor.attack_blocked &&
           actor.fort_cooldown <= 0 && actor.morale != -3;
}

ForecastExchange forecast_exchange(const ClusterContext& ctx, const LocalClusterState& st,
                                    int from, int to, const SimUnit& actor, const SimUnit& target,
                                    std::int8_t side) noexcept {
    const auto other = static_cast<std::int8_t>(3 - side);
    ForecastExchange result{};
    result.dealt = sim_expected_one_way_damage(ctx, st, from, to, actor, target, side, other, false);
    if (sim_counterattack_eligible(ctx, st, from, to, actor, target)) {
        result.taken = sim_expected_one_way_damage(ctx, st, to, from, target, actor, other, side, true);
    }
    return result;
}
} // namespace

const LocalClusterState* LandingPreview::project(std::int8_t landing) noexcept {
    if (landing < 0 || landing >= root_.tile_count) return nullptr;
    if (!ctx_.theater_rollout) return &root_;
    const auto& actor = side_ == 1 ? root_.friendlies[slot_] : root_.enemies[slot_];
    if (!available_to_attack(actor)) return nullptr;
    if (landing == actor.tile_idx) return &root_;
    if (landing_ != landing) {
        landing_ = landing;
        moved_.emplace(root_);
        if (!sim_execute_move(ctx_, *moved_, side_, slot_, landing) ||
            !available_to_attack(side_ == 1 ? moved_->friendlies[slot_] : moved_->enemies[slot_]))
            moved_.reset();
    }
    return moved_ ? &*moved_ : nullptr;
}

std::optional<ForecastExchange> LandingPreview::forecast(std::int8_t landing, std::int8_t target,
                                                         bool allow_setup) noexcept {
    if (target < 0 || target >= root_.tile_count || landing < 0 || landing >= root_.tile_count) return {};
    const auto& t = root_.tiles[target];
    if (t.occupant_side != 3 - side_ || t.occupant_slot < 0) return {};
    const auto* state = project(landing);
    if (!state) {
        if (!allow_setup) return {};
        // A peer can clear a landing or remove pressure first. Keep the
        // original conditional estimate, never submit it as an opener.
        state = &root_;
    }
    const auto& actor = side_ == 1 ? state->friendlies[slot_] : state->enemies[slot_];
    const auto& defender = side_ == 1 ? state->enemies[t.occupant_slot] : state->friendlies[t.occupant_slot];
    return forecast_exchange(ctx_, *state, landing, target, actor, defender, side_);
}

SimAttackOutcome sim_execute_attack(const ClusterContext& ctx, LocalClusterState& st,
                                    std::int8_t atk_side, std::int8_t atk_slot,
                                    std::int8_t dst_idx) noexcept {
    SimAttackOutcome out{};
    SimUnit& atk = (atk_side == 1)
        ? st.friendlies[static_cast<std::size_t>(atk_slot)]
        : st.enemies[static_cast<std::size_t>(atk_slot)];
    if (!available_to_attack(atk)) return out;
    if (dst_idx < 0 || dst_idx >= st.tile_count) return out;
    auto& dst_tile = st.tiles[static_cast<std::size_t>(dst_idx)];
    const std::int8_t expected_def_side = (atk_side == 1) ? std::int8_t{2} : std::int8_t{1};
    if (dst_tile.occupant_side != expected_def_side || dst_tile.occupant_slot < 0) return out;

    SimUnit& def = (expected_def_side == 1)
        ? st.friendlies[static_cast<std::size_t>(dst_tile.occupant_slot)]
        : st.enemies[static_cast<std::size_t>(dst_tile.occupant_slot)];
    if (!def.alive) return out;

    const int src_idx = atk.tile_idx;
    const int d = ctx.grid.distance(st.tiles[static_cast<std::size_t>(src_idx)].world_tile, dst_tile.world_tile);
    if (d < atk.min_range || d > atk.max_range) return out;

    out.executed = true;
    const auto [dealt_raw, taken_raw] = forecast_exchange(ctx, st, src_idx, dst_idx, atk, def, atk_side);

    // Rocket splash (type == 13): exact splash tile and 40% damage from attack_action.cpp:78-85, 254-262.
    int splash_local_idx = -1;
    int splash_dmg = 0;
    if (atk.army_type == 13) {
        const int splash_world = rocket_splash_tile(ctx.grid,
            st.tiles[static_cast<std::size_t>(src_idx)].world_tile, dst_tile.world_tile);
        splash_local_idx = ctx.tile_map.find(splash_world);
        if (splash_local_idx >= 0) {
            const auto& sp_tile = st.tiles[static_cast<std::size_t>(splash_local_idx)];
            if (sp_tile.occupant_side == 1 || sp_tile.occupant_side == 2) {
                const SimUnit& sp_u = (sp_tile.occupant_side == 1)
                    ? st.friendlies[static_cast<std::size_t>(sp_tile.occupant_slot)]
                    : st.enemies[static_cast<std::size_t>(sp_tile.occupant_slot)];
                if (sp_u.alive) {
                    const int sp_raw = sim_expected_one_way_damage(
                        ctx, st, src_idx, splash_local_idx, atk, sp_u, atk_side, sp_tile.occupant_side, false);
                    splash_dmg = rocket_splash_damage(sp_raw);
                }
            }
        }
    }

    // Apply counterattack to attacker first (matching attack_action.cpp:113-116).
    out.taken = std::min(static_cast<int>(atk.strength), taken_raw);
    atk.strength = static_cast<std::int16_t>(std::max(0, static_cast<int>(atk.strength) - taken_raw));
    if (atk.strength <= 0) {
        atk.alive = false;
        out.attacker_died = true;
        auto& src_tile = st.tiles[static_cast<std::size_t>(src_idx)];
        src_tile.occupant_side = 0;
        src_tile.occupant_slot = -1;
        atk.tile_idx = -1;
        sim_update_neighbor_morale(ctx, st, src_idx);
    }

    // Track durability tier breach before & after wear.
    const int c_dur_before = dst_tile.construction_type >= 0 ? static_cast<int>(dst_tile.construction_durability) : -1;
    const int i_dur_before = (dst_tile.construction_type < 0 && dst_tile.installation >= 0)
        ? static_cast<int>(dst_tile.installation_durability) : -1;

    out.dealt = std::min(static_cast<int>(def.strength), dealt_raw);
    def.strength = static_cast<std::int16_t>(std::max(0, static_cast<int>(def.strength) - dealt_raw));
    if (def.strength <= 0) {
        def.alive = false;
        out.defender_died = true;
        dst_tile.occupant_side = 0;
        dst_tile.occupant_slot = -1;
        def.tile_idx = -1;
        sim_update_neighbor_morale(ctx, st, dst_idx);
    }

    sim_apply_structure_wear(ctx, dst_tile, atk, dealt_raw);
    if (c_dur_before >= 0) {
        const int after = dst_tile.construction_durability;
        if ((c_dur_before >= 70 && after < 70) || (c_dur_before >= 30 && after < 30)) {
            ++out.durability_tiers_breached;
        }
    } else if (i_dur_before >= 0) {
        const int after = dst_tile.installation >= 0 ? static_cast<int>(dst_tile.installation_durability) : 0;
        if ((i_dur_before >= 70 && after < 70) || (i_dur_before >= 30 && after < 30)) {
            ++out.durability_tiers_breached;
        }
    }

    // Exact cavalry blitz overrun rule (attack_action.cpp:188-191):
    // Kill without dying on cavalry preserves !attack_blocked and remaining movement!
    if (!out.attacker_died) {
        if (out.defender_died && atk.category == ArmyCategory::cavalry) {
            out.blitz_triggered = true;
        } else {
            atk.attack_blocked = true;
            atk.movement = 0;
        }
    }

    // Apply rocket splash damage if applicable.
    if (splash_local_idx >= 0 && splash_dmg > 0) {
        auto& sp_tile = st.tiles[static_cast<std::size_t>(splash_local_idx)];
        if (sp_tile.occupant_side == 1 || sp_tile.occupant_side == 2) {
            SimUnit& sp_u = (sp_tile.occupant_side == 1)
                ? st.friendlies[static_cast<std::size_t>(sp_tile.occupant_slot)]
                : st.enemies[static_cast<std::size_t>(sp_tile.occupant_slot)];
            if (sp_u.alive) {
                const int eff = std::min(static_cast<int>(sp_u.strength), splash_dmg);
                if (sp_tile.occupant_side == 1) out.friendly_splash_damage += eff;
                else out.enemy_splash_damage += eff;
                sp_u.strength = static_cast<std::int16_t>(std::max(0, static_cast<int>(sp_u.strength) - splash_dmg));
                if (sp_u.strength <= 0) {
                    sp_u.alive = false;
                    sp_tile.occupant_side = 0;
                    sp_tile.occupant_slot = -1;
                    sp_u.tile_idx = -1;
                    sim_update_neighbor_morale(ctx, st, splash_local_idx);
                }
                sim_apply_structure_wear(ctx, sp_tile, atk, splash_dmg);
            }
        }
    }

    return out;
}

// The simulation prices each edge. The fixed frontier owns discovery and revisits.
int sim_reachable_vacant_tiles(const ClusterContext& ctx, const LocalClusterState& st,
                               const SimUnit& u, std::int8_t mover_side,
                               std::array<std::int8_t, kMaxClusterTiles>& out_tiles) noexcept {
    int count = 0;
    if (!u.alive || u.tile_idx < 0 || u.movement <= 0 || u.morale == -3) return 0;
    const std::int8_t start_idx = u.tile_idx;
    const auto& access = ctx.passage;
    const unsigned bit = mover_side == 1 ? 1u : 1u << (st.tiles[start_idx].occupant_slot + 1);
    const bool start_sea = st.tiles[static_cast<std::size_t>(start_idx)].terrain_id == 1;
    const int budget = (u.transported && start_sea) ? 2 : static_cast<int>(u.movement);
    if (budget <= 0) return 0;

    const bool basic = u.category == ArmyCategory::infantry || u.geography;
    const bool zero_step = ctx.theater_rollout && (basic ? ctx.inf_move_cost == 0 : ctx.has_free_land);
    const auto revisit = ctx.theater_rollout ? algorithms::Revisit::pending_only : algorithms::Revisit::reopen;
    algorithms::FixedReach<kMaxClusterTiles, std::int16_t> stops;
    stops.run(st.tile_count, start_idx, static_cast<std::int16_t>(budget), revisit, [&](int cur, int cur_rem, auto emit) {
        if (cur_rem < 0 || (cur_rem == 0 && !zero_step)) return;
        const auto& cur_tile = st.tiles[static_cast<std::size_t>(cur)];
        const bool cur_sea = (cur_tile.terrain_id == 1);
        for (int dir = 0; dir < 6; ++dir) {
            const std::int8_t nxt = cur_tile.nbr[static_cast<std::size_t>(dir)];
            emit(nxt, [&]() -> std::optional<int> {
                const auto& nt = st.tiles[static_cast<std::size_t>(nxt)];

                if (ctx.theater_rollout) {
                    if (!access.may_enter(nt, bit)) return {};
                    if (nt.occupant_side && !(access.rights[nt.force].transit & bit)) return {};
                } else if (nt.occupant_side != 0) {
                    const bool can_pass = (mover_side == 1)
                        ? (nt.occupant_side == 1 || nt.occupant_side == 3)
                        : nt.hostile_occupant();
                    if (!can_pass) return {};
                }

                const int entry = (dir + 3) % 6;
                if (!permits_terrain_entry(u.category, u.transported, nt.terrain_id == 1)) return {};
                int cost = 1;
                if (nt.terrain_id == 1) {
                    if ((nt.sea_blocked_edges & static_cast<std::uint8_t>(1u << entry)) != 0) return {};
                } else {
                    int fort_delay = 0;
                    if (ctx.dynamic_battlefield && nt.installation >= 0 && nt.installation_durability >= 30) {
                        const bool hostile_fort = access.theater_diplomacy ? (access.rights[nt.host].hostile & bit) != 0
                            : (mover_side == 1 ? nt.owner_side == 2 : nt.owner_side == 1 || nt.owner_side == 3);
                        if (hostile_fort) {
                            if (nt.installation_durability >= 70) {
                                fort_delay = sim_is_trench_or_bunker(nt.installation) ? 3 : 2;
                            } else {
                                fort_delay = 1;
                            }
                        }
                    }
                    const int base = basic ? ctx.inf_move_cost : ctx.terrain_costs[static_cast<std::size_t>(nxt)];
                    cost = movement_detail::terrain_plus_delay(base, fort_delay);
                }
                const movement_detail::MovementStep step{budget, cur_rem, cur == start_idx};
                const auto remaining = step.enter(cost, entry, nt.river_edges, nt.bridge_edges,
                                                  u.transported && cur_sea != (nt.terrain_id == 1));
                if (!remaining) return {};
                // A negative first step may stop here but cannot traverse free edges.
                return static_cast<int>(std::max<std::int64_t>(-1, *remaining));
            });
        }
    });

    for (int i = 0; i < st.tile_count; ++i) {
        if (i != start_idx && stops.reached(i) &&
            st.tiles[static_cast<std::size_t>(i)].occupant_side == 0) {
            out_tiles[static_cast<std::size_t>(count++)] = static_cast<std::int8_t>(i);
        }
    }
    return count;
}

int unit_kill_value(const SimUnit& u) noexcept {
    int val = 48 + static_cast<int>(u.max_strength) / 5;
    if (u.has_commander) val += 65;
    if (u.is_objective) val += 200;
    if (u.category == ArmyCategory::artillery || u.category == ArmyCategory::navy) val += 28;
    return val;
}

// -----------------------------------------------------------------------------
// Paper #4 Genome & Evaluation (Ply-1, Ply-2 Opponent Counter-Turn, Ply-3 Turn-2 Continuation)
// -----------------------------------------------------------------------------

} // namespace ew4::rules::oep_detail
