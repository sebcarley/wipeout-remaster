// The Metal arm of the renderer (PHOTOREAL.md M2).
//
// It draws the stock game: one atlas, one game shader, one batched triangle
// buffer flushed on every state change, an offscreen colour buffer at the
// resolution the ladder asks for, and a present blit to the drawable. That is
// deliberately the same shape as render_gl.c rather than a better one - the M2
// gate is parity against GL, and the way to fail it is to improve something in
// passing. The effect toggles and the post chain are still stubs; they arrive
// with the lighting in M3, by which point there is something worth compositing.
//
// GL REMAINS THE REFERENCE and is not touched by this arm.
//
// THREE THINGS ARE NOT THE SAME AS GL, and each is a correctness fix rather
// than a preference:
//
//  - DEPTH GOES TO [0,1], NOT [-1,1]. Metal clips z below 0, so feeding it a
//    GL projection matrix throws away everything in the near half of the
//    frustum. There are therefore two 3D projections: the GL-convention one
//    that render_transform() returns, because race.c and hud.c compare its z
//    against 1.0 and must keep reading what they always read, and a
//    Metal-convention one that reaches the shader.
//  - THE WINDING IS DECLARED, NOT LEFT AT THE DEFAULT. Metal's default front
//    face is CLOCKWISE and GL's is counter-clockwise, so the default culls
//    exactly the triangles GL keeps. Both APIs put NDC +y at the top of the
//    picture and Metal's viewport y counts down from there while GL's window y
//    counts up, which flips the signed area - and that second flip cancels the
//    first, so GL's CCW front face is Metal's CCW one after all.
//
//    MEASURED, not reasoned: with this set the wrong way the WORLD STILL LOOKS
//    RIGHT, because race.c draws the track, the sky and the scene props with
//    culling off - so the whole visible picture survives either way and the
//    only thing that vanishes is the HUD, whose 2D quads are pushed while
//    culling is on. A winding bug here reads as "the HUD is missing", which is
//    nothing like where the fault is.
//  - SCREENSHOTS ARE NOT ROW-FLIPPED. render_gl_screenshot flips because GL's
//    row 0 is the bottom of the picture. Metal's row 0 is the top.
#if !__has_feature(objc_arc)
	#error "render_metal.m must be compiled with -fobjc-arc - see the APPLE arm of CMakeLists.txt"
#endif

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <MetalFX/MetalFX.h>
#include <dispatch/dispatch.h>
#include <os/lock.h>

#include "render.h"
#include "render_api.h"
#include "render_metal_rows.h"
#include "render_metal_shaders.h"
#include "render_metal_sky.h"
#include "render_metal_content.h"
#include "render_metal_gi.h"
#include "render_metal_xbr.h"
#include "render_metal_frost.h"
#include "platform.h"
#include "platform_metal.h"
#include "wipeout/camera.h"
#include "mem.h"
#include "utils.h"
#include "system.h"
#include "movie.h"

#include <stb_image_write.h>

// The same numbers as the GL arm, deliberately duplicated rather than shared.
// They are the desktop values from render_gl.c; the GLES2 branch beside them
// there is vestigial (CLAUDE.md) and has no reason to reach this file. The
// atlas dimensions in particular MUST match: the shader divides uv by them
// (ATLAS_PX, handed to the shader library as it is compiled) and the parity
// gate compares two pictures of one texture pack.
//
// THE ATLAS IS TWICE AS TALL AS IT IS WIDE SINCE 6 NOV (2048 x 4096): ATLAS_SIZE
// cells across, ATLAS_ROWS cells up. The three-game mix (every WipEout 3 hull,
// 2097's HUD, the on-demand adverts) filled a square one on six of the eight
// WipEout 3 circuits and the hull ladder dropped rivals to WipEout's hulls.
// The skyline allocator fills the lowest rows first, so every texture that fit
// before lands where it did, and a uv over the doubled height reaches the
// same texel: CLASSIC, REMASTER and GL byte-identical, measured.
#define ATLAS_SIZE 64
#define ATLAS_ROWS 128
#define ATLAS_GRID 32
#define ATLAS_BORDER 16
#define ATLAS_PIXELS (ATLAS_SIZE * ATLAS_GRID)
#define ATLAS_PIXELS_H (ATLAS_ROWS * ATLAS_GRID)

#define RENDER_TRIS_BUFFER_CAPACITY 2048
#define TEXTURES_MAX 1024

#define NEAR_PLANE 16.0
#define FAR_PLANE (RENDER_FADEOUT_FAR)

// Three frames of vertex data in flight, each its own buffer, handed round by a
// semaphore that the command buffer's completion handler signals. Without it
// the CPU overwrites the triangles the GPU is still reading two frames later -
// which does not crash, and does not look obviously wrong either: it shows up
// as geometry flickering between two poses, which reads as a physics bug.
#define FRAMES_IN_FLIGHT 3
// 24 MB since session 4: at 8 the forest (20,000 sprites) overflowed it
// and dropped the track, the ships and the HUD on the frames it filled.
// 40 MB since 21 Nov: a replay's drone shot with the picture in picture over
// Altima under RAINBOW++ (the forest, the drone show and a third pass of the
// world) filled 24 on dozens of frames in a row.
#define VERTEX_RING_BYTES (40 * 1024 * 1024)

// Laid out to match `uniforms` in the shader: float4 throughout, so neither
// side can pad differently. 256 bytes, asserted on both sides.
typedef struct {
	float view[16];
	float model[16];
	float projection[16];  // JITTERED; this is what rasterises
	// Motion vectors, all jitter-free - the scaler removes the jitter itself
	// from the offset it is given. model_prev is where this object was last
	// frame, which for everything but the ships equals model.
	float vp_cur[16];
	float vp_prev[16];
	float model_prev[16];
	float screen[4];       // xy the screen-position offset, zw the buffer size
	float fade[4];         // xy fadeout near and far; z 1 when the photoreal far fade
	                       // goes into the sky (WIPEOUT_SKY_FADE); w bit 0 when
	                       // photoreal surfaces are cut out rather than blended
	                       // (WIPEOUT_CUTOUT), bit 1 when their texel edges are
	                       // antialiased (WIPEOUT_TEXEL_AA), bit 2 when a bump
	                       // cannot lift a surface out of its own shadow
	                       // (WIPEOUT_BUMP_TERMINATOR), bit 3 when photoreal
	                       // texels magnify smoothly (WIPEOUT_TEXEL_SMOOTH)
	float camera_pos[4];   // xyz the camera, w lighting on/off
	float debug[4];        // x light_debug, y the mip bias, z the reactive value
	float grade[4];        // x = 1 when the target is linear; y retired
	// The photoreal lighting's four numbers. x is the SHARED scale - the same
	// one the sky is drawn with, which is what locks the light and the sky it
	// came from into the same units. y how much of the 1995 baked face colour
	// is kept as tint and occlusion, z how much of that reaches the SUN term
	// (it is hemisphere occlusion, so most of it belongs to the sky), w the
	// ambient's own weight.
	float light[4];
	// The sun shadow. x enable, y the ray origin's lift along the NORMAL in
	// world units, z how much sun a shadowed pixel loses, w how far along the
	// ray to start - which is the bias that matters at a grazing sun.
	float shadow[4];
	// The penumbra filter. x its search radius in pixels, y pixels per world
	// unit at one unit of depth, z the sun's tangent half-angle, w 1 when the
	// shadow is read from the buffer rather than traced in place.
	float shadow2[4];
	// Materials. x bump strength, y specular strength, z how much of the 1995
	// texel a ROAD material keeps as tint, w 1 when materials are bound.
	float material[4];
	// The irradiance volume. gi0: xyz its corner, w 1 when ready (2 for the
	// debug view). gi1: xyz 1 over its extent, w how much of the baked face
	// level still counts as occlusion against it.
	float gi0[4];
	float gi1[4];
	// The explosion's draws (particle.c, render_set_effect): x an unlit draw's
	// emissive strength, y 1 for lit smoke, z the soft-edge distance; w 1 when
	// the draw writes depth (encoder_push_uniforms).
	float effect[4];
	// The ambient occlusion (ao_trace_fs). x 1 when the filtered shadow
	// buffer's second channel holds it this frame, y its radius in world
	// units, z how much of it the ambient takes, w how many directions over
	// the whole sphere the trace casts (half face away and are skipped).
	float ao[4];
	// The air's sun visibility (air_trace_fs): x 1 when the filtered shadow
	// buffer's third channel holds it this frame, y points per view ray, z
	// how much of the shaded share the haze loses (0-1), w unused.
	float air[4];
	// CINEMATIC 4: x 1 when the reflection trace ran this frame, y the road's
	// wetness, z the hulls' traced reflection; all 0 unless CINEMATIC.
	float cine[4];
	// THE BILLBOARD DIRECTOR CAM (18 Oct): x the screen's gain while a board
	// shows the feed (0 between feeds), y its static (0-1), z the clock, w
	// display white. feed_rect: the poster's rectangle in the atlas (texels:
	// x, y, w, h) - only its pixels take the feed. feed_fx: x how glitchy
	// the circuit's screens are (Korodera's), y z w unused.
	float feed[4];
	float feed_rect[4];
	float feed_fx[4];
	// VECTOR LOOK (VECTREX.md): x the frame's exposure scale (0 when the look
	// is off), y how much of the shading the faces keep, z a line's radiance
	// (its display level over the exposure), w a line's half width in the
	// buffer's pixels.
	float vector[4];
	// The vector racecam (14 Nov): rgb the one colour a billboard's feed is
	// shown in under the vector look - the opposite of the HUD's - w 1 while
	// the look is on (0: the cinematic LED wall).
	float feed_mono[4];
	// A MONITOR WALL (render_set_feed_wall, 21 Nov): the second texture's
	// atlas rectangle in texels (z 0 none), and the colour the feed is shown
	// in (w the strength, 0 its own colours).
	float feed_rect2[4];
	float feed_tint[4];
	// FUN's CARTOON road (render_set_track_class, 30 Nov): x the track class
	// of the draw - 0 not track, 1 the road's faces, 2 the faces beside them
	// whose vertex colours carry the kerb's coordinates (track.c). yzw spare.
	float toon[4];
} metal_uniforms_t;

_Static_assert(sizeof(vertex_t) == 36, "vertex_t must match vertex_in in the shader");
_Static_assert(sizeof(metal_uniforms_t) == 752, "metal_uniforms_t must match uniforms in the shader");

typedef struct {
	vec2i_t offset;
	vec2i_t size;
} render_texture_t;


// ---------------------------------------------------------------------------
// state

static render_texture_t textures[TEXTURES_MAX];
static uint32_t textures_len = 0;
// A texture's place in the atlas, for code where a parameter called
// `textures` shadows the array (render_metal_set_world_surfaces).
static inline int textures_atlas_offset_x(uint16_t t) { return textures[t].offset.x; }
static inline int textures_atlas_offset_y(uint16_t t) { return textures[t].offset.y; }
static uint32_t atlas_map[ATLAS_SIZE] = {0};
static bool atlas_mipmap_is_dirty = false;

static vec2i_t screen_size;
// What the game is laid out in and what reaches the drawable. render_size()
// returns this, so the HUD and the menus are always at full resolution even
// when the 3D scene behind them is not.
static vec2i_t backbuffer_size;
// What the 3D scene is actually rasterised at. Equal to backbuffer_size unless
// a reconstruction mode is running, in which case it is the smaller buffer the
// scaler is fed.
static vec2i_t scene_size;
static render_resolution_t render_res = RENDER_RES_NATIVE;

// PHOTOREAL.md M2's reconstruction ladder. `recon_wanted` is what the debug key
// or the harness asked for; `recon_active` is what is running this frame, which
// differs when a scaler refused, when the scene is not being drawn (the menus
// never cross the scene/HUD seam) or on the first frame after a size change.
// SPATIAL by default (the author, 12 Oct: "Spatial works - make that default.
// (Temporal causes jitter)"), but only on PHOTOREAL frames while nobody has
// chosen: CLASSIC stays the native picture that matches GL. F2 or
// WIPEOUT_RECON is a choice, and holds on every frame.
static render_recon_t recon_wanted = RENDER_RECON_SPATIAL;
// The modes with a history: jittered, motion vectors, post stages after the
// upscale, one size only.
static inline bool recon_temporal_family(render_recon_t m) {
	return m == RENDER_RECON_TEMPORAL || m == RENDER_RECON_DENOISED;
}
static bool recon_chosen = false;
static render_recon_t recon_active = RENDER_RECON_NATIVE;
static bool recon_this_frame = false;
// True while the scene pass carries a motion attachment, which is exactly when
// TEMPORAL is running: SPATIAL has no history, so vectors would cost bandwidth
// for nothing.
static bool motion_this_frame = false;
static vec2i_t current_target;
// The HUD pass has no motion attachment, so it needs the colour-only pipelines
// even on a frame that is writing motion.
static bool in_hud_pass = false;
static bool vector_audit = false;   // WIPEOUT_VECTOR_AUDIT on a vector frame
static bool seam_crossed_last_frame = false;
static bool seam_crossed_this_frame = false;
static bool race_loaded_hint = false;   // render_race_loaded: the next frame is a race's first
static bool recon_history_reset = true;

// The scene renders at this fraction of the output when reconstructing.
// 1600x900 into 2560x1440 is the pair PHOTOREAL.md measured its verdict on.
#define RECON_SCENE_NUM 5
#define RECON_SCENE_DEN 8

// The CPU-convention 3D projection, GL's [-1,1] depth, kept because
// render_transform() hands its z to race.c and hud.c and they compare it
// against 1.0. The GPU gets projection_mat_3d_gpu instead.
static mat4_t projection_mat_2d = mat4_identity();
static mat4_t projection_mat_3d = mat4_identity();
static mat4_t projection_mat_3d_gpu = mat4_identity();
static mat4_t view_mat = mat4_identity();
static mat4_t sprite_mat = mat4_identity();
static float sprite_lean = 0.0f, sprite_stretch = 1.0f;   // render_set_sprite_sway
static bool sprite_hang = false;
static mat4_t current_model_mat = mat4_identity();
static mat4_t prev_model_mat = mat4_identity();
static bool prev_model_armed = false;

// For the motion-vector pass. The jittered current view-projection is what
// produced the depth buffer; the two unjittered ones are what the vectors are
// measured between. See the note in the shader.
static mat4_t vp_cur_plain = mat4_identity();
static mat4_t vp_prev_plain = mat4_identity();
static bool vp_prev_valid = false;
static float jitter_px_x, jitter_px_y;
static uint32_t jitter_index = 0;
// WIPEOUT_JITTER_SIGN=-1 flips what is handed to MetalFX, so the two
// possibilities can be raced against a native reference on a still camera
// rather than argued about. See the note at the encode.
static float jitter_sign_x = 1.0f, jitter_sign_y = 1.0f;
static float jitter_scale = 1.0f;
static bool motion_enabled = true;
static bool reactive_enabled = true;
static float recon_scale_override = 0.0f;
// RENDER SCALE (VIDEO page, 12 Oct): the scene's fraction of the output under
// reconstruction. 5/8 is the size the author accepted in motion on 21 Sep.
static float render_scale_frac = (float)5 / (float)8;
static int render_scale_index = 0;
// VISUALS (GRAPHICS page, 9 Nov, VISUAL_TIERS.md): 0 FLAT OUT, 1 RACE PACE,
// 2 SHOWROOM, 3 PHOTO FINISH, -1 the old RENDER SCALE rows above (the
// harness's reels and timedemos). A step sets the scene's height in LINES
// from the output's height, so it means the same at 540p and at 1080p, and
// never leaves MetalFX fewer than 405 lines to work from unless the output
// itself is smaller: 480x270 doubled is what read as "AI upscaling" (the author,
// 9 Nov). Where the scene equals the output, MetalFX is skipped.
static int visuals_tier = -1;
static float visuals_frac(int tier, float h) {
	float lines;
	switch (tier) {
		// THE RETIER (19 Nov, after the lean pipelines; the author: "Yes, retier"):
		// at 1080p the steps were 540, 540, 720 and 810 lines - the first two
		// the same size, then a cliff that lost a third of the frame rate.
		// They are 450, 540, 630 and 720 now, each with a frame rate it is
		// sized for there (120+, 90+, 75, 60). At 720p they are as they were
		// (405, 450, 540, 720), which the bench found well spaced.
		case 0:  lines = fmaxf(fminf(h, 405.0f), h * (5.0f / 12.0f)); break;
		case 1:  lines = fmaxf(fminf(h, 405.0f), fmaxf(fminf(h * 0.625f, 540.0f), h * 0.5f)); break;
		case 2:  lines = fmaxf(fminf(h, 540.0f), h * (7.0f / 12.0f)); break;
		default: lines = fmaxf(fminf(h, 720.0f), h * (2.0f / 3.0f)); break;
	}
	return fminf(lines / h, 1.0f);
}
// DYNAMIC RESOLUTION (22 Oct; GRAPHICS > DYNAMIC RES, WIPEOUT_DYNAMIC_RES=fps):
// the scene's size stepped DOWN from the RENDER SCALE row's (the ceiling)
// while the GPU's recent frame time is over the budget of a target frame
// rate, and back up once it is well under. A full rebuild at a switch
// measured 130-150 ms of CPU (the MetalFX scalers are most of it), so the
// scalers for every step are made once, up front, and a switch remakes only
// the scene-sized targets. Not under the temporal scaler (its history is
// one size), nor under WIPEOUT_RECON_SCALE or the renderscale A/B.
// STEPS ABOVE THE ROW'S SIZE (CINEMATIC_FPS_2.md E, 19 Nov; render_set_
// dynamic_sharpen, DYNAMIC SHARPEN on the menu, WIPEOUT_DYNAMIC_UP): with the
// row on, spare frame time under the target is spent on LINES - the scene
// stepped up past the VISUALS row's size, to the output's at most - and given
// back the moment a frame runs over. Off, DYN_BASE is the ceiling as before.
#define DYN_STEPS 9
#define DYN_BASE 5
static const float dyn_step_frac[DYN_STEPS] = { 1.6f, 1.45f, 1.32f, 1.2f, 1.1f, 1.0f, 0.9f, 0.82f, 0.75f };
static int dyn_target_fps = 0;     // 0 off
static int dyn_step = DYN_BASE;    // DYN_BASE the row's own size
static bool dyn_up = false;
static bool dyn_debug = false;
static float scene_frac(void);
// A step's share of the output: never more than all of it.
static float dyn_frac_of(int step) {
	return fminf(scene_frac() * dyn_step_frac[clamp(step, 0, DYN_STEPS - 1)], 1.0f);
}
static int dyn_top(void) {
	return dyn_up ? 0 : DYN_BASE;
}
static double dyn_last_switch = 0.0;
static bool dyn_prewarming = false;
// What the controller reads (26 Oct, it hunted): the GPU's BUSY time a frame -
// each command buffer from where the one before it ended (or its own start,
// if the GPU sat idle between them) to its own end - so the overlap between
// frames is counted once. A frame's span (gpu_ms_recent) counts it twice: at
// a 1710x1041 window it read 9-23 ms on frames that took 8.3, so the step
// fell to the floor and climbed back every few seconds (10-12 switches in
// 45 s). When the GPU is the limit the busy time is the frame interval; when
// it is not, it is less, and vsync cannot pin it. Averaged over a window of
// game-independent wall time, restarted at every switch so the new size is
// judged on its own frames.
static double dyn_busy_sum = 0.0;  // ms, since dyn_window_t0
static int dyn_busy_frames = 0;
static double dyn_window_t0 = 0.0;
static double dyn_prev_end = 0.0;  // the last command buffer's GPUEndTime, s
static double dyn_up_hold = 2.5;   // s under budget before a step up; backs off
static double dyn_last_up = -100.0;
static void make_scene_targets(void);
static void render_metal_create_scalers(void);
static bool jitter_fixed = false;
static float jitter_fixed_x = 0.0f, jitter_fixed_y = 0.0f;
// Diagnostics for the reconstruction bring-up, all off by default.
//   WIPEOUT_MFX_BYPASS=1  render small and blit up with no scaler at all. THE
//                         BASELINE: without it there is no way to say whether a
//                         scaler is earning its cost or merely running.
//   WIPEOUT_MFX_RESET=1   throw the history away every frame, which tells you
//                         whether there is any history being used.
//   WIPEOUT_MIP_BIAS=x    override log2(render/target).
static bool mfx_bypass = false;
static bool mfx_reset_always = false;
static bool mip_bias_override = false;
// WIPEOUT_ATLAS_LINEAR=1: sample the atlas filtered (trilinear, 16x
// anisotropic) at every resolution. Supersampling otherwise switches to
// nearest - the GL arm's deliberate choice, which the parity gate needs - and a
// flicker reference (test/flicker.py) sampled nearest aliases the very
// textures the test samples filtered, which is no reference at all.
static bool atlas_linear_always = false;
static float mip_bias_value = 0.0f;

static metal_uniforms_t uniforms;
static bool uniforms_are_3d = false;

static tris_t tris_buffer[RENDER_TRIS_BUFFER_CAPACITY];
static uint32_t tris_len = 0;

static render_stats_t running_stats;
static render_stats_t end_stats;

static id<MTLDevice> mtl_device;
static id<MTLCommandQueue> mtl_queue;
static id<MTLRenderPipelineState> pipeline_game[2];   // indexed by render_blend_mode_t
static id<MTLRenderPipelineState> pipeline_blit;     // into an offscreen BGRA8 target
static id<MTLRenderPipelineState> pipeline_blit_hdr; // into REMASTER's RGBA16Float one
static id<MTLRenderPipelineState> pipeline_atlas_copy; // 2097's live screens, into the atlas
#define LIVE_SCREENS_MAX 8
static int16_t live_screens[LIVE_SCREENS_MAX];
static int live_screens_len;
static id<MTLRenderPipelineState> pipeline_present;  // into the drawable, whose format can differ
static id<MTLRenderPipelineState> pipeline_movie;    // into a movie export's BGRA8 pixel buffer (movie.h)
static id<MTLDepthStencilState> depth_state[4];       // [test << 1 | write]
static id<MTLDepthStencilState> depth_state_rev[4];   // the same, for reversed-Z (Greater)
static id<MTLDepthStencilState> depth_state_rev_eq[4]; // and GreaterEqual, over the prepass's depth
// THE SCENE SHADES EACH PIXEL ONCE (12 Oct, the optimisation pass). The
// shadow prepass already lays down the nearest opaque lit surface's depth,
// and the scene pass used to clear it and draw everything again - and the
// scene's shader can discard (cut-outs), which stops the GPU skipping a
// hidden pixel before shading it: the terrain paid +8 ms for that until it
// got early depth tests. So where the two share a depth buffer (under
// reconstruction) the prepass KEEPS its depth, the scene pass loads it, and
// the scene's test passes at equal depth, so a hidden fragment fails before
// it is shaded. Both draw through game_vs with an invariant position, so the
// depths agree to the bit. The prepass's depth holds only what the scene
// draws solid - it applies the same cut-out test and leaves out unlit
// surfaces. WIPEOUT_DEPTH_REUSE=0 is the control, WIPEOUT_AB=depthreuse the
// cost.
static bool depth_reuse = true;
static bool depth_preloaded = false;
static id<MTLRenderPipelineState> pipeline_game_mv[2];  // the scene pass while reconstructing: colour + motion
static id<MTLTexture> atlas_texture;
// THE INTERFACE ART UPSCALED (14 Oct, render_metal_xbr.h). A second atlas
// the same size as the first, holding a 4x xBR copy of every texture the game
// marks as interface art (render_texture_mark_ui: the glyph sheets, the speedo
// facia, the weapon icons, the reticle), with the same border and allocator.
// On a photoreal frame the HUD pass reads a marked texture from here through
// a filtered sampler instead of the nearest-magnified 1995 texels; CLASSIC,
// the menus and the GL arm never see it, and the first atlas is untouched, so
// no texture index moves.
static id<MTLTexture> atlas_hi;
static uint32_t atlas_hi_map[ATLAS_SIZE] = {0};
static bool atlas_hi_dirty = false;
static render_texture_t textures_hi[TEXTURES_MAX];
static bool texture_has_hi[TEXTURES_MAX];
static bool seal_enabled = true;   // WIPEOUT_SEAL=0: the 1995 scenery's hairline gaps left open (the seal kernel)
static id<MTLComputePipelineState> pipeline_seal;
static id<MTLTexture> seal_scratch;
static bool hud_upscale_enabled = false;  // WIPEOUT_HUD_UPSCALE=1 switches it on (off since the author's look, 14 Oct)
// THE ART AND THE MENUS (1 Nov, WISHLIST_24H 4 and 10): a texture's hi copy
// is of a KIND - 1 interface art (the HUD under WIPEOUT_HUD_UPSCALE, the
// menus' text under menu_upscale_enabled), 2 art (a billboard's poster, on
// photoreal scene frames under art_upscale_enabled).
static uint8_t texture_hi_kind[TEXTURES_MAX];
// Both OFF since the author's frost reel (9 Nov): "switch back from the ai upscaled
// billboards back to the original artwork please. And for the 1995 font."
static bool art_upscale_enabled = false;   // WIPEOUT_ART_UPSCALE=1 on
static bool poster_contours = true;        // WIPEOUT_VECTOR_POSTERS=0: no contour copies (the vector look's posters stay a faint fill)
// RAINBOW++ Stage 6, THE CLEAN CONTOURS: the game says at each race's load
// whether it races under RAINBOW++ (render_set_contour_clean); then the signs'
// contours are built cleaner and the cut-out sprites' outlines read smoother.
// Under every other palette the vector look stays as the author froze it (24 Oct)
// until he says otherwise. WIPEOUT_VECTOR_CLEAN=0|1 forces it either way.
static bool contour_clean = false;
static int contour_clean_forced = -1;
// THE VECTOR TRACE (Stage 6, way 3; the author, 18 Nov: "find contours and vector
// trace may be the way to go"): with the clean contours, a sign's boundaries
// are traced into strokes and simplified, and its distance field is measured
// to the strokes exactly. WIPEOUT_VECTOR_TRACE=0 keeps the texel chamfer.
static bool contour_trace = true;
static float contour_clean_bias = 3.0f;    // WIPEOUT_VECTOR_CLEAN_BIAS: the cut-out outline's mip bias
static bool menu_upscale_enabled = false;  // WIPEOUT_MENU_UPSCALE=1 on
// A lit sprite (a tree, a cactus) takes the air's shadow as a surface does
// (9 Nov): WIPEOUT_SPRITE_AIR=0 is the old whole table.
static bool sprite_air_enabled = true;
static bool batch_hi = false;      // the pending batch samples atlas_hi
// A texture the HUD pass reads through the filtered sampler (FUN's CARTOON
// HUD's typeface, render_texture_mark_smooth), and the batch and encoder
// state for it, as batch_hi and encoder_hi are for the second atlas.
static bool texture_smooth[TEXTURES_MAX];
static bool batch_smooth = false, encoder_smooth = false;
static int feed_texture = -1;   // the poster taking the feed now, for the flush's hi-atlas rectangle
static bool encoder_hi = false;    // what texture 0 holds on the current encoder
// The full-resolution target: the HUD is drawn into it, the scaler writes into
// it, and it is what the present blit reads.
static id<MTLTexture> backbuffer_texture;
// ANTIALIASING (ARRIDOS_POLISH 5): the tonemap writes here instead of the
// backbuffer when a post filter runs, and the filter writes the backbuffer.
static id<MTLTexture> aa_ldr;

// THE DISPLAY-SPACE FORMAT (ARRIDOS_POLISH HDR): the backbuffer, everything the
// HUD and the CLASSIC scene are drawn into, and the antialiasing input. 8-bit
// on an SDR window, as it always was. In an HDR window it is half-float, because
// the tonemap now writes past SDR white and an 8-bit target would clip it there
// before the present ever saw it - which is why WIPEOUT_EDR alone, before this
// item, changed no pixel. Fixed for the process, like the layer it matches.
static MTLPixelFormat bb_format(void) {
	return platform_metal_edr_active() ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm;
}

// HOW FAR PAST SDR WHITE THE TONEMAP REACHES: the display's headroom right now,
// in an HDR window, and exactly 1 - today's curve - anywhere else. The headroom
// is macOS's live grant, 1.0 being SDR white at the user's brightness, so
// everything below the curve's knee looks the same in both and only the
// highlights - lamps, pads, flames, the sun's and the moon's discs - climb
// into the room the display has. hdr_compare is F4: SDR white in the same
// window, the A/B by eye. hdr_peak caps it (WIPEOUT_HDR_PEAK).
static bool hdr_compare = false;
static float hdr_peak = 16.0f;
// DISPLAY CALIBRATION (render_set_calibration): the black level's exponent
// (CINEMATIC only) and the peak the shoulder may reach (0: the display's own).
static float cal_black_gamma = 1.0f;
static float cal_peak = 0.0f;
static id<MTLRenderPipelineState> pipeline_calibration, pipeline_tonemap_hud;

static float hdr_target(void) {
	// A movie export is an 8-bit SDR file: the curve rolls off to SDR white,
	// as F4's comparison does, rather than clipping highlights at it.
	if (!platform_metal_edr_active() || hdr_compare || movie_active()) {
		return 1.0f;
	}
	float t = fminf(fmaxf(platform_metal_edr_headroom(), 1.0f), fmaxf(hdr_peak, 1.0f));
	return cal_peak > 0.0f ? fminf(t, fmaxf(cal_peak, 1.0f)) : t;
}
static id<MTLRenderPipelineState> pipeline_fxaa;
static id<MTLRenderPipelineState> pipeline_fxaa_hdr;
// An environment switch read once: true when NAME is set to 0.
static bool getenv_flag_off(const char *name) {
	const char *e = getenv(name);
	return e && atoi(e) == 0;
}   // FXAA on the scene before a SPATIAL upscale
static int aa_mode = 0;
// TAA (aa_mode 2): the scene at full size with MetalFX temporal's jitter and
// motion vectors, folded into a history by taa_resolve. Full-size motion and
// reactive targets of its own, because the scene's are reconstruction-sized.
static id<MTLTexture> taa_motion, taa_reactive, taa_hist[2];
static id<MTLComputePipelineState> pipeline_taa;
static int taa_index = 0;
static bool taa_this_frame = false;
static bool taa_valid = false;
static float taa_gamma = 1.25f;    // WIPEOUT_TAA_GAMMA: the variance box in sigma, 0 min/max only
static float taa_alpha = 0.1f;     // WIPEOUT_TAA_ALPHA: the new frame's share
// WIPEOUT_TAA_JITTER: TAA's jitter against MetalFX temporal's. Half: MEASURED,
// evening sparkle 854 at full amplitude, 814 at half.
static float taa_jitter = 0.5f;
static id<MTLTexture> backbuffer_depth;
// The scene's own targets, at scene_size, only while reconstructing.
static id<MTLTexture> scene_color;
static id<MTLTexture> scene_depth;
static id<MTLTexture> scene_motion;
static id<MTLTexture> scene_reactive;
// REMASTER's linear pair: the scene at render resolution and, when a scaler is
// running, its reconstructed self at output resolution. Both RGBA16Float,
// because linear light needs the range - an 8-bit linear buffer bands visibly
// in the darks, which is the whole reason display encoding exists.
static id<MTLTexture> scene_hdr;
static id<MTLTexture> hdr_full;
static id<MTLRenderPipelineState> pipeline_game_hdr[2];
static id<MTLRenderPipelineState> pipeline_game_hdr_mv[2];
// SMOKE AT HALF SIZE (22 Oct; render_smoke_half_begin/end): the smoke list
// drawn into a target half the scene's size, over black, with the blend
// that leaves premultiplied colour and coverage (pipeline_game_hdr_half:
// NORMAL keeps colour src-alpha-over and alpha ONE / ONE MINUS SRC ALPHA,
// LIGHTER adds colour and leaves coverage alone), depth-tested against the
// scene's depth taken down to that size by its nearest sample
// (depth_half_fs), then laid back over the scene by a nearest-depth upsample
// (smoke_up_fs) and the scene pass reopened with everything loaded. A
// quarter of the fragment work of the renderer's heaviest overdraw. Photoreal
// frames only; not under a temporal scaler or the TAA, whose reactive mask
// the smoke would no longer write. WIPEOUT_SMOKE_HALF=0 is the control,
// WIPEOUT_AB=smokehalf the cost.
static id<MTLRenderPipelineState> pipeline_game_hdr_half[2];
static id<MTLRenderPipelineState> pipeline_depth_half;
static id<MTLRenderPipelineState> pipeline_smoke_up;
static id<MTLTexture> smoke_half_tex, smoke_half_depth;
static bool in_smoke_half = false;
static vec2i_t smoke_half_saved_target;
// THE SMOKE DRAWN LAST (CINEMATIC_FPS.md A2, 24 Oct). The 22 Oct pass closed
// the scene pass mid-way, drew the smoke at half size, laid it back and
// REOPENED the scene with its colour, depth, motion and reactive stored and
// loaded. With WIPEOUT_SMOKE_LAST=1 the scene pass stays open instead: the
// smoke's batches are RECORDED (their vertices in the frame's ring, their
// state and uniforms here) and encoded after the scene pass has closed, in
// scene_post, before anything reads the scene. MEASURED and left OFF: the
// reopen was only the 0.09 ms "scene after the smoke" stage at PERFORMANCE
// (the pass's cost is the smoke's own draws), and everything drawn after the
// smoke in the scene - the explosion's FIRE, the flames, the sparks - went
// UNDER the smoke's composite instead of over it: a fresh fireball dimmed
// by its own smoke, p99.9 33 levels by day and 86 at night at GO+3.5.
static bool smoke_last = false;
// WIPEOUT_AIR_NIGHT=1 keeps the air's shadow trace running under the moon.
static bool air_at_night = false;
static bool smoke_record = false;
static bool smoke_pending = false;
static id<MTLRenderPipelineState> pipeline_terrain_hdr;     // early depth test (game_terrain_fs)
static id<MTLRenderPipelineState> pipeline_terrain_hdr_mv;
// The vector look's twins of the four above (VECTREX.md): the same shading,
// the lines laid over it from the fragment's barycentrics.
static id<MTLRenderPipelineState> pipeline_game_vec[2];
static id<MTLRenderPipelineState> pipeline_game_vec_mv[2];
static id<MTLRenderPipelineState> pipeline_terrain_vec;
static id<MTLRenderPipelineState> pipeline_terrain_vec_mv;
static id<MTLRenderPipelineState> pipeline_tonemap;

// THE GLOW (glow_encode; the shaders' glow_down / glow_up / tonemap_fs). A
// half-resolution chain, each level a view of its own so a kernel can read one
// and write the next. Photoreal only. WIPEOUT_GLOW=0 turns it off,
// WIPEOUT_GLOW_STRENGTH is the fraction of the blur mixed in.
#define GLOW_LEVELS 6
static id<MTLTexture> glow_tex;
static id<MTLTexture> glow_level[GLOW_LEVELS];
static int glow_levels = 0;
static id<MTLComputePipelineState> pipeline_glow_down;
static id<MTLComputePipelineState> pipeline_glow_up;
static bool glow_enabled = true;
static float glow_strength = 0.04f;
// A circuit's own glow, as a multiple of glow_strength (render_set_glow_scale;
// Firestar's "lots of glow"), 1 everywhere else.
static float glow_scale = 1.0f;
// A second scaler pair for the float format. Minted at boot beside the 8-bit
// ones rather than when REMASTER is switched on, because the mode is a live key
// and minting mid-race is what the design forbids.
static id<MTLFXTemporalScaler> temporal_scaler_hdr;
static id<MTLFXSpatialScaler> spatial_scaler_hdr;
// THE DENOISED UPSCALER (RT_DENOISE.md step 0, 30 Nov): MetalFX's temporal
// scaler with a denoiser in it, float in and out, minted beside the HDR pair.
// Its extra inputs are made each frame by dn_inputs from what the frame
// already has (normals from the G-buffer's positions, constants for the rest),
// because step 0 asks only whether it upscales THIS content cleanly.
static id<MTLFXTemporalDenoisedScaler> denoised_scaler;
static id<MTLTexture> dn_normal, dn_albedo, dn_specular, dn_rough, dn_mask;
static id<MTLComputePipelineState> pipeline_dn_inputs;

// FRAME INTERPOLATION (FRAME_INTERP.md step 0, 30 Nov): MetalFX's frame
// interpolator makes the frame half way between the last two, and each
// rendered frame presents TWO drawables - the made one, then the real one half
// an interval later. A harness spike: WIPEOUT_FRAMEGEN=1, photoreal race
// frames only. It is handed the world before the HUD (fg_cur, copied at the
// seam) as colour and the finished frame as a composited UI layer, so it
// takes the HUD out, interpolates the world and lays the HUD back on.
// WIPEOUT_FRAMEGEN_SHOT=1 puts the made frame in the backbuffer, so the
// harness's shots capture it instead of the real one.
static bool framegen_wanted = false;
static bool framegen_shot = false;
static bool framegen_this_frame = false;
static bool fg_prev_valid = false;
static bool fg_have_out = false;
static id<MTLFXFrameInterpolator> frame_interp;
static vec2i_t fg_in_size, fg_out_size;
static MTLPixelFormat fg_fmt;
static id<MTLTexture> fg_cur, fg_prev, fg_out;
static double fg_last_end = 0.0, fg_interval = 1.0 / 60.0;
static float fg_cam_prev[3];
static float fg_step_prev = 0.0f;
static int fg_made = 0, fg_skipped = 0, fg_resets = 0;
// The presented times (addPresentedHandler), for the pacing check.
#define FG_PRESENTED_MAX 8192
static double fg_presented[FG_PRESENTED_MAX];
static int fg_presented_n = 0;
// WIPEOUT_DN_MASK: 1 tells the denoiser to leave every pixel alone (a pure
// upscale), 0 lets it denoise; WIPEOUT_DN_ALBEDO 1 takes the albedo from the
// colour, 0 a flat grey; WIPEOUT_DN_NORMAL_VIEW 1 hands it view-space normals.
static float dn_mask_value = 1.0f;
static float dn_albedo_mode = 1.0f;
static float dn_normal_view = 0.0f;

static bool remaster_wanted = false;
static bool remaster_this_frame = false;
// Whether the circuit being raced has a photoreal content pack. PHOTOREAL.md 2:
// a circuit without one falls back to the stock 1995 scene even under REMASTER,
// so a half-finished arc never shows mixed fidelity. Set per race from the
// circuit table; WIPEOUT_PACK forces it either way for an A/B.
static bool content_pack = false;
static int content_pack_force = -1;
// EV100, the photographic exposure the whole frame is metered at, applied once
// in the tonemap pass so the sky and the world move together.
//
// 3.0 rather than 0 BECAUSE THERE IS LIGHT NOW. It is a calibration, not a
// physical constant: the atmosphere's units are relative (see sky_scale), so
// this is the number that puts a sunlit Arridos road at a sensible level with
// the shadows off the floor. It was chosen by sweeping it against a capture,
// not guessed. Set it to 0 - with WIPEOUT_WORLD_LIGHT=0 and WIPEOUT_TONEMAP=0 -
// to get the identity that proves the linear round trip against CLASSIC.
static float exposure_ev100 = 3.0f;
// WIPEOUT_TONEMAP=0 drops the curve and leaves the encode, so the linear round
// trip can be proved on its own before the curve is allowed to shape anything.
static bool tonemap_enabled = true;
// THE TONEMAP'S TOE (2026-10-01), as a multiplier on PBR Neutral's offset: it
// subtracts up to 0.04 from every pixel - Khronos' compensation for the 4%
// that every dielectric reflects as specular, so a base colour displays as
// itself. This renderer adds no ambient specular, so here the offset only
// darkens, and at the bottom it crushes: shaded asphalt that should display
// near 26/255 lands near 4. WIPEOUT_TONEMAP_TOE; 1 is Khronos' own.
//
// 0 - the author's choice of none / half / full, 2026-10-01, from captures at noon
// and evening. MEASURED, share of the frame at or below 5/255: noon 17.6% ->
// 2.3%, evening 34.0% -> 4.8%; median luma at noon 31 -> 49, p99 156 -> 163.
// It is most of what read as harsh, flat shade ("need soft / real shadows"):
// the shade was not too dark in the light - the converged reference has the
// game's shaded road within 5-19% of the truth - it was crushed on the way to
// the display. And with it gone the curve finally does what this file always
// said it did: below the shoulder it is exactly the identity.
static float tonemap_toe = 0.0f;

// PHYSICAL EXPOSURE (PHOTOREAL.md 5, "Overbright"). A fixed EV100 of 3 was
// calibrated at NOON, and MEASURED at the 14-degree MORNING sun it left 10% of
// the frame crushed to black and at EVENING 30% - with the GI volume already
// supplying the bounce. That is exposure, not missing light: a canyon at a low
// sun is simply darker than one at noon, and a camera meters for it.
//
// So the frame is metered the way a photographer meters a scene: an incident
// reading on a virtual grey card lying flat, lit by the sun through the air
// (sun_e times the sine of its elevation) plus the ambient around it (the
// irradiance volume, facing up). Two readings, and the difference between
// them is the design:
//
//   - the MOOD: the card on open ground, from the sun and the open sky alone.
//     One number per sun, and it carries the change between presets - or
//     exposure_compensation of it, see there.
//   - HERE: the card on the road AHEAD - the volume's ambient read where the
//     ship will fly, and the sun scaled by how open those sections are, from
//     the per-section enclosure the track bake already measures.
//
// HERE is allowed to move at most exposure_range EV either side of the MOOD,
// so a tunnel opens the exposure up without ever pretending it is daylight.
// Keyed on the road AHEAD - race.c walks the next EXPOSURE_LOOKAHEAD seconds
// of it - so a portal is anticipated rather than chased. Then smoothed on GAME
// time, so the result is a function of the race and nothing else: two seeded
// runs expose every frame identically, and a capture stays comparable.
//
// THE METER NEVER READS THE FRAME, which is why it cannot oscillate. A meter
// that measures the picture it is exposing is a feedback loop; this one reads
// the light, which the exposure does not change.
static bool exposure_auto = true;
// The linear value a sunlit horizontal 18% grey card renders at before the
// tonemap. THE CALIBRATION, and it is derived rather than chosen: at 0.18 the
// meter reads NOON on open ground as EV100 3.51 (sun 0.866 x sin 66 degrees,
// open sky 0.074 at the ambient weight of 1.4), and 0.256 is the value that
// puts that reading on the EV100 of 3 swept against a capture when there was
// only one sun. So the look that was judged at noon survives exactly, and is
// half a stop brighter than "18% renders at 18%". Printed at every
// measurement, so the calibration can be checked rather than trusted.
static float exposure_card = 0.256f;
static float exposure_range = 1.5f;
static float exposure_roofed = 0.0f, exposure_interior_day = 0.0f, exposure_interior_night = 0.0f;   // render_set_exposure_interior
static bool exposure_range_forced = false;   // WIPEOUT_EXPOSURE_RANGE
static float exposure_range_night = 0.0f;    // a circuit's at night; 0 as by day
// How much of the change in light BETWEEN SUNS the exposure takes out. 1 is a
// pure incident meter, and MEASURED that is wrong here: it lifted EVENING by
// 3.3 stops into what reads as an overcast noon - pale sky, bright rock, no
// dusk at all - and pushed the sun-facing sandstone into the tonemap's
// asymptote. A photographer dials in negative compensation at dusk for the
// same reason. The pivot is the calibration point, so NOON is untouched by
// this whatever it is set to.
//
// 0.6, MEASURED over a lap sampled every 2.5 s: at 0.7 two evening frames
// clipped 0.57% and 0.59% (sun-facing rock through a gap, and a tunnel exit
// seen from inside), over the 0.5% gate; at 0.6 the worst frame is 0.45% and
// the crushed blacks still fall from 12.4% of the frame to 0.4% at EVENING
// and from 3.1% to 0.4% at MORNING. It keeps more of the dusk as well.
#define EXPOSURE_PIVOT_EV 3.0f
static float exposure_compensation = 0.6f;
// 90% of any change in this many seconds of game time.
static float exposure_adapt_s = 0.5f;
// A TUNNEL IS EXPOSED FOR ITS LAMPS, NOT FOR THE SUN (2026-09-30). The author: the
// tunnels are "far too hi-contrast / overexposed compared to Arridos stock".
// MEASURED, luma over the mine: stock p50 7, p90 30; REMASTER at NOON p50 10,
// p90 45 - and at EVENING p50 32, p90 96. The evening tunnel is 4.8x the noon
// one because HERE is clamped to the MOOD, which follows the sun, while the
// lamps do not: at the clamp a tunnel is exposed at the mood less 1.5 EV,
// 1.54 at noon and -0.62 at evening. So where the road ahead is enclosed the
// target moves to one fixed EV100 instead, the same at every sun - the stock
// tunnels have one look, and their light has no time of day. Weighted by how
// much of the road ahead is tunnel (race.c's openness, thresholded per section
// at the fog gate's 0.5 / 0.85), and only where most of it is, so a short
// overpass - daylight, not lamps - keeps the open-air meter.
// WIPEOUT_TUNNEL_EXPOSURE=0 is the A/B control, WIPEOUT_TUNNEL_EV the level.
//
// 2.5, with lamp_visible 0.35 - the author's option A of three, 2026-09-30.
// MEASURED over the mine at all three suns: median 5-6 and p90 28-30 against
// stock's 7 and 30; tunnel 2 median 4-5 against 4. The noon tunnel at the old
// clamp (1.54) read 10 and 45, so this is also about a stop darker at noon.
// B (strips at 0.2) sat closer to stock's dim strips; C (EV 2.0, strips at
// 0.5) half a stop brighter.
static bool exposure_tunnel_enabled = true;
static float exposure_tunnel_ev = 2.5f;
static float exposure_tunnel_ev_night = 2.5f;   // the night's ceiling (render_set_tunnel_ev)
static bool night_exit_hold = true;   // render_metal_set_exposure_meter; WIPEOUT_NIGHT_EXIT_HOLD
static int exposure_debug = 0;
static bool exposure_snap = true;
static float exposure_mood_ev = 3.0f;
static float exposure_target_ev = 3.0f;
static bool indoor = false;   // render_set_indoor: the tunnel's exposure everywhere
// The meter's inputs, read back from the GPU once per sun change
// (meter_measure_now). sun_lum is already multiplied by the sine of the sun's
// elevation, so it is the sun's share of a horizontal card.
static bool meter_dirty = true;
static bool meter_valid = false;
static bool meter_probes_valid = false;
static float meter_sun_lum = 0.0f;
static float meter_sky_lum = 0.0f;
static id<MTLBuffer> meter_sky_buf;
static id<MTLBuffer> meter_probe_buf;
// The same for the tunnels' fine probes, over the whole fine atlas: without it
// the meter exposes a tunnel for the coarse volume's leaked daylight, and the
// darker, truer tunnel the fine probes give lands lower on the curve.
static id<MTLBuffer> meter_fine_buf;
static bool meter_fine_valid = false;
static id<MTLComputePipelineState> pipeline_meter_sky;
static id<MTLComputePipelineState> pipeline_meter_probes;
static void meter_measure_now(void);

// ---------------------------------------------------------------------------
// the atmosphere
//
// Laid out to match `atmosphere` in the sky shader: float4 throughout so the
// two cannot pad differently. Earth's coefficients, per kilometre, from
// Hillaire 2020 - the same numbers every implementation of this uses, because
// they are measurements rather than choices.
typedef struct {
	float rayleigh_scattering[4];
	float mie_scattering[4];      // w = the Henyey-Greenstein phase g
	float mie_extinction[4];
	float ozone_extinction[4];
	float ground_albedo[4];
	float sun_direction[4];       // w = the sun's angular radius, radians
	float sun_illuminance[4];     // w unused
	float radii[4];               // x bottom km, y top km, z camera altitude km
	float clouds[4];              // x kind (0 none, 1 cirrus, 2 cumulus), y cover, zw wind offset km
	float cloud_cam[4];           // xz the camera on the cloud plane, km
	float launch[4];              // sky events (render_metal_sky.h): pad xz rel. camera, seconds, heading
	float launch_b[4];            // x the plume's scale
	float launch_cone[4];         // xyz the plume's mid direction, w cos of its radius
	float contrail[4][4];         // start xz rel. camera, heading, seconds (< 0 none)
	float night[4];               // x 1 under the moon, y the stars' scale, z the twinkle clock, w the moon disc's radius
	float night_b[4];             // x the moon disc's scale, y the launch flame's scale at night
	float launch_c[4];            // x the plume's life, s (0: 300) - a spaceport's (Firestar)
	float launch_more[3][4];      // three more launches on a spaceport's schedule, as launch
	float storm[4];               // x the lightning flash, yz the bolt's bearing (x, z)
	float launch_more_cone[3][4];
	float traffic[4];             // the 2060 sky (sky_traffic): x 1 on (CINEMATIC), y the race clock, s
} metal_atmosphere_t;

_Static_assert(sizeof(metal_atmosphere_t) == 448, "metal_atmosphere_t must match atmosphere in the shader");

// The three tables. None of them depends on the view direction, so all three
// survive until the sun moves - which is what makes a per-pixel atmosphere
// affordable at all.
#define SKY_TRANSMITTANCE_W 256
#define SKY_TRANSMITTANCE_H 64
#define SKY_MULTISCATTER_N  32
#define SKY_VIEW_W 192
#define SKY_VIEW_H 108
// The irradiance table is smaller than the view table it is built from, because
// integrating over a hemisphere is itself a heavy low-pass: there is nothing
// left in it that 64x32 cannot hold.
#define SKY_IRRADIANCE_W 64
#define SKY_IRRADIANCE_H 32

static id<MTLTexture> sky_transmittance_lut;
static id<MTLTexture> sky_multiscatter_lut;
static id<MTLTexture> sky_view_lut;
static id<MTLTexture> sky_irradiance_lut;
// The fifth table: aerial perspective, by direction and distance
// (aerial_build in render_metal_sky.h). Its range is the far plane - nothing
// is drawn beyond it - converted at the photoreal world scale of 140 units per
// metre, so the air over the whole 457 m a camera can see is in the table.
#define AERIAL_W 64
#define AERIAL_H 32
#define AERIAL_D 32
#define AERIAL_RANGE_UNITS 64000.0f
// THE PHOTOREAL DRAW DISTANCE (2026-09-25). The author: "distant rock is usually not
// apparent and draws in too late". At 140 units a metre the stock far line is
// 457 m away, and the 1995 art hid that with mesas PAINTED INTO ITS SKY - which
// the analytic sky replaces. So a photoreal frame draws the whole circuit:
// Arridos' world is about 1.2 x 1.8 km (the irradiance volume's extent), a
// diagonal near 305,000 units, and 320,000 covers it from anywhere. Depth is
// REVERSED-Z with an INFINITE far plane (PHOTOREAL.md's light-transport
// section) - float depth's precision where it is needed, and no far clip at
// all - and the aerial perspective's table stretches to the same range so the
// distant rock takes the haze it should. The HUD pass and every non-photoreal
// frame keep the stock projection and 64,000. WIPEOUT_DRAW_DISTANCE=64000 (or
// less) is the old behaviour, reversed-Z included.
static float photoreal_far = 320000.0f;
static bool depth_reversed = false;   // this frame's scene and prepass
static float aerial_range_units(void) {
	return photoreal_far > RENDER_FADEOUT_FAR ? photoreal_far : AERIAL_RANGE_UNITS;
}
#define WORLD_UNITS_PER_KM 140000.0f
static id<MTLTexture> aerial_lut;
static id<MTLComputePipelineState> pipeline_aerial_build;
static bool aerial_enabled = true;
static id<MTLRenderPipelineState> pipeline_sky_transmittance;
static id<MTLRenderPipelineState> pipeline_sky_multiscatter;
static id<MTLRenderPipelineState> pipeline_sky_view;
static id<MTLRenderPipelineState> pipeline_sky_irradiance;
static id<MTLRenderPipelineState> pipeline_sky_draw;
static id<MTLRenderPipelineState> pipeline_sky_draw_mv;
static id<MTLSamplerState> sampler_lut;
static metal_atmosphere_t atmosphere;
static bool sky_luts_dirty = true;
// Relative, not photometric. The scene is still 1995 art at roughly unit
// brightness, so a physically-scaled sky would render everything in front of it
// black. M3's lighting replaces both ends of that at once; until then this
// keeps the two in the same range, and it is a knob rather than a constant
// precisely so it is obvious it is a placeholder.
static float sky_scale = 40.0f;

// First light. The scene is lit by the SAME scale the sky is drawn with, which
// is the point: it locks the light and the sky it came from into one unit, so
// there is one knob for both instead of two that can drift apart. The other
// three say how much of the 1995 baked face colour survives (see game_shade for
// what was measured in it), how much of that reaches the sun term, and what the
// ambient is weighted at.
// The master switch for the photoreal scene content: the analytic sky and the
// light it casts, which are the same model and therefore one switch. Off, the
// circuit draws its 1995 sky and its painted shading while REMASTER's linear
// space stays on - which is the configuration that proves the round trip.
static bool world_light = true;
// Aerosol, as a multiple of Hillaire's clean-air Mie coefficients. It is the
// physical lever on how deep a shadow is: a pristine atmosphere puts very
// little light into one, and MEASURED at haze 1.0 the sun-to-sky ratio on the
// road is about 16:1 against a real clear sky's 6-7:1. Arridos is a dust canyon,
// so raising it is content rather than fudge - and it is the one number that
// moves the sky, the shadows and the aerial haze together, because they are all
// the same scattering.
static float haze = 1.0f;
// Set per circuit by its content pack (render_set_haze) unless WIPEOUT_HAZE
// forced it, which always wins so an A/B run means what it says.
static bool haze_forced = false;
// THE GROUND DUST (ARRIDOS_POLISH 6): a layer of aerosol `dust` times clean
// air's at the ground, falling off over `dust_height_km` - the desert's own haze,
// thick across the circuit and at the horizon, thin overhead. Set by the pack
// (render_set_dust) unless WIPEOUT_DUST / _DUST_HEIGHT forced it.
// THE CLOUDS (ARRIDOS_POLISH 6): a layer in the sky pass and its shadows on
// the ground (render_metal_sky.h, cloud_sky / cloud_shadow). Kind 0 none, 1
// cirrus, 2 cumulus; the cover 0-1; the wind in metres a second and the
// direction it blows toward, in degrees. Set by the pack (render_set_clouds)
// unless WIPEOUT_CLOUDS / _CLOUD_COVER forced it. The drift is on the race's
// game clock (render_set_weather_time), so two seeded runs see one sky.
static int cloud_kind = 0;
static float cloud_cover = 0.0f;
static float cloud_wind_mps = 0.0f, cloud_wind_deg = 0.0f;
// THE CUMULUS DECK (CINEMATIC; cloud_volume): on, and its cover over a cirrus
// circuit. WIPEOUT_CLOUD_DECK (0 off), WIPEOUT_CLOUD_DECK_FAIR.
static bool cloud_deck = true;
static float cloud_deck_fair = 0.22f;
// THE 2060 SKY (CINEMATIC; sky_traffic): air taxis, a cargo airship, and at
// night a satellite train. WIPEOUT_SKY_TRAFFIC (0 off).
static bool sky_traffic = true;
static bool clouds_forced = false;
static float weather_time = 0.0f;
static id<MTLTexture> cloud_noise;
static id<MTLTexture> frost_tex;        // grown crystals (render_metal_frost.h); 1x1 until a frost circuit wants them
static float frost_tex_feather = -1.0f;
static id<MTLTexture> frost_edge_tex;   // each ship's outward and inward edges, a slab of the volume each
static bool frost_edges_dirty = false;
// THE CUMULUS DECK's 3D noise (cloud_volume): Perlin-Worley shape (r) and a
// low Worley octave (g) at 96^3, Worley fBm detail at 32^3 - both tiling,
// made once when a deck first wants them; a 1^3 placeholder until then.
static id<MTLTexture> cloud_shape3d, cloud_detail3d;
static bool cloud_3d_ready = false;
// The deck is marched at HALF the scene's size (deck_fs) into deck_tex and
// laid into the sky by the sky pass, bilinear - a quarter of the pixels. It
// needs the scene pass closed and reopened, which is safe only while nothing
// has been drawn into it yet: deck_draws_at_open says how many draw calls the
// pass had when it opened.
static id<MTLTexture> deck_tex;
static id<MTLRenderPipelineState> pipeline_deck;
static uint32_t deck_draws_at_open = 0;
// HEAT SHIMMER through the distortion stage (`distort`): the pack's strength,
// WIPEOUT_SHIMMER over it, WIPEOUT_SHIMMER_DEBUG for the amount alone.
static float shimmer = 0.0f;
static bool shimmer_forced = false;
static bool shimmer_debug = false;
static id<MTLTexture> distort_out;
static id<MTLComputePipelineState> pipeline_distort;
// DEPTH OF FIELD (22 Oct), replays under CINEMATIC: the focus distance (world
// units) and the strength the game sets each frame (render_set_focus; 0
// off), eased here so a cut in the director's shot does not snap the focus.
// Runs at the scene's size before the upscale, after the motion blur.
static float dof_focus = 0.0f, dof_strength = 0.0f, dof_focus_now = 0.0f;
// PHOTO MODE (render_set_photo): the depth of field at native size, after the
// reference's average, into a native-size target of its own.
static bool photo_mode = false;
static id<MTLTexture> dof_full;
static id<MTLTexture> dof_scene;
static id<MTLComputePipelineState> pipeline_dof;
// MOTION BLUR (CINEMATIC 3): McGuire's reconstruction filter in three passes
// (mblur_* in the shaders) - the largest blur in each tile, the largest of
// each tile's neighbourhood, the gather - two tile-sized targets and the
// output; the VIDEO row's shutter and the camera's last step, for cuts.
static id<MTLComputePipelineState> pipeline_mblur_tiles, pipeline_mblur_neighbours, pipeline_mblur_gather;
static id<MTLTexture> mblur_tiles, mblur_neighbours, mblur_out;
static int mblur_tile = 24;
static id<MTLTexture> mblur_tiles_s, mblur_neighbours_s, mblur_scene, distort_scene, aa_scene;
static id<MTLTexture> mist_half_s, mist_half_depth_s, mist_scene, beams_half_s, beams_scene;
// B3 (CINEMATIC_FPS.md, 24 Oct): the beams at a THIRD of the scene instead of
// half (MEASURED -0.12 ms at night, the look within a few levels; on), and
// the lens streak's 27-texel step dropped under SUBTLE (MEASURED -0.01 ms,
// inside the noise, for a shorter streak: OFF - a look change for nothing).
// Both sizes of the beams are kept, because the A/B switches mid-run.
// WIPEOUT_BEAM_THIRD=0 / WIPEOUT_AB=beamq, WIPEOUT_STREAK_SHORT=1 / WIPEOUT_AB=streak27.
static id<MTLTexture> beams_third_s, beams_dn_third_s;
static bool beam_third = true;
static bool streak_short = false;
static id<MTLTexture> streak_out;
static int refl_div = 2;   // WIPEOUT_REFLECT_DIV: the reflection trace's size, a divisor of the scene's
static bool refl_honest = true;   // WIPEOUT_REFLECT_HONEST=0: the trace's flat, daylit world of 15 Oct
// THE WET ROAD'S REACH (LIGHT_POLISH.md step 1, 1 Dec). The road is traced
// within refl_range_m of the eye and the trace FADES into the fallback over
// the last refl_fade of that, so no line moves up the road toward the
// camera with walls and lamps appearing on its near side all at once (the author:
// "reflections sometimes draw in the distance late, and we can see them
// appear"). Before: 150 m and a hard switch. WIPEOUT_REFLECT_RANGE (m),
// WIPEOUT_REFLECT_FADE (a share, 0 the hard switch), WIPEOUT_AB=reflrange
// (off: the 150 m hard switch).
bool render_metal_ab_off_for(const char *feature);
// MEASURED (1 Dec, in-run A/B, 1710x1041 PERFORMANCE): the mirror's stage
// moved +0.00 ms on Korodera's wet noon and +0.01 ms at Altima's night with
// the trace reaching 800 m or the whole draw distance against 150 m - far
// road is few pixels - so by default it reaches the whole draw distance and
// the fade sits under the far fade. 0 is "the draw distance".
float render_metal_draw_distance(void);
static float refl_range_m = 0.0f;
static float refl_fade = 1.0f / 3.0f;
static float refl_range_units(void) {
	if (render_metal_ab_off_for("reflrange")) {
		return 150.0f * 140.0f;
	}
	return refl_range_m > 0.0f ? refl_range_m * 140.0f : render_metal_draw_distance();
}
static float refl_fade_now(void) {
	return render_metal_ab_off_for("reflrange") ? 0.0f : refl_fade;
}
static bool ao_weave = true; // WIPEOUT_AO_WEAVE: the AO's directions dealt between neighbouring pixels
static bool ao_ships = false; // WIPEOUT_AO_SHIPS: the AO counts ships even with the contact shading on
static int mblur_tile_s = 12;
static bool mblur_full_res = false;   // WIPEOUT_MBLUR_FULL: the blur after the upscale, as first built
static int motion_blur_mode = 1;
static float mblur_shutter_override = 0.0f;
static bool mblur_debug = false;
static bool mblur_this_frame = false;
static float mblur_cam_prev[3];
static float mblur_cam_step = 0.0f;
static bool mblur_cam_valid = false;
// THE LENS AND THE GRADE (CINEMATIC 5): the flare at a quarter of the output,
// the streak at a quarter of its width and half its height (one or two
// pixels tall), ping-ponged; the CINEMATIC page's choices and the circuit's
// grade by day and at night (gain rgb, contrast, shadow tint rgb, saturation;
// a contrast of 0 is none).
static id<MTLComputePipelineState> pipeline_lens_flare, pipeline_lens_streak;
static id<MTLTexture> lens_flare_tex, lens_streak_tex[2], lens_streak_q[2];
static int lens_mode = 1, grain_mode = 0, grade_mode = 1, paper_white_index = 0, deep_blacks_mode = 0;
static int wide_mode = 1;   // WIDE COLOUR (CINEMATIC 5b)
static float grade_day[8], grade_night[8];
static float cartoon[RENDER_CARTOON_COUNT];   // FUN's CARTOON look (render_set_cartoon); all zero is none
static bool cartoon_on = false;
static float grade_strength = 1.0f;
static bool grade_split = false;   // WIPEOUT_GRADE_SPLIT: the grade on the right half only
static uint32_t tonemap_frame = 0;
// EXHAUST HEAT HAZE (CINEMATIC 6): this frame's jets in world space, and the
// count; projected when the distortion stage runs.
static render_heat_t heat_sources[RENDER_HEAT_MAX];
static int heat_count = 0;
// MORNING MIST (KARBONIS_REMASTER.md, 13 Oct; `mist` and `mist_add` in the
// shaders): a level pool of fog in the valley - full below one world height,
// thinning above it, laid into banks by noise - and a band of hill mist above
// it if the pack wants one, marched through per pixel at half resolution after
// the scene is shaded and before the beams, lit by the sun through the air and
// by the sky. Set by the pack (render_set_mist), scaled by the mood - full in
// the MORNING, thinner by noon and at evening, back at night under the moon -
// and measured from the circuit's lowest road (render_set_mist_ground). The author,
// of the first build, which pooled on the valley floor and so followed the
// road everywhere: "more horizontal, the sort that sits in valleys".
static float mist_density = 0.0f;       // per km, the pack's
static float mist_depth_m = 12.0f;
static float mist_level_m = 0.0f;        // the pool's top over the lowest road
static float mist_band_m = 0.0f;
static float mist_band_depth_m = 30.0f;
static float mist_forced = -1.0f;        // WIPEOUT_MIST: the density, whatever the pack and mood
// WIPEOUT_MIST_PACK / _LEVEL / _DEPTH: in place of the pack's density (still
// scaled by the mood), the pool's top over the lowest road and its fall-off,
// in metres - for an options sheet on a circuit whose pack has none (18 Oct).
static float mist_pack_over = -1.0f, mist_level_over = -1.0f, mist_depth_over = -1.0f;
static bool mist_mood_scaled = true;     // WIPEOUT_MIST_MOOD=0: the morning's mist at every sun
static int mist_debug = 0;               // WIPEOUT_MIST_DEBUG=1: the mist's own light alone
static float mist_ground_y = 0.0f;       // the lowest road, world y (Y-down)
static bool mist_ground_set = false;
static id<MTLTexture> mist_half, mist_half_depth, mist_out;
static id<MTLComputePipelineState> pipeline_mist, pipeline_mist_add;
// The fog gate (race_update_fog_gate): how open the air round the camera is,
// 0 deep in a tunnel. The GL arm shuts its haze with it; the mist pools on
// the valley floor and would fill a tunnel at the floor's level without it.
static float fog_gate_open = 1.0f;
static id<MTLTexture> beams_out;
static id<MTLTexture> beams_half;
static id<MTLComputePipelineState> pipeline_beams;
static bool lamp_air_tiles(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_LAMP_AIR_TILES");
		v = (e && e[0] == '0') ? 0 : 1;
	}
	return v != 0;
}
// TILED LIGHT CULLING (ARRIDOS_POLISH 9; `spot_tiles` in the shaders): a bit
// per headlamp for each 16x16 tile of the G-buffer, made after the prepass;
// the shading walks only those. A 1x1 mask of every bit stands in when it was
// not made this frame. WIPEOUT_LAMP_TILES=0 is the control, WIPEOUT_AB=tiles
// the cost A/B.
static id<MTLComputePipelineState> pipeline_spot_tiles;
static id<MTLTexture> spot_tiles_tex;
static id<MTLTexture> spot_tiles_all;
static bool spot_tiles_ready = false;
static bool spot_tiles_enabled = true;
static id<MTLComputePipelineState> pipeline_beams_add;
// The mist's and the beams' half-size results after `half_denoise`, one per
// size each is marched at. WIPEOUT_HALF_DENOISE=0 reads them raw.
static id<MTLComputePipelineState> pipeline_half_denoise;
static id<MTLTexture> mist_dn, beams_dn, mist_dn_s, beams_dn_s;
static bool half_denoise_enabled = true;
static float dust = 0.0f;
static float dust_height_km = 0.2f;
static bool dust_forced = false;
static float baked_strength = 0.6f;
static float sun_occ_strength = 0.5f;
// The sky irradiance's weight. 1.4 rather than 1.0, and it is a MEASUREMENT
// rather than a preference: at 1.0 the sun-to-sky ratio on an Arridos road at
// noon comes out around 10:1 in luminance, against roughly 7:1 for a real clear
// sky, so the model's pristine atmosphere puts about 1.4x too little light into
// a shadow. What is still missing above that is inter-reflection - a canyon
// shadow is also lit by the sunlit wall opposite, which the sky-irradiance
// table cannot know about because it only carries a flat ground bounce. GI v0
// is what supplies it.
static float ambient_scale = 1.4f;

// The ray-traced sun shadow, and the static world it traces against.
//
// The world here is the track and scene.prm only - the occluder soup, handed
// over by track_bake. The SHIPS ARE NOT IN IT: they move, so they would need an
// instance acceleration structure rebuilt per frame, and that is the next piece
// rather than this one. Nothing the player drives casts a shadow yet, and the
// canyon does.
// The static world, and the rigid meshes that move over it. The shader traces
// ONE instance acceleration structure holding both: the world at identity, plus
// one instance per ship. Rebuilt every frame, which for a dozen instances is
// microseconds - the ship hulls' own structures are built once per race and
// never touched again.
// 96 since 14 Nov: a circuit's animated scenery registers up to 48 movers, two
// pumps and a rock before the ships, and at 16 the last hulls got no model and
// cast no shadow (Sagarmatha, 4 of 8). Each is a small structure of its own.
#define SHADOW_MODELS_MAX 96
#define SHADOW_INSTANCES_MAX 32
#define SCENE_SHADOW_INSTANCES_MAX 64   // the pumps and, since 18 Oct, the nearest hillside rocks

static id<MTLAccelerationStructure> world_accel;
static id<MTLBuffer> world_accel_verts;
static id<MTLAccelerationStructure> accel_placeholder;
static int world_accel_tris = 0;
// THE TREES IN THE WORLD (LIGHT_POLISH.md step 2): the forest's crossed cards,
// appended to the world after the terrain (render_metal_set_world_cards). The
// scene pass, where the tree sprites are shaded, sees the world WITHOUT them
// (world_accel_nc and its own instance structure): a sprite's sun ray would
// meet its own cards, and skipping them hit by hit cost 1 ms of shading
// (MEASURED, WIPEOUT_AB in-run). The ground's shadow trace, the mirror, the
// AO, the air and the bakes see the cards.
static id<MTLAccelerationStructure> world_accel_nc = nil;
static id<MTLAccelerationStructure> scene_tlas_nc = nil;
static NSArray *tlas_referenced_nc = nil;
static id<MTLBuffer> tlas_scratch_nc = nil;
// WIPEOUT_GI_TREES=1: the bake traces the cards too, as solid boards (an
// experiment, LIGHT_POLISH.md step 4).
static id<MTLAccelerationStructure> gi_world_accel(void) {
	static int trees = -1;
	if (trees < 0) {
		const char *e = getenv("WIPEOUT_GI_TREES");
		trees = e && atoi(e) != 0;
	}
	return (trees || !world_accel_nc) ? world_accel : world_accel_nc;
}
// The irradiance volume's bake, its probes' sight lines and the probe check
// trace world_accel_nc too, for now: in the volume the cards would be solid
// boards (the bake has no cut-out test), they made the race-start bake 2.5 s
// -> 3.7 s on Karbonis, and the forest's darkening of its floor is step 4's,
// to be checked against the converged reference.

static id<MTLAccelerationStructure> shadow_model_accel[SHADOW_MODELS_MAX];
static id<MTLBuffer> shadow_model_verts[SHADOW_MODELS_MAX];
static int shadow_models_len = 0;
// What a ship's triangles are drawn with, for the reflection trace (17 Oct):
// one albedo per triangle, every model's laid end to end
// (render_set_shadow_model_surfaces), and each model's first triangle there
// and its ship (index plus one). Per INSTANCE the trace reads both
// (tlas_inst_info, filled as the instances are laid out).
static float *ship_surf_cpu = NULL;
static int ship_surf_len = 0;
static id<MTLBuffer> ship_surf_buf;
static bool ship_surf_dirty = false;
static int shadow_model_surf_base[SHADOW_MODELS_MAX];
static int shadow_model_owner[SHADOW_MODELS_MAX];
static uint32_t tlas_inst_info[(1 + 2 * SHADOW_INSTANCES_MAX + SCENE_SHADOW_INSTANCES_MAX) * 2];   // per instance: surface base (or ~0), owner

static render_shadow_instance_t shadow_instances[SHADOW_INSTANCES_MAX];
static int shadow_instances_len = 0;
// The scene's moving props (the oil pumps), kept apart from the ships' list
// because each owner replaces its own every frame.
static render_shadow_instance_t scene_shadow_instances[SCENE_SHADOW_INSTANCES_MAX];
static int scene_shadow_instances_len = 0;

static id<MTLTexture> scene_target_color;
static id<MTLTexture> scene_target_depth;
static void scene_pass_open(int stage);
// Reopening the scene pass part way (the half-size smoke): every attachment
// loaded as the closed pass left it, nothing cleared.
static bool scene_pass_reopen = false;

static id<MTLTexture> scene_gbuffer;
// Beside it, each surface pixel's way to the nearest edge of the triangle it
// belongs to (xy the direction, z the distance, in G-buffer pixels; w 1 where
// a surface was drawn): what draws FUN's CARTOON ink on the true edge.
static id<MTLTexture> scene_gbuf_edge;
static id<MTLTexture> scene_shadow;
static id<MTLTexture> scene_shadow_filtered;
// THE CHAIN AT HALF THE SCENE (CINEMATIC_FPS.md B1, 24 Oct): the sun's trace
// and the penumbra filter in buffers half the scene's size (the AO, the air
// and the mirror already were), and shadow_up_fs bringing the filtered
// result back to the scene's size with the G-buffer's distances, so a
// ship's shadow does not blur onto its hull. Both sizes are kept, because
// the A/B switches between them mid-run; `shadow_half_now` is the frame's
// choice. MEASURED AND LEFT OFF (24 Oct): -0.18 ms at night, -0.23 by day
// at PERFORMANCE on the laptop, for a shadow edge that lands a pixel or two
// off wherever a ship's contact shadow meets its own silhouette - the
// boundary lies between the half texels and no texel rule can recover it
// (the plane test, the hull flag and a full-size ray for hull pixels were
// each tried; the worst pixels never moved). Sheet shadow-half-options.png;
// The author's pick. WIPEOUT_SHADOW_HALF=1 switches it on, WIPEOUT_AB=shadowhalf
// is its cost.
static id<MTLTexture> scene_shadow_h;
static id<MTLTexture> scene_shadow_filtered_h;
static id<MTLRenderPipelineState> pipeline_shadow_up;
static bool shadow_half = false;
static bool shadow_half_now = false;
// The half chain's upsample casts the full-size ray where its four texels
// straddle a step this large (shadow_up_fs; 0 the plain blend).
static float shadow_up_edge = 0.6f;
static id<MTLTexture> scene_ao_raw;
static id<MTLTexture> scene_air_raw;
static id<MTLRenderPipelineState> pipeline_gbuffer;
static id<MTLRenderPipelineState> pipeline_shadow_trace;
static id<MTLRenderPipelineState> pipeline_shadow_filter;
static id<MTLRenderPipelineState> pipeline_ao_trace;
// REFLECTIONS (CINEMATIC 4; reflect_trace_fs): the trace's target at the
// G-buffer's size, the CINEMATIC page's switch, the circuit's wetness, and
// whether this frame's trace ran - the game shader reads the target only then,
// and the trace pass must not have it bound as well.
static id<MTLRenderPipelineState> pipeline_reflect_trace;
// THE NEAR TRACES IN ONE PASS (CINEMATIC_FPS.md A3, 24 Oct): the AO, the
// air and the mirror, three half-size traces over one G-buffer, in one
// render pass with three attachments instead of three passes (near_traces_fs).
// WIPEOUT_NEAR_MERGE=0 is the three passes, WIPEOUT_AB=encoders the cost.
static id<MTLRenderPipelineState> pipeline_near_traces;
static bool near_merge = true;
// THE FAR FIELD SHADED CHEAP (B2): see game_shade's far_t. MEASURED AND
// LEFT OFF (24 Oct): the scene's shading -0.01 ms at night, -0.09 by day -
// at the chase camera the far field is a small share of the pixels - and
// against the converged reference the far canyon went BRIGHTER and wronger
// (45 s: 8.9% -> 9.3% block error, signed 1.075 -> 1.081), the open-sky
// tail the volume exists to take out. WIPEOUT_FAR_CHEAP=1 switches it on.
static bool far_cheap = false;
// THE LADDER (CINEMATIC_FPS.md section 6, 24 Oct): under the CINEMATIC look
// the RENDER SCALE row sets the cinematic extras as well as the scene's size.
// 0 QUALITY: everything. 1 BALANCED: the air's shadow at half its points.
// 2 PERFORMANCE: and the shadow chain at half the scene (B1), no chaser's
// lamp shadow. 3 ARCADE (a fourth row, half the scene): no occlusion, air,
// beams, mirror, lens or lamp shadows - the sun's shadow, the GI volume,
// the materials and FXAA kept; visibly cut, for the frame rate. MEASURED
// without the sun's shadow first: the noon canyon's shaded walls lit up as
// if there were no walls, a different time of day, not a cheaper one - so
// the half-size shadow chain (about 0.6 ms at this scale) stays.
// WIPEOUT_LADDER=n forces a level whatever the row (so the extras can be
// measured apart from the scene's size), WIPEOUT_AB=ladder is their cost.
static int ladder_force = -1;
static int cine_ladder(void);
static float scene_frac(void) {
	return visuals_tier >= 0 && backbuffer_size.y > 0 ? visuals_frac(visuals_tier, (float)backbuffer_size.y) : render_scale_frac;
}
// FXAA's sub-pixel blend, 0.75 by default. A low-resolution frame played for
// frame rate wants its pixels: ARCADE FULL takes a third of it.
static float fxaa_subpix(void) {
	static float forced = -2.0f;
	if (forced < -1.0f) {
		forced = getenv("WIPEOUT_FXAA_SUBPIX") ? atof(getenv("WIPEOUT_FXAA_SUBPIX")) : -1.0f;
	}
	return forced >= 0.0f ? forced : ((visuals_tier < 0 ? render_scale_index == 4 : scene_frac() >= 0.999f) ? 0.25f : 0.75f);
}
static float far_cheap_m = 150.0f;
static id<MTLTexture> scene_refl;
static int reflections_mode = 1;
static float road_wetness = 0.0f;
// RAIN ON THE LENS AND THE PUDDLES (13 Nov; the author: "rain and puddles"),
// CINEMATIC only: drops on the lens through the distortion stage and rings in
// the standing water (game_shade). render_set_rain, every frame.
// WIPEOUT_RAIN_LENS and WIPEOUT_RAIN_RINGS scale them (0 off).
static float rain_amount = 0.0f, rain_speed = 0.0f;
static bool rain_on_lens = false;   // only from the cockpit (a negative speed says not)
static float rain_lens_k = 1.0f, rain_rings_k = 1.0f;
static float wetness_override = -1.0f;
static bool refl_ready = false;
static id<MTLRenderPipelineState> pipeline_air_trace;

// THE AMBIENT OCCLUSION (2026-10-01; ao_trace_fs). The author: the shade "looks
// flat". Short rays from the surface against the world and the ship instances,
// at half resolution, brought back up by the penumbra filter into the second
// channel of the buffer the shading already reads - so it rides on the shadow's
// prepass and costs no binding. WIPEOUT_AO=0 is the A/B control.
static bool ao_enabled = true;
// THE AIR'S SHADOW (2026-10-04, the author's evening "sun shining through the rocks"
// on the hill over the tunnel mouth): how many points along each view ray ask
// whether the sun reaches them, and how much of the haze's sunlight the shaded
// share takes away. WIPEOUT_AIR_SHADOW=0, WIPEOUT_AIR_POINTS, _AIR_STRENGTH.
static bool air_shadow_enabled = true;
static int air_points = 6;
// LIGHT_POLISH.md step 3: a view ray toward the sun takes up to this many
// times the air's points (air_trace_fs_body). WIPEOUT_AIR_SUN_POINTS, 1 none;
// WIPEOUT_AB=airsun.
static float air_sun_k = 3.0f;
bool render_metal_ab_off_for(const char *feature);
static float air_sun_points(void) {
	return render_metal_ab_off_for("airsun") ? 1.0f : air_sun_k;
}
static float air_strength = 1.0f;
// 3 m at 140 units a metre: a crevice, the foot of a wall, a ship's 1 m of
// clearance - the scale the irradiance volume's probes cannot see.
static float ao_radius = 420.0f;
// Directions over the whole SPHERE; about half face into the surface and are
// skipped, so 16 is eight rays a traced pixel.
static int ao_rays = 16;
static float ao_strength = 1.0f;

static id<MTLAccelerationStructure> scene_tlas;
static id<MTLBuffer> tlas_instance_buffer;
static id<MTLBuffer> tlas_scratch;
static NSArray *tlas_referenced;
static NSArray *placeholder_referenced;
static bool tlas_ready = false;
static bool device_supports_rt = false;
static bool sun_shadow = true;
// In world units. The track is 64,000 units across at ~140 units per metre, so
// this is about 15 cm - enough to clear the surface a ray starts on without
// letting a shadow detach from what casts it.
static float shadow_bias = 20.0f;
// What a shadowed pixel keeps of the SUN. Not zero, because at 0 the only thing
// in shadow is the sky term and a low sun already crushes the frame; this is a
// stand-in for the bounce light that is not modelled yet, and it is a knob so
// that it is obvious it is one.
static float shadow_strength = 1.0f;
// How far along the ray to start, in world units (~0.6 m). See the shader for
// why this rather than more normal bias: a grazing sun leaks where the road
// BENDS at a face seam, and more lift off the surface is more leak, measured.
static float shadow_skip = 80.0f;
// The penumbra filter's search radius, in pixels of the buffer it runs in. It
// bounds how soft a shadow can get: beyond this the taps stop finding the
// blocker and a very distant one simply stays as soft as this allows.
static float shadow_filter_px = 14.0f;
static bool shadow_prepass = true;
// A multiplier on the sun's own angular radius, so the penumbra can be
// exaggerated to judge whether it is behaving before it is set back to 1.
static float penumbra_scale = 1.0f;
// SOFT SHADOWS (CINEMATIC, 18 Oct): how many times wider than the sun's own
// disc the penumbra is taken, high and at the horizon (eased between over
// the sun's lowest 35 degrees), and the least and the most penumbra in pixels
// of the filter's buffer. WIPEOUT_SOFT_SHADOW=k scales both widenings, 0 is the
// REMASTER filter.
static float soft_shadow_high = 1.5f;
static float soft_shadow_low = 4.0f;
static float soft_shadow_min_px = 1.5f;
static float soft_shadow_max_px = 6.0f;
static float soft_shadow_k = 1.0f;
static bool in_depth_prepass = false;
// The G-buffer can be READ - for the explosion's soft edges - only once the
// prepass has finished writing it this frame; before that it is a render
// target, and binding it as a texture as well is a hazard.
static bool gbuffer_readable = false;
// The explosion's light pulse, set per frame (render_set_point_lights).
// Since ARRIDOS_POLISH 8b the same block carries the HEADLAMPS: info.y spots,
// info.z how many of them (the first) cast a ray-traced shadow; each spot's
// position and reach, direction and the cosine of its outer half-angle,
// colour and the cosine of its inner one; and (8b.1) the lamp's up and the
// tangent of its beam's top cut-off above the axis, a zero up for a round cone.
typedef struct {
	float info[4]; float pos[4][4]; float col[4][4];
	float spos[RENDER_SPOTS_MAX][4]; float sdir[RENDER_SPOTS_MAX][4]; float scol[RENDER_SPOTS_MAX][4];
	float sup[RENDER_SPOTS_MAX][4];
	// CONTACT SHADING (CINEMATIC 1): x how many ships, y the strength; each
	// ship's underside centre and reach, and its four corners.
	float cinfo[4];
	float ccen[RENDER_CONTACT_MAX][4];
	float cpoly[RENDER_CONTACT_MAX * 4][4];
	// Whose lamp each spot is (render_spot_light_t.owner), four a row; all
	// zero unless CINEMATIC, so no hull ever matches one.
	float sown[RENDER_SPOTS_MAX / 4][4];
	// The wet road's small emitters (render_set_glint_emitters): x how many;
	// each position and reach, and its intensity at one metre.
	float einfo[4];
	float epos[RENDER_GLINTS_MAX][4];
	float ecol[RENDER_GLINTS_MAX][4];
	// The jets as line lights (render_set_jet_lights): x how many; each one's
	// a (xyz) and reach (w), b (xyz) and owner (w), and its intensity (rgb).
	float jinfo[4];
	float ja[RENDER_JETS_MAX][4];
	float jb[RENDER_JETS_MAX][4];
	float jcol[RENDER_JETS_MAX][4];
	float htint[12][4];   // GRID_12: twelve ships
	float hburn[3][4];
} metal_point_lights_t;
_Static_assert(sizeof(metal_point_lights_t) == 16 + 2 * 64 + 4 * 16 * RENDER_SPOTS_MAX + 16 + 16 * RENDER_CONTACT_MAX * 5 + 4 * RENDER_SPOTS_MAX
               + 16 + 32 * RENDER_GLINTS_MAX + 16 + 48 * RENDER_JETS_MAX + 16 * 12 + 16 * 3, "must match point_lights in the shader");
_Static_assert(sizeof(metal_point_lights_t) <= 4096, "setFragmentBytes takes at most 4 KB");
static metal_point_lights_t point_lights;

// GI v0: the irradiance volume (render_metal_gi.h). Two sets of four
// RGBA16Float 3D textures - the bake writes one, the dilation writes the other
// and that is what the shading samples. Sized from the world geometry when it
// arrives, baked whenever the sun moves, in a command buffer of its own that is
// waited on: a bake is a fraction of a second and F3 is allowed to hitch.
#define GI_CELL_DEFAULT 1120.0f   /* 8 m at 140 units per metre */
static id<MTLTexture> gi_raw[4];
static id<MTLTexture> gi_vol[4];
// THE BAKE OFF THE FRAME (17 Oct, the author: "anything you can do to smooth out the
// ~1s pause for the rebake transition"). A scrubbed clock's rebake is spread
// over many frames (gi_progress) into a BACK set of the final volumes, while
// the frames go on reading the front set (scaled as they are while
// scrubbing); the two are swapped as the last dilation is encoded. The first
// bake of a race and a preset's cut stay waited on, as before.
// WIPEOUT_GI_ASYNC=0 is the control, WIPEOUT_GI_SLICE the probes a frame.
static id<MTLTexture> gi_vol_back[4];
static id<MTLTexture> gi_dvol_back[4];
static bool gi_async_enabled = true;
// THE RACE'S FIRST BAKE WAITS ONLY FOR ITS FIRST PASS (23 Oct). The sun
// and the open sky are baked and waited on as before - about a third of the
// whole - and the bounce passes go through gi_progress like a scrubbed
// clock's rebake, into the back set, swapped in a few seconds later under
// the intro camera's swing. MEASURED: Karbonis' start bake 2.1 s and
// Altima's 4.5-5.3 s with the hills in the ray structure. The volume the
// first frames read has the sun and the sky but no bounce, so a tunnel's
// first seconds are a little dark; the meter reads it again at the swap.
// WIPEOUT_GI_START_ASYNC=1 spreads it like that.
//
// AND IT IS WAITED ON WHOLE AGAIN (26 Oct). The author: Altima "struggling to get
// 85" straight from the start. The spread bake ran past GO wherever a volume
// was large (Altima 14.7 s, Terramax 19.1 s, GO at about 12), and in the
// frames its slices cost about five times their estimate - 1.5 us a probe
// against 0.33 waited on - so a slice meant for 3 ms took the frame from 11
// to 21 ms. Waited on whole it is 1.4 s (Arridos) to 2.8 s (Altima) more
// load behind the loading screen, which is on screen anyway, and nothing in
// the race. A clock moved from the pause menu still spreads its rebake.
static bool gi_start_async = false;
static unsigned gi_sun_gen = 0;          // the sun's changes; a bake remembers the one it baked
static float meter_e_open_last = 0.0f;
static id<MTLTexture> gi_placeholder;
static id<MTLComputePipelineState> pipeline_gi_bake;
static id<MTLComputePipelineState> pipeline_gi_dilate;
// How far each probe sees across an octahedral map of directions
// (gi_visibility), so the volume is read only from probes that can see the
// point. A byte a bin, GI_VIS_BINS a probe (72 MB on Arridos; 26 directions,
// 29 MB, until the converged reference showed them too coarse), in a plain
// buffer because packed into a 3D texture it outgrows Metal's 2048 limit on
// one side. Geometry alone, so it is traced once per race, before the first
// bake. The shaders hold 64 as a literal.
#define GI_VIS_BINS 64
static id<MTLBuffer> gi_vis_buf;
static id<MTLComputePipelineState> pipeline_gi_visibility;
static bool gi_vis_dirty = false;
static bool gi_vis_ready = false;
static bool gi_seen_enabled = true;
// The seen probes blended exactly, a column of two at a time, rather than by
// one sample at their weighted centre - which leaked light from probes behind
// a wall not square to the grid ("sun shines through rocks"). WIPEOUT_GI_EXACT=0
// is the A/B control.
static bool gi_exact_enabled = true;

// The GI grid parameter block, as the kernels declare it (gi_params): the
// grid's corner and cell, its probe counts (w the pass), the bounce albedo and
// its flags, and where in which texture the grid lives.
typedef struct { float origin[4]; float dims[4]; float albedo[4]; float atlas[4]; float bake[4]; } metal_gi_params_t;
_Static_assert(sizeof(metal_gi_params_t) == 80, "metal_gi_params_t must match gi_params in the shader, field for field");

// THE TUNNELS' FINE PROBES (track.c: track_gi_detail_boxes). Even with the
// visibility test, a tunnel barely taller than the coarse 8 m cell is lit by
// interpolating probes mostly outside it - the mine read 1.3-2.6x too bright
// against the traced reference. So each tunnel, in chunks, gets a box of 2 m
// probes of its own: all boxes stacked along z in one atlas (so one binding),
// every box snapped to one global 2 m lattice (so overlapping chunks share
// probe positions exactly), baked by the same kernels as the coarse volume,
// and blended into it across each box's outer ring (gi_scene).
#define GI_DETAIL_CELL 280.0f
#define GI_DETAIL_MAX 16
#define GI_DETAIL_PAD 2
typedef struct { float info[4]; float origin[GI_DETAIL_MAX][4]; float dims[GI_DETAIL_MAX][4]; } metal_gi_boxes_t;
_Static_assert(sizeof(metal_gi_boxes_t) == 528, "metal_gi_boxes_t must match gi_boxes in the shader");
static metal_gi_boxes_t gi_boxes;
static id<MTLTexture> gi_draw[4];
static id<MTLTexture> gi_dvol[4];
static id<MTLBuffer> gi_dvis_buf;
static int gi_datlas[3];
static int gi_detail_probes = 0;
static bool gi_detail_enabled = true;
static bool gi_ref_l1 = false;           // WIPEOUT_GI_REF_L1: the reference through the volume's basis
// 256 directions, not 64 (2026-09-24): every probe gathers along the same fixed
// set, so its error is spatially correlated - a stretch of road over- or
// under-counted together, 0.80 to 1.72 by stretch at the evening sun with 64
// (the probe check). 256 halves the scatter (p10-p90 0.53-1.81 -> 0.73-1.51).
// Turning each probe's set by its own rotation was tried: it doubled the bake
// (the rays stop running parallel) and bought nothing at 256.
static int gi_dirs = 256;
// And the sun's aureole sampled on purpose - see gi_bake.
static bool gi_sun_cap = true;           // WIPEOUT_GI_SUN_CAP=0: no dedicated rays round the sun
// THREE passes and NO open-sky tail. The first pass used to light what its
// rays hit by the sun AND the unoccluded sky table, as if every surface saw the
// whole sky; two passes put that one bounce from the probes, and beside a wall
// it errs bright - the probe check put probes hugging the Arridos canyon walls
// at 1.12 and those facing down at 1.15. Without the tail and with a third
// bounce: 1.03 and 1.04, every stretch of road within x1.03 of converged at all
// three suns (x1.15 before), the whole-track light error 10.8 / 11.6 / 12.3%
// against 22-32% before. What it drops is the fourth bounce on - a few percent,
// dark. The bake is ~0.8 s, once a race and on F3. WIPEOUT_GI_PASSES=2
// WIPEOUT_GI_SKY_TAIL=1 is the old bake.
static int gi_passes = 3;
static bool gi_sky_tail = false;
static bool gi_detail_fresh = false;     // allocated, not yet cleared and traced
static bool gi_detail_ready = false;     // baked at least once for this race
static id<MTLComputePipelineState> pipeline_gi_clear;
// WIPEOUT_GI_DEBUG=3: the traced per-pixel reference (gi_reference_fs).
static id<MTLRenderPipelineState> pipeline_gi_reference;

// THE SEE-THROUGH GATE (WIPEOUT_SEE_THROUGH=1; PHOTOREAL.md M3: "zero
// see-through clusters"). REMASTER at WIPEOUT_RECON=0 only. Every world
// surface writes its distance blended with its real alpha (see_through_game_fs),
// a ray per pixel through the world soup says what the eye should have reached
// (see_through_check_fs), and the CPU clusters the disagreements every frame.
// Particles, the blob shadows and additive draws are left out: they write no
// depth and are not surfaces, so they would read as translucency that is not.
static bool see_through = false;
// What the gate's fixes can be switched back from, for an A/B: the photoreal
// far fade into the sky (WIPEOUT_SKY_FADE=0 restores the alpha fade) and the
// cut-out test on photoreal surfaces (WIPEOUT_CUTOUT=0 restores the 1995
// texel alpha, blended).
static bool sky_fade_enabled = true;
static bool cutout_enabled = true;
// Texel-edge antialiasing on the photoreal path (game_shade), and the filtered-
// magnification atlas sampler it reads through. WIPEOUT_TEXEL_AA=0 restores
// the nearest-magnified texel for an A/B.
static bool texel_aa_enabled = true;
// The bump terminator on the photoreal materials (game_shade): the sun on a
// normal-mapped surface falls to nothing at the surface's own terminator, so a
// wall turned away from the sun is not lit in patches where its bumps lean
// toward it. WIPEOUT_BUMP_TERMINATOR=0 restores the old behaviour for an A/B.
static bool bump_terminator_enabled = true;
// Photoreal 1995 texels magnified bilinear instead of as crisp squares
// (game_shade) - the author, 2026-09-25: the road and the tunnel walls read "blocky,
// minecraft" up close, a 1995 texel magnified to a square twenty pixels
// across. Minified it is the same trilinear read as before, so it cannot add
// flicker. The cost is the 1995 signs going soft instead of pixel-sharp up
// close. WIPEOUT_TEXEL_SMOOTH=0 is the crisp squares (texel-edge AA).
static bool texel_smooth_enabled = true;
static id<MTLRenderPipelineState> pipeline_see_through_game[2];
static id<MTLRenderPipelineState> pipeline_see_through_check;
static id<MTLBuffer> see_through_mask;
static id<MTLBuffer> see_through_vals;     // got, expected, tolerance, alpha; the triangle hit - for the probe
static int see_through_probe[2] = { -1, -1 };
// One byte per world triangle, 1 where it belongs to a prop that moves
// (render_mark_world_moving). track.c collapses those triangles in the static
// structure - the pumps cast as instances now - so no ray lands on one; the
// check skips it anyway, should that ever change.
static id<MTLBuffer> world_moving;
// And 2 where its texture is a CUT-OUT - over 1% of its texels under half
// coverage, a lattice girder or a fence. MEASURED on Arridos: 15,198 world
// triangles on textures with no such texel at all, 168 on textures with over
// 5%, nothing between. The raster tests a cut-out's alpha FILTERED, so a
// distant lattice really is partly see-through, and an exact texel cannot say
// which of its pixels should be; those pixels are not judged either. Added
// once, the first time the check runs.
static bool world_cutouts_marked = false;
static int see_through_w, see_through_h;
static int *see_through_stack;
static bool see_through_ran = false;
static float see_through_cam[3];
static struct {
	int frames, frames_near, frames_band;
	int clusters_near, clusters_band;
	int largest_near, largest_band;
	double px_near, px_band, px_front;
} see_through_total;

// THE CONVERGED REFERENCE (pt_reference_fs). The game's own shading with the
// sun's visibility and the ambient path-traced, averaged over frames while
// the harness holds the world still (WIPEOUT_REFERENCE_SPP). Native only: a
// scaler handed an average of identical frames has nothing to reconstruct and
// would only reinterpret it.
static bool ref_active = false;
static bool ref_warned = false;
static int ref_frames = 0;
static int ref_paths = 4;
static int ref_bounces = 4;
static int ref_terms = 3;
static float ref_lift = 20.0f;
static bool ref_l1 = false;
static id<MTLTexture> ref_sum;
static id<MTLRenderPipelineState> pipeline_pt_reference[2];
static id<MTLComputePipelineState> pipeline_ref_accumulate;
static id<MTLComputePipelineState> pipeline_gi_probe_check;
static bool gi_enabled = true;
static bool gi_dirty = false;
static bool gi_ready = false;
static float gi_cell = GI_CELL_DEFAULT;
static float gi_albedo_scale = 1.0f;
static vec3_t gi_albedo = { 0.30f, 0.19f, 0.13f };   // the atmosphere's desert until a material says otherwise
static bool gi_albedo_measured = false;
static float gi_occ = 0.25f;
static int gi_debug = 0;
static vec3_t gi_origin;
static struct { int x, y, z; } gi_dims;
static double gi_bake_ms = 0;

// PER-TRIANGLE BOUNCE ALBEDO. The volume used to bounce every ray off one
// colour - the first surface material's measured mean, the sandstone - which
// is right for 70% of the scene's triangles and wrong for the road, the
// barrier walls, the stands and everything else. Now each soup triangle
// carries what it is drawn with (render_set_world_surfaces), and the albedo is
// what the game shader would lay on that surface, AVERAGED OVER ITS TEXTURE:
//
//   - no material:  the 1995 texel's mean linear colour times the vertex hue,
//                   exactly the shader's `albedo = texel * tint`;
//   - rock:         the material's mean times the mean of the shader's macro
//                   factor over the 1995 texels it replaces;
//   - road:         asphalt where the paint is not, the 1995 marking where it
//                   is, weighted by the shader's own coverage.
//
// Each texture is measured once, when it is created, because that is the only
// time the renderer has its pixels (texture_measure).
typedef struct {
	float lin[3];     // mean linear colour of the texels that are drawn (alpha > 0)
	float macro[3];   // mean of the rock material's macro factor over them
	float hs[3];      // mean of the macro factor's texel term (hue times level),
	                  // for a material whose macro strength is its own
	float paint[3];   // mean of marking times road-paint coverage
	float cov;        // mean road-paint coverage
	float emit[3];    // mean of the texel times the lamp mask (game_shade)
	float holes;      // the fraction of texels under half coverage - a cut-out's holes
	float paint_from; // the luminance road paint starts at on this texture (road_base)
} texture_stats_t;
static texture_stats_t texture_stats[TEXTURES_MAX];
static uint8_t texture_material[TEXTURES_MAX];   // 1-based, 0 for none
// THE LEAN SCENE PIPELINES (CINEMATIC_FPS_2.md D, 19 Nov). One large fragment
// shader serves hulls, water, carved cards, chrome, shields and billboard
// feeds, and a plain rock or road pixel paid for all of it: with those
// branches compiled out the scene's shading fell by about a quarter (1.0-1.3
// of 4.2-4.7 ms on the laptop). So the library is compiled a second time with
// LEAN_SHADE true, and a batch that cannot hold any of those is drawn by its
// pipelines: no texture in it carries a hull class (texture_hull_class, set
// where the material map is given one), it is not a hull draw (air.w), not a
// shield (effect.y 3) and no feed is showing. Anything else takes the full
// shader, so a wrong guess here can only be on the slow side - except a hull
// class this table misses, which would draw as a plain surface.
// WIPEOUT_LEAN=0 is the one shader; WIPEOUT_AB=lean its cost.
static uint8_t texture_hull_class[TEXTURES_MAX];
static bool batch_has_hull_class = false;
static bool lean_enabled = true;
static id<MTLRenderPipelineState> pipeline_game_hdr_lean[2];
static id<MTLRenderPipelineState> pipeline_game_hdr_mv_lean[2];
static id<MTLRenderPipelineState> pipeline_game_hdr_half_lean[2];
static id<MTLRenderPipelineState> pipeline_terrain_hdr_lean;
static id<MTLRenderPipelineState> pipeline_terrain_hdr_mv_lean;
bool render_metal_ab_off_for(const char *feature);
static bool lean_batch(void);

// TUNNEL LAMPS. The 1995 tunnels are lit by lamps painted into their textures;
// a content pack names those textures (content.c) and the bright part of each
// texel then EMITS - drawn glowing by the game shader and baked into the
// irradiance volume as light, so a tunnel's ambient comes from its own lamps.
// Marked in the material map as 128 + slot, strengths in material_params 4-7.
#define LAMPS_MAX 4
static uint8_t texture_lamp[TEXTURES_MAX];       // 1-based slot, 0 for none
static float lamp_strength[LAMPS_MAX];
static uint8_t lamp_by_day[LAMPS_MAX];   // 1 dark while the street lamps are lit (render_set_texture_emission), 2 dark while they are OUT (the city's windows)
static int lamps_len = 0;
static bool lamps_enabled = true;
static float lamp_scale = 1.0f;
// The pads' emissive strength, in the sun's units like the explosion's fire
// (render_metal_push_emissive). WIPEOUT_PAD_GLOW; 0 is the pads as road paint.
// 1.5 - the author's pick of 1.5 / 3 / 6 (2026-10-02), from captures beside stock: at
// the mine's mouth the pickup pad under the nose then reads as stock's own
// bright panel does, and a boost chevron is clearly lit at noon and evening
// (about 40% of its pixels at 250 or more, the rest its dotted pattern).
static float pad_glow = 1.5f;
// FUN's CARTOON pads (render_metal_push_emissive): the screen level of a
// pad's brightest channel, and the share of an HDR window's headroom over it.
// WIPEOUT_CARTOON_PAD=level,room.
static float cartoon_pad_level = 0.75f, cartoon_pad_room = 0.6f;
// How bright a lamp LOOKS, as a fraction of the light it CASTS (2026-09-30).
// The strength is 30x the painting because that is what it takes to light a
// tunnel - and the same number drawn on the strip itself blazes: MEASURED, the
// strips are the top 1% of every REMASTER tunnel frame at 180-215 against
// stock's 85-110, and the glow spreads them further. So the emission the eye
// sees is scaled on its own, and the emission the irradiance volume bakes -
// the light on the walls and the road - is not. WIPEOUT_LAMP_VISIBLE; written
// into each lamp's material_params .w, so the shader needs nothing new bound.
// 1 - a lamp looks as bright as the light it casts - since only the lamp
// heads' cores emit (content.c). 0.35 was chosen for the painted strips on the
// same day (option A: p99 over the mine 140-155 against stock's 85-140), and
// The author's verdict on those strips was "this is not a light": what was glaring
// was a painting of light, not a lamp. A lamp's core SHOULD clip.
static float lamp_visible = 1.0f;
static uint16_t *world_surface_tex;
// Each world triangle's three texture coordinates (atlas texels) and whether
// its texture is a CUT-OUT (over 1% of texels under half coverage), for the
// sun's shadow trace: a ray that meets a cut-out looks its alpha up and goes
// on through a transparent texel (shadow_trace_fs). The author's QA, 2026-10-11:
// the decals on the cavern's brow cast square shadows "like the shadows
// don't respect the alpha". WIPEOUT_SHADOW_ALPHA=0 is the old behaviour.
static id<MTLBuffer> world_uv_buf, world_cut_buf;
static bool shadow_alpha_enabled = true;
static rgba_t *world_surface_col;
static uint8_t *world_surface_road;
// What the lamp textures are laid on (render_set_lamp_surfaces): 1-based
// material slots for a wall and for the road, 0 for the 1995 painting. Written
// into every lamp's material_params beside its strength, so the shader needs
// nothing new bound. WIPEOUT_LAMP_SURFACES=0 keeps the painting everywhere.
static int lamp_wall_material = 0;
static int lamp_floor_material = 0;
static bool lamp_surfaces_enabled = true;
static bool lamp_wall_painted = false;
static int world_surface_len = 0;
static id<MTLBuffer> gi_tri_albedo;
static id<MTLBuffer> gi_tri_albedo_placeholder;
// It landed OFF first, and why is worth keeping: on its own it made the
// Arridos tunnels go black - worst frames 11-17% crushed at every sun, noon
// included - because the one sandstone constant (luminance 0.405) had been
// standing in for tunnel lamps the photoreal path did not have: the 1995
// tunnels are lit by lamps PAINTED INTO THEIR TEXTURES, and inside one the
// only light is bounce, off surfaces really drawn at 0.075 (road), 0.119
// (1995-textured) and 0.229 (rock). Widening the exposure range to 2.5 EV
// recovered only part of it and broke the clipping gate. The author's plan: make the
// lamps real light (texture_lamp, content.c), then switch this on - which is
// now. WIPEOUT_GI_TRI_ALBEDO=0 goes back to the constant.
static bool gi_tri_albedo_enabled = true;
// THE LAMPS ARE SAMPLED ON PURPOSE (gi_lamps_direct in render_metal_gi.h).
// Found on Altima's tunnel and taken back to Arridos, where it improves the
// mine as well (2026-10-10). WIPEOUT_GI_LAMP_NEE=0 is the old bake.
static bool gi_lamp_nee = true;
static id<MTLBuffer> gi_lamps_buf;
// The lamps BINNED over the coarse volume (19 Oct): Firestar's colony is 3,092
// lamp triangles, and every probe walked all of them - its bake took 3.8 s
// against Arridos' 0.8, and the rebake spread over the frames after a
// time-of-day change ran 38 ms a frame. A coarse grid of cells 8 probes
// across, each listing (in lamp order, so the sum is the same) the lamps whose
// reach meets it; gi_lamps_direct walks its own cell's list only.
static id<MTLBuffer> gi_lamp_grid_buf;
#define GI_LAMP_CELL_PROBES 8
#define GI_LAMP_CAP_FROM 1024     // more lamp triangles than this, and their reach is capped
#define GI_LAMP_CAP_M 48.0f
static int gi_lamps_n = 0;
// Sprite lamps (render_set_gi_point_lamps), each sampled as an octahedron.
#define GI_POINT_LAMPS_MAX 192   // 64 until the hall lights (25 Oct)
static vec3_t gi_point_lamp_pos[GI_POINT_LAMPS_MAX];
static int gi_point_lamps_n = 0;
static float gi_point_lamp_radius = 0.0f;
static vec3_t gi_point_lamp_radiance;
static vec3_t gi_point_lamp_tint[GI_POINT_LAMPS_MAX];
static bool gi_point_lamps_tinted = false;
static bool gi_point_lamps_night_only = false;
static int gi_lamps_lit_built = -1;   // whether the street lamps were lit when the lamp list was made
// Each world triangle's lamp strength, for the reflection trace's per-texel
// emission (0 where it emits nothing); made with the bounce albedo.
static id<MTLBuffer> world_lamp_k_buf;
static double texture_measure_ms = 0;
static bool gi_tri_albedo_dirty = true;
static bool gi_tri_albedo_ready = false;
static void gi_bake_now(void);
static void sky_rebuild_luts(void);

// CC0 materials. Three texture arrays - albedo (sRGB, so a sample is already
// linear), normal, and ARM (occlusion, roughness, metal in r, g, b as Poly
// Haven packs them) - one layer per material, plus a small map over the atlas
// that says which material each 1995 texel belongs to. The map is what lets
// the fragment know what it is drawing without the vertex carrying an id: the
// atlas uv it already has is enough to look one up.
// Six since KORODERA session 3 (four before). Their params are rows 0-3 and
// 10-11 of material_params (material_row) - appended, so the lamps' rows 4-7,
// the hex row 8 and the hulls' row 9 stay where every reader expects them.
#define MATERIALS_MAX 6
#define MATERIAL_PARAM_ROWS MP_ROW_COUNT  // every row is named and described in render_metal_rows.h
// WIPEOUT_FOLIAGE=0: CINEMATIC cut-outs tested as REMASTER's (no mip scale,
// no near-tree cross-fade).
static bool foliage_enabled(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_FOLIAGE");
		v = e ? atoi(e) != 0 : 1;
	}
	return v != 0;
}
static float grass_detail = 0.0f;   // render_metal_set_grass_detail
static inline int material_row(int slot) {
	return slot < 4 ? slot : slot + 6;
}
#define MATERIAL_SIZE 2048
#define MATERIAL_MAP_CELL 8
#define MATERIAL_MAP_SIZE (ATLAS_PIXELS / MATERIAL_MAP_CELL)
#define MATERIAL_MAP_ROWS (ATLAS_PIXELS_H / MATERIAL_MAP_CELL)
static id<MTLTexture> material_albedo;
static id<MTLTexture> material_normal;
static id<MTLTexture> material_arm;
static id<MTLTexture> material_map;
static id<MTLSamplerState> sampler_material;
static id<MTLSamplerState> sampler_map;
static id<MTLBuffer> material_params;      // per material: x units per repeat, y is_road
static uint8_t material_map_cpu[MATERIAL_MAP_SIZE * MATERIAL_MAP_ROWS];
// The map's second channel: for a ROAD texture, where its paint starts
// (texture_stats_t.paint_from, in 255ths), zero everywhere else - which the
// shader reads as the old fixed 0.06.
static uint8_t material_map_base_cpu[MATERIAL_MAP_SIZE * MATERIAL_MAP_ROWS];
static int materials_len = 0;
static void material_arrays_alloc(int size, int layers);
static bool materials_bound = false;
static bool materials_enabled = true;
static float material_bump = 1.0f;
static float material_spec = 1.0f;
static float material_road_tint = 0.85f;
// ROAD PAINT STARTS ABOVE EACH TILE'S OWN BASE (2026-09-25). The author: the track
// "does not appear to have any new textures, like the asphalt". The main
// Arridos road tile - 1,350 faces - is PURPLE all over, 40-90% of its texels
// between linear luminance 0.18 and 0.27 and no marking brighter, and with
// paint starting at a fixed 0.06 every texel of it was about 30% purple paint
// over the asphalt, which read as the 1995 road with some grain. The deck's
// own colour is the tarmac in that painting; only what stands ABOVE it is a
// marking. So paint starts at the tile's 40th percentile plus 0.03, never
// below the old 0.06 - which leaves the marking tiles, mostly dark with bright
// paint, where they were. WIPEOUT_ROAD_BASE=0 is the old fixed threshold.
static bool road_base_enabled = true;
static float material_macro = 0.5f;
// Per material: material_macro unless the pack names its own
// (render_set_material_macro).
static float material_macro_of[MATERIALS_MAX] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
// Hex-tiling on the surface materials (The author's repeating hill, ARRIDOS_POLISH 1):
// the mode (1 colour, normal and arm on the dominant plane, 2 colour only), the
// weight under which a hex tile is not fetched, and a far scale - six times the
// near one, taking 0.6 of its level at distance - which is OFF: the author picked it
// from a sheet, then dropped it when it measured as half the cost (+0.23 of
// +0.49 ms at 720p) for a subtle change. WIPEOUT_MAT_HEX, _HEX_SKIP, _MAT_FAR
// (6 to see it), _MAT_FAR_AMOUNT.
// THE HULLS (ARRIDOS_POLISH 7): a ship texture's class in the material map -
// 56 painted panel, 57 machinery, 58 canopy glass - and the roughness of each,
// floored against sparkle, in material_params row 9 (w: 1 on, 2 the class
// view, 0 off). WIPEOUT_HULLS, _HULL_GLOSS (the paint's roughness),
// _HULL_DEBUG.
#define HULL_MAP_BASE 56
static int hull_mode = 1;
static float hull_paint_rough = 0.4f;   // 0.3 until 16 Oct (the sheen)
static float hull_metal_rough = 0.4f;
static float hull_glass_rough = 0.12f;
static bool ab_feature_hulls; // WIPEOUT_AB=hulls
// THE CINEMATIC TIER (CINEMATIC.md): save.remaster 2. Everything below it asks
// render_metal_cinematic(), never remaster_wanted.
static bool cinematic_wanted = false;
// HULL DETAIL (CINEMATIC 1), material_params rows 13 (x seams, y grime,
// z coat variation) and 14 (the circuit's road grime colour), written as
// zero unless CINEMATIC. WIPEOUT_HULL_DETAIL scales all three,
// _HULL_SEAMS, _HULL_GRIME and _HULL_COAT each; WIPEOUT_AB=hulldetail.
static float hull_detail_seams = 1.0f, hull_detail_grime = 1.0f, hull_detail_coat = 1.0f;
static float hull_detail_dust[3] = { 0.30f, 0.26f, 0.21f };
static bool ab_feature_hulldetail;
// CONTACT SHADING (CINEMATIC 1): WIPEOUT_CONTACT the strength, 0 off;
// WIPEOUT_AB=contact.
static float contact_strength = 1.0f;
static bool ab_feature_contact;
static bool ab_feature_sky;   // WIPEOUT_AB=sky: the launch and the contrails

// THE COAT IN ITS SURROUNDINGS (16 Oct; the author: "the ship is too sheeny, and
// doesn't quite sit in the HDR environment"), material_params row 15: x 1 to
// read the coat's reflection through the irradiance volume ALONG the mirror
// direction - the canyon wall's colour and level, not the open sky's - y the
// ceiling on the coat's Fresnel at a grazing angle (1 none), z the 1995 hull
// texel's share as albedo (1 whole: it was painted to be SEEN, not lit, and
// its greys stood out pale against the road at night).
// WIPEOUT_HULL_ENV, WIPEOUT_HULL_SHEEN, WIPEOUT_HULL_ALBEDO.
// The author's sheet (hull-sheen-options.png): A as it was, D grounded with the
// sheen capped at 0.35 and the paint at roughness 0.4, E D with the texel at
// 0.75, F at 0.55. E is the default; until 16 Oct it was 0 / 1 / 0.3 / 1.
static float hull_env = 1.0f;
static float hull_sheen = 0.35f;
static float hull_albedo = 0.75f;

static void hull_params_write(bool off) {
	float *p = (float *)material_params.contents + MP_HULL * 4;
	p[0] = max(hull_paint_rough, 0.08f);
	p[1] = max(hull_metal_rough, 0.08f);
	p[2] = max(hull_glass_rough, 0.08f);
	p[3] = off ? 0.0f : (float)hull_mode;
	float *c = (float *)material_params.contents + MP_HULL_COAT * 4;
	c[0] = hull_env;
	c[1] = hull_sheen;
	c[2] = hull_albedo;
}

static int material_hex = 1;
static float material_hex_skip = 0.1f;
static float material_far_scale = 0.0f;
static float material_far_amount = 0.6f;
// The road paint's morphological close, in 1995 texels (render_metal_shaders.h,
// "THE 1995 PANEL LINES ARE NOT PAINT"). 1.5 because the lines are one texel
// wide and 2.5 looked no different; WIPEOUT_ROAD_CLOSE=0 keeps every line the
// tile draws, for A/B. The author chose to lose them, 2026-09-23.
static float road_line_close = 1.5f;
static int material_debug = 0;
// Each material's mean linear albedo as loaded, and whether it is a road -
// for the per-triangle bounce albedo (gi_build_tri_albedo).
static float material_mean[MATERIALS_MAX][3];
static bool material_road[MATERIALS_MAX];

// Three suns and a moon, chosen in play. Elevation and azimuth in degrees,
// atmosphere frame (Y up); the moon's come from moon_elevation and
// moon_azimuth instead, because where it stands is chosen per circuit.
typedef struct { const char *name; float elevation; float azimuth; bool moon; } sun_preset_t;
static const sun_preset_t sun_presets[] = {
	{ "MORNING", 14.0f,  95.0f, false },
	{ "NOON",    66.0f, 175.0f, false },
	{ "EVENING",  7.0f, 265.0f, false },
	{ "NIGHT",    0.0f,   0.0f, true },
};
static int sun_preset = 1;
static bool sun_forced = false;   // WIPEOUT_SUN: the menu's TIME OF DAY is ignored

// TIME OF DAY, SCRUBBED (17 Oct; the author: "use the trigger buttons ... to advance
// or roll back the time of day - smoothly, so we can see the sun rise and the
// shadows move, and then the sun set and the headlights and studs come on").
// The first touch of a trigger leaves the four presets for a clock: the sun on
// a simple arc - up in the east at 06:00, 66 degrees at noon in the south, down
// in the west at 18:00, the presets' own suns near 06:50, 12:00 and 17:35 - and
// once it is six degrees under the horizon (civil twilight's end) the night,
// the moon at its circuit's bearing. The sky tables, the sun's ray-traced
// shadow and the exposure follow every frame. The irradiance volume cannot:
// its bake is most of a second with the frame waiting on it. So while the
// clock moves the last bake stands, its light scaled by how much the open
// ground now gets against what it got then (the meter's own reading), and it
// is baked again once the clock has stood still for SUN_SCRUB_SETTLE. The
// lamps - headlamps, studs, street lamps - come on below two degrees of sun.
// A new race goes back to its TIME OF DAY preset.
#define SUN_SCRUB_SETTLE 0.35
static bool sun_free = false;
static float sun_tod = 12.0f;             // hours, 0-24
static double sun_scrub_t = -10.0;        // when the clock last moved (platform_now)
static bool gi_scrub_pending = false;     // a bake owed once the clock stands still
static float gi_bake_e_open = 0.0f;       // the meter's open-ground light for the last bake
static float gi_light_scale = 1.0f;
static bool gi_meter_after_bake = false;

static void sun_free_angles(float tod, float *el, float *az) {
	float h = tod - 6.0f;
	*el = 66.0f * sinf((float)M_PI * h / 12.0f);
	*az = 90.0f + 180.0f * h / 12.0f;
}

static float sun_free_elevation(void) {
	float el, az;
	sun_free_angles(sun_tod, &el, &az);
	return el;
}

static bool sun_is_moon(void) {
	if (sun_free) {
		return sun_free_elevation() < -6.0f;
	}
	return sun_presets[sun_preset].moon;
}

// The preset a scrubbed clock is nearest, for what is chosen per mood.
static int sun_mood_index(void) {
	if (!sun_free) {
		return sun_preset & 3;
	}
	if (sun_is_moon()) {
		return 3;
	}
	return sun_tod < 9.5f ? 0 : (sun_tod < 15.5f ? 1 : 2);
}

static bool sun_scrubbing(void) {
	return sun_free && platform_now() - sun_scrub_t < SUN_SCRUB_SETTLE;
}

// MOONLIT RACES (ARRIDOS_POLISH 8a). The moon is the sun's light source with
// its own scale: everything the sun lights - the sky, the shading, the GI
// volume, the meter - reads sun_illuminance, so a moon in its place lights the
// same world through the same code, and the four tables rebuild for it as
// they do for any new sun.
//
// THE SCALE IS NOT THE PHYSICAL ONE, AND CANNOT BE. A full moon is about
// 1/400,000 of the sun, 18.6 stops - and the scene buffer is half-float, so a
// moonlit card at that ratio would render near 6e-7, among the subnormals,
// where the format has a handful of levels left. And it would be wrong anyway,
// because the artificial lights in this renderer are NOT at the sun's physical
// ratio: the mine's lamps light it to EV 2.5 against an open noon of 3, where a
// real tunnel sits about ten stops under daylight. What has to be physical at
// night is moonlight against LAMPLIGHT - about 8.6 stops (0.25 lux against
// ~100) - so the moon sits 9 stops under the sun. WIPEOUT_MOON_SCALE, in stops.
static float moon_scale_stops = 9.0f;
// Where it stands. The elevation is a look - low enough to be in the frame
// down a straight, high enough to clear the canyon - and the azimuth is the
// circuit's MOST OPEN bearing (track_bake_sky_open, the launch's measurement),
// handed over by race.c, so the moon rises where the sky can be seen.
static float moon_elevation = 24.0f;
static float moon_azimuth = 180.0f;
static bool moon_azimuth_forced = false;
// Its colour, normalised to luminance 1. Moonlight is sunlight off grey-brown
// rock, a little WARMER than the sun; it reads blue only to dark-adapted eyes,
// which is the grade's job (night_grade). 0 physical, 1 cool silver -
// WIPEOUT_MOON_COLOUR.
static int moon_colour_mode = 1;
// The night's exposure: how far UNDER the moon's own incident reading. Film
// exposes a moonlit scene darker than the eye adapts to it, which is most of
// what makes a night read as night. WIPEOUT_NIGHT_UNDER, in stops.
static float night_under = 3.0f;
// Day-for-night: the darks pulled toward a blue, desaturated scotopic tint,
// the highlights - lamps, flames - left their colour. 0 none.
// WIPEOUT_NIGHT_GRADE.
static float night_grade = 0.7f;
// THE MOONLIT LIFT (CINEMATIC, 18 Oct; CINEMATIC_WISHLIST 5): at night the
// darkest shadows rise to a dark moonlit blue instead of black, as an eye
// adapted to the dark sees them - the floor in exposed scene units, keyed on
// the night grade's own adaptation. WIPEOUT_NIGHT_LIFT (0 none).
static float night_lift = 0.006f;
// THE MOONLIT FILL (CINEMATIC, the same item): at night the ambient - the
// sky's and the bounce's light - is taken this many times over, so what the
// moon leaves in shadow keeps its SHAPE (a lift alone was a flat navy veil:
// the floor rises, the walls stay featureless). The meter reads the light,
// not this, so the exposure does not take it back. WIPEOUT_NIGHT_FILL (1 off).
static float night_fill = 1.8f;
// The disc: its angular radius as a multiple of the real one (0.26 degrees,
// about 4 px across at 720p, which shows no detail at all), and the level it
// displays at - set against the night's mood exposure, not physical, because a
// physical disc is thousands of times the landscape and would be a white dot.
// WIPEOUT_MOON_SIZE, WIPEOUT_MOON_DISC.
static float moon_size = 9.0f;
static float moon_disc = 0.85f;
// The phase, 0 full to 1 new (the phase angle over pi): a crescent since 13
// Nov. The LIGHT the moon casts does not follow it - that scale was set
// against the lamps (above) - only the disc. WIPEOUT_MOON_PHASE (0.17 is the
// gibbous disc it was, with WIPEOUT_MOON_SIZE=4).
static float moon_phase = 0.68f;
// The stars: the brightest one's displayed level at the mood exposure; 0 is
// none. WIPEOUT_STARS.
static float star_level = 0.7f;
static float town_glow_level = 0.0f;     // render_metal_set_town_glow
static int night_moons = 0;              // render_metal_set_night_sky: 1 Mars' two (mars_moon)
static float night_follow = 0.0f;        // how far the night sky follows the frame's exposure
static float pack_star_scale = 1.0f;     // render_metal_set_night_sky
static float airglow_level = 0.0f;
static float town_glow_bearing = 0.0f;   // radians, atan2(z, x)
// The share of the pack's haze and ground dust still in the air at night.
// WIPEOUT_NIGHT_DUST.
static float night_dust = 0.25f;
// The offset from the light read ahead to a tunnel's exposure at night
// (tunnel_ev_now). Per circuit (render_set_night_tunnel_offset, from the pack)
// unless WIPEOUT_NIGHT_TUNNEL_OFFSET forces it.
static float night_tunnel_offset = 6.0f;
static bool night_tunnel_offset_forced = false;
// The author, racing the first night (8 Oct): the hulls "a little too light /
// reflective at night", and the pads want "more HDR glow, and less pastel".
// The coat's sky reflection and sun glint are scaled by night_sheen at night
// (atmosphere night_b.z, read in game_shade). A pad at night is the boost
// blue or a pickup colour about five times its daylight level, which the
// tonemap's shoulder bleaches toward white - the pastel - so at night it is
// held to night_pad of its strength, below the shoulder where its colour
// survives, and the glow is mixed at night_glow rather than glow_strength
// so the light comes from the halo instead. WIPEOUT_NIGHT_SHEEN,
// WIPEOUT_NIGHT_PAD, WIPEOUT_NIGHT_GLOW.
static float night_sheen = 0.5f;
// HEADLAMPS (render_metal_set_spot_lights): the mode, how many of the nearest
// cast a shadow (all of them is the cinematic setting), a scale on their
// strength, and the beams in the dust - their strength, 0 none.
static int headlamp_mode = 1;
// A CAP since 12 Oct (the optimisation pass): particle.c chooses which lamps
// shadow (render_spot_light_t.shadow) - the player's own pair, and the pair
// of a ship close behind whose beam is on the player's hull, so the player's
// shadow is thrown up the road ahead (the author: "I really liked that we could see
// our shadow in the headlights of a ship approaching from behind"). MEASURED
// at 1440p on Karbonis at night, six shadowed lamps cost +2.5 ms in-run,
// about 0.4 each; the second pair is paid only while a ship is chasing.
static int headlamp_shadows = 4;
static float headlamp_scale = 1.0f;
static float spot_gain = 1.0f;          // render_metal_set_spot_gain, the pack's
static float lamp_glare_limit = 3.0f;   // WIPEOUT_LAMP_LIMIT: the most light the spots make a surface reflect, at the exposure; 0 none
static float beam_strength = 1.0f;   // 2.5 until 8b.1: the author, "too much foggy cone"
static bool lit_sprites = true;   // WIPEOUT_LIT_SPRITES
static float night_pad = 0.35f;
static float night_glow = 0.12f;
static id<MTLFXTemporalScaler> temporal_scaler;
static id<MTLFXSpatialScaler> spatial_scaler;
static id<MTLSamplerState> sampler_linear;
static id<MTLSamplerState> sampler_nearest;
static id<MTLSamplerState> sampler_atlas_smooth;   // linear magnification, for texel AA
static id<MTLSamplerState> sampler_clamp;

static id<MTLBuffer> vertex_ring[FRAMES_IN_FLIGHT];
static NSUInteger vertex_ring_used;
static int vertex_ring_slot;
static bool vertex_ring_overflowed;
// VECTOR LOOK (VECTREX.md; the author, 23 Oct: "a 'vectrex' mode ... a pure vector
// style shaded version"). Glowing lines on black under the CINEMATIC look:
// every polygon edge a line, drawn in the fragment shader from the triangle's
// own barycentrics (game_vec_fs and its twins), the faces between them the
// photoreal shading at a few percent. A quad's diagonal is hidden: the push
// API hands over one triangle at a time and a quad is two in a row sharing an
// edge, so render_metal_push_tris marks the shared edge in both, into a ring
// of one uint32 a triangle beside the vertex ring that [[primitive_id]]
// indexes (bit i hides the edge opposite corner i). The terrain's static
// buffer gets the same once. Nothing here touches STOCK, REMASTER or GL.
static bool vector_wanted = false;        // the save's row, F6, WIPEOUT_VECTOR
static bool vector_supported = false;     // barycentrics in the fragment shader
static bool vector_this_frame = false;
static float vector_line = 0.55f;         // a line's level in display white (WIPEOUT_VECTOR_LINE); under the curve's knee, so the hue survives
static float vector_fill = 0.09f;         // the faces' level at full light, in display white (WIPEOUT_VECTOR_FILL)
static float vector_width = 0.78f;        // half width in display pixels (WIPEOUT_VECTOR_WIDTH)
static float vector_glow = 2.4f;         // the glow's multiple under the look (WIPEOUT_VECTOR_GLOW)
static bool ab_feature_vector = false;    // WIPEOUT_AB=vector
static bool ab_feature_vheat = false;     // WIPEOUT_AB=vheat: the exhaust heat under the vector look
static float vector_heat = 1.0f;          // its strength (WIPEOUT_VECTOR_HEAT, 0 off)
// THE PALETTES (the author, 24 Oct: "different vector colours for Rapier than Venom
// ... I like the green, not sure about the purple grey ... 3 or 4?"). Four
// phosphor schemes, six hues each; VENOM takes 0 and RAPIER 1
// (render_metal_set_vector_palette, from race_init by class), or
// WIPEOUT_VECTOR_PALETTE. Written into material_params rows 19-24 for the
// shaders; the game reads the struct for the jets.
/* The author, 24 Oct: "a mix up, so cool blues and greens along with the hot reds
   and violets ... Rapier for example could have more variety in the palette".
   Each scheme keeps its temperature on the road - the class contrast he liked
   - and takes the other temperature as an accent: PHOSPHOR's barriers are
   electric blue and its jets hot magenta, AMBER's barriers are red, its
   scenery violet and its jets ice blue. RAINBOW is his "RGB keyboard": the
   hue runs along the world and drifts (vector_shade, mp.p[MP_VEC_PALETTE + 5].w). */
static const render_vector_palette_t vector_palettes[5] = {
	{ "PHOSPHOR", { 0.30f, 1.00f, 0.70f }, { 0.25f, 0.60f, 1.00f }, { 0.55f, 1.00f, 0.55f }, { 0.15f, 0.40f, 0.90f }, { 0.90f, 1.00f, 0.95f }, { 1.00f, 0.35f, 0.85f } },
	{ "AMBER",    { 1.00f, 0.72f, 0.22f }, { 1.00f, 0.25f, 0.30f }, { 0.80f, 0.40f, 1.00f }, { 0.70f, 0.20f, 0.50f }, { 1.00f, 0.92f, 0.80f }, { 0.40f, 0.85f, 1.00f } },
	{ "ICE",      { 0.50f, 0.85f, 1.00f }, { 0.30f, 0.45f, 1.00f }, { 0.85f, 0.95f, 1.00f }, { 0.35f, 0.35f, 0.90f }, { 1.00f, 1.00f, 1.00f }, { 1.00f, 0.55f, 0.30f } },
	{ "MAGENTA",  { 1.00f, 0.40f, 0.90f }, { 0.65f, 0.30f, 1.00f }, { 1.00f, 0.78f, 0.95f }, { 0.55f, 0.25f, 0.70f }, { 1.00f, 1.00f, 1.00f }, { 0.40f, 1.00f, 0.70f } },
	{ "RAINBOW",  { 0.30f, 1.00f, 0.70f }, { 0.25f, 0.60f, 1.00f }, { 0.55f, 1.00f, 0.55f }, { 0.15f, 0.40f, 0.90f }, { 0.90f, 1.00f, 0.95f }, { 1.00f, 0.35f, 0.85f } },
};
#define VECTOR_PALETTE_RAINBOW 4
// RAINBOW's palette of the moment, for the game side (the flames' jet hue).
static render_vector_palette_t vector_palette_live;
static int vector_palette_index = 0;      // the palette's colours (0-3)
// RAINBOW BY ROLE (the author, 11 Nov: "plain tracks/ship, and rainbow scenery and
// vice versa"): bit 1 the track and the jets, bit 2 the scenery and terrain.
// RAINBOW (4) is both over PHOSPHOR's colours.
static int vector_palette_mask = 0;
// THE FADE (the author, 11 Nov: "when the zone changes, can the colours cycle over a
// second or so"): from the last palette to this one, on the game's clock.
static int vector_from_index = 0, vector_from_mask = 0;
static bool vector_vibe = false, vector_from_vibe = false;   // RAINBOW+ (palette bit 64)
// RAINBOW++ (palette bit 128, RAINBOW_PLUS_PLUS.md, 17 Nov): RAINBOW+ with the
// neon, ultraviolet and music effects on top. It implies bit 64: everything it
// adds moves to the music.
static bool vector_plus = false, vector_from_plus = false;
static float vector_plus_k(void);
static float rpp_team = 1.0f;      // WIPEOUT_RPP_TEAM: the team neon's strength (0 off)
static float rpp_underglow = 1.0f; // WIPEOUT_RPP_UNDERGLOW: the glow each ship casts on the track (0 off)
static float rpp_tube = 1.0f;      // WIPEOUT_RPP_TUBE: the neon tube profile (0 off)
static float rpp_uv = 1.0f;        // WIPEOUT_RPP_UV: the blacklight wash (0 off)
static float rpp_fringe = 1.0f;    // WIPEOUT_RPP_FRINGE: the kick fringe (0 off)
static float rpp_ladder = 1.0f;    // WIPEOUT_RPP_LADDER: the road's spectrum ladder (0 off)
// Stage 4 (the horizon and the sky): the synthwave sun, the horizon's echo on
// the bass, the stars on the hi-hats, the terrain's ripple (0 off each). The
// landmarks' and the city's level is the game's; their music edges are kind 1.
static float rpp_sun = 1.0f, rpp_horizon = 1.0f, rpp_stars = 1.0f, rpp_ripple = 1.0f;
static float rpp_bass = 0.0f, rpp_hats = 0.0f;   // from the game once a frame
// RAINBOW++ Stage 5: the breakdown and drop (WIPEOUT_RPP_DROP) and phosphor
// persistence (WIPEOUT_RPP_PERSIST, scaling the afterimage: its time constant in units
// of 35 ms and its start, 0.6 of the line); the game hands over the breakdown and the drop once a frame.
static float rpp_drop = 1.0f, rpp_persist = 1.0f;
static float rpp_breakdown = 0.0f, rpp_drop_age = 99.0f;
static id<MTLComputePipelineState> pipeline_persist;
static id<MTLTexture> persist_tex[2], persist_out;
static int persist_index = 0;
static bool persist_valid = false;
static double persist_last_t = 0.0;
static float vector_open_bearing = 0.0f;         // the circuit's most open bearing, atan2(z, x) degrees
// RAINBOW++'s LANDMARKS: music edges held for every triangle until cleared.
static uint32_t vector_music_sticky = 0;
// Each ship's neon (rows 134-145) and which is the player, and where its glow
// falls on the road with how strongly (rows 146-157), from the game once a frame.
static float vector_ship_neon[12 * 3];
static float vector_ship_glow[12 * 4];
static int vector_ship_neon_len = 0, vector_ship_player = -1;
static float vibe_pulse = 0.0f, vibe_beat_phase = 0.0f, vibe_energy = 0.0f, vibe_flow = 0.0f;
static float vibe_strength = 1.0f;   // WIPEOUT_VIBE_STRENGTH
static float vector_vibe_k(void);
static double vector_fade_start = -1.0;
#define VECTOR_FADE_S 1.0
static int vector_palette_forced = -1;    // WIPEOUT_VECTOR_PALETTE
static int vector_class = 0;              // uniforms.cine.w: 1 while the track is drawn
// The look as a SETTING (for decisions made outside a frame: the lamps, the
// stars, the mood), as against vector_this_frame, which is the frame's.
static bool vector_on(void) {
	return vector_wanted && vector_supported && cinematic_wanted;
}
#define EDGE_RING_TRIS (VERTEX_RING_BYTES / (int)sizeof(tris_t))
static id<MTLBuffer> edge_ring[FRAMES_IN_FLIGHT];
static uint32_t edge_mask_buffer[RENDER_TRIS_BUFFER_CAPACITY];
static id<MTLBuffer> terrain_edge_buf;
static dispatch_semaphore_t frame_semaphore;

static id<MTLCommandBuffer> frame_cb;
static id<MTLRenderCommandEncoder> frame_enc;

#include "render_metal_timing.h"
#include "render_metal_uniforms.h"
#include "render_metal_terrain.h"
#include "render_metal_targets_world.h"
#include "render_metal_gi_bake.h"
#include "render_metal_exposure.h"
#include "render_metal_shadow_models.h"
#include "render_metal_sky_setup.h"
#include "render_metal_settings.h"
#include "render_metal_init.h"
#include "render_metal_post.h"
#include "render_metal_frame.h"
#include "render_metal_director_prepass.h"
#include "render_metal_materials.h"
#include "render_metal_probe_check.h"
#include "render_metal_state_push.h"
#include "render_metal_contours.h"
#include "render_metal_textures_misc.h"
