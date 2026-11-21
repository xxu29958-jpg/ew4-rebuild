#include "world_snapshot.hpp"
#include <algorithm>
#include <cmath>

namespace ew4::world_ui {

namespace {
const char *terrain_name_zh(std::uint8_t t) noexcept {
    switch (static_cast<ew4::global::GlobalTerrain>(t)) {
    case ew4::global::GlobalTerrain::plain:
        return "平原";
    case ew4::global::GlobalTerrain::sea:
        return "海洋";
    case ew4::global::GlobalTerrain::mountain:
        return "高山";
    case ew4::global::GlobalTerrain::forest:
        return "森林";
    case ew4::global::GlobalTerrain::hills:
        return "丘陵";
    case ew4::global::GlobalTerrain::desert:
        return "沙漠";
    case ew4::global::GlobalTerrain::boreal:
        return "冻原";
    default:
        return "未知";
    }
}

const char *hub_kind_name_zh(ew4::global::HubKind k) noexcept {
    switch (k) {
    case ew4::global::HubKind::city:
        return "城市";
    case ew4::global::HubKind::factory:
        return "兵工厂";
    case ew4::global::HubKind::fortress:
        return "星形要塞";
    case ew4::global::HubKind::port:
        return "军港";
    case ew4::global::HubKind::farm:
        return "农庄";
    case ew4::global::HubKind::trade_post:
        return "商站";
    case ew4::global::HubKind::stable:
        return "马厩";
    default:
        return "据点";
    }
}

const char *order_kind_name_zh(ew4::global::CorpsOrderKind k) noexcept {
    switch (k) {
    case ew4::global::CorpsOrderKind::idle:
        return "待命";
    case ew4::global::CorpsOrderKind::march:
        return "行军";
    case ew4::global::CorpsOrderKind::defend:
        return "固守";
    case ew4::global::CorpsOrderKind::blockade:
        return "封锁";
    case ew4::global::CorpsOrderKind::escort:
        return "护航";
    case ew4::global::CorpsOrderKind::assemble:
        return "集结";
    default:
        return "待命";
    }
}

const char *category_name_zh(std::int32_t cat) noexcept {
    switch (cat) {
    case 0:
        return "步兵";
    case 1:
        return "骑兵";
    case 2:
        return "炮兵";
    case 3:
        return "舰队";
    default:
        return "部队";
    }
}

} // namespace

void append_selected_tile(std::string& out, const ew4::global::GlobalWorld& w,
                          const ew4::global::GlobalRenderSnapshot* snap) {
    // Selected tile / province / hub / corps
    out += ",\"selected\":{";
    const std::int32_t st = w.selected_tile();
    out += "\"tile_id\":";
    append_int(out, st);
    if (st >= 0 && static_cast<std::size_t>(st) < w.tiles().size()) {
        const auto &tile = w.tiles()[static_cast<std::size_t>(st)];
        out += ",\"terrain_zh\":";
        append_json_escaped(out, terrain_name_zh(tile.terrain_id));
        out += ",\"is_land\":";
        out += (tile.is_land() ? "true" : "false");
        out += ",\"has_river\":";
        out += (tile.has_river() ? "true" : "false");
        out += ",\"is_coastal\":";
        out += (tile.is_coastal() ? "true" : "false");
        out += ",\"lon\":";
        append_float(out, w.u_to_lon(static_cast<float>(st % w.width()) / static_cast<float>(w.width())));
        out += ",\"lat\":";
        append_float(out, w.v_to_lat(static_cast<float>(st / w.width()) / static_cast<float>(std::max(1, w.height() - 1))));
        out += ",\"sovereign_id\":";
        append_int(out, tile.sovereign_country);
        out += ",\"controller_id\":";
        append_int(out, tile.controller_country);
        if (tile.sovereign_country >= 0 && static_cast<std::size_t>(tile.sovereign_country) < w.countries().size()) {
            out += ",\"sovereign_zh\":";
            append_json_escaped(out, w.countries()[static_cast<std::size_t>(tile.sovereign_country)].name_zh);
        }
        if (tile.controller_country >= 0 && static_cast<std::size_t>(tile.controller_country) < w.countries().size()) {
            out += ",\"controller_zh\":";
            append_json_escaped(out, w.countries()[static_cast<std::size_t>(tile.controller_country)].name_zh);
        }

        if (tile.province_id >= 0 && static_cast<std::size_t>(tile.province_id) < w.provinces().size()) {
            const auto &pr = w.provinces()[static_cast<std::size_t>(tile.province_id)];
            out += ",\"province_id\":";
            append_int(out, pr.id);
            out += ",\"province_zh\":";
            append_json_escaped(out, pr.name_zh);
            out += ",\"governor_enabled\":";
            out += (pr.governor_enabled ? "true" : "false");
            out += ",\"governor_focus\":";
            append_int(out, static_cast<std::int32_t>(pr.governor_focus));
            out += ",\"unrest\":";
            append_int(out, pr.unrest);
            out += ",\"fort_level\":";
            append_int(out, pr.fort_level);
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
            out += ",\"arsenal_level\":";
            append_int(out, pr.arsenal_level);
        } else {
            out += ",\"province_id\":-1";
        }

        const auto *hub = w.find_hub_at_tile(st);
        if (hub) {
            out += ",\"hub_id\":";
            append_int(out, hub->id);
            out += ",\"hub_zh\":";
            append_json_escaped(out, hub->name_zh);
            out += ",\"hub_kind_zh\":";
            append_json_escaped(out, hub_kind_name_zh(hub->kind));
            out += ",\"hub_is_port\":";
            append_json_escaped(out, hub->kind == ew4::global::HubKind::port ? "1" : "0");
            // Keep boolean compatibility for Java optBoolean("hub_is_port")
            out.resize(out.size() - 3);
            out += (hub->kind == ew4::global::HubKind::port ? "true" : "false");
            out += ",\"hub_level\":";
            append_int(out, hub->level);
            out += ",\"hub_kind\":";
            append_int(out, static_cast<std::int32_t>(hub->kind));
            out += ",\"hub_is_capital\":";
            out += (hub->is_capital ? "true" : "false");
            out += ",\"hub_hp\":";
            append_int(out, hub->hp);
            out += ",\"hub_max_hp\":";
            append_int(out, hub->max_hp);
            out += ",\"blockaded\":";
            out += (hub->blockaded ? "true" : "false");
            out += ",\"local_arsenal\":";
            append_int(out, hub->local_arsenal);
            out += ",\"local_food\":";
            append_int(out, hub->local_food);
            out += ",\"local_industry\":";
            append_int(out, hub->local_industry);
            out += ",\"local_ordnance\":[";
            for (std::size_t oi = 0; oi < hub->local_ordnance.size(); ++oi) {
                if (oi > 0) {
                    out.push_back(',');
                }
                const auto &os = ew4::global::ordnance_spec(hub->local_ordnance[oi]);
                out += "{\"id\":";
                append_int(out, static_cast<std::int32_t>(os.id));
                out += ",\"ew4_id\":";
                append_int(out, os.ew4_item_id);
                out += ",\"atlas\":";
                append_int(out, os.atlas_index);
                out += ",\"name\":";
                append_json_escaped(out, os.name_zh);
                out.push_back('}');
            }
            out += "],\"local_consumables\":[";
            for (std::size_t ci = 0; ci < hub->local_consumables.size(); ++ci) {
                if (ci > 0) {
                    out.push_back(',');
                }
                const auto &cs = ew4::global::consumable_spec(hub->local_consumables[ci]);
                out += "{\"id\":";
                append_int(out, static_cast<std::int32_t>(cs.id));
                out += ",\"atlas\":";
                append_int(out, cs.atlas_index);
                out += ",\"name\":";
                append_json_escaped(out, cs.name_zh);
                out.push_back('}');
            }
            out.push_back(']');
        } else {
            out += ",\"hub_id\":-1";
        }

        const auto *sel_corps = w.selected_corps_id() > 0 ? w.find_corps(w.selected_corps_id()) : nullptr;
        if (sel_corps) {
            out += ",\"corps_id\":";
            append_int(out, sel_corps->id);
            out += ",\"corps_zh\":";
            append_json_escaped(out, sel_corps->name_zh);
            out += ",\"corps_country\":";
            append_int(out, sel_corps->country_id);
            out += ",\"corps_commander\":";
            append_json_escaped(out, sel_corps->commander_name);
            out += ",\"corps_strength\":";
            append_int(out, sel_corps->total_strength());
            out += ",\"corps_max_strength\":";
            append_int(out, sel_corps->total_max_strength());
            out += ",\"corps_ap\":";
            append_int(out, sel_corps->ap_remaining);
            out += ",\"corps_max_ap\":";
            append_int(out, sel_corps->movement_allowance());
            out += ",\"corps_tile_id\":";
            append_int(out, sel_corps->tile_id);
            out += ",\"corps_army_type\":";
            append_int(out, sel_corps->units.empty() ? 0 : sel_corps->units.front().army_type);
            out += ",\"corps_grade\":";
            append_int(out, sel_corps->units.empty() ? 0 : sel_corps->units.front().grade);
            out += ",\"corps_morale\":";
            append_int(out, sel_corps->units.empty() ? 0 : sel_corps->units.front().morale);
            out += ",\"corps_assault_used\":";
            out += (sel_corps->assault_used ? "true" : "false");
            out += ",\"corps_attack_locked\":";
            out += (sel_corps->attack_locked ? "true" : "false");
            out += ",\"corps_supply\":";
            append_int(out, sel_corps->supply_status);
            out += ",\"corps_is_navy\":";
            out += (sel_corps->is_navy ? "true" : "false");
            out += ",\"corps_order_zh\":";
            append_json_escaped(out, order_kind_name_zh(sel_corps->order_kind));
            out += ",\"corps_reachable_count\":";
            append_int(out, snap ? static_cast<std::int64_t>(snap->reachable_tiles.size()) : 0);
            out += ",\"corps_attackable_count\":";
            append_int(out, snap ? static_cast<std::int64_t>(snap->attackable_tiles.size()) : 0);
            out += ",\"corps_cohesion\":";
            append_int(out, sel_corps->average_cohesion());
            out += ",\"corps_supply_state\":";
            append_int(out, static_cast<std::int32_t>(sel_corps->supply_state));
            out += ",\"corps_supply_zh\":";
            append_json_escaped(out, ew4::global::supply_status_name_zh(sel_corps->supply_state));
            out += ",\"carried_supply\":";
            append_int(out, sel_corps->carried_supply);
            out += ",\"max_carried_supply\":";
            append_int(out, sel_corps->max_carried_supply);
            out += ",\"isolated_ammo\":";
            append_int(out, sel_corps->isolated_munition_rounds);
            out += ",\"naval_mission\":";
            append_int(out, static_cast<std::int32_t>(sel_corps->naval_mission));
            out += ",\"naval_mission_zh\":";
            append_json_escaped(out, ew4::global::naval_mission_name_zh(sel_corps->naval_mission));
            out += ",\"max_ord_slots\":";
            append_int(out, static_cast<std::int32_t>(sel_corps->max_ordnance_slots()));
            out += ",\"ordnance\":[";
            for (std::size_t oi = 0; oi < sel_corps->ordnance_slots.size(); ++oi) {
                if (oi > 0) {
                    out.push_back(',');
                }
                const auto &os = ew4::global::ordnance_spec(sel_corps->ordnance_slots[oi]);
                out += "{\"id\":";
                append_int(out, static_cast<std::int32_t>(os.id));
                out += ",\"ew4_id\":";
                append_int(out, os.ew4_item_id);
                out += ",\"atlas\":";
                append_int(out, os.atlas_index);
                out += ",\"name\":";
                append_json_escaped(out, os.name_zh);
                out += ",\"effect\":";
                append_json_escaped(out, os.effect_zh);
                out.push_back('}');
            }
            const auto &fcs = ew4::global::consumable_spec(sel_corps->field_slot);
            out += "],\"consumable\":{\"id\":";
            append_int(out, static_cast<std::int32_t>(fcs.id));
            out += ",\"ew4_id\":";
            append_int(out, fcs.ew4_item_id);
            out += ",\"atlas\":";
            append_int(out, fcs.atlas_index);
            out += ",\"charges\":";
            append_int(out, sel_corps->field_charges);
            out += ",\"active\":";
            out += (fcs.is_active_tactical ? "true" : "false");
            out += ",\"name\":";
            append_json_escaped(out, fcs.name_zh);
            out += ",\"effect\":";
            append_json_escaped(out, fcs.effect_zh);
            out += "},\"cmd_id\":";
            append_int(out, sel_corps->commander_id);
            out += ",\"regalia\":[";
            const auto *cmd_st = w.find_commander(sel_corps->commander_id);
            for (std::size_t rsi = 0; rsi < 3; ++rsi) {
                if (rsi > 0) {
                    out.push_back(',');
                }
                const auto rid = cmd_st ? cmd_st->regalia[rsi] : ew4::global::RegaliaId::none;
                const auto &rs = ew4::global::regalia_spec(rid);
                out += "{\"slot\":";
                append_int(out, static_cast<std::int32_t>(rsi));
                out += ",\"id\":";
                append_int(out, static_cast<std::int32_t>(rid));
                out += ",\"ew4_id\":";
                append_int(out, rs.ew4_item_id);
                out += ",\"atlas\":";
                append_int(out, rs.atlas_index);
                out += ",\"name\":";
                append_json_escaped(out, rs.name_zh);
                out += ",\"effect\":";
                append_json_escaped(out, rs.effect_zh);
                out.push_back('}');
            }
            out += "],\"corps_units\":[";
            for (std::size_t ui = 0; ui < sel_corps->units.size(); ++ui) {
                if (ui > 0) {
                    out.push_back(',');
                }
                const auto &u = sel_corps->units[ui];
                out += "{\"cat_zh\":";
                append_json_escaped(out, category_name_zh(u.category));
                out += ",\"str\":";
                append_int(out, u.strength);
                out += ",\"max_str\":";
                append_int(out, u.max_strength);
                out += ",\"grade\":";
                append_int(out, u.grade);
                out.push_back('}');
            }
            out.push_back(']');
        } else {
            out += ",\"corps_id\":0";
        }
    }
    out.push_back('}');
}
} // namespace ew4::world_ui
