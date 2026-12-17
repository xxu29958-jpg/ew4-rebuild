#include "algorithms/graph.hpp"
#include "algorithms/random.hpp"
#include "rules/theater_belief_internal.hpp"
#include "rules/theater_sight_sources.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_tactics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ew4::rules {
using namespace belief_detail;

const char* enemy_posture_name(EnemyPosture posture) {
    switch (posture) {
    case EnemyPosture::massing_offense: return "massing_offense";
    case EnemyPosture::defensive_consolidation: return "defensive_consolidation";
    case EnemyPosture::amphibious_staging: return "amphibious_staging";
    case EnemyPosture::withdrawal: return "withdrawal";
    case EnemyPosture::dormant: return "dormant";
    case EnemyPosture::count: break;
    }
    return "dormant";
}

namespace {
template<class Sources>
std::vector<std::uint8_t> expand_sight(const HexGrid& grid, int count, Sources sources) {
    return algorithms::propagate_max<7>(count, sources, [&](int tile, auto visit) {
        for (int neighbor : grid.neighbors(tile)) visit(neighbor);
    });
}
} // namespace

std::vector<std::uint8_t> SightInput::expand() const {
    return expand_sight(grid, count, [&](auto seed) {
        for (const auto& item : sources) seed(item.tile, item.radius + 1);
    });
}

std::vector<std::uint8_t> compute_theater_visibility(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                     int country) {
    if (!board.countries.contains(country)) return std::vector<std::uint8_t>(board.tiles.size(), 0);
    return expand_sight(board.grid, static_cast<int>(board.tiles.size()), [&](auto seed) {
        visit_sight_sources(board, defs, country, [&](int tile, int radius) { seed(tile, radius + 1); });
    });
}

int epistemic_unobserved_site_threat(const CombatTileSnapshot& tile) {
    if (!tile.construction || tile.construction->type == 4) return 0;
    return 35 + 18 * std::max(1, tile.construction->level) + (tile.construction->capital_id >= 0 ? 45 : 0) +
           (tile.objective == 1 ? 25 : 0);
}

int unobserved_hostile_site_prior(const CombatSnapshot& board, int country, const CombatTileSnapshot& tile) {
    // Read ownership only for a public site, never for an open-sea marker.
    if (!tile.construction || !tile.country || !countries_hostile(board, country, *tile.country)) return 0;
    return epistemic_unobserved_site_threat(tile);
}

ObservationHashes belief_detail::observation_hashes(const CombatSnapshot& board, int country, int round,
                                                    std::span<const std::uint8_t> visible,
                                                    const std::map<std::uint64_t, TheaterContact>& contacts,
                                                    bool omit_ids) {
    std::uint64_t h = UINT64_C(0x243f6a8885a308d3);
    std::uint64_t sample = h;
    const auto mix = [&](std::uint64_t value) {
        h = algorithms::combine64(h, value);
        sample = algorithms::combine64(sample, value);
    };
    mix(static_cast<std::uint64_t>(country + 1));
    mix(static_cast<std::uint64_t>(round + 1));
    int max_cid = 0;
    for (const auto& [cid, nat] : board.countries) {
        (void)nat;
        if (cid > max_cid) max_cid = cid;
    }
    std::vector<std::uint8_t> hostile_lut(static_cast<std::size_t>(max_cid + 1), 0);
    for (const auto& [cid, nat] : board.countries) {
        (void)nat;
        if (cid >= 0 && countries_hostile(board, country, cid)) hostile_lut[static_cast<std::size_t>(cid)] = 1;
    }
    const int tile_count = static_cast<int>(board.tiles.size());
    std::uint64_t footprint = 0;
    for (int tile = 0; tile < tile_count; ++tile) {
        const bool seen = observed_tile(visible, tile);
        if (seen) footprint |= UINT64_C(1) << (tile % 64);
        if (tile % 64 == 63 || tile + 1 == tile_count) {
            mix(footprint);
            footprint = 0;
        }
        if (!seen) continue;
        const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
        if (!cell.unit || !cell.force_country()) continue;
        const int fc = *cell.force_country();
        if (fc == country || countries_allied(board, country, fc)) {
            // Allied sight still changes the footprint and contacts. Keep the
            // formation in the commit fingerprint without rerolling enemy
            // hypotheses just because a partner moved inside existing sight.
            const auto formation = (static_cast<std::uint64_t>(tile) << 32) |
                                   static_cast<std::uint64_t>(cell.unit->strength & 0xFFFF) |
                                   (static_cast<std::uint64_t>(cell.unit->movement & 0xFF) << 16);
            h = algorithms::combine64(h, formation);
            if (fc == country) sample = algorithms::combine64(sample, formation);
        }
        if (fc < 0 || static_cast<std::size_t>(fc) >= hostile_lut.size() || !hostile_lut[static_cast<std::size_t>(fc)]) {
            continue;
        }
        mix(UINT64_C(0x55AA55AA00000000) ^
            (static_cast<std::uint64_t>(tile) << 20) ^
            static_cast<std::uint64_t>(cell.unit->strength) ^
            (static_cast<std::uint64_t>(fc) << 48));
    }
    if (omit_ids) {
        std::vector<ContactObservation> observations;
        observations.reserve(contacts.size());
        for (const auto& entry : contacts) observations.push_back(contact_observation(entry.second));
        std::sort(observations.begin(), observations.end());
        for (const auto& observation : observations)
            for (int value : observation) mix(static_cast<std::uint32_t>(value));
        return {h, sample};
    }
    for (const auto& [cid, c] : contacts) {
        mix(cid);
        mix((static_cast<std::uint64_t>(c.owner & 0xFF) << 48) ^
            (static_cast<std::uint64_t>(c.last_tile & 0xFFFFF) << 24) ^
            (static_cast<std::uint64_t>(c.strength & 0xFFFF) << 8) ^
            static_cast<std::uint64_t>(c.seen_round & 0xFF));
    }
    return {h, sample};
}

std::uint64_t compute_info_set_hash(const CombatSnapshot& board, int country, int round,
                                    std::span<const std::uint8_t> visible,
                                    const std::map<std::uint64_t, TheaterContact>& contacts, bool omit_ids) {
    return observation_hashes(board, country, round, visible, contacts, omit_ids).info_set;
}

EpistemicTileView query_epistemic_tile(const CombatSnapshot& board,
                                       const CombatDefinitions& defs,
                                       int country,
                                       std::span<const std::uint8_t> visible,
                                       const TheaterBeliefState* belief,
                                       int tile,
                                       int current_round) {
    EpistemicTileView view{};
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return view;
    const auto& cell = board.tiles[static_cast<std::size_t>(tile)];

    if (is_tile_directly_visible(board, visible, tile)) {
        view.directly_visible = true;
        if (cell.force_country()) view.owner = *cell.force_country();
        if (cell.unit && cell.force_country() && countries_hostile(board, country, *cell.force_country())) {
            const auto& u = *cell.unit;
            const auto& army = defs.armies.at(u.definition_index);
            view.has_hostile_unit = true;
            view.strength = u.strength;
            view.effective_strength = ai_effective_strength(cell, defs);
            view.category = army.category;
            view.min_range = army.minimum_range;
            view.max_range = army.maximum_range;
            view.transported = u.transported;
            view.has_commander_objective = u.commander.has_value() && u.objective == 1;
            view.presence_prob_permille = 1000;
        }
        return view;
    }

    // STRICT FOG BOUNDARY: NEVER read `cell.unit` or `cell.guest_country` below this line!
    // Also never read `cell.country` on an unobserved open-sea tile without a port (hidden ship marker).
    if ((cell.terrain_id != 1 || cell.construction) && cell.country) {
        view.owner = *cell.country;
        view.unobserved_site_prior = unobserved_hostile_site_prior(board, country, cell);
    }

    if (belief != nullptr) {
        if (const auto it = belief->tile_beliefs.find(tile); it != belief->tile_beliefs.end()) {
            const auto& tb = it->second;
            view.presence_prob_permille = tb.presence_prob_permille;
            if (tb.presence_prob_permille >= 150 && tb.expected_strength > 0) {
                view.has_hostile_unit = true;
                if (tb.dominant_owner >= 0) view.owner = tb.dominant_owner;
                view.strength = tb.expected_strength;
                view.category = tb.dominant_category;
                view.effective_strength = estimate_effective_strength(defs, tb.expected_strength, tb.dominant_category, cell.terrain_id);
                const bool tb_has_range = tb.min_range >= 0 && tb.max_range >= tb.min_range;
                view.min_range = tb_has_range ? tb.min_range : default_min_range(tb.dominant_category);
                view.max_range = tb_has_range ? tb.max_range : default_max_range(tb.dominant_category);
                view.transported = tb.transported;
            }
        }
        return view;
    }

    // Lightweight fallback when no TheaterBeliefState was supplied: inspect `nation.observed_contacts` ONLY.
    if (const auto nat_it = board.countries.find(country); nat_it != board.countries.end()) {
        int total_str = 0;
        std::int64_t best_str = 0;
        int best_min_range = -1;
        int best_max_range = -1;
        for (const auto& [cid, last] : nat_it->second.observed_contacts) {
            (void)cid;
            if (last.last_tile != tile || !countries_hostile(board, country, last.owner)) continue;
            const int age = current_round > 0
                ? static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(current_round) - last.seen_round, 1, 4))
                : 1;
            const double est_d = static_cast<double>(last.strength) * gentle_age_decay(age);
            const std::int64_t est_wide = est_d >= static_cast<double>(std::numeric_limits<std::int64_t>::max())
                ? std::numeric_limits<std::int64_t>::max()
                : std::max<std::int64_t>(1, static_cast<std::int64_t>(std::llround(std::max(0.0, est_d))));
            const int est = static_cast<int>(std::min<std::int64_t>(std::numeric_limits<int>::max(), est_wide));
            total_str = sat_add_int(total_str, est);
            if (est_wide > best_str) {
                best_str = est_wide;
                view.owner = last.owner;
                if (last.category >= 0 && last.category <= 4) {
                    view.category = static_cast<ArmyCategory>(last.category);
                } else {
                    view.category = (cell.terrain_id == 1) ? ArmyCategory::navy : ArmyCategory::infantry;
                }
                view.transported = last.transported;
                const bool c_has_range = last.min_range >= 0 && last.max_range >= last.min_range;
                best_min_range = c_has_range ? static_cast<int>(last.min_range) : -1;
                best_max_range = c_has_range ? static_cast<int>(last.max_range) : -1;
            }
        }
        if (total_str > 0) {
            view.has_hostile_unit = true;
            view.strength = total_str;
            view.effective_strength = estimate_effective_strength(defs, total_str, view.category, cell.terrain_id);
            if (best_min_range >= 0 && best_max_range >= best_min_range) {
                view.min_range = best_min_range;
                view.max_range = best_max_range;
            } else {
                view.min_range = default_min_range(view.category);
                view.max_range = default_max_range(view.category);
            }
            view.presence_prob_permille = 500;
        }
    }
    return view;
}

int compute_scout_recon_delta(const CombatSnapshot& board,
                              std::span<const std::uint8_t> visible,
                              const TheaterBeliefState& belief,
                              int source,
                              int landing,
                              int sight_radius) {
    if (!board.city_industry || belief.recon_block_potential.empty() ||
        belief.recon_blocks_w <= 0 || belief.recon_blocks_h <= 0 ||
        landing < 0 || landing == source || sight_radius <= 0) {
        return 0;
    }
    const int w = board.grid.width;
    const int h = board.grid.height;
    const int lx = landing % w;
    const int ly = landing / w;
    const int r = std::min(sight_radius, 6);

    int accum = 0;
    // Compact stride-2 sample over the landing's sight disc (~18-25 checks = O(1)).
    for (int dy = -r; dy <= r; dy += 2) {
        const int row = ly + dy;
        if (row < 0 || row >= h) continue;
        for (int dx = -r; dx <= r; dx += 2) {
            int col = lx + dx;
            if (board.grid.wrap_east_west) col = ((col % w) + w) % w;
            if (col < 0 || col >= w) continue;
            const int tid = row * w + col;
            if (!board.tiles[static_cast<std::size_t>(tid)].active) continue;
            if (board.grid.distance(landing, tid) > r) continue;
            if (is_tile_directly_visible(board, visible, tid)) continue;
            const int bx = col / 4;
            const int by = row / 4;
            const int pot = belief.recon_block_potential[static_cast<std::size_t>(by * belief.recon_blocks_w + bx)];
            if (pot > 0) accum += pot;
        }
    }
    // Scale down into bounded [0, 18] exploration gain so combat/relief/defense always dominate.
    if (accum <= 0) return 0;
    return std::clamp((accum + 7) / 8, 1, 18);
}

} // namespace ew4::rules
