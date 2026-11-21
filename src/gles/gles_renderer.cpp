#include "gles/gles_renderer.hpp"

#include "gles/gles_shaders.hpp"

#include <GLES3/gl3.h>
#include <android/log.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace ew4::gles {

namespace {

GLuint compile_shader(GLenum type, const char *src) noexcept {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        glGetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, "EW4GLES3", "Shader compile error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint link_program(const char *vs_src, const char *fs_src) noexcept {
    const GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    const GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    const GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        glGetProgramInfoLog(prog, sizeof(log) - 1, nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, "EW4GLES3", "Program link error: %s", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

void configure_rgba_texture(GLuint tex, GLint wrap_s, GLint wrap_t) noexcept {
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_s);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_t);
}

void atlas_rect_for_slot(std::uint8_t slot, float &u0, float &v0, float &u1, float &v1) noexcept {
    const int col = static_cast<int>(slot) % 4;
    const int row = static_cast<int>(slot) / 4;
    constexpr float pad = 0.002f;
    u0 = static_cast<float>(col) * 0.25f + pad;
    u1 = static_cast<float>(col + 1) * 0.25f - pad;
    v0 = static_cast<float>(row) * 0.5f + pad;
    v1 = static_cast<float>(row + 1) * 0.5f - pad;
}

} // namespace

GlesMapRenderer::~GlesMapRenderer() { destroy_gl(); }

bool GlesMapRenderer::init_gl() {
    destroy_gl();

    map_prog_ = link_program(shaders::kFullscreenQuadVert, shaders::kCartographicMapFrag);
    sprite_prog_ = link_program(shaders::kSpriteInstVert, shaders::kSpriteInstFrag);
    line_prog_ = link_program(shaders::kLineRibbonVert, shaders::kLineRibbonFrag);
    if (!map_prog_ || !sprite_prog_ || !line_prog_) {
        destroy_gl();
        return false;
    }

    // 1. Fullscreen quad VAO/VBO
    static constexpr float kQuadVerts[] = {
        -1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f,
    };
    glGenVertexArrays(1, &quad_vao_);
    glGenBuffers(1, &quad_vbo_);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    // 2. Instanced sprite quad + per-instance VBO (12 floats per instance)
    static constexpr float kSpriteCornerVerts[] = {
        -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f,
    };
    glGenVertexArrays(1, &sprite_vao_);
    glGenBuffers(1, &sprite_quad_vbo_);
    glGenBuffers(1, &sprite_inst_vbo_);
    glBindVertexArray(sprite_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, sprite_quad_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kSpriteCornerVerts), kSpriteCornerVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    glBindBuffer(GL_ARRAY_BUFFER, sprite_inst_vbo_);
    constexpr GLsizei kStride = 12 * static_cast<GLsizei>(sizeof(float));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, kStride, reinterpret_cast<const void *>(0));
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, kStride, reinterpret_cast<const void *>(4 * sizeof(float)));
    glVertexAttribDivisor(2, 1);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, kStride, reinterpret_cast<const void *>(8 * sizeof(float)));
    glVertexAttribDivisor(3, 1);

    // 3. March line VAO/VBO
    glGenVertexArrays(1, &line_vao_);
    glGenBuffers(1, &line_vbo_);
    glBindVertexArray(line_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, line_vbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    glBindVertexArray(0);

    // 4. Default 1x1 textures until real assets upload
    glGenTextures(1, &relief_tex_);
    configure_rgba_texture(relief_tex_, GL_REPEAT, GL_CLAMP_TO_EDGE);
    const std::uint8_t def_relief[4]{128, 128, 140, 128};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, def_relief);

    glGenTextures(1, &paper_tex_);
    configure_rgba_texture(paper_tex_, GL_REPEAT, GL_REPEAT);
    const std::uint8_t def_paper[4]{225, 222, 215, 255};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, def_paper);

    glGenTextures(1, &sprite_tex_);
    configure_rgba_texture(sprite_tex_, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
    const std::uint8_t def_spr[4]{255, 255, 255, 0};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, def_spr);

    glGenTextures(1, &owner_tex_);
    glBindTexture(GL_TEXTURE_2D, owner_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenTextures(1, &state_tex_);
    glBindTexture(GL_TEXTURE_2D, state_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    uploaded_version_ = 0;
    owner_w_ = 0;
    owner_h_ = 0;
    return true;
}

void GlesMapRenderer::destroy_gl() noexcept {
    auto del_tex = [](GLuint &t) {
        if (t) {
            glDeleteTextures(1, &t);
            t = 0;
        }
    };
    auto del_buf = [](GLuint &b) {
        if (b) {
            glDeleteBuffers(1, &b);
            b = 0;
        }
    };
    auto del_vao = [](GLuint &v) {
        if (v) {
            glDeleteVertexArrays(1, &v);
            v = 0;
        }
    };
    del_tex(relief_tex_);
    del_tex(paper_tex_);
    del_tex(sprite_tex_);
    del_tex(owner_tex_);
    del_tex(state_tex_);
    del_buf(quad_vbo_);
    del_buf(sprite_quad_vbo_);
    del_buf(sprite_inst_vbo_);
    del_buf(line_vbo_);
    del_vao(quad_vao_);
    del_vao(sprite_vao_);
    del_vao(line_vao_);
    if (map_prog_) {
        glDeleteProgram(map_prog_);
        map_prog_ = 0;
    }
    if (sprite_prog_) {
        glDeleteProgram(sprite_prog_);
        sprite_prog_ = 0;
    }
    if (line_prog_) {
        glDeleteProgram(line_prog_);
        line_prog_ = 0;
    }
}

void GlesMapRenderer::resize(std::int32_t width, std::int32_t height) noexcept {
    vp_w_ = std::max(1, width);
    vp_h_ = std::max(1, height);
    glViewport(0, 0, vp_w_, vp_h_);
}

void GlesMapRenderer::upload_relief_rgba(std::int32_t width, std::int32_t height,
                                         std::span<const std::uint8_t> rgba_bytes) {
    if (!relief_tex_ || width <= 0 || height <= 0 ||
        rgba_bytes.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u) {
        return;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    configure_rgba_texture(relief_tex_, GL_REPEAT, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba_bytes.data());
}

void GlesMapRenderer::upload_paper_rgba(std::int32_t width, std::int32_t height,
                                        std::span<const std::uint8_t> rgba_bytes) {
    if (!paper_tex_ || width <= 0 || height <= 0 ||
        rgba_bytes.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u) {
        return;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    configure_rgba_texture(paper_tex_, GL_REPEAT, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba_bytes.data());
}

void GlesMapRenderer::upload_sprites_rgba(std::int32_t width, std::int32_t height,
                                          std::span<const std::uint8_t> rgba_bytes) {
    if (!sprite_tex_ || width <= 0 || height <= 0 ||
        rgba_bytes.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u) {
        return;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    configure_rgba_texture(sprite_tex_, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba_bytes.data());
}

void GlesMapRenderer::render(const ew4::global::GlobalRenderSnapshot &snap, const CameraState &cam,
                             float time_seconds) {
    if (!initialized() || snap.width <= 0 || snap.height <= 0) {
        glClearColor(0.055f, 0.125f, 0.21f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    // Re-upload discrete GL_RG8UI + GL_R8UI only when immutable snapshot version advances!
    if (uploaded_version_ != snap.version || owner_w_ != snap.width || owner_h_ != snap.height) {
        const std::size_t n = static_cast<std::size_t>(snap.width) * static_cast<std::size_t>(snap.height);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

        glBindTexture(GL_TEXTURE_2D, owner_tex_);
        if (owner_w_ != snap.width || owner_h_ != snap.height) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8UI, snap.width, snap.height, 0, GL_RG_INTEGER, GL_UNSIGNED_BYTE,
                         snap.tile_country_rg.data());
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, snap.width, snap.height, GL_RG_INTEGER, GL_UNSIGNED_BYTE,
                            snap.tile_country_rg.data());
        }

        state_scratch_.assign(n, 0);
        for (const std::int32_t tid : snap.reachable_tiles) {
            if (tid >= 0 && static_cast<std::size_t>(tid) < n) {
                state_scratch_[static_cast<std::size_t>(tid)] |= 0x01u;
            }
        }
        for (const std::int32_t tid : snap.attackable_tiles) {
            if (tid >= 0 && static_cast<std::size_t>(tid) < n) {
                state_scratch_[static_cast<std::size_t>(tid)] |= 0x02u;
            }
        }
        if (snap.selected_tile >= 0 && static_cast<std::size_t>(snap.selected_tile) < n) {
            state_scratch_[static_cast<std::size_t>(snap.selected_tile)] |= 0x04u;
        }
        for (const std::int32_t tid : snap.active_march_path) {
            if (tid >= 0 && static_cast<std::size_t>(tid) < n) {
                state_scratch_[static_cast<std::size_t>(tid)] |= 0x08u;
            }
        }
        for (const std::int32_t tid : snap.abatis_tiles) {
            if (tid >= 0 && static_cast<std::size_t>(tid) < n) {
                state_scratch_[static_cast<std::size_t>(tid)] |= 0x10u;
            }
        }
        if (snap.player_visibility.size() == n) {
            for (std::size_t i = 0; i < n; ++i) {
                if (snap.player_visibility[i] == 0) {
                    state_scratch_[i] |= 0x20u;
                }
            }
        }
        for (const auto &c : snap.corps) {
            if (c.total_strength() > 0 && c.tile_id >= 0 && static_cast<std::size_t>(c.tile_id) < n) {
                const bool vis_ok = snap.player_visibility.size() != n || c.country_id == snap.player_country ||
                                    snap.player_visibility[static_cast<std::size_t>(c.tile_id)] != 0;
                if (!vis_ok) {
                    continue;
                }
                if (c.supply_state == ew4::global::SupplyStatus::strained) {
                    state_scratch_[static_cast<std::size_t>(c.tile_id)] |= 0x40u;
                } else if (c.supply_state == ew4::global::SupplyStatus::cutoff) {
                    state_scratch_[static_cast<std::size_t>(c.tile_id)] |= 0x80u;
                }
            }
        }
        glBindTexture(GL_TEXTURE_2D, state_tex_);
        if (owner_w_ != snap.width || owner_h_ != snap.height) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, snap.width, snap.height, 0, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
                         state_scratch_.data());
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, snap.width, snap.height, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
                            state_scratch_.data());
        }

        owner_w_ = snap.width;
        owner_h_ = snap.height;
        uploaded_version_ = snap.version;
    }

    // Build visible sprites + de-conflicted labels + march path lines
    GlesSceneBuilder::build_instances_and_labels(snap, cam, sprite_scratch_, last_labels_, line_scratch_);

    glDisable(GL_DEPTH_TEST);
    glClearColor(0.055f, 0.125f, 0.21f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // Pass 1: Continuous De-gridded Cartographic Map Shader
    glUseProgram(map_prog_);
    glUniform2f(glGetUniformLocation(map_prog_, "u_cam_uv"), cam.cam_u, cam.cam_v);
    glUniform2f(glGetUniformLocation(map_prog_, "u_view_span"), cam.u_span(), cam.v_span());
    glUniform2f(glGetUniformLocation(map_prog_, "u_map_size"), static_cast<float>(snap.width),
                static_cast<float>(snap.height));
    glUniform1f(glGetUniformLocation(map_prog_, "u_zoom_t"), cam.zoom_t());
    glUniform1f(glGetUniformLocation(map_prog_, "u_time"), time_seconds);
    glUniform1i(glGetUniformLocation(map_prog_, "u_player_country"), snap.player_country);

    std::array<float, 48 * 4> fills{};
    std::array<float, 48 * 4> borders{};
    const std::size_t ccount = std::min<std::size_t>(snap.countries.size(), 48);
    for (std::size_t i = 0; i < ccount; ++i) {
        const auto &c = snap.countries[i];
        fills[i * 4 + 0] = static_cast<float>(c.fill_rgba[0]) / 255.0f;
        fills[i * 4 + 1] = static_cast<float>(c.fill_rgba[1]) / 255.0f;
        fills[i * 4 + 2] = static_cast<float>(c.fill_rgba[2]) / 255.0f;
        fills[i * 4 + 3] = 1.0f;
        borders[i * 4 + 0] = static_cast<float>(c.border_rgb[0]) / 255.0f;
        borders[i * 4 + 1] = static_cast<float>(c.border_rgb[1]) / 255.0f;
        borders[i * 4 + 2] = static_cast<float>(c.border_rgb[2]) / 255.0f;
        borders[i * 4 + 3] = 1.0f;
    }
    glUniform4fv(glGetUniformLocation(map_prog_, "u_country_fill"), 48, fills.data());
    glUniform4fv(glGetUniformLocation(map_prog_, "u_country_border"), 48, borders.data());

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, relief_tex_);
    glUniform1i(glGetUniformLocation(map_prog_, "u_relief_tex"), 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, paper_tex_);
    glUniform1i(glGetUniformLocation(map_prog_, "u_paper_tex"), 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, owner_tex_);
    glUniform1i(glGetUniformLocation(map_prog_, "u_owner_tex"), 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, state_tex_);
    glUniform1i(glGetUniformLocation(map_prog_, "u_state_tex"), 3);

    glBindVertexArray(quad_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // Pass 2: Strategic March Ribbon
    if (line_scratch_.size() >= 4) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glLineWidth(4.0f);
        glUseProgram(line_prog_);
        glUniform2f(glGetUniformLocation(line_prog_, "u_cam_uv"), cam.cam_u, cam.cam_v);
        glUniform2f(glGetUniformLocation(line_prog_, "u_view_span"), cam.u_span(), cam.v_span());
        glUniform4f(glGetUniformLocation(line_prog_, "u_color"), 0.96f, 0.80f, 0.34f, 0.90f);
        glBindVertexArray(line_vao_);
        glBindBuffer(GL_ARRAY_BUFFER, line_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(line_scratch_.size() * sizeof(float)),
                     line_scratch_.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_LINE_STRIP, 0, static_cast<GLsizei>(line_scratch_.size() / 2));
        glDisable(GL_BLEND);
    }

    // Pass 3: Instanced 2.5D Landmarks & Miniatures (Strategic global overview only;
    // Theater & Tactical views render full animated EW4 BattlefieldArt soldiers/cities via overlay!)
    if (!sprite_scratch_.empty() && cam.tier() == SemanticZoomTier::global_strategic) {
        gpu_inst_scratch_.clear();
        gpu_inst_scratch_.reserve(sprite_scratch_.size() * 12);
        for (const auto &sp : sprite_scratch_) {
            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
            atlas_rect_for_slot(sp.slot, u0, v0, u1, v1);
            gpu_inst_scratch_.push_back(sp.u);
            gpu_inst_scratch_.push_back(sp.v);
            gpu_inst_scratch_.push_back(sp.size_u);
            gpu_inst_scratch_.push_back(0.0f);
            gpu_inst_scratch_.push_back(u0);
            gpu_inst_scratch_.push_back(v0);
            gpu_inst_scratch_.push_back(u1);
            gpu_inst_scratch_.push_back(v1);
            gpu_inst_scratch_.push_back(static_cast<float>(sp.flags));
            gpu_inst_scratch_.push_back(sp.tint_rgba[0]);
            gpu_inst_scratch_.push_back(sp.tint_rgba[1]);
            gpu_inst_scratch_.push_back(sp.tint_rgba[2]);
        }

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(sprite_prog_);
        glUniform2f(glGetUniformLocation(sprite_prog_, "u_cam_uv"), cam.cam_u, cam.cam_v);
        glUniform2f(glGetUniformLocation(sprite_prog_, "u_view_span"), cam.u_span(), cam.v_span());
        glUniform1f(glGetUniformLocation(sprite_prog_, "u_time"), time_seconds);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, sprite_tex_);
        glUniform1i(glGetUniformLocation(sprite_prog_, "u_sprite_atlas"), 0);

        glBindVertexArray(sprite_vao_);
        glBindBuffer(GL_ARRAY_BUFFER, sprite_inst_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(gpu_inst_scratch_.size() * sizeof(float)),
                     gpu_inst_scratch_.data(), GL_DYNAMIC_DRAW);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(sprite_scratch_.size()));
        glDisable(GL_BLEND);
    }

    glBindVertexArray(0);
}

} // namespace ew4::gles
