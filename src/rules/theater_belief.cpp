#include "rules/theater_belief_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_tactics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>
#include <unordered_set>

namespace ew4::rules {
using namespace belief_detail;
namespace {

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
    std::vector<VanishedCandidate> vanished;
    vanished.reserve(out.updated_contacts.size());
    for (const auto& [cid, c] : out.updated_contacts) {
        if (directly_seen_ids.contains(cid)) continue;
        const int age = std::clamp(battle.round - c.seen_round, 1, kMemoryRounds);
        vanished.push_back({cid, c, age, c.strength / (1 + age)});
    }
    const bool omit_ids = defs.ai_ablation.operator_trial.plan_without_unit_ids(country);
    std::sort(vanished.begin(), vanished.end(), [omit_ids](const VanishedCandidate& a, const VanishedCandidate& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        if (omit_ids) return contact_observation(a.contact) < contact_observation(b.contact);
        return a.id < b.id;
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

    run_belief_propagation_and_recon(
        board, defs, country, nation, visible, tile_count, sector_count, use_dbn, max_cid, theater_dip,
        hostile_lut, own_units_or_cities, own_anchors_by_sector, obs, unobserved_site_tiles,
        vanished, national_variance, out);

    // Deterministic info-set hash strictly over public + observed + updated_contacts.
    const auto hashes = observation_hashes(board, country, battle.round, visible, out.updated_contacts, omit_ids);
    out.info_set_hash = hashes.info_set;
    out.enemy_sample_seed = hashes.enemy_sample_seed;
    return out;
}

} // namespace ew4::rules
