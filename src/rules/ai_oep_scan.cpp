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

bool tile_in_bounds(const HexGrid& grid, AiSearchBounds bounds, int tile) noexcept {
    if (tile < 0 || tile >= grid.tile_count()) return false;
    const int x = tile % grid.width;
    const int y = tile / grid.width;
    return x >= bounds.left && x < bounds.right && y >= bounds.top && y < bounds.bottom;
}

bool has_adjacent_sea(const CombatSnapshot& board, int tile) noexcept {
    for (int nb : board.grid.neighbors(tile)) {
        if (nb >= 0 && board.tiles[static_cast<std::size_t>(nb)].active &&
            board.tiles[static_cast<std::size_t>(nb)].terrain_id == 1) {
            return true;
        }
    }
    return false;
}

int site_strategic_value(const CombatTileSnapshot& tile) noexcept {
    int val = 0;
    if (tile.objective == 1) {
        val = 240;
    } else if (tile.construction && tile.construction->capital_id >= 0) {
        val = 200;
    } else if (tile.construction) {
        const auto& b = *tile.construction;
        switch (b.type) {
        case 0: val = 105 + 18 * b.level; break;
        case 1:
        case 2: val = 95 + 15 * b.level; break;
        case 3: val = 110 + 16 * b.level; break;
        case 4: val = 28 + 6 * b.level; break;
        default: val = 45; break;
        }
    }
    return val;
}

int estimate_move_hex_radius(const CombatSnapshot& board, const CombatDefinitions& defs,
                             int tile, const CombatUnitSnapshot& unit) noexcept {
    if (unit.movement <= 0 || unit.morale == -3) return 0;
    const auto& army = defs.armies.at(unit.definition_index);
    const bool on_sea = board.tiles[static_cast<std::size_t>(tile)].terrain_id == 1;
    if (unit.transported && on_sea) return 2;
    if (army.category == ArmyCategory::navy) return std::clamp(unit.movement, 1, 8);
    const auto it = defs.terrain_movement.find(0);
    const int base_cost = (it != defs.terrain_movement.end() && it->second > 0) ? it->second : 2;
    return std::clamp((unit.movement + base_cost - 1) / base_cost, 1, 6);
}

int equipment_bonus_safe(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                         int function, std::optional<ArmyCategory> target) {
    if (!unit.commander) return 0;
    int sum = 0;
    for (const auto id : unit.commander->items) {
        if (id < 0) continue;
        const auto it = definitions.items.find(id);
        if (it == definitions.items.end() || it->second.function != function) continue;
        if (target && it->second.target_category != -1 &&
            it->second.target_category != static_cast<int>(*target)) {
            continue;
        }
        sum += it->second.value;
    }
    return sum;
}

bool unit_ignores_terrain(const CombatDefinitions& defs, const CombatUnitSnapshot& unit,
                          ArmyCategory category) {
    if (category == ArmyCategory::infantry) return commander_has_skill(defs, unit, 14);
    if (category == ArmyCategory::cavalry) return commander_has_skill(defs, unit, 9);
    if (category == ArmyCategory::artillery) return commander_has_skill(defs, unit, 5);
    return false;
}

int unit_max_movement_value(const CombatDefinitions& defs, const CombatUnitSnapshot& unit) {
    const int base = defs.armies.at(unit.definition_index).movement;
    if (base <= 0) return 0;
    return static_cast<int>(std::clamp<std::int64_t>(std::int64_t{base} + commander_movement_bonus(unit, defs),
                                                     0, std::numeric_limits<int>::max()));
}


BoardTacticalScan scan_board_tactically(const CombatSnapshot& position,
                                        const CombatDefinitions& definitions,
                                        int country,
                                        AiSearchBounds bounds,
                                        std::span<const std::uint8_t> vis,
                                        const TheaterBeliefState* belief) {
    BoardTacticalScan scan;
    const int w = position.grid.width;
    scan.visible_enemies.reserve(32);
    scan.hostile_sites.reserve(32);
    scan.own_sites.reserve(24);
    scan.epistemic_threats.reserve(16);

    auto inspect_visible_enemy = [&](int tid, const CombatTileSnapshot& tile, bool is_site) {
        if (!tile.unit || !tile_hostile_to(position, country, tile)) return;
        const auto& u = *tile.unit;
        const auto& army = definitions.armies.at(u.definition_index);
        const int mrad = std::max(1, estimate_move_hex_radius(position, definitions, tid, u));
        const bool coastal_site =
            is_site && (tile.terrain_id == 1 || has_adjacent_sea(position, tid));
        scan.visible_enemies.push_back({
            tid,
            army.category,
            u.strength,
            std::max(1, u.maximum_strength),
            army.minimum_range,
            army.maximum_range,
            mrad,
            is_site,
            coastal_site,
            u.objective == 1 || tile.objective == 1,
            u.commander.has_value()
        });
    };

    const std::int64_t area = static_cast<std::int64_t>(std::max(0, bounds.right - bounds.left)) *
                              static_cast<std::int64_t>(std::max(0, bounds.bottom - bounds.top));
    if (vis.empty() || area <= 4096) {
        for (int y = bounds.top; y < bounds.bottom; ++y) {
            for (int x = bounds.left; x < bounds.right; ++x) {
                const int tid = y * w + x;
                const auto& tile = position.tiles[static_cast<std::size_t>(tid)];
                if (!tile.active) continue;
                const bool directly_vis = is_tile_directly_visible(position, vis, tid);
                const bool known_owner = directly_vis || tile.terrain_id != 1 || tile.construction.has_value();
                if (!directly_vis && !tile.construction && tile.objective == 0) {
                    continue;
                }
                if (directly_vis && !tile.unit && !tile.construction && tile.objective == 0) {
                    continue;
                }
                const int sval = site_strategic_value(tile);
                const bool is_site = (sval >= 60);
                if (directly_vis) {
                    inspect_visible_enemy(tid, tile, is_site);
                }
                // Strictly fog-safe: never read open-sea `tile.country` without a port/construction when unobserved!
                if (is_site && known_owner && tile.country) {
                    if (countries_hostile(position, country, *tile.country)) {
                        const bool vis_occ = directly_vis && tile.unit.has_value();
                        const bool coastal_site =
                            tile.terrain_id == 1 || has_adjacent_sea(position, tid);
                        scan.hostile_sites.push_back({tid, sval, coastal_site, vis_occ});
                    } else if (*tile.country == country) {
                        scan.own_sites.push_back({tid, sval});
                    }
                }
            }
        }
    } else {
        // Large-map fast path: scan the compact L1-resident visibility mask for visible enemies,
        // and scan country territory_order indices for public strategic sites (avoids scanning
        // 11.9 MB of unseen empty tiles per unit tick while staying 100% fog-safe & deterministic).
        for (int y = bounds.top; y < bounds.bottom; ++y) {
            const int row_base = y * w;
            for (int x = bounds.left; x < bounds.right; ++x) {
                const int tid = row_base + x;
                if (static_cast<std::size_t>(tid) >= vis.size() || vis[static_cast<std::size_t>(tid)] == 0) {
                    continue;
                }
                const auto& tile = position.tiles[static_cast<std::size_t>(tid)];
                if (!tile.active || !tile.unit) continue;
                const int sval = site_strategic_value(tile);
                inspect_visible_enemy(tid, tile, sval >= 60);
            }
        }
        for (const auto& [cid, nation_state] : position.countries) {
            const bool is_own = (cid == country);
            const bool is_foe = !is_own && countries_hostile(position, country, cid);
            if (!is_own && !is_foe) continue;
            for (const int tid : nation_state.territory_order) {
                if (!tile_in_bounds(position.grid, bounds, tid)) continue;
                const auto& tile = position.tiles[static_cast<std::size_t>(tid)];
                if (!tile.active) continue;
                if (!tile.construction && tile.objective == 0) continue;
                const bool directly_vis = is_tile_directly_visible(position, vis, tid);
                // Strictly fog-safe: open-sea tiles without a port enter territory_order strictly via ship occupation.
                if (!directly_vis && tile.terrain_id == 1 && !tile.construction) continue;
                const int sval = site_strategic_value(tile);
                if (sval < 60) continue;
                if (is_foe) {
                    const bool vis_occ = directly_vis && tile.unit.has_value();
                    const bool coastal_site =
                        tile.terrain_id == 1 || has_adjacent_sea(position, tid);
                    scan.hostile_sites.push_back({tid, sval, coastal_site, vis_occ});
                } else {
                    scan.own_sites.push_back({tid, sval});
                }
            }
        }
        std::sort(scan.hostile_sites.begin(), scan.hostile_sites.end(),
                  [](const ScannedHostileSite& a, const ScannedHostileSite& b) { return a.tile < b.tile; });
        std::sort(scan.own_sites.begin(), scan.own_sites.end(),
                  [](const ScannedOwnSite& a, const ScannedOwnSite& b) { return a.tile < b.tile; });
    }

    // Collect epistemic threats strictly from `belief->tile_beliefs` (O(|beliefs|), deterministic sort).
    if (position.city_industry && belief != nullptr) {
        for (const auto& [tid, tb] : belief->tile_beliefs) {
            if (tb.presence_prob_permille < 350 || tb.expected_strength <= 0) continue;
            if (!tile_in_bounds(position.grid, bounds, tid)) continue;
            if (!position.tiles[static_cast<std::size_t>(tid)].active) continue;
            if (is_tile_directly_visible(position, vis, tid)) continue;
            const auto ev = query_epistemic_tile(position, definitions, country, vis, belief, tid);
            if (ev.has_hostile_unit && ev.presence_prob_permille >= 350) {
                scan.epistemic_threats.push_back({
                    tid, ev.min_range, ev.max_range, ev.presence_prob_permille, ev.strength
                });
            }
        }
        std::sort(scan.epistemic_threats.begin(), scan.epistemic_threats.end(),
                  [](const ScannedEpistemicThreat& a, const ScannedEpistemicThreat& b) {
                      return a.tile < b.tile;
                  });
    }

    // Preserve the pressure radius. Only a terrain prohibition can rule out
    // entry here. A second contact may be able to land under covering fire.
    for (auto& own : scan.own_sites) {
        const bool sea = position.tiles[static_cast<std::size_t>(own.tile)].terrain_id == 1;
        for (const auto& foe : scan.visible_enemies) {
            if (static_cast<std::int64_t>(position.grid.distance(own.tile, foe.tile)) >
                std::max<std::int64_t>(3, static_cast<std::int64_t>(foe.move_radius) + foe.max_range)) continue;
            if (terrain_entry(foe.category, sea) != TerrainEntry::blocked) {
                own.threat = SiteThreat::possible_entry;
                break;
            }
            own.threat = SiteThreat::pressure_only;
        }
        if (own.threat == SiteThreat::possible_entry) continue;
        // A belief can combine contacts. Do not assume a single category or
        // inspect the actual occupant of an unseen tile.
        for (const auto& ep : scan.epistemic_threats) {
            if (ep.prob_permille >= 450 && position.grid.distance(own.tile, ep.tile) <= 2) {
                own.threat = SiteThreat::possible_entry;
                break;
            }
        }
    }
    return scan;
}

// -----------------------------------------------------------------------------
// Stack-Allocated L1-Resident LocalClusterState Forward Simulator
// (ZERO heap allocations inside the inner evolutionary loop!)
// -----------------------------------------------------------------------------


std::vector<UnitTierClassification> classify_unit_tiers_with_scan(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    int country,
    AiSearchBounds bounds,
    const FrontOrder* order,
    std::span<const std::uint8_t> vis,
    const BoardTacticalScan& scan) {
    std::vector<UnitTierClassification> out;
    if (!position.countries.contains(country)) return out;

    const auto& nation = position.countries.at(country);
    out.reserve(32);

    struct UnitMeta {
        int tile = -1;
        ArmyCategory cat = ArmyCategory::infantry;
        bool transported = false;
        int move_rad = 0;
        int min_range = 1;
        int max_range = 1;
        bool wounded = false;
        bool on_choke_or_city = false;
    };
    std::vector<UnitMeta> metas;
    metas.reserve(32);

    auto inspect_own_unit = [&](int tid) {
        if (!tile_in_bounds(position.grid, bounds, tid)) return;
        const auto& cell = position.tiles[static_cast<std::size_t>(tid)];
        if (!cell.active || !cell.unit) return;
        if (!commands_unit(position, country, tid)) return;
        const auto& u = *cell.unit;
        const bool can_move = u.movement > 0 && u.morale != -3 &&
                              (u.behavior == 0 || u.behavior == 1 || u.behavior == 2);
        const bool can_attack = u.fort_cooldown <= 0 && !u.attack_blocked && u.morale != -3;
        if (!can_move && !can_attack) return;

        const auto& army = definitions.armies.at(u.definition_index);
        const int move_rad = can_move ? estimate_move_hex_radius(position, definitions, tid, u) : 0;
        const bool wounded = static_cast<int>(u.strength) * 100 <= static_cast<int>(u.maximum_strength) * 40;
        const bool maybe_garrison = cell.construction.has_value() || cell.objective == 1 ||
                                    u.behavior == 3 || u.commander.has_value();
        const bool g_res = maybe_garrison && reserve_ai_garrison(position, definitions, tid, order != nullptr, vis);

        int crit = 0;

        // 1. Direct visible combat contact & threat proximity.
        int min_foe_d = 99;
        for (const auto& foe : scan.visible_enemies) {
            const int d = position.grid.distance(tid, foe.tile);
            min_foe_d = std::min(min_foe_d, d);
            if (can_attack && d >= army.minimum_range && d <= army.maximum_range) {
                crit = std::max(crit, 72);
            } else if (can_move && can_attack &&
                       static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(move_rad) + army.maximum_range) {
                crit = std::max(crit, 62);
            } else if (static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(foe.move_radius) + foe.max_range) {
                crit = std::max(crit, d <= 2 ? 56 : (d == 3 ? 42 : 28));
            } else if (static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(move_rad) + army.maximum_range + 1 &&
                       (army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy)) {
                crit = std::max(crit, 54);
            } else if (d <= 4) {
                crit = std::max(crit, 26);
            }
        }

        // 2. Hostile cities / ports / objectives within tactical reach.
        for (const auto& hs : scan.hostile_sites) {
            const int d = position.grid.distance(tid, hs.tile);
            if (d <= move_rad + 1) {
                crit = std::max(crit, 64);
            } else if (static_cast<std::int64_t>(d) <= static_cast<std::int64_t>(move_rad) + army.maximum_range + 1 &&
                       (army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy)) {
                crit = std::max(crit, 58);
            } else if (d <= 4) {
                crit = std::max(crit, 34);
            }
        }

        // 3. Threatened own cities / ports / objectives.
        for (const auto& os : scan.own_sites) {
            if (!os.threatened()) continue;
            const int d = position.grid.distance(tid, os.tile);
            if (d <= 2) crit = std::max(crit, 58);
            else if (d <= 4) crit = std::max(crit, 30);
        }

        // 4. Wounded unit near combat (needs retreat / unblock / relief).
        if (wounded && min_foe_d <= 4) {
            crit = std::max(crit, 52);
        }

        // 5. High-confidence DBN epistemic contact nearby (strictly via belief).
        for (const auto& ep : scan.epistemic_threats) {
            if (ep.prob_permille >= 450 && position.grid.distance(tid, ep.tile) <= 3) {
                crit = std::max(crit, 24);
            }
        }

        // 6. Active FrontOrder proximity (only within immediate tactical zone <= 4).
        if (order && order->target >= 0 && order->target < position.grid.tile_count()) {
            const int dt = position.grid.distance(tid, order->target);
            if (position.city_industry && order->mission == FrontMission::restore_supply && dt <= move_rad) {
                crit = std::max(crit, 64);
            } else if (dt <= 3 && (min_foe_d <= 5 || !scan.hostile_sites.empty())) {
                crit = std::max(crit, 52);
            } else if (dt <= 4 && min_foe_d <= 6) {
                crit = std::max(crit, 28);
            }
        }

        const bool on_choke = cell.construction.has_value() ||
                              (crit >= 30 && chokepoint_value(position, definitions, tid) >= 8);
        out.push_back({tid, u.identity, crit, UnitAbstractionTier::routine, false, can_move, can_attack, g_res});
        metas.push_back({tid, army.category, u.transported, move_rad, army.minimum_range, army.maximum_range, wounded, on_choke});
    };

    // First pass: walk territory_order & guest_tiles directly (zero formation_tiles vector allocation!).
    for (int tid : nation.territory_order) {
        const auto& cell = position.tiles[static_cast<std::size_t>(tid)];
        if (cell.unit && !cell.guest_country) inspect_own_unit(tid);
    }
    for (int tid : position.guest_tiles) {
        if (position.tiles[static_cast<std::size_t>(tid)].guest_country == country) inspect_own_unit(tid);
    }

    // Second pass: Amphibious Escort + Transport Coupling (Hard Wound #2!) & Chokepoint Swap/Support Coupling.
    const std::size_t n_ready = out.size();
    for (std::size_t i = 0; i < n_ready; ++i) {
        const auto& mi = metas[i];
        const bool i_navy = (mi.cat == ArmyCategory::navy);
        const bool i_embarked = mi.transported && mi.cat != ArmyCategory::navy && mi.cat != ArmyCategory::fort;
        const bool i_coastal_staging = !mi.transported && mi.cat != ArmyCategory::navy &&
            mi.cat != ArmyCategory::fort && nation.transport_technology > 0 &&
            has_adjacent_sea(position, mi.tile);

        if (i_navy || i_embarked || i_coastal_staging) {
            bool near_coastal_target = false;
            for (const auto& hs : scan.hostile_sites) {
                if (hs.is_coastal && position.grid.distance(mi.tile, hs.tile) <= 6) {
                    near_coastal_target = true;
                    break;
                }
            }
            if (!near_coastal_target) {
                for (const auto& foe : scan.visible_enemies) {
                    if (foe.coastal_site && position.grid.distance(mi.tile, foe.tile) <= 6) {
                        near_coastal_target = true;
                        break;
                    }
                }
            }
            if (near_coastal_target) {
                for (std::size_t j = 0; j < n_ready; ++j) {
                    if (i == j) continue;
                    const auto& mj = metas[j];
                    const bool j_navy = (mj.cat == ArmyCategory::navy);
                    const bool j_embarked = mj.transported && mj.cat != ArmyCategory::navy && mj.cat != ArmyCategory::fort;
                    const bool j_coastal_staging = !mj.transported && mj.cat != ArmyCategory::navy &&
                        mj.cat != ArmyCategory::fort && nation.transport_technology > 0 &&
                        has_adjacent_sea(position, mj.tile);
                    const bool pair_ok = (i_navy && (j_embarked || j_coastal_staging)) ||
                                         ((i_embarked || i_coastal_staging) && j_navy);
                    if (pair_ok && position.grid.distance(mi.tile, mj.tile) <= 5) {
                        out[i].amphibious_coupled = true;
                        out[j].amphibious_coupled = true;
                        out[i].criticality = std::max(out[i].criticality, 68);
                        out[j].criticality = std::max(out[j].criticality, 68);
                    }
                }
            }
        }
        // Expedition assignment from FrontOrder also couples escort & transport.
        if (order && out[i].identity != 0 &&
            (out[i].identity == order->expedition_ship || out[i].identity == order->expedition_transport) &&
            order->target >= 0 && position.grid.distance(mi.tile, order->target) <= 8) {
            out[i].amphibious_coupled = true;
            out[i].criticality = std::max(out[i].criticality, 64);
        }
    }

    // Chokepoint swap / adjacent helper propagation from Pivotal units.
    std::vector<int> boosted_crit(n_ready, 0);
    for (std::size_t i = 0; i < n_ready; ++i) boosted_crit[i] = out[i].criticality;
    for (std::size_t i = 0; i < n_ready; ++i) {
        if (out[i].criticality < 50) continue;
        for (std::size_t j = 0; j < n_ready; ++j) {
            if (i == j) continue;
            const int d = position.grid.distance(metas[i].tile, metas[j].tile);
            if (d == 1 && (metas[i].wounded || metas[i].on_choke_or_city || metas[j].wounded || metas[j].on_choke_or_city)) {
                // Adjacent chokepoint swap / unblock pair -> both Pivotal!
                boosted_crit[j] = std::max(boosted_crit[j], 56);
            } else if (d <= 2 && boosted_crit[j] < 32) {
                // Close helper near Pivotal combatant -> Active helper!
                bool near_fight = false;
                for (const auto& foe : scan.visible_enemies) {
                    if (static_cast<std::int64_t>(position.grid.distance(metas[j].tile, foe.tile)) <=
                        static_cast<std::int64_t>(metas[j].move_rad) + metas[j].max_range + 2) {
                        near_fight = true;
                        break;
                    }
                }
                if (near_fight) boosted_crit[j] = std::max(boosted_crit[j], 32);
            }
        }
    }

    const bool asym_disabled = definitions.ai_ablation.asymmetric_abstraction_disabled(country);
    for (std::size_t i = 0; i < n_ready; ++i) {
        out[i].criticality = boosted_crit[i];
        if (asym_disabled) {
            out[i].tier = UnitAbstractionTier::pivotal;
        } else if (out[i].criticality >= 50) {
            out[i].tier = UnitAbstractionTier::pivotal;
        } else if (out[i].criticality >= 20) {
            out[i].tier = UnitAbstractionTier::active;
        } else {
            out[i].tier = UnitAbstractionTier::routine;
        }
    }

    return out;
}

} // namespace ew4::rules::oep_detail

namespace ew4::rules {
using namespace oep_detail;

std::vector<UnitTierClassification> classify_unit_tiers(
    const CombatSnapshot& position,
    const CombatDefinitions& definitions,
    int country,
    AiSearchBounds bounds,
    const FrontOrder* order,
    std::span<const std::uint8_t> visible,
    const TheaterBeliefState* belief) {
    if (!position.countries.contains(country)) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    const auto scan = scan_board_tactically(position, definitions, country, bounds, vis, belief);
    return classify_unit_tiers_with_scan(position, definitions, country, bounds, order, vis, scan);
}

// -----------------------------------------------------------------------------
// Papers #4, #5, #6 Unified Entry Point: plan_oep_tactical_action
// -----------------------------------------------------------------------------

} // namespace ew4::rules
