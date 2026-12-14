#pragma once

#include <algorithm>
#include <cmath>

namespace ew4::algorithms {

template <class Point>
Point blend(Point a, Point b, float fraction) {
    return {std::lerp(a.x, b.x, fraction), std::lerp(a.y, b.y, fraction)};
}

struct Corner {
    bool round, bank;
    int side;
};

struct Smoothing {
    float bend, bank_degrees;
    float offset_radius, offset;
    float carry, spring, damping, settle_ticks;
};

// Coordinates use a common unit along both axes. bend and offset_radius
// are fractions of a segment, at most 0.5. Endpoints are never rounded.
template <class Waypoint, class Style, class Damp, class Emit>
void route_samples(int count, int subdivisions, Smoothing s, Waypoint point, Style style,
                   Damp damp, Emit emit) {
    if (count <= 0 || subdivisions <= 0) return;
    float angle = 0, velocity = 0;
    const int last = count - 1;
    const int ticks = last * subdivisions;
    for (int tick = 0; tick < ticks; ++tick) {
        const int step = tick / subdivisions;
        const float f = float(tick % subdivisions) / subdivisions;
        auto at = blend(point(step), point(step + 1), f);
        float roll = 0;
        const int i = f < .5f ? step : step + 1;
        const float relative = f + float(step - i);
        const auto corner = i > 0 && i < last ? style(i) : Corner{};
        if (corner.round && std::abs(relative) < s.bend) {
            const auto c = point(i);
            const auto a = blend(c, point(i - 1), s.bend);
            const auto b = blend(c, point(i + 1), s.bend);
            const float phase = .5f + relative / (2 * s.bend);
            at = blend(blend(a, c, phase), blend(c, b, phase), phase);
            if (corner.bank) {
                const float cross = (c.x - a.x) * (b.y - c.y) - (c.y - a.y) * (b.x - c.x);
                const float length = std::hypot(c.x - a.x, c.y - a.y) * std::hypot(b.x - c.x, b.y - c.y);
                if (length > 0) roll = s.bank_degrees * cross / length * std::sin(3.14159265f * phase);
            }
        }
        if (corner.side != 0 && std::abs(relative) < s.offset_radius) {
            const auto a = point(i - 1);
            const auto b = point(i + 1);
            const float length = std::hypot(b.x - a.x, b.y - a.y);
            const float fade = 1 - std::abs(relative) / s.offset_radius;
            if (length > 0) {
                const float shift = s.offset * fade * fade * (3 - 2 * fade) * corner.side;
                at.x -= (b.y - a.y) / length * shift;
                at.y += (b.x - a.x) / length * shift;
            }
        }
        const bool stop = damp(step);
        if (stop) {
            roll = 0;
            velocity *= s.damping;
            angle *= s.damping;
        }
        velocity = s.carry * velocity + s.spring * (roll - angle);
        angle += velocity;
        const float envelope = s.settle_ticks > 0 ? std::min(1.f, (ticks - tick) / s.settle_ticks) : 1.f;
        emit(at, angle * (stop ? 0.f : 1.f) * envelope);
    }
    emit(point(last), 0.f);
}

template <class Point, class Emit>
void arc_samples(Point from, Point to, int intervals, float height, Emit emit) {
    if (intervals <= 0) return;
    for (int i = 0; i <= intervals; ++i) {
        const float f = float(i) / intervals;
        auto p = blend(from, to, f);
        p.y -= 4 * height * f * (1 - f);
        emit(p);
    }
}

} // namespace ew4::algorithms
