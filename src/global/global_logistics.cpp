#include "global/global_world.hpp"
#include <algorithm>
#include <cmath>

namespace ew4::global {

namespace {
[[nodiscard]] OrdnanceDomain category_to_domain(std::int32_t category, bool is_navy) noexcept {
    if (is_navy || category == 3) {
        return OrdnanceDomain::navy;
    }
    if (category == 1) {
        return OrdnanceDomain::cavalry;
    }
    if (category == 2) {
        return OrdnanceDomain::artillery;
    }
    return OrdnanceDomain::infantry;
}

template <typename T>
[[nodiscard]] bool pop_item_from_vec(std::vector<T> &vec, T item) {
    auto it = std::find(vec.begin(), vec.end(), item);
    if (it == vec.end()) {
        return false;
    }
    vec.erase(it);
    return true;
}

[[nodiscard]] RegaliaSlotKind regalia_slot_for(RegaliaId id) noexcept {
    return regalia_spec(id).slot;
}

[[nodiscard]] bool corps_supports_ordnance_domain(const GlobalCorps &c, OrdnanceId oid) noexcept {
    const auto &spec = ordnance_spec(oid);
    if (spec.id == OrdnanceId::none) {
        return false;
    }
    if (spec.domain == OrdnanceDomain::navy) {
        return c.is_navy;
    }
    if (c.is_navy) {
        return false;
    }
    for (const auto &u : c.units) {
        if (u.strength > 0 && category_to_domain(u.category, false) == spec.domain) {
            return true;
        }
    }
    return spec.domain == OrdnanceDomain::infantry && !c.units.empty();
}

}  // namespace

ActionResult GlobalWorld::assign_corridor_slot(std::int32_t country_id, std::int32_t corridor_id,
                                               std::int32_t slot_index, ConvoySlotTask task,
                                               std::int32_t target_hub_id, bool is_consumable, std::uint8_t item_id) {
    TransportCorridor *cor = nullptr;
    for (auto &c : corridors_) {
        if (c.id == corridor_id) {
            cor = &c;
            break;
        }
    }
    if (!cor || cor->owner_country_id != country_id) {
        return {false, "bad_corridor", "未找到己方后勤运输干线", 0};
    }
    if (slot_index < 0 || static_cast<std::size_t>(slot_index) >= cor->slots.size()) {
        return {false, "bad_slot", "运力槽位越界", 0};
    }
    auto &slot = cor->slots[static_cast<std::size_t>(slot_index)];
    if (slot.in_transit) {
        return {false, "slot_busy", "该运力槽已有在途车队/船队（请先等待本批抵达或扩容航运改革）", 0};
    }
    if (task == ConvoySlotTask::idle) {
        return {false, "bad_task", "请选择具体运输任务", 0};
    }
    GlobalHub *src_hub = nullptr;
    GlobalHub *dst_hub = nullptr;
    for (auto &h : hubs_) {
        if (h.id == cor->from_hub_id) {
            src_hub = &h;
        }
        if (h.id == (target_hub_id > 0 ? target_hub_id : cor->to_hub_id)) {
            dst_hub = &h;
        }
    }
    if (!src_hub || !dst_hub || tiles_[static_cast<std::size_t>(src_hub->tile_id)].controller_country != country_id ||
        tiles_[static_cast<std::size_t>(dst_hub->tile_id)].controller_country != country_id) {
        return {false, "corridor_broken", "起点或终点兵站已失守，物理运输通道中断！", 0};
    }
    if (src_hub->province_id < 0 || static_cast<std::size_t>(src_hub->province_id) >= provinces_.size()) {
        return {false, "bad_province", "始发行省数据无效", 0};
    }
    auto &src_prov = provinces_[static_cast<std::size_t>(src_hub->province_id)];
    auto &country = countries_[static_cast<std::size_t>(country_id)];

    ConvoySlotAssignment next{};
    next.task = task;
    next.target_hub_id = dst_hub->id;
    next.is_consumable = is_consumable;
    next.item_id = item_id;
    next.transit_eta_rounds = (cor->sea_lane_id >= 0) ? 2 : 1;
    next.interception_risk_pct =
        (cor->sea_lane_id >= 0) ? compute_sea_lane_interdiction_pct(country_id, cor->sea_lane_id) : 0;

    if (task == ConvoySlotTask::supply) {
        if ((src_prov.food_stock + country.food) < 10 || (src_prov.industry_stock + country.industry) < 6) {
            return {false, "no_stock", "大后方可供拨运的粮秣与军工备料不足", 0};
        }
        const std::int32_t take_f = std::min(src_prov.food_stock, 10);
        src_prov.food_stock -= take_f;
        country.food = std::max(0, country.food - (10 - take_f));
        const std::int32_t take_i = std::min(src_prov.industry_stock, 6);
        src_prov.industry_stock -= take_i;
        country.industry = std::max(0, country.industry - (6 - take_i));
        next.payload_food = 10;
        next.payload_industry = 6;
    } else if (task == ConvoySlotTask::reinforce) {
        if (src_prov.manpower_pool < 1 || country.money < 20) {
            return {false, "no_manpower", "后方兵源或运费不足，无法编组战略调兵梯队", 0};
        }
        src_prov.manpower_pool -= 1;
        country.money -= 20;
        next.payload_manpower = 1;
    } else if (task == ConvoySlotTask::ordnance) {
        if (is_consumable) {
            const ConsumableId cid = static_cast<ConsumableId>(item_id);
            if (!pop_item_from_vec(src_hub->local_consumables, cid) &&
                !pop_item_from_vec(src_prov.depot_consumables, cid)) {
                return {false, "not_in_depot", "始发仓库内暂无该战地军需品，必须先定产完备才可调运！", 0};
            }
        } else {
            const OrdnanceId oid = static_cast<OrdnanceId>(item_id);
            if (!pop_item_from_vec(src_hub->local_ordnance, oid) &&
                !pop_item_from_vec(src_prov.depot_ordnance, oid)) {
                return {false, "not_in_depot", "始发兵站库存中暂无该制式军械，必须先在兵工厂排产制造！", 0};
            }
        }
    }

    next.in_transit = true;
    slot = next;
    notice_ = "已占用「" + cor->name_zh + "」槽位 #" + std::to_string(slot_index + 1) + "：" +
              std::string(convoy_task_name_zh(task)) + "（预计 " + std::to_string(next.transit_eta_rounds) + " 轮运抵）";
    publish_snapshot();
    return {true, "convoy_dispatched", notice_, next.transit_eta_rounds};
}

ActionResult GlobalWorld::reinforce_corps_at_depot(std::int32_t corps_id, std::int32_t unit_index) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c || unit_index < 0 || static_cast<std::size_t>(unit_index) >= c->units.size()) {
        return {false, "bad_args", "无效军团或编制单位", 0};
    }
    auto &unit = c->units[static_cast<std::size_t>(unit_index)];
    if (unit.strength <= 0 || unit.strength >= unit.max_strength) {
        return {false, "full_strength", "该部队当前已满编或已覆灭", 0};
    }
    GlobalProvince *prov = nullptr;
    GlobalHub *hub = nullptr;
    const bool near_hub = find_nearest_friendly_hub(*c, prov, hub) && prov && hub;
    std::string loc_zh = "野战军需补给";
    if (near_hub && prov->manpower_pool >= 1 && (hub->local_food + prov->food_stock) >= 4) {
        prov->manpower_pool -= 1;
        const std::int32_t from_hub = std::min(hub->local_food, 4);
        hub->local_food -= from_hub;
        prov->food_stock = std::max(0, prov->food_stock - (4 - from_hub));
        loc_zh = hub->name_zh;
    } else if (c->country_id >= 0 && static_cast<std::size_t>(c->country_id) < countries_.size()) {
        auto &ct = countries_[static_cast<std::size_t>(c->country_id)];
        if (ct.money < 18 || ct.food < 4) {
            return {false, "empty_depot", "财政或粮秣不足（应急补员需 18 金与 4 粮），亦无前沿兵站存货", 0};
        }
        ct.money -= 18;
        ct.food -= 4;
    } else {
        return {false, "empty_depot", "无效国家资产，无法补员", 0};
    }

    const std::int32_t old_str = unit.strength;
    unit.strength = std::min(unit.max_strength, unit.strength + 36);
    const bool has_manual = find_commander_regalia(c->commander_id, RegaliaId::field_manual) == RegaliaId::field_manual;
    const std::int32_t cohesion_drop = has_manual ? 7 : 14;
    unit.cohesion = std::max(30, unit.cohesion - cohesion_drop);
    c->ap_remaining = std::max(0, c->ap_remaining - 1);

    notice_ = c->name_zh + " 于 " + loc_zh + " 补充新兵 +" + std::to_string(unit.strength - old_str) +
              "（凝聚度-" + std::to_string(cohesion_drop) + "）";
    publish_snapshot();
    return {true, "reinforced", notice_, unit.strength - old_str};
}

ActionResult GlobalWorld::drill_corps(std::int32_t corps_id) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c) {
        return {false, "no_corps", "军团不存在", 0};
    }
    GlobalProvince *prov = nullptr;
    GlobalHub *hub = nullptr;
    if (!is_corps_at_supplied_hub(*c, prov, hub)) {
        return {false, "need_hub", "须在畅通补给兵站附近方可组织整训恢复凝聚度", 0};
    }
    if (c->ap_remaining <= 0) {
        return {false, "no_ap", "行动力不足，需下轮整备", 0};
    }
    c->ap_remaining = 0;
    for (auto &u : c->units) {
        if (u.strength > 0) {
            u.cohesion = std::min(100, u.cohesion + 18);
        }
    }
    notice_ = c->name_zh + " 完成休整演练，全军凝聚度提升至 " + std::to_string(c->average_cohesion()) + "%";
    publish_snapshot();
    return {true, "drilled", notice_, c->average_cohesion()};
}

ActionResult GlobalWorld::equip_ordnance(std::int32_t corps_id, OrdnanceId ordnance_id, std::size_t slot_index) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c) {
        return {false, "no_corps", "军团不存在", 0};
    }
    GlobalProvince *prov = nullptr;
    GlobalHub *hub = nullptr;
    if (!find_nearest_friendly_hub(*c, prov, hub) || !prov || !hub) {
        return {false, "missing_at_depot",
                "须靠近己方或盟友兵站仓库方能换装重军械", 0};
    }
    if (slot_index >= c->max_ordnance_slots()) {
        return {false, "slot_limit", "该军团未达近卫军械槽位上限", 0};
    }
    if (!corps_supports_ordnance_domain(*c, ordnance_id)) {
        return {false, "domain_mismatch", "该军械与本军团兵种编制不适配", 0};
    }
    if (!pop_item_from_vec(hub->local_ordnance, ordnance_id) &&
        !pop_item_from_vec(prov->depot_ordnance, ordnance_id)) {
        return {false, "missing_at_depot",
                "前线兵站与本行省仓库均无该实物军械！请先排产制造或就地调配", 0};
    }
    if (c->ordnance_slots.size() <= slot_index) {
        c->ordnance_slots.push_back(ordnance_id);
    } else {
        const OrdnanceId prev = c->ordnance_slots[slot_index];
        if (prev != OrdnanceId::none) {
            hub->local_ordnance.push_back(prev);
        }
        c->ordnance_slots[slot_index] = ordnance_id;
    }
    notice_ = c->name_zh + " 于 " + hub->name_zh + " 挂载制式军械：" + std::string(ordnance_spec(ordnance_id).name_zh);
    publish_snapshot();
    return {true, "ordnance_equipped", notice_, static_cast<std::int32_t>(ordnance_id)};
}

ActionResult GlobalWorld::load_consumable(std::int32_t corps_id, ConsumableId item_id) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c) {
        return {false, "no_corps", "军团不存在", 0};
    }
    GlobalProvince *prov = nullptr;
    GlobalHub *hub = nullptr;
    const bool near_hub = find_nearest_friendly_hub(*c, prov, hub) && prov && hub;
    bool got_stock = near_hub && (pop_item_from_vec(hub->local_consumables, item_id) ||
                                  pop_item_from_vec(prov->depot_consumables, item_id));
    if (!got_stock) {
        if (c->country_id >= 0 && static_cast<std::size_t>(c->country_id) < countries_.size()) {
            auto &ct = countries_[static_cast<std::size_t>(c->country_id)];
            if (ct.money >= 16 && ct.food >= 2) {
                ct.money -= 16;
                ct.food -= 2;
                got_stock = true;
            }
        }
    }
    if (!got_stock) {
        return {false, "missing_at_depot", "该据点仓库暂无该道具存货，且国库财政/粮秣不足（需 16 金 2 粮）", 0};
    }
    if (near_hub && c->field_slot != ConsumableId::none && c->field_charges > 0) {
        hub->local_consumables.push_back(c->field_slot);
    }
    const auto &spec = consumable_spec(item_id);
    c->field_slot = item_id;
    c->field_charges = spec.default_charges;
    if (item_id == ConsumableId::hardtack_pack) {
        c->max_carried_supply = 4;
        c->carried_supply = 4;
    } else if (item_id == ConsumableId::spare_ammunition) {
        c->isolated_munition_rounds = 2;
    }
    notice_ = c->name_zh + " 装填战地军需：" + std::string(spec.name_zh);
    publish_snapshot();
    return {true, "consumable_loaded", notice_, c->field_charges};
}

ActionResult GlobalWorld::deploy_field_consumable(std::int32_t corps_id, std::int32_t target_tile) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c || c->field_slot == ConsumableId::none || c->field_charges <= 0) {
        return {false, "no_consumable", "该军团未装载可用的主动战术军需道具", 0};
    }
    if (target_tile < 0 || static_cast<std::size_t>(target_tile) >= tiles_.size()) {
        return {false, "bad_tile", "目标地块越界", 0};
    }
    const std::int32_t dist = grid_.distance(c->tile_id, target_tile);
    if (c->field_slot == ConsumableId::sapper_petard) {
        if (dist > 1) {
            return {false, "too_far", "坑道爆破火药桶须贴近邻格目标要塞或鹿砦", 0};
        }
        auto &tt = tiles_[static_cast<std::size_t>(target_tile)];
        GlobalHub *hub = find_hub_at_tile_mut(target_tile);
        if (tt.abatis_ttl > 0 && tt.abatis_owner != c->country_id) {
            tt.abatis_ttl = 0;
            tt.abatis_owner = -1;
            --c->field_charges;
            if (c->field_charges <= 0) {
                c->field_slot = ConsumableId::none;
            }
            notice_ = c->name_zh + " 引爆爆破火药桶，瞬间清除了敌军拒马鹿砦！";
            update_selection_overlays();
            publish_snapshot();
            return {true, "petard_cleared_abatis", notice_, target_tile};
        }
        if (hub && are_at_war(c->country_id, tt.controller_country)) {
            hub->hp = std::max(20, hub->hp - 110);
            --c->field_charges;
            if (c->field_charges <= 0) {
                c->field_slot = ConsumableId::none;
            }
            notice_ = c->name_zh + " 成功引爆坑道火药桶，重创 " + hub->name_zh + " 城防（-110）！";
            publish_snapshot();
            return {true, "petard_damaged_hub", notice_, hub->hp};
        }
        return {false, "invalid_petard_target", "目标格内无敌军城塞或鹿砦", 0};
    }
    if (c->field_slot == ConsumableId::abatis_timber) {
        if (dist > 1) {
            return {false, "too_far", "拒马与鹿砦建材只可在当前或邻格架设", 0};
        }
        auto &tt = tiles_[static_cast<std::size_t>(target_tile)];
        if (!tt.is_land() || find_hub_at_tile(target_tile) != nullptr) {
            return {false, "invalid_abatis_tile", "仅可在野战陆地关隘/浅滩架设临时拒马鹿砦", 0};
        }
        tt.abatis_ttl = 3;
        tt.abatis_owner = static_cast<std::int16_t>(c->country_id);
        --c->field_charges;
        if (c->field_charges <= 0) {
            c->field_slot = ConsumableId::none;
        }
        notice_ = "工兵已在目标地块构筑拒马与鹿砦防线（持续 3 回合）";
        update_selection_overlays();
        publish_snapshot();
        return {true, "abatis_built", notice_, target_tile};
    }
    return {false, "passive_item", "当前军需属于被动触发物资（随行军/战斗自动生效）", 0};
}

ActionResult GlobalWorld::transfer_regalia(std::int32_t from_commander_id, std::int32_t to_commander_id,
                                           RegaliaId regalia) {
    if (regalia == RegaliaId::none) {
        return {false, "bad_regalia", "无效装具", 0};
    }
    CommanderState *from = find_commander_mut(from_commander_id);
    CommanderState *to = find_commander_mut(to_commander_id);
    if (!from || !to || from->country_id != to->country_id) {
        return {false, "bad_commander", "仅可在本国将领之间调拨随身装具", 0};
    }
    const std::size_t slot_idx = static_cast<std::size_t>(regalia_slot_for(regalia));
    if (from->regalia[slot_idx] != regalia) {
        return {false, "not_equipped", "源将领并未持有该随身装具", 0};
    }

    // Find tiles occupied by source & destination commanders to enforce courier travel delay cross-theater
    std::int32_t from_tile = -1;
    std::int32_t to_tile = -1;
    for (const auto &c : corps_) {
        if (c.commander_id == from_commander_id) {
            from_tile = c.tile_id;
        } else if (c.commander_id == to_commander_id) {
            to_tile = c.tile_id;
        }
    }
    const std::int32_t dist = (from_tile >= 0 && to_tile >= 0) ? grid_.distance(from_tile, to_tile) : 99;
    from->regalia[slot_idx] = RegaliaId::none;
    if (dist <= 4) {
        if (to->regalia[slot_idx] != RegaliaId::none) {
            from->regalia[slot_idx] = to->regalia[slot_idx];
        }
        to->regalia[slot_idx] = regalia;
        notice_ = "同战区交接完成：" + from->name_zh + " → " + to->name_zh + "（" +
                  std::string(regalia_spec(regalia).name_zh) + "）";
        publish_snapshot();
        return {true, "regalia_swapped", notice_, 0};
    }

    // Cross-theater requires 2-turn physical courier travel (zero cross-globe teleport!)
    from->transit_regalia = regalia;
    from->transit_target_commander_id = to_commander_id;
    from->transit_eta_rounds = 2;
    notice_ = "跨战区传令兵启程押送《" + std::string(regalia_spec(regalia).name_zh) + "》前往 " + to->name_zh +
              "（预计 2 轮送达）";
    publish_snapshot();
    return {true, "regalia_courier", notice_, 2};
}

ActionResult GlobalWorld::set_naval_mission(std::int32_t corps_id, NavalMission mission) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c || !c->is_navy) {
        return {false, "not_navy", "仅舰队可执行海上任务指令", 0};
    }
    c->naval_mission = mission;
    notice_ = c->name_zh + " 任务切换为：" + std::string(naval_mission_name_zh(mission));
    recompute_supply_and_blockades();
    publish_snapshot();
    return {true, "naval_mission_set", notice_, static_cast<std::int32_t>(mission)};
}

ActionResult GlobalWorld::advance_reform(std::int32_t country_id, ReformTrack track) {
    if (country_id < 0 || static_cast<std::size_t>(country_id) >= countries_.size()) {
        return {false, "bad_country", "国家无效", 0};
    }
    auto &country = countries_[static_cast<std::size_t>(country_id)];
    const std::size_t idx = static_cast<std::size_t>(track);
    if (idx >= country.reforms.size()) return {false, "bad_track", "改革路线无效", 0};
    if (country.reforms[idx] >= rules::maximum_reform_level) {
        return {false, "max_reform", "该改革路线已达最高 Lv.3", 3};
    }
    const std::int32_t next_lvl = country.reforms[idx] + 1;
    const auto [m_cost,i_cost] = rules::reform_cost(next_lvl);
    if (country.money < m_cost || country.industry < i_cost) {
        return {false, "no_resources", "财政或工业积分不足以推进下一阶段国家改革", 0};
    }
    country.money -= m_cost;
    country.industry -= i_cost;
    country.reforms[idx] = static_cast<std::uint8_t>(next_lvl);
    country.tech[idx] = std::max(country.tech[idx], static_cast<std::uint8_t>(next_lvl));

    if (track == ReformTrack::navy_transport) {
        for (auto &cor : corridors_) {
            if (cor.owner_country_id == country_id && cor.capacity_slots < 6) {
                ++cor.capacity_slots;
                cor.slots.resize(static_cast<std::size_t>(cor.capacity_slots));
            }
        }
    }
    notice_ = std::string(reform_track_name_zh(track)) + " 推进至 Lv." + std::to_string(next_lvl) +
              "（已解锁制造与编制权限）";
    publish_snapshot();
    return {true, "reform_advanced", notice_, next_lvl};
}

ActionResult GlobalWorld::play_card_action(std::int32_t corps_id, std::int32_t target_tile, std::int32_t ew4_card_id) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c) {
        return {false, "no_corps", "军团不存在", 0};
    }
    GlobalProvince *prov = nullptr;
    GlobalHub *hub = nullptr;
    const bool at_hub = find_nearest_friendly_hub(*c, prov, hub);

    switch (ew4_card_id) {
    case 11: { // 美酒·急行军 (Forced March: +2 AP, locks attack this turn)
        if (c->attack_locked) {
            return {false, "already_marched", "本回合已使用急行军指令", 0};
        }
        bool consumed = false;
        if (c->field_slot == ConsumableId::spare_ammunition && c->field_charges > 0) {
            --c->field_charges;
            if (c->field_charges <= 0) {
                c->field_slot = ConsumableId::none;
            }
            consumed = true;
        } else if (at_hub && hub && (pop_item_from_vec(hub->local_consumables, ConsumableId::spare_ammunition) ||
                                     (hub->local_food >= 1))) {
            if (hub->local_food >= 1) {
                --hub->local_food;
            }
            if (c->country_id >= 0 && static_cast<std::size_t>(c->country_id) < countries_.size()) {
                auto &ct = countries_[static_cast<std::size_t>(c->country_id)];
                if (ct.money < 6) {
                    return {false, "insufficient_gold", "国库资金不足以征用马匹与急行军酒水（需 6 金）", 0};
                }
                ct.money -= 6;
            }
            consumed = true;
        } else if (c->country_id >= 0 && static_cast<std::size_t>(c->country_id) < countries_.size()) {
            auto &ct = countries_[static_cast<std::size_t>(c->country_id)];
            if (ct.money >= 12) {
                ct.money -= 12;
                consumed = true;
            }
        }
        if (!consumed) {
            return {false, "missing_stock", "国库资金不足（应急急行军需 12 金），亦无随军美酒/兵站粮秣", 0};
        }
        c->ap_remaining += 2;
        c->attack_locked = true;
        notice_ = c->name_zh + " 触发急行军卡牌（机动 +2，本回合不可进攻）";
        update_selection_overlays();
        publish_snapshot();
        return {true, "card_march", notice_, c->ap_remaining};
    }
    case 15: { // 急救补给包 (Reinforce via depot or treasury field triage, works even if encircled)
        return reinforce_corps_at_depot(corps_id, 0);
    }
    case 46: { // 港口船运登船 (Requires friendly un-blockaded port at/adjacent + 16 Gold)
        if (c->is_navy) {
            return {false, "already_naval", "海军舰艇无需使用登船卡牌", 0};
        }
        if (c->ap_remaining <= 0) {
            return {false, "cannot_embark", "行动力不足，无法登船", 0};
        }
        if (target_tile < 0 || static_cast<std::size_t>(target_tile) >= tiles_.size() ||
            grid_.distance(c->tile_id, target_tile) != 1) {
            return {false, "bad_tile", "请选择邻格海面作为登船下水目标", 0};
        }
        const auto &dst = tiles_[static_cast<std::size_t>(target_tile)];
        if (dst.is_land() || !dst.is_active() || dst.corps_id != 0) {
            return {false, "invalid_sea_tile", "目标海格不可用或已有舰船占用", 0};
        }
        bool has_open_port = false;
        const GlobalHub *h0 = find_hub_at_tile(c->tile_id);
        if (h0 && h0->kind == HubKind::port && !h0->blockaded &&
            has_military_access(c->country_id, tiles_[static_cast<std::size_t>(h0->tile_id)].controller_country)) {
            has_open_port = true;
        } else {
            for (const std::int32_t nb : grid_.neighbors(c->tile_id)) {
                const GlobalHub *hn = find_hub_at_tile(nb);
                if (hn && hn->kind == HubKind::port && !hn->blockaded &&
                    has_military_access(c->country_id, tiles_[static_cast<std::size_t>(nb)].controller_country)) {
                    has_open_port = true;
                    break;
                }
            }
        }
        if (!has_open_port) {
            return {false, "no_open_port", "必须身处或毗邻未遭封锁的己方/盟友港口方可执行船运登船", 0};
        }
        if (c->country_id >= 0 && static_cast<std::size_t>(c->country_id) < countries_.size()) {
            auto &ct = countries_[static_cast<std::size_t>(c->country_id)];
            if (ct.money < 16) {
                return {false, "insufficient_gold", "征调港口运输船需 16 金币", 0};
            }
            ct.money -= 16;
        }
        tiles_[static_cast<std::size_t>(c->tile_id)].corps_id = 0;
        c->tile_id = target_tile;
        tiles_[static_cast<std::size_t>(target_tile)].corps_id = c->id;
        c->ap_remaining = std::max(0, c->ap_remaining - 1);
        if (selected_corps_id_ == corps_id) {
            selected_tile_ = target_tile;
        }
        notice_ = c->name_zh + " 由港口登船起航";
        recompute_visibility();
        update_selection_overlays();
        publish_snapshot();
        return {true, "card_embark", notice_, target_tile};
    }
    case 37:
    case 43: { // 野战工事/混凝土障碍 (Consumes carried stock, hub depot stock, or field treasury materials)
        const std::int32_t tt = target_tile >= 0 ? target_tile : c->tile_id;
        if (c->field_slot == ConsumableId::abatis_timber || c->field_slot == ConsumableId::sapper_petard) {
            return deploy_field_consumable(corps_id, tt);
        }
        if (grid_.distance(c->tile_id, tt) > 1 || tt < 0 || static_cast<std::size_t>(tt) >= tiles_.size()) {
            return {false, "bad_tile", "只可在当前或邻格构筑工事", 0};
        }
        auto &tile_mut = tiles_[static_cast<std::size_t>(tt)];
        if (!tile_mut.is_land() || find_hub_at_tile(tt) != nullptr) {
            return {false, "invalid_abatis_tile", "仅可在野战陆地关隘筑垒", 0};
        }
        const bool from_depot = at_hub && hub && prov &&
                                (pop_item_from_vec(hub->local_consumables, ConsumableId::abatis_timber) ||
                                 pop_item_from_vec(prov->depot_consumables, ConsumableId::abatis_timber));
        if (!from_depot) {
            if (at_hub && hub && hub->local_industry >= 4) {
                hub->local_industry -= 4;
            } else if (c->country_id >= 0 && static_cast<std::size_t>(c->country_id) < countries_.size()) {
                auto &ct = countries_[static_cast<std::size_t>(c->country_id)];
                if (ct.money < 18 || ct.industry < 6) {
                    return {false, "missing_stock", "财政/军工不足（构筑野战工事需 18 金与 6 军工）", 0};
                }
                ct.money -= 18;
                ct.industry -= 6;
            } else {
                return {false, "missing_stock", "无可用工事建材库存", 0};
            }
        }
        tile_mut.abatis_ttl = 3;
        tile_mut.abatis_owner = static_cast<std::int16_t>(c->country_id);
        c->ap_remaining = std::max(0, c->ap_remaining - 1);
        notice_ = "工兵已在前线构筑野战工事（持续 3 回合）";
        update_selection_overlays();
        publish_snapshot();
        return {true, "card_fortify", notice_, tt};
    }
    case 45: // 演练整训
        return drill_corps(corps_id);
    default:
        return {false, "unsupported_card", "未支持的战术卡牌", ew4_card_id};
    }
}

void GlobalWorld::advance_overseas_arrivals() {
    for (auto it = overseas_orders_.begin(); it != overseas_orders_.end();) {
        if (--it->eta_rounds <= 0) {
            const auto &hub = hubs_[static_cast<std::size_t>(it->hub_id)];
            // Deploy into existing friendly corps if space < 8, else create nearby expeditionary regiment
            bool merged = false;
            for (auto &c : corps_) {
                if (c.country_id == it->country_id && grid_.distance(c.tile_id, hub.tile_id) <= 1 &&
                    c.units.size() < GlobalCorps::max_units) {
                    c.units.push_back(make_unit_from_type(it->army_type));
                    merged = true;
                    break;
                }
            }
            if (!merged) {
                std::int32_t free_tile = -1;
                if (tiles_[static_cast<std::size_t>(hub.tile_id)].corps_id == 0) {
                    free_tile = hub.tile_id;
                } else {
                    for (const std::int32_t nb : grid_.neighbors(hub.tile_id)) {
                        if (tiles_[static_cast<std::size_t>(nb)].corps_id == 0 &&
                            tiles_[static_cast<std::size_t>(nb)].is_land()) {
                            free_tile = nb;
                            break;
                        }
                    }
                }
                if (free_tile >= 0) {
                    GlobalCorps ec;
                    ec.id = next_corps_id_++;
                    ec.country_id = it->country_id;
                    ec.tile_id = free_tile;
                    ec.name_zh = hub.name_zh + "远征团";
                    ec.name_en = hub.name_en + " Regt";
                    ec.units.push_back(make_unit_from_type(it->army_type));
                    tiles_[static_cast<std::size_t>(free_tile)].corps_id = ec.id;
                    corps_.push_back(std::move(ec));
                }
            }
            it = overseas_orders_.erase(it);
        } else {
            ++it;
        }
    }
}

void GlobalWorld::advance_transport_corridors() {
    for (auto &cor : corridors_) {
        for (auto &slot : cor.slots) {
            if (!slot.in_transit) {
                continue;
            }
            if (--slot.transit_eta_rounds <= 0) {
                const bool intercepted =
                    slot.interception_risk_pct > 0 && random_.draw(100) < slot.interception_risk_pct;
                GlobalHub *dst_hub = nullptr;
                for (auto &h : hubs_) {
                    if (h.id == slot.target_hub_id) {
                        dst_hub = &h;
                        break;
                    }
                }
                if (intercepted) {
                    if (notice_.empty()) {
                        notice_ = "海上截商警报：「" + cor.name_zh + "」一队运输船团被敌方破交舰队拦截损毁！";
                    }
                } else if (dst_hub &&
                           tiles_[static_cast<std::size_t>(dst_hub->tile_id)].controller_country == cor.owner_country_id) {
                    if (slot.task == ConvoySlotTask::supply) {
                        dst_hub->local_food += slot.payload_food;
                        dst_hub->local_industry += slot.payload_industry;
                    } else if (slot.task == ConvoySlotTask::reinforce && dst_hub->province_id >= 0 &&
                               static_cast<std::size_t>(dst_hub->province_id) < provinces_.size()) {
                        auto &dp = provinces_[static_cast<std::size_t>(dst_hub->province_id)];
                        dp.manpower_pool = std::min(dp.manpower_max + 4, dp.manpower_pool + slot.payload_manpower);
                    } else if (slot.task == ConvoySlotTask::ordnance) {
                        if (slot.is_consumable) {
                            dst_hub->local_consumables.push_back(static_cast<ConsumableId>(slot.item_id));
                        } else {
                            dst_hub->local_ordnance.push_back(static_cast<OrdnanceId>(slot.item_id));
                        }
                    }
                }
                slot = ConvoySlotAssignment{};
            }
        }
    }
}

void GlobalWorld::deliver_regalia_couriers() {
    for (auto &cm : commanders_) {
        if (cm.transit_regalia != RegaliaId::none && --cm.transit_eta_rounds <= 0) {
            CommanderState *target = find_commander_mut(cm.transit_target_commander_id);
            if (target && target->country_id == cm.country_id) {
                const std::size_t slot_idx = static_cast<std::size_t>(regalia_spec(cm.transit_regalia).slot);
                target->regalia[slot_idx] = cm.transit_regalia;
            }
            cm.transit_regalia = RegaliaId::none;
            cm.transit_target_commander_id = 0;
            cm.transit_eta_rounds = 0;
        }
    }
}

void GlobalWorld::refresh_corps_and_attrition() {
    for (auto &c : corps_) {
        const bool has_charger = find_commander_regalia(c.commander_id, RegaliaId::arabian_charger) == RegaliaId::arabian_charger;
        c.ap_remaining = c.movement_allowance() + (has_charger ? 1 : 0);
        c.assault_used = false;
        c.attack_locked = false;

        std::int32_t extra_food = 0;
        for (const OrdnanceId oid : c.ordnance_slots) {
            extra_food += ordnance_spec(oid).extra_food_draw;
        }
        if (c.country_id >= 0 && static_cast<std::size_t>(c.country_id) < countries_.size() && extra_food > 0) {
            auto &c_food = countries_[static_cast<std::size_t>(c.country_id)].food;
            c_food = std::max(0, c_food - extra_food);
        }

        if (c.supply_state == SupplyStatus::cutoff) {
            // A1 rule: encirclement/cutoff drops morale & cohesion and skips free per-turn hub auto-heal,
            // without phantom HP drain or locking EW4 store/card item usage.
            if (c.carried_supply > 0) {
                --c.carried_supply;
            } else {
                for (auto &u : c.units) {
                    if (u.strength > 0) {
                        u.morale = std::max(-1, u.morale - 1);
                        u.cohesion = std::max(25, u.cohesion - 6);
                    }
                }
            }
        } else if (c.supply_state == SupplyStatus::ample) {
            GlobalProvince *prov = nullptr;
            GlobalHub *hub = nullptr;
            if (is_corps_at_supplied_hub(c, prov, hub) && hub && hub->local_food > 0) {
                hub->local_food = std::max(0, hub->local_food - 1);
                for (auto &u : c.units) {
                    if (u.strength > 0) {
                        u.morale = std::min(1, u.morale + 1);
                        if (u.strength < u.max_strength) {
                            u.strength = std::min(u.max_strength, u.strength + 8);
                        }
                    }
                }
            }
        }
    }
}

} // namespace ew4::global
