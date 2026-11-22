#pragma once
#include <array>
#include <cstdint>

namespace ew4::rules {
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

enum class OrdnanceDomain : std::uint8_t {
    any_land = 0,
    infantry = 1,
    cavalry = 2,
    artillery = 3,
    navy = 4,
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

[[nodiscard]] inline const OrdnanceSpec& ordnance_spec(OrdnanceId id) {
    static constexpr std::array<OrdnanceSpec, 8> kSpecs{{
        {OrdnanceId::none, OrdnanceDomain::any_land, -1, -1, 0, 0, 0, 0, 0, 0, "无战备装备", ""},
        {OrdnanceId::gribeauval_carriage, OrdnanceDomain::artillery, 6, 32, 2, 0, 22, 14, 1, 0, "骑炮牵引", "野战炮伤 +14%，机动 +1"},
        {OrdnanceId::siege_mortar, OrdnanceDomain::artillery, 7, 36, 3, 0, 34, 24, 2, 2, "强力火药", "对城塞与鹿砦破防 +45%，需额外粮耗"},
        {OrdnanceId::pontoon_wagon, OrdnanceDomain::infantry, 8, 16, 2, 0, 20, 12, 1, 0, "舟桥辎重车", "本队及在其邻格渡河的本国陆军可在同一次行军中越过河岸"},
        {OrdnanceId::rifled_carbine, OrdnanceDomain::infantry, 9, 28, 3, 0, 26, 18, 2, 0, "骑兵手枪组", "林地/山地/城镇交火 +18%，隐蔽与防护提升"},
        {OrdnanceId::heavy_cuirass, OrdnanceDomain::cavalry, 10, 26, 2, 0, 24, 16, 1, 1, "镀金胸甲", "正面冲击防御 +18%，冲锋 +12%"},
        {OrdnanceId::copper_sheathing, OrdnanceDomain::navy, 11, 42, 3, 0, 30, 20, 2, 0, "船底铜皮", "远洋损耗免疫，封锁耐力 +2 轮"},
        {OrdnanceId::congreve_rocket, OrdnanceDomain::artillery, 12, 37, 2, 2, 32, 22, 2, 1, "混合火药火箭", "命中造成格内及邻敌士气震荡（需军械改革Lv2）"},
    }};
    const std::size_t idx = static_cast<std::size_t>(id);
    return kSpecs[idx < kSpecs.size() ? idx : 0];
}

} // namespace ew4::rules
