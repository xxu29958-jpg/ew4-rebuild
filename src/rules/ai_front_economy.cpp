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
        const bool dynamic = CandidateDecision::active(country) && board.dynamic_battlefield;
        auto improved = t;
        improved.construction = upgraded_construction(*t.construction, dynamic);
        const int gain = tile_income(improved, defs, dynamic).food - tile_income(t, defs, dynamic).food;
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
                                        const TheaterBeliefState* belief, int directive_round) {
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
            if (directive_round >= 0 && dir.reviewed_round != directive_round) continue;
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
                        // STRICT FOG BOUNDARY: never inspect raw `nt.installation` on unobserved tiles!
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
