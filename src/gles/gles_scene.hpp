#pragma once

#include "global/global_types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ew4::gles {

enum class SemanticZoomTier : std::uint8_t {
    global_strategic = 0,
    theater_province = 1,
    tactical_hex = 2,
};

struct CameraState {
    float cam_u = 0.422f; // Default centered over France/Western Europe in focal world UV
    float cam_v = 0.232f;
    float zoom = 44.0f;   // 1.0 = full 768-hex globe width, ~44.0 = EW4 campaign theater (~17 hexes across), ~64.0 = tactical close-up
    std::int32_t viewport_w = 1280;
    std::int32_t viewport_h = 720;

    [[nodiscard]] float u_span() const noexcept;
    [[nodiscard]] float v_span() const noexcept;
    [[nodiscard]] float zoom_t() const noexcept; // Normalized [0, 1] across tiers
    [[nodiscard]] SemanticZoomTier tier() const noexcept;

    void clamp_and_wrap() noexcept;
    void pan_pixels(float dx_px, float dy_px) noexcept;
    void zoom_at_pixel(float factor, float px, float py) noexcept;
    void set_tier(SemanticZoomTier target_tier) noexcept;
    void focus_uv(float u, float v, float target_zoom) noexcept;

    [[nodiscard]] std::pair<float, float> screen_to_uv(float px, float py) const noexcept;
    [[nodiscard]] std::pair<float, float> uv_to_screen(float u, float v) const noexcept; // Shortest wrapped offset
};

enum class SpriteSlot : std::uint8_t {
    imperial_capital = 0,
    town_city = 1,
    star_fortress = 2,
    naval_port = 3,
    corps_infantry = 4,
    corps_cavalry = 5,
    corps_artillery = 6,
    corps_navy = 7,
};

struct SpriteInstance {
    float u = 0.0f;
    float v = 0.0f;
    float size_u = 0.01f;
    std::uint8_t slot = 0;
    std::uint8_t flags = 0; // bit0=selected, bit1=friendly, bit2=enemy, bit3=has_commander
    std::uint8_t country_idx = 0;
    std::uint8_t reserved = 0;
    std::array<float, 4> tint_rgba{1.0f, 1.0f, 1.0f, 1.0f};
};

struct ProjectedMapLabel {
    float sx = 0.0f;
    float sy = 0.0f;
    float anchor_sx = 0.0f;
    float anchor_sy = 0.0f;
    float sprite_px = 0.0f;
    float hex_px = 36.0f;
    std::int32_t kind = 0; // 0=country banner, 1=city/hub, 2=corps badge, 3=strait, 4=abatis_fort
    std::int32_t ref_id = 0;
    std::int32_t country_id = -1;
    std::int32_t hp = 0;
    std::int32_t max_hp = 0;
    std::int32_t unit_count = 0;
    std::int32_t commander_id = -1;
    std::int32_t hub_level = 1;
    std::int32_t ordnance_atlas_idx = -1;
    std::int32_t consumable_atlas_idx = -1;
    std::int32_t cohesion = 100;
    std::int32_t supply_state = 0; // 0=ample, 1=strained, 2=cutoff
    std::int32_t army_type = 0;
    std::int32_t grade = 0;
    std::int32_t morale = 0;
    std::int32_t ap = 0;
    std::int32_t max_ap = 0;
    std::int32_t hub_kind = 0;
    bool facing_right = true;
    bool attackable = false;
    std::uint8_t flags = 0; // bit0=capital, bit1=selected, bit2=player, bit3=enemy, bit4=blockaded, bit5=in_march, bit6=show_badge
    std::string text;
    std::string subtext;
    std::string country_tag;
    std::array<std::uint8_t, 3> accent_rgb{220, 188, 108};
};

class GlesSceneBuilder {
public:
    [[nodiscard]] static std::pair<float, float> tile_center_uv(std::int32_t tile_id, std::int32_t width,
                                                                std::int32_t height) noexcept;
    [[nodiscard]] static std::int32_t pick_tile_at_uv(float u, float v, std::int32_t width, std::int32_t height,
                                                        bool wrap_ew) noexcept;

    static void build_instances_and_labels(const ew4::global::GlobalRenderSnapshot &snap, const CameraState &cam,
                                           std::vector<SpriteInstance> &out_sprites,
                                           std::vector<ProjectedMapLabel> &out_labels,
                                           std::vector<float> &out_march_lines_uv);
};

} // namespace ew4::gles
