#include "world_snapshot.hpp"
#include "gles/gles_renderer.hpp"
#include "gles/gles_scene.hpp"
#include "global/global_save.hpp"
#include "global/global_world.hpp"

#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ew4::world_ui;

namespace {

constexpr const char *kLogTag = "ew4_gles";

std::mutex g_state_mutex;
std::atomic<std::uint64_t> g_dirty_seq{1};
std::atomic<std::uint64_t> g_world_dirty_seq{1};
std::unique_ptr<ew4::global::GlobalWorld> g_world;
ew4::gles::CameraState g_cam{};
std::string g_last_action_code;
std::string g_last_action_msg;

std::mutex g_labels_mutex;
std::vector<ew4::gles::ProjectedMapLabel> g_latest_labels;

// Owned strictly by the GLSurfaceView GL thread.
std::unique_ptr<ew4::gles::GlesMapRenderer> g_renderer;

std::string jstring_to_utf8(JNIEnv *env, jstring s) {
    if (!s) {
        return {};
    }
    const char *ptr = env->GetStringUTFChars(s, nullptr);
    if (!ptr) {
        return {};
    }
    std::string out(ptr);
    env->ReleaseStringUTFChars(s, ptr);
    return out;
}

void focus_camera_on_country_locked(std::int32_t country_id, float target_zoom) {
    if (!g_world || country_id < 0 || static_cast<std::size_t>(country_id) >= g_world->countries().size()) {
        return;
    }
    const auto &c = g_world->countries()[static_cast<std::size_t>(country_id)];
    std::int32_t tile = c.capital_tile;
    if (tile < 0) {
        for (const auto &p : g_world->provinces()) {
            if (p.sovereign_country == country_id && p.capital_tile >= 0) {
                tile = p.capital_tile;
                break;
            }
        }
    }
    if (tile >= 0) {
        const auto [u, v] = ew4::gles::GlesSceneBuilder::tile_center_uv(tile, g_world->width(), g_world->height());
        g_cam.focus_uv(u, v, target_zoom);
    }
}

std::vector<std::uint8_t> read_asset_bytes(AAssetManager *mgr, const std::string &path) {
    if (!mgr || path.empty()) {
        return {};
    }
    AAsset *asset = AAssetManager_open(mgr, path.c_str(), AASSET_MODE_BUFFER);
    if (!asset) {
        return {};
    }
    const off_t len = AAsset_getLength(asset);
    std::vector<std::uint8_t> buf;
    if (len > 0) {
        buf.resize(static_cast<std::size_t>(len));
        const int read_bytes = AAsset_read(asset, buf.data(), static_cast<size_t>(len));
        if (read_bytes != static_cast<int>(len)) {
            buf.clear();
        }
    }
    AAsset_close(asset);
    return buf;
}

} // namespace

extern "C" {

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalStart(JNIEnv *env, jclass,
                                                                                 jobject asset_manager,
                                                                                 jstring world_asset_path,
                                                                                 jint player_country) {
    AAssetManager *mgr = AAssetManager_fromJava(env, asset_manager);
    const std::string path = jstring_to_utf8(env, world_asset_path);
    const auto bytes = read_asset_bytes(mgr, path);
    if (bytes.empty()) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Failed to read world asset: %s", path.c_str());
        return env->NewStringUTF(make_action_json(false, "asset_missing", "无法加载全球地图资源包").c_str());
    }

    try {
        auto world = ew4::global::GlobalWorld::load_ewg3_bytes(bytes);
        if (!world) {
            return env->NewStringUTF(make_action_json(false, "bad_world", "全球世界解码失败").c_str());
        }
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_world = std::move(world);
        if (player_country >= 0 && static_cast<std::size_t>(player_country) < g_world->countries().size()) {
            g_world->set_player_country(player_country);
        } else {
            g_world->set_player_country(0);
        }
        g_world->publish_snapshot();
        focus_camera_on_country_locked(g_world->player_country(), 44.0f);
        ++g_world_dirty_seq;
        ++g_dirty_seq;
        g_last_action_code = "started";
        g_last_action_msg = "1805 全球征服已就绪";
        __android_log_print(ANDROID_LOG_INFO, kLogTag, "GlobalWorld ready: %dx%d player=%d countries=%zu",
                            g_world->width(), g_world->height(), g_world->player_country(),
                            g_world->countries().size());
        return env->NewStringUTF(make_action_json(true, g_last_action_code, g_last_action_msg).c_str());
    } catch (const std::exception &ex) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "load_ewg3_bytes exception: %s", ex.what());
        return env->NewStringUTF(make_action_json(false, "load_error", ex.what()).c_str());
    }
}

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalSave(JNIEnv *env, jclass,
                                                                                jstring save_path) {
    const std::string path = jstring_to_utf8(env, save_path);
    try {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (!g_world) {
            return env->NewStringUTF(make_action_json(false, "no_world", "世界尚未初始化").c_str());
        }
        ew4::global::GlobalSaveCodec::save_to_file(*g_world, std::filesystem::path(path));
        return env->NewStringUTF(make_action_json(true, "saved", "全球战局已归档").c_str());
    } catch (const std::exception &ex) {
        return env->NewStringUTF(make_action_json(false, "save_error", ex.what()).c_str());
    }
}

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalLoad(JNIEnv *env, jclass,
                                                                                jstring save_path) {
    const std::string path = jstring_to_utf8(env, save_path);
    try {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (!g_world) {
            return env->NewStringUTF(make_action_json(false, "no_world", "世界尚未初始化").c_str());
        }
        ew4::global::GlobalSaveCodec::load_from_file(*g_world, std::filesystem::path(path));
        g_world->publish_snapshot();
        focus_camera_on_country_locked(g_world->player_country(), 44.0f);
        ++g_world_dirty_seq;
        ++g_dirty_seq;
        return env->NewStringUTF(make_action_json(true, "loaded", "已读取全球存档").c_str());
    } catch (const std::exception &ex) {
        return env->NewStringUTF(make_action_json(false, "load_error", ex.what()).c_str());
    }
}

JNIEXPORT jboolean JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalGlInit(JNIEnv *, jclass) {
    g_renderer = std::make_unique<ew4::gles::GlesMapRenderer>();
    if (!g_renderer->init_gl()) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "GlesMapRenderer::init_gl failed");
        g_renderer.reset();
        return JNI_FALSE;
    }
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "GlesMapRenderer::init_gl OK");
    return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalGlDestroy(JNIEnv *, jclass) {
    if (g_renderer) {
        g_renderer->destroy_gl();
        g_renderer.reset();
    }
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalGlResize(JNIEnv *, jclass, jint width,
                                                                                 jint height) {
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_cam.viewport_w = std::max(1, static_cast<std::int32_t>(width));
        g_cam.viewport_h = std::max(1, static_cast<std::int32_t>(height));
        g_cam.clamp_and_wrap();
    }
    if (g_renderer) {
        g_renderer->resize(width, height);
    }
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalGlUploadTexture(JNIEnv *env, jclass,
                                                                                        jint kind, jint width,
                                                                                        jint height,
                                                                                        jobject direct_rgba) {
    if (!g_renderer || !direct_rgba) {
        return;
    }
    const auto *ptr = static_cast<const std::uint8_t *>(env->GetDirectBufferAddress(direct_rgba));
    const jlong cap = env->GetDirectBufferCapacity(direct_rgba);
    if (!ptr || cap <= 0) {
        return;
    }
    const std::span<const std::uint8_t> bytes(ptr, static_cast<std::size_t>(cap));
    if (kind == 0) {
        g_renderer->upload_relief_rgba(width, height, bytes);
    } else if (kind == 1) {
        g_renderer->upload_paper_rgba(width, height, bytes);
    } else if (kind == 2) {
        g_renderer->upload_sprites_rgba(width, height, bytes);
    }
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalGlRender(JNIEnv *, jclass,
                                                                                 jfloat time_seconds) {
    if (!g_renderer || !g_renderer->initialized()) {
        return;
    }
    std::shared_ptr<const ew4::global::GlobalRenderSnapshot> snap;
    ew4::gles::CameraState cam_copy;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (!g_world) {
            return;
        }
        snap = g_world->snapshot();
        cam_copy = g_cam;
    }
    if (!snap) {
        return;
    }
    g_renderer->render(*snap, cam_copy, time_seconds);
    {
        std::lock_guard<std::mutex> llock(g_labels_mutex);
        g_latest_labels = g_renderer->last_labels();
    }
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalPan(JNIEnv *, jclass, jfloat dx_px,
                                                                          jfloat dy_px) {
    std::lock_guard<std::mutex> lock(g_state_mutex);
    g_cam.pan_pixels(dx_px, dy_px);
    ++g_dirty_seq;
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalZoom(JNIEnv *, jclass, jfloat factor,
                                                                           jfloat px, jfloat py) {
    std::lock_guard<std::mutex> lock(g_state_mutex);
    g_cam.zoom_at_pixel(factor, px, py);
    ++g_dirty_seq;
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalSetTier(JNIEnv *, jclass, jint tier_index) {
    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (tier_index <= 0) {
        g_cam.set_tier(ew4::gles::SemanticZoomTier::global_strategic);
    } else if (tier_index == 1) {
        g_cam.set_tier(ew4::gles::SemanticZoomTier::theater_province);
    } else {
        g_cam.set_tier(ew4::gles::SemanticZoomTier::tactical_hex);
    }
    ++g_dirty_seq;
}

JNIEXPORT void JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalFocusUv(JNIEnv *, jclass, jfloat u, jfloat v,
                                                                              jfloat target_zoom) {
    std::lock_guard<std::mutex> lock(g_state_mutex);
    const float z = target_zoom > 0.0f ? target_zoom : g_cam.zoom;
    g_cam.focus_uv(u, v, z);
    ++g_dirty_seq;
}

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalTap(JNIEnv *env, jclass, jfloat px,
                                                                               jfloat py, jboolean march_order_mode) {
    ++g_world_dirty_seq;
    ++g_dirty_seq;
    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (!g_world) {
        return env->NewStringUTF(make_action_json(false, "no_world", "世界尚未初始化").c_str());
    }
    const auto [u, v] = g_cam.screen_to_uv(px, py);
    std::int32_t picked_tile =
        ew4::gles::GlesSceneBuilder::pick_tile_at_uv(u, v, g_world->width(), g_world->height(), true);
    if (picked_tile < 0) {
        return env->NewStringUTF(make_action_json(false, "out_of_bounds", "点击越界").c_str());
    }

    const std::int32_t sel_cid = g_world->selected_corps_id();
    const auto *sel_corps = sel_cid > 0 ? g_world->find_corps(sel_cid) : nullptr;
    const bool owns_selected = sel_corps != nullptr && sel_corps->country_id == g_world->player_country();
    const auto snap = g_world->snapshot();

    // Screen-space finger-snap tolerance: tapping a city sprite/nameplate or unit miniature snaps cleanly!
    {
        const bool direct_entity =
            (g_world->tiles()[static_cast<std::size_t>(picked_tile)].corps_id > 0) ||
            (g_world->find_hub_at_tile(picked_tile) != nullptr);
        const bool direct_action =
            owns_selected && snap &&
            (std::find(snap->attackable_tiles.begin(), snap->attackable_tiles.end(), picked_tile) !=
                 snap->attackable_tiles.end() ||
             std::find(snap->reachable_tiles.begin(), snap->reachable_tiles.end(), picked_tile) !=
                 snap->reachable_tiles.end());
        if (!direct_entity && !direct_action) {
            const float hex_px =
                (1.0f / (static_cast<float>(std::max(1, g_world->width())) * std::max(0.0001f, g_cam.u_span()))) *
                static_cast<float>(std::max(1, g_cam.viewport_w));
            const float snap_r2 = std::pow(std::max(28.0f, hex_px * 0.72f), 2.0f);
            float best_d2 = snap_r2;
            std::int32_t best_snap_tile = -1;
            const auto &vis = snap ? snap->player_visibility : std::vector<std::uint8_t>{};
            const bool has_vis = vis.size() == g_world->tiles().size();
            for (const auto &cr : g_world->corps()) {
                if (cr.total_strength() <= 0 || cr.tile_id < 0) {
                    continue;
                }
                if (has_vis && cr.country_id != g_world->player_country() &&
                    vis[static_cast<std::size_t>(cr.tile_id)] == 0) {
                    continue;
                }
                const auto [cu, cv] =
                    ew4::gles::GlesSceneBuilder::tile_center_uv(cr.tile_id, g_world->width(), g_world->height());
                const auto [csx, csy] = g_cam.uv_to_screen(cu, cv);
                const float d2 = (px - csx) * (px - csx) + (py - csy) * (py - csy);
                if (d2 < best_d2) {
                    best_d2 = d2;
                    best_snap_tile = cr.tile_id;
                }
            }
            for (const auto &hb : g_world->hubs()) {
                if (hb.tile_id < 0) {
                    continue;
                }
                const auto [hu, hv] =
                    ew4::gles::GlesSceneBuilder::tile_center_uv(hb.tile_id, g_world->width(), g_world->height());
                const auto [hsx, hsy] = g_cam.uv_to_screen(hu, hv);
                const float d_sprite = (px - hsx) * (px - hsx) + (py - hsy) * (py - hsy);
                const float ny = hsy + std::max(10.0f, hex_px * 0.38f);
                const float d_label = (px - hsx) * (px - hsx) + (py - ny) * (py - ny);
                const float d2 = std::min(d_sprite, d_label);
                if (d2 < best_d2) {
                    best_d2 = d2;
                    best_snap_tile = hb.tile_id;
                }
            }
            if (best_snap_tile >= 0) {
                if (!owns_selected || march_order_mode != JNI_TRUE) {
                    picked_tile = best_snap_tile;
                }
            }
        }
    }

    if (owns_selected && march_order_mode == JNI_TRUE) {
        const auto res = g_world->order_corps_march(sel_cid, picked_tile, ew4::global::CorpsRoe::default_mask);
        if (const auto *updated = g_world->find_corps(sel_cid)) {
            g_world->select_tile(updated->tile_id);
        }
        g_world->publish_snapshot();
        return env->NewStringUTF(make_action_json(res.ok, res.code, res.message, res.value).c_str());
    }

    if (owns_selected && snap) {
        const bool is_attack =
            std::find(snap->attackable_tiles.begin(), snap->attackable_tiles.end(), picked_tile) !=
            snap->attackable_tiles.end();
        if (is_attack) {
            std::int32_t max_r = 1;
            for (const auto &u : sel_corps->units) {
                if (u.strength > 0) {
                    max_r = std::max(max_r, u.max_range);
                }
            }
            if (g_world->grid().distance(sel_corps->tile_id, picked_tile) > max_r) {
                const auto charge_path = g_world->find_shortest_path(sel_cid, picked_tile);
                for (std::size_t idx = 0; idx + 1 < charge_path.size(); ++idx) {
                    const auto *c_now = g_world->find_corps(sel_cid);
                    if (!c_now || c_now->ap_remaining <= 0 ||
                        g_world->grid().distance(c_now->tile_id, picked_tile) <= max_r) {
                        break;
                    }
                    const auto step_res = g_world->move_corps_step(sel_cid, charge_path[idx]);
                    if (!step_res.ok || step_res.code == "engaged") {
                        break;
                    }
                }
            }
            const auto ex = g_world->resolve_corps_attack(sel_cid, picked_tile);
            g_world->publish_snapshot();
            if (ex.executed) {
                const auto [au, av] =
                    ew4::gles::GlesSceneBuilder::tile_center_uv(ex.attacker_tile, g_world->width(), g_world->height());
                const auto [tu, tv] =
                    ew4::gles::GlesSceneBuilder::tile_center_uv(ex.target_tile, g_world->width(), g_world->height());
                const auto [asx, asy] = g_cam.uv_to_screen(au, av);
                const auto [tsx, tsy] = g_cam.uv_to_screen(tu, tv);
                std::string msg = "交战：我损 " + std::to_string(ex.attacker_loss) + " / 敌损 " +
                                  std::to_string(ex.defender_loss);
                if (ex.assault_triggered) {
                    msg += " · 骑兵连击!";
                } else if (ex.tile_captured) {
                    msg += " · 占领目标!";
                }
                std::string out = "{\"ok\":true,\"code\":";
                append_json_escaped(out, ex.tile_captured ? "captured" : "attacked");
                out += ",\"message\":";
                append_json_escaped(out, msg);
                out += ",\"value\":";
                append_int(out, ex.defender_loss);
                out += ",\"combat\":{\"executed\":true,\"atk_loss\":";
                append_int(out, ex.attacker_loss);
                out += ",\"def_loss\":";
                append_int(out, ex.defender_loss);
                out += ",\"army_type\":";
                append_int(out, ex.primary_army_type);
                out += ",\"atk_sx\":";
                append_float(out, asx);
                out += ",\"atk_sy\":";
                append_float(out, asy);
                out += ",\"tgt_sx\":";
                append_float(out, tsx);
                out += ",\"tgt_sy\":";
                append_float(out, tsy);
                out += ",\"def_dead\":";
                out += (ex.defender_eliminated ? "true" : "false");
                out += ",\"atk_dead\":";
                out += (ex.attacker_eliminated ? "true" : "false");
                out += ",\"captured\":";
                out += (ex.tile_captured ? "true" : "false");
                out += ",\"assault\":";
                out += (ex.assault_triggered ? "true" : "false");
                out += ",\"morale_drop\":";
                out += (ex.morale_dropped ? "true" : "false");
                out += ",\"hub_captured\":";
                out += (ex.hub_captured ? "true" : "false");
                out += "}}";
                return env->NewStringUTF(out.c_str());
            }
            return env->NewStringUTF(make_action_json(false, "attack_failed", "目标不可攻击或已发动急行军").c_str());
        }

        const bool is_reach =
            picked_tile != sel_corps->tile_id &&
            std::find(snap->reachable_tiles.begin(), snap->reachable_tiles.end(), picked_tile) !=
                snap->reachable_tiles.end();
        if (is_reach) {
            const auto path = g_world->find_shortest_path(sel_cid, picked_tile);
            ew4::global::ActionResult last_step{false, "no_path", "无法抵达目标格", 0};
            if (!path.empty()) {
                for (std::size_t idx = 0; idx < path.size(); ++idx) {
                    const auto *c_now = g_world->find_corps(sel_cid);
                    if (!c_now || c_now->ap_remaining <= 0) {
                        break;
                    }
                    last_step = g_world->move_corps_step(sel_cid, path[idx]);
                    if (!last_step.ok || last_step.code == "engaged") {
                        break;
                    }
                }
            }
            return env->NewStringUTF(
                make_action_json(last_step.ok, last_step.code, last_step.message, last_step.value).c_str());
        }
    }

    const auto res = g_world->select_tile(picked_tile);
    std::string friendly_msg = res.message;
    if (res.ok) {
        if (const auto *cr = g_world->selected_corps_id() > 0 ? g_world->find_corps(g_world->selected_corps_id()) : nullptr) {
            friendly_msg = "选中军团：" + cr->name_zh;
        } else if (const auto *hb = g_world->find_hub_at_tile(picked_tile)) {
            friendly_msg = "选中据点：" + hb->name_zh;
        } else if (const auto &t = g_world->tiles()[static_cast<std::size_t>(picked_tile)];
                   t.province_id >= 0 && static_cast<std::size_t>(t.province_id) < g_world->provinces().size()) {
            friendly_msg = "选中行省：" + g_world->provinces()[static_cast<std::size_t>(t.province_id)].name_zh;
        }
    }
    return env->NewStringUTF(make_action_json(res.ok, res.code, friendly_msg, res.value).c_str());
}

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalAction(JNIEnv *env, jclass, jstring op_str,
                                                                                  jint a, jint b, jint c) {
    ++g_world_dirty_seq;
    ++g_dirty_seq;
    const std::string op = jstring_to_utf8(env, op_str);
    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (!g_world) {
        return env->NewStringUTF(make_action_json(false, "no_world", "世界尚未初始化").c_str());
    }

    ew4::global::ActionResult res{false, "unknown_op", "未知指令", 0};
    if (op == "end_turn") {
        res = g_world->end_player_turn();
        g_world->publish_snapshot();
    } else if (op == "switch_country") {
        g_world->set_player_country(a);
        g_world->publish_snapshot();
        focus_camera_on_country_locked(a, 44.0f);
        res = {true, "switched", "已切换统帅国家", a};
    } else if (op == "focus_country") {
        focus_camera_on_country_locked(a, 44.0f);
        res = {true, "focused", "镜头已移至首都", a};
    } else if (op == "focus_tile") {
        if (a >= 0 && a < g_world->tile_count()) {
            const auto [u, v] = ew4::gles::GlesSceneBuilder::tile_center_uv(a, g_world->width(), g_world->height());
            g_cam.focus_uv(u, v, std::max(g_cam.zoom, 44.0f));
            res = g_world->select_tile(a);
        }
    } else if (op == "next_idle_corps") {
        const std::int32_t pc = g_world->player_country();
        const std::int32_t cur_cid = g_world->selected_corps_id();
        std::vector<const ew4::global::GlobalCorps *> candidates;
        for (const auto &cr : g_world->corps()) {
            if (cr.country_id == pc && cr.ap_remaining > 0) {
                candidates.push_back(&cr);
            }
        }
        if (candidates.empty()) {
            for (const auto &cr : g_world->corps()) {
                if (cr.country_id == pc) {
                    candidates.push_back(&cr);
                }
            }
        }
        if (!candidates.empty()) {
            const ew4::global::GlobalCorps *chosen = candidates.front();
            for (std::size_t i = 0; i < candidates.size(); ++i) {
                if (candidates[i]->id == cur_cid) {
                    chosen = candidates[(i + 1) % candidates.size()];
                    break;
                }
            }
            const auto [u, v] =
                ew4::gles::GlesSceneBuilder::tile_center_uv(chosen->tile_id, g_world->width(), g_world->height());
            g_cam.focus_uv(u, v, std::max(g_cam.zoom, 44.0f));
            res = g_world->select_tile(chosen->tile_id);
            res.message = "调遣军团：" + chosen->name_zh + (chosen->commander_name.empty() ? "" : (" ★" + chosen->commander_name));
        } else {
            res = {false, "no_corps", "当前无可调动军团", 0};
        }
    } else if (op == "select_tile") {
        res = g_world->select_tile(a);
    } else if (op == "toggle_governor") {
        res = g_world->set_province_governor(a, b != 0, static_cast<ew4::global::GovernorFocus>(c));
        g_world->publish_snapshot();
    } else if (op == "set_budget") {
        res = g_world->set_country_governor_budget(g_world->player_country(), a, b);
        g_world->publish_snapshot();
    } else if (op == "declare_war") {
        res = g_world->declare_war(g_world->player_country(), a);
        g_world->publish_snapshot();
    } else if (op == "break_alliance") {
        res = g_world->break_alliance(g_world->player_country(), a);
        g_world->publish_snapshot();
    } else if (op == "sign_trade") {
        res = g_world->sign_treaty(ew4::global::TreatyKind::trade, g_world->player_country(), a, b > 0 ? b : 16, 0);
        g_world->publish_snapshot();
    } else if (op == "sign_access") {
        res = g_world->sign_treaty(ew4::global::TreatyKind::access, g_world->player_country(), a, b > 0 ? b : 12, 0);
        g_world->publish_snapshot();
    } else if (op == "sign_subsidy") {
        res = g_world->sign_treaty(ew4::global::TreatyKind::subsidy, g_world->player_country(), a, b > 0 ? b : 8,
                                   c > 0 ? c : 40);
        g_world->publish_snapshot();
    } else if (op == "create_corps") {
        res = g_world->create_corps(g_world->player_country(), a, {b > 0 ? b : 1}, c != 0, "");
        g_world->publish_snapshot();
    } else if (op == "overseas_deploy") {
        res = g_world->queue_overseas_deployment(g_world->player_country(), a, b > 0 ? b : 1);
        g_world->publish_snapshot();
    } else if (op == "clear_march") {
        if (auto *cr = g_world->find_corps_mut(a)) {
            cr->order_kind = ew4::global::CorpsOrderKind::idle;
            cr->target_tile = -1;
            cr->waypoints.clear();
            g_world->select_tile(cr->tile_id);
            res = {true, "cleared", "已取消军团自动行军指令", a};
        }
    } else if (op == "queue_recruit") {
        res = g_world->queue_recruitment(g_world->player_country(), a, b);
    } else if (op == "queue_ordnance") {
        const std::uint32_t uc = static_cast<std::uint32_t>(c);
        const std::uint8_t item_id = static_cast<std::uint8_t>(uc & 0xFFu);
        const std::int32_t qty = std::max<std::int32_t>(1, static_cast<std::int32_t>((uc >> 8) & 0xFFu));
        res = g_world->queue_ordnance(g_world->player_country(), a, b != 0, item_id, qty);
    } else if (op == "upgrade_arsenal") {
        res = g_world->upgrade_arsenal(g_world->player_country(), a);
    } else if (op == "assign_slot") {
        const std::uint32_t ub = static_cast<std::uint32_t>(b);
        const std::int32_t slot_idx = static_cast<std::int32_t>(ub & 0xFFu);
        const auto task = static_cast<ew4::global::ConvoySlotTask>((ub >> 8) & 0xFFu);
        const bool is_cons = ((ub >> 16) & 0xFFu) != 0u;
        const std::uint8_t item_id = static_cast<std::uint8_t>((ub >> 24) & 0xFFu);
        res = g_world->assign_corridor_slot(g_world->player_country(), a, slot_idx, task, c, is_cons, item_id);
    } else if (op == "reinforce_corps") {
        res = g_world->reinforce_corps_at_depot(a, b);
    } else if (op == "drill_corps") {
        res = g_world->drill_corps(a);
    } else if (op == "equip_ordnance") {
        res = g_world->equip_ordnance(a, static_cast<ew4::global::OrdnanceId>(b),
                                      static_cast<std::size_t>(std::max<std::int32_t>(0, c)));
    } else if (op == "load_consumable") {
        res = g_world->load_consumable(a, static_cast<ew4::global::ConsumableId>(b));
    } else if (op == "deploy_consumable") {
        res = g_world->deploy_field_consumable(a, b);
    } else if (op == "transfer_regalia") {
        res = g_world->transfer_regalia(a, b, static_cast<ew4::global::RegaliaId>(c));
    } else if (op == "set_naval_mission") {
        res = g_world->set_naval_mission(a, static_cast<ew4::global::NavalMission>(b));
    } else if (op == "advance_reform") {
        res = g_world->advance_reform(g_world->player_country(), static_cast<ew4::global::ReformTrack>(a));
    } else if (op == "play_card") {
        res = g_world->play_card_action(a, b, c);
    } else if (op == "set_protectorate") {
        res = g_world->set_protectorate_contract(a, b, (c & 1) != 0, (c & 2) != 0, (c & 4) != 0);
    }

    g_last_action_code = res.code;
    g_last_action_msg = res.message;
    return env->NewStringUTF(make_action_json(res.ok, res.code, res.message, res.value).c_str());
}

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalPeace(
    JNIEnv *env, jclass, jint war_id, jint recipient_country, jint reparations_gold, jint gold_per_turn,
    jint duration_rounds, jboolean force_access, jboolean propose_protectorate, jint protectorate_tribute_pct,
    jintArray ceded_provinces, jboolean apply) {
    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (!g_world) {
        return env->NewStringUTF(make_action_json(false, "no_world", "世界尚未初始化").c_str());
    }

    ew4::global::PeaceOffer offer;
    offer.war_id = war_id;
    offer.proposer_country = g_world->player_country();
    offer.recipient_country = recipient_country;
    offer.reparations_gold = reparations_gold;
    offer.gold_per_turn = gold_per_turn;
    offer.duration_rounds = duration_rounds > 0 ? duration_rounds : 12;
    offer.force_access = (force_access == JNI_TRUE);
    offer.propose_protectorate = (propose_protectorate == JNI_TRUE);
    offer.protectorate_tribute_pct = std::clamp<std::int32_t>(
        protectorate_tribute_pct > 0 ? protectorate_tribute_pct : 15, 5, 35);

    if (ceded_provinces != nullptr) {
        const jsize len = env->GetArrayLength(ceded_provinces);
        if (len > 0) {
            std::vector<jint> ids(static_cast<std::size_t>(len));
            env->GetIntArrayRegion(ceded_provinces, 0, len, ids.data());
            for (jint id : ids) {
                offer.ceded_provinces.push_back(static_cast<std::int32_t>(id));
            }
        }
    }

    const auto bd = g_world->evaluate_peace_offer(offer);
    if (apply == JNI_TRUE) {
        const auto res = g_world->apply_peace_treaty(offer);
        g_world->publish_snapshot();
        ++g_world_dirty_seq;
        ++g_dirty_seq;
        return env->NewStringUTF(serialize_peace_breakdown_json(bd, res.ok, res.code, res.message).c_str());
    }
    return env->NewStringUTF(serialize_peace_breakdown_json(bd, false, "evaluated", bd.summary_reason).c_str());
}

JNIEXPORT jintArray JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalMinimapPixels(JNIEnv *env, jclass,
                                                                                            jint out_w, jint out_h) {
    if (out_w <= 0 || out_h <= 0 || out_w > 512 || out_h > 256) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (!g_world || g_world->width() <= 0 || g_world->height() <= 0) {
        return nullptr;
    }

    const std::int32_t w = g_world->width();
    const std::int32_t h = g_world->height();
    const auto &tiles = g_world->tiles();
    const auto &countries = g_world->countries();
    std::vector<jint> pixels(static_cast<std::size_t>(out_w) * static_cast<std::size_t>(out_h));

    for (std::int32_t py = 0; py < out_h; ++py) {
        const std::int32_t ty = std::clamp((py * h) / out_h, 0, h - 1);
        for (std::int32_t px = 0; px < out_w; ++px) {
            const std::int32_t tx = std::clamp((px * w) / out_w, 0, w - 1);
            const auto &tile = tiles[static_cast<std::size_t>(ty) * static_cast<std::size_t>(w) +
                                     static_cast<std::size_t>(tx)];
            std::int32_t r = 52;
            std::int32_t g = 88;
            std::int32_t b = 122;
            if (!tile.is_land()) {
                if (tile.is_coastal()) {
                    r = 76;
                    g = 116;
                    b = 148;
                } else if (tile.on_sea_lane()) {
                    r = 88;
                    g = 126;
                    b = 158;
                }
            } else {
                const bool is_mt = (tile.terrain_id == static_cast<std::uint8_t>(ew4::global::GlobalTerrain::mountain));
                std::int32_t br = is_mt ? 112 : 148;
                std::int32_t bg = is_mt ? 102 : 136;
                std::int32_t bb = is_mt ? 84 : 104;
                const std::int32_t cid = tile.controller_country >= 0 ? tile.controller_country : tile.sovereign_country;
                if (cid >= 0 && static_cast<std::size_t>(cid) < countries.size()) {
                    const auto &fc = countries[static_cast<std::size_t>(cid)].fill_rgba;
                    br = (br * 28 + static_cast<std::int32_t>(fc[0]) * 72) / 100;
                    bg = (bg * 28 + static_cast<std::int32_t>(fc[1]) * 72) / 100;
                    bb = (bb * 28 + static_cast<std::int32_t>(fc[2]) * 72) / 100;
                    // Subtle coast outline ink along land-sea edges
                    if (tile.is_coastal()) {
                        br = (br * 80) / 100;
                        bg = (bg * 80) / 100;
                        bb = (bb * 80) / 100;
                    }
                }
                r = std::clamp(br, 0, 255);
                g = std::clamp(bg, 0, 255);
                b = std::clamp(bb, 0, 255);
            }
            pixels[static_cast<std::size_t>(py) * static_cast<std::size_t>(out_w) + static_cast<std::size_t>(px)] =
                static_cast<jint>((0xFFu << 24) | (static_cast<std::uint32_t>(r) << 16) |
                                  (static_cast<std::uint32_t>(g) << 8) | static_cast<std::uint32_t>(b));
        }
    }

    jintArray arr = env->NewIntArray(out_w * out_h);
    if (arr) {
        env->SetIntArrayRegion(arr, 0, out_w * out_h, pixels.data());
    }
    return arr;
}

static jlong compute_stamp_impl(bool include_camera) {
    std::size_t label_count = 0;
    {
        std::lock_guard<std::mutex> llock(g_labels_mutex);
        label_count = g_latest_labels.size();
    }
    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (!g_world) {
        return 0;
    }
    const auto snap = g_world->snapshot();
    std::uint64_t h = 0x9E3779B97F4A7C15ULL;
    auto mix = [&](std::uint64_t v) {
        h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
    };
    mix(g_world_dirty_seq.load(std::memory_order_relaxed));
    mix(snap ? snap->version : 0ULL);
    mix(static_cast<std::uint64_t>(g_world->player_country() + 10));
    mix(static_cast<std::uint64_t>(g_world->selected_tile() + 100));
    mix(static_cast<std::uint64_t>(g_world->selected_corps_id()));
    mix(static_cast<std::uint64_t>(label_count > 0 ? 1 : 0));
    if (include_camera) {
        mix(g_dirty_seq.load(std::memory_order_relaxed));
        mix(static_cast<std::uint64_t>(std::llround(g_cam.cam_u * 4096.0f)));
        mix(static_cast<std::uint64_t>(std::llround(g_cam.cam_v * 4096.0f)));
        mix(static_cast<std::uint64_t>(std::llround(g_cam.zoom * 1024.0f)));
        mix(static_cast<std::uint64_t>(g_cam.viewport_w));
        mix(static_cast<std::uint64_t>(g_cam.viewport_h));
    }
    return static_cast<jlong>(h == 0ULL ? 1ULL : h);
}

JNIEXPORT jlong JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalDirtyStamp(JNIEnv *, jclass) {
    return compute_stamp_impl(true);
}

JNIEXPORT jlong JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalWorldStamp(JNIEnv *, jclass) {
    return compute_stamp_impl(false);
}

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalLabelsJson(JNIEnv *env, jclass) {
    std::vector<ew4::gles::ProjectedMapLabel> labels_copy;
    {
        std::lock_guard<std::mutex> llock(g_labels_mutex);
        labels_copy = g_latest_labels;
    }

    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (!g_world) {
        return env->NewStringUTF("{\"ok\":false}");
    }
    const std::string json = build_labels_json_locked(*g_world, g_cam, labels_copy);
    return env->NewStringUTF(json.c_str());
}

JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_GlesGlobalBridge_nativeGlobalStateJson(JNIEnv *env, jclass,
                                                                                     jboolean include_details) {
    std::vector<ew4::gles::ProjectedMapLabel> labels_copy;
    {
        std::lock_guard<std::mutex> llock(g_labels_mutex);
        labels_copy = g_latest_labels;
    }

    std::lock_guard<std::mutex> lock(g_state_mutex);
    if (!g_world) {
        return env->NewStringUTF("{\"ready\":false}");
    }
    const std::string json =
        build_state_json_locked(*g_world, g_cam, labels_copy, include_details == JNI_TRUE, g_last_action_msg);
    return env->NewStringUTF(json.c_str());
}

} // extern "C"
