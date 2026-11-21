#pragma once

namespace ew4::gles::shaders {

inline constexpr const char *kFullscreenQuadVert = R"GLSL(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
out vec2 v_ndc;
void main() {
    v_ndc = a_pos;
    gl_Position = vec4(a_pos, 0.0, 1.0);
}
)GLSL";

// Real-time Victoria 3 / EW6 Cartographic De-gridded Shader:
// - 2048x1024 elevation NW hillshade + moisture biomes + bathymetry coast SDF + animated surf & rivers
// - GL_RG8UI texelFetch exact Voronoi hex sovereign/controller lookup + fwidth AA dual borders + 45deg occupation stripes
// - 3-tier dynamic semantic blend + whisper-quiet tactical hex lines + outer boundary movement contour
inline constexpr const char *kCartographicMapFrag = R"GLSL(#version 300 es
precision highp float;
precision highp usampler2D;

in vec2 v_ndc;
out vec4 fragColor;

uniform sampler2D u_relief_tex;
uniform sampler2D u_paper_tex;
uniform usampler2D u_owner_tex;
uniform usampler2D u_state_tex;

uniform vec2 u_cam_uv;      // center u [0,1), v [0,1]
uniform vec2 u_view_span;   // full viewport span in uv
uniform vec2 u_map_size;    // vec2(width, height)
uniform float u_zoom_t;     // 0=global atlas, 0.5=theater, 1.0=tactical
uniform float u_time;

uniform vec4 u_country_fill[48];
uniform vec4 u_country_border[48];
uniform int u_player_country;

vec2 wrap_uv(vec2 uv) {
    return vec2(fract(uv.x), clamp(uv.y, 0.0005, 0.9995));
}

// Compute exact Voronoi closest (id1) and 2nd/3rd nearest hex cells + distances in odd-r cylindrical hex grid
void eval_hex_voronoi(vec2 uv, out ivec2 c1, out ivec2 c2, out ivec2 c3, out float e12, out float e13, out float d1_hex) {
    int W = int(u_map_size.x);
    int H = int(u_map_size.y);
    float hx = fract(uv.x) * u_map_size.x;
    float hy = uv.y * float(H - 1);
    int br = int(floor(hy));

    float d1 = 1e6, d2 = 1e6, d3 = 1e6;
    ivec2 b1 = ivec2(0), b2 = ivec2(0), b3 = ivec2(0);

    for (int dr = -1; dr <= 2; ++dr) {
        int r = clamp(br + dr, 0, H - 1);
        float shift = ((r & 1) != 0) ? 0.5 : 0.0;
        int bc = int(floor(hx - shift));
        for (int dc = -1; dc <= 2; ++dc) {
            int col_raw = bc + dc;
            int c_mod = ((col_raw % W) + W) % W;
            vec2 center = vec2(float(col_raw) + shift, float(r));
            vec2 delta = vec2(hx - center.x, (hy - center.y) * 1.1547005);
            float dist = length(delta);
            if (dist < d1) {
                d3 = d2; b3 = b2;
                d2 = d1; b2 = b1;
                d1 = dist; b1 = ivec2(c_mod, r);
            } else if (dist < d2) {
                d3 = d2; b3 = b2;
                d2 = dist; b2 = ivec2(c_mod, r);
            } else if (dist < d3) {
                d3 = dist; b3 = ivec2(c_mod, r);
            }
        }
    }
    c1 = b1; c2 = b2; c3 = b3;
    e12 = (d2 - d1) * 0.5;
    e13 = (d3 - d1) * 0.5;
    d1_hex = d1;
}

float hash21(vec2 p) {
    p = fract(p * vec2(234.34, 435.345));
    p += dot(p, p + 34.23);
    return fract(p.x * p.y);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

void main() {
    vec2 raw_uv = u_cam_uv + vec2(v_ndc.x, -v_ndc.y) * 0.5 * u_view_span;

    // Gentle polar border vignette outside [-55, +71] latitude
    if (raw_uv.y < 0.0 || raw_uv.y > 1.0) {
        fragColor = vec4(0.055, 0.11, 0.17, 1.0);
        return;
    }

    vec2 uv = wrap_uv(raw_uv);
    vec4 relief = texture(u_relief_tex, uv);
    float elev = relief.r;
    float moist = relief.g;
    float sdf = relief.b;      // <0.5 ocean, 0.5 coast, >0.5 land
    float vec_ch = relief.a;   // >0.515 river, <0.485 sea lane

    // Procedural rocky alpine ridge detail for crisp jagged peaks instead of smooth Gaussian ovals
    float ridge_n1 = 1.0 - abs(noise2(uv * vec2(520.0, 260.0)) * 2.0 - 1.0);
    float ridge_n2 = 1.0 - abs(noise2(uv * vec2(1280.0, 640.0)) * 2.0 - 1.0);
    float ridge_n3 = 1.0 - abs(noise2(uv * vec2(2600.0, 1300.0)) * 2.0 - 1.0);
    float ridge_crest = ridge_n1 * 0.52 + ridge_n2 * 0.32 + ridge_n3 * 0.16;
    float mtn_factor = smoothstep(0.30, 0.65, elev);
    float elev_ridged = clamp(elev + (ridge_crest - 0.42) * 0.30 * mtn_factor, 0.0, 1.0);

    // Clean 3D NW hillshade from relief heightfield + ridge slope
    vec2 texel = vec2(1.0 / 2048.0, 1.0 / 1024.0);
    float hL = texture(u_relief_tex, wrap_uv(uv - vec2(texel.x, 0.0))).r;
    float hR = texture(u_relief_tex, wrap_uv(uv + vec2(texel.x, 0.0))).r;
    float hU = texture(u_relief_tex, wrap_uv(uv - vec2(0.0, texel.y))).r;
    float hD = texture(u_relief_tex, wrap_uv(uv + vec2(0.0, texel.y))).r;
    float r_dx = (noise2((uv + vec2(texel.x * 0.5, 0.0)) * vec2(1280.0, 640.0)) -
                  noise2((uv - vec2(texel.x * 0.5, 0.0)) * vec2(1280.0, 640.0))) * (0.04 + 0.24 * mtn_factor);
    float r_dy = (noise2((uv + vec2(0.0, texel.y * 0.5)) * vec2(1280.0, 640.0)) -
                  noise2((uv - vec2(0.0, texel.y * 0.5)) * vec2(1280.0, 640.0))) * (0.04 + 0.24 * mtn_factor);
    vec3 normal = normalize(vec3((hL - hR) * 7.5 - r_dx, (hU - hD) * 7.5 - r_dy, 0.42));
    vec3 sun_dir = normalize(vec3(-0.62, -0.56, 0.55));
    float hillshade = clamp(dot(normal, sun_dir) * 0.55 + 0.64, 0.52, 1.24);

    // Authentic EW4 Ground Canvas (visual/map_pt.pkm tiled at exact hex proportion)
    vec3 map_pt_hires = texture(u_paper_tex, uv * vec2(112.0, 56.0)).rgb;
    vec3 map_pt_macro = texture(u_paper_tex, uv * vec2(28.0, 14.0)).rgb;
    vec3 map_pt = mix(map_pt_macro, map_pt_hires, smoothstep(0.08, 0.45, u_zoom_t));
    float pt_luma = dot(map_pt, vec3(0.3333));
    float canvas_grain = clamp(1.0 + (pt_luma - 0.78) * 1.15, 0.84, 1.16);

    // 1. Valve-SDF Screen-Space Sharp Coastlines & Bathymetric Ocean (EW4 #446889 + 3D dark-slate coastal bevel)
    float coast_micro = (noise2(uv * vec2(960.0, 480.0)) - 0.5) * 0.0025;
    float sdf_smooth = sdf + coast_micro;
    float coast_aa = max(0.0008, fwidth(sdf_smooth) * 1.25);
    float land_mask = smoothstep(0.500 - coast_aa, 0.500 + coast_aa, sdf_smooth);
    float coast_bevel = smoothstep(0.500 - coast_aa * 5.5, 0.500 - coast_aa * 0.5, sdf_smooth) * (1.0 - land_mask);
    float shelf = smoothstep(0.12, 0.498, sdf_smooth);
    vec3 ocean_deep  = vec3(0.205, 0.335, 0.460);
    vec3 ocean_mid   = vec3(0.267, 0.408, 0.537); // Authentic EW4 #446889
    vec3 ocean_shelf = vec3(0.330, 0.488, 0.602);
    vec3 ocean_col   = mix(ocean_deep, ocean_mid, smoothstep(0.04, 0.42, shelf));
    ocean_col = mix(ocean_col, ocean_shelf, pow(shelf, 2.2));
    ocean_col *= mix(0.95, 1.05, clamp((pt_luma - 0.78) * 2.0 + 0.5, 0.0, 1.0));
    ocean_col = mix(ocean_col, vec3(0.12, 0.19, 0.25), coast_bevel * 0.76);

    // Subtle Animated Maritime Sea Lanes (decoded from alpha < 0.48 in sea)
    float lane_str = clamp((0.492 - vec_ch) * 3.8, 0.0, 1.0) * (1.0 - land_mask);
    float convoy_dash = smoothstep(0.35, 0.65, fract((uv.x + uv.y) * 95.0 - u_time * 0.45));
    ocean_col = mix(ocean_col, vec3(0.86, 0.76, 0.50), lane_str * (0.14 + 0.18 * convoy_dash));

    // 2. Clean Original EW4 map_pt.pkm Land Base + 3D Relief Shading + Subtle Alpine Ridge Highlights
    vec3 terrain_col = map_pt * (0.88 + 0.16 * hillshade);
    float rock_mask = smoothstep(0.52, 0.74, elev_ridged);
    vec3 rock_col = mix(vec3(0.46, 0.45, 0.42), vec3(0.74, 0.71, 0.65), clamp((hillshade - 0.52) * 1.4, 0.0, 1.0));
    terrain_col = mix(terrain_col, rock_col * canvas_grain, rock_mask * 0.42);
    float lat_snow = smoothstep(0.08, 0.02, uv.y);
    float snow_mask = smoothstep(0.76, 0.90, elev_ridged + lat_snow * 0.20);
    terrain_col = mix(terrain_col, vec3(0.91, 0.93, 0.96) * clamp(hillshade, 0.80, 1.10), snow_mask * 0.45);
    vec3 land_col = terrain_col;

    // 3. Domain-Warped Voronoi Frontier Lookup + Authentic EW4 Luminous Country Glazes
    vec2 border_warp = vec2(
        noise2(uv * vec2(280.0, 140.0)) - 0.5,
        noise2(uv * vec2(280.0, 140.0) + vec2(19.7, 41.3)) - 0.5
    ) * vec2(0.72 / 768.0, 0.72 / 384.0);
    ivec2 c1, c2, c3;
    float e12, e13, d1_hex;
    eval_hex_voronoi(wrap_uv(uv + border_warp), c1, c2, c3, e12, e13, d1_hex);

    uvec2 o1 = texelFetch(u_owner_tex, c1, 0).rg;
    uvec2 o2 = texelFetch(u_owner_tex, c2, 0).rg;
    uvec2 o3 = texelFetch(u_owner_tex, c3, 0).rg;
    uint st1 = texelFetch(u_state_tex, c1, 0).r;
    uint st2 = texelFetch(u_state_tex, c2, 0).r;
    uint st3 = texelFetch(u_state_tex, c3, 0).r;

    int sov1 = int(o1.r) - 1;
    int ctrl1 = int(o1.g) - 1;
    int sov2 = int(o2.r) - 1;
    int ctrl2 = int(o2.g) - 1;
    int sov3 = int(o3.r) - 1;
    int ctrl3 = int(o3.g) - 1;

    // Fallback for coastal land pixels or narrow peninsulas whose nearest hex centers are water
    int eff_sov = (sov1 >= 0) ? sov1 : ((sov2 >= 0) ? sov2 : sov3);
    int eff_ctrl = (ctrl1 >= 0) ? ctrl1 : ((ctrl2 >= 0) ? ctrl2 : ctrl3);
    if (eff_sov < 0 && land_mask > 0.20) {
        ivec2 tsz = textureSize(u_owner_tex, 0);
        for (int k = 0; k < 4 && eff_sov < 0; ++k) {
            ivec2 d = (k == 0) ? ivec2(2, 0) : ((k == 1) ? ivec2(-2, 0) : ((k == 2) ? ivec2(0, 2) : ivec2(0, -2)));
            ivec2 cn = ivec2((c1.x + d.x + tsz.x) % tsz.x, clamp(c1.y + d.y, 0, tsz.y - 1));
            uvec2 on = texelFetch(u_owner_tex, cn, 0).rg;
            if (int(on.r) - 1 >= 0) {
                eff_sov = int(on.r) - 1;
                eff_ctrl = int(on.g) - 1;
            }
        }
    }

    float fw = clamp(u_view_span.x * 0.48, 0.010, 0.032);

    if (land_mask > 0.25 && eff_sov >= 0 && eff_sov < 48) {
        vec3 fill_sov = u_country_fill[eff_sov].rgb;
        float wash_strength = mix(0.40, 0.24, smoothstep(0.10, 0.45, u_zoom_t));

        float min_edge_sov = 1.0;
        bool diff2 = (sov1 >= 0 && sov2 >= 0 && sov1 != sov2);
        bool diff3 = (sov1 >= 0 && sov3 >= 0 && sov1 != sov3);
        if (diff2 && diff3) {
            min_edge_sov = min(min(e12, e13), (e12 * e13) / max(0.004, e12 + e13) * 1.65);
        } else {
            if (diff2) min_edge_sov = min(min_edge_sov, e12);
            if (diff3) min_edge_sov = min(min_edge_sov, e13);
        }

        // Authentic EW4 country glaze + crisp inner border band
        float border_proximity = 1.0 - smoothstep(0.02, 0.24, min_edge_sov);
        float final_tint_alpha = max(wash_strength, border_proximity * 0.42);
        land_col = mix(land_col, fill_sov * canvas_grain, final_tint_alpha);

        // Wartime Military Occupation Diagonal Stripes where controller != sovereign!
        if (eff_ctrl >= 0 && eff_ctrl < 48 && eff_ctrl != eff_sov) {
            float stripe_coord = (uv.x * 2.0 + uv.y) * 420.0;
            float hatch = smoothstep(0.42, 0.58, abs(fract(stripe_coord) - 0.5) * 2.0);
            vec3 fill_ctrl = u_country_fill[eff_ctrl].rgb;
            land_col = mix(land_col, fill_ctrl, (1.0 - hatch) * 0.38);
        }

        // Crisp National Frontier Ink Line
        if (diff2 || diff3) {
            vec3 bcol = u_country_border[eff_sov].rgb;
            float ink_w = mix(0.036, 0.022, u_zoom_t);
            float ink_mask = 1.0 - smoothstep(ink_w - fw, ink_w + fw, min_edge_sov);
            land_col = mix(land_col, bcol * 0.55, ink_mask * 0.80);
        }

        // Inner front-line crimson highlight when neighboring controllers differ across war/occupation line
        float min_edge_ctrl = 1.0;
        if (ctrl1 >= 0 && ctrl2 >= 0 && ctrl1 != ctrl2) min_edge_ctrl = min(min_edge_ctrl, e12);
        if (ctrl1 >= 0 && ctrl3 >= 0 && ctrl1 != ctrl3) min_edge_ctrl = min(min_edge_ctrl, e13);
        if (min_edge_ctrl < min_edge_sov) {
            float front_mask = 1.0 - smoothstep(0.026, 0.026 + fw, min_edge_ctrl);
            land_col = mix(land_col, vec3(0.88, 0.24, 0.18), front_mask * 0.80);
        }
    }

    // 4. Valve-SDF Razor-Sharp 3D-Banked EW4 Rivers (#446889 water + dark-slate riverbank bevel)
    float river_aa = max(0.0015, fwidth(vec_ch) * 1.35);
    float river_core = smoothstep(0.592 - river_aa, 0.592 + river_aa, vec_ch) * land_mask;
    float river_bank = clamp(smoothstep(0.562 - river_aa, 0.562 + river_aa, vec_ch) * land_mask - river_core, 0.0, 1.0);
    land_col = mix(land_col, vec3(0.16, 0.22, 0.28), river_bank * 0.72);
    land_col = mix(land_col, vec3(0.267, 0.408, 0.537), river_core * 0.95);

    // Combine Ocean and Land across razor-sharp Valve-SDF coastline + dark coastal ink line
    float shore_ink = exp(-pow((sdf_smooth - 0.500) / max(0.0020, coast_aa * 1.4), 2.0));
    vec3 base_col = mix(ocean_col, land_col, land_mask);
    base_col = mix(base_col, vec3(0.14, 0.19, 0.24), shore_ink * 0.68);

    // No noisy honeycomb grid in normal view (pure San10 continuous landscape!)

    // 4. Clean EW4 Tactical Overlays from u_state_tex (no noisy supply rings)
    bool r1 = (st1 & 1u) != 0u;
    if (r1) {
        base_col = mix(base_col, vec3(0.38, 0.88, 0.64), 0.11);
    }
    if ((st1 & 2u) != 0u) {
        float rad_atk = smoothstep(0.45, 0.12, d1_hex);
        float pulse = 0.72 + 0.28 * sin(u_time * 4.5);
        base_col = mix(base_col, vec3(0.92, 0.24, 0.20), rad_atk * 0.28 * pulse);
    }
    if ((st1 & 4u) != 0u) {
        float sel_halo = exp(-pow((d1_hex - 0.34) * 8.0, 2.0));
        float sel_core = smoothstep(0.45, 0.08, d1_hex) * 0.14;
        base_col = mix(base_col, vec3(0.98, 0.88, 0.36), clamp(sel_core + sel_halo * 0.72, 0.0, 0.85));
    }
    if ((st1 & 8u) != 0u) {
        base_col = mix(base_col, vec3(0.95, 0.80, 0.38), 0.14);
    }
    // 5. Abatis marker + Smooth Voronoi-Blended Fog-of-War Veil (eliminates hard blocky sea fog)
    if ((st1 & 16u) != 0u) {
        float bar_ring = smoothstep(0.24, 0.33, d1_hex) * (1.0 - smoothstep(0.36, 0.45, d1_hex));
        base_col = mix(base_col, vec3(0.76, 0.60, 0.30), 0.18 + bar_ring * 0.52);
    }
    float f1 = ((st1 & 32u) != 0u) ? 1.0 : 0.0;
    float f2 = ((st2 & 32u) != 0u) ? 1.0 : 0.0;
    float f3 = ((st3 & 32u) != 0u) ? 1.0 : 0.0;
    float w12 = 1.0 - smoothstep(0.0, 0.28, e12);
    float w13 = 1.0 - smoothstep(0.0, 0.28, e13);
    float smooth_fog = clamp((f1 + 0.5 * w12 * (f2 - f1) + 0.5 * w13 * (f3 - f1)), 0.0, 1.0);
    if (smooth_fog > 0.01) {
        float fog_luma = dot(base_col, vec3(0.299, 0.587, 0.114));
        vec3 warm_mist = vec3(fog_luma) * vec3(0.98, 0.94, 0.86);
        float fog_strength = mix(0.10, 0.22, land_mask) * smooth_fog;
        base_col = mix(base_col, warm_mist, fog_strength);
    }

    // Gentle optical vignette preserving bright edge legibility
    float vig = 1.0 - dot(v_ndc * vec2(0.45, 0.55), v_ndc * vec2(0.45, 0.55)) * 0.12;
    fragColor = vec4(base_col * vig, 1.0);
}
)GLSL";

// Instanced 2.5D Sprite Quad + Soft Elliptical Contact Shadow + Heraldic Selection Glow
inline constexpr const char *kSpriteInstVert = R"GLSL(#version 300 es
precision highp float;

layout(location = 0) in vec2 a_corner;   // [-0.5, +0.5]^2
layout(location = 1) in vec4 a_uv_size;  // (u, v, size_u, wrapped_shift)
layout(location = 2) in vec4 a_atlas_rect; // (u0, v0, u1, v1) in sprite sheet
layout(location = 3) in vec4 a_meta;     // (flags, country_r, country_g, country_b)

uniform vec2 u_cam_uv;
uniform vec2 u_view_span;

out vec2 v_tex_uv;
out vec2 v_local;
out vec4 v_meta;

void main() {
    float du = (a_uv_size.x + a_uv_size.w) - u_cam_uv.x;
    if (du > 0.5) du -= 1.0;
    else if (du < -0.5) du += 1.0;
    float dv = a_uv_size.y - u_cam_uv.y;
    vec2 center_ndc = vec2(du / u_view_span.x, -dv / u_view_span.y) * 2.0;

    float aspect_world = u_view_span.x * 2.0 / max(0.001, u_view_span.y);
    float half_ndc_x = (a_uv_size.z / u_view_span.x);
    float half_ndc_y = half_ndc_x * aspect_world;

    // Slight upward offset so base of 2.5D miniature sits squarely on hex center!
    vec2 pos = center_ndc + vec2(a_corner.x * half_ndc_x * 2.0, (a_corner.y + 0.14) * half_ndc_y * 2.0);
    gl_Position = vec4(pos, 0.0, 1.0);

    vec2 t = a_corner + vec2(0.5, 0.5);
    v_tex_uv = mix(a_atlas_rect.xy, a_atlas_rect.zw, vec2(t.x, 1.0 - t.y));
    v_local = a_corner;
    v_meta = a_meta;
}
)GLSL";

inline constexpr const char *kSpriteInstFrag = R"GLSL(#version 300 es
precision highp float;

in vec2 v_tex_uv;
in vec2 v_local;
in vec4 v_meta;

out vec4 fragColor;

uniform sampler2D u_sprite_atlas;
uniform float u_time;

void main() {
    vec4 tex = texture(u_sprite_atlas, v_tex_uv);

    // Grounded elliptical contact shadow near sprite feet (v_local.y in [-0.45, -0.15])
    vec2 sh_p = vec2(v_local.x * 2.4, (v_local.y + 0.30) * 5.6);
    float shadow = (1.0 - smoothstep(0.25, 1.0, length(sh_p))) * 0.42;

    // Optional champagne-gold selection ring underneath selected corps/hub
    float ring = 0.0;
    if (int(v_meta.x) % 2 == 1) {
        float rr = length(vec2(v_local.x * 2.1, (v_local.y + 0.30) * 4.4));
        ring = smoothstep(0.68, 0.80, rr) * (1.0 - smoothstep(0.84, 0.96, rr)) * (0.78 + 0.22 * sin(u_time * 4.0));
    }

    vec3 shadow_col = mix(vec3(0.05, 0.05, 0.06), vec3(0.95, 0.80, 0.36), ring);
    float ground_alpha = max(shadow, ring * 0.88);
    vec3 col = mix(shadow_col, tex.rgb, tex.a);
    float out_a = clamp(tex.a + ground_alpha * (1.0 - tex.a), 0.0, 1.0);
    if (out_a < 0.02) {
        discard;
    }
    fragColor = vec4(col, out_a);
}
)GLSL";

// Smooth Champagne-Gold March Route Line Ribbon Shader
inline constexpr const char *kLineRibbonVert = R"GLSL(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_uv;
uniform vec2 u_cam_uv;
uniform vec2 u_view_span;
void main() {
    float du = a_uv.x - u_cam_uv.x;
    if (du > 0.5) du -= 1.0;
    else if (du < -0.5) du += 1.0;
    float dv = a_uv.y - u_cam_uv.y;
    vec2 ndc = vec2(du / u_view_span.x, -dv / u_view_span.y) * 2.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)GLSL";

inline constexpr const char *kLineRibbonFrag = R"GLSL(#version 300 es
precision highp float;
uniform vec4 u_color;
out vec4 fragColor;
void main() {
    fragColor = u_color;
}
)GLSL";

} // namespace ew4::gles::shaders
