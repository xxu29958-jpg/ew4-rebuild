#include "rules/ai_front.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include <algorithm>
#include <limits>

namespace ew4::rules {
namespace {
struct Force {
    int tile;
    int group;
    ArmyCategory category;
};
int nearest_sector(const HexGrid& grid, const std::vector<int>& centers, int tile) {
    const auto closest = std::min_element(centers.begin(), centers.end(), [&](int a, int b) {
        return grid.distance(tile,a) < grid.distance(tile,b);
    });
    return static_cast<int>(closest-centers.begin());
}
bool still_valid(const CombatSnapshot& board, const FrontOrder& order, int country) {
    if (order.target < 0) return false;
    const auto& site = board.tiles.at(order.target);
    if (order.mission != FrontMission::advance) return site.country == country;
    return hostile(board.countries.at(country).relationship_group, group_of(board,site));
}
} // namespace

void review_front(CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country) {
    if (battle.command_centers.empty()) return;
    auto& nation = board.countries.at(country);
    auto& order = nation.front;
    const bool valid = still_valid(board,order,country);
    if (battle.round == order.reviewed_round && (valid || order.target < 0)) return;
    std::vector<Force> forces;
    std::vector<int> sites;
    std::vector<int> sector_strength(battle.command_centers.size());
    std::vector<int> sector_ports(battle.command_centers.size());
    for (const auto& [id, other] : board.countries) {
        if (id != country && !hostile(nation.relationship_group, other.relationship_group)) continue;
        for (int tile : other.territory_order) {
            const auto& t = board.tiles[tile];
            if (t.unit) {
                const auto category = defs.armies.at(t.unit->definition_index).category;
                forces.push_back({tile,other.relationship_group,category});
                if (id == country && category != ArmyCategory::fort)
                    ++sector_strength[nearest_sector(board.grid,battle.command_centers,tile)];
            }
            if (t.construction && t.construction->type != 4) {
                sites.push_back(tile);
                if (id == country && t.construction->type == 3)
                    ++sector_ports[nearest_sector(board.grid,battle.command_centers,tile)];
            }
        }
    }
    const bool shortage = nation.morale_pressure > 0 ||
        nation.resources.food < country_food_consumption(board,defs,country);
    int best = std::numeric_limits<int>::min();
    FrontOrder next;
    for (int tile : sites) {
        const auto& site = board.tiles[tile];
        const bool ours = site.country == country;
        const auto sector = nearest_sector(board.grid,battle.command_centers,tile);
        int local = 0, enemies = 0, nearest = board.grid.tile_count();
        for (const auto& unit : forces) {
            const int distance = board.grid.distance(unit.tile,tile);
            if (unit.group == nation.relationship_group) {
                const bool can_occupy = unit.category != ArmyCategory::fort &&
                    (site.terrain_id == 1 ? unit.category == ArmyCategory::navy || board.tiles[unit.tile].unit->transported
                                         : unit.category != ArmyCategory::navy);
                if (can_occupy) nearest = std::min(nearest,distance);
                if (distance <= 6) ++local;
            } else if (distance <= 3) ++enemies;
        }
        const bool capital = site.construction->capital_id >= 0;
        const bool threatened = enemies > 0 && (capital || site.objective == 1) && enemies+1 >= local/2;
        if (ours && !threatened && !shortage) continue;
        if (!ours && shortage) continue;
        if (!ours && nearest == board.grid.tile_count()) continue;
        const auto mission = !ours ? FrontMission::advance : threatened ? FrontMission::defend : FrontMission::regroup;
        int score = 12*std::min(local,6) - 5*std::min(nearest,100) +
                    (capital ? 36 : 0) + (site.objective == 1 ? 75 : 0) + 4*site.construction->level;
        if (mission == FrontMission::defend) score += 75 + 8*std::min(enemies,6);
        if (mission == FrontMission::advance) score -= 7*enemies;
        score += 2*std::min(sector_strength[sector],8);
        if (site.terrain_id == 1) score += 3*std::min(sector_ports[sector],3);
        int stalled = 0;
        if (valid && order.target == tile && order.mission == mission) {
            stalled = nearest < order.approach ? 0 : order.stalled + (battle.round != order.reviewed_round);
            score += battle.round-order.issued_round < 4 ? 60 : 22;
            if (mission == FrontMission::advance) score -= 10*std::min(stalled,12);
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
    order = next;
}

std::optional<AiPlan> front_recruitment(const CombatSnapshot& board, const CombatDefinitions& defs,
                                        int country, const FrontOrder& order) {
    if (order.target < 0 || order.mission == FrontMission::regroup) return {};
    const auto& nation = board.countries.at(country);
    const int target = order.target;
    int best = 0;
    std::optional<AiPlan> plan;
    for (int tile : nation.territory_order) {
        const auto& t = board.tiles[tile];
        if (!t.construction || t.unit) continue;
        const int distance = board.grid.distance(tile,target);
        if (distance > 12) continue;
        // Only commit to reinforcing a front where the local force is small.
        int stationed = 0;
        for (int neighbor : board.grid.neighbors(tile))
            if (neighbor >= 0 && board.tiles[neighbor].country == country && board.tiles[neighbor].unit) ++stationed;
        if (stationed >= 3) continue;
        // The same recruitment cards, national technologies, costs and cooldowns as the player.
        for (int card : {0, 18, 27, 33}) {
            if (!can_play_card(board,defs,country,card,tile)) continue;
            const auto price = card_cost(defs,card,&t);
            const auto remaining = balance_after_card(nation.resources,card,price);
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
} // namespace ew4::rules
