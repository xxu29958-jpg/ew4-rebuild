#include "rules/ai_influence.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/attack_targets.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/morale.hpp"
#include "rules/theater_belief.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ew4::rules {
namespace {

constexpr int kForecastSamples = 6;

BattleRandom deterministic_draw(int index) {
    BattleRandom sample;
    sample.restore_state(UINT64_C(0x9e3779b97f4a7c15) * static_cast<std::uint64_t>(index + 1));
    return sample;
}

float construction_reduction_only(const CombatDefinitions& definitions, const ConstructionSnapshot& b,
                                  bool dynamic_battlefield) {
    const auto it = definitions.construction_avoid.find(b.type);
    if (it == definitions.construction_avoid.end()) return 0.0f;
    const auto& levels = it->second;
    if (b.level <= 0 || static_cast<std::size_t>(b.level) > levels.size()) return 0.0f;
    float r = static_cast<float>(levels[static_cast<std::size_t>(b.level - 1)]) / 100.0f;
    if (dynamic_battlefield) {
        const int dt = durability_tier(b.durability);
        if (dt == 0) return 0.0f;
        if (dt == 1) r *= 0.55f;
    }
    return r;
}

float tile_fort_reduction_for_copy(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                   const CombatTileSnapshot& copy, int target_tile, ArmyCategory attacker_cat) {
    if (!copy.installation) return 0.0f;
    const int inst = *copy.installation;
    const auto group = static_cast<std::size_t>(std::min(static_cast<int>(attacker_cat), 2));
    float base = 0.0f;
    if (const auto found = definitions.installation_penalties.find(inst);
        found != definitions.installation_penalties.end()) {
        base = static_cast<float>(found->second[group]) / 100.0f;
    }
    if (!position.dynamic_battlefield) return base;
    const int dur = copy.installation_durability;
    if (dur < 30) return 0.0f;
    float reduction = 0.0f;
    if (is_trench_or_bunker(copy.installation)) {
        const bool ranged = attacker_cat == ArmyCategory::artillery || attacker_cat == ArmyCategory::navy;
        const float intact_bonus = ranged ? 0.25f : 0.12f;
        const float full = std::max(base, intact_bonus);
        reduction = dur >= 70 ? full : (full * 0.5f);
        if (is_connected_trench_line(position, target_tile)) reduction += 0.05f;
    } else {
        reduction = dur >= 70 ? base : (base * 0.55f);
    }
    return reduction;
}

} // namespace

TacticalTargetForecast compute_tactical_forecast(const CombatSnapshot& position,
                                                 const CombatDefinitions& definitions,
                                                 int source, int target,
                                                 std::span<const std::uint8_t> visible,
                                                 const TileRelocation* reloc) {
    TacticalTargetForecast out;
    if (source < 0 || target < 0 || source == target) return out;
    const auto& dst_tile = position.tiles.at(static_cast<std::size_t>(target));
    const auto* src_unit = relocated_unit_at(position, source, reloc);
    const auto* dst_unit = relocated_unit_at(position, target, reloc);
    if (!src_unit || !dst_unit) return out;

    const auto& src_army = definitions.armies.at(src_unit->definition_index);
    const auto exchange = resolve_damage_exchange(position, definitions, source, target, reloc);
    const auto steady = steady_attack_profile(exchange);
    const bool use_steady = steady && steady->steady_kill_chance > steady->ordinary_kill_chance + 0.000001;

    int min_d = 999999;
    int max_d = 0;
    std::int64_t sum_dealt = 0;
    std::int64_t sum_taken = 0;
    int kills = 0;
    for (int i = 0; i < kForecastSamples; ++i) {
        auto sample = deterministic_draw(i);
        const auto res = calculate_damage(exchange, sample, use_steady ? &*steady : nullptr);
        const int dealt = std::min(res.damage_to_defender, dst_unit->strength);
        min_d = std::min(min_d, res.damage_to_defender);
        max_d = std::max(max_d, res.damage_to_defender);
        sum_dealt += res.damage_to_defender;
        sum_taken += std::min(res.damage_to_attacker, src_unit->strength);
        if (dealt >= dst_unit->strength) ++kills;
    }
    if (min_d > max_d) min_d = 0;
    out.min_dealt = min_d;
    out.max_dealt = max_d;
    out.avg_dealt = static_cast<int>(sum_dealt / kForecastSamples);
    out.avg_taken = static_cast<int>(sum_taken / kForecastSamples);
    out.kill_percent = (kills * 100) / kForecastSamples;

    if (dst_tile.installation) {
        out.trench_defense_pct = static_cast<int>(std::lround(
            fortification_defense_reduction(position, definitions, target, src_army.category) * 100.0f));
        out.connected_line = is_connected_trench_line(position, target);
    }
    if (dst_tile.construction) {
        out.city_defense_pct = static_cast<int>(std::lround(
            construction_reduction_only(definitions, *dst_tile.construction, position.dynamic_battlefield) * 100.0f));
    }
    if (reloc && reloc->active()) {
        if (const auto dst_fc = relocated_force_country_at(position, target, reloc)) {
            const int dst_group = position.countries.at(*dst_fc).relationship_group;
            const auto nbrs = position.grid.neighbors(target);
            const bool use_dip = uses_theater_diplomacy(position);
            auto is_opp_enemy = [&](int tid) {
                if (tid < 0 || !relocated_unit_at(position, tid, reloc)) return false;
                const auto fc = relocated_force_country_at(position, tid, reloc);
                if (!fc) return false;
                if (use_dip) return countries_hostile(position, *dst_fc, *fc);
                return position.countries.at(*fc).relationship_group != dst_group;
            };
            for (std::size_t d = 0; d < 3; ++d) {
                if (is_opp_enemy(nbrs[d]) && is_opp_enemy(nbrs[d + 3])) {
                    out.flank_envelopment = true;
                    break;
                }
            }
        }
    } else {
        out.flank_envelopment = has_opposed_enemies(position, target);
    }

    if (position.dynamic_battlefield) {
        auto copy = dst_tile;
        if (copy.installation) {
            const int before = copy.installation_durability;
            apply_fortification_combat_wear(copy, src_unit, definitions, out.avg_dealt);
            const int after = copy.installation ? copy.installation_durability : 0;
            out.trench_durability_drop = std::max(0, before - after);
            if ((before >= 70 && after < 70) || (before >= 30 && after < 30)) {
                out.breaches_tier = true;
            }
        }
        if (copy.construction) {
            const int before = copy.construction->durability;
            apply_city_bombardment(copy, src_army, out.avg_dealt);
            const int after = copy.construction->durability;
            out.city_durability_drop = std::max(0, before - after);
            if ((before >= 70 && after < 70) || (before >= 30 && after < 30)) {
                out.breaches_tier = true;
            }
        }
    }

    // Local Lanchester concentration ratio around engagement axes (radius 2 around source or target).
    if (const auto src_country = relocated_force_country_at(position, source, reloc)) {
        std::vector<std::uint8_t> local_vis;
        std::span<const std::uint8_t> vis = visible;
        if (position.city_industry && vis.empty() && position.countries.contains(*src_country)) {
            local_vis = compute_theater_visibility(position, definitions, *src_country);
            vis = local_vis;
        }
        int friendly_power = 0;
        int hostile_power = 0;
        const int w = position.grid.width;
        const int h = position.grid.height;
        const int min_row = std::max(0, std::min(source / w, target / w) - 2);
        const int max_row = std::min(h - 1, std::max(source / w, target / w) + 2);
        const auto scan_power_col = [&](int row, int raw_col, std::vector<int>& visited_buf) {
            if (!position.grid.wrap_east_west && (raw_col < 0 || raw_col >= w)) return;
            const int col = ((raw_col % w) + w) % w;
            const int nid = row * w + col;
            if (std::find(visited_buf.begin(), visited_buf.end(), nid) != visited_buf.end()) return;
            if (position.grid.distance(source, nid) > 2 && position.grid.distance(target, nid) > 2) return;
            visited_buf.push_back(nid);
            if (position.city_industry && !is_tile_directly_visible(position, vis, nid)) return;
            const auto& nt = position.tiles[static_cast<std::size_t>(nid)];
            const auto* nu = nt.active ? relocated_unit_at(position, nid, reloc) : nullptr;
            const auto nfc = nu ? relocated_force_country_at(position, nid, reloc) : std::nullopt;
            if (!nu || !nfc) return;
            const auto& ua = definitions.armies.at(nu->definition_index);
            const int power = std::max(1, nu->strength * (ua.maximum_attack + 12) / 32);
            if (*nfc == *src_country || countries_allied(position, *src_country, *nfc)) {
                friendly_power += power;
            } else if (countries_hostile(position, *src_country, *nfc)) {
                hostile_power += power;
            }
        };
        std::vector<int> visited;
        visited.reserve(48);
        const int src_col = source % w;
        const int dst_col = target % w;
        for (int row = min_row; row <= max_row; ++row) {
            for (int dc = -3; dc <= 3; ++dc) {
                scan_power_col(row, src_col + dc, visited);
                scan_power_col(row, dst_col + dc, visited);
            }
        }
        if (friendly_power > 0 && hostile_power > 0) {
            const double ratio = static_cast<double>(friendly_power) / static_cast<double>(hostile_power);
            const int pct = static_cast<int>(std::lround(100.0 * ratio * std::sqrt(ratio)));
            out.lanchester_pct = std::clamp(pct, 25, 300);
        }
    }

    const int src_hp = src_unit->strength;
    if (out.kill_percent >= 50 || (out.avg_dealt >= out.avg_taken * 2 && out.avg_dealt >= 18) ||
        (out.avg_taken == 0 && out.avg_dealt >= 22)) {
        out.grade = 0;
    } else if ((out.avg_taken >= out.avg_dealt + 8 && out.kill_percent == 0) ||
               (out.avg_taken * 2 > src_hp && out.kill_percent == 0)) {
        out.grade = 2;
    } else {
        out.grade = 1;
    }
    return out;
}

int envelopment_bonus(const CombatSnapshot& position, int country, int candidate_landing, int target_tile,
                      const TileRelocation* reloc) {
    if (!position.dynamic_battlefield || target_tile < 0 ||
        static_cast<std::size_t>(target_tile) >= position.tiles.size()) {
        return 0;
    }
    const auto neighbors = position.grid.neighbors(target_tile);
    int bonus = 0;
    int adjacent_friendly = 0;
    for (int d = 0; d < 6; ++d) {
        const int nid = neighbors[static_cast<std::size_t>(d)];
        if (nid < 0) continue;
        if (nid == candidate_landing) {
            ++adjacent_friendly;
            const int opp = neighbors[static_cast<std::size_t>((d + 3) % 6)];
            if (opp >= 0) {
                const auto* opp_u = relocated_unit_at(position, opp, reloc);
                const auto opp_fc = opp_u ? relocated_force_country_at(position, opp, reloc) : std::nullopt;
                if (opp_u && opp_fc &&
                    (*opp_fc == country || countries_allied(position, country, *opp_fc))) {
                    bonus += is_connected_trench_line(position, target_tile) ? 5 : 12;
                }
            }
        } else {
            const auto* nu = relocated_unit_at(position, nid, reloc);
            const auto nfc = nu ? relocated_force_country_at(position, nid, reloc) : std::nullopt;
            if (nu && nfc && (*nfc == country || countries_allied(position, country, *nfc))) {
                ++adjacent_friendly;
            }
        }
    }
    if (adjacent_friendly >= 2) bonus += 4;
    if (const auto* def_u = relocated_unit_at(position, target_tile, reloc);
        def_u && def_u->turns_isolated > 0) {
        bonus += 6;
    }
    return bonus;
}

int trench_position_value(const CombatSnapshot& position, int country, int candidate_landing, ArmyCategory category) {
    if (!position.dynamic_battlefield || category == ArmyCategory::navy || category == ArmyCategory::fort) return 0;
    if (candidate_landing < 0 || static_cast<std::size_t>(candidate_landing) >= position.tiles.size()) return 0;
    const auto& tile = position.tiles[static_cast<std::size_t>(candidate_landing)];
    if (!tile.installation || !tile.country || tile.installation_durability < 30) return 0;
    if (*tile.country != country && !countries_allied(position, country, *tile.country)) return 0;
    int val = tile.installation_durability >= 70 ? 6 : 3;
    if (is_connected_trench_line(position, candidate_landing)) val += 4;
    return val;
}

int chokepoint_value(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile_id) {
    (void)definitions;
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= position.tiles.size()) return 0;
    const auto& tile = position.tiles[static_cast<std::size_t>(tile_id)];
    if (!tile.active || tile.terrain_id == 1 || tile.movement_cost >= 6) return 0;

    const auto neighbors = position.grid.neighbors(tile_id);
    const auto is_constricted = [&](int nid) {
        if (nid < 0 || static_cast<std::size_t>(nid) >= position.tiles.size()) return true;
        const auto& nt = position.tiles[static_cast<std::size_t>(nid)];
        return !nt.active || nt.terrain_id == 1 || nt.movement_cost >= 4;
    };

    int pinch_axes = 0;
    int passable = 0;
    for (int d = 0; d < 6; ++d) {
        if (!is_constricted(neighbors[static_cast<std::size_t>(d)])) ++passable;
    }
    for (int d = 0; d < 3; ++d) {
        const int a = neighbors[static_cast<std::size_t>(d)];
        const int b = neighbors[static_cast<std::size_t>(d + 3)];
        // Ignore pairs where both opposite ends are off-map sentinel (-1).
        if (a < 0 && b < 0) continue;
        if (is_constricted(a) && is_constricted(b)) ++pinch_axes;
    }

    int score = 0;
    if (pinch_axes >= 1 && passable >= 2 && passable <= 4) {
        score = 8 + (4 - passable) * 3;
    }
    const bool has_bridge = tile.bridge_edges[0] != 0 || tile.bridge_edges[1] != 0 || tile.bridge_edges[2] != 0;
    if (tile.river_edges != 0 && has_bridge) {
        score = std::max(score, 8) + 3;
    }
    return std::min(score, 14);
}

int artillery_screen_value(const CombatSnapshot& position, const CombatDefinitions& definitions,
                           int country, int landing, ArmyCategory category,
                           std::span<const std::uint8_t> visible,
                           const TileRelocation* reloc) {
    if (!position.dynamic_battlefield || category != ArmyCategory::artillery) return 0;
    if (landing < 0 || static_cast<std::size_t>(landing) >= position.tiles.size()) return 0;

    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty() && position.countries.contains(country)) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }

    const auto& tile = position.tiles[static_cast<std::size_t>(landing)];
    const bool own_trench = is_trench_or_bunker(tile.installation) && tile.installation_durability >= 30;
    int friendly_screen = own_trench ? 1 : 0;
    int hostile_melee = 0;

    for (int nid : position.grid.neighbors(landing)) {
        if (nid < 0 || static_cast<std::size_t>(nid) >= position.tiles.size()) continue;
        const auto& nt = position.tiles[static_cast<std::size_t>(nid)];
        if (!nt.active) continue;
        const bool can_see = is_tile_directly_visible(position, vis, nid);
        const auto* nu = can_see ? relocated_unit_at(position, nid, reloc) : nullptr;
        const auto nfc = nu ? relocated_force_country_at(position, nid, reloc) : std::nullopt;
        if (nu && nfc) {
            const auto ncat = definitions.armies.at(nu->definition_index).category;
            if (*nfc == country || countries_allied(position, country, *nfc)) {
                if (ncat == ArmyCategory::infantry || ncat == ArmyCategory::cavalry) ++friendly_screen;
            } else if (countries_hostile(position, country, *nfc)) {
                if (ncat == ArmyCategory::infantry || ncat == ArmyCategory::cavalry) ++hostile_melee;
            }
        } else if (is_trench_or_bunker(nt.installation) && nt.installation_durability >= 30 &&
                   nt.country && (*nt.country == country || countries_allied(position, country, *nt.country))) {
            ++friendly_screen;
        }
    }

    if (hostile_melee > 0 && friendly_screen == 0) return -12;
    if (hostile_melee == 0 && friendly_screen >= 1) return 8;
    if (hostile_melee > 0 && friendly_screen >= 2) return 2;
    return 0;
}

std::vector<TacticalHotspot> compute_tactical_hotspots(const CombatSnapshot& position,
                                                       const CombatDefinitions& definitions,
                                                       int perspective_country,
                                                       std::span<const std::uint8_t> visible) {
    std::vector<TacticalHotspot> result;
    if (!position.dynamic_battlefield || perspective_country < 0) return result;

    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty() && position.countries.contains(perspective_country)) {
        local_vis = compute_theater_visibility(position, definitions, perspective_country);
        vis = local_vis;
    }

    const int n_tiles = static_cast<int>(position.tiles.size());
    const int w = position.grid.width;
    const int h = position.grid.height;
    std::vector<std::uint8_t> candidate(static_cast<std::size_t>(n_tiles), 0);

    for (int tid = 0; tid < n_tiles; ++tid) {
        if (position.city_industry && !is_tile_directly_visible(position, vis, tid)) continue;
        const auto& t = position.tiles[static_cast<std::size_t>(tid)];
        if (!t.active || !t.unit) continue;
        const int tx = tid % w;
        const int ty = tid / w;
        for (int row = std::max(0, ty - 2); row <= std::min(h - 1, ty + 2); ++row) {
            for (int dc = -3; dc <= 3; ++dc) {
                const int raw_col = tx + dc;
                if (!position.grid.wrap_east_west && (raw_col < 0 || raw_col >= w)) continue;
                const int col = ((raw_col % w) + w) % w;
                const int nid = row * w + col;
                if (position.grid.distance(tid, nid) <= 2 && position.tiles[static_cast<std::size_t>(nid)].active) {
                    candidate[static_cast<std::size_t>(nid)] = 1;
                }
            }
        }
    }

    std::vector<TacticalHotspot> raw;
    for (int tid = 0; tid < n_tiles; ++tid) {
        if (!candidate[static_cast<std::size_t>(tid)]) continue;
        const auto& t = position.tiles[static_cast<std::size_t>(tid)];
        if (t.terrain_id == 1) continue;

        int friendly_power = 0;
        int hostile_power = 0;
        const int tx = tid % w;
        const int ty = tid / w;
        for (int row = std::max(0, ty - 2); row <= std::min(h - 1, ty + 2); ++row) {
            for (int dc = -3; dc <= 3; ++dc) {
                const int raw_col = tx + dc;
                if (!position.grid.wrap_east_west && (raw_col < 0 || raw_col >= w)) continue;
                const int col = ((raw_col % w) + w) % w;
                const int nid = row * w + col;
                if (position.grid.distance(tid, nid) > 2) continue;
                if (position.city_industry && !is_tile_directly_visible(position, vis, nid)) continue;
                const auto& nt = position.tiles[static_cast<std::size_t>(nid)];
                if (!nt.active || !nt.unit || !nt.force_country()) continue;
                const auto& ua = definitions.armies.at(nt.unit->definition_index);
                const int power = std::max(1, nt.unit->strength * (ua.maximum_attack + 12) / 32);
                if (*nt.force_country() == perspective_country ||
                    countries_allied(position, perspective_country, *nt.force_country())) {
                    friendly_power += power;
                } else if (tile_hostile_to(position, perspective_country, nt)) {
                    hostile_power += power;
                }
            }
        }
        if (friendly_power <= 0 || hostile_power <= 0) continue;

        const int tension = std::min(friendly_power, hostile_power);
        const int cp = chokepoint_value(position, definitions, tid);
        if (cp >= 8) {
            raw.push_back({tid, 2, std::clamp(cp * 6 + tension / 3, 25, 100)});
        }
        const bool tile_vis = !position.city_industry || is_tile_directly_visible(position, vis, tid);
        const bool visible_unit = tile_vis && t.unit.has_value();
        if (visible_unit || t.construction || (tile_vis && is_trench_or_bunker(t.installation)) || tension >= 55) {
            const int intensity = std::clamp(tension / 2, 18, 100);
            raw.push_back({tid, 1, intensity});
        }
    }

    std::sort(raw.begin(), raw.end(), [](const TacticalHotspot& a, const TacticalHotspot& b) {
        if (a.intensity != b.intensity) return a.intensity > b.intensity;
        if (a.kind != b.kind) return a.kind > b.kind;
        return a.tile < b.tile;
    });

    int chokes = 0;
    int fronts = 0;
    for (const auto& item : raw) {
        if (item.kind == 2 && chokes >= 6) continue;
        if (item.kind == 1 && fronts >= 12) continue;
        bool crowded = false;
        for (const auto& chosen : result) {
            if (chosen.kind == item.kind && position.grid.distance(chosen.tile, item.tile) < 2) {
                crowded = true;
                break;
            }
        }
        if (crowded) continue;
        result.push_back(item);
        if (item.kind == 2) ++chokes;
        else ++fronts;
        if (result.size() >= 18) break;
    }
    return result;
}

float target_defense_reduction_after_hit(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                         int opener_tile, int target_tile, ArmyCategory finisher_category,
                                         int dealt_damage, const TileRelocation* reloc) {
    if (!position.dynamic_battlefield ||
        opener_tile < 0 || static_cast<std::size_t>(opener_tile) >= position.tiles.size() ||
        target_tile < 0 || static_cast<std::size_t>(target_tile) >= position.tiles.size()) {
        return tile_defense_reduction(position, definitions, target_tile, finisher_category, false, reloc);
    }
    const auto* opener_u = relocated_unit_at(position, opener_tile, reloc);
    if (!opener_u) return tile_defense_reduction(position, definitions, target_tile, finisher_category, false, reloc);

    auto copy = position.tiles[static_cast<std::size_t>(target_tile)];
    if (copy.installation) {
        apply_fortification_combat_wear(copy, opener_u, definitions, dealt_damage);
    }
    if (copy.construction) {
        const auto& opener_army = definitions.armies.at(opener_u->definition_index);
        apply_city_bombardment(copy, opener_army, dealt_damage);
    }

    const auto group = static_cast<std::size_t>(std::min(static_cast<int>(finisher_category), 2));
    float reduction = 0.0f;
    if (copy.construction) {
        reduction = construction_reduction_only(definitions, *copy.construction, true);
    } else {
        int type = definitions.terrain_type_by_id.at(copy.terrain_id);
        if (copy.vegetation > 1) type = 3;
        else if (copy.vegetation == 1) type = 2;
        reduction = static_cast<float>(definitions.terrain_penalties.at(type)[group]) / 100.0f;
        if (copy.installation) {
            reduction = std::max(reduction, tile_fort_reduction_for_copy(position, definitions, copy, target_tile, finisher_category));
        }
    }
    if (copy.country && copy.force_country()) {
        if (const auto it = position.countries.find(*copy.force_country()); it != position.countries.end()) {
            if (!position.city_industry && it->second.ai_controlled) reduction += it->second.defense_bonus;
        }
    }
    return std::clamp(reduction, 0.0f, 0.9f);
}

std::optional<AiPlan> plan_ai_repair(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     int country, AiSearchBounds bounds,
                                     std::span<const std::uint8_t> visible) {
    (void)bounds;
    if (!position.dynamic_battlefield || !position.countries.contains(country)) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    const auto& nation = position.countries.at(country);

    int best_score = 0;
    int best_tile = -1;
    for (int tile_id : nation.territory_order) {
        const auto& tile = position.tiles.at(static_cast<std::size_t>(tile_id));
        if (!tile.construction || tile.construction->durability >= 70) continue;
        if (!can_repair_construction(position, country, tile_id)) continue;

        const auto& b = *tile.construction;
        const bool core = b.capital_id >= 0 || tile.objective == 1 || b.level >= 3;
        if (b.durability >= 30 && !core) continue;

        const auto cost = repair_construction_cost(b);
        if (b.durability >= 30) {
            const auto funds = sector_funds(position, country, site_sector(position, tile_id));
            if (funds.money < cost.money + 60) continue;
        }

        int friendly_str = 0;
        int hostile_str = 0;
        const int width = position.grid.width;
        const int tx = tile_id % width, ty = tile_id / width;
        std::vector<int> visited;
        visited.reserve(32);
        for (int row = std::max(0, ty - 2); row <= std::min(position.grid.height - 1, ty + 2); ++row) {
            for (int dc = -3; dc <= 3; ++dc) {
                const int raw_col = tx + dc;
                if (!position.grid.wrap_east_west && (raw_col < 0 || raw_col >= width)) continue;
                const int col = ((raw_col % width) + width) % width;
                const int nid = row * width + col;
                if (std::find(visited.begin(), visited.end(), nid) != visited.end()) continue;
                if (position.grid.distance(tile_id, nid) > 2) continue;
                visited.push_back(nid);
                if (position.city_industry && !is_tile_directly_visible(position, vis, nid)) continue;
                const auto& nt = position.tiles[static_cast<std::size_t>(nid)];
                if (!nt.unit || !nt.force_country()) continue;
                if (*nt.force_country() == country || countries_allied(position, country, *nt.force_country())) {
                    friendly_str += nt.unit->strength;
                } else if (countries_hostile(position, country, *nt.force_country())) {
                    hostile_str += nt.unit->strength;
                }
            }
        }
        if (b.durability >= 30 && friendly_str < hostile_str) continue;
        if (b.durability < 30 && hostile_str > friendly_str * 2 + 60) continue;

        int score = b.durability < 30 ? 140 : 85;
        if (b.capital_id >= 0) score += 40;
        if (tile.objective == 1) score += 35;
        score += b.level * 10 - b.durability / 3;
        if (score > best_score) {
            best_score = score;
            best_tile = tile_id;
        }
    }
    if (best_tile < 0) return {};
    return AiPlan{17, best_tile, best_tile, -1, AiPlanKind::repair};
}

std::optional<AiPlan> plan_ai_fieldworks(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                         int country, AiSearchBounds bounds, int round,
                                         std::span<const std::uint8_t> visible) {
    (void)bounds;
    if (!position.dynamic_battlefield || round < 2 || !position.countries.contains(country)) return {};
    const auto& nation = position.countries.at(country);
    if (nation.resources.money < 120 || nation.resources.industry < 70) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }

    int best_score = 21;
    std::optional<AiPlan> best;
    const int width = position.grid.width;

    for (int tile_id : nation.territory_order) {
        const auto& tile = position.tiles.at(static_cast<std::size_t>(tile_id));
        if (tile.construction || tile.installation || tile.terrain_id == 1 || !tile.unit || tile.fire > 0) continue;
        if (position.player_sector >= 0 && !commands_unit(position, country, tile_id)) continue;
        const auto& u = *tile.unit;
        if (u.fort_cooldown > 0 || u.attack_blocked) continue;
        if (definitions.armies.at(u.definition_index).category != ArmyCategory::infantry) continue;

        int adj_friendly_trenches = 0;
        int adj_friendly_city = 0;
        for (int nid : position.grid.neighbors(tile_id)) {
            if (nid < 0) continue;
            const auto& nt = position.tiles[static_cast<std::size_t>(nid)];
            if (is_trench_or_bunker(nt.installation) && nt.installation_durability >= 30 &&
                nt.country && (*nt.country == country || countries_allied(position, country, *nt.country))) {
                ++adj_friendly_trenches;
            }
            if (nt.construction && nt.country == country && (nt.construction->level >= 2 || nt.objective == 1)) {
                ++adj_friendly_city;
            }
        }

        int near_enemy = 0;
        int near_artillery = 0;
        int near_cavalry = 0;
        const int tx = tile_id % width, ty = tile_id / width;
        std::vector<int> visited;
        visited.reserve(64);
        for (int row = std::max(0, ty - 4); row <= std::min(position.grid.height - 1, ty + 4); ++row) {
            for (int dc = -5; dc <= 5; ++dc) {
                const int raw_col = tx + dc;
                if (!position.grid.wrap_east_west && (raw_col < 0 || raw_col >= width)) continue;
                const int col = ((raw_col % width) + width) % width;
                const int nid = row * width + col;
                if (std::find(visited.begin(), visited.end(), nid) != visited.end()) continue;
                const int d = position.grid.distance(tile_id, nid);
                if (d <= 0 || d > 4) continue;
                visited.push_back(nid);
                if (position.city_industry && !is_tile_directly_visible(position, vis, nid)) continue;
                const auto& nt = position.tiles[static_cast<std::size_t>(nid)];
                if (!nt.unit || !tile_hostile_to(position, country, nt)) continue;
                const auto cat = definitions.armies.at(nt.unit->definition_index).category;
                ++near_enemy;
                if (cat == ArmyCategory::artillery) ++near_artillery;
                else if (cat == ArmyCategory::cavalry && d <= 3) ++near_cavalry;
            }
        }
        if (near_enemy == 0) continue;

        const int choke = chokepoint_value(position, definitions, tile_id);
        const int score = 10 + adj_friendly_trenches * 14 + adj_friendly_city * 10 + std::min(3, near_enemy) * 3 +
                          std::min(2, near_artillery) * 6 + std::min(2, near_cavalry) * 5 + choke / 2;
        if (score <= best_score) continue;

        int card = 41; // trench default (connects 6-way line!)
        if (adj_friendly_trenches == 0 && near_cavalry > near_artillery && near_cavalry > 0) card = 42; // palisade
        else if (near_artillery > 0 && adj_friendly_trenches >= 1) card = 43; // gun-pit connects to trench line & shields artillery!

        if (!definitions.cards.contains(card)) {
            card = 41;
        }
        if (!can_play_card(position, definitions, country, card, tile_id)) continue;
        // Installations 41..43 on occupied tiles are charged to the unit's command.
        const bool check_payer = CandidateDecision::active(country) ||
                                 definitions.ai_ablation.operator_trial.field_payer(country);
        const auto sec = check_payer ? card_sector(position, card, tile_id) : site_sector(position, tile_id);
        const auto price = card_cost(definitions, card, &tile);
        const auto remain = balance_after_card(sector_funds(position, country, sec), card, price);
        if (remain.money < 55 || remain.industry < 25) continue;

        best_score = score;
        best = AiPlan{card, tile_id, tile_id, tile_id, AiPlanKind::card};
    }
    return best;
}

} // namespace ew4::rules
