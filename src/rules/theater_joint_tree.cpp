#include "rules/theater_joint_tree.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/movement.hpp"
#include "rules/theater_diplomacy.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace ew4::rules {
namespace {

// Joint coordination method basis (D022 / V3.2 §4):
// - Disjoint theater state partitioning [P01, pp.1-2]
// - Portfolio COA generation across orthogonal strategic choices [P04, pp.2-4]
// - Choice-point lookahead without modifying rule RNG [P03, pp.2-4]
// - Action-Reaction-Counteraction & scaled COFM ratios (2.5:1 / 3:1) [P13, PDF pp.38-43, 48]

struct ReserveUnit {
    int tile = -1;
    std::uint64_t identity = 0;
    int home_sector = -1;
    ArmyCategory category = ArmyCategory::infantry;
    int strength = 0;
    int movement = 0;
    bool commander_attached = false;
    int score_weight = 0;
};

struct SectorData {
    TheaterSummary summary{};
    int best_defend_city = -1;
    int defend_value = 0;
    int max_city_threat = 0;
    int allied_nearby_strength = 0;
    int best_attack_target = -1;
    int attack_value = 0;
    int isolated_units = 0;
    bool has_interrupted_link = false;
    bool has_land_force = false;
    bool has_naval_force = false;
    bool national_shortage = false;
};

int resolve_unit_sector(const CombatSnapshot& board, int tile, const CombatUnitSnapshot& unit) {
    return unit.command_sector >= 0 ? unit.command_sector : site_sector(board, tile);
}

int site_importance(const CombatTileSnapshot& tile) {
    int value = 0;
    if (tile.construction) {
        value += 12 + 8 * tile.construction->level;
        if (tile.construction->capital_id >= 0) value += 45;
        if (tile.construction->type == 0) value += 16;
        else if (tile.construction->type == 3) value += 12;
    }
    if (tile.objective == 1) value += 60;
    return value;
}

class ReachabilityCache {
  public:
    ReachabilityCache(const CombatSnapshot& board, const CombatDefinitions& defs, int country, int max_turns)
        : board_(board), defs_(defs), country_(country), max_turns_(std::max(1, max_turns)) {}

    bool can_reach(int source_tile, int target_tile, std::size_t definition_index) {
        if (source_tile < 0 || target_tile < 0 || target_tile >= board_.grid.tile_count()) return false;
        const auto key = std::pair{source_tile, target_tile};
        if (const auto found = cache_.find(key); found != cache_.end()) return found->second;
        const int movement = std::max(1, defs_.armies.at(definition_index).movement);
        const int budget = max_turns_ * movement;
        if (board_.grid.distance(source_tile, target_tile) > budget) {
            cache_.emplace(key, false);
            return false;
        }
        if (source_tile == target_tile) {
            cache_.emplace(key, true);
            return true;
        }
        const auto search = query_movement(board_, defs_, source_tile, {country_, true, budget});
        bool reachable = !search.path_to(target_tile).empty();
        if (!reachable) {
            for (int neighbor : board_.grid.neighbors(target_tile)) {
                if (neighbor >= 0 && board_.tiles[neighbor].active && !search.path_to(neighbor).empty()) {
                    reachable = true;
                    break;
                }
            }
        }
        cache_.emplace(key, reachable);
        return reachable;
    }

  private:
    const CombatSnapshot& board_;
    const CombatDefinitions& defs_;
    int country_;
    int max_turns_;
    std::map<std::pair<int, int>, bool> cache_;
};

std::map<std::uint64_t, ReserveUnit> index_reserves(const std::vector<ReserveUnit>& pool) {
    std::map<std::uint64_t, ReserveUnit> by_id;
    for (const auto& entry : pool) by_id.emplace(entry.identity, entry);
    return by_id;
}

std::vector<ReserveUnit> collect_reserve_pool(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                              const std::map<int, TheaterDirective>& prior_directives) {
    const auto& nation = board.countries.at(country);
    const bool protect_human_sector = !nation.ai_controlled && board.player_sector >= 0;
    std::set<std::uint64_t> previously_assigned;
    for (const auto& [sector, directive] : prior_directives) {
        (void)sector;
        for (const auto id : directive.assigned_reserves) previously_assigned.insert(id);
    }

    std::vector<int> enemy_tiles;
    for (const auto& [other_id, other] : board.countries) {
        if (!countries_hostile(board, country, other_id)) continue;
        for (int tile : other.territory_order) {
            const auto& cell = board.tiles[tile];
            if (!cell.unit) continue;
            const auto cat = defs.armies.at(cell.unit->definition_index).category;
            if (cat != ArmyCategory::fort) enemy_tiles.push_back(tile);
        }
    }

    std::vector<ReserveUnit> pool;
    for (int tile : nation.territory_order) {
        const auto& cell = board.tiles[tile];
        if (!cell.unit) continue;
        const auto& unit = *cell.unit;
        if (unit.identity == 0) continue;
        const auto& army = defs.armies.at(unit.definition_index);
        if (army.category == ArmyCategory::fort) continue;
        const int unit_sector = resolve_unit_sector(board, tile, unit);
        if (protect_human_sector && unit_sector == board.player_sector) continue;

        // Protect a wounded fortress-holder currently pinned under immediate siege unless already designated reserve.
        const bool was_reserve = previously_assigned.contains(unit.identity);
        if (!was_reserve && std::int64_t{unit.strength} * 3 < unit.maximum_strength) continue;
        if (!was_reserve && cell.construction && cell.construction->type == 0) {
            bool close_enemy = false;
            for (int foe : enemy_tiles) {
                if (board.grid.distance(tile, foe) <= 2) {
                    close_enemy = true;
                    break;
                }
            }
            if (close_enemy && (cell.objective == 1 || cell.construction->capital_id >= 0)) continue;
        }
        const int weight = unit.strength / 4 + army.movement * 4 + (unit.commander ? 18 : 0);
        pool.push_back(ReserveUnit{tile, unit.identity, unit_sector, army.category, unit.strength, army.movement,
                                   unit.commander.has_value(), weight});
    }
    std::sort(pool.begin(), pool.end(), [](const ReserveUnit& a, const ReserveUnit& b) {
        return std::tie(b.score_weight, a.identity) < std::tie(a.score_weight, b.identity);
    });
    return pool;
}

std::vector<SectorData> build_sector_summaries(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const std::vector<ReserveUnit>& reserve_pool) {
    const int sector_count = static_cast<int>(battle.command_centers.size());
    const auto& nation = board.countries.at(country);
    const int upkeep = country_food_consumption(board, defs, country);
    const bool shortage =
        nation.morale_pressure > 0 || nation.resources.food + country_income(board, defs, country).food < upkeep;

    std::vector<SectorData> sectors(static_cast<std::size_t>(sector_count));
    for (int s = 0; s < sector_count; ++s) {
        sectors[s].summary.sector = s;
        sectors[s].summary.local_funds = sector_funds(board, country, s);
        sectors[s].summary.player_owned =
            !nation.ai_controlled && board.player_sector == s;
        sectors[s].national_shortage = shortage;
    }

    struct EnemyForce {
        int tile = -1;
        int sector = -1;
        int strength = 0;
        ArmyCategory category = ArmyCategory::infantry;
    };
    struct AlliedForce {
        int tile = -1;
        int strength = 0;
    };
    struct FriendlyCity {
        int tile = -1;
        int sector = -1;
        int value = 0;
        int nearby_enemy = 0;
    };
    struct HostileTarget {
        int tile = -1;
        int sector = -1;
        int value = 0;
    };

    std::vector<EnemyForce> enemies;
    std::vector<AlliedForce> allies;
    std::vector<FriendlyCity> own_cities;
    std::vector<HostileTarget> hostile_targets;
    std::vector<int> player_unit_tiles;

    for (const auto& [id, other] : board.countries) {
        const bool is_self = (id == country);
        const bool is_ally = !is_self && countries_allied(board, country, id);
        if (!is_self && !is_ally && !countries_hostile(board, country, id)) continue;
        for (int tile : other.territory_order) {
            const auto& cell = board.tiles[tile];
            const int geo_sector = site_sector(board, tile);
            if (is_self) {
                if (cell.unit) {
                    const int s = resolve_unit_sector(board, tile, *cell.unit);
                    const auto cat = defs.armies.at(cell.unit->definition_index).category;
                    if (cat != ArmyCategory::fort) {
                        allies.push_back(AlliedForce{tile, cell.unit->strength});
                    }
                    if (s >= 0 && s < sector_count) {
                        auto& sec = sectors[s];
                        ++sec.summary.own_units;
                        sec.summary.own_strength += cell.unit->strength;
                        if (cell.unit->turns_isolated > 0) ++sec.isolated_units;
                        if (cat == ArmyCategory::navy || cell.unit->transported) sec.has_naval_force = true;
                        if (cat != ArmyCategory::navy && cat != ArmyCategory::fort) sec.has_land_force = true;
                        if (sec.summary.player_owned) player_unit_tiles.push_back(tile);
                    }
                }
                if (cell.construction && cell.construction->type != 4 && geo_sector >= 0 && geo_sector < sector_count) {
                    const int imp = site_importance(cell);
                    auto& sec = sectors[geo_sector];
                    if (imp > sec.defend_value) {
                        sec.defend_value = imp;
                        sec.summary.key_city = tile;
                    }
                    own_cities.push_back(FriendlyCity{tile, geo_sector, imp, 0});
                }
            } else if (is_ally) {
                if (cell.unit) {
                    const auto cat = defs.armies.at(cell.unit->definition_index).category;
                    if (cat != ArmyCategory::fort) {
                        allies.push_back(AlliedForce{tile, cell.unit->strength});
                    }
                }
            } else {
                if (cell.unit) {
                    const auto cat = defs.armies.at(cell.unit->definition_index).category;
                    enemies.push_back(EnemyForce{tile, geo_sector, cell.unit->strength, cat});
                    if (geo_sector >= 0 && geo_sector < sector_count) {
                        auto& sec = sectors[geo_sector];
                        ++sec.summary.enemy_units;
                        sec.summary.enemy_threat += cell.unit->strength;
                    }
                }
                if (cell.construction && (cell.construction->type != 4 || shortage) && geo_sector >= 0 &&
                    geo_sector < sector_count) {
                    hostile_targets.push_back(HostileTarget{tile, geo_sector, site_importance(cell)});
                } else if (!cell.construction && cell.unit && geo_sector >= 0 && geo_sector < sector_count &&
                           (battle.victory_mode != 0 || cell.terrain_id == 1)) {
                    hostile_targets.push_back(HostileTarget{tile, geo_sector, cell.terrain_id == 1 ? 24 : 28});
                }
            }
        }
    }

    for (const auto& cargo : board.consignments) {
        if (cargo.country != country) continue;
        const int link = interrupted_link(board, cargo);
        if (link >= 0) {
            const int s = site_sector(board, link);
            if (s >= 0 && s < sector_count) sectors[s].has_interrupted_link = true;
        }
    }

    // Track genuine local enemy pressure around friendly cities (matching local distance<=3
    // and weighing allied coalition units nearby so strongly screened allies stay on offense).
    for (auto& city : own_cities) {
        int threat = 0;
        int foes_within_3 = 0;
        int foes_adjacent = 0;
        for (const auto& foe : enemies) {
            if (foe.category == ArmyCategory::fort) continue;
            const int d = board.grid.distance(foe.tile, city.tile);
            if (d <= 3) {
                ++foes_within_3;
                if (d <= 1) ++foes_adjacent;
                threat += foe.strength / std::max(1, d);
            }
        }
        int allied_local_strength = 0;
        for (const auto& ally : allies) {
            if (board.grid.distance(ally.tile, city.tile) <= 5) {
                allied_local_strength += ally.strength;
            }
        }
        const auto& tile_cell = board.tiles[city.tile];
        const bool is_prior_target = [&]() {
            const auto prev = nation.theater_directives.find(city.sector);
            return prev != nation.theater_directives.end() && prev->second.target == city.tile &&
                   (prev->second.mission == FrontMission::advance || prev->second.mission == FrontMission::defend);
        }();
        const bool strategic_city =
            (tile_cell.construction && tile_cell.construction->capital_id >= 0) ||
            tile_cell.objective == 1 || own_cities.size() == 1 || is_prior_target;
        const bool city_garrisoned = tile_cell.unit.has_value();
        const bool ratio_threatened =
            strategic_city && foes_within_3 > 0 &&
            ((foes_adjacent > 0 && !city_garrisoned) || threat * 2 >= std::max(1, allied_local_strength));
        city.nearby_enemy = ratio_threatened ? threat : 0;
        if (ratio_threatened) {
            auto& sec = sectors[city.sector];
            sec.max_city_threat = std::max(sec.max_city_threat, threat);
            sec.allied_nearby_strength = std::max(sec.allied_nearby_strength, allied_local_strength);
            const int weighted = city.value + std::min(120, threat / 2);
            if (sec.best_defend_city < 0 || weighted > sec.defend_value) {
                sec.defend_value = weighted;
                sec.best_defend_city = city.tile;
            }
        }
    }

    for (auto& sec : sectors) {
        const int s = sec.summary.sector;
        if (sec.summary.player_owned) {
            int closest_enemy = 99;
            for (int pt : player_unit_tiles) {
                for (const auto& foe : enemies) {
                    closest_enemy = std::min(closest_enemy, board.grid.distance(pt, foe.tile));
                }
            }
            if (closest_enemy <= 6) {
                sec.summary.player_advance_pressure = (7 - closest_enemy) * 12;
            }
        }
        int best_target_score = std::numeric_limits<int>::min();
        for (const auto& tgt : hostile_targets) {
            const auto& tcell = board.tiles[tgt.tile];
            const bool is_sea_target = tcell.terrain_id == 1;
            if (is_sea_target && !sec.has_naval_force) continue;
            if (!is_sea_target && !sec.has_land_force) continue;
            int min_d = 40;
            for (int tile : nation.territory_order) {
                const auto& u = board.tiles[tile].unit;
                if (!u || resolve_unit_sector(board, tile, *u) != s) continue;
                const auto cat = defs.armies.at(u->definition_index).category;
                const bool can_occupy = cat != ArmyCategory::fort &&
                                        (is_sea_target ? (cat == ArmyCategory::navy || u->transported)
                                                       : cat != ArmyCategory::navy);
                if (can_occupy) min_d = std::min(min_d, board.grid.distance(tile, tgt.tile));
            }
            if (min_d == 40) continue;
            if (tgt.sector != s && board.grid.distance(tgt.tile, battle.command_centers[s]) > 18 && min_d > 10) continue;
            int local_allies = 0;
            for (const auto& ally : allies) {
                if (board.grid.distance(ally.tile, tgt.tile) <= 6) ++local_allies;
            }
            int local_foes = 0;
            for (const auto& foe : enemies) {
                if (board.grid.distance(foe.tile, tgt.tile) <= 3) ++local_foes;
            }
            int score = 12 * std::min(local_allies, 6) - 5 * std::min(min_d, 40) - 7 * std::min(local_foes, 6);
            if (tcell.construction) {
                score += 4 * tcell.construction->level;
                if (tcell.construction->capital_id >= 0) score += 36;
            } else if (tcell.unit && min_d <= 12) {
                score += 42;
            }
            if (tcell.objective == 1) score += 75;
            if (is_sea_target && min_d <= 2 && tcell.unit.has_value()) {
                score += (min_d <= 1 ? 50 : 28);
            }
            if (score > best_target_score) {
                best_target_score = score;
                sec.best_attack_target = tgt.tile;
                sec.attack_value = tgt.value;
            }
        }

        if (sec.summary.own_units > 0) {
            sec.summary.supply_health = std::max(10, 100 - (sec.isolated_units * 80) / sec.summary.own_units);
        }

        // Minimum reserve arrival turns toward this sector's primary focus tile.
        const int anchor = sec.best_defend_city >= 0 ? sec.best_defend_city : sec.best_attack_target;
        if (anchor >= 0) {
            int min_turns = 99;
            for (const auto& res : reserve_pool) {
                const int move = std::max(1, res.movement);
                const int d = board.grid.distance(res.tile, anchor);
                const int t = (d + move - 1) / move;
                min_turns = std::min(min_turns, t);
            }
            sec.summary.min_arrival_turns = min_turns;
        }

        const bool endangered =
            sec.best_defend_city >= 0 && sec.max_city_threat > 0 &&
            (sec.max_city_threat * 2 >= std::max(1, sec.summary.own_strength + sec.allied_nearby_strength / 3) ||
             (board.tiles[sec.best_defend_city].construction &&
              (board.tiles[sec.best_defend_city].construction->capital_id >= 0 ||
               board.tiles[sec.best_defend_city].objective == 1) &&
              sec.max_city_threat * 3 >= std::max(1, sec.summary.own_strength)));

        if (sec.has_interrupted_link && sec.summary.own_units > 0) {
            sec.summary.suggested_mission = FrontMission::restore_supply;
            sec.summary.target_tile = sec.best_defend_city >= 0 ? sec.best_defend_city : battle.command_centers[s];
        } else if (endangered || (sec.summary.own_units == 0 && sec.best_defend_city >= 0)) {
            sec.summary.suggested_mission = FrontMission::defend;
            sec.summary.target_tile = sec.best_defend_city;
        } else if (shortage && sec.best_attack_target < 0 && sec.best_defend_city >= 0) {
            sec.summary.suggested_mission = FrontMission::regroup;
            sec.summary.target_tile = sec.best_defend_city;
        } else if (sec.best_attack_target >= 0) {
            sec.summary.suggested_mission = FrontMission::advance;
            sec.summary.target_tile = sec.best_attack_target;
        } else {
            sec.summary.suggested_mission = FrontMission::defend;
            sec.summary.target_tile = sec.summary.key_city >= 0 ? sec.summary.key_city : -1;
        }

        int urgency = 0;
        if (sec.summary.own_units > 0 || sec.summary.enemy_units > 0 || sec.summary.key_city >= 0) {
            urgency += std::min(90, sec.summary.enemy_threat / 8);
            if (endangered) urgency += 65 + sec.defend_value / 2;
            if (sec.summary.suggested_mission == FrontMission::advance) urgency += sec.attack_value / 2;
            if (sec.has_interrupted_link) urgency += 35;
            if (sec.summary.own_units > sec.summary.enemy_units) urgency += 15;
            urgency += sec.summary.player_advance_pressure;
        }
        sec.summary.urgency = urgency;
    }

    // Keep only sectors where the nation actually holds forces, sites, supply links, or player authority.
    std::vector<SectorData> active;
    for (auto& sec : sectors) {
        if (sec.summary.own_units > 0 || sec.summary.key_city >= 0 || sec.has_interrupted_link ||
            sec.summary.player_owned) {
            active.push_back(std::move(sec));
        }
    }
    return active;
}

void validate_candidate_feasibility(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                    const std::map<std::uint64_t, ReserveUnit>& by_id,
                                    ReachabilityCache& reach_cache, const JointSearchConfig& config,
                                    JointCandidate& cand) {
    const auto& nation = board.countries.at(country);
    const bool protect_human = !nation.ai_controlled && board.player_sector >= 0;
    std::set<std::uint64_t> used_reserves;
    ResourceAmounts floor_sum{};
    for (const auto& dir : cand.directives) {
        if (protect_human && dir.sector == board.player_sector && !dir.assigned_reserves.empty()) {
            cand.feasible = false;
            cand.infeasibility_reason = "player_sector_reserve_violation";
            return;
        }
        if (dir.budget_floor.money < 0 || dir.budget_floor.industry < 0) {
            cand.feasible = false;
            cand.infeasibility_reason = "negative_budget_floor";
            return;
        }
        floor_sum.money += dir.budget_floor.money;
        floor_sum.industry += dir.budget_floor.industry;
        for (const auto id : dir.assigned_reserves) {
            if (!used_reserves.insert(id).second) {
                cand.feasible = false;
                cand.infeasibility_reason = "duplicate_reserve_identity";
                return;
            }
            const auto found = by_id.find(id);
            if (found == by_id.end()) {
                cand.feasible = false;
                cand.infeasibility_reason = "missing_or_ineligible_reserve";
                return;
            }
            if (protect_human && found->second.home_sector == board.player_sector) {
                cand.feasible = false;
                cand.infeasibility_reason = "player_unit_usurpation";
                return;
            }
            if (dir.target >= 0 &&
                !reach_cache.can_reach(found->second.tile, dir.target, board.tiles[found->second.tile].unit->definition_index)) {
                cand.feasible = false;
                cand.infeasibility_reason = "unreachable_reserve";
                return;
            }
        }
        if (dir.mission == FrontMission::advance && dir.target < 0) {
            cand.feasible = false;
            cand.infeasibility_reason = "missing_advance_target";
            return;
        }
        (void)defs;
        (void)config;
    }
    if (floor_sum.money > nation.resources.money || floor_sum.industry > nation.resources.industry) {
        cand.feasible = false;
        cand.infeasibility_reason = "budget_floor_exceeds_national_holdings";
    }
}

void score_candidate_with_adversarial_lookahead(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                                const std::vector<SectorData>& active_sectors,
                                                const std::map<std::uint64_t, ReserveUnit>& by_id,
                                                const JointSearchConfig& config, int& nodes_evaluated,
                                                JointCandidate& cand) {
    if (!cand.feasible) {
        cand.total_score = std::numeric_limits<int>::min() / 2;
        return;
    }
    const auto& nation = board.countries.at(country);
    std::map<int, const SectorData*> sector_lookup;
    for (const auto& s : active_sectors) sector_lookup.emplace(s.summary.sector, &s);

    int base = 0;
    int switch_pen = 0;
    std::vector<OpponentResponse> responses;
    std::vector<std::string> commander_notes;
    cand.doctrine_tag = opening_doctrine_name(nation.opening_doctrine);

    // Bonus when AI sister theater actively aligns with or relieves pressure around a live player theater.
    int player_pressure_total = 0;
    for (const auto& s : active_sectors) {
        if (s.summary.player_owned) player_pressure_total += s.summary.player_advance_pressure;
    }

    for (const auto& dir : cand.directives) {
        ++nodes_evaluated;
        const auto found = sector_lookup.find(dir.sector);
        if (found == sector_lookup.end()) continue;
        const auto& sec = *found->second;

        int reserve_strength = 0;
        for (const auto id : dir.assigned_reserves) {
            if (const auto res = by_id.find(id); res != by_id.end()) {
                reserve_strength += res->second.strength;
            }
        }
        const int combined = sec.summary.own_strength + reserve_strength;
        const int foe = std::max(1, sec.summary.enemy_threat);
        const bool has_target = dir.target >= 0 && dir.target < board.grid.tile_count();
        const int target_imp = has_target ? site_importance(board.tiles[dir.target]) : 20;

        // Scaled COFM evaluation [P13, PDF p.48]:
        // advancing requires ~2.5:1 hasty / 3:1 prepared advantage; defense holds at >= 1:2.5..1:3.
        if (dir.mission == FrontMission::advance) {
            base += target_imp + std::min(80, reserve_strength / 6) + dir.priority / 2;
            if (combined * 2 >= foe * 5) base += 45;
            else if (combined * 2 >= foe * 3) base += 24;
            else if (combined < foe) base -= 32;
            if (sec.best_defend_city < 0 && sec.summary.suggested_mission == FrontMission::advance) base += 22;
            if (player_pressure_total > 0 && reserve_strength > 0) base += std::min(30, player_pressure_total / 2);
        } else if (dir.mission == FrontMission::defend) {
            const bool actively_threatened = sec.best_defend_city >= 0 || sec.summary.enemy_threat > 0;
            if (actively_threatened) {
                base += (sec.defend_value > 0 ? sec.defend_value : target_imp) / 2 + std::min(75, reserve_strength / 5);
                if (combined * 5 >= foe * 2) base += 32;
                else base -= 40;
            } else {
                base += std::min(24, (sec.defend_value > 0 ? sec.defend_value : target_imp) / 4);
            }
        } else if (dir.mission == FrontMission::restore_supply) {
            base += (sec.has_interrupted_link ? 55 : 20) + std::min(40, reserve_strength / 6);
        } else {
            const bool needs_regroup = sec.summary.supply_health < 75 || sec.isolated_units > 0 || sec.national_shortage;
            base += needs_regroup ? std::min(55, sec.summary.supply_health / 2 + reserve_strength / 8) : 12;
        }
        base += std::min(25, sec.summary.supply_health / 4);

        // Apply opening doctrine and persistent strategic-sector bias strictly on feasible candidates.
        if (dir.sector == nation.strategic_bias_sector && dir.mission == FrontMission::advance) {
            base += 10;
        }
        switch (nation.opening_doctrine) {
        case OpeningDoctrine::balanced:
            break;
        case OpeningDoctrine::continental_push:
            if (dir.mission == FrontMission::advance) base += 14;
            else if (dir.mission == FrontMission::defend) base -= 4;
            break;
        case OpeningDoctrine::defensive_depth:
            if (dir.mission == FrontMission::defend) base += 12;
            else if (dir.mission == FrontMission::regroup) base += 8;
            else if (dir.mission == FrontMission::advance && combined * 2 < foe * 5) base -= 6;
            break;
        case OpeningDoctrine::maritime_flank: {
            const bool naval_axis = sec.has_naval_force || (has_target && board.tiles[dir.target].terrain_id == 1);
            if (naval_axis) base += 14;
            if (naval_axis && dir.mission == FrontMission::advance) base += 6;
            break;
        }
        case OpeningDoctrine::coalition_support:
            if (player_pressure_total > 0 || reserve_strength > 0) base += 10;
            if (dir.mission == FrontMission::restore_supply || dir.mission == FrontMission::defend) base += 8;
            break;
        }

        // Hysteresis penalty for flipping valid existing commitments.
        int dir_switch_pen = 0;
        if (const auto prev = nation.theater_directives.find(dir.sector); prev != nation.theater_directives.end()) {
            const auto& old = prev->second;
            if (old.target >= 0 && (old.mission != dir.mission || old.target != dir.target)) {
                dir_switch_pen += config.switch_hysteresis_base;
            }
            for (const auto old_id : old.assigned_reserves) {
                if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), old_id) ==
                    dir.assigned_reserves.end()) {
                    dir_switch_pen += config.switch_hysteresis_base / 2;
                }
            }
        }

        // Integrate 5 separate, attributable, non-merged commander influences for this theater sector.
        const auto syn = evaluate_sector_commander_synergy(board, defs, country, dir.sector);
        if (syn.lead_commander_id >= 0) {
            commander_notes.push_back("s" + std::to_string(dir.sector) + ":" + syn.attribution_summary);
            const bool committed_reserve = !dir.assigned_reserves.empty();
            if (dir.mission == FrontMission::advance) {
                base += static_cast<int>(syn.traits.risk_appetite) * 5;
                if (committed_reserve) base += static_cast<int>(syn.traits.concentration_bias) * 5;
                base += syn.command_alignment / 2;
            } else {
                base += static_cast<int>(syn.traits.retreat_threshold) * 4 -
                        static_cast<int>(syn.traits.risk_appetite) * 3;
                base -= syn.command_alignment / 3;
            }
            base += committed_reserve ? -static_cast<int>(syn.traits.reserve_threshold) * 3
                                      : static_cast<int>(syn.traits.reserve_threshold) * 2;
            base += committed_reserve ? (syn.nobility_weight / 2) : (syn.nobility_weight / 4);
            base += (dir.mission == FrontMission::defend ? syn.experience_stability / 2
                                                         : syn.experience_stability / 4);
            base += (dir.priority >= 60 || committed_reserve) ? (syn.merit_recognition / 2)
                                                              : (syn.merit_recognition / 4);
            dir_switch_pen = std::max(0, dir_switch_pen - syn.experience_stability / 2);
        }
        switch_pen += dir_switch_pen;

        // Generate feasible opponent responses (Reaction phase).
        if (sec.summary.enemy_threat > 0) {
            if (combined < foe) {
                responses.push_back(OpponentResponse{
                    dir.sector, std::min(140, (foe - combined) / 4 + target_imp / 2), dir.target, "counterattack"});
            }
            if (dir.mission == FrontMission::advance && sec.summary.supply_health < 75) {
                responses.push_back(OpponentResponse{
                    dir.sector, std::min(110, 35 + foe / 6 + (80 - sec.summary.supply_health) / 2),
                    sec.summary.key_city, "cut_supply"});
            }
            if (dir.mission == FrontMission::advance && combined * 2 < foe * 5) {
                responses.push_back(OpponentResponse{
                    dir.sector, std::min(105, 30 + target_imp / 3), dir.target, "reinforce_defense"});
            }
        }
    }

    std::sort(responses.begin(), responses.end(), [](const OpponentResponse& a, const OpponentResponse& b) {
        return std::tie(b.estimated_pressure, a.target_sector) < std::tie(a.estimated_pressure, b.target_sector);
    });
    if (static_cast<int>(responses.size()) > config.max_adversary_responses) {
        responses.resize(static_cast<std::size_t>(config.max_adversary_responses));
    }

    int adv_pen = 0;
    int mitigation = 0;
    std::vector<int> mitigation_sectors;
    for (const auto& resp : responses) {
        ++nodes_evaluated;
        if (nodes_evaluated > config.max_node_budget) break;
        adv_pen = std::max(adv_pen, resp.estimated_pressure);
        for (const auto& dir : cand.directives) {
            if (dir.sector == resp.target_sector &&
                (dir.mission == FrontMission::defend || dir.mission == FrontMission::regroup ||
                 !dir.assigned_reserves.empty())) {
                mitigation += std::min(resp.estimated_pressure,
                                       22 + static_cast<int>(dir.assigned_reserves.size()) * 16);
                if (std::find(mitigation_sectors.begin(), mitigation_sectors.end(), dir.sector) ==
                    mitigation_sectors.end()) {
                    mitigation_sectors.push_back(dir.sector);
                }
            }
        }
    }

    cand.base_score = base;
    cand.adversary_penalty = adv_pen;
    cand.counter_mitigation_bonus = mitigation;
    cand.switch_penalty = switch_pen;
    cand.total_score = base - adv_pen + mitigation - switch_pen;
    if (!responses.empty()) cand.anticipated_counter = responses.front();
    cand.counter_mitigation_sectors = std::move(mitigation_sectors);
    cand.commander_attribution.clear();
    for (std::size_t i = 0; i < commander_notes.size(); ++i) {
        if (i) cand.commander_attribution += ';';
        cand.commander_attribution += commander_notes[i];
    }
}

std::vector<std::uint64_t> pick_reachable_reserves(const CombatSnapshot& board, const std::vector<ReserveUnit>& pool,
                                                   ReachabilityCache& reach_cache, int target_tile, int sector,
                                                   std::size_t limit, std::set<std::uint64_t>& already_committed) {
    std::vector<std::uint64_t> picked;
    if (target_tile < 0) return picked;
    // Prefer reserves already inside the sector or capable of reaching it within the horizon.
    std::vector<const ReserveUnit*> ranked;
    for (const auto& r : pool) {
        if (already_committed.contains(r.identity)) continue;
        if (reach_cache.can_reach(r.tile, target_tile, board.tiles[r.tile].unit->definition_index)) {
            ranked.push_back(&r);
        }
    }
    std::sort(ranked.begin(), ranked.end(), [&](const ReserveUnit* a, const ReserveUnit* b) {
        const int a_local = a->home_sector == sector ? 1 : 0;
        const int b_local = b->home_sector == sector ? 1 : 0;
        const int da = board.grid.distance(a->tile, target_tile);
        const int db = board.grid.distance(b->tile, target_tile);
        return std::tie(b_local, b->score_weight, da, a->identity) <
               std::tie(a_local, a->score_weight, db, b->identity);
    });
    for (const ReserveUnit* r : ranked) {
        picked.push_back(r->identity);
        already_committed.insert(r->identity);
        if (picked.size() >= limit) break;
    }
    return picked;
}

ResourceAmounts capped_floor(const CombatSnapshot& board, int country, int sector, ResourceAmounts& remaining_budget,
                             int money_wish, int industry_wish) {
    const auto local = sector_funds(board, country, sector);
    ResourceAmounts floor{};
    floor.money = std::min({remaining_budget.money, local.money + remaining_budget.money / 3, money_wish});
    floor.industry =
        std::min({remaining_budget.industry, local.industry + remaining_budget.industry / 3, industry_wish});
    floor.money = std::max(0, floor.money);
    floor.industry = std::max(0, floor.industry);
    remaining_budget.money -= floor.money;
    remaining_budget.industry -= floor.industry;
    return floor;
}

} // namespace

const JointCandidate* JointDecisionTrace::chosen() const {
    for (const auto& c : candidates) {
        if (c.id == chosen_candidate_id) return &c;
    }
    return nullptr;
}

JointDecisionTrace evaluate_theater_joint_tree(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const JointSearchConfig& config) {
    JointDecisionTrace trace;
    trace.country = country;
    trace.round = battle.round;
    if (battle.command_centers.empty() || !board.countries.contains(country)) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "no_command_centers";
        return trace;
    }

    const auto& nation = board.countries.at(country);
    const auto reserve_pool = collect_reserve_pool(board, defs, country, nation.theater_directives);
    const auto by_id = index_reserves(reserve_pool);
    auto sector_data = build_sector_summaries(board, defs, battle, country, reserve_pool);
    for (const auto& s : sector_data) trace.summaries.push_back(s.summary);

    // Filter actionable non-player sectors sorted by urgency descending.
    std::vector<SectorData> ai_sectors;
    for (const auto& s : sector_data) {
        if (!s.summary.player_owned) ai_sectors.push_back(s);
    }
    std::sort(ai_sectors.begin(), ai_sectors.end(), [](const SectorData& a, const SectorData& b) {
        return std::tie(b.summary.urgency, a.summary.sector) < std::tie(a.summary.urgency, b.summary.sector);
    });
    if (ai_sectors.empty()) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "no_active_ai_theater";
        return trace;
    }

    if (config.max_node_budget <= 1) {
        trace.nodes_evaluated = 1;
        trace.fell_back_to_local = true;
        trace.fallback_reason = "node_budget_exhausted";
        return trace;
    }

    ReachabilityCache reach_cache(board, defs, country, config.reserve_reach_turns);
    const auto& primary = ai_sectors[0];
    const auto* secondary = ai_sectors.size() > 1 ? &ai_sectors[1] : nullptr;

    auto make_directive = [&](const SectorData& s, FrontMission mission, int target, int prio,
                              ResourceAmounts budget, std::vector<std::uint64_t> reserves) {
        TheaterDirective d;
        d.sector = s.summary.sector;
        d.mission = mission;
        d.target = target;
        d.priority = prio;
        d.budget_floor = budget;
        d.reviewed_round = battle.round;
        d.committed_round = battle.round;
        if (const auto prev = nation.theater_directives.find(d.sector); prev != nation.theater_directives.end()) {
            if (prev->second.mission == d.mission && prev->second.target == d.target &&
                prev->second.assigned_reserves == reserves) {
                d.committed_round = prev->second.committed_round;
            }
        }
        d.assigned_reserves = std::move(reserves);
        return d;
    };

    auto fallback_hold = [](const SectorData& sec) -> std::pair<FrontMission, int> {
        if (sec.best_defend_city >= 0) return {FrontMission::defend, sec.best_defend_city};
        if (sec.summary.key_city >= 0) return {FrontMission::defend, sec.summary.key_city};
        return {sec.summary.suggested_mission, sec.summary.target_tile};
    };

    std::vector<JointCandidate> candidates;
    // COA 0: Concentrate primary urgent theater (multiple reserves if available) while holding secondaries.
    {
        JointCandidate c;
        c.id = 0;
        c.label = "concentrate_primary_defend_secondary";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const std::size_t primary_cap = std::max<std::size_t>(2, reserve_pool.size());
        auto res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.summary.target_tile,
                                            primary.summary.sector, primary_cap, committed);
        const int money_wish = std::max(0, std::min(120, avail.money / 2));
        const int ind_wish = std::max(0, std::min(40, avail.industry / 2));
        c.directives.push_back(make_directive(
            primary, primary.summary.suggested_mission, primary.summary.target_tile, 100,
            capped_floor(board, country, primary.summary.sector, avail, money_wish, ind_wish), std::move(res0)));
        for (std::size_t i = 1; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [miss, tgt] = fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(10, 60 - 15 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 40, 15), {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA 1: Multi-theater parallel allocation (distribute distinct reserves across top-2 theaters;
    // in a controlled single-reserve scenario, allocate the reserve to secondary to prove opportunity cost).
    if (secondary && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "multi_theater_split_reserves";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        std::vector<std::uint64_t> res0;
        std::vector<std::uint64_t> res1;
        if (reserve_pool.size() >= 2) {
            const std::size_t share0 = (reserve_pool.size() + 1) / 2;
            res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.summary.target_tile,
                                           primary.summary.sector, share0, committed);
            res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->summary.target_tile,
                                           secondary->summary.sector, reserve_pool.size() - res0.size(), committed);
        } else if (reserve_pool.size() == 1) {
            res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->summary.target_tile,
                                           secondary->summary.sector, 1, committed);
        }
        c.directives.push_back(make_directive(
            primary, res0.empty() && primary.best_defend_city >= 0 ? FrontMission::defend : primary.summary.suggested_mission,
            res0.empty() && primary.best_defend_city >= 0 ? primary.best_defend_city : primary.summary.target_tile, 80,
            capped_floor(board, country, primary.summary.sector, avail, 80, 25), std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, secondary->summary.suggested_mission, secondary->summary.target_tile, 85,
            capped_floor(board, country, secondary->summary.sector, avail, 80, 25), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = fallback_hold(ai_sectors[i]);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 25, ResourceAmounts{}, {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA 2: Flank diversion / push attacking theater nearest strategic reward while holding primary defendable city.
    if (secondary && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "flank_diversion_hold_primary";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const auto sec_tgt = secondary->best_attack_target >= 0 ? secondary->best_attack_target : secondary->summary.target_tile;
        auto res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, sec_tgt, secondary->summary.sector,
                                            std::max<std::size_t>(1, reserve_pool.size()), committed);
        const auto [pri_miss, pri_tgt] = fallback_hold(primary);
        c.directives.push_back(make_directive(primary, pri_miss, pri_tgt, 65,
                                              capped_floor(board, country, primary.summary.sector, avail, 50, 20), {}));
        c.directives.push_back(make_directive(
            *secondary, secondary->best_attack_target >= 0 ? FrontMission::advance : secondary->summary.suggested_mission,
            sec_tgt, 95, capped_floor(board, country, secondary->summary.sector, avail, 100, 35), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = fallback_hold(ai_sectors[i]);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 20, ResourceAmounts{}, {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA 3: Supply & rear consolidation (protect capitals, preserve treasury, keep offshore naval engagements).
    if (static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "consolidate_supply_and_rear";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [hold_miss, hold_tgt] = fallback_hold(sec);
            const bool offshore_naval =
                !sec.has_land_force && sec.has_naval_force && sec.best_defend_city < 0 && sec.summary.key_city < 0 &&
                sec.best_attack_target >= 0;
            const auto miss = sec.has_interrupted_link
                                  ? FrontMission::restore_supply
                                  : ((sec.best_defend_city >= 0 || sec.summary.key_city >= 0)
                                         ? FrontMission::defend
                                         : (offshore_naval ? FrontMission::advance : FrontMission::regroup));
            const int tgt = offshore_naval ? sec.best_attack_target : hold_tgt;
            (void)hold_miss;
            auto res = (sec.best_defend_city >= 0 || sec.has_interrupted_link || offshore_naval)
                           ? pick_reachable_reserves(board, reserve_pool, reach_cache, tgt, sec.summary.sector, 1,
                                                     committed)
                           : std::vector<std::uint64_t>{};
            c.directives.push_back(make_directive(
                sec, miss, tgt, std::max(10, 85 - 20 * static_cast<int>(i)),
                capped_floor(board, country, sec.summary.sector, avail, 30, 10), std::move(res)));
        }
        candidates.push_back(std::move(c));
    }

    // COA 4: Preserve existing directives if prior plan exists.
    if (!nation.theater_directives.empty() && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "maintain_prior_commitments";
        for (const auto& sec : ai_sectors) {
            if (const auto prev = nation.theater_directives.find(sec.summary.sector);
                prev != nation.theater_directives.end()) {
                auto copy = prev->second;
                copy.reviewed_round = battle.round;
                c.directives.push_back(std::move(copy));
            } else {
                const int tgt = sec.best_defend_city >= 0 ? sec.best_defend_city : sec.summary.target_tile;
                c.directives.push_back(make_directive(sec, sec.summary.suggested_mission, tgt, 35, ResourceAmounts{}, {}));
            }
        }
        candidates.push_back(std::move(c));
    }

    int best_id = -1;
    int best_score = std::numeric_limits<int>::min();
    for (auto& cand : candidates) {
        ++trace.nodes_evaluated;
        if (trace.nodes_evaluated > config.max_node_budget) {
            trace.fell_back_to_local = true;
            trace.fallback_reason = "node_budget_exhausted";
            break;
        }
        validate_candidate_feasibility(board, defs, country, by_id, reach_cache, config, cand);
        score_candidate_with_adversarial_lookahead(board, defs, country, sector_data, by_id, config,
                                                   trace.nodes_evaluated, cand);
        if (cand.feasible && cand.total_score > best_score) {
            best_score = cand.total_score;
            best_id = cand.id;
        }
    }

    trace.candidates = std::move(candidates);
    if (!trace.fell_back_to_local && best_id >= 0) {
        trace.chosen_candidate_id = best_id;
    } else if (!trace.fell_back_to_local) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "no_feasible_joint_candidate";
    }
    return trace;
}

JointDecisionTrace apply_theater_joint_plan(CombatSnapshot& board, const CombatDefinitions& defs,
                                            const BattleRulesContext& battle, int country,
                                            const JointSearchConfig& config) {
    auto trace = evaluate_theater_joint_tree(board, defs, battle, country, config);
    if (!board.city_industry || battle.command_centers.empty() || !board.countries.contains(country)) {
        return trace;
    }
    auto& nation = board.countries.at(country);
    const auto* chosen = trace.chosen();
    if (!trace.fell_back_to_local && chosen != nullptr) {
        nation.theater_directives.clear();
        const TheaterDirective* lead = nullptr;
        for (const auto& dir : chosen->directives) {
            auto [it, inserted] = nation.theater_directives.emplace(dir.sector, dir);
            (void)inserted;
            if (!lead || it->second.priority > lead->priority) lead = &it->second;
        }
        if (lead != nullptr) {
            auto& order = nation.front;
            if (order.mission != lead->mission || order.target != lead->target) {
                order.issued_round = battle.round;
                order.stalled = 0;
            }
            order.mission = lead->mission;
            order.target = lead->target;
            order.sector = lead->sector;
            order.reviewed_round = battle.round;
            if (!lead->assigned_reserves.empty() && lead->target >= 0 &&
                board.tiles[lead->target].country == country) {
                order.reserve_city = lead->target;
                order.reserve_unit = lead->assigned_reserves.front();
            } else {
                order.reserve_city = -1;
                order.reserve_unit = 0;
            }
        }
    } else {
        // Fallback preserves still-valid defending directives before handing off to enhanced local front planner.
        for (auto it = nation.theater_directives.begin(); it != nation.theater_directives.end();) {
            const bool valid_defense = it->second.mission == FrontMission::defend && it->second.target >= 0 &&
                                       it->second.target < board.grid.tile_count() &&
                                       board.tiles[it->second.target].country == country;
            if (valid_defense) {
                it->second.reviewed_round = battle.round;
                ++it;
            } else {
                it = nation.theater_directives.erase(it);
            }
        }
        if (!board.delegated_turn) {
            review_front(board, defs, battle, country);
        }
    }
    return trace;
}

std::optional<FrontOrder> directive_front_order(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                int country, const CombatUnitSnapshot& unit) {
    const auto found_country = board.countries.find(country);
    if (found_country == board.countries.end()) return std::nullopt;
    const auto& nation = found_country->second;
    if (nation.theater_directives.empty()) return std::nullopt;
    const TheaterDirective* governing = nullptr;
    bool assigned_as_reserve = false;
    if (unit.identity != 0) {
        for (const auto& [sector, dir] : nation.theater_directives) {
            (void)sector;
            if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), unit.identity) !=
                dir.assigned_reserves.end()) {
                governing = &dir;
                assigned_as_reserve = true;
                break;
            }
        }
    }
    if (!governing && unit.command_sector >= 0) {
        if (const auto found = nation.theater_directives.find(unit.command_sector);
            found != nation.theater_directives.end()) {
            governing = &found->second;
        }
    }
    if (!governing || governing->target < 0 || governing->target >= board.grid.tile_count()) return std::nullopt;
    const auto cat = defs.armies.at(unit.definition_index).category;
    if (cat == ArmyCategory::navy && board.tiles[governing->target].terrain_id != 1) {
        return std::nullopt;
    }
    FrontOrder order;
    order.mission = governing->mission;
    order.target = governing->target;
    order.sector = governing->sector;
    order.issued_round = governing->committed_round;
    order.reviewed_round = governing->reviewed_round;
    if (assigned_as_reserve && governing->mission == FrontMission::defend && governing->target >= 0 &&
        governing->target < board.grid.tile_count() && board.tiles[governing->target].country == country) {
        order.reserve_city = governing->target;
        order.reserve_unit = unit.identity;
    }
    return order;
}

bool unit_reserved_in_directives(const CombatCountrySnapshot& nation, std::uint64_t identity) {
    if (identity == 0) return false;
    for (const auto& [sector, dir] : nation.theater_directives) {
        (void)sector;
        if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), identity) !=
            dir.assigned_reserves.end()) {
            return true;
        }
    }
    return false;
}

} // namespace ew4::rules
