#pragma once

#include "global/global_v05_types.hpp"
#include "rules/battle_mode.hpp"
#include "rules/battle_random.hpp"
#include "rules/hex_grid.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ew4::global {

enum class GlobalTerrain : std::uint8_t {
    plain = 0,
    sea = 1,
    mountain = 2,
    forest = 3,
    hills = 4,
    desert = 5,
    boreal = 6,
};

enum class HubKind : std::uint8_t {
    city = 0,
    factory = 1,
    fortress = 2,
    port = 3,
    farm = 4,
    trade_post = 5,
    stable = 6,
};

enum class TreatyKind : std::uint8_t {
    alliance = 0,
    truce = 1,
    trade = 2,
    subsidy = 3,
    access = 4,
    vassal = 5,
    embargo = 6,
    protectorate = 7,
};

enum class CorpsOrderKind : std::uint8_t {
    idle = 0,
    march = 1,
    defend = 2,
    blockade = 3,
    escort = 4,
    assemble = 5,
};

namespace CorpsRoe {
inline constexpr std::uint32_t stop_on_major_enemy = 1u << 0;
inline constexpr std::uint32_t auto_clear_low_risk = 1u << 1;
inline constexpr std::uint32_t seek_supply_first = 1u << 2;
inline constexpr std::uint32_t avoid_attrition = 1u << 3;
inline constexpr std::uint32_t default_mask = stop_on_major_enemy | auto_clear_low_risk | seek_supply_first;
} // namespace CorpsRoe

enum class GovernorFocus : std::uint8_t {
    balanced = 0,
    economy = 1,
    defense = 2,
    supply = 3,
};

struct GlobalCountry {
    std::int32_t id = -1;
    std::string tag;
    std::string name_zh;
    std::string name_en;
    std::array<std::uint8_t, 4> fill_rgba{};
    std::array<std::uint8_t, 3> border_rgb{};
    std::int32_t capital_tile = -1;
    bool ai_controlled = true;
    bool is_major = false;
    std::uint8_t agenda = 0;
    std::int32_t money = 0;
    std::int32_t industry = 0;
    std::int32_t food = 0;
    std::array<std::uint8_t, 4> tech{}; // [infantry, artillery, navy, diplomacy]
    std::array<std::uint8_t, 4> reforms{}; // V0.5: [army_org, ordnance_fort, navy_transport, admin_mob] (0..3)
    ControlSubjectKind control_kind = ControlSubjectKind::direct;
    std::int32_t suzerain_country = -1;
    std::int32_t threat_score = 0;
    std::int32_t war_exhaustion = 0;
    std::int32_t governor_budget_money = 120;
    std::int32_t governor_budget_industry = 45;
    bool eliminated = false;
};

struct GlobalProvince {
    std::int32_t id = -1;
    std::string name_zh;
    std::string name_en;
    std::string region;
    std::int32_t sovereign_country = -1;
    std::int32_t capital_tile = -1;
    std::uint16_t base_manpower = 0;
    bool governor_enabled = false;
    GovernorFocus governor_focus = GovernorFocus::balanced;
    std::int32_t unrest = 0;      // 0..100
    std::int32_t autonomy = 0;    // 0..100
    std::int32_t fort_level = 0;
    // V0.5 Regional Strength & Depot Accounting
    std::int32_t manpower_pool = 4;
    std::int32_t manpower_max = 6;
    std::int32_t mobilization_pressure = 10; // 0..100
    std::int32_t stability = 82;             // 0..100
    std::int32_t wounded_recover_pool = 0;
    std::int32_t food_stock = 36;
    std::int32_t industry_stock = 24;
    std::uint8_t arsenal_level = 1; // 1..3
    std::vector<OrdnanceId> depot_ordnance;
    std::vector<ConsumableId> depot_consumables;
};

struct GlobalHub {
    std::int32_t id = -1;
    std::int32_t tile_id = -1;
    std::int32_t province_id = -1;
    HubKind kind = HubKind::city;
    std::uint8_t level = 1;
    bool has_market = false;
    bool is_capital = false;
    bool is_strategic_pivot = false;
    std::string name_zh;
    std::string name_en;
    std::int32_t hp = 320;
    std::int32_t max_hp = 320;
    std::int32_t garrison_strength = 180;
    bool blockaded = false;
    // V0.5 Local Depot Stocks (physically present & lootable on hub capture)
    std::uint8_t local_arsenal = 1;
    std::int32_t local_food = 20;
    std::int32_t local_industry = 16;
    std::int32_t disputed_held_rounds = 0;
    std::vector<OrdnanceId> local_ordnance;
    std::vector<ConsumableId> local_consumables;
};

struct GlobalStrait {
    std::int32_t id = 0;
    std::int32_t tile_id = -1;
    std::int32_t owner_country = -1;
    std::string name_zh;
    std::string name_en;
};

struct GlobalSeaLane {
    std::vector<std::int32_t> waypoints;
};

struct CorpsUnit {
    std::int32_t army_type = 1;
    std::int32_t grade = 1;
    std::int32_t strength = 160;
    std::int32_t max_strength = 160;
    std::int32_t morale = 1; // +1 high, 0 normal, -1 low
    std::int32_t veteran = 0;
    std::int32_t category = 0; // 0 inf, 1 cav, 2 art, 3 navy
    std::int32_t min_attack = 18;
    std::int32_t max_attack = 28;
    std::int32_t min_range = 1;
    std::int32_t max_range = 1;
    std::int32_t movement = 4;
    std::int32_t cohesion = 85; // 0..100 dual-track alongside HP/strength
    bool has_acted = false;
};

struct GlobalCorps {
    static constexpr std::size_t max_units = 8;

    std::int32_t id = 0;
    std::int32_t country_id = -1;
    std::int32_t tile_id = -1;
    CorpsOrderKind order_kind = CorpsOrderKind::idle;
    std::int32_t commander_id = -1;
    bool is_navy = false;
    std::string name_zh;
    std::string name_en;
    std::string commander_name;
    std::int32_t target_tile = -1;
    std::uint32_t roe_flags = CorpsRoe::default_mask;
    std::int32_t ap_remaining = 4;
    bool assault_used = false;
    bool attack_locked = false;
    std::int32_t supply_status = 100;
    // V0.5 Ordnance, Field Consumables, Supply Buffer & Naval Mission
    std::vector<OrdnanceId> ordnance_slots;
    ConsumableId field_slot = ConsumableId::none;
    std::int32_t field_charges = 0;
    std::int32_t carried_supply = 2;
    std::int32_t max_carried_supply = 2;
    std::int32_t isolated_munition_rounds = 0;
    SupplyStatus supply_state = SupplyStatus::ample;
    NavalMission naval_mission = NavalMission::combat;
    std::vector<std::int32_t> waypoints;
    std::vector<CorpsUnit> units;

    [[nodiscard]] std::int32_t total_strength() const noexcept {
        std::int32_t s = 0;
        for (const auto &u : units) {
            s += u.strength > 0 ? u.strength : 0;
        }
        return s;
    }

    [[nodiscard]] std::int32_t total_max_strength() const noexcept {
        std::int32_t s = 0;
        for (const auto &u : units) {
            s += u.max_strength > 0 ? u.max_strength : 0;
        }
        return s;
    }

    [[nodiscard]] std::int32_t average_cohesion() const noexcept {
        std::int64_t weighted = 0;
        std::int64_t total = 0;
        for (const auto &u : units) {
            if (u.strength > 0) {
                weighted += static_cast<std::int64_t>(u.cohesion) * u.strength;
                total += u.strength;
            }
        }
        return total > 0 ? static_cast<std::int32_t>(weighted / total) : 0;
    }

    [[nodiscard]] std::size_t max_ordnance_slots() const noexcept {
        bool is_guard = units.size() >= 4;
        for (const auto &u : units) {
            if (u.grade >= 2) {
                is_guard = true;
            }
        }
        return is_guard ? 2u : 1u;
    }

    [[nodiscard]] bool has_ordnance(OrdnanceId oid) const noexcept {
        for (OrdnanceId s : ordnance_slots) {
            if (s == oid) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] std::int32_t movement_allowance() const noexcept {
        if (units.empty()) {
            return is_navy ? 6 : 4;
        }
        std::int32_t min_move = is_navy ? 8 : 6;
        for (const auto &u : units) {
            if (u.strength > 0 && u.movement > 0 && u.movement < min_move) {
                min_move = u.movement;
            }
        }
        if (has_ordnance(OrdnanceId::gribeauval_carriage)) {
            min_move += 1;
        }
        if (has_ordnance(OrdnanceId::siege_mortar) && supply_state == SupplyStatus::cutoff) {
            min_move = min_move > 2 ? min_move - 1 : min_move;
        }
        return min_move;
    }
};

struct GlobalTile {
    std::uint8_t terrain_id = 0;
    std::uint8_t elevation_q = 0;
    std::uint8_t flags = 0x80; // bit0=coast,bit1=river,bit2=sealane,bit3=road,bit4=strait,bit5=cap,bit6=pivot,bit7=active
    std::uint8_t strait_id = 0;
    std::int16_t province_id = -1;
    std::int16_t sovereign_country = -1;
    std::int16_t controller_country = -1;
    std::uint8_t continent_id = 0;
    std::uint8_t climate_zone = 0;
    std::int16_t area_index = -1;
    std::uint16_t road_cost = 0;
    std::int32_t corps_id = 0;
    std::uint8_t abatis_ttl = 0;
    std::int16_t abatis_owner = -1;

    [[nodiscard]] bool is_land() const noexcept { return terrain_id != static_cast<std::uint8_t>(GlobalTerrain::sea); }
    [[nodiscard]] bool is_coastal() const noexcept { return (flags & 0x01u) != 0u; }
    [[nodiscard]] bool has_river() const noexcept { return (flags & 0x02u) != 0u; }
    [[nodiscard]] bool on_sea_lane() const noexcept { return (flags & 0x04u) != 0u; }
    [[nodiscard]] bool has_road() const noexcept { return (flags & 0x08u) != 0u; }
    [[nodiscard]] bool is_strait() const noexcept { return (flags & 0x10u) != 0u; }
    [[nodiscard]] bool is_active() const noexcept { return (flags & 0x80u) != 0u; }
};

struct RelationState {
    std::int32_t affinity = 0;   // -100..+100
    std::int32_t trust = 0;      // -100..+100
    std::int32_t war_memory = 0; // 0..100
    std::int32_t trade_volume = 0;
};

struct GlobalWar {
    std::int32_t id = 0;
    std::string name_zh;
    std::string name_en;
    std::vector<std::int32_t> attackers;
    std::vector<std::int32_t> defenders;
    std::int32_t battle_warscore = 0; // signed (+ favor attackers, - favor defenders)
    std::int32_t started_round = 1;
};

struct GlobalTreaty {
    std::int32_t id = 0;
    TreatyKind kind = TreatyKind::truce;
    std::int32_t country_a = -1;
    std::int32_t country_b = -1;
    std::int32_t expiry_round = 0;
    std::int32_t gold_per_turn = 0;
};

struct OverseasDeployment {
    std::int32_t id = 0;
    std::int32_t country_id = -1;
    std::int32_t hub_id = -1;
    std::int32_t army_type = 1;
    std::int32_t eta_rounds = 1;
};

struct PeaceOffer {
    std::int32_t war_id = 0;
    std::int32_t proposer_country = -1;
    std::int32_t recipient_country = -1;
    std::vector<std::int32_t> ceded_provinces;
    std::int32_t reparations_gold = 0;
    std::int32_t gold_per_turn = 0;
    std::int32_t duration_rounds = 12;
    bool force_access = false;
    bool propose_protectorate = false;
    std::int32_t protectorate_tribute_pct = 15;
};

struct PeaceClauseCost {
    std::string label_zh;
    std::string label_en;
    std::int32_t province_id = -1;
    std::int32_t cost = 0;
    bool valid = true;
    std::string reject_reason;
};

struct PeaceOfferBreakdown {
    bool valid = false;
    bool accepted = false;
    std::int32_t warscore_available = 0;
    std::int32_t total_cost = 0;
    std::int32_t threat_generated = 0;
    std::int32_t ai_acceptance_margin = 0;
    std::vector<PeaceClauseCost> clauses;
    WarPillarBreakdown pillars;
    std::string summary_reason;
};

struct ActionResult {
    bool ok = false;
    std::string code;
    std::string message;
    std::int32_t value = 0;
};

struct GovernorStepReport {
    bool executed = false;
    std::int32_t money_spent = 0;
    std::int32_t industry_spent = 0;
    std::string action_taken;
    std::string stop_reason;
};

struct GlobalRenderSnapshot {
    std::uint64_t version = 0;
    ew4::rules::BattleMode mode = ew4::rules::BattleMode::global_conquest;
    std::int32_t width = 0;
    std::int32_t height = 0;
    bool wrap_east_west = true;
    std::int32_t year = 1805;
    std::int32_t quarter = 3;
    std::int32_t round = 1;
    std::int32_t player_country = 0;
    std::int32_t active_country = 0;
    std::int32_t selected_tile = -1;
    std::int32_t selected_corps_id = 0;
    std::int32_t pending_prompt_kind = 0; // 0=none, 1=corps_blocked, 2=treaty_proposal

    // Packed GL_RG8UI texture payload: tile_country_rg[i*2+0] = uint8(sovereign+1), tile_country_rg[i*2+1] = uint8(controller+1)
    std::vector<std::uint8_t> tile_country_rg;
    // Packed tile tactical flags for shader overlays (rivers, straits, snow/season, etc.)
    std::vector<std::uint8_t> tile_state_u8;

    std::vector<GlobalCountry> countries;
    std::vector<GlobalProvince> provinces;
    std::vector<GlobalHub> hubs;
    std::vector<GlobalStrait> straits;
    std::vector<GlobalCorps> corps;
    std::vector<GlobalSeaLane> sea_lanes;
    std::vector<GlobalWar> wars;
    std::vector<GlobalTreaty> treaties;
    std::vector<std::int32_t> reachable_tiles;
    std::vector<std::int32_t> attackable_tiles;
    std::vector<std::int32_t> active_march_path;
    // V0.5 Rich Strategy, Logistics, Equipment & Endgame State (lock-free copy for HUD & Overlay)
    std::vector<std::uint8_t> player_visibility;
    std::vector<std::int32_t> abatis_tiles;
    std::vector<CommanderState> commanders;
    std::vector<RecruitmentOrder> recruitment_orders;
    std::vector<OrdnanceOrder> ordnance_orders;
    std::vector<TransportCorridor> corridors;
    std::vector<ProtectorateContract> protectorates;
    EndgameProgress endgame;
    TheaterAssessment active_theater;
    std::string notice;
};

} // namespace ew4::global
