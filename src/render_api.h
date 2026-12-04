#ifndef RENDER_API_H
#define RENDER_API_H

#include "render.h"

// The renderer interface as data, so a second backend can be linked beside the
// first and chosen at boot. Private to render.c and the backends: game code
// keeps calling the render_* functions in render.h and knows nothing about it.
//
// ONE list, four expansions - the table's fields, each backend's table, each
// backend's prototypes, and the public wrappers in render.c. SHADER_SOURCE
// taught this project what a hand-synced list costs; an entry point added to
// render.h and forgotten here will not COMPILE, rather than leaving a NULL in
// the table and crashing on the frame that first touches it.
//
// The wrappers really are generated (render.c, at the foot). They were written
// out by hand until 2026-09-21 while this comment claimed otherwise, and the
// difference showed up the first time an entry point was added: every backend
// compiled and the LINK failed, naming a wrapper nobody had written.
//
//   X (name, ret, params, args)  - returns a value
//   XV(name,      params, args)  - returns void, so the wrapper does not
//                                  "return" a void expression
//
// `name` is the entry point minus its render_ prefix.
#define RENDER_API_LIST(X, XV) \
	XV(init,                   (vec2i_t screen_size), (screen_size)) \
	XV(cleanup,                (void), ()) \
	XV(set_screen_size,        (vec2i_t size), (size)) \
	XV(set_resolution,         (render_resolution_t res), (res)) \
	XV(set_post_effect,        (render_post_effect_t post), (post)) \
	XV(set_enhanced,           (bool enabled), (enabled)) \
	XV(set_bloom,              (bool enabled), (enabled)) \
	XV(set_emissive,           (bool enabled), (enabled)) \
	XV(set_ssao,               (bool enabled), (enabled)) \
	XV(set_ship_lighting,      (bool enabled), (enabled)) \
	XV(set_fog,                (bool enabled), (enabled)) \
	XV(capture_sky,            (void), ()) \
	XV(set_fog_gate,           (float open), (open)) \
	XV(set_sky_fade,           (bool enabled), (enabled)) \
	XV(set_sky_blur,           (float rows), (rows)) \
	XV(set_speed_fx,           (bool enabled), (enabled)) \
	XV(set_speed_override,     (float amount), (amount)) \
	XV(set_light_shafts,       (bool enabled), (enabled)) \
	XV(set_light_shaft_source, (vec2_t screen_uv, float amount), (screen_uv, amount)) \
	XV(set_shaft_override,     (float amount), (amount)) \
	XV(set_light_debug,        (int mode), (mode)) \
	XV(set_ssao_debug,         (bool enabled), (enabled)) \
	XV(screenshot,             (const char *path), (path)) \
	XV(set_reconstruction,     (render_recon_t mode), (mode)) \
	XV(set_reconstruction_auto, (void), ()) \
	X (reconstruction,         render_recon_t, (void), ()) \
	X (edr_headroom,           float, (void), ()) \
	X (gpu_time_ms,            float, (void), ()) \
	XV(debug_remint_scalers,   (void), ()) \
	X (size,                   vec2i_t, (void), ()) \
	XV(frame_prepare,          (void), ()) \
	XV(scene_post,             (void), ()) \
	XV(frame_end,              (void), ()) \
	X (frame_get_stats,        const render_stats_t*, (void), ()) \
	XV(set_view,               (vec3_t pos, vec3_t angles), (pos, angles)) \
	XV(set_view_2d,            (void), ()) \
	XV(set_model_mat,          (mat4_t *m), (m)) \
	XV(set_prev_model_mat,     (mat4_t *m), (m)) \
	XV(set_reactive,           (float amount), (amount)) \
	XV(set_remaster,           (bool enabled), (enabled)) \
	X (remaster,               bool, (void), ()) \
	XV(set_content_pack,       (bool present), (present)) \
	X (photoreal,              bool, (void), ()) \
	XV(set_indoor,             (bool on), (on)) \
	XV(set_live_screens,       (const int16_t *textures, int count), (textures, count)) \
	X (indoor,                 bool, (void), ()) \
	XV(set_cinematic,          (bool enabled), (enabled)) \
	X (cinematic,              bool, (void), ()) \
	X (draw_distance,          float, (void), ()) \
	X (display_emissive,       float, (float level, float room), (level, room)) \
	X (display_irradiance,     float, (float level), (level)) \
	XV(set_exposure_interior,  (float roofed, float day_ev, float night_ev), (roofed, day_ev, night_ev)) \
	XV(set_track_class,        (int cls), (cls)) \
	XV(set_cartoon_road,       (const float *deck, const float *kerb_a, const float *kerb_b, float band), (deck, kerb_a, kerb_b, band)) \
	XV(set_cartoon_arrows,     (const float *arrows, int count), (arrows, count)) \
	X (ab_off_for,             bool, (const char *feature), (feature)) \
	XV(set_world_geometry,     (const vec3_t *verts, int tri_count), (verts, tri_count)) \
	XV(set_world_surfaces,     (const uint16_t *textures, const rgba_t *colors, const uint8_t *road, const vec2_t *uv, int tri_count), (textures, colors, road, uv, tri_count)) \
	XV(mark_world_moving,      (int first, int count), (first, count)) \
	XV(set_gi_detail,          (const vec3_t *mins, const vec3_t *maxs, int count), (mins, maxs, count)) \
	XV(set_reference,          (bool on), (on)) \
	X (reference_samples,      int, (void), ()) \
	XV(gi_probe_check,         (const vec3_t *points, int count, int spp), (points, count, spp)) \
	XV(set_effect,             (float emissive, float lit, float soft), (emissive, lit, soft)) \
	XV(set_point_lights,       (const render_point_light_t *lights, int count), (lights, count)) \
	XV(set_spot_lights,        (const render_spot_light_t *lights, int count), (lights, count)) \
	XV(set_terrain,            (const tris_t *tris, int count, const uint16_t *textures), (tris, count, textures)) \
	XV(draw_terrain,           (void), ()) \
	XV(set_world_cards,        (const tris_t *tris, int count, const uint16_t *textures), (tris, count, textures)) \
	XV(set_terrain_prepass,    (bool on), (on)) \
	XV(set_terrain_snow,       (bool on), (on)) \
	XV(set_surface_hue,        (bool on), (on)) \
	XV(set_baked_light,      (float k, float keep), (k, keep)) \
	X (headlamps,              bool, (void), ()) \
	XV(set_depth_bias,         (float units), (units)) \
	XV(set_antialiasing,       (int mode), (mode)) \
	XV(set_dynamic_sharpen,    (bool on), (on)) \
	XV(set_render_scale,       (int index), (index)) \
	XV(set_visuals,            (int tier), (tier)) \
	XV(set_dynamic_resolution, (int target_fps), (target_fps)) \
	XV(set_motion_blur,        (int mode), (mode)) \
	XV(set_cinematic_look,     (int lens, int grain, int grade, int paper_white, int blacks, int reflections, int wide), (lens, grain, grade, paper_white, blacks, reflections, wide)) \
	XV(set_wetness,            (float wetness), (wetness)) \
	XV(set_rain,               (float amount, float speed_mps), (amount, speed_mps)) \
	XV(set_slope_grass,        (int cliff_texture, int grass_texture), (cliff_texture, grass_texture)) \
	XV(set_grass_detail,       (float strength), (strength)) \
	XV(set_fields,             (float strength, float size_m, uint32_t seed, int ground_texture), (strength, size_m, seed, ground_texture)) \
	XV(set_grade,              (const float *day, const float *night), (day, night)) \
	XV(set_cartoon,            (const float *look, int count), (look, count)) \
	XV(set_heat_sources,       (const render_heat_t *sources, int count), (sources, count)) \
	XV(set_focus,              (float distance, float strength), (distance, strength)) \
	XV(set_focus_keepouts,     (const float *rects, const float *feather, int count), (rects, feather, count)) \
	XV(set_photo,              (bool on), (on)) \
	XV(set_texture_emission_night, (uint16_t texture_index, float strength), (texture_index, strength)) \
	XV(set_glint_emitters,     (const render_glint_t *emitters, int count), (emitters, count)) \
	XV(smoke_half_begin,       (void), ()) \
	XV(smoke_half_end,         (void), ()) \
	XV(set_jet_lights,         (const render_jet_t *jets, int count), (jets, count)) \
	XV(set_calibration,        (float black_gamma, float peak), (black_gamma, peak)) \
	XV(draw_calibration,       (int mode, float paper_white), (mode, paper_white)) \
	XV(set_shield_volumes,     (const render_shield_t *shields, int count, const float *planes, int plane_count), (shields, count, planes, plane_count)) \
	X (register_shadow_model,  int, (const vec3_t *verts, int tri_count), (verts, tri_count)) \
	XV(set_shadow_model_surfaces, (int model, const uint16_t *tex, const rgba_t *col, int tri_count, int owner), (model, tex, col, tri_count, owner)) \
	XV(set_shadow_instances,   (const render_shadow_instance_t *instances, int count), (instances, count)) \
	XV(set_scene_shadow_instances, (const render_shadow_instance_t *instances, int count), (instances, count)) \
	X (sun_shadow,             bool, (void), ()) \
	X (depth_prepass_begin,    bool, (void), ()) \
	XV(depth_prepass_end,      (void), ()) \
	X (director_begin,         bool, (vec3_t pos, vec3_t angles, float fov), (pos, angles, fov)) \
	XV(director_end,           (void), ()) \
	XV(director_configure,     (int w, int h, bool shadows), (w, h, shadows)) \
	XV(draw_inset,             (vec2i_t pos, vec2i_t size), (pos, size)) \
	XV(set_feed,               (int texture, bool on, float wipe, float glitch), (texture, on, wipe, glitch)) \
	XV(set_feed_wall,          (int texture2, float r, float g, float b, float k), (texture2, r, g, b, k)) \
	XV(materials_clear,        (void), ()) \
	X (materials_add,          int, (const char *name, bool is_road, float units_per_repeat), (name, is_road, units_per_repeat)) \
	XV(set_material_macro,     (int material, float macro), (material, macro)) \
	XV(set_texture_material,   (uint16_t texture_index, int material), (texture_index, material)) \
	XV(set_texture_emission,   (uint16_t texture_index, float strength, bool by_day), (texture_index, strength, by_day)) \
	XV(set_road_tile_keep,     (float keep), (keep)) \
	XV(set_lamp_surfaces,      (int wall_material, int floor_material, bool wall_painted), (wall_material, floor_material, wall_painted)) \
	XV(set_texture_hull,       (uint16_t texture_index, int hull_class), (texture_index, hull_class)) \
	XV(set_hull_draw,          (int owner), (owner)) \
	XV(set_hull_tints,         (const float *rgb, int n), (rgb, n)) \
	XV(set_hull_heat,          (const float *nozzles, const float *burn, int n), (nozzles, burn, n)) \
	XV(set_ui_smooth,          (bool on), (on)) \
	XV(materials_commit,       (void), ()) \
	XV(set_exposure_ev100,     (float ev100), (ev100)) \
	XV(set_exposure_meter,     (const vec3_t *points, int count, float sun_open, float sun_open_here, float dt), (points, count, sun_open, sun_open_here, dt)) \
	XV(draw_sky,               (void), ()) \
	XV(set_haze,               (float haze), (haze)) \
	XV(set_dust,               (float amount, float height_km), (amount, height_km)) \
	XV(set_exposure_bias,      (float day, float night), (day, night)) \
	XV(set_aerosol,            (const float *albedo, const float *ground, float g), (albedo, ground, g)) \
	XV(set_clouds,             (int kind, float cover, float wind_mps, float wind_deg), (kind, cover, wind_mps, wind_deg)) \
	XV(set_weather_time,       (float seconds), (seconds)) \
	XV(set_heat_shimmer,       (float strength), (strength)) \
	XV(set_frost,              (float amount, float feather), (amount, feather)) \
	XV(set_water,              (float chop, float wind_deg), (chop, wind_deg)) \
	XV(set_hull_detail,        (float seams, float grime, float coat, const float *dust_rgb), (seams, grime, coat, dust_rgb)) \
	XV(set_contact_occluders,  (const vec3_t *quads, int count), (quads, count)) \
	XV(set_glow_scale,         (float scale), (scale)) \
	XV(set_vector_look,        (int on), (on)) \
	XV(set_vector_palette,     (int index), (index)) \
	XV(set_vector_class,       (int cls), (cls)) \
	XV(set_vector_glow_next,   (int edges), (edges)) \
	XV(set_vector_music_next,  (int edges, float level, float hue, int kind), (edges, level, hue, kind)) \
	XV(set_vector_music_sticky, (float level, float hue), (level, hue)) \
	XV(set_vector_sky_music,   (float bass, float hats), (bass, hats)) \
	XV(set_vector_drop,        (float breakdown, float drop_age), (breakdown, drop_age)) \
	XV(set_vector_pulses,      (const float *rows, int count), (rows, count)) \
	XV(set_vector_phosphor,    (float on), (on)) \
	XV(set_contour_clean,      (bool on), (on)) \
	XV(set_vector_hud,         (int hud), (hud)) \
	XV(set_music_vibe,         (float pulse, float beat_phase, float energy, float flow), (pulse, beat_phase, energy, flow)) \
	XV(set_vector_ship_colours, (const float *rgb, const float *glow, int count, int player), (rgb, glow, count, player)) \
	X (vector_look,            bool, (void), ()) \
	X (motion_anchors,         bool, (void), ()) \
	XV(set_framegen,           (bool on), (on)) \
	X (framegen,               bool, (void), ()) \
	X (vector_palette,         const render_vector_palette_t *, (void), ()) \
	XV(set_night_sky,          (float stars, float airglow, int moons, float follow), (stars, airglow, moons, follow)) \
	XV(set_spot_gain,          (float gain), (gain)) \
	XV(set_exposure_range,     (float ev, float night_ev), (ev, night_ev)) \
	XV(set_planet,             (float rayleigh, float ozone, float g_blue), (rayleigh, ozone, g_blue)) \
	XV(set_spaceport,          (float period_s, float plume_s, float spread_km), (period_s, plume_s, spread_km)) \
	XV(set_sky_events,         (uint32_t seed, float launch_at, float pad_x, float pad_z, float heading_deg, float scale, int contrails, float centre_x, float centre_z), (seed, launch_at, pad_x, pad_z, heading_deg, scale, contrails, centre_x, centre_z)) \
	XV(set_moon_bearing,       (float deg), (deg)) \
	XV(set_town_glow,          (float level, float bearing_deg), (level, bearing_deg)) \
	XV(set_night_tunnel_offset, (float stops), (stops)) \
	XV(set_tunnel_ev,          (float ev, float night_ev), (ev, night_ev)) \
	XV(set_gi_cell,            (float units), (units)) \
	XV(race_loaded,            (void), ()) \
	XV(set_mist,               (float density, float depth_m, float level_m, float band_m, float band_depth_m), (density, depth_m, level_m, band_m, band_depth_m)) \
	XV(set_mist_ground,        (float lowest_road_y), (lowest_road_y)) \
	XV(set_storm,              (float flash, float bx, float bz), (flash, bx, bz)) \
	XV(texture_mark_ui,        (uint16_t texture_index), (texture_index)) \
	XV(texture_mark_art,       (uint16_t texture_index), (texture_index)) \
	X (texture_mark_sign,      bool, (uint16_t texture_index, int hint), (texture_index, hint)) \
	XV(set_gi_point_lamps,     (const vec3_t *pos, const vec3_t *tint, int n, float radius, vec3_t radiance, bool night_only), (pos, tint, n, radius, radiance, night_only)) \
	XV(set_time_of_day,        (int preset), (preset)) \
	XV(set_hdr_compare,        (bool sdr), (sdr)) \
	X (hdr_compare,            bool, (void), ()) \
	XV(set_sun_preset,         (int preset), (preset)) \
	XV(scrub_time_of_day,      (float hours), (hours)) \
	X (time_of_day,            float, (void), ()) \
	X (sun_preset,             int, (void), ()) \
	X (sun_preset_name,        const char *, (void), ()) \
	X (sun_direction,          bool, (float *xyz), (xyz)) \
	XV(set_depth_write,        (bool enabled), (enabled)) \
	XV(set_depth_test,         (bool enabled), (enabled)) \
	XV(set_depth_offset,       (float offset), (offset)) \
	XV(set_screen_position,    (vec2_t pos), (pos)) \
	XV(set_blend_mode,         (render_blend_mode_t mode), (mode)) \
	XV(set_cull_backface,      (bool enabled), (enabled)) \
	X (transform,              vec3_t, (vec3_t pos), (pos)) \
	XV(push_tris,              (tris_t tris, uint16_t texture), (tris, texture)) \
	XV(push_emissive,          (tris_t tris, uint16_t texture), (tris, texture)) \
	XV(push_sprite,            (vec3_t pos, vec2i_t size, rgba_t color, uint16_t texture), (pos, size, color, texture)) \
	XV(push_2d,                (vec2i_t pos, vec2i_t size, rgba_t color, uint16_t texture), (pos, size, color, texture)) \
	XV(push_2d_tile,           (vec2i_t pos, vec2i_t uv_offset, vec2i_t uv_size, vec2i_t size, rgba_t color, uint16_t texture_index), (pos, uv_offset, uv_size, size, color, texture_index)) \
	X (texture_create,         uint16_t, (uint32_t width, uint32_t height, rgba_t *pixels), (width, height, pixels)) \
	X (texture_size,           vec2i_t, (uint16_t texture_index), (texture_index)) \
	XV(texture_mark_cutout,    (uint16_t texture_index), (texture_index)) \
	X (load_image,             bool, (const char *path, uint32_t width, uint32_t height, rgba_t *pixels), (path, width, height, pixels)) \
	X (font_sheet,             bool, (const char *glyphs, int cols, int cell, float outline, rgba_t *pixels, float *advance), (glyphs, cols, cell, outline, pixels, advance)) \
	XV(texture_mark_smooth,    (uint16_t texture_index), (texture_index)) \
	X (fun_icons,              bool, (int style, int count, int cols, int cell, rgba_t *pixels), (style, count, cols, cell, pixels)) \
	XV(set_sprite_sway,        (float lean, float stretch, bool hang), (lean, stretch, hang)) \
	XV(texture_replace_pixels, (int16_t texture_index, rgba_t *pixels), (texture_index, pixels)) \
	X (textures_len,           uint16_t, (void), ()) \
	X (atlas_free,             int, (void), ()) \
	X (scene_lines,            int, (void), ()) \
	X (atlas_fits,             bool, (const uint16_t *sizes, int n), (sizes, n)) \
	XV(textures_reset,         (uint16_t len), (len)) \
	XV(textures_dump,          (const char *path), (path))

typedef struct {
#define RENDER_API_FIELD(NAME, RET, PARAMS, ARGS)  RET (*NAME) PARAMS;
#define RENDER_API_FIELD_V(NAME, PARAMS, ARGS)     void (*NAME) PARAMS;
	RENDER_API_LIST(RENDER_API_FIELD, RENDER_API_FIELD_V)
#undef RENDER_API_FIELD
#undef RENDER_API_FIELD_V
} render_api_t;

// Each backend defines its entry points as render_<backend>_<name> and exposes
// one table. Only the arms that are compiled in are declared here.
#define RENDER_API_PROTO_GL(NAME, RET, PARAMS, ARGS)  RET render_gl_##NAME PARAMS;
#define RENDER_API_PROTO_GL_V(NAME, PARAMS, ARGS)     void render_gl_##NAME PARAMS;
RENDER_API_LIST(RENDER_API_PROTO_GL, RENDER_API_PROTO_GL_V)
#undef RENDER_API_PROTO_GL
#undef RENDER_API_PROTO_GL_V

extern const render_api_t render_api_gl;

#if defined(RENDERER_METAL)
	#define RENDER_API_PROTO_MTL(NAME, RET, PARAMS, ARGS)  RET render_metal_##NAME PARAMS;
	#define RENDER_API_PROTO_MTL_V(NAME, PARAMS, ARGS)     void render_metal_##NAME PARAMS;
	RENDER_API_LIST(RENDER_API_PROTO_MTL, RENDER_API_PROTO_MTL_V)
	#undef RENDER_API_PROTO_MTL
	#undef RENDER_API_PROTO_MTL_V

	extern const render_api_t render_api_metal;
#endif

#endif
