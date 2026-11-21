#pragma once
#include "global/global_world.hpp"
#include "gles/gles_scene.hpp"
#include <string_view>

namespace ew4::world_ui {
void append_json_escaped(std::string &out, std::string_view sv);
void append_float(std::string &out, float v);
void append_int(std::string &out, std::int64_t v);
std::string make_action_json(bool ok, std::string_view code, std::string_view msg, std::int32_t value = 0);
std::string serialize_peace_breakdown_json(const ew4::global::PeaceOfferBreakdown &bd, bool applied,
                                           std::string_view apply_code, std::string_view apply_msg);
void append_overlay_json_fields(std::string &out, const ew4::global::GlobalWorld &w, const ew4::gles::CameraState &cam,
                                const std::vector<ew4::gles::ProjectedMapLabel> &labels);
std::string build_labels_json_locked(const ew4::global::GlobalWorld &w, const ew4::gles::CameraState &cam,
                                     const std::vector<ew4::gles::ProjectedMapLabel> &labels);
std::string build_state_json_locked(const ew4::global::GlobalWorld &w, const ew4::gles::CameraState &cam,
                                    const std::vector<ew4::gles::ProjectedMapLabel> &labels, bool include_details, std::string_view last_action_message);
void append_selected_tile(std::string& out, const ew4::global::GlobalWorld& w,
                          const ew4::global::GlobalRenderSnapshot* snap);
void append_world_details(std::string& out, const ew4::global::GlobalWorld& w, int player_cid);
} // namespace ew4::world_ui
