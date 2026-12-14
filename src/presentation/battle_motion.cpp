#include "presentation/battle_motion.hpp"
#include "algorithms/motion.hpp"
#include <algorithm>
#include <cmath>

namespace ew4::presentation {
Point map_center(int tile, int columns) {
    const int row = tile / columns;
    return {float((tile % columns)*64 - ((row%2 == 0) ? 32 : 0)),float((row-1)*54)};
}

std::vector<MotionSample> movement_track(std::span<const PathTile> path, int hull) {
    if (path.empty()) return {};
    // Larger hulls start a wider arc earlier and take longer to settle; land marches round sharp hex vertices gently.
    const int hull_class=hull>=14 && hull<=17 ? hull-14 : 2;
    const float bend=hull<0 ? .18f : .22f+.06f*hull_class;
    const algorithms::Smoothing smoothing{bend, 7.f-hull_class, .35f, 6.f, .58f, .42f-.06f*hull_class, .35f, 4.f};
    std::vector<MotionSample> result;
    const int count = static_cast<int>(path.size());
    result.reserve((count-1)*path_substeps+1);
    const auto style = [&](int i) {
        const auto& a = path[i-1];
        const auto& b = path[i];
        const auto& c = path[i+1];
        const bool dock = a.port_berth || b.port_berth || c.port_berth;
        const bool water = hull >= 0 && !dock && a.open_water && b.open_water && c.open_water;
        const bool land = hull < 0 && !dock && b.pass_side == 0 && !a.open_water && !b.open_water && !c.open_water;
        return algorithms::Corner{water || land, water, b.pass_side};
    };
    algorithms::route_samples(count, path_substeps, smoothing, [&](int i) { return path[i].center; }, style,
        [&](int i) { return path[i].port_berth || path[i+1].port_berth; },
        [&](Point at, float roll) { result.push_back({at, roll}); });
    return result;
}

ShotMotion shot_track(Point from, Point to, bool hit, ShotKind kind) {
    // Screen-space animation anchored at the muzzle and the settled target.
    const float side = to.x >= from.x ? 1.f : -1.f;
    from.x += side*8; from.y -= 14;
    to.y -= hit ? 10.f : 3.f;
    if (!hit) to.x += side*17;
    const float span = std::hypot(to.x-from.x,to.y-from.y);
    float height = 16.f;
    int flight = 300;
    float recoil = 1.0f;
    if (kind == ShotKind::broadside) {
        height = std::clamp(span*.15f, 7.f, 30.f);
        flight = static_cast<int>(std::clamp(190.f + span*1.10f, 220.f, 480.f));
        recoil = 0.85f;
    } else if (kind == ShotKind::fort) {
        height = std::clamp(span*.22f, 9.f, 38.f);
        flight = static_cast<int>(std::clamp(210.f + span*1.20f, 240.f, 520.f));
        recoil = 0.25f;
    } else {
        height = std::clamp(span*.30f, 10.f, 48.f);
        flight = static_cast<int>(std::clamp(220.f + span*1.30f, 250.f, 560.f));
        recoil = 1.0f;
    }
    ShotMotion shot{{}, flight, recoil};
    constexpr int frames = 16;
    algorithms::arc_samples(from, to, frames, height, [&](Point p) { shot.samples.push_back({p, 0}); });
    return shot;
}

ShotMotion shot_track(Point from, Point to, bool hit, bool broadside) {
    return shot_track(from, to, hit, broadside ? ShotKind::broadside : ShotKind::artillery);
}
} // namespace ew4::presentation
