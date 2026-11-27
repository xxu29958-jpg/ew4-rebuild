#include "rules/theater_belief_internal.hpp"
#include "rules/ai_allegiance.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <tuple>

namespace ew4::rules::belief_detail {

void run_belief_propagation_and_recon(
    const CombatSnapshot& board, const CombatDefinitions& defs,
    int country, const CombatCountrySnapshot& nation, std::span<const std::uint8_t> visible,
    int tile_count, int sector_count, bool use_dbn, int max_cid, bool theater_dip,
    const std::vector<std::uint8_t>& hostile_lut,
    const std::vector<int>& own_units_or_cities,
    const std::vector<std::vector<int>>& own_anchors_by_sector,
    const std::vector<SectorObsAccum>& obs,
    const std::vector<int>& unobserved_site_tiles,
    const std::vector<VanishedCandidate>& vanished,
    const std::vector<double>& national_variance,
    TheaterBeliefState& out) {
    auto is_hostile = [&](int cid) -> bool {
        return cid >= 0 && static_cast<std::size_t>(cid) < hostile_lut.size() &&
               hostile_lut[static_cast<std::size_t>(cid)] != 0;
    };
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

}

} // namespace ew4::rules::belief_detail
