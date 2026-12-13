#include "rules/ai_tactics.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/attack_targets.hpp"
#include "rules/theater_belief.hpp"

#include <algorithm>
#include <stdexcept>

namespace ew4::rules {
namespace {
const CombatTileSnapshot& tile_at(const CombatSnapshot& position, int id) {
    position.grid.require_tile(id);
    return position.tiles.at(static_cast<std::size_t>(id));
}
int group(const CombatSnapshot& position, const CombatTileSnapshot& tile) {
    return tile.country ? position.countries.at(*tile.force_country()).relationship_group : 5;
}
bool allied(const CombatSnapshot& position, int source, int target) {
    if (uses_theater_diplomacy(position)) {
        const auto& src = tile_at(position, source);
        const auto& dst = tile_at(position, target);
        return src.country && dst.country && countries_allied(position, *src.force_country(), *dst.force_country());
    }
    const int first = group(position,tile_at(position,source));
    return first != 5 && first == group(position,tile_at(position,target));
}
bool enemy(const CombatSnapshot& position, int source, int target) {
    if (uses_theater_diplomacy(position)) {
        const auto& src = tile_at(position, source);
        const auto& dst = tile_at(position, target);
        return src.country && tile_hostile_to(position, *src.force_country(), dst);
    }
    const int second = group(position,tile_at(position,target));
    return !allied(position,source,target) && second != 4 && second != 5;
}
bool same_country(const CombatSnapshot& position, int source, int target) {
    const auto first = tile_at(position,source).force_country();
    return first && first == tile_at(position,target).force_country();
}
void check_bounds(const CombatSnapshot& position, AiSearchBounds bounds) {
    if (bounds.left < 0 || bounds.top < 0 || bounds.right > position.grid.width
        || bounds.bottom > position.grid.height || bounds.left >= bounds.right || bounds.top >= bounds.bottom) {
        throw std::invalid_argument("AI search bounds are outside the scenario map");
    }
}
bool human_tile(const CombatSnapshot& position, const CombatTileSnapshot& tile) {
    return tile.country && !position.countries.at(*tile.force_country()).ai_controlled;
}
float health_ratio(const CombatUnitSnapshot& unit) {
    if (unit.maximum_strength <= 0) throw std::invalid_argument("AI unit maximum strength must be positive");
    return static_cast<float>(unit.strength) / static_cast<float>(unit.maximum_strength);
}
int land_score(const CombatSnapshot& position, int source, int target, int difference, bool combination) {
    if (enemy(position,source,target)) return (difference + 25) * 2;
    if (!allied(position,source,target)) {
        // Military access permits a stop, but the host keeps the site.
        // Leave the actual attack, recovery and strategic march candidates intact.
        const auto mover = tile_at(position, source).force_country();
        if (mover && CandidateDecision::active(*mover) && !can_claim_territory(position, *mover, tile_at(position, target)))
            return 0;
        return (combination ? difference : difference / 2) + 25;
    }
    if (same_country(position,source,target)) return difference / (combination ? 2 : 4);
    return -10000;
}
} // namespace

bool march_leaves_directive(const CombatSnapshot& board, int country, int source, int destination,
                            int target, bool coord_handoff) {
    if (!board.city_industry || target < 0 || source == destination) return false;
    const auto& dst = board.tiles.at(destination);
    const bool capture = dst.country && countries_hostile(board, country, *dst.country) &&
                         (!coord_handoff || dst.construction.has_value() || dst.objective == 1);
    const int before = board.grid.distance(source, target);
    return !capture && before <= 22 && board.grid.distance(destination, target) > before;
}

std::optional<AiUnitRequest> first_ai_unit(const CombatSnapshot& position, int country) {
    for (const int id : formation_tiles(position, country)) {
        const auto& tile = tile_at(position,id);
        if (!commands_unit(position, country, id)) continue;
        const auto& unit = *tile.unit;
        const bool can_move = unit.movement > 0 && unit.morale != -3;
        const bool can_attack = unit.fort_cooldown <= 0 && !unit.attack_blocked;
        if (!can_move && !can_attack) continue;
        AiUnitRequest request{id,{}};
        if (unit.behavior == 0 || unit.behavior == 2 || unit.behavior == 3) request.categories.push_back(AiCategory::wait);
        if (can_move && (unit.behavior == 0 || unit.behavior == 1 || unit.behavior == 2)) {
            request.categories.push_back(AiCategory::tactical_move);
            request.categories.push_back(AiCategory::strategic_move);
        }
        if (can_attack) request.categories.push_back(AiCategory::attack);
        return request;
    }
    return {};
}

int ai_tile_value(const CombatTileSnapshot& tile) {
    int value = 1;
    if (tile.construction) {
        const auto& building = *tile.construction;
        switch (building.type) {
        case 0: value = 41 + 20 * building.level; break;
        case 1: value = 81 + 40 * building.level; break;
        case 2: value = 71 + 35 * building.level; break;
        case 3: value = 61 + 30 * building.level; break;
        case 4: value = 1 + 15 * building.level; break;
        default: break;
        }
    }
    if (tile.installation == 0) value += 35;
    else if (tile.installation == 1 || tile.installation == 2) value += 40;
    if (tile.objective == 1) value += 260;
    else if (tile.objective == 2) value += 200;
    if (tile.unit && tile.unit->commander && tile.unit->objective == 1) value += 200;
    return value;
}

int ai_effective_strength(const CombatTileSnapshot& tile, const CombatDefinitions& definitions) {
    if (!tile.unit) return 0;
    const auto& unit = *tile.unit;
    const auto& army = definitions.armies.at(unit.definition_index);
    int strength = unit.strength;
    if (army.grade == 1) strength = static_cast<int>(static_cast<float>(strength) * 1.3f);
    else if (army.grade == 2) strength = static_cast<int>(static_cast<float>(strength) * 1.6f);
    if (army.category == ArmyCategory::navy) return static_cast<int>(static_cast<float>(strength) * 0.5f);
    if (definitions.terrain_type_by_id.at(tile.terrain_id) == 1) return static_cast<int>(static_cast<float>(strength) * 0.6f);
    return strength;
}

int ai_nearby_threat(const CombatSnapshot& position, const CombatDefinitions& definitions,
                     int source, AiSearchBounds bounds,
                     std::span<const std::uint8_t> visible) {
    check_bounds(position,bounds);
    const auto& origin = tile_at(position,source);
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        if (const auto obs = origin.force_country(); obs && position.countries.contains(*obs)) {
            local_vis = compute_theater_visibility(position, definitions, *obs);
            vis = local_vis;
        }
    }
    const int x = source % position.grid.width, y = source / position.grid.width;
    const bool wrap_seam = position.city_industry && position.grid.wrap_east_west;
    int result = 0;
    for (int row = std::max(bounds.top,y-4); row <= std::min(bounds.bottom-1,y+4); ++row) {
        const int col_lo = wrap_seam ? (x - 4) : std::max(bounds.left, x - 4);
        const int col_hi = wrap_seam ? (x + 4) : std::min(bounds.right - 1, x + 4);
        for (int raw_col = col_lo; raw_col <= col_hi; ++raw_col) {
            const int column = wrap_seam ? ((raw_col % position.grid.width) + position.grid.width) % position.grid.width : raw_col;
            if (column < bounds.left || column >= bounds.right) continue;
            const int target = row * position.grid.width + column;
            const int distance = position.grid.distance(source,target);
            if (distance <= 0 || distance > 4) continue;
            if (position.city_industry && !is_tile_directly_visible(position, vis, target)) continue;
            const auto& tile = tile_at(position,target);
            if (tile.active && tile.unit && enemy(position,source,target)) {
                result += ai_effective_strength(tile,definitions) / distance;
            }
        }
    }
    return result;
}

int ai_attack_value(const CombatSnapshot& position, const CombatDefinitions& definitions, int source, int target) {
    const auto& from = tile_at(position,source);
    const auto& to = tile_at(position,target);
    if (!from.unit || !to.unit) throw std::invalid_argument("AI attack scoring requires two units");
    const auto& attacker = *from.unit;
    const auto& defender = *to.unit;
    const auto& army = definitions.armies.at(attacker.definition_index);
    const auto& other = definitions.armies.at(defender.definition_index);
    int score = 15 * (attacker.veteran_level - defender.veteran_level);
    if (allied(position,source,target)) score -= 10000;
    else {
        if (attacker.strength >= defender.strength) score += 100;
        else if (static_cast<float>(attacker.strength) > static_cast<float>(defender.strength) * 0.5f) score += 60;
        else if (static_cast<float>(attacker.strength) < static_cast<float>(defender.strength) * 0.5f) {
            score += attacker.strength == attacker.maximum_strength ? 40 : 20;
        }
        score += ai_tile_value(to);
    }
    switch (army.category) {
    case ArmyCategory::artillery:
        if (army.type >= 10 && army.type <= 12) {
            if (other.category == ArmyCategory::infantry || other.category == ArmyCategory::cavalry) score += 250;
            if (other.category == ArmyCategory::fort || other.category == ArmyCategory::navy) score += 150;
            if (army.type == 12) {
                if (other.category == ArmyCategory::fort) score += 200;
                if (to.construction && to.construction->type != 255) score += 50 * to.construction->level;
            }
        } else if (army.type == 13) score += 500;
        break;
    case ArmyCategory::infantry:
    case ArmyCategory::cavalry:
        if (other.type == 5 || other.type == 9) score -= 60;
        if (army.category == ArmyCategory::infantry && to.installation == 0) score -= 60;
        if (army.category == ArmyCategory::cavalry && to.installation == 1) score -= 30;
        if (other.category == ArmyCategory::navy) score -= 30;
        break;
    case ArmyCategory::navy:
        if (other.category != ArmyCategory::navy) score += other.type == 21 ? -150 : 100;
        break;
    case ArmyCategory::fort:
        if (other.type == 12) score -= 270;
        break;
    }
    if (other.category == ArmyCategory::artillery) score += 150;
    if (defender.fort_cooldown > 0) score += 400;
    if ((army.category == ArmyCategory::infantry || army.category == ArmyCategory::cavalry || army.category == ArmyCategory::artillery)
        && definitions.terrain_type_by_id.at(from.terrain_id) == 1 && other.category == ArmyCategory::navy) score -= 180;
    if (attacker.commander) score += 40;
    if (defender.transported) score += 5;
    if (to.installation == 2) score -= 25;
    if (from.installation == 0 || from.installation == 1) score -= 20;
    if (!position.city_industry && human_tile(position,to)) score += 40;
    return score;
}

std::vector<AiCandidate> query_ai_candidates(const CombatSnapshot& position, const CombatDefinitions& definitions,
    int active_country, int source, AiSearchBounds bounds, AiCategory category, bool world_conquest,
    std::span<const std::uint8_t> visible, int directive_target) {
    check_bounds(position,bounds);
    const auto& origin = tile_at(position,source);
    if (!origin.unit) throw std::invalid_argument("AI candidates require a source unit");
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, active_country);
        vis = local_vis;
    }
    const auto& unit = *origin.unit;
    const auto& army = definitions.armies.at(unit.definition_index);
    const int value = ai_tile_value(origin);
    const float ratio = health_ratio(unit);
    if (category == AiCategory::wait) {
        const int threat = ai_nearby_threat(position,definitions,source,bounds,vis);
        int score = threat == 0 ? value / 2 : value;
        if (threat != 0 && ai_effective_strength(origin,definitions) < threat) score *= 2;
        if (army.category == ArmyCategory::infantry && origin.installation && *origin.installation != 255) score *= 2;
        if (origin.fire > 0) score -= 25 * origin.fire;
        if (army.category == ArmyCategory::navy) score -= 15;
        score = std::max(score,0);
        return {{source,-1,static_cast<int>(static_cast<float>(score) * (2.0f-ratio))}};
    }
    std::vector<AiCandidate> result;
    if (category == AiCategory::attack) {
        for (const int target : attack_targets(position,definitions,source)) {
            if (position.city_industry && !is_tile_directly_visible(position, vis, target)) continue;
            const int score = ai_attack_value(position,definitions,source,target) + 50;
            result.push_back({target,-1,static_cast<int>(static_cast<float>(score) * ratio)});
        }
        return result;
    }
    if (category != AiCategory::tactical_move) throw std::logic_error("Strategic candidates require production context and PlatformRandom");
    MovementSearch movement;
    if (unit.movement > 0 && unit.morale != -3) {
        movement = query_movement(position,definitions,source,
            MovementQuery{active_country,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
    }
    const bool ordered = CandidateDecision::active(active_country) && directive_target >= 0;
    const bool handoff = definitions.ai_ablation.operator_trial.coord_handoff(active_country);
    AiCandidate best_move;
    int distance_limit = -1;
    for (const int destination : movement.destinations) {
        const auto& tile = tile_at(position,destination);
        if (tile.unit) continue;
        distance_limit = std::max(distance_limit,position.grid.distance(source,destination));
        // Leaving open water immediately releases its ownership. Sailing through
        // it can deliver an attack or a strategic move, but earns no capture.
        if (world_conquest && tile.terrain_id == 1 && tile.objective == 0) {
            if (!tile.construction) continue;
            // A healthy ship earns no territorial gain by re-entering its own
            // quiet harbour. It may still use the harbour on an actual route.
            if (tile.construction->type == 3 && tile.country == active_country &&
                army.category == ArmyCategory::navy && unit.strength == unit.maximum_strength &&
                ai_nearby_threat(position,definitions,destination,bounds,vis) == 0) continue;
        }
        const int difference = std::max(0,ai_tile_value(tile)-value);
        int score = land_score(position,source,destination,difference,false) - 25 * tile.fire;
        if (unit.strength < unit.maximum_strength && tile.construction) score += 10 * tile.construction->level;
        if (!position.city_industry && human_tile(position,tile)) score += 40;
        // This guard belongs to plain movement only. Leave the attack
        // search radius and its full set of possible firing positions intact.
        if (score > best_move.score && (!ordered ||
            !march_leaves_directive(position, active_country, source, destination, directive_target, handoff)))
            best_move = {destination, -1, score};
    }
    if (best_move.score > 0) result.push_back(best_move);
    const std::int64_t distance_limit64 = static_cast<std::int64_t>(distance_limit) + army.maximum_range;
    const std::int64_t scan_r64 = std::min<std::int64_t>(
        distance_limit64, static_cast<std::int64_t>(position.grid.width) + position.grid.height);
    AiCandidate best_attack;
    const int x = source % position.grid.width, y = source / position.grid.width;
    const bool wrap_seam = position.city_industry && position.grid.wrap_east_west && scan_r64 * 2 < position.grid.width;
    const int row_lo = static_cast<int>(std::max<std::int64_t>(bounds.top, static_cast<std::int64_t>(y) - scan_r64));
    const int row_hi =
        static_cast<int>(std::min<std::int64_t>(bounds.bottom - 1, static_cast<std::int64_t>(y) + scan_r64));
    const int col_lo =
        wrap_seam ? static_cast<int>(static_cast<std::int64_t>(x) - scan_r64)
                  : static_cast<int>(std::max<std::int64_t>(bounds.left, static_cast<std::int64_t>(x) - scan_r64));
    const int col_hi =
        wrap_seam ? static_cast<int>(static_cast<std::int64_t>(x) + scan_r64)
                  : static_cast<int>(std::min<std::int64_t>(bounds.right - 1, static_cast<std::int64_t>(x) + scan_r64));
    for (int row = row_lo; row <= row_hi; ++row) {
        for (int raw_col = col_lo; raw_col <= col_hi; ++raw_col) {
            const int column = wrap_seam ? ((raw_col % position.grid.width) + position.grid.width) % position.grid.width : raw_col;
            if (column < bounds.left || column >= bounds.right) continue;
            const int target = row * position.grid.width + column;
            if (position.city_industry && !is_tile_directly_visible(position, vis, target)) continue;
            const auto& tile = tile_at(position,target);
            const int distance = position.grid.distance(source,target);
            const bool non_hostile = uses_theater_diplomacy(position)
                ? !enemy(position, source, target)
                : group(position, tile) == group(position, origin);
            if (distance <= 0 || static_cast<std::int64_t>(distance) > distance_limit64 || !tile.unit || non_hostile) continue;
            for (const int destination : movement.destinations) {
                const auto& landing = tile_at(position,destination);
                if (landing.unit || !attack_range_allows(position,definitions,source,destination,target)) continue;
                const int difference = ai_tile_value(landing)-value;
                int score = land_score(position,source,destination,std::max(0,difference),true);
                // The original evaluates the enemy from the old location and
                // halves the attack value when leaving a more valuable tile.
                const int attack = ai_attack_value(position,definitions,source,target);
                score += difference < 0 ? attack / 2 : attack;
                const float weight = ratio < 0.35f ? ratio : 1.0f;
                score = static_cast<int>(static_cast<float>(score) * weight);
                if (score > best_attack.score) best_attack = {destination,target,score};
            }
        }
    }
    if (best_attack.score > 0) result.push_back(best_attack);
    return result;
}

AiPlan select_ai_candidate(const CombatSnapshot& position, int source, std::span<const AiCandidate> candidates) {
    tile_at(position,source);
    if (candidates.empty()) return {-1,source,source,-1,AiPlanKind::move_or_wait};
    std::size_t best = 0;
    int best_score = -1;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (candidates[index].score > best_score) { best = index; best_score = candidates[index].score; }
    }
    const auto& candidate = candidates[best];
    AiPlan plan{-1,source,candidate.first,candidate.second,AiPlanKind::move_or_wait};
    const bool occupied_first = candidate.first != -1 && tile_at(position,candidate.first).unit.has_value();
    const bool occupied_second = candidate.second != -1 && tile_at(position,candidate.second).unit.has_value();
    if (occupied_first) plan.kind = source == candidate.first ? AiPlanKind::move_or_wait : AiPlanKind::attack;
    else if (occupied_second) plan.kind = AiPlanKind::move_attack;
    else if (candidate.first == candidate.second) { plan.card = 46; plan.kind = AiPlanKind::move_card; }
    return plan;
}
} // namespace ew4::rules
