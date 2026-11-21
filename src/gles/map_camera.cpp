#include "gles/gles_scene.hpp"

#include "gles/world_coordinates.hpp"

#include <algorithm>
#include <cmath>

namespace ew4::gles {

namespace {

constexpr float kMinZoom = 1.05f;
constexpr float kMaxZoom = 84.0f;

} // namespace

float CameraState::u_span() const noexcept {
    return 1.0f / std::clamp(zoom, kMinZoom, kMaxZoom);
}

float CameraState::v_span() const noexcept {
    const float w = static_cast<float>(std::max(1, viewport_w));
    const float h = static_cast<float>(std::max(1, viewport_h));
    // World width:height is 2.0 : 1.0
    const float aspect = w / h;
    return (u_span() * 2.0f) / std::max(0.25f, aspect);
}

float CameraState::zoom_t() const noexcept {
    const float lz = std::log2(std::clamp(zoom, kMinZoom, kMaxZoom));
    const float lmin = std::log2(kMinZoom);
    const float lmax = std::log2(kMaxZoom);
    return std::clamp((lz - lmin) / (lmax - lmin), 0.0f, 1.0f);
}

SemanticZoomTier CameraState::tier() const noexcept {
    if (zoom < 6.5f) {
        return SemanticZoomTier::global_strategic;
    }
    if (zoom < 26.0f) {
        return SemanticZoomTier::theater_province;
    }
    return SemanticZoomTier::tactical_hex;
}

void CameraState::clamp_and_wrap() noexcept {
    zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    cam_u = wrap01(cam_u);
    const float half_v = v_span() * 0.5f;
    const float min_v = std::min(0.5f, half_v * 0.72f);
    const float max_v = 1.0f - min_v;
    cam_v = std::clamp(cam_v, min_v, max_v);
}

void CameraState::pan_pixels(float dx_px, float dy_px) noexcept {
    const float w = static_cast<float>(std::max(1, viewport_w));
    const float h = static_cast<float>(std::max(1, viewport_h));
    cam_u -= (dx_px / w) * u_span();
    cam_v -= (dy_px / h) * v_span();
    clamp_and_wrap();
}

void CameraState::zoom_at_pixel(float factor, float px, float py) noexcept {
    if (factor <= 0.0f || !std::isfinite(factor)) {
        return;
    }
    const auto [anchor_u, anchor_v] = screen_to_uv(px, py);
    zoom = std::clamp(zoom * factor, kMinZoom, kMaxZoom);
    const float nx = (px / static_cast<float>(std::max(1, viewport_w))) - 0.5f;
    const float ny = (py / static_cast<float>(std::max(1, viewport_h))) - 0.5f;
    cam_u = anchor_u - nx * u_span();
    cam_v = anchor_v - ny * v_span();
    clamp_and_wrap();
}

void CameraState::set_tier(SemanticZoomTier target_tier) noexcept {
    switch (target_tier) {
    case SemanticZoomTier::global_strategic:
        zoom = 2.4f;
        break;
    case SemanticZoomTier::theater_province:
        zoom = 22.0f;
        break;
    case SemanticZoomTier::tactical_hex:
        zoom = 44.0f;
        break;
    }
    clamp_and_wrap();
}

void CameraState::focus_uv(float u, float v, float target_zoom) noexcept {
    cam_u = u;
    cam_v = v;
    zoom = target_zoom;
    clamp_and_wrap();
}

std::pair<float, float> CameraState::screen_to_uv(float px, float py) const noexcept {
    const float nx = (px / static_cast<float>(std::max(1, viewport_w))) - 0.5f;
    const float ny = (py / static_cast<float>(std::max(1, viewport_h))) - 0.5f;
    const float u = wrap01(cam_u + nx * u_span());
    const float v = std::clamp(cam_v + ny * v_span(), 0.0f, 1.0f);
    return {u, v};
}

std::pair<float, float> CameraState::uv_to_screen(float u, float v) const noexcept {
    const float du = shortest_du(u, cam_u);
    const float dv = v - cam_v;
    const float w = static_cast<float>(std::max(1, viewport_w));
    const float h = static_cast<float>(std::max(1, viewport_h));
    const float sx = (du / u_span() + 0.5f) * w;
    const float sy = (dv / v_span() + 0.5f) * h;
    return {sx, sy};
}

} // namespace ew4::gles
