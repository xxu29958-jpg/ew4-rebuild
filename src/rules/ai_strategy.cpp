#include "rules/ai_strategy.hpp"
#include "rules/ai_allegiance.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>

namespace ew4::rules {
namespace {
std::vector<int> nearby_tiles(const CombatSnapshot& position, int source,
                             AiSearchBounds bounds, int radius, bool sea_only) {
    const auto& origin = position.tiles.at(source);
    const auto owner = origin.force_country();
    const int origin_group = owner ? position.countries.at(*owner).relationship_group : 5;
    const int x = source % position.grid.width, y = source / position.grid.width;
    std::vector<int> result;
    for (int row = std::max(bounds.top,y-radius); row <= std::min(bounds.bottom-1,y+radius); ++row) {
        for (int column = std::max(bounds.left,x-radius); column <= std::min(bounds.right-1,x+radius); ++column) {
            const int id = row * position.grid.width + column;
            const auto& tile = position.tiles.at(id);
            const int distance = position.grid.distance(source,id);
            if (!tile.active || distance <= 0 || distance > radius) continue;
            if (sea_only) {
                if (tile.terrain_id == 1) result.push_back(id);
            } else {
                if (owner && uses_theater_diplomacy(position)) {
                    if (tile.unit && tile_hostile_to(position, *owner, tile)) result.push_back(id);
                } else {
                    const int group = tile.country ? position.countries.at(*tile.country).relationship_group : 5;
                    if (tile.unit && group != 4 && group != 5 && group != origin_group) result.push_back(id);
                }
            }
        }
    }
    return result;
}
bool can_afford_transport(const CombatSnapshot& board, int country_id, int sector, const AiStrategyContext& context) {
    // Original affordability with target -1: no general discount or food cost.
    const auto& country = board.countries.at(country_id);
    const auto funds = sector_funds(board, country_id, sector);
    return country.card_cooldowns[46] <= 0 && funds.money >= context.transport_money_price
        && funds.industry >= context.transport_industry_price && funds.food >= 0;
}

bool can_stage_march(const CombatSnapshot& board, std::optional<int> owner, int from, int to,
                     PlatformRandom* random) {
    const auto& tile = board.tiles[to];
    if (tile.fire > 0 || tile.unit) return false;
    if (!owner || !tile.country || tile.country == owner) return true;
    if (uses_theater_diplomacy(board)) {
        return countries_can_pass(board, *owner, *tile.country) || countries_hostile(board, *owner, *tile.country);
    } else {
        const int group = board.countries.at(*owner).relationship_group;
        if (group == 5 || board.countries.at(*tile.country).relationship_group != group) return true;
    }
    if (board.grid.distance(from,to) != 1) return false;
    if (!tile.construction) return true;
    const int type = tile.construction->type;
    if (type >= 0 && type <= 3) return false;
    // An actual stop may request the allied farm. A forecast cannot rely on
    // the future permission roll or consume it ahead of a committed turn.
    return type != 4 || (random && random->draw(100) <= 5);
}

// Regional fleet orders use the same sea passages and firing ranges as play.
// The front planner has already had the opportunity to issue an expedition.
std::vector<AiCandidate> naval_deployment(const CombatSnapshot& board, const CombatDefinitions& defs,
                                          int country, int source, AiSearchBounds bounds) {
    const auto& origin = board.tiles[source];
    const auto& unit = *origin.unit;
    const auto& ship = defs.armies.at(unit.definition_index);
    const auto& grid = board.grid;
    std::vector<bool> station(board.tiles.size());
    for (const auto& [other,nation] : board.countries) {
        if (!countries_hostile(board, country, other)) continue;
        for (int target : territory_and_posts(board, other)) {
            const auto& site = board.tiles[target];
            if (site.unit && site.force_country() != other) continue;
            if (!site.unit) {
                if (site.terrain_id == 1 && (site.construction || site.objective)) station[target] = true;
                continue;
            }
            const int row = target/grid.width, col = target%grid.width, radius = ship.maximum_range;
            for (int y = std::max(bounds.top,row-radius); y <= std::min(bounds.bottom-1,row+radius); ++y) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    int x = col + dx;
                    if (grid.wrap_east_west) x = (x%grid.width + grid.width)%grid.width;
                    if (x < bounds.left || x >= bounds.right) continue;
                    const int tile = y*grid.width+x;
                    if (board.tiles[tile].terrain_id != 1) continue;
                    const int range = grid.distance(tile,target);
                    if (range >= ship.minimum_range && range <= radius) station[tile] = true;
                }
            }
        }
    }
    if (station[source] || std::none_of(station.begin(),station.end(),[](bool marked){return marked;})) return {};
    const auto voyage = query_movement(board,defs,source,{country,true,static_cast<int>(board.tiles.size())});
    const auto turn = query_movement(board,defs,source,{country,true,-1});
    for (int destination : voyage.destinations) {
        if (!station[destination] || board.tiles[destination].fire > 0) continue;
        auto path = voyage.path_to(destination);
        for (auto step = path.rbegin(); step != path.rend(); ++step) {
            if (board.tiles[*step].fire > 0 || (unit.behavior == 2 && grid.distance(source,*step) != 1)) continue;
            if (std::find(turn.destinations.begin(),turn.destinations.end(),*step) != turn.destinations.end())
                return {{*step,-1,ai_tile_value(origin)+30}};
        }
    }
    return {};
}
} // namespace

std::vector<AiCandidate> query_ai_strategic_candidates(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int active_country, int source,
    AiSearchBounds bounds, const AiStrategyContext& context, PlatformRandom& random) {
    position.grid.require_tile(source);
    const auto& origin = position.tiles.at(source);
    if (!origin.unit) throw std::invalid_argument("Strategic AI requires a source unit");
    const auto& unit = *origin.unit;
    if (unit.maximum_strength <= 0) throw std::invalid_argument("AI unit maximum strength must be positive");
    const auto& army = definitions.armies.at(unit.definition_index);
    const auto& active = position.countries.at(active_country);
    const bool navy = army.category == ArmyCategory::navy;
    if (context.world_conquest && navy) return naval_deployment(position,definitions,active_country,source,bounds);
    const int strength = ai_effective_strength(origin,definitions);
    const int threat = ai_nearby_threat(position,definitions,source,bounds);
    // The original shares this query buffer across threat, sea and transport
    // lookups. Naval types outside 14..17 retain its previous contents.
    auto nearby = nearby_tiles(position,source,bounds,4,false);
    AiCandidate candidate;
    candidate.score = unit.strength > 119 ? 30 : 10;
    if (unit.strength == unit.maximum_strength) candidate.score += 10;
    if (navy || unit.transported) candidate.score += 20;
    if (unit.commander) candidate.score += 20;
    MovementSearch naval_reach;
    if (navy) naval_reach = query_movement(position,definitions,source,{active_country,false,1000000});
    std::vector<AiCandidate> result;
    std::optional<std::vector<std::int32_t>> reachable_destinations;
    const bool field_march = context.world_conquest && !navy && origin.terrain_id != 1;
    std::vector<int> first_steps;
    std::map<int,std::vector<std::int32_t>> onward_from;
    for (const auto& [country_id,country] : position.countries) {
        if (uses_theater_diplomacy(position)
                ? !countries_hostile(position, active_country, country_id)
                : (country.relationship_group == 4 || country.relationship_group == 5
                   || country.relationship_group == active.relationship_group)) continue;
        int best_target = -1, best_score = -10000000;
        for (const int id : territory_and_posts(position, country_id)) {
            if (id == source) continue;
            const auto& tile = position.tiles.at(id);
            if (tile.unit && tile.force_country() != country_id) continue;
            const int value = ai_tile_value(tile);
            if (!navy && value <= 44 && !tile.unit) continue;
            bool reachable = false;
            if (navy) {
                if (army.type >= 15 && army.type <= 17) nearby = nearby_tiles(position,id,bounds,2,true);
                else if (army.type == 14) nearby = nearby_tiles(position,id,bounds,1,true);
                int sea_target = id, nearest = 65535;
                for (const int sea : nearby) {
                    const int distance = position.grid.distance(source,sea);
                    if (distance < nearest) { nearest = distance; sea_target = sea; }
                }
                reachable = std::find(naval_reach.destinations.begin(),naval_reach.destinations.end(),sea_target)
                    != naval_reach.destinations.end();
            }
            int score = value / 2 + ai_effective_strength(tile,definitions);
            const bool target_navy = tile.unit && definitions.armies.at(tile.unit->definition_index).category == ArmyCategory::navy;
            if (navy) score += tile.unit && reachable ? 30 : -120;
            else if (origin.terrain_id == 1) score += target_navy ? -30 : tile.terrain_id == 1 ? 30 : 60;
            else score += tile.unit && tile.terrain_id == 1 ? (target_navy ? 7 : 15) : 30;
            if (score > best_score) { best_score = score; best_target = id; }
        }
        if (best_target == -1) continue;
        candidate.score += best_score;
        if (threat != 0) {
            if (strength >= threat) candidate.score /= 2;
            else if (strength > threat / 2) candidate.score /= 3;
            else if (strength < threat / 2) candidate.score /= 4;
            // Exactly half the threat keeps the entire score in the original.
        }
        const float ratio = static_cast<float>(unit.strength) / static_cast<float>(unit.maximum_strength);
        candidate.score = static_cast<int>(static_cast<float>(candidate.score) * ratio);
        const int target_distance = position.grid.distance(source,best_target);
        if (target_distance == 0) continue;
        if (position.city_industry && unit.movement == 1) {
            candidate.score /= target_distance * 2 + 1;
        } else {
            const int movement_divisor = unit.movement / 2;
            if (movement_divisor == 0) {
                // The frozen native branch divides by zero here. Keep this a
                // visible unsupported original fault rather than invent a score.
                throw std::domain_error("Original strategic AI divides by zero for movement below two");
            }
            candidate.score /= target_distance / movement_divisor + 1;
        }
        if (unit.movement <= 0 || unit.morale == -3) continue;
        if (!reachable_destinations) {
            reachable_destinations = query_movement(position, definitions, source, {active_country, true, -1}).destinations;
        }
        int landing = -1, nearest = 100000;
        first_steps.clear();
        for (const int id : *reachable_destinations) {
            if (!can_stage_march(position,origin.force_country(),source,id,&random)) continue;
            const int distance = position.grid.distance(best_target,id);
            if (unit.behavior == 2 && position.grid.distance(source,id) != 1) continue;
            if (field_march) first_steps.push_back(id);
            if (distance >= nearest) continue;
            nearest = distance;
            landing = id;
        }
        if (field_march && landing >= 0 && nearest >= target_distance) {
            // A sideways march needs an onward landing closer than today's camp.
            // Start a fresh movement search at the stop: fords and embarkation
            // spend a turn even when the next hex is geographically close.
            landing = -1;
            nearest = target_distance;
            for (int step : first_steps) {
                auto [route,unknown] = onward_from.try_emplace(step);
                if (unknown) {
                    const auto onward = query_movement(position,definitions,step,unit,{active_country,true,-1});
                    for (int end : onward.destinations) {
                        if (!can_stage_march(position,active_country,step,end,nullptr)) continue;
                        if (unit.behavior == 2 && position.grid.distance(step,end) != 1) continue;
                        route->second.push_back(end);
                    }
                }
                for (int end : route->second) {
                    const int distance = position.grid.distance(best_target,end);
                    if (distance < nearest) {
                        nearest = distance;
                        landing = step;
                    }
                }
            }
        }
        if (landing == -1) continue;
        candidate.first = landing;
        if (origin.terrain_id != 1 && !unit.transported && !navy) {
            if (context.transport_availability > 0) {
                nearby = nearby_tiles(position,landing,bounds,1,true);
                if (!nearby.empty()) candidate.second = landing;
            } else if (can_afford_transport(position, active_country, unit.command_sector, context)) {
                const int roll = random.draw(100);
                nearby = nearby_tiles(position,landing,bounds,1,true);
                if (!nearby.empty() && roll > 50) candidate.second = landing;
            }
        }
        if (unit.behavior == 3) candidate.score = 0;
        else if (unit.behavior == 0) {
            const int half = candidate.score / 2;
            candidate.score = half + random.draw(half);
        } else if (unit.behavior == 2) {
            const int quarter = candidate.score / 4;
            candidate.score = quarter + random.draw(candidate.score-quarter);
        }
        // Score and second destination deliberately carry into the next enemy
        // country's evaluation, including zero or negative scores.
        result.push_back(candidate);
    }
    return result;
}

std::optional<AiPlan> plan_ai_unit(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    const AiStrategyContext& context, PlatformRandom& random) {
    const auto request = first_ai_unit(position,country);
    if (!request) return {};
    std::vector<AiCandidate> candidates;
    for (const auto category : request->categories) {
        auto generated = category == AiCategory::strategic_move
            ? query_ai_strategic_candidates(position,definitions,country,request->source,bounds,context,random)
            : query_ai_candidates(position,definitions,country,request->source,bounds,category,context.world_conquest);
        candidates.insert(candidates.end(),generated.begin(),generated.end());
    }
    return select_ai_candidate(position,request->source,candidates);
}
} // namespace ew4::rules
