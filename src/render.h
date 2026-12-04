#ifndef RENDER_H
#define RENDER_H

#include "types.h"

typedef enum {
	RENDER_BLEND_NORMAL,
	RENDER_BLEND_LIGHTER
} render_blend_mode_t;

// Values are persisted in save.screen_res, so append only - never reorder.
typedef enum {
	RENDER_RES_NATIVE,
	RENDER_RES_240P,
	RENDER_RES_480P,
	// Supersampling. The scene renders into a backbuffer 1.5x or 2x the window
	// on each axis and is filtered back down on the final blit. MSAA is not an
	// option here: the scene is drawn into an FBO and only reaches the default
	// framebuffer as a fullscreen quad, so multisampling the window would
	// antialias the quad's own edges and nothing else. Supersampling also
	// improves every depth-driven pass, because SSAO sizes itself off the
	// backbuffer.
	RENDER_RES_SSAA_1_5X,
	RENDER_RES_SSAA_2X,
} render_resolution_t;

typedef enum {
	RENDER_POST_NONE,
	RENDER_POST_CRT,
	RENDER_POST_COLOR_GRADE,   // chain-only, not user-selectable
	NUM_RENDER_POST_EFFCTS,
} render_post_effect_t;

typedef struct {
	uint32_t num_tris;
	uint32_t num_draw_calls;
} render_stats_t;

#define RENDER_USE_MIPMAPS 1

// Distant geometry fades out by ALPHA, not by colour, so anything inside this
// band is drawn translucent and shows whatever was drawn behind it - and the
// scene props are drawn before the track, so a half-faded track section has
// the hills visible through it. Upstream starts the fade at 48000, which put
// pylons, arches and whole track sections in that state while they were still
// large on screen; measured on Arridos, 78 of 81 frames were drawing track
// past that line, some at alpha near zero (WIPEOUT_LIGHT_DEBUG=3 shows it).
// Starting at 60000 keeps geometry opaque until it is a few pixels across and
// heavily hazed, and confines the fade to the last stretch before the far
// plane clips it anyway. The band is narrower, so the fade is quicker - see
// PLAN.md for the measured crossing time and the alternative (fading toward
// the sky colour instead), which is the fix if this ever reads as a pop.
#define RENDER_FADEOUT_NEAR 60000.0
#define RENDER_FADEOUT_FAR 64000.0

// Where the haze starts, where it stops deepening, and how much of the backdrop
// it is ever allowed to mix in. The cap is the point: distant geometry always
// keeps most of itself, so the world reads hazy rather than dissolved.
#define RENDER_FOG_NEAR 10000.0
#define RENDER_FOG_FAR 36000.0
#define RENDER_FOG_MAX 0.40

extern uint16_t RENDER_NO_TEXTURE;

// Which backend draws. Chosen once at boot from save.renderer, before the
// window exists - the backend decides the window's flags - and never changed
// afterwards. Game code never needs to know which one it got.
typedef enum {
	RENDER_BACKEND_GL = 0,
	RENDER_BACKEND_METAL = 1,
} render_backend_t;

// How the scene reaches the screen. NATIVE is the 1995 path: the scene is drawn
// at the output resolution and nothing reconstructs it. The other two render the
// scene smaller and rebuild it - TEMPORAL from this frame plus its own history
// of previous ones, SPATIAL from this frame alone.
//
// NOT a save field and not a menu row. M2 exists to answer whether the softness
// is acceptable, and that is answered by flipping between them IN MOTION on one
// lap, which is a debug key (F2) and WIPEOUT_RECON for the harness. Whatever the
// answer is becomes a setting afterwards.
typedef enum {
	RENDER_RECON_NATIVE = 0,
	RENDER_RECON_TEMPORAL,
	RENDER_RECON_SPATIAL,
	// MetalFX's denoised upscaler (RT_DENOISE.md step 0): a temporal scaler with
	// a denoiser in it, on the photoreal path only. Appended, so the others keep
	// their numbers (WIPEOUT_RECON=3).
	RENDER_RECON_DENOISED,
	NUM_RENDER_RECON,
} render_recon_t;

void render_set_reconstruction(render_recon_t mode);
// Back to AUTO: spatial on the photoreal tiers, native elsewhere (the menu's
// UPSCALER AUTO). A no-op on GL.
void render_set_reconstruction_auto(void);
// What the backend is ACTUALLY doing, which is not always what was asked for:
// the GL arm has no reconstruction and always answers NATIVE, and the Metal arm
// answers NATIVE when a scaler refused its size. The debug key cycles what is
// asked; this reports what happened.
render_recon_t render_reconstruction(void);
const char *render_reconstruction_name(void);

// The display's granted EDR headroom, 1.0 on SDR and on the GL arm. For the
// DRAW STATS readout: there is no way to see above 1.0 in a screenshot, so the
// number the OS reports is the only ground truth that EDR is doing anything.
float render_edr_headroom(void);

// The frame's GPU time in milliseconds, 0 where the backend cannot measure it.
// On the Metal arm this is the ONLY honest performance number: the frame
// counter reads the refresh rate whatever the frame costs, because acquiring a
// drawable waits for the compositor. See CLAUDE.md.
float render_gpu_time_ms(void);

// Rebuild the reconstruction scalers NOW. The design forbids this mid-race -
// creating a MetalFX scaler re-seeds libc rand() (measured 4 of 4 in
// PHOTOREAL.md M1) and costs a visible stall - so this exists ONLY so the
// harness can break the rule on purpose and prove the damage is a stall and
// nothing else. WIPEOUT_MFX_CREATE_AT. A no-op on the GL arm.
void render_debug_remint_scalers(void);

void render_select_backend(render_backend_t backend);
render_backend_t render_backend(void);
const char *render_backend_name(void);
// Could this machine run that backend? Asked by the VIDEO page, so a row is
// never offered that would silently fall back to GL at the next launch and
// leave the menu claiming a renderer that is not running.
bool render_backend_available(render_backend_t backend);

void render_init(vec2i_t screen_size);
void render_cleanup(void);

void render_set_screen_size(vec2i_t size);
void render_set_resolution(render_resolution_t res);
void render_set_post_effect(render_post_effect_t post);
void render_set_enhanced(bool enabled);
void render_set_bloom(bool enabled);
// Emissive geometry in the bloom (PLAN.md 10.3): boost and pickup pads and
// the ship engine intakes glow in the bloom by identity, not by brightness.
// Only does anything while BLOOM is on, because it lives inside that stage.
void render_set_emissive(bool enabled);
void render_set_ssao(bool enabled);
// Per-pixel lighting for models carrying normals. In the game shader, not the
// post chain, so it applies to menu models too.
void render_set_ship_lighting(bool enabled);
// Distance haze. Distant geometry is mixed toward the sky that was actually
// behind it, so the hue is per-pixel correct with nothing to derive or tune.
void render_set_fog(bool enabled);
// Snapshots the colour buffer while it still holds nothing but the sky. Must be
// called from the scene, after the sky is drawn and before anything else is.
void render_capture_sky(void);
// How open the sky is where the camera stands, 0..1: scales the fog's
// strength so tunnel walls stop mixing toward an outdoor backdrop they
// cannot see. Driven per frame by race.c from the baked section enclosure;
// 1 (full fog) when nothing drives it.
void render_set_fog_gate(float open);
// A/B control for the far fadeout: true (default) dissolves distant geometry
// into the captured sky, false restores the stock alpha fade that made it
// see-through. Harness only - WIPEOUT_SKY_FADE=0.
void render_set_sky_fade(bool enabled);
// How many texels tall the sky reads when the haze and the distance fade mix
// toward it (default 12). 0 samples the capture pixel for pixel - which painted
// detail from the sky texture, such as Arridos' horizon of mesas, onto distant
// rock and track. Harness only - WIPEOUT_SKY_BLUR.
void render_set_sky_blur(float rows);
// Radial smear and chromatic fringing, driven by how far past its normal speed
// the ship is. Costs nothing until the ship is actually overspeeding.
void render_set_speed_fx(bool enabled);
// Pin the speed amount to 0..1 for capture and tuning; negative restores the
// real signal. The overspeed spike lasts a fraction of a second, so without
// this a capture almost always lands on a frame doing nothing.
void render_set_speed_override(float amount);
// Tunnel light shafts. The toggle is the player's; the source is fed per frame
// by race.c, which knows where the tunnel mouth is. amount 0 means no shafts.
void render_set_light_shafts(bool enabled);
void render_set_light_shaft_source(vec2_t screen_uv, float amount);
// Pin the shaft amount for capture and tuning; negative restores the real
// signal. Without it a capture outside a tunnel shows nothing and proves
// nothing about the pass.
void render_set_shaft_override(float amount);
// Shows the lighting's own intermediates, which is the only way to tell an
// honest normal from a plausible one: 1 = the normal as colour, 2 = the raw rim
// term, where a solid region means it has saturated instead of falling off.
void render_set_light_debug(int mode);

// Development aid, driven by the autopilot harness, never by a menu. Shows the
// SSAO occlusion term on its own, which is the only way to judge it.
void render_set_ssao_debug(bool enabled);
void render_screenshot(const char *path);

vec2i_t render_size(void);

void render_frame_prepare(void);
void render_scene_post(void);
void render_frame_end(void);
// render_stats_t owned by the renderer
const render_stats_t* render_frame_get_stats(void);

void render_set_view(vec3_t pos, vec3_t angles);
void render_set_view_2d(void);
void render_set_model_mat(mat4_t *m);
// Where this object was LAST frame, for motion vectors. Armed before a draw and
// consumed by the next render_set_model_mat(), so it applies to exactly one
// object; anything drawn without it is taken not to have moved, which is true
// of the track, the scenery, the sky and the HUD. Only the Metal arm reads it,
// and only while temporal reconstruction is running.
void render_set_prev_model_mat(mat4_t *m);
// How far this geometry's motion vector can be trusted, 0 (completely) to 1
// (not at all). For geometry that moves without its model matrix moving -
// particles are world-space sprites drawn with the identity matrix, so they
// report the camera's motion while flying off on their own. Saying "I do not
// know" is better than pointing somewhere wrong. Unlike the previous model
// matrix this is STICKY: it applies until set back, because it brackets a block
// of draws rather than one object. Only the Metal arm reads it, and only while
// temporal reconstruction is running.
void render_set_reactive(float amount);

// REMASTER: render the scene in LINEAR light into a float buffer and bring it
// back to the display through an exposure and a tonemap, instead of shading
// straight into an 8-bit display-space buffer the way 1995 did.
//
// This slice deliberately changes almost nothing about the picture - it
// establishes the SPACE. Everything M3 adds afterwards is light, and light
// added on top of a gamma change nobody had separated out first would be
// impossible to judge. The one visible difference is that alpha blending now
// happens in linear space, which is correct and which CLASSIC cannot do.
//
// save.remaster, F1, and WIPEOUT_REMASTER. Metal only; the GL arm keeps
// answering false, so the key is inert there rather than lying.
void render_set_remaster(bool enabled);
bool render_remaster(void);

// Whether this circuit has a photoreal content pack. PHOTOREAL.md 2: a circuit
// without one falls back to the stock 1995 scene automatically, so a
// half-finished arc never shows mixed fidelity. Set once per race from the
// circuit table; only Arridos IV has a pack today.
void render_set_content_pack(bool present);
// REMASTER *and* a pack - i.e. the photoreal scene module is what is running.
// This, not render_remaster(), is what anything choosing between photoreal and
// 1995 content must ask: REMASTER on a packless circuit is stock by design, and
// asking the wrong question puts a daylight atmosphere on a night track.
bool render_photoreal(void);
// AN INDOOR CIRCUIT (Talon's Reach, 25 Oct): the photoreal frame draws the
// 1995 ceiling dome as a dim emitter in place of the analytic sky, and the
// exposure is the tunnel's everywhere. render_indoor() is the flag AND a
// photoreal frame - what the sky draw asks.
void render_set_indoor(bool on);
// 2097's live screens (scene.c): these textures' places in the atlas are
// overwritten at each race frame's end with the whole frame just drawn, HUD
// and all, so the screens show the picture one frame late, as 2097's did.
// NULL / 0 clears the list.
void render_set_live_screens(const int16_t *textures, int count);
bool render_indoor(void);
// THE CINEMATIC TIER (CINEMATIC.md; the author, 15 Oct: "stock, remaster, and then
// this one 'cinematic'"). save.remaster 2, F1, the VIDEO row LOOK and
// WIPEOUT_REMASTER=2. The photoreal scene with the cinematic pass on top -
// hull detail, contact shading and what follows. render_cinematic() is
// render_photoreal() and the tier, and it is what every cinematic feature
// asks; under REMASTER the frame is exactly the remaster's.
void render_set_cinematic(bool enabled);
bool render_cinematic(void);

// How far the scene is drawn: RENDER_FADEOUT_FAR everywhere but a photoreal
// frame, which draws the whole circuit - PHOTOREAL.md's reversed-Z, infinite
// far plane - because under the analytic sky nothing paints the distant rock
// in any more, and at 140 units a metre the stock line is only 457 m away.
// The section and prop culls ask this rather than the constant.
float render_draw_distance(void);

// The EMISSIVE strength to hand render_set_effect so that an unlit draw shows
// on screen at `level` times its colour (display-linear, 1 is SDR white)
// whatever the frame's exposure; in an HDR window it reaches `room` of the
// headroom over SDR white as well (0 none, 1 all of it). FUN's sky show uses
// it, so a balloon reads the same at noon and at night. 0 on the GL arm.
float render_display_emissive(float level, float room);
// The irradiance (the spots' units) that makes a WHITE lit surface show at
// `level` of white at this frame's exposure: a toy headlamp is set by it.
float render_display_irradiance(float level);
// How much of the road ahead is under a roof (0-1, race.c), and how many stops
// darker such a stretch is exposed by day and at night (the pack's
// interior_darken): a lamp-lit interior is held darker than the open air.
void render_set_exposure_interior(float roofed, float day_ev, float night_ev);

// FUN's CARTOON ROAD (FUN_TRACK_SURFACE.md), Metal only, no-ops on GL.
// render_set_cartoon_road: the deck's albedo (linear rgb; NULL is off - no
// cartoon road this race), the kerb's two stripe colours, and the kerb band's
// height above the road in world units. render_set_track_class is draw state
// set round the track's draw: 0 not track, 1 the road's own faces, 2 the
// faces beside it, whose vertex colours then carry the kerb's coordinates
// (track.c). render_set_cartoon_arrows: up to 12 chevron sets painted on the
// road, ten floats each - the centre on the road, the size; the direction
// along the road; the direction toward the turn - set once a frame.
void render_set_track_class(int cls);
void render_set_cartoon_road(const float *deck, const float *kerb_a, const float *kerb_b, float band);
void render_set_cartoon_arrows(const float *arrows, int count);

// Whether the in-run cost A/B (WIPEOUT_AB=<feature> WIPEOUT_AB_FRAMES=n, Metal
// only) has this feature switched OFF for the frame being drawn - for a
// feature that lives in game code rather than the renderer (the forest).
bool render_ab_off_for(const char *feature);

// The static world as triangles, in world space, three vertices per triangle -
// what the renderer builds its ray-tracing acceleration structure from.
//
// It is THE OCCLUDER SOUP, handed over rather than gathered again. track.c has
// built "every track face plus every polygon in scene.prm, flattened into world
// space" since the baked AO, and CLAUDE.md's rule is that anything wanting to
// know what is around a point casts into that soup rather than inferring it -
// so the sun shadow uses the same substrate the AO and the enclosure do, and
// cannot disagree with them about what the world contains.
//
// Called once per race from track_bake, while the soup is still alive. The
// SKY is deliberately absent from it, as it is from the soup: it is a dome
// around the camera, not geometry. So are the ships, which move.
// A no-op on the GL arm, which has nothing to trace with.
void render_set_world_geometry(const vec3_t *verts, int tri_count);
// What each of those triangles is drawn with, in the same order: its global
// texture (0xffff for unknown) and its mean 1995 vertex colour. The irradiance
// volume bounces light off the albedo this implies - the 1995 texel's mean with
// the vertex hue, or the bound material's own as the shader lays it on - rather
// than off one constant. Called straight after render_set_world_geometry. A
// no-op on the GL arm.
// `road` is 1 for a triangle of a road face (FACE_TRACK_BASE), 0 otherwise.
// `uv` is each triangle's three texture coordinates in atlas texels, as it is
// drawn (zero where unknown): the sun's shadow tests a CUT-OUT texture's alpha
// where a ray meets it, so a decal's transparent border and a lattice's gaps
// cast no shadow (2026-10-11).
void render_set_world_surfaces(const uint16_t *textures, const rgba_t *colors, const uint8_t *road, const vec2_t *uv, int tri_count);
// Marks a run of those triangles as belonging to a prop that MOVES after load
// - the oil pumps nod (scene_object_moves). track.c hands them over collapsed,
// because they cast as instances placed every frame instead
// (render_set_scene_shadow_instances); the mark is for anything that indexes
// the world by triangle and must know they are not really there. Called after
// render_set_world_surfaces. A no-op on the GL arm.
void render_mark_world_moving(int first, int count);
// The tunnels, as world-space boxes that get a finer irradiance volume of
// their own (track.c: track_gi_detail_boxes). Called once per race after
// render_set_world_surfaces. A no-op on the GL arm.
void render_set_gi_detail(const vec3_t *mins, const vec3_t *maxs, int count);
// THE CONVERGED REFERENCE, harness only (autopilot.c, WIPEOUT_REFERENCE_SPP):
// while on, the Metal arm shades with the sun's visibility and the ambient
// path-traced and averages the frames, which the harness keeps identical by
// stopping time. render_reference_samples() is the samples a pixel so far, or
// -1 when there is no reference - always, on the GL arm.
void render_set_reference(bool on);
int render_reference_samples(void);
// And its probe-space counterpart (WIPEOUT_GI_PROBE_CHECK): every irradiance
// probe near these points gathered again, converged, from its own position and
// compared with what the bake stored. Prints; a no-op on the GL arm.
void render_gi_probe_check(const vec3_t *points, int count, int spp);

// THE EXPLOSION (particle.c), photoreal only; no-ops on the GL arm.
// render_set_effect is draw state, like the blend mode: an unlit draw's
// EMISSIVE strength in the sun's units (0 is the 1995 look), 1 for LIT SMOKE -
// sprites shaded by the sun, the GI volume and the light pulse rather than
// drawn as their texel - and the soft-edge distance in world units over which
// a sprite fades where it meets a surface (-1 a pad, -2 an emissive draw IN THE
// AIR that takes the frame's aerial haze, -3 the same for an added draw: dimmed,
// nothing added). render_set_point_lights is the light
// pulse, set once a frame before the world is drawn: up to four, each with its
// irradiance at one metre (color, in the sun's units) and its reach.
typedef struct {
	vec3_t pos;
	float reach;
	vec3_t color;
} render_point_light_t;
void render_set_effect(float emissive, float lit, float soft);
void render_set_point_lights(const render_point_light_t *lights, int count);
// HEADLAMPS (ARRIDOS_POLISH 8b): spot lights, set once a frame before the world
// is drawn, up to RENDER_SPOTS_MAX: where, how far they reach, which way they
// point, their cone (cosines of the outer and inner half-angles) and their
// intensity on the axis at one metre, in the sun's units. The renderer lights
// with them only at night (or WIPEOUT_HEADLAMPS=2), casts a ray-traced shadow
// for each, and draws their beams in the dust.
#define RENDER_SPOTS_MAX 24
typedef struct {
	vec3_t pos;
	float reach;
	vec3_t dir;
	float cos_outer;
	vec3_t color;
	float cos_inner;
	// The BEAM PATTERN (8b.1): zero `up` is a round cone between the two
	// cosines; otherwise a wide, flat-topped rectangle - a European dipped
	// beam - in the frame of `dir` and `up` (the lamp's own up, at right
	// angles to dir), its top cut-off `cut` above the axis (a tangent).
	// cos_outer is then the cone that bounds the rectangle.
	vec3_t up;
	float cut;
	// Casts a ray-traced shadow. The shadowed spots must come FIRST in the
	// list; the renderer shadows the leading run of them, up to its cap.
	bool shadow;
	// Whose lamp this is: the ship's index plus one, 0 for none (a street
	// lamp). Under CINEMATIC a hull never takes its OWN ship's lamps - see
	// render_set_hull_draw.
	int owner;
	// Lit by day as well (Terramax's corridor lamps, 17 Oct): every other spot
	// is night only, and by day the renderer keeps these alone.
	bool by_day;
} render_spot_light_t;
void render_set_spot_lights(const render_spot_light_t *lights, int count);
// TERRAIN BEYOND THE CIRCUIT (ARRIDOS_POLISH 10): a static mesh in world
// space, uploaded once a race (NULL / 0 clears it) with its texture's atlas
// offset applied, and drawn by render_draw_terrain with the scene's own
// shading - in the prepass and the scene pass alike - but without the far fade:
// past the aerial table's reach it hazes into the sky by the same air,
// extrapolated. Metal and photoreal only.
// Each triangle with its own texture (rock on the steep faces, ground on
// the rest).
void render_set_terrain(const tris_t *tris, int count, const uint16_t *textures);
void render_draw_terrain(void);
// THE TREES CAST SHADOWS (LIGHT_POLISH.md step 2): each tree as crossed cards
// in the world's ray structure, after the terrain, every card cut out by its
// texture's alpha. Metal only.
void render_set_world_cards(const tris_t *tris, int count, const uint16_t *textures);
// Whether the terrain is drawn into the shadow prepass too - where it is a
// valley floor under bridges (track_bake_valley_floor) and must take shadows.
void render_set_terrain_prepass(bool on);
// Whether the terrain's near-white vertex colours are SNOW, blended over its
// ground material per pixel (the far peaks of a kind-1 terrain; not an arctic
// one, whose whole ground is its snow material).
void render_set_terrain_snow(bool on);
// Whether a SURFACE material keeps the 1995 vertex colour's hue - Altima's
// rock is a grey texture the 1995 art paints red-brown by vertex colour.
void render_set_surface_hue(bool on);
// THE BAKED LIGHT (Odessa Keys, 25 Oct): the COLOURED part of the 1995 vertex
// colours - the red and blue light a night circuit paints into its faces -
// given back as light at night, k in the sun's units. 0 none.
void render_set_baked_light(float k, float keep);
// Whether the renderer lights with headlamps this frame - the game draws the
// lamps' own glow only then.
bool render_headlamps(void);
// A CONSTANT depth bias, in depth steps, for a draw laid over a surface it
// shares - a decal, a glow on the road. Never a slope factor: on a surface seen
// edge-on a slope bias reaches through whatever stands in front (the pads'
// glow, CLAUDE.md). Metal only; the GL arm draws none of these.
void render_set_depth_bias(float units);
// ANTIALIASING (ARRIDOS_POLISH 5) on the photoreal path, after the tonemap and
// before the HUD: 0 off, 1 FXAA, 2 TAA. Metal only; CLASSIC and GL never take
// it.
void render_set_antialiasing(int mode);
// RENDER SCALE: 0 5/8 (the default), 1 3/4, 2 1/2 of the output, under
// reconstruction. Rebuilds the scene's buffers and the scalers.
void render_set_render_scale(int index);
// VISUALS (GRAPHICS page, VISUAL_TIERS.md): the scene's size in lines and the
// cinematic extras, 0 FLAT OUT to 3 PHOTO FINISH. Replaces the row above in
// the menus; RENDER SCALE stays for the harness's reels and timedemos.
void render_set_visuals(int tier);
// DYNAMIC RESOLUTION (22 Oct): the scene's size stepped down from the RENDER
// SCALE row's while the GPU runs over the budget of this frame rate, and
// back up when it is well under; 0 off. Metal, with an upscaler, only.
void render_set_dynamic_resolution(int target_fps);
// With dynamic resolution on: spend spare frame time on a larger scene too.
void render_set_dynamic_sharpen(bool on);
// MOTION BLUR (CINEMATIC 3, VIDEO page): 0 OFF, 1 SUBTLE (a 1/250 s
// shutter), 2 FILM (1/100 s) - under the CINEMATIC look only. A no-op on GL.
void render_set_motion_blur(int mode);
// THE CINEMATIC PAGE's look (CINEMATIC 5), under the CINEMATIC look only:
// LENS 0 OFF / 1 SUBTLE / 2 FULL (vignette, edge aberration, flare, streak),
// GRAIN 0 OFF / 1 FINE / 2 FILM, GRADE 0 OFF / 1 the circuit's, PAPER WHITE
// 0-3 (1, 1.25, 1.5, 2 times SDR white, in an HDR window), BLACKS 0 STANDARD
// / 1 DEEP (the shadows as a 2.2 display shows them), REFLECTIONS 0 OFF / 1 ON
// (the wet road's mirror and the world in the hulls' coat). No-ops on GL.
void render_set_cinematic_look(int lens, int grain, int grade, int paper_white, int blacks, int reflections, int wide);
// REFLECTIONS (CINEMATIC 4): the circuit's road wetness, 0 dry - a film of
// water with standing puddles mirroring the world, the lamps' glints on it.
void render_set_wetness(float wetness);
// RAIN ON THE LENS AND THE PUDDLES (13 Nov, CINEMATIC): how hard it is raining
// where the camera is (0 none or under a roof, 1 Korodera's fall) and how fast
// the player's ship is going, set every frame by the rain itself (particle.c).
// A NEGATIVE speed says the camera is not in the cockpit: no drops on the lens
// (the author, 14 Nov); the puddles' rings take the amount in every view.
void render_set_rain(float amount, float speed_mps);
// FIELDS (18 Oct): a patchwork of fields over the terrain's meadow - strength
// 0 for none, a field's mean width in metres, the circuit's seed. The cells are
// field_cell() in scene.c, the same function the hedgerows are planted on.
// ground_texture: the 1995 ground's texture, whose material's level, green
// surfaces take the fields too (-1 none).
void render_set_fields(float strength, float size_m, uint32_t seed, int ground_texture);
// SLOPE GRASS (18 Oct): the terrain's rock (`cliff_texture`) and grass
// (`grass_texture`) blended by slope per pixel rather than chosen per
// triangle (-1 either: off).
void render_set_slope_grass(int cliff_texture, int grass_texture);
// GRASS ON THE VERGE (CINEMATIC, 18 Oct): how strongly a green surface is
// painted as grass - blade detail and the sheen of light skimming it - in
// game_shade. 0 off; a circuit's pack (grass_tufts) or WIPEOUT_GRASS.
void render_set_grass_detail(float strength);
// The circuit's grade, by day and at night (content.c): gain rgb, contrast,
// shadow tint rgb, saturation; NULL for none.
void render_set_grade(const float *day, const float *night);
// FUN's CARTOON looks (FUN_MODE.md 4.6), applied to the finished picture in
// the tonemap, below SDR white, before the HUD; CINEMATIC frames only, never
// under the vector look. `look` is RENDER_CARTOON_* floats (missing ones are
// 0, and NULL or a count of 0 is no cartoon look at all):
//   BANDS, MIX      the brightness stepped into that many bands, and how far
//                   from the smooth picture toward the stepped one
//   INK, INK_WIDTH  ink lines at the scene's silhouettes and creases, found
//                   from the shadow prepass's G-buffer; their strength, and
//                   their reach in output pixels
//   PASTEL          the picture lifted toward white by this share
//   NIGHT_GRADE     the day-for-night grade's strength, times this (1 as is)
//   NIGHT_FILL      the moonlit ambient, times this (1 as is)
//   DAY_FILL        the daylight ambient, times this (0 or 1 as is): shade
//                   that is bright enough to see into. The exposure meter
//                   does not read it, so the exposure does not take it back
//   MIP             added to the scene's texture mip level (0 none): the
//                   1995 textures and the materials a step or two softer, so
//                   a surface is its colour before it is its detail
//   RIM             a rim of light just inside a ship's silhouette (0 none),
//                   from the G-buffer's hull flag
// Metal.
enum { RENDER_CARTOON_BANDS, RENDER_CARTOON_MIX, RENDER_CARTOON_INK, RENDER_CARTOON_INK_WIDTH, RENDER_CARTOON_PASTEL,
	RENDER_CARTOON_NIGHT_GRADE, RENDER_CARTOON_NIGHT_FILL, RENDER_CARTOON_DAY_FILL, RENDER_CARTOON_MIP, RENDER_CARTOON_RIM,
	RENDER_CARTOON_COUNT };
void render_set_cartoon(const float *look, int count);
// EXHAUST HEAT HAZE (CINEMATIC 6): the hot air behind each burning nozzle
// this frame, world space - where it starts and ends, its radius at each end
// and how hard the engine burns (0-1). Set once a frame before the world is
// drawn; the distortion stage bends the picture inside each, behind nothing
// nearer. CINEMATIC only; a no-op on GL.
#define RENDER_HEAT_MAX 32
// kind 0 a jet (strongest at a, fading toward b); 2 a shield seen from
// INSIDE (the cockpit; 16 Oct), the edges of the view bent and blurred, whose
// ends and radii are not read. (1 was a shield seen from outside; its panes
// are render_set_shield_volumes now.) 3 a GRAVITY WELL (21 Nov): a round
// lens at a of radius_a, the picture inside it pulled toward its centre.
typedef struct {
	vec3_t a, b;
	float radius_a, radius_b;
	float strength;
	int kind;
} render_heat_t;
void render_set_heat_sources(const render_heat_t *sources, int count);
// SMALL BRIGHT EMITTERS for the wet road's mirror (17 Oct): the exhaust flames
// and the tail lights, sprites that no reflection ray can hit, each a point
// with a reach and its intensity at one metre in the sun's units. The wet road
// glints them as it glints the headlamps - the streaks a wet road at night is
// made of. Set every frame; CINEMATIC only, Metal only.
#define RENDER_GLINTS_MAX 16
typedef struct {
	vec3_t pos;
	float reach;
	vec3_t intensity;
} render_glint_t;
void render_set_glint_emitters(const render_glint_t *emitters, int count);
// DEPTH OF FIELD (22 Oct): the focus distance in world units and a strength
// (0 off), set each frame; drawn in replays under CINEMATIC, Metal only.
void render_set_focus(float distance, float strength);
// Where the depth of field must leave the picture alone THIS FRAME (21 Nov):
// up to six rectangles in screen uv (x0, y0, x1, y1 each, 0-1, y down), each
// with a feather in screen heights over which the blur comes back outside it
// (0 a hard edge). For a replay's text and map drawn into the scene under the
// vector look: the blur is a camera's, and they are not in front of the lens.
// Cleared once the frame's depth of field has run; count 0 clears it.
void render_set_focus_keepouts(const float *rects, const float *feather, int count);
// PHOTO MODE (1 Nov, WISHLIST_24H 2): while on, the Metal arm keeps the native
// frame's depth and applies the depth of field (render_set_focus) at native
// size, after the converged reference has averaged the frame - the reference
// is native only. A no-op on the GL arm.
void render_set_photo(bool on);
// SMOKE AT HALF SIZE (22 Oct): between these two calls the smoke list is
// drawn into a target of half the scene's size, depth-tested against the
// scene's depth at that size, and laid back over the scene through a
// depth-aware upsample - a quarter of the fragment work for the renderer's
// heaviest sprites. Metal, photoreal frames only; elsewhere the draws go
// where they always went. WIPEOUT_SMOKE_HALF=0 is the control.
void render_smoke_half_begin(void);
void render_smoke_half_end(void);
// THE JETS AS LIGHTS (CINEMATIC, 18 Oct): each ship's exhaust as a LINE light
// from its nozzles back along the flame - a and b, a reach, the irradiance at
// one metre in the sun's units (rgb) and the ship's index plus one, so its own
// hull is not lit by it. Lights the road, the walls and the other ships the
// way the point lights do; set every frame, CINEMATIC only, Metal only.
#define RENDER_JETS_MAX 8
typedef struct {
	vec3_t a, b;
	float reach;
	vec3_t intensity;
	int owner;
} render_jet_t;
void render_set_jet_lights(const render_jet_t *jets, int count);
// DISPLAY CALIBRATION (18 Oct): the black level as an exponent on the
// display-linear shadows below mid grey (1 neutral, under 1 lifts them) -
// CINEMATIC only - and the brightest the HDR shoulder may reach, as a
// multiple of SDR white (0: the display's own headroom). Metal only.
void render_set_calibration(float black_gamma, float peak);
// The calibration screen's test pattern, drawn now into the frame in display
// values that can exceed SDR white: mode 1 the black level's boxes, 2 the
// peak's box on a background brighter than any display, 3 paper white. In the
// bottom of the screen, under the menu's rows. Metal only; 0 draws nothing.
void render_draw_calibration(int mode, float paper_white);
// THE SHIELD'S PANES (CINEMATIC, 16 Oct; the author's reference: Paul Atreides behind
// his Holtzman shield). A convex shell, as planes in its own frame - (n.x, n.y,
// n.z, d), inside where n.p < d - and up to RENDER_SHIELD_MAX of it placed in
// the world. The distortion stage casts each pixel's view ray at them: the
// pane it enters through shows what lies behind it, the ship inside included,
// blurred and shifted by that pane's own amount, with a fine bright line where
// two panes meet. Set once a frame; a no-op on GL.
#define RENDER_SHIELD_MAX 4
#define RENDER_SHIELD_PLANES 64
typedef struct {
	vec3_t pos, x, y, z;   // where it stands and its frame's axes (unit)
	float radius;          // a sphere round it all, for a quick miss
	float strength;        // 0-1, its build-up and fade
} render_shield_t;
void render_set_shield_volumes(const render_shield_t *shields, int count, const float *planes, int plane_count);

// A rigid mesh that can cast a ray-traced shadow while it moves: registered
// once with its triangles in OBJECT space, then placed each frame by transform.
// The ships and the oil pumps. Returns a handle, or -1 if the renderer cannot
// use it.
//
// Registration is cleared by render_set_world_geometry, which runs once per
// race - so the table cannot accumulate a set of hulls per race.
int render_register_shadow_model(const vec3_t *verts, int tri_count);
// What each of a registered model's triangles is drawn with - texture (0xffff
// none) and colour - and which ship it is (index plus one, 0 none), for the
// reflection trace: a reflected ship carries its livery and is not lit by its
// own lamps. Metal only.
void render_set_shadow_model_surfaces(int model, const uint16_t *tex, const rgba_t *col, int tri_count, int owner);

typedef struct {
	int model;         // a handle from render_register_shadow_model
	mat4_t transform;  // object space to world space
	// Where the SHADOW is cast from, relative to the transform (Metal): a ship
	// bounces on its magnet and its shadow is cast from a smoothed ride height
	// (ARRIDOS_POLISH 7b). Zero casts from the transform itself.
	vec3_t shadow_offset;
	// The rotation the shadow is cast with, when has_shadow_rot: three columns
	// of a rigid transform, 12 floats as mat4_t stores them.
	bool has_shadow_rot;
	float shadow_rot[12];
} render_shadow_instance_t;

// Where those meshes are this frame. Replaces the whole list each call.
//
// ONE FRAME STALE BY DESIGN, and it is worth knowing why: the instance
// acceleration structure has to be built before the scene's render encoder
// opens, because a command buffer cannot have two encoders open at once - and
// render_frame_prepare() runs BEFORE game_update(). So the structure built for
// frame N carries the transforms frame N-1 drew with. At 60 Hz a Venom ship
// covers about 4% of its own length in a frame, which under it, on the ground,
// is not visible. If it ever is, the fix is to open the render encoder lazily
// rather than in frame_prepare.
void render_set_shadow_instances(const render_shadow_instance_t *instances, int count);
// The same for the scene's moving props - the oil pumps (scene_draw). A list
// of its own, because each owner replaces its whole list every frame.
void render_set_scene_shadow_instances(const render_shadow_instance_t *instances, int count);
// Whether the ray-traced sun shadow is actually running. The 1995 blob shadow
// under each ship is skipped where it is, or a ship carries two.
bool render_sun_shadow(void);

// A DEPTH AND G-BUFFER PREPASS over the world, so the sun's shadow can be
// computed in screen space and FILTERED before anything is shaded with it.
//
// The penumbra is why this exists. One ray per pixel answers "lit or not" and
// nothing else; a soft edge needs the blocker's distance spread over the
// neighbourhood, and a forward renderer has no neighbourhood - by the time a
// fragment is shaded, its neighbours have not been. So the world is drawn twice:
// once to record where each pixel is and which way it faces, then a trace and a
// filter over that, then the real pass, which only has to LOOK UP its shadow.
//
// Returns false when there is nothing to prepass for - CLASSIC, no pack, no ray
// tracing - in which case the caller draws the world once, as before.
bool render_depth_prepass_begin(void);
void render_depth_prepass_end(void);
// THE BILLBOARD DIRECTOR CAM (18 Oct): draw the world between these from a
// TV camera into a small feed (false: not this frame - CLASSIC, GL, no pack);
// and a billboard's poster texture taking the feed for the draws that follow
// (on: the feed shows now; noise: a cut's static; texture < 0 off).
bool render_director_begin(vec3_t pos, vec3_t angles, float fov);
void render_director_end(void);
// THE REPLAY'S PICTURE IN PICTURE (20 Oct): the director's target at a size
// of its own, with or without the sun's shadow rays (the billboards want
// 320x180 and none; an inset wants a third of the screen and the shadow),
// and the last director frame drawn into the HUD pass at a rectangle in
// screen pixels, through the frame's own tonemap. Metal only; the GL arm
// draws nothing.
void render_director_configure(int w, int h, bool shadows);
void render_draw_inset(vec2i_t pos, vec2i_t size);
void render_set_feed(int texture, bool on, float wipe, float glitch);
// After render_set_feed, for a screen that is a MONITOR WALL: the feed spread
// over two textures (its left half on the first, its right on texture2, -1
// none) and shown in one colour (r g b 0-1) at strength k (0 its own colours).
// render_set_feed clears both.
void render_set_feed_wall(int texture2, float r, float g, float b, float k);

// CC0 MATERIALS over the 1995 geometry (PHOTOREAL.md M3), keyed per 1995
// texture. The content pack (content.c) drives these once per race: clear,
// add each material by its directory name under content/materials/, bind the
// textures whose hashes the pack names, commit. A material replaces what a
// bound texture PAINTS - albedo, normal, roughness, occlusion, mapped
// triplanar in world space - so the light is judged on a real surface rather
// than on 1995 shading. A road material keeps the 1995 texel as a tint, so the
// checkerboard and the chevrons survive on real asphalt.
// All no-ops on the GL arm.
void render_materials_clear(void);
int  render_materials_add(const char *name, bool is_road, float units_per_repeat);
void render_set_texture_material(uint16_t texture_index, int material);
// A 1995 texture that is a LAMP: the bright part of each texel emits light at
// `strength` per unit of linear texel colour, in the sun's units - drawn
// glowing, and baked into the irradiance volume as light. Bound between clear
// and commit like a material. A no-op on the GL arm. `by_day` lamps go dark
// while the street lamps are lit (render_headlamps): the corridor's painted
// lamp heads (content.h, quiet_emitter), which by day light it as they always
// have and at night give way to real lamps.
void render_set_texture_emission(uint16_t texture_index, float strength, bool by_day);
// A texture whose bright texels emit at NIGHT only (the city's lit windows):
// dark while the street lamps are out, by the same rule a by-day emitter
// follows the other way.
void render_set_texture_emission_night(uint16_t texture_index, float strength);
// What a lamp texture is laid on (1-based material slots, 0 for the 1995 texel
// as before): `wall` where it lines a wall or ceiling, whose painting then
// keeps only its light; `floor` where it lies on the road, which is drawn as
// road - its strips as paint, not light. Bound between clear and commit. A
// no-op on the GL arm.
void render_set_road_tile_keep(float keep);
void render_set_lamp_surfaces(int wall_material, int floor_material, bool wall_painted);
// A SHIP texture's surface (ARRIDOS_POLISH 7): 1 a painted panel (clear coat),
// 2 machinery (metal where it is grey), 3 canopy glass. Bound between clear and
// commit like a material. A no-op on the GL arm.
void render_set_texture_hull(uint16_t texture_index, int hull_class);
// Draw state: the draws that follow are a ship's hull - ship index plus one,
// 0 for anything else - so their untextured polygons take the painted finish
// too, and (CINEMATIC) the hull does not take its own ship's headlamps. A
// no-op on the GL arm.
void render_set_hull_draw(int owner);
void render_set_hull_tints(const float *rgb, int n);
// Each ship's nozzles (six floats each: object-space centre, half width, half
// height, radius; three a ship) and its eased burn 0-1, for the frost's thaw.
void render_set_hull_heat(const float *nozzles, const float *burn, int n);
// HUD text pushed while this is on reads the font's smoothed copy (Metal,
// photoreal frames; the place markers).
void render_set_ui_smooth(bool on);
void render_materials_commit(void);
// EV100, the photographic exposure the WHOLE FRAME is metered at - the sky
// included, which it was not before there was light to meter against it. Lower
// is brighter. 0 is the neutral value at which the tonemap is an identity for
// everything below its knee, which is what the linear round trip is proved at;
// the photoreal default is 3, a calibration rather than a constant, because the
// atmosphere's units are relative.
void render_set_exposure_ev100(float ev100);
// The exposure METER (PHOTOREAL.md 5): called once per race frame with the
// road ahead - points where the ship will fly over the next stretch, and the
// mean of how open to the sun each of those sections is (1 open, 0 a tunnel;
// race.c derives it from the baked per-section enclosure, so a portal is
// anticipated rather than chased) - and the frame's GAME time. dt <= 0 cuts
// straight to the reading instead of adapting toward it, which is what a race
// start wants. Setting an EV100 by hand, or WIPEOUT_EV100, switches the meter
// off. A no-op on the GL arm and under CLASSIC, where nothing is exposed.
void render_set_exposure_meter(const vec3_t *points, int count, float sun_open, float sun_open_here, float dt);

// The sky, as atmosphere rather than as a painted dome (PHOTOREAL.md M3).
// Drawn first, writing no depth, exactly where the 1995 sky dome was - scene.c
// calls one or the other. A no-op on the GL arm and under CLASSIC.
void render_draw_sky(void);
// Three suns, chosen in play on F3. The atmosphere's tables are rebuilt when
// this changes and at no other time, which is what makes a per-pixel sky cheap.
// The circuit's aerosol, as a multiple of clean air's - set from its content
// pack, because how much dust hangs in a canyon is content. It moves the sky,
// the sun's strength, the shadows' fill and the aerial perspective together,
// since they are all the same scattering. WIPEOUT_HAZE overrides it.
void render_set_haze(float haze);
// The ground dust layer (ARRIDOS_POLISH 6): `amount` times clean air's aerosol
// at the ground, falling off over `height_km`. Metal only.
void render_set_dust(float amount, float height_km);
// The aerosol's single-scattering albedo per channel and the ground's albedo
// under the sky, from the circuit's pack (KORODERA's smog); NULL keeps the
// defaults Arridos was calibrated with (0.9 grey, the red desert); g is the
// Henyey-Greenstein asymmetry, 0 for the default 0.8. Like the
// haze, a change rebuilds everything made of the air.
// A SURFACE material's own share of the 1995 texel kept as macro variation
// (0.5 for every material unless a pack says otherwise).
void render_set_material_macro(int material, float macro);
// Stops DARKER than the meter's mood, by day and at night; a circuit's own
// (Korodera's smog). 0 everywhere else.
void render_set_exposure_bias(float day, float night);
void render_set_aerosol(const float *albedo, const float *ground, float g);
// The clouds (ARRIDOS_POLISH 6): kind 0 none, 1 cirrus, 2 cumulus; cover 0-1;
// the wind's speed and the direction it blows toward. Metal only.
void render_set_clouds(int kind, float cover, float wind_mps, float wind_deg);
// The race's game clock, which the clouds drift on - so two seeded runs see
// the same sky and a stopped world a stopped one.
void render_set_weather_time(float seconds);
// Heat shimmer (ARRIDOS_POLISH 6) through the distortion stage, 0 off, 1 full.
// Metal only.
void render_set_heat_shimmer(float strength);
// Frost on the ships' hulls under photoreal (Silverstream), 0 none.
void render_set_frost(float amount, float feather);
// THE WATER (a pack's water_texture): how choppy - 0 the calm ripples, 1 short
// steep wind waves with foam on the crests - and the wind's heading, blowing
// toward, degrees (x sin, z cos). Metal only.
void render_set_water(float chop, float wind_deg);
// HULL DETAIL (CINEMATIC 1): panel seams, coat variation and grime on the
// ships' hulls, anchored in each hull's own object space. seams, grime and
// coat are strengths (0 off, 1 the default look); dust_rgb the colour the
// circuit's road grime takes, 0-1 linear (NULL a neutral grey-brown).
// CINEMATIC only.
void render_set_hull_detail(float seams, float grime, float coat, const float *dust_rgb);
// CONTACT SHADING (CINEMATIC 1): each ship's underside as a quad of four
// world-space corners (nose left, nose right, tail right, tail left), whose
// exact form factor darkens the ambient light on what lies under it. Set
// once a frame before the world is drawn. CINEMATIC only.
#define RENDER_CONTACT_MAX 8
void render_set_contact_occluders(const vec3_t *quads, int count);
// A circuit's glow as a multiple of the default under photoreal (1 none).
void render_set_glow_scale(float scale);
// VECTOR LOOK (VECTREX.md): glowing lines on black, under the CINEMATIC look
// only - the save's row, F6, WIPEOUT_VECTOR. The GL arm ignores it.
void render_set_vector_look(int on);
// The look's PALETTE (VECTREX.md): one of four phosphor schemes, chosen by the
// race class - VENOM green, RAPIER amber - or WIPEOUT_VECTOR_PALETTE. The game
// reads it for the exhaust jets; the shaders through material_params.
typedef struct {
	const char *name;
	float floor[3];     // the road
	float barrier[3];   // the track's walls
	float scenery[3];   // the 1995 props and the drape
	float terrain[3];   // the hills beyond the circuit
	float hull[3];      // the ships (half the team's hue mixed in)
	float jet[3];       // the exhaust flames
	float vibe;         // RAINBOW+: how much it moves to the music (0-1, through a fade)
	float plus;         // RAINBOW++: how much it is on (0-1, through a fade)
} render_vector_palette_t;
// The value: 0-3 a palette, 4 RAINBOW; bits 16 and 32 rainbow by role; 64
// RAINBOW+ (the music's beat); 128 RAINBOW++ (RAINBOW_PLUS_PLUS.md, implies 64).
void render_set_vector_palette(int index);
const render_vector_palette_t *render_vector_palette(void);
// Whether THIS frame draws the vector look (the game's cosmetic switches ask
// it: the vapour ropes, the night lights, the flames' colour).
bool render_vector_look(void);
// Whether effects carried by a moving thing (a ship's flames) should hand over
// that thing's motion (render_set_prev_model_mat with last frame's pose times
// the inverse of this frame's, then render_set_model_mat(identity)): true only
// while frame interpolation runs (FRAME_INTERP.md), so no other frame moves.
bool render_motion_anchors(void);
// FRAME INTERPOLATION (FRAME_INTERP.md): MetalFX's frame interpolator makes a
// frame between every two on photoreal race frames. F7 or WIPEOUT_FRAMEGEN.
// A no-op on GL.
void render_set_framegen(bool on);
bool render_framegen(void);
// 1 while the TRACK is drawn (race_draw), 0 for everything else: the palette
// tells the road and its barriers from the scenery by it.
void render_set_vector_class(int cls);
// The next triangle pushed draws these of its edges as GLOWING lines under the
// vector look (bit i: the edge opposite corner i) - the road's outer edges.
void render_set_vector_glow_next(int edges);
// RAINBOW++ (Stage 3): the next triangle pushed draws these of its edges as
// MUSIC lines (bit i the edge opposite corner i) at a level (0-1) in a hue
// (0-1 round the wheel) - kind 0 the road's spectrum ladder, 1 a tunnel ring.
void render_set_vector_music_next(int edges, float level, float hue, int kind);
// RAINBOW++ (Stage 4): every triangle pushed from now draws its edges as
// music lines (kind 1) at this level and hue - a landmark's outline - until it
// is set to a level of 0.
void render_set_vector_music_sticky(float level, float hue);
// RAINBOW++ (Stage 4): the sky's music once a frame - the bass and the
// hi-hats, 0-1 each (the horizon's lift, the stars' twinkle).
void render_set_vector_sky_music(float bass, float hats);
// RAINBOW++'s BREAKDOWN AND DROP (Stage 5), once a frame: how deep in a
// breakdown the music is (0-1, eased) and the seconds since the last drop
// (99 none).
void render_set_vector_drop(float breakdown, float drop_age);
// RAINBOW++'s TUNNEL PULSES (18 Nov; the author: "it just looks like a coloured pulse
// travelling down the existing wireframe"): up to four slabs of light across
// the road, each twelve floats - the centre and its strength, the direction
// along the road and the half thickness (world units), the colour. Whatever
// lines of the world lie in a slab take its colour. Once a frame, before the
// world is drawn; a count of 0 is none.
#define RENDER_VECTOR_PULSES_MAX 4
void render_set_vector_pulses(const float *rows, int count);
// RAINBOW++'s CLEAN CONTOURS (Stage 6), at each race's load before the scene:
// whether the race is under RAINBOW++.
void render_set_contour_clean(bool on);
// PHOSPHOR TRAILS (save.phosphor_trails), once a frame: 0 off, 1 on.
void render_set_vector_phosphor(float on);
// VECTOR HUD's colour (0 AMBER, 1 GREEN): the vector racecam on a billboard
// is shown in the other one.
void render_set_vector_hud(int hud);
// Offer a texture as SIGNAGE for the vector look: kept (true) if its picture
// reads as a sign - then it is drawn there as contour lines, like a poster.
bool render_texture_mark_sign(uint16_t texture_index, int hint);
// RAINBOW+ (11 Nov): the music's beat, once a frame - the pulse (1 on the beat),
// where in the beat (0-1), the loudness and the rainbow's phase.
void render_set_music_vibe(float pulse, float beat_phase, float energy, float flow);
// RAINBOW++ (RAINBOW_PLUS_PLUS.md Stage 1): each ship's TEAM NEON, rgb 0-1 a
// ship (up to 12); where its glow falls on the road, xyz and a strength (4 a
// ship, w 0 none); and the player's index - once a frame. The GL arm ignores it.
void render_set_vector_ship_colours(const float *rgb, const float *glow, int count, int player);
// A circuit's NIGHT SKY (12 Oct): the stars as a multiple of their level (0
// none - Korodera's smog and factory light), and a deep-blue AIRGLOW over the
// whole sky, strongest toward the horizon, as a display level (0 none -
// Firestar's 1995 night is blue-black, not black).
// `moons` 1 is Mars' two for the crescent. `follow` (0-1) is how far the
// stars, the moons and a town's glow follow the frame's exposure away from
// the moonlit mood: 0 they dim wherever the frame is exposed for lamps
// (every circuit before Firestar), toward 1 they hold their level there.
void render_set_night_sky(float stars, float airglow, int moons, float follow);
// A circuit's gain on every spot (headlamps, street lamps), 1 none - for a
// circuit whose night is exposed for its own lamps (Firestar's colony), where
// headlamps at their moonlit strength vanish.
void render_set_spot_gain(float gain);
// How far the exposure may move from the circuit's mood toward the light read
// ahead, in EV (0 the default 1.5).
void render_set_exposure_range(float ev, float night_ev);
// Another planet's air under photoreal: Rayleigh and ozone as multiples of
// Earth's, the dust's phase g in blue (0 the same as the other channels).
void render_set_planet(float rayleigh, float ozone, float g_blue);
// Sky launches on a schedule: every period_s (0 the single launch), plumes
// living plume_s, pads spread_km either side.
void render_set_spaceport(float period_s, float plume_s, float spread_km);
// SKY EVENTS (ARRIDOS_POLISH 7c), photoreal, Metal only: a rocket launch from a
// pad at (pad_x, pad_z) world km, lifting off `launch_at` seconds into the
// weather clock (< 0 none) and pitching over toward `heading_deg`, its plume at
// `scale`; and `contrails` aircraft (0-4) crossing the sky round (centre_x,
// centre_z) km, laid out from `seed`.
// `launch_at` may be negative - lifted off before the race loaded (the harness
// uses it to catch a launch in flight); RENDER_NO_LAUNCH is none.
#define RENDER_NO_LAUNCH -1.0e9f
void render_set_sky_events(uint32_t seed, float launch_at, float pad_x, float pad_z, float heading_deg, float scale,
                           int contrails, float centre_x, float centre_z);
// MOONLIT RACES (ARRIDOS_POLISH 8a): the bearing the moon stands on at NIGHT,
// as atan2(z, x) in degrees - the circuit's most open sky.
void render_set_moon_bearing(float deg);
// A town's light on the night sky over one bearing (atan2(z, x), degrees, as
// the moon's): `level` a multiple of the stars' level, 0 none. Metal only.
void render_set_town_glow(float level, float bearing_deg);
// How many stops above the light read ahead a tunnel is exposed at night,
// between the night's mood and the tunnels' 2.5 (content_pack_t
// .night_tunnel_offset; 6 unless a pack says). Metal only.
void render_set_night_tunnel_offset(float stops);
// The EV a tunnel is exposed at by day, and the most at night (content_pack_t
// .tunnel_ev and .tunnel_ev_night; 2.5 for both unless a pack says).
// WIPEOUT_TUNNEL_EV wins over both. Metal only.
void render_set_tunnel_ev(float ev, float night_ev);
// The irradiance volume's probe spacing in world units (content_pack_t
// .gi_cell_m), for the next render_set_world_geometry. WIPEOUT_GI_CELL wins.
// Metal only.
void render_set_gi_cell(float units);
// A race has just loaded and its first frame is about to be drawn: treat the
// scene/HUD seam as already crossed, so that first frame is a photoreal one
// rather than the single stock frame the one-frame-stale signal gave (the
// loading screen, 14 Oct). Metal only.
void render_race_loaded(void);
// MORNING MIST (Karbonis, 13 Oct): a level pool of fog at `density` per km
// extinction (0 none), full below `level_m` above the circuit's lowest road
// and thinning over `depth_m` above that, and a band of hill mist centred
// `band_m` above the level (0 none), `band_depth_m` thick. Marched through
// per pixel in a pass of its own, lit by the sun and the sky. Metal only;
// photoreal frames only.
void render_set_mist(float density, float depth_m, float level_m, float band_m, float band_depth_m);
// Where the circuit's lowest road lies (world y, Y-down), which the mist's
// level is measured from. Set once a race from the track bake.
void render_set_mist_ground(float lowest_road_y);
// THE STORM (Korodera, 14 Oct): a lightning flash this frame - its strength
// (0 none; the sky overhead brightens by 1 + strength toward the bolt) and
// the bolt's bearing from the camera in the plan, a unit (x, z). Set every
// frame by storm_update. Metal only.
void render_set_storm(float flash, float bx, float bz);
// This texture is INTERFACE ART - a glyph sheet, the speedo facia, an icon -
// drawn at an integer scale in the HUD. A renderer may keep a magnified copy
// of it (the Metal arm: a 4x xBR upscale in a second atlas, read by the HUD
// pass on photoreal frames only - render_metal_xbr.h). Call it once, after
// render_texture_create, for a texture that lives for the whole process.
void render_texture_mark_ui(uint16_t texture_index);
// THE 1995 ART UPSCALED WHERE IT SHOWS (1 Nov, WISHLIST_24H 4): a texture
// marked as ART - a billboard's poster - is drawn from its xBR copy in the
// second atlas on photoreal SCENE frames, through the filtered sampler and
// with no material lookup (a poster is a lit 1995 texel). The GL arm ignores
// it. OFF since 9 Nov (the author: the original artwork); WIPEOUT_ART_UPSCALE=1 and
// WIPEOUT_MENU_UPSCALE=1 (the menu text) switch them on.
void render_texture_mark_art(uint16_t texture_index);
// Lamps the 1995 art draws as SPRITES - Altima's cyan globes - handed to the
// irradiance volume's bake as small glowing spheres of `radius` world units
// and `radiance` (the sun's units), which it samples on purpose like the lamp
// triangles. They are in no acceleration structure, so they cast no shadow and
// nothing hits them; the volume then carries their light and its bounce.
// Called once per race; n 0 clears them. Metal only.
// `tint`, if not NULL, multiplies each lamp's radiance by its own colour (the
// corridor's street lamps, a colour each); `night_only` lamps are baked only
// while the street lamps are lit (render_headlamps), the volume rebaking
// as that changes.
void render_set_gi_point_lamps(const vec3_t *pos, const vec3_t *tint, int n, float radius, vec3_t radiance, bool night_only);
// The light a race starts under - the same presets as F3 (0 MORNING, 1 NOON,
// 2 EVENING, 3 NIGHT) - unless the harness forced one with WIPEOUT_SUN.
void render_set_time_of_day(int preset);
// HDR (ARRIDOS_POLISH HDR): when true the tonemap stops at SDR white even in an
// HDR window - F4's comparison. Nothing at all outside an HDR window.
void render_set_hdr_compare(bool sdr);
bool render_hdr_compare(void);
// TIME OF DAY, SCRUBBED (17 Oct): move the photoreal sun's clock by `hours`
// (the triggers); the clock in hours, or -1 while a TIME OF DAY preset stands.
// A no-op and -1 on GL.
void render_scrub_time_of_day(float hours);
float render_time_of_day(void);
void render_set_sun_preset(int preset);
int render_sun_preset(void);
const char *render_sun_preset_name(void);
// The world direction TOWARD the sun (unit, Y-down: y is negative while it is
// up), for anything that must stand in a true place against it (FUN's
// rainbow). False - and nothing written - under the moon, off the photoreal
// path and on GL.
bool render_sun_direction(float *xyz);
void render_set_depth_write(bool enabled);
void render_set_depth_test(bool enabled);
void render_set_depth_offset(float offset);
void render_set_screen_position(vec2_t pos);
void render_set_blend_mode(render_blend_mode_t mode);
void render_set_cull_backface(bool enabled);

vec3_t render_transform(vec3_t pos);
void render_push_tris(tris_t tris, uint16_t texture);
// The same triangle again, for the bloom stage: drawn into the bloom source
// after the bright-pass, so it glows whatever its brightness. World space is
// taken at the call - the current model matrix is applied here, because it is
// gone by the time the post chain runs. Kept for the frame, consumed by
// render_scene_post(), and a no-op unless EMISSIVE and BLOOM are both on.
void render_push_emissive(tris_t tris, uint16_t texture);
void render_push_sprite(vec3_t pos, vec2i_t size, rgba_t color, uint16_t texture);
void render_push_2d(vec2i_t pos, vec2i_t size, rgba_t color, uint16_t texture);
void render_push_2d_tile(vec2i_t pos, vec2i_t uv_offset, vec2i_t uv_size, vec2i_t size, rgba_t color, uint16_t texture_index);

uint16_t render_texture_create(uint32_t width, uint32_t height, rgba_t *pixels);
vec2i_t render_texture_size(uint16_t texture_index);
// A texture made after a race has loaded (a lazily made one) is not in the
// photoreal path's cut-out map, which is built when the race's materials are;
// this adds it, so its transparent texels are cut out of a lit surface.
void render_texture_mark_cutout(uint16_t texture_index);
// An image file from the asset path (content/...), decoded and resampled to
// width x height straight RGBA. False where it is missing or this renderer
// cannot decode (GL).
bool render_load_image(const char *path, uint32_t width, uint32_t height, rgba_t *pixels);
// A sheet of glyphs from a real typeface, for FUN's CARTOON HUD (hud.c): cols
// cells of `cell` pixels across and as many rows as the glyphs need, then the
// same again to the right with each glyph `outline` pixels fatter. White,
// coverage in alpha; `advance` takes each glyph's advance in cell pixels; '@'
// is a filled disc. False where there is none (OpenGL).
bool render_font_sheet(const char *glyphs, int cols, int cell, float outline, rgba_t *pixels, float *advance);
// A texture the HUD pass reads through a filtered sampler however much it is
// magnified (the atlas is otherwise magnified texel for texel). Metal.
void render_texture_mark_smooth(uint16_t texture_index);
// FUN's item icons: `count` vector pictograms on octagon tiles, `cols` across,
// each in a `cell`-pixel square, into `pixels` (straight alpha). The first
// eighteen are indexed by weapon type. style 1 SOLID, 2 NEON, 3 SEGMENT.
// False where the renderer cannot (the GL arm).
bool render_fun_icons(int style, int count, int cols, int cell, rgba_t *pixels);
// FUN'S MOVING SCENERY: the sprites pushed from here on lean and stretch about
// their foot - the top edge moved `lean` of the sprite's height along its own
// width, the height times `stretch` - or about their head if `hang` (a sprite
// that hangs from its point). (0, 1, false) is a plain sprite, and what every
// caller must put back. Geometry only: no state flush. Metal arm.
void render_set_sprite_sway(float lean, float stretch, bool hang);
void render_texture_replace_pixels(int16_t texture_index, rgba_t *pixels);
uint16_t render_textures_len(void);
void render_textures_reset(uint16_t len);
// The atlas's free space, in its 32-pixel grid cells above the skyline (of
// 4096): what a load may still take. THE THREE-GAME MIX (5 Nov) asks before
// it keeps a second and third game's hulls in a race.
int render_atlas_free(void);
// The height the scene is being drawn at this frame (0 on the GL arm): what
// dynamic resolution has settled on, for a reel's on-screen caption.
int render_scene_lines(void);
// Whether the atlas could still take n textures of these sizes (pairs of
// width and height in texels), in this order: the allocator run on a copy.
bool render_atlas_fits(const uint16_t *sizes, int n);
void render_textures_dump(const char *path);

#endif
