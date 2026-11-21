#include "world_snapshot.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ew4::world_ui {

void append_overlay_json_fields(std::string &out, const ew4::global::GlobalWorld &w, const ew4::gles::CameraState &cam,
                                const std::vector<ew4::gles::ProjectedMapLabel> &labels) {
    const auto snap = w.snapshot();

    // Projected screen-space labels from latest GL frame
    out += ",\"labels\":[";
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        const auto &lb = labels[i];
        out += "{\"sx\":";
        append_float(out, lb.sx);
        out += ",\"sy\":";
        append_float(out, lb.sy);
        out += ",\"ax\":";
        append_float(out, lb.anchor_sx);
        out += ",\"ay\":";
        append_float(out, lb.anchor_sy);
        out += ",\"spx\":";
        append_float(out, lb.sprite_px);
        out += ",\"hpx\":";
        append_float(out, lb.hex_px);
        out += ",\"kind\":";
        append_int(out, lb.kind);
        out += ",\"ref_id\":";
        append_int(out, lb.ref_id);
        out += ",\"country_id\":";
        append_int(out, lb.country_id);
        out += ",\"hp\":";
        append_int(out, lb.hp);
        out += ",\"max_hp\":";
        append_int(out, lb.max_hp);
        out += ",\"unit_count\":";
        append_int(out, lb.unit_count);
        out += ",\"commander_id\":";
        append_int(out, lb.commander_id);
        out += ",\"hub_level\":";
        append_int(out, lb.hub_level);
        out += ",\"hk\":";
        append_int(out, lb.hub_kind);
        out += ",\"army\":";
        append_int(out, lb.army_type);
        out += ",\"grade\":";
        append_int(out, lb.grade);
        out += ",\"morale\":";
        append_int(out, lb.morale);
        out += ",\"ap\":";
        append_int(out, lb.ap);
        out += ",\"max_ap\":";
        append_int(out, lb.max_ap);
        out += ",\"fr\":";
        append_int(out, lb.facing_right ? 1 : 0);
        out += ",\"atk\":";
        append_int(out, lb.attackable ? 1 : 0);
        out += ",\"ord_idx\":";
        append_int(out, lb.ordnance_atlas_idx);
        out += ",\"cons_idx\":";
        append_int(out, lb.consumable_atlas_idx);
        out += ",\"cohesion\":";
        append_int(out, lb.cohesion);
        out += ",\"sup_st\":";
        append_int(out, lb.supply_state);
        out += ",\"flags\":";
        append_int(out, lb.flags);
        out += ",\"tag\":";
        append_json_escaped(out, lb.country_tag);
        out += ",\"text\":";
        append_json_escaped(out, lb.text);
        out += ",\"subtext\":";
        append_json_escaped(out, lb.subtext);
        out += ",\"rgb\":[";
        append_int(out, lb.accent_rgb[0]);
        out.push_back(',');
        append_int(out, lb.accent_rgb[1]);
        out.push_back(',');
        append_int(out, lb.accent_rgb[2]);
        out += "]}";
    }
    out.push_back(']');

    // Selected tile screen coordinates for EW4 golden selection hex/brackets
    if (w.selected_tile() >= 0 && w.width() > 0 && w.height() > 0) {
        const auto [su, sv] = ew4::gles::GlesSceneBuilder::tile_center_uv(w.selected_tile(), w.width(), w.height());
        const auto [sx_sel, sy_sel] = cam.uv_to_screen(su, sv);
        out += ",\"sel_xy\":[";
        append_float(out, sx_sel);
        out.push_back(',');
        append_float(out, sy_sel);
        out.push_back(']');
    }

    // Visible reachable movement hex coordinates for EW4 move.png markers
    if (snap && !snap->reachable_tiles.empty() && cam.tier() != ew4::gles::SemanticZoomTier::global_strategic) {
        out += ",\"reach_pts\":[";
        bool first_r = true;
        std::size_t r_emitted = 0;
        for (const std::int32_t rt : snap->reachable_tiles) {
            if (rt == w.selected_tile() || rt < 0) {
                continue;
            }
            const auto [ru, rv] = ew4::gles::GlesSceneBuilder::tile_center_uv(rt, w.width(), w.height());
            const auto [rsx, rsy] = cam.uv_to_screen(ru, rv);
            if (rsx < -40.0f || rsx > static_cast<float>(cam.viewport_w) + 40.0f ||
                rsy < -40.0f || rsy > static_cast<float>(cam.viewport_h) + 40.0f) {
                continue;
            }
            if (!first_r) {
                out.push_back(',');
            }
            first_r = false;
            append_float(out, rsx);
            out.push_back(',');
            append_float(out, rsy);
            if (++r_emitted >= 180u) {
                break;
            }
        }
        out.push_back(']');
    }

    // Cohesive EW4 terrain clusters (mountains, hills, forests, desert, waves) with EW4-style ±0.16 hex offsets
    if (cam.tier() != ew4::gles::SemanticZoomTier::global_strategic && w.width() > 0 && w.height() > 0) {
        const std::int32_t ww = w.width();
        const std::int32_t wh = w.height();
        const float hu = cam.u_span() * 0.56f;
        const float hv = cam.v_span() * 0.56f;
        const std::int32_t r0 = std::clamp(static_cast<std::int32_t>(std::floor((cam.cam_v - hv) * wh)), 0, wh - 1);
        const std::int32_t r1 = std::clamp(static_cast<std::int32_t>(std::ceil((cam.cam_v + hv) * wh)), 0, wh - 1);
        const std::int32_t c_mid = static_cast<std::int32_t>(std::round(cam.cam_u * static_cast<float>(ww)));
        const std::int32_t c_half = std::min(ww / 2, static_cast<std::int32_t>(std::ceil(hu * static_cast<float>(ww))) + 2);
        out += ",\"terr_pts\":[";
        bool first_t = true;
        std::size_t t_emitted = 0;
        const auto &wtiles = w.tiles();
        for (std::int32_t row = r0; row <= r1 && t_emitted < 520u; ++row) {
            for (std::int32_t dc = -c_half; dc <= c_half && t_emitted < 520u; ++dc) {
                std::int32_t col = (c_mid + dc) % ww;
                if (col < 0) col += ww;
                const std::int32_t tid = row * ww + col;
                const auto &tl = wtiles[static_cast<std::size_t>(tid)];
                if (tl.corps_id != 0 || w.find_hub_at_tile(tid) != nullptr) {
                    continue;
                }
                const auto ter = tl.terrain_id;
                std::int32_t tkind = -1;
                std::int32_t tvar = 0;
                const std::int32_t h_seed = (tid * 37 + row * 17 + col * 13) & 0x7FFFFFFF;
                if (ter == 2) {
                    tkind = 3; // cohesive EW4 2-sprite mountain peak + alpine cedar/pine cluster
                    tvar = h_seed % 6;
                } else if (ter == 4 && (h_seed % 2 == 0)) {
                    tkind = 2; // rolling hills pair
                    tvar = h_seed % 6;
                } else if (ter == 5 && (h_seed % 3 == 0)) {
                    tkind = 4; // desert sand dune
                    tvar = h_seed % 9;
                } else if (ter == 6 && (h_seed % 3 == 0)) {
                    tkind = 5; // boreal / alpine snow cedar cluster
                    tvar = h_seed % 6;
                } else if (ter == 3 && (h_seed % 3 == 0)) {
                    tkind = (row >= 74 && row <= 126) ? 6 : 1; // lush EW4 broadleaf cypress in temperate Europe/China, pine north
                    tvar = h_seed % 6;
                } else if (ter == 7 && (h_seed % 3 == 0)) {
                    tkind = 6; // Mediterranean / Jiangnan broadleaf cypress cluster
                    tvar = h_seed % 6;
                } else if (ter == 8 && (h_seed % 3 == 0)) {
                    tkind = 7; // tropical palm grove
                    tvar = h_seed % 6;
                } else if (ter == 9 && (h_seed % 4 == 0)) {
                    tkind = 8; // arid cactus scrub
                    tvar = h_seed % 6;
                } else if (ter == 1 && !tl.is_coastal() && ((tid * 29 + row * 19) % 97 == 0)) {
                    bool open_water = true;
                    for (const std::int32_t nb : w.grid().neighbors(tid)) {
                        if (wtiles[static_cast<std::size_t>(nb)].is_land()) {
                            open_water = false;
                            break;
                        }
                    }
                    if (open_water) {
                        tkind = 0; // open ocean wave ripple far from shore
                        tvar = (tid * 3) % 7;
                    }
                }
                if (tkind < 0) {
                    continue;
                }
                auto [tu, tv] = ew4::gles::GlesSceneBuilder::tile_center_uv(tid, ww, wh);
                // Deterministic subtle sub-hex offset (±0.16 hex) matching original EW4 12-byte cell visual offsets
                const float jx = (static_cast<float>((h_seed % 17) - 8) / 8.0f) * (0.16f / static_cast<float>(ww));
                const float jy = (static_cast<float>(((h_seed / 17) % 17) - 8) / 8.0f) * (0.16f / static_cast<float>(wh));
                tu += jx;
                tv += jy;
                const auto [tsx, tsy] = cam.uv_to_screen(tu, tv);
                if (!first_t) {
                    out.push_back(',');
                }
                first_t = false;
                append_float(out, tsx);
                out.push_back(',');
                append_float(out, tsy);
                out.push_back(',');
                append_int(out, tkind);
                out.push_back(',');
                append_int(out, tvar);
                ++t_emitted;
            }
        }
        out.push_back(']');
    }
}

std::string build_labels_json_locked(const ew4::global::GlobalWorld &w, const ew4::gles::CameraState &cam,
                                     const std::vector<ew4::gles::ProjectedMapLabel> &labels) {
    std::string out;
    out.reserve(4096);
    const float hex_px_cam =
        (1.0f / (static_cast<float>(std::max(1, w.width())) * std::max(0.0001f, cam.u_span()))) *
        static_cast<float>(std::max(1, cam.viewport_w));
    out += "{\"ok\":true,\"cam\":{\"hpx\":";
    append_float(out, hex_px_cam);
    out.push_back('}');
    append_overlay_json_fields(out, w, cam, labels);
    out.push_back('}');
    return out;
}
} // namespace ew4::world_ui
