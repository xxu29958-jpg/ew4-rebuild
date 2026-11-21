#include "global/global_world.hpp"
#include <algorithm>

namespace ew4::global {

ActionResult GlobalWorld::queue_recruitment(std::int32_t country_id, std::int32_t hub_id, std::int32_t army_type) {
    if (country_id < 0 || static_cast<std::size_t>(country_id) >= countries_.size()) {
        return {false, "bad_country", "国家无效", 0};
    }
    GlobalHub *hub = nullptr;
    for (auto &h : hubs_) {
        if (h.id == hub_id) {
            hub = &h;
            break;
        }
    }
    if (!hub || hub->tile_id < 0 || static_cast<std::size_t>(hub->tile_id) >= tiles_.size()) {
        return {false, "bad_hub", "据点不存在", 0};
    }
    if (tiles_[static_cast<std::size_t>(hub->tile_id)].controller_country != country_id) {
        return {false, "not_controlled", "仅可在实控据点征募部队", 0};
    }
    if (hub->blockaded && army_type >= 14) {
        return {false, "port_blockaded", "港口正遭敌舰封锁，无法下水海军舰队", 0};
    }
    if (hub->province_id < 0 || static_cast<std::size_t>(hub->province_id) >= provinces_.size()) {
        return {false, "bad_province", "据点所属行省无效", 0};
    }
    auto &country = countries_[static_cast<std::size_t>(country_id)];
    auto &prov = provinces_[static_cast<std::size_t>(hub->province_id)];
    if (prov.manpower_pool < 1) {
        return {false, "no_manpower", "该行省可动员兵源已枯竭，请调整动员压力或启用其他战区", 0};
    }
    const std::int32_t money_cost = army_type >= 14 ? 110 : (army_type >= 10 ? 90 : (army_type >= 6 ? 78 : 60));
    const std::int32_t ind_cost = army_type >= 14 ? 34 : (army_type >= 10 ? 26 : 12);
    if (country.money < money_cost || (prov.industry_stock + country.industry) < ind_cost) {
        return {false, "no_budget", "国库或军工材料不足，无法立项征募", 0};
    }
    country.money -= money_cost;
    const std::int32_t local_ind = std::min(prov.industry_stock, ind_cost);
    prov.industry_stock -= local_ind;
    country.industry = std::max(0, country.industry - (ind_cost - local_ind));
    prov.manpower_pool -= 1;
    prov.mobilization_pressure = std::min(100, prov.mobilization_pressure + 6);

    RecruitmentOrder ord;
    ord.id = next_order_id_++;
    ord.country_id = country_id;
    ord.province_id = prov.id;
    ord.hub_id = hub->id;
    ord.unit_type = army_type;
    ord.remaining_rounds = army_type >= 9 ? 2 : 1;
    ord.manpower_committed = 1;
    recruitment_orders_.push_back(std::move(ord));
    notice_ = "已签发《" + prov.name_zh + "》征募指令，预计 " + std::to_string(army_type >= 9 ? 2 : 1) + " 轮后成军";
    publish_snapshot();
    return {true, "recruit_queued", notice_, recruitment_orders_.back().id};
}

ActionResult GlobalWorld::queue_ordnance(std::int32_t country_id, std::int32_t hub_id, bool is_consumable,
                                         std::uint8_t item_id, std::int32_t quantity) {
    if (country_id < 0 || static_cast<std::size_t>(country_id) >= countries_.size() || quantity <= 0) {
        return {false, "bad_args", "军械订单参数无效", 0};
    }
    GlobalHub *hub = nullptr;
    for (auto &h : hubs_) {
        if (h.id == hub_id) {
            hub = &h;
            break;
        }
    }
    if (!hub || tiles_[static_cast<std::size_t>(hub->tile_id)].controller_country != country_id ||
        hub->province_id < 0 || static_cast<std::size_t>(hub->province_id) >= provinces_.size()) {
        return {false, "not_controlled", "须指定我方实控兵工厂据点", 0};
    }
    auto &country = countries_[static_cast<std::size_t>(country_id)];
    auto &prov = provinces_[static_cast<std::size_t>(hub->province_id)];

    std::int32_t money_unit = 0;
    std::int32_t ind_unit = 0;
    std::int32_t food_unit = 0;
    std::int32_t rounds = 1;
    std::string item_name;
    if (is_consumable) {
        const auto &cs = consumable_spec(static_cast<ConsumableId>(item_id));
        if (cs.id == ConsumableId::none) {
            return {false, "bad_item", "未知战地军需品", 0};
        }
        money_unit = cs.cost_money;
        food_unit = cs.cost_food;
        ind_unit = cs.cost_industry;
        item_name = cs.name_zh;
    } else {
        const auto &os = ordnance_spec(static_cast<OrdnanceId>(item_id));
        if (os.id == OrdnanceId::none) {
            return {false, "bad_item", "未知制式军械", 0};
        }
        if (prov.arsenal_level < os.required_arsenal) {
            return {false, "arsenal_low",
                    std::string("兵工厂等级不足，需 Lv.") + std::to_string(os.required_arsenal) + " 方可生产", 0};
        }
        if (country.reforms[static_cast<std::size_t>(ReformTrack::ordnance_fort)] < os.required_reform_lvl) {
            return {false, "reform_locked",
                    std::string("尚未完成军械与筑城改革 Lv.") + std::to_string(os.required_reform_lvl), 0};
        }
        money_unit = os.cost_money;
        ind_unit = os.cost_industry;
        rounds = os.build_rounds;
        item_name = os.name_zh;
    }

    const std::int32_t m_tot = money_unit * quantity;
    const std::int32_t i_tot = ind_unit * quantity;
    const std::int32_t f_tot = food_unit * quantity;
    if (country.money < m_tot || (prov.industry_stock + country.industry) < i_tot ||
        (prov.food_stock + country.food) < f_tot) {
        return {false, "no_resources", "经费或行省粮铁储备不足以投产该批军械", 0};
    }

    country.money -= m_tot;
    const std::int32_t li = std::min(prov.industry_stock, i_tot);
    prov.industry_stock -= li;
    country.industry = std::max(0, country.industry - (i_tot - li));
    const std::int32_t lf = std::min(prov.food_stock, f_tot);
    prov.food_stock -= lf;
    country.food = std::max(0, country.food - (f_tot - lf));

    OrdnanceOrder oo;
    oo.id = next_order_id_++;
    oo.country_id = country_id;
    oo.province_id = prov.id;
    oo.hub_id = hub->id;
    oo.is_consumable = is_consumable;
    oo.item_id = item_id;
    oo.quantity = quantity;
    oo.remaining_rounds = rounds;
    ordnance_orders_.push_back(std::move(oo));
    notice_ = "已排产《" + item_name + "》×" + std::to_string(quantity) + "（交货地：" + hub->name_zh + "）";
    publish_snapshot();
    return {true, "ordnance_queued", notice_, ordnance_orders_.back().id};
}

ActionResult GlobalWorld::upgrade_arsenal(std::int32_t country_id, std::int32_t province_id) {
    if (country_id < 0 || static_cast<std::size_t>(country_id) >= countries_.size() ||
        province_id < 0 || static_cast<std::size_t>(province_id) >= provinces_.size()) {
        return {false, "bad_args", "无效行省或国家", 0};
    }
    auto &country = countries_[static_cast<std::size_t>(country_id)];
    auto &prov = provinces_[static_cast<std::size_t>(province_id)];
    if (prov.sovereign_country != country_id || tiles_[static_cast<std::size_t>(prov.capital_tile)].controller_country != country_id) {
        return {false, "not_controlled", "仅可扩建己方实控行省兵工厂", 0};
    }
    if (prov.arsenal_level >= 3) {
        return {false, "max_level", "该行省兵工厂已达最高 Lv.3（可制造重攻城臼炮与包铜舰体）", 3};
    }
    const std::int32_t next_lvl = prov.arsenal_level + 1;
    const std::int32_t cost_m = next_lvl * 55;
    const std::int32_t cost_i = next_lvl * 22;
    if (country.money < cost_m || country.industry < cost_i) {
        return {false, "no_resources", "国库或工业原料不足以扩建兵工厂", 0};
    }
    country.money -= cost_m;
    country.industry -= cost_i;
    prov.arsenal_level = static_cast<std::uint8_t>(next_lvl);
    notice_ = prov.name_zh + "兵工厂扩建至 Lv." + std::to_string(next_lvl);
    publish_snapshot();
    return {true, "arsenal_upgraded", notice_, next_lvl};
}

void GlobalWorld::advance_recruitment_queue() {
    for (auto it = recruitment_orders_.begin(); it != recruitment_orders_.end();) {
        GlobalHub *hub = nullptr;
        for (auto &h : hubs_) {
            if (h.id == it->hub_id) {
                hub = &h;
                break;
            }
        }
        if (!hub || tiles_[static_cast<std::size_t>(hub->tile_id)].controller_country != it->country_id) {
            it->paused_by_blockade = true;
            it->blocked_reason = "据点失守，征募队列暂停";
            ++it;
            continue;
        }
        const bool is_navy_u = it->unit_type >= 14;
        if (is_navy_u && hub->blockaded) {
            it->paused_by_blockade = true;
            it->blocked_reason = "港口遭封锁，舰艇暂停下水";
            ++it;
            continue;
        }
        it->paused_by_blockade = false;
        if (it->remaining_rounds > 0) {
            --it->remaining_rounds;
        }
        if (it->remaining_rounds <= 0) {
            std::int32_t spawn_tile = (tiles_[static_cast<std::size_t>(hub->tile_id)].corps_id == 0 && !is_navy_u)
                                          ? hub->tile_id
                                          : -1;
            if (spawn_tile < 0) {
                for (const std::int32_t nb : grid_.neighbors(hub->tile_id)) {
                    const auto &nt = tiles_[static_cast<std::size_t>(nb)];
                    if (nt.corps_id == 0 && (is_navy_u ? !nt.is_land() : nt.is_land())) {
                        spawn_tile = nb;
                        break;
                    }
                }
            }
            if (spawn_tile >= 0) {
                GlobalCorps nc;
                nc.id = next_corps_id_++;
                nc.country_id = it->country_id;
                nc.tile_id = spawn_tile;
                nc.is_navy = is_navy_u;
                nc.name_zh = hub->name_zh + (is_navy_u ? "分舰队" : "步兵团");
                nc.name_en = hub->name_en + (is_navy_u ? " Flotilla" : " Regiment");
                nc.units.push_back(make_unit_from_type(it->unit_type));
                nc.ap_remaining = nc.movement_allowance();
                tiles_[static_cast<std::size_t>(spawn_tile)].corps_id = nc.id;
                corps_.push_back(std::move(nc));
                it = recruitment_orders_.erase(it);
            } else {
                it->paused_by_blockade = true;
                it->blocked_reason = "城格与邻格拥挤，新军整备待命";
                ++it;
            }
        } else {
            ++it;
        }
    }
}

void GlobalWorld::advance_ordnance_queue() {
    for (auto it = ordnance_orders_.begin(); it != ordnance_orders_.end();) {
        GlobalHub *hub = nullptr;
        for (auto &h : hubs_) {
            if (h.id == it->hub_id) {
                hub = &h;
                break;
            }
        }
        if (!hub || tiles_[static_cast<std::size_t>(hub->tile_id)].controller_country != it->country_id) {
            it->paused_by_blockade = true;
            it->blocked_reason = "兵工厂失守，生产停滞";
            ++it;
            continue;
        }
        it->paused_by_blockade = false;
        if (--it->remaining_rounds <= 0) {
            for (std::int32_t q = 0; q < it->quantity; ++q) {
                if (it->is_consumable) {
                    hub->local_consumables.push_back(static_cast<ConsumableId>(it->item_id));
                } else {
                    hub->local_ordnance.push_back(static_cast<OrdnanceId>(it->item_id));
                }
            }
            it = ordnance_orders_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace ew4::global
