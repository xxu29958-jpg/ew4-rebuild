#include "rules/ai_strategy.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>

namespace ew4::rules {
bool march_leaves_directive(const CombatSnapshot& board, int country, int source, int destination,
                            int target, bool coord_handoff) {
    if (!board.city_industry || target < 0 || source == destination) return false;
    const auto& dst = board.tiles.at(destination);
    const bool capture = dst.country && countries_hostile(board, country, *dst.country) &&
                         (!coord_handoff || dst.construction.has_value() || dst.objective == 1);
    const int before = board.grid.distance(source, target);
    return !capture && before <= 22 && board.grid.distance(destination, target) > before;
}

namespace {
std::vector<int> nearby_tiles(const CombatSnapshot& position, int source,
                             AiSearchBounds bounds, int radius, bool sea_only,
                             std::span<const std::uint8_t> visible = {}) {
    const auto& origin = position.tiles.at(source);
    const auto owner = origin.force_country();
    const int origin_group = owner ? position.countries.at(*owner).relationship_group : 5;
    const int x = source % position.grid.width, y = source / position.grid.width;
    const bool wrap_seam = position.city_industry && position.grid.wrap_east_west;
    std::vector<int> result;
    for (int row = std::max(bounds.top,y-radius); row <= std::min(bounds.bottom-1,y+radius); ++row) {
        const int col_lo = wrap_seam ? (x - radius) : std::max(bounds.left, x - radius);
        const int col_hi = wrap_seam ? (x + radius) : std::min(bounds.right - 1, x + radius);
        for (int raw_col = col_lo; raw_col <= col_hi; ++raw_col) {
            const int column = wrap_seam ? ((raw_col % position.grid.width) + position.grid.width) % position.grid.width : raw_col;
            if (column < bounds.left || column >= bounds.right) continue;
            const int id = row * position.grid.width + column;
            const auto& tile = position.tiles.at(id);
            const int distance = position.grid.distance(source,id);
            if (!tile.active || distance <= 0 || distance > radius) continue;
            if (sea_only) {
                if (tile.terrain_id == 1) result.push_back(id);
            } else {
                if (position.city_industry && !is_tile_directly_visible(position, visible, id)) continue;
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
bool transport_follows_sector_order(const CombatSnapshot& board, int country) {
    return board.player_sector >= 0 && !board.countries.at(country).ai_controlled;
}

bool can_afford_transport(const CombatSnapshot& board, int country_id, int sector, const AiStrategyContext& context) {
    // Original affordability with target -1: no general discount or food cost.
    const auto& country = board.countries.at(country_id);
    const auto funds = sector_funds(board, country_id, sector);
    return country.card_cooldowns[46] <= 0 && funds.money >= context.transport_money_price
        && funds.industry >= context.transport_industry_price && funds.food >= 0;
}

bool can_stage_march(const CombatSnapshot& board, std::optional<int> owner, int from, int to,
                     PlatformRandom* random, std::span<const std::uint8_t> visible = {}) {
    const auto& tile = board.tiles[to];
    const bool directly_vis = !board.city_industry || is_tile_directly_visible(board, visible, to);
    // The next leg can extend beyond sight. Terrain and public borders
    // remain known there, current hazards and occupants do not.
    if (directly_vis && (tile.fire > 0 || tile.unit)) return false;
    // On an unobserved open-sea tile without a port, tile.country is only a hidden ship marker (territory.cpp:26).
    const bool public_country = tile.country.has_value() && (directly_vis || tile.terrain_id != 1 || tile.construction.has_value());
    if (!owner || !public_country || tile.country == owner) return true;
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
                                          int country, int source, AiSearchBounds bounds,
                                          std::span<const std::uint8_t> visible,
                                          const TheaterBeliefState* belief, int directive_target) {
    const auto& origin = board.tiles[source];
    const auto& unit = *origin.unit;
    const auto& ship = defs.armies.at(unit.definition_index);
    const auto& grid = board.grid;
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (board.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(board, defs, country);
        vis = local_vis;
    }
    std::vector<int> station_val(board.tiles.size(), 0);
    const auto mark_firing_ring = [&](int target, int tgt_prio) {
        const int row = target / grid.width, col = target % grid.width;
        const std::int64_t raw_radius = ship.maximum_range;
        const std::int64_t radius64 =
            std::min<std::int64_t>(raw_radius, static_cast<std::int64_t>(grid.width) + grid.height);
        const int y_lo = static_cast<int>(std::max<std::int64_t>(bounds.top, static_cast<std::int64_t>(row) - radius64));
        const int y_hi =
            static_cast<int>(std::min<std::int64_t>(bounds.bottom - 1, static_cast<std::int64_t>(row) + radius64));
        const bool full_row = grid.wrap_east_west && radius64 * 2 + 1 >= grid.width;
        for (int y = y_lo; y <= y_hi; ++y) {
            if (full_row) {
                for (int x = bounds.left; x < bounds.right; ++x) {
                    const int tile = y * grid.width + x;
                    if (board.tiles[tile].terrain_id != 1) continue;
                    const int range = grid.distance(tile, target);
                    if (range >= ship.minimum_range && static_cast<std::int64_t>(range) <= raw_radius) {
                        station_val[tile] = std::max(station_val[tile], tgt_prio);
                    }
                }
            } else {
                const int scan_r = static_cast<int>(radius64);
                for (int dx = -scan_r; dx <= scan_r; ++dx) {
                    int x = col + dx;
                    if (grid.wrap_east_west) x = (x % grid.width + grid.width) % grid.width;
                    if (x < bounds.left || x >= bounds.right) continue;
                    const int tile = y * grid.width + x;
                    if (board.tiles[tile].terrain_id != 1) continue;
                    const int range = grid.distance(tile, target);
                    if (range >= ship.minimum_range && static_cast<std::int64_t>(range) <= raw_radius) {
                        station_val[tile] = std::max(station_val[tile], tgt_prio);
                    }
                }
            }
        }
    };
    if (!board.city_industry) {
        for (const auto& [other, nation] : board.countries) {
            (void)nation;
            if (!countries_hostile(board, country, other)) continue;
            for (int target : territory_and_posts(board, other)) {
                const auto& site = board.tiles[target];
                if (site.unit && site.force_country() != other) continue;
                if (!site.unit) {
                    if (site.terrain_id == 1 && (site.construction || site.objective)) {
                        station_val[target] = std::max(station_val[target], 55);
                    }
                    continue;
                }
                mark_firing_ring(target, 45);
            }
        }
    } else {
        std::vector<std::uint8_t> visited_target(board.tiles.size(), 0);
        std::vector<int> targets;
        for (const auto& [other, nation] : board.countries) {
            if (!countries_hostile(board, country, other)) continue;
            for (int t : nation.territory_order) {
                const auto& sc = board.tiles[static_cast<std::size_t>(t)];
                // Open-sea tiles without a port enter territory_order strictly because a ship occupies them.
                if (sc.terrain_id == 1 && !sc.construction && !is_tile_directly_visible(board, vis, t)) continue;
                if (!visited_target[static_cast<std::size_t>(t)]) {
                    visited_target[static_cast<std::size_t>(t)] = 1;
                    targets.push_back(t);
                }
            }
        }
        for (int t : board.guest_tiles) {
            if (!is_tile_directly_visible(board, vis, t)) continue;
            const auto fc = board.tiles[static_cast<std::size_t>(t)].force_country();
            if (fc && countries_hostile(board, country, *fc) && !visited_target[static_cast<std::size_t>(t)]) {
                visited_target[static_cast<std::size_t>(t)] = 1;
                targets.push_back(t);
            }
        }
        if (belief != nullptr) {
            for (const auto& [t, tb] : belief->tile_beliefs) {
                if (tb.presence_prob_permille >= 150 && t >= 0 &&
                    static_cast<std::size_t>(t) < visited_target.size() &&
                    !visited_target[static_cast<std::size_t>(t)]) {
                    visited_target[static_cast<std::size_t>(t)] = 1;
                    targets.push_back(t);
                }
            }
        } else if (const auto nat_it = board.countries.find(country); nat_it != board.countries.end()) {
            for (const auto& [cid, c] : nat_it->second.observed_contacts) {
                (void)cid;
                if (!countries_hostile(board, country, c.owner)) continue;
                if (c.last_tile >= 0 && static_cast<std::size_t>(c.last_tile) < visited_target.size() &&
                    !is_tile_directly_visible(board, vis, c.last_tile) &&
                    !visited_target[static_cast<std::size_t>(c.last_tile)]) {
                    visited_target[static_cast<std::size_t>(c.last_tile)] = 1;
                    targets.push_back(c.last_tile);
                }
            }
        }
        for (int target : targets) {
            const auto& site = board.tiles[static_cast<std::size_t>(target)];
            const auto ev = query_epistemic_tile(board, defs, country, vis, belief, target);
            if (!ev.has_hostile_unit) {
                if (site.terrain_id == 1 && (ev.directly_visible || site.construction) && site.country &&
                    countries_hostile(board, country, *site.country) && (site.construction || site.objective)) {
                    const int port_prio = (site.construction && site.construction->type == 3) ? 95 : 55;
                    station_val[static_cast<std::size_t>(target)] =
                        std::max(station_val[static_cast<std::size_t>(target)], port_prio);
                }
                continue;
            }
            int tgt_prio = 45;
            if (site.construction && site.construction->type == 3) tgt_prio = 95;
            else if (ev.transported && ev.category != ArmyCategory::navy) tgt_prio = 85;
            else if (site.objective == 1 || (site.construction && site.construction->capital_id >= 0)) tgt_prio = 75;
            else if (ev.category == ArmyCategory::navy) tgt_prio = 60;
            if (!ev.directly_visible) tgt_prio = (tgt_prio * 4) / 5;
            mark_firing_ring(target, tgt_prio);
        }
        // Hagelbäck & Johansson active naval recon patrol fallback when no station has positive value
        // (strictly gated on having at least one active war so peacetime fleets do not oscillate A <-> B).
        bool has_active_war = false;
        for (const auto& [cid, nat] : board.countries) {
            (void)nat;
            if (cid != country && !country_is_defeated_unchecked(board, cid) && countries_hostile(board, country, cid)) {
                has_active_war = true;
                break;
            }
        }
        if (has_active_war && station_val[source] == 0 && !defs.ai_ablation.active_recon_disabled(country) &&
            belief != nullptr && std::all_of(station_val.begin(), station_val.end(), [](int v) { return v <= 0; })) {
            for (const auto& vc : belief->vanished_contacts) {
                if (vc.is_sea_domain && vc.map_tile >= 0 && board.tiles[static_cast<std::size_t>(vc.map_tile)].terrain_id == 1) {
                    station_val[static_cast<std::size_t>(vc.map_tile)] =
                        std::max(station_val[static_cast<std::size_t>(vc.map_tile)], 35);
                }
            }
            for (const auto& blk : belief->hot_recon_blocks) {
                if (blk.center_tile >= 0 && board.tiles[static_cast<std::size_t>(blk.center_tile)].terrain_id == 1 &&
                    grid.distance(source, blk.center_tile) > 6) {
                    const int rp = 10 + blk.exploration_potential / 2;
                    station_val[static_cast<std::size_t>(blk.center_tile)] =
                        std::max(station_val[static_cast<std::size_t>(blk.center_tile)], rp);
                }
            }
        }
    }
    if (station_val[source] > 0 || std::all_of(station_val.begin(),station_val.end(),[](int v){return v <= 0;})) return {};
    const auto voyage = query_movement(board, defs, source,
        {country, true, static_cast<int>(board.tiles.size()), vis, MovementVisibilityMode::fog_mask_units});
    const auto turn = query_movement(board, defs, source,
        {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
    if (!board.city_industry) {
        for (int destination : voyage.destinations) {
            if (station_val[destination] <= 0 || board.tiles[destination].fire > 0) continue;
            auto path = voyage.path_to(destination);
            for (auto step = path.rbegin(); step != path.rend(); ++step) {
                if (board.tiles[*step].fire > 0 || (unit.behavior == 2 && grid.distance(source,*step) != 1)) continue;
                if (std::find(turn.destinations.begin(),turn.destinations.end(),*step) != turn.destinations.end())
                    return {{*step,-1,ai_tile_value(origin)+30}};
            }
        }
        return {};
    }
    int best_step = -1;
    int best_station_utility = std::numeric_limits<int>::min();
    const bool respect_order = CandidateDecision::active(country) && directive_target >= 0;
    for (int destination : voyage.destinations) {
        if (station_val[destination] <= 0 ||
            (is_tile_directly_visible(board, vis, destination) && board.tiles[destination].fire > 0)) continue;
        const int utility = station_val[destination] - 2 * std::min(80, grid.distance(source, destination));
        if (utility <= best_station_utility) continue;
        auto path = voyage.path_to(destination);
        for (auto step = path.rbegin(); step != path.rend(); ++step) {
            if (unit.behavior == 2 && grid.distance(source, *step) != 1) continue;
            if (std::find(turn.destinations.begin(),turn.destinations.end(),*step) != turn.destinations.end()) {
                if (board.tiles[*step].fire > 0) continue; // This turn's destinations are directly visible.
                // Keep one endpoint per voyage. A blocked endpoint must not
                // set the score threshold for other stations.
                if (respect_order && march_leaves_directive(board, country, source, *step, directive_target,
                                                           defs.ai_ablation.operator_trial.coord_handoff(country)))
                    break;
                best_station_utility = utility;
                best_step = *step;
                break;
            }
        }
    }
    if (best_step >= 0) return {{best_step, -1, ai_tile_value(origin) + 30}};
    return {};
}
} // namespace

std::vector<AiCandidate> query_ai_strategic_candidates(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int active_country, int source,
    AiSearchBounds bounds, const AiStrategyContext& context, PlatformRandom& random,
    std::span<const std::uint8_t> visible_in, const TheaterBeliefState* belief) {
    position.grid.require_tile(source);
    const auto& origin = position.tiles.at(source);
    if (!origin.unit) throw std::invalid_argument("Strategic AI requires a source unit");
    const auto& unit = *origin.unit;
    if (unit.maximum_strength <= 0) throw std::invalid_argument("AI unit maximum strength must be positive");
    const auto& army = definitions.armies.at(unit.definition_index);
    const auto& active = position.countries.at(active_country);
    const bool navy = army.category == ArmyCategory::navy;
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible_in;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, active_country);
        vis = local_vis;
    }
    if (context.world_conquest && navy)
        return naval_deployment(position, definitions, active_country, source, bounds, vis, belief, context.directive_target);
    const int strength = ai_effective_strength(origin,definitions);
    const int threat = ai_nearby_threat(position,definitions,source,bounds,vis);
    // The original shares this query buffer across threat, sea and transport
    // lookups. Naval types outside 14..17 retain its previous contents.
    auto nearby = nearby_tiles(position,source,bounds,4,false,vis);
    AiCandidate candidate;
    candidate.score = unit.strength > 119 ? 30 : 10;
    if (unit.strength == unit.maximum_strength) candidate.score += 10;
    if (navy || unit.transported) candidate.score += 20;
    if (unit.commander) candidate.score += 20;
    const AiCandidate base_candidate = candidate;
    MovementSearch naval_reach;
    if (navy) naval_reach = query_movement(position,definitions,source,{active_country,false,1000000,vis,MovementVisibilityMode::fog_mask_units});
    std::vector<AiCandidate> result;
    std::optional<std::vector<std::int32_t>> reachable_destinations;
    const bool ordered = position.city_industry && CandidateDecision::active(active_country) && context.directive_target >= 0;
    const bool handoff = definitions.ai_ablation.operator_trial.coord_handoff(active_country);
    const bool field_march = context.world_conquest && !navy && origin.terrain_id != 1;
    std::vector<int> first_steps;
    std::map<int,std::vector<std::int32_t>> onward_from;
    for (const auto& [country_id,country] : position.countries) {
        if (uses_theater_diplomacy(position)
                ? !countries_hostile(position, active_country, country_id)
                : (country.relationship_group == 4 || country.relationship_group == 5
                   || country.relationship_group == active.relationship_group)) continue;
        if (position.city_industry) candidate = base_candidate;
        int best_target = -1, best_score = -10000000;
        if (!position.city_industry) {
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
                int score = value / 2 + ai_effective_strength(tile, definitions);
                const bool target_navy = tile.unit && definitions.armies.at(tile.unit->definition_index).category == ArmyCategory::navy;
                if (navy) score += tile.unit && reachable ? 30 : -120;
                else if (origin.terrain_id == 1) score += target_navy ? -30 : tile.terrain_id == 1 ? 30 : 60;
                else score += tile.unit && tile.terrain_id == 1 ? (target_navy ? 7 : 15) : 30;
                if (score > best_score) { best_score = score; best_target = id; }
            }
        } else {
            // Fog-safe candidate list: public territory_order + directly visible guest tiles + unseen belief/contact tiles.
            std::vector<int> scan_tiles;
            scan_tiles.reserve(country.territory_order.size() + 16);
            std::vector<std::uint8_t> seen_scan(position.tiles.size(), 0);
            auto push_scan = [&](int tid) {
                if (tid == source || tid < 0 || static_cast<std::size_t>(tid) >= seen_scan.size()) return;
                if (!seen_scan[static_cast<std::size_t>(tid)]) {
                    seen_scan[static_cast<std::size_t>(tid)] = 1;
                    scan_tiles.push_back(tid);
                }
            };
            for (int tid : country.territory_order) {
                const auto& tc = position.tiles[static_cast<std::size_t>(tid)];
                // Unobserved open-sea tiles without a port are hidden ship markers, not public territory.
                if (tc.terrain_id == 1 && !tc.construction && !is_tile_directly_visible(position, vis, tid)) continue;
                push_scan(tid);
            }
            for (int tid : position.guest_tiles) {
                if (is_tile_directly_visible(position, vis, tid) &&
                    position.tiles[static_cast<std::size_t>(tid)].guest_country == country_id) {
                    push_scan(tid);
                }
            }
            if (belief != nullptr) {
                for (const auto& [tid, tb] : belief->tile_beliefs) {
                    if (tb.presence_prob_permille >= 150 && tb.dominant_owner == country_id) push_scan(tid);
                }
            } else {
                for (const auto& [cid, last] : active.observed_contacts) {
                    (void)cid;
                    if (last.owner == country_id && !is_tile_directly_visible(position, vis, last.last_tile)) {
                        push_scan(last.last_tile);
                    }
                }
            }
            for (const int id : scan_tiles) {
                const auto& raw_tile = position.tiles.at(static_cast<std::size_t>(id));
                const auto ev = query_epistemic_tile(position, definitions, active_country, vis, belief, id);
                int value = 0;
                int eff_str = 0;
                bool has_unit = false;
                bool target_navy = false;
                if (ev.directly_visible) {
                    if (raw_tile.unit && raw_tile.force_country() != country_id) continue;
                    value = ai_tile_value(raw_tile);
                    has_unit = raw_tile.unit.has_value();
                    if (!navy && value <= 44 && !has_unit) continue;
                    eff_str = ai_effective_strength(raw_tile, definitions);
                    target_navy = has_unit && ev.category == ArmyCategory::navy;
                } else {
                    // STRICT FOG BOUNDARY: NEVER read raw_tile.unit, guest_country, or hidden installation!
                    CombatTileSnapshot unitless = raw_tile;
                    unitless.unit.reset();
                    unitless.guest_country.reset();
                    unitless.installation.reset();
                    unitless.installation_durability = 0;
                    value = ai_tile_value(unitless);
                    has_unit = ev.has_hostile_unit && ev.owner == country_id;
                    if (!navy && value <= 44 && !has_unit) continue;
                    eff_str = has_unit ? ev.effective_strength : (ev.unobserved_site_prior / 2);
                    target_navy = has_unit && ev.category == ArmyCategory::navy;
                }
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
                int score = value / 2 + eff_str;
                if (navy) score += has_unit && reachable ? 30 : -120;
                else if (origin.terrain_id == 1) score += target_navy ? -30 : raw_tile.terrain_id == 1 ? 30 : 60;
                else score += has_unit && raw_tile.terrain_id == 1 ? (target_navy ? 7 : 15) : 30;
                if (score > best_score) { best_score = score; best_target = id; }
            }
        }
        // Pure map-border / active-recon fallback under fog of war (`city_industry`): when a hostile power has
        // neither observed field units nor settlements (`value > 44`), advance toward high-potential recon frontier
        // or its nearest known border hex without reading hidden `raw_tile.unit` (0% omniscient leakage).
        if (best_target == -1 && position.city_industry && !navy) {
            if (belief != nullptr && !definitions.ai_ablation.active_recon_disabled(active_country)) {
                for (const auto& vc : belief->vanished_contacts) {
                    if (vc.owner != country_id || vc.is_sea_domain || vc.map_tile < 0 || vc.map_tile == source) continue;
                    const int rs = 40 + vc.present_prob_permille / 25 - std::min(30, position.grid.distance(source, vc.map_tile));
                    if (rs > best_score) { best_score = rs; best_target = vc.map_tile; }
                }
                if (best_target == -1) {
                    for (const auto& blk : belief->hot_recon_blocks) {
                        if (blk.center_tile < 0 || blk.center_tile == source) continue;
                        const auto& bt = position.tiles[static_cast<std::size_t>(blk.center_tile)];
                        if (bt.terrain_id == 1 || bt.country != country_id) continue;
                        const int rs = 25 + blk.exploration_potential - std::min(30, position.grid.distance(source, blk.center_tile));
                        if (rs > best_score) { best_score = rs; best_target = blk.center_tile; }
                    }
                }
            }
            if (best_target == -1) {
                for (const int id : country.territory_order) {
                    if (id == source) continue;
                    const auto& border_tile = position.tiles.at(static_cast<std::size_t>(id));
                    if (border_tile.country != country_id) continue;
                    const bool border_visible = is_tile_directly_visible(position, vis, id);
                    if (border_tile.terrain_id == 1 && !border_tile.construction && !border_visible) {
                        continue;
                    }
                    CombatTileSnapshot unitless = border_tile;
                    unitless.unit.reset();
                    unitless.guest_country.reset();
                    if (!border_visible) {
                        unitless.installation.reset();
                        unitless.installation_durability = 0;
                    }
                    const int recon_score =
                        ai_tile_value(unitless) / 2 + 30 - std::min(25, position.grid.distance(source, id));
                    if (recon_score > best_score) {
                        best_score = recon_score;
                        best_target = id;
                    }
                }
            }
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
            reachable_destinations = query_movement(position, definitions, source,
                {active_country, true, -1, vis, MovementVisibilityMode::restrict_to_visible}).destinations;
        }
        int landing = -1, nearest = position.city_industry ? target_distance : 100000;
        // Keep the ordinary route until we know whether it is a national
        // transport march. Rank compatible stops over the very same search.
        int compatible = -1, compatible_distance = nearest;
        const auto consider = [&](int stop, int distance) {
            if (distance < nearest) {
                nearest = distance;
                landing = stop;
            }
            if (ordered && distance < compatible_distance &&
                !march_leaves_directive(position, active_country, source, stop, context.directive_target, handoff)) {
                compatible_distance = distance;
                compatible = stop;
            }
        };
        first_steps.clear();
        for (const int id : *reachable_destinations) {
            if (!can_stage_march(position, origin.force_country(), source, id, &random, vis)) continue;
            const int distance = position.grid.distance(best_target,id);
            if (unit.behavior == 2 && position.grid.distance(source,id) != 1) continue;
            if (field_march) first_steps.push_back(id);
            consider(id, distance);
        }
        if (field_march && ((!position.city_industry && landing >= 0 && nearest >= target_distance) ||
                            (position.city_industry && target_distance <= 8 && landing < 0))) {
            // A sideways march needs an onward landing closer than today's camp.
            // Start a fresh movement search at the stop: fords and embarkation
            // spend a turn even when the next hex is geographically close.
            landing = -1;
            nearest = target_distance;
            for (int step : first_steps) {
                auto [route,unknown] = onward_from.try_emplace(step);
                if (unknown) {
                    const auto onward = query_movement(position, definitions, step, unit,
                        {active_country, true, -1, vis, MovementVisibilityMode::fog_mask_units});
                    for (int end : onward.destinations) {
                        if (!can_stage_march(position, active_country, step, end, nullptr, vis)) continue;
                        if (unit.behavior == 2 && position.grid.distance(step,end) != 1) continue;
                        route->second.push_back(end);
                    }
                }
                for (int end : route->second) {
                    consider(step, position.grid.distance(best_target, end));
                }
            }
        }
        if (landing == -1) continue;
        // Draw at most once per country, even if a different coast is used.
        const bool try_transport = origin.terrain_id != 1 && !unit.transported && !navy &&
            (context.transport_availability > 0 ||
             (can_afford_transport(position, active_country, unit.command_sector, context) && random.draw(100) > 50));
        const auto embark = [&](int stop) {
            return try_transport && !nearby_tiles(position, stop, bounds, 1, true).empty();
        };
        bool transport = embark(landing);
        if (compatible >= 0 && compatible != landing &&
            (!transport || transport_follows_sector_order(position, active_country))) {
            landing = compatible;
            transport = embark(landing);
        }
        candidate.first = landing;
        if (transport) candidate.second = landing;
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
    const AiStrategyContext& context, PlatformRandom& random,
    std::span<const std::uint8_t> visible, const TheaterBeliefState* belief) {
    const auto request = first_ai_unit(position,country);
    if (!request) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    std::vector<AiCandidate> candidates;
    for (const auto category : request->categories) {
        auto generated = category == AiCategory::strategic_move
            ? query_ai_strategic_candidates(position,definitions,country,request->source,bounds,context,random,vis,belief)
            : query_ai_candidates(position,definitions,country,request->source,bounds,category,context.world_conquest,vis);
        candidates.insert(candidates.end(),generated.begin(),generated.end());
    }
    if (CandidateDecision::active(country) && context.directive_target >= 0) {
        // Apply the existing final march guard before comparing scores. Do
        // not regenerate the slate: each strategic score has already rolled.
        const bool sector_order = transport_follows_sector_order(position, country);
        const bool handoff = definitions.ai_ablation.operator_trial.coord_handoff(country);
        std::erase_if(candidates, [&](const AiCandidate& candidate) {
            const auto plan = select_ai_candidate(position, request->source, {&candidate, 1});
            // Only a sector march is direction-bound when buying transport.
            if (plan.kind != AiPlanKind::move_or_wait && !(sector_order && plan.kind == AiPlanKind::move_card))
                return false;
            return march_leaves_directive(position, country, plan.source, plan.intermediate,
                                          context.directive_target, handoff);
        });
    }
    return select_ai_candidate(position,request->source,candidates);
}
} // namespace ew4::rules
