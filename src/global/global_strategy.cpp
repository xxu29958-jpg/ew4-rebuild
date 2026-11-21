#include "global/global_world.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace ew4::global {

void GlobalWorld::recompute_visibility() {
    const std::size_t n = tiles_.size();
    player_visibility_.assign(n, 0);
    if (n == 0 || player_country_ < 0) {
        return;
    }

    auto reveal_radius = [&](std::int32_t center_tile, std::int32_t radius) {
        if (center_tile < 0 || static_cast<std::size_t>(center_tile) >= n) {
            return;
        }
        const std::int32_t cx = center_tile % grid_.width;
        const std::int32_t cy = center_tile / grid_.width;
        for (std::int32_t dy = -radius; dy <= radius; ++dy) {
            const std::int32_t ny = cy + dy;
            if (ny < 0 || ny >= grid_.height) {
                continue;
            }
            for (std::int32_t dx = -radius; dx <= radius; ++dx) {
                std::int32_t nx = cx + dx;
                if (grid_.wrap_east_west) {
                    nx = (nx % grid_.width + grid_.width) % grid_.width;
                } else if (nx < 0 || nx >= grid_.width) {
                    continue;
                }
                const std::int32_t tid = ny * grid_.width + nx;
                if (grid_.distance(center_tile, tid) <= radius) {
                    player_visibility_[static_cast<std::size_t>(tid)] = 1;
                }
            }
        }
    };

    for (std::size_t i = 0; i < n; ++i) {
        const auto ctrl = tiles_[i].controller_country;
        if (ctrl == player_country_ || (ctrl >= 0 && are_allied(ctrl, player_country_))) {
            player_visibility_[i] = 1;
        }
    }
    for (const auto &hub : hubs_) {
        if (hub.tile_id < 0 || static_cast<std::size_t>(hub.tile_id) >= n) {
            continue;
        }
        const auto ctrl = tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country;
        if (ctrl == player_country_ || are_allied(ctrl, player_country_)) {
            reveal_radius(hub.tile_id, 3);
        }
    }
    for (const auto &c : corps_) {
        if (c.total_strength() <= 0) {
            continue;
        }
        if (c.country_id == player_country_ || are_allied(c.country_id, player_country_)) {
            const bool has_spyglass = find_commander_regalia(c.commander_id, RegaliaId::brass_spyglass) == RegaliaId::brass_spyglass;
            const std::int32_t r = (c.is_navy ? 4 : 3) + (has_spyglass ? 1 : 0);
            reveal_radius(c.tile_id, r);
        }
    }
}

bool GlobalWorld::is_tile_visible_to(std::int32_t country_id, std::int32_t tile_id) const noexcept {
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= tiles_.size()) {
        return false;
    }
    if (country_id == player_country_ && player_visibility_.size() == tiles_.size()) {
        return player_visibility_[static_cast<std::size_t>(tile_id)] != 0;
    }
    const auto ctrl = tiles_[static_cast<std::size_t>(tile_id)].controller_country;
    if (ctrl == country_id || (ctrl >= 0 && are_allied(ctrl, country_id))) {
        return true;
    }
    for (const auto &hub : hubs_) {
        if (hub.tile_id >= 0 && grid_.distance(hub.tile_id, tile_id) <= 3) {
            const auto hctrl = tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country;
            if (hctrl == country_id || are_allied(hctrl, country_id)) {
                return true;
            }
        }
    }
    for (const auto &c : corps_) {
        if (c.total_strength() > 0 && (c.country_id == country_id || are_allied(c.country_id, country_id))) {
            const bool has_spyglass = find_commander_regalia(c.commander_id, RegaliaId::brass_spyglass) == RegaliaId::brass_spyglass;
            if (grid_.distance(c.tile_id, tile_id) <= ((c.is_navy ? 4 : 3) + (has_spyglass ? 1 : 0))) {
                return true;
            }
        }
    }
    return false;
}

TheaterAssessment GlobalWorld::assess_theater(std::int32_t country_id, std::int32_t province_id) const {
    TheaterAssessment out;
    out.province_id = province_id;
    if (province_id < 0 || static_cast<std::size_t>(province_id) >= provinces_.size()) {
        return out;
    }
    const auto &prov = provinces_[static_cast<std::size_t>(province_id)];
    out.province_name = prov.name_zh;
    out.ready_ordnance_count = static_cast<std::int32_t>(prov.depot_ordnance.size());
    out.ready_consumable_count = static_cast<std::int32_t>(prov.depot_consumables.size());

    std::vector<std::int32_t> prov_hubs;
    for (const auto &h : hubs_) {
        if (h.province_id == province_id) {
            prov_hubs.push_back(h.id);
            out.ready_ordnance_count += static_cast<std::int32_t>(h.local_ordnance.size());
            out.ready_consumable_count += static_cast<std::int32_t>(h.local_consumables.size());
        }
    }

    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        if (tiles_[i].province_id == province_id && tiles_[i].is_land()) {
            if (!is_tile_visible_to(country_id, static_cast<std::int32_t>(i))) {
                ++out.hidden_fog_tiles;
            }
        }
    }

    std::int32_t min_eta = 99;
    std::int32_t cutoff_cnt = 0;
    for (const auto &c : corps_) {
        if (c.total_strength() <= 0 || c.tile_id < 0) {
            continue;
        }
        const bool in_prov = tiles_[static_cast<std::size_t>(c.tile_id)].province_id == province_id;
        if (!in_prov) {
            continue;
        }
        if (c.country_id == country_id) {
            ++out.friendly_frontline_corps;
            if (c.supply_state == SupplyStatus::cutoff) {
                ++cutoff_cnt;
                out.supply_status = SupplyStatus::cutoff;
            } else if (c.supply_state == SupplyStatus::strained && out.supply_status == SupplyStatus::ample) {
                out.supply_status = SupplyStatus::strained;
            }
        } else if (are_at_war(country_id, c.country_id) && is_tile_visible_to(country_id, c.tile_id)) {
            ++out.scouted_enemy_corps;
        }
    }

    for (const auto &cor : corridors_) {
        if (cor.owner_country_id != country_id) {
            continue;
        }
        const bool links_prov = std::find(prov_hubs.begin(), prov_hubs.end(), cor.to_hub_id) != prov_hubs.end() ||
                                std::find(prov_hubs.begin(), prov_hubs.end(), cor.from_hub_id) != prov_hubs.end();
        if (!links_prov) {
            continue;
        }
        out.max_convoy_slots += cor.capacity_slots;
        for (const auto &s : cor.slots) {
            if (s.in_transit) {
                ++out.used_convoy_slots;
                ++out.friendly_in_transit_batches;
                min_eta = std::min(min_eta, s.transit_eta_rounds);
            }
        }
    }
    for (const auto &ro : recruitment_orders_) {
        if (ro.country_id == country_id && ro.province_id == province_id) {
            ++out.friendly_in_transit_batches;
            min_eta = std::min(min_eta, ro.remaining_rounds);
        }
    }
    for (const auto &oo : ordnance_orders_) {
        if (oo.country_id == country_id && oo.province_id == province_id) {
            ++out.friendly_in_transit_batches;
            min_eta = std::min(min_eta, oo.remaining_rounds);
        }
    }
    out.next_eta_rounds = min_eta == 99 ? 0 : min_eta;

    if (cutoff_cnt > 0) {
        out.bottleneck_zh = "补给阻断：前线已有 " + std::to_string(cutoff_cnt) + " 支军团孤立断供";
    } else if (out.max_convoy_slots > 0 && out.used_convoy_slots >= out.max_convoy_slots) {
        out.bottleneck_zh = "运力卡口：" + std::to_string(out.used_convoy_slots) + "/" +
                            std::to_string(out.max_convoy_slots) + " 槽/轮已占满";
    } else if (prov.manpower_pool <= 0) {
        out.bottleneck_zh = "兵源枯竭：本行省可动员兵源耗尽";
    } else if (out.hidden_fog_tiles > 0) {
        out.bottleneck_zh = "视野遮蔽：尚有 " + std::to_string(out.hidden_fog_tiles) + " 格敌情在战争迷雾中";
    } else {
        out.bottleneck_zh = "战区补给与通道运行平稳";
    }
    return out;
}

WarPillarBreakdown GlobalWorld::evaluate_war_pillars(std::int32_t war_id, std::int32_t proposer_country,
                                                     std::int32_t recipient_country) const {
    WarPillarBreakdown p;
    p.war_id = war_id;

    // Pillar 1: Disputed objectives & occupation duration
    for (const auto &h : hubs_) {
        if (h.tile_id < 0 || static_cast<std::size_t>(h.tile_id) >= tiles_.size()) {
            continue;
        }
        const auto &t = tiles_[static_cast<std::size_t>(h.tile_id)];
        if (t.sovereign_country == recipient_country && t.controller_country == proposer_country) {
            ++p.p1_disputed_objectives;
            p.p1_held_rounds = std::max(p.p1_held_rounds, h.disputed_held_rounds);
        }
    }

    // Pillar 2: Surviving main field forces (including artillery & heavy corps weighting)
    for (const auto &c : corps_) {
        const std::int32_t str = c.total_strength();
        if (str <= 0) {
            continue;
        }
        const std::int32_t wt = str + static_cast<std::int32_t>(c.ordnance_slots.size()) * 35;
        if (c.country_id == proposer_country) {
            p.p2_proposer_field_power += wt;
        } else if (c.country_id == recipient_country) {
            p.p2_target_field_power += wt;
        }
    }

    // Pillar 3: Surviving rear arsenals, operational corridors & treasury
    auto eval_logistics = [&](std::int32_t cid) -> std::int32_t {
        std::int32_t score = 0;
        if (cid >= 0 && static_cast<std::size_t>(cid) < countries_.size()) {
            score += std::min(50, countries_[static_cast<std::size_t>(cid)].money / 30);
        }
        for (const auto &h : hubs_) {
            if (h.tile_id >= 0 && tiles_[static_cast<std::size_t>(h.tile_id)].controller_country == cid) {
                score += h.local_arsenal * 10 + (h.blockaded ? 0 : 8);
            }
        }
        return score;
    };
    p.p3_proposer_logistics_power = eval_logistics(proposer_country);
    p.p3_target_logistics_power = eval_logistics(recipient_country);

    // Pillar 4: External allies / coalition intervention pressure
    for (const auto &w : wars_) {
        if (w.id != war_id) {
            continue;
        }
        const bool rec_is_def = std::find(w.defenders.begin(), w.defenders.end(), recipient_country) != w.defenders.end();
        const auto &allies = rec_is_def ? w.defenders : w.attackers;
        for (const auto aid : allies) {
            if (aid != recipient_country) {
                p.p4_third_party_intervention_risk += 18;
            }
        }
    }
    if (proposer_country >= 0 && static_cast<std::size_t>(proposer_country) < countries_.size()) {
        p.p4_third_party_intervention_risk += countries_[static_cast<std::size_t>(proposer_country)].threat_score / 3;
    }

    // Capital fall alone does NOT break will to fight while field force + rear logistics stand intact
    p.target_pillars_intact =
        (p.p2_target_field_power >= (p.p2_proposer_field_power * 45) / 100 && p.p3_target_logistics_power >= 35);

    p.summary_zh = "支柱[争议点:" + std::to_string(p.p1_disputed_objectives) + "(" + std::to_string(p.p1_held_rounds) +
                   "轮) | 野战兵力 " + std::to_string(p.p2_proposer_field_power) + ":" +
                   std::to_string(p.p2_target_field_power) + " | 军工补给 " +
                   std::to_string(p.p3_proposer_logistics_power) + ":" + std::to_string(p.p3_target_logistics_power) +
                   " | 外援风险 " + std::to_string(p.p4_third_party_intervention_risk) + "]" +
                   (p.target_pillars_intact ? "（对方军力与后方尚存，仅失首都不会彻底屈服）" : "（对方续战支柱已动摇）");
    return p;
}

ActionResult GlobalWorld::set_protectorate_contract(std::int32_t treaty_id, std::int32_t tribute_pct,
                                                    bool military_access, bool port_access, bool mutual_defense) {
    for (auto &pc : protectorates_) {
        if (pc.treaty_id == treaty_id) {
            pc.tribute_pct = std::clamp(tribute_pct, 5, 35);
            pc.military_access = military_access;
            pc.port_access = port_access;
            pc.mutual_defense = mutual_defense;
            notice_ = "保护国双向契约已更新：岁贡 " + std::to_string(pc.tribute_pct) + "%";
            publish_snapshot();
            return {true, "protectorate_updated", notice_, pc.tribute_pct};
        }
    }
    return {false, "no_protectorate", "未找到该自主保护国条约记录", 0};
}

void GlobalWorld::evaluate_endgame_status() {
    std::int32_t active_nations = 0;
    std::int32_t bound_nations = 0;
    std::int32_t player_controlled_hubs = 0;
    std::int32_t total_hubs = static_cast<std::int32_t>(hubs_.size());

    for (const auto &h : hubs_) {
        if (h.tile_id >= 0 && tiles_[static_cast<std::size_t>(h.tile_id)].controller_country == player_country_) {
            ++player_controlled_hubs;
        }
    }

    for (const auto &c : countries_) {
        bool owns_any_hub = false;
        for (const auto &h : hubs_) {
            if (h.tile_id >= 0 && tiles_[static_cast<std::size_t>(h.tile_id)].controller_country == c.id) {
                owns_any_hub = true;
                break;
            }
        }
        if (c.eliminated || !owns_any_hub) {
            continue;
        }
        ++active_nations;
        if (c.id == player_country_ || are_allied(player_country_, c.id) || c.suzerain_country == player_country_) {
            ++bound_nations;
            continue;
        }
        // Check active non-truce hegemony treaty (embargo/subsidy/access from peace)
        bool treaty_bound = false;
        for (const auto &t : treaties_) {
            if (t.expiry_round >= round_ && t.kind != TreatyKind::truce &&
                ((t.country_a == player_country_ && t.country_b == c.id) ||
                 (t.country_b == player_country_ && t.country_a == c.id))) {
                treaty_bound = true;
                break;
            }
        }
        if (treaty_bound) {
            ++bound_nations;
        }
    }

    endgame_.total_active_countries = active_nations;
    endgame_.controlled_or_bound_countries = bound_nations;

    if (active_nations <= 1 && player_controlled_hubs == total_hubs && total_hubs > 0) {
        endgame_.state = EndgameState::full_unification;
        endgame_.summary_zh = "【完全统一】全球所有战略据点均纳入直接统治！";
        return;
    }
    if (active_nations > 0 && bound_nations >= active_nations) {
        ++endgame_.consecutive_hegemony_rounds;
        if (endgame_.consecutive_hegemony_rounds >= endgame_.required_rounds) {
            endgame_.state = EndgameState::hegemony_achieved;
            endgame_.summary_zh = "【稳定世界霸权达成】连续 3 回合维持全球条约与霸权稳固（可继续征战冲刺完全统一）";
        } else {
            endgame_.state = EndgameState::hegemony_countdown;
            endgame_.summary_zh = "【世界霸权稳固倒计时】已连续保持 " +
                                  std::to_string(endgame_.consecutive_hegemony_rounds) + "/" +
                                  std::to_string(endgame_.required_rounds) + " 回合";
        }
    } else {
        endgame_.consecutive_hegemony_rounds = 0;
        endgame_.state = EndgameState::ongoing;
        endgame_.summary_zh = "全球秩序角逐中：已归附/缔约 " + std::to_string(bound_nations) + "/" +
                              std::to_string(active_nations) + " 国";
    }
}

} // namespace ew4::global
