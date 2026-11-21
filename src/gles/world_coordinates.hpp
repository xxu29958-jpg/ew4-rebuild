#pragma once
#include <cmath>

namespace ew4::gles {

inline float wrap01(float u) noexcept {
    float r = u - std::floor(u);
    if (r < 0.0f) {
        r += 1.0f;
    }
    return r;
}

inline float shortest_du(float target_u, float cam_u) noexcept {
    float d = wrap01(target_u) - wrap01(cam_u);
    if (d > 0.5f) {
        d -= 1.0f;
    } else if (d < -0.5f) {
        d += 1.0f;
    }
    return d;
}

} // namespace ew4::gles
