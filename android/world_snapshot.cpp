#include "world_snapshot.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ew4::world_ui {

std::string build_state_json_locked(const ew4::global::GlobalWorld &w, const ew4::gles::CameraState &cam,
                                    const std::vector<ew4::gles::ProjectedMapLabel> &labels, bool include_details, std::string_view last_action_message) {
    const auto snap = w.snapshot();
    const std::int32_t player_cid = w.player_country();
    std::string out;
    out.reserve(include_details ? 24576 : 6144);

    out += "{\"ready\":true,\"version\":";
    append_int(out, snap ? static_cast<std::int64_t>(snap->version) : 0);

    // Camera state
    out += ",\"cam\":{\"u\":";
    append_float(out, cam.cam_u);
    out += ",\"v\":";
    append_float(out, cam.cam_v);
    out += ",\"u_span\":";
    append_float(out, cam.u_span());
    out += ",\"v_span\":";
    append_float(out, cam.v_span());
    out += ",\"zoom\":";
    append_float(out, cam.zoom);
    out += ",\"zoom_t\":";
    append_float(out, cam.zoom_t());
    out += ",\"tier\":";
    append_int(out, static_cast<std::int32_t>(cam.tier()));
    out += ",\"vp_w\":";
    append_int(out, cam.viewport_w);
    out += ",\"vp_h\":";
    append_int(out, cam.viewport_h);
    const float hex_px_cam =
        (1.0f / (static_cast<float>(std::max(1, w.width())) * std::max(0.0001f, cam.u_span()))) *
        static_cast<float>(std::max(1, cam.viewport_w));
    out += ",\"hpx\":";
    append_float(out, hex_px_cam);
    out.push_back('}');

    // World metadata
    out += ",\"world\":{\"width\":";
    append_int(out, w.width());
    out += ",\"height\":";
    append_int(out, w.height());
    out += ",\"year\":";
    append_int(out, w.year());
    out += ",\"quarter\":";
    append_int(out, w.quarter());
    out += ",\"round\":";
    append_int(out, w.round());
    out += ",\"date_zh\":";
    append_json_escaped(out, w.round_date_zh());
    out += ",\"player_country\":";
    append_int(out, player_cid);
    out += ",\"selected_tile\":";
    append_int(out, w.selected_tile());
    out += ",\"selected_corps_id\":";
    append_int(out, w.selected_corps_id());
    out += ",\"notice\":";
    append_json_escaped(out, snap ? std::string_view(snap->notice) : last_action_message);
    const auto &eg = w.endgame_progress();
    out += ",\"endgame\":{\"state\":";
    append_int(out, static_cast<std::int32_t>(eg.state));
    out += ",\"consec\":";
    append_int(out, eg.consecutive_hegemony_rounds);
    out += ",\"req\":";
    append_int(out, eg.required_rounds);
    out += ",\"bound\":";
    append_int(out, eg.controlled_or_bound_countries);
    out += ",\"active\":";
    append_int(out, eg.total_active_countries);
    out += ",\"summary_zh\":";
    append_json_escaped(out, eg.summary_zh);
    std::int32_t adv_pid = 0;
    if (w.selected_tile() >= 0 && static_cast<std::size_t>(w.selected_tile()) < w.tiles().size() &&
        w.tiles()[static_cast<std::size_t>(w.selected_tile())].province_id >= 0) {
        adv_pid = w.tiles()[static_cast<std::size_t>(w.selected_tile())].province_id;
    } else if (player_cid >= 0 && static_cast<std::size_t>(player_cid) < w.countries().size()) {
        const auto cap = w.countries()[static_cast<std::size_t>(player_cid)].capital_tile;
        if (cap >= 0 && static_cast<std::size_t>(cap) < w.tiles().size() && w.tiles()[static_cast<std::size_t>(cap)].province_id >= 0) {
            adv_pid = w.tiles()[static_cast<std::size_t>(cap)].province_id;
        }
    }
    const auto adv = w.assess_theater(player_cid, adv_pid);
    out += "},\"advisor\":{\"province_id\":";
    append_int(out, adv.province_id);
    out += ",\"province_zh\":";
    append_json_escaped(out, adv.province_name);
    out += ",\"frontline\":";
    append_int(out, adv.friendly_frontline_corps);
    out += ",\"in_transit\":";
    append_int(out, adv.friendly_in_transit_batches);
    out += ",\"ready_ord\":";
    append_int(out, adv.ready_ordnance_count);
    out += ",\"ready_cons\":";
    append_int(out, adv.ready_consumable_count);
    out += ",\"scouted_enemy\":";
    append_int(out, adv.scouted_enemy_corps);
    out += ",\"hidden_fog\":";
    append_int(out, adv.hidden_fog_tiles);
    out += ",\"used_slots\":";
    append_int(out, adv.used_convoy_slots);
    out += ",\"max_slots\":";
    append_int(out, adv.max_convoy_slots);
    out += ",\"next_eta\":";
    append_int(out, adv.next_eta_rounds);
    out += ",\"supply_zh\":";
    append_json_escaped(out, ew4::global::supply_status_name_zh(adv.supply_status));
    out += ",\"bottleneck_zh\":";
    append_json_escaped(out, adv.bottleneck_zh);
    out += "}}";

    // Player summary
    std::int32_t p_provs = 0;
    std::int32_t p_manpower = 0;
    for (const auto &p : w.provinces()) {
        if (p.sovereign_country == player_cid) {
            ++p_provs;
            p_manpower += p.manpower_pool;
        }
    }
    std::int32_t p_corps = 0;
    std::int32_t p_idle_corps = 0;
    for (const auto &c : w.corps()) {
        if (c.country_id == player_cid) {
            ++p_corps;
            if (c.ap_remaining > 0) {
                ++p_idle_corps;
            }
        }
    }
    std::int32_t p_wars = 0;
    for (const auto &other : w.countries()) {
        if (other.id != player_cid && w.are_at_war(player_cid, other.id)) {
            ++p_wars;
        }
    }

    if (player_cid >= 0 && static_cast<std::size_t>(player_cid) < w.countries().size()) {
        const auto &pc = w.countries()[static_cast<std::size_t>(player_cid)];
        out += ",\"player\":{\"id\":";
        append_int(out, pc.id);
        out += ",\"tag\":";
        append_json_escaped(out, pc.tag);
        out += ",\"name_zh\":";
        append_json_escaped(out, pc.name_zh);
        out += ",\"name_en\":";
        append_json_escaped(out, pc.name_en);
        out += ",\"money\":";
        append_int(out, pc.money);
        out += ",\"industry\":";
        append_int(out, pc.industry);
        out += ",\"food\":";
        append_int(out, pc.food);
        out += ",\"threat\":";
        append_int(out, pc.threat_score);
        out += ",\"war_exhaustion\":";
        append_int(out, pc.war_exhaustion);
        out += ",\"gov_money\":";
        append_int(out, pc.governor_budget_money);
        out += ",\"gov_industry\":";
        append_int(out, pc.governor_budget_industry);
        out += ",\"manpower\":";
        append_int(out, p_manpower);
        out += ",\"reforms\":[";
        for (std::size_t ri = 0; ri < 4; ++ri) {
            if (ri > 0) {
                out.push_back(',');
            }
            append_int(out, pc.reforms[ri]);
        }
        out += "],\"provinces\":";
        append_int(out, p_provs);
        out += ",\"corps\":";
        append_int(out, p_corps);
        out += ",\"idle_corps\":";
        append_int(out, p_idle_corps);
        out += ",\"wars\":";
        append_int(out, p_wars);
        out += ",\"rgb\":[";
        append_int(out, pc.fill_rgba[0]);
        out.push_back(',');
        append_int(out, pc.fill_rgba[1]);
        out.push_back(',');
        append_int(out, pc.fill_rgba[2]);
        out += "]}";
    }

    append_selected_tile(out, w, snap.get());

    append_overlay_json_fields(out, w, cam, labels);

    // Minimap dots for major hubs/capitals (compact, <= 36 capitals/pivots)
    out += ",\"minimap_pins\":[";
    bool first_pin = true;
    for (const auto &h : w.hubs()) {
        if (!h.is_capital && !h.is_strategic_pivot) {
            continue;
        }
        if (h.tile_id < 0 || static_cast<std::size_t>(h.tile_id) >= w.tiles().size()) {
            continue;
        }
        const auto [hu, hv] = ew4::gles::GlesSceneBuilder::tile_center_uv(h.tile_id, w.width(), w.height());
        const auto ctrl = w.tiles()[static_cast<std::size_t>(h.tile_id)].controller_country;
        std::array<std::uint8_t, 3> rgb{220, 200, 140};
        if (ctrl >= 0 && static_cast<std::size_t>(ctrl) < w.countries().size()) {
            const auto &c = w.countries()[static_cast<std::size_t>(ctrl)];
            rgb = {c.fill_rgba[0], c.fill_rgba[1], c.fill_rgba[2]};
        }
        if (!first_pin) {
            out.push_back(',');
        }
        first_pin = false;
        out += "{\"u\":";
        append_float(out, hu);
        out += ",\"v\":";
        append_float(out, hv);
        out += ",\"cap\":";
        out += (h.is_capital ? "true" : "false");
        out += ",\"rgb\":[";
        append_int(out, rgb[0]);
        out.push_back(',');
        append_int(out, rgb[1]);
        out.push_back(',');
        append_int(out, rgb[2]);
        out += "]}";
    }
    out.push_back(']');

    if (include_details) append_world_details(out, w, player_cid);

    out.push_back('}');
    return out;
}
} // namespace ew4::world_ui
