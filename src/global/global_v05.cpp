#include "global/global_world.hpp"

#include "rules/damage.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace ew4::global {

namespace {

void assign_historical_regalia(CommanderState &cmd, const std::string &country_tag) {
    if (cmd.name_zh.find("拿破仑") != std::string::npos || country_tag == "FRA") {
        cmd.regalia = {RegaliaId::royal_flintlock, RegaliaId::imperial_eagle, RegaliaId::brass_spyglass};
        if (cmd.name_zh.find("达武") != std::string::npos || cmd.name_zh.find("缪拉") != std::string::npos) {
            cmd.regalia = {RegaliaId::damascus_sabre, RegaliaId::arabian_charger, RegaliaId::field_manual};
        }
    } else if (country_tag == "GBR") {
        cmd.regalia = {RegaliaId::royal_flintlock, RegaliaId::imperial_eagle, RegaliaId::brass_spyglass};
        if (cmd.name_zh.find("威灵顿") != std::string::npos) {
            cmd.regalia = {RegaliaId::royal_flintlock, RegaliaId::arabian_charger, RegaliaId::field_manual};
        }
    } else if (country_tag == "AUS" || country_tag == "PRU") {
        cmd.regalia = {RegaliaId::damascus_sabre, RegaliaId::imperial_eagle, RegaliaId::field_manual};
    } else if (country_tag == "RUS") {
        cmd.regalia = {RegaliaId::royal_flintlock, RegaliaId::arabian_charger, RegaliaId::field_manual};
    } else if (country_tag == "OTT" || country_tag == "QNG" || country_tag == "PER") {
        cmd.regalia = {RegaliaId::damascus_sabre, RegaliaId::arabian_charger, RegaliaId::brass_spyglass};
    } else {
        cmd.regalia = {RegaliaId::royal_flintlock, RegaliaId::none, RegaliaId::brass_spyglass};
    }
}

}  // namespace

std::pair<std::int32_t, std::int32_t> GlobalWorld::simulate_unit_exchange_v05(
    const CorpsUnit &attacker, const CorpsUnit &defender, std::int32_t defender_terrain,
    bool attacker_has_commander, bool defender_in_fort, bool counter_allowed,
    const ExchangeModifiers &mods, ew4::rules::BattleRandom &rng) {
    ew4::rules::DamageExchangeInput input{};
    input.attacker.strength = attacker.strength;
    input.attacker.maximum_strength = attacker.max_strength;
    input.attacker.grade = attacker.grade;
    input.attacker.minimum_attack = attacker.min_attack;
    input.attacker.maximum_attack = attacker.max_attack;
    input.attacker.morale = attacker.morale;
    input.attacker.veteran_level = attacker.veteran;
    input.attacker.commander_category_ability =
        attacker_has_commander ? (15 + std::clamp(mods.commander_ability_bonus, 0, 25)) : 0;

    input.defender.strength = defender.strength;
    input.defender.maximum_strength = defender.max_strength;
    input.defender.grade = defender.grade;
    input.defender.minimum_attack = defender.min_attack;
    input.defender.maximum_attack = defender.max_attack;
    input.defender.morale = defender.morale;
    input.defender.veteran_level = defender.veteran;

    // Physical terrain & V0.5 cohesion/ordnance/regalia scaling ONLY (never country treasury!)
    float atk_mult = static_cast<float>(std::clamp(mods.attack_pct, 50, 220)) / 100.0f;
    const float att_cohesion_scale = 0.84f + 0.20f * (static_cast<float>(std::clamp(attacker.cohesion, 0, 100)) / 100.0f);
    atk_mult *= att_cohesion_scale;

    if (attacker.category == 1 && defender.category == 0) {
        atk_mult *= 1.15f;
    } else if (attacker.category == 2 && (defender_in_fort || mods.defender_fortified)) {
        atk_mult *= 1.35f;
    }

    float def_red = static_cast<float>(std::clamp(mods.defense_reduction_pct, 0, 40)) / 100.0f;
    if (defender_terrain == static_cast<std::int32_t>(GlobalTerrain::mountain)) {
        def_red += 0.25f;
    } else if (defender_terrain == static_cast<std::int32_t>(GlobalTerrain::forest) ||
               defender_terrain == static_cast<std::int32_t>(GlobalTerrain::hills)) {
        def_red += 0.14f;
    }
    if (defender_in_fort || mods.defender_fortified) {
        def_red = std::min(0.50f, def_red + 0.18f);
    }

    const float counter_scale = static_cast<float>(std::clamp(mods.counter_pct, 40, 150)) / 100.0f;
    const float def_cohesion_scale = 0.80f + 0.22f * (static_cast<float>(std::clamp(defender.cohesion, 0, 100)) / 100.0f);

    input.counterattack_eligible = counter_allowed;
    input.attack.multiplier = atk_mult;
    input.attack.target_defense_reduction = std::clamp(def_red, 0.0f, 0.65f);
    input.counterattack.multiplier = 0.72f * counter_scale * def_cohesion_scale;
    input.counterattack.target_defense_reduction = attacker_has_commander ? 0.10f : 0.0f;

    const auto res = ew4::rules::calculate_damage(input, rng);
    return {res.damage_to_defender, res.damage_to_attacker};
}

const CommanderState *GlobalWorld::find_commander(std::int32_t commander_id) const noexcept {
    for (const auto &cm : commanders_) {
        if (cm.commander_id == commander_id) {
            return &cm;
        }
    }
    return nullptr;
}

CommanderState *GlobalWorld::find_commander_mut(std::int32_t commander_id) noexcept {
    for (auto &cm : commanders_) {
        if (cm.commander_id == commander_id) {
            return &cm;
        }
    }
    return nullptr;
}

RegaliaId GlobalWorld::find_commander_regalia(std::int32_t commander_id, RegaliaId query) const noexcept {
    const auto *cm = find_commander(commander_id);
    if (!cm) {
        return RegaliaId::none;
    }
    for (const RegaliaId rid : cm->regalia) {
        if (rid == query) {
            return rid;
        }
    }
    return RegaliaId::none;
}

bool GlobalWorld::has_adjacent_friendly_with_ordnance(const GlobalCorps &c, OrdnanceId oid) const noexcept {
    if (c.has_ordnance(oid)) {
        return true;
    }
    if (c.tile_id < 0 || static_cast<std::size_t>(c.tile_id) >= tiles_.size()) {
        return false;
    }
    for (const std::int32_t nb : grid_.neighbors(c.tile_id)) {
        const std::int32_t occ = tiles_[static_cast<std::size_t>(nb)].corps_id;
        if (occ > 0) {
            const auto *ally = find_corps(occ);
            if (ally && (ally->country_id == c.country_id || are_allied(ally->country_id, c.country_id)) &&
                ally->has_ordnance(oid)) {
                return true;
            }
        }
    }
    return false;
}

bool GlobalWorld::find_nearest_friendly_hub(const GlobalCorps &c, GlobalProvince *&out_prov, GlobalHub *&out_hub) {
    out_prov = nullptr;
    out_hub = nullptr;
    std::int32_t best_dist = 99;
    GlobalHub *best_hub = nullptr;
    for (auto &hub : hubs_) {
        if (hub.tile_id < 0 || static_cast<std::size_t>(hub.tile_id) >= tiles_.size()) {
            continue;
        }
        const std::int32_t ctrl = tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country;
        if (ctrl != c.country_id && !are_allied(ctrl, c.country_id)) {
            continue;
        }
        if (hub.blockaded && c.is_navy) {
            continue;
        }
        const std::int32_t d = grid_.distance(c.tile_id, hub.tile_id);
        if (d <= 2 && d < best_dist) {
            best_dist = d;
            best_hub = &hub;
        }
    }
    if (!best_hub) {
        return false;
    }
    out_hub = best_hub;
    if (best_hub->province_id >= 0 && static_cast<std::size_t>(best_hub->province_id) < provinces_.size()) {
        out_prov = &provinces_[static_cast<std::size_t>(best_hub->province_id)];
    }
    return true;
}

bool GlobalWorld::is_corps_at_supplied_hub(const GlobalCorps &c, GlobalProvince *&out_prov, GlobalHub *&out_hub) {
    out_prov = nullptr;
    out_hub = nullptr;
    if (c.supply_state == SupplyStatus::cutoff) {
        return false;
    }
    return find_nearest_friendly_hub(c, out_prov, out_hub);
}

bool GlobalWorld::is_corps_encircled(const GlobalCorps &c) const noexcept {
    if (c.tile_id < 0 || static_cast<std::size_t>(c.tile_id) >= tiles_.size()) {
        return false;
    }
    if (c.supply_state == SupplyStatus::cutoff) {
        return true;
    }
    std::int32_t friendly_open_escapes = 0;
    for (const std::int32_t nb : grid_.neighbors(c.tile_id)) {
        const auto &nt = tiles_[static_cast<std::size_t>(nb)];
        if (c.is_navy ? nt.is_land() : !nt.is_land()) {
            continue;
        }
        if (nt.corps_id == 0 && (nt.controller_country == c.country_id || are_allied(nt.controller_country, c.country_id) ||
                                 has_military_access(c.country_id, nt.controller_country))) {
            ++friendly_open_escapes;
        }
    }
    return friendly_open_escapes <= 1;
}

std::int32_t GlobalWorld::compute_sea_lane_interdiction_pct(std::int32_t owner_country,
                                                            std::int32_t sea_lane_id) const noexcept {
    if (sea_lane_id < 0 || static_cast<std::size_t>(sea_lane_id) >= sea_lanes_.size()) {
        return 0;
    }
    const auto &lane = sea_lanes_[static_cast<std::size_t>(sea_lane_id)];
    std::int32_t hostile_power = 0;
    std::int32_t escort_power = 0;
    for (const auto &c : corps_) {
        if (!c.is_navy || c.total_strength() <= 0) {
            continue;
        }
        bool near_lane = false;
        for (const std::int32_t wp : lane.waypoints) {
            if (grid_.distance(c.tile_id, wp) <= 5) {
                near_lane = true;
                break;
            }
        }
        if (!near_lane) {
            continue;
        }
        if (are_at_war(c.country_id, owner_country)) {
            const std::int32_t mission_mult =
                (c.naval_mission == NavalMission::raid || c.naval_mission == NavalMission::blockade) ? 140 : 100;
            hostile_power += (c.total_strength() * mission_mult) / 100;
        } else if (c.country_id == owner_country || are_allied(c.country_id, owner_country)) {
            const std::int32_t escort_mult =
                (c.naval_mission == NavalMission::escort || c.naval_mission == NavalMission::combat) ? 135 : 90;
            escort_power += (c.total_strength() * escort_mult) / 100;
        }
    }
    if (hostile_power <= 0) {
        return 0;
    }
    const std::int32_t net = std::max(0, hostile_power - escort_power / 2);
    return std::clamp((net * 60) / std::max(120, hostile_power + escort_power), 0, 75);
}

void GlobalWorld::seed_v05_defaults() {
    next_order_id_ = 1;
    commanders_.clear();
    corridors_.clear();
    recruitment_orders_.clear();
    ordnance_orders_.clear();
    protectorates_.clear();
    endgame_ = EndgameProgress{};

    // 1. Seed Province manpower, depots, stability & arsenal levels
    for (auto &p : provinces_) {
        const std::int32_t base = std::max<std::int32_t>(4, static_cast<std::int32_t>(p.base_manpower) / 25);
        p.manpower_max = std::clamp(base, 4, 18);
        p.manpower_pool = p.manpower_max;
        p.mobilization_pressure = 12;
        p.stability = 84;
        p.wounded_recover_pool = 0;
        p.food_stock = 32 + base * 3;
        p.industry_stock = 22 + base * 2;
        p.arsenal_level = 1;
        p.depot_ordnance.clear();
        p.depot_consumables.clear();
    }

    for (auto &hub : hubs_) {
        hub.local_food = 24;
        hub.local_industry = 18;
        hub.disputed_held_rounds = 0;
        hub.local_ordnance.clear();
        hub.local_consumables.clear();
        if (hub.province_id >= 0 && static_cast<std::size_t>(hub.province_id) < provinces_.size()) {
            auto &prov = provinces_[static_cast<std::size_t>(hub.province_id)];
            const std::uint8_t lvl = hub.is_capital
                                         ? 3
                                         : (hub.is_strategic_pivot || hub.kind == HubKind::factory ||
                                            hub.kind == HubKind::stable
                                                ? 2
                                                : 1);
            prov.arsenal_level = std::max(prov.arsenal_level, lvl);
            hub.local_arsenal = lvl;

            if (hub.is_capital) {
                prov.depot_ordnance.push_back(OrdnanceId::gribeauval_carriage);
                prov.depot_ordnance.push_back(OrdnanceId::pontoon_wagon);
                prov.depot_consumables.push_back(ConsumableId::hardtack_pack);
                prov.depot_consumables.push_back(ConsumableId::spare_ammunition);
                hub.local_ordnance.push_back(OrdnanceId::gribeauval_carriage);
                hub.local_consumables.push_back(ConsumableId::sapper_petard);
                hub.local_consumables.push_back(ConsumableId::abatis_timber);
                hub.local_consumables.push_back(ConsumableId::field_ambulance);
            } else if (hub.kind == HubKind::port) {
                hub.local_ordnance.push_back(OrdnanceId::copper_sheathing);
                hub.local_consumables.push_back(ConsumableId::spare_ammunition);
            }
        }
    }

    // 2. Seed Commanders & Regalia + starter corps gear
    std::int32_t next_cmd_id = 100;
    for (auto &c : corps_) {
        c.supply_state = SupplyStatus::ample;
        c.max_carried_supply = 2;
        c.carried_supply = 2;
        c.isolated_munition_rounds = 0;
        c.field_slot = ConsumableId::none;
        c.field_charges = 0;
        for (auto &u : c.units) {
            u.cohesion = 88;
        }
        const std::string tag = (c.country_id >= 0 && static_cast<std::size_t>(c.country_id) < countries_.size())
                                    ? countries_[static_cast<std::size_t>(c.country_id)].tag
                                    : "";
        if (c.commander_id > 0 || !c.commander_name.empty()) {
            if (c.commander_id <= 0) {
                c.commander_id = next_cmd_id++;
            }
            if (find_commander(c.commander_id) == nullptr) {
                CommanderState cm;
                cm.commander_id = c.commander_id;
                cm.country_id = c.country_id;
                cm.name_zh = c.commander_name.empty() ? (c.name_zh + "指挥官") : c.commander_name;
                assign_historical_regalia(cm, tag);
                commanders_.push_back(std::move(cm));
            }
        }
        // Equip elite starting vanguard/navy units cleanly without over-stuffing
        if (c.is_navy && c.units.size() >= 3) {
            c.ordnance_slots = {OrdnanceId::copper_sheathing};
        } else if (!c.is_navy && c.units.size() >= 4) {
            c.ordnance_slots = {OrdnanceId::gribeauval_carriage};
            c.field_slot = ConsumableId::spare_ammunition;
            c.field_charges = 2;
            c.isolated_munition_rounds = 2;
        }
    }

    // 3. Seed country reforms & major TransportCorridors connecting capital -> top forward/port hubs
    for (auto &country : countries_) {
        country.reforms = {country.is_major ? std::uint8_t{1} : std::uint8_t{0},
                           country.is_major ? std::uint8_t{1} : std::uint8_t{0},
                           country.tag == "GBR" || country.tag == "FRA" ? std::uint8_t{1} : std::uint8_t{0},
                           0};
        if (country.eliminated || country.capital_tile < 0) {
            continue;
        }
        const GlobalHub *cap_hub = find_hub_at_tile(country.capital_tile);
        const std::int32_t cap_hub_id = cap_hub ? cap_hub->id : -1;
        std::vector<const GlobalHub *> targets;
        for (const auto &h : hubs_) {
            if (h.tile_id < 0 || static_cast<std::size_t>(h.tile_id) >= tiles_.size()) {
                continue;
            }
            if (tiles_[static_cast<std::size_t>(h.tile_id)].controller_country == country.id && h.id != cap_hub_id) {
                targets.push_back(&h);
            }
        }
        std::sort(targets.begin(), targets.end(), [](const GlobalHub *a, const GlobalHub *b) {
            if (a->is_strategic_pivot != b->is_strategic_pivot) {
                return a->is_strategic_pivot > b->is_strategic_pivot;
            }
            return a->max_hp > b->max_hp;
        });
        const std::size_t max_trunks = country.is_major ? 2u : 1u;
        for (std::size_t idx = 0; idx < std::min(targets.size(), max_trunks); ++idx) {
            TransportCorridor cor;
            cor.id = next_order_id_++;
            cor.owner_country_id = country.id;
            cor.from_hub_id = cap_hub_id >= 0 ? cap_hub_id : targets[idx]->id;
            cor.to_hub_id = targets[idx]->id;
            cor.name_zh = (cap_hub ? cap_hub->name_zh : country.name_zh) + " → " + targets[idx]->name_zh;
            // Match a sea lane if continents differ
            if (!sea_lanes_.empty() && cap_hub != nullptr &&
                tiles_[static_cast<std::size_t>(cap_hub->tile_id)].continent_id !=
                    tiles_[static_cast<std::size_t>(targets[idx]->tile_id)].continent_id) {
                cor.sea_lane_id = 0;
            } else {
                cor.sea_lane_id = -1;
            }
            cor.capacity_slots = 4 + static_cast<std::int32_t>(country.reforms[2]);
            cor.slots.resize(static_cast<std::size_t>(cor.capacity_slots));
            corridors_.push_back(std::move(cor));
        }
    }

    recompute_visibility();
    evaluate_endgame_status();
}

std::int32_t GlobalWorld::commander_arm_bonus(std::int32_t commander_id, std::int32_t category) noexcept {
    // Authentic EW4 Commander specializations (def_commander.xml portrait IDs)
    switch (commander_id) {
    case 1: return category == 2 ? 20 : 6;   // Napoleon (Artillery master)
    case 2: return category == 0 ? 14 : 4;   // Davout (Infantry master)
    case 3: return category == 0 ? 12 : 4;   // Wellesley
    case 4: return category == 3 ? 18 : 2;   // Nelson (Naval master)
    case 5: return category == 0 ? 10 : 4;   // Lannes
    case 6: return category == 3 ? 14 : 2;   // Jervis
    case 7: return category == 0 ? 10 : 6;   // Kutuzov
    case 8: return category == 1 ? 12 : 8;   // Blucher
    case 9: return category == 0 ? 12 : 6;   // Archduke Charles
    case 10: return category == 0 ? 12 : 4;  // Massena
    case 11: return category == 0 ? 10 : 4;  // Suchet
    case 12: return category == 0 ? 10 : 4;  // Washington
    case 14: return category == 2 ? 10 : 6;  // Radetzky
    case 16: return category == 1 ? 14 : 4;  // Lasalle
    case 19: return category == 0 ? 10 : 4;  // Bagration
    case 21: return category == 0 ? 8 : 4;   // Barclay
    case 24: return category == 3 ? 10 : 2;  // Treville
    case 30: return category == 1 ? 16 : 4;  // Murat (Cavalry master)
    case 32: return category == 1 ? 12 : 6;  // Ney
    case 44: return category == 0 ? 8 : 4;   // Beresford
    case 53: return category == 3 ? 10 : 2;  // Gravina
    case 77: return category == 3 ? 8 : 2;   // Villeneuve
    case 101: return category == 1 ? 8 : 4;  // Archduke John
    case 107: return category == 2 ? 8 : 4;  // Deroy
    default: return commander_id > 0 ? 4 : 0;
    }
}


} // namespace ew4::global
