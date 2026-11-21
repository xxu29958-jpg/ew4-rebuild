#pragma once

#include "gles/gles_scene.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace ew4::gles {

class GlesMapRenderer {
public:
    GlesMapRenderer() = default;
    ~GlesMapRenderer();

    GlesMapRenderer(const GlesMapRenderer &) = delete;
    GlesMapRenderer &operator=(const GlesMapRenderer &) = delete;

    bool init_gl();
    void destroy_gl() noexcept;
    void resize(std::int32_t width, std::int32_t height) noexcept;

    void upload_relief_rgba(std::int32_t width, std::int32_t height, std::span<const std::uint8_t> rgba_bytes);
    void upload_paper_rgba(std::int32_t width, std::int32_t height, std::span<const std::uint8_t> rgba_bytes);
    void upload_sprites_rgba(std::int32_t width, std::int32_t height, std::span<const std::uint8_t> rgba_bytes);

    void render(const ew4::global::GlobalRenderSnapshot &snap, const CameraState &cam, float time_seconds);

    [[nodiscard]] bool initialized() const noexcept { return map_prog_ != 0; }
    [[nodiscard]] std::uint64_t uploaded_snapshot_version() const noexcept { return uploaded_version_; }
    [[nodiscard]] const std::vector<ProjectedMapLabel> &last_labels() const noexcept { return last_labels_; }

private:
    std::uint32_t map_prog_ = 0;
    std::uint32_t sprite_prog_ = 0;
    std::uint32_t line_prog_ = 0;

    std::uint32_t quad_vao_ = 0;
    std::uint32_t quad_vbo_ = 0;
    std::uint32_t sprite_vao_ = 0;
    std::uint32_t sprite_quad_vbo_ = 0;
    std::uint32_t sprite_inst_vbo_ = 0;
    std::uint32_t line_vao_ = 0;
    std::uint32_t line_vbo_ = 0;

    std::uint32_t relief_tex_ = 0;
    std::uint32_t paper_tex_ = 0;
    std::uint32_t sprite_tex_ = 0;
    std::uint32_t owner_tex_ = 0;
    std::uint32_t state_tex_ = 0;

    std::int32_t owner_w_ = 0;
    std::int32_t owner_h_ = 0;
    std::int32_t vp_w_ = 1280;
    std::int32_t vp_h_ = 720;
    std::uint64_t uploaded_version_ = 0;

    std::vector<std::uint8_t> state_scratch_;
    std::vector<SpriteInstance> sprite_scratch_;
    std::vector<ProjectedMapLabel> last_labels_;
    std::vector<float> line_scratch_;
    std::vector<float> gpu_inst_scratch_;
};

} // namespace ew4::gles
