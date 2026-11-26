#include "rules/theater_joint_tree.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_diplomacy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <tuple>
#include <utility>

namespace ew4::rules {
namespace {

constexpr std::uint64_t kSyntheticGhostBit = (std::uint64_t{1} << 62);

std::uint64_t splitmix64_next(std::uint64_t& state) {
    std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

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

struct SectorActor {
    std::uint64_t id = 0;
    int tile = -1;
    int strength = 0;
    int movement = 2;
    bool is_navy = false;
    bool is_virtual = false;
    int owner = -1;
    ArmyCategory category = ArmyCategory::infantry;
    bool transported = false;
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
    int best_target_distance = 4;
    int target_unobserved_prior = 0;
    int observed_enemy_strength = 0;
    int hidden_stddev = 0;
    int unobserved_site_strength = 0;
    int recon_uncertainty = 0;
    int primary_unobserved_site_tile = -1;
    SectorPostureBelief posture{};
    int isolated_units = 0;
    std::array<int, 2> subfront_isolated_units{0, 0};
    std::array<int, 2> subfront_owned_cities{0, 0};
    std::array<int, 2> subfront_target_unobserved_prior{0, 0};
    std::array<std::vector<std::pair<std::uint64_t, int>>, 2> subfront_own_unit_ids{};
    std::array<std::vector<std::pair<std::uint64_t, int>>, 2> subfront_visible_enemy_ids{};
    int depth_fallback_value = 0;
    int depth_fallback_tile = -1;
    int interrupted_link_tile = -1;
    std::uint64_t lead_own_unit_id = 0;
    int lead_own_tile = -1;
    int lead_own_movement = 2;
    int lead_own_strength = 0;
    int land_own_strength = 0;
    std::uint64_t land_lead_unit_id = 0;
    int land_lead_tile = -1;
    int land_lead_movement = 2;
    int land_lead_strength = 0;
    std::uint64_t lead_enemy_unit_id = 0;
    int lead_enemy_tile = -1;
    int lead_enemy_movement = 2;
    int lead_enemy_strength = 0;
    int land_enemy_strength = 0;
    std::vector<SectorActor> visible_enemies{};
    bool has_interrupted_link = false;
    bool has_land_force = false;
    bool has_naval_force = false;
    bool national_shortage = false;
};

using OwnUnitEntity = ScsaOwnUnit;
using EnemyUnitEntity = ScsaEnemyUnit;
using FriendlyCityEntity = ScsaFriendlyCity;
using ScoredTargetEntity = ScsaTargetSite;

void populate_sector_scsa_subfronts(const CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp,
                                    const std::vector<OwnUnitEntity>& sec_own_units,
                                    const std::vector<FriendlyCityEntity>& sec_cities,
                                    const std::vector<EnemyUnitEntity>& sec_enemies,
                                    const std::vector<ScoredTargetEntity>& sec_targets,
                                    const std::vector<std::pair<int, int>>& sec_allies, SectorData& sec) {
    const ScsaSectorInput in{
        sec.summary.sector,
        sec.summary.intel_confidence,
        sec.summary.player_owned,
        sec.has_interrupted_link,
        sec.interrupted_link_tile,
        sec.national_shortage,
    };
    auto res = partition_sector_scsa_subfronts(board, defs, battle, country, visible, land_comp, in, sec_own_units,
                                               sec_cities, sec_enemies, sec_targets, sec_allies);
    sec.summary.subfront_count = res.subfront_count;
    sec.summary.primary_subfront = res.primary_subfront;
    sec.summary.subfronts = res.subfronts;
    sec.subfront_isolated_units = res.isolated_units;
    sec.subfront_owned_cities = res.owned_cities;
    sec.subfront_target_unobserved_prior = res.target_unobserved_prior;
    sec.subfront_own_unit_ids = std::move(res.own_unit_ids);
    sec.subfront_visible_enemy_ids = std::move(res.visible_enemy_ids);

    // Align sector directive anchor & rearward depth fallback to primary_subfront!
    const auto& pri = sec.summary.subfronts[static_cast<std::size_t>(sec.summary.primary_subfront)];
    if (sec.summary.subfront_count == 2) {
        sec.summary.suggested_mission = pri.suggested_mission;
        if (pri.suggested_mission == FrontMission::defend && pri.best_defend_city >= 0) {
            sec.summary.target_tile = pri.best_defend_city;
            sec.best_defend_city = pri.best_defend_city;
        } else if (pri.suggested_mission == FrontMission::advance && pri.target_tile >= 0) {
            sec.summary.target_tile = pri.target_tile;
            sec.best_attack_target = pri.target_tile;
        } else if (pri.key_city_tile >= 0) {
            sec.summary.target_tile = pri.key_city_tile;
        }
        if (pri.key_city_tile >= 0) sec.summary.key_city = pri.key_city_tile;
        sec.summary.urgency = std::max(sec.summary.urgency, pri.urgency);
    }
    if (!defs.ai_ablation.legacy_eval(country) && !defs.ai_ablation.lanchester_uncalibrated(country)) {
        sec.depth_fallback_tile = pri.geometry.depth_fallback_tile;
        if (pri.geometry.strategic_depth_hexes < 2 || pri.geometry.fallback_corridor_width < 2 ||
            pri.geometry.depth_fallback_tile < 0) {
            sec.depth_fallback_value = 0;
        } else if (sec.depth_fallback_value <= 0) {
            sec.depth_fallback_value = std::min(40, pri.geometry.strategic_depth_hexes * 8);
        }
    }
}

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

// Fog-safe target completion check: reads public `tile.country` (never unobserved open-sea ship markers),
// and `tile.unit` ONLY when `visible[target] > 0`.
bool is_target_known_non_hostile(const CombatSnapshot& board, int country,
                                 const std::vector<std::uint8_t>& visible, int target) {
    if (target < 0 || target >= board.grid.tile_count()) return true;
    const auto& cell = board.tiles[target];
    const bool public_country =
        cell.country.has_value() && (visible[target] || cell.terrain_id != 1 || cell.construction.has_value());
    if (public_country && countries_hostile(board, country, *cell.country)) return false;
    if (visible[target] && cell.unit && cell.force_country() &&
        countries_hostile(board, country, *cell.force_country())) {
        return false;
    }
    return visible[target] || public_country;
}

class ReachabilityCache {
  public:
    ReachabilityCache(const CombatSnapshot& board, const CombatDefinitions& defs,
                      const std::vector<std::uint8_t>& visible, int max_turns)
        : board_(board), defs_(defs), visible_(visible), max_turns_(std::max(1, max_turns)) {}

    struct Route {
        int turns = 99;
        std::vector<int> tiles{};
    };

    const Route& route(int source, int target, bool = false) {
        const int horizon = max_turns_;
        const auto [entry, fresh] = routes_.try_emplace({source, target, horizon});
        auto& route = entry->second;
        if (!fresh || source < 0 || target < 0 || source >= board_.grid.tile_count() ||
            target >= board_.grid.tile_count() || !visible_[source]) {
            return route;
        }
        const auto& origin = board_.tiles[source];
        if (!origin.unit || !origin.force_country()) return route;
        const auto& unit = *origin.unit;
        const int actor_country = *origin.force_country();
        const int movement = std::max(1, defs_.armies.at(unit.definition_index).movement);
        if (board_.grid.distance(source, target) > movement * horizon + 1) return route;
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        if (source == target || (target_occupied && board_.grid.distance(source, target) == 1)) {
            route = {1, {source}};
            return route;
        }
        const MovementQuery long_query{actor_country, true, movement * horizon, visible_,
                                       MovementVisibilityMode::fog_mask_units};
        auto [cached, inserted] = searches_.try_emplace({source, horizon});
        if (inserted) cached->second = query_movement(board_, defs_, source, long_query);
        return resolve_route_from_search(source, target, actor_country, unit, movement, horizon, cached->second, route);
    }

    const Route& route_virtual(int source, int target, int actor_country, ArmyCategory cat, int movement,
                               bool transported) {
        const int horizon = max_turns_;
        const int mov = std::max(1, movement);
        const int cat_id = static_cast<int>(cat);
        const auto key = std::tuple{source, target, actor_country, cat_id, transported ? 1 : 0, horizon};
        const auto [entry, fresh] = virtual_routes_.try_emplace(key);
        auto& route = entry->second;
        if (!fresh || source < 0 || target < 0 || source >= board_.grid.tile_count() ||
            target >= board_.grid.tile_count() || actor_country < 0 || !board_.countries.contains(actor_country)) {
            return route;
        }
        if (board_.grid.distance(source, target) > mov * horizon + 1) return route;
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        if (source == target || (target_occupied && board_.grid.distance(source, target) == 1)) {
            route = {1, {source}};
            return route;
        }
        CombatUnitSnapshot ghost{};
        ghost.definition_index = representative_def_index(cat);
        ghost.movement = mov;
        ghost.transported = transported;
        const auto skey = std::tuple{source, actor_country, cat_id, transported ? 1 : 0, horizon};
        auto [cached, inserted] = virtual_searches_.try_emplace(skey);
        if (inserted) {
            const MovementQuery q{actor_country, true, mov * horizon, visible_,
                                  MovementVisibilityMode::fog_mask_units};
            cached->second = query_movement(board_, defs_, source, ghost, q);
        }
        return resolve_route_from_search(source, target, actor_country, ghost, mov, horizon, cached->second, route);
    }

    int arrival_turns(int source, int target, std::size_t) { return route(source, target, false).turns; }

    bool can_reach(int source_tile, int target_tile, std::size_t definition_index) {
        return arrival_turns(source_tile, target_tile, definition_index) <= max_turns_;
    }

  private:
    std::size_t representative_def_index(ArmyCategory cat) const {
        for (std::size_t i = 0; i < defs_.armies.size(); ++i) {
            if (defs_.armies[i].category == cat) return i;
        }
        return 0;
    }

    const Route& resolve_route_from_search(int source, int target, int actor_country, const CombatUnitSnapshot& unit,
                                           int movement, int horizon, const MovementSearch& search, Route& route) {
        const auto& origin = board_.tiles[source];
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        int endpoint = -1;
        int best_remaining = std::numeric_limits<int>::min();
        for (const auto& node : search.nodes) {
            if (visible_[node.tile] && board_.tiles[node.tile].unit) continue;
            const bool suitable = target_occupied ? board_.grid.distance(node.tile, target) == 1 : node.tile == target;
            if (suitable && node.remaining > best_remaining) {
                endpoint = node.tile;
                best_remaining = node.remaining;
            }
        }
        if (endpoint < 0 && target_occupied) {
            for (const auto& node : search.nodes) {
                if (visible_[node.tile] && board_.tiles[node.tile].unit) continue;
                if (board_.grid.distance(node.tile, target) == 2 && node.remaining > best_remaining) {
                    endpoint = node.tile;
                    best_remaining = node.remaining;
                }
            }
        }
        if (endpoint < 0 && unit.transported && origin.terrain_id == 1) {
            // movement.cpp clamps single-turn embarked sea movement to budget=2 even when budget_override > 2.
            // Expand up to horizon exact 1-turn movement legs for embarked transports at sea.
            struct MultiLegNode {
                int tile = -1;
                int turn = 0;
                std::vector<int> path{};
            };
            std::queue<MultiLegNode> q;
            std::map<int, int> best_turn;
            q.push({source, 0, {source}});
            best_turn[source] = 0;
            while (!q.empty()) {
                auto cur = std::move(q.front());
                q.pop();
                if (cur.turn >= horizon) continue;
                const auto leg = query_movement(
                    board_, defs_, cur.tile, unit,
                    {actor_country, true, movement, visible_, MovementVisibilityMode::fog_mask_units});
                for (int dst : leg.destinations) {
                    const int nt = cur.turn + 1;
                    if (const auto it = best_turn.find(dst); it != best_turn.end() && it->second <= nt) continue;
                    best_turn[dst] = nt;
                    auto steps = leg.path_to(dst);
                    auto full = cur.path;
                    if (!steps.empty()) full.insert(full.end(), steps.begin() + 1, steps.end());
                    const bool suitable = target_occupied ? board_.grid.distance(dst, target) == 1 : dst == target;
                    if (suitable) {
                        route = {nt, std::move(full)};
                        return route;
                    }
                    if (nt < horizon) q.push({dst, nt, std::move(full)});
                }
            }
            return route;
        }
        if (endpoint < 0) return route;
        const auto corridor = search.path_to(endpoint);
        // Verify every turn stop with one ordinary movement allowance. This also
        // accounts for rivers, transports, expensive first steps and visibly occupied stops.
        std::vector<int> path{source};
        std::size_t cursor = 0;
        for (int turn = 1; turn <= horizon && cursor + 1 < corridor.size(); ++turn) {
            const int start = corridor[cursor];
            const auto leg = query_movement(
                board_, defs_, start, unit,
                {actor_country, true, movement, visible_, MovementVisibilityMode::fog_mask_units});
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

    const CombatSnapshot& board_;
    const CombatDefinitions& defs_;
    const std::vector<std::uint8_t>& visible_;
    int max_turns_;
    std::map<std::tuple<int, int, int>, Route> routes_;
    std::map<std::pair<int, int>, MovementSearch> searches_;
    std::map<std::tuple<int, int, int, int, int, int>, Route> virtual_routes_;
    std::map<std::tuple<int, int, int, int, int>, MovementSearch> virtual_searches_;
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
                                               const TheaterBeliefState& belief) {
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
        int unobserved_prior = 0;
    };

    std::vector<EnemyForce> enemies;
    std::vector<AlliedForce> allies;
    std::vector<FriendlyCity> own_cities;
    std::vector<HostileTarget> hostile_targets;
    std::vector<int> player_unit_tiles;

    std::vector<std::vector<OwnUnitEntity>> sec_own_units(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<EnemyUnitEntity>> sec_enemies(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<std::pair<int, int>>> sec_allies(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<FriendlyCityEntity>> sec_cities(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<ScoredTargetEntity>> sec_targets(static_cast<std::size_t>(sector_count));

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
                        sec_own_units[static_cast<std::size_t>(s)].push_back(OwnUnitEntity{
                            tile, s, cell.unit->identity, cell.unit->strength, cell.unit->maximum_strength, cat,
                            cell.unit->equipment, cell.unit->turns_isolated > 0, cell.unit->transported});
                        if (cat == ArmyCategory::navy || cell.unit->transported) sec.has_naval_force = true;
                        if (cat != ArmyCategory::navy && cat != ArmyCategory::fort) {
                            sec.has_land_force = true;
                            sec.land_own_strength += cell.unit->strength;
                            if (cell.unit->strength > sec.land_lead_strength) {
                                sec.land_lead_strength = cell.unit->strength;
                                sec.land_lead_unit_id = cell.unit->identity;
                                sec.land_lead_tile = tile;
                                sec.land_lead_movement = std::max(1, army.movement);
                            }
                        } else if (cell.unit->transported) {
                            sec.land_own_strength += cell.unit->strength;
                            if (cell.unit->strength > sec.land_lead_strength) {
                                sec.land_lead_strength = cell.unit->strength;
                                sec.land_lead_unit_id = cell.unit->identity;
                                sec.land_lead_tile = tile;
                                sec.land_lead_movement = std::max(1, army.movement);
                            }
                        }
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
                            sec_allies[static_cast<std::size_t>(geo_sector)].emplace_back(tile, cell.unit->strength);
                        }
                    }
                }
            }
        }
    }

    // Directly observed enemies from `visible[tile] > 0`, plus public unobserved settlements and DBN belief mass.
    for (const auto& [id, other] : board.countries) {
        if (id == country || !countries_hostile(board, country, id)) continue;
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[tile];
            const int geo_sector = site_sector(board, tile);
            if (!visible[tile]) {
                // Public static settlement geography may be targeted across operational depth without reading `cell.unit`;
                // unknown enemy garrison carries a non-zero epistemic prior (V3.2 L250).
                if (!defs.ai_ablation.legacy_eval(country) && cell.country == id && cell.construction &&
                    cell.construction->type != 4 && geo_sector >= 0 && geo_sector < sector_count) {
                    const int prior = epistemic_unobserved_site_threat(cell);
                    hostile_targets.push_back(HostileTarget{tile, geo_sector, site_importance(cell), prior});
                    auto& sec = sectors[geo_sector];
                    if (sec.primary_unobserved_site_tile < 0 ||
                        prior > epistemic_unobserved_site_threat(board.tiles[sec.primary_unobserved_site_tile])) {
                        sec.primary_unobserved_site_tile = tile;
                    }
                }
                continue;
            }
            if (cell.unit && cell.force_country() == id) {
                const auto& army = defs.armies.at(cell.unit->definition_index);
                const auto cat = army.category;
                enemies.push_back(EnemyForce{tile, geo_sector, cell.unit->strength, cell.unit->identity,
                                             std::max(1, army.movement), cat, true});
                if (geo_sector >= 0 && geo_sector < sector_count) {
                    auto& sec = sectors[geo_sector];
                    ++sec.summary.enemy_units;
                    ++sec.summary.observed_enemy_units;
                    sec.summary.enemy_threat += cell.unit->strength;
                    sec.observed_enemy_strength += cell.unit->strength;
                    sec_enemies[static_cast<std::size_t>(geo_sector)].push_back(EnemyUnitEntity{
                        tile, geo_sector, cell.unit->identity, cell.unit->strength, cell.unit->maximum_strength, cat,
                        true});
                    if (cat != ArmyCategory::fort) {
                        const bool is_navy_only = cat == ArmyCategory::navy && !cell.unit->transported;
                        if (!is_navy_only) sec.land_enemy_strength += cell.unit->strength;
                        if (cell.unit->identity != 0) {
                            sec.visible_enemies.push_back(SectorActor{
                                cell.unit->identity, tile, cell.unit->strength, std::max(1, army.movement),
                                is_navy_only, false, id, cat, cell.unit->transported});
                        }
                        if (cell.unit->strength > sec.lead_enemy_strength) {
                            sec.lead_enemy_strength = cell.unit->strength;
                            sec.lead_enemy_unit_id = cell.unit->identity;
                            sec.lead_enemy_tile = tile;
                            sec.lead_enemy_movement = std::max(1, army.movement);
                        }
                    }
                }
            }
            if (cell.country == id && cell.construction && (cell.construction->type != 4 || shortage) && geo_sector >= 0 &&
                geo_sector < sector_count) {
                hostile_targets.push_back(HostileTarget{tile, geo_sector, site_importance(cell), 0});
            } else if (!cell.construction && cell.unit && cell.force_country() == id && geo_sector >= 0 &&
                       geo_sector < sector_count && (battle.victory_mode != 0 || cell.terrain_id == 1)) {
                hostile_targets.push_back(HostileTarget{tile, geo_sector, cell.terrain_id == 1 ? 24 : 28, 0});
            }
        }
    }

    for (const auto& vc : belief.vanished_contacts) {
        if (vc.map_sector < 0 || vc.map_sector >= sector_count || vc.map_tile < 0 || vc.present_prob_permille < 150) {
            continue;
        }
        const int est_str = std::max(1, (vc.discounted_strength * vc.present_prob_permille) / 1000);
        sec_enemies[static_cast<std::size_t>(vc.map_sector)].push_back(EnemyUnitEntity{
            vc.map_tile, vc.map_sector, vc.identity, est_str, std::max(est_str, vc.raw_strength),
            vc.inferred_category, false});
    }

    for (const auto& sb : belief.sector_beliefs) {
        if (sb.sector < 0 || sb.sector >= sector_count) continue;
        auto& sec = sectors[sb.sector];
        sec.summary.estimated_enemy_threat = sb.expected_hidden_strength;
        sec.summary.enemy_threat += sb.expected_hidden_strength;
        sec.hidden_stddev = sb.stddev_hidden_strength;
        sec.unobserved_site_strength = sb.unobserved_site_strength;
        sec.recon_uncertainty = sb.recon_uncertainty;
        sec.posture = sb.posture;
    }

    for (auto& sec : sectors) {
        if (!sec.visible_enemies.empty()) {
            std::sort(sec.visible_enemies.begin(), sec.visible_enemies.end(),
                      [](const SectorActor& a, const SectorActor& b) {
                          return std::tie(b.strength, a.id) < std::tie(a.strength, b.id);
                      });
            std::vector<SectorActor> compact;
            compact.reserve(6);
            int land_cnt = 0;
            int navy_cnt = 0;
            for (const auto& actor : sec.visible_enemies) {
                if (actor.is_navy) {
                    if (navy_cnt < 2) {
                        compact.push_back(actor);
                        ++navy_cnt;
                    }
                } else if (land_cnt < 4) {
                    compact.push_back(actor);
                    ++land_cnt;
                }
            }
            sec.visible_enemies = std::move(compact);
        }
        if (sec.summary.enemy_threat <= 0 && sec.unobserved_site_strength <= 0) {
            sec.summary.intel_confidence = 0;
        } else if (sec.summary.enemy_threat <= 0) {
            sec.summary.intel_confidence = 45;
        } else {
            const int hidden_mass = sec.summary.estimated_enemy_threat + sec.unobserved_site_strength / 2;
            const int total_mass = std::max(1, sec.summary.enemy_threat + sec.unobserved_site_strength / 2);
            sec.summary.intel_confidence = std::clamp(100 - (hidden_mass * 60) / total_mass, 35, 100);
        }
    }

    for (const auto& cargo : board.consignments) {
        if (cargo.country != country) continue;
        const int link = interrupted_link(board, cargo, visible);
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
        sec_cities[static_cast<std::size_t>(city.sector)].push_back(
            FriendlyCityEntity{city.tile, city.sector, city.value, city.nearby_enemy, ratio_threatened});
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
    // Compute connected dry-land components once (O(|V|)) so un-embarked ground formations (!transported, which
    // cannot enter terrain_id == 1 sea hexes per movement.cpp) never target unreachable cross-sea objectives.
    std::vector<int> land_comp(board.tiles.size(), -1);
    {
        int next_comp = 0;
        std::vector<int> bfs;
        bfs.reserve(board.tiles.size());
        for (int start = 0; start < board.grid.tile_count(); ++start) {
            const auto& st_cell = board.tiles[start];
            if (!st_cell.active || st_cell.terrain_id == 1 || land_comp[start] >= 0) continue;
            land_comp[start] = next_comp;
            bfs.clear();
            bfs.push_back(start);
            for (std::size_t head = 0; head < bfs.size(); ++head) {
                const int cur = bfs[head];
                for (int nb : board.grid.neighbors(cur)) {
                    if (nb < 0 || !board.tiles[nb].active || board.tiles[nb].terrain_id == 1 || land_comp[nb] >= 0) {
                        continue;
                    }
                    land_comp[nb] = next_comp;
                    bfs.push_back(nb);
                }
            }
            ++next_comp;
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
            const bool tgt_visible = visible[tgt.tile] > 0;
            const bool tgt_known_unit = tgt_visible && tcell.unit.has_value();
            const bool is_sea_target = tcell.terrain_id == 1;
            if (is_sea_target && !sec.has_naval_force) continue;
            bool tgt_coastal = false;
            if (!is_sea_target) {
                for (int nb : board.grid.neighbors(tgt.tile)) {
                    if (nb >= 0 && board.tiles[nb].active && board.tiles[nb].terrain_id == 1) {
                        tgt_coastal = true;
                        break;
                    }
                }
            }
            if (!is_sea_target && !sec.has_land_force && !(sec.has_naval_force && tgt_coastal && tgt_known_unit)) {
                continue;
            }
            int min_d = 40;
            for (int tile : own_formations) {
                const auto& u = board.tiles[tile].unit;
                if (!u || resolve_unit_sector(board, tile, *u) != s) continue;
                const auto cat = defs.armies.at(u->definition_index).category;
                if (cat == ArmyCategory::fort) continue;
                bool can_engage = false;
                if (is_sea_target) {
                    can_engage = (cat == ArmyCategory::navy || u->transported);
                } else if (cat == ArmyCategory::navy) {
                    can_engage = !sec.has_land_force && tgt_coastal && tgt_known_unit;
                } else {
                    const bool same_landmass =
                        board.tiles[tile].terrain_id != 1 && land_comp[tile] >= 0 &&
                        land_comp[tile] == land_comp[tgt.tile];
                    bool amphib_coastal = false;
                    if (tgt_coastal && !same_landmass && board.tiles[tile].terrain_id != 1 &&
                        (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) &&
                        (nation.transport_technology > 0 || sec.has_naval_force) &&
                        board.grid.distance(tile, tgt.tile) <= 18) {
                        if (sec.has_naval_force) {
                            amphib_coastal = true;
                        } else {
                            for (int nb : board.grid.neighbors(tile)) {
                                if (nb >= 0 && board.tiles[nb].active && board.tiles[nb].terrain_id == 1) {
                                    amphib_coastal = true;
                                    break;
                                }
                            }
                        }
                    }
                    can_engage = u->transported || same_landmass || amphib_coastal;
                }
                if (can_engage) min_d = std::min(min_d, board.grid.distance(tile, tgt.tile));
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
            if (tgt.unobserved_prior > 0) {
                score -= std::min(28, tgt.unobserved_prior / 5);
            }
            if (tcell.construction) {
                score += 4 * tcell.construction->level;
                if (tcell.construction->capital_id >= 0) score += 36;
            } else if (tgt_known_unit && min_d <= 12) {
                score += 42;
            }
            if (tcell.objective == 1) score += 75;
            if (is_sea_target && min_d <= 2 && tgt_known_unit) {
                score += (min_d <= 1 ? 50 : 28);
            }
            // Approach-aware culminating-point stall decay (CALL 20-06 [P13]; Liddell Hart Indirect Approach):
            // decay choked close-contact axes (`stall_threshold = 4` at `min_d <= 3`) while allowing long-range
            // maritime/continental expeditions (`min_d > 5` or actively shrinking approach distance) to complete transit.
            if (!defs.ai_ablation.stall_rot_disabled(country) && !defs.ai_ablation.legacy_eval(country)) {
                if (const auto prev = nation.theater_directives.find(s);
                    prev != nation.theater_directives.end() && prev->second.mission == FrontMission::advance &&
                    prev->second.target == tgt.tile) {
                    const int elapsed = battle.round - prev->second.committed_round;
                    const bool actively_closing =
                        (nation.front.sector == s && nation.front.target == tgt.tile && nation.front.stalled == 0 &&
                         battle.round > nation.front.issued_round);
                    const int stall_threshold = std::clamp(3 + min_d / 2, 4, 9);
                    if (!actively_closing && elapsed >= stall_threshold) {
                        score -= 14 * std::min(12, elapsed - stall_threshold + 1);
                    }
                }
            }
            sec.scored_targets.emplace_back(score, tgt.tile);
            sec_targets[static_cast<std::size_t>(s)].push_back(
                ScoredTargetEntity{tgt.tile, tgt.value, score, tgt.unobserved_prior, min_d});
            if (score > best_target_score) {
                best_target_score = score;
                sec.best_attack_target = tgt.tile;
                sec.attack_value = tgt.value;
                sec.best_target_distance = min_d;
                sec.target_unobserved_prior = tgt.unobserved_prior;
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
            const auto si = static_cast<std::size_t>(sec.summary.sector);
            populate_sector_scsa_subfronts(board, defs, battle, country, visible, land_comp, sec_own_units[si],
                                           sec_cities[si], sec_enemies[si], sec_targets[si], sec_allies[si], sec);
            if (sec.summary.subfront_count == 1) {
                sec.summary.subfronts[0].enemy_strength =
                    std::max(sec.summary.subfronts[0].enemy_strength, sec.summary.enemy_threat);
            }
            sec.commander = evaluate_sector_commander_synergy(board, defs, country, sec.summary.sector);
            if (!defs.ai_ablation.lanchester_uncalibrated(country) && !defs.ai_ablation.legacy_eval(country) &&
                !sec.summary.player_owned && sec.summary.own_units > 0 && sec.summary.suggested_mission == FrontMission::advance) {
                const auto& psf = sec.summary.subfronts[static_cast<std::size_t>(
                    std::clamp(sec.summary.primary_subfront, 0, std::clamp(sec.summary.subfront_count, 1, 2) - 1))];
                const int other_foe =
                    sec.summary.subfront_count == 2
                        ? sec.summary.subfronts[static_cast<std::size_t>(1 - sec.summary.primary_subfront)].enemy_strength
                        : 0;
                const auto fv_urg = build_subfront_combat_features(psf, FrontMission::advance, 0, 0, 1, false,
                                                                   sec.isolated_units, sec.summary.subfront_count,
                                                                   other_foe, sec.target_unobserved_prior);
                const auto pred_urg = default_calibrated_combat_model().predict_all(fv_urg);
                // SCSA breakthrough priority: favor high-capture, low-attrition open axes over choked forts.
                const int scsa_urg_adj = static_cast<int>(std::lround(
                    (static_cast<double>(pred_urg.p_siege_capture) - 0.25) * 44.0 -
                    static_cast<double>(pred_urg.friendly_attrition_mean) * 18.0));
                sec.summary.urgency = std::max(0, sec.summary.urgency + scsa_urg_adj);
            }
            active.push_back(std::move(sec));
        }
    }
    return active;
}

void validate_candidate_feasibility(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                    const std::vector<std::uint8_t>& visible,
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
        if (!defs.ai_ablation.legacy_eval(country) && dir.mission == FrontMission::advance &&
            (dir.target >= board.grid.tile_count() ||
             (is_target_known_non_hostile(board, country, visible, dir.target) &&
              dir.reviewed_round - dir.committed_round >= 2))) {
            cand.feasible = false;
            cand.infeasibility_reason = "non_hostile_advance_target";
            return;
        }
        (void)config;
    }
    if (floor_sum.money > nation.resources.money || floor_sum.industry > nation.resources.industry) {
        cand.feasible = false;
        cand.infeasibility_reason = "budget_floor_exceeds_national_holdings";
    }
}

struct SimSubFront {
    AbstractSubFront state{};
    int initial_own_strength = 0;
    int initial_enemy_strength = 0;
    int pre_reaction_own_strength = 0;
    int initial_supply_health = 100;
    int isolated_units = 0;
    int target_unobserved_prior = 0;
    int commander_attack_mod = 0;
    int commander_defense_mod = 0;
    FrontMission mission = FrontMission::defend;
    float p_front_hold = 1.0f;
    float p_siege_capture = 0.0f;
    float predictive_sigma = 0.05f;
    float advance_momentum_f = 0.0f;
    bool supply_cut = false;
    bool key_city_held = false;
    bool target_captured = false;
};

struct AbstractSectorState {
    const SectorCommanderInfluence* commander = nullptr; // Borrowed from the immutable sector input throughout this search.
    int lead_enemy_strength = 0;
    int sector = -1;
    int own_strength = 0;
    int land_own_strength = 0;
    int initial_own_strength = 0;
    int pre_reaction_own_strength = 0;
    int enemy_strength = 0;
    int land_enemy_strength = 0;
    int allied_strength = 0;
    int supply_health = 100;
    int initial_supply_health = 100;
    int intel_confidence = 100;
    int key_city_value = 0;
    int key_city_defense_permille = 1000;
    int defend_value = 0;
    int attack_target_value = 0;
    int best_attack_target = -1;
    int best_target_distance = 4;
    int target_unobserved_prior = 0;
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
    std::uint64_t land_lead_unit_id = 0;
    int land_lead_tile = -1;
    int land_lead_movement = 2;
    std::uint64_t lead_enemy_unit_id = 0;
    int lead_enemy_tile = -1;
    int lead_enemy_movement = 2;
    std::vector<SectorActor> visible_enemies{};
    std::vector<SectorActor> uncommitted_reserves{};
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
    // SCSA bounded sub-front simulation states (K_max = 2).
    int subfront_count = 1;
    int primary_subfront = 0;
    std::array<SimSubFront, 2> sim_subfronts{};
};

struct AbstractTheaterWorld {
    std::vector<AbstractSectorState> sectors;
    int player_advance_pressure = 0;
    int command_coordination = 0;
    bool legacy_eval = false;
    bool use_bayesian_eval = true;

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

void sync_sector_totals_from_subfronts(AbstractSectorState& st) noexcept {
    int own_sum = 0;
    int foe_sum = 0;
    int sup_sum = 0;
    bool any_city_held = false;
    bool any_target_cap = false;
    bool any_sup_cut = false;
    const int n = std::clamp(st.subfront_count, 1, 2);
    for (int k = 0; k < n; ++k) {
        const auto& ssf = st.sim_subfronts[static_cast<std::size_t>(k)];
        own_sum += ssf.state.own_strength;
        foe_sum += ssf.state.enemy_strength;
        sup_sum += ssf.state.supply_health;
        if (ssf.key_city_held) any_city_held = true;
        if (ssf.target_captured) any_target_cap = true;
        if (ssf.supply_cut) any_sup_cut = true;
    }
    st.own_strength = own_sum;
    st.enemy_strength = foe_sum;
    st.supply_health = sup_sum / n;
    const auto& pri = st.sim_subfronts[static_cast<std::size_t>(std::clamp(st.primary_subfront, 0, n - 1))];
    st.key_city_held = (pri.state.key_city_tile >= 0) ? pri.key_city_held : any_city_held;
    st.target_captured = pri.target_captured || any_target_cap;
    st.supply_cut = any_sup_cut;
    st.advance_momentum = static_cast<int>(std::lround(pri.advance_momentum_f));
}

void update_subfront_bayesian(SimSubFront& ssf, int subfront_count, int secondary_enemy_pressure, int march_turns,
                              bool pure_naval_vs_land, bool stalled_same_target, bool apply_attrition) noexcept {
    const auto fv = build_subfront_combat_features(
        ssf.state, ssf.mission, ssf.commander_attack_mod, ssf.commander_defense_mod, march_turns, ssf.supply_cut,
        ssf.isolated_units, subfront_count, secondary_enemy_pressure, ssf.target_unobserved_prior);
    const auto pred = default_calibrated_combat_model().predict_all(fv);
    ssf.predictive_sigma = pred.combined_epistemic_sigma();

    // Smooth calibrated front-hold probability.
    const int eff_own = ssf.state.own_strength + ssf.state.allied_strength / 2;
    const float threatened_outnumbered_ratio =
        (ssf.state.city_threatened && ssf.state.enemy_strength > eff_own)
            ? std::clamp(static_cast<float>(eff_own + 30) / static_cast<float>(ssf.state.enemy_strength + 30), 0.25f,
                         1.0f)
            : 1.0f;
    if (ssf.state.key_city_tile < 0) {
        ssf.p_front_hold = 0.0f;
        ssf.key_city_held = false;
    } else if (!ssf.state.city_threatened && ssf.state.enemy_strength <= 0) {
        ssf.p_front_hold = 0.99f;
        ssf.key_city_held = true;
    } else if (!ssf.state.city_threatened) {
        ssf.p_front_hold = std::clamp(0.55f + 0.44f * pred.p_front_hold, 0.55f, 0.99f);
        ssf.key_city_held = true;
    } else {
        float ph = std::clamp(pred.p_front_hold, 0.02f, 0.98f);
        if (ssf.state.own_strength <= 0 && ssf.state.allied_strength <= 0) {
            ph = std::min(ph, 0.08f);
        } else if (ssf.mission == FrontMission::advance && threatened_outnumbered_ratio < 1.0f) {
            // Leaving a besieged home city undermanned to pursue an outnumbered offensive exposes the garrison.
            ph = std::clamp(ph * (0.35f + 0.65f * threatened_outnumbered_ratio), 0.04f, ph);
        } else if (ssf.mission == FrontMission::defend) {
            // Active garrison posture corrects mild observational selection bias on defend missions.
            ph = std::clamp(ph + 0.08f * (1.0f - ph), 0.02f, 0.99f);
        }
        ssf.p_front_hold = ph;
        ssf.key_city_held = (ph >= 0.50f);
    }

    // Smooth calibrated siege capture probability.
    if (ssf.mission == FrontMission::advance && ssf.state.target_tile >= 0 && eff_own >= 30) {
        float pc = pred.p_siege_capture;
        if (pure_naval_vs_land) pc *= 0.15f;
        if (stalled_same_target) pc *= 0.35f;
        if (threatened_outnumbered_ratio < 1.0f) pc *= threatened_outnumbered_ratio;
        ssf.p_siege_capture = std::clamp(pc, 0.0f, 0.98f);
        ssf.target_captured = (ssf.p_siege_capture >= 0.50f);
        const float horiz_scale = march_turns <= 2 ? 1.0f : (1.0f / (1.0f + 0.22f * static_cast<float>(march_turns - 2)));
        const float force_mom_scale =
            ssf.state.enemy_strength > 0
                ? std::clamp(static_cast<float>(eff_own + 30) / static_cast<float>(ssf.state.enemy_strength + 30),
                             0.20f, 1.25f)
                : 1.0f;
        ssf.advance_momentum_f =
            (16.0f + 0.25f * static_cast<float>(ssf.state.attack_target_value)) *
            ssf.p_siege_capture * horiz_scale * force_mom_scale * threatened_outnumbered_ratio *
            (pure_naval_vs_land ? 0.35f : 1.0f);
    } else {
        ssf.p_siege_capture = 0.0f;
        ssf.target_captured = false;
        ssf.advance_momentum_f = 0.0f;
    }

    if (apply_attrition) {
        float own_loss = std::clamp(pred.friendly_attrition_mean, 0.0f, 0.85f);
        float foe_loss = std::clamp(pred.enemy_attrition_mean, 0.0f, 0.85f);
        if (ssf.state.enemy_strength <= 0 && ssf.target_unobserved_prior <= 0) {
            own_loss *= 0.12f;
            foe_loss = 0.0f;
        } else if (ssf.mission == FrontMission::regroup) {
            own_loss *= 0.35f;
            foe_loss *= 0.25f;
        } else if (ssf.mission == FrontMission::restore_supply) {
            own_loss *= 0.45f;
            foe_loss *= 0.35f;
        }
        ssf.state.own_strength =
            std::max(0, static_cast<int>(std::lround(static_cast<double>(ssf.state.own_strength) * (1.0 - own_loss))));
        ssf.state.enemy_strength =
            std::max(0, static_cast<int>(std::lround(static_cast<double>(ssf.state.enemy_strength) * (1.0 - foe_loss))));
    }
}

struct ReachableActor {
    std::uint64_t id = 0;
    int tile = -1;
    int strength = 0;
    int eta = 99;
    bool is_virtual = false;
    int owner = -1;
    ArmyCategory category = ArmyCategory::infantry;
    int movement = 6;
    bool transported = false;
};

struct SimulatedReaction {
    OpponentResponse response{};
    AbstractTheaterWorld world{};
    int post_reaction_eval = 0;
    ReachableActor actor{};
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

int evaluate_abstract_world(const AbstractTheaterWorld& world, const CombatDefinitions& defs, int country,
                            const CombatCountrySnapshot& nation) {
    OpeningDoctrine active_doctrine = nation.opening_doctrine;
    if (const auto ov = defs.ai_ablation.seat_style_overrides.find(country);
        ov != defs.ai_ablation.seat_style_overrides.end() && ov->second.forced_doctrine.has_value()) {
        active_doctrine = *ov->second.forced_doctrine;
    }
    const DoctrineWeightProfile resolved = resolve_doctrine_profile(defs, nation, country);
    const DoctrineWeightProfile base_prof = default_doctrine_profile(active_doctrine);
    const int d_off = resolved.offense_tempo - base_prof.offense_tempo;
    const int d_def = resolved.depth_defense - base_prof.depth_defense;
    const int d_siege = resolved.siege_concentration - base_prof.siege_concentration;
    const int d_amph = resolved.amphibious_projection - base_prof.amphibious_projection;
    const int d_coal = resolved.coalition_aid_priority - base_prof.coalition_aid_priority;
    const int d_econ = resolved.economic_development - base_prof.economic_development;
    const int d_res = resolved.reserve_retention - base_prof.reserve_retention;
    const int d_flank = resolved.flank_maneuver - base_prof.flank_maneuver;
    const bool has_custom_style =
        (d_off | d_def | d_siege | d_amph | d_coal | d_econ | d_res | d_flank) != 0;

    if (world.use_bayesian_eval && !world.legacy_eval) {
        double score_d = static_cast<double>(world.command_coordination);
        for (const auto& s : world.sectors) {
            if (s.player_owned) continue;
            const int n_sf = std::clamp(s.subfront_count, 1, 2);
            const double lambda_risk_local =
                (s.commander && s.commander->lead_commander_id >= 0)
                    ? std::clamp(0.18 - 0.03 * static_cast<double>(s.commander->traits.risk_appetite), 0.10, 0.28)
                    : 0.18;

            for (int k = 0; k < n_sf; ++k) {
                const auto& ssf = s.sim_subfronts[static_cast<std::size_t>(k)];
                const auto& sf = ssf.state;

                // 1. V_hold: Smooth expected key-city survival value (invariant hold_gain so Ply-2 never rewards threats!).
                if (sf.key_city_tile >= 0) {
                    const double hold_gain = 40.0 + static_cast<double>(sf.key_city_value);
                    const double loss_pen = 80.0 + static_cast<double>(sf.key_city_value);
                    score_d += static_cast<double>(ssf.p_front_hold) * hold_gain -
                               (1.0 - static_cast<double>(ssf.p_front_hold)) * loss_pen;
                }

                // 2. V_cap: Smooth expected objective capture + momentum value.
                if (ssf.mission == FrontMission::advance && sf.target_tile >= 0) {
                    const double cap_val = 52.0 + static_cast<double>(sf.attack_target_value);
                    score_d += static_cast<double>(ssf.p_siege_capture) * cap_val +
                               static_cast<double>(ssf.advance_momentum_f);
                }
                const int eff_own_sf = sf.own_strength + sf.allied_strength / 2;
                if (!sf.city_threatened && sf.suggested_mission == FrontMission::advance &&
                    eff_own_sf >= sf.enemy_strength &&
                    (ssf.mission == FrontMission::defend || ssf.mission == FrontMission::regroup)) {
                    score_d -= 18.0;
                }

                // 3. V_force: Smooth log-ratio combat balance + calibrated net casualty exchange (own + foe attrition).
                if (sf.enemy_strength > 0) {
                    const double eff_own = static_cast<double>(sf.own_strength) + 0.5 * static_cast<double>(sf.allied_strength);
                    const double foe_d = static_cast<double>(sf.enemy_strength);
                    const double log_r = std::log((eff_own + 30.0) / (foe_d + 30.0));
                    score_d += 36.0 * std::tanh(log_r * 1.15);
                    score_d += std::clamp((eff_own - foe_d) / 14.0, -40.0, 40.0);
                } else {
                    score_d += std::min(22.0, static_cast<double>(sf.own_strength) / 18.0);
                }
                const double own_delta = static_cast<double>(sf.own_strength - ssf.initial_own_strength);
                const double raw_foe_lost =
                    std::max(0.0, static_cast<double>(ssf.initial_enemy_strength - sf.enemy_strength));
                // Bound attributed enemy casualties by our own engaged combat mass so a small screen never gets
                // rewarded for advancing into an overwhelming stack purely from large-denominator enemy attrition.
                const double credited_foe_lost =
                    std::min(raw_foe_lost, static_cast<double>(std::max(0, ssf.initial_own_strength)) * 0.85);
                score_d += std::clamp((own_delta + 0.5 * credited_foe_lost) / 6.0, -55.0, 55.0);

                // 4. V_sup: Supply continuity & isolation avoidance.
                score_d += static_cast<double>(sf.supply_health) / 3.0;
                if (ssf.supply_cut) score_d -= 45.0;

                // 5. Posterior predictive epistemic risk penalty (-lambda_risk * stakes * sigma).
                const double stakes =
                    std::min(160.0, (sf.key_city_tile >= 0 ? static_cast<double>(sf.key_city_value) : 20.0) +
                                        (ssf.mission == FrontMission::advance ? static_cast<double>(sf.attack_target_value)
                                                                              : 0.0));
                score_d -= lambda_risk_local * stakes * static_cast<double>(ssf.predictive_sigma);
            }

            if (s.home_thinned_amount > 0 && s.enemy_strength > 0 && s.own_strength < s.enemy_strength) {
                score_d -= std::min(48.0, static_cast<double>(s.home_thinned_amount) / 5.0);
            }
            score_d += std::min(12.0, static_cast<double>(s.uncommitted_reserve_strength) / 28.0);
            if (s.mission == FrontMission::advance && world.player_advance_pressure > 0 && s.committed_in_strength > 0) {
                score_d += std::min(24.0, static_cast<double>(world.player_advance_pressure) / 2.0);
            }

            // Smooth doctrine & style preferences anchored on primary sub-front probabilities.
            const auto& pri_ssf = s.sim_subfronts[static_cast<std::size_t>(std::clamp(s.primary_subfront, 0, n_sf - 1))];
            const double p_cap = static_cast<double>(pri_ssf.p_siege_capture);
            const double p_hold = static_cast<double>(pri_ssf.p_front_hold);
            if (s.sector == nation.strategic_bias_sector && s.mission == FrontMission::advance) score_d += 12.0;
            switch (active_doctrine) {
            case OpeningDoctrine::balanced: break;
            case OpeningDoctrine::continental_push:
                if (s.mission == FrontMission::advance) score_d += 10.0 + 8.0 * p_cap;
                else if (s.mission == FrontMission::defend) score_d -= 4.0;
                break;
            case OpeningDoctrine::defensive_depth:
                if (s.mission == FrontMission::defend) score_d += 6.0 + 8.0 * p_hold;
                else if (s.mission == FrontMission::regroup) score_d += 8.0;
                break;
            case OpeningDoctrine::maritime_flank:
                if (s.has_naval_force && (s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                    score_d += 14.0 + 8.0 * p_cap;
                }
                break;
            case OpeningDoctrine::coalition_support:
                if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) score_d += 10.0;
                if (!s.supply_cut) score_d += 8.0;
                break;
            }
            if (has_custom_style) {
                if (s.mission == FrontMission::advance) {
                    score_d += static_cast<double>(d_off) * (12.0 + 10.0 * p_cap) / 100.0;
                    if (s.committed_in_strength > 0) score_d += static_cast<double>(d_siege) * 12.0 / 100.0;
                    if (s.sector == nation.strategic_bias_sector || s.committed_in_strength > 0) {
                        score_d += static_cast<double>(d_flank) * 10.0 / 100.0;
                    }
                } else if (s.mission == FrontMission::defend) {
                    score_d += static_cast<double>(d_def) * (8.0 + 10.0 * p_hold) / 100.0;
                } else if (s.mission == FrontMission::regroup) {
                    score_d += static_cast<double>(d_def * 10 + d_econ * 10) / 100.0;
                }
                if (s.has_naval_force && (s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                    score_d += static_cast<double>(d_amph) * (14.0 + 8.0 * p_cap) / 100.0;
                }
                if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) {
                    score_d += static_cast<double>(d_coal) * 12.0 / 100.0;
                }
                if (!s.supply_cut) {
                    score_d += static_cast<double>(d_econ) * 8.0 / 100.0;
                }
                score_d += static_cast<double>(d_res) * std::min(16.0, static_cast<double>(s.uncommitted_reserve_strength) / 20.0) / 100.0;
            }
        }
        return static_cast<int>(std::lround(score_d));
    }

    int score = world.command_coordination;
    for (const auto& s : world.sectors) {
        if (s.player_owned) continue;
        // Material & territorial survival value from mutated forward world state (legacy Lanchester path).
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

        // Opening doctrine preferences evaluate against concrete projected action differentials
        // (ensuring bounded-floor StrategyRandom choices survive dynamic scoring without overriding capital survival
        // or drowning out commander-synergy tipping points).
        if (s.sector == nation.strategic_bias_sector && s.mission == FrontMission::advance) score += 10;
        switch (active_doctrine) {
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
            if (s.has_naval_force && (world.legacy_eval || s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                score += 14 + (s.target_captured ? 8 : 0);
            }
            break;
        case OpeningDoctrine::coalition_support:
            if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) score += 10;
            if (!s.supply_cut) score += 8;
            break;
        }
        if (has_custom_style) {
            if (s.mission == FrontMission::advance) {
                score += (d_off * (s.target_captured ? 22 : 12)) / 100;
                if (s.committed_in_strength > 0) score += (d_siege * 12) / 100;
                if (s.sector == nation.strategic_bias_sector || s.committed_in_strength > 0) {
                    score += (d_flank * 10) / 100;
                }
            } else if (s.mission == FrontMission::defend) {
                score += (d_def * (s.key_city_held ? 18 : 8)) / 100;
            } else if (s.mission == FrontMission::regroup) {
                score += (d_def * 10 + d_econ * 10) / 100;
            }
            if (s.has_naval_force && (s.mission == FrontMission::advance || s.committed_in_strength > 0)) {
                score += (d_amph * (s.target_captured ? 22 : 14)) / 100;
            }
            if (world.player_advance_pressure > 0 || s.committed_in_strength > 0) {
                score += (d_coal * 12) / 100;
            }
            if (!s.supply_cut) {
                score += (d_econ * 8) / 100;
            }
            score += (d_res * std::min(16, s.uncommitted_reserve_strength / 20)) / 100;
        }
    }
    return score;
}

AbstractTheaterWorld build_initial_world(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                         const std::vector<SectorData>& active_sectors) {
    AbstractTheaterWorld world;
    world.legacy_eval = defs.ai_ablation.legacy_eval(country);
    world.use_bayesian_eval = !world.legacy_eval && !defs.ai_ablation.lanchester_uncalibrated(country);
    for (const auto& s : active_sectors) {
        if (s.summary.player_owned) {
            world.player_advance_pressure += s.summary.player_advance_pressure;
        }
        AbstractSectorState st;
        st.sector = s.summary.sector;
        st.commander = &s.commander;
        st.own_strength = s.summary.own_strength;
        st.land_own_strength = s.land_own_strength;
        st.initial_own_strength = s.summary.own_strength;
        st.pre_reaction_own_strength = s.summary.own_strength;
        st.enemy_strength = s.summary.enemy_threat;
        st.land_enemy_strength = s.land_enemy_strength;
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
        st.best_attack_target = s.best_attack_target;
        st.best_target_distance = s.best_target_distance;
        st.target_unobserved_prior = s.target_unobserved_prior;
        st.depth_fallback_value = s.depth_fallback_value;
        st.depth_fallback_tile =
            world.use_bayesian_eval
                ? s.depth_fallback_tile
                : (s.depth_fallback_tile >= 0 ? s.depth_fallback_tile : s.summary.key_city);
        st.interrupted_link_tile = s.interrupted_link_tile;
        st.lead_own_unit_id = s.lead_own_unit_id;
        st.lead_own_tile = s.lead_own_tile;
        st.lead_own_movement = s.lead_own_movement;
        st.land_lead_unit_id = s.land_lead_unit_id;
        st.land_lead_tile = s.land_lead_tile;
        st.land_lead_movement = s.land_lead_movement;
        st.lead_enemy_unit_id = s.lead_enemy_unit_id;
        st.lead_enemy_tile = s.lead_enemy_tile;
        st.lead_enemy_strength = s.lead_enemy_strength;
        st.lead_enemy_movement = s.lead_enemy_movement;
        st.visible_enemies = s.visible_enemies;
        st.suggested_mission = s.summary.suggested_mission;
        st.player_owned = s.summary.player_owned;
        st.has_naval_force = s.has_naval_force;
        st.key_city_held = st.key_city_tile >= 0;
        st.city_threatened = s.best_defend_city >= 0;
        st.initial_key_city_held = st.key_city_held;
        st.supply_cut = s.has_interrupted_link;
        st.national_shortage = s.national_shortage;

        st.subfront_count = std::clamp(s.summary.subfront_count, 1, 2);
        st.primary_subfront = std::clamp(s.summary.primary_subfront, 0, st.subfront_count - 1);
        for (int k = 0; k < st.subfront_count; ++k) {
            auto& ssf = st.sim_subfronts[static_cast<std::size_t>(k)];
            ssf.state = s.summary.subfronts[static_cast<std::size_t>(k)];
            ssf.initial_own_strength = ssf.state.own_strength;
            ssf.initial_enemy_strength = ssf.state.enemy_strength;
            ssf.pre_reaction_own_strength = ssf.state.own_strength;
            ssf.initial_supply_health = ssf.state.supply_health;
            ssf.isolated_units = s.subfront_isolated_units[static_cast<std::size_t>(k)];
            ssf.target_unobserved_prior = s.subfront_target_unobserved_prior[static_cast<std::size_t>(k)];
            ssf.mission = ssf.state.suggested_mission;
            ssf.supply_cut = s.has_interrupted_link && (k == st.primary_subfront);
            ssf.key_city_held = ssf.state.key_city_tile >= 0;
            ssf.p_front_hold = ssf.key_city_held ? 0.90f : 0.0f;
            if (ssf.state.attack_target_value <= 0) ssf.state.attack_target_value = 20;
        }
        world.sectors.push_back(std::move(st));
    }
    return world;
}

struct DeterminizedWorld {
    std::string name{};
    int weight_permille = 1000;
    AbstractTheaterWorld base_world{};
};

std::vector<DeterminizedWorld> build_determinized_worlds(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                         int country, const std::vector<SectorData>& active_sectors,
                                                         const TheaterBeliefState& belief, int num_determinizations) {
    AbstractTheaterWorld nominal_initial = build_initial_world(board, defs, country, active_sectors);
    if (num_determinizations <= 1) {
        return {DeterminizedWorld{"nominal_map", 1000, std::move(nominal_initial)}};
    }

    // Build a clean observed-only base template before populating each determinization's hidden actors.
    AbstractTheaterWorld observed_base = nominal_initial;
    for (std::size_t i = 0; i < active_sectors.size(); ++i) {
        auto& st = observed_base.sectors[i];
        st.enemy_strength = active_sectors[i].observed_enemy_strength;
        st.land_enemy_strength = active_sectors[i].land_enemy_strength;
        st.visible_enemies = active_sectors[i].visible_enemies;
        for (int k = 0; k < st.subfront_count; ++k) {
            auto& ssf = st.sim_subfronts[static_cast<std::size_t>(k)];
            ssf.state.enemy_strength = ssf.state.observed_enemy_strength;
        }
    }

    int max_offense_prob = 0;
    int max_amphib_prob = 0;
    for (const auto& s : active_sectors) {
        if (s.summary.player_owned) continue;
        max_offense_prob = std::max(max_offense_prob,
                                    s.posture.prob_permille[static_cast<std::size_t>(EnemyPosture::massing_offense)]);
        max_amphib_prob = std::max(max_amphib_prob,
                                   s.posture.prob_permille[static_cast<std::size_t>(EnemyPosture::amphibious_staging)]);
    }

    auto add_ghost_contact = [&](AbstractTheaterWorld& w, const PropagatedContact& vc, int tile, int strength,
                                 bool threaten_nearby_city) {
        if (tile < 0 || tile >= board.grid.tile_count() || strength <= 0) return;
        const int sec_id = site_sector(board, tile);
        auto* st = w.find(sec_id);
        if (!st) {
            // Fall back to the nearest active AI sector within operational reach if contact is on a border tile.
            int best_d = 999;
            for (auto& cand : w.sectors) {
                if (cand.player_owned) continue;
                const int anchor = cand.key_city_tile >= 0 ? cand.key_city_tile : cand.best_attack_target;
                if (anchor < 0) continue;
                const int d = board.grid.distance(tile, anchor);
                if (d < best_d && d <= 8) {
                    best_d = d;
                    st = &cand;
                }
            }
        }
        if (!st || st->player_owned) return;
        const bool is_navy_only = vc.inferred_category == ArmyCategory::navy && !vc.transported;
        st->enemy_strength += strength;
        if (!is_navy_only) st->land_enemy_strength += strength;
        int sf_idx = 0;
        if (st->subfront_count == 2) {
            const int a0 = st->sim_subfronts[0].state.anchor_tile;
            const int a1 = st->sim_subfronts[1].state.anchor_tile;
            if (a0 >= 0 && a1 >= 0 && board.grid.distance(tile, a1) < board.grid.distance(tile, a0)) {
                sf_idx = 1;
            }
        }
        auto& ssf = st->sim_subfronts[static_cast<std::size_t>(sf_idx)];
        ssf.state.enemy_strength += strength;
        adjust_arms_for_reserve(ssf.state.enemy_arms, vc.inferred_category, strength);
        if (st->visible_enemies.size() < 10) {
            st->visible_enemies.push_back(SectorActor{vc.identity, tile, strength, std::max(1, vc.inferred_movement),
                                                      is_navy_only, true, vc.owner, vc.inferred_category,
                                                      vc.transported});
        }
        if (threaten_nearby_city && st->key_city_tile >= 0 && !is_navy_only &&
            board.grid.distance(tile, st->key_city_tile) <= 4) {
            st->city_threatened = true;
        }
        if (threaten_nearby_city && ssf.state.key_city_tile >= 0 && !is_navy_only &&
            board.grid.distance(tile, ssf.state.key_city_tile) <= 4) {
            ssf.state.city_threatened = true;
        }
    };

    auto scale_unobserved_sites = [&](AbstractTheaterWorld& w, int scale_pct, bool inject_garrison_ghosts) {
        for (std::size_t i = 0; i < active_sectors.size(); ++i) {
            auto& st = w.sectors[i];
            if (st.player_owned) continue;
            const auto& sd = active_sectors[i];
            st.target_unobserved_prior = (sd.target_unobserved_prior * scale_pct) / 100;
            for (int k = 0; k < st.subfront_count; ++k) {
                st.sim_subfronts[static_cast<std::size_t>(k)].target_unobserved_prior =
                    (sd.subfront_target_unobserved_prior[static_cast<std::size_t>(k)] * scale_pct) / 100;
            }
            if (inject_garrison_ghosts && sd.primary_unobserved_site_tile >= 0 && st.target_unobserved_prior >= 50) {
                const int site_tile = sd.primary_unobserved_site_tile;
                const auto& scell = board.tiles[site_tile];
                if (scell.country && countries_hostile(board, country, *scell.country)) {
                    bool covered = false;
                    for (const auto& act : st.visible_enemies) {
                        if (act.tile >= 0 && board.grid.distance(act.tile, site_tile) <= 2) {
                            covered = true;
                            break;
                        }
                    }
                    if (!covered && st.visible_enemies.size() < 10) {
                        st.visible_enemies.push_back(SectorActor{
                            kSyntheticGhostBit | static_cast<std::uint64_t>(site_tile), site_tile,
                            st.target_unobserved_prior, 6, false, true, *scell.country, ArmyCategory::infantry, false});
                    }
                }
            }
        }
    };

    std::vector<DeterminizedWorld> dets;
    dets.reserve(static_cast<std::size_t>(num_determinizations));

    // W0: Nominal / MAP Belief
    {
        DeterminizedWorld w0{"nominal_map", 400, observed_base};
        for (const auto& vc : belief.vanished_contacts) {
            if (vc.map_tile < 0 || vc.present_prob_permille < 150) continue;
            const int str = vc.present_prob_permille >= 450
                                ? vc.discounted_strength
                                : (vc.discounted_strength * vc.present_prob_permille) / 1000;
            add_ghost_contact(w0.base_world, vc, vc.map_tile, str, false);
        }
        scale_unobserved_sites(w0.base_world, 100, false);
        dets.push_back(std::move(w0));
    }

    // W1: Worst-Case Flank / Ambush
    {
        DeterminizedWorld w1{"flank_ambush", 240 + (80 * max_offense_prob) / 1000, observed_base};
        for (const auto& vc : belief.vanished_contacts) {
            if (vc.present_prob_permille < 150) continue;
            int chosen_tile = vc.map_tile;
            int best_dist = std::numeric_limits<int>::max();
            for (const auto& cm : vc.distribution) {
                if (cm.prob_permille < 50 || cm.tile < 0) continue;
                for (const auto& sd : active_sectors) {
                    if (sd.summary.player_owned) continue;
                    const int key = sd.summary.key_city;
                    const int tgt = sd.best_attack_target;
                    int d = 999;
                    if (key >= 0) d = std::min(d, board.grid.distance(cm.tile, key));
                    if (tgt >= 0) d = std::min(d, board.grid.distance(cm.tile, tgt) + 1);
                    if (d < best_dist || (d == best_dist && cm.tile < chosen_tile)) {
                        best_dist = d;
                        chosen_tile = cm.tile;
                    }
                }
            }
            const int str = (vc.discounted_strength * 110) / 100;
            add_ghost_contact(w1.base_world, vc, chosen_tile, str, true);
        }
        scale_unobserved_sites(w1.base_world, 135, true);
        dets.push_back(std::move(w1));
    }

    // W2: Mobile Cross-Sector Redeployment
    {
        DeterminizedWorld w2{"cross_sector_shift", 180, observed_base};
        for (const auto& vc : belief.vanished_contacts) {
            if (vc.present_prob_permille < 150) continue;
            int shift_tile = -1;
            int best_prob = -1;
            for (const auto& cm : vc.distribution) {
                if (cm.prob_permille < 50 || cm.tile < 0 || cm.sector == vc.map_sector) continue;
                const auto* sec_ptr = w2.base_world.find(cm.sector);
                if (!sec_ptr || sec_ptr->player_owned) continue;
                if (cm.prob_permille > best_prob || (cm.prob_permille == best_prob && cm.tile < shift_tile)) {
                    best_prob = cm.prob_permille;
                    shift_tile = cm.tile;
                }
            }
            if (shift_tile < 0) shift_tile = vc.map_tile;
            add_ghost_contact(w2.base_world, vc, shift_tile, vc.discounted_strength, true);
        }
        scale_unobserved_sites(w2.base_world, 105, false);
        dets.push_back(std::move(w2));
    }

    if (num_determinizations >= 5) {
        // W3: Optimistic / Attrited
        {
            DeterminizedWorld w3{"optimistic_attrited", 90, observed_base};
            for (const auto& vc : belief.vanished_contacts) {
                if (vc.map_tile < 0 || vc.present_prob_permille <= 750) continue;
                add_ghost_contact(w3.base_world, vc, vc.map_tile, (vc.discounted_strength * 85) / 100, false);
            }
            scale_unobserved_sites(w3.base_world, 65, false);
            dets.push_back(std::move(w3));
        }

        // W4: Seeded Posterior / Amphibious Draw (local SplitMix64 from info_set_hash, zero global RNG mutation!)
        {
            DeterminizedWorld w4{"posterior_amphibious", 90 + (80 * max_amphib_prob) / 1000, observed_base};
            std::uint64_t rng_state = belief.info_set_hash ^ 0xA5A5A5A55A5A5A5AULL;
            for (const auto& vc : belief.vanished_contacts) {
                if (vc.distribution.empty() || vc.present_prob_permille < 150) continue;
                int sampled_tile = vc.map_tile;
                bool amphibious_bias = false;
                for (const auto& sd : active_sectors) {
                    if (sd.summary.sector == vc.map_sector &&
                        sd.posture.map_posture == EnemyPosture::amphibious_staging) {
                        amphibious_bias = true;
                        break;
                    }
                }
                if (amphibious_bias) {
                    int best_coast_prob = -1;
                    for (const auto& cm : vc.distribution) {
                        const auto& tc = board.tiles[cm.tile];
                        const bool sea_or_port =
                            tc.terrain_id == 1 || (tc.construction && tc.construction->type == 3);
                        if (sea_or_port && cm.prob_permille > best_coast_prob) {
                            best_coast_prob = cm.prob_permille;
                            sampled_tile = cm.tile;
                        }
                    }
                } else {
                    int total_p = 0;
                    for (const auto& cm : vc.distribution) total_p += cm.prob_permille;
                    if (total_p > 0) {
                        const int draw = static_cast<int>(splitmix64_next(rng_state) % static_cast<std::uint64_t>(total_p));
                        int acc = 0;
                        for (const auto& cm : vc.distribution) {
                            acc += cm.prob_permille;
                            if (draw < acc) {
                                sampled_tile = cm.tile;
                                break;
                            }
                        }
                    }
                }
                add_ghost_contact(w4.base_world, vc, sampled_tile, vc.discounted_strength, false);
            }
            scale_unobserved_sites(w4.base_world, 100, false);
            dets.push_back(std::move(w4));
        }
    }

    // Normalize weights to sum to 1000.
    int weight_sum = 0;
    for (const auto& d : dets) weight_sum += d.weight_permille;
    if (weight_sum > 0) {
        int assigned = 0;
        for (std::size_t i = 0; i < dets.size(); ++i) {
            dets[i].weight_permille = (dets[i].weight_permille * 1000) / weight_sum;
            assigned += dets[i].weight_permille;
        }
        dets[0].weight_permille += (1000 - assigned);
    }
    return dets;
}

std::pair<AbstractTheaterWorld, int> simulate_friendly_action_on_world(
    const CombatSnapshot& board, const CombatDefinitions& defs, int battle_round, int country,
    const std::vector<std::uint8_t>& visible, const AbstractTheaterWorld& base_world,
    const std::vector<ReserveUnit>& reserve_pool, const std::map<std::uint64_t, ReserveUnit>& by_id,
    ReachabilityCache& reach_cache, const JointSearchConfig& config, JointCandidate& cand,
    std::vector<std::string>& commander_notes) {
    const auto& nation = board.countries.at(country);
    const bool calibrated = !defs.ai_ablation.legacy_eval(country);
    AbstractTheaterWorld world = base_world;
    for (auto& sec_st : world.sectors) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(k)];
            ssf.initial_enemy_strength = ssf.state.enemy_strength;
        }
    }
    std::set<std::uint64_t> committed;

    auto nearest_subfront_idx = [&](const AbstractSectorState& sec_st, int tile) -> int {
        if (sec_st.subfront_count <= 1 || tile < 0 || tile >= board.grid.tile_count()) return 0;
        const int a0 = sec_st.sim_subfronts[0].state.anchor_tile;
        const int a1 = sec_st.sim_subfronts[1].state.anchor_tile;
        if (a0 >= 0 && a1 >= 0 && board.grid.distance(tile, a1) < board.grid.distance(tile, a0)) return 1;
        return 0;
    };

    // 1. Apply explicit cross-theater and intratheater reserve movements with ETA attenuation and home debit.
    //    Under SCSA, directives and incoming reserves route strictly to `primary_subfront` (no teleportation!).
    for (const auto& dir : cand.directives) {
        auto* dst = world.find(dir.sector);
        if (!dst) continue;
        dst->mission = dir.mission;
        dst->priority = dir.priority;
        dst->target_tile = dir.target;
        const int pri_idx = std::clamp(dst->primary_subfront, 0, std::clamp(dst->subfront_count, 1, 2) - 1);
        auto& pri_ssf = dst->sim_subfronts[static_cast<std::size_t>(pri_idx)];
        pri_ssf.mission = dir.mission;
        const bool has_target = dir.target >= 0 && dir.target < board.grid.tile_count();
        if (has_target && dir.mission == FrontMission::advance) {
            const int imp = site_importance(board.tiles[dir.target]);
            dst->attack_target_value = std::max(dst->attack_target_value, imp);
            if (dir.target != pri_ssf.state.target_tile) {
                pri_ssf.state.target_tile = dir.target;
                pri_ssf.state.attack_target_value = std::max(20, imp);
                const auto& tcell = board.tiles[static_cast<std::size_t>(dir.target)];
                if (tcell.construction && tcell.construction->type != 4) {
                    pri_ssf.state.geometry.target_fort_level = std::clamp(static_cast<int>(tcell.construction->level), 0, 6);
                    const bool vis_t = is_tile_directly_visible(board, visible, dir.target);
                    pri_ssf.state.geometry.target_fort_durability_pct =
                        (!board.dynamic_battlefield || !vis_t)
                            ? 100
                            : std::clamp(static_cast<int>(tcell.construction->durability), 0, 100);
                } else {
                    pri_ssf.state.geometry.target_fort_level = 0;
                    pri_ssf.state.geometry.target_fort_durability_pct = 100;
                }
            } else {
                pri_ssf.state.attack_target_value = std::max(pri_ssf.state.attack_target_value, imp);
            }
        }
        for (const auto rid : dir.assigned_reserves) {
            committed.insert(rid);
            const auto found = by_id.find(rid);
            if (found == by_id.end()) continue;
            const auto& res = found->second;
            const bool res_can_land =
                res.category != ArmyCategory::navy ||
                (board.tiles[res.tile].unit && board.tiles[res.tile].unit->transported);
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
                if (res_can_land) dst->land_own_strength += effective_add;
                pri_ssf.state.own_strength += effective_add;
                adjust_arms_for_reserve(pri_ssf.state.own_arms, res.category, effective_add);
                if (auto* home = world.find(res.home_sector)) {
                    home->own_strength = std::max(0, home->own_strength - res.strength);
                    if (res_can_land) home->land_own_strength = std::max(0, home->land_own_strength - res.strength);
                    home->home_thinned_amount += res.strength;
                    const int hsf = nearest_subfront_idx(*home, res.tile);
                    auto& home_ssf = home->sim_subfronts[static_cast<std::size_t>(hsf)];
                    home_ssf.state.own_strength = std::max(0, home_ssf.state.own_strength - res.strength);
                    adjust_arms_for_reserve(home_ssf.state.own_arms, res.category, -res.strength);
                }
            } else {
                const int src_sf = nearest_subfront_idx(*dst, res.tile);
                if (dst->subfront_count == 2 && src_sf != pri_idx) {
                    // Moving organic unit from distant secondary sub-front to primary sub-front requires ETA march & debits secondary!
                    auto& sec_ssf = dst->sim_subfronts[static_cast<std::size_t>(src_sf)];
                    sec_ssf.state.own_strength = std::max(0, sec_ssf.state.own_strength - res.strength);
                    adjust_arms_for_reserve(sec_ssf.state.own_arms, res.category, -res.strength);
                    pri_ssf.state.own_strength += effective_add;
                    adjust_arms_for_reserve(pri_ssf.state.own_arms, res.category, effective_add);
                    dst->own_strength = dst->sim_subfronts[0].state.own_strength + dst->sim_subfronts[1].state.own_strength;
                } else {
                    // On-subfront unit explicitly tasked gains modest coordinated assault readiness.
                    const int coord_add = std::min(10, effective_add / 25);
                    dst->own_strength += coord_add;
                    if (res_can_land) dst->land_own_strength += coord_add;
                    pri_ssf.state.own_strength += coord_add;
                }
            }
        }
        // Budget floor sustains local industrial replacements / cohesive defense.
        const int budget_boost = std::min(28, dir.budget_floor.money / 6 + dir.budget_floor.industry / 2);
        dst->own_strength += budget_boost;
        pri_ssf.state.own_strength += budget_boost;
        if (dst->land_own_strength > 0 || !dst->has_naval_force) {
            dst->land_own_strength += budget_boost;
        }
    }

    // Track uncommitted mobile reserves per AI sector (domain-separated: up to 4 land + 2 naval) for Ply 3 counteraction.
    for (const auto& res : reserve_pool) {
        if (committed.contains(res.identity)) continue;
        if (auto* home = world.find(res.home_sector); home && !home->player_owned) {
            home->uncommitted_reserve_strength += res.strength;
            if (home->best_uncommitted_unit_id == 0) {
                home->best_uncommitted_unit_id = res.identity;
                home->best_uncommitted_tile = res.tile;
                home->best_uncommitted_movement = std::max(1, res.movement);
            }
            const bool is_navy =
                res.category == ArmyCategory::navy &&
                (!board.tiles[res.tile].unit || !board.tiles[res.tile].unit->transported);
            int same_domain = 0;
            for (const auto& existing : home->uncommitted_reserves) {
                if (existing.is_navy == is_navy) ++same_domain;
            }
            if (same_domain < (is_navy ? 2 : 4)) {
                home->uncommitted_reserves.push_back(
                    SectorActor{res.identity, res.tile, res.strength, std::max(1, res.movement), is_navy, false,
                                country, res.category,
                                board.tiles[res.tile].unit && board.tiles[res.tile].unit->transported});
            }
        }
    }

    // Snapshot pre-combat strength after legal reserve transfers so marching reserves are not miscounted as casualties.
    for (auto& sec_st : world.sectors) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(k)];
            ssf.initial_own_strength = ssf.state.own_strength;
        }
    }

    int commander_mod = 0;
    int hyst_pen = 0;
    int stall_pen = 0;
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

        // Hysteresis penalty against flipping prior theater commitments (lifted once an offensive objective is captured,
        // when switching to defend a newly threatened home city, or once an offensive stalls past its transit window).
        int dir_switch = 0;
        bool stalled_same_target = false;
        if (const auto prev = nation.theater_directives.find(dir.sector); prev != nation.theater_directives.end()) {
            const auto& old = prev->second;
            const bool old_advance_completed =
                calibrated && old.mission == FrontMission::advance &&
                (old.target < 0 || old.target >= board.grid.tile_count() ||
                 (is_target_known_non_hostile(board, country, visible, old.target) &&
                  battle_round - old.committed_round >= 2));
            const bool emergency_home_defense =
                calibrated && st->city_threatened && old.mission == FrontMission::advance &&
                dir.mission == FrontMission::defend &&
                (st->own_strength + st->allied_strength / 2 < st->enemy_strength);
            const int elapsed = battle_round - old.committed_round;
            const int cur_dist =
                (st->lead_own_tile >= 0 && old.target >= 0 && old.target < board.grid.tile_count())
                    ? board.grid.distance(st->lead_own_tile, old.target)
                    : 2;
            const int stall_threshold = std::clamp(3 + cur_dist / 2, 4, 9);
            const bool actively_closing =
                (nation.front.sector == dir.sector && nation.front.target == old.target && nation.front.stalled == 0 &&
                 battle_round > nation.front.issued_round);
            const bool stalled_prior = calibrated && !defs.ai_ablation.stall_rot_disabled(country) &&
                                       old.mission == FrontMission::advance && !actively_closing &&
                                       elapsed >= stall_threshold + 1;
            if (calibrated && !defs.ai_ablation.stall_rot_disabled(country) && old.mission == FrontMission::advance &&
                dir.mission == FrontMission::advance && dir.target == old.target && !actively_closing &&
                elapsed >= stall_threshold) {
                stall_pen += 12 * std::min(10, elapsed - stall_threshold + 1);
                stalled_same_target = elapsed >= stall_threshold + 1;
            } else if (!stalled_prior && !old_advance_completed && !emergency_home_defense) {
                const int hyst_base =
                    (world.use_bayesian_eval && !world.legacy_eval) ? std::max(4, config.switch_hysteresis_base / 2)
                                                                    : config.switch_hysteresis_base;
                if (old.target >= 0 && (old.mission != dir.mission || old.target != dir.target)) {
                    dir_switch += hyst_base;
                }
                for (const auto old_id : old.assigned_reserves) {
                    if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), old_id) ==
                        dir.assigned_reserves.end()) {
                        dir_switch += hyst_base / 2;
                    }
                }
                if (syn.lead_commander_id >= 0) {
                    dir_switch = std::max(0, dir_switch - syn.experience_stability / 2);
                }
            }
        }
        hyst_pen += dir_switch;

        const bool has_valid_target = dir.target >= 0 && dir.target < board.grid.tile_count();
        const bool land_target = has_valid_target && board.tiles[dir.target].terrain_id != 1;
        bool target_near_sea = !land_target;
        if (calibrated && land_target && st->land_own_strength <= 0) {
            for (int nb : board.grid.neighbors(dir.target)) {
                if (nb >= 0 && board.tiles[nb].active && board.tiles[nb].terrain_id == 1) {
                    target_near_sea = true;
                    break;
                }
            }
        }
        const bool pure_naval_vs_land =
            calibrated && dir.mission == FrontMission::advance && land_target && st->land_own_strength <= 0 &&
            !target_near_sea;
        const int target_dist =
            (dir.target == st->best_attack_target)
                ? st->best_target_distance
                : ((st->lead_own_tile >= 0 && has_valid_target) ? board.grid.distance(st->lead_own_tile, dir.target)
                                                                : 4);
        const int hex_speed = std::max(2, st->lead_own_movement / 2);
        const int march_turns = calibrated ? std::max(1, (target_dist + hex_speed - 1) / hex_speed) : 1;

        if (world.use_bayesian_eval && !world.legacy_eval) {
            const int n_sf = std::clamp(st->subfront_count, 1, 2);
            const int pri_idx = std::clamp(st->primary_subfront, 0, n_sf - 1);
            for (int k = 0; k < n_sf; ++k) {
                auto& ssf = st->sim_subfronts[static_cast<std::size_t>(k)];
                ssf.commander_attack_mod = (k == pri_idx) ? st->commander_attack_mod : 0;
                ssf.commander_defense_mod = (k == pri_idx) ? st->commander_defense_mod : 0;
                const int other_foe =
                    (n_sf == 2) ? st->sim_subfronts[static_cast<std::size_t>(1 - k)].state.enemy_strength : 0;
                if (k == pri_idx) {
                    ssf.mission = dir.mission;
                    if (dir.mission == FrontMission::advance && has_valid_target && ssf.state.enemy_strength == 0 &&
                        ssf.target_unobserved_prior == 0 && board.tiles[dir.target].construction &&
                        board.tiles[dir.target].construction->type != 4 &&
                        !is_tile_directly_visible(board, visible, dir.target)) {
                        ssf.target_unobserved_prior = epistemic_unobserved_site_threat(board.tiles[dir.target]);
                    }
                    if (ssf.target_unobserved_prior > 0) {
                        ssf.state.intel_confidence =
                            std::min(ssf.state.intel_confidence > 0 ? ssf.state.intel_confidence : 60, 65);
                        st->intel_confidence = std::min(st->intel_confidence > 0 ? st->intel_confidence : 60, 65);
                    }
                    if (dir.mission == FrontMission::advance) {
                        ssf.state.supply_health = std::max(15, ssf.state.supply_health - 6);
                        if (ssf.state.key_city_tile >= 0 && has_valid_target &&
                            board.grid.distance(ssf.state.key_city_tile, dir.target) > 10 &&
                            ssf.state.own_strength < std::max(1, ssf.state.enemy_strength) * 2) {
                            ssf.state.supply_health = std::max(15, ssf.state.supply_health - 12);
                        }
                    } else if (dir.mission == FrontMission::restore_supply) {
                        ssf.supply_cut = false;
                        ssf.state.supply_health = std::min(100, ssf.state.supply_health + 28);
                    } else if (dir.mission == FrontMission::regroup) {
                        ssf.state.supply_health = std::min(100, ssf.state.supply_health + 20);
                    }
                    update_subfront_bayesian(ssf, n_sf, other_foe, march_turns, pure_naval_vs_land, stalled_same_target,
                                             true);
                } else {
                    // Secondary sub-front fights/holds strictly with its own organic forces (no reserve teleportation!).
                    ssf.mission = ssf.state.city_threatened ? FrontMission::defend : ssf.state.suggested_mission;
                    const int sec_march = std::max(1, (ssf.state.best_target_distance + 2) / 3);
                    update_subfront_bayesian(ssf, n_sf, other_foe, sec_march, false, false, true);
                }
            }
            sync_sector_totals_from_subfronts(*st);
            continue;
        }

        // Legacy Lanchester transition path (when legacy_eval or use_lanchester_uncalibrated ablation is enabled).
        const int eff_own =
            pure_naval_vs_land
                ? (st->own_strength / 2 + st->commander_attack_mod)
                : (st->own_strength + st->allied_strength / 2 +
                   (dir.mission == FrontMission::advance ? st->commander_attack_mod * 2 : 0));
        const int prior_foe =
            (calibrated && dir.mission == FrontMission::advance && dir.target == st->best_attack_target)
                ? st->target_unobserved_prior
                : (calibrated && dir.mission == FrontMission::advance && has_valid_target && st->enemy_strength == 0 &&
                           board.tiles[dir.target].construction && board.tiles[dir.target].construction->type != 4
                       ? epistemic_unobserved_site_threat(board.tiles[dir.target])
                       : 0);
        if (prior_foe > 0) {
            st->intel_confidence = std::min(st->intel_confidence > 0 ? st->intel_confidence : 60, 65);
        }
        const int effective_enemy = std::max(st->enemy_strength, prior_foe);
        const int foe = std::max(1, effective_enemy);
        const int horizon_pct = !calibrated || march_turns <= 2 ? 100 : (10000 / (100 + 28 * (march_turns - 2)));
        const bool within_capture_horizon =
            (!calibrated || march_turns <= 3) && !stalled_same_target && !pure_naval_vs_land;

        if (dir.mission == FrontMission::advance) {
            if (effective_enemy == 0 && eff_own >= 40) {
                st->target_captured = within_capture_horizon;
                st->advance_momentum = (32 + st->attack_target_value / 3) * horizon_pct / 100;
                st->own_strength = st->own_strength * 94 / 100;
                st->supply_health = std::max(15, st->supply_health - 5);
            } else if (effective_enemy == 0) {
                st->target_captured = false;
                st->advance_momentum = 0;
            } else if (eff_own * 2 >= foe * 5) {
                const int over_25 = std::clamp(eff_own * 10 / foe - 25, 0, 20);
                st->target_captured = within_capture_horizon;
                st->advance_momentum = (32 + st->attack_target_value / 3) * horizon_pct / 100;
                st->enemy_strength = st->enemy_strength * (55 - over_25 / 3) / 100;
                st->own_strength = st->own_strength * (85 + over_25 / 4) / 100;
                st->supply_health = std::max(15, st->supply_health - 6);
            } else if (eff_own * 2 >= foe * 3) {
                st->target_captured =
                    within_capture_horizon && (st->commander_attack_mod >= 12 && st->min_reserve_eta <= 2);
                st->advance_momentum = (26 + st->attack_target_value / 3) * horizon_pct / 100;
                st->enemy_strength = st->enemy_strength * 68 / 100;
                st->own_strength = st->own_strength * 84 / 100;
                st->supply_health = std::max(15, st->supply_health - 6);
            } else if (eff_own * 4 >= foe * 3) {
                st->target_captured = false;
                st->advance_momentum = ((st->suggested_mission == FrontMission::advance ? 22 : 10) +
                                        std::min(22, st->attack_target_value / 4)) *
                                       horizon_pct / 100;
                st->enemy_strength = st->enemy_strength * 78 / 100;
                st->own_strength = st->own_strength * 84 / 100;
                st->supply_health = std::max(15, st->supply_health - 7);
            } else {
                st->target_captured = false;
                st->own_strength = st->own_strength * 76 / 100;
                st->supply_health = std::max(10, st->supply_health - 10);
            }
            if (pure_naval_vs_land) {
                st->advance_momentum = std::min(st->advance_momentum, 18);
            }
            if (calibrated && st->key_city_tile >= 0 && dir.target >= 0 && dir.target < board.grid.tile_count() &&
                board.grid.distance(st->key_city_tile, dir.target) > 10 && eff_own < foe * 2) {
                st->supply_health = std::max(15, st->supply_health - 12);
            }
            if (st->key_city_tile >= 0) {
                st->key_city_held =
                    (st->own_strength * 5 >= st->enemy_strength * 2) || st->enemy_strength == 0 || !st->city_threatened;
            }
        } else if (dir.mission == FrontMission::defend) {
            const int base_city_defense =
                st->own_strength > 0 ? std::min(st->own_strength / 2, st->key_city_value / 3) : 0;
            const int city_defense = (base_city_defense * st->key_city_defense_permille) / 1000;
            const int fort_bonus = st->own_strength / 4 + city_defense + st->commander_defense_mod * 3;
            const int def_eff = st->own_strength + fort_bonus + st->allied_strength / 3;
            st->key_city_held =
                (st->key_city_tile >= 0) && (!st->city_threatened || (def_eff * 5 >= st->enemy_strength * 2));
            st->enemy_strength = st->enemy_strength * 82 / 100;
            st->own_strength = st->own_strength * (st->enemy_strength > 0 || st->city_threatened ? 92 : 98) / 100;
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

    const int capped_hyst = (world.use_bayesian_eval && !world.legacy_eval) ? std::min(hyst_pen, 24) : hyst_pen;
    cand.switch_penalty = capped_hyst + stall_pen;
    world.command_coordination = commander_mod;
    const int base_world_score = evaluate_abstract_world(world, defs, country, nation);
    return {std::move(world), base_world_score};
}

// Domain-separated visible + determinized-ghost enemy reachability selector:
// 1. Tries `s.lead_enemy_tile` first (preserving exact parity when lead actor is domain-compatible).
// 2. If unreachable (or if lead actor is absent in a fogged sector), scans same-sector `visible_enemies`
//    (including virtual determinized ghost actors via `route_virtual`).
// 3. Optionally scans adjacent-sector `visible_enemies` within reach bound for sector-border targets.
ReachableActor pick_reachable_enemy(const CombatSnapshot& board, ReachabilityCache& reach_cache,
                                    const AbstractSectorState& s, int dst_tile, bool calibrated, int horizon,
                                    const AbstractTheaterWorld* border_world) {
    if (dst_tile < 0 || dst_tile >= board.grid.tile_count()) return {};
    if (s.lead_enemy_unit_id != 0 && s.lead_enemy_tile >= 0) {
        const int lead_eta = reach_cache.route(s.lead_enemy_tile, dst_tile, calibrated).turns;
        if (lead_eta < 99) {
            return {s.lead_enemy_unit_id, s.lead_enemy_tile, s.lead_enemy_strength, lead_eta, false};
        }
    }
    if (!calibrated) return {};
    auto scan = [&](const std::vector<SectorActor>& pool, int skip_tile, ReachableActor& best) {
        for (const auto& actor : pool) {
            if (actor.id == 0 || actor.tile < 0 || (!actor.is_virtual && actor.tile == skip_tile)) continue;
            if (board.grid.distance(actor.tile, dst_tile) > actor.movement * horizon + 1) continue;
            const int eta =
                actor.is_virtual
                    ? reach_cache.route_virtual(actor.tile, dst_tile, actor.owner, actor.category, actor.movement,
                                                actor.transported)
                          .turns
                    : reach_cache.route(actor.tile, dst_tile, calibrated).turns;
            if (eta < 99 && (best.id == 0 || actor.strength > best.strength ||
                             (actor.strength == best.strength && (eta < best.eta ||
                              (eta == best.eta && actor.id < best.id))))) {
                best = {actor.id, actor.tile, actor.strength, eta, actor.is_virtual, actor.owner, actor.category,
                        actor.movement, actor.transported};
            }
        }
    };
    ReachableActor best{};
    scan(s.visible_enemies, s.lead_enemy_tile, best);
    if (best.id == 0 && border_world != nullptr) {
        for (const auto& other : border_world->sectors) {
            if (other.sector == s.sector) continue;
            scan(other.visible_enemies, -1, best);
        }
    }
    return best;
}

std::vector<SimulatedReaction> enumerate_and_simulate_opponent_reactions(
    const CombatSnapshot& board, const CombatDefinitions& defs, int country, ReachabilityCache& reach_cache,
    const AbstractTheaterWorld& post_action, int post_action_eval, const CombatCountrySnapshot& nation,
    const JointSearchConfig& config, int& nodes_evaluated) {
    const bool calibrated = !post_action.legacy_eval;
    const bool bayes = post_action.use_bayesian_eval && !post_action.legacy_eval;
    std::vector<SimulatedReaction> sims;

    auto snapshot_pre_reaction = [](AbstractSectorState& sec_st) {
        sec_st.pre_reaction_own_strength = sec_st.own_strength;
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        for (int k = 0; k < n_sf; ++k) {
            sec_st.sim_subfronts[static_cast<std::size_t>(k)].pre_reaction_own_strength =
                sec_st.sim_subfronts[static_cast<std::size_t>(k)].state.own_strength;
        }
    };

    auto refresh_sector_bayes = [](AbstractSectorState& sec_st, int sf_idx) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        const int idx = std::clamp(sf_idx, 0, n_sf - 1);
        auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(idx)];
        const int other_foe =
            (n_sf == 2) ? sec_st.sim_subfronts[static_cast<std::size_t>(1 - idx)].state.enemy_strength : 0;
        const int march_turns = std::max(1, (ssf.state.best_target_distance + 2) / 3);
        update_subfront_bayesian(ssf, n_sf, other_foe, march_turns, false, false, false);
        sync_sector_totals_from_subfronts(sec_st);
    };

    std::vector<std::size_t> sector_order(post_action.sectors.size());
    for (std::size_t i = 0; i < post_action.sectors.size(); ++i) sector_order[i] = i;
    if (bayes) {
        std::stable_sort(sector_order.begin(), sector_order.end(), [&](std::size_t ia, std::size_t ib) {
            const auto& a = post_action.sectors[ia];
            const auto& b = post_action.sectors[ib];
            const int wa = a.enemy_strength + a.home_thinned_amount * 2 + (a.city_threatened ? 200 : 0);
            const int wb = b.enemy_strength + b.home_thinned_amount * 2 + (b.city_threatened ? 200 : 0);
            return wa > wb;
        });
    }

    for (std::size_t si : sector_order) {
        const auto& s = post_action.sectors[si];
        if (s.player_owned || (s.enemy_strength <= 0 && !(calibrated && s.target_unobserved_prior >= 50))) continue;
        const int n_sf = std::clamp(s.subfront_count, 1, 2);
        const int pri_idx = std::clamp(s.primary_subfront, 0, n_sf - 1);
        const auto& pri_ro = s.sim_subfronts[static_cast<std::size_t>(pri_idx)];

        // Reaction A: Exploit thinned flank / counterattack against exposed home or outnumbered sector/sub-front.
        const bool subfront_outnumbered =
            bayes && pri_ro.state.enemy_strength > 0 && pri_ro.state.enemy_strength * 5 > pri_ro.state.own_strength * 2;
        if (s.enemy_strength > 0 && (s.enemy_strength * 5 > s.own_strength * 2 || s.home_thinned_amount > 0 || subfront_outnumbered)) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
            snapshot_pre_reaction(*tgt);
            const std::string kind = s.home_thinned_amount > 0 ? "exploit_thinned_flank" : "counterattack";
            const int dst_tile = s.key_city_tile >= 0 ? s.key_city_tile : s.target_tile;
            const auto actor = pick_reachable_enemy(board, reach_cache, s, dst_tile, calibrated,
                                                    config.reserve_reach_turns, nullptr);
            const int eta = actor.eta;
            const bool land_fallback =
                calibrated && actor.id != 0 && actor.tile != s.lead_enemy_tile && dst_tile >= 0 &&
                dst_tile < board.grid.tile_count() && board.tiles[dst_tile].terrain_id != 1;
            const int reaction_enemy =
                land_fallback ? std::min(tgt->enemy_strength, std::max(actor.strength, tgt->land_enemy_strength))
                              : tgt->enemy_strength;
            if (!land_fallback || reaction_enemy * 5 > tgt->own_strength * 2 || tgt->home_thinned_amount > 0 ||
                subfront_outnumbered) {
                if (bayes) {
                    if (actor.id != 0 && eta < 99 && eta <= config.reserve_reach_turns) {
                        const int eta_pct =
                            eta <= 1 ? 100 : (eta == 2 ? 60 : (eta == 3 ? 30 : 15));
                        auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                        const int strike_foe = std::min(reaction_enemy, std::max(actor.strength, pri.state.enemy_strength / 2));
                        const int shock_rate =
                            (pri.mission == FrontMission::defend && tgt->home_thinned_amount == 0)
                                ? 8
                                : (tgt->home_thinned_amount > 0 ? 22 : (pri.mission == FrontMission::advance ? 14 : 12));
                        const int strike_damage =
                            std::min(pri.state.own_strength, (strike_foe * shock_rate * eta_pct) / 10000);
                        pri.state.own_strength = std::max(0, pri.state.own_strength - strike_damage);
                        const int conc_boost = (actor.strength * 18 * eta_pct) / 10000;
                        pri.state.enemy_strength += conc_boost;
                        pri.state.geometry.flank_exposure_pct = std::min(
                            100, pri.state.geometry.flank_exposure_pct +
                                     ((tgt->home_thinned_amount > 0 ? 20 : 10) * eta_pct) / 100);
                        refresh_sector_bayes(*tgt, pri_idx);
                    }
                } else {
                    const int eta_scale = (!calibrated || eta >= 99) ? 100 : std::max(55, 100 - 12 * (eta - 1));
                    const int raw_damage =
                        tgt->mission == FrontMission::defend && tgt->home_thinned_amount == 0
                            ? std::min(tgt->own_strength, reaction_enemy / 6 + 10)
                            : std::min(tgt->own_strength, reaction_enemy / 3 + (tgt->home_thinned_amount > 0 ? 45 : 15) +
                                                              (tgt->mission == FrontMission::advance ? 25 : 0));
                    const int strike_damage = raw_damage * eta_scale / 100;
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
                    const int total_def =
                        tgt->own_strength + fort_defense +
                        (tgt->city_threatened ? tgt->allied_strength / 3 : tgt->allied_strength / 2);
                    if (tgt->key_city_tile >= 0 && total_def * 5 < reaction_enemy * 2) {
                        tgt->key_city_held = false;
                    }
                    if (tgt->mission == FrontMission::advance && tgt->own_strength < reaction_enemy) {
                        tgt->target_captured = false;
                    }
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation);
                const int drop = std::max(0, post_action_eval - eval);
                sims.push_back(SimulatedReaction{
                    OpponentResponse{s.sector, drop, dst_tile, kind, actor.id, actor.tile, dst_tile, eta},
                    std::move(w), eval, actor});
            }
        }

        // Reaction B: Interdict extended supply line behind advancing or stressed column.
        if ((s.mission == FrontMission::advance || s.supply_health < 85) && s.enemy_strength >= 80) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            const int link_tile = s.interrupted_link_tile >= 0
                                      ? s.interrupted_link_tile
                                      : (s.key_city_tile >= 0 ? s.key_city_tile : s.target_tile);
            const auto actor = pick_reachable_enemy(board, reach_cache, s, link_tile, calibrated,
                                                    config.reserve_reach_turns, nullptr);
            const bool land_fallback =
                calibrated && actor.id != 0 && actor.tile != s.lead_enemy_tile && link_tile >= 0 &&
                link_tile < board.grid.tile_count() && board.tiles[link_tile].terrain_id != 1;
            const int link_enemy =
                land_fallback ? std::min(s.enemy_strength, std::max(actor.strength, s.land_enemy_strength))
                              : s.enemy_strength;
            if (!land_fallback || link_enemy >= 80) {
                AbstractTheaterWorld w = post_action;
                auto* tgt = w.find(s.sector);
                snapshot_pre_reaction(*tgt);
                const bool well_supplied_core = !s.supply_cut && s.supply_health >= 90 && s.own_strength >= link_enemy;
                if (bayes) {
                    if (actor.id != 0 && actor.eta <= 3) {
                        const int eta_pct = actor.eta <= 1 ? 100 : (actor.eta == 2 ? 65 : 35);
                        auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                        if (!well_supplied_core && actor.eta <= 2) pri.supply_cut = true;
                        const int sup_drop = ((well_supplied_core ? 10 : 22) * eta_pct) / 100;
                        pri.state.supply_health = std::max(10, pri.state.supply_health - sup_drop);
                        const int loss_pct = ((well_supplied_core ? 4 : 9) * eta_pct) / 100;
                        pri.state.own_strength = pri.state.own_strength * (100 - loss_pct) / 100;
                        refresh_sector_bayes(*tgt, pri_idx);
                    }
                } else {
                    if (!well_supplied_core) tgt->supply_cut = true;
                    tgt->supply_health = std::max(10, tgt->supply_health - (well_supplied_core ? 14 : 28));
                    tgt->own_strength = tgt->own_strength * (well_supplied_core ? 92 : 85) / 100;
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation);
                const int drop = std::max(0, post_action_eval - eval);
                sims.push_back(SimulatedReaction{
                    OpponentResponse{s.sector, drop, link_tile, "cut_supply", actor.id, actor.tile, link_tile, actor.eta},
                    std::move(w), eval, actor});
            }
        }

        // Reaction C: Shift enemy theater reserves to block an ongoing offensive objective.
        if (s.enemy_strength > 0 && s.mission == FrontMission::advance &&
            (s.target_captured || (bayes && pri_ro.p_siege_capture >= 0.35f))) {
            if (nodes_evaluated >= config.max_node_budget) break;
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
            snapshot_pre_reaction(*tgt);

            ReachableActor donor{};
            int donor_sec_id = -1;
            int donor_transferred = 0;

            // Opponent reinforcement draws down enemy reserves in another sector if one exists.
            for (auto& other : w.sectors) {
                if (!other.player_owned && other.sector != s.sector && other.enemy_strength > 80) {
                    const auto candidate = pick_reachable_enemy(board, reach_cache, other, s.target_tile, calibrated,
                                                                config.reserve_reach_turns, nullptr);
                    if (candidate.id != 0 && candidate.eta < 99) {
                        const int strength = std::min(other.enemy_strength, candidate.strength);
                        other.enemy_strength -= strength;
                        tgt->enemy_strength += strength;
                        donor = candidate;
                        donor_sec_id = other.sector;
                        donor_transferred = strength;
                        break;
                    }
                }
            }
            if (donor.id == 0) {
                donor = pick_reachable_enemy(board, reach_cache, s, s.target_tile, calibrated,
                                             config.reserve_reach_turns, nullptr);
            }
            if (bayes) {
                if (donor.id != 0 && donor.eta < 99) {
                    const int eta_pct = donor.eta <= 1 ? 100 : (donor.eta == 2 ? 70 : (donor.eta == 3 ? 45 : 25));
                    if (donor_sec_id >= 0 && donor_transferred > 0) {
                        const int eff_xfer = (donor_transferred * eta_pct) / 100;
                        if (auto* donor_sec = w.find(donor_sec_id)) {
                            const int dpri = std::clamp(donor_sec->primary_subfront, 0,
                                                        std::clamp(donor_sec->subfront_count, 1, 2) - 1);
                            donor_sec->sim_subfronts[static_cast<std::size_t>(dpri)].state.enemy_strength = std::max(
                                0, donor_sec->sim_subfronts[static_cast<std::size_t>(dpri)].state.enemy_strength -
                                       eff_xfer);
                            refresh_sector_bayes(*donor_sec, dpri);
                        }
                        tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)].state.enemy_strength += eff_xfer;
                    } else if (donor.strength > 0) {
                        tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)].state.enemy_strength +=
                            (donor.strength * 25 * eta_pct) / 10000;
                    }
                    auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                    const int own_trim = (5 * eta_pct) / 100;
                    pri.state.own_strength = pri.state.own_strength * (100 - own_trim) / 100;
                    refresh_sector_bayes(*tgt, pri_idx);
                }
            } else {
                if ((tgt->own_strength + tgt->commander_attack_mod * 2) * 2 < tgt->enemy_strength * 5) {
                    tgt->target_captured = false;
                    tgt->own_strength = tgt->own_strength * 85 / 100;
                }
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            const int drop = std::max(0, post_action_eval - eval);
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, s.target_tile, "reinforce_defense", donor.id, donor.tile,
                                 s.target_tile, donor.eta},
                std::move(w), eval, donor});
        }

        // Reaction D: Envelop exposed salient when advancing under low reconnaissance confidence (< 80).
        if (s.mission == FrontMission::advance && s.intel_confidence < 80 &&
            (s.enemy_strength >= 60 || (calibrated && s.target_unobserved_prior >= 50)) &&
            nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = post_action;
            auto* tgt = w.find(s.sector);
            snapshot_pre_reaction(*tgt);
            const int ambush = (100 - s.intel_confidence) + std::max(tgt->enemy_strength, tgt->target_unobserved_prior) / 4;
            if (bayes) {
                auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(pri_idx)];
                pri.state.own_strength = std::max(0, pri.state.own_strength - ambush / 3);
                pri.state.supply_health = std::max(15, pri.state.supply_health - 10);
                pri.state.geometry.flank_exposure_pct = std::min(100, pri.state.geometry.flank_exposure_pct + 20);
                refresh_sector_bayes(*tgt, pri_idx);
            } else {
                tgt->own_strength = std::max(0, tgt->own_strength - ambush);
                tgt->supply_health = std::max(15, tgt->supply_health - 18);
                if (tgt->own_strength < std::max(tgt->enemy_strength, tgt->target_unobserved_prior)) tgt->target_captured = false;
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            const int drop = std::max(0, post_action_eval - eval);
            const int dst_tile = s.target_tile >= 0 ? s.target_tile : s.key_city_tile;
            auto actor = pick_reachable_enemy(board, reach_cache, s, dst_tile, calibrated,
                                              config.reserve_reach_turns, nullptr);
            if (calibrated && (actor.id == 0 || actor.eta >= 99) && dst_tile >= 0 &&
                dst_tile < board.grid.tile_count() && s.target_unobserved_prior >= 50) {
                const int ghost_owner = board.tiles[dst_tile].country.value_or(-1);
                actor = ReachableActor{kSyntheticGhostBit | static_cast<std::uint64_t>(dst_tile), dst_tile,
                                       s.target_unobserved_prior, 1, true, ghost_owner, ArmyCategory::infantry, 6,
                                       false};
            }
            sims.push_back(SimulatedReaction{
                OpponentResponse{s.sector, drop, dst_tile, "envelop_exposed_salient", actor.id, actor.tile, dst_tile,
                                 actor.eta},
                std::move(w), eval, actor});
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
    const CombatSnapshot& board, const CombatDefinitions& defs, int country, ReachabilityCache& reach_cache,
    const SimulatedReaction& reaction, const CombatCountrySnapshot& nation, const JointSearchConfig& config,
    int& nodes_evaluated) {
    const int sec_id = reaction.response.target_sector;
    const auto* sec = reaction.world.find(sec_id);
    const int default_to = sec ? (sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile) : -1;
    CounteractionOutcome best{"hold_line", reaction.world, reaction.post_reaction_eval,
                              sec ? sec->lead_own_unit_id : 0, sec ? sec->lead_own_tile : -1, sec ? sec->lead_own_tile : -1, 1};
    if (!sec) return best;

    const bool calibrated = !reaction.world.legacy_eval;
    const bool bayes = reaction.world.use_bayesian_eval && !reaction.world.legacy_eval;
    const int sec_pri_idx = std::clamp(sec->primary_subfront, 0, std::clamp(sec->subfront_count, 1, 2) - 1);

    auto refresh_sector_bayes = [](AbstractSectorState& sec_st, int sf_idx) {
        const int n_sf = std::clamp(sec_st.subfront_count, 1, 2);
        const int idx = std::clamp(sf_idx, 0, n_sf - 1);
        auto& ssf = sec_st.sim_subfronts[static_cast<std::size_t>(idx)];
        const int other_foe =
            (n_sf == 2) ? sec_st.sim_subfronts[static_cast<std::size_t>(1 - idx)].state.enemy_strength : 0;
        const int march_turns = std::max(1, (ssf.state.best_target_distance + 2) / 3);
        update_subfront_bayesian(ssf, n_sf, other_foe, march_turns, false, false, false);
        sync_sector_totals_from_subfronts(sec_st);
    };

    // Counter 1: Commit available uncommitted operational reserves from another safe AI sector
    // (never double-counting units already fighting in `sec_id`; always debits donor `own_strength`).
    {
        int available_pool = 0;
        int donor_sector = -1;
        std::uint64_t donor_unit_id = 0;
        int donor_from_tile = -1;
        int donor_eta = 99;
        ArmyCategory donor_cat = ArmyCategory::infantry;

        for (const auto& cand_sec : reaction.world.sectors) {
            if (cand_sec.player_owned || cand_sec.sector == sec_id) continue;
            if (cand_sec.uncommitted_reserve_strength <= 0) continue;
            const int excess = cand_sec.own_strength - cand_sec.enemy_strength;
            if (cand_sec.enemy_strength > 0 && excess < cand_sec.uncommitted_reserve_strength / 2) continue;

            std::uint64_t picked_id = 0;
            int picked_tile = -1;
            int picked_strength = 0;
            int picked_eta = 99;
            ArmyCategory picked_cat = ArmyCategory::infantry;
            if (cand_sec.best_uncommitted_tile >= 0) {
                const int eta = reach_cache.route(cand_sec.best_uncommitted_tile, default_to).turns;
                if (eta < 99 && board.tiles[cand_sec.best_uncommitted_tile].unit) {
                    picked_id = cand_sec.best_uncommitted_unit_id != 0 ? cand_sec.best_uncommitted_unit_id
                                                                       : cand_sec.lead_own_unit_id;
                    picked_tile = cand_sec.best_uncommitted_tile;
                    picked_strength = board.tiles[cand_sec.best_uncommitted_tile].unit->strength;
                    picked_cat = defs.armies.at(board.tiles[cand_sec.best_uncommitted_tile].unit->definition_index).category;
                    picked_eta = eta;
                }
            }
            if (picked_tile < 0 && calibrated && default_to >= 0) {
                for (const auto& res : cand_sec.uncommitted_reserves) {
                    if (res.tile < 0 || res.tile == cand_sec.best_uncommitted_tile || !board.tiles[res.tile].unit) continue;
                    if (board.grid.distance(res.tile, default_to) > res.movement * config.reserve_reach_turns + 1) continue;
                    const int eta = reach_cache.route(res.tile, default_to).turns;
                    if (eta < 99 && (picked_tile < 0 || res.strength > picked_strength ||
                                     (res.strength == picked_strength && eta < picked_eta))) {
                        picked_id = res.id;
                        picked_tile = res.tile;
                        picked_strength = res.strength;
                        picked_cat = res.category;
                        picked_eta = eta;
                    }
                }
            }
            if (picked_tile < 0) continue;
            const int transfer = std::min(picked_strength, cand_sec.own_strength);
            if (transfer > available_pool) {
                available_pool = transfer;
                donor_sector = cand_sec.sector;
                donor_unit_id = picked_id;
                donor_from_tile = picked_tile;
                donor_eta = picked_eta;
                donor_cat = picked_cat;
            }
        }
        if (available_pool > 0 && donor_sector >= 0 && nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = reaction.world;
            if (auto* src = w.find(donor_sector)) {
                src->own_strength = std::max(0, src->own_strength - available_pool);
                src->uncommitted_reserve_strength = std::max(0, src->uncommitted_reserve_strength - available_pool);
                if (bayes) {
                    int dsf = 0;
                    if (src->subfront_count == 2 && donor_from_tile >= 0) {
                        const int a0 = src->sim_subfronts[0].state.anchor_tile;
                        const int a1 = src->sim_subfronts[1].state.anchor_tile;
                        if (a0 >= 0 && a1 >= 0 && board.grid.distance(donor_from_tile, a1) < board.grid.distance(donor_from_tile, a0)) {
                            dsf = 1;
                        }
                    }
                    auto& src_ssf = src->sim_subfronts[static_cast<std::size_t>(dsf)];
                    src_ssf.state.own_strength = std::max(0, src_ssf.state.own_strength - available_pool);
                    src_ssf.initial_own_strength = std::max(0, src_ssf.initial_own_strength - available_pool);
                    adjust_arms_for_reserve(src_ssf.state.own_arms, donor_cat, -available_pool);
                    refresh_sector_bayes(*src, dsf);
                }
            }
            const int dst_tile = sec->key_city_tile >= 0 ? sec->key_city_tile : sec->target_tile;
            const int eta = donor_eta < 99 ? donor_eta : reach_cache.route(donor_from_tile, dst_tile).turns;
            if (auto* tgt = w.find(sec_id)) {
                const int eta_factor = std::max(45, 78 - 12 * (eta - 1));
                const int add_str = available_pool * eta_factor / 100;
                if (bayes) {
                    auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
                    pri.state.own_strength += add_str;
                    pri.initial_own_strength += add_str;
                    pri.state.geometry.flank_exposure_pct = std::max(0, pri.state.geometry.flank_exposure_pct - 15);
                    adjust_arms_for_reserve(pri.state.own_arms, donor_cat, add_str);
                    refresh_sector_bayes(*tgt, sec_pri_idx);
                } else {
                    const bool was_held = tgt->key_city_held;
                    tgt->own_strength += add_str;
                    if (tgt->key_city_tile >= 0) {
                        const int eff = tgt->own_strength + tgt->allied_strength / 3;
                        if (was_held ? (eff * 5 >= tgt->enemy_strength * 2) : (eff * 4 >= tgt->enemy_strength * 3)) {
                            tgt->key_city_held = true;
                        }
                    }
                }
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            if (eval > best.post_counter_eval) {
                best = CounteractionOutcome{"counter_reinforce", std::move(w), eval, donor_unit_id, donor_from_tile,
                                            dst_tile, eta};
            }
        }
    }

    auto resolve_own_actor = [&](const AbstractSectorState& own_sec, int dst_tile) -> ReachableActor {
        if (own_sec.lead_own_tile >= 0) {
            const int eta = reach_cache.route(own_sec.lead_own_tile, dst_tile).turns;
            if (eta < 99) return {own_sec.lead_own_unit_id, own_sec.lead_own_tile, own_sec.own_strength, eta};
        }
        if (calibrated && own_sec.land_lead_tile >= 0 && own_sec.land_lead_tile != own_sec.lead_own_tile) {
            const int eta = reach_cache.route(own_sec.land_lead_tile, dst_tile).turns;
            if (eta < 99) return {own_sec.land_lead_unit_id, own_sec.land_lead_tile, own_sec.land_own_strength, eta};
        }
        return {};
    };

    auto eval_depth_fallback = [&]() {
        // Counter 2 (Honest Withdrawal): Trade exposed forward space for real rearward fallback line.
        // STRICT INVARIANTS under calibrated Bayesian mode:
        //  - Requires true rearward depth: strategic_depth_hexes >= 2 && fallback_corridor_width >= 2 && valid depth_fallback_tile
        //  - NEVER fabricates phantom strength: post_withdraw_own <= pre_reaction_own via calibrated withdrawal_survival ratio
        //  - Honestly trades forward city hold probability (p_front_hold reduced, key_city_held = false)
        if (bayes) {
            const auto& pri_ro = sec->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
            const auto& geom = pri_ro.state.geometry;
            const bool real_rear_depth =
                geom.strategic_depth_hexes >= 2 && geom.fallback_corridor_width >= 2 && geom.depth_fallback_tile >= 0;
            const bool pressured = !pri_ro.key_city_held || pri_ro.p_front_hold < 0.50f ||
                                   pri_ro.state.own_strength * 3 < pri_ro.state.enemy_strength * 2;
            if (real_rear_depth && pressured && nodes_evaluated < config.max_node_budget) {
                ++nodes_evaluated;
                AbstractTheaterWorld w = reaction.world;
                if (auto* tgt = w.find(sec_id)) {
                    auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
                    const int pre_own = std::max(0, pri.pre_reaction_own_strength);
                    AbstractSubFront wdr_sf = pri.state;
                    wdr_sf.own_strength = pre_own;
                    const int other_foe =
                        (tgt->subfront_count == 2)
                            ? tgt->sim_subfronts[static_cast<std::size_t>(1 - sec_pri_idx)].state.enemy_strength
                            : 0;
                    const auto fv_wdr = build_subfront_combat_features(
                        wdr_sf, FrontMission::regroup, pri.commander_attack_mod, pri.commander_defense_mod, 1,
                        pri.supply_cut, pri.isolated_units, tgt->subfront_count, other_foe, pri.target_unobserved_prior);
                    const auto pred_wdr = default_calibrated_combat_model().predict_all(fv_wdr);
                    const double retention = std::clamp(static_cast<double>(pred_wdr.withdrawal_survival_mean), 0.20, 0.95);
                    const int surviving_own = std::clamp(
                        static_cast<int>(std::lround(static_cast<double>(pre_own) * retention)), 0, pre_own);
                    pri.state.own_strength = surviving_own;
                    pri.p_front_hold = std::min(pri.p_front_hold * 0.25f, 0.20f);
                    pri.key_city_held = false;
                    pri.p_siege_capture = 0.0f;
                    pri.target_captured = false;
                    pri.advance_momentum_f = 0.0f;
                    pri.state.supply_health = std::min(100, pri.state.supply_health + 10);
                    pri.supply_cut = false;
                    pri.predictive_sigma = pred_wdr.withdrawal_survival_epistemic_std;
                    sync_sector_totals_from_subfronts(*tgt);
                }
                const int eval = evaluate_abstract_world(w, defs, country, nation);
                if (eval > best.post_counter_eval) {
                    const int fb_to = geom.depth_fallback_tile;
                    const auto actor = resolve_own_actor(*sec, fb_to);
                    if (actor.eta < 99) {
                        best = CounteractionOutcome{"depth_fallback", std::move(w), eval, actor.id, actor.tile, fb_to,
                                                    actor.eta};
                    }
                }
            }
            return;
        }
        // Legacy uncalibrated Lanchester fallback (preserved strictly for ablation comparison).
        if ((!sec->key_city_held || sec->own_strength * 3 < sec->enemy_strength * 2) && sec->depth_fallback_value > 0 &&
            nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = reaction.world;
            if (auto* tgt = w.find(sec_id)) {
                tgt->own_strength += std::min(60, tgt->depth_fallback_value);
                tgt->supply_health = std::min(100, tgt->supply_health + 12);
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation) + std::min(28, sec->depth_fallback_value / 2);
            if (eval > best.post_counter_eval) {
                const int fb_to = sec->depth_fallback_tile >= 0 ? sec->depth_fallback_tile : sec->key_city_tile;
                const auto actor = resolve_own_actor(*sec, fb_to);
                if (actor.eta < 99) best = CounteractionOutcome{"depth_fallback", std::move(w), eval, actor.id,
                                            actor.tile, fb_to, actor.eta};
            }
        }
    };

    auto eval_restore_link = [&]() {
        // Counter 3: Reopen cut supply corridor using local detachments / mobile screen.
        if (sec->supply_cut && nodes_evaluated < config.max_node_budget) {
            ++nodes_evaluated;
            AbstractTheaterWorld w = reaction.world;
            if (auto* tgt = w.find(sec_id)) {
                if (tgt->own_strength + tgt->uncommitted_reserve_strength >= tgt->enemy_strength / 2) {
                    if (bayes) {
                        auto& pri = tgt->sim_subfronts[static_cast<std::size_t>(sec_pri_idx)];
                        pri.supply_cut = false;
                        pri.state.supply_health = std::min(100, pri.state.supply_health + 22);
                        refresh_sector_bayes(*tgt, sec_pri_idx);
                    } else {
                        tgt->supply_cut = false;
                        tgt->supply_health = std::min(100, tgt->supply_health + 22);
                    }
                }
            }
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            if (eval > best.post_counter_eval) {
                const int link_to = sec->interrupted_link_tile >= 0 ? sec->interrupted_link_tile : default_to;
                const auto actor = resolve_own_actor(*sec, link_to);
                if (actor.eta < 99) best = CounteractionOutcome{"restore_link", std::move(w), eval, actor.id, actor.tile,
                                            link_to, actor.eta};
            }
        }
    };

    if (reaction.response.kind == "cut_supply") {
        eval_restore_link();
        eval_depth_fallback();
    } else {
        eval_depth_fallback();
        eval_restore_link();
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
                push_to = other.target_tile >= 0 ? other.target_tile : other.key_city_tile;
                const auto actor = resolve_own_actor(other, push_to);
                push_unit = actor.id;
                push_from = actor.tile;
                push_eta = actor.eta;
                if (push_eta < 99) {
                    if (bayes) {
                        const int opri = std::clamp(other.primary_subfront, 0,
                                                    std::clamp(other.subfront_count, 1, 2) - 1);
                        auto& ossf = other.sim_subfronts[static_cast<std::size_t>(opri)];
                        ossf.mission = FrontMission::advance;
                        refresh_sector_bayes(other, opri);
                    } else {
                        other.target_captured = true;
                    }
                    exploited = true;
                    break;
                }
            }
        }
        if (exploited) {
            const int eval = evaluate_abstract_world(w, defs, country, nation);
            if (eval > best.post_counter_eval) {
                best = CounteractionOutcome{"counter_push", std::move(w), eval, push_unit, push_from, push_to, push_eta};
            }
        }
    }
    return best;
}

struct Ply1ScreenState {
    AbstractTheaterWorld world{};
    int post_action_eval = 0;
    std::vector<std::string> commander_notes{};
    bool screened = false;
    bool deepened = false;
};

struct IsActionStats {
    int visits = 0;            // n(v')
    int availability = 0;      // a(v') — Cowling et al. (2012) subset-armed bandit availability count
    std::int64_t total_val = 0;
    int worst_val = std::numeric_limits<int>::max();
};

void finalize_candidate_bindings(const CombatSnapshot& board, const std::map<std::uint64_t, ReserveUnit>& by_id,
                                 ReachabilityCache& reach_cache, bool calibrated,
                                 const std::vector<std::string>& commander_notes,
                                 const ReachableActor& reaction_actor, JointCandidate& cand) {
    cand.commander_attribution.clear();
    for (std::size_t i = 0; i < commander_notes.size(); ++i) {
        if (i) cand.commander_attribution += ';';
        cand.commander_attribution += commander_notes[i];
    }

    // Sanitize synthetic unobserved-site ghost IDs so forecast loggers never record non-existent unit IDs.
    const bool synthetic_ghost = (cand.anticipated_counter.actor_unit_id & kSyntheticGhostBit) != 0;
    if (synthetic_ghost) {
        cand.anticipated_counter.actor_unit_id = 0;
        cand.anticipated_counter.path.clear();
    }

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
        if (!synthetic_ghost && cand.anticipated_counter.actor_unit_id != 0) {
            if (reaction_actor.is_virtual) {
                cand.anticipated_counter.path =
                    reach_cache
                        .route_virtual(cand.anticipated_counter.from_tile, cand.anticipated_counter.to_tile,
                                       reaction_actor.owner, reaction_actor.category, reaction_actor.movement,
                                       reaction_actor.transported)
                        .tiles;
            } else {
                cand.anticipated_counter.path =
                    reach_cache
                        .route(cand.anticipated_counter.from_tile, cand.anticipated_counter.to_tile, calibrated)
                        .tiles;
            }
        }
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

Ply1ScreenState screen_candidate_ply1(const CombatSnapshot& board, const CombatDefinitions& defs, int battle_round,
                                      int country, const std::vector<std::uint8_t>& visible,
                                      const AbstractTheaterWorld& base_world,
                                      const std::vector<ReserveUnit>& reserve_pool,
                                      const std::map<std::uint64_t, ReserveUnit>& by_id,
                                      ReachabilityCache& reach_cache, const JointSearchConfig& config,
                                      JointCandidate& cand) {
    Ply1ScreenState st;
    if (!cand.feasible) {
        cand.total_score = std::numeric_limits<int>::min() / 2;
        return st;
    }
    const auto& nation = board.countries.at(country);
    cand.doctrine_tag = opening_doctrine_name(nation.opening_doctrine);
    auto [post_action_world, post_action_eval] =
        simulate_friendly_action_on_world(board, defs, battle_round, country, visible, base_world, reserve_pool, by_id,
                                          reach_cache, config, cand, st.commander_notes);
    cand.base_score = post_action_eval;
    cand.expected_belief_score = post_action_eval;
    cand.worst_belief_score = post_action_eval;
    cand.binding_determinization = "nominal_map";
    cand.total_score = post_action_eval - cand.switch_penalty;
    cand.counteraction_kind = "ply1_screened";
    st.world = std::move(post_action_world);
    st.post_action_eval = post_action_eval;
    st.screened = true;
    return st;
}

void deepen_candidate_adversarial(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                  const std::map<std::uint64_t, ReserveUnit>& by_id,
                                  ReachabilityCache& reach_cache, const JointSearchConfig& config,
                                  int& nodes_evaluated, Ply1ScreenState& ply1, JointCandidate& cand) {
    if (!cand.feasible || !ply1.screened) {
        if (!cand.feasible) cand.total_score = std::numeric_limits<int>::min() / 2;
        return;
    }
    const auto& nation = board.countries.at(country);
    const auto& post_action_world = ply1.world;
    const int post_action_eval = ply1.post_action_eval;

    // Ply 2: Enumerate and simulate opponent responses on the mutated post-action world.
    auto opponent_budget = config;
    const int remaining = config.max_node_budget - nodes_evaluated;
    opponent_budget.max_node_budget = nodes_evaluated + (remaining + 1) / 2;
    auto reactions = enumerate_and_simulate_opponent_reactions(board, defs, country, reach_cache, post_action_world,
                                                               post_action_eval, nation, opponent_budget,
                                                               nodes_evaluated);

    // Ply 3: For each opponent reaction branch, simulate best legal friendly counteraction and take minimax outcome.
    int worst_final_eval = std::numeric_limits<int>::max();
    const SimulatedReaction* binding_reaction = nullptr;
    CounteractionOutcome binding_counter{"hold_line", post_action_world, post_action_eval};
    std::vector<int> mitigation_sectors;

    int remaining_reactions = static_cast<int>(reactions.size());
    for (const auto& rx : reactions) {
        auto counter_budget = config;
        const int available = config.max_node_budget - nodes_evaluated;
        counter_budget.max_node_budget = nodes_evaluated + available / remaining_reactions;
        --remaining_reactions;
        const auto counter = simulate_best_friendly_counteraction(board, defs, country, reach_cache, rx, nation,
                                                                  counter_budget, nodes_evaluated);
        if (counter.post_counter_eval > rx.post_reaction_eval &&
            std::find(mitigation_sectors.begin(), mitigation_sectors.end(), rx.response.target_sector) ==
                mitigation_sectors.end()) {
            mitigation_sectors.push_back(rx.response.target_sector);
        }
        if (binding_reaction == nullptr || counter.post_counter_eval < worst_final_eval) {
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
    ReachableActor binding_actor{};
    if (binding_reaction != nullptr) {
        cand.adversary_penalty = std::max(0, post_action_eval - binding_reaction->post_reaction_eval);
        const int raw_mitigation = std::max(0, binding_counter.post_counter_eval - binding_reaction->post_reaction_eval);
        cand.counter_mitigation_bonus =
            ply1.world.legacy_eval ? raw_mitigation : std::min(cand.adversary_penalty, raw_mitigation);
        cand.anticipated_counter = binding_reaction->response;
        binding_actor = binding_reaction->actor;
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
    const int net_val = cand.base_score - cand.adversary_penalty + cand.counter_mitigation_bonus;
    cand.expected_belief_score = net_val;
    cand.worst_belief_score = net_val;
    cand.binding_determinization = "nominal_map";
    cand.total_score = net_val - cand.switch_penalty;
    cand.counter_mitigation_sectors = std::move(mitigation_sectors);
    finalize_candidate_bindings(board, by_id, reach_cache, !ply1.world.legacy_eval, ply1.commander_notes,
                                binding_actor, cand);
    ply1.deepened = true;
}

// Cowling, Powley & Whitehouse (IEEE TCIAIG 2012) Single-Observer Information-Set Tree Search (SO-ISMCTS)
// over stratified deterministic belief ensemble {W_0, ..., W_{K-1}} with availability counts a(v'),
// commander-modulated CVaR tail hedging, and bounded Value of Information (VoI <= 18).
void deepen_candidate_ismcts(const CombatSnapshot& board, const CombatDefinitions& defs, int battle_round, int country,
                             const std::vector<std::uint8_t>& visible, const std::vector<SectorData>& active_sectors,
                             const std::vector<ReserveUnit>& reserve_pool,
                             const std::map<std::uint64_t, ReserveUnit>& by_id,
                             const std::vector<DeterminizedWorld>& dets, ReachabilityCache& reach_cache,
                             const JointSearchConfig& config, int& nodes_evaluated, Ply1ScreenState& ply1,
                             JointCandidate& cand) {
    if (!cand.feasible || !ply1.screened || dets.empty()) {
        if (!cand.feasible) cand.total_score = std::numeric_limits<int>::min() / 2;
        return;
    }
    const auto& nation = board.countries.at(country);
    const std::size_t K = dets.size();

    struct DetOutcome {
        bool evaluated = false;
        int weight_permille = 0;
        int post_action_eval = 0;
        int minimax_val = 0;
        int adversary_penalty = 0;
        int mitigation_bonus = 0;
        bool has_reaction = false;
        OpponentResponse anticipated_counter{};
        ReachableActor actor{};
        CounteractionOutcome counter{};
    };
    std::vector<DetOutcome> outcomes(K);
    std::map<std::pair<int, std::string>, IsActionStats> is_reactions;
    std::vector<int> mitigation_sectors;

    for (std::size_t k = 0; k < K; ++k) {
        if (nodes_evaluated >= config.max_node_budget) break;
        const int rem_dets = static_cast<int>(K - k);
        const int rem_budget = std::max(1, config.max_node_budget - nodes_evaluated);
        const int det_limit = nodes_evaluated + std::max(1, (rem_budget + rem_dets - 1) / rem_dets);

        AbstractTheaterWorld world_k;
        int post_eval_k = 0;
        if (k == 0) {
            world_k = ply1.world;
            post_eval_k = ply1.post_action_eval;
        } else {
            std::vector<std::string> dummy_notes;
            JointCandidate scratch = cand;
            auto res = simulate_friendly_action_on_world(board, defs, battle_round, country, visible,
                                                         dets[k].base_world, reserve_pool, by_id, reach_cache, config,
                                                         scratch, dummy_notes);
            world_k = std::move(res.first);
            post_eval_k = res.second;
            ++nodes_evaluated;
        }

        auto opp_cfg = config;
        const int det_rem = std::max(0, det_limit - nodes_evaluated);
        opp_cfg.max_node_budget = nodes_evaluated + (det_rem + 1) / 2;
        auto reactions = enumerate_and_simulate_opponent_reactions(board, defs, country, reach_cache, world_k,
                                                                   post_eval_k, nation, opp_cfg, nodes_evaluated);

        // Update Cowling et al. (2012) subset-armed availability counts a(v') for every legal reaction in W_k.
        for (const auto& rx : reactions) {
            auto& stat = is_reactions[{rx.response.target_sector, rx.response.kind}];
            ++stat.availability;
        }

        // Order Ply-3 evaluation using SO-ISMCTS UCB1 priority (preferring unvisited / high-availability damaging moves).
        std::vector<std::size_t> order(reactions.size());
        for (std::size_t i = 0; i < reactions.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t ia, std::size_t ib) {
            const auto& ra = reactions[ia];
            const auto& rb = reactions[ib];
            const auto& sa = is_reactions[{ra.response.target_sector, ra.response.kind}];
            const auto& sb = is_reactions[{rb.response.target_sector, rb.response.kind}];
            auto ucb_threat = [](const SimulatedReaction& r, const IsActionStats& st) {
                if (st.visits == 0) return static_cast<double>(r.response.estimated_pressure) + 1000.0;
                const double mean_drop = -static_cast<double>(st.total_val) / static_cast<double>(st.visits);
                const double explore =
                    24.0 * std::sqrt(std::log(static_cast<double>(std::max(1, st.availability)) + 1.0) /
                                     static_cast<double>(st.visits));
                return mean_drop + explore;
            };
            return ucb_threat(ra, sa) > ucb_threat(rb, sb);
        });

        int worst_eval_k = std::numeric_limits<int>::max();
        const SimulatedReaction* best_rx = nullptr;
        CounteractionOutcome best_cnt{"hold_line", world_k, post_eval_k};
        int rem_rx = static_cast<int>(order.size());
        for (std::size_t idx : order) {
            const auto& rx = reactions[idx];
            auto cnt_cfg = config;
            const int avail = std::max(0, det_limit - nodes_evaluated);
            cnt_cfg.max_node_budget = nodes_evaluated + (rem_rx > 0 ? (avail + rem_rx - 1) / rem_rx : 0);
            --rem_rx;
            const auto counter = simulate_best_friendly_counteraction(board, defs, country, reach_cache, rx, nation,
                                                                      cnt_cfg, nodes_evaluated);
            auto& stat = is_reactions[{rx.response.target_sector, rx.response.kind}];
            ++stat.visits;
            stat.total_val += counter.post_counter_eval;
            stat.worst_val = std::min(stat.worst_val, counter.post_counter_eval);
            if (counter.post_counter_eval > rx.post_reaction_eval &&
                std::find(mitigation_sectors.begin(), mitigation_sectors.end(), rx.response.target_sector) ==
                    mitigation_sectors.end()) {
                mitigation_sectors.push_back(rx.response.target_sector);
            }
            if (best_rx == nullptr || counter.post_counter_eval < worst_eval_k) {
                worst_eval_k = counter.post_counter_eval;
                best_rx = &rx;
                best_cnt = counter;
            }
        }

        auto& out = outcomes[k];
        out.evaluated = true;
        out.weight_permille = dets[k].weight_permille;
        out.post_action_eval = post_eval_k;
        if (best_rx != nullptr) {
            out.has_reaction = true;
            out.adversary_penalty = std::max(0, post_eval_k - best_rx->post_reaction_eval);
            const int raw_mit = std::max(0, best_cnt.post_counter_eval - best_rx->post_reaction_eval);
            out.mitigation_bonus = std::min(out.adversary_penalty, raw_mit);
            out.minimax_val = post_eval_k - out.adversary_penalty + out.mitigation_bonus;
            out.anticipated_counter = best_rx->response;
            out.actor = best_rx->actor;
            out.counter = std::move(best_cnt);
        } else {
            out.minimax_val = post_eval_k;
            out.counter = std::move(best_cnt);
        }
    }

    // Aggregate expected value E[V(c)] and tail risk CVaR over evaluated determinizations.
    std::int64_t weighted_sum = 0;
    int total_weight = 0;
    std::vector<int> eval_vals;
    int worst_k = -1;
    int worst_val = std::numeric_limits<int>::max();
    for (std::size_t k = 0; k < K; ++k) {
        if (!outcomes[k].evaluated) continue;
        weighted_sum += static_cast<std::int64_t>(outcomes[k].weight_permille) * outcomes[k].minimax_val;
        total_weight += outcomes[k].weight_permille;
        eval_vals.push_back(outcomes[k].minimax_val);
        if (worst_k < 0 || outcomes[k].minimax_val < worst_val) {
            worst_val = outcomes[k].minimax_val;
            worst_k = static_cast<int>(k);
        }
    }
    if (total_weight <= 0 || worst_k < 0) {
        cand.total_score = ply1.post_action_eval - cand.switch_penalty;
        ply1.deepened = true;
        return;
    }

    const int expected_val = static_cast<int>(weighted_sum / total_weight);
    std::sort(eval_vals.begin(), eval_vals.end());
    const int cvar_val =
        eval_vals.size() >= 5 ? (eval_vals[0] + eval_vals[1]) / 2 : eval_vals.front();

    // Commander-modulated risk-aversion weight lambda_risk in [150, 400] (permille).
    int risk_sum = 0;
    int risk_cnt = 0;
    int intel_sum = 0;
    int intel_cnt = 0;
    for (const auto& sd : active_sectors) {
        if (sd.summary.player_owned) continue;
        if (sd.commander.lead_commander_id >= 0) {
            risk_sum += static_cast<int>(sd.commander.traits.risk_appetite) * 1000;
            ++risk_cnt;
        }
        intel_sum += sd.summary.intel_confidence;
        ++intel_cnt;
    }
    const int avg_risk_milli = risk_cnt > 0 ? (risk_sum / risk_cnt) : 0;
    const int avg_intel = intel_cnt > 0 ? (intel_sum / intel_cnt) : 60;
    const int lambda_risk = std::clamp(250 - (45 * avg_risk_milli) / 1000 + (100 - avg_intel) / 2, 150, 400);

    // Bounded Value of Information bonus VoI in [0, 18].
    int voi_bonus = 0;
    for (const auto& dir : cand.directives) {
        for (const auto& sd : active_sectors) {
            if (sd.summary.sector != dir.sector || sd.summary.player_owned) continue;
            if (sd.recon_uncertainty > 0 &&
                (dir.mission == FrontMission::advance || !dir.assigned_reserves.empty())) {
                voi_bonus += (sd.recon_uncertainty * (!dir.assigned_reserves.empty() ? 10 : 6)) / 1000;
            }
            break;
        }
    }
    voi_bonus = std::clamp(voi_bonus, 0, 18);

    // Select representative binding outcome (prefer worst_k if it carries a concrete reaction, else W0).
    const int diag_k = outcomes[static_cast<std::size_t>(worst_k)].has_reaction ? worst_k : 0;
    const auto& diag = outcomes[static_cast<std::size_t>(diag_k)];

    int init_cities = 0;
    int end_cities = 0;
    int init_sup_sum = 0;
    int end_sup_sum = 0;
    int ai_sector_cnt = 0;
    for (const auto& s : diag.counter.world.sectors) {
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

    cand.base_score = diag.post_action_eval;
    cand.expected_belief_score = expected_val;
    cand.worst_belief_score = cvar_val;
    cand.binding_determinization = dets[static_cast<std::size_t>(worst_k)].name;
    ReachableActor binding_actor{};
    if (diag.has_reaction) {
        cand.adversary_penalty = diag.adversary_penalty;
        cand.counter_mitigation_bonus = diag.mitigation_bonus;
        cand.anticipated_counter = diag.anticipated_counter;
        binding_actor = diag.actor;
        cand.counteraction_kind = diag.counter.bound_unit_id ? diag.counter.kind : "no_available_unit";
        cand.counter_unit_id = diag.counter.bound_unit_id;
        cand.counter_from_tile = diag.counter.from_tile;
        cand.counter_to_tile = diag.counter.to_tile;
        cand.counter_eta_rounds = diag.counter.eta_rounds;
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

    const int blended = ((1000 - lambda_risk) * expected_val + lambda_risk * cvar_val) / 1000;
    cand.total_score = blended - cand.switch_penalty + voi_bonus;
    cand.counter_mitigation_sectors = std::move(mitigation_sectors);
    finalize_candidate_bindings(board, by_id, reach_cache, !ply1.world.legacy_eval, ply1.commander_notes,
                                binding_actor, cand);
    ply1.deepened = true;
}

std::vector<std::uint64_t> pick_reachable_reserves(const CombatSnapshot& board, const std::vector<ReserveUnit>& pool,
                                                   ReachabilityCache& reach_cache, int target_tile, int sector,
                                                   std::size_t limit, std::set<std::uint64_t>& already_committed) {
    std::vector<std::uint64_t> picked;
    if (target_tile < 0 || limit == 0) return picked;
    // Pre-order candidates by primary keys (local, score_weight, distance, identity) and cap pathfinding probes
    // so large 1000-unit maps never expand 60+ unreachable distant reserves while preserving exact top-K selection.
    std::vector<const ReserveUnit*> candidates;
    candidates.reserve(pool.size());
    for (const auto& r : pool) {
        if (already_committed.contains(r.identity)) continue;
        candidates.push_back(&r);
    }
    std::sort(candidates.begin(), candidates.end(), [&](const ReserveUnit* a, const ReserveUnit* b) {
        const int a_local = a->home_sector == sector ? 1 : 0;
        const int b_local = b->home_sector == sector ? 1 : 0;
        const int da = board.grid.distance(a->tile, target_tile);
        const int db = board.grid.distance(b->tile, target_tile);
        return std::tie(b_local, b->score_weight, da, a->identity) <
               std::tie(a_local, a->score_weight, db, b->identity);
    });
    std::vector<std::pair<const ReserveUnit*, int>> ranked;
    const std::size_t effective_limit = std::min<std::size_t>(limit, 6);
    const std::size_t max_probes = std::max<std::size_t>(effective_limit * 2, 10);
    std::size_t probed = 0;
    for (const ReserveUnit* r : candidates) {
        if (ranked.size() >= effective_limit) {
            const auto* cutoff = ranked[effective_limit - 1].first;
            const int r_local = r->home_sector == sector ? 1 : 0;
            const int c_local = cutoff->home_sector == sector ? 1 : 0;
            if (r_local < c_local || (r_local == c_local && r->score_weight < cutoff->score_weight) ||
                probed >= max_probes) {
                break;
            }
        }
        if (probed >= max_probes * 2) break;
        ++probed;
        const int eta = reach_cache.arrival_turns(r->tile, target_tile, board.tiles[r->tile].unit->definition_index);
        if (eta < 99) {
            ranked.emplace_back(r, eta);
        }
    }
    std::sort(ranked.begin(), ranked.end(), [&](const auto& pa, const auto& pb) {
        const ReserveUnit* a = pa.first;
        const ReserveUnit* b = pb.first;
        const int a_local = a->home_sector == sector ? 1 : 0;
        const int b_local = b->home_sector == sector ? 1 : 0;
        const int da = board.grid.distance(a->tile, target_tile);
        const int db = board.grid.distance(b->tile, target_tile);
        return std::tie(b_local, b->score_weight, pa.second, da, a->identity) <
               std::tie(a_local, a->score_weight, pb.second, db, b->identity);
    });
    for (const auto& [r, eta] : ranked) {
        (void)eta;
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
    if (defs.ai_ablation.joint_tree_disabled(country)) {
        const auto visible = compute_theater_visibility(board, defs, country);
        const auto belief = build_theater_belief_state(board, defs, battle, country, visible);
        trace.contacts = belief.updated_contacts;
        trace.sector_posture_priors = belief.updated_sector_posture_priors;
        trace.info_set_hash = belief.info_set_hash;
        const auto reserve_pool =
            collect_reserve_pool(board, defs, country, visible, board.countries.at(country).theater_directives);
        auto sector_data = build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief);
        for (const auto& s : sector_data) trace.summaries.push_back(s.summary);
        trace.fell_back_to_local = true;
        trace.fallback_reason = "ablate_joint_tree";
        return trace;
    }

    const auto& nation = board.countries.at(country);
    const auto visible = compute_theater_visibility(board, defs, country);
    const auto belief = build_theater_belief_state(board, defs, battle, country, visible);
    trace.contacts = belief.updated_contacts;
    trace.sector_posture_priors = belief.updated_sector_posture_priors;
    trace.info_set_hash = belief.info_set_hash;
    const auto reserve_pool = collect_reserve_pool(board, defs, country, visible, nation.theater_directives);
    const auto by_id = index_reserves(reserve_pool);
    auto sector_data = build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief);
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
                (defs.ai_ablation.legacy_eval(country) ? (prev->second.assigned_reserves == reserves) : true)) {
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

    // Hierarchical Portfolio Search [P04]: unthreatened tertiary/colonial theaters (i >= 2) whose organic forces
    // were NOT stripped into primary/secondary reserves retain autonomous offensive initiative.
    auto local_initiative_or_hold = [&fallback_hold, &by_id](
                                        const SectorData& sec,
                                        const std::set<std::uint64_t>& committed_ids) -> std::pair<FrontMission, int> {
        if (sec.best_defend_city >= 0 || sec.has_interrupted_link) {
            return fallback_hold(sec);
        }
        int stripped = 0;
        for (const auto rid : committed_ids) {
            const auto it = by_id.find(rid);
            if (it != by_id.end() && it->second.home_sector == sec.summary.sector) {
                stripped += it->second.strength;
            }
        }
        const int rem_own = std::max(0, sec.summary.own_strength - stripped);
        const int eff_local = rem_own + sec.allied_sector_strength / 2;
        const int foe = sec.summary.enemy_threat;
        const bool offshore_naval = !sec.has_land_force && sec.has_naval_force && rem_own > 0 && sec.best_attack_target >= 0;
        if (sec.best_attack_target >= 0 &&
            (offshore_naval || (eff_local >= 75 && eff_local * 4 >= std::max(1, foe) * 5))) {
            return {FrontMission::advance, sec.best_attack_target};
        }
        return fallback_hold(sec);
    };

    std::vector<JointCandidate> candidates;
    // COA 0: Concentrate primary urgent theater (multiple reserves if available) while holding secondary.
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
            const auto [miss, tgt] = i == 1 ? fallback_hold(sec) : local_initiative_or_hold(sec, committed);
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
        const bool secondary_got_sole_reserve = res0.empty() && !res1.empty();
        const bool bias_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && secondary->summary.sector == nation.strategic_bias_sector &&
            primary.best_defend_city < 0 && primary.summary.suggested_mission == FrontMission::advance &&
            secondary->summary.suggested_mission == FrontMission::advance &&
            (primary.summary.urgency - secondary->summary.urgency <= 15);
        const int pri_prio = secondary_got_sole_reserve ? 80 : (bias_leads_secondary ? 84 : 88);
        const int sec_prio = secondary_got_sole_reserve
                                 ? 85
                                 : (bias_leads_secondary
                                        ? 90
                                        : ((secondary->summary.suggested_mission == FrontMission::defend &&
                                            secondary->summary.enemy_threat == 0)
                                               ? 60
                                               : 82));
        c.directives.push_back(make_directive(
            primary, res0.empty() && primary.best_defend_city >= 0 ? FrontMission::defend : primary.summary.suggested_mission,
            res0.empty() && primary.best_defend_city >= 0 ? primary.best_defend_city : primary.summary.target_tile, pri_prio,
            capped_floor(board, country, primary.summary.sector, avail, 80, 25), std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, secondary->summary.suggested_mission, secondary->summary.target_tile, sec_prio,
            capped_floor(board, country, secondary->summary.sector, avail, 80, 25), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(ai_sectors[i], committed);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 35, ResourceAmounts{}, {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA 2: Flank diversion / push attacking theater nearest strategic reward while holding primary defendable city.
    if (secondary && (secondary->best_attack_target >= 0 || secondary->summary.enemy_threat > 0) &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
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
            const auto [miss, tgt] = local_initiative_or_hold(ai_sectors[i], committed);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 30, ResourceAmounts{}, {}));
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
            const auto [miss, tgt] = i >= 2 ? local_initiative_or_hold(sec, committed) : fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(20, 65 - 12 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 40, 15), {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA 5: Preserve still-live existing directives if prior plan exists; replace completed (`!hostile`) targets
    // cleanly while retaining operational reserve allocations rather than dropping reserves to empty.
    if (!nation.theater_directives.empty() && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "maintain_prior_commitments";
        std::set<std::uint64_t> committed;
        std::vector<bool> stale_refresh(ai_sectors.size(), false);
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            if (const auto prev = nation.theater_directives.find(sec.summary.sector);
                prev != nation.theater_directives.end()) {
                const bool stale_completed_advance =
                    !defs.ai_ablation.legacy_eval(country) && prev->second.mission == FrontMission::advance &&
                    (prev->second.target < 0 || prev->second.target >= board.grid.tile_count() ||
                     (is_target_known_non_hostile(board, country, visible, prev->second.target) &&
                      battle.round - prev->second.committed_round >= 2));
                stale_refresh[i] = stale_completed_advance;
                if (!stale_completed_advance) {
                    committed.insert(prev->second.assigned_reserves.begin(), prev->second.assigned_reserves.end());
                }
            }
        }
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            if (const auto prev = nation.theater_directives.find(sec.summary.sector);
                prev != nation.theater_directives.end()) {
                if (!stale_refresh[i]) {
                    auto copy = prev->second;
                    copy.reviewed_round = battle.round;
                    c.directives.push_back(std::move(copy));
                } else {
                    const int tgt = sec.best_defend_city >= 0 ? sec.best_defend_city : sec.summary.target_tile;
                    const bool needs_reserves =
                        sec.summary.suggested_mission == FrontMission::advance || sec.best_defend_city >= 0 ||
                        sec.has_interrupted_link || sec.summary.enemy_threat > 0;
                    const std::size_t desired = std::max<std::size_t>(1, prev->second.assigned_reserves.size());
                    auto refreshed_res =
                        needs_reserves
                            ? pick_reachable_reserves(board, reserve_pool, reach_cache, tgt, sec.summary.sector,
                                                      desired, committed)
                            : std::vector<std::uint64_t>{};
                    c.directives.push_back(
                        make_directive(sec, sec.summary.suggested_mission, tgt, prev->second.priority,
                                       prev->second.budget_floor, std::move(refreshed_res)));
                }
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
    // offensive targets and sufficient combined force. Within a balanced operational indifference band
    // (no endangered key city and urgency gap <= 15), bounded-floor `strategic_bias_sector` designates main effort.
    if (secondary && primary.best_attack_target >= 0 && secondary->best_attack_target >= 0 &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "converging_pincer_assault";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const bool bias_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && secondary->summary.sector == nation.strategic_bias_sector &&
            primary.best_defend_city < 0 && (primary.summary.urgency - secondary->summary.urgency <= 15);
        const bool breakthrough_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && !defs.ai_ablation.lanchester_uncalibrated(country) &&
            primary.summary.suggested_mission != FrontMission::advance &&
            secondary->summary.suggested_mission == FrontMission::advance;
        const bool lead_secondary = bias_leads_secondary || breakthrough_leads_secondary;
        const std::size_t share_lead = reserve_pool.size() >= 2 ? (reserve_pool.size() + 1) / 2 : reserve_pool.size();
        std::vector<std::uint64_t> res0;
        std::vector<std::uint64_t> res1;
        if (lead_secondary) {
            res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->best_attack_target,
                                           secondary->summary.sector, share_lead, committed);
            res0 = pick_reachable_reserves(
                board, reserve_pool, reach_cache, primary.best_attack_target, primary.summary.sector,
                reserve_pool.size() > committed.size() ? reserve_pool.size() - committed.size() : 0, committed);
        } else {
            res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.best_attack_target,
                                           primary.summary.sector, share_lead, committed);
            res1 = pick_reachable_reserves(
                board, reserve_pool, reach_cache, secondary->best_attack_target, secondary->summary.sector,
                reserve_pool.size() > committed.size() ? reserve_pool.size() - committed.size() : 0, committed);
        }
        c.directives.push_back(make_directive(
            primary, FrontMission::advance, primary.best_attack_target, lead_secondary ? 89 : 92,
            capped_floor(board, country, primary.summary.sector, avail, lead_secondary ? 80 : 85,
                         lead_secondary ? 26 : 28),
            std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, FrontMission::advance, secondary->best_attack_target, lead_secondary ? 93 : 88,
            capped_floor(board, country, secondary->summary.sector, avail, lead_secondary ? 85 : 80,
                         lead_secondary ? 28 : 26),
            std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(ai_sectors[i], committed);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 35, ResourceAmounts{}, {}));
        }
        candidates.push_back(std::move(c));
    }

    // COA Doctrine (Bounded-Floor Historical Dice Survival, V3.2 §5.2-5.3):
    // When StrategyRandom selected a concrete tertiary/maritime theater (`i >= 2`, beyond `primary` COA 0 and
    // `secondary` COA 2) and `primary` is not under existential capital siege, generate an explicit doctrine-aligned
    // COA so historical dice priors survive candidate generation across multi-theater empires.
    if (!defs.ai_ablation.legacy_eval(country) && ai_sectors.size() >= 3 &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        const bool primary_capital_siege =
            primary.best_defend_city >= 0 && board.tiles[primary.best_defend_city].construction &&
            (board.tiles[primary.best_defend_city].construction->capital_id >= 0 ||
             board.tiles[primary.best_defend_city].objective == 1);
        if (!primary_capital_siege) {
            std::size_t doc_idx = ai_sectors.size();
            for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
                const auto& sec = ai_sectors[i];
                if (sec.best_attack_target < 0) continue;
                if (sec.summary.sector == nation.strategic_bias_sector ||
                    (nation.opening_doctrine == OpeningDoctrine::maritime_flank && sec.has_naval_force)) {
                    doc_idx = i;
                    break;
                }
            }
            if (doc_idx < ai_sectors.size()) {
                JointCandidate c;
                c.id = static_cast<int>(candidates.size());
                c.label = "doctrine_axis_focus";
                std::set<std::uint64_t> committed;
                ResourceAmounts avail = nation.resources;
                const auto& doc_sec = ai_sectors[doc_idx];
                auto res_doc = pick_reachable_reserves(
                    board, reserve_pool, reach_cache, doc_sec.best_attack_target, doc_sec.summary.sector,
                    std::max<std::size_t>(1, (reserve_pool.size() + 1) / 2), committed);
                c.directives.push_back(make_directive(
                    doc_sec, FrontMission::advance, doc_sec.best_attack_target, 96,
                    capped_floor(board, country, doc_sec.summary.sector, avail, 95, 32), std::move(res_doc)));
                for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
                    if (i == doc_idx) continue;
                    const auto& sec = ai_sectors[i];
                    const auto [miss, tgt] = i == 0 ? fallback_hold(sec) : local_initiative_or_hold(sec, committed);
                    c.directives.push_back(make_directive(
                        sec, miss, tgt, std::max(15, 72 - 14 * static_cast<int>(i)),
                        capped_floor(board, country, sec.summary.sector, avail, 45, 16), {}));
                }
                candidates.push_back(std::move(c));
            }
        }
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

    // Determine SO-ISMCTS determinization count K in {1, 3, 5} (Cowling et al. 2012):
    // Full-intel fast-path uses K=1 for zero overhead and exact deterministic parity.
    const bool ply1_only = defs.ai_ablation.ply1_only(country);
    const bool ismcts_enabled = board.city_industry && !defs.ai_ablation.legacy_eval(country) &&
                                !defs.ai_ablation.ismcts_disabled(country) && !ply1_only;
    bool full_intel = belief.vanished_contacts.empty();
    int total_hidden_expected = 0;
    for (const auto& sec : ai_sectors) {
        if (sec.summary.intel_confidence < 100 || sec.unobserved_site_strength > 0) {
            full_intel = false;
        }
        total_hidden_expected += sec.summary.estimated_enemy_threat + sec.unobserved_site_strength;
    }
    int num_determinizations = 1;
    if (ismcts_enabled && !full_intel) {
        num_determinizations = (config.max_node_budget >= 128 && total_hidden_expected >= 120) ? 5 : 3;
    }
    trace.determinizations_used = num_determinizations;
    const auto dets = build_determinized_worlds(board, defs, country, sector_data, belief, num_determinizations);

    // 2-Phase Root Sequential Halving (Cazenave IJCAI 2015 SHOT; Danihelka et al. ICLR 2022 Gumbel Planning):
    // Phase 1 screens feasibility + Ply-1 rollout across root COAs on W_0 so late-generated high-leverage COAs
    // (e.g. pincer assault, elastic depth counterpunch) are never dropped unseen under tight node budgets.
    std::vector<Ply1ScreenState> ply1_states(candidates.size());
    std::vector<std::size_t> feasible_indices;
    feasible_indices.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (trace.nodes_evaluated >= config.max_node_budget) break;
        ++trace.nodes_evaluated;
        validate_candidate_feasibility(board, defs, country, visible, by_id, reach_cache, config, candidates[i]);
        ply1_states[i] = screen_candidate_ply1(board, defs, battle.round, country, visible, dets[0].base_world,
                                               reserve_pool, by_id, reach_cache, config, candidates[i]);
        if (candidates[i].feasible) feasible_indices.push_back(i);
    }

    // Phase 2: Rank feasible candidates by Ply-1 optimistic score and concentrate scarce Ply-2/Ply-3 adversarial
    // lookahead (or SO-ISMCTS ensemble deepening when K >= 3) on Top-ceil(M/2) halving survivors first.
    if (!ply1_only && !feasible_indices.empty() && trace.nodes_evaluated < config.max_node_budget) {
        std::sort(feasible_indices.begin(), feasible_indices.end(), [&](std::size_t a, std::size_t b) {
            return std::tie(candidates[b].total_score, candidates[a].id) <
                   std::tie(candidates[a].total_score, candidates[b].id);
        });
        const int total_avail = config.max_node_budget - trace.nodes_evaluated;
        const int per_cand_need = num_determinizations >= 3 ? (num_determinizations * 9) : 5;
        const bool abundant_budget = total_avail >= static_cast<int>(feasible_indices.size()) * per_cand_need;
        std::size_t survivor_cnt =
            abundant_budget ? feasible_indices.size() : (feasible_indices.size() + 1) / 2;

        // Under high fog uncertainty, guarantee at least one reserve-retaining / hedging COA enters the survivor set.
        if (num_determinizations >= 3 && total_hidden_expected >= 80 && survivor_cnt < feasible_indices.size()) {
            auto is_hedging_coa = [&](std::size_t idx) {
                const auto& lbl = candidates[idx].label;
                return lbl == "balanced_keep_operational_reserve" || lbl == "elastic_depth_counterpunch" ||
                       lbl == "consolidate_supply_and_rear";
            };
            bool has_hedge = false;
            for (std::size_t k = 0; k < survivor_cnt; ++k) {
                if (is_hedging_coa(feasible_indices[k])) {
                    has_hedge = true;
                    break;
                }
            }
            if (!has_hedge) {
                for (std::size_t k = survivor_cnt; k < feasible_indices.size(); ++k) {
                    if (is_hedging_coa(feasible_indices[k])) {
                        std::swap(feasible_indices[survivor_cnt], feasible_indices[k]);
                        ++survivor_cnt;
                        break;
                    }
                }
            }
        }

        auto deepen_one = [&](std::size_t idx, const JointSearchConfig& branch) {
            if (num_determinizations >= 3) {
                deepen_candidate_ismcts(board, defs, battle.round, country, visible, sector_data, reserve_pool, by_id,
                                        dets, reach_cache, branch, trace.nodes_evaluated, ply1_states[idx],
                                        candidates[idx]);
            } else {
                deepen_candidate_adversarial(board, defs, country, by_id, reach_cache, branch, trace.nodes_evaluated,
                                             ply1_states[idx], candidates[idx]);
            }
        };

        int rem_survivors = static_cast<int>(survivor_cnt);
        for (std::size_t k = 0; k < survivor_cnt; ++k) {
            if (trace.nodes_evaluated >= config.max_node_budget) break;
            const std::size_t idx = feasible_indices[k];
            auto branch = config;
            const int avail = config.max_node_budget - trace.nodes_evaluated;
            branch.max_node_budget = trace.nodes_evaluated + std::max(1, avail / rem_survivors);
            --rem_survivors;
            deepen_one(idx, branch);
        }
        int rem_tail = static_cast<int>(feasible_indices.size() - survivor_cnt);
        for (std::size_t k = survivor_cnt; k < feasible_indices.size(); ++k) {
            const int avail = config.max_node_budget - trace.nodes_evaluated;
            // Never starve a pruned tail candidate with fewer nodes than needed to check contested reactions
            // (prevents unexamined tail candidates from getting fake adversary_penalty == 0 and beating survivors).
            if (avail < per_cand_need) break;
            const std::size_t idx = feasible_indices[k];
            auto branch = config;
            branch.max_node_budget = trace.nodes_evaluated + std::max(per_cand_need, avail / rem_tail);
            --rem_tail;
            deepen_one(idx, branch);
        }
    }

    const bool any_deepened = std::any_of(ply1_states.begin(), ply1_states.end(),
                                          [](const Ply1ScreenState& s) { return s.deepened; });
    int best_id = -1;
    int best_score = std::numeric_limits<int>::min();
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto& cand = candidates[i];
        if (!cand.feasible) continue;
        if (any_deepened && !ply1_states[i].deepened) continue;
        if (cand.total_score > best_score) {
            best_score = cand.total_score;
            best_id = cand.id;
        }
    }
    if (best_id < 0 && trace.nodes_evaluated >= config.max_node_budget && feasible_indices.empty()) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "node_budget_exhausted";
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

void commit_theater_joint_candidate(CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const JointDecisionTrace& trace,
                                    const JointCandidate* chosen_override) {
    if (!board.city_industry || battle.command_centers.empty() || !board.countries.contains(country)) {
        return;
    }
    auto& nation = board.countries.at(country);
    nation.observed_contacts = trace.contacts;
    nation.sector_posture_prior = trace.sector_posture_priors;
    const auto visible = compute_theater_visibility(board, defs, country);
    const auto* chosen = chosen_override ? chosen_override : trace.chosen();
    const bool use_candidate = (chosen_override != nullptr) || (!trace.fell_back_to_local && chosen != nullptr);
    if (use_candidate && chosen != nullptr) {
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
            const FrontOrder prior_front = nation.front;
            auto& order = nation.front;
            order.expedition_ship = 0;
            order.expedition_transport = 0;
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
            if (order.target >= 0 && order.target < board.grid.tile_count()) {
                const bool sea_tgt = board.tiles[order.target].terrain_id == 1;
                const bool protect_human = !nation.ai_controlled && board.player_sector >= 0;
                int nearest = board.grid.tile_count();
                for (int id : formation_tiles(board, country)) {
                    const auto& cell = board.tiles[id];
                    if (!cell.unit) continue;
                    if (protect_human && resolve_unit_sector(board, id, *cell.unit) == board.player_sector) continue;
                    const auto cat = defs.armies.at(cell.unit->definition_index).category;
                    const bool can_occupy =
                        cat != ArmyCategory::fort &&
                        (sea_tgt ? (cat == ArmyCategory::navy || cell.unit->transported)
                                 : (cat != ArmyCategory::navy && !cell.unit->transported && cell.terrain_id != 1));
                    if (can_occupy) nearest = std::min(nearest, board.grid.distance(id, order.target));
                }
                order.approach = nearest;
                if (prior_front.mission == order.mission && prior_front.target == order.target) {
                    order.stalled = nearest < prior_front.approach
                                        ? 0
                                        : prior_front.stalled + (battle.round != prior_front.reviewed_round ? 1 : 0);
                }
                if (!board.delegated_turn && order.mission == FrontMission::advance) {
                    assign_overseas_expedition(board, defs, country, prior_front, order, visible);
                }
            } else {
                order.approach = 0;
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
            const FrontOrder prior_front = nation.front;
            const auto best = std::max_element(trace.summaries.begin(), trace.summaries.end(),
                [](const auto& a, const auto& b) { return a.urgency < b.urgency; });
            FrontOrder local{};
            if (best != trace.summaries.end() && best->target_tile >= 0) {
                local.target = best->target_tile;
                local.sector = best->sector;
                local.mission = best->suggested_mission;
            }
            local.issued_round = local.reviewed_round = battle.round;
            if (local.target >= 0 && local.mission == FrontMission::advance) {
                local.approach = board.grid.tile_count();
                assign_overseas_expedition(board, defs, country, prior_front, local, visible);
            }
            nation.front = local;
        }
    }
    // Unconditional FrontOrder expedition/reserve invariant guard across all branches (including delegated_turn).
    if (nation.front.target < 0 || nation.front.mission != FrontMission::advance) {
        nation.front.expedition_ship = 0;
        nation.front.expedition_transport = 0;
    }
    if (nation.front.expedition_ship == nation.front.reserve_unit) nation.front.expedition_ship = 0;
    if (nation.front.expedition_transport == nation.front.reserve_unit ||
        nation.front.expedition_transport == nation.front.expedition_ship) {
        nation.front.expedition_transport = 0;
    }
    if (nation.front.target < 0) {
        nation.front.sector = -1;
        nation.front.reserve_city = -1;
        nation.front.reserve_unit = 0;
    }
}

JointDecisionTrace apply_theater_joint_plan(CombatSnapshot& board, const CombatDefinitions& defs,
                                            const BattleRulesContext& battle, int country,
                                            const JointSearchConfig& config) {
    auto trace = evaluate_theater_joint_tree(board, defs, battle, country, config);
    commit_theater_joint_candidate(board, defs, battle, country, trace, nullptr);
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
        if (!assigned_as_reserve && nation.front.mission == FrontMission::advance && nation.front.target >= 0 &&
            (unit.identity == nation.front.expedition_ship || unit.identity == nation.front.expedition_transport)) {
            return nation.front;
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
    if (order.mission == FrontMission::advance && order.target == nation.front.target) {
        order.approach = nation.front.approach;
        order.expedition_ship = nation.front.expedition_ship;
        order.expedition_transport = nation.front.expedition_transport;
    }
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

bool is_enemy_unit_known_at(const CombatSnapshot& board, int country, const std::vector<std::uint8_t>& visible,
                            int tile) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return false;
    if (!board.city_industry) return true;
    if (static_cast<std::size_t>(tile) < visible.size() && visible[tile] > 0) return true;
    const auto it = board.countries.find(country);
    if (it == board.countries.end()) return false;
    for (const auto& [cid, last] : it->second.observed_contacts) {
        (void)cid;
        if (last.last_tile == tile && countries_hostile(board, country, last.owner)) return true;
    }
    return false;
}

int query_epistemic_enemy_unit_strength(const CombatSnapshot& board, int country,
                                        const std::vector<std::uint8_t>& visible, int tile, int current_round) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return 0;
    if (!board.city_industry) {
        const auto& cell = board.tiles[tile];
        return (cell.unit && tile_hostile_to(board, country, cell)) ? cell.unit->strength : 0;
    }
    if (static_cast<std::size_t>(tile) < visible.size() && visible[tile] > 0) {
        const auto& cell = board.tiles[tile];
        return (cell.unit && tile_hostile_to(board, country, cell)) ? cell.unit->strength : 0;
    }
    const auto it = board.countries.find(country);
    if (it == board.countries.end()) return 0;
    int total = 0;
    for (const auto& [cid, last] : it->second.observed_contacts) {
        (void)cid;
        if (last.last_tile != tile || !countries_hostile(board, country, last.owner)) continue;
        const int age = current_round > 0 ? std::max(1, current_round - last.seen_round) : 1;
        total += last.strength / (1 + age);
    }
    return total;
}

std::vector<SubFrontFeatureSample> extract_theater_combat_samples(
    const CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country,
    std::optional<FrontMission> override_mission, int override_sector) {
    std::vector<SubFrontFeatureSample> samples;
    if (battle.command_centers.empty() || !board.countries.contains(country)) return samples;
    const auto& nation = board.countries.at(country);
    const auto visible = compute_theater_visibility(board, defs, country);
    const auto belief = build_theater_belief_state(board, defs, battle, country, visible);
    const auto reserve_pool = collect_reserve_pool(board, defs, country, visible, nation.theater_directives);
    const auto sector_data = build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief);

    for (const auto& sec : sector_data) {
        if (sec.summary.player_owned) continue;
        if (override_sector >= 0 && sec.summary.sector != override_sector) continue;
        const int n_sf = std::clamp(sec.summary.subfront_count, 1, 2);
        const int pri_idx = std::clamp(sec.summary.primary_subfront, 0, n_sf - 1);
        const auto dir_it = nation.theater_directives.find(sec.summary.sector);

        int cmd_atk = 0;
        int cmd_def = 0;
        if (sec.commander.lead_commander_id >= 0) {
            cmd_atk = static_cast<int>(sec.commander.traits.risk_appetite) * 6 + sec.commander.command_alignment / 3;
            cmd_def = static_cast<int>(sec.commander.traits.retreat_threshold) * 5 + sec.commander.experience_stability / 2;
        }

        for (int k = 0; k < n_sf; ++k) {
            const auto& sf = sec.summary.subfronts[static_cast<std::size_t>(k)];
            if (sf.own_strength <= 0) continue;
            const bool contested =
                sf.enemy_strength > 0 || (sf.target_tile >= 0 && sf.best_target_distance <= 10) || sf.city_threatened;
            if (!contested) continue;

            FrontMission miss = sf.suggested_mission;
            if (override_mission.has_value() && k == pri_idx) {
                miss = *override_mission;
            } else if (dir_it != nation.theater_directives.end() && k == pri_idx) {
                miss = dir_it->second.mission;
            }

            const int hex_speed = std::max(2, sec.lead_own_movement / 2);
            const int march_turns = std::max(1, (sf.best_target_distance + hex_speed - 1) / hex_speed);
            const int other_foe =
                (n_sf == 2) ? sec.summary.subfronts[static_cast<std::size_t>(1 - k)].enemy_strength : 0;
            const int prior_foe = sec.subfront_target_unobserved_prior[static_cast<std::size_t>(k)];
            const bool sup_cut = sec.has_interrupted_link && (k == pri_idx);

            SubFrontFeatureSample sample{};
            sample.sector = sec.summary.sector;
            sample.subfront_index = k;
            sample.own_strength = sf.own_strength;
            sample.enemy_strength = sf.enemy_strength;
            sample.target_tile = sf.target_tile;
            sample.key_city_tile = sf.key_city_tile;
            sample.city_threatened = sf.city_threatened;
            sample.mission = miss;
            sample.depth_fallback_tile = sf.geometry.depth_fallback_tile;
            if (sf.target_tile >= 0 && sf.target_tile < board.grid.tile_count()) {
                const auto& tc = board.tiles[static_cast<std::size_t>(sf.target_tile)];
                sample.target_was_hostile_city =
                    tc.construction.has_value() && tc.construction->type != 4 && tc.country.has_value() &&
                    countries_hostile(board, country, *tc.country);
                sample.target_was_hostile_unit =
                    is_tile_directly_visible(board, visible, sf.target_tile) && tc.unit.has_value() &&
                    tc.force_country().has_value() && countries_hostile(board, country, *tc.force_country());
            }
            sample.features = build_subfront_combat_features(
                sf, miss, (k == pri_idx ? cmd_atk : 0), (k == pri_idx ? cmd_def : 0), march_turns, sup_cut,
                sec.subfront_isolated_units[static_cast<std::size_t>(k)], n_sf, other_foe, prior_foe);

            const bool land_target =
                sf.target_tile >= 0 && sf.target_tile < board.grid.tile_count() &&
                board.tiles[static_cast<std::size_t>(sf.target_tile)].terrain_id != 1;
            const bool pure_naval_vs_land =
                miss == FrontMission::advance && land_target && sf.own_arms.total_land_strength() <= 0 &&
                sf.own_arms.navy_strength > 0;
            const auto lanch = compute_legacy_lanchester_pred(sf, miss, prior_foe, march_turns, pure_naval_vs_land);
            sample.lanch_p_cap = lanch.p_cap;
            sample.lanch_p_hold = lanch.p_hold;
            sample.lanch_own_loss = lanch.own_loss;
            sample.lanch_foe_loss = lanch.foe_loss;
            sample.own_units = sec.subfront_own_unit_ids[static_cast<std::size_t>(k)];
            sample.enemy_units = sec.subfront_visible_enemy_ids[static_cast<std::size_t>(k)];
            sample.initial_owned_cities = sec.subfront_owned_cities[static_cast<std::size_t>(k)];
            samples.push_back(std::move(sample));
        }
    }
    return samples;
}

} // namespace ew4::rules
