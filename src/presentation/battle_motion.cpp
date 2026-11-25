#include "presentation/battle_motion.hpp"
#include <algorithm>
#include <cmath>

namespace ew4::presentation {
namespace {
Point blend(Point a, Point b, float f) {
    return {std::lerp(a.x,b.x,f),std::lerp(a.y,b.y,f)};
}
}
Point map_center(int tile, int columns) {
    const int row = tile / columns;
    return {float((tile % columns)*64 - ((row%2 == 0) ? 32 : 0)),float((row-1)*54)};
}

std::vector<MotionSample> movement_track(std::span<const PathTile> path, int hull) {
    if (path.empty()) return {};
    // Larger hulls start a wider arc earlier and take longer to settle; land marches round sharp hex vertices gently.
    const int hull_class=hull>=14 && hull<=17 ? hull-14 : 2;
    const float bend=hull<0 ? .18f : .22f+.06f*hull_class;
    float heel=0,velocity=0;
    std::vector<MotionSample> result;
    const int last = static_cast<int>(path.size())-1;
    result.reserve(last*path_substeps+1);
    for (int tick=0; tick<last*path_substeps; ++tick) {
        const int step = tick/path_substeps;
        const float fraction = float(tick%path_substeps)/path_substeps;
        MotionSample sample{blend(path[step].center,path[step+1].center,fraction),0};
        const int corner = fraction<.5f ? step : step+1;
        const float relative = fraction + float(step-corner);
        const bool near_port = corner > 0 && corner < last &&
            (path[corner-1].port_berth || path[corner].port_berth || path[corner+1].port_berth);
        const bool smooth_water = hull >= 0 && corner > 0 && corner < last && !near_port &&
            path[corner-1].open_water && path[corner].open_water && path[corner+1].open_water;
        const bool smooth_land = hull < 0 && corner > 0 && corner < last && !near_port && path[corner].pass_side == 0 &&
            !path[corner-1].open_water && !path[corner].open_water && !path[corner+1].open_water;
        if ((smooth_water || smooth_land) && std::abs(relative)<bend) {
            // Both cut points are less than half an edge from the center.
            // Their quadratic lies entirely inside the convex visited hex.
            const Point c = path[corner].center;
            const Point a = blend(c,path[corner-1].center,bend);
            const Point b = blend(c,path[corner+1].center,bend);
            const float phase = .5f + relative/(2*bend);
            sample.at = blend(blend(a,c,phase),blend(c,b,phase),phase);
            if (smooth_water) {
                const float cross = (c.x-a.x)*(b.y-c.y)-(c.y-a.y)*(b.x-c.x);
                const float length = std::hypot(c.x-a.x,c.y-a.y)*std::hypot(b.x-c.x,b.y-c.y);
                if (length>0) sample.roll = (7.f-hull_class)*cross/length*std::sin(3.14159265f*phase);
            }
        }
        if (corner>0 && corner<last && path[corner].pass_side!=0 && std::abs(relative)<.35f) {
            const auto a = path[corner-1].center;
            const auto b = path[corner+1].center;
            const float length=std::hypot(b.x-a.x,b.y-a.y);
            const float fade=1-std::abs(relative)/.35f;
            if (length>0) {
                const float shift=6*fade*fade*(3-2*fade)*path[corner].pass_side;
                sample.at.x-=(b.y-a.y)/length*shift;
                sample.at.y+=(b.x-a.x)/length*shift;
            }
        }
        const bool step_berth = path[step].port_berth || path[step+1].port_berth;
        if (step_berth) {
            sample.roll = 0;
            velocity *= .35f;
            heel *= .35f;
        }
        velocity=.58f*velocity+(.42f-.06f*hull_class)*(sample.roll-heel);
        heel+=velocity;
        const float dock_damp = step_berth ? 0.f : 1.f;
        sample.roll=heel*dock_damp*std::min(1.f,(last*path_substeps-tick)/4.f);
        result.push_back(sample);
    }
    result.push_back({path.back().center,0});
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
    for (int i=0;i<=frames;++i) {
        const float f = float(i)/frames;
        auto p = blend(from,to,f);
        p.y -= 4*height*f*(1-f);
        shot.samples.push_back({p,0});
    }
    return shot;
}

ShotMotion shot_track(Point from, Point to, bool hit, bool broadside) {
    return shot_track(from, to, hit, broadside ? ShotKind::broadside : ShotKind::artillery);
}
} // namespace ew4::presentation
