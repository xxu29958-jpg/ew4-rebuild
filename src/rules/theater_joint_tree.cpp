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
    SectorCommanderInfluence commander{};
    TheaterSummary summary{};
    int best_defend_city = -1;
    int defend_value = 0;
    int max_city_threat = 0;
    int allied_nearby_strength = 0;
    int allied_sector_strength = 0;
    std::vector<std::pair<int, int>> scored_targets{};
    int best_attack_target = -1;
    int attack_value = 0;
    int isolated_units = 0;
    int depth_fallback_value = 0;
    int depth_fallback_tile = -1;
    int interrupted_link_tile = -1;
    std::uint64_t lead_own_unit_id = 0;
    int lead_own_tile = -1;
    int lead_own_movement = 2;
    int lead_own_strength = 0;
    std::uint64_t lead_enemy_unit_id = 0;
    int lead_enemy_tile = -1;
    int lead_enemy_movement = 2;
    int lead_enemy_strength = 0;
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

// Shared reconnaissance includes allied observations. Expand each radius band once per tile.
std::vector<std::uint8_t> theater_visibility(const CombatSnapshot& board, const CombatDefinitions& defs, int country) {
    std::vector<std::uint8_t> sight(board.tiles.size());
    std::array<std::vector<int>, 8> bands;
    for (const auto& [id, nation] : board.countries) {
        if (id != country && !countries_allied(board, country, id)) continue;
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[tile];
            int radius = cell.country == id && cell.construction && cell.construction->type != 4 ? (id == country ? 4 : 3) : 0;
            if (cell.unit && cell.force_country() == id) {
                const auto category = defs.armies.at(cell.unit->definition_index).category;
                const bool scout = category == ArmyCategory::cavalry || category == ArmyCategory::navy;
                radius = std::max(radius, scout ? (id == country ? 6 : 5) : 4);
            }
            sight[tile] = std::max(sight[tile], static_cast<std::uint8_t>(radius + 1));
            if (radius) bands[radius + 1].push_back(tile);
        }
    }
    for (int band = 7; band > 1; --band) {
        for (int tile : bands[band]) {
            for (int neighbor : board.grid.neighbors(tile)) {
                if (neighbor < 0 || sight[neighbor] >= band - 1) continue;
                sight[neighbor] = static_cast<std::uint8_t>(band - 1);
                bands[band - 1].push_back(neighbor);
            }
        }
    }
    return sight;
}

class ReachabilityCache {
  public:
    ReachabilityCache(const CombatSnapshot& board, const CombatDefinitions& defs, const std::vector<std::uint8_t>& visible, int max_turns)
        : board_(board), defs_(defs), visible_(visible), max_turns_(std::max(1, max_turns)) {}

    struct Route {
        int turns = 99;
        std::vector<int> tiles{};
    };

    const Route& route(int source, int target) {
        const auto [entry, fresh] = routes_.try_emplace({source, target});
        auto& route = entry->second;
        if (!fresh || source < 0 || target < 0 || target >= board_.grid.tile_count() ||
            !visible_[source] || !visible_[target]) return route;
        const auto& origin = board_.tiles[source];
        if (!origin.unit || !origin.country) return route;
        const auto& unit = *origin.unit;
        const int movement = std::max(1, defs_.armies.at(unit.definition_index).movement);
        if (board_.grid.distance(source, target) > movement * max_turns_ + 1) return route;
        if (source == target || (board_.tiles[target].unit && board_.grid.distance(source, target) == 1)) {
            route = {1, {source}};
            return route;
        }
        // Find a corridor using known terrain and the actor's own passage rights.
        // An occupied objective is approached from a legal adjacent landing tile.
        const MovementQuery long_query{*origin.force_country(), true, movement * max_turns_, visible_};
        auto [cached, inserted] = searches_.try_emplace(source);
        if (inserted) cached->second = query_movement(board_, defs_, source, long_query);
        const auto& search = cached->second;
        int endpoint = -1;
        int best_remaining = std::numeric_limits<int>::min();
        for (const auto& node : search.nodes) {
            if (board_.tiles[node.tile].unit) continue;
            const bool suitable = board_.tiles[target].unit ? board_.grid.distance(node.tile, target) == 1 :
                                                             node.tile == target;
            if (suitable && node.remaining > best_remaining) {
                endpoint = node.tile;
                best_remaining = node.remaining;
            }
        }
        if (endpoint < 0) return route;
        const auto corridor = search.path_to(endpoint);
        // Verify every turn stop with one ordinary movement allowance. This also
        // accounts for rivers, transports, expensive first steps and occupied stops.
        std::vector<int> path{source};
        std::size_t cursor = 0;
        for (int turn = 1; turn <= max_turns_ && cursor + 1 < corridor.size(); ++turn) {
            const int start = corridor[cursor];
            const auto leg = query_movement(board_, defs_, start, unit, {*origin.force_country(), true, movement, visible_});
            auto next = corridor.size() - 1;
            while (next > cursor && std::find(leg.destinations.begin(), leg.destinations.end(), corridor[next]) ==
                                    leg.destinations.end()) --next;
            if (next == cursor) return route;
            const auto steps = leg.path_to(corridor[next]);
            path.insert(path.end(), steps.begin() + 1, steps.end());
            cursor = next;
            if (cursor + 1 == corridor.size()) route = {turn, std::move(path)};
        }
        return route;
    }

    int arrival_turns(int source, int target, std::size_t) { return route(source, target).turns; }

    bool can_reach(int source_tile, int target_tile, std::size_t definition_index) {
        return arrival_turns(source_tile, target_tile, definition_index) <= max_turns_;
    }

  private:
    const CombatSnapshot& board_;
    const CombatDefinitions& defs_;
    const std::vector<std::uint8_t>& visible_;
    int max_turns_;
    std::map<std::pair<int, int>, Route> routes_;
    std::map<int, MovementSearch> searches_;
};

std::map<std::uint64_t, ReserveUnit> index_reserves(const std::vector<ReserveUnit>& pool) {
    std::map<std::uint64_t, ReserveUnit> by_id;
    for (const auto& entry : pool) by_id.emplace(entry.identity, entry);
    return by_id;
}

std::vector<ReserveUnit> collect_reserve_pool(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                              const std::vector<std::uint8_t>& visible,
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
        for (int tile : formation_tiles(board, other_id)) {
            if (!visible[tile]) continue;
            const auto& cell = board.tiles[tile];
            if (!cell.unit) continue;
            const auto cat = defs.armies.at(cell.unit->definition_index).category;
            if (cat != ArmyCategory::fort) enemy_tiles.push_back(tile);
        }
    }

    std::vector<ReserveUnit> pool;
    for (int tile : formation_tiles(board, country)) {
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
                                               const std::vector<ReserveUnit>& reserve_pool,
                                               const std::vector<std::uint8_t>& visible,
                                               std::map<std::uint64_t, TheaterContact>& contacts) {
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
        std::uint64_t identity = 0;
        int movement = 2;
        ArmyCategory category = ArmyCategory::infantry;
        bool directly_observed = true;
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

    // Pass 1: Collect friendly & allied forces, cities, and reconnaissance observation sources.
    for (const auto& [id, other] : board.countries) {
        const bool is_self = (id == country);
        const bool is_ally = !is_self && countries_allied(board, country, id);
        if (!is_self && !is_ally) continue;
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[tile];
            const int geo_sector = site_sector(board, tile);
            if (is_self) {
                if (cell.unit && cell.force_country() == id) {
                    const int s = resolve_unit_sector(board, tile, *cell.unit);
                    const auto& army = defs.armies.at(cell.unit->definition_index);
                    const auto cat = army.category;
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
                        if (cat != ArmyCategory::fort && cell.unit->strength > sec.lead_own_strength) {
                            sec.lead_own_strength = cell.unit->strength;
                            sec.lead_own_unit_id = cell.unit->identity;
                            sec.lead_own_tile = tile;
                            sec.lead_own_movement = std::max(1, army.movement);
                        }
                    }
                }
                if (cell.country == id && cell.construction && cell.construction->type != 4 && geo_sector >= 0 && geo_sector < sector_count) {
                    const int imp = site_importance(cell);
                    auto& sec = sectors[geo_sector];
                    if (imp > sec.defend_value) {
                        if (sec.summary.key_city >= 0 && sec.summary.key_city != tile) {
                            sec.depth_fallback_tile = sec.summary.key_city;
                        }
                        sec.defend_value = imp;
                        sec.summary.key_city = tile;
                    } else if (sec.depth_fallback_tile < 0 && tile != sec.summary.key_city) {
                        sec.depth_fallback_tile = tile;
                    }
                    own_cities.push_back(FriendlyCity{tile, geo_sector, imp, 0});
                }
            } else if (is_ally) {
                if (cell.unit && cell.force_country() == id) {
                    const auto& army = defs.armies.at(cell.unit->definition_index);
                    const auto cat = army.category;
                    if (cat != ArmyCategory::fort) {
                        allies.push_back(AlliedForce{tile, cell.unit->strength});
                        if (geo_sector >= 0 && geo_sector < sector_count) {
                            sectors[geo_sector].allied_sector_strength += cell.unit->strength;
                        }
                    }
                }
            }
        }
    }

    // Retain the strength last seen. A visible empty tile disproves a stale contact.
    constexpr int memory_rounds = 4;
    contacts = nation.observed_contacts;
    std::erase_if(contacts, [&](const auto& item) {
        const auto& last = item.second;
        return visible[last.last_tile] || battle.round - last.seen_round > memory_rounds ||
               !countries_hostile(board, country, last.owner);
    });
    for (const auto& [id, other] : board.countries) {
        if (id == country || !countries_hostile(board, country, id)) continue;
        for (int tile : territory_and_posts(board, id)) {
            if (!visible[tile]) continue;
            const auto& cell = board.tiles[tile];
            const int geo_sector = site_sector(board, tile);
            if (cell.unit && cell.force_country() == id) {
                const auto& army = defs.armies.at(cell.unit->definition_index);
                const auto cat = army.category;
                contacts[cell.unit->identity] = {id, tile, cell.unit->strength, battle.round};
                enemies.push_back(EnemyForce{tile, geo_sector, cell.unit->strength, cell.unit->identity,
                                             std::max(1, army.movement), cat, true});
                if (geo_sector >= 0 && geo_sector < sector_count) {
                    auto& sec = sectors[geo_sector];
                    ++sec.summary.enemy_units;
                    ++sec.summary.observed_enemy_units;
                    sec.summary.enemy_threat += cell.unit->strength;
                    if (cat != ArmyCategory::fort && cell.unit->strength > sec.lead_enemy_strength) {
                        sec.lead_enemy_strength = cell.unit->strength;
                        sec.lead_enemy_unit_id = cell.unit->identity;
                        sec.lead_enemy_tile = tile;
                        sec.lead_enemy_movement = std::max(1, army.movement);
                    }
                }
            }
            if (cell.country == id && cell.construction && (cell.construction->type != 4 || shortage) && geo_sector >= 0 &&
                geo_sector < sector_count) {
                hostile_targets.push_back(HostileTarget{tile, geo_sector, site_importance(cell)});
            } else if (!cell.construction && cell.unit && cell.force_country() == id && geo_sector >= 0 &&
                       geo_sector < sector_count && (battle.victory_mode != 0 || cell.terrain_id == 1)) {
                hostile_targets.push_back(HostileTarget{tile, geo_sector, cell.terrain_id == 1 ? 24 : 28});
            }
        }
    }

    for (const auto& [id, last] : contacts) {
        (void)id;
        if (visible[last.last_tile]) continue;
        const int sector = site_sector(board, last.last_tile);
        if (sector < 0 || sector >= sector_count) continue;
        auto& summary = sectors[sector].summary;
        const int age = std::max(1, battle.round - last.seen_round);
        const int estimate = last.strength / (1 + age);
        summary.estimated_enemy_threat += estimate;
        summary.enemy_threat += estimate;
    }

    for (auto& sec : sectors) {
        if (sec.summary.enemy_threat <= 0) {
            sec.summary.intel_confidence = 0;
        } else {
            sec.summary.intel_confidence = std::clamp(
                100 - (sec.summary.estimated_enemy_threat * 60) / std::max(1, sec.summary.enemy_threat), 35, 100);
        }
    }

    for (const auto& cargo : board.consignments) {
        if (cargo.country != country) continue;
        const int link = interrupted_link(board, cargo);
        if (link >= 0) {
            const int s = site_sector(board, link);
            if (s >= 0 && s < sector_count) {
                sectors[s].has_interrupted_link = true;
                if (sectors[s].interrupted_link_tile < 0) sectors[s].interrupted_link_tile = link;
            }
        }
    }

    // Track genuine local enemy pressure around friendly cities (matching local distance<=3
    // and weighing allied coalition units nearby so strongly screened allies stay on offense).
    for (auto& city : own_cities) {
        auto& city_sec = sectors[city.sector];
        if (city.tile != city_sec.summary.key_city) {
            city_sec.depth_fallback_value += std::min(40, city.value / 2);
        }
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

    const auto own_formations = formation_tiles(board, country);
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
            for (int tile : own_formations) {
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
            sec.scored_targets.emplace_back(score, tgt.tile);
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
            sec.commander = evaluate_sector_commander_synergy(board, defs, country, sec.summary.sector);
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

struct AbstractSectorState {
    const SectorCommanderInfluence* commander = nullptr; // Borrowed from the immutable sector input throughout this search.
    int lead_enemy_strength = 0;
    int sector = -1;
    int own_strength = 0;
    int initial_own_strength = 0;
    int enemy_strength = 0;
    int allied_strength = 0;
    int supply_health = 100;
    int initial_supply_health = 100;
    int intel_confidence = 100;
    int key_city_value = 0;
    int key_city_defense_permille = 1000;
    int defend_value = 0;
    int attack_target_value = 0;
    int depth_fallback_value = 0;
    int depth_fallback_tile = -1;
    int interrupted_link_tile = -1;
    int uncommitted_reserve_strength = 0;
    std::uint64_t best_uncommitted_unit_id = 0;
    int best_uncommitted_tile = -1;
    int best_uncommitted_movement = 2;
    std::uint64_t lead_own_unit_id = 0;
    int lead_own_tile = -1;
    int lead_own_movement = 2;
    std::uint64_t lead_enemy_unit_id = 0;
    int lead_enemy_tile = -1;
    int lead_enemy_movement = 2;
    int committed_in_strength = 0;
    int home_thinned_amount = 0;
    int min_reserve_eta = 99;
    int commander_attack_mod = 0;
    int commander_defense_mod = 0;
    int priority = 0;
    int target_tile = -1;
    int key_city_tile = -1;
    FrontMission mission = FrontMission::defend;
    FrontMission suggested_mission = FrontMission::defend;
    bool player_owned = false;
    bool has_naval_force = false;
    bool key_city_held = false;
    bool city_threatened = false;
    bool initial_key_city_held = false;
    bool target_captured = false;
    bool supply_cut = false;
    bool national_shortage = false;
    int advance_momentum = 0;
};

struct AbstractTheaterWorld {
    std::vector<AbstractSectorState> sectors;
    int player_advance_pressure = 0;
    int command_coordination = 0;

    AbstractSectorState* find(int sector) {
        for (auto& s : sectors) {
            if (s.sector == sector) return &s;
        }
        return nullptr;
    }
    const AbstractSectorState* find(int sector) const {
        for (const auto& s : sectors) {
            if (s.sector == sector) return &s;
        }
        return nullptr;
    }
};

struct SimulatedReaction {
    OpponentResponse response{};
    AbstractTheaterWorld world{};
    int post_reaction_eval = 0;
};

struct CounteractionOutcome {
    std::string kind = "none";
    AbstractTheaterWorld world{};
    int post_counter_eval = 0;
    std::uint64_t bound_unit_id = 0;
    int from_tile = -1;
    int to_tile = -1;
    int eta_rounds = 0;
};

int evaluate_abstract_world(const AbstractTheaterWorld& world, const CombatCountrySnapshot& nation) {
    int score = world.command_coordination;
    for (const auto& s : world.sectors) {
        if (s.player_owned) continue;
        // Material & territorial survival value from mutated forward world state.
        if (s.key_city_tile >= 0) {
            if (s.key_city_held) {
                score += (s.city_threatened ? 60 : 28) + s.key_city_value;
            } else {
                score -= 75 + s.key_city_value;
            }
        }
        if (s.target_captured) {
            score += 48 + s.attack_target_value;
        }
        score += s.advance_momentum;
        if (!s.city_threatened && s.suggested_mission == FrontMission::advance &&
            (s.mission == FrontMission::defend || s.mission == FrontMission::regroup)) {
            // Surrendering offensive initiative in an unthreatened active theater concedes the ground.
            score -= 28;
        }
        // Combat power ratio in contested theater after movements/strikes.
        if (s.enemy_strength > 0) {
            const int eff_own = s.own_strength + s.allied_strength / 2;
            if (eff_own * 2 >= s.enemy_strength * 5) score += 36;
            else if (eff_own * 2 >= s.enemy_strength * 3) score += 18;
            else if (eff_own * 5 >= s.enemy_strength * 2) score += 6;
            else score -= 36;
            score += std::clamp((eff_own - s.enemy_strength) / 14, -40, 40);
        } else {
            score += std::min(22, s.own_strength / 18);
        }
        // Supply continuity and operational reserve readiness.
        score += s.supply_health / 3;
        if (s.supply_cut) score -= 45;
        if (s.home_thinned_amount > 0 && s.enemy_strength > 0 && s.own_strength < s.enemy_strength) {
            score -= std::min(48, s.home_thinned_amount / 5);
        }
        score += std::min(12, s.uncommitted_reserve_strength / 28);
        if (s.mission == FrontMission::advance && world.player_advance_pressure > 0 && s.committed_in_strength > 0) {
            score += std::min(24, world.player_advance_pressure / 2);
        }

        // Opening doctrine preferences evaluate against concrete projected state.
        if (s.sector == nation.strategic_bias_sector && s.mission == FrontMission::advance) score += 10;
        switch (nation.opening_doctrine) {
        case OpeningDoctrine::balanced: break;
        case OpeningDoctrine::continental_push:
            if (s.mission == FrontMission::advance) score += (s.target_captured ? 18 : 10);
            else if (s.mission == FrontMission::defend) score -= 4;
            break;
        case OpeningDoctrine::defensive_depth:
            if (s.mission == FrontMission::defend) score += (s.key_city_held ? 14 : 6);
            else if (s.mission == FrontMission::regroup) score += 8;
            break;
        case OpeningDoctrine::maritime_flank:
            if (s.has_naval_force) score += 14 + (s.target_captured ? 8 : 0);
            break;
        case OpeningDoctrine::coalition_support:
            if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) score += 10;
            if (!s.supply_cut) score += 8;
            break;
        }
    }
    return score;
}

AbstractTheaterWorld build_initial_world(const CombatSnapshot& board, const std::vector<SectorData>& active_sectors) {
    AbstractTheaterWorld world;
    for (const auto& s : active_sectors) {
        if (s.summary.player_owned) {
            world.player_advance_pressure += s.summary.player_advance_pressure;
        }
        AbstractSectorState st;
        st.sector = s.summary.sector;
        st.commander = &s.commander;
        st.own_strength = s.summary.own_strength;
        st.initial_own_strength = s.summary.own_strength;
        st.enemy_strength = s.summary.enemy_threat;
        st.allied_strength =
            std::max(s.allied_sector_strength, std::max(0, s.allied_nearby_strength - s.summary.own_strength));
        st.supply_health = s.summary.supply_health;
        st.initial_supply_health = s.summary.supply_health;
        st.intel_confidence = s.summary.intel_confidence;
        st.key_city_tile = s.summary.key_city;
        st.key_city_value = s.summary.key_city >= 0 ? site_importance(board.tiles[s.summary.key_city]) : 0;
        if (board.dynamic_battlefield && s.summary.key_city >= 0 && board.tiles[s.summary.key_city].construction) {
            const int dur = board.tiles[s.summary.key_city].construction->durability;
            st.key_city_defense_permille = dur < 30 ? 0 : (dur < 70 ? 650 : 1000);
        }
        st.defend_value = s.defend_value;
        st.attack_target_value = s.attack_value > 0 ? s.attack_value : 20;
        st.depth_fallback_value = s.depth_fallback_value;
        st.depth_fallback_tile = s.depth_fallback_tile >= 0 ? s.depth_fallback_tile : s.summary.key_city;
        st.interrupted_link_tile = s.interrupted_link_tile;
        st.lead_own_unit_id = s.lead_own_unit_id;
        st.lead_own_tile = s.lead_own_tile;
        st.lead_own_movement = s.lead_own_movement;
        st.lead_enemy_unit_id = s.lead_enemy_unit_id;
        st.lead_enemy_tile = s.lead_enemy_tile;
        st.lead_enemy_strength = s.lead_enemy_strength;
        st.lead_enemy_movement = s.lead_enemy_movement;
        st.suggested_mission = s.summary.suggested_mission;
        st.player_owned = s.summary.player_owned;
        st.has_naval_force = s.has_naval_force;
        st.key_city_held = st.key_city_tile >= 0;
        st.city_threatened = s.best_defend_city >= 0;
        st.initial_key_city_held = st.key_city_held;
        st.supply_cut = s.has_interrupted_link;
        st.national_shortage = s.national_shortage;
        world.sectors.push_back(std::move(st));
    }
    return world;
}

std::pair<AbstractTheaterWorld, int> simulate_friendly_action(
    const CombatSnapshot& board, int country,
    const std::vector<SectorData>& active_sectors, const std::vector<ReserveUnit>& reserve_pool,
    const std::map<std::uint64_t, ReserveUnit>& by_id, ReachabilityCache& reach_cache,
    const JointSearchConfig& config, JointCandidate& cand, std::vector<std::string>& commander_notes) {
    const auto& nation = board.countries.at(country);
    AbstractTheaterWorld world = build_initial_world(board, active_sectors);
    std::set<std::uint64_t> committed;

    // 1. Apply explicit cross-theater and intratheater reserve movements with ETA attenuation and home debit.
    for (const auto& dir : cand.directives) {
        auto* dst = world.find(dir.sector);
        if (!dst) continue;
        dst->mission = dir.mission;
        dst->priority = dir.priority;
        dst->target_tile = dir.target;
        const bool has_target = dir.target >= 0 && dir.target < board.grid.tile_count();
        if (has_target && dir.mission == FrontMission::advance) {
            dst->attack_target_value = std::max(dst->attack_target_value, site_importance(board.tiles[dir.target]));
        }
        for (const auto rid : dir.assigned_reserves) {
            committed.insert(rid);
            const auto found = by_id.find(rid);
            if (found == by_id.end()) continue;
            const auto& res = found->second;
            const int eta =
                dir.target >= 0
                    ? reach_cache.arrival_turns(res.tile, dir.target, board.tiles[res.tile].unit->definition_index)
                    : 1;
            const int atten = eta >= 99 ? 40 : std::max(55, 100 - 14 * (eta - 1));
            const int effective_add = res.strength * atten / 100;
            dst->committed_in_strength += res.strength;
            dst->min_reserve_eta = std::min(dst->min_reserve_eta, eta);
            if (res.home_sector != dir.sector) {
                dst->own_strength += effective_add;
                if (auto* home = world.find(res.home_sector)) {
                    home->own_strength = std::max(0, home->own_strength - res.strength);
                    home->home_thinned_amount += res.strength;
                }
            } else {
                // On-sector unit explicitly tasked to the theater gains coordinated assault readiness.
                dst->own_strength += std::min(10, effective_add / 25);
            }
        }
        // Budget floor sustains local industrial replacements / cohesive defense.
        const int budget_boost = std::min(28, dir.budget_floor.money / 6 + dir.budget_floor.industry / 2);
        dst->own_strength += budget_boost;
    }

    // Track uncommitted mobile reserves per AI sector for Ply 3 reactive counteraction.
    for (const auto& res : reserve_pool) {
        if (committed.contains(res.identity)) continue;
        if (auto* home = world.find(res.home_sector); home && !home->player_owned) {
            home->uncommitted_reserve_strength += res.strength;
            if (home->best_uncommitted_unit_id == 0) {
                home->best_uncommitted_unit_id = res.identity;
                home->best_uncommitted_tile = res.tile;
                home->best_uncommitted_movement = std::max(1, res.movement);
            }
        }
    }

    int commander_mod = 0;
    int switch_pen = 0;
    for (const auto& dir : cand.directives) {
        auto* st = world.find(dir.sector);
        if (!st || st->player_owned) continue;

        const auto& syn = *st->commander;
        if (syn.lead_commander_id >= 0) {
            commander_notes.push_back("s" + std::to_string(dir.sector) + ":" + syn.attribution_summary);
            const bool committed_res = !dir.assigned_reserves.empty();
            st->commander_attack_mod =
                static_cast<int>(syn.traits.risk_appetite) * 6 + syn.command_alignment / 3 +
                (committed_res ? static_cast<int>(syn.traits.concentration_bias) * 5 : 0);
            st->commander_defense_mod =
                static_cast<int>(syn.traits.retreat_threshold) * 5 + syn.experience_stability / 2;
            commander_mod +=
                (dir.mission == FrontMission::advance ? st->commander_attack_mod : st->commander_defense_mod);
            commander_mod += committed_res ? -static_cast<int>(syn.traits.reserve_threshold) * 2 + syn.nobility_weight / 2
                                           : static_cast<int>(syn.traits.reserve_threshold) * 2 + syn.nobility_weight / 4;
            commander_mod += (dir.priority >= 60 || committed_res) ? syn.merit_recognition / 2 : syn.merit_recognition / 4;
        }

        // Hysteresis penalty against flipping prior theater commitments.
        int dir_switch = 0;
        if (const auto prev = nation.theater_directives.find(dir.sector); prev != nation.theater_directives.end()) {
            const auto& old = prev->second;
            if (old.target >= 0 && (old.mission != dir.mission || old.target != dir.target)) {
                dir_switch += config.switch_hysteresis_base;
            }
            for (const auto old_id : old.assigned_reserves) {
                if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), old_id) ==
                    dir.assigned_reserves.end()) {
                    dir_switch += config.switch_hysteresis_base / 2;
                }
            }
            if (syn.lead_commander_id >= 0) {
                dir_switch = std::max(0, dir_switch - syn.experience_stability / 2);
            }
        }
        switch_pen += dir_switch;

        // Forward state transition under friendly COA directives.
        const int eff_own = st->own_strength + st->allied_strength / 2 +
                            (dir.mission == FrontMission::advance ? st->commander_attack_mod * 2 : 0);
        const int foe = std::max(1, st->enemy_strength);
        if (dir.mission == FrontMission::advance) {
            if (st->enemy_strength == 0 || eff_own * 2 >= foe * 5) {
                st->target_captured = true;
                st->advance_momentum = 32 + st->attack_target_value / 3;
                st->enemy_strength = st->enemy_strength * 55 / 100;
                st->own_strength = st->own_strength * 85 / 100;
                st->supply_health = std::max(15, st->supply_health - 6);
            } else if (eff_own * 2 >= foe * 3) {
                st->target_captured = (st->commander_attack_mod >= 12 && st->min_reserve_eta <= 2);
                st->advance_momentum = 26 + st->attack_target_value / 3;
                st->enemy_strength = st->enemy_strength * 68 / 100;
                st->own_strength = st->own_strength * 84 / 100;
                st->supply_health = std::max(15, st->supply_health - 6);
            } else if (eff_own * 4 >= foe * 3) {
                st->target_captured = false;
                st->advance_momentum = (st->suggested_mission == FrontMission::advance ? 22 : 10) +
                                       std::min(22, st->attack_target_value / 4);
                st->enemy_strength = st->enemy_strength * 78 / 100;
                st->own_strength = st->own_strength * 84 / 100;
                st->supply_health = std::max(15, st->supply_health - 7);
            } else {
                st->target_captured = false;
                st->own_strength = st->own_strength * 76 / 100;
                st->supply_health = std::max(10, st->supply_health - 10);
            }
            if (st->key_city_tile >= 0) {
                st->key_city_held = (st->own_strength * 5 >= st->enemy_strength * 2 || st->enemy_strength == 0 ||
                                     !st->city_threatened);
            }
        } else if (dir.mission == FrontMission::defend) {
            const int base_city_defense =
                st->own_strength > 0 ? std::min(st->own_strength / 2, st->key_city_value / 3) : 0;
            const int city_defense = (base_city_defense * st->key_city_defense_permille) / 1000;
            const int fort_bonus = st->own_strength / 4 + city_defense + st->commander_defense_mod * 3;
            st->key_city_held =
                (st->key_city_tile >= 0) &&
                (!st->city_threatened ||
                 (st->own_strength + fort_bonus + st->allied_strength / 3) * 5 >= st->enemy_strength * 2);
            st->enemy_strength = st->enemy_strength * 82 / 100;
            st->own_strength = st->own_strength * 92 / 100;
        } else if (dir.mission == FrontMission::restore_supply) {
            st->supply_cut = false;
            st->supply_health = std::min(100, st->supply_health + 28);
            st->key_city_held =
                (st->key_city_tile >= 0) &&
                (!st->city_threatened || (st->own_strength + st->allied_strength / 3) * 4 >= st->enemy_strength);
        } else {
            st->supply_health = std::min(100, st->supply_health + 20);
            st->own_strength += std::min(30, st->own_strength / 8);
            st->key_city_held =
                (st->key_city_tile >= 0) &&
                (!st->city_threatened || (st->own_strength + st->allied_strength / 3) * 4 >= st->enemy_strength);
        }
    }

    cand.switch_penalty = switch_pen;
    world.command_coordination = commander_mod;
    const int base_world_score = evaluate_abstract_world(world, nation);
    return {std::move(world), base_world_score};
}

std::vector<SimulatedReaction> enumerate_and_simulate_opponent_reactions(
    ReachabilityCache& reach_cache, const AbstractTheaterWorld& post_action, int post_action_eval,
    const CombatCountrySnapshot& nation, const JointSearchConfig& config, int& nodes_evaluated) {
    std::vector<SimulatedReaction> sims;
    for (const auto& s : post_action.sectors) {
        if (s.player_owned || s.enemy_strength <= 0) continue;

        // Reaction A: Exploit thinned flank / counterattack against exposed home or outnumbered sector.
        if (s.enemy_strength * 5 > s.own_strength * 2 || s.home_thinned_amount > 0) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
            const std::string kind = s.home_thinned_amount > 0 ? "exploit_thinned_flank" : "counterattack";
            const int strike_damage =
                tgt->mission == FrontMission::defend && tgt->home_thinned_amount == 0
                    ? std::min(tgt->own_strength, tgt->enemy_strength / 6 + 10)
                    : std::min(tgt->own_strength, tgt->enemy_strength / 3 + (tgt->home_thinned_amount > 0 ? 45 : 15) +
                                                      (tgt->mission == FrontMission::advance ? 25 : 0));
            tgt->own_strength = std::max(0, tgt->own_strength - strike_damage);
            const int base_city_defense =
                (tgt->mission == FrontMission::defend && tgt->home_thinned_amount == 0 && tgt->own_strength > 0)
                    ? std::min(tgt->own_strength / 2, tgt->key_city_value / 3)
                    : 0;
            const int city_defense = (base_city_defense * tgt->key_city_defense_permille) / 1000;
            const int fort_defense =
                tgt->mission == FrontMission::defend
                    ? tgt->own_strength / 4 + city_defense + tgt->commander_defense_mod * 3
                    : 0;
            if (tgt->key_city_tile >= 0 &&
                (tgt->own_strength + fort_defense +
                 (tgt->city_threatened ? tgt->allied_strength / 3 : tgt->allied_strength / 2)) *
                        5 <
                    tgt->enemy_strength * 2) {
                tgt->key_city_held = false;
            }
            if (tgt->mission == FrontMission::advance && tgt->own_strength < tgt->enemy_strength) {
                tgt->target_captured = false;
            }
            const int eval = evaluate_abstract_world(w, nation);
            const int drop = std::max(0, post_action_eval - eval);
            const int dst_tile = s.key_city_tile >= 0 ? s.key_city_tile : s.target_tile;
            const int eta = reach_cache.route(s.lead_enemy_tile, dst_tile).turns;
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, dst_tile, kind, s.lead_enemy_unit_id, s.lead_enemy_tile, dst_tile, eta},
                std::move(w), eval});
        }

        // Reaction B: Interdict extended supply line behind advancing or stressed column.
        if ((s.mission == FrontMission::advance || s.supply_health < 85) && s.enemy_strength >= 80) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
            const bool well_supplied_core = !s.supply_cut && s.supply_health >= 90 && s.own_strength >= s.enemy_strength;
            if (!well_supplied_core) tgt->supply_cut = true;
            tgt->supply_health = std::max(10, tgt->supply_health - (well_supplied_core ? 14 : 28));
            tgt->own_strength = tgt->own_strength * (well_supplied_core ? 92 : 85) / 100;
            const int eval = evaluate_abstract_world(w, nation);
            const int drop = std::max(0, post_action_eval - eval);
            const int link_tile = s.interrupted_link_tile >= 0
                                      ? s.interrupted_link_tile
                                      : (s.key_city_tile >= 0 ? s.key_city_tile : s.target_tile);
            const int eta = reach_cache.route(s.lead_enemy_tile, link_tile).turns;
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, link_tile, "cut_supply", s.lead_enemy_unit_id, s.lead_enemy_tile,
                                 link_tile, eta},
                std::move(w), eval});
        }

        // Reaction C: Shift enemy theater reserves to block an ongoing offensive objective.
        if (s.mission == FrontMission::advance && s.target_captured) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);

            std::uint64_t donor_enemy_id = s.lead_enemy_unit_id;
            int donor_enemy_tile = s.lead_enemy_tile;

            // Opponent reinforcement draws down enemy reserves in another sector if one exists.
            for (auto& other : w.sectors) {
                if (!other.player_owned && other.sector != s.sector && other.enemy_strength > 80) {
                    if (other.lead_enemy_unit_id != 0 && reach_cache.route(other.lead_enemy_tile, s.target_tile).turns < 99) {
                        const int strength = std::min(other.enemy_strength, other.lead_enemy_strength);
                        other.enemy_strength -= strength;
                        tgt->enemy_strength += strength;
                        donor_enemy_id = other.lead_enemy_unit_id;
                        donor_enemy_tile = other.lead_enemy_tile;
                        break;
                    }
                }
            }
            if ((tgt->own_strength + tgt->commander_attack_mod * 2) * 2 < tgt->enemy_strength * 5) {
                tgt->target_captured = false;
                tgt->own_strength = tgt->own_strength * 85 / 100;
            }
            const int eval = evaluate_abstract_world(w, nation);
            const int drop = std::max(0, post_action_eval - eval);
            const int eta = reach_cache.route(donor_enemy_tile, s.target_tile).turns;
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, s.target_tile, "reinforce_defense", donor_enemy_id, donor_enemy_tile,
                                 s.target_tile, eta},
                std::move(w), eval});
        }

        // Reaction D: Envelop exposed salient when advancing under low reconnaissance confidence (< 80).
        if (s.mission == FrontMission::advance && s.intel_confidence < 80 && s.enemy_strength >= 60 &&
            nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
            const int ambush = (100 - s.intel_confidence) + tgt->enemy_strength / 4;
            tgt->own_strength = std::max(0, tgt->own_strength - ambush);
            tgt->supply_health = std::max(15, tgt->supply_health - 18);
            if (tgt->own_strength < tgt->enemy_strength) tgt->target_captured = false;
            const int eval = evaluate_abstract_world(w, nation);
            const int drop = std::max(0, post_action_eval - eval);
            const int dst_tile = s.target_tile >= 0 ? s.target_tile : s.key_city_tile;
            const int eta = reach_cache.route(s.lead_enemy_tile, dst_tile).turns;
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, dst_tile, "envelop_exposed_salient", s.lead_enemy_unit_id,
                                 s.lead_enemy_tile, dst_tile, eta},
                std::move(w), eval});
        }
    }

    std::erase_if(sims, [](const SimulatedReaction& r) { return r.response.actor_unit_id == 0 || r.response.eta_rounds == 99; });
    std::sort(sims.begin(), sims.end(), [](const SimulatedReaction& a, const SimulatedReaction& b) {
        return std::tie(b.response.estimated_pressure, a.response.target_sector, a.response.kind) <
               std::tie(a.response.estimated_pressure, b.response.target_sector, b.response.kind);
    });
    if (static_cast<int>(sims.size()) > config.max_adversary_responses) {
        sims.resize(static_cast<std::size_t>(config.max_adversary_responses));
    }
    return sims;
}

CounteractionOutcome simulate_best_friendly_counteraction(
    const CombatSnapshot& board, ReachabilityCache& reach_cache, const SimulatedReaction& reaction,
    const CombatCountrySnapshot& nation, const JointSearchConfig& config, int& nodes_evaluated) {
    const int sec_id = reaction.response.target_sector;
    const auto* sec = reaction.world.find(sec_id);
    const int default_to = sec ? (sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile) : -1;
    CounteractionOutcome best{"hold_line", reaction.world, reaction.post_reaction_eval,
                              sec ? sec->lead_own_unit_id : 0, sec ? sec->lead_own_tile : -1, sec ? sec->lead_own_tile : -1, 1};
    if (!sec) return best;

    // Counter 1: Commit available uncommitted operational reserves from another safe AI sector
    // (never double-counting units already fighting in `sec_id`; always debits donor `own_strength`).
    {
        int available_pool = 0;
        int donor_sector = -1;
        std::uint64_t donor_unit_id = 0;
        int donor_from_tile = -1;

        for (const auto& cand_sec : reaction.world.sectors) {
            if (cand_sec.player_owned || cand_sec.sector == sec_id) continue;
            if (cand_sec.uncommitted_reserve_strength <= 0) continue;
            // Only transfer from a sector that has sufficient local coverage or no immediate city crisis.
            const int excess = cand_sec.own_strength - cand_sec.enemy_strength;
            if (cand_sec.enemy_strength > 0 && excess < cand_sec.uncommitted_reserve_strength / 2) continue;
            if (cand_sec.best_uncommitted_tile < 0 || reach_cache.route(cand_sec.best_uncommitted_tile, default_to).turns == 99) continue;
            const int transfer = std::min(board.tiles[cand_sec.best_uncommitted_tile].unit->strength, cand_sec.own_strength);
            if (transfer > available_pool) {
                available_pool = transfer;
                donor_sector = cand_sec.sector;
                donor_unit_id = cand_sec.best_uncommitted_unit_id != 0 ? cand_sec.best_uncommitted_unit_id
                                                                       : cand_sec.lead_own_unit_id;
                donor_from_tile = cand_sec.best_uncommitted_tile >= 0 ? cand_sec.best_uncommitted_tile
                                                                      : cand_sec.lead_own_tile;

            }
        }
        if (available_pool > 0 && donor_sector >= 0 && nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = reaction.world;
            if (auto* src = w.find(donor_sector)) {
                src->own_strength = std::max(0, src->own_strength - available_pool);
                src->uncommitted_reserve_strength = std::max(0, src->uncommitted_reserve_strength - available_pool);
            }
            const int dst_tile = sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile;
            const int eta = reach_cache.route(donor_from_tile, dst_tile).turns;
            if (auto* tgt = w.find(sec_id)) {
                const bool was_held = tgt->key_city_held;
                const int eta_factor = std::max(45, 78 - 12 * (eta - 1));
                tgt->own_strength += available_pool * eta_factor / 100;
                if (tgt->key_city_tile >= 0) {
                    const int eff = tgt->own_strength + tgt->allied_strength / 3;
                    if (was_held ? (eff * 5 >= tgt->enemy_strength * 2) : (eff * 4 >= tgt->enemy_strength * 3)) {
                        tgt->key_city_held = true;
                    }
                }
            }
            const int eval = evaluate_abstract_world(w, nation);
            if (eval > best.post_counter_eval) {
                best = CounteractionOutcome{"counter_reinforce", std::move(w), eval, donor_unit_id, donor_from_tile,
                                            dst_tile, eta};
            }
        }
    }

    // Counter 2: Trade exposed forward space for tactical depth fallback city line.
    if ((!sec->key_city_held || sec->own_strength * 3 < sec->enemy_strength * 2) && sec->depth_fallback_value > 0 &&
        nodes_evaluated < config.max_node_budget) {
        ++nodes_evaluated;
        AbstractTheaterWorld w = reaction.world;
        if (auto* tgt = w.find(sec_id)) {
            tgt->own_strength += std::min(60, tgt->depth_fallback_value);
            tgt->supply_health = std::min(100, tgt->supply_health + 12);
        }
        const int eval = evaluate_abstract_world(w, nation) + std::min(28, sec->depth_fallback_value / 2);
        if (eval > best.post_counter_eval) {
            const int fb_to = sec->depth_fallback_tile >= 0 ? sec->depth_fallback_tile : sec->key_city_tile;
            const int eta = reach_cache.route(sec->lead_own_tile, fb_to).turns;
            if (eta < 99) best = CounteractionOutcome{"depth_fallback", std::move(w), eval, sec->lead_own_unit_id,
                                        sec->lead_own_tile, fb_to, eta};
        }
    }

    // Counter 3: Reopen cut supply corridor using local detachments / mobile screen.
    if (sec->supply_cut && nodes_evaluated < config.max_node_budget) {
        ++nodes_evaluated;
        AbstractTheaterWorld w = reaction.world;
        if (auto* tgt = w.find(sec_id)) {
            if (tgt->own_strength + tgt->uncommitted_reserve_strength >= tgt->enemy_strength / 2) {
                tgt->supply_cut = false;
                tgt->supply_health = std::min(100, tgt->supply_health + 22);
            }
        }
        const int eval = evaluate_abstract_world(w, nation);
        if (eval > best.post_counter_eval) {
            const int link_to = sec->interrupted_link_tile >= 0 ? sec->interrupted_link_tile : default_to;
            const int eta = reach_cache.route(sec->lead_own_tile, link_to).turns;
            if (eta < 99) best = CounteractionOutcome{"restore_link", std::move(w), eval, sec->lead_own_unit_id, sec->lead_own_tile,
                                        link_to, eta};
        }
    }

    // Counter 4: Exploit enemy thinning in secondary theater if opponent committed reserves away.
    if (reaction.response.kind == "reinforce_defense" && nodes_evaluated < config.max_node_budget) {
        ++nodes_evaluated;
        AbstractTheaterWorld w = reaction.world;
        bool exploited = false;
        std::uint64_t push_unit = 0;
        int push_from = -1;
        int push_to = -1;
        int push_eta = 1;
        for (auto& other : w.sectors) {
            if (!other.player_owned && other.sector != sec_id && other.own_strength > other.enemy_strength &&
                other.enemy_strength > 0) {
                other.target_captured = true;
                exploited = true;
                push_unit = other.lead_own_unit_id;
                push_from = other.lead_own_tile;
                push_to = other.target_tile >= 0 ? other.target_tile : other.key_city_tile;
                push_eta = reach_cache.route(push_from, push_to).turns;
                if (push_eta < 99) break;
                other.target_captured = false;
                exploited = false;
            }
        }
        if (exploited) {
            const int eval = evaluate_abstract_world(w, nation);
            if (eval > best.post_counter_eval) {
                best = CounteractionOutcome{"counter_push", std::move(w), eval, push_unit, push_from, push_to, push_eta};
            }
        }
    }
    return best;
}

void score_candidate_with_adversarial_lookahead(const CombatSnapshot& board, int country,
                                                const std::vector<SectorData>& active_sectors,
                                                const std::vector<ReserveUnit>& reserve_pool,
                                                const std::map<std::uint64_t, ReserveUnit>& by_id,
                                                ReachabilityCache& reach_cache, const JointSearchConfig& config,
                                                int& nodes_evaluated, JointCandidate& cand) {
    if (!cand.feasible) {
        cand.total_score = std::numeric_limits<int>::min() / 2;
        return;
    }
    const auto& nation = board.countries.at(country);
    cand.doctrine_tag = opening_doctrine_name(nation.opening_doctrine);
    std::vector<std::string> commander_notes;

    // Ply 1: Friendly action rollout on AbstractTheaterWorld.
    auto [post_action_world, post_action_eval] =
        simulate_friendly_action(board, country, active_sectors, reserve_pool, by_id, reach_cache, config,
                                 cand, commander_notes);

    // Ply 2: Enumerate and simulate opponent responses on the mutated post-action world.
    auto opponent_budget = config;
    const int remaining = config.max_node_budget - nodes_evaluated;
    opponent_budget.max_node_budget = nodes_evaluated + (remaining + 1) / 2;
    auto reactions = enumerate_and_simulate_opponent_reactions(reach_cache, post_action_world, post_action_eval, nation,
                                                               opponent_budget, nodes_evaluated);

    // Ply 3: For each opponent reaction branch, simulate best legal friendly counteraction and take minimax outcome.
    int worst_final_eval = post_action_eval;
    const SimulatedReaction* binding_reaction = nullptr;
    CounteractionOutcome binding_counter{"hold_line", post_action_world, post_action_eval};
    std::vector<int> mitigation_sectors;

    int remaining_reactions = static_cast<int>(reactions.size());
    for (const auto& rx : reactions) {
        auto counter_budget = config;
        const int available = config.max_node_budget - nodes_evaluated;
        counter_budget.max_node_budget = nodes_evaluated + available / remaining_reactions;
        --remaining_reactions;
        const auto counter =
            simulate_best_friendly_counteraction(board, reach_cache, rx, nation, counter_budget, nodes_evaluated);
        if (counter.post_counter_eval > rx.post_reaction_eval &&
            std::find(mitigation_sectors.begin(), mitigation_sectors.end(), rx.response.target_sector) ==
                mitigation_sectors.end()) {
            mitigation_sectors.push_back(rx.response.target_sector);
        }
        if (counter.post_counter_eval < worst_final_eval ||
            (binding_reaction == nullptr && counter.post_counter_eval == worst_final_eval)) {
            worst_final_eval = counter.post_counter_eval;
            binding_reaction = &rx;
            binding_counter = counter;
        }
    }

    int init_cities = 0;
    int end_cities = 0;
    int init_sup_sum = 0;
    int end_sup_sum = 0;
    int ai_sector_cnt = 0;
    for (const auto& s : binding_counter.world.sectors) {
        if (s.player_owned) continue;
        ++ai_sector_cnt;
        if (s.initial_key_city_held) ++init_cities;
        if (s.key_city_held) ++end_cities;
        if (s.target_captured) ++end_cities;
        init_sup_sum += s.initial_supply_health;
        end_sup_sum += s.supply_health;
    }
    cand.projected_cities_held_delta = end_cities - init_cities;
    cand.projected_supply_delta = ai_sector_cnt > 0 ? (end_sup_sum - init_sup_sum) / ai_sector_cnt : 0;

    cand.base_score = post_action_eval;
    if (binding_reaction != nullptr) {
        cand.adversary_penalty = std::max(0, post_action_eval - binding_reaction->post_reaction_eval);
        cand.counter_mitigation_bonus =
            std::max(0, binding_counter.post_counter_eval - binding_reaction->post_reaction_eval);
        cand.anticipated_counter = binding_reaction->response;
        cand.counteraction_kind = binding_counter.bound_unit_id ? binding_counter.kind : "no_available_unit";
        cand.counter_unit_id = binding_counter.bound_unit_id;
        cand.counter_from_tile = binding_counter.from_tile;
        cand.counter_to_tile = binding_counter.to_tile;
        cand.counter_eta_rounds = binding_counter.eta_rounds;
    } else {
        cand.adversary_penalty = 0;
        cand.counter_mitigation_bonus = 0;
        cand.anticipated_counter = OpponentResponse{};
        cand.counteraction_kind = "uncontested";
        cand.counter_unit_id = 0;
        cand.counter_from_tile = -1;
        cand.counter_to_tile = -1;
        cand.counter_eta_rounds = 0;
    }
    cand.total_score =
        cand.base_score - cand.adversary_penalty + cand.counter_mitigation_bonus - cand.switch_penalty;
    cand.counter_mitigation_sectors = std::move(mitigation_sectors);
    cand.commander_attribution.clear();
    for (std::size_t i = 0; i < commander_notes.size(); ++i) {
        if (i) cand.commander_attribution += ';';
        cand.commander_attribution += commander_notes[i];
    }

    // Format Ply 1 -> Ply 2 -> Ply 3 concrete unit, route, and ETA bindings.
    std::string bindings;
    for (const auto& dir : cand.directives) {
        for (const auto rid : dir.assigned_reserves) {
            const auto found = by_id.find(rid);
            if (found == by_id.end()) continue;
            const auto& r = found->second;
            const int eta =
                dir.target >= 0
                    ? reach_cache.arrival_turns(r.tile, dir.target, board.tiles[r.tile].unit->definition_index)
                    : 1;
            if (!bindings.empty()) bindings += ';';
            bindings += "ply1:s" + std::to_string(dir.sector) + "<-u" + std::to_string(rid) + "(" +
                        std::to_string(r.tile) + "->" + std::to_string(dir.target) + ",eta=" + std::to_string(eta) + ")";
        }
    }
    if (!cand.anticipated_counter.kind.empty()) {
        cand.anticipated_counter.path = reach_cache.route(cand.anticipated_counter.from_tile, cand.anticipated_counter.to_tile).tiles;
        if (!bindings.empty()) bindings += ';';
        bindings += "ply2:" + cand.anticipated_counter.kind + ":foe_u" +
                    std::to_string(cand.anticipated_counter.actor_unit_id) + "(" +
                    std::to_string(cand.anticipated_counter.from_tile) + "->" +
                    std::to_string(cand.anticipated_counter.to_tile) +
                    ",eta=" + std::to_string(cand.anticipated_counter.eta_rounds) + ")";
    }
    if (cand.counter_unit_id != 0) {
        cand.counter_path = reach_cache.route(cand.counter_from_tile, cand.counter_to_tile).tiles;
        if (!bindings.empty()) bindings += ';';
        bindings += "ply3:" + cand.counteraction_kind + ":u" + std::to_string(cand.counter_unit_id) + "(" +
                    std::to_string(cand.counter_from_tile) + "->" + std::to_string(cand.counter_to_tile) +
                    ",eta=" + std::to_string(cand.counter_eta_rounds) + ")";
    }
    cand.execution_bindings = std::move(bindings);
}

std::vector<std::uint64_t> pick_reachable_reserves(const CombatSnapshot& board, const std::vector<ReserveUnit>& pool,
                                                   ReachabilityCache& reach_cache, int target_tile, int sector,
                                                   std::size_t limit, std::set<std::uint64_t>& already_committed) {
    std::vector<std::uint64_t> picked;
    if (target_tile < 0 || limit == 0) return picked;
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
    const auto visible = theater_visibility(board, defs, country);
    const auto reserve_pool = collect_reserve_pool(board, defs, country, visible, nation.theater_directives);
    const auto by_id = index_reserves(reserve_pool);
    auto sector_data = build_sector_summaries(board, defs, battle, country, reserve_pool, visible, trace.contacts);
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

    ReachabilityCache reach_cache(board, defs, visible, config.reserve_reach_turns);
    const auto& primary = ai_sectors[0];
    const auto* secondary = ai_sectors.size() > 1 ? &ai_sectors[1] : nullptr;

    auto make_directive = [&](const SectorData& s, FrontMission mission, int target, int prio,
                              ResourceAmounts budget, std::vector<std::uint64_t> reserves) {
        TheaterDirective d;
        d.sector = s.summary.sector;
        d.lead_commander_id = s.commander.lead_commander_id;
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
        if (sec.summary.target_tile < 0 && sec.summary.suggested_mission == FrontMission::advance) {
            return {FrontMission::defend, -1};
        }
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
            auto res = (sec.best_defend_city >= 0 || sec.has_interrupted_link || offshore_naval ||
                        (miss == FrontMission::defend && sec.summary.enemy_threat > 0 && tgt >= 0))
                           ? pick_reachable_reserves(board, reserve_pool, reach_cache, tgt, sec.summary.sector, 1,
                                                     committed)
                           : std::vector<std::uint64_t>{};
            c.directives.push_back(make_directive(
                sec, miss, tgt, std::max(10, 85 - 20 * static_cast<int>(i)),
                capped_floor(board, country, sec.summary.sector, avail, 30, 10), std::move(res)));
        }
        candidates.push_back(std::move(c));
    }

    // COA 4: Operational reserve retention across multi-theater states (commit up to N-1 reserves, keeping 1 for Ply 3 counteraction).
    if (secondary && reserve_pool.size() >= 2 && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "balanced_keep_operational_reserve";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const std::size_t total_commit = reserve_pool.size() - 1;
        const std::size_t pri_limit = secondary && total_commit >= 2 ? (total_commit + 1) / 2 : total_commit;
        auto res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.summary.target_tile,
                                            primary.summary.sector, pri_limit, committed);
        c.directives.push_back(make_directive(
            primary, primary.summary.suggested_mission, primary.summary.target_tile, 85,
            capped_floor(board, country, primary.summary.sector, avail, 80, 25), std::move(res0)));
        if (secondary) {
            const std::size_t sec_limit = total_commit > committed.size() ? total_commit - committed.size() : 0;
            auto res1 =
                sec_limit > 0
                    ? pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->summary.target_tile,
                                              secondary->summary.sector, sec_limit, committed)
                    : std::vector<std::uint64_t>{};
            const auto [miss, tgt] = fallback_hold(*secondary);
            const bool can_push = secondary->best_attack_target >= 0 && !res1.empty();
            const auto sec_miss = can_push ? FrontMission::advance
                                           : (miss == FrontMission::advance && tgt < 0 ? FrontMission::defend : miss);
            const int sec_tgt = can_push ? secondary->best_attack_target : tgt;
            c.directives.push_back(make_directive(
                *secondary, sec_miss, sec_tgt, 75,
                capped_floor(board, country, secondary->summary.sector, avail, 60, 20), std::move(res1)));
        }
        for (std::size_t i = secondary ? 2 : 1; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [miss, tgt] = fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(15, 65 - 15 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 40, 15), {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA 5: Preserve existing directives if prior plan exists.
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

    // Vary a concrete objective while retaining other theaters' commitments.
    // The portfolio changes with observed sites and units and their reachable corridors.
    for (const auto& sector : ai_sectors) {
        if (static_cast<int>(candidates.size()) >= config.max_candidates || candidates.empty()) break;
        auto ranked = sector.scored_targets;
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [score, tile] : ranked) {
            (void)score;
            if (tile == sector.summary.target_tile) continue;
            auto variation = candidates.front();
            auto selected = std::find_if(variation.directives.begin(), variation.directives.end(),
                [&](const auto& d) { return d.sector == sector.summary.sector; });
            if (selected == variation.directives.end()) break;
            std::set<std::uint64_t> used;
            for (const auto& other : variation.directives)
                if (other.sector != selected->sector)
                    used.insert(other.assigned_reserves.begin(), other.assigned_reserves.end());
            auto actors = pick_reachable_reserves(board, reserve_pool, reach_cache, tile, selected->sector, 1, used);
            if (actors.empty()) continue;
            selected->mission = FrontMission::advance;
            selected->target = tile;
            selected->assigned_reserves = std::move(actors);
            variation.id = static_cast<int>(candidates.size());
            variation.label = "observed_objective_" + std::to_string(tile);
            candidates.push_back(std::move(variation));
            break;
        }
    }

    // COA 6 (Situation-Driven): Converging multi-theater pincer assault when top-2 theaters both have reachable
    // offensive targets and sufficient combined force.
    if (secondary && primary.best_attack_target >= 0 && secondary->best_attack_target >= 0 &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "converging_pincer_assault";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const std::size_t share0 = reserve_pool.size() >= 2 ? (reserve_pool.size() + 1) / 2 : reserve_pool.size();
        auto res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.best_attack_target,
                                            primary.summary.sector, share0, committed);
        auto res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->best_attack_target,
                                            secondary->summary.sector,
                                            reserve_pool.size() > committed.size() ? reserve_pool.size() - committed.size() : 0,
                                            committed);
        c.directives.push_back(make_directive(
            primary, FrontMission::advance, primary.best_attack_target, 92,
            capped_floor(board, country, primary.summary.sector, avail, 85, 28), std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, FrontMission::advance, secondary->best_attack_target, 88,
            capped_floor(board, country, secondary->summary.sector, avail, 80, 26), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = fallback_hold(ai_sectors[i]);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 25, ResourceAmounts{}, {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA 7 (Situation-Driven): Elastic depth defense with mobile counter-punch reserve when primary theater is heavily pressured.
    if (primary.depth_fallback_tile >= 0 && primary.summary.enemy_threat > 0 &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "elastic_depth_counterpunch";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const int depth_tgt = primary.best_defend_city >= 0 ? primary.best_defend_city : primary.depth_fallback_tile;
        const std::size_t keep_one = reserve_pool.size() > 1 ? reserve_pool.size() - 1 : reserve_pool.size();
        auto res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, depth_tgt, primary.summary.sector,
                                            keep_one, committed);
        c.directives.push_back(make_directive(
            primary, FrontMission::defend, depth_tgt, 95,
            capped_floor(board, country, primary.summary.sector, avail, 75, 28), std::move(res0)));
        for (std::size_t i = 1; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [miss, tgt] = fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(15, 65 - 15 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 35, 12), {}));
        }
        candidates.push_back(std::move(c));
    }

    int best_id = -1;
    int best_score = std::numeric_limits<int>::min();
    int remaining_candidates = static_cast<int>(candidates.size());
    for (auto& cand : candidates) {
        if (trace.nodes_evaluated >= config.max_node_budget) {
            if (best_id < 0) {
                trace.fell_back_to_local = true;
                trace.fallback_reason = "node_budget_exhausted";
            }
            break;
        }
        // Reserve search work for each remaining root. Unused work rolls forward.
        auto branch = config;
        const int available = config.max_node_budget - trace.nodes_evaluated;
        branch.max_node_budget = trace.nodes_evaluated + std::max(1, available / remaining_candidates);
        --remaining_candidates;
        ++trace.nodes_evaluated;
        validate_candidate_feasibility(board, defs, country, by_id, reach_cache, config, cand);
        score_candidate_with_adversarial_lookahead(board, country, sector_data, reserve_pool, by_id,
                                                   reach_cache, branch, trace.nodes_evaluated, cand);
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
    nation.observed_contacts = trace.contacts;
    const auto* chosen = trace.chosen();
    if (!trace.fell_back_to_local && chosen != nullptr) {
        auto previous = std::move(nation.theater_directives);
        nation.theater_directives.clear();
        const TheaterDirective* lead = nullptr;
        for (const auto& dir : chosen->directives) {
            auto [it, inserted] = nation.theater_directives.emplace(dir.sector, dir);
            (void)inserted;
            const auto old = previous.find(dir.sector);
            if (old != previous.end() && old->second.target == dir.target && old->second.mission == dir.mission) {
                for (const auto id : dir.assigned_reserves) {
                    const auto departure = old->second.reserve_departures.find(id);
                    if (departure != old->second.reserve_departures.end())
                        it->second.reserve_departures.insert(*departure);
                }
            }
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
            order.sector = lead->target < 0 ? -1 : lead->sector;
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
            const auto best = std::max_element(trace.summaries.begin(), trace.summaries.end(),
                [](const auto& a, const auto& b) { return a.urgency < b.urgency; });
            FrontOrder local{};
            if (best != trace.summaries.end() && best->target_tile >= 0) {
                local.target = best->target_tile;
                local.sector = best->sector;
                local.mission = best->suggested_mission;
            }
            local.issued_round = local.reviewed_round = battle.round;
            nation.front = local;
        }
        if (nation.front.target < 0) {
            nation.front.sector = -1;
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

const char* theater_reserve_status(const TheaterDirective& directive, std::uint64_t identity, int tile) {
    if (tile < 0) return "unavailable";
    if (tile == directive.target) return "arrived";
    const auto start = directive.reserve_departures.find(identity);
    if (start != directive.reserve_departures.end() && start->second != tile) return "in_transit";
    return "committed";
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
