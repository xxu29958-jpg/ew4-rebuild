#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ew4::global {

enum class RegaliaId : std::uint8_t {
    none = 0,
    royal_flintlock = 1,
    damascus_sabre = 2,
    arabian_charger = 3,
    imperial_eagle = 4,
    brass_spyglass = 5,
    field_manual = 6,
};

enum class RegaliaSlotKind : std::uint8_t {
    weapon = 0,
    mount_or_standard = 1,
    staff_or_manual = 2,
};

enum class OrdnanceId : std::uint8_t {
    none = 0,
    gribeauval_carriage = 1,
    siege_mortar = 2,
    pontoon_wagon = 3,
    rifled_carbine = 4,
    heavy_cuirass = 5,
    copper_sheathing = 6,
    congreve_rocket = 7,
};

enum class ConsumableId : std::uint8_t {
    none = 0,
    hardtack_pack = 1,
    spare_ammunition = 2,
    sapper_petard = 3,
    field_ambulance = 4,
    abatis_timber = 5,
};

enum class OrdnanceDomain : std::uint8_t {
    any_land = 0,
    infantry = 1,
    cavalry = 2,
    artillery = 3,
    navy = 4,
};

enum class ReformTrack : std::uint8_t {
    army_org = 0,
    ordnance_fort = 1,
    navy_transport = 2,
    admin_mob = 3,
};

enum class NavalMission : std::uint8_t {
    combat = 0,
    escort = 1,
    transport = 2,
    blockade = 3,
    raid = 4,
};

enum class SupplyStatus : std::uint8_t {
    ample = 0,
    strained = 1,
    cutoff = 2,
};

enum class ControlSubjectKind : std::uint8_t {
    direct = 0,
    protectorate = 1,
    tributary = 2,
};

enum class ConvoySlotTask : std::uint8_t {
    idle = 0,
    supply = 1,
    reinforce = 2,
    ordnance = 3,
};

enum class EndgameState : std::uint8_t {
    ongoing = 0,
    hegemony_countdown = 1,
    hegemony_achieved = 2,
    full_unification = 3,
};

struct RegaliaSpec {
    RegaliaId id = RegaliaId::none;
    RegaliaSlotKind slot = RegaliaSlotKind::weapon;
    std::int32_t atlas_index = -1;
    std::int32_t ew4_item_id = -1;
    std::int32_t cost_money = 0;
    std::int32_t cost_industry = 0;
    bool lootable = false;
    const char* name_zh = "";
    const char* effect_zh = "";
};

struct OrdnanceSpec {
    OrdnanceId id = OrdnanceId::none;
    OrdnanceDomain domain = OrdnanceDomain::any_land;
    std::int32_t atlas_index = -1;
    std::int32_t ew4_item_id = -1;
    std::int32_t required_arsenal = 1;
    std::int32_t required_reform_lvl = 0;
    std::int32_t cost_money = 0;
    std::int32_t cost_industry = 0;
    std::int32_t build_rounds = 1;
    std::int32_t extra_food_draw = 0;
    const char* name_zh = "";
    const char* effect_zh = "";
};

struct ConsumableSpec {
    ConsumableId id = ConsumableId::none;
    std::int32_t atlas_index = -1;
    std::int32_t ew4_item_id = -1;
    std::int32_t cost_money = 0;
    std::int32_t cost_food = 0;
    std::int32_t cost_industry = 0;
    std::int32_t default_charges = 1;
    bool is_active_tactical = false;
    const char* name_zh = "";
    const char* effect_zh = "";
};

[[nodiscard]] inline const RegaliaSpec& regalia_spec(RegaliaId id) {
    static constexpr std::array<RegaliaSpec, 7> kSpecs{{
        {RegaliaId::none, RegaliaSlotKind::weapon, -1, -1, 0, 0, false, "无宝物", ""},
        {RegaliaId::royal_flintlock, RegaliaSlotKind::weapon, 0, 20, 28, 8, false, "弗格森步枪", "齐射与近战 +12% / 反击 +6%"},
        {RegaliaId::damascus_sabre, RegaliaSlotKind::weapon, 1, 29, 34, 10, true, "骑兵马刀", "突击 +12%，侧翼杀伤夺士气（战败可缴获）"},
        {RegaliaId::arabian_charger, RegaliaSlotKind::mount_or_standard, 2, 0, 30, 4, false, "战马", "部队行动力 +1（受地形与补给约束）"},
        {RegaliaId::imperial_eagle, RegaliaSlotKind::mount_or_standard, 3, 46, 36, 10, true, "鹰旗", "本队与邻格友军被夹击掉士气减半（可缴获）"},
        {RegaliaId::brass_spyglass, RegaliaSlotKind::staff_or_manual, 4, 3, 24, 8, false, "孙子兵法", "迷雾视野 +1 格、反伏击且炮击散布收敛"},
        {RegaliaId::field_manual, RegaliaSlotKind::staff_or_manual, 5, 6, 26, 4, false, "拿破仑法典", "战地火线补员凝聚度稀释减半"},
    }};
    const std::size_t idx = static_cast<std::size_t>(id);
    return kSpecs[idx < kSpecs.size() ? idx : 0];
}

[[nodiscard]] inline const OrdnanceSpec& ordnance_spec(OrdnanceId id) {
    static constexpr std::array<OrdnanceSpec, 8> kSpecs{{
        {OrdnanceId::none, OrdnanceDomain::any_land, -1, -1, 0, 0, 0, 0, 0, 0, "无战备装备", ""},
        {OrdnanceId::gribeauval_carriage, OrdnanceDomain::artillery, 6, 32, 2, 0, 22, 14, 1, 0, "骑炮牵引", "野战炮伤 +14%，机动 +1"},
        {OrdnanceId::siege_mortar, OrdnanceDomain::artillery, 7, 36, 3, 0, 34, 24, 2, 2, "强力火药", "对城塞与鹿砦破防 +45%，需额外粮耗"},
        {OrdnanceId::pontoon_wagon, OrdnanceDomain::infantry, 8, 16, 2, 0, 20, 12, 1, 0, "高筒行军靴", "本队及邻格免除渡河与山地行军惩戒"},
        {OrdnanceId::rifled_carbine, OrdnanceDomain::infantry, 9, 28, 3, 0, 26, 18, 2, 0, "骑兵手枪组", "林地/山地/城镇交火 +18%，隐蔽与防护提升"},
        {OrdnanceId::heavy_cuirass, OrdnanceDomain::cavalry, 10, 26, 2, 0, 24, 16, 1, 1, "镀金胸甲", "正面冲击防御 +18%，冲锋 +12%"},
        {OrdnanceId::copper_sheathing, OrdnanceDomain::navy, 11, 42, 3, 0, 30, 20, 2, 0, "舰船推进器", "远洋损耗免疫，封锁耐力 +2 轮"},
        {OrdnanceId::congreve_rocket, OrdnanceDomain::artillery, 12, 37, 2, 2, 32, 22, 2, 1, "混合火药火箭", "命中造成格内及邻敌士气震荡（需军械改革Lv2）"},
    }};
    const std::size_t idx = static_cast<std::size_t>(id);
    return kSpecs[idx < kSpecs.size() ? idx : 0];
}

[[nodiscard]] inline const ConsumableSpec& consumable_spec(ConsumableId id) {
    static constexpr std::array<ConsumableSpec, 6> kSpecs{{
        {ConsumableId::none, -1, -1, 0, 0, 0, 0, false, "无战术卡牌", ""},
        {ConsumableId::hardtack_pack, 13, 10, 10, 6, 0, 1, false, "野战军营补给", "携带自持给养上限 2→4 轮（受断粮缓冲）"},
        {ConsumableId::spare_ammunition, 14, 11, 12, 0, 8, 2, false, "美酒鼓舞包", "断供时维持满额火力与士气（至多2轮）"},
        {ConsumableId::sapper_petard, 15, 36, 18, 0, 12, 1, true, "火药爆破卡", "主动爆破邻格要塞/城墙或鹿砦，大幅削弱城防"},
        {ConsumableId::field_ambulance, 16, 15, 14, 0, 6, 2, false, "急救箱", "40%战损轻伤员回流至最近己方行省伤兵池"},
        {ConsumableId::abatis_timber, 17, 45, 10, 0, 5, 1, true, "混凝土工事卡", "主动在当前/邻格修建3轮野战堡垒，阻滞敌骑并加防"},
    }};
    const std::size_t idx = static_cast<std::size_t>(id);
    return kSpecs[idx < kSpecs.size() ? idx : 0];
}

[[nodiscard]] inline const char* reform_track_name_zh(ReformTrack t) {
    static constexpr std::array<const char*, 4> kNames{
        "陆军组织改革",
        "军械与筑城改革",
        "海军与远洋运输改革",
        "行政与战时动员改革",
    };
    const std::size_t idx = static_cast<std::size_t>(t);
    return idx < kNames.size() ? kNames[idx] : "";
}

[[nodiscard]] inline const char* naval_mission_name_zh(NavalMission m) {
    static constexpr std::array<const char*, 5> kNames{"制海作战", "航线护航", "跨海运输", "港口封锁", "海上截商"};
    const std::size_t idx = static_cast<std::size_t>(m);
    return idx < kNames.size() ? kNames[idx] : "";
}

[[nodiscard]] inline const char* supply_status_name_zh(SupplyStatus s) {
    static constexpr std::array<const char*, 3> kNames{"补给充足", "通道紧张", "孤立断供"};
    const std::size_t idx = static_cast<std::size_t>(s);
    return idx < kNames.size() ? kNames[idx] : "";
}

[[nodiscard]] inline const char* convoy_task_name_zh(ConvoySlotTask t) {
    static constexpr std::array<const char*, 4> kNames{"待命空闲", "前运军需粮弹", "战略调兵增援", "前运制式军械"};
    const std::size_t idx = static_cast<std::size_t>(t);
    return idx < kNames.size() ? kNames[idx] : "";
}

struct CommanderState {
    std::int32_t commander_id = 0;
    std::int32_t country_id = 0;
    std::string name_zh;
    std::array<RegaliaId, 3> regalia{RegaliaId::none, RegaliaId::none, RegaliaId::none};
    RegaliaId transit_regalia = RegaliaId::none;
    std::int32_t transit_target_commander_id = 0;
    std::int32_t transit_eta_rounds = 0;
};

struct RecruitmentOrder {
    std::int32_t id = 0;
    std::int32_t country_id = 0;
    std::int32_t province_id = 0;
    std::int32_t hub_id = 0;
    std::int32_t unit_type = 0;
    std::int32_t remaining_rounds = 1;
    std::int32_t manpower_committed = 1;
    bool paused_by_blockade = false;
    std::string blocked_reason;
};

struct OrdnanceOrder {
    std::int32_t id = 0;
    std::int32_t country_id = 0;
    std::int32_t province_id = 0;
    std::int32_t hub_id = 0;
    bool is_consumable = false;
    std::uint8_t item_id = 0;
    std::int32_t quantity = 1;
    std::int32_t remaining_rounds = 1;
    bool paused_by_blockade = false;
    std::string blocked_reason;
};

struct ConvoySlotAssignment {
    ConvoySlotTask task = ConvoySlotTask::idle;
    std::int32_t target_hub_id = 0;
    bool is_consumable = false;
    std::uint8_t item_id = 0;
    std::int32_t transit_eta_rounds = 0;
    std::int32_t payload_food = 0;
    std::int32_t payload_industry = 0;
    std::int32_t payload_manpower = 0;
    bool in_transit = false;
    std::int32_t interception_risk_pct = 0;
};

struct TransportCorridor {
    std::int32_t id = 0;
    std::string name_zh;
    std::int32_t owner_country_id = 0;
    std::int32_t from_hub_id = 0;
    std::int32_t to_hub_id = 0;
    std::int32_t sea_lane_id = 0;
    std::int32_t capacity_slots = 4;
    std::vector<ConvoySlotAssignment> slots;
};

struct ProtectorateContract {
    std::int32_t treaty_id = 0;
    std::int32_t suzerain_country_id = 0;
    std::int32_t subject_country_id = 0;
    std::int32_t tribute_pct = 15;
    bool military_access = true;
    bool port_access = true;
    bool mutual_defense = true;
};

struct WarPillarBreakdown {
    std::int32_t war_id = 0;
    std::int32_t p1_disputed_objectives = 0;
    std::int32_t p1_held_rounds = 0;
    std::int32_t p2_proposer_field_power = 0;
    std::int32_t p2_target_field_power = 0;
    std::int32_t p3_proposer_logistics_power = 0;
    std::int32_t p3_target_logistics_power = 0;
    std::int32_t p4_third_party_intervention_risk = 0;
    bool target_pillars_intact = false;
    std::string summary_zh;
};

struct TheaterAssessment {
    std::int32_t province_id = 0;
    std::string province_name;
    std::int32_t friendly_frontline_corps = 0;
    std::int32_t friendly_in_transit_batches = 0;
    std::int32_t ready_ordnance_count = 0;
    std::int32_t ready_consumable_count = 0;
    std::int32_t scouted_enemy_corps = 0;
    std::int32_t hidden_fog_tiles = 0;
    std::int32_t used_convoy_slots = 0;
    std::int32_t max_convoy_slots = 0;
    std::int32_t next_eta_rounds = 0;
    SupplyStatus supply_status = SupplyStatus::ample;
    std::string bottleneck_zh;
};

struct EndgameProgress {
    EndgameState state = EndgameState::ongoing;
    std::int32_t consecutive_hegemony_rounds = 0;
    std::int32_t required_rounds = 3;
    std::int32_t controlled_or_bound_countries = 0;
    std::int32_t total_active_countries = 0;
    std::string summary_zh;
};

}  // namespace ew4::global
