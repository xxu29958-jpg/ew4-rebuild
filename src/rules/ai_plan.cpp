#include "rules/decision_observer.hpp"
#include "rules/ai_surge_execution.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_influence.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_oep_tactics.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/ai_engagement.hpp"
#include "rules/card_action.hpp"
#include "rules/commander_assignment.hpp"

#include <algorithm>
#include <cstdint>

namespace ew4::rules {
namespace {

inline void mix_cache_hash(std::uint64_t& h, std::uint64_t x) noexcept {
    h ^= x + UINT64_C(0x9e3779b97f4a7c15) + (h << 6) + (h >> 2);
}

struct PerTurnVisibilityBeliefCache {
    bool has_vis = false;
    std::uint64_t vis_key = 0;
    int vis_country = -1;
    std::size_t vis_tile_count = 0;
    std::vector<std::uint8_t> visible;
    std::vector<int> visible_tiles;

    bool has_belief = false;
    std::uint64_t belief_key = 0;
    int belief_country = -1;
    int belief_round = -1;
    TheaterBeliefState belief;

    bool has_psec_geo = false;
    std::uint64_t psec_geo_key = 0;
    std::vector<int> psec_land_comp{};
    SeaTopology psec_sea_topo{};

    bool has_psec_scsa = false;
    std::uint64_t psec_scsa_key = 0;
    bool psec_scsa_active = false;
    int psec_scsa_primary_index = 0;
    std::array<FrontOrder, 2> psec_scsa_orders{};
    std::array<int, 2> psec_scsa_land_comps{-1, -1};
    std::array<bool, 2> psec_scsa_threatened{false, false};
    std::array<std::vector<std::uint64_t>, 2> psec_scsa_unit_ids{};
};

std::uint64_t compute_static_geo_key(const CombatSnapshot& position) {
    std::uint64_t h = UINT64_C(0x94d049bb133111eb);
    mix_cache_hash(h, static_cast<std::uint64_t>(position.grid.width));
    mix_cache_hash(h, static_cast<std::uint64_t>(position.grid.height));
    mix_cache_hash(h, position.grid.wrap_east_west ? 1ULL : 0ULL);
    mix_cache_hash(h, static_cast<std::uint64_t>(position.tiles.size()));
    for (const auto& cell : position.tiles) {
        const std::uint64_t tag =
            (cell.active ? 1ULL : 0ULL) |
            (static_cast<std::uint64_t>(static_cast<std::uint8_t>(cell.terrain_id)) << 1) |
            (static_cast<std::uint64_t>(cell.sea_blocked_edges) << 9);
        h = (h ^ tag) * UINT64_C(0x100000001b3);
    }
    return h;
}

struct PsecScsaPlan {
    bool active = false;
    int primary_index = 0;
    std::array<FrontOrder, 2> orders{};
    std::array<int, 2> land_comps{-1, -1};
    std::array<bool, 2> subfront_threatened{false, false};
    std::array<std::vector<std::uint64_t>, 2> unit_ids{};
};

PsecScsaPlan build_psec_scsa_plan(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                  const BattleRulesContext& battle, int country,
                                  const std::vector<std::uint8_t>& visible, const TheaterBeliefState& belief,
                                  const FrontOrder& psec_order,
                                  const std::vector<int>& land_comp,
                                  const SeaTopology& sea_topo) {
    PsecScsaPlan out{};
    const int psec = position.player_sector;
    if (psec < 0 || battle.command_centers.empty()) return out;

    theater_search::ReachabilityCache routes(position, definitions, visible, JointSearchConfig{}.reserve_reach_turns);
    const std::vector<theater_search::ReserveUnit> empty_res{};
    const auto secs = theater_joint_detail::build_sector_summaries(
        position, definitions, battle, country, empty_res, visible, belief, routes, land_comp,
        /*split_player_sector=*/true, /*only_sector=*/psec, &sea_topo);

    const theater_search::SectorData* psec_data = nullptr;
    for (const auto& sd : secs) {
        if (sd.summary.sector == psec) {
            psec_data = &sd;
            break;
        }
    }
    if (!psec_data || psec_data->summary.subfront_count != 2) return out;

    std::array<FrontOrder, 2> sf_ord{};
    for (int k = 0; k < 2; ++k) {
        const auto ks = static_cast<std::size_t>(k);
        const auto& sf = psec_data->summary.subfronts[ks];
        // Both subfronts must face active hostile contact or city threat to justify splitting tactical orders.
        if (sf.enemy_strength <= 0 && !sf.city_threatened) return out;
        FrontOrder fo{};
        fo.sector = psec;
        fo.mission = sf.suggested_mission;
        if (sf.suggested_mission == FrontMission::restore_supply && psec_data->interrupted_link_tile >= 0) {
            fo.target = psec_data->interrupted_link_tile;
        } else if (sf.suggested_mission == FrontMission::defend && sf.best_defend_city >= 0) {
            fo.target = sf.best_defend_city;
        } else if (sf.suggested_mission == FrontMission::advance && sf.target_tile >= 0) {
            fo.target = sf.target_tile;
        } else if (sf.key_city_tile >= 0) {
            fo.target = sf.key_city_tile;
        } else {
            fo.target = sf.anchor_tile;
        }
        fo.issued_round = battle.round;
        fo.reviewed_round = battle.round;
        if (fo.target < 0 || fo.target >= position.grid.tile_count()) return out;
        sf_ord[ks] = fo;
        out.land_comps[ks] = sf.land_component;
        out.subfront_threatened[ks] = sf.city_threatened;
        out.unit_ids[ks].reserve(psec_data->subfront_own_unit_ids[ks].size());
        for (const auto& [uid, hp] : psec_data->subfront_own_unit_ids[ks]) {
            (void)hp;
            out.unit_ids[ks].push_back(uid);
        }
    }
    if (sf_ord[0].target == sf_ord[1].target) return out;

    // Preserve the existing primary local-advisor order on its own subfront while reusing the second SCSA subfront.
    int k_psec = std::clamp(psec_data->summary.primary_subfront, 0, 1);
    if (psec_order.target >= 0 && psec_order.target < position.grid.tile_count()) {
        k_psec = -1;
        if (out.land_comps[0] >= 0 && out.land_comps[1] >= 0 && out.land_comps[0] != out.land_comps[1] &&
            position.tiles[static_cast<std::size_t>(psec_order.target)].terrain_id != 1) {
            const int tc = land_comp[static_cast<std::size_t>(psec_order.target)];
            if (tc == out.land_comps[0]) k_psec = 0;
            else if (tc == out.land_comps[1]) k_psec = 1;
        }
        if (k_psec < 0) {
            const int d0 = position.grid.distance(psec_order.target, sf_ord[0].target);
            const int d1 = position.grid.distance(psec_order.target, sf_ord[1].target);
            if (d0 != d1) k_psec = (d0 < d1) ? 0 : 1;
            else k_psec = std::clamp(psec_data->summary.primary_subfront, 0, 1);
        }
        sf_ord[static_cast<std::size_t>(k_psec)] = psec_order;
        if (sf_ord[0].target == sf_ord[1].target) return out;
    }

    out.active = true;
    out.primary_index = k_psec;
    out.orders = sf_ord;
    return out;
}

std::optional<FrontOrder> select_psec_scsa_order_for_unit(const CombatSnapshot& position,
                                                          const CombatDefinitions& definitions,
                                                          const BattleRulesContext& battle,
                                                          AiSearchBounds bounds,
                                                          std::span<const std::uint8_t> vis,
                                                          const FrontOrder& psec_order,
                                                          const PsecScsaPlan& plan,
                                                          int unit_source,
                                                          bool guarded) {
    if (!plan.active || unit_source < 0 || unit_source >= position.grid.tile_count()) return std::nullopt;
    const auto& cell = position.tiles[static_cast<std::size_t>(unit_source)];
    if (!cell.unit) return std::nullopt;
    const std::uint64_t uid = cell.unit->identity;
    int chosen_k = -1;
    if (uid != 0) {
        for (int k = 0; k < 2; ++k) {
            const auto& ids = plan.unit_ids[static_cast<std::size_t>(k)];
            if (std::find(ids.begin(), ids.end(), uid) != ids.end()) {
                chosen_k = k;
                break;
            }
        }
    }
    if (chosen_k < 0) {
        const int d0 = position.grid.distance(unit_source, plan.orders[0].target);
        const int d1 = position.grid.distance(unit_source, plan.orders[1].target);
        chosen_k = (d0 <= d1) ? 0 : 1;
    }

    // Opt-in reserve-guarded dual handoff (mode 2): a reserve already committed to a threatened primary
    // defense cannot be reassigned by an unthreatened secondary offense during that turn, while locally
    // engaged units on the secondary front and defensive secondary subfronts remain unaffected.
    if (guarded && chosen_k != plan.primary_index &&
        psec_order.mission == FrontMission::defend &&
        psec_order.target >= 0 && psec_order.target < position.grid.tile_count()) {
        const auto sec_k = static_cast<std::size_t>(chosen_k);
        const auto pri_k = static_cast<std::size_t>(plan.primary_index);
        const bool secondary_offense =
            plan.orders[sec_k].mission == FrontMission::advance && !plan.subfront_threatened[sec_k];
        if (secondary_offense) {
            const bool primary_threatened =
                plan.subfront_threatened[pri_k] ||
                ai_nearby_threat(position, definitions, psec_order.target, bounds, vis) > 0;
            if (primary_threatened) {
                const bool explicit_reserve =
                    (uid != 0 && psec_order.reserve_unit == uid) ||
                    unit_source == psec_order.target;
                const bool prior_primary_commitment =
                    psec_order.issued_round > 0 && psec_order.issued_round < battle.round;
                const bool target_is_sea =
                    position.tiles[static_cast<std::size_t>(psec_order.target)].terrain_id == 1;
                const auto cat = definitions.armies.at(cell.unit->definition_index).category;
                const bool domain_compatible =
                    cat != ArmyCategory::fort &&
                    (target_is_sea ? (cat == ArmyCategory::navy || cell.unit->transported)
                                   : (cat != ArmyCategory::navy));
                const bool unengaged_reserve =
                    domain_compatible &&
                    ai_nearby_threat(position, definitions, unit_source, bounds, vis) == 0;
                if (explicit_reserve || (prior_primary_commitment && unengaged_reserve)) {
                    return psec_order;
                }
            }
        }
    }

    return plan.orders[static_cast<std::size_t>(chosen_k)];
}

thread_local PerTurnVisibilityBeliefCache tls_ai_plan_cache;

std::uint64_t compute_visibility_cache_key(const CombatSnapshot& position,
                                           const CombatDefinitions& definitions,
                                           int country) {
    std::uint64_t h = UINT64_C(0x243f6a8885a308d3);
    mix_cache_hash(h, static_cast<std::uint64_t>(country + 1));
    mix_cache_hash(h, static_cast<std::uint64_t>(position.grid.width));
    mix_cache_hash(h, static_cast<std::uint64_t>(position.grid.height));
    mix_cache_hash(h, position.grid.wrap_east_west ? 1u : 0u);
    mix_cache_hash(h, static_cast<std::uint64_t>(position.tiles.size()));
    for (const auto& [id, nation] : position.countries) {
        (void)nation;
        if (id != country && !countries_allied(position, country, id)) continue;
        mix_cache_hash(h, static_cast<std::uint64_t>(id + 1000));
        for (int tile : territory_and_posts(position, id)) {
            const auto& cell = position.tiles[static_cast<std::size_t>(tile)];
            if (!cell.active) continue;
            int radius = cell.country == id && cell.construction && cell.construction->type != 4
                             ? (id == country ? 4 : 3)
                             : 0;
            if (cell.unit && cell.force_country() == id) {
                const auto category = definitions.armies.at(cell.unit->definition_index).category;
                const bool scout = category == ArmyCategory::cavalry || category == ArmyCategory::navy;
                radius = std::max(radius, scout ? (id == country ? 6 : 5) : 4);
            }
            mix_cache_hash(h, (static_cast<std::uint64_t>(tile) << 4) | static_cast<std::uint64_t>(radius & 15));
        }
    }
    return h;
}

std::uint64_t compute_belief_cache_key(const CombatSnapshot& position,
                                       const CombatDefinitions& definitions,
                                       const BattleRulesContext& battle,
                                       int country,
                                       std::uint64_t vis_key,
                                       const std::vector<int>& visible_tiles) {
    auto u32 = [](int v) noexcept -> std::uint64_t {
        return static_cast<std::uint64_t>(static_cast<std::uint32_t>(v));
    };
    std::uint64_t h = vis_key ^ UINT64_C(0x6a09e667f3bcc908);
    mix_cache_hash(h, u32(battle.round));
    mix_cache_hash(h, static_cast<std::uint64_t>(battle.command_centers.size()));
    for (int cc : battle.command_centers) {
        mix_cache_hash(h, u32(cc));
    }
    mix_cache_hash(h, (definitions.ai_ablation.dbn_disabled(country) ? 1ULL : 0ULL) |
                      (definitions.ai_ablation.active_recon_disabled(country) ? 2ULL : 0ULL) |
                      (position.delegated_turn ? 4ULL : 0ULL) |
                      (position.dynamic_battlefield ? 8ULL : 0ULL) |
                      (std::uint64_t{definitions.ai_ablation.operator_trial.effective(country)} << 4));
    if (definitions.ai_ablation.operator_trial.plan_without_unit_ids(country))
        mix_cache_hash(h, UINT64_C(0xdf1697f7c1002a81));
    mix_cache_hash(h, u32(position.player_sector));

    // Relevant rule definition fields read by build_theater_belief_state (army categories/movement/range & terrain costs).
    mix_cache_hash(h, static_cast<std::uint64_t>(definitions.armies.size()));
    for (const auto& army : definitions.armies) {
        mix_cache_hash(h, u32(static_cast<int>(army.category)));
        mix_cache_hash(h, u32(army.movement));
        mix_cache_hash(h, u32(army.minimum_range));
        mix_cache_hash(h, u32(army.maximum_range));
    }
    mix_cache_hash(h, static_cast<std::uint64_t>(definitions.terrain_movement.size()));
    for (const auto& [tid, mov] : definitions.terrain_movement) {
        mix_cache_hash(h, u32(tid));
        mix_cache_hash(h, u32(mov));
    }

    // Complete geographic sector map.
    mix_cache_hash(h, static_cast<std::uint64_t>(position.geographic_sectors.size()));
    for (int sec : position.geographic_sectors) {
        mix_cache_hash(h, u32(sec));
    }

    // Public diplomatic & country metadata (NEVER hash global next_unit_identity or open-sea territory_order size!).
    mix_cache_hash(h, static_cast<std::uint64_t>(position.countries.size()));
    for (const auto& [cid, nat] : position.countries) {
        mix_cache_hash(h, u32(cid));
        mix_cache_hash(h, u32(nat.relationship_group));
    }
    mix_cache_hash(h, static_cast<std::uint64_t>(position.diplomacy.size()));
    for (const auto& [key, rel] : position.diplomacy) {
        mix_cache_hash(h, u32(key.a));
        mix_cache_hash(h, u32(key.b));
        mix_cache_hash(h, static_cast<std::uint64_t>(rel.status));
    }

    // Own country's belief memory, strategic targets, and sector posture priors (full 32/64-bit, zero truncation/overlap).
    const auto& nation = position.countries.at(country);
    mix_cache_hash(h, u32(nation.front.target));
    mix_cache_hash(h, static_cast<std::uint64_t>(nation.theater_directives.size()));
    for (const auto& [sec, dir] : nation.theater_directives) {
        mix_cache_hash(h, u32(sec));
        mix_cache_hash(h, u32(dir.target));
    }
    mix_cache_hash(h, static_cast<std::uint64_t>(nation.observed_contacts.size()));
    for (const auto& [uid, c] : nation.observed_contacts) {
        mix_cache_hash(h, uid);
        mix_cache_hash(h, u32(c.last_tile));
        mix_cache_hash(h, u32(c.strength));
        mix_cache_hash(h, u32(c.seen_round));
        mix_cache_hash(h, u32(c.owner));
        mix_cache_hash(h, u32(c.category));
        mix_cache_hash(h, u32(c.movement));
        mix_cache_hash(h, c.transported ? 1ULL : 0ULL);
        mix_cache_hash(h, u32(c.prev_tile));
        mix_cache_hash(h, u32(c.prev_strength));
        mix_cache_hash(h, u32(c.prev_seen_round));
        mix_cache_hash(h, u32(c.min_range));
        mix_cache_hash(h, u32(c.max_range));
    }
    mix_cache_hash(h, static_cast<std::uint64_t>(nation.sector_posture_prior.size()));
    for (const auto& [sec, prior] : nation.sector_posture_prior) {
        mix_cache_hash(h, u32(sec));
        for (int p : prior) mix_cache_hash(h, u32(p));
    }

    // Complete strictly-public map geometry, land borders, objectives, and settlement structure.
    // STRICT FOG BOUNDARY: NEVER reads unit, guest_country, installation, installation_durability,
    // unseen construction durability, or open-sea tile country!
    // Every field uses disjoint bits or dedicated domain-tagged mixes (zero bitfield overlap, zero signed overflow).
    mix_cache_hash(h, UINT64_C(0x517cc1b727220a95));
    for (std::size_t i = 0; i < position.tiles.size(); ++i) {
        const auto& cell = position.tiles[i];
        const std::uint64_t tag =
            (static_cast<std::uint64_t>(cell.active ? 1ULL : 0ULL) << 56) |
            (static_cast<std::uint64_t>(cell.river_edges) << 48) |
            (static_cast<std::uint64_t>(cell.sea_blocked_edges) << 40) |
            (static_cast<std::uint64_t>(cell.bridge_edges[0]) << 32) |
            (static_cast<std::uint64_t>(cell.bridge_edges[1]) << 24) |
            (static_cast<std::uint64_t>(cell.bridge_edges[2]) << 16) |
            (static_cast<std::uint64_t>(static_cast<std::uint8_t>(cell.terrain_id)) << 8) |
            static_cast<std::uint64_t>(static_cast<std::uint8_t>(cell.movement_cost));
        h = (h ^ tag) * UINT64_C(0x100000001b3);
        if (cell.terrain_id < 0 || cell.terrain_id > 255 || cell.movement_cost < 0 || cell.movement_cost > 255) {
            mix_cache_hash(h, UINT64_C(0x1111111111111111) ^ static_cast<std::uint64_t>(i));
            mix_cache_hash(h, u32(cell.terrain_id));
            mix_cache_hash(h, u32(cell.movement_cost));
        }
        if (cell.objective != 0) {
            mix_cache_hash(h, UINT64_C(0x2222222222222222) ^ static_cast<std::uint64_t>(i));
            mix_cache_hash(h, u32(cell.objective));
        }
        if ((cell.terrain_id != 1 || cell.construction) && cell.country) {
            mix_cache_hash(h, UINT64_C(0x3333333333333333) ^ static_cast<std::uint64_t>(i));
            mix_cache_hash(h, u32(*cell.country));
        }
        if (cell.construction) {
            mix_cache_hash(h, UINT64_C(0x4444444444444444) ^ static_cast<std::uint64_t>(i));
            mix_cache_hash(h, u32(cell.construction->type));
            mix_cache_hash(h, u32(cell.construction->level));
            mix_cache_hash(h, u32(cell.construction->capital_id));
        }
    }

    // Strictly visible tiles ONLY: hash visible country (including open sea), installations,
    // visible construction durability, and ALL visible units (own, allied, and hostile).
    mix_cache_hash(h, UINT64_C(0x9e3779b97f4a7c15));
    for (int tile : visible_tiles) {
        const auto& cell = position.tiles[static_cast<std::size_t>(tile)];
        if (!cell.active) continue;
        if (cell.country) {
            mix_cache_hash(h, UINT64_C(0x5555555555555555) ^ u32(tile));
            mix_cache_hash(h, u32(*cell.country));
        }
        if (cell.installation) {
            mix_cache_hash(h, UINT64_C(0x6666666666666666) ^ u32(tile));
            mix_cache_hash(h, u32(*cell.installation));
            mix_cache_hash(h, u32(cell.installation_durability));
        }
        if (cell.construction) {
            mix_cache_hash(h, UINT64_C(0x7777777777777777) ^ u32(tile));
            mix_cache_hash(h, u32(cell.construction->type));
            mix_cache_hash(h, u32(cell.construction->level));
            mix_cache_hash(h, u32(cell.construction->durability));
        }
        if (!cell.unit || !cell.force_country()) continue;
        const int owner = *cell.force_country();
        const auto& u = *cell.unit;
        mix_cache_hash(h, UINT64_C(0x8888888888888888) ^ u32(tile));
        mix_cache_hash(h, u.identity);
        mix_cache_hash(h, u32(owner));
        mix_cache_hash(h, u32(u.strength));
        mix_cache_hash(h, u32(u.movement));
        mix_cache_hash(h, u.transported ? 1ULL : 0ULL);
        mix_cache_hash(h, static_cast<std::uint64_t>(u.definition_index));
    }
    return h;
}

} // namespace

std::optional<AiPlan> plan_ai_commander(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     const BattleRulesContext& battle, int country) {
    for (const int id : position.countries.at(country).territory_order) {
        const auto& tile = position.tiles.at(id);
        if (!tile.construction || tile.construction->type == 255) continue;
        const auto found = std::find_if(battle.taverns.begin(), battle.taverns.end(),
            [id](const auto& tavern) { return tavern.tile == id; });
        if (found == battle.taverns.end() || ready_tavern_offers(*found, battle.round) == 0) continue;
        if (!tile.unit || tile.unit->commander) continue;
        if (position.player_sector >= 0 && !commands_unit(position, country, id)) continue;
        if (position.city_industry) {
            const auto funds = sector_funds(position,country,tile.unit->command_sector);
            bool affordable = false;
            for (int i=0; i<found->count; ++i) {
                const auto& offer = found->offers[i];
                affordable |= offer.available_round <= battle.round && offer.money <= funds.money &&
                              offer.industry <= funds.industry;
            }
            if (!affordable) continue;
        }
        const auto category = definitions.armies.at(tile.unit->definition_index).category;
        int minimum;
        if (tile.terrain_id == 1) {
            if (category != ArmyCategory::navy) continue;
            minimum = 126;
        } else {
            switch (category) {
                case ArmyCategory::infantry: minimum = 90; break;
                case ArmyCategory::cavalry: minimum = 100; break;
                case ArmyCategory::artillery: minimum = 60; break;
                default: continue;
            }
        }
        if (tile.unit->strength >= minimum) return AiPlan{-1, id, id, id, AiPlanKind::commander};
    }
    return {};
}

static std::optional<AiPlan> choose_ai_action(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                   const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                   PlatformRandom& random, AiPolicy policy, PlanObservation* obs) {
    if (!position.countries.contains(country) || country_is_defeated_unchecked(position, country)) return {};
    const bool enhanced = uses_enhanced_ai(policy, battle.game_mode);
    const bool coord_handoff = definitions.ai_ablation.operator_trial.coord_handoff(country);
    const auto& nation = position.countries.at(country);
    const auto& order = nation.front;
    const bool world_command = policy == AiPolicy::enhanced && !battle.command_centers.empty();
    const bool directing = world_command && order.target >= 0;
    auto& tls_cache = tls_ai_plan_cache;
    std::vector<std::uint8_t> local_visible;
    std::span<const std::uint8_t> vis{};
    std::uint64_t vis_key = 0;
    const bool use_large_belief_cache = position.city_industry && position.tiles.size() > 4096;
    if (position.city_industry) {
        vis_key = compute_visibility_cache_key(position, definitions, country);
        if (!tls_cache.has_vis || tls_cache.vis_key != vis_key ||
            tls_cache.vis_country != country || tls_cache.vis_tile_count != position.tiles.size()) {
            tls_cache.visible = compute_theater_visibility(position, definitions, country);
            tls_cache.visible_tiles.clear();
            tls_cache.visible_tiles.reserve(tls_cache.visible.size() / 8);
            for (std::size_t i = 0; i < tls_cache.visible.size(); ++i) {
                if (tls_cache.visible[i] != 0) {
                    tls_cache.visible_tiles.push_back(static_cast<int>(i));
                }
            }
            tls_cache.has_vis = true;
            tls_cache.vis_key = vis_key;
            tls_cache.vis_country = country;
            tls_cache.vis_tile_count = position.tiles.size();
            tls_cache.has_belief = false;
            tls_cache.has_psec_scsa = false;
        }
        vis = tls_cache.visible;
    } else {
        vis = local_visible;
    }
    std::optional<TheaterBeliefState> local_belief_cache;
    const TheaterBeliefState* call_belief_ptr = nullptr;
    if (obs) { obs->visible = vis; obs->vis_key = vis_key; }
    const auto acquire_belief = [&]() -> const TheaterBeliefState* {
        if (!position.city_industry) return nullptr;
        if (call_belief_ptr != nullptr) return call_belief_ptr;
        if (use_large_belief_cache) {
            const std::uint64_t bkey =
                compute_belief_cache_key(position, definitions, battle, country, vis_key, tls_cache.visible_tiles);
            if (!tls_cache.has_belief || tls_cache.belief_key != bkey ||
                tls_cache.belief_country != country || tls_cache.belief_round != battle.round) {
                tls_cache.belief = build_theater_belief_state(position, definitions, battle, country, vis);
                tls_cache.has_belief = true;
                tls_cache.belief_key = bkey;
                tls_cache.belief_country = country;
                tls_cache.belief_round = battle.round;
            }
            call_belief_ptr = &tls_cache.belief;
            return call_belief_ptr;
        }
        if (!local_belief_cache) {
            local_belief_cache = build_theater_belief_state(position, definitions, battle, country, vis);
        }
        call_belief_ptr = &*local_belief_cache;
        return call_belief_ptr;
    };
    const auto get_belief = [&]() {
        const auto* belief = acquire_belief();
        if (obs && belief) obs->info_set_hash = belief->info_set_hash;
        return belief;
    };
    const auto get_contact_belief = [&]() -> const TheaterBeliefState* {
        if (!position.city_industry || nation.observed_contacts.empty()) return nullptr;
        return get_belief();
    };
    const bool oep_enabled = enhanced && position.city_industry && position.dynamic_battlefield &&
                             !definitions.ai_ablation.oep_tactics_disabled(country);

    // Under 1805 theater mode (`city_industry`), tactical planning and candidate scoring MUST NOT
    // mutate saved gameplay `PlatformRandom` (reserved strictly for settlement), while keeping
    // classic `!city_industry` original-EW4 RNG parity bit-exact.
    // STRICT FOG BOUNDARY: seed strictly from observer's own known state + read-only PlatformRandom
    // state — NEVER mix global `next_unit_identity` or hidden enemy state!
    PlatformRandom local_plan_random{};
    if (position.city_industry) {
        // A newly recruited unit's serial number also depends on earlier hidden spawns.
        // The trial retains identity for binding and omits it only from this local seed.
        const bool omit_ids = definitions.ai_ablation.operator_trial.plan_without_unit_ids(country);
        std::uint64_t seed_h = UINT64_C(0x517cc1b727220a95);
        mix_cache_hash(seed_h, static_cast<std::uint64_t>(battle.round));
        mix_cache_hash(seed_h, static_cast<std::uint64_t>(country + 1));
        mix_cache_hash(seed_h, static_cast<std::uint64_t>(nation.resources.money));
        mix_cache_hash(seed_h, static_cast<std::uint64_t>(nation.resources.industry));
        mix_cache_hash(seed_h, static_cast<std::uint64_t>(nation.resources.food));
        mix_cache_hash(seed_h, static_cast<std::uint64_t>(random.state().rear));
        for (const auto w : random.state().words) {
            mix_cache_hash(seed_h, static_cast<std::uint64_t>(w));
        }
        for (int tile : formation_tiles(position, country)) {
            const auto& u = position.tiles[static_cast<std::size_t>(tile)].unit;
            if (!u) continue;
            mix_cache_hash(seed_h, (static_cast<std::uint64_t>(tile) << 24) ^
                                   (static_cast<std::uint64_t>(u->strength & 65535) << 8) ^
                                   (static_cast<std::uint64_t>(u->movement & 127) << 1) ^
                                   (u->attack_blocked ? 1u : 0u));
            if (!omit_ids) mix_cache_hash(seed_h, u->identity);
        }
        const std::uint32_t local_seed = static_cast<std::uint32_t>((seed_h ^ (seed_h >> 32)) | 1u);
        if (omit_ids) note_operator(country, "local_plan_seed", local_seed);
        local_plan_random = PlatformRandom(local_seed);
    }
    PlatformRandom& plan_random = position.city_industry ? local_plan_random : random;

    if (world_command && oep_enabled && definitions.ai_ablation.operator_trial.surge(country) &&
        !definitions.ai_ablation.joint_tree_disabled(country) && nation.front.reserve_unit) {
        if (auto surge = plan_surge_continuation({position, definitions, country, battle.round, vis}, bounds, obs))
            return surge;
    }
    // The departing garrison may cross a sector boundary. Recruitment is
    // authorized and paid at the city, never at the garrison's next tile.
    const auto purchase_site = [&](const AiPlan& plan) {
        return plan.kind == AiPlanKind::move_card && definitions.cards.at(plan.card).kind == CardKind::recruit
                   ? plan.destination : plan.intermediate;
    };
    const auto purchase_sector = [&](const AiPlan& plan, int site) {
        if (CandidateDecision::active(country) && plan.kind == AiPlanKind::card && plan.card == 46)
            return card_sector(position, plan.card, site);
        return site_sector(position, site);
    };
    const auto reject_fort_purchase = [&](const AiPlan& candidate) {
        if (!position.city_industry || candidate.kind != AiPlanKind::card ||
            definitions.cards.at(candidate.card).kind != CardKind::fortress)
            return false;
        const bool has_city_or_port = std::any_of(
            nation.territory_order.begin(), nation.territory_order.end(), [&](int hex) {
                const auto& b = position.tiles[hex].construction;
                return b && b->type >= 0 && b->type <= 3;
            });
        return !has_city_or_port ||
               (world_command && ai_nearby_threat(position, definitions, candidate.intermediate, bounds, vis) == 0);
    };

    const auto relieve_sector_cities = [&](bool delegated_only, const char* obs_tag) -> std::optional<AiPlan> {
        if (!coord_handoff || !position.city_industry || nation.theater_directives.empty()) return {};
        for (int pass = 0; pass < 2; ++pass) {
            for (int tile : nation.territory_order) {
                const auto& cell = position.tiles[static_cast<std::size_t>(tile)];
                if (!cell.construction || cell.construction->type == 4 || cell.terrain_id == 1) continue;
                const bool high_prio = objective_value(cell) > 0;
                if ((pass == 0) != high_prio) continue;
                const int sec = site_sector(position, tile);
                if (delegated_only && sec == position.player_sector) continue;
                const auto dit = nation.theater_directives.find(sec);
                if (dit == nation.theater_directives.end()) continue;
                if (auto relief = relieve_besieged_city(position, definitions, country, tile, bounds, 0, vis)) {
                    if (!delegated_only || commands_unit(position, country, relief->source)) {
                        if (obs) obs->relief(obs_tag, dit->second, relief->source);
                        return relief;
                    }
                }
            }
        }
        return {};
    };
    const auto blocks_directive_desertion = [&](const AiPlan& p, const FrontOrder* ord) -> bool {
        if (!position.city_industry || !ord || ord->target < 0 ||
            p.kind != AiPlanKind::move_or_wait || p.source == p.intermediate) return false;
        const auto& dst_tile = position.tiles.at(p.intermediate);
        const bool hostile_cap = dst_tile.country && countries_hostile(position, country, *dst_tile.country) &&
            (!coord_handoff || dst_tile.construction.has_value() || dst_tile.objective == 1);
        const int d_before = position.grid.distance(p.source, ord->target);
        const int d_after = position.grid.distance(p.intermediate, ord->target);
        return !hostile_cap && d_before <= 22 && d_after > d_before;
    };

    if (position.player_sector >= 0 && !nation.ai_controlled) {
        if (position.delegated_turn) {
            // On Round 1, execute mobile sister-theater moves/attacks before production to preserve opening parity;
            // from Round 2+, relieve besieged sister cities and allow step-aside recruitment (`move_card`) BEFORE
            // `first_ai_unit` zeroes stationary city-garrison movement, matching full AI nations.
            if (position.city_industry && battle.round >= 2) {
                if (world_command) {
                    if (auto provisions = front_provisions(position, definitions, country)) return provisions;
                }
                if (enhanced && position.dynamic_battlefield) {
                    if (auto repair = plan_ai_repair(position, definitions, country, bounds, vis)) {
                        if (commands_site(position, country, repair->intermediate)) return repair;
                    }
                }
                for (const auto& [sector, dir] : nation.theater_directives) {
                    if (sector == position.player_sector) continue;
                    if (dir.mission == FrontMission::defend && dir.target >= 0) {
                        if (auto relief = relieve_besieged_city(position, definitions, country, dir.target, bounds, 0, vis)) {
                            if (commands_unit(position, country, relief->source)) {
                                if (obs) obs->relief("delegated_sector", dir, relief->source);
                                return relief;
                            }
                        }
                        if (coord_handoff) {
                            for (const auto reserve_id : dir.assigned_reserves) {
                                if (auto relief = relieve_besieged_city(position, definitions, country, dir.target, bounds,
                                                                        reserve_id, vis)) {
                                    if (commands_unit(position, country, relief->source)) {
                                        if (obs) obs->relief("delegated_sector", dir, relief->source);
                                        return relief;
                                    }
                                }
                            }
                        }
                    }
                }
                if (auto relief = relieve_sector_cities(true, "delegated_sector")) return relief;
                if (auto purchase = front_recruitment(position, definitions, country, order, vis, get_contact_belief())) return purchase;
                if (auto plan = plan_ai_production(position, definitions, country, bounds, plan_random, vis)) {
                    if (plan->kind == AiPlanKind::move_card) {
                        const auto& unit = position.tiles.at(plan->source).unit;
                        const bool reserve =
                            unit && (CandidateDecision::active(country)
                                         ? has_tactical_reserve_assignment(position, definitions, country, plan->source)
                                         : unit_reserved_in_directives(nation, unit->identity));
                        const bool sailing =
                            unit && unit->identity &&
                            (unit->identity == order.expedition_ship || unit->identity == order.expedition_transport);
                        if (plan->source != plan->intermediate &&
                            commands_unit(position, country, plan->source) &&
                            commands_site(position, country, plan->destination) &&
                            !reserve && !sailing &&
                            !reserve_ai_garrison(position, definitions, plan->source, directing, vis)) {
                            return plan;
                        }
                    } else if (plan->kind == AiPlanKind::card && !reject_fort_purchase(*plan) &&
                               can_play_card(position, definitions, country, plan->card, plan->intermediate)) {
                        return plan;
                    }
                }
            }
            if (const auto unit = first_ai_unit(position, country)) {
                const auto& u = *position.tiles.at(unit->source).unit;
                const TheaterDirective* consumed = nullptr;
                const auto dir_order = position.city_industry
                                           ? directive_front_order(position, definitions, country, u, obs ? &consumed : nullptr)
                                           : std::nullopt;
                const FrontOrder* del_order = dir_order ? &*dir_order : nullptr;
                if (obs) obs->receive(consumed ? "delegated_sector" : (del_order ? "national_front" : "none"),
                                      del_order, unit->source, consumed != nullptr);
                if (oep_enabled) {
                    if (auto oep = plan_oep_tactical_action(position, definitions, battle, country, bounds,
                                                            *unit, del_order, vis, get_belief())) {
                        if (commands_unit(position, country, oep->source)) {
                            if (obs) obs->planner_owner = "oep_tactics";
                            return oep;
                        }
                    }
                }
                if (auto plan = plan_ai_engagement(position, definitions, country, bounds, *unit,
                                                   del_order, vis, get_belief())) {
                    if (obs) obs->planner_owner = "engagement_fallback";
                    return plan;
                }
                if (obs) obs->planner_owner = "strategic_unit";
                auto plan = plan_ai_unit(position, definitions, country, bounds, plan_random, true, vis, get_belief());
                if (!plan || plan->kind == AiPlanKind::move_card)
                    return AiPlan{-1, unit->source, unit->source, -1, AiPlanKind::move_or_wait};
                if (blocks_directive_desertion(*plan, del_order)) {
                    return AiPlan{-1, plan->source, plan->source, -1, AiPlanKind::move_or_wait};
                }
                return plan;
            }
            if (!position.city_industry) return {};
            if (world_command) {
                if (auto provisions = front_provisions(position, definitions, country)) return provisions;
            }
            if (enhanced && position.dynamic_battlefield) {
                if (auto repair = plan_ai_repair(position, definitions, country, bounds, vis)) {
                    if (commands_site(position, country, repair->intermediate)) return repair;
                }
            }
            if (auto purchase = front_recruitment(position, definitions, country, order, vis, get_contact_belief())) return purchase;
            if (world_command) {
                if (auto investment = front_development(position, definitions, country, order)) return investment;
            }
            if (auto plan = plan_ai_production(position, definitions, country, bounds, plan_random, vis)) {
                if (plan->kind == AiPlanKind::card && !reject_fort_purchase(*plan) &&
                    can_play_card(position, definitions, country, plan->card, plan->intermediate)) {
                    return plan;
                }
            }
            if (enhanced && position.dynamic_battlefield) {
                if (auto fieldworks = plan_ai_fieldworks(position, definitions, country, bounds, battle.round, vis)) {
                    return fieldworks;
                }
            }
            if (auto plan = plan_ai_commander(position, definitions, battle, country)) return plan;
            if (world_command) {
                if (auto recovery = recover_field_army(position, definitions, battle, country, bounds, vis)) return recovery;
            }
            return {};
        }

        // Headless advisor (`tools/playthrough.cpp` advise()) planning strictly within human's player_sector.
        const FrontOrder psec_order = (position.city_industry && enhanced)
                                          ? ((order.target >= 0 && order.sector == position.player_sector)
                                                 ? order
                                                 : plan_player_sector_front(position, definitions, battle, country, vis,
                                                                            get_contact_belief()))
                                          : order;
        if (obs) obs->receive("local_advisor", &psec_order, -1);
        if (position.city_industry && enhanced) {
            if (world_command) {
                if (auto provisions = front_provisions(position, definitions, country)) return provisions;
            }
            if (position.dynamic_battlefield) {
                if (auto repair = plan_ai_repair(position, definitions, country, bounds, vis)) {
                    if (site_sector(position, repair->intermediate) == position.player_sector) return repair;
                }
            }
            if (psec_order.mission == FrontMission::defend && psec_order.target >= 0 &&
                site_sector(position, psec_order.target) == position.player_sector) {
                if (auto relief = relieve_besieged_city(position, definitions, country, psec_order.target, bounds, 0, vis)) {
                    if (commands_unit(position, country, relief->source)) {
                        if (obs) obs->planner_owner = "besieged_relief";
                        return relief;
                    }
                }
            }
            for (int tile : nation.territory_order) {
                if (site_sector(position, tile) != position.player_sector || !position.tiles[tile].construction) continue;
                if (auto relief = relieve_besieged_city(position, definitions, country, tile, bounds, 0, vis)) {
                    if (commands_unit(position, country, relief->source)) {
                        if (obs) {
                            obs->receive("local_city_relief", nullptr, relief->source);
                            obs->planner_owner = "besieged_relief";
                        }
                        return relief;
                    }
                }
            }
            if (auto purchase = front_recruitment(position, definitions, country, psec_order, vis, get_contact_belief())) return purchase;
            if (world_command) {
                if (auto investment = front_development(position, definitions, country, psec_order)) return investment;
            }
            if (auto plan = plan_ai_production(position, definitions, country, bounds, plan_random, vis)) {
                bool protect_psec_budget = false;
                if (world_command && psec_order.target >= 0) {
                    const int site = purchase_site(*plan);
                    const int dist = position.grid.distance(site, psec_order.target);
                    const auto site_funds = sector_funds(position, country, purchase_sector(*plan, site));
                    const bool abundant = site_funds.money >= 420 && site_funds.industry >= 110;
                    protect_psec_budget = !abundant &&
                                          (psec_order.mission == FrontMission::regroup || (dist > 14 && plan->card < 44));
                }
                if (!protect_psec_budget && !reject_fort_purchase(*plan)) {
                    if (plan->kind == AiPlanKind::move_card) {
                        const bool city_holder =
                            psec_order.target >= 0 && psec_order.mission == FrontMission::defend &&
                            plan->source == psec_order.target;
                        if (plan->source != plan->intermediate &&
                            commands_unit(position, country, plan->source) &&
                            commands_site(position, country, plan->destination) &&
                            !city_holder &&
                            !reserve_ai_garrison(position, definitions, plan->source, psec_order.target >= 0, vis)) {
                            return plan;
                        }
                    } else if (can_play_card(position, definitions, country, plan->card, plan->intermediate)) {
                        return plan;
                    }
                }
            }
            if (position.dynamic_battlefield) {
                if (auto fieldworks = plan_ai_fieldworks(position, definitions, country, bounds, battle.round, vis)) {
                    return fieldworks;
                }
            }
            if (auto plan = plan_ai_commander(position, definitions, battle, country)) return plan;
        }
        const auto unit = first_ai_unit(position, country);
        if (!unit) {
            if (position.city_industry && world_command)
                return recover_field_army(position, definitions, battle, country, bounds, vis);
            return {};
        }
        FrontOrder resolved_advisor_order = psec_order;
        std::optional<PsecScsaPlan> active_psec_scsa;
        const bool scsa_guarded = definitions.ai_ablation.operator_trial.coord_psec_scsa_guarded(country);
        if (definitions.ai_ablation.operator_trial.coord_psec_scsa(country) &&
            position.city_industry && enhanced && psec_order.target >= 0 && !battle.command_centers.empty()) {
            if (const auto* belief_ptr = get_belief()) {
                const auto& vis_vec = tls_cache.visible;
                if (use_large_belief_cache) {
                    // Key strictly on fog-visible state consumed by build_sector_summaries (excluding unit.movement /
                    // attack_blocked so wait-retries within a turn hit cache in O(1) while staying 100% stateless).
                    std::uint64_t skey = vis_key ^ UINT64_C(0x7f4a7c159e3779b9);
                    mix_cache_hash(skey, static_cast<std::uint64_t>(country + 1));
                    mix_cache_hash(skey, static_cast<std::uint64_t>(battle.round));
                    mix_cache_hash(skey, static_cast<std::uint64_t>(position.player_sector + 10));
                    mix_cache_hash(skey, static_cast<std::uint64_t>(static_cast<int>(psec_order.mission)));
                    mix_cache_hash(skey, static_cast<std::uint64_t>(static_cast<std::uint32_t>(psec_order.target)));
                    mix_cache_hash(skey, static_cast<std::uint64_t>(psec_order.issued_round));
                    mix_cache_hash(skey, psec_order.reserve_unit);
                    mix_cache_hash(skey, belief_ptr->info_set_hash);
                    if (definitions.ai_ablation.operator_trial.plan_without_unit_ids(country))
                        mix_cache_hash(skey, UINT64_C(0xdf1697f7c1002a81));
                    mix_cache_hash(skey, (definitions.ai_ablation.scsa_subfronts_disabled(country) ? 1ULL : 0ULL) |
                                             (definitions.ai_ablation.legacy_eval(country) ? 2ULL : 0ULL));
                    for (int vt : tls_cache.visible_tiles) {
                        const auto& vc = position.tiles[static_cast<std::size_t>(vt)];
                        if (vc.country) mix_cache_hash(skey, (static_cast<std::uint64_t>(vt) << 8) ^ static_cast<std::uint64_t>(*vc.country + 1));
                        if (vc.unit && vc.force_country()) {
                            mix_cache_hash(skey, vc.unit->identity ^ (static_cast<std::uint64_t>(vt) << 32) ^
                                                     (static_cast<std::uint64_t>(vc.unit->strength) << 16) ^
                                                     (vc.unit->transported ? 1ULL : 0ULL) ^
                                                     (vc.unit->turns_isolated > 0 ? 2ULL : 0ULL));
                        }
                    }
                    if (!tls_cache.has_psec_scsa || tls_cache.psec_scsa_key != skey) {
                        const std::uint64_t gkey = compute_static_geo_key(position);
                        if (!tls_cache.has_psec_geo || tls_cache.psec_geo_key != gkey) {
                            tls_cache.psec_land_comp = compute_dry_land_components(position);
                            tls_cache.psec_sea_topo = compute_sea_topology(position);
                            tls_cache.psec_geo_key = gkey;
                            tls_cache.has_psec_geo = true;
                        }
                        const auto built = build_psec_scsa_plan(position, definitions, battle, country, vis_vec,
                                                                *belief_ptr, psec_order, tls_cache.psec_land_comp,
                                                                tls_cache.psec_sea_topo);
                        tls_cache.has_psec_scsa = true;
                        tls_cache.psec_scsa_key = skey;
                        tls_cache.psec_scsa_active = built.active;
                        tls_cache.psec_scsa_primary_index = built.primary_index;
                        tls_cache.psec_scsa_orders = built.orders;
                        tls_cache.psec_scsa_land_comps = built.land_comps;
                        tls_cache.psec_scsa_threatened = built.subfront_threatened;
                        tls_cache.psec_scsa_unit_ids = built.unit_ids;
                    }
                    active_psec_scsa = PsecScsaPlan{tls_cache.psec_scsa_active, tls_cache.psec_scsa_primary_index,
                                                    tls_cache.psec_scsa_orders, tls_cache.psec_scsa_land_comps,
                                                    tls_cache.psec_scsa_threatened, tls_cache.psec_scsa_unit_ids};
                    if (const auto sub_ord = select_psec_scsa_order_for_unit(
                            position, definitions, battle, bounds, vis, psec_order, *active_psec_scsa, unit->source,
                            scsa_guarded)) {
                        resolved_advisor_order = *sub_ord;
                    }
                } else {
                    const auto land_comp = compute_dry_land_components(position);
                    const auto sea_topo = compute_sea_topology(position);
                    active_psec_scsa = build_psec_scsa_plan(position, definitions, battle, country, vis_vec,
                                                            *belief_ptr, psec_order, land_comp, sea_topo);
                    if (const auto sub_ord = select_psec_scsa_order_for_unit(
                            position, definitions, battle, bounds, vis, psec_order, *active_psec_scsa, unit->source,
                            scsa_guarded)) {
                        resolved_advisor_order = *sub_ord;
                    }
                }
            }
        }
        const FrontOrder* advisor_order =
            (position.city_industry && enhanced && resolved_advisor_order.target >= 0)
                ? &resolved_advisor_order
                : nullptr;
        if (obs) obs->receive("local_advisor", advisor_order, unit->source);
        if (oep_enabled) {
            if (auto oep = plan_oep_tactical_action(position, definitions, battle, country, bounds,
                                                    *unit, advisor_order, vis, get_belief())) {
                bool oep_reserve_conflict = false;
                if (scsa_guarded && active_psec_scsa &&
                    resolved_advisor_order.target != psec_order.target &&
                    oep->source != unit->source) {
                    if (const auto oep_ord = select_psec_scsa_order_for_unit(
                            position, definitions, battle, bounds, vis, psec_order, *active_psec_scsa,
                            oep->source, /*guarded=*/true)) {
                        oep_reserve_conflict = (oep_ord->target != resolved_advisor_order.target);
                    }
                }
                if (!oep_reserve_conflict && commands_unit(position, country, oep->source)) {
                    if (obs) obs->planner_owner = "oep_tactics";
                    return oep;
                }
            }
        }
        if (auto plan = plan_ai_engagement(position, definitions, country, bounds, *unit, advisor_order, vis, get_belief())) {
            if (obs) obs->planner_owner = "engagement_fallback";
            return plan;
        }
        if (obs) obs->planner_owner = "strategic_unit";
        auto plan = plan_ai_unit(position, definitions, country, bounds, plan_random, true, vis, get_belief());
        if (!plan || plan->kind == AiPlanKind::move_card)
            return AiPlan{-1, unit->source, unit->source, -1, AiPlanKind::move_or_wait};
        if (coord_handoff && blocks_directive_desertion(*plan, advisor_order))
            return AiPlan{-1, plan->source, plan->source, -1, AiPlanKind::move_or_wait};
        return plan;
    }

    if (world_command) {
        if (auto provisions = front_provisions(position,definitions,country)) return provisions;
    }
    // A high-priority theater may have no target while another sector still
    // needs relief or recruitment. Never pass a missing target to national planning.
    const bool local_only = !directing && world_command && position.city_industry && nation.ai_controlled &&
        definitions.ai_ablation.operator_trial.local_orders(country) &&
        std::any_of(nation.theater_directives.begin(), nation.theater_directives.end(), [&](const auto& entry) {
            const auto& d = entry.second;
            return d.reviewed_round == battle.round && d.target >= 0 && d.mission != FrontMission::regroup;
        });
    if (directing || local_only) {
        if (position.city_industry && !nation.theater_directives.empty()) {
            for (const auto& [sector, dir] : nation.theater_directives) {
                (void)sector;
                if (local_only && dir.reviewed_round != battle.round) continue;
                if (dir.mission == FrontMission::defend && dir.target >= 0) {
                    if (auto relief = relieve_besieged_city(position, definitions, country, dir.target, bounds, 0, vis)) {
                        if (obs) obs->relief("joint_tree", dir, relief->source);
                        return relief;
                    }
                    for (const auto reserve_id : dir.assigned_reserves) {
                        if (auto relief = relieve_besieged_city(position, definitions, country, dir.target, bounds,
                                                                reserve_id, vis)) {
                            if (obs) obs->relief("joint_tree", dir, relief->source);
                            return relief;
                        }
                    }
                }
            }
            if (!local_only) {
                if (auto relief = relieve_sector_cities(false, "joint_tree")) return relief;
            }
        }
        if (directing && order.mission == FrontMission::defend) {
            if (auto relief = relieve_besieged_city(position,definitions,country,order.target,bounds,0,vis)) {
                if (obs) { obs->receive("national_front", &order, relief->source); obs->planner_owner = "besieged_relief"; }
                return relief;
            }
        }
        // The named formation gets first entry into a besieged rear city.
        // Otherwise recruitment can fill the vacancy between the two moves.
        if (directing && order.reserve_city >= 0 && order.reserve_unit) {
            if (auto relief = relieve_besieged_city(position,definitions,country,order.reserve_city,bounds,order.reserve_unit,vis)) {
                if (obs) { obs->receive("national_front", &order, relief->source); obs->planner_owner = "besieged_relief"; }
                return relief;
            }
        }
        if (!position.city_industry) {
            if (auto supply = front_equipment(position,definitions,country,order)) return supply;
        }
        if (auto purchase = front_recruitment(position, definitions, country, order, vis, get_contact_belief(),
                                              local_only ? battle.round : -1)) return purchase;
    }
    if (enhanced && position.dynamic_battlefield) {
        if (auto repair = plan_ai_repair(position, definitions, country, bounds, vis)) return repair;
    }
    if (directing) {
        if (auto investment = front_development(position,definitions,country,order)) return investment;
    }
    if (auto plan = plan_ai_production(position, definitions, country, bounds, plan_random, vis)) {
        if (!enhanced) return plan;
        bool protect_budget = false;
        if (directing) {
            const int site = purchase_site(*plan);
            int nearest_target_dist = position.grid.distance(site, order.target);
            FrontMission governing_mission = order.mission;
            if (position.city_industry && !nation.theater_directives.empty()) {
                const int site_sec = purchase_sector(*plan, site);
                if (const auto dir_it = nation.theater_directives.find(site_sec);
                    dir_it != nation.theater_directives.end() && dir_it->second.target >= 0) {
                    nearest_target_dist = position.grid.distance(site, dir_it->second.target);
                    governing_mission = dir_it->second.mission;
                }
            }
            const int max_range = position.city_industry ? 14 : 12;
            const auto site_funds = position.city_industry
                ? sector_funds(position, country, purchase_sector(*plan, site))
                : nation.resources;
            const bool abundant_war_chest =
                position.city_industry && site_funds.money >= 420 && site_funds.industry >= 110;
            protect_budget = !abundant_war_chest &&
                             (governing_mission == FrontMission::regroup ||
                              (nearest_target_dist > max_range && plan->card < 44));
        }
        // Without a front, an isolated nation can still build a fort where enemy forces are active.
        // Empty coastline alone supplies neither revenue nor a reason to spend its treasury.
        const bool idle_fort = reject_fort_purchase(*plan) ||
            (world_command && !directing && plan->kind == AiPlanKind::card &&
             definitions.cards.at(plan->card).kind == CardKind::fortress &&
             ai_nearby_threat(position,definitions,plan->intermediate,bounds,vis) == 0);
        if (!protect_budget && !idle_fort) {
            if (plan->kind == AiPlanKind::move_card) {
                const bool city_holder = directing && order.mission == FrontMission::defend && plan->source == order.target;
                const auto& unit=position.tiles.at(plan->source).unit;
                const bool assigned = unit && position.city_industry && unit_reserved_in_directives(nation, unit->identity);
                const bool reserve = CandidateDecision::active(country) && assigned
                    ? has_tactical_reserve_assignment(position, definitions, country, plan->source)
                    : directing && unit && (assigned || (order.reserve_unit != 0 && unit->identity == order.reserve_unit &&
                                                          position.tiles.at(order.reserve_city).country == country));
                const bool sailing=directing && unit && unit->identity &&
                    (unit->identity==order.expedition_ship || unit->identity==order.expedition_transport);
                if (!city_holder && !reserve && !sailing && !reserve_ai_garrison(position, definitions, plan->source,directing,vis)) return plan;
            } else if (can_play_card(position, definitions, country, plan->card, plan->intermediate)) return plan;
        }
    }
    if (auto plan = plan_ai_commander(position, definitions, battle, country)) return plan;
    if (enhanced && position.dynamic_battlefield) {
        if (auto fieldworks = plan_ai_fieldworks(position, definitions, country, bounds, battle.round, vis)) return fieldworks;
    }
    // The national front may mirror a primary assignment saved under older
    // eligibility rules. Do not restore a rejected binding on tactical fallback.
    // Independent rear cover and surge (second reserve) have different contracts.
    const auto tactical_order = [&](int tile, std::optional<FrontOrder>& local) -> const FrontOrder* {
        if (local) return &*local;
        if (!directing) return nullptr;
        if (!position.city_industry || !definitions.ai_ablation.operator_trial.reserve_scope_only(country) ||
            !order.reserve_unit || order.reserve_city != order.target) return &order;
        const auto& actor = position.tiles.at(tile).unit;
        if (!actor || actor->identity != order.reserve_unit) return &order;
        const auto it = nation.theater_directives.find(order.sector);
        if (it == nation.theater_directives.end()) return &order;
        const auto& task = it->second;
        if (task.target != order.target || task.mission != order.mission || task.assigned_reserves.empty() ||
            task.assigned_reserves.front() != actor->identity ||
            has_tactical_reserve_assignment(position, definitions, country, tile, &task)) return &order;
        local = order;
        local->reserve_city = -1;
        local->reserve_unit = 0;
        return &*local;
    };
    if (enhanced) {
        const auto unit = first_ai_unit(position, country);
        if (!unit) {
            if (world_command) return recover_field_army(position,definitions,battle,country,bounds,vis);
            return {};
        }
        const TheaterDirective* consumed = nullptr;
        auto dir_order = position.city_industry && !nation.theater_directives.empty()
                                   ? directive_front_order(position, definitions, country,
                                                           *position.tiles.at(unit->source).unit, obs ? &consumed : nullptr)
                                   : std::nullopt;
        const auto* active_order = tactical_order(unit->source, dir_order);
        if (obs) obs->receive(consumed ? "joint_tree" : (active_order ? "national_front" : "none"),
                              active_order, unit->source, consumed != nullptr);
        if (active_order && active_order->expedition_transport != 0 && definitions.cards.contains(46)) {
            const auto& lead_u = *position.tiles.at(unit->source).unit;
            if (!lead_u.transported && lead_u.identity == active_order->expedition_transport &&
                can_play_card(position, definitions, country, 46, unit->source)) {
                const std::array<int, 1> single_landing{unit->source};
                if (const auto ca = coastal_assignment(position, definitions, country, unit->source,
                                                       *active_order, single_landing, vis, get_belief());
                    ca && ca->embark_transport) {
                    return AiPlan{46, unit->source, unit->source, unit->source, AiPlanKind::card};
                }
            }
        }
        if (oep_enabled) {
            if (auto oep = plan_oep_tactical_action(position, definitions, battle, country, bounds,
                                                    *unit, active_order, vis, get_belief())) {
                if (obs) obs->planner_owner = "oep_tactics";
                return oep;
            }
        }
        if (auto plan = plan_ai_engagement(position, definitions, country, bounds, *unit, active_order, vis, get_belief())) {
            if (obs) obs->planner_owner = "engagement_fallback";
            return plan;
        }
    }
    if (obs) obs->planner_owner = "strategic_unit";
    auto strategic = plan_ai_unit(position, definitions, country, bounds, plan_random, world_command, vis, get_belief());
    if (enhanced && strategic && strategic->kind == AiPlanKind::move_card &&
        strategic->source == strategic->intermediate &&
        !can_play_card(position, definitions, country, strategic->card, strategic->destination))
        return AiPlan{-1, strategic->source, strategic->source, -1, AiPlanKind::move_or_wait};
    if (enhanced && position.city_industry && strategic &&
        strategic->kind == AiPlanKind::move_or_wait && strategic->source != strategic->intermediate &&
        position.tiles.at(strategic->source).unit) {
        const TheaterDirective* consumed = nullptr;
        auto dir_order = !nation.theater_directives.empty()
                                   ? directive_front_order(position, definitions, country,
                                                           *position.tiles.at(strategic->source).unit, obs ? &consumed : nullptr)
                                   : std::nullopt;
        const auto* active_ord = tactical_order(strategic->source, dir_order);
        if (obs) obs->receive(consumed ? "joint_tree" : (active_ord ? "national_front" : "none"),
                              active_ord, obs->anchor, consumed != nullptr);
        if (blocks_directive_desertion(*strategic, active_ord)) {
            return AiPlan{-1, strategic->source, strategic->source, -1, AiPlanKind::move_or_wait};
        }
    }
    return strategic;
}
std::optional<AiPlan> plan_ai_action(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                   const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                   PlatformRandom& random, AiPolicy policy) {
    // Also covers direct enhanced planning on an advisor's private copy.
    const CandidateDecision decision_scope(country, candidate_theater_policy(position, battle, policy));
    if (!decision_observer) return choose_ai_action(position, definitions, battle, country, bounds, random, policy, nullptr);
    PlanObservation observation;
    auto result = choose_ai_action(position, definitions, battle, country, bounds, random, policy, &observation);
    decision_observer->opportunity(position, definitions, country, observation, result);
    return result;
}
const TheaterBeliefState* last_ai_plan_cached_belief() noexcept {
    return tls_ai_plan_cache.has_belief ? &tls_ai_plan_cache.belief : nullptr;
}

} // namespace ew4::rules
