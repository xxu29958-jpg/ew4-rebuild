#include "global/global_world.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace ew4::global {

ActionResult GlobalWorld::set_province_governor(std::int32_t province_id, bool enabled, GovernorFocus focus) {
    if (province_id < 0 || static_cast<std::size_t>(province_id) >= provinces_.size()) {
        return {false, "bad_province", "行省编号越界", 0};
    }
    auto &p = provinces_[static_cast<std::size_t>(province_id)];
    p.governor_enabled = enabled;
    p.governor_focus = focus;
    publish_snapshot();
    return {true, "governor_updated", enabled ? "行省总督托管已启用" : "已改为玩家直辖微操", province_id};
}

ActionResult GlobalWorld::set_country_governor_budget(std::int32_t country_id, std::int32_t budget_money,
                                                      std::int32_t budget_industry) {
    if (country_id < 0 || static_cast<std::size_t>(country_id) >= countries_.size()) {
        return {false, "bad_country", "国家编号越界", 0};
    }
    auto &c = countries_[static_cast<std::size_t>(country_id)];
    c.governor_budget_money = std::max(0, budget_money);
    c.governor_budget_industry = std::max(0, budget_industry);
    return {true, "budget_set", "总督每回合财政授权额度已更新", c.governor_budget_money};
}

GovernorStepReport GlobalWorld::governor_step_province(std::int32_t province_id) {
    GovernorStepReport report;
    if (province_id < 0 || static_cast<std::size_t>(province_id) >= provinces_.size()) {
        report.stop_reason = "invalid_province";
        return report;
    }
    auto &prov = provinces_[static_cast<std::size_t>(province_id)];
    if (!prov.governor_enabled) {
        report.stop_reason = "governor_disabled";
        return report;
    }
    if (prov.sovereign_country < 0 || static_cast<std::size_t>(prov.sovereign_country) >= countries_.size()) {
        report.stop_reason = "no_sovereign";
        return report;
    }
    auto &country = countries_[static_cast<std::size_t>(prov.sovereign_country)];
    auto *hub = find_hub_at_tile_mut(prov.capital_tile);
    if (!hub || tiles_[static_cast<std::size_t>(prov.capital_tile)].controller_country != prov.sovereign_country) {
        report.stop_reason = "province_occupied";
        return report;
    }

    // Strict budget check helper: NEVER exceeds min(treasury, governor_budget)
    auto try_spend = [&](std::int32_t dm, std::int32_t di, const char *action_name) -> bool {
        if (dm > country.money || di > country.industry || dm > country.governor_budget_money ||
            di > country.governor_budget_industry) {
            report.stop_reason = "budget_cap_reached";
            return false;
        }
        country.money -= dm;
        country.industry -= di;
        country.governor_budget_money -= dm;
        country.governor_budget_industry -= di;
        report.executed = true;
        report.money_spent = dm;
        report.industry_spent = di;
        report.action_taken = action_name;
        return true;
    };

    if (prov.unrest >= 20) {
        if (try_spend(35, 0, "pacify_unrest")) {
            prov.unrest = std::max(0, prov.unrest - 15);
        }
        return report;
    }
    if ((prov.governor_focus == GovernorFocus::defense || hub->hp < hub->max_hp) && hub->hp < hub->max_hp) {
        if (try_spend(40, 12, "repair_fortifications")) {
            hub->hp = std::min(hub->max_hp, hub->hp + 90);
        }
        return report;
    }
    if (hub->level < 6 && (prov.governor_focus == GovernorFocus::economy || prov.governor_focus == GovernorFocus::balanced)) {
        if (try_spend(85, 25, "upgrade_infrastructure")) {
            hub->level = static_cast<std::uint8_t>(std::min<int>(6, hub->level + 1));
            hub->max_hp += 45;
            hub->hp = std::min(hub->max_hp, hub->hp + 45);
        }
        return report;
    }
    report.stop_reason = "province_optimal";
    return report;
}

void GlobalWorld::recompute_supply_and_blockades() {
    for (auto &hub : hubs_) {
        hub.blockaded = false;
        if (hub.kind != HubKind::port) {
            continue;
        }
        const std::int32_t owner = tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country;
        std::int32_t hostile_naval_power = 0;
        std::int32_t friendly_naval_power = 0;
        for (const auto &c : corps_) {
            if (!c.is_navy || c.total_strength() <= 0) {
                continue;
            }
            if (grid_.distance(c.tile_id, hub.tile_id) <= 2) {
                const std::int32_t copper_bonus = c.has_ordnance(OrdnanceId::copper_sheathing) ? 120 : 100;
                if (are_at_war(c.country_id, owner)) {
                    const std::int32_t mission_wt = (c.naval_mission == NavalMission::blockade) ? 130 : 100;
                    hostile_naval_power += (c.total_strength() * mission_wt * copper_bonus) / 10000;
                } else if (c.country_id == owner || are_allied(c.country_id, owner)) {
                    const std::int32_t defend_wt =
                        (c.naval_mission == NavalMission::combat || c.naval_mission == NavalMission::escort) ? 125 : 100;
                    friendly_naval_power += (c.total_strength() * defend_wt * copper_bonus) / 10000;
                }
            }
        }
        if (hostile_naval_power > 0 && hostile_naval_power > (friendly_naval_power * 5) / 4) {
            hub.blockaded = true;
        }
    }

    // Recompute corps supply based on nearby controlled hub, sea-lanes & V0.5 3-tier status
    for (auto &c : corps_) {
        std::int32_t best_sup = 35;
        for (const auto &hub : hubs_) {
            const std::int32_t owner = tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country;
            if (owner != c.country_id && !are_allied(owner, c.country_id)) {
                continue;
            }
            if (hub.blockaded && c.is_navy) {
                continue;
            }
            const std::int32_t d = grid_.distance(c.tile_id, hub.tile_id);
            const std::int32_t ample_r = c.is_navy && c.has_ordnance(OrdnanceId::copper_sheathing) ? 8 : 6;
            if (d <= ample_r && !hub.blockaded) {
                best_sup = 100;
                break;
            }
            if (d <= 14) {
                best_sup = std::max(best_sup, 75);
            }
        }
        c.supply_status = best_sup;
        if (best_sup >= 95) {
            c.supply_state = SupplyStatus::ample;
            c.carried_supply = c.max_carried_supply;
        } else if (best_sup >= 70) {
            c.supply_state = SupplyStatus::strained;
        } else {
            c.supply_state = SupplyStatus::cutoff;
        }
    }
}

void GlobalWorld::execute_province_governors() {
    for (std::size_t p = 0; p < provinces_.size(); ++p) {
        if (provinces_[p].governor_enabled && provinces_[p].sovereign_country == player_country_) {
            governor_step_province(static_cast<std::int32_t>(p));
        }
    }
}

void GlobalWorld::settle_income_and_treaties() {

    for (auto &hub : hubs_) {
        const std::int32_t ctrl = tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country;
        if (ctrl < 0 || static_cast<std::size_t>(ctrl) >= countries_.size()) {
            continue;
        }
        auto &co = countries_[static_cast<std::size_t>(ctrl)];
        const std::int32_t lvl = static_cast<std::int32_t>(hub.level);
        std::int32_t gain_m = 10 + lvl * 5 + (hub.has_market ? 10 : 0) + (hub.is_capital ? 42 : 0) +
                              (hub.kind == HubKind::trade_post ? 12 : 0) + (hub.kind == HubKind::stable ? 6 : 0);
        if (hub.blockaded) {
            gain_m = (gain_m * 40) / 100;
        }
        co.money += gain_m;
        co.industry += 4 + lvl * 2 + (hub.kind == HubKind::factory ? 12 : 0);
        co.food += 6 + lvl * 2 + (hub.kind == HubKind::farm ? 14 : (hub.kind == HubKind::stable ? 8 : 0));
    }

    for (auto &tr : treaties_) {
        if (tr.kind == TreatyKind::subsidy && tr.expiry_round >= round_ && tr.gold_per_turn > 0) {
            auto &payer = countries_[static_cast<std::size_t>(tr.country_a)];
            auto &payee = countries_[static_cast<std::size_t>(tr.country_b)];
            const std::int32_t tx = std::min(payer.money, tr.gold_per_turn);
            payer.money -= tx;
            payee.money += tx;
        }
    }
    // Remove expired treaties
    treaties_.erase(std::remove_if(treaties_.begin(), treaties_.end(),
                                   [r = round_](const GlobalTreaty &t) { return t.expiry_round < r; }),
                    treaties_.end());
}

void GlobalWorld::settle_province_recovery_and_tribute() {
    for (auto &tile : tiles_) {
        if (tile.abatis_ttl > 0) {
            if (--tile.abatis_ttl == 0) {
                tile.abatis_owner = -1;
            }
        }
    }
    for (auto &hub : hubs_) {
        if (hub.tile_id >= 0 && tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country !=
                                    tiles_[static_cast<std::size_t>(hub.tile_id)].sovereign_country) {
            ++hub.disputed_held_rounds;
        } else {
            hub.disputed_held_rounds = 0;
        }
    }
    for (auto &p : provinces_) {
        const std::int32_t healed = std::min(1, p.wounded_recover_pool);
        p.wounded_recover_pool -= healed;
        if (p.manpower_pool < p.manpower_max && p.stability >= 55) {
            p.manpower_pool = std::min(p.manpower_max, p.manpower_pool + 1 + healed);
        } else if (healed > 0) {
            p.manpower_pool = std::min(p.manpower_max, p.manpower_pool + healed);
        }
        p.mobilization_pressure = std::max(0, p.mobilization_pressure - 3);
        p.stability = std::min(100, p.stability + (p.unrest < 15 ? 2 : 0));
        const std::int32_t prod_scale = std::max(40, 100 - p.mobilization_pressure / 2);
        p.food_stock = std::min(120, p.food_stock + (4 * prod_scale) / 100);
        p.industry_stock = std::min(100, p.industry_stock + (p.arsenal_level * 3 * prod_scale) / 100);
    }
    for (const auto &pc : protectorates_) {
        if (pc.suzerain_country_id >= 0 && pc.subject_country_id >= 0 &&
            static_cast<std::size_t>(pc.suzerain_country_id) < countries_.size() &&
            static_cast<std::size_t>(pc.subject_country_id) < countries_.size()) {
            auto &sub = countries_[static_cast<std::size_t>(pc.subject_country_id)];
            auto &suz = countries_[static_cast<std::size_t>(pc.suzerain_country_id)];
            const std::int32_t trib = std::min(sub.money, std::max(8, (sub.money * pc.tribute_pct) / 200));
            sub.money -= trib;
            suz.money += trib;
        }
    }
}

void GlobalWorld::advance_war_exhaustion() {
    for (const auto &w : wars_) {
        for (const auto a : w.attackers) {
            countries_[static_cast<std::size_t>(a)].war_exhaustion =
                std::min(100, countries_[static_cast<std::size_t>(a)].war_exhaustion + 3);
        }
        for (const auto d : w.defenders) {
            countries_[static_cast<std::size_t>(d)].war_exhaustion =
                std::min(100, countries_[static_cast<std::size_t>(d)].war_exhaustion + 3);
        }
    }
}

ActionResult GlobalWorld::end_player_turn() {
    pending_prompt_kind_ = 0;
    notice_.clear();

    execute_delegated_marches();
    execute_province_governors();
    execute_ai_front_orders();
    recompute_supply_and_blockades();
    settle_income_and_treaties();
    advance_overseas_arrivals();
    advance_recruitment_queue();
    advance_ordnance_queue();
    advance_transport_corridors();
    deliver_regalia_couriers();
    settle_province_recovery_and_tribute();
    refresh_corps_and_attrition();
    advance_war_exhaustion();

    ++round_;
    year_ = 1805 + (round_ - 1) / 12;
    quarter_ = ((round_ - 1) % 4) + 1;

    recompute_supply_and_blockades();
    recompute_visibility();
    evaluate_endgame_status();
    update_selection_overlays();
    publish_snapshot();
    return {true, "turn_ended", round_date_zh() + " 已开启", round_};
}

} // namespace ew4::global
