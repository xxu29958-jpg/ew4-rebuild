#include "rules/ai_front.hpp"
#include "rules/city_simulation.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/field_supply.hpp"
#include "rules/trade.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include <algorithm>
#include <limits>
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
bool still_valid(const CombatSnapshot& board, const FrontOrder& order, int country) {
    if (order.target < 0) return false;
    const auto& site = board.tiles.at(order.target);
    if (order.mission == FrontMission::restore_supply) {
        return std::any_of(board.consignments.begin(),board.consignments.end(),[&](const Consignment& cargo) {
            return cargo.country==country && interrupted_link(board,cargo)==order.target;
        });
    }
    if (order.mission != FrontMission::advance) return site.country == country;
    return (site.construction || site.unit) && tile_hostile_to(board, country, site);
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
                    const FrontOrder& prior, FrontOrder& order) {
    if (order.target < 0) return;
    const int group=board.countries.at(country).relationship_group;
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
            if (force.group!=group || force.category==ArmyCategory::navy || force.category==ArmyCategory::fort) continue;
            const auto& origin=board.tiles[force.tile];
            const auto& unit=*origin.unit;
            const bool committed=prior.reserve_city==city && prior.reserve_unit==unit.identity;
            const int distance=board.grid.distance(force.tile,city);
            if (!unit.identity || origin.terrain_id==1 || std::int64_t{unit.strength}*2<unit.maximum_strength ||
                distance>10 || board.grid.distance(force.tile,order.target)<=3 ||
                (holding && force.tile!=city) || (force.tile==city && !holding) ||
                (force.tile!=city && reserve_ai_garrison(board,defs,force.tile,true))) continue;
            const int score=75+4*site.construction->level+(site.objective==1?24:0)+
                (site.construction->capital_id>=0?22:0)+6*std::min(5,threat)-5*distance+(committed?30:0);
            if (score<=best) continue;
            // A reserve on another island or across an impassable approach cannot cover the city.
            if (distance>0) {
                const int movement=defs.armies.at(unit.definition_index).movement;
                const auto reach=query_movement(board,defs,force.tile,{country,true,3*movement});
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
                                        const BattleRulesContext& battle, int country, AiSearchBounds bounds) {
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
        const auto march = query_movement(board,defs,site,unit,{country,true,2*army.movement});
        std::int64_t revenue = 0;
        for (const auto& step : march.nodes) {
            const auto& tile = board.tiles[step.tile];
            if (tile.country != country || !tile.construction) continue;
            const auto income = tile_income(tile,defs);
            revenue += std::int64_t{income.money} + income.industry + income.food;
        }
        const int pressure = ai_nearby_threat(board,defs,site,bounds);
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

void review_front(CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country) {
    if (battle.command_centers.empty()) return;
    auto& nation = board.countries.at(country);
    auto& order = nation.front;
    const bool valid = still_valid(board,order,country);
    if (battle.round == order.reviewed_round && (valid || order.target < 0)) return;
    const int upkeep = country_food_consumption(board,defs,country);
    const bool shortage = nation.morale_pressure > 0 ||
        nation.resources.food + country_income(board,defs,country).food < upkeep;
    std::vector<Force> forces;
    std::vector<int> sites;
    std::vector<int> sector_strength(battle.command_centers.size());
    std::vector<int> sector_ports(battle.command_centers.size());
    for (const auto& [id, other] : board.countries) {
        if (id != country && !countries_hostile(board, country, id)) continue;
        // In full conquest a force may survive the loss of its recruitment sites.
        // Its surviving units are real objectives and can move or disappear between orders.
        const bool isolated_enemy = id != country && battle.victory_mode != 0 &&
            std::none_of(other.territory_order.begin(), other.territory_order.end(), [&](int hex) {
                const auto& building = board.tiles[hex].construction;
                return building && building->type >= 0 && building->type <= 3;
            });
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
    }
    std::map<int,int> interrupted;
    for (const auto& cargo : board.consignments) {
        if (cargo.country!=country) continue;
        const int link=interrupted_link(board,cargo);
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
        const bool isolated_force = !site.construction && site.unit && blocked==interrupted.end();
        if (!ours && shortage && !food_target && !close_to_convoy && !(isolated_force && nearest <= 3)) continue;
        if (blocked!=interrupted.end() && !close_to_convoy && !site.construction && !site.unit) continue;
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
    assign_reserve(board,defs,country,forces,sites,order,next);
    assign_overseas_expedition(board,defs,country,order,next);
    order = next;
}

std::optional<AiPlan> front_provisions(const CombatSnapshot& board,const CombatDefinitions& defs,
                                       int country) {
    const auto& nation=board.countries.at(country);
    const int upkeep=country_food_consumption(board,defs,country);
    if (nation.resources.food>=2*upkeep || upkeep==0) return {};
    const int income=country_income(board,defs,country).food;
    const int deficit=2*upkeep-income-nation.resources.food;
    if (deficit<=0) return {};
    std::optional<AiPlan> market, farm;
    int price=std::numeric_limits<int>::max(), extra=0;
    for (int id:nation.territory_order) {
        const auto& t=board.tiles[id];
        if (!t.construction) continue;
        if (board.player_sector >= 0 && !commands_site(board, country, id)) continue;
        if (market_available(board,country,id,2)) {
            for (int offer : {deficit>=100 ? 3 : 2,2}) {
                const auto quote=quote_trade(board,country,id,offer);
                if (!quote.affordable || quote.cost.money>=price ||
                    (market && market->card==3 && offer==2)) continue;
                market=AiPlan{offer,id,id,id,AiPlanKind::trade};
                price=quote.cost.money;
                break;
            }
        }
        if (t.construction->type!=4 || !can_play_card(board,defs,country,44,id)) continue;
        auto improved=t;
        ++improved.construction->level;
        const int gain=tile_income(improved,defs).food-tile_income(t,defs).food;
        if (gain>extra) { extra=gain; farm=AiPlan{44,id,id,id,AiPlanKind::card}; }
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
    // Keep next turn's provisions and a recruitment budget available.
    if (nation.resources.money < 150 || nation.resources.industry < 50) return {};
    const int upkeep=country_food_consumption(board,defs,country);
    if (nation.resources.food < upkeep) return {};
    int city = -1, ports = 0, ships = 0, ground = 0, workshops = 0;
    for (int id : nation.territory_order) {
        const auto& site = board.tiles[id];
        if (site.construction) {
            if (site.construction->type == 0 && site.fire == 0 && city < 0 &&
                (board.player_sector < 0 || commands_site(board, country, id))) city = id;
            ports += site.construction->type == 3;
            workshops += site.construction->type == 2;
        }
        if (!site.unit) continue;
        const auto category = defs.armies.at(site.unit->definition_index).category;
        ships += category == ArmyCategory::navy;
        ground += category != ArmyCategory::fort && category != ArmyCategory::navy;
    }
    if (city < 0) return {};
    const std::array demand{
        ground + (order.mission == FrontMission::defend ? 4 : 0),
        3*workshops + static_cast<int>(nation.territory_order.size()>100),
        2*ports + ships,
        order.mission == FrontMission::regroup || nation.resources.food < 2*upkeep ? 12 : 3};
    int best = 0;
    std::optional<AiPlan> plan;
    for (auto track : reform_tracks) {
        const int key = static_cast<int>(track), level = nation.reform_level(track);
        if (!can_develop(board,country,city,track)) continue;
        const auto cost = reform_cost(level+1);
        if (nation.resources.money-cost.money < 120 || nation.resources.industry-cost.industry < 40) continue;
        const int value = std::min(24,demand[key])/(level+1);
        if (value>best) { best=value; plan=AiPlan{key,city,city,city,AiPlanKind::reform}; }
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
                                        int country, const FrontOrder& order) {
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
    const int next_food = nation.resources.food + country_income(board, defs, country).food;
    if (nation.morale_pressure > 0 || next_food < upkeep) return {};

    struct SectorAnchor {
        int sector = -1;
        int target = -1;
        FrontMission mission = FrontMission::advance;
        int priority = 50;
    };
    std::vector<SectorAnchor> anchors;
    for (const auto& [sector, dir] : nation.theater_directives) {
        if (dir.target >= 0 && dir.mission != FrontMission::regroup) {
            anchors.push_back({sector, dir.target, dir.mission, dir.priority});
        }
    }
    if (order.target >= 0 && order.mission != FrontMission::regroup) {
        const int order_sec = order.sector >= 0 ? order.sector : site_sector(board, order.target);
        anchors.push_back({order_sec, order.target, order.mission, 90});
    }
    if (!nation.ai_controlled && board.player_sector >= 0 && !board.delegated_turn) {
        // Advisor for human's own commanded sector anchors around threatened owned cities or nearby foes.
        for (int tile : nation.territory_order) {
            const auto& cell = board.tiles[tile];
            if (cell.construction && site_sector(board, tile) == board.player_sector && cell.construction->type != 4) {
                anchors.push_back({board.player_sector, tile, FrontMission::defend, cell.objective == 1 ? 100 : 75});
            }
        }
    }
    if (anchors.empty()) return {};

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
            if (neighbor < 0) continue;
            const auto& nb = board.tiles[neighbor];
            if (!nb.unit) continue;
            if (nb.force_country() == country) ++stationed;
            else if (tile_hostile_to(board, country, nb)) ++nearby_enemy;
        }
        if (stationed >= 4 && nearby_enemy == 0) continue;

        std::vector<int> candidate_cards;
        if (t.construction->type < static_cast<int>(defs.construction_recruits.size()) &&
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

        const auto sec_funds = sector_funds(board, country, sec);
        for (int card : candidate_cards) {
            if (!defs.cards.contains(card) || !can_play_card(board, defs, country, card, tile)) continue;
            const auto& cdef = defs.cards.at(card);
            const auto* profile = find_army(defs, nation.army_country_name, cdef.army_type, cdef.grade);
            if (profile && next_food - upkeep < defs.armies.at(profile->definition_index).consumption) continue;
            const auto price = card_cost(defs, card, &t);
            const auto remaining = balance_after_card(sec_funds, card, price);
            if (nearby_enemy == 0 && remaining.money < 0) continue;
            const int strength_bonus = (cdef.grade * 10) + (cdef.army_type == 6 || cdef.army_type == 11 ? 8 : 0);
            const int mission_bonus = (local_mission == FrontMission::defend && nearby_enemy > 0) ? 14 : 0;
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
