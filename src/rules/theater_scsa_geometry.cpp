#include "rules/theater_scsa.hpp"
#include "rules/theater_connectivity.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_influence.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>

namespace ew4::rules {
namespace {

int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

int azimuth_sector_6(const HexGrid& grid, int origin, int other) noexcept {
    const int dx = grid.wrapped_column_delta(origin, other);
    const int dy = (other / grid.width) - (origin / grid.width);
    if (dx == 0 && dy == 0) return -1;
    const double angle = std::atan2(static_cast<double>(dy), static_cast<double>(dx)); // [-pi, pi]
    constexpr double kPi = 3.14159265358979323846;
    const double norm = (angle + kPi) / (2.0 * kPi); // [0, 1]
    return std::clamp(static_cast<int>(norm * 6.0) % 6, 0, 5);
}

} // namespace

float CombinedArmsProfile::combined_arms_balance() const noexcept {
    const double inf = static_cast<double>(std::max(0, inf_strength));
    const double cav = static_cast<double>(std::max(0, cav_strength));
    const double art = static_cast<double>(std::max(0, art_strength));
    const double tot = inf + cav + art;
    if (tot <= 1e-6) {
        return navy_strength > 0 ? 0.45f : 0.0f;
    }
    double h = 0.0;
    for (double v : {inf, cav, art}) {
        const double p = v / tot;
        if (p > 1e-9) h -= p * std::log(p);
    }
    constexpr double kInvLog3 = 0.9102392266268373; // 1.0 / ln(3)
    return static_cast<float>(std::clamp(h * kInvLog3, 0.0, 1.0));
}

void add_unit_to_arms(CombinedArmsProfile& arms, std::int64_t& hp_sum, std::int64_t& max_hp_sum, ArmyCategory cat,
                      int strength, int max_strength, OrdnanceId equip) noexcept {
    if (strength <= 0) return;
    switch (cat) {
    case ArmyCategory::infantry:
        arms.inf_strength = sat_add_int(arms.inf_strength, strength);
        break;
    case ArmyCategory::cavalry:
        arms.cav_strength = sat_add_int(arms.cav_strength, strength);
        break;
    case ArmyCategory::artillery:
        arms.art_strength = sat_add_int(arms.art_strength, strength);
        arms.siege_power = sat_add_int(
            arms.siege_power,
            static_cast<std::int64_t>(strength) + (equip == OrdnanceId::gribeauval_carriage ? strength / 4 : 0));
        break;
    case ArmyCategory::navy:
        arms.navy_strength = sat_add_int(arms.navy_strength, strength);
        arms.siege_power = sat_add_int(arms.siege_power, strength / 2);
        break;
    case ArmyCategory::fort:
        arms.fort_strength = sat_add_int(arms.fort_strength, strength);
        break;
    }
    ++arms.unit_count;
    hp_sum += strength;
    max_hp_sum += std::max(strength, max_strength);
}

void adjust_arms_for_reserve(CombinedArmsProfile& arms, ArmyCategory cat, int delta_strength) noexcept {
    if (delta_strength == 0) return;
    auto apply_delta = [&](int& field) { field = sat_add_int(field, delta_strength); };
    switch (cat) {
    case ArmyCategory::infantry: apply_delta(arms.inf_strength); break;
    case ArmyCategory::cavalry: apply_delta(arms.cav_strength); break;
    case ArmyCategory::artillery:
        apply_delta(arms.art_strength);
        apply_delta(arms.siege_power);
        break;
    case ArmyCategory::navy:
        apply_delta(arms.navy_strength);
        arms.siege_power = sat_add_int(arms.siege_power, delta_strength / 2);
        break;
    case ArmyCategory::fort: apply_delta(arms.fort_strength); break;
    }
}

void finalize_arms_health(CombinedArmsProfile& arms, std::int64_t hp_sum, std::int64_t max_hp_sum) noexcept {
    if (max_hp_sum > 0) {
        const double ratio = (static_cast<double>(std::max<std::int64_t>(0, hp_sum)) * 1000.0) /
                             static_cast<double>(max_hp_sum);
        arms.avg_health_permille = static_cast<int>(std::clamp(static_cast<std::int64_t>(ratio),
                                                               std::int64_t{100}, std::int64_t{1000}));
    } else {
        arms.avg_health_permille = 1000;
    }
}

std::vector<int> compute_dry_land_components(const CombatSnapshot& board) {
    std::vector<int> land_comp(board.tiles.size(), -1);
    int next_comp = 0;
    std::vector<int> bfs;
    bfs.reserve(board.tiles.size());
    for (int start = 0; start < board.grid.tile_count(); ++start) {
        const auto& st_cell = board.tiles[static_cast<std::size_t>(start)];
        if (!st_cell.active || st_cell.terrain_id == 1 || land_comp[static_cast<std::size_t>(start)] >= 0) continue;
        land_comp[static_cast<std::size_t>(start)] = next_comp;
        bfs.clear();
        bfs.push_back(start);
        for (std::size_t head = 0; head < bfs.size(); ++head) {
            const int cur = bfs[head];
            for (int nb : board.grid.neighbors(cur)) {
                if (nb < 0 || !board.tiles[static_cast<std::size_t>(nb)].active ||
                    board.tiles[static_cast<std::size_t>(nb)].terrain_id == 1 ||
                    land_comp[static_cast<std::size_t>(nb)] >= 0) {
                    continue;
                }
                land_comp[static_cast<std::size_t>(nb)] = next_comp;
                bfs.push_back(nb);
            }
        }
        ++next_comp;
    }
    return land_comp;
}

SeaTopology compute_sea_topology(const CombatSnapshot& board) {
    SeaTopology topo{};
    topo.comp.assign(board.tiles.size(), -1);
    int next_sea = 0;
    std::vector<int> bfs;
    bfs.reserve(board.tiles.size() / 2 + 16);
    const int n_tiles = board.grid.tile_count();
    for (int t = 0; t < n_tiles && !topo.has_asymmetric; ++t) {
        const auto& cell = board.tiles[static_cast<std::size_t>(t)];
        if (!cell.active || cell.terrain_id != 1) continue;
        const auto nbrs = board.grid.neighbors(t);
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb <= t) continue;
            const auto& ncell = board.tiles[static_cast<std::size_t>(nb)];
            if (!ncell.active || ncell.terrain_id != 1) continue;
            const int opp = (dir + 3) % 6;
            const bool ab_blocked = (ncell.sea_blocked_edges & (1u << opp)) != 0;
            const bool ba_blocked = (cell.sea_blocked_edges & (1u << dir)) != 0;
            if (ab_blocked != ba_blocked) {
                topo.has_asymmetric = true;
                break;
            }
        }
    }
    for (int start = 0; start < n_tiles; ++start) {
        const auto& st_cell = board.tiles[static_cast<std::size_t>(start)];
        if (!st_cell.active || st_cell.terrain_id != 1 || topo.comp[static_cast<std::size_t>(start)] >= 0) continue;
        topo.comp[static_cast<std::size_t>(start)] = next_sea;
        bfs.clear();
        bfs.push_back(start);
        for (std::size_t head = 0; head < bfs.size(); ++head) {
            const int cur = bfs[head];
            const auto& cur_cell = board.tiles[static_cast<std::size_t>(cur)];
            const auto nbrs = board.grid.neighbors(cur);
            for (int dir = 0; dir < 6; ++dir) {
                const int nb = nbrs[static_cast<std::size_t>(dir)];
                if (nb < 0 || topo.comp[static_cast<std::size_t>(nb)] >= 0) continue;
                const auto& ncell = board.tiles[static_cast<std::size_t>(nb)];
                if (!ncell.active || ncell.terrain_id != 1) continue;
                const int opp = (dir + 3) % 6;
                if ((ncell.sea_blocked_edges & (1u << opp)) != 0 ||
                    (cur_cell.sea_blocked_edges & (1u << dir)) != 0) {
                    continue;
                }
                topo.comp[static_cast<std::size_t>(nb)] = next_sea;
                bfs.push_back(nb);
            }
        }
        ++next_sea;
    }
    return topo;
}

std::vector<int> compute_sea_components(const CombatSnapshot& board) {
    return compute_sea_topology(board).comp;
}

std::shared_ptr<const TheaterConnectivity> theater_connectivity(const CombatSnapshot& board) {
    struct Entry {
        HexGrid grid{};
        std::vector<std::uint16_t> cells;
        std::shared_ptr<const TheaterConnectivity> components;
    };
    // One entry per thread. Compare every input of both component traversals
    // exactly, even when the same board object is edited or reloaded in place.
    static thread_local Entry last;
    const auto tag = [](const CombatTileSnapshot& tile) -> std::uint16_t {
        if (!tile.active) return 0;
        if (tile.terrain_id != 1) return 1;
        return static_cast<std::uint16_t>(2 + tile.sea_blocked_edges);
    };
    if (last.components && last.grid == board.grid &&
        std::equal(board.tiles.begin(), board.tiles.end(), last.cells.begin(), last.cells.end(),
                   [&](const auto& tile, auto saved) { return tag(tile) == saved; })) {
        return last.components;
    }
    Entry fresh;
    fresh.grid = board.grid;
    fresh.cells.reserve(board.tiles.size());
    for (const auto& cell : board.tiles) fresh.cells.push_back(tag(cell));
    fresh.components = std::make_shared<const TheaterConnectivity>(
        TheaterConnectivity{compute_dry_land_components(board), compute_sea_topology(board)});
    last = std::move(fresh);
    return last.components;
}

bool sea_component_within_range(const CombatSnapshot& board, const std::vector<int>& sea_comp, int target_tile,
                                int target_sea_comp, int min_range, int max_range) noexcept {
    if (target_sea_comp < 0 || target_tile < 0 || target_tile >= board.grid.tile_count() ||
        sea_comp.size() < board.tiles.size() || max_range < min_range || max_range < 0) {
        return false;
    }
    if (min_range <= 0 && sea_comp[static_cast<std::size_t>(target_tile)] == target_sea_comp) return true;
    const std::int64_t board_span =
        std::max<std::int64_t>(1, static_cast<std::int64_t>(board.grid.width) + board.grid.height);
    const int eff_max = static_cast<int>(std::min<std::int64_t>(max_range, board_span));
    if (eff_max <= 0) return false;
    if (eff_max <= 2) {
        for (int n1 : board.grid.neighbors(target_tile)) {
            if (n1 < 0) continue;
            if (min_range <= 1 && eff_max >= 1 && sea_comp[static_cast<std::size_t>(n1)] == target_sea_comp) return true;
            if (eff_max >= 2) {
                for (int n2 : board.grid.neighbors(n1)) {
                    if (n2 < 0 || n2 == target_tile) continue;
                    const int d = board.grid.distance(target_tile, n2);
                    if (d >= min_range && d <= eff_max &&
                        sea_comp[static_cast<std::size_t>(n2)] == target_sea_comp) {
                        return true;
                    }
                }
            }
        }
        return false;
    }
    // General radius > 2 (e.g. custom catalog long-range warship): bounded bounding-box scan clamped to board.
    const std::int64_t w = board.grid.width;
    const std::int64_t h = board.grid.height;
    const std::int64_t tx = target_tile % w;
    const std::int64_t ty = target_tile / w;
    const std::int64_t left = std::max<std::int64_t>(0, tx - eff_max);
    const std::int64_t right = std::min<std::int64_t>(w - 1, tx + eff_max);
    const std::int64_t top = std::max<std::int64_t>(0, ty - eff_max);
    const std::int64_t bottom = std::min<std::int64_t>(h - 1, ty + eff_max);
    if (board.grid.wrap_east_west) {
        for (std::int64_t y = top; y <= bottom; ++y) {
            for (std::int64_t x = 0; x < w; ++x) {
                const int tid = static_cast<int>(y * w + x);
                if (sea_comp[static_cast<std::size_t>(tid)] != target_sea_comp) continue;
                const int d = board.grid.distance(target_tile, tid);
                if (d >= min_range && d <= eff_max) return true;
            }
        }
        return false;
    }
    for (std::int64_t y = top; y <= bottom; ++y) {
        for (std::int64_t x = left; x <= right; ++x) {
            const int tid = static_cast<int>(y * w + x);
            if (sea_comp[static_cast<std::size_t>(tid)] != target_sea_comp) continue;
            const int d = board.grid.distance(target_tile, tid);
            if (d >= min_range && d <= eff_max) return true;
        }
    }
    return false;
}

bool sea_can_reach_tile(const CombatSnapshot& board, const SeaTopology& topo, int src_sea, int dst_sea) {
    const int n_tiles = board.grid.tile_count();
    if (src_sea < 0 || dst_sea < 0 || src_sea >= n_tiles || dst_sea >= n_tiles ||
        topo.comp.size() < board.tiles.size()) {
        return false;
    }
    const int sc = topo.comp[static_cast<std::size_t>(src_sea)];
    const int dc = topo.comp[static_cast<std::size_t>(dst_sea)];
    if (sc < 0 || dc < 0) return false;
    if (sc == dc) return true;
    if (!topo.has_asymmetric) return false;
    std::vector<std::uint8_t> vis(board.tiles.size(), 0);
    std::vector<int> q;
    q.reserve(64);
    vis[static_cast<std::size_t>(src_sea)] = 1;
    q.push_back(src_sea);
    for (std::size_t head = 0; head < q.size(); ++head) {
        const int cur = q[head];
        const auto nbrs = board.grid.neighbors(cur);
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb < 0 || vis[static_cast<std::size_t>(nb)]) continue;
            const auto& ncell = board.tiles[static_cast<std::size_t>(nb)];
            if (!ncell.active || ncell.terrain_id != 1) continue;
            const int opp = (dir + 3) % 6;
            if ((ncell.sea_blocked_edges & (1u << opp)) != 0) continue;
            if (nb == dst_sea || topo.comp[static_cast<std::size_t>(nb)] == dc) return true;
            vis[static_cast<std::size_t>(nb)] = 1;
            q.push_back(nb);
        }
    }
    return false;
}

bool sea_can_reach_within_range(const CombatSnapshot& board, const SeaTopology& topo, int src_sea, int target_tile,
                                int min_range, int max_range) {
    const int n_tiles = board.grid.tile_count();
    if (src_sea < 0 || target_tile < 0 || src_sea >= n_tiles || target_tile >= n_tiles ||
        topo.comp.size() < board.tiles.size() || max_range < min_range || max_range < 0) {
        return false;
    }
    const int sc = topo.comp[static_cast<std::size_t>(src_sea)];
    if (sc < 0) return false;
    if (!topo.has_asymmetric) {
        return sea_component_within_range(board, topo.comp, target_tile, sc, min_range, max_range);
    }
    const std::int64_t board_span =
        std::max<std::int64_t>(1, static_cast<std::int64_t>(board.grid.width) + board.grid.height);
    const int eff_max = static_cast<int>(std::min<std::int64_t>(max_range, board_span));
    const int d0 = board.grid.distance(src_sea, target_tile);
    if (d0 >= min_range && d0 <= eff_max) return true;
    if (eff_max <= 0) return false;
    std::vector<std::uint8_t> vis(board.tiles.size(), 0);
    std::vector<int> q;
    q.reserve(64);
    vis[static_cast<std::size_t>(src_sea)] = 1;
    q.push_back(src_sea);
    for (std::size_t head = 0; head < q.size(); ++head) {
        const int cur = q[head];
        const auto nbrs = board.grid.neighbors(cur);
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb < 0 || vis[static_cast<std::size_t>(nb)]) continue;
            const auto& ncell = board.tiles[static_cast<std::size_t>(nb)];
            if (!ncell.active || ncell.terrain_id != 1) continue;
            const int opp = (dir + 3) % 6;
            if ((ncell.sea_blocked_edges & (1u << opp)) != 0) continue;
            const int d = board.grid.distance(nb, target_tile);
            if (d >= min_range && d <= eff_max) return true;
            vis[static_cast<std::size_t>(nb)] = 1;
            q.push_back(nb);
        }
    }
    return false;
}

bool sea_sources_can_reach_any(const CombatSnapshot& board, const SeaTopology& topo,
                               const std::vector<int>& src_sea_tiles, const std::vector<int>& dst_sea_tiles) {
    if (src_sea_tiles.empty() || dst_sea_tiles.empty() || topo.comp.size() < board.tiles.size()) return false;
    const int n_tiles = board.grid.tile_count();
    if (!topo.has_asymmetric) {
        for (int s : src_sea_tiles) {
            if (s < 0 || s >= n_tiles) continue;
            const int sc = topo.comp[static_cast<std::size_t>(s)];
            if (sc < 0) continue;
            for (int d : dst_sea_tiles) {
                if (d >= 0 && d < n_tiles && topo.comp[static_cast<std::size_t>(d)] == sc) return true;
            }
        }
        return false;
    }
    std::vector<std::uint8_t> target_mark(board.tiles.size(), 0);
    for (int d : dst_sea_tiles) {
        if (d >= 0 && d < n_tiles && topo.comp[static_cast<std::size_t>(d)] >= 0) {
            target_mark[static_cast<std::size_t>(d)] = 1;
        }
    }
    std::vector<std::uint8_t> vis(board.tiles.size(), 0);
    std::vector<int> q;
    q.reserve(src_sea_tiles.size() + 64);
    for (int s : src_sea_tiles) {
        if (s < 0 || s >= n_tiles || topo.comp[static_cast<std::size_t>(s)] < 0) continue;
        if (target_mark[static_cast<std::size_t>(s)]) return true;
        if (!vis[static_cast<std::size_t>(s)]) {
            vis[static_cast<std::size_t>(s)] = 1;
            q.push_back(s);
        }
    }
    for (std::size_t head = 0; head < q.size(); ++head) {
        const int cur = q[head];
        const auto nbrs = board.grid.neighbors(cur);
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb < 0 || vis[static_cast<std::size_t>(nb)]) continue;
            const auto& ncell = board.tiles[static_cast<std::size_t>(nb)];
            if (!ncell.active || ncell.terrain_id != 1) continue;
            const int opp = (dir + 3) % 6;
            if ((ncell.sea_blocked_edges & (1u << opp)) != 0) continue;
            if (target_mark[static_cast<std::size_t>(nb)]) return true;
            vis[static_cast<std::size_t>(nb)] = 1;
            q.push_back(nb);
        }
    }
    return false;
}

void compute_subfront_terrain_geometry(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                       const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp,
                                       const std::vector<ScsaFriendlyCity>& sector_cities,
                                       const std::vector<int>& visible_foe_tiles,
                                       const std::vector<int>& contact_foe_tiles, int own_anchor, int foe_anchor,
                                       int subfront_count, int isolated_units, AbstractSubFront& sf) {
    TerrainGeometryProfile geom{};
    const int tile_count = board.grid.tile_count();
    const int plains_cost = [&]() {
        const auto it = defs.terrain_movement.find(0);
        return (it != defs.terrain_movement.end() && it->second > 0) ? it->second : 2;
    }();
    const int rough_threshold = plains_cost + 2; // 4 on test maps (plains=2), 5 on world1805 (plains=3)

    auto valid_tile = [&](int t) { return t >= 0 && t < tile_count && board.tiles[static_cast<std::size_t>(t)].active; };

    // 1. Corridor chokepoint score along greedy straight-line axis from own_anchor to offensive/contact focus.
    const int corridor_from = valid_tile(own_anchor) ? own_anchor : sf.key_city_tile;
    const int corridor_to = valid_tile(sf.target_tile) ? sf.target_tile : foe_anchor;
    if (valid_tile(corridor_from) && valid_tile(corridor_to) && corridor_from != corridor_to) {
        int choke = 0;
        int cur = corridor_from;
        const int max_steps = std::min(8, board.grid.distance(corridor_from, corridor_to));
        for (int step = 0; step < max_steps && cur != corridor_to; ++step) {
            const int cur_d = board.grid.distance(cur, corridor_to);
            const auto nbrs = board.grid.neighbors(cur);
            int best_next = -1;
            int best_dir = -1;
            int best_cost = std::numeric_limits<int>::max();
            for (int dir = 0; dir < 6; ++dir) {
                const int nb = nbrs[static_cast<std::size_t>(dir)];
                if (!valid_tile(nb)) continue;
                const int nd = board.grid.distance(nb, corridor_to);
                if (nd >= cur_d) continue;
                const auto& nt = board.tiles[static_cast<std::size_t>(nb)];
                const int step_pen = (nt.terrain_id == 1 ? 30 : nt.movement_cost * 3);
                if (step_pen < best_cost || (step_pen == best_cost && nb < best_next)) {
                    best_cost = step_pen;
                    best_next = nb;
                    best_dir = dir;
                }
            }
            if (best_next < 0) break;
            const auto& nt = board.tiles[static_cast<std::size_t>(best_next)];
            const int entry = (best_dir + 3) % 6;
            if (nt.terrain_id != 1) {
                if ((nt.river_edges & (1u << entry)) != 0) {
                    const auto bridges = static_cast<std::uint8_t>(nt.bridge_edges[0] | nt.bridge_edges[1] |
                                                                   nt.bridge_edges[2]);
                    choke += ((bridges & (1u << entry)) == 0) ? 24 : 9;
                }
                if (nt.movement_cost >= rough_threshold) choke += 18;
                else if (nt.movement_cost > plains_cost || nt.vegetation > 0) choke += 7;
                choke += chokepoint_value(board, defs, best_next);
                if (is_tile_directly_visible(board, visible, best_next) && nt.installation &&
                    nt.installation_durability >= 30 && nt.country && countries_hostile(board, country, *nt.country)) {
                    choke += (nt.installation_durability >= 70 ? 18 : 10);
                }
            } else {
                choke += 10; // Crossing sea channel slows/channels assault
            }
            cur = best_next;
        }
        const auto& to_cell = board.tiles[static_cast<std::size_t>(corridor_to)];
        if (to_cell.terrain_id != 1) {
            choke += chokepoint_value(board, defs, corridor_to);
            if (is_tile_directly_visible(board, visible, corridor_to) && to_cell.installation &&
                to_cell.installation_durability >= 30 && to_cell.country &&
                countries_hostile(board, country, *to_cell.country)) {
                choke += (to_cell.installation_durability >= 70 ? 16 : 8);
            }
            int adj_foe_trench = 0;
            for (int nb : board.grid.neighbors(corridor_to)) {
                if (!valid_tile(nb) || !is_tile_directly_visible(board, visible, nb)) continue;
                const auto& nc = board.tiles[static_cast<std::size_t>(nb)];
                if (nc.terrain_id != 1 && nc.installation && nc.installation_durability >= 30 && nc.country &&
                    countries_hostile(board, country, *nc.country)) {
                    adj_foe_trench += 6;
                }
            }
            choke += std::min(18, adj_foe_trench);
        }
        geom.corridor_chokepoint_score = std::clamp(choke, 0, 100);
    }

    // 2. Approach width (passable dry-land attack hexes around primary objective).
    const int focus = valid_tile(sf.target_tile) ? sf.target_tile : sf.key_city_tile;
    if (valid_tile(focus)) {
        const auto& fcell = board.tiles[static_cast<std::size_t>(focus)];
        const auto nbrs = board.grid.neighbors(focus);
        int width = 0;
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (!valid_tile(nb)) continue;
            const auto& nt = board.tiles[static_cast<std::size_t>(nb)];
            const int entry_to_focus = dir;
            if (fcell.terrain_id == 1) {
                if (nt.terrain_id == 1 && (fcell.sea_blocked_edges & (1u << entry_to_focus)) == 0) ++width;
            } else {
                if (nt.terrain_id == 1 || nt.movement_cost >= rough_threshold) continue;
                const bool unbridged_river =
                    ((fcell.river_edges & (1u << entry_to_focus)) != 0) &&
                    (((fcell.bridge_edges[0] | fcell.bridge_edges[1] | fcell.bridge_edges[2]) &
                      (1u << entry_to_focus)) == 0);
                if (!unbridged_river) ++width;
            }
        }
        geom.approach_width = std::clamp(width, 0, 6);
    }

    // 3. True rearward strategic_depth_hexes, fallback_corridor_width, and verified depth_fallback_tile
    //    (strictly enforcing dist(fallback, foe_ref) > dist(anchor, foe_ref) — fixing R7's forward-fallback bug!).
    const int def_anchor = valid_tile(sf.best_defend_city)
                               ? sf.best_defend_city
                               : (valid_tile(sf.key_city_tile) ? sf.key_city_tile : own_anchor);
    const int foe_ref = valid_tile(foe_anchor) ? foe_anchor : sf.target_tile;
    if (valid_tile(def_anchor) && valid_tile(foe_ref) && def_anchor != foe_ref &&
        board.tiles[static_cast<std::size_t>(def_anchor)].terrain_id != 1) {
        const int d_front = board.grid.distance(def_anchor, foe_ref);
        const int anchor_comp = land_comp[static_cast<std::size_t>(def_anchor)];

        auto is_friendly_or_open_rear = [&](int t) {
            const auto& cell = board.tiles[static_cast<std::size_t>(t)];
            if (!cell.active || cell.terrain_id == 1 || cell.movement_cost >= rough_threshold) return false;
            if (anchor_comp >= 0 && land_comp[static_cast<std::size_t>(t)] != anchor_comp) return false;
            if (is_tile_directly_visible(board, visible, t) && cell.unit && cell.force_country() &&
                countries_hostile(board, country, *cell.force_country())) {
                return false;
            }
            if (cell.country && countries_hostile(board, country, *cell.country)) return false;
            return true;
        };

        int exit_width = 0;
        std::array<std::pair<int, int>, 48> bfs{};
        std::size_t bfs_size = 0;
        auto bfs_seen = [&](int t) {
            for (std::size_t i = 0; i < bfs_size; ++i) {
                if (bfs[i].first == t) return true;
            }
            return false;
        };
        bfs[bfs_size++] = {def_anchor, 0};

        for (int nb : board.grid.neighbors(def_anchor)) {
            if (!valid_tile(nb) || !is_friendly_or_open_rear(nb)) continue;
            if (board.grid.distance(nb, foe_ref) <= d_front) continue;
            ++exit_width;
            if (bfs_size < bfs.size() && !bfs_seen(nb)) {
                bfs[bfs_size++] = {nb, 1};
            }
        }
        geom.fallback_corridor_width = std::clamp(exit_width, 0, 6);

        int max_rear_depth = exit_width > 0 ? 1 : 0;
        int deepest_rear_tile = (bfs_size > 1) ? bfs[1].first : -1;
        int deepest_rear_score = -1;
        for (std::size_t head = 1; head < bfs_size; ++head) {
            const auto [cur, depth] = bfs[head];
            const int cur_foe_d = board.grid.distance(cur, foe_ref);
            const auto& ccell = board.tiles[static_cast<std::size_t>(cur)];
            const bool cur_vis =
                visible.empty() ||
                (static_cast<std::size_t>(cur) < visible.size() && visible[static_cast<std::size_t>(cur)] > 0);
            const int tile_score =
                depth * 10 + (ccell.construction && ccell.construction->type != 4 ? 35 : 0) +
                (cur_vis && ccell.installation && ccell.installation_durability >= 30 ? 12 : 0);
            if (depth >= 2 && tile_score > deepest_rear_score) {
                deepest_rear_score = tile_score;
                deepest_rear_tile = cur;
            }
            max_rear_depth = std::max(max_rear_depth, depth);
            if (depth >= 8) continue;
            for (int nb : board.grid.neighbors(cur)) {
                if (bfs_size >= bfs.size()) break;
                if (!valid_tile(nb) || !is_friendly_or_open_rear(nb)) continue;
                const int nb_foe_d = board.grid.distance(nb, foe_ref);
                if (nb_foe_d <= cur_foe_d || nb_foe_d <= d_front) continue;
                if (!bfs_seen(nb)) {
                    bfs[bfs_size++] = {nb, depth + 1};
                }
            }
        }

        // Check friendly cities strictly rearward of def_anchor on the same land component.
        int best_rear_city = -1;
        int best_rear_city_score = std::numeric_limits<int>::min();
        for (const auto& fc : sector_cities) {
            if (fc.tile == def_anchor || !valid_tile(fc.tile)) continue;
            if (anchor_comp >= 0 && land_comp[static_cast<std::size_t>(fc.tile)] != anchor_comp) continue;
            const int df = board.grid.distance(fc.tile, foe_ref);
            if (df <= d_front) continue; // STRICT REARWARD INVARIANT
            const int da = board.grid.distance(def_anchor, fc.tile);
            if (da > 10) continue;
            const int cscore = fc.value - std::abs(da - 4) * 6;
            if (cscore > best_rear_city_score || (cscore == best_rear_city_score && fc.tile < best_rear_city)) {
                best_rear_city_score = cscore;
                best_rear_city = fc.tile;
            }
        }

        if (geom.fallback_corridor_width > 0) {
            int depth_hex = max_rear_depth;
            if (best_rear_city >= 0) {
                depth_hex = std::max(depth_hex, std::min(8, board.grid.distance(def_anchor, best_rear_city)));
                geom.depth_fallback_tile = best_rear_city;
            } else if (depth_hex >= 2 && geom.fallback_corridor_width >= 2 && deepest_rear_tile >= 0) {
                geom.depth_fallback_tile = deepest_rear_tile;
            }
            geom.strategic_depth_hexes = std::clamp(depth_hex, 0, 12);
        } else {
            geom.strategic_depth_hexes = 0;
            geom.depth_fallback_tile = -1;
        }
    }

    // 4. Coastal exposure percentage around anchor + naval balance.
    const int coast_anchor = valid_tile(def_anchor) ? def_anchor : focus;
    if (valid_tile(coast_anchor)) {
        int sea_r1 = 0;
        int sea_r2 = 0;
        for (int nb : board.grid.neighbors(coast_anchor)) {
            if (!valid_tile(nb)) continue;
            if (board.tiles[static_cast<std::size_t>(nb)].terrain_id == 1) ++sea_r1;
            for (int nb2 : board.grid.neighbors(nb)) {
                if (valid_tile(nb2) && board.grid.distance(coast_anchor, nb2) == 2 &&
                    board.tiles[static_cast<std::size_t>(nb2)].terrain_id == 1) {
                    ++sea_r2;
                }
            }
        }
        int coast_pct = std::min(65, sea_r1 * 22 + std::min(6, sea_r2) * 4);
        if (coast_pct > 0) {
            if (sf.enemy_arms.navy_strength > sf.own_arms.navy_strength) {
                const std::int64_t deficit =
                    static_cast<std::int64_t>(sf.enemy_arms.navy_strength) - sf.own_arms.navy_strength;
                coast_pct += static_cast<int>(std::min<std::int64_t>(35, deficit / 8));
            } else if (static_cast<std::int64_t>(sf.own_arms.navy_strength) >
                       static_cast<std::int64_t>(sf.enemy_arms.navy_strength) + 60) {
                coast_pct = std::max(0, coast_pct - 20);
            }
        }
        geom.coastal_exposure_pct = std::clamp(coast_pct, 0, 100);
    }

    // 5. Flank exposure: azimuthal 6-sector enemy dispersion + opposite-direction double-envelopment + split exposure.
    const int flank_anchor = valid_tile(def_anchor) ? def_anchor : own_anchor;
    if (valid_tile(flank_anchor)) {
        std::uint8_t az_mask = 0;
        auto mark_foe = [&](int ft) {
            if (!valid_tile(ft) || ft == flank_anchor) return;
            if (board.grid.distance(flank_anchor, ft) > 8) return;
            const int sec6 = azimuth_sector_6(board.grid, flank_anchor, ft);
            if (sec6 >= 0) az_mask |= static_cast<std::uint8_t>(1u << sec6);
        };
        for (int ft : visible_foe_tiles) mark_foe(ft);
        for (int ft : contact_foe_tiles) mark_foe(ft);

        int n_dirs = 0;
        for (int d = 0; d < 6; ++d) {
            if ((az_mask & (1u << d)) != 0) ++n_dirs;
        }
        bool double_enveloped = false;
        for (int d = 0; d < 3; ++d) {
            if (((az_mask & (1u << d)) != 0) && ((az_mask & (1u << (d + 3))) != 0)) {
                double_enveloped = true;
                break;
            }
        }
        int flank = 0;
        if (n_dirs >= 2) flank += (n_dirs - 1) * 18;
        if (double_enveloped) flank += 32;
        if (subfront_count >= 2) flank += 18;
        if (isolated_units > 0) flank += 15;
        geom.flank_exposure_pct = std::clamp(flank, 0, 100);
    }

    // 6. Target fortification level & dynamic durability (strictly fog-safe on unobserved enemy sites).
    const int fort_tile = valid_tile(sf.target_tile) && board.tiles[static_cast<std::size_t>(sf.target_tile)].construction
                              ? sf.target_tile
                              : (valid_tile(sf.key_city_tile) ? sf.key_city_tile : -1);
    if (valid_tile(fort_tile)) {
        const auto& fc = board.tiles[static_cast<std::size_t>(fort_tile)];
        if (fc.construction && fc.construction->type != 4) {
            geom.target_fort_level = std::clamp(static_cast<int>(fc.construction->level), 0, 6);
            const bool own_or_vis = (fc.country == country) || is_tile_directly_visible(board, visible, fort_tile);
            geom.target_fort_durability_pct =
                (!board.dynamic_battlefield || !own_or_vis)
                    ? 100
                    : std::clamp(static_cast<int>(fc.construction->durability), 0, 100);
        }
    }

    // 7. Friendly entrenchment around defended city / front (strictly own/allied tiles).
    int entrench = 0;
    if (valid_tile(def_anchor)) {
        const auto& dc = board.tiles[static_cast<std::size_t>(def_anchor)];
        if (dc.country == country && dc.construction && dc.construction->type != 4) {
            const int dur = board.dynamic_battlefield ? dc.construction->durability : 100;
            const int tier_pct = dur < 30 ? 0 : (dur < 70 ? 55 : 100);
            entrench += (dc.construction->level * 11 * tier_pct) / 100;
        }
        if (dc.country == country && dc.installation && dc.installation_durability >= 30) {
            entrench += (dc.installation_durability >= 70 ? 22 : 12);
        }
        for (int nb : board.grid.neighbors(def_anchor)) {
            if (!valid_tile(nb)) continue;
            const auto& nc = board.tiles[static_cast<std::size_t>(nb)];
            if (nc.country && (*nc.country == country || countries_allied(board, country, *nc.country)) &&
                nc.installation && nc.installation_durability >= 30) {
                entrench += (nc.installation_durability >= 70 ? 12 : 6);
            }
        }
    }
    if (sf.own_arms.fort_strength > 0) {
        entrench += std::min(30, sf.own_arms.fort_strength / 10);
    }
    geom.friendly_entrenchment_pct = std::clamp(entrench, 0, 100);
    sf.geometry = geom;
}

CombatFeatureVector build_subfront_combat_features(const AbstractSubFront& sf, FrontMission mission,
                                                   int commander_attack_mod, int commander_defense_mod,
                                                   int march_turns, bool supply_cut, int isolated_units,
                                                   int subfront_count, int secondary_enemy_pressure,
                                                   int prior_foe_unobserved) noexcept {
    CombatFeatureVector fv{};
    const double eff_own = static_cast<double>(std::max(0, sf.own_strength)) +
                           0.5 * static_cast<double>(std::max(0, sf.allied_strength));
    const double eff_foe = static_cast<double>(std::max({0, sf.enemy_strength, prior_foe_unobserved}));
    auto arms_total_d = [](const CombinedArmsProfile& a) noexcept -> double {
        return static_cast<double>(std::max(0, a.inf_strength)) +
               static_cast<double>(std::max(0, a.cav_strength)) +
               static_cast<double>(std::max(0, a.art_strength)) +
               static_cast<double>(std::max(0, a.navy_strength)) +
               static_cast<double>(std::max(0, a.fort_strength));
    };
    const double own_tot = std::max(1.0, arms_total_d(sf.own_arms));
    const double foe_tot = std::max(1.0, arms_total_d(sf.enemy_arms));

    fv.x[kFeatLogForceRatio] = static_cast<float>(std::log((eff_own + 30.0) / (eff_foe + 30.0)));
    fv.x[kFeatLogTotalScale] = static_cast<float>(std::log((eff_own + eff_foe + 60.0) / 200.0));
    fv.x[kFeatOwnArtillerySiege] =
        static_cast<float>(std::clamp(static_cast<double>(sf.own_arms.siege_power) / own_tot, 0.0, 1.25));
    fv.x[kFeatOwnCavalryShare] =
        static_cast<float>(std::clamp(static_cast<double>(sf.own_arms.cav_strength) / own_tot, 0.0, 1.0));
    fv.x[kFeatFriendlyEntrench] =
        static_cast<float>(std::clamp(static_cast<double>(sf.geometry.friendly_entrenchment_pct) / 100.0, 0.0, 1.0));
    fv.x[kFeatEnemyArtilleryShare] = static_cast<float>(std::clamp(
        (static_cast<double>(sf.enemy_arms.art_strength) + 0.5 * static_cast<double>(sf.enemy_arms.fort_strength)) /
            foe_tot,
        0.0, 1.0));
    fv.x[kFeatEnemyCavalryShare] =
        static_cast<float>(std::clamp(static_cast<double>(sf.enemy_arms.cav_strength) / foe_tot, 0.0, 1.0));
    fv.x[kFeatCorridorChokepoint] =
        static_cast<float>(std::clamp(static_cast<double>(sf.geometry.corridor_chokepoint_score) / 100.0, 0.0, 1.0));
    fv.x[kFeatStrategicDepth] =
        static_cast<float>(std::clamp(static_cast<double>(sf.geometry.strategic_depth_hexes) / 8.0, 0.0, 1.0));
    fv.x[kFeatFallbackWidth] =
        static_cast<float>(std::clamp(static_cast<double>(sf.geometry.fallback_corridor_width) / 6.0, 0.0, 1.0));
    fv.x[kFeatApproachWidth] =
        static_cast<float>(std::clamp(static_cast<double>(sf.geometry.approach_width) / 6.0, 0.0, 1.0));
    fv.x[kFeatCoastalExposure] =
        static_cast<float>(std::clamp(static_cast<double>(sf.geometry.coastal_exposure_pct) / 100.0, 0.0, 1.0));
    fv.x[kFeatFlankExposure] =
        static_cast<float>(std::clamp(static_cast<double>(sf.geometry.flank_exposure_pct) / 100.0, 0.0, 1.0));

    const double dur_tier =
        sf.geometry.target_fort_durability_pct < 30 ? 0.0 : (sf.geometry.target_fort_durability_pct < 70 ? 0.55 : 1.0);
    fv.x[kFeatTargetFortDefense] = static_cast<float>(
        std::clamp((static_cast<double>(sf.geometry.target_fort_level) / 6.0) * dur_tier, 0.0, 1.0));
    fv.x[kFeatCombinedArms] = sf.own_arms.combined_arms_balance();
    fv.x[kFeatAvgHealthRatio] =
        static_cast<float>(std::clamp(static_cast<double>(sf.own_arms.avg_health_permille) / 1000.0, 0.1, 1.0));
    fv.x[kFeatMarchHorizon] =
        static_cast<float>(std::clamp(static_cast<double>(std::max(1, march_turns)) / 8.0, 0.0, 1.0));
    fv.x[kFeatSubfrontSplit] =
        subfront_count > 1
            ? static_cast<float>(std::clamp(static_cast<double>(secondary_enemy_pressure) / 250.0, 0.25, 1.0))
            : 0.0f;
    fv.x[kFeatSupplyHealth] = static_cast<float>(std::clamp(static_cast<double>(sf.supply_health) / 100.0, 0.0, 1.0));
    const double cmd_mod = static_cast<double>(mission == FrontMission::advance ? commander_attack_mod : commander_defense_mod);
    fv.x[kFeatCommanderMod] = static_cast<float>(std::clamp(cmd_mod / 25.0, -2.0, 2.0));
    fv.x[kFeatAlliedSupport] = static_cast<float>(std::clamp(
        static_cast<double>(sf.allied_strength) /
            std::max(80.0, static_cast<double>(sf.own_strength) + static_cast<double>(sf.enemy_strength)),
        0.0, 1.5));
    fv.x[kFeatMissionAdvance] = (mission == FrontMission::advance) ? 1.0f : 0.0f;
    fv.x[kFeatMissionDefend] = (mission == FrontMission::defend) ? 1.0f : 0.0f;
    fv.x[kFeatMissionWithdraw] =
        (mission == FrontMission::regroup || mission == FrontMission::restore_supply) ? 1.0f : 0.0f;
    fv.x[kFeatIsolationSupplyCut] =
        supply_cut
            ? 1.0f
            : static_cast<float>(std::clamp(
                  static_cast<double>(std::max(0, isolated_units)) / static_cast<double>(std::max(1, sf.own_units)),
                  0.0, 1.0));
    fv.x[kFeatIntelConfidence] =
        static_cast<float>(std::clamp(static_cast<double>(sf.intel_confidence) / 100.0, 0.0, 1.0));
    return fv;
}

LanchesterBaselinePred compute_legacy_lanchester_pred(const AbstractSubFront& sf, FrontMission mission,
                                                      int prior_foe, int march_turns,
                                                      bool pure_naval_vs_land) noexcept {
    LanchesterBaselinePred out{};
    const std::int64_t eff_own = static_cast<std::int64_t>(sf.own_strength) + sf.allied_strength / 2;
    const std::int64_t effective_enemy = std::max(sf.enemy_strength, prior_foe);
    const std::int64_t foe = std::max<std::int64_t>(1, effective_enemy);
    const bool within_cap = march_turns <= 3 && !pure_naval_vs_land;
    if (mission == FrontMission::advance) {
        std::int64_t own_after = sf.own_strength;
        std::int64_t foe_after = sf.enemy_strength;
        if (effective_enemy == 0 && eff_own >= 40) {
            out.p_cap = within_cap ? 0.90f : 0.15f;
            out.own_loss = 0.06f;
            out.foe_loss = 0.0f;
            own_after = (static_cast<std::int64_t>(sf.own_strength) * 94LL) / 100LL;
        } else if (effective_enemy == 0) {
            out.p_cap = 0.05f;
            out.own_loss = 0.02f;
            out.foe_loss = 0.0f;
        } else if (eff_own * 2 >= foe * 5) {
            out.p_cap = within_cap ? 0.90f : 0.15f;
            out.own_loss = 0.15f;
            out.foe_loss = 0.45f;
            own_after = (static_cast<std::int64_t>(sf.own_strength) * 85LL) / 100LL;
            foe_after = (static_cast<std::int64_t>(sf.enemy_strength) * 55LL) / 100LL;
        } else if (eff_own * 2 >= foe * 3) {
            out.p_cap = within_cap ? 0.45f : 0.10f;
            out.own_loss = 0.16f;
            out.foe_loss = 0.32f;
            own_after = (static_cast<std::int64_t>(sf.own_strength) * 84LL) / 100LL;
            foe_after = (static_cast<std::int64_t>(sf.enemy_strength) * 68LL) / 100LL;
        } else if (eff_own * 4 >= foe * 3) {
            out.p_cap = 0.12f;
            out.own_loss = 0.16f;
            out.foe_loss = 0.22f;
            own_after = (static_cast<std::int64_t>(sf.own_strength) * 84LL) / 100LL;
            foe_after = (static_cast<std::int64_t>(sf.enemy_strength) * 78LL) / 100LL;
        } else {
            out.p_cap = 0.05f;
            out.own_loss = 0.24f;
            out.foe_loss = 0.10f;
            own_after = (static_cast<std::int64_t>(sf.own_strength) * 76LL) / 100LL;
        }
        const bool held = (own_after * 5 >= foe_after * 2) || foe_after == 0 || !sf.city_threatened;
        out.p_hold = held ? 0.90f : 0.10f;
    } else if (mission == FrontMission::defend) {
        const std::int64_t base_city_def =
            sf.own_strength > 0 ? std::min<std::int64_t>(sf.own_strength / 2, sf.key_city_value / 3) : 0;
        const std::int64_t def_eff =
            static_cast<std::int64_t>(sf.own_strength) + sf.own_strength / 4 + base_city_def + sf.allied_strength / 3;
        const bool held = !sf.city_threatened || (def_eff * 5 >= static_cast<std::int64_t>(sf.enemy_strength) * 2);
        out.p_cap = 0.05f;
        out.p_hold = held ? 0.90f : 0.10f;
        out.own_loss = (sf.enemy_strength > 0 || sf.city_threatened) ? 0.08f : 0.02f;
        out.foe_loss = sf.enemy_strength > 0 ? 0.18f : 0.0f;
    } else {
        const bool held =
            !sf.city_threatened ||
            ((static_cast<std::int64_t>(sf.own_strength) + sf.allied_strength / 3) * 4 >= sf.enemy_strength);
        out.p_cap = 0.02f;
        out.p_hold = held ? 0.85f : 0.15f;
        out.own_loss = 0.05f;
        out.foe_loss = 0.05f;
    }
    return out;
}

} // namespace ew4::rules
