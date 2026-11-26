#include "rules/theater_belief.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_tactics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <tuple>
#include <unordered_set>

namespace ew4::rules {
namespace {

inline constexpr std::array<std::int16_t, 101> kBinaryEntropyMilli{
    0,    81,   141,  194,  242,  286,  327,  366,  402,  436,
    469,  500,  529,  557,  584,  610,  634,  658,  680,  701,
    722,  741,  760,  778,  795,  811,  827,  841,  855,  869,
    881,  893,  904,  915,  925,  934,  943,  951,  958,  965,
    971,  977,  981,  986,  990,  993,  995,  997,  999,  1000,
    1000, 1000, 999,  997,  995,  993,  990,  986,  981,  977,
    971,  965,  958,  951,  943,  934,  925,  915,  904,  893,
    881,  869,  855,  841,  827,  811,  795,  778,  760,  741,
    722,  701,  680,  658,  634,  610,  584,  557,  529,  500,
    469,  436,  402,  366,  327,  286,  242,  194,  141,  81,   0
};

int binary_entropy_milli(int prob_permille) {
    const int idx = std::clamp((prob_permille + 5) / 10, 0, 100);
    return kBinaryEntropyMilli[static_cast<std::size_t>(idx)];
}

std::uint64_t splitmix64_mix(std::uint64_t& state, std::uint64_t x) {
    state ^= x + UINT64_C(0x9e3779b97f4a7c15) + (state << 6) + (state >> 2);
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

int isqrt_u64(std::uint64_t n) {
    if (n == 0) return 0;
    const double r = std::sqrt(static_cast<double>(n));
    if (r >= static_cast<double>(std::numeric_limits<int>::max())) return std::numeric_limits<int>::max();
    return static_cast<int>(std::llround(r));
}

int default_min_range(ArmyCategory cat) {
    (void)cat;
    return 1;
}

int default_max_range(ArmyCategory cat) {
    switch (cat) {
    case ArmyCategory::artillery:
    case ArmyCategory::navy:
    case ArmyCategory::fort:
        return 2;
    case ArmyCategory::infantry:
    case ArmyCategory::cavalry:
        return 1;
    }
    return 1;
}

int estimate_effective_strength(const CombatDefinitions& defs, int strength, ArmyCategory cat, int terrain_id) {
    if (strength <= 0) return 0;
    if (cat == ArmyCategory::navy) return static_cast<int>(static_cast<double>(strength) * 0.5);
    if (const auto it = defs.terrain_type_by_id.find(terrain_id);
        it != defs.terrain_type_by_id.end() && it->second == 1) {
        return static_cast<int>(static_cast<double>(strength) * 0.6);
    }
    return strength;
}

bool is_coastal_land(const CombatSnapshot& board, int tile) {
    const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
    if (!cell.active || cell.terrain_id == 1) return false;
    for (int nb : board.grid.neighbors(tile)) {
        if (nb >= 0 && board.tiles[static_cast<std::size_t>(nb)].active &&
            board.tiles[static_cast<std::size_t>(nb)].terrain_id == 1) {
            return true;
        }
    }
    return false;
}

double gentle_age_decay(int age) {
    double factor = 1.0;
    for (int i = 0; i < age; ++i) factor *= 0.92;
    return factor;
}

bool observed_tile(std::span<const std::uint8_t> visible, int tile) {
    return tile >= 0 && static_cast<size_t>(tile) < visible.size() && visible[tile] != 0;
}

struct FrontierObservation {
    int territory = 0;
    int inspected = 0;
    int cities = 0;
    int ports = 0;
    int unseen_anchor = -1;
    std::vector<int> unseen_sites{};
    double seen = 0;
    double fortified = 0;
    double maritime = 0;
    double retreating = 0;
    double advancing = 0;
    double remembered = 0;
    bool contested = false;
};

using FrontierEvidence = std::map<int, std::map<int, FrontierObservation>>;

// The v26 save holds sector marginals. Project them onto the current country's fronts
// before the persistence transition; sector IDs can be shared by several hostile powers.
NationalStrategyBelief infer_strategy(int owner, const std::map<int, FrontierObservation>& evidence,
                                      const CombatCountrySnapshot& observer) {
    NationalStrategyBelief result;
    result.owner = owner;
    std::vector<std::pair<int, double>> ranked;
    int cities = 0;
    double seen = 0, remembered = 0;
    for (const auto& [sector, o] : evidence) {
        if (o.contested) {
            const double stakes = o.cities * 2.0 + std::min(4.0, (o.seen + o.remembered) / 120.0)
                                  + std::min(1.0, o.territory / 10.0);
            ranked.emplace_back(sector, stakes);
        }
        cities += o.cities;
        seen += o.seen;
        remembered += o.remembered;
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    for (size_t i = 0; i < std::min<size_t>(3, ranked.size()); ++i)
        result.hypotheses.push_back({NationalStrategy::main_push, ranked[i].first});
    for (auto strategy : {NationalStrategy::defensive_consolidation, NationalStrategy::maritime_projection,
                          NationalStrategy::general_redeployment})
        result.hypotheses.push_back({strategy});
    const double mobile_budget = std::max(0.0, cities * 42.0 - seen * 0.12 - remembered * 0.25);
    std::array<double, 6> log_weights{};
    for (size_t h = 0; h < result.hypotheses.size(); ++h) {
        const auto [strategy, push, unused] = result.hypotheses[h];
        double prior = 0, total_weight = 0;
        for (const auto& [sector, o] : evidence) {
            auto& front = result.fronts[sector];
            front.sector = sector;
            front.unseen_anchor = o.unseen_anchor;
            if (h == 0) front.unseen_sites = o.unseen_sites;
            const int local = strategy == NationalStrategy::main_push ? (sector == push ? 0 : 4)
                             : static_cast<int>(strategy);
            const auto saved = observer.sector_posture_prior.find(sector);
            prior += saved == observer.sector_posture_prior.end() ? 0.2 : saved->second[local] / 1000.0;
            double weight = 1.0;
            if (strategy == NationalStrategy::main_push) weight = sector == push ? 6.0 : 0.65;
            if (strategy == NationalStrategy::defensive_consolidation) weight += std::min(3, o.cities);
            if (strategy == NationalStrategy::maritime_projection) weight += 4 * o.ports;
            front.allocation[h] = weight;
            total_weight += weight;
        }
        log_weights[h] = std::log(0.05 + 0.75 * prior / static_cast<double>(evidence.size()));
        for (const auto& [sector, o] : evidence) {
            auto& f = result.fronts.at(sector);
            const double share = f.allocation[h] /= total_weight;
            const double coverage = o.territory ? static_cast<double>(o.inspected) / o.territory : 0.0;
            f.hidden_strength[h] = mobile_budget * share * (1.0 - coverage);
            // Poisson sightings under a thinned national force process. A swept empty front
            // contributes exp(-rate * coverage); an unsurveyed empty front contributes one.
            const double rate = 0.20 + (3.0 + std::min(6, cities)) * share;
            log_weights[h] += std::min(8.0, o.seen / 100.0) * std::log(rate) - rate * coverage;
            // Categorical likelihoods for identified formations' posture and last-sighting velocity.
            for (const auto& [mass, matches] : {std::pair{o.fortified, strategy == NationalStrategy::defensive_consolidation},
                    {o.maritime, strategy == NationalStrategy::maritime_projection},
                    {o.retreating, strategy == NationalStrategy::general_redeployment},
                    {o.advancing, sector == push}})
                log_weights[h] += std::min(3.0, mass / 140.0) * std::log(matches ? 0.65 : 0.25);
        }
    }
    const size_t n = result.hypotheses.size();
    const double peak = *std::max_element(log_weights.begin(), log_weights.begin() + n);
    double norm = 0;
    for (size_t i = 0; i < n; ++i) norm += (log_weights[i] = std::exp(log_weights[i] - peak));
    for (size_t i = 0; i < n; ++i) {
        result.hypotheses[i].probability = log_weights[i] / norm;
        for (auto& [sector, f] : result.fronts) f.marginal_allocation += result.hypotheses[i].probability * f.allocation[i];
    }
    return result;
}

} // namespace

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

std::vector<std::uint8_t> compute_theater_visibility(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                     int country) {
    std::vector<std::uint8_t> sight(board.tiles.size(), 0);
    if (!board.countries.contains(country)) return sight;
    std::array<std::vector<int>, 8> bands;
    for (const auto& [id, nation] : board.countries) {
        (void)nation;
        if (id != country && !countries_allied(board, country, id)) continue;
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
            int radius = cell.country == id && cell.construction && cell.construction->type != 4
                             ? (id == country ? 4 : 3)
                             : 0;
            if (cell.unit && cell.force_country() == id) {
                const auto category = defs.armies.at(cell.unit->definition_index).category;
                const bool scout = category == ArmyCategory::cavalry || category == ArmyCategory::navy;
                radius = std::max(radius, scout ? (id == country ? 6 : 5) : 4);
            }
            sight[static_cast<std::size_t>(tile)] =
                std::max(sight[static_cast<std::size_t>(tile)], static_cast<std::uint8_t>(radius + 1));
            if (radius > 0) bands[static_cast<std::size_t>(radius + 1)].push_back(tile);
        }
    }
    for (int band = 7; band > 1; --band) {
        for (int tile : bands[static_cast<std::size_t>(band)]) {
            for (int neighbor : board.grid.neighbors(tile)) {
                if (neighbor < 0 || sight[static_cast<std::size_t>(neighbor)] >= band - 1) continue;
                sight[static_cast<std::size_t>(neighbor)] = static_cast<std::uint8_t>(band - 1);
                bands[static_cast<std::size_t>(band - 1)].push_back(neighbor);
            }
        }
    }
    return sight;
}

int epistemic_unobserved_site_threat(const CombatTileSnapshot& tile) {
    if (!tile.construction || tile.construction->type == 4) return 0;
    return 35 + 18 * std::max(1, tile.construction->level) + (tile.construction->capital_id >= 0 ? 45 : 0) +
           (tile.objective == 1 ? 25 : 0);
}

std::uint64_t compute_info_set_hash(const CombatSnapshot& board, int country, int round,
                                    std::span<const std::uint8_t> visible,
                                    const std::map<std::uint64_t, TheaterContact>& contacts) {
    std::uint64_t h = UINT64_C(0x243f6a8885a308d3);
    splitmix64_mix(h, static_cast<std::uint64_t>(country + 1));
    splitmix64_mix(h, static_cast<std::uint64_t>(round + 1));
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
            splitmix64_mix(h, footprint);
            footprint = 0;
        }
        if (!seen) continue;
        const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
        if (!cell.unit || !cell.force_country()) continue;
        const int fc = *cell.force_country();
        if (fc == country || countries_allied(board, country, fc)) {
            splitmix64_mix(h, (static_cast<std::uint64_t>(tile) << 32) |
                              static_cast<std::uint64_t>(cell.unit->strength & 0xFFFF) |
                              (static_cast<std::uint64_t>(cell.unit->movement & 0xFF) << 16));
        }
        if (fc < 0 || static_cast<std::size_t>(fc) >= hostile_lut.size() || !hostile_lut[static_cast<std::size_t>(fc)]) {
            continue;
        }
        splitmix64_mix(h, UINT64_C(0x55AA55AA00000000) ^
                              (static_cast<std::uint64_t>(tile) << 20) ^
                              static_cast<std::uint64_t>(cell.unit->strength) ^
                              (static_cast<std::uint64_t>(fc) << 48));
    }
    for (const auto& [cid, c] : contacts) {
        splitmix64_mix(h, cid);
        splitmix64_mix(h, (static_cast<std::uint64_t>(c.owner & 0xFF) << 48) ^
                              (static_cast<std::uint64_t>(c.last_tile & 0xFFFFF) << 24) ^
                              (static_cast<std::uint64_t>(c.strength & 0xFFFF) << 8) ^
                              static_cast<std::uint64_t>(c.seen_round & 0xFF));
    }
    return h;
}

TheaterBeliefState build_theater_belief_state(const CombatSnapshot& board,
                                              const CombatDefinitions& defs,
                                              const BattleRulesContext& battle,
                                              int country,
                                              std::span<const std::uint8_t> visible) {
    TheaterBeliefState out;
    out.country = country;
    out.round = battle.round;
    if (!board.countries.contains(country) || board.tiles.empty()) return out;

    const auto& nation = board.countries.at(country);
    const int tile_count = static_cast<int>(board.tiles.size());
    const int sector_count = static_cast<int>(battle.command_centers.size());
    const bool use_dbn = !defs.ai_ablation.dbn_disabled(country);
    const bool theater_dip = uses_theater_diplomacy(board);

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
    auto is_hostile = [&](int cid) -> bool {
        return cid >= 0 && static_cast<std::size_t>(cid) < hostile_lut.size() &&
               hostile_lut[static_cast<std::size_t>(cid)] != 0;
    };

    out.sector_beliefs.resize(static_cast<std::size_t>(sector_count));
    for (int s = 0; s < sector_count; ++s) {
        out.sector_beliefs[static_cast<std::size_t>(s)].sector = s;
    }

    // Collect friendly anchor tiles (own cities & own units) strictly from own public/allied state.
    std::vector<int> own_key_cities;
    std::vector<int> own_units_or_cities;
    std::vector<std::vector<int>> own_anchors_by_sector(static_cast<std::size_t>(sector_count));
    for (int tile : nation.territory_order) {
        const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
        if (cell.construction && cell.construction->type != 4) {
            own_key_cities.push_back(tile);
            own_units_or_cities.push_back(tile);
            const int s = site_sector(board, tile);
            if (s >= 0 && s < sector_count) own_anchors_by_sector[static_cast<std::size_t>(s)].push_back(tile);
        }
    }
    auto remember_own_unit = [&](int tile) {
        if (!observed_tile(visible, tile)) return;
        const auto& cell = board.tiles[tile];
        if (!cell.unit || cell.force_country() != country) return;
        own_units_or_cities.push_back(tile);
        const int sec = site_sector(board, tile);
        if (sec >= 0 && sec < sector_count) own_anchors_by_sector[sec].push_back(tile);
    };
    for (int tile : nation.territory_order) remember_own_unit(tile);
    for (int tile : board.guest_tiles) remember_own_unit(tile);

    // -------------------------------------------------------------------------
    // Stage 1: Direct Sighting Refresh & Contact Hygiene (Zero Hidden Reads)
    // -------------------------------------------------------------------------
    out.updated_contacts = nation.observed_contacts;
    std::unordered_set<std::uint64_t> directly_seen_ids;

    struct SectorObsAccum {
        int active_tiles = 0;
        int visible_tiles = 0;
        bool has_own_presence = false;
        bool has_friendly_land = false;
        bool has_hostile_port = false;
        bool has_hostile_settlement = false;
        double visible_enemy_str = 0.0;
        double contact_enemy_str = 0.0;
        double fwd_str = 0.0;
        double entrench_str = 0.0;
        double amphib_str = 0.0;
        double resight_total = 0.0;
        double retreat_str = 0.0;
        double growth_delta = 0.0;
        double growth_denom = 0.0;
    };
    std::vector<SectorObsAccum> obs(static_cast<std::size_t>(sector_count));
    std::vector<int> unobserved_site_tiles;
    FrontierEvidence evidence;

    for (int tile = 0; tile < tile_count; ++tile) {
        const auto& cell = board.tiles[static_cast<std::size_t>(tile)];
        if (!cell.active) continue;
        const int sec = site_sector(board, tile);
        const bool vis = observed_tile(visible, tile);
        if (sec >= 0 && sec < sector_count) {
            auto& acc = obs[static_cast<std::size_t>(sec)];
            if (use_dbn && (cell.terrain_id != 1 || cell.construction) && cell.country && is_hostile(*cell.country)) {
                auto& frontier = evidence[*cell.country][sec];
                ++frontier.territory;
                frontier.inspected += vis;
                if (cell.construction && cell.construction->type != 4) {
                    ++frontier.cities;
                    if (!vis) frontier.unseen_sites.push_back(tile);
                    frontier.ports += cell.construction->type == 3;
                }
                if (!vis && frontier.unseen_anchor < 0) frontier.unseen_anchor = tile;
            }
            ++acc.active_tiles;
            if (vis) ++acc.visible_tiles;
            if (cell.terrain_id != 1 && cell.country == country) acc.has_friendly_land = true;
            if ((cell.construction && cell.country == country) || (vis && cell.unit && cell.force_country() == country)) {
                acc.has_own_presence = true;
            }
            if (cell.construction && cell.construction->type != 4 && cell.country && is_hostile(*cell.country)) {
                acc.has_hostile_settlement = true;
                if (cell.construction->type == 3) acc.has_hostile_port = true;
            }
        }
        if (!vis) {
            if (cell.construction && cell.construction->type != 4 && cell.country && is_hostile(*cell.country)) {
                unobserved_site_tiles.push_back(tile);
            }
            continue;
        }
        // Strictly visible tile: safe to inspect live unit & force_country().
        if (!cell.unit || !cell.force_country()) continue;
        const int owner = *cell.force_country();
        if (!is_hostile(owner)) continue;

        const auto& u = *cell.unit;
        const auto& army = defs.armies.at(u.definition_index);
        const auto cat = army.category;
        const std::int8_t mov = static_cast<std::int8_t>(std::clamp(army.movement, 0, 32));

        int prev_tile = -1;
        int prev_strength = 0;
        int prev_seen_round = 0;
        if (u.identity != 0) {
            directly_seen_ids.insert(u.identity);
            if (const auto old_it = nation.observed_contacts.find(u.identity);
                old_it != nation.observed_contacts.end()) {
                const auto& old = old_it->second;
                if (old.last_tile != tile || old.seen_round < battle.round) {
                    prev_tile = old.last_tile;
                    prev_strength = old.strength;
                    prev_seen_round = old.seen_round;
                } else {
                    prev_tile = old.prev_tile;
                    prev_strength = old.prev_strength;
                    prev_seen_round = old.prev_seen_round;
                }
            }
            TheaterContact rec{};
            rec.owner = owner;
            rec.last_tile = tile;
            rec.strength = u.strength;
            rec.seen_round = battle.round;
            rec.category = static_cast<std::int8_t>(cat);
            rec.movement = mov;
            rec.transported = u.transported;
            rec.prev_tile = prev_tile;
            rec.prev_strength = prev_strength;
            rec.prev_seen_round = prev_seen_round;
            rec.min_range = std::max(0, army.minimum_range);
            rec.max_range = std::max(rec.min_range, army.maximum_range);
            out.updated_contacts[u.identity] = rec;
        }

        if (sec >= 0 && sec < sector_count) {
            auto& acc = obs[static_cast<std::size_t>(sec)];
            const double s_hp = static_cast<double>(std::max(1, u.strength));
            acc.visible_enemy_str += s_hp;

            // Distance to nearest friendly settlement anchor (fallback to own units if nation has no settlements).
            int min_own_dist = 999;
            const auto& anchors = !own_key_cities.empty() ? own_key_cities : own_units_or_cities;
            for (int a : anchors) {
                min_own_dist = std::min(min_own_dist, board.grid.distance(tile, a));
            }
            if (use_dbn) {
                auto& front = evidence[owner][sec];
                front.seen += s_hp;
                if (cat == ArmyCategory::fort || cell.installation) front.fortified += s_hp;
                if (cat == ArmyCategory::navy || u.transported) front.maritime += s_hp;
                if (prev_tile >= 0 && prev_tile != tile) {
                    int prev_dist = 999;
                    for (int anchor : anchors) prev_dist = std::min(prev_dist, board.grid.distance(prev_tile, anchor));
                    if (prev_dist > min_own_dist) front.advancing += s_hp;
                    if (prev_dist < min_own_dist) front.retreating += s_hp;
                }
            }
            if (min_own_dist <= 4 && cat != ArmyCategory::fort) acc.fwd_str += s_hp;
            if (cat == ArmyCategory::fort || cell.installation.has_value() ||
                (cell.construction && cell.construction->type != 4 && cell.construction->type != 3)) {
                acc.entrench_str += s_hp;
            }
            if (u.transported ||
                (cell.construction && cell.construction->type == 3) ||
                (cat == ArmyCategory::navy && min_own_dist <= 6)) {
                acc.amphib_str += s_hp;
            }
            if (prev_tile >= 0 && prev_strength > 0) {
                acc.resight_total += s_hp;
                int prev_own_dist = 999;
                for (int a : anchors) {
                    prev_own_dist = std::min(prev_own_dist, board.grid.distance(prev_tile, a));
                }
                const bool moved_away = min_own_dist > prev_own_dist;
                const bool heavy_attrition =
                    static_cast<std::int64_t>(u.strength) * 4 <= static_cast<std::int64_t>(prev_strength) * 3 &&
                    min_own_dist >= prev_own_dist;
                if (moved_away || heavy_attrition) acc.retreat_str += s_hp;
                acc.growth_delta += static_cast<double>(u.strength) - static_cast<double>(prev_strength);
                acc.growth_denom += static_cast<double>(u.strength) + static_cast<double>(prev_strength);
            } else {
                acc.growth_delta += s_hp * 0.35;
                acc.growth_denom += s_hp;
            }
        }
    }

    // Purge expired or non-hostile contacts.
    constexpr int kMemoryRounds = 4;
    std::erase_if(out.updated_contacts, [&](const auto& kv) {
        const auto& c = kv.second;
        if (c.last_tile < 0 || c.last_tile >= tile_count || c.strength <= 0) return true;
        if (!countries_hostile(board, country, c.owner)) return true;
        if (battle.round - c.seen_round > kMemoryRounds) return true;
        return false;
    });

    // Collect vanished contacts (not re-observed directly on this tick).
    struct VanishedCandidate {
        std::uint64_t id = 0;
        TheaterContact contact{};
        int age = 1;
        int priority = 0;
    };
    std::vector<VanishedCandidate> vanished;
    vanished.reserve(out.updated_contacts.size());
    for (const auto& [cid, c] : out.updated_contacts) {
        if (directly_seen_ids.contains(cid)) continue;
        const int age = std::clamp(battle.round - c.seen_round, 1, kMemoryRounds);
        vanished.push_back({cid, c, age, c.strength / (1 + age)});
    }
    std::sort(vanished.begin(), vanished.end(), [](const VanishedCandidate& a, const VanishedCandidate& b) {
        return std::tie(b.priority, a.id) < std::tie(a.priority, b.id);
    });
    if (vanished.size() > 48) {
        for (std::size_t i = 48; i < vanished.size(); ++i) {
            out.updated_contacts.erase(vanished[i].id);
        }
        vanished.resize(48);
    }

    // Feed remembered contacts into Stage 2 sector observation features (strictly from contact memory, never live board!).
    for (const auto& vc : vanished) {
        const int sec = site_sector(board, vc.contact.last_tile);
        if (sec < 0 || sec >= sector_count) continue;
        auto& acc = obs[static_cast<std::size_t>(sec)];
        const double w = static_cast<double>(vc.contact.strength) * gentle_age_decay(vc.age);
        acc.contact_enemy_str += w;
        if (use_dbn) evidence[vc.contact.owner][sec].remembered += w;
        const auto& anchors = !own_key_cities.empty() ? own_key_cities : own_units_or_cities;
        int min_own_dist = 999;
        for (int a : anchors) min_own_dist = std::min(min_own_dist, board.grid.distance(vc.contact.last_tile, a));
        if (min_own_dist <= 4 && vc.contact.category != static_cast<std::int8_t>(ArmyCategory::fort)) {
            acc.fwd_str += w * 0.8;
        }
        const auto& lt = board.tiles[static_cast<std::size_t>(vc.contact.last_tile)];
        if (vc.contact.transported ||
            vc.contact.category == static_cast<std::int8_t>(ArmyCategory::navy) ||
            (lt.construction && lt.construction->type == 3)) {
            acc.amphib_str += w * 0.8;
        }
        if (vc.contact.prev_tile >= 0 && vc.contact.prev_strength > 0) {
            acc.resight_total += w;
            int prev_dist = 999;
            for (int a : anchors) prev_dist = std::min(prev_dist, board.grid.distance(vc.contact.prev_tile, a));
            if (min_own_dist > prev_dist ||
                (static_cast<std::int64_t>(vc.contact.strength) * 4 <=
                     static_cast<std::int64_t>(vc.contact.prev_strength) * 3 &&
                 min_own_dist >= prev_dist)) {
                acc.retreat_str += w;
            }
        }
    }

    // -------------------------------------------------------------------------
    // Stage 2: 5-State Sector Strategic Posture DBN P(Intent_s | O_{1:t})
    // -------------------------------------------------------------------------
    std::vector<std::array<double, 5>> national_postures(sector_count);
    std::vector<double> national_variance(sector_count);
    for (auto& [owner, fronts] : evidence) {
        for (auto& [sector, front] : fronts) {
            front.contested = obs[sector].has_friendly_land || obs[sector].has_own_presence || front.seen > 0 || front.remembered > 0 ||
                              front.inspected > 0;
        }
        auto national = infer_strategy(owner, fronts, nation);
        for (const auto& [sec, f] : national.fronts) {
            double mean = 0, second = 0;
            for (size_t h = 0; h < national.hypotheses.size(); ++h) {
                const auto& hypothesis = national.hypotheses[h];
                const int posture = hypothesis.strategy == NationalStrategy::main_push ?
                    (hypothesis.push_sector == sec ? 0 : 4) : static_cast<int>(hypothesis.strategy);
                national_postures[sec][posture] += hypothesis.probability;
                mean += hypothesis.probability * f.hidden_strength[h];
                second += hypothesis.probability * f.hidden_strength[h] * f.hidden_strength[h];
            }
            auto& sector = out.sector_beliefs[sec];
            sector.untracked_mobile_strength += static_cast<int>(std::lround(mean));
            sector.expected_hidden_strength = sector.untracked_mobile_strength;
            national_variance[sec] += std::max(0.0, second - mean * mean);
        }
        out.hostile_strategies.emplace(owner, std::move(national));
    }

    static constexpr std::array<std::array<double, 5>, 5> kPostureTransition{{
        {0.70, 0.14, 0.06, 0.08, 0.02}, // MassingOffense
        {0.14, 0.70, 0.05, 0.06, 0.05}, // DefensiveConsolidation
        {0.16, 0.10, 0.66, 0.05, 0.03}, // AmphibiousStaging
        {0.06, 0.22, 0.04, 0.60, 0.08}, // Withdrawal
        {0.10, 0.14, 0.06, 0.02, 0.68}, // Dormant
    }};
    static constexpr double kLog2Of5 = 2.321928094887362;

    for (int s = 0; s < sector_count; ++s) {
        auto& sb = out.sector_beliefs[static_cast<std::size_t>(s)];
        const auto& acc = obs[static_cast<std::size_t>(s)];
        if (!use_dbn) {
            sb.posture.prob_permille = {200, 200, 100, 100, 400};
            sb.posture.map_posture = EnemyPosture::dormant;
            sb.posture.entropy_milli = 900;
            continue;
        }

        std::array<double, 5> pred{0.20, 0.20, 0.18, 0.17, 0.25};
        if (const auto prior_it = nation.sector_posture_prior.find(s);
            prior_it != nation.sector_posture_prior.end()) {
            pred.fill(0.0);
            for (int prev_k = 0; prev_k < 5; ++prev_k) {
                const double p_prev = static_cast<double>(prior_it->second[static_cast<std::size_t>(prev_k)]) / 1000.0;
                for (int next_k = 0; next_k < 5; ++next_k) {
                    pred[static_cast<std::size_t>(next_k)] +=
                        p_prev * kPostureTransition[static_cast<std::size_t>(prev_k)][static_cast<std::size_t>(next_k)];
                }
            }
        } else if (acc.has_hostile_port) {
            pred = {0.19, 0.19, 0.24, 0.15, 0.23};
        } else if (!acc.has_hostile_settlement && !acc.has_own_presence) {
            pred = {0.14, 0.16, 0.10, 0.10, 0.50};
        }

        const double total_enemy = acc.visible_enemy_str + acc.contact_enemy_str;
        const double phi_fwd = total_enemy > 1e-6 ? std::clamp(acc.fwd_str / total_enemy, 0.0, 1.0) : 0.0;
        const double phi_entrench =
            acc.visible_enemy_str > 1e-6 ? std::clamp(acc.entrench_str / acc.visible_enemy_str, 0.0, 1.0) : 0.0;
        const double phi_amphib = total_enemy > 1e-6 ? std::clamp(acc.amphib_str / total_enemy, 0.0, 1.0) : 0.0;
        const double phi_retreat =
            acc.resight_total > 1e-6 ? std::clamp(acc.retreat_str / acc.resight_total, 0.0, 1.0) : 0.0;
        const double recon_cov =
            acc.active_tiles > 0 ? static_cast<double>(acc.visible_tiles) / static_cast<double>(acc.active_tiles) : 0.0;
        const double phi_quiet =
            (total_enemy <= 1e-6 && (recon_cov >= 0.25 || acc.has_own_presence)) ? 1.0 : 0.0;
        const double phi_growth =
            acc.growth_denom > 1e-6
                ? std::clamp(acc.growth_delta / std::max(100.0, acc.growth_denom), -1.0, 1.0)
                : 0.0;

        auto safe_log = [](double p) { return std::log(std::max(1e-4, p)); };
        std::array<double, 5> log_post{};
        log_post[0] = safe_log(pred[0]) + 1.6 * phi_fwd + 0.9 * std::max(0.0, phi_growth) - 0.8 * phi_entrench -
                      1.2 * phi_quiet;
        log_post[1] = safe_log(pred[1]) + 1.5 * phi_entrench + 0.5 * (1.0 - phi_fwd) - 0.9 * phi_quiet;
        log_post[2] = safe_log(pred[2]) + 2.2 * phi_amphib - 1.0 * phi_quiet;
        log_post[3] = safe_log(pred[3]) + 1.8 * phi_retreat + 0.7 * std::max(0.0, -phi_growth) - 1.0 * phi_fwd;
        log_post[4] = safe_log(pred[4]) + 1.8 * phi_quiet - 1.5 * phi_fwd - 1.2 * phi_amphib;

        double national_sum = 0;
        for (double p : national_postures[s]) national_sum += p;
        if (national_sum > 0) {
            for (size_t k = 0; k < log_post.size(); ++k)
                log_post[k] += std::log(0.8 + national_postures[s][k] / national_sum);
        }
        const double max_lp = *std::max_element(log_post.begin(), log_post.end());
        std::array<double, 5> probs{};
        double sum_p = 0.0;
        for (int k = 0; k < 5; ++k) {
            probs[static_cast<std::size_t>(k)] = std::exp(log_post[static_cast<std::size_t>(k)] - max_lp);
            sum_p += probs[static_cast<std::size_t>(k)];
        }
        int sum_pm = 0;
        int argmax = 0;
        double h_bits = 0.0;
        for (int k = 0; k < 5; ++k) {
            const double p = probs[static_cast<std::size_t>(k)] / std::max(1e-12, sum_p);
            const int pm = static_cast<int>(std::lround(p * 1000.0));
            sb.posture.prob_permille[static_cast<std::size_t>(k)] = pm;
            sum_pm += pm;
            if (pm > sb.posture.prob_permille[static_cast<std::size_t>(argmax)]) argmax = k;
            if (p > 1e-9) h_bits -= p * std::log2(p);
        }
        sb.posture.prob_permille[static_cast<std::size_t>(argmax)] += (1000 - sum_pm);
        sb.posture.map_posture = static_cast<EnemyPosture>(argmax);
        sb.posture.entropy_milli = std::clamp(static_cast<int>(std::lround((h_bits / kLog2Of5) * 1000.0)), 0, 1000);

        std::array<std::int16_t, 5> persisted{};
        for (int k = 0; k < 5; ++k) {
            persisted[static_cast<std::size_t>(k)] =
                static_cast<std::int16_t>(std::clamp(sb.posture.prob_permille[static_cast<std::size_t>(k)], 0, 1000));
        }
        out.updated_sector_posture_priors[s] = persisted;
    }

    // -------------------------------------------------------------------------
    // Stage 3: Contact Forward Propagation + Negative-Observation Bayes Update
    // -------------------------------------------------------------------------
    const int inf_step_cost = [&]() {
        const auto it = defs.terrain_movement.find(0);
        return (it != defs.terrain_movement.end() && it->second > 0) ? it->second : 2;
    }();
    thread_local std::vector<std::uint32_t> stamp;
    thread_local std::vector<int> best_cost;
    thread_local std::uint32_t cur_stamp = 0;
    if (stamp.size() < static_cast<std::size_t>(tile_count)) {
        stamp.assign(static_cast<std::size_t>(tile_count), 0);
        best_cost.resize(static_cast<std::size_t>(tile_count), 0);
        cur_stamp = 0;
    }

    // Precompute O(1) same-sector distance<=3 mask around own anchors for Stage 3 offensive posture weighting.
    thread_local std::vector<std::uint32_t> near_own_stamp;
    thread_local std::uint32_t cur_near_stamp = 0;
    if (use_dbn && !vanished.empty()) {
        if (near_own_stamp.size() < static_cast<std::size_t>(tile_count)) {
            near_own_stamp.assign(static_cast<std::size_t>(tile_count), 0);
            cur_near_stamp = 0;
        }
        if (++cur_near_stamp == 0) {
            std::fill(near_own_stamp.begin(), near_own_stamp.end(), 0);
            cur_near_stamp = 1;
        }
        std::vector<std::pair<int, int>> ring_q;
        ring_q.reserve(256);
        for (int s = 0; s < sector_count; ++s) {
            ring_q.clear();
            for (int oc : own_anchors_by_sector[static_cast<std::size_t>(s)]) {
                if (oc < 0 || oc >= tile_count) continue;
                if (near_own_stamp[static_cast<std::size_t>(oc)] == cur_near_stamp) continue;
                near_own_stamp[static_cast<std::size_t>(oc)] = cur_near_stamp;
                ring_q.emplace_back(oc, 0);
            }
            for (std::size_t head = 0; head < ring_q.size(); ++head) {
                const auto [t, d] = ring_q[head];
                if (d >= 3) continue;
                for (int nb : board.grid.neighbors(t)) {
                    if (nb < 0 || site_sector(board, nb) != s) continue;
                    if (near_own_stamp[static_cast<std::size_t>(nb)] == cur_near_stamp) continue;
                    near_own_stamp[static_cast<std::size_t>(nb)] = cur_near_stamp;
                    ring_q.emplace_back(nb, d + 1);
                }
            }
        }
    }

    std::vector<std::vector<std::uint8_t>> owner_enter_cache(static_cast<std::size_t>(max_cid + 1));
    auto get_owner_enter_lut = [&](int owner_cid) -> const std::vector<std::uint8_t>& {
        auto& lut = owner_enter_cache[static_cast<std::size_t>(owner_cid)];
        if (lut.empty()) {
            lut.assign(static_cast<std::size_t>(max_cid + 1), 0);
            for (const auto& [cid, nat] : board.countries) {
                (void)nat;
                if (cid < 0) continue;
                if (countries_can_pass(board, owner_cid, cid) || countries_hostile(board, owner_cid, cid)) {
                    lut[static_cast<std::size_t>(cid)] = 1;
                }
            }
        }
        return lut;
    };

    auto sector_var = std::move(national_variance);
    std::unordered_map<int, double> tile_absent_prod; // prod_c (1 - p_{c,tile})
    std::unordered_map<int, std::int64_t> tile_best_sig; // full 64-bit dominance score (prob_permille * disc_str)

    for (const auto& vc : vanished) {
        const auto& c = vc.contact;
        const int x0 = c.last_tile;
        const int age = vc.age;
        const auto& origin_tile = board.tiles[static_cast<std::size_t>(x0)];

        ArmyCategory cat = ArmyCategory::infantry;
        bool is_sea = false;
        bool transported = c.transported;
        int move_budget = 6;
        if (c.category >= 0 && c.category <= 4) {
            cat = static_cast<ArmyCategory>(c.category);
            is_sea = (cat == ArmyCategory::navy) || transported || origin_tile.terrain_id == 1;
            if (cat == ArmyCategory::fort) {
                move_budget = 0;
            } else {
                move_budget = c.movement > 0 ? static_cast<int>(c.movement) : (is_sea ? 3 : 6);
            }
        } else {
            is_sea = (origin_tile.terrain_id == 1);
            cat = is_sea ? ArmyCategory::navy : ArmyCategory::infantry;
            move_budget = is_sea ? 3 : 6;
        }

        const bool has_obs_range = c.min_range >= 0 && c.max_range >= c.min_range;
        const int obs_min_range = has_obs_range ? static_cast<int>(c.min_range) : -1;
        const int obs_max_range = has_obs_range ? static_cast<int>(c.max_range) : -1;

        if (!use_dbn) {
            // R7 linear-decay ablation baseline: static point mass at last_tile; erased if last_tile is visible.
            if (observed_tile(visible, x0)) {
                out.updated_contacts.erase(vc.id);
                continue;
            }
            const int disc = std::max(1, c.strength / (1 + age));
            const int sec = site_sector(board, x0);
            PropagatedContact pc{};
            pc.identity = vc.id;
            pc.owner = c.owner;
            pc.last_tile = x0;
            pc.raw_strength = c.strength;
            pc.discounted_strength = disc;
            pc.age_rounds = age;
            pc.inferred_category = cat;
            pc.inferred_movement = move_budget;
            pc.min_range = obs_min_range;
            pc.max_range = obs_max_range;
            pc.is_sea_domain = is_sea;
            pc.transported = transported;
            pc.present_prob_permille = 1000;
            pc.map_tile = x0;
            pc.map_sector = sec;
            pc.distribution.push_back({x0, sec, 1000, 0});
            out.vanished_contacts.push_back(std::move(pc));

            auto& tb = out.tile_beliefs[x0];
            tb.expected_strength = sat_add_int(tb.expected_strength, disc);
            const std::int64_t sig = static_cast<std::int64_t>(disc) * 1000LL;
            auto& best_sig = tile_best_sig[x0];
            if (sig > best_sig) {
                best_sig = sig;
                tb.dominant_owner = c.owner;
                tb.dominant_category = cat;
                tb.min_range = obs_min_range;
                tb.max_range = obs_max_range;
                tb.is_sea_domain = is_sea;
                tb.transported = transported;
            }
            tile_absent_prod[x0] = 0.0;
            if (sec >= 0 && sec < sector_count) {
                auto& sb = out.sector_beliefs[static_cast<std::size_t>(sec)];
                sb.expected_hidden_strength = sat_add_int(sb.expected_hidden_strength, disc);
                sb.contact_count_expected_milli = sat_add_int(sb.contact_count_expected_milli, 1000);
            }
            continue;
        }

        // Public-terrain maneuver envelope E(c, age) via timestamped Dijkstra (zero allocations per contact!).
        if (++cur_stamp == 0) {
            std::fill(stamp.begin(), stamp.end(), 0);
            cur_stamp = 1;
        }
        std::vector<std::pair<int, int>> expanded; // (tile, cost)
        expanded.reserve(180);

        if (cat == ArmyCategory::fort) {
            expanded.emplace_back(x0, 0);
        } else {
            const std::vector<std::uint8_t>* owner_enter =
                (theater_dip && c.owner >= 0 && static_cast<std::size_t>(c.owner) <= static_cast<std::size_t>(max_cid))
                    ? &get_owner_enter_lut(c.owner)
                    : nullptr;
            const int total_budget = is_sea ? std::min(10, age * move_budget) : std::min(24, age * move_budget);
            const int max_hex_dist = is_sea ? 10 : 8;
            using QNode = std::pair<int, int>; // (cost, tile)
            std::priority_queue<QNode, std::vector<QNode>, std::greater<QNode>> pq;
            stamp[static_cast<std::size_t>(x0)] = cur_stamp;
            best_cost[static_cast<std::size_t>(x0)] = 0;
            pq.emplace(0, x0);

            while (!pq.empty() && expanded.size() < 180) {
                const auto [cost, cur] = pq.top();
                pq.pop();
                if (cost != best_cost[static_cast<std::size_t>(cur)]) continue;
                expanded.emplace_back(cur, cost);
                if (cost >= total_budget) continue;

                const bool cur_sea = board.tiles[static_cast<std::size_t>(cur)].terrain_id == 1;
                const auto nbrs = board.grid.neighbors(cur);
                for (int dir = 0; dir < 6; ++dir) {
                    const int next = nbrs[static_cast<std::size_t>(dir)];
                    if (next < 0) continue;
                    const auto& nt = board.tiles[static_cast<std::size_t>(next)];
                    if (!nt.active) continue;
                    if (board.grid.distance(x0, next) > max_hex_dist) continue;

                    // Strictly public border/diplomacy check — NEVER reads nt.unit or nt.guest_country!
                    if (theater_dip && (nt.terrain_id != 1 || nt.construction) && nt.country) {
                        const int tc = *nt.country;
                        if (owner_enter) {
                            if (tc < 0 || static_cast<std::size_t>(tc) >= owner_enter->size() ||
                                !(*owner_enter)[static_cast<std::size_t>(tc)]) {
                                continue;
                            }
                        } else if (!countries_can_pass(board, c.owner, tc) &&
                                   !countries_hostile(board, c.owner, tc)) {
                            continue;
                        }
                    }

                    const int entry = (dir + 3) % 6;
                    const bool next_sea = (nt.terrain_id == 1);
                    int step_cost = 0;
                    if (next_sea) {
                        if ((nt.sea_blocked_edges & (1u << entry)) != 0) continue;
                        if (cat != ArmyCategory::navy && !transported) continue;
                        step_cost = (!cur_sea && transported) ? move_budget : 1;
                    } else {
                        if (cat == ArmyCategory::navy) continue;
                        if (cur_sea && !transported) continue;
                        if (cur_sea && transported) {
                            step_cost = move_budget;
                        } else if (cat == ArmyCategory::infantry) {
                            step_cost = inf_step_cost;
                        } else {
                            step_cost = std::max(1, nt.movement_cost);
                        }
                        if ((nt.river_edges & (1u << entry)) != 0) {
                            const auto bridges = static_cast<std::uint8_t>(
                                nt.bridge_edges[0] | nt.bridge_edges[1] | nt.bridge_edges[2]);
                            if ((bridges & (1u << entry)) == 0) {
                                step_cost = std::max(step_cost, move_budget);
                            }
                        }
                    }
                    const int ncost = cost + std::max(1, step_cost);
                    if (ncost > total_budget) continue;
                    if (stamp[static_cast<std::size_t>(next)] != cur_stamp ||
                        ncost < best_cost[static_cast<std::size_t>(next)]) {
                        stamp[static_cast<std::size_t>(next)] = cur_stamp;
                        best_cost[static_cast<std::size_t>(next)] = ncost;
                        pq.emplace(ncost, next);
                    }
                }
            }
        }

        // Transition kernel weights w(y) + exact negative-observation Bayes update.
        const double sigma = 0.65 * static_cast<double>(age);
        const double inv_2sig2 = 1.0 / (2.0 * sigma * sigma);
        const double inv_move = 1.0 / static_cast<double>(std::max(1, move_budget));
        const int prev_dist_ref =
            (c.prev_tile >= 0 && c.prev_tile < tile_count && c.prev_tile != x0)
                ? board.grid.distance(c.prev_tile, x0)
                : -1;

        struct ScoredMass {
            int tile = -1;
            int sector = -1;
            int turns = 0;
            double weight = 0.0;
        };
        std::vector<ScoredMass> unseen_masses;
        unseen_masses.reserve(expanded.size());
        double total_prior_w = 0.0;
        double unseen_w_sum = 0.0;

        const auto strategy = out.hostile_strategies.find(c.owner);
        for (const auto& [y, cost] : expanded) {
            const auto& yt = board.tiles[static_cast<std::size_t>(y)];
            const double tau = static_cast<double>(cost) * inv_move;
            double w = std::exp(-(tau * tau) * inv_2sig2);

            if (y == x0) {
                const bool fortified_origin =
                    (yt.construction && yt.construction->type != 4) || (observed_tile(visible, y) && yt.installation.has_value());
                w *= fortified_origin ? 2.6 : 1.25;
            }
            if (prev_dist_ref > 0 && y != x0) {
                const int dy = board.grid.distance(c.prev_tile, y);
                if (dy > prev_dist_ref) w *= 1.20;
            }

            const int y_sec = site_sector(board, y);
            if (y_sec >= 0 && y_sec < sector_count) {
                if (strategy != out.hostile_strategies.end()) {
                    const auto& fronts = strategy->second.fronts;
                    if (const auto f = fronts.find(y_sec); f != fronts.end())
                        w *= 0.7 + 0.3 * f->second.marginal_allocation * static_cast<double>(fronts.size());
                }
                const auto& post = out.sector_beliefs[static_cast<std::size_t>(y_sec)].posture.prob_permille;
                const double p_off = static_cast<double>(post[0]) / 1000.0;
                const double p_def = static_cast<double>(post[1]) / 1000.0;
                const double p_amph = static_cast<double>(post[2]) / 1000.0;
                const double p_wdr = static_cast<double>(post[3]) / 1000.0;

                const bool near_own_city = near_own_stamp[static_cast<std::size_t>(y)] == cur_near_stamp;
                if (near_own_city) w *= (1.0 + 0.65 * p_off);
                if ((yt.terrain_id != 1 || yt.construction) && yt.country && is_hostile(*yt.country) &&
                    ((yt.construction && yt.construction->type != 4) || (observed_tile(visible, y) && yt.installation.has_value()))) {
                    w *= (1.0 + 0.60 * p_def + 0.45 * p_wdr);
                }
                if ((yt.construction && yt.construction->type == 3) ||
                    (yt.terrain_id == 1 && is_sea) ||
                    (transported && is_coastal_land(board, y))) {
                    w *= (1.0 + 0.70 * p_amph);
                }
            }

            total_prior_w += w;
            // Exact negative-observation Bayes conditioning: any visible empty tile gets w_post = 0!
            if (observed_tile(visible, y)) continue;
            unseen_w_sum += w;
            const int turn_dist = (cost + std::max(1, move_budget) - 1) / std::max(1, move_budget);
            unseen_masses.push_back({y, y_sec, turn_dist, w});
        }

        const double w_escape = (0.14 * static_cast<double>(age)) * total_prior_w;
        const double z_norm = w_escape + unseen_w_sum;
        const double present_prob = (z_norm > 1e-12 && unseen_w_sum > 1e-12) ? (1.0 - w_escape / z_norm) : 0.0;

        // Pruning Rule (preserves theater_joint_tree_test.cpp:447): swept empty -> prune contact!
        if (present_prob < 0.15 || unseen_masses.empty()) {
            out.updated_contacts.erase(vc.id);
            continue;
        }

        std::sort(unseen_masses.begin(), unseen_masses.end(), [](const ScoredMass& a, const ScoredMass& b) {
            if (a.weight != b.weight) return a.weight > b.weight;
            return a.tile < b.tile;
        });
        if (unseen_masses.size() > 32) unseen_masses.resize(32);

        const int present_pm = std::clamp(static_cast<int>(std::lround(present_prob * 1000.0)), 150, 1000);
        double kept_sum = 0.0;
        for (const auto& m : unseen_masses) kept_sum += m.weight;
        const int disc_str = std::max(1, static_cast<int>(std::lround(static_cast<double>(c.strength) * gentle_age_decay(age))));

        PropagatedContact pc{};
        pc.identity = vc.id;
        pc.owner = c.owner;
        pc.last_tile = x0;
        pc.raw_strength = c.strength;
        pc.discounted_strength = disc_str;
        pc.age_rounds = age;
        pc.inferred_category = cat;
        pc.inferred_movement = move_budget;
        pc.min_range = obs_min_range;
        pc.max_range = obs_max_range;
        pc.is_sea_domain = is_sea;
        pc.transported = transported;
        pc.present_prob_permille = present_pm;
        pc.distribution.reserve(unseen_masses.size());

        int assigned_pm = 0;
        for (const auto& m : unseen_masses) {
            const int pm = static_cast<int>(std::lround((m.weight / std::max(1e-12, kept_sum)) * present_pm));
            if (pm <= 0 && !pc.distribution.empty()) continue;
            pc.distribution.push_back({m.tile, m.sector, std::max(1, pm), m.turns});
            assigned_pm += pc.distribution.back().prob_permille;
        }
        if (!pc.distribution.empty()) {
            pc.distribution.front().prob_permille =
                std::max(1, pc.distribution.front().prob_permille + (present_pm - assigned_pm));
            pc.map_tile = pc.distribution.front().tile;
            pc.map_sector = pc.distribution.front().sector;
        }

        // Aggregate into sparse tile_beliefs and analytical sector_beliefs.
        std::map<int, int> sector_pm;
        for (const auto& dm : pc.distribution) {
            const std::int64_t prod =
                static_cast<std::int64_t>(dm.prob_permille) * static_cast<std::int64_t>(disc_str);
            const std::int64_t exp_add = prod / 1000LL;
            auto& tb = out.tile_beliefs[dm.tile];
            tb.expected_strength = static_cast<int>(std::min<std::int64_t>(
                std::numeric_limits<int>::max(), static_cast<std::int64_t>(tb.expected_strength) + exp_add));
            auto& best_sig = tile_best_sig[dm.tile];
            if (prod > best_sig) {
                best_sig = prod;
                tb.dominant_owner = c.owner;
                tb.dominant_category = cat;
                tb.min_range = obs_min_range;
                tb.max_range = obs_max_range;
                tb.is_sea_domain = is_sea;
                tb.transported = transported;
            }
            const auto [ait, inserted] = tile_absent_prod.try_emplace(dm.tile, 1.0);
            (void)inserted;
            ait->second *= (1.0 - static_cast<double>(dm.prob_permille) / 1000.0);
            if (dm.sector >= 0 && dm.sector < sector_count) {
                sector_pm[dm.sector] += dm.prob_permille;
            }
        }
        for (const auto& [sec, pm] : sector_pm) {
            auto& sb = out.sector_beliefs[static_cast<std::size_t>(sec)];
            const double p_cs = std::clamp(static_cast<double>(pm) / 1000.0, 0.0, 1.0);
            const double exp_d = p_cs * static_cast<double>(disc_str);
            const std::int64_t exp_add = exp_d >= static_cast<double>(std::numeric_limits<int>::max())
                ? static_cast<std::int64_t>(std::numeric_limits<int>::max())
                : static_cast<std::int64_t>(std::llround(std::max(0.0, exp_d)));
            sb.expected_hidden_strength = sat_add_int(sb.expected_hidden_strength, exp_add);
            sb.contact_count_expected_milli = sat_add_int(sb.contact_count_expected_milli, pm);
            sector_var[static_cast<std::size_t>(sec)] +=
                p_cs * (1.0 - p_cs) * static_cast<double>(disc_str) * static_cast<double>(disc_str);
        }

        out.vanished_contacts.push_back(std::move(pc));
    }

    // Finalize tile_beliefs presence probability and binary Shannon entropy via LUT.
    for (auto& [tile, tb] : out.tile_beliefs) {
        const double absent = tile_absent_prod.contains(tile) ? tile_absent_prod.at(tile) : 1.0;
        tb.presence_prob_permille = std::clamp(static_cast<int>(std::lround((1.0 - absent) * 1000.0)), 0, 1000);
        tb.entropy_milli = binary_entropy_milli(tb.presence_prob_permille);
        // Normalize full 64-bit dominant contact weight back to HP scale for callers.
        const std::int64_t best_hp = tile_best_sig.contains(tile) ? (tile_best_sig.at(tile) / 1000LL) : 0LL;
        tb.max_contact_strength = std::max(
            tb.expected_strength,
            static_cast<int>(std::min<std::int64_t>(std::numeric_limits<int>::max(), best_hp)));
    }

    // Add unobserved hostile settlement priors into sector beliefs & compute stddev / upper_90 / recon_uncertainty.
    for (int tile : unobserved_site_tiles) {
        const int sec = site_sector(board, tile);
        if (sec < 0 || sec >= sector_count) continue;
        const int prior = epistemic_unobserved_site_threat(board.tiles[static_cast<std::size_t>(tile)]);
        auto& sb = out.sector_beliefs[static_cast<std::size_t>(sec)];
        sb.unobserved_site_strength = sat_add_int(sb.unobserved_site_strength, prior);
        const double sd = 0.4 * static_cast<double>(prior);
        sector_var[static_cast<std::size_t>(sec)] += sd * sd;
    }

    for (int s = 0; s < sector_count; ++s) {
        auto& sb = out.sector_beliefs[static_cast<std::size_t>(s)];
        const double var = std::max(0.0, sector_var[static_cast<std::size_t>(s)]);
        const double max_var = static_cast<double>(std::numeric_limits<int>::max()) *
                               static_cast<double>(std::numeric_limits<int>::max());
        sb.stddev_hidden_strength = var >= max_var
            ? std::numeric_limits<int>::max()
            : isqrt_u64(static_cast<std::uint64_t>(var));
        const std::int64_t upper_add = (128LL * static_cast<std::int64_t>(sb.stddev_hidden_strength)) / 100LL;
        sb.upper_90_hidden_strength = sat_add_int(sb.expected_hidden_strength, upper_add);

        const auto& acc = obs[static_cast<std::size_t>(s)];
        const int fog_pct = acc.active_tiles > 0
                                ? static_cast<int>((static_cast<std::int64_t>(acc.active_tiles - acc.visible_tiles) * 1000LL) /
                                                   acc.active_tiles)
                                : 0;
        const std::int64_t hidden_raw =
            (static_cast<std::int64_t>(sb.expected_hidden_strength) + sb.unobserved_site_strength / 2) * 3LL;
        const int hidden_sig = static_cast<int>(std::clamp<std::int64_t>(hidden_raw, 0, 1000));
        sb.recon_uncertainty = std::clamp((fog_pct * 4 + hidden_sig * 4 + sb.posture.entropy_milli * 2) / 10, 0, 1000);
    }

    // -------------------------------------------------------------------------
    // Stage 4: Coarse 4x4 Exploration Potential Field (Hagelbäck & Johansson 2008)
    // -------------------------------------------------------------------------
    if (board.city_industry && !defs.ai_ablation.active_recon_disabled(country)) {
        const int w = board.grid.width;
        const int h = board.grid.height;
        const int bw = (w + 3) / 4;
        const int bh = (h + 3) / 4;
        out.recon_blocks_w = bw;
        out.recon_blocks_h = bh;
        out.recon_block_potential.assign(static_cast<std::size_t>(bw * bh), 0);

        std::vector<std::uint8_t> relevant(static_cast<std::size_t>(bw * bh), 0);
        auto mark_near = [&](int tile) {
            if (tile < 0 || tile >= tile_count) return;
            const int bx0 = (tile % w) / 4;
            const int by0 = (tile / w) / 4;
            for (int dy = -3; dy <= 3; ++dy) {
                const int by = by0 + dy;
                if (by < 0 || by >= bh) continue;
                for (int dx = -3; dx <= 3; ++dx) {
                    int bx = bx0 + dx;
                    if (board.grid.wrap_east_west) bx = ((bx % bw) + bw) % bw;
                    if (bx < 0 || bx >= bw) continue;
                    relevant[static_cast<std::size_t>(by * bw + bx)] = 1;
                }
            }
        };
        for (int t : own_units_or_cities) mark_near(t);
        if (nation.front.target >= 0) mark_near(nation.front.target);
        for (const auto& [sec_id, dir] : nation.theater_directives) {
            (void)sec_id;
            if (dir.target >= 0) mark_near(dir.target);
        }

        for (int by = 0; by < bh; ++by) {
            for (int bx = 0; bx < bw; ++bx) {
                const std::size_t bidx = static_cast<std::size_t>(by * bw + bx);
                if (!relevant[bidx]) continue;

                int active_in_block = 0;
                int unknown_tiles = 0;
                int p_contact = 0;
                int site_bonus = 0;
                int center_tile = -1;
                const int cx = std::min(w - 1, bx * 4 + 2);
                const int cy = std::min(h - 1, by * 4 + 2);
                if (board.tiles[static_cast<std::size_t>(cy * w + cx)].active) center_tile = cy * w + cx;

                for (int y = by * 4; y < std::min(h, by * 4 + 4); ++y) {
                    for (int x = bx * 4; x < std::min(w, bx * 4 + 4); ++x) {
                        const int tid = y * w + x;
                        const auto& cell = board.tiles[static_cast<std::size_t>(tid)];
                        if (!cell.active) continue;
                        ++active_in_block;
                        if (center_tile < 0) center_tile = tid;
                        if (observed_tile(visible, tid)) continue;
                        ++unknown_tiles;
                        if (!out.tile_beliefs.empty()) {
                            if (const auto tbit = out.tile_beliefs.find(tid); tbit != out.tile_beliefs.end()) {
                                p_contact +=
                                    (tbit->second.entropy_milli * std::min(200, tbit->second.expected_strength)) / 10000;
                            }
                        }
                        if (cell.construction && cell.construction->type != 4 && cell.country && is_hostile(*cell.country)) {
                            site_bonus += 10;
                        }
                    }
                }
                if (center_tile < 0 || active_in_block == 0) continue;
                const int scaled_unknown = (unknown_tiles * 16) / active_in_block;
                const int p_unknown = scaled_unknown >= 10 ? (4 + scaled_unknown - 10) : 0;
                int pot = p_unknown + p_contact + site_bonus;
                const int sec = site_sector(board, center_tile);
                if (pot > 0 && sec >= 0 && sec < sector_count) {
                    const int pe = out.sector_beliefs[static_cast<std::size_t>(sec)].posture.entropy_milli;
                    pot = (pot * (1000 + pe / 2)) / 1000;
                }
                pot = std::clamp(pot, 0, 40);
                if (pot > 0) {
                    out.recon_block_potential[bidx] = static_cast<std::uint8_t>(pot);
                    out.hot_recon_blocks.push_back({bx, by, center_tile, sec, unknown_tiles, pot});
                }
            }
        }
    }

    // Deterministic info-set hash strictly over public + observed + updated_contacts.
    out.info_set_hash = compute_info_set_hash(board, country, battle.round, visible, out.updated_contacts);
    return out;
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
        if (countries_hostile(board, country, *cell.country)) {
            view.unobserved_site_prior = epistemic_unobserved_site_threat(cell);
        }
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
