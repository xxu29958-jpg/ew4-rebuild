#include "global/global_world.hpp"
#include "rules/damage.hpp"
#include <algorithm>
#include <cmath>

namespace ew4::global {

std::pair<std::int32_t, std::int32_t> GlobalWorld::simulate_unit_exchange(
    const CorpsUnit &attacker, const CorpsUnit &defender, std::int32_t defender_terrain,
    bool attacker_has_commander, bool defender_in_fort, bool counter_allowed, ew4::rules::BattleRandom &rng) {
    ew4::rules::DamageExchangeInput input{};
    input.attacker.strength = attacker.strength;
    input.attacker.maximum_strength = attacker.max_strength;
    input.attacker.grade = attacker.grade;
    input.attacker.minimum_attack = attacker.min_attack;
    input.attacker.maximum_attack = attacker.max_attack;
    input.attacker.morale = attacker.morale;
    input.attacker.veteran_level = attacker.veteran;
    input.attacker.commander_category_ability = attacker_has_commander ? 15 : 0;

    input.defender.strength = defender.strength;
    input.defender.maximum_strength = defender.max_strength;
    input.defender.grade = defender.grade;
    input.defender.minimum_attack = defender.min_attack;
    input.defender.maximum_attack = defender.max_attack;
    input.defender.morale = defender.morale;
    input.defender.veteran_level = defender.veteran;

    // Terrain & fortress defense multipliers via official ew4::rules::calculate_damage
    float atk_mult = 1.0f;
    if (attacker.category == 1 && defender.category == 0) {
        atk_mult = 1.15f; // Cavalry charge edge
    } else if (attacker.category == 2 && defender_in_fort) {
        atk_mult = 1.35f; // Siege artillery vs fort
    }
    float def_red = 0.0f;
    if (defender_terrain == static_cast<std::int32_t>(GlobalTerrain::mountain)) {
        def_red += 0.25f;
    } else if (defender_terrain == static_cast<std::int32_t>(GlobalTerrain::forest) ||
               defender_terrain == static_cast<std::int32_t>(GlobalTerrain::hills)) {
        def_red += 0.14f;
    }
    if (defender_in_fort) {
        def_red = std::min(0.45f, def_red + 0.18f);
    }

    input.counterattack_eligible = counter_allowed;
    input.attack.multiplier = atk_mult;
    input.attack.target_defense_reduction = def_red;
    input.counterattack.multiplier = 0.72f;
    input.counterattack.target_defense_reduction = attacker_has_commander ? 0.10f : 0.0f;

    const auto res = ew4::rules::calculate_damage(input, rng);
    return {res.damage_to_defender, res.damage_to_attacker};
}

CombatExchangeSummary GlobalWorld::resolve_corps_attack(std::int32_t corps_id, std::int32_t target_tile) {
    CombatExchangeSummary summary;
    GlobalCorps *atk = find_corps_mut(corps_id);
    if (!atk || atk->attack_locked || target_tile < 0 || static_cast<std::size_t>(target_tile) >= tiles_.size()) {
        return summary;
    }
    const auto &tgt_tile = tiles_[static_cast<std::size_t>(target_tile)];
    const std::int32_t dist = grid_.distance(atk->tile_id, target_tile);
    std::int32_t max_r = 1;
    for (const auto &u : atk->units) {
        if (u.strength > 0) {
            max_r = std::max(max_r, u.max_range);
        }
    }
    if (dist <= 0 || dist > max_r) {
        return summary;
    }

    GlobalCorps *def_corps = tgt_tile.corps_id > 0 ? find_corps_mut(tgt_tile.corps_id) : nullptr;
    GlobalHub *tgt_hub = find_hub_at_tile_mut(target_tile);
    const std::int32_t target_owner = def_corps ? def_corps->country_id : static_cast<std::int32_t>(tgt_tile.controller_country);
    if (!are_at_war(atk->country_id, target_owner)) {
        return summary;
    }

    const bool has_cmd = atk->commander_id >= 0 || !atk->commander_name.empty();
    const bool in_fort = (tgt_hub != nullptr && tgt_hub->kind == HubKind::fortress) || tgt_tile.abatis_ttl > 0;
    const std::int32_t terrain = tgt_tile.terrain_id;
    summary.attacker_tile = atk->tile_id;
    summary.target_tile = target_tile;
    summary.primary_army_type = atk->units.empty() ? 1 : atk->units.front().army_type;
    const std::int32_t atk_category = atk->units.empty() ? 0 : atk->units.front().category;
    const std::int32_t def_morale_before = (def_corps && !def_corps->units.empty()) ? def_corps->units.front().morale : 0;

    // Build V0.5 physical combat modifiers strictly from field units, ordnance, regalia, supply & terrain
    // INVARIANT (Stage A Counter-Example): Never read country money/treasury inside battle damage computation!
    ExchangeModifiers mods{};
    mods.commander_ability_bonus = commander_arm_bonus(atk->commander_id, atk_category);
    mods.defender_fortified = (tgt_tile.abatis_ttl > 0);
    if (atk->supply_state == SupplyStatus::cutoff) {
        if (atk->isolated_munition_rounds > 0) {
            --atk->isolated_munition_rounds;
            if (atk->field_slot == ConsumableId::spare_ammunition && atk->field_charges > 0) {
                --atk->field_charges;
                if (atk->field_charges <= 0) {
                    atk->field_slot = ConsumableId::none;
                }
            }
        } else {
            mods.attack_pct -= 22;
        }
    }
    const bool has_flintlock = find_commander_regalia(atk->commander_id, RegaliaId::royal_flintlock) == RegaliaId::royal_flintlock;
    const bool has_sabre = find_commander_regalia(atk->commander_id, RegaliaId::damascus_sabre) == RegaliaId::damascus_sabre;
    const bool has_spyglass = find_commander_regalia(atk->commander_id, RegaliaId::brass_spyglass) == RegaliaId::brass_spyglass;
    if (has_flintlock) {
        mods.attack_pct += 12;
        mods.counter_pct = std::max(50, mods.counter_pct - 6);
    }
    if (has_sabre) {
        mods.attack_pct += 12;
    }
    if (has_spyglass && atk->units.size() > 0 && atk->units.front().category == 2) {
        mods.attack_pct += 10;
    }
    if (atk->has_ordnance(OrdnanceId::gribeauval_carriage)) {
        mods.attack_pct += 14;
    }
    if (atk->has_ordnance(OrdnanceId::siege_mortar) && (tgt_hub != nullptr || in_fort)) {
        mods.attack_pct += 45;
    }
    if (atk->has_ordnance(OrdnanceId::rifled_carbine) &&
        (terrain == static_cast<std::int32_t>(GlobalTerrain::forest) ||
         terrain == static_cast<std::int32_t>(GlobalTerrain::hills) || tgt_hub != nullptr)) {
        mods.attack_pct += 18;
    }
    if (atk->has_ordnance(OrdnanceId::heavy_cuirass)) {
        mods.attack_pct += 12;
        mods.counter_pct = std::max(45, mods.counter_pct - 15);
    }
    if (def_corps != nullptr) {
        if (def_corps->has_ordnance(OrdnanceId::heavy_cuirass)) {
            mods.defense_reduction_pct += 18;
        }
        if (def_corps->has_ordnance(OrdnanceId::rifled_carbine)) {
            mods.defense_reduction_pct += 10;
        }
        if (def_corps->supply_state == SupplyStatus::cutoff && def_corps->isolated_munition_rounds <= 0) {
            mods.counter_pct = std::max(45, mods.counter_pct - 25);
        }
    }

    summary.executed = true;
    if (def_corps != nullptr) {
        const std::size_t rounds = std::min<std::size_t>(atk->units.size(), def_corps->units.size());
        std::size_t def_idx = 0;
        for (std::size_t i = 0; i < atk->units.size(); ++i) {
            auto &au = atk->units[i];
            if (au.strength <= 0) {
                continue;
            }
            while (def_idx < def_corps->units.size() && def_corps->units[def_idx].strength <= 0) {
                ++def_idx;
            }
            if (def_idx >= def_corps->units.size()) {
                break;
            }
            auto &du = def_corps->units[def_idx];
            const bool counter = (dist <= du.max_range) && (i < rounds);
            const auto [to_def, to_atk] =
                simulate_unit_exchange_v05(au, du, terrain, has_cmd, in_fort, counter, mods, random_);
            const std::int32_t actual_def = std::min(du.strength, to_def);
            const std::int32_t actual_atk = std::min(au.strength, to_atk);
            du.strength -= actual_def;
            au.strength -= actual_atk;
            summary.defender_loss += actual_def;
            summary.attacker_loss += actual_atk;
            if ((has_sabre || atk->has_ordnance(OrdnanceId::congreve_rocket)) && actual_def >= 20) {
                const bool eagle_guard =
                    find_commander_regalia(def_corps->commander_id, RegaliaId::imperial_eagle) == RegaliaId::imperial_eagle;
                du.morale = std::max(-1, du.morale - (eagle_guard ? 0 : 1));
                du.cohesion = std::max(20, du.cohesion - (eagle_guard ? 4 : 8));
            }
        }
        if (atk->has_ordnance(OrdnanceId::congreve_rocket)) {
            for (const std::int32_t nb : grid_.neighbors(target_tile)) {
                const std::int32_t nocc = tiles_[static_cast<std::size_t>(nb)].corps_id;
                if (nocc > 0) {
                    if (GlobalCorps *nc = find_corps_mut(nocc); nc && are_at_war(atk->country_id, nc->country_id)) {
                        for (auto &nu : nc->units) {
                            nu.morale = std::max(-1, nu.morale - 1);
                            nu.cohesion = std::max(25, nu.cohesion - 6);
                        }
                    }
                }
            }
        }
        summary.defender_eliminated = def_corps->total_strength() <= 0;
        summary.attacker_eliminated = atk->total_strength() <= 0;
    } else if (tgt_hub != nullptr && tgt_hub->hp > 0) {
        CorpsUnit garrison = make_unit_from_type(tgt_hub->kind == HubKind::port ? 15 : 2);
        garrison.strength = tgt_hub->hp;
        garrison.max_strength = tgt_hub->max_hp;
        for (auto &au : atk->units) {
            if (au.strength <= 0 || tgt_hub->hp <= 0) {
                break;
            }
            const auto [to_def, to_atk] =
                simulate_unit_exchange_v05(au, garrison, terrain, has_cmd, true, dist <= 1, mods, random_);
            const std::int32_t actual_def = std::min(tgt_hub->hp, to_def);
            const std::int32_t actual_atk = std::min(au.strength, to_atk);
            tgt_hub->hp -= actual_def;
            garrison.strength = tgt_hub->hp;
            au.strength -= actual_atk;
            summary.defender_loss += actual_def;
            summary.attacker_loss += actual_atk;
        }
        if (tgt_hub->hp <= 0 && !atk->is_navy) {
            summary.defender_eliminated = true;
            tgt_hub->hp = std::max(80, tgt_hub->max_hp / 3);
        }
    }

    // Field Ambulance recovers 40% combat casualties back to nearest friendly province wounded pool
    if (summary.attacker_loss > 0 && atk->field_slot == ConsumableId::field_ambulance && atk->field_charges > 0) {
        const std::int32_t wounded_pt = std::max(1, (summary.attacker_loss * 40) / (100 * 35));
        for (auto &prov : provinces_) {
            if (prov.sovereign_country == atk->country_id) {
                prov.wounded_recover_pool = std::min(12, prov.wounded_recover_pool + wounded_pt);
                summary.recovered_wounded = wounded_pt;
                break;
            }
        }
    }

    // Deteriorate abatis obstacle under heavy fire
    if (tiles_[static_cast<std::size_t>(target_tile)].abatis_ttl > 0 && summary.defender_loss > 0) {
        tiles_[static_cast<std::size_t>(target_tile)].abatis_ttl =
            static_cast<std::uint8_t>(tiles_[static_cast<std::size_t>(target_tile)].abatis_ttl - 1);
    }

    // Update battle warscore for active wars linking these two countries
    const std::int32_t net_score = std::clamp((summary.defender_loss - summary.attacker_loss) / 40, -6, 6);
    for (auto &w : wars_) {
        const bool atk_is_atk = std::find(w.attackers.begin(), w.attackers.end(), atk->country_id) != w.attackers.end();
        const bool atk_is_def = std::find(w.defenders.begin(), w.defenders.end(), atk->country_id) != w.defenders.end();
        const bool tgt_is_atk = std::find(w.attackers.begin(), w.attackers.end(), target_owner) != w.attackers.end();
        const bool tgt_is_def = std::find(w.defenders.begin(), w.defenders.end(), target_owner) != w.defenders.end();
        if (atk_is_atk && tgt_is_def) {
            w.battle_warscore = std::clamp(w.battle_warscore + net_score + (summary.defender_eliminated ? 4 : 0), -50, 50);
        } else if (atk_is_def && tgt_is_atk) {
            w.battle_warscore = std::clamp(w.battle_warscore - net_score - (summary.defender_eliminated ? 4 : 0), -50, 50);
        }
    }

    const std::int32_t atk_country = atk->country_id;
    summary.counter_loss = summary.attacker_loss;
    summary.morale_dropped =
        (def_corps != nullptr && !def_corps->units.empty() && def_corps->units.front().morale < def_morale_before);
    const bool assault_eligible =
        !atk->is_navy && atk_category == 1 && dist == 1 && !atk->assault_used &&
        summary.defender_eliminated && !summary.attacker_eliminated && def_corps != nullptr;
    if (def_corps && summary.defender_eliminated) {
        // V0.5 Battlefield Capture: Surrounded eliminated corps yields physical ordnance & lootable regalia!
        if (is_corps_encircled(*def_corps)) {
            summary.surrounded_capture_triggered = true;
            for (const OrdnanceId oid : def_corps->ordnance_slots) {
                if (oid == OrdnanceId::none) {
                    continue;
                }
                ++summary.captured_items_count;
                if (atk->ordnance_slots.size() < atk->max_ordnance_slots() && !atk->is_navy &&
                    ordnance_spec(oid).domain != OrdnanceDomain::navy) {
                    atk->ordnance_slots.push_back(oid);
                } else {
                    for (auto &h : hubs_) {
                        if (h.tile_id >= 0 && tiles_[static_cast<std::size_t>(h.tile_id)].controller_country == atk_country) {
                            h.local_ordnance.push_back(oid);
                            break;
                        }
                    }
                }
            }
            if (CommanderState *def_cm = find_commander_mut(def_corps->commander_id)) {
                CommanderState *atk_cm = find_commander_mut(atk->commander_id);
                for (std::size_t s = 0; s < def_cm->regalia.size(); ++s) {
                    const RegaliaId rid = def_cm->regalia[s];
                    if (rid != RegaliaId::none && regalia_spec(rid).lootable) {
                        def_cm->regalia[s] = RegaliaId::none;
                        ++summary.captured_items_count;
                        if (atk_cm != nullptr) {
                            atk_cm->regalia[s] = rid;
                        }
                    }
                }
            }
            if (summary.captured_items_count > 0) {
                notice_ = "包围歼敌缴获战利品 ×" + std::to_string(summary.captured_items_count) + "！";
            }
        }
        const std::int32_t def_id = def_corps->id;
        tiles_[static_cast<std::size_t>(target_tile)].corps_id = 0;
        corps_.erase(std::remove_if(corps_.begin(), corps_.end(),
                                    [def_id](const GlobalCorps &c) { return c.id == def_id; }),
                     corps_.end());
    }
    if (summary.attacker_eliminated) {
        tiles_[static_cast<std::size_t>(atk->tile_id)].corps_id = 0;
        corps_.erase(std::remove_if(corps_.begin(), corps_.end(),
                                    [corps_id](const GlobalCorps &c) { return c.id == corps_id; }),
                     corps_.end());
    } else if (summary.defender_eliminated && tiles_[static_cast<std::size_t>(target_tile)].corps_id == 0) {
        GlobalCorps *surviving_atk = find_corps_mut(corps_id);
        if (surviving_atk && !surviving_atk->is_navy && tiles_[static_cast<std::size_t>(target_tile)].is_land() &&
            dist == 1) {
            tiles_[static_cast<std::size_t>(surviving_atk->tile_id)].corps_id = 0;
            surviving_atk->tile_id = target_tile;
            if (assault_eligible) {
                surviving_atk->assault_used = true;
                surviving_atk->ap_remaining = std::max(1, surviving_atk->ap_remaining);
                summary.assault_triggered = true;
            } else {
                surviving_atk->ap_remaining = 0;
            }
            tiles_[static_cast<std::size_t>(target_tile)].corps_id = corps_id;
            apply_occupation_tile(target_tile, atk_country);
            summary.tile_captured = true;
            summary.hub_captured = (tgt_hub != nullptr);
            // V0.5 Pillage Forward Depot: conquering a hub seizes real stored food/ind spoils locally!
            if (tgt_hub != nullptr) {
                tgt_hub->disputed_held_rounds = 1;
                const std::int32_t loot_food = (tgt_hub->local_food * 60) / 100;
                const std::int32_t loot_ind = (tgt_hub->local_industry * 60) / 100;
                tgt_hub->local_food = std::max(4, tgt_hub->local_food - loot_food);
                tgt_hub->local_industry = std::max(2, tgt_hub->local_industry - loot_ind);
                if (atk_country >= 0 && static_cast<std::size_t>(atk_country) < countries_.size()) {
                    countries_[static_cast<std::size_t>(atk_country)].food += loot_food;
                    countries_[static_cast<std::size_t>(atk_country)].industry += loot_ind;
                }
                notice_ = "攻克并接管「" + tgt_hub->name_zh + "」兵站，缴获粮秣 +" + std::to_string(loot_food) +
                          " / 军工 +" + std::to_string(loot_ind);
            } else if (summary.assault_triggered) {
                notice_ = surviving_atk->name_zh + " 骑兵连击触发！保留突击行动力";
            }
        }
    } else if (GlobalCorps *surviving_atk = find_corps_mut(corps_id)) {
        if (assault_eligible) {
            surviving_atk->assault_used = true;
            surviving_atk->ap_remaining = std::max(1, surviving_atk->ap_remaining);
            summary.assault_triggered = true;
            notice_ = surviving_atk->name_zh + " 骑兵连击触发！";
        } else {
            surviving_atk->ap_remaining = 0;
        }
    }

    recompute_visibility();
    update_selection_overlays();
    publish_snapshot();
    return summary;
}

void GlobalWorld::apply_occupation_tile(std::int32_t tile_id, std::int32_t occupier_country) {
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= tiles_.size()) {
        return;
    }
    auto &tile = tiles_[static_cast<std::size_t>(tile_id)];
    if (!tile.is_land() || tile.controller_country == occupier_country) {
        return;
    }
    // IMPORTANT: Never overwrite sovereign_country on simple war occupation!
    tile.controller_country = static_cast<std::int16_t>(occupier_country);
    if (tile.province_id >= 0 && static_cast<std::size_t>(tile.province_id) < provinces_.size()) {
        auto &prov = provinces_[static_cast<std::size_t>(tile.province_id)];
        if (prov.sovereign_country != occupier_country) {
            prov.unrest = std::min(100, prov.unrest + 8);
        } else {
            prov.unrest = std::max(0, prov.unrest - 10);
        }
    }
    // Occupying a hub claims nearby unfortified surrounding hexes inside same province cleanly
    if (find_hub_at_tile(tile_id) != nullptr) {
        for (const std::int32_t nb : grid_.neighbors(tile_id)) {
            auto &nt = tiles_[static_cast<std::size_t>(nb)];
            if (nt.is_land() && nt.province_id == tile.province_id && nt.corps_id == 0 &&
                find_hub_at_tile(nb) == nullptr && are_at_war(occupier_country, nt.controller_country)) {
                nt.controller_country = static_cast<std::int16_t>(occupier_country);
            }
        }
    }
}

} // namespace ew4::global
