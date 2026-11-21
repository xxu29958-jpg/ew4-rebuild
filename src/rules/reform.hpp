#pragma once
#include <array>
#include <cstdint>

namespace ew4::rules {
enum class ReformTrack : std::uint8_t {
    army_org = 0,
    ordnance_fort = 1,
    navy_transport = 2,
    admin_mob = 3,
};

inline constexpr std::array reform_tracks{ReformTrack::army_org, ReformTrack::ordnance_fort,
    ReformTrack::navy_transport, ReformTrack::admin_mob};
inline constexpr int maximum_reform_level = 3;
struct ReformCost { int money; int industry; };
constexpr ReformCost reform_cost(int next_level) { return {75*next_level,25*next_level}; }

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

} // namespace ew4::rules
