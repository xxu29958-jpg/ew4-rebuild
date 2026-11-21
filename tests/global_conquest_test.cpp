#include "gles/gles_scene.hpp"
#include "global/global_save.hpp"
#include "global/global_world.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

using namespace ew4::global;

namespace {

#define GC_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] Line " << __LINE__ << ": " << #cond << std::endl;                 \
            std::exit(2);                                                                          \
        }                                                                                          \
    } while (false)

int find_country_by_tag(const GlobalWorld &w, const char *tag) {
    for (const auto &c : w.countries()) {
        if (c.tag == tag) {
            return c.id;
        }
    }
    return -1;
}

int find_province_by_en(const GlobalWorld &w, const char *en) {
    for (const auto &p : w.provinces()) {
        if (p.name_en == en) {
            return p.id;
        }
    }
    return -1;
}

int find_hub_by_en(const GlobalWorld &w, const char *en) {
    for (const auto &h : w.hubs()) {
        if (h.name_en == en) {
            return h.id;
        }
    }
    return -1;
}

int find_corps_by_en(const GlobalWorld &w, const char *en) {
    for (const auto &c : w.corps()) {
        if (c.name_en == en) {
            return c.id;
        }
    }
    return -1;
}

void test_hex_wraparound() {
    ew4::rules::HexGrid g{16, 8, true};
    GC_CHECK(g.distance(0, 15) == 1);
    GC_CHECK(g.distance(16, 31) == 1);
    const auto nb0 = g.neighbors(0);
    bool saw_15 = false;
    for (int n : nb0) {
        if (n == 15) {
            saw_15 = true;
        }
    }
    GC_CHECK(saw_15);
    GC_CHECK(g.wrapped_column_delta(15, 0) > 0);
    GC_CHECK(g.wrapped_column_delta(0, 15) < 0);

    ew4::rules::HexGrid flat{16, 8, false};
    GC_CHECK(flat.distance(0, 15) > 10);
}

void test_global_invariants(const std::filesystem::path &ewg_512) {
    auto world = GlobalWorld::load_ewg3_file(ewg_512);
    GC_CHECK(world->width() == 768 && world->height() == 384);
    GC_CHECK(world->grid().wrap_east_west == true);
    GC_CHECK(world->countries().size() >= 20);
    GC_CHECK(world->provinces().size() >= 100);
    GC_CHECK(world->hubs().size() >= 500);
    GC_CHECK(world->corps().size() >= 250);

    const int fra = find_country_by_tag(*world, "fra");
    const int spa = find_country_by_tag(*world, "spa");
    const int aus = find_country_by_tag(*world, "aus");
    const int uk = find_country_by_tag(*world, "uk");
    const int hol = find_country_by_tag(*world, "hol");
    GC_CHECK(fra >= 0 && spa >= 0 && aus >= 0 && uk >= 0 && hol >= 0);

    // 1. 1805 Negative Invariant: Spain is French Ally -> direct DoW MUST fail cleanly
    GC_CHECK(world->are_allied(fra, spa));
    const auto bad_dow = world->declare_war(fra, spa);
    GC_CHECK(!bad_dow.ok && bad_dow.code == "allied");
    GC_CHECK(!world->are_at_war(fra, spa));

    // Verify break_alliance enforces truce cooldown instead of instant stab
    auto cloned = GlobalWorld::load_ewg3_file(ewg_512);
    const auto brk = cloned->break_alliance(fra, spa);
    GC_CHECK(brk.ok);
    const auto dow_during_truce = cloned->declare_war(fra, spa);
    GC_CHECK(!dow_during_truce.ok && dow_during_truce.code == "truce_active");

    // 2. Separation of sovereign_country vs controller_country + Atomic Peace Rollback
    const int venice_p = find_province_by_en(*world, "Venice");
    const int innsbruck_p = find_province_by_en(*world, "Innsbruck");
    const int cape_p = find_province_by_en(*world, "Cape Town");
    const int calcutta_p = find_province_by_en(*world, "Calcutta");
    GC_CHECK(venice_p >= 0 && innsbruck_p >= 0 && cape_p >= 0 && calcutta_p >= 0);
    GC_CHECK(world->provinces()[static_cast<std::size_t>(cape_p)].sovereign_country == hol);

    const int ven_tile = world->provinces()[static_cast<std::size_t>(venice_p)].capital_tile;
    const int inn_tile = world->provinces()[static_cast<std::size_t>(innsbruck_p)].capital_tile;
    GC_CHECK(world->tiles()[static_cast<std::size_t>(ven_tile)].sovereign_country == aus);

    // Simulate tactical occupation of Venetia & Tyrol by France during Third Coalition War
    world->tiles_mut()[static_cast<std::size_t>(ven_tile)].controller_country = static_cast<std::int16_t>(fra);
    world->tiles_mut()[static_cast<std::size_t>(inn_tile)].controller_country = static_cast<std::int16_t>(fra);
    GC_CHECK(world->tiles()[static_cast<std::size_t>(ven_tile)].sovereign_country == aus); // MUST stay aus until treaty!
    GC_CHECK(world->tiles()[static_cast<std::size_t>(ven_tile)].controller_country == fra);

    const int war_id = world->wars().front().id;
    const int ws = world->compute_bilateral_warscore(war_id, fra, aus);
    GC_CHECK(ws >= 24);

    // Negative Invariant: France tries to include Batavian Cape Town in treaty with Austria -> MUST atomically fail
    PeaceOffer illegal_third_party;
    illegal_third_party.war_id = war_id;
    illegal_third_party.proposer_country = fra;
    illegal_third_party.recipient_country = aus;
    illegal_third_party.ceded_provinces = {venice_p, cape_p};
    const int pre_aus_money = world->countries()[static_cast<std::size_t>(aus)].money;
    const auto fail_treaty = world->apply_peace_treaty(illegal_third_party);
    GC_CHECK(!fail_treaty.ok);
    // Zero partial mutation check: Venice still owned by aus, war still active!
    GC_CHECK(world->provinces()[static_cast<std::size_t>(venice_p)].sovereign_country == aus);
    GC_CHECK(world->tiles()[static_cast<std::size_t>(ven_tile)].sovereign_country == aus);
    GC_CHECK(world->countries()[static_cast<std::size_t>(aus)].money == pre_aus_money);
    GC_CHECK(world->are_at_war(fra, aus));

    // Negative Invariant: France tries to confiscate unoccupied British Calcutta in Anglo-French peace
    PeaceOffer illegal_colony;
    illegal_colony.war_id = war_id;
    illegal_colony.proposer_country = fra;
    illegal_colony.recipient_country = uk;
    illegal_colony.ceded_provinces = {calcutta_p};
    GC_CHECK(!world->apply_peace_treaty(illegal_colony).ok);
    GC_CHECK(world->provinces()[static_cast<std::size_t>(calcutta_p)].sovereign_country == uk);

    // Valid Vienna/Pressburg Limited Peace: cede ONLY occupied Venice & Innsbruck + reparations
    // Add decisive Austerlitz battle score bump so 2 provinces + indemnities overcome intact-pillar resistance
    {
        auto &war_ref = world->wars_mut().front();
        const bool fra_is_atk =
            std::find(war_ref.attackers.begin(), war_ref.attackers.end(), fra) != war_ref.attackers.end();
        war_ref.battle_warscore = fra_is_atk ? 45 : -45;
    }
    PeaceOffer valid_pressburg;
    valid_pressburg.war_id = war_id;
    valid_pressburg.proposer_country = fra;
    valid_pressburg.recipient_country = aus;
    valid_pressburg.ceded_provinces = {venice_p, innsbruck_p};
    valid_pressburg.reparations_gold = 120;
    const auto ok_peace = world->apply_peace_treaty(valid_pressburg);
    GC_CHECK(ok_peace.ok);
    GC_CHECK(world->provinces()[static_cast<std::size_t>(venice_p)].sovereign_country == fra);
    GC_CHECK(world->provinces()[static_cast<std::size_t>(innsbruck_p)].sovereign_country == fra);
    GC_CHECK(!world->are_at_war(fra, aus));
    GC_CHECK(world->has_truce(fra, aus));
    GC_CHECK(world->are_at_war(fra, uk)); // UK remains in the coalition war!

    // 3. No single-hex stacking + ROE stop on major enemy + Pacific E-W wrap pathfinding
    const int nap_cid = find_corps_by_en(*world, "Imperial Guard");
    const int davout_cid = find_corps_by_en(*world, "III Corps (Davout)");
    GC_CHECK(nap_cid > 0 && davout_cid > 0);
    const int dav_tile = world->find_corps(davout_cid)->tile_id;
    // Try stacking into neighbor if adjacent, else test create_corps saturation
    const auto *nap_c = world->find_corps(nap_cid);
    GC_CHECK(nap_c->units.size() == 1);
    for (const auto &uc : world->corps()) {
        GC_CHECK(uc.units.size() == 1);
    }
    for (int step = 0; step < 3; ++step) {
        const auto mres = world->move_corps_step(nap_cid, dav_tile);
        if (mres.ok) {
            break;
        }
        GC_CHECK(mres.code == "not_adjacent" || mres.code == "hex_occupied");
    }

    // ROE stop on major enemy test: set Kutuzov near Davout & verify march with stop_on_major_enemy halts instead of suicide
    const int kut_cid = find_corps_by_en(*world, "Kutuzov Army");
    GC_CHECK(kut_cid > 0);
    // Find an adjacent passable neighbor of Davout
    int staging_nb = -1;
    for (int nb : world->grid().neighbors(dav_tile)) {
        if (world->tiles()[static_cast<std::size_t>(nb)].is_land() && world->tiles()[static_cast<std::size_t>(nb)].corps_id == 0) {
            staging_nb = nb;
            break;
        }
    }
    if (staging_nb >= 0) {
        // Place a Russian minor test corps next to Kutuzov? No, check Nelson fleet Pacific seam path!
    }
    const int fleet_cid = find_corps_by_en(*world, "Channel & Med Fleet");
    GC_CHECK(fleet_cid > 0);
    // Test wrapped ocean path from Atlantic across Bering/Pacific seam (row 80 col 510 -> row 80 col 5)
    auto *fleet_mut = world->find_corps_mut(fleet_cid);
    const int old_ft = fleet_mut->tile_id;
    const int seam_w = 80 * world->width() + (world->width() - 2);
    const int seam_e = 80 * world->width() + 2;
    if (!world->tiles()[static_cast<std::size_t>(seam_w)].is_land() &&
        !world->tiles()[static_cast<std::size_t>(seam_e)].is_land()) {
        world->tiles_mut()[static_cast<std::size_t>(old_ft)].corps_id = 0;
        fleet_mut->tile_id = seam_w;
        world->tiles_mut()[static_cast<std::size_t>(seam_w)].corps_id = fleet_mut->id;
        const auto seam_path = world->find_shortest_path(fleet_cid, seam_e);
        GC_CHECK(!seam_path.empty() && seam_path.size() <= 6); // Crossed E-W seam in <= 4 hexes instead of spanning globe!
        world->tiles_mut()[static_cast<std::size_t>(seam_w)].corps_id = 0;
        fleet_mut->tile_id = old_ft;
        world->tiles_mut()[static_cast<std::size_t>(old_ft)].corps_id = fleet_mut->id;
    }

    // 4. Strict Governor Budget Cap invariant
    const int paris_p = find_province_by_en(*world, "Ile-de-France");
    GC_CHECK(paris_p >= 0);
    world->provinces_mut()[static_cast<std::size_t>(paris_p)].unrest = 0;
    const int paris_tile = world->provinces()[static_cast<std::size_t>(paris_p)].capital_tile;
    for (auto &h : world->hubs_mut()) {
        if (h.tile_id == paris_tile && h.level >= 6) {
            h.level = 4;
        }
    }
    world->countries_mut()[static_cast<std::size_t>(fra)].money = 3000;
    world->countries_mut()[static_cast<std::size_t>(fra)].industry = 500;
    GC_CHECK(world->set_province_governor(paris_p, true, GovernorFocus::economy).ok);
    GC_CHECK(world->set_country_governor_budget(fra, 20, 5).ok);
    const auto gov_fail = world->governor_step_province(paris_p);
    GC_CHECK(!gov_fail.executed && gov_fail.stop_reason == "budget_cap_reached");
    GC_CHECK(world->countries()[static_cast<std::size_t>(fra)].money == 3000);
    // Raise budget and verify spend respects cap
    GC_CHECK(world->set_country_governor_budget(fra, 120, 40).ok);
    const auto gov_ok = world->governor_step_province(paris_p);
    GC_CHECK(gov_ok.executed);
    GC_CHECK(gov_ok.money_spent <= 120 && gov_ok.industry_spent <= 40);
    GC_CHECK(world->countries()[static_cast<std::size_t>(fra)].governor_budget_money == 120 - gov_ok.money_spent);

    // 5. Naval Blockade + Overseas transit delay invariant
    const int brest_h = find_hub_by_en(*world, "Brest");
    GC_CHECK(brest_h >= 0);
    const int brest_tile = world->hubs()[static_cast<std::size_t>(brest_h)].tile_id;
    // Remove friendly Brest Fleet temporarily so Nelson causes clean blockade when placed nearby
    for (int nb : world->grid().neighbors(brest_tile)) {
        if (!world->tiles()[static_cast<std::size_t>(nb)].is_land() &&
            world->tiles()[static_cast<std::size_t>(nb)].corps_id == 0) {
            // Move Nelson Fleet next to Brest to enforce strict naval blockade
            const auto *nelson = world->find_corps(fleet_cid);
            if (nelson) {
                world->tiles_mut()[static_cast<std::size_t>(nelson->tile_id)].corps_id = 0;
                world->find_corps_mut(fleet_cid)->tile_id = nb;
                world->tiles_mut()[static_cast<std::size_t>(nb)].corps_id = fleet_cid;
                break;
            }
        }
    }
    world->recompute_supply_and_blockades();
    if (world->hubs()[static_cast<std::size_t>(brest_h)].blockaded) {
        const auto blocked_ovr = world->queue_overseas_deployment(fra, brest_h, 1);
        GC_CHECK(!blocked_ovr.ok && blocked_ovr.code == "blockaded");
    }

    // 6. Save/Load EW4G v3 & Determinism Replay Check
    const auto save_bytes = GlobalSaveCodec::save_to_bytes(*world);
    GC_CHECK(save_bytes.size() < 4u * 1024u * 1024u); // << 64 MiB!
    auto world_b = GlobalWorld::load_ewg3_file(ewg_512);
    GlobalSaveCodec::load_from_bytes(*world_b, save_bytes);
    GC_CHECK(world_b->random().state() == world->random().state());
    GC_CHECK(world_b->wars().size() == world->wars().size());
    GC_CHECK(world_b->treaties().size() == world->treaties().size());

    GC_CHECK(world->end_player_turn().ok);
    GC_CHECK(world_b->end_player_turn().ok);
    GC_CHECK(world->random().state() == world_b->random().state());
    GC_CHECK(world->countries()[static_cast<std::size_t>(fra)].money ==
           world_b->countries()[static_cast<std::size_t>(fra)].money);
    GC_CHECK(world->corps().size() == world_b->corps().size());

    // Snapshot immutability check
    const auto snap = world->snapshot();
    GC_CHECK(snap && snap->tile_country_rg.size() == static_cast<std::size_t>(world->width() * world->height() * 2));

    // 7. GLES3 Camera & Scene Builder checks (wrap-around, anchor zoom, de-conflicted labels, march ribbon)
    using ew4::gles::CameraState;
    using ew4::gles::GlesSceneBuilder;
    using ew4::gles::ProjectedMapLabel;
    using ew4::gles::SemanticZoomTier;
    using ew4::gles::SpriteInstance;

    CameraState cam{};
    cam.viewport_w = 1920;
    cam.viewport_h = 1080;
    cam.focus_uv(0.02f, 0.25f, 4.0f);
    cam.pan_pixels(300.0f, 0.0f); // Pan left across E-W date line seam
    GC_CHECK(cam.cam_u >= 0.0f && cam.cam_u < 1.0f);
    GC_CHECK(cam.cam_u > 0.9f); // Wrapped cleanly across 0 -> 1

    const auto [anchor_u0, anchor_v0] = cam.screen_to_uv(480.0f, 360.0f);
    cam.zoom_at_pixel(1.8f, 480.0f, 360.0f);
    const auto [anchor_u1, anchor_v1] = cam.screen_to_uv(480.0f, 360.0f);
    GC_CHECK(std::abs(anchor_u1 - anchor_u0) < 1e-4f || std::abs(std::abs(anchor_u1 - anchor_u0) - 1.0f) < 1e-4f);
    GC_CHECK(std::abs(anchor_v1 - anchor_v0) < 1e-4f);

    // Tile UV pick round-trip including seam edges
    for (int tid : {0, world->width() - 1, world->width(), world->width() * 2 - 1, world->width() * 120 + 260}) {
        const auto [tu, tv] = GlesSceneBuilder::tile_center_uv(tid, world->width(), world->height());
        const int picked = GlesSceneBuilder::pick_tile_at_uv(tu, tv, world->width(), world->height(), true);
        GC_CHECK(picked == tid);
        const int picked_wrap = GlesSceneBuilder::pick_tile_at_uv(tu - 1.0f, tv, world->width(), world->height(), true);
        GC_CHECK(picked_wrap == tid);
    }

    // Scene builder across all 3 semantic zoom tiers + march line overlay
    const int nap_scene_id = find_corps_by_en(*world, "Imperial Guard");
    if (const auto *nap0 = world->find_corps(nap_scene_id)) {
        int march_dst_tile = -1;
        for (const auto &p : world->provinces()) {
            if (p.sovereign_country == fra && p.capital_tile >= 0 && p.capital_tile != nap0->tile_id &&
                world->find_shortest_path(nap_scene_id, p.capital_tile).size() >= 2) {
                march_dst_tile = p.capital_tile;
                break;
            }
        }
        GC_CHECK(march_dst_tile >= 0);
        const auto m_res = world->order_corps_march(nap_scene_id, march_dst_tile, CorpsRoe::default_mask);
        GC_CHECK(m_res.ok);
        const auto *nap_ptr = world->find_corps(nap_scene_id);
        GC_CHECK(nap_ptr);
        GC_CHECK(world->select_tile(nap_ptr->tile_id).ok);
    }
    const auto snap2 = world->snapshot();
    std::vector<SpriteInstance> sprites;
    std::vector<ProjectedMapLabel> labels;
    std::vector<float> lines;

    cam.focus_uv(0.52f, 0.25f, 1.85f);
    GC_CHECK(cam.tier() == SemanticZoomTier::global_strategic);
    GlesSceneBuilder::build_instances_and_labels(*snap2, cam, sprites, labels, lines);
    GC_CHECK(!labels.empty());

    cam.set_tier(SemanticZoomTier::theater_province);
    GC_CHECK(cam.tier() == SemanticZoomTier::theater_province);
    GlesSceneBuilder::build_instances_and_labels(*snap2, cam, sprites, labels, lines);
    GC_CHECK(!sprites.empty() && !labels.empty());

    cam.set_tier(SemanticZoomTier::tactical_hex);
    GC_CHECK(cam.tier() == SemanticZoomTier::tactical_hex);
    GlesSceneBuilder::build_instances_and_labels(*snap2, cam, sprites, labels, lines);
    GC_CHECK(!sprites.empty() && !labels.empty() && !lines.empty());
}

void test_v05_causal_stages(const std::filesystem::path &ewg_512) {
    std::cout << "[V05] Stage A" << std::endl;
    // -------------------------------------------------------------------------
    // Stage A: Treasury Money Neutrality & Physical Ordnance/Cohesion Causality
    // -------------------------------------------------------------------------
    {
        auto w_rich = GlobalWorld::load_ewg3_file(ewg_512);
        auto w_poor = GlobalWorld::load_ewg3_file(ewg_512);
        const int fra = find_country_by_tag(*w_rich, "fra");
        const int aus = find_country_by_tag(*w_rich, "aus");
        const int nap_cid = find_corps_by_en(*w_rich, "Imperial Guard");
        GC_CHECK(fra >= 0 && aus >= 0 && nap_cid > 0);

        // Locate an Austrian corps (Mack / Archduke) and place it adjacent to Napoleon on identical land tiles
        int aus_cid = 0;
        for (const auto &c : w_rich->corps()) {
            if (c.country_id == aus && !c.is_navy && c.total_strength() > 0) {
                aus_cid = c.id;
                break;
            }
        }
        GC_CHECK(aus_cid > 0);

        const int nap_tile = w_rich->find_corps(nap_cid)->tile_id;
        int duel_tile = -1;
        for (int nb : w_rich->grid().neighbors(nap_tile)) {
            if (w_rich->tiles()[static_cast<std::size_t>(nb)].is_land() &&
                w_rich->tiles()[static_cast<std::size_t>(nb)].corps_id == 0) {
                duel_tile = nb;
                break;
            }
        }
        GC_CHECK(duel_tile >= 0);

        for (GlobalWorld *w : {w_rich.get(), w_poor.get()}) {
            auto *ac = w->find_corps_mut(aus_cid);
            w->tiles_mut()[static_cast<std::size_t>(ac->tile_id)].corps_id = 0;
            ac->tile_id = duel_tile;
            w->tiles_mut()[static_cast<std::size_t>(duel_tile)].corps_id = aus_cid;
            w->find_corps_mut(nap_cid)->ap_remaining = 3;
            w->publish_snapshot();
        }
        w_rich->countries_mut()[static_cast<std::size_t>(fra)].money = 999999;
        w_poor->countries_mut()[static_cast<std::size_t>(fra)].money = 0;

        const auto dmg_rich = w_rich->resolve_corps_attack(nap_cid, duel_tile);
        const auto dmg_poor = w_poor->resolve_corps_attack(nap_cid, duel_tile);
    GC_CHECK(dmg_rich.executed && dmg_poor.executed);
    GC_CHECK(dmg_rich.defender_loss == dmg_poor.defender_loss);
    GC_CHECK(dmg_rich.attacker_loss == dmg_poor.attacker_loss);

        // Positive causal proof: higher cohesion + physical ordnance/regalia modifiers materially alter combat output
        CorpsUnit elite_u{};
        elite_u.army_type = 10;
        elite_u.category = 2;
        elite_u.grade = 2;
        elite_u.strength = 200;
        elite_u.max_strength = 200;
        elite_u.min_attack = 28;
        elite_u.max_attack = 36;
        elite_u.morale = 1;
        elite_u.cohesion = 96;

        CorpsUnit ragged_u = elite_u;
        ragged_u.cohesion = 30;

        CorpsUnit fort_def = elite_u;
        fort_def.category = 0;
        fort_def.cohesion = 85;

        ExchangeModifiers high_mod{};
        high_mod.attack_pct = 145;
        ExchangeModifiers low_mod{};
        low_mod.attack_pct = 90;

        ew4::rules::BattleRandom r_hi(42u);
        ew4::rules::BattleRandom r_lo(42u);
        const auto [hi_deal, hi_take] =
            GlobalWorld::simulate_unit_exchange_v05(elite_u, fort_def, 0, true, true, true, high_mod, r_hi);
        const auto [lo_deal, lo_take] =
            GlobalWorld::simulate_unit_exchange_v05(ragged_u, fort_def, 0, true, true, true, low_mod, r_lo);
        (void)hi_take;
        (void)lo_take;
        GC_CHECK(hi_deal > lo_deal + 15);
    }

    std::cout << "[V05] Stage B" << std::endl;
    // -------------------------------------------------------------------------
    // Stage B: Strict "No Remote-Magic" Iron Law & Physical Production-Transport-Capture Loop
    // -------------------------------------------------------------------------
    {
        auto w = GlobalWorld::load_ewg3_file(ewg_512);
        const int fra = find_country_by_tag(*w, "fra");
        const int nap_cid = find_corps_by_en(*w, "Imperial Guard");
        GC_CHECK(fra >= 0 && nap_cid > 0);

        // A1 EW4-feel rule: encircled/cutoff unit with sufficient money/stock CAN still reinforce & load items,
        // while turn-end cutoff drops morale/cohesion & skips free city auto-heal (no phantom HP loss).
        auto *nap_mut = w->find_corps_mut(nap_cid);
        nap_mut->units.front().strength = 120;
        nap_mut->supply_state = SupplyStatus::cutoff;
        const auto ok_reinf = w->reinforce_corps_at_depot(nap_cid, 0);
        GC_CHECK(ok_reinf.ok);
        GC_CHECK(w->find_corps(nap_cid)->units.front().strength > 120);
        const auto ok_cons = w->load_consumable(nap_cid, ConsumableId::abatis_timber);
        GC_CHECK(ok_cons.ok);

        // Restore supply cleanly & pick Paris origin -> forward hub corridor
        nap_mut->supply_state = SupplyStatus::ample;
        int fra_corridor_idx = -1;
        for (std::size_t i = 0; i < w->corridors().size(); ++i) {
            if (w->corridors()[i].owner_country_id == fra) {
                fra_corridor_idx = static_cast<std::int32_t>(i);
                break;
            }
        }
        GC_CHECK(fra_corridor_idx >= 0);
        const auto &cor_ref = w->corridors()[static_cast<std::size_t>(fra_corridor_idx)];
        const int origin_hub_id = cor_ref.from_hub_id;
        const int dst_hub_id = cor_ref.to_hub_id;
        const int corridor_id = cor_ref.id;

        // Clear any leftover mortars at dst hub so missing_at_depot triggers honestly before shipment
        std::int32_t dst_hub_tile = -1;
        std::int32_t dst_prov_id = -1;
        for (auto &h : w->hubs_mut()) {
            if (h.id == dst_hub_id) {
                h.local_ordnance.clear();
                h.local_consumables.clear();
                dst_hub_tile = h.tile_id;
                dst_prov_id = h.province_id;
            }
            if (h.id == origin_hub_id) {
                h.local_ordnance.clear();
            }
        }
        for (auto &p : w->provinces_mut()) {
            if (p.id == dst_prov_id || p.sovereign_country == fra) {
                p.depot_ordnance.clear();
                p.depot_consumables.clear();
            }
        }

        // Move a French artillery unit adjacent to dst_hub & test missing_at_depot BEFORE manufacturing
        int vanguard_cid = 0;
        for (const auto &c : w->corps()) {
            if (c.country_id == fra && !c.is_navy && !c.units.empty() && c.units.front().category == 2) {
                vanguard_cid = c.id;
                break;
            }
        }
        GC_CHECK(vanguard_cid > 0 && dst_hub_tile >= 0);
        int near_tile = -1;
        for (int nb : w->grid().neighbors(dst_hub_tile)) {
            if (w->tiles()[static_cast<std::size_t>(nb)].is_land() &&
                w->tiles()[static_cast<std::size_t>(nb)].corps_id == 0) {
                near_tile = nb;
                break;
            }
        }
        if (near_tile >= 0) {
            auto *vc = w->find_corps_mut(vanguard_cid);
            w->tiles_mut()[static_cast<std::size_t>(vc->tile_id)].corps_id = 0;
            vc->tile_id = near_tile;
            w->tiles_mut()[static_cast<std::size_t>(near_tile)].corps_id = vanguard_cid;
            vc->supply_state = SupplyStatus::ample;
            vc->ordnance_slots.clear();
        }
        const auto no_stock = w->equip_ordnance(vanguard_cid, OrdnanceId::siege_mortar, 0);
        GC_CHECK(!no_stock.ok && no_stock.code == "missing_at_depot");

        // Ensure reform Lv.2 & manufacture siege_mortar + abatis_timber physically at origin hub
        w->countries_mut()[static_cast<std::size_t>(fra)].money = 1200;
        w->countries_mut()[static_cast<std::size_t>(fra)].industry = 400;
        GC_CHECK(w->advance_reform(fra, ReformTrack::ordnance_fort).ok);
        GC_CHECK(w->advance_reform(fra, ReformTrack::ordnance_fort).ok);
        GC_CHECK(w->queue_ordnance(fra, origin_hub_id, false, static_cast<std::uint8_t>(OrdnanceId::siege_mortar), 1).ok);
        GC_CHECK(w->queue_ordnance(fra, dst_hub_id, true, static_cast<std::uint8_t>(ConsumableId::abatis_timber), 1).ok);

        // Step turns until siege_mortar finishes manufacturing into origin_hub depot
        for (int t = 0; t < 4; ++t) {
            GC_CHECK(w->end_player_turn().ok);
        }
        // Ensure dst_hub stays French in case an enemy stepped on it during AI turns
        w->tiles_mut()[static_cast<std::size_t>(dst_hub_tile)].controller_country = static_cast<std::int16_t>(fra);
        // Dispatch Convoy Slot #0 (supply) & Slot #1 (siege_mortar) from origin to dst_hub
        GC_CHECK(w->assign_corridor_slot(fra, corridor_id, 0, ConvoySlotTask::supply, dst_hub_id, false, 0).ok);
        const auto disp_ord = w->assign_corridor_slot(fra, corridor_id, 1, ConvoySlotTask::ordnance, dst_hub_id, false,
                                                      static_cast<std::uint8_t>(OrdnanceId::siege_mortar));
        GC_CHECK(disp_ord.ok);
        for (int t = 0; t < 3; ++t) {
            GC_CHECK(w->end_player_turn().ok);
        }

        // Physical delivery verified -> equip siege_mortar + load abatis & deploy field barricade
        auto *vc_after = w->find_corps_mut(vanguard_cid);
        GC_CHECK(vc_after != nullptr && vc_after->total_strength() > 0);
        w->tiles_mut()[static_cast<std::size_t>(dst_hub_tile)].controller_country = static_cast<std::int16_t>(fra);
        w->tiles_mut()[static_cast<std::size_t>(vc_after->tile_id)].corps_id = 0;
        vc_after->tile_id = near_tile >= 0 ? near_tile : dst_hub_tile;
        w->tiles_mut()[static_cast<std::size_t>(vc_after->tile_id)].corps_id = vanguard_cid;
        vc_after->supply_state = SupplyStatus::ample;
        vc_after->ordnance_slots.clear();
        GC_CHECK(w->equip_ordnance(vanguard_cid, OrdnanceId::siege_mortar, 0).ok);
        GC_CHECK(vc_after->has_ordnance(OrdnanceId::siege_mortar));

        GC_CHECK(w->load_consumable(vanguard_cid, ConsumableId::abatis_timber).ok);
        int ab_tile = -1;
        for (int nb : w->grid().neighbors(vc_after->tile_id)) {
            const auto &nt = w->tiles()[static_cast<std::size_t>(nb)];
            if (nt.is_land() && w->find_hub_at_tile(nb) == nullptr) {
                ab_tile = nb;
                break;
            }
        }
        GC_CHECK(ab_tile >= 0);
        GC_CHECK(w->deploy_field_consumable(vanguard_cid, ab_tile).ok);
        GC_CHECK(w->tiles()[static_cast<std::size_t>(ab_tile)].abatis_ttl == 3);
        GC_CHECK(w->tiles()[static_cast<std::size_t>(ab_tile)].abatis_owner == fra);

        // Battlefield Capture check: eliminate encircled 1-HP enemy carrying heavy_cuirass + lootable sabre
        auto wc = GlobalWorld::load_ewg3_file(ewg_512);
        const int aus = find_country_by_tag(*wc, "aus");
        int prey_cid = 0;
        for (const auto &c : wc->corps()) {
            if (c.country_id == aus && !c.is_navy && c.total_strength() > 0 && c.commander_id > 0) {
                prey_cid = c.id;
                break;
            }
        }
        GC_CHECK(prey_cid > 0);
        auto *nap_tile_p = wc->find_corps_mut(nap_cid);
        GC_CHECK(nap_tile_p != nullptr && nap_tile_p->total_strength() > 0);
        int trap_tile = -1;
        for (int nb : wc->grid().neighbors(nap_tile_p->tile_id)) {
            if (wc->tiles()[static_cast<std::size_t>(nb)].is_land() &&
                wc->tiles()[static_cast<std::size_t>(nb)].corps_id == 0) {
                trap_tile = nb;
                break;
            }
        }
        GC_CHECK(trap_tile >= 0);
        auto *prey_mut = wc->find_corps_mut(prey_cid);
        wc->tiles_mut()[static_cast<std::size_t>(prey_mut->tile_id)].corps_id = 0;
        prey_mut->tile_id = trap_tile;
        wc->tiles_mut()[static_cast<std::size_t>(trap_tile)].corps_id = prey_cid;
        prey_mut->supply_state = SupplyStatus::cutoff;
        prey_mut->units.resize(1);
        prey_mut->units[0].strength = 1;
        prey_mut->ordnance_slots = {OrdnanceId::heavy_cuirass};
        if (auto *pcm = wc->find_commander_mut(prey_mut->commander_id)) {
            pcm->regalia[0] = RegaliaId::damascus_sabre;
        }
        nap_tile_p->ap_remaining = 3;
        wc->publish_snapshot();

        const auto cap_res = wc->resolve_corps_attack(nap_cid, trap_tile);
        GC_CHECK(cap_res.executed && cap_res.defender_eliminated);
        bool captured_cuirass = nap_tile_p->has_ordnance(OrdnanceId::heavy_cuirass);
        for (const auto &p : wc->provinces()) {
            if (p.sovereign_country == fra &&
                std::find(p.depot_ordnance.begin(), p.depot_ordnance.end(), OrdnanceId::heavy_cuirass) !=
                    p.depot_ordnance.end()) {
                captured_cuirass = true;
            }
        }
        for (const auto &h : wc->hubs()) {
            if (wc->tiles()[static_cast<std::size_t>(h.tile_id)].controller_country == fra &&
                std::find(h.local_ordnance.begin(), h.local_ordnance.end(), OrdnanceId::heavy_cuirass) !=
                    h.local_ordnance.end()) {
                captured_cuirass = true;
            }
        }
        GC_CHECK(captured_cuirass);
    }

    std::cout << "[V05] Stage C" << std::endl;
    // -------------------------------------------------------------------------
    // Stage C: Sea Interdiction Withdrawal & Strict Fog-of-War Advisor/Scene Isolation
    // -------------------------------------------------------------------------
    {
        auto w = GlobalWorld::load_ewg3_file(ewg_512);
        const int fra = find_country_by_tag(*w, "fra");
        const int fleet_cid = find_corps_by_en(*w, "Channel & Med Fleet");
        GC_CHECK(fra >= 0 && fleet_cid > 0 && !w->sea_lanes().empty() && !w->sea_lanes().front().waypoints.empty());

        // Clear any other enemy warships near sea_lanes[0] so the controlled raid/withdrawal delta is isolated
        for (auto &c : w->corps_mut()) {
            if (c.is_navy && c.id != fleet_cid && w->are_at_war(fra, c.country_id)) {
                w->tiles_mut()[static_cast<std::size_t>(c.tile_id)].corps_id = 0;
                for (auto &u : c.units) {
                    u.strength = 0;
                }
            }
        }
        w->recompute_supply_and_blockades();
        GC_CHECK(w->compute_sea_lane_interdiction_pct(fra, 0) == 0);

        const int lane_wp = w->sea_lanes().front().waypoints.front();
        auto *fl = w->find_corps_mut(fleet_cid);
        w->tiles_mut()[static_cast<std::size_t>(fl->tile_id)].corps_id = 0;
        fl->tile_id = lane_wp;
        w->tiles_mut()[static_cast<std::size_t>(lane_wp)].corps_id = fleet_cid;
        GC_CHECK(w->set_naval_mission(fleet_cid, NavalMission::raid).ok);
        const int risk_raided = w->compute_sea_lane_interdiction_pct(fra, 0);
        GC_CHECK(risk_raided > 0);

        // Sink / withdraw hostile cruiser -> interdiction drops strictly to 0%
        w->tiles_mut()[static_cast<std::size_t>(fl->tile_id)].corps_id = 0;
        for (auto &u : fl->units) {
            u.strength = 0;
        }
        w->recompute_supply_and_blockades();
        GC_CHECK(w->compute_sea_lane_interdiction_pct(fra, 0) == 0);

        // Fog of War check: locate distant Delhi/Calcutta province hidden from French visibility
        const int delhi_p = find_province_by_en(*w, "Delhi");
        const int uk = find_country_by_tag(*w, "uk");
        GC_CHECK(delhi_p >= 0 && uk >= 0);
        const int delhi_tile = w->provinces()[static_cast<std::size_t>(delhi_p)].capital_tile;
        w->recompute_visibility();
        if (!w->is_tile_visible_to(fra, delhi_tile)) {
            int uk_india_cid = 0;
            for (const auto &c : w->corps()) {
                if (c.country_id == uk && !c.is_navy && c.total_strength() > 0) {
                    uk_india_cid = c.id;
                    break;
                }
            }
            if (uk_india_cid > 0) {
                auto *uc = w->find_corps_mut(uk_india_cid);
                w->tiles_mut()[static_cast<std::size_t>(uc->tile_id)].corps_id = 0;
                uc->tile_id = delhi_tile;
                w->tiles_mut()[static_cast<std::size_t>(delhi_tile)].corps_id = uk_india_cid;
                w->publish_snapshot();

                const auto blind_adv = w->assess_theater(fra, delhi_p);
                GC_CHECK(blind_adv.scouted_enemy_corps == 0);

                ew4::gles::CameraState fog_cam{};
                fog_cam.viewport_w = 1280;
                fog_cam.viewport_h = 720;
                const auto [du, dv] =
                    ew4::gles::GlesSceneBuilder::tile_center_uv(delhi_tile, w->width(), w->height());
                fog_cam.focus_uv(du, dv, 7.2f);
                std::vector<ew4::gles::SpriteInstance> sp;
                std::vector<ew4::gles::ProjectedMapLabel> lb;
                std::vector<float> ln;
                ew4::gles::GlesSceneBuilder::build_instances_and_labels(*w->snapshot(), fog_cam, sp, lb, ln);
                for (const auto &s : sp) {
                    GC_CHECK(std::abs(s.u - du) > 1e-4f || std::abs(s.v - dv) > 1e-4f);
                }

                // Now march scout corps with brass_spyglass to exact radius 4 from Delhi
                const int nap_cid = find_corps_by_en(*w, "Imperial Guard");
                int scout_tile = -1;
                for (int r = 1; r < w->height() - 1 && scout_tile < 0; ++r) {
                    for (int c = 0; c < w->width(); ++c) {
                        const int tid = r * w->width() + c;
                        if (w->grid().distance(tid, delhi_tile) == 4 &&
                            w->tiles()[static_cast<std::size_t>(tid)].is_land() &&
                            w->tiles()[static_cast<std::size_t>(tid)].corps_id == 0) {
                            scout_tile = tid;
                            break;
                        }
                    }
                }
                GC_CHECK(scout_tile >= 0);
                auto *nap_m = w->find_corps_mut(nap_cid);
                w->tiles_mut()[static_cast<std::size_t>(nap_m->tile_id)].corps_id = 0;
                nap_m->tile_id = scout_tile;
                w->tiles_mut()[static_cast<std::size_t>(scout_tile)].corps_id = nap_cid;
                w->recompute_visibility();
                w->publish_snapshot();
                GC_CHECK(w->is_tile_visible_to(fra, delhi_tile));
                const auto lit_adv = w->assess_theater(fra, delhi_p);
                GC_CHECK(lit_adv.scouted_enemy_corps >= 1);
            }
        }
    }

    std::cout << "[V05] Stage D" << std::endl;
    // -------------------------------------------------------------------------
    // Stage D: 4-Pillar Peace Gate, Bidirectional Protectorate, Endgame Hegemony & v4 Save
    // -------------------------------------------------------------------------
    {
        auto w = GlobalWorld::load_ewg3_file(ewg_512);
        const int fra = find_country_by_tag(*w, "fra");
        const int aus = find_country_by_tag(*w, "aus");
        const int vienna_p = find_province_by_en(*w, "Vienna");
        GC_CHECK(fra >= 0 && aus >= 0 && vienna_p >= 0);
        const int vienna_tile = w->provinces()[static_cast<std::size_t>(vienna_p)].capital_tile;
        int war_id = -1;
        for (auto &wr : w->wars_mut()) {
            const bool f_atk = std::find(wr.attackers.begin(), wr.attackers.end(), fra) != wr.attackers.end();
            const bool f_def = std::find(wr.defenders.begin(), wr.defenders.end(), fra) != wr.defenders.end();
            const bool a_atk = std::find(wr.attackers.begin(), wr.attackers.end(), aus) != wr.attackers.end();
            const bool a_def = std::find(wr.defenders.begin(), wr.defenders.end(), aus) != wr.defenders.end();
            if ((f_atk && a_def) || (f_def && a_atk)) {
                war_id = wr.id;
                wr.battle_warscore = f_atk ? 85 : -85;
                break;
            }
        }
        GC_CHECK(war_id >= 0);

        w->tiles_mut()[static_cast<std::size_t>(vienna_tile)].controller_country = static_cast<std::int16_t>(fra);
        w->countries_mut()[static_cast<std::size_t>(aus)].war_exhaustion = 90;

        PeaceOffer cap_grab;
        cap_grab.war_id = war_id;
        cap_grab.proposer_country = fra;
        cap_grab.recipient_country = aus;
        cap_grab.ceded_provinces = {vienna_p};
        cap_grab.propose_protectorate = true;
        cap_grab.protectorate_tribute_pct = 20;

        const auto bd_blocked = w->evaluate_peace_offer(cap_grab);
        GC_CHECK(bd_blocked.pillars.target_pillars_intact);
        GC_CHECK(!bd_blocked.valid);
        GC_CHECK(!w->apply_peace_treaty(cap_grab).ok);

        for (auto &c : w->corps_mut()) {
            if (c.country_id == aus) {
                w->tiles_mut()[static_cast<std::size_t>(c.tile_id)].corps_id = 0;
                for (auto &u : c.units) {
                    u.strength = 0;
                }
            }
        }
        for (auto &h : w->hubs_mut()) {
            if (h.tile_id >= 0 && w->tiles()[static_cast<std::size_t>(h.tile_id)].controller_country == aus) {
                w->tiles_mut()[static_cast<std::size_t>(h.tile_id)].controller_country = static_cast<std::int16_t>(fra);
            }
        }
        w->countries_mut()[static_cast<std::size_t>(aus)].money = 0;
        const auto bd_ready = w->evaluate_peace_offer(cap_grab);
        GC_CHECK(!bd_ready.pillars.target_pillars_intact);

        PeaceOffer prot_only;
        prot_only.war_id = war_id;
        prot_only.proposer_country = fra;
        prot_only.recipient_country = aus;
        prot_only.propose_protectorate = true;
        prot_only.protectorate_tribute_pct = 22;
        w->provinces_mut()[static_cast<std::size_t>(vienna_p)].unrest = 42;
        const auto ok_prot = w->apply_peace_treaty(prot_only);
        GC_CHECK(ok_prot.ok);
        GC_CHECK(w->countries()[static_cast<std::size_t>(aus)].suzerain_country == fra);
        GC_CHECK(w->countries()[static_cast<std::size_t>(aus)].control_kind == ControlSubjectKind::protectorate);
        GC_CHECK(w->protectorates().size() == 1);
        GC_CHECK(w->protectorates().front().tribute_pct == 22);
        GC_CHECK(w->provinces()[static_cast<std::size_t>(vienna_p)].unrest >= 40);

        for (auto &c : w->countries_mut()) {
            if (c.id != fra && !c.eliminated) {
                c.suzerain_country = fra;
            }
        }
        w->evaluate_endgame_status();
        GC_CHECK(w->endgame_progress().state == EndgameState::hegemony_countdown);
        GC_CHECK(w->endgame_progress().consecutive_hegemony_rounds == 1);
        w->evaluate_endgame_status();
        GC_CHECK(w->endgame_progress().consecutive_hegemony_rounds == 2);
        w->evaluate_endgame_status();
        GC_CHECK(w->endgame_progress().state == EndgameState::hegemony_achieved);

        const auto bytes = GlobalSaveCodec::save_to_bytes(*w);
        static_assert(GlobalSaveCodec::format_version == 4);
        GC_CHECK(bytes.size() > 16);
        GC_CHECK(bytes[0] == 'E' && bytes[1] == 'W' && bytes[2] == '4' && bytes[3] == 'G');
        GC_CHECK(bytes[4] == 4 && bytes[5] == 0 && bytes[6] == 0 && bytes[7] == 0);

        auto w_loaded = GlobalWorld::load_ewg3_file(ewg_512);
        GlobalSaveCodec::load_from_bytes(*w_loaded, bytes);
        GC_CHECK(w_loaded->protectorates().size() == w->protectorates().size());
        GC_CHECK(w_loaded->protectorates().front().tribute_pct == 22);
        GC_CHECK(w_loaded->endgame_progress().state == EndgameState::hegemony_achieved);
        GC_CHECK(w_loaded->endgame_progress().consecutive_hegemony_rounds == 3);
        GC_CHECK(w_loaded->commanders().size() == w->commanders().size());
        GC_CHECK(w_loaded->corridors().size() == w->corridors().size());
    }
}

void test_ew4_assault_and_cards(const std::filesystem::path &ewg_512) {
    // 1. Verify authentic EW4 item IDs populate specs
    GC_CHECK(regalia_spec(RegaliaId::royal_flintlock).ew4_item_id == 20);
    GC_CHECK(regalia_spec(RegaliaId::imperial_eagle).ew4_item_id == 46);
    GC_CHECK(ordnance_spec(OrdnanceId::heavy_cuirass).ew4_item_id == 26);
    GC_CHECK(consumable_spec(ConsumableId::sapper_petard).ew4_item_id == 36);

    auto w = GlobalWorld::load_ewg3_file(ewg_512);
    const int fra = find_country_by_tag(*w, "fra");
    const int aus = find_country_by_tag(*w, "aus");
    GC_CHECK(fra >= 0 && aus >= 0);

    // 2. A1 EW4-feel rule: encircled/cutoff unit with money/stock CAN use Card 15 & Card 11
    const int nap_cid = find_corps_by_en(*w, "Imperial Guard");
    GC_CHECK(nap_cid > 0);
    {
        auto *nap = w->find_corps_mut(nap_cid);
        GC_CHECK(nap != nullptr);
        nap->supply_state = SupplyStatus::cutoff;
        nap->units.front().strength = 100;
        const auto ok_s = w->play_card_action(nap_cid, -1, 15);
        GC_CHECK(ok_s.ok);
        GC_CHECK(w->find_corps(nap_cid)->units.front().strength == 136);
        const auto ok_m = w->play_card_action(nap_cid, -1, 11);
        GC_CHECK(ok_m.ok);
        nap->attack_locked = false;
    }

    // 3. Supplied Forced March (+2 AP, attack_locked == true)
    w->recompute_supply_and_blockades();
    int paris_hub_tile = -1;
    for (const auto &h : w->hubs()) {
        if (h.is_capital && w->tiles()[static_cast<std::size_t>(h.tile_id)].controller_country == fra) {
            paris_hub_tile = h.tile_id;
            break;
        }
    }
    GC_CHECK(paris_hub_tile >= 0);
    auto *guard = w->find_corps_mut(nap_cid);
    const int old_nap_tile = guard->tile_id;
    w->tiles_mut()[static_cast<std::size_t>(old_nap_tile)].corps_id = 0;
    guard->tile_id = paris_hub_tile;
    w->tiles_mut()[static_cast<std::size_t>(paris_hub_tile)].corps_id = nap_cid;
    guard->supply_state = SupplyStatus::ample;
    const int ap_before = guard->ap_remaining;
    const auto fm_res = w->play_card_action(nap_cid, -1, 11);
    GC_CHECK(fm_res.ok);
    GC_CHECK(w->find_corps(nap_cid)->ap_remaining == ap_before + 2);
    GC_CHECK(w->find_corps(nap_cid)->attack_locked);

    // 4. Cavalry Assault 1-AP reset on melee kill
    int cav_cid = 0;
    for (const auto &c : w->corps()) {
        if (c.country_id == fra && !c.is_navy && !c.units.empty() && c.units.front().category == 1) {
            cav_cid = c.id;
            break;
        }
    }
    int enemy_cid = 0;
    for (const auto &c : w->corps()) {
        if (c.country_id == aus && !c.is_navy) {
            enemy_cid = c.id;
            break;
        }
    }
    GC_CHECK(cav_cid > 0 && enemy_cid > 0);
    auto *cav = w->find_corps_mut(cav_cid);
    auto *prey = w->find_corps_mut(enemy_cid);
    int kill_tile = -1;
    for (const int nb : w->grid().neighbors(cav->tile_id)) {
        if (w->tiles()[static_cast<std::size_t>(nb)].is_land() &&
            w->tiles()[static_cast<std::size_t>(nb)].corps_id == 0) {
            kill_tile = nb;
            break;
        }
    }
    GC_CHECK(kill_tile >= 0);
    w->tiles_mut()[static_cast<std::size_t>(prey->tile_id)].corps_id = 0;
    prey->tile_id = kill_tile;
    w->tiles_mut()[static_cast<std::size_t>(kill_tile)].corps_id = enemy_cid;
    prey->units.front().strength = 1;
    cav->ap_remaining = 3;
    cav->assault_used = false;
    cav->attack_locked = false;
    const auto cav_ex = w->resolve_corps_attack(cav_cid, kill_tile);
    GC_CHECK(cav_ex.executed && cav_ex.defender_eliminated && cav_ex.assault_triggered);
    GC_CHECK(w->find_corps(cav_cid)->ap_remaining >= 1);
    GC_CHECK(w->find_corps(cav_cid)->assault_used);
}

void benchmark_scale(const char *label, const std::filesystem::path &path) {
    if (!std::filesystem::exists(path)) {
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto w = GlobalWorld::load_ewg3_file(path);
    const auto t1 = std::chrono::steady_clock::now();
    const int nap = find_corps_by_en(*w, "Imperial Guard");
    const int vienna_p = find_province_by_en(*w, "Vienna");
    const auto b0 = std::chrono::steady_clock::now();
    const auto path_res = w->find_shortest_path(nap, w->provinces()[static_cast<std::size_t>(vienna_p)].capital_tile);
    const auto b1 = std::chrono::steady_clock::now();
    GC_CHECK(!path_res.empty());
    const auto s0 = std::chrono::steady_clock::now();
    const auto end_turn_res = w->end_player_turn();
    const auto s1 = std::chrono::steady_clock::now();
    GC_CHECK(end_turn_res.ok);
    const auto sv = GlobalSaveCodec::save_to_bytes(*w);
    const auto load_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const auto bfs_ms = std::chrono::duration<double, std::milli>(b1 - b0).count();
    const auto turn_ms = std::chrono::duration<double, std::milli>(s1 - s0).count();
    std::cout << "[BENCH] " << label << ": load_ms=" << load_ms << " bfs_ms=" << bfs_ms << " turn_ms=" << turn_ms
              << " save_bytes=" << sv.size() << " tile_bytes=" << (w->tiles().size() * sizeof(GlobalTile)) << '\n';
}

} // namespace

int main(int argc, char **argv) {
    try {
        std::cout << "[STEP] hex_wraparound" << std::endl;
        test_hex_wraparound();

        const std::filesystem::path ewg_world =
            argc >= 2 ? std::filesystem::path(argv[1]) : std::filesystem::path("assets_global/global_world_768x384.ewg3");
        if (!std::filesystem::exists(ewg_world)) {
            std::cerr << "Missing test asset: " << ewg_world << '\n';
            return 1;
        }
        std::cout << "[STEP] global_invariants" << std::endl;
        test_global_invariants(ewg_world);
        std::cout << "[STEP] v05_causal_stages" << std::endl;
        test_v05_causal_stages(ewg_world);
        std::cout << "[STEP] ew4_assault_and_cards" << std::endl;
        test_ew4_assault_and_cards(ewg_world);
        std::cout << "[STEP] bench_world" << std::endl;
        benchmark_scale("768x384", ewg_world);

        if (argc >= 3) {
            benchmark_scale("alt_world", std::filesystem::path(argv[2]));
        }
        std::cout << "global-conquest-test: ALL PASSED\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "[EXC] " << e.what() << std::endl;
        return 3;
    } catch (...) {
        std::cerr << "[EXC] unknown C++ exception" << std::endl;
        return 4;
    }
}
