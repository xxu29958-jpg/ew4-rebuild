#include "world_snapshot.hpp"
#include <algorithm>
#include <cmath>

namespace ew4::world_ui {

void append_world_details(std::string& out, const ew4::global::GlobalWorld& w, int player_cid) {
    out += ",\"countries\":[";
    for (std::size_t i = 0; i < w.countries().size(); ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        const auto &c = w.countries()[i];
        const auto rel = w.relation_between(player_cid, c.id);
        std::int32_t c_war_id = 0;
        std::int32_t c_warscore = 0;
        for (const auto &war : w.wars()) {
            const bool p_att = std::find(war.attackers.begin(), war.attackers.end(), player_cid) != war.attackers.end();
            const bool p_def = std::find(war.defenders.begin(), war.defenders.end(), player_cid) != war.defenders.end();
            const bool o_att = std::find(war.attackers.begin(), war.attackers.end(), c.id) != war.attackers.end();
            const bool o_def = std::find(war.defenders.begin(), war.defenders.end(), c.id) != war.defenders.end();
            if ((p_att && o_def) || (p_def && o_att)) {
                c_war_id = war.id;
                c_warscore = w.compute_bilateral_warscore(war.id, player_cid, c.id);
                break;
            }
        }
        std::int32_t c_provs = 0;
        for (const auto &pr : w.provinces()) {
            if (pr.sovereign_country == c.id) {
                ++c_provs;
            }
        }
        std::int32_t c_corps = 0;
        for (const auto &cr : w.corps()) {
            if (cr.country_id == c.id) {
                ++c_corps;
            }
        }
        bool has_trade = false;
        bool has_access = false;
        for (const auto &tr : w.treaties()) {
            const bool match_pair = (tr.country_a == player_cid && tr.country_b == c.id) ||
                                    (tr.country_b == player_cid && tr.country_a == c.id);
            if (!match_pair) {
                continue;
            }
            if (tr.kind == ew4::global::TreatyKind::trade) {
                has_trade = true;
            } else if (tr.kind == ew4::global::TreatyKind::access) {
                has_access = true;
            }
        }
        out += "{\"id\":";
        append_int(out, c.id);
        out += ",\"tag\":";
        append_json_escaped(out, c.tag);
        out += ",\"name_zh\":";
        append_json_escaped(out, c.name_zh);
        out += ",\"name_en\":";
        append_json_escaped(out, c.name_en);
        out += ",\"money\":";
        append_int(out, c.money);
        out += ",\"industry\":";
        append_int(out, c.industry);
        out += ",\"threat\":";
        append_int(out, c.threat_score);
        out += ",\"is_major\":";
        out += (c.is_major ? "true" : "false");
        out += ",\"eliminated\":";
        out += (c.eliminated ? "true" : "false");
        out += ",\"provinces\":";
        append_int(out, c_provs);
        out += ",\"corps\":";
        append_int(out, c_corps);
        out += ",\"affinity\":";
        append_int(out, rel.affinity);
        out += ",\"trust\":";
        append_int(out, rel.trust);
        out += ",\"war_memory\":";
        append_int(out, rel.war_memory);
        out += ",\"at_war\":";
        out += (w.are_at_war(player_cid, c.id) ? "true" : "false");
        out += ",\"allied\":";
        out += (w.are_allied(player_cid, c.id) ? "true" : "false");
        out += ",\"truce\":";
        out += (w.has_truce(player_cid, c.id) ? "true" : "false");
        out += ",\"trade\":";
        out += (has_trade ? "true" : "false");
        out += ",\"access\":";
        out += (has_access ? "true" : "false");
        out += ",\"war_id\":";
        append_int(out, c_war_id);
        out += ",\"warscore\":";
        append_int(out, c_warscore);
        out += ",\"rgb\":[";
        append_int(out, c.fill_rgba[0]);
        out.push_back(',');
        append_int(out, c.fill_rgba[1]);
        out.push_back(',');
        append_int(out, c.fill_rgba[2]);
        out += "]}";
    }
    out.push_back(']');

    // Provinces relevant to player (owned by player or sovereign belongs to an enemy at war)
    out += ",\"provinces\":[";
    bool first_prov = true;
    for (const auto &pr : w.provinces()) {
        const bool is_mine = (pr.sovereign_country == player_cid);
        const bool is_enemy = (pr.sovereign_country >= 0 && w.are_at_war(player_cid, pr.sovereign_country));
        if (!is_mine && !is_enemy) {
            continue;
        }
        std::int32_t ctrl = -1;
        if (pr.capital_tile >= 0 && static_cast<std::size_t>(pr.capital_tile) < w.tiles().size()) {
            ctrl = w.tiles()[static_cast<std::size_t>(pr.capital_tile)].controller_country;
        }
        if (!first_prov) {
            out.push_back(',');
        }
        first_prov = false;
        out += "{\"id\":";
        append_int(out, pr.id);
        out += ",\"name_zh\":";
        append_json_escaped(out, pr.name_zh);
        out += ",\"sovereign\":";
        append_int(out, pr.sovereign_country);
        out += ",\"controller\":";
        append_int(out, ctrl);
        const auto *cap_hub = w.find_hub_at_tile(pr.capital_tile);
        std::int32_t ord_cnt = static_cast<std::int32_t>(pr.depot_ordnance.size());
        std::int32_t cons_cnt = static_cast<std::int32_t>(pr.depot_consumables.size());
        for (const auto &h : w.hubs()) {
            if (h.province_id == pr.id) {
                ord_cnt += static_cast<std::int32_t>(h.local_ordnance.size());
                cons_cnt += static_cast<std::int32_t>(h.local_consumables.size());
            }
        }
        out += ",\"capital_tile\":";
        append_int(out, pr.capital_tile);
        out += ",\"capital_hub_id\":";
        append_int(out, cap_hub ? cap_hub->id : -1);
        out += ",\"manpower\":";
        append_int(out, pr.base_manpower);
        out += ",\"manpower_pool\":";
        append_int(out, pr.manpower_pool);
        out += ",\"manpower_max\":";
        append_int(out, pr.manpower_max);
        out += ",\"mob_pressure\":";
        append_int(out, pr.mobilization_pressure);
        out += ",\"stability\":";
        append_int(out, pr.stability);
        out += ",\"food_stock\":";
        append_int(out, pr.food_stock);
        out += ",\"ind_stock\":";
        append_int(out, pr.industry_stock);
        out += ",\"arsenal\":";
        append_int(out, pr.arsenal_level);
        out += ",\"ord_cnt\":";
        append_int(out, ord_cnt);
        out += ",\"cons_cnt\":";
        append_int(out, cons_cnt);
        out += ",\"depot_ord\":[";
        for (std::size_t oi = 0; oi < pr.depot_ordnance.size(); ++oi) {
            if (oi > 0) {
                out.push_back(',');
            }
            append_int(out, static_cast<std::int32_t>(pr.depot_ordnance[oi]));
        }
        out += "],\"depot_cons\":[";
        for (std::size_t ci = 0; ci < pr.depot_consumables.size(); ++ci) {
            if (ci > 0) {
                out.push_back(',');
            }
            append_int(out, static_cast<std::int32_t>(pr.depot_consumables[ci]));
        }
        out += "],\"governor\":";
        out += (pr.governor_enabled ? "true" : "false");
        out += ",\"focus\":";
        append_int(out, static_cast<std::int32_t>(pr.governor_focus));
        out += ",\"unrest\":";
        append_int(out, pr.unrest);
        out.push_back('}');
    }
    out.push_back(']');

    // Player-controlled hubs (forward arsenals & depots)
    out += ",\"hubs\":[";
    bool first_hub = true;
    for (const auto &h : w.hubs()) {
        if (h.tile_id < 0 || static_cast<std::size_t>(h.tile_id) >= w.tiles().size()) {
            continue;
        }
        if (w.tiles()[static_cast<std::size_t>(h.tile_id)].controller_country != player_cid) {
            continue;
        }
        if (!first_hub) {
            out.push_back(',');
        }
        first_hub = false;
        out += "{\"id\":";
        append_int(out, h.id);
        out += ",\"province_id\":";
        append_int(out, h.province_id);
        out += ",\"tile_id\":";
        append_int(out, h.tile_id);
        out += ",\"name_zh\":";
        append_json_escaped(out, h.name_zh);
        out += ",\"is_port\":";
        out += (h.kind == ew4::global::HubKind::port ? "true" : "false");
        out += ",\"is_capital\":";
        out += (h.is_capital ? "true" : "false");
        out += ",\"blockaded\":";
        out += (h.blockaded ? "true" : "false");
        out += ",\"arsenal\":";
        append_int(out, h.local_arsenal);
        out += ",\"food\":";
        append_int(out, h.local_food);
        out += ",\"ind\":";
        append_int(out, h.local_industry);
        out += ",\"ord\":[";
        for (std::size_t oi = 0; oi < h.local_ordnance.size(); ++oi) {
            if (oi > 0) {
                out.push_back(',');
            }
            append_int(out, static_cast<std::int32_t>(h.local_ordnance[oi]));
        }
        out += "],\"cons\":[";
        for (std::size_t ci = 0; ci < h.local_consumables.size(); ++ci) {
            if (ci > 0) {
                out.push_back(',');
            }
            append_int(out, static_cast<std::int32_t>(h.local_consumables[ci]));
        }
        out += "]}";
    }
    out.push_back(']');

    // Player transport corridors & capacity slots
    out += ",\"corridors\":[";
    bool first_cor = true;
    for (const auto &cor : w.corridors()) {
        if (cor.owner_country_id != player_cid) {
            continue;
        }
        if (!first_cor) {
            out.push_back(',');
        }
        first_cor = false;
        const std::int32_t risk =
            (cor.sea_lane_id >= 0) ? w.compute_sea_lane_interdiction_pct(player_cid, cor.sea_lane_id) : 0;
        out += "{\"id\":";
        append_int(out, cor.id);
        out += ",\"name_zh\":";
        append_json_escaped(out, cor.name_zh);
        out += ",\"from_hub_id\":";
        append_int(out, cor.from_hub_id);
        out += ",\"to_hub_id\":";
        append_int(out, cor.to_hub_id);
        out += ",\"sea_lane_id\":";
        append_int(out, cor.sea_lane_id);
        out += ",\"capacity\":";
        append_int(out, cor.capacity_slots);
        out += ",\"interdiction_pct\":";
        append_int(out, risk);
        out += ",\"slots\":[";
        for (std::size_t si = 0; si < cor.slots.size(); ++si) {
            if (si > 0) {
                out.push_back(',');
            }
            const auto &s = cor.slots[si];
            out += "{\"idx\":";
            append_int(out, static_cast<std::int32_t>(si));
            out += ",\"in_transit\":";
            out += (s.in_transit ? "true" : "false");
            out += ",\"task\":";
            append_int(out, static_cast<std::int32_t>(s.task));
            out += ",\"target_hub_id\":";
            append_int(out, s.target_hub_id);
            out += ",\"is_consumable\":";
            out += (s.is_consumable ? "true" : "false");
            out += ",\"item_id\":";
            append_int(out, s.item_id);
            out += ",\"eta\":";
            append_int(out, s.transit_eta_rounds);
            out += ",\"risk\":";
            append_int(out, s.interception_risk_pct);
            out += ",\"food\":";
            append_int(out, s.payload_food);
            out += ",\"ind\":";
            append_int(out, s.payload_industry);
            out += ",\"mp\":";
            append_int(out, s.payload_manpower);
            out.push_back('}');
        }
        out += "]}";
    }
    out.push_back(']');

    // Production & recruitment queues
    out += ",\"queues\":{\"recruit\":[";
    bool first_ro = true;
    for (const auto &ro : w.recruitment_orders()) {
        if (ro.country_id != player_cid) {
            continue;
        }
        if (!first_ro) {
            out.push_back(',');
        }
        first_ro = false;
        out += "{\"id\":";
        append_int(out, ro.id);
        out += ",\"hub_id\":";
        append_int(out, ro.hub_id);
        out += ",\"province_id\":";
        append_int(out, ro.province_id);
        out += ",\"unit_type\":";
        append_int(out, ro.unit_type);
        out += ",\"remaining\":";
        append_int(out, ro.remaining_rounds);
        out += ",\"paused\":";
        out += (ro.paused_by_blockade ? "true" : "false");
        out += ",\"reason\":";
        append_json_escaped(out, ro.blocked_reason);
        out.push_back('}');
    }
    out += "],\"ordnance\":[";
    bool first_oo = true;
    for (const auto &oo : w.ordnance_orders()) {
        if (oo.country_id != player_cid) {
            continue;
        }
        if (!first_oo) {
            out.push_back(',');
        }
        first_oo = false;
        out += "{\"id\":";
        append_int(out, oo.id);
        out += ",\"hub_id\":";
        append_int(out, oo.hub_id);
        out += ",\"province_id\":";
        append_int(out, oo.province_id);
        out += ",\"is_consumable\":";
        out += (oo.is_consumable ? "true" : "false");
        out += ",\"item_id\":";
        append_int(out, oo.item_id);
        out += ",\"quantity\":";
        append_int(out, oo.quantity);
        out += ",\"remaining\":";
        append_int(out, oo.remaining_rounds);
        out += ",\"paused\":";
        out += (oo.paused_by_blockade ? "true" : "false");
        out += ",\"reason\":";
        append_json_escaped(out, oo.blocked_reason);
        out.push_back('}');
    }
    out += "]}";

    // Commanders & Regalia
    out += ",\"commanders\":[";
    bool first_cm = true;
    for (const auto &cm : w.commanders()) {
        if (cm.country_id != player_cid) {
            continue;
        }
        if (!first_cm) {
            out.push_back(',');
        }
        first_cm = false;
        std::int32_t host_cid = 0;
        std::int32_t host_tile = -1;
        std::string host_name;
        for (const auto &cr : w.corps()) {
            if (cr.commander_id == cm.commander_id && cr.total_strength() > 0) {
                host_cid = cr.id;
                host_tile = cr.tile_id;
                host_name = cr.name_zh;
                break;
            }
        }
        out += "{\"id\":";
        append_int(out, cm.commander_id);
        out += ",\"name_zh\":";
        append_json_escaped(out, cm.name_zh);
        out += ",\"corps_id\":";
        append_int(out, host_cid);
        out += ",\"corps_name\":";
        append_json_escaped(out, host_name);
        out += ",\"tile_id\":";
        append_int(out, host_tile);
        out += ",\"regalia\":[";
        append_int(out, static_cast<std::int32_t>(cm.regalia[0]));
        out.push_back(',');
        append_int(out, static_cast<std::int32_t>(cm.regalia[1]));
        out.push_back(',');
        append_int(out, static_cast<std::int32_t>(cm.regalia[2]));
        out += "],\"transit_regalia\":";
        append_int(out, static_cast<std::int32_t>(cm.transit_regalia));
        out += ",\"transit_target_id\":";
        append_int(out, cm.transit_target_commander_id);
        out += ",\"transit_eta\":";
        append_int(out, cm.transit_eta_rounds);
        out.push_back('}');
    }
    out.push_back(']');

    // Protectorates
    out += ",\"protectorates\":[";
    bool first_pc = true;
    for (const auto &pc : w.protectorates()) {
        if (pc.suzerain_country_id != player_cid && pc.subject_country_id != player_cid) {
            continue;
        }
        if (!first_pc) {
            out.push_back(',');
        }
        first_pc = false;
        out += "{\"treaty_id\":";
        append_int(out, pc.treaty_id);
        out += ",\"suzerain\":";
        append_int(out, pc.suzerain_country_id);
        out += ",\"subject\":";
        append_int(out, pc.subject_country_id);
        out += ",\"tribute_pct\":";
        append_int(out, pc.tribute_pct);
        out += ",\"military_access\":";
        out += (pc.military_access ? "true" : "false");
        out += ",\"port_access\":";
        out += (pc.port_access ? "true" : "false");
        out += ",\"mutual_defense\":";
        out += (pc.mutual_defense ? "true" : "false");
        out.push_back('}');
    }
    out.push_back(']');
}
} // namespace ew4::world_ui
