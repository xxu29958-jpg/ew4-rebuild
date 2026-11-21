#include "gles/gles_scene.hpp"

#include "gles/world_coordinates.hpp"

#include <algorithm>
#include <cmath>

namespace ew4::gles {

std::pair<float, float> GlesSceneBuilder::tile_center_uv(std::int32_t tile_id, std::int32_t width,
                                                         std::int32_t height) noexcept {
    if (width <= 0 || height <= 0 || tile_id < 0) {
        return {0.0f, 0.0f};
    }
    const std::int32_t row = tile_id / width;
    const std::int32_t col = tile_id % width;
    const float shift = (row & 1) ? 0.5f : 0.0f;
    const float u = wrap01((static_cast<float>(col) + shift) / static_cast<float>(width));
    const float v = static_cast<float>(row) / static_cast<float>(std::max(1, height - 1));
    return {u, v};
}

std::int32_t GlesSceneBuilder::pick_tile_at_uv(float u, float v, std::int32_t width, std::int32_t height,
                                                 bool wrap_ew) noexcept {
    if (width <= 0 || height <= 0) {
        return -1;
    }
    const float fu = wrap01(u) * static_cast<float>(width);
    const float fv = std::clamp(v, 0.0f, 1.0f) * static_cast<float>(std::max(1, height - 1));
    const std::int32_t base_r = static_cast<std::int32_t>(std::floor(fv));

    std::int32_t best_id = -1;
    float best_d2 = 1e9f;
    for (std::int32_t dr = -1; dr <= 2; ++dr) {
        const std::int32_t r = base_r + dr;
        if (r < 0 || r >= height) {
            continue;
        }
        const float shift = (r & 1) ? 0.5f : 0.0f;
        const std::int32_t base_c = static_cast<std::int32_t>(std::floor(fu - shift));
        for (std::int32_t dc = -1; dc <= 2; ++dc) {
            std::int32_t c = base_c + dc;
            if (wrap_ew) {
                c = ((c % width) + width) % width;
            } else if (c < 0 || c >= width) {
                continue;
            }
            const float cx = static_cast<float>(base_c + dc) + shift;
            const float cy = static_cast<float>(r);
            const float dx = fu - cx;
            // Aspect matches physical 2:1 (height factor 1.1547 aligns hexagonal metric cleanly)
            const float dy = (fv - cy) * 1.1547f;
            const float d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_id = r * width + c;
            }
        }
    }
    return best_id;
}

void GlesSceneBuilder::build_instances_and_labels(const ew4::global::GlobalRenderSnapshot &snap, const CameraState &cam,
                                                  std::vector<SpriteInstance> &out_sprites,
                                                  std::vector<ProjectedMapLabel> &out_labels,
                                                  std::vector<float> &out_march_lines_uv) {
    out_sprites.clear();
    out_labels.clear();
    out_march_lines_uv.clear();

    if (snap.width <= 0 || snap.height <= 0) {
        return;
    }

    const float half_u = cam.u_span() * 0.58f;
    const float half_v = cam.v_span() * 0.58f;
    const auto tier = cam.tier();
    const float w_px = static_cast<float>(std::max(1, cam.viewport_w));
    const float h_px = static_cast<float>(std::max(1, cam.viewport_h));
    const float ui_scale = std::clamp(std::min(w_px / 640.0f, h_px / 320.0f), 1.0f, 3.0f);

    auto in_view = [&](float u, float v) -> bool {
        return std::abs(shortest_du(u, cam.cam_u)) <= half_u && std::abs(v - cam.cam_v) <= half_v;
    };

    // Scale 2.5D EW4 sprites to authentic 1-hex world proportions
    const float hex_u = 1.0f / static_cast<float>(snap.width);
    const float hex_px = (hex_u / cam.u_span()) * w_px;
    float landmark_size_u = cam.u_span() * 0.028f;
    float corps_size_u = cam.u_span() * 0.032f;
    if (tier == SemanticZoomTier::theater_province || tier == SemanticZoomTier::tactical_hex) {
        const float min_spr_u = (22.0f * ui_scale / w_px) * cam.u_span();
        landmark_size_u = std::max(hex_u * 1.16f, min_spr_u);
        corps_size_u = std::max(hex_u * 1.12f, min_spr_u);
    }

    // Track screen-space collision boxes + compact EW4 HUD safe margins
    struct Rect {
        float l, t, r, b;
    };
    std::vector<Rect> placed_boxes;
    placed_boxes.reserve(256);
    // Reserve slim top resource bar & compact bottom-right Turn/Skip cluster (no top-left minimap obstruction!)
    placed_boxes.push_back({0.0f, 0.0f, w_px, 40.0f * ui_scale});
    placed_boxes.push_back({w_px - 170.0f * ui_scale, h_px - 76.0f * ui_scale, w_px, h_px});

    auto box_free = [&](float cx, float cy, float bw, float bh) -> bool {
        if (cx - bw * 0.5f < 8.0f || cx + bw * 0.5f > w_px - 8.0f ||
            cy - bh * 0.5f < 48.0f * ui_scale || cy + bh * 0.5f > h_px - 10.0f) {
            return false;
        }
        const Rect nr{cx - bw * 0.5f, cy - bh * 0.5f, cx + bw * 0.5f, cy + bh * 0.5f};
        for (const auto &r : placed_boxes) {
            if (nr.l < r.r && nr.r > r.l && nr.t < r.b && nr.b > r.t) {
                return false;
            }
        }
        return true;
    };
    auto try_reserve_box = [&](float cx, float cy, float bw, float bh) -> bool {
        if (!box_free(cx, cy, bw, bh)) {
            return false;
        }
        placed_boxes.push_back({cx - bw * 0.5f, cy - bh * 0.5f, cx + bw * 0.5f, cy + bh * 0.5f});
        return true;
    };

    // Detect tiles occupied by visible hubs so co-located corps offset slightly and never hide landmarks
    std::vector<std::int32_t> visible_hub_tiles;
    visible_hub_tiles.reserve(snap.hubs.size());
    for (const auto &hub : snap.hubs) {
        if (tier == SemanticZoomTier::global_strategic && !hub.is_capital && !hub.is_strategic_pivot) {
            continue;
        }
        visible_hub_tiles.push_back(hub.tile_id);
    }

    // 1. Place Landmarks / Hubs (emit sprite first, defer nameplate until corps priority passes)
    struct DeferredCityLabel {
        float sx;
        float sy;
        float spr_px;
        ProjectedMapLabel lbl;
    };
    std::vector<DeferredCityLabel> city_candidates;
    city_candidates.reserve(64);

    auto is_attackable_tile = [&](std::int32_t tid) -> bool {
        return std::find(snap.attackable_tiles.begin(), snap.attackable_tiles.end(), tid) !=
               snap.attackable_tiles.end();
    };
    auto are_hostile = [&](std::int32_t a, std::int32_t b) -> bool {
        if (a < 0 || b < 0 || a == b) {
            return false;
        }
        for (const auto &w : snap.wars) {
            const bool a_atk = std::find(w.attackers.begin(), w.attackers.end(), a) != w.attackers.end();
            const bool a_def = std::find(w.defenders.begin(), w.defenders.end(), a) != w.defenders.end();
            const bool b_atk = std::find(w.attackers.begin(), w.attackers.end(), b) != w.attackers.end();
            const bool b_def = std::find(w.defenders.begin(), w.defenders.end(), b) != w.defenders.end();
            if ((a_atk && b_def) || (a_def && b_atk)) {
                return true;
            }
        }
        return false;
    };

    for (const auto &hub : snap.hubs) {
        if (tier == SemanticZoomTier::global_strategic && !hub.is_capital && !hub.is_strategic_pivot) {
            continue;
        }
        auto [u, v] = tile_center_uv(hub.tile_id, snap.width, snap.height);
        if (!in_view(u, v)) {
            continue;
        }
        // Check if a corps stands on this exact hub tile; nudge hub slightly northwest for side-by-side diorama clarity
        const bool has_corps_here = std::any_of(snap.corps.begin(), snap.corps.end(), [&](const auto &cr) {
            return cr.total_strength() > 0 && cr.tile_id == hub.tile_id;
        });
        const float raw_u = u;
        const float raw_v = v;
        if (has_corps_here) {
            u = wrap01(u - hex_u * 0.14f);
            v = std::clamp(v - hex_u * 0.08f, 0.002f, 0.998f);
        }

        SpriteInstance sp;
        sp.u = u;
        sp.v = v;
        sp.size_u = landmark_size_u * (hub.is_capital ? 1.15f : 1.0f);
        if (hub.is_capital) {
            sp.slot = static_cast<std::uint8_t>(SpriteSlot::imperial_capital);
        } else if (hub.kind == ew4::global::HubKind::fortress) {
            sp.slot = static_cast<std::uint8_t>(SpriteSlot::star_fortress);
        } else if (hub.kind == ew4::global::HubKind::port) {
            sp.slot = static_cast<std::uint8_t>(SpriteSlot::naval_port);
        } else {
            sp.slot = static_cast<std::uint8_t>(SpriteSlot::town_city);
        }

        const std::size_t rg_idx = static_cast<std::size_t>(hub.tile_id) * 2u;
        const std::int32_t ctrl_c =
            (rg_idx + 1u < snap.tile_country_rg.size() && snap.tile_country_rg[rg_idx + 1u] > 0)
                ? static_cast<std::int32_t>(snap.tile_country_rg[rg_idx + 1u]) - 1
                : -1;
        sp.country_idx = static_cast<std::uint8_t>(std::max(0, ctrl_c));
        sp.flags = (hub.tile_id == snap.selected_tile ? 1u : 0u);
        out_sprites.push_back(sp);

        const auto [sx, sy] = cam.uv_to_screen(raw_u, raw_v);
        const float spr_px = (sp.size_u / cam.u_span()) * w_px;
        placed_boxes.push_back({sx - spr_px * 0.34f, sy - spr_px * 0.38f, sx + spr_px * 0.34f, sy + spr_px * 0.24f});

        ProjectedMapLabel lbl;
        lbl.kind = 1;
        lbl.ref_id = hub.id;
        lbl.anchor_sx = sx;
        lbl.anchor_sy = sy;
        lbl.sx = sx;
        lbl.sy = sy + spr_px * 0.42f;
        lbl.sprite_px = spr_px;
        lbl.hex_px = hex_px;
        lbl.country_id = ctrl_c;
        lbl.hp = hub.hp;
        lbl.max_hp = hub.max_hp;
        lbl.hub_level = hub.level;
        lbl.hub_kind = static_cast<std::int32_t>(hub.kind);
        lbl.attackable = is_attackable_tile(hub.tile_id);
        lbl.flags = (hub.is_capital ? 1u : 0u) | (hub.tile_id == snap.selected_tile ? 2u : 0u) |
                    (hub.blockaded ? 16u : 0u);
        lbl.text = hub.name_zh;
        if (ctrl_c >= 0 && static_cast<std::size_t>(ctrl_c) < snap.countries.size()) {
            const auto &cc = snap.countries[static_cast<std::size_t>(ctrl_c)];
            lbl.country_tag = cc.tag;
            lbl.accent_rgb = {cc.fill_rgba[0], cc.fill_rgba[1], cc.fill_rgba[2]};
        }
        city_candidates.push_back({sx, sy, spr_px, std::move(lbl)});
    }

    // 2. Corps Miniatures (emit all corps sprites; reserve visual sprite bodies first, then place non-overlapping HP badges!)
    struct CorpsBadgeCand {
        float sx;
        float sy;
        float spr_px;
        int priority;
        ProjectedMapLabel lbl;
    };
    std::vector<CorpsBadgeCand> corps_badges;
    corps_badges.reserve(snap.corps.size());

    const bool has_vis = snap.player_visibility.size() ==
                         static_cast<std::size_t>(snap.width) * static_cast<std::size_t>(snap.height);
    for (const auto &corps : snap.corps) {
        if (corps.total_strength() <= 0) {
            continue;
        }
        // V0.5 Fog-of-War Discipline: Never leak unscouted enemy corps onto the battlefield sprite layer!
        if (has_vis && corps.country_id != snap.player_country && corps.tile_id >= 0 &&
            static_cast<std::size_t>(corps.tile_id) < snap.player_visibility.size() &&
            snap.player_visibility[static_cast<std::size_t>(corps.tile_id)] == 0) {
            bool is_ally = false;
            for (const auto &tr : snap.treaties) {
                if (tr.expiry_round >= snap.round &&
                    (tr.kind == ew4::global::TreatyKind::alliance || tr.kind == ew4::global::TreatyKind::vassal ||
                     tr.kind == ew4::global::TreatyKind::protectorate) &&
                    ((tr.country_a == snap.player_country && tr.country_b == corps.country_id) ||
                     (tr.country_b == snap.player_country && tr.country_a == corps.country_id))) {
                    is_ally = true;
                    break;
                }
            }
            if (!is_ally) {
                continue;
            }
        }
        auto [u, v] = tile_center_uv(corps.tile_id, snap.width, snap.height);
        if (!in_view(u, v)) {
            continue;
        }
        const bool on_hub = std::find(visible_hub_tiles.begin(), visible_hub_tiles.end(), corps.tile_id) !=
                            visible_hub_tiles.end();
        if (on_hub) {
            u = wrap01(u + hex_u * 0.16f);
            v = std::clamp(v + hex_u * 0.10f, 0.002f, 0.998f);
        }

        SpriteInstance sp;
        sp.u = u;
        sp.v = v;
        sp.size_u = corps_size_u;
        if (corps.is_navy) {
            sp.slot = static_cast<std::uint8_t>(SpriteSlot::corps_navy);
        } else {
            std::int32_t lead_cat = 0;
            for (const auto &unit : corps.units) {
                if (unit.strength > 0) {
                    if (unit.category == 2) {
                        lead_cat = 2;
                        break;
                    }
                    if (unit.category == 1) {
                        lead_cat = 1;
                    }
                }
            }
            sp.slot = static_cast<std::uint8_t>(lead_cat == 2 ? SpriteSlot::corps_artillery
                                                              : (lead_cat == 1 ? SpriteSlot::corps_cavalry
                                                                               : SpriteSlot::corps_infantry));
        }

        const bool is_sel = (corps.id == snap.selected_corps_id);
        const bool is_player = (corps.country_id == snap.player_country);
        sp.country_idx = static_cast<std::uint8_t>(std::max(0, corps.country_id));
        sp.flags = (is_sel ? 1u : 0u) | (is_player ? 2u : 4u) | (!corps.commander_name.empty() ? 8u : 0u);
        out_sprites.push_back(sp);

        const auto [sx, sy] = cam.uv_to_screen(u, v);
        const float spr_px = (sp.size_u / cam.u_span()) * w_px;
        // Reserve the miniature figure body so text NEVER covers faces, horses, cannons, or masts!
        placed_boxes.push_back({sx - spr_px * 0.34f, sy - spr_px * 0.42f, sx + spr_px * 0.34f, sy + spr_px * 0.22f});

        bool facing_right = (corps.country_id == snap.player_country);
        float best_enemy_d2 = 1e9f;
        for (const auto &other : snap.corps) {
            if (other.total_strength() > 0 && are_hostile(corps.country_id, other.country_id)) {
                const auto [eu, ev] = tile_center_uv(other.tile_id, snap.width, snap.height);
                const float du = shortest_du(eu, u);
                const float dv = ev - v;
                const float d2 = du * du + dv * dv;
                if (d2 < best_enemy_d2) {
                    best_enemy_d2 = d2;
                    facing_right = (du >= 0.0f);
                }
            }
        }

        ProjectedMapLabel lbl;
        lbl.kind = 2;
        lbl.ref_id = corps.id;
        lbl.anchor_sx = sx;
        lbl.anchor_sy = sy;
        lbl.sx = sx;
        lbl.sy = sy + spr_px * 0.36f;
        lbl.sprite_px = spr_px;
        lbl.hex_px = hex_px;
        lbl.country_id = corps.country_id;
        lbl.hp = corps.total_strength();
        lbl.max_hp = corps.total_max_strength();
        lbl.unit_count = static_cast<std::int32_t>(corps.units.size());
        lbl.commander_id = corps.commander_id;
        lbl.ordnance_atlas_idx = corps.ordnance_slots.empty()
                                     ? -1
                                     : ew4::global::ordnance_spec(corps.ordnance_slots.front()).atlas_index;
        lbl.consumable_atlas_idx =
            corps.field_charges > 0 ? ew4::global::consumable_spec(corps.field_slot).atlas_index : -1;
        lbl.cohesion = corps.average_cohesion();
        lbl.supply_state = static_cast<std::int32_t>(corps.supply_state);
        if (!corps.units.empty()) {
            const auto &lead_u = corps.units.front();
            lbl.army_type = lead_u.army_type;
            lbl.grade = lead_u.grade;
            lbl.morale = lead_u.morale;
        }
        lbl.ap = corps.ap_remaining;
        lbl.max_ap = corps.movement_allowance();
        lbl.facing_right = facing_right;
        lbl.attackable = is_attackable_tile(corps.tile_id);
        lbl.flags = (is_sel ? 2u : 0u) | (is_player ? 4u : 8u) |
                    (corps.order_kind == ew4::global::CorpsOrderKind::march ? 32u : 0u);
        lbl.text = corps.commander_name.empty() ? corps.name_zh : corps.commander_name;
        lbl.subtext = corps.name_zh;
        if (corps.country_id >= 0 && static_cast<std::size_t>(corps.country_id) < snap.countries.size()) {
            const auto &cc = snap.countries[static_cast<std::size_t>(corps.country_id)];
            lbl.country_tag = cc.tag;
            lbl.accent_rgb = {cc.fill_rgba[0], cc.fill_rgba[1], cc.fill_rgba[2]};
        }
        const int prio = (is_sel ? 100 : 0) + (is_player ? 40 : 0) + (corps.commander_id >= 0 ? 10 : 0);
        corps_badges.push_back({sx, sy, spr_px, prio, std::move(lbl)});
    }

    // Place Corps HP & Commander HUD micro-pills without colliding; STILL emit every visible unit so BattlefieldArt sprites never vanish!
    std::stable_sort(corps_badges.begin(), corps_badges.end(),
                     [](const CorpsBadgeCand &a, const CorpsBadgeCand &b) { return a.priority > b.priority; });
    for (auto &cand : corps_badges) {
        const float bw = 42.0f * ui_scale;
        const float bh = 14.5f * ui_scale;
        const float below_y = cand.sy + cand.spr_px * 0.36f + bh * 0.5f;
        const float above_y = cand.sy - cand.spr_px * 0.52f - bh * 0.5f;
        if (try_reserve_box(cand.sx, below_y, bw, bh)) {
            cand.lbl.sx = cand.sx;
            cand.lbl.sy = below_y;
            cand.lbl.flags |= 64u;
        } else if (try_reserve_box(cand.sx, above_y, bw, bh)) {
            cand.lbl.sx = cand.sx;
            cand.lbl.sy = above_y;
            cand.lbl.flags |= 64u;
        }
        out_labels.push_back(std::move(cand.lbl));
    }

    // 3. Place compact EW4 City/Capital Nameplates (always show Capitals and Cities like original EW4)
    for (auto &cc : city_candidates) {
        const bool is_cap = (cc.lbl.flags & 1u) != 0u;
        const float bw = (is_cap ? 60.0f : 48.0f) * ui_scale;
        const float bh = 13.0f * ui_scale;
        const float candidates_y[2] = {
            cc.sy + cc.spr_px * 0.44f + bh * 0.5f + 1.5f * ui_scale,
            cc.sy - cc.spr_px * 0.48f - bh * 0.5f - 1.5f * ui_scale,
        };
        bool placed = false;
        for (float cy : candidates_y) {
            if (try_reserve_box(cc.sx, cy, bw, bh)) {
                cc.lbl.sx = cc.sx;
                cc.lbl.sy = cy;
                cc.lbl.flags |= 64u;
                placed = true;
                break;
            }
        }
        if (!placed && (is_cap || cc.lbl.hub_kind == 0)) {
            cc.lbl.sx = cc.sx;
            cc.lbl.sy = candidates_y[0];
            cc.lbl.flags |= 64u;
        }
        out_labels.push_back(std::move(cc.lbl));
    }

    // 4. Strategic Country Banners placed cleanly in uncrowded open spaces after sprites/badges
    if (tier != SemanticZoomTier::tactical_hex) {
        for (const auto &c : snap.countries) {
            if (c.eliminated || c.capital_tile < 0) {
                continue;
            }
            if (!c.is_major && tier == SemanticZoomTier::global_strategic && cam.zoom < 1.5f) {
                continue;
            }
            const auto [u, v] = tile_center_uv(c.capital_tile, snap.width, snap.height);
            if (!in_view(u, v)) {
                continue;
            }
            const auto [sx, sy] = cam.uv_to_screen(u, v);
            const float offsets[6][2] = {
                {0.0f, -34.0f * ui_scale},
                {0.0f, +36.0f * ui_scale},
                {-52.0f * ui_scale, -24.0f * ui_scale},
                {+52.0f * ui_scale, -24.0f * ui_scale},
                {-52.0f * ui_scale, +24.0f * ui_scale},
                {+52.0f * ui_scale, +24.0f * ui_scale},
            };
            const float bw = 96.0f * ui_scale;
            const float bh = 20.0f * ui_scale;
            for (const auto &off : offsets) {
                if (try_reserve_box(sx + off[0], sy + off[1], bw, bh)) {
                    ProjectedMapLabel lbl;
                    lbl.sx = sx + off[0];
                    lbl.sy = sy + off[1];
                    lbl.kind = 0;
                    lbl.ref_id = c.id;
                    lbl.country_id = c.id;
                    lbl.flags = (c.id == snap.player_country ? 4u : 0u);
                    lbl.text = c.name_zh;
                    lbl.subtext = c.tag;
                    lbl.accent_rgb = {c.fill_rgba[0], c.fill_rgba[1], c.fill_rgba[2]};
                    out_labels.push_back(std::move(lbl));
                    break;
                }
            }
        }
    }

    // 4b. Visible V0.5 Abatis / Field Barricade miniature markers at Theater & Tactical tiers
    if (tier != SemanticZoomTier::global_strategic) {
        for (const std::int32_t tid : snap.abatis_tiles) {
            if (tid < 0 || (has_vis && static_cast<std::size_t>(tid) < snap.player_visibility.size() &&
                            snap.player_visibility[static_cast<std::size_t>(tid)] == 0)) {
                continue;
            }
            const auto [u, v] = tile_center_uv(tid, snap.width, snap.height);
            if (!in_view(u, v)) {
                continue;
            }
            const auto [sx, sy] = cam.uv_to_screen(u, v);
            ProjectedMapLabel lbl;
            lbl.kind = 4;
            lbl.ref_id = tid;
            lbl.sx = sx;
            lbl.sy = sy;
            lbl.anchor_sx = sx;
            lbl.anchor_sy = sy;
            lbl.sprite_px = (corps_size_u / cam.u_span()) * w_px * 0.72f;
            lbl.hex_px = hex_px;
            lbl.consumable_atlas_idx = 17; // Abatis sprite in global_items.png
            lbl.flags = 64u;
            lbl.text = "鹿砦";
            out_labels.push_back(std::move(lbl));
        }
    }

    // 5. Strategic March Path UV Polyline for Shader Ribbon
    if (!snap.active_march_path.empty()) {
        if (snap.selected_corps_id > 0) {
            for (const auto &c : snap.corps) {
                if (c.id == snap.selected_corps_id) {
                    const auto [cu, cv] = tile_center_uv(c.tile_id, snap.width, snap.height);
                    out_march_lines_uv.push_back(cu);
                    out_march_lines_uv.push_back(cv);
                    break;
                }
            }
        }
        for (const std::int32_t tid : snap.active_march_path) {
            const auto [pu, pv] = tile_center_uv(tid, snap.width, snap.height);
            out_march_lines_uv.push_back(pu);
            out_march_lines_uv.push_back(pv);
        }
    }
}

} // namespace ew4::gles
