#include "rules/ai_front.hpp"
#include "rules/city_simulation.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/field_supply.hpp"
#include "rules/trade.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include "rules/theater_joint_tree.hpp"
#include <algorithm>
#include <limits>
#include <queue>
#include <tuple>

namespace ew4::rules {
int nearest_sector(const HexGrid& grid, const std::vector<int>& centers, int tile) {
    const auto closest = std::min_element(centers.begin(), centers.end(), [&](int a, int b) {
        return grid.distance(tile,a) < grid.distance(tile,b);
    });
    return static_cast<int>(closest-centers.begin());
}
namespace {
struct Force {
    int tile;
    int group;
    ArmyCategory category;
    int country;
};
bool still_valid(const CombatSnapshot& board, const CombatDefinitions& defs, const FrontOrder& order, int country,
                 std::span<const std::uint8_t> visible, const TheaterBeliefState* belief) {
    if (order.target < 0) return false;
    const auto& site = board.tiles.at(order.target);
    if (order.mission == FrontMission::restore_supply) {
        return std::any_of(board.consignments.begin(),board.consignments.end(),[&](const Consignment& cargo) {
            return cargo.country==country && interrupted_link(board,cargo,visible)==order.target;
        });
    }
    if (order.mission != FrontMission::advance) return site.country == country;
    if (!board.city_industry || is_tile_directly_visible(board, visible, order.target)) {
        return (site.construction || site.unit) && tile_hostile_to(board, country, site);
    }
    if (site.country && countries_hostile(board, country, *site.country) && site.construction) return true;
    return query_epistemic_tile(board, defs, country, visible, belief, order.target).has_hostile_unit;
}

struct RecoveryRecruit {
    int card;
    std::size_t definition_index;
};

std::optional<RecoveryRecruit> recovery_recruit(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               int country, int site, std::int64_t provisions) {
    const auto& town = board.tiles[site];
    if (!town.construction || town.fire > 0) return {};
    const auto& nation = board.countries.at(country);
    std::optional<RecoveryRecruit> best;
    std::pair<int,int> best_price;
    for (const auto& [id,card] : defs.cards) {
        if (card.kind != CardKind::recruit || !can_play_card(board,defs,country,id,site)) continue;
        const auto* profile = find_army(defs,nation.army_country_name,card.army_type,card.grade);
        if (!profile || defs.armies.at(profile->definition_index).consumption > provisions) continue;
        const auto cost = card_cost(defs,id,&town);
        const auto price = std::pair{cost.money,cost.industry};
        if (!best || price < best_price) {
            best = RecoveryRecruit{id,profile->definition_index};
            best_price = price;
        }
    }
    return best;
}

// Keep the main operation moving while one available formation covers an exposed city.
void assign_reserve(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                    const std::vector<Force>& forces, const std::vector<int>& sites,
                    const FrontOrder& prior, FrontOrder& order,
                    std::span<const std::uint8_t> visible) {
    if (order.target < 0) return;
    const int group=board.countries.at(country).relationship_group;
    const auto vis_mode = board.city_industry ? MovementVisibilityMode::fog_mask_units
                                              : MovementVisibilityMode::unrestricted;
    int best=0;
    for (int city : sites) {
        const auto& site=board.tiles[city];
        if (site.country!=country || !site.construction || site.construction->type!=0 ||
            board.grid.distance(city,order.target)<4) continue;
        bool holding=site.unit && prior.reserve_city==city && prior.reserve_unit==site.unit->identity;
        if (site.unit && !holding && std::int64_t{site.unit->strength}*2>site.unit->maximum_strength) continue;
        int threat=0;
        for (const auto& foe : forces) {
            const bool is_foe = uses_theater_diplomacy(board) ? countries_hostile(board, country, foe.country)
                                                              : (foe.group != group);
            if (!is_foe || foe.category == ArmyCategory::navy || foe.category == ArmyCategory::fort) continue;
            int distance=board.grid.distance(foe.tile,city);
            if (distance<=3) threat+=4-distance;
        }
        if (!threat) continue;
        for (const auto& force : forces) {
            const bool is_own = uses_theater_diplomacy(board) ? (force.country == country)
                                                              : (force.group == group);
            if (!is_own || force.category==ArmyCategory::navy || force.category==ArmyCategory::fort) continue;
            const auto& origin=board.tiles[force.tile];
            if (!origin.unit) continue;
            const auto& unit=*origin.unit;
            const bool committed=prior.reserve_city==city && prior.reserve_unit==unit.identity;
            const int distance=board.grid.distance(force.tile,city);
            if (!unit.identity || origin.terrain_id==1 || std::int64_t{unit.strength}*2<unit.maximum_strength ||
                distance>10 || board.grid.distance(force.tile,order.target)<=3 ||
                (holding && force.tile!=city) || (force.tile==city && !holding) ||
                (force.tile!=city && reserve_ai_garrison(board,defs,force.tile,true,visible))) continue;
            const int score=75+4*site.construction->level+(site.objective==1?24:0)+
                (site.construction->capital_id>=0?22:0)+6*std::min(5,threat)-5*distance+(committed?30:0);
            if (score<=best) continue;
            // A reserve on another island or across an impassable approach cannot cover the city.
            if (distance>0) {
                const int movement=defs.armies.at(unit.definition_index).movement;
                const auto reach=query_movement(board,defs,force.tile,{country,true,3*movement,visible,vis_mode});
                if (reach.path_to(city).empty()) continue;
            }
            best=score;
            order.reserve_city=city;
            order.reserve_unit=unit.identity;
        }
    }
}
} // namespace

// With no field force left, compare the domestic production a new formation can cover.
// The two-turn movement budget estimates its reach once recruitment finishes.
std::optional<AiPlan> recover_field_army(const CombatSnapshot& board, const CombatDefinitions& defs,
                                        const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                        std::span<const std::uint8_t> visible) {
    const auto& nation = board.countries.at(country);
    const bool scoped_sector = board.city_industry && board.player_sector >= 0 && !nation.ai_controlled;
    const auto formations = formation_tiles(board, country);
    if (nation.morale_pressure > 0 || std::any_of(formations.begin(), formations.end(),
        [&](int tile) {
            const auto& u = board.tiles[tile].unit;
            if (!u || (scoped_sector && !commands_unit(board, country, tile))) return false;
            if (board.city_industry && defs.armies.at(u->definition_index).category == ArmyCategory::fort) return false;
            return true;
        })) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (board.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }
    const auto vis_mode = board.city_industry ? MovementVisibilityMode::fog_mask_units
                                              : MovementVisibilityMode::unrestricted;
    const auto provisions = std::int64_t{nation.resources.food} + country_income(board,defs,country).food;
    std::tuple<bool,std::int64_t,int> best;
    std::optional<AiPlan> plan;
    for (int site : nation.territory_order) {
        if (board.player_sector >= 0 && !commands_site(board, country, site)) continue;
        const auto recruit = recovery_recruit(board,defs,country,site,provisions);
        if (!recruit) continue;
        const auto& army = defs.armies.at(recruit->definition_index);
        CombatUnitSnapshot unit{};
        unit.definition_index = recruit->definition_index;
        unit.transported = recruit_has_transport(nation,army.category);
        const auto march = query_movement(board,defs,site,unit,{country,true,2*army.movement,vis,vis_mode});
        std::int64_t revenue = 0;
        for (const auto& step : march.nodes) {
            const auto& tile = board.tiles[step.tile];
            if (tile.country != country || !tile.construction) continue;
            const auto income = tile_income(tile,defs);
            revenue += std::int64_t{income.money} + income.industry + income.food;
        }
        const int pressure = ai_nearby_threat(board,defs,site,bounds,vis);
        const auto score = std::tuple{pressure == 0,revenue,-pressure};
        if (!plan || score > best) {
            best = score;
            plan = AiPlan{recruit->card,site,site,site,AiPlanKind::card};
        }
    }
    if (plan) {
        auto& order = plan->new_front.emplace();
        order.target = plan->intermediate;
        order.mission = FrontMission::regroup;
        order.sector = nearest_sector(board.grid,battle.command_centers,order.target);
        order.issued_round = battle.round;
        order.reviewed_round = battle.round;
        order.approach = 0;
    }
    return plan;
}

void review_front(CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country,
                  std::span<const std::uint8_t> visible, const TheaterBeliefState* belief) {
    if (battle.command_centers.empty()) return;
    auto& nation = board.countries.at(country);
    auto& order = nation.front;
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (board.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }
    std::optional<TheaterBeliefState> local_belief;
    const TheaterBeliefState* active_belief = belief;
    if (board.city_industry && !active_belief) {
        local_belief = build_theater_belief_state(board, defs, battle, country, vis);
        active_belief = &*local_belief;
    }
    const bool valid = still_valid(board,defs,order,country,vis,active_belief);
    if (battle.round == order.reviewed_round && (valid || order.target < 0)) return;
    const int upkeep = country_food_consumption(board,defs,country);
    const bool shortage = nation.morale_pressure > 0 ||
        nation.resources.food + country_income(board,defs,country).food < upkeep;
    std::vector<Force> forces;
    std::vector<int> sites;
    std::vector<int> sector_strength(battle.command_centers.size());
    std::vector<int> sector_ports(battle.command_centers.size());
    std::map<int, bool> isolated_enemies;
    for (const auto& [id, other] : board.countries) {
        if (id != country && !countries_hostile(board, country, id)) continue;
        // In full conquest a force may survive the loss of its recruitment sites.
        // Its surviving units are real objectives and can move or disappear between orders.
        const bool isolated_enemy = id != country && battle.victory_mode != 0 &&
            std::none_of(other.territory_order.begin(), other.territory_order.end(), [&](int hex) {
                const auto& building = board.tiles[hex].construction;
                return building && building->type >= 0 && building->type <= 3;
            });
        if (isolated_enemy) isolated_enemies[id] = true;
        if (!board.city_industry || id == country) {
            for (int tile : territory_and_posts(board, id)) {
                const auto& t = board.tiles[tile];
                if (t.unit && t.force_country() == id) {
                    const auto category = defs.armies.at(t.unit->definition_index).category;
                    forces.push_back({tile,other.relationship_group,category,id});
                    if (id == country && category != ArmyCategory::fort)
                        ++sector_strength[nearest_sector(board.grid,battle.command_centers,tile)];
                }
                if (t.country == id && t.construction && (t.construction->type != 4 || shortage)) {
                    sites.push_back(tile);
                    if (id == country && t.construction->type == 3)
                        ++sector_ports[nearest_sector(board.grid,battle.command_centers,tile)];
                } else if (isolated_enemy && t.unit && t.force_country() == id) {
                    sites.push_back(tile);
                }
            }
        } else {
            // Theater mode: public enemy settlements from territory_order; units strictly if directly visible.
            for (int tile : other.territory_order) {
                const auto& t = board.tiles[tile];
                if (t.country == id && t.construction && (t.construction->type != 4 || shortage)) {
                    sites.push_back(tile);
                }
            }
            for (int tile : territory_and_posts(board, id)) {
                if (!is_tile_directly_visible(board, vis, tile)) continue;
                const auto& t = board.tiles[tile];
                if (t.unit && t.force_country() == id) {
                    const auto category = defs.armies.at(t.unit->definition_index).category;
                    forces.push_back({tile,other.relationship_group,category,id});
                    if (isolated_enemy && !(t.country == id && t.construction && (t.construction->type != 4 || shortage))) {
                        sites.push_back(tile);
                    }
                }
            }
        }
    }
    if (board.city_industry && active_belief) {
        for (const auto& vc : active_belief->vanished_contacts) {
            if (vc.map_tile < 0 || vc.present_prob_permille < 150) continue;
            if (!board.countries.contains(vc.owner) || !countries_hostile(board, country, vc.owner)) continue;
            forces.push_back({vc.map_tile, board.countries.at(vc.owner).relationship_group,
                              vc.inferred_category, vc.owner});
            if (isolated_enemies.contains(vc.owner) &&
                std::find(sites.begin(), sites.end(), vc.map_tile) == sites.end()) {
                sites.push_back(vc.map_tile);
            }
        }
    }
    std::map<int,int> interrupted;
    for (const auto& cargo : board.consignments) {
        if (cargo.country!=country) continue;
        const int link=interrupted_link(board,cargo,vis);
        if (link>=0) ++interrupted[link];
    }
    for (const auto& [link,count] : interrupted)
        if (std::find(sites.begin(),sites.end(),link)==sites.end()) sites.push_back(link);
    int best = std::numeric_limits<int>::min();
    FrontOrder next;
    for (int tile : sites) {
        const auto& site = board.tiles[tile];
        const bool ours = site.country == country;
        const auto sector = nearest_sector(board.grid,battle.command_centers,tile);
        int local = 0, enemies = 0, nearest = board.grid.tile_count();
        for (const auto& unit : forces) {
            const int distance = board.grid.distance(unit.tile,tile);
            const bool is_ours = uses_theater_diplomacy(board) ? (unit.country == country)
                                                               : (unit.group == nation.relationship_group);
            if (is_ours) {
                const bool can_occupy = unit.category != ArmyCategory::fort &&
                    (site.terrain_id == 1 ? unit.category == ArmyCategory::navy || board.tiles[unit.tile].unit->transported
                                         : unit.category != ArmyCategory::navy);
                if (can_occupy) nearest = std::min(nearest,distance);
                if (distance <= 6) ++local;
            } else if (distance <= 3) ++enemies;
        }
        const bool capital = site.construction && site.construction->capital_id >= 0;
        // Retaining a contested target secures its production across the opponent's turn.
        // When the threat leaves, the same city releases its field force for the next order.
        const bool contested_target = ours && order.target == tile && site.construction && site.construction->type != 4 &&
            (order.mission == FrontMission::advance || order.mission == FrontMission::defend);
        const bool threatened = enemies > 0 && (contested_target ||
            ((capital || site.objective == 1) && enemies+1 >= local/2));
        if (ours && !threatened && !shortage) continue;
        const bool food_target = shortage && !ours && nearest<=6 && tile_income(site,defs).food>0 && local>=enemies;
        const auto blocked=interrupted.find(tile);
        const bool close_to_convoy=blocked!=interrupted.end() && nearest<=12 && local>0;
        const bool known_site_unit = (!board.city_industry || is_tile_directly_visible(board, vis, tile))
                                         ? site.unit.has_value()
                                         : query_epistemic_tile(board, defs, country, vis, active_belief, tile, battle.round).has_hostile_unit;
        const bool isolated_force = !site.construction && known_site_unit && blocked==interrupted.end();
        if (!ours && shortage && !food_target && !close_to_convoy && !(isolated_force && nearest <= 3)) continue;
        if (blocked!=interrupted.end() && !close_to_convoy && !site.construction && !known_site_unit) continue;
        if (!ours && nearest == board.grid.tile_count()) continue;
        const auto mission = close_to_convoy ? FrontMission::restore_supply : !ours ? FrontMission::advance :
                             threatened ? FrontMission::defend : FrontMission::regroup;
        int score = 12*std::min(local,6) - 5*std::min(nearest,100) +
                    (capital ? 36 : 0) + (site.objective == 1 ? 75 : 0);
        if (site.construction) score += 4*site.construction->level;
        else if (isolated_force && nearest <= 12) score += 42;
        if (close_to_convoy) score += 75 + 12*std::min(blocked->second,3) - 7*enemies;
        if (food_target) score += std::min(75,3*tile_income(site,defs).food);
        if (mission == FrontMission::defend) score += 75 + 8*std::min(enemies,6);
        if (contested_target && threatened) score += 28;
        if (mission == FrontMission::advance) score -= 7*enemies;
        score += 2*std::min(sector_strength[sector],8);
        if (site.terrain_id == 1) score += 3*std::min(sector_ports[sector],3);
        int stalled = 0;
        if (valid && order.target == tile && order.mission == mission) {
            stalled = nearest < order.approach ? 0 : order.stalled + (battle.round != order.reviewed_round);
            score += battle.round-order.issued_round < 4 ? 60 : 22;
            if (mission == FrontMission::advance || mission == FrontMission::restore_supply)
                score -= 10*std::min(stalled,12);
        }
        if (score <= best) continue;
        best = score;
        next.target = tile;
        next.mission = mission;
        next.sector = sector;
        next.approach = nearest;
        next.stalled = stalled;
    }
    next.issued_round = order.target == next.target && order.mission == next.mission ? order.issued_round : battle.round;
    next.reviewed_round = battle.round;
    assign_reserve(board,defs,country,forces,sites,order,next,vis);
    assign_overseas_expedition(board,defs,country,order,next,vis,active_belief);
    order = next;
}

FrontOrder plan_player_sector_front(const CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    std::span<const std::uint8_t> visible,
                                    const TheaterBeliefState* belief) {
    FrontOrder out{};
    if (!board.countries.contains(country) || board.player_sector < 0) return out;
    const int psec = board.player_sector;
    const auto& nation = board.countries.at(country);
    const FrontOrder& prior = nation.front;

    // Connected dry-land components prevent un-embarked home-theater armies (e.g. France Sector 6)
    // from locking onto unreachable cross-sea objectives (e.g. London across the Channel).
    std::vector<int> land_comp(board.tiles.size(), -1);
    {
        int next_comp = 0;
        std::queue<int> bfs;
        for (int start = 0; start < board.grid.tile_count(); ++start) {
            const auto& st_cell = board.tiles[start];
            if (!st_cell.active || st_cell.terrain_id == 1 || land_comp[start] >= 0) continue;
            land_comp[start] = next_comp;
            bfs.push(start);
            while (!bfs.empty()) {
                const int cur = bfs.front();
                bfs.pop();
                for (int nb : board.grid.neighbors(cur)) {
                    if (nb < 0 || !board.tiles[nb].active || board.tiles[nb].terrain_id == 1 || land_comp[nb] >= 0) {
                        continue;
                    }
                    land_comp[nb] = next_comp;
                    bfs.push(nb);
                }
            }
            ++next_comp;
        }
    }

    struct OwnUnitInfo {
        int tile = -1;
        ArmyCategory cat = ArmyCategory::infantry;
        bool transported = false;
        bool on_sea = false;
        int strength = 0;
        int comp = -1;
    };
    std::vector<OwnUnitInfo> own_units;
    for (int tid : formation_tiles(board, country)) {
        if (!commands_unit(board, country, tid)) continue;
        const auto& cell = board.tiles[tid];
        if (!cell.unit) continue;
        const auto cat = defs.armies.at(cell.unit->definition_index).category;
        if (cat == ArmyCategory::fort) continue;
        own_units.push_back({tid, cat, cell.unit->transported, cell.terrain_id == 1, cell.unit->strength,
                             cell.terrain_id == 1 ? -1 : land_comp[tid]});
    }

    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (board.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }
    std::optional<TheaterBeliefState> local_belief;
    const TheaterBeliefState* active_belief = belief;
    if (board.city_industry && !active_belief) {
        local_belief = build_theater_belief_state(board, defs, battle, country, vis);
        active_belief = &*local_belief;
    }
    struct EpistemicHostileForce {
        int tile = -1;
        int strength = 0;
        ArmyCategory category = ArmyCategory::infantry;
        bool transported = false;
        bool on_sea = false;
    };
    std::vector<EpistemicHostileForce> hostile_units;
    for (const auto& [oid, other] : board.countries) {
        if (oid == country || !countries_hostile(board, country, oid)) continue;
        for (int ot : territory_and_posts(board, oid)) {
            if (board.city_industry && !is_tile_directly_visible(board, vis, ot)) continue;
            const auto& cell = board.tiles[ot];
            if (cell.unit && cell.force_country() == oid) {
                const auto fcat = defs.armies.at(cell.unit->definition_index).category;
                if (fcat != ArmyCategory::fort) {
                    hostile_units.push_back({ot, cell.unit->strength, fcat, cell.unit->transported, cell.terrain_id == 1});
                }
            }
        }
    }
    if (board.city_industry && active_belief) {
        for (const auto& vc : active_belief->vanished_contacts) {
            if (vc.map_tile < 0 || vc.present_prob_permille < 150 || vc.inferred_category == ArmyCategory::fort) continue;
            if (!board.countries.contains(vc.owner) || !countries_hostile(board, country, vc.owner)) continue;
            hostile_units.push_back({vc.map_tile, vc.discounted_strength, vc.inferred_category, vc.transported,
                                     board.tiles[vc.map_tile].terrain_id == 1});
        }
    }

    // 1. Check whether a key city/capital in player_sector faces genuine ground siege pressure (Lanchester threat ratio).
    int best_def_score = std::numeric_limits<int>::min();
    int best_def_city = -1;
    for (int tile : nation.territory_order) {
        const auto& cell = board.tiles[tile];
        if (!cell.construction || cell.construction->type == 4 || site_sector(board, tile) != psec) continue;
        const bool is_key = cell.construction->capital_id >= 0 || cell.objective == 1 || cell.construction->level >= 3;
        if (!is_key && cell.construction->type != 0 && cell.construction->type != 3) continue;
        int foe_str_3 = 0;
        int foe_adj = 0;
        const int city_comp = cell.terrain_id == 1 ? -1 : land_comp[tile];
        for (const auto& hf : hostile_units) {
            const int d = board.grid.distance(tile, hf.tile);
            if (d > 3) continue;
            const bool can_threaten_land =
                (!hf.on_sea && hf.category != ArmyCategory::navy && land_comp[hf.tile] == city_comp) ||
                (hf.transported && d <= 2);
            if (!can_threaten_land) continue;
            foe_str_3 += hf.strength;
            if (d == 1) ++foe_adj;
        }
        if (foe_str_3 == 0) continue;
        int own_str_3 = 0;
        for (const auto& ou : own_units) {
            if (!ou.on_sea && ou.cat != ArmyCategory::navy && board.grid.distance(tile, ou.tile) <= 3) {
                own_str_3 += ou.strength;
            }
        }
        if (foe_adj > 0 || (is_key && foe_str_3 * 4 >= std::max(1, own_str_3) * 3)) {
            const int sc = foe_str_3 / 4 + (foe_adj * 35) + (cell.construction->capital_id >= 0 ? 80 : 0) +
                           (cell.objective == 1 ? 60 : 0) + cell.construction->level * 8;
            if (sc > best_def_score) {
                best_def_score = sc;
                best_def_city = tile;
            }
        }
    }
    if (best_def_city >= 0) {
        out.mission = FrontMission::defend;
        out.target = best_def_city;
        out.sector = psec;
        out.issued_round = (prior.target == best_def_city && prior.mission == FrontMission::defend)
                               ? prior.issued_round
                               : battle.round;
        out.reviewed_round = battle.round;
        return out;
    }

    // 2. Otherwise evaluate reachable offensive objectives (both within psec and across adjacent sector borders).
    auto is_coastal = [&](int tid) {
        if (board.tiles[tid].terrain_id == 1) return false;
        for (int n : board.grid.neighbors(tid)) {
            if (n >= 0 && board.tiles[n].active && board.tiles[n].terrain_id == 1) return true;
        }
        return false;
    };

    // Build fog-safe list of candidate hostile objectives (public settlements + directly visible forces + DBN contacts).
    std::vector<int> objective_tiles;
    std::vector<std::uint8_t> objective_seen(board.tiles.size(), 0);
    auto add_objective = [&](int ot) {
        if (ot < 0 || static_cast<std::size_t>(ot) >= board.tiles.size() || objective_seen[ot]) return;
        objective_seen[ot] = 1;
        objective_tiles.push_back(ot);
    };
    for (const auto& [oid, other] : board.countries) {
        if (oid == country || !countries_hostile(board, country, oid)) continue;
        for (int ot : other.territory_order) {
            const auto& cell = board.tiles[ot];
            if (cell.country == oid && cell.construction && cell.construction->type != 4) {
                add_objective(ot);
            }
        }
        for (int ot : territory_and_posts(board, oid)) {
            if (board.city_industry && !is_tile_directly_visible(board, vis, ot)) continue;
            const auto& cell = board.tiles[ot];
            if (!cell.construction && cell.unit && cell.force_country() == oid) {
                add_objective(ot);
            }
        }
    }
    if (board.city_industry && active_belief) {
        for (const auto& vc : active_belief->vanished_contacts) {
            if (vc.map_tile < 0 || vc.present_prob_permille < 150) continue;
            if (!board.countries.contains(vc.owner) || !countries_hostile(board, country, vc.owner)) continue;
            if (!board.tiles[vc.map_tile].construction) add_objective(vc.map_tile);
        }
    }

    // Check whether any hostile site/unit exists on the same dry-land landmass as un-embarked units in player_sector.
    // Island powers (e.g. Britain on Great Britain, Haiti on Hispaniola, Japan) must project across sea straits
    // toward coastal objectives even before regiments step into the water (`ou.transported`).
    bool has_same_land_hostile = false;
    for (int ot : objective_tiles) {
        const auto& cell = board.tiles[ot];
        if (cell.terrain_id == 1) continue;
        for (const auto& ou : own_units) {
            if (!ou.on_sea && !ou.transported && ou.cat != ArmyCategory::navy && ou.comp == land_comp[ot]) {
                has_same_land_hostile = true;
                break;
            }
        }
        if (has_same_land_hostile) break;
    }

    int best_adv_score = std::numeric_limits<int>::min();
    int best_adv_tile = -1;
    int best_adv_approach = board.grid.tile_count();
    int fallback_global_score = std::numeric_limits<int>::min();
    int fallback_global_tile = -1;
    int fallback_global_approach = board.grid.tile_count();
    for (int ot : objective_tiles) {
        const auto& cell = board.tiles[ot];
        const bool sea_tgt = cell.terrain_id == 1;
        const bool coastal_tgt = !sea_tgt && is_coastal(ot);
        int nearest_same_land = board.grid.tile_count();
        int nearest_amphib = board.grid.tile_count();
        int local_own_6 = 0;
        for (const auto& ou : own_units) {
            const int d = board.grid.distance(ou.tile, ot);
            if (sea_tgt) {
                if (ou.cat == ArmyCategory::navy || ou.transported) {
                    nearest_same_land = std::min(nearest_same_land, d);
                    if (d <= 6) ++local_own_6;
                }
            } else {
                if (!ou.on_sea && !ou.transported && ou.cat != ArmyCategory::navy && ou.comp == land_comp[ot]) {
                    nearest_same_land = std::min(nearest_same_land, d);
                    if (d <= 6) ++local_own_6;
                } else if (coastal_tgt && (ou.transported || (!has_same_land_hostile && ou.cat != ArmyCategory::navy))) {
                    nearest_amphib = std::min(nearest_amphib, d);
                }
            }
        }
        const int nearest = std::min(nearest_same_land, nearest_amphib);
        if (nearest >= board.grid.tile_count()) continue;
        int local_foe_3 = 0;
        for (const auto& hf : hostile_units) {
            if (board.grid.distance(ot, hf.tile) <= 3) ++local_foe_3;
        }
        const int dist_pen = nearest <= 20 ? 6 * nearest : 120 + 2 * (nearest - 20);
        int sc = 110 - dist_pen + 12 * std::min(local_own_6, 6) - 5 * std::min(local_foe_3, 6);
        if (nearest_same_land < board.grid.tile_count()) sc += 24;
        if (site_sector(board, ot) == psec) sc += 16;
        if (cell.construction) {
            if (cell.construction->capital_id >= 0) sc += 38;
            sc += 6 * cell.construction->level;
        } else {
            sc += 18;
        }
        if (cell.objective == 1) sc += 52;
        if (prior.target == ot && prior.mission == FrontMission::advance) {
            const int stalled = nearest < prior.approach ? 0 : prior.stalled + (battle.round != prior.reviewed_round);
            sc += (battle.round - prior.issued_round < 4 ? 32 : 12) - 10 * std::min(stalled, 8);
        }
        const int range_cap = nearest_same_land < board.grid.tile_count() ? 96 : 48;
        if (nearest <= range_cap) {
            if (sc > best_adv_score) {
                best_adv_score = sc;
                best_adv_tile = ot;
                best_adv_approach = nearest;
            }
        } else if (sc > fallback_global_score) {
            fallback_global_score = sc;
            fallback_global_tile = ot;
            fallback_global_approach = nearest;
        }
    }
    if (best_adv_tile < 0 && fallback_global_tile >= 0) {
        best_adv_tile = fallback_global_tile;
        best_adv_approach = fallback_global_approach;
    }
    if (best_adv_tile >= 0) {
        out.mission = FrontMission::advance;
        out.target = best_adv_tile;
        out.sector = psec;
        out.approach = best_adv_approach;
        out.issued_round = (prior.target == best_adv_tile && prior.mission == FrontMission::advance)
                               ? prior.issued_round
                               : battle.round;
        if (prior.target == best_adv_tile && prior.mission == FrontMission::advance) {
            out.stalled = best_adv_approach < prior.approach ? 0 : prior.stalled + (battle.round != prior.reviewed_round);
        }
        out.reviewed_round = battle.round;
        return out;
    }

    // 3. Peaceful / unthreatened fallback: hold primary city in player_sector.
    for (int tile : nation.territory_order) {
        const auto& cell = board.tiles[tile];
        if (cell.construction && cell.construction->type == 0 && site_sector(board, tile) == psec) {
            out.mission = FrontMission::defend;
            out.target = tile;
            out.sector = psec;
            out.issued_round = out.reviewed_round = battle.round;
            break;
        }
    }
    return out;
}

std::optional<AiPlan> front_provisions(const CombatSnapshot& board,const CombatDefinitions& defs,
                                       int country) {
    const auto& nation=board.countries.at(country);
    const int upkeep=country_food_consumption(board,defs,country);
    if (upkeep == 0) return {};
    const int income=country_income(board,defs,country).food;
    int city_markets = 0;
    int port_markets = 0;
    for (int tid : nation.territory_order) {
        const auto& c = board.tiles[tid].construction;
        if (!board.tiles[tid].active || !c || c->facility != 1) continue;
        if (c->type == 0) ++city_markets;
        else ++port_markets;
    }
    const bool has_market = (city_markets + port_markets) > 0;
    // Proactive agricultural expansion for marketless or single-port-exposed nations ([P11, p.5] Dynamic Engine):
    // once army upkeep approaches domestic carrying capacity, invest surplus treasury into farms/admin_mob
    // even before the ration buffer runs dry so empires never starve if a lone coastal port is raided.
    const bool marketless_ceiling =
        board.city_industry && (!has_market || (city_markets == 0 && port_markets <= 1)) &&
        income <= upkeep + 10 && nation.resources.money >= 240;
    const int ration_multiple = (board.city_industry && nation.resources.money >= 600) ? 3 : 2;
    if (!marketless_ceiling && nation.resources.food>=ration_multiple*upkeep) return {};
    const int deficit=ration_multiple*upkeep-income-nation.resources.food;
    if (!marketless_ceiling && deficit<=0) return {};
    std::optional<AiPlan> market, farm;
    int price=std::numeric_limits<int>::max(), extra=0;
    for (int id:nation.territory_order) {
        const auto& t=board.tiles[id];
        if (!t.construction) continue;
        if (board.player_sector >= 0 && !commands_site(board, country, id)) continue;
        if (deficit > 0 && market_available(board,country,id,2)) {
            for (int offer : {deficit>=100 ? 3 : 2,2}) {
                const auto quote=quote_trade(board,country,id,offer);
                if (!quote.affordable || quote.cost.money>=price ||
                    (market && market->card==3 && offer==2)) continue;
                market=AiPlan{offer,id,id,id,AiPlanKind::trade};
                price=quote.cost.money;
                break;
            }
        }
        if (t.construction->type!=4 || !defs.cards.contains(44) || !can_play_card(board,defs,country,44,id)) continue;
        auto improved=t;
        ++improved.construction->level;
        const int gain=tile_income(improved,defs).food-tile_income(t,defs).food;
        if (gain>extra) { extra=gain; farm=AiPlan{44,id,id,id,AiPlanKind::card}; }
    }
    if (marketless_ceiling && nation.resources.food + income >= upkeep) {
        if (farm) return farm;
        for (int city : nation.territory_order) {
            if (board.player_sector >= 0 && !commands_site(board, country, city)) continue;
            if (can_develop(board, country, city, ReformTrack::admin_mob))
                return AiPlan{static_cast<int>(ReformTrack::admin_mob), city, city, city, AiPlanKind::reform};
        }
        if (deficit > 0 && market) return market;
        return {};
    }
    // With rations for the next turn, expand permanent income before repeated imports.
    if (farm && nation.resources.food+income>=upkeep && income<upkeep) return farm;
    if (market || farm) return market ? market : farm;
    // An isolated army can still fund domestic grain through a surviving city.
    // The income is credited by the next country turn, so the present shortage still applies.
    if (nation.resources.food+income < upkeep) {
        for (int city : nation.territory_order) {
            if (board.player_sector >= 0 && !commands_site(board, country, city)) continue;
            if (can_develop(board,country,city,ReformTrack::admin_mob))
                return AiPlan{static_cast<int>(ReformTrack::admin_mob),city,city,city,AiPlanKind::reform};
        }
    }
    return {};
}

std::optional<AiPlan> front_development(const CombatSnapshot& board,const CombatDefinitions& defs,
                                        int country,const FrontOrder& order) {
    const auto& nation = board.countries.at(country);
    const DoctrineWeightProfile wp = board.city_industry
        ? resolve_doctrine_profile(defs, nation, country)
        : DoctrineWeightProfile{};
    const int min_money = board.city_industry ? std::max(80, 150 - (wp.economic_development - 100) / 2) : 150;
    const int min_ind = board.city_industry ? std::max(25, 50 - (wp.economic_development - 100) / 5) : 50;
    // Keep next turn's provisions and a recruitment budget available.
    if (nation.resources.money < min_money || nation.resources.industry < min_ind) return {};
    const int upkeep=country_food_consumption(board,defs,country);
    if (nation.resources.food < upkeep) return {};
    std::vector<int> cities;
    int ports = 0, ships = 0, ground = 0, workshops = 0;
    for (int id : nation.territory_order) {
        const auto& site = board.tiles[id];
        if (site.construction) {
            if (site.construction->type == 0 && site.fire == 0 &&
                (board.player_sector < 0 || commands_site(board, country, id))) cities.push_back(id);
            ports += site.construction->type == 3;
            workshops += site.construction->type == 2;
        }
        if (!site.unit || site.force_country() != country) continue;
        const auto category = defs.armies.at(site.unit->definition_index).category;
        ships += category == ArmyCategory::navy;
        ground += category != ArmyCategory::fort && category != ArmyCategory::navy;
    }
    if (cities.empty()) return {};
    const std::array<int, 4> base_demand{
        ground + (order.mission == FrontMission::defend ? 4 : 0),
        3*workshops + static_cast<int>(nation.territory_order.size()>100),
        2*ports + ships,
        order.mission == FrontMission::regroup || nation.resources.food < 2*upkeep ? 12 : 3};
    const std::array<int, 4> demand{
        (base_demand[0] * wp.offense_tempo) / 100,
        (base_demand[1] * wp.depth_defense) / 100,
        (base_demand[2] * wp.amphibious_projection) / 100,
        (base_demand[3] * wp.economic_development) / 100};
    const int reserve_money = board.city_industry ? std::max(60, 120 - (wp.economic_development - 100) / 2) : 120;
    const int reserve_ind = board.city_industry ? std::max(20, 40 - (wp.economic_development - 100) / 5) : 40;
    int best = 0;
    int best_funds = -1;
    std::optional<AiPlan> plan;
    for (int city : cities) {
        const auto sfunds = board.city_industry ? sector_funds(board, country, site_sector(board, city)) : nation.resources;
        const int fscore = sfunds.money + 2 * sfunds.industry;
        for (auto track : reform_tracks) {
            const int key = static_cast<int>(track), level = nation.reform_level(track);
            if (!can_develop(board,country,city,track)) continue;
            const auto cost = reform_cost(level+1);
            if (nation.resources.money-cost.money < reserve_money || nation.resources.industry-cost.industry < reserve_ind) continue;
            const int value = std::min(24,demand[key])/(level+1);
            if (value > best || (value == best && fscore > best_funds)) {
                best = value;
                best_funds = fscore;
                plan = AiPlan{key,city,city,city,AiPlanKind::reform};
            }
        }
    }
    return plan;
}

std::optional<AiPlan> front_equipment(const CombatSnapshot& board,const CombatDefinitions& defs,
                                      int country,const FrontOrder& order) {
    const auto& nation=board.countries.at(country);
    if (order.target<0) return {};
    // Equip the closest compatible field unit. One pending shipment or production order supplies
    // demand; watch the live depot and recipient again before spending on another batch.
    int recipient=-1, distance=17;
    for (int id:nation.territory_order) {
        const auto& unit=board.tiles[id].unit;
        if (!unit || unit->equipment!=OrdnanceId::none || unit->strength<unit->maximum_strength/2) continue;
        if (defs.armies.at(unit->definition_index).category==ArmyCategory::fort) continue;
        const int range=board.grid.distance(id,order.target);
        if (range>=distance) continue;
        if (std::any_of(board.consignments.begin(),board.consignments.end(),
                        [&](const auto& c){return c.recipient==unit->identity;})) continue;
        recipient=id;
        distance=range;
    }
    if (recipient<0) return {};
    const auto& unit=*board.tiles[recipient].unit;
    const auto category=defs.armies.at(unit.definition_index).category;
    for (auto item:field_equipment) {
        if (!fits_field_unit(item,category)) continue;
        const int key=static_cast<int>(item);
        if (!find_supply_route(board,country,recipient,item).empty())
            return AiPlan{key,recipient,recipient,recipient,AiPlanKind::dispatch};
        if (order.mission==FrontMission::regroup || nation.resources.food<country_food_consumption(board,defs,country))
            continue;
        const auto& spec=ordnance_spec(item);
        if (nation.resources.money<2*spec.cost_money || nation.resources.industry<2*spec.cost_industry) continue;
        int workshop=-1, march=13;
        for (int id:nation.territory_order) {
            auto depot=board.depots.find(id);
            if (depot!=board.depots.end() && (depot->second.production==item || depot->second.stock[key]>0))
                return {};
            if (!can_manufacture(board,country,id,item)) continue;
            const int d=board.grid.distance(id,recipient);
            if (d<march) { workshop=id; march=d; }
        }
        if (workshop>=0) return AiPlan{key,workshop,workshop,workshop,AiPlanKind::manufacture};
    }
    return {};
}

std::optional<AiPlan> front_recruitment(const CombatSnapshot& board, const CombatDefinitions& defs,
                                        int country, const FrontOrder& order,
                                        std::span<const std::uint8_t> visible,
                                        const TheaterBeliefState* belief) {
    const auto& nation = board.countries.at(country);
    if (!board.city_industry) {
        if (order.target < 0 || order.mission == FrontMission::regroup) return {};
        const int target = order.target;
        int best = 0;
        std::optional<AiPlan> plan;
        for (int tile : nation.territory_order) {
            const auto& t = board.tiles[tile];
            if (!t.construction || t.unit) continue;
            if (board.player_sector >= 0 && !commands_site(board, country, tile)) continue;
            const int distance = board.grid.distance(tile,target);
            if (distance > 12) continue;
            // Only commit to reinforcing a front where the local force is small.
            int stationed = 0;
            for (int neighbor : board.grid.neighbors(tile))
                if (neighbor >= 0 && board.tiles[neighbor].force_country() == country && board.tiles[neighbor].unit) ++stationed;
            if (stationed >= 3) continue;
            // The same recruitment cards, national technologies, costs and cooldowns as the player.
            for (int card : {0, 18, 27, 33}) {
                if (!defs.cards.contains(card) || !can_play_card(board,defs,country,card,tile)) continue;
                const auto price = card_cost(defs,card,&t);
                const auto remaining = balance_after_card(sector_funds(board,country,site_sector(board,tile)),card,price);
                if (order.mission == FrontMission::advance && remaining.money < price.money/2) continue;
                const int score = 80 - 4*distance - 8*stationed + (tile == target ? 24 : 0)
                                + (order.mission == FrontMission::advance && stationed > 0 && card != 0 ? 12 : 0);
                if (score > best) {
                    best = score;
                    plan = AiPlan{card,tile,tile,tile,AiPlanKind::card};
                }
            }
        }
        return plan;
    }

    // In city_industry theater mode, evaluate every commanded sector's active directive and front threats.
    const int upkeep = country_food_consumption(board, defs, country);
    const int food_inc = country_income(board, defs, country).food;
    const int next_food = nation.resources.food + food_inc;
    if (nation.morale_pressure > 0 || next_food < upkeep) return {};

    int city_markets = 0;
    int port_markets = 0;
    for (int id : nation.territory_order) {
        const auto& cell = board.tiles[id];
        if (!cell.active || !cell.construction || cell.construction->facility != 1) continue;
        if (cell.construction->type == 0) ++city_markets;
        else ++port_markets;
    }
    const bool has_market = (city_markets + port_markets) > 0;
    const int sustainable_import_cap = std::min(160, city_markets * 80 + port_markets * 48);
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (vis.empty()) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }

    struct SectorAnchor {
        int sector = -1;
        int target = -1;
        FrontMission mission = FrontMission::advance;
        int priority = 50;
    };
    std::vector<SectorAnchor> anchors;
    const bool human_home_turn = !nation.ai_controlled && board.player_sector >= 0 && !board.delegated_turn;
    if (!human_home_turn) {
        for (const auto& [sector, dir] : nation.theater_directives) {
            if (dir.target >= 0 && dir.mission != FrontMission::regroup) {
                anchors.push_back({sector, dir.target, dir.mission, dir.priority});
            }
        }
    }
    if (order.target >= 0 && order.mission != FrontMission::regroup) {
        const int order_sec = order.sector >= 0 ? order.sector : site_sector(board, order.target);
        anchors.push_back({order_sec, order.target, order.mission, 95});
    }
    if (human_home_turn) {
        // Advisor for human's own commanded sector also anchors around threatened owned key cities.
        for (int tile : nation.territory_order) {
            const auto& cell = board.tiles[tile];
            if (cell.construction && site_sector(board, tile) == board.player_sector && cell.construction->type != 4) {
                if (order.target < 0 || cell.construction->capital_id >= 0 || cell.objective == 1) {
                    anchors.push_back({board.player_sector, tile, FrontMission::defend, cell.objective == 1 ? 85 : 65});
                }
            }
        }
    }
    if (anchors.empty()) return {};

    int own_inf = 0, own_cav = 0, own_art = 0, own_navy = 0, own_ports = 0;
    for (int id : territory_and_posts(board, country)) {
        const auto& cell = board.tiles[id];
        if (cell.country == country && cell.construction && cell.construction->type == 3) ++own_ports;
        if (cell.unit && cell.force_country() == country) {
            switch (defs.armies.at(cell.unit->definition_index).category) {
            case ArmyCategory::infantry: ++own_inf; break;
            case ArmyCategory::cavalry: ++own_cav; break;
            case ArmyCategory::artillery: ++own_art; break;
            case ArmyCategory::navy: ++own_navy; break;
            case ArmyCategory::fort: break;
            }
        }
    }

    int best = 0;
    std::optional<AiPlan> plan;
    for (int tile : nation.territory_order) {
        const auto& t = board.tiles[tile];
        if (!t.construction || t.unit || t.fire > 0) continue;
        if (t.construction->type < 0 || t.construction->type > 3) continue;
        if (!commands_site(board, country, tile)) continue;
        const int sec = site_sector(board, tile);

        int best_dist = 999;
        FrontMission local_mission = FrontMission::defend;
        int anchor_target = -1;
        int anchor_prio = 0;
        for (const auto& a : anchors) {
            const int d = board.grid.distance(tile, a.target);
            const int radius_limit = a.sector == sec ? 16 : 10;
            if (d <= radius_limit && (a.sector == sec || anchor_target < 0 || d < best_dist)) {
                if (a.sector == sec || d < best_dist) {
                    best_dist = d;
                    local_mission = a.mission;
                    anchor_target = a.target;
                    anchor_prio = a.priority;
                }
            }
        }
        if (anchor_target < 0) continue;

        int stationed = 0;
        int nearby_enemy = 0;
        for (int neighbor : board.grid.neighbors(tile)) {
            if (neighbor < 0 || !is_tile_directly_visible(board, vis, neighbor)) continue;
            const auto& nb = board.tiles[neighbor];
            if (!nb.unit) continue;
            if (nb.force_country() == country) ++stationed;
            else if (tile_hostile_to(board, country, nb)) ++nearby_enemy;
        }
        if (stationed >= 4 && nearby_enemy == 0) continue;

        std::vector<int> candidate_cards;
        if (defs.construction_recruits.contains(t.construction->type) &&
            t.construction->level >= 1 &&
            t.construction->level <= static_cast<int>(defs.construction_recruits.at(t.construction->type).size())) {
            auto recruits = defs.construction_recruits.at(t.construction->type).at(t.construction->level - 1);
            if (city_remounts(nation, t)) recruits.push_back({6, 0});
            for (const auto& rec : recruits) {
                for (int grade = rec.grade; grade >= 0; --grade) {
                    if (const auto cid = army_card(defs, rec.army_type, grade)) {
                        if (std::find(candidate_cards.begin(), candidate_cards.end(), *cid) == candidate_cards.end()) {
                            candidate_cards.push_back(*cid);
                        }
                    }
                }
            }
        }
        if (candidate_cards.empty()) {
            for (int c : {0, 18, 27, 33}) {
                if (defs.cards.contains(c)) candidate_cards.push_back(c);
            }
        }

        int foe_fortified = 0;
        int foe_artillery = 0;
        int foe_navy_near = 0;
        {
            const int w = board.grid.width, h = board.grid.height;
            const int cx = anchor_target % w, cy = anchor_target / w;
            for (int row = std::max(0, cy - 3); row <= std::min(h - 1, cy + 3); ++row) {
                for (int dc = -4; dc <= 4; ++dc) {
                    const int raw_col = cx + dc;
                    if (!board.grid.wrap_east_west && (raw_col < 0 || raw_col >= w)) continue;
                    const int col = ((raw_col % w) + w) % w;
                    const int nid = row * w + col;
                    if (board.grid.distance(anchor_target, nid) > 3) continue;
                    const auto& nt = board.tiles[nid];
                    if (is_tile_directly_visible(board, vis, nid)) {
                        if (!tile_hostile_to(board, country, nt)) continue;
                        if (nt.installation.has_value()) ++foe_fortified;
                        if (nt.unit) {
                            const auto fcat = defs.armies.at(nt.unit->definition_index).category;
                            if (fcat == ArmyCategory::artillery) ++foe_artillery;
                            else if (fcat == ArmyCategory::fort) ++foe_fortified;
                        }
                    } else {
                        if (nt.country && countries_hostile(board, country, *nt.country) &&
                            nt.installation.has_value()) {
                            ++foe_fortified;
                        }
                        const auto ev = query_epistemic_tile(board, defs, country, vis, belief, nid);
                        if (ev.has_hostile_unit) {
                            if (ev.category == ArmyCategory::artillery) ++foe_artillery;
                            else if (ev.category == ArmyCategory::fort) ++foe_fortified;
                        }
                    }
                }
            }
            if (t.construction->type == 3) {
                const int px = tile % w, py = tile / w;
                for (int row = std::max(0, py - 4); row <= std::min(h - 1, py + 4); ++row) {
                    for (int dc = -5; dc <= 5; ++dc) {
                        const int raw_col = px + dc;
                        if (!board.grid.wrap_east_west && (raw_col < 0 || raw_col >= w)) continue;
                        const int col = ((raw_col % w) + w) % w;
                        const int nid = row * w + col;
                        if (board.grid.distance(tile, nid) > 4) continue;
                        const auto ev = query_epistemic_tile(board, defs, country, vis, belief, nid);
                        if (ev.has_hostile_unit && ev.category == ArmyCategory::navy) {
                            ++foe_navy_near;
                        }
                    }
                }
            }
        }

        const auto sec_funds = sector_funds(board, country, sec);
        const DoctrineWeightProfile wp = resolve_doctrine_profile(defs, nation, country);
        for (int card : candidate_cards) {
            if (!defs.cards.contains(card) || !can_play_card(board, defs, country, card, tile)) continue;
            const auto& cdef = defs.cards.at(card);
            const auto* profile = find_army(defs, nation.army_country_name, cdef.army_type, cdef.grade);
            if (profile) {
                const int u_cons = defs.armies.at(profile->definition_index).consumption;
                if (next_food - upkeep < u_cons + (nearby_enemy > 0 ? 0 : upkeep / 6)) continue;
                if (!has_market && food_inc < upkeep + u_cons) {
                    if (food_inc > 0) {
                        const int emergency_slack =
                            (nearby_enemy > 0 && nation.resources.food >= 200)
                                ? 4
                                : (nation.resources.food >= 900 ? 4 : 0);
                        if (upkeep + u_cons > food_inc + emergency_slack) continue;
                    } else {
                        const int min_stock = (nearby_enemy > 0 ? 1 : 2) * (upkeep + u_cons) +
                                              (nearby_enemy > 0 ? 1 : 4) * (upkeep + u_cons - food_inc);
                        if (nation.resources.food < min_stock) continue;
                    }
                } else if (has_market &&
                           upkeep + u_cons > food_inc + sustainable_import_cap + (nearby_enemy > 0 ? 12 : 0)) {
                    continue;
                }
            }
            const auto price = card_cost(defs, card, &t);
            const auto remaining = balance_after_card(sec_funds, card, price);
            if (nearby_enemy == 0 && remaining.money < 0) continue;
            int composition_bonus = 0;
            if (profile && !defs.ai_ablation.combined_disabled(country)) {
                const auto rcat = defs.armies.at(profile->definition_index).category;
                if (rcat == ArmyCategory::artillery && own_inf + own_cav >= 5 &&
                    own_art * 6 < own_inf + own_cav && (foe_fortified > 0 || own_art == 0)) {
                    composition_bonus += (8 * wp.siege_concentration) / 100;
                } else if (rcat == ArmyCategory::cavalry && own_inf >= 3 &&
                           (own_cav * 4 < own_inf || (local_mission == FrontMission::advance && foe_artillery >= 2))) {
                    composition_bonus += (8 * wp.flank_maneuver) / 100;
                } else if (rcat == ArmyCategory::navy &&
                           (foe_navy_near > 0 || (own_ports >= 2 && own_navy == 0) ||
                            (nation.opening_doctrine == OpeningDoctrine::maritime_flank &&
                             own_navy < std::max(2, own_ports / 3)))) {
                    composition_bonus += (18 * wp.amphibious_projection) / 100;
                }
                if (rcat == ArmyCategory::artillery) {
                    composition_bonus += (wp.siege_concentration - 100) / 8;
                } else if (rcat == ArmyCategory::cavalry) {
                    composition_bonus += (wp.flank_maneuver - 100) / 8;
                } else if (rcat == ArmyCategory::navy) {
                    composition_bonus += (wp.amphibious_projection - 100) / 6;
                } else if (rcat == ArmyCategory::infantry && local_mission == FrontMission::defend) {
                    composition_bonus += (wp.depth_defense - 100) / 8;
                }
            }
            const int strength_bonus =
                (cdef.grade * 10) + (cdef.army_type == 6 || cdef.army_type == 11 ? 8 : 0) + composition_bonus;
            const int base_mission_bonus = (local_mission == FrontMission::defend && nearby_enemy > 0) ? 14 : 0;
            const int mission_bonus = (base_mission_bonus * wp.depth_defense) / 100;
            const int dynamic_bonus =
                board.dynamic_battlefield && t.construction
                    ? (t.construction->durability < 70 ? -8 : 0) + (t.construction->population < 120 ? -6 : 0)
                    : 0;
            const int score = 95 - 4 * best_dist - 6 * stationed + 16 * nearby_enemy
                              + (tile == anchor_target ? 26 : 0) + anchor_prio / 5 + strength_bonus
                              + mission_bonus + dynamic_bonus + (sec_funds.money >= 240 ? 12 : 0);
            if (score > best) {
                best = score;
                plan = AiPlan{card, tile, tile, tile, AiPlanKind::card};
            }
        }
    }
    return plan;
}
} // namespace ew4::rules
