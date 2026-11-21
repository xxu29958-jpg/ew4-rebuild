#include "global/global_world.hpp"
#include <algorithm>
#include <cmath>

namespace ew4::global {

namespace {
std::pair<std::int32_t, std::int32_t> ordered_pair(std::int32_t a, std::int32_t b) noexcept {
    return a <= b ? std::pair{a, b} : std::pair{b, a};
}

} // namespace

RelationState GlobalWorld::relation_between(std::int32_t a, std::int32_t b) const noexcept {
    if (a == b) {
        return RelationState{100, 100, 0, 0};
    }
    const auto it = relations_.find(ordered_pair(a, b));
    return it == relations_.end() ? RelationState{} : it->second;
}

void GlobalWorld::adjust_relation(std::int32_t a, std::int32_t b, std::int32_t delta_affinity,
                                  std::int32_t delta_trust, std::int32_t delta_war_memory) {
    if (a < 0 || b < 0 || a == b) {
        return;
    }
    auto &rel = relations_[ordered_pair(a, b)];
    rel.affinity = std::clamp(rel.affinity + delta_affinity, -100, 100);
    rel.trust = std::clamp(rel.trust + delta_trust, -100, 100);
    rel.war_memory = std::clamp(rel.war_memory + delta_war_memory, 0, 100);
}

bool GlobalWorld::are_at_war(std::int32_t a, std::int32_t b) const noexcept {
    if (a < 0 || b < 0 || a == b) {
        return false;
    }
    for (const auto &w : wars_) {
        const bool a_atk = std::find(w.attackers.begin(), w.attackers.end(), a) != w.attackers.end();
        const bool a_def = std::find(w.defenders.begin(), w.defenders.end(), a) != w.defenders.end();
        const bool b_atk = std::find(w.attackers.begin(), w.attackers.end(), b) != w.attackers.end();
        const bool b_def = std::find(w.defenders.begin(), w.defenders.end(), b) != w.defenders.end();
        if ((a_atk && b_def) || (a_def && b_atk)) {
            return true;
        }
    }
    return false;
}

bool GlobalWorld::are_allied(std::int32_t a, std::int32_t b) const noexcept {
    if (a < 0 || b < 0 || a == b) {
        return false;
    }
    for (const auto &t : treaties_) {
        if (t.expiry_round >= round_ &&
            (t.kind == TreatyKind::alliance || t.kind == TreatyKind::vassal || t.kind == TreatyKind::protectorate)) {
            if ((t.country_a == a && t.country_b == b) || (t.country_a == b && t.country_b == a)) {
                if (t.kind == TreatyKind::protectorate) {
                    for (const auto &pc : protectorates_) {
                        if (pc.treaty_id == t.id) {
                            return pc.mutual_defense;
                        }
                    }
                }
                return true;
            }
        }
    }
    return false;
}

bool GlobalWorld::has_truce(std::int32_t a, std::int32_t b) const noexcept {
    if (a < 0 || b < 0 || a == b) {
        return false;
    }
    for (const auto &t : treaties_) {
        if (t.kind == TreatyKind::truce && t.expiry_round >= round_) {
            if ((t.country_a == a && t.country_b == b) || (t.country_a == b && t.country_b == a)) {
                return true;
            }
        }
    }
    return false;
}

bool GlobalWorld::has_military_access(std::int32_t mover, std::int32_t territory_owner) const noexcept {
    if (territory_owner < 0 || mover == territory_owner) {
        return true;
    }
    if (are_allied(mover, territory_owner) || are_at_war(mover, territory_owner)) {
        return true;
    }
    for (const auto &t : treaties_) {
        if ((t.kind == TreatyKind::access || t.kind == TreatyKind::protectorate) && t.expiry_round >= round_) {
            if ((t.country_a == mover && t.country_b == territory_owner) ||
                (t.country_a == territory_owner && t.country_b == mover)) {
                if (t.kind == TreatyKind::protectorate) {
                    for (const auto &pc : protectorates_) {
                        if (pc.treaty_id == t.id) {
                            return pc.military_access;
                        }
                    }
                }
                return true;
            }
        }
    }
    return false;
}

ActionResult GlobalWorld::declare_war(std::int32_t attacker_country, std::int32_t target_country) {
    if (attacker_country < 0 || target_country < 0 || attacker_country == target_country ||
        static_cast<std::size_t>(attacker_country) >= countries_.size() ||
        static_cast<std::size_t>(target_country) >= countries_.size()) {
        return {false, "bad_country", "无效宣战国", 0};
    }
    if (countries_[static_cast<std::size_t>(attacker_country)].eliminated ||
        countries_[static_cast<std::size_t>(target_country)].eliminated) {
        return {false, "eliminated", "已灭亡国家不可宣战", 0};
    }
    if (are_at_war(attacker_country, target_country)) {
        return {false, "already_at_war", "双方已在交战状态", 0};
    }
    if (are_allied(attacker_country, target_country)) {
        return {false, "allied", "同盟条约有效，不可直接背刺宣战，须先正式解除同盟", 0};
    }
    if (has_truce(attacker_country, target_country)) {
        return {false, "truce_active", "停战和约尚未到期，不可违反停战条款", 0};
    }

    auto &atk_c = countries_[static_cast<std::size_t>(attacker_country)];
    const auto &tgt_c = countries_[static_cast<std::size_t>(target_country)];
    atk_c.threat_score = std::min(100, atk_c.threat_score + 12);
    adjust_relation(attacker_country, target_country, -70, -50, 30);

    // Defensive allies of target join automatically
    std::vector<std::int32_t> defs{target_country};
    for (const auto &tr : treaties_) {
        if (tr.expiry_round >= round_ && (tr.kind == TreatyKind::alliance || tr.kind == TreatyKind::vassal)) {
            const std::int32_t partner = (tr.country_a == target_country)
                                             ? tr.country_b
                                             : (tr.country_b == target_country ? tr.country_a : -1);
            if (partner >= 0 && partner != attacker_country &&
                std::find(defs.begin(), defs.end(), partner) == defs.end()) {
                defs.push_back(partner);
            }
        }
    }

    GlobalWar w;
    w.id = next_war_id_++;
    w.name_zh = atk_c.name_zh + "—对" + tgt_c.name_zh + "战争";
    w.name_en = atk_c.tag + " vs " + tgt_c.tag;
    w.attackers.push_back(attacker_country);
    w.defenders = std::move(defs);
    w.started_round = round_;
    const std::int32_t wid = w.id;
    wars_.push_back(std::move(w));
    notice_ = atk_c.name_zh + " 正式向 " + tgt_c.name_zh + " 宣战";
    publish_snapshot();
    return {true, "war_declared", notice_, wid};
}

ActionResult GlobalWorld::sign_treaty(TreatyKind kind, std::int32_t country_a, std::int32_t country_b,
                                      std::int32_t duration_rounds, std::int32_t gold_per_turn) {
    if (country_a < 0 || country_b < 0 || country_a == country_b) {
        return {false, "bad_country", "无效条约方", 0};
    }
    if (are_at_war(country_a, country_b) && kind != TreatyKind::truce) {
        return {false, "at_war", "交战双方必须先签署和平停战条约", 0};
    }
    GlobalTreaty t;
    t.id = next_treaty_id_++;
    t.kind = kind;
    t.country_a = country_a;
    t.country_b = country_b;
    t.expiry_round = round_ + std::max(1, duration_rounds);
    t.gold_per_turn = gold_per_turn;
    const std::int32_t tid = t.id;
    treaties_.push_back(t);
    if (kind == TreatyKind::alliance) {
        adjust_relation(country_a, country_b, 25, 20, 0);
    } else if (kind == TreatyKind::trade) {
        adjust_relation(country_a, country_b, 15, 10, 0);
    }
    publish_snapshot();
    return {true, "signed", "条约已生效", tid};
}

ActionResult GlobalWorld::break_alliance(std::int32_t actor, std::int32_t partner) {
    bool removed = false;
    for (auto it = treaties_.begin(); it != treaties_.end();) {
        if ((it->kind == TreatyKind::alliance || it->kind == TreatyKind::vassal) &&
            ((it->country_a == actor && it->country_b == partner) ||
             (it->country_a == partner && it->country_b == actor))) {
            it = treaties_.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    if (!removed) {
        return {false, "no_alliance", "双方当前并不存在同盟关系", 0};
    }
    adjust_relation(actor, partner, -45, -35, 10);
    // Breaking alliance creates a mandatory 4-round truce notice period
    treaties_.push_back(GlobalTreaty{next_treaty_id_++, TreatyKind::truce, actor, partner, round_ + 4, 0});
    publish_snapshot();
    return {true, "broken", "已解除同盟并进入4回合缓冲停战期", 4};
}

std::int32_t GlobalWorld::compute_bilateral_warscore(std::int32_t war_id, std::int32_t victor_side,
                                                     std::int32_t loser_side) const noexcept {
    for (const auto &w : wars_) {
        if (w.id != war_id) {
            continue;
        }
        const bool v_atk = std::find(w.attackers.begin(), w.attackers.end(), victor_side) != w.attackers.end();
        const bool l_def = std::find(w.defenders.begin(), w.defenders.end(), loser_side) != w.defenders.end();
        const bool v_def = std::find(w.defenders.begin(), w.defenders.end(), victor_side) != w.defenders.end();
        const bool l_atk = std::find(w.attackers.begin(), w.attackers.end(), loser_side) != w.attackers.end();
        if (!((v_atk && l_def) || (v_def && l_atk))) {
            return 0;
        }

        std::int32_t score = v_atk ? w.battle_warscore : -w.battle_warscore;
        for (const auto &p : provinces_) {
            if (p.sovereign_country == loser_side && p.capital_tile >= 0 &&
                static_cast<std::size_t>(p.capital_tile) < tiles_.size()) {
                const auto ctrl = tiles_[static_cast<std::size_t>(p.capital_tile)].controller_country;
                if (ctrl == victor_side) {
                    const auto *hub = find_hub_at_tile(p.capital_tile);
                    score += (hub && hub->is_capital) ? 35 : (hub && hub->is_strategic_pivot ? 18 : 12);
                }
            }
        }
        return std::clamp(score, -100, 100);
    }
    return 0;
}

PeaceOfferBreakdown GlobalWorld::evaluate_peace_offer(const PeaceOffer &offer) const {
    PeaceOfferBreakdown bd;
    const GlobalWar *war_ptr = nullptr;
    for (const auto &w : wars_) {
        if (w.id == offer.war_id) {
            war_ptr = &w;
            break;
        }
    }
    if (!war_ptr) {
        bd.summary_reason = "指定战争不存在或已结束";
        return bd;
    }
    if (offer.proposer_country < 0 || offer.recipient_country < 0 ||
        static_cast<std::size_t>(offer.proposer_country) >= countries_.size() ||
        static_cast<std::size_t>(offer.recipient_country) >= countries_.size()) {
        bd.summary_reason = "缔约国家编号非法";
        return bd;
    }
    if (!are_at_war(offer.proposer_country, offer.recipient_country)) {
        bd.summary_reason = "缔约双方并不处于交战状态";
        return bd;
    }

    bd.warscore_available = compute_bilateral_warscore(offer.war_id, offer.proposer_country, offer.recipient_country);
    bd.pillars = evaluate_war_pillars(offer.war_id, offer.proposer_country, offer.recipient_country);
    bool all_valid = true;
    const std::int32_t proposer_home_continent =
        countries_[static_cast<std::size_t>(offer.proposer_country)].capital_tile >= 0
            ? tiles_[static_cast<std::size_t>(countries_[static_cast<std::size_t>(offer.proposer_country)].capital_tile)]
                  .continent_id
            : 0;

    std::vector<std::int32_t> seen_provinces;
    for (const std::int32_t pid : offer.ceded_provinces) {
        PeaceClauseCost clause;
        clause.province_id = pid;
        if (pid < 0 || static_cast<std::size_t>(pid) >= provinces_.size()) {
            clause.label_zh = "未知行省";
            clause.valid = false;
            clause.reject_reason = "行省编号越界";
            all_valid = false;
            bd.clauses.push_back(std::move(clause));
            continue;
        }
        const auto &prov = provinces_[static_cast<std::size_t>(pid)];
        clause.label_zh = "割让行省: " + prov.name_zh;
        clause.label_en = "Cede " + prov.name_en;

        if (std::find(seen_provinces.begin(), seen_provinces.end(), pid) != seen_provinces.end()) {
            clause.valid = false;
            clause.reject_reason = "条约中包含重复行省条款";
            all_valid = false;
            bd.clauses.push_back(std::move(clause));
            continue;
        }
        seen_provinces.push_back(pid);

        // CRITICAL INVARIANT: Cannot compel Recipient to cede sovereignty belonging to a 3rd nation!
        if (prov.sovereign_country != offer.recipient_country) {
            clause.valid = false;
            clause.reject_reason = "非法领土要求：该行省主权属于第三方，非受约方主权领土";
            all_valid = false;
            bd.clauses.push_back(std::move(clause));
            continue;
        }

        const auto &ptile = tiles_[static_cast<std::size_t>(prov.capital_tile)];
        const bool is_occupied = (ptile.controller_country == offer.proposer_country);
        const bool is_overseas = ptile.continent_id != proposer_home_continent;
        const auto *hub = find_hub_at_tile(prov.capital_tile);
        const bool is_capital = hub != nullptr && hub->is_capital;

        // CRITICAL INVARIANT: Cannot silently seize unoccupied overseas/colonial holdings!
        if (is_overseas && !is_occupied) {
            clause.valid = false;
            clause.reject_reason = "未建立实控与海军封锁的跨洋殖民地不可直接割让";
            all_valid = false;
            bd.clauses.push_back(std::move(clause));
            continue;
        }
        if (is_capital && (!is_occupied || bd.warscore_available < 70 || bd.pillars.target_pillars_intact)) {
            clause.valid = false;
            clause.reject_reason = bd.pillars.target_pillars_intact
                                       ? "【续战支柱尚存】对方野战主力与后方兵工厂仍在运转，仅占首都不可逼降首都割让"
                                       : "未占领敌方首都或战争分数未达决定性标准(>=70)";
            all_valid = false;
            bd.clauses.push_back(std::move(clause));
            continue;
        }

        std::int32_t p_cost = 10 + static_cast<std::int32_t>(prov.base_manpower) / 30;
        if (hub && hub->is_strategic_pivot) {
            p_cost += 6;
        }
        if (!is_occupied) {
            p_cost = p_cost * 2 + 10;
        }
        clause.cost = p_cost;
        bd.total_cost += p_cost;
        bd.threat_generated += is_capital ? 18 : 8;
        bd.clauses.push_back(std::move(clause));
    }

    if (offer.reparations_gold > 0) {
        const std::int32_t rep_cost = std::max(1, offer.reparations_gold / 40);
        PeaceClauseCost cl{"战争赔款 " + std::to_string(offer.reparations_gold) + " 金币",
                           "Gold Indemnities", -1, rep_cost, true, ""};
        const auto &rec = countries_[static_cast<std::size_t>(offer.recipient_country)];
        if (offer.reparations_gold > rec.money + 250) {
            cl.valid = false;
            cl.reject_reason = "赔款要求远超受约方国库承受上限";
            all_valid = false;
        }
        bd.total_cost += cl.cost;
        bd.clauses.push_back(std::move(cl));
    }
    if (offer.gold_per_turn > 0) {
        const std::int32_t gpt_cost = std::max(2, offer.gold_per_turn / 8);
        bd.total_cost += gpt_cost;
        bd.clauses.push_back({"分期赔款 " + std::to_string(offer.gold_per_turn) + "/回合", "War Reparations", -1,
                              gpt_cost, true, ""});
    }
    if (offer.force_access) {
        bd.total_cost += 6;
        bd.clauses.push_back({"开放军事通行权", "Military Access", -1, 6, true, ""});
    }
    if (offer.propose_protectorate) {
        const bool prot_ok = !bd.pillars.target_pillars_intact && bd.warscore_available >= 48;
        PeaceClauseCost pc{"签订双向保护国契约（岁贡 " + std::to_string(std::clamp(offer.protectorate_tribute_pct, 5, 35)) + "%）",
                           "Autonomous Protectorate Treaty", -1, 36, prot_ok,
                           prot_ok ? "" : "对方野战军与后方补给支柱尚未动摇或战分低于48"};
        if (!prot_ok) {
            all_valid = false;
        }
        bd.total_cost += pc.cost;
        bd.threat_generated += 14;
        bd.clauses.push_back(std::move(pc));
    }

    if (!all_valid) {
        bd.valid = false;
        bd.accepted = false;
        bd.summary_reason = "条款合法性或续战支柱核查未通过（请修正标红项）";
        return bd;
    }

    bd.valid = true;
    const auto &rec_c = countries_[static_cast<std::size_t>(offer.recipient_country)];
    const std::int32_t exhaustion_bonus = rec_c.war_exhaustion / 4 - (bd.pillars.target_pillars_intact ? 12 : 0);
    bd.ai_acceptance_margin = (bd.warscore_available + exhaustion_bonus) - bd.total_cost;
    bd.accepted = (bd.warscore_available + exhaustion_bonus) >= bd.total_cost;
    bd.summary_reason = bd.accepted ? ("和约可达成 · " + bd.pillars.summary_zh)
                                    : ("战争意愿差额 " + std::to_string(-bd.ai_acceptance_margin) + " · " + bd.pillars.summary_zh);
    return bd;
}

ActionResult GlobalWorld::apply_peace_treaty(const PeaceOffer &offer) {
    const auto bd = evaluate_peace_offer(offer);
    if (!bd.valid) {
        return {false, "invalid_treaty", bd.summary_reason, -bd.total_cost};
    }
    if (!bd.accepted) {
        return {false, "treaty_rejected", bd.summary_reason, bd.ai_acceptance_margin};
    }

    // 100% Atomic Commit after all checks pass:
    for (const std::int32_t pid : offer.ceded_provinces) {
        auto &prov = provinces_[static_cast<std::size_t>(pid)];
        prov.sovereign_country = offer.proposer_country;
        prov.unrest = std::min(100, prov.unrest + 18);
        for (auto &t : tiles_) {
            if (t.is_land() && t.province_id == pid) {
                t.sovereign_country = static_cast<std::int16_t>(offer.proposer_country);
                t.controller_country = static_cast<std::int16_t>(offer.proposer_country);
            }
        }
    }

    // Restore control of all NON-ceded occupied territories between proposer and recipient
    for (auto &t : tiles_) {
        if (t.is_land() &&
            ((t.sovereign_country == offer.recipient_country && t.controller_country == offer.proposer_country) ||
             (t.sovereign_country == offer.proposer_country && t.controller_country == offer.recipient_country))) {
            t.controller_country = t.sovereign_country;
        }
    }

    auto &prop_c = countries_[static_cast<std::size_t>(offer.proposer_country)];
    auto &rec_c = countries_[static_cast<std::size_t>(offer.recipient_country)];
    const std::int32_t paid = std::min(rec_c.money, std::max(0, offer.reparations_gold));
    rec_c.money -= paid;
    prop_c.money += paid;
    prop_c.threat_score = std::min(100, prop_c.threat_score + bd.threat_generated);
    adjust_relation(offer.proposer_country, offer.recipient_country, 10, 5, 10);

    // Mandatory Truce + optional reparations/access treaties
    const std::int32_t dur = std::max(8, offer.duration_rounds);
    treaties_.push_back(GlobalTreaty{next_treaty_id_++, TreatyKind::truce, offer.proposer_country,
                                     offer.recipient_country, round_ + dur, 0});
    if (offer.gold_per_turn > 0) {
        treaties_.push_back(GlobalTreaty{next_treaty_id_++, TreatyKind::subsidy, offer.recipient_country,
                                         offer.proposer_country, round_ + dur, offer.gold_per_turn});
    }
    if (offer.force_access) {
        treaties_.push_back(GlobalTreaty{next_treaty_id_++, TreatyKind::access, offer.proposer_country,
                                         offer.recipient_country, round_ + dur, 0});
    }
    if (offer.propose_protectorate) {
        const std::int32_t ptid = next_treaty_id_++;
        const std::int32_t p_dur = std::max(dur, 24);
        treaties_.push_back(GlobalTreaty{ptid, TreatyKind::protectorate, offer.proposer_country,
                                         offer.recipient_country, round_ + p_dur, 0});
        ProtectorateContract pc;
        pc.treaty_id = ptid;
        pc.suzerain_country_id = offer.proposer_country;
        pc.subject_country_id = offer.recipient_country;
        pc.tribute_pct = std::clamp(offer.protectorate_tribute_pct, 5, 35);
        protectorates_.push_back(pc);
        rec_c.control_kind = ControlSubjectKind::protectorate;
        rec_c.suzerain_country = offer.proposer_country;
    }

    // Separate peace: extract recipient from the war; close war if one side becomes empty
    for (auto it = wars_.begin(); it != wars_.end(); ++it) {
        if (it->id == offer.war_id) {
            it->attackers.erase(
                std::remove(it->attackers.begin(), it->attackers.end(), offer.recipient_country), it->attackers.end());
            it->defenders.erase(
                std::remove(it->defenders.begin(), it->defenders.end(), offer.recipient_country), it->defenders.end());
            if (it->attackers.empty() || it->defenders.empty()) {
                // Full coalition war terminated: restore remaining cross-occupations cleanly
                wars_.erase(it);
            }
            break;
        }
    }

    recompute_supply_and_blockades();
    recompute_visibility();
    evaluate_endgame_status();
    publish_snapshot();
    return {true, "peace_signed", "条约已完成原子化结算，领土主权与停战条款已生效", bd.total_cost};
}

} // namespace ew4::global
