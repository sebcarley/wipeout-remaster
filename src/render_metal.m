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
} metal_uniforms_t;

_Static_assert(sizeof(vertex_t) == 36, "vertex_t must match vertex_in in the shader");
_Static_assert(sizeof(metal_uniforms_t) == 736, "metal_uniforms_t must match uniforms in the shader");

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
#define MATERIAL_PARAM_ROWS 173  // 172 xyz the player's eye, which RAINBOW+'s road-edge ring runs out from (w 1 set); 160-171 RAINBOW++'s tunnel pulses (four: centre and strength, direction and half thickness, colour); 159 RAINBOW++ stage 5 (x how deep in a breakdown, y the seconds since the drop, z the drop ring's strength); 158 RAINBOW++ stages 2-4 (x the neon tube, y the blacklight, z the ladder, w the landmarks and the city); 133 RAINBOW++ (x how much it is on, y the team neon, z the underglow, w its reach), 134-145 each ship's neon colour (w 1 the player), 146-157 where each ship's glow falls on the road (w its strength); 101-124 the nozzles of ships 9-12 for the frost, 125-132 their edge boxes (GRID_12); 100 the rain (x on the puddles, 0 none); 99 RAINBOW+ (x the beat's phase, y the pulse, z the loudness, w how much); 92-97 the vector palette being faded FROM, 98 the fade (x) and each palette's rainbow roles (y to, z from); 91 x: 1 keeps the lit sprites out of the air's shadow (WIPEOUT_SPRITE_AIR=0); 19-24 the vector look's palette (VECTREX.md); 25 the far field (B2)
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
static void material_arrays_alloc(int size);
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
	float *p = (float *)material_params.contents + 9 * 4;
	p[0] = max(hull_paint_rough, 0.08f);
	p[1] = max(hull_metal_rough, 0.08f);
	p[2] = max(hull_glass_rough, 0.08f);
	p[3] = off ? 0.0f : (float)hull_mode;
	float *c = (float *)material_params.contents + 15 * 4;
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
   hue runs along the world and drifts (vector_shade, mp.p[24].w). */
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

// GPU time per frame, taken from the command buffer itself.
//
// THIS EXISTS BECAUSE THE FRAME COUNTER CANNOT MEASURE THIS ARM. CLAUDE.md's
// rule is that vsync must be off or every configuration cheaper than the
// refresh rate reads as exactly the refresh rate - and MEASURED here, a Metal
// frame reads as exactly the refresh rate ANYWAY: with the layer reporting
// displaySync 0, maximumDrawableCount 3 and presentsWithTransaction 0, and with
// the scene committed before the drawable is asked for, nextDrawable still
// costs one whole refresh period, because a drawable does not return to the
// pool until the compositor has finished with it. The same run measures 1.5 ms
// a frame on GL and 15 ms on Metal, and the difference is almost entirely that
// wait.
//
// So the wall clock is the wrong instrument here, and Metal hands over a better
// one than GL ever had: GPUStartTime and GPUEndTime bracket the frame's actual
// GPU work, in seconds, per command buffer. It is immune to presentation pacing
// and it is what every performance number in this arc should be quoted from.
// Guarded by a lock because the completion handler runs on a Metal thread.
static double gpu_ms_total;
static double gpu_ms_worst;
// A short exponential average for the DRAW STATS readout: the raw per-frame
// value jitters too much to read off a screen.
static double gpu_ms_recent;
static uint64_t gpu_frames;
static os_unfair_lock gpu_lock = OS_UNFAIR_LOCK_INIT;

// THE GPU TIME BY STAGE (WIPEOUT_GPU_PASSES=1; 12 Oct, for the optimisation
// pass after REMASTER_REVIEW.md). Each of the frame's encoders - the shadow
// prepass and its traces, the scene, the post chain, the HUD - takes a
// timestamp at its start and its end through a counter sample buffer (stage
// boundaries, which is what Apple GPUs sample), so the frame's GPU time can be
// split by stage rather than inferred from on/off A/Bs. Three frames in flight,
// so three sets of samples; a stage a frame did not run is left out of that
// frame. The GPU overlaps encoders, so the stages can sum to a little over the
// frame. MetalFX's own encode is not ours to time and lands in "untimed".
enum {
	GPU_PASS_PREPASS, GPU_PASS_TILES, GPU_PASS_SHADOW, GPU_PASS_AO, GPU_PASS_AIR, GPU_PASS_REFLECT, GPU_PASS_FILTER,
	GPU_PASS_SCENE, GPU_PASS_TAA, GPU_PASS_BEAMS, GPU_PASS_DISTORT, GPU_PASS_MBLUR, GPU_PASS_GLOW, GPU_PASS_LENS, GPU_PASS_TONEMAP,
	GPU_PASS_FXAA, GPU_PASS_HUD, GPU_PASS_OPEN, GPU_PASS_TLAS, GPU_PASS_TLAS2, GPU_PASS_DIRECTOR,
	GPU_PASS_SMOKE, GPU_PASS_SCENE2, GPU_PASS_SHADOW_UP, GPU_PASS_NEAR, GPU_PASS_PERSIST, GPU_PASSES
};
static const char *gpu_pass_names[GPU_PASSES] = {
	"shadow prepass (G-buffer)", "headlamp tiles", "sun shadow trace", "AO trace", "air shadow trace", "reflection trace",
	"shadow filter", "scene (all shading)", "taa", "beams", "distortion", "motion blur", "glow", "lens", "tonemap", "fxaa", "hud",
	"scene pass opened (clear)", "ship instances (frame start)", "ship instances (as drawn)", "billboard director cam",
	"smoke at half size", "scene after the smoke", "shadow up", "near traces (AO, air, mirror)", "phosphor persistence",
};
static bool gpu_passes_on = false;
static id<MTLCounterSampleBuffer> gpu_ts_buf;
static int gpu_ts_frame = 0;                 // which of the three sets this frame writes
static uint32_t gpu_ts_used[3];              // the stages each set's frame ran
static double gpu_pass_sum[GPU_PASSES], gpu_pass_win[GPU_PASSES];
static uint64_t gpu_pass_frames, gpu_pass_win_frames;
// THE STAGE TABLE SPLIT BY A/B HALF (WIPEOUT_AB_FRAMES with
// WIPEOUT_GPU_PASSES, 16 Oct): each frame's stages filed under the A/B state
// it was drawn with, so a feature's cost reads off per STAGE, both halves in
// one thermal state. A stage's own time does not carry the overlap between
// frames that the frame's span and interval do (the first stage aside).
static double gpu_pass_ab[2][GPU_PASSES];
static uint64_t gpu_pass_ab_frames[2];
static double gpu_pass_frame_sum, gpu_pass_frame_win;
static double gpu_ts_ns_per_tick = 1.0;
static MTLTimestamp gpu_ts_cpu0, gpu_ts_gpu0;
static double gpu_pass_last_print = 0.0;

static void gpu_passes_init(void) {
	gpu_passes_on = getenv("WIPEOUT_GPU_PASSES") && atoi(getenv("WIPEOUT_GPU_PASSES")) != 0;
	if (!gpu_passes_on) {
		return;
	}
	if (![mtl_device supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary]) {
		printf("metal: GPU pass timing - this device cannot sample at stage boundaries\n");
		gpu_passes_on = false;
		return;
	}
	id<MTLCounterSet> set = nil;
	for (id<MTLCounterSet> cs in mtl_device.counterSets) {
		if ([cs.name isEqualToString:MTLCommonCounterSetTimestamp]) {
			set = cs;
		}
	}
	if (!set) {
		printf("metal: GPU pass timing - no timestamp counter set\n");
		gpu_passes_on = false;
		return;
	}
	MTLCounterSampleBufferDescriptor *d = [[MTLCounterSampleBufferDescriptor alloc] init];
	d.counterSet = set;
	d.storageMode = MTLStorageModeShared;
	d.sampleCount = 3 * GPU_PASSES * 2;
	NSError *err = nil;
	gpu_ts_buf = [mtl_device newCounterSampleBufferWithDescriptor:d error:&err];
	if (!gpu_ts_buf) {
		printf("metal: GPU pass timing - no sample buffer (%s)\n", err.localizedDescription.UTF8String);
		gpu_passes_on = false;
		return;
	}
	[mtl_device sampleTimestamps:&gpu_ts_cpu0 gpuTimestamp:&gpu_ts_gpu0];
	printf("metal: GPU pass timing on (%d stages)\n", GPU_PASSES);
}

static NSUInteger gpu_ts_index(int pass, int end) {
	return (NSUInteger)((gpu_ts_frame * GPU_PASSES + pass) * 2 + end);
}

static void gpu_ts_render(MTLRenderPassDescriptor *pd, int pass) {
	if (!gpu_passes_on) {
		return;
	}
	MTLRenderPassSampleBufferAttachmentDescriptor *a = pd.sampleBufferAttachments[0];
	a.sampleBuffer = gpu_ts_buf;
	a.startOfVertexSampleIndex = gpu_ts_index(pass, 0);
	a.endOfVertexSampleIndex = MTLCounterDontSample;
	a.startOfFragmentSampleIndex = MTLCounterDontSample;
	a.endOfFragmentSampleIndex = gpu_ts_index(pass, 1);
	gpu_ts_used[gpu_ts_frame] |= 1u << pass;
}

static id<MTLComputeCommandEncoder> gpu_ts_compute(id<MTLCommandBuffer> cb, int pass) {
	if (!gpu_passes_on) {
		return [cb computeCommandEncoder];
	}
	MTLComputePassDescriptor *pd = [MTLComputePassDescriptor computePassDescriptor];
	MTLComputePassSampleBufferAttachmentDescriptor *a = pd.sampleBufferAttachments[0];
	a.sampleBuffer = gpu_ts_buf;
	a.startOfEncoderSampleIndex = gpu_ts_index(pass, 0);
	a.endOfEncoderSampleIndex = gpu_ts_index(pass, 1);
	gpu_ts_used[gpu_ts_frame] |= 1u << pass;
	return [cb computeCommandEncoderWithDescriptor:pd];
}

static id<MTLAccelerationStructureCommandEncoder> gpu_ts_accel(id<MTLCommandBuffer> cb, int pass) {
	if (!gpu_passes_on) {
		return [cb accelerationStructureCommandEncoder];
	}
	MTLAccelerationStructurePassDescriptor *pd = [MTLAccelerationStructurePassDescriptor accelerationStructurePassDescriptor];
	MTLAccelerationStructurePassSampleBufferAttachmentDescriptor *a = pd.sampleBufferAttachments[0];
	a.sampleBuffer = gpu_ts_buf;
	a.startOfEncoderSampleIndex = gpu_ts_index(pass, 0);
	a.endOfEncoderSampleIndex = gpu_ts_index(pass, 1);
	gpu_ts_used[gpu_ts_frame] |= 1u << pass;
	return [cb accelerationStructureCommandEncoderWithDescriptor:pd];
}

static void gpu_passes_print(const double *sum, uint64_t frames, double frame_sum, const char *what) {
	if (!frames) {
		return;
	}
	double timed = 0.0;
	printf("metal: GPU by stage, %s, mean over %llu race frames (frame %.2f ms):\n", what,
		(unsigned long long)frames, frame_sum / frames);
	for (int i = 0; i < GPU_PASSES; i++) {
		if (sum[i] > 0.0) {
			printf("metal:   %-28s %6.2f ms\n", gpu_pass_names[i], sum[i] / frames);
			timed += sum[i] / frames;
		}
	}
	printf("metal:   %-28s %6.2f ms\n", "before the first stage", frame_sum / frames - timed);
}

// From the frame's completion handler, on a Metal thread.
static void gpu_passes_collect(int set, uint32_t used, double frame_ms, int ab) {
	if (!gpu_passes_on || !(used & ((1u << GPU_PASS_SCENE) | (1u << GPU_PASS_OPEN)))) {
		return;
	}
	NSData *data = [gpu_ts_buf resolveCounterRange:NSMakeRange((NSUInteger)set * GPU_PASSES * 2, GPU_PASSES * 2)];
	if (!data) {
		return;
	}
	const MTLCounterResultTimestamp *ts = data.bytes;
	MTLTimestamp cpu1, gpu1;
	[mtl_device sampleTimestamps:&cpu1 gpuTimestamp:&gpu1];
	if (gpu1 > gpu_ts_gpu0 + 1000000 && cpu1 > gpu_ts_cpu0) {
		gpu_ts_ns_per_tick = (double)(cpu1 - gpu_ts_cpu0) / (double)(gpu1 - gpu_ts_gpu0);
	}
	// Each stage's share is the time from the END of the stage before it to
	// its own end, in the order the GPU finished them: a pass's start stamp
	// fires early, because the GPU begins the next pass's vertex work while the
	// last is still shading, so start-to-end counts waiting (first measurement:
	// the tonemap "took" as long as the scene). The first stage is timed from
	// its own start. Work of ours that is not timed - MetalFX's encode, a
	// blit - lands on the next timed stage.
	int order[GPU_PASSES];
	int n = 0;
	for (int i = 0; i < GPU_PASSES; i++) {
		if (!(used & (1u << i))) {
			continue;
		}
		uint64_t a = ts[i * 2].timestamp, b = ts[i * 2 + 1].timestamp;
		if (a == MTLCounterErrorValue || b == MTLCounterErrorValue || b <= a) {
			continue;
		}
		int k = n++;
		while (k > 0 && ts[order[k - 1] * 2 + 1].timestamp > b) {
			order[k] = order[k - 1];
			k--;
		}
		order[k] = i;
	}
	if (n == 0) {
		return;
	}
	os_unfair_lock_lock(&gpu_lock);
	uint64_t prev = ts[order[0] * 2].timestamp;
	for (int k = 0; k < n; k++) {
		uint64_t end = ts[order[k] * 2 + 1].timestamp;
		double ms = end > prev ? (double)(end - prev) * gpu_ts_ns_per_tick / 1e6 : 0.0;
		gpu_pass_sum[order[k]] += ms;
		gpu_pass_win[order[k]] += ms;
		if (ab >= 0) {
			gpu_pass_ab[ab][order[k]] += ms;
		}
		prev = end > prev ? end : prev;
	}
	gpu_pass_frames++;
	gpu_pass_win_frames++;
	if (ab >= 0) {
		gpu_pass_ab_frames[ab]++;
	}
	gpu_pass_frame_sum += frame_ms;
	gpu_pass_frame_win += frame_ms;
	os_unfair_lock_unlock(&gpu_lock);
}

// THE SOAK'S FRAME LOG (WIPEOUT_FRAME_LOG=path; PHOTOREAL.md M3's "quiet
// paced 10-minute soak, p99 <= 15.2 ms"). Every frame's GPU time and the
// wall-clock interval since the frame before, so a percentile can be taken
// over a whole session rather than a mean and a worst, and a slow frame can be
// lined up in time against what else the GPU was doing
// (test/gpu_attribution.py). Written out at exit as CSV; test/soak.py reads it.
// A row is appended at frame end, when the interval is known; the GPU time of
// the same frame arrives later on a Metal thread and is written into that row.
// cpu_ms is the CPU's own work on the frame: from the moment frame_prepare
// has a free frame in flight to the scene's commit - the game's update and all
// the encoding, without the waits on the GPU or the drawable. Above the
// interval's share of the GPU, the frame is the CPU's.
typedef struct { double t; float interval_ms; float gpu_ms; uint8_t race; uint8_t ab; float cpu_ms; } frame_log_row_t;
static double frame_cpu_t0;
// AN A/B INSIDE ONE RUN (WIPEOUT_AB_FRAMES=n). Two runs of the same binary
// drifted by 0.9 ms between rounds of one batch on 4 Oct - larger than the
// cost being measured - so the feature under test is switched off for n
// frames and on for n frames, alternately, in a single run, and the frame log
// says which ('ab' 1 = off). Both halves share one thermal state and one
// machine load. The switch lands on the CPU while up to FRAMES_IN_FLIGHT
// frames may still read the old value, so discard a few frames after each
// change. WIPEOUT_AB picks the feature: the hex tiling (default) or "air",
// the air's shadow - which, being per frame, needs no in-flight discard.
static int ab_frames;
static uint64_t ab_frame_counter;
static bool ab_off;

// What vector_this_frame will be once remaster_this_frame is known - for the
// gates decided before it (the motion blur's).
static inline bool vector_frame_wanted(void) {
	return vector_wanted && vector_supported && render_metal_cinematic() && world_light && !(ab_feature_vector && ab_off);
}
static bool ab_feature_air;     // WIPEOUT_AB=air: the air's shadow, not the hex tiling
static bool ab_feature_aa;      // WIPEOUT_AB=aa: the post antialiasing
static bool ab_feature_weather; // WIPEOUT_AB=weather: the clouds and the shimmer
static bool ab_feature_stars;   // WIPEOUT_AB=stars: the night's stars
static bool ab_feature_lamps;   // WIPEOUT_AB=headlamps: the headlamps and their beams
static bool ab_feature_lamp_shadows; // WIPEOUT_AB=lampshadows: the headlamps' shadows
static bool ab_feature_beams;   // WIPEOUT_AB=beams: the beams in the dust
static bool ab_feature_tiles;   // WIPEOUT_AB=tiles: the headlamps' tiled culling
static bool ab_feature_terrain; // WIPEOUT_AB=terrain: the terrain beyond the circuit
static bool ab_feature_mist;    // WIPEOUT_AB=mist: the morning mist
static const char *ab_feature_name; // WIPEOUT_AB as given, for features in game code (render_metal_ab_off_for)

static void gpu_passes_print_ab(void) {
	if (!gpu_pass_ab_frames[0] || !gpu_pass_ab_frames[1]) {
		return;
	}
	printf("metal: GPU by stage, A/B (%s), on %llu / off %llu frames:\n", ab_feature_name ? ab_feature_name : "hex",
		(unsigned long long)gpu_pass_ab_frames[0], (unsigned long long)gpu_pass_ab_frames[1]);
	double ton = 0.0, toff = 0.0;
	for (int i = 0; i < GPU_PASSES; i++) {
		double on = gpu_pass_ab[0][i] / gpu_pass_ab_frames[0], off = gpu_pass_ab[1][i] / gpu_pass_ab_frames[1];
		if (on > 0.0 || off > 0.0) {
			printf("metal:   %-28s on %6.2f  off %6.2f  %+6.2f ms\n", gpu_pass_names[i], on, off, on - off);
			if (i != GPU_PASS_OPEN) {
				ton += on;
				toff += off;
			}
		}
	}
	printf("metal:   %-28s on %6.2f  off %6.2f  %+6.2f ms\n", "work (less the overlap)", ton, toff, ton - toff);
}

static bool ab_feature_hex = true; // no feature named, or none the renderer owns: the hex tiling (the default)
static const char *frame_log_path;
static frame_log_row_t *frame_log;
static int frame_log_len, frame_log_cap;
static double frame_log_t0, frame_log_last;

// Encoder state, mirrored on the CPU so a setter that changes nothing costs
// nothing - the game calls these from everywhere, and GL's own setters flush
// the batch on every call whether or not anything moved.
static render_blend_mode_t blend_mode = RENDER_BLEND_NORMAL;
static bool depth_test_enabled = true;
static bool depth_write_enabled = true;
static bool cull_enabled = true;
static float depth_offset = 0;
// A CONSTANT pull toward the camera, in depth-buffer steps - for a draw laid
// exactly over a surface already drawn (the pads' glow). depth_offset is
// GL's slope factor, which the 1995 ship shadows want and which on a surface
// seen at a grazing angle is the depth of 32 pixels' worth of it: tens of
// metres of distant road, enough to pull a pad's glow through the rock in
// front of it (The author's QA, 3 Oct).
static float depth_bias_units = 0;


// ---------------------------------------------------------------------------
// projection
//
// The 2D and the CPU-side 3D matrices are the GL arm's, character for
// character, because the parity gate compares two pictures of one world.

static mat4_t render_setup_2d_projection_mat(vec2i_t size) {
	float near = -1;
	float far = 1;
	float left = 0;
	float right = size.x;
	float bottom = size.y;
	float top = 0;
	float lr = 1 / (left - right);
	float bt = 1 / (bottom - top);
	float nf = 1 / (near - far);
	return mat4(
		-2 * lr,  0,  0,  0,
		0,  -2 * bt,  0,  0,
		0,        0,  2 * nf,    0,
		(left + right) * lr, (top + bottom) * bt, (far + near) * nf, 1
	);
}

static mat4_t render_setup_3d_projection_mat(vec2i_t size) {
	float aspect = (float)size.x / (float)size.y;
	float fov = (73.75 / 180.0) * 3.14159265358 + g_camera_fov_offset;
	float f = 1.0 / tan(fov / 2);
	float nf = 1.0 / (NEAR_PLANE - FAR_PLANE);
	return mat4(
		f / aspect, 0, 0, 0,
		0, f, 0, 0,
		0, 0, (FAR_PLANE + NEAR_PLANE) * nf, -1,
		0, 0, 2 * FAR_PLANE * NEAR_PLANE * nf, 0
	);
}

// The same frustum with Metal's depth range. Only the third column differs:
// GL maps the near plane to -1 and the far to +1, Metal maps them to 0 and 1,
// and handing Metal the GL matrix silently CLIPS the entire near half of the
// frustum - which looks like the world being eaten from the camera outwards
// rather than like a depth-convention mistake.
static mat4_t render_setup_3d_projection_mat_gpu(vec2i_t size) {
	float aspect = (float)size.x / (float)size.y;
	float fov = (73.75 / 180.0) * 3.14159265358 + g_camera_fov_offset;
	float f = 1.0 / tan(fov / 2);
	if (depth_reversed && !in_hud_pass) {
		// Reversed-Z, infinite far plane: depth = near / distance, so the near
		// plane is 1, infinity is 0, and float depth's precision - densest near
		// zero - lands on the distance, where the stock mapping wastes it.
		return mat4(
			f / aspect, 0, 0, 0,
			0, f, 0, 0,
			0, 0, 0, -1,
			0, 0, NEAR_PLANE, 0
		);
	}
	float nf = 1.0 / (NEAR_PLANE - FAR_PLANE);
	return mat4(
		f / aspect, 0, 0, 0,
		0, f, 0, 0,
		0, 0, FAR_PLANE * nf, -1,
		0, 0, FAR_PLANE * NEAR_PLANE * nf, 0
	);
}


// ---------------------------------------------------------------------------
// reconstruction: the jitter, and the matrices the motion pass needs

// Halton, the standard low-discrepancy sequence for this: successive samples
// fall as far as possible from the ones before, so a short history covers the
// pixel evenly instead of clumping the way a random sequence does. Drawn from
// its own counter and NEVER from either game stream - a cosmetic draw that
// moved with the seed would put the whole simulation one draw out of step
// (CLAUDE.md: nothing may cross between the streams).
static float halton(uint32_t i, uint32_t base) {
	float f = 1.0f, r = 0.0f;
	while (i > 0) {
		f /= (float)base;
		r += f * (float)(i % base);
		i /= base;
	}
	return r;
}

// Offset the projection by a sub-pixel amount, in the pixels of the buffer
// being rendered into. Column 2 rows 0 and 1 scale with w, so the shift is a
// constant number of pixels at every depth, which is what jitter has to be.
static mat4_t mat4_jittered(mat4_t p, float px, float py, vec2i_t size) {
	p.m[8]  -= 2.0f * px / (float)size.x;
	p.m[9]  -= 2.0f * py / (float)size.y;
	return p;
}



// ---------------------------------------------------------------------------
// uniforms
//
// One 256-byte block, pushed with setVertexBytes/setFragmentBytes rather than
// living in a buffer: under 4 KB Metal copies it into the command buffer, so
// there is nothing to allocate, nothing to synchronise and nothing to ring.
// Everything render_gl.c sets as a separate glUniform is a field here, and the
// batch is flushed before any of them moves - which is exactly what the GL arm
// does, for the same reason (CLAUDE.md: state changes flush).

static void uniforms_set_projection(bool three_d) {
	uniforms_are_3d = three_d;
	memcpy(uniforms.projection, three_d ? projection_mat_3d_gpu.m : projection_mat_2d.m, sizeof(uniforms.projection));
}

static void encoder_push_uniforms(void) {
	// The buffer being drawn into, NOT the output: the motion vectors are in
	// its pixels, and during the scene pass that is the small one.
	uniforms.screen[2] = current_target.x;
	uniforms.screen[3] = current_target.y;
	// Whether this draw is a surface (game_shade: a depth-writing draw is
	// opaque under photoreal) - per draw, from the mirrored state.
	uniforms.effect[3] = depth_write_enabled ? 1.0f : 0.0f;
	// VECTOR LOOK: a line's half width in THIS buffer's pixels, from the
	// display's.
	// Never under 0.75 of the buffer's pixel (1.5 px wide): at PERFORMANCE
	// scale a display pixel is half a scene pixel, and a line thinner than
	// the scene's pixel breaks into dashes before the upscale (the author, 24 Oct:
	// "ensure vector mode AA is making a nice picture at 1080p").
	uniforms.vector[3] = fmaxf(vector_width * (float)current_target.y / (float)max(backbuffer_size.y, 1), 0.75f);
	[frame_enc setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
	[frame_enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
}


// ---------------------------------------------------------------------------
// the batch

// A recorded smoke batch (smoke_last): where its vertices lie in the ring,
// and the state the flush would have set.
typedef struct {
	NSUInteger offset;
	int tris;
	int blend;
	bool dtest, dwrite, cull;
	float bias, slope;
	__typeof__(uniforms) u;
} smoke_rec_t;
#define SMOKE_REC_MAX 48
static smoke_rec_t smoke_rec[SMOKE_REC_MAX];
static int smoke_rec_n = 0;

static bool lean_batch(void) {
	return lean_enabled && pipeline_game_hdr_lean[0] && !batch_has_hull_class
		&& uniforms.air[3] <= 0.5f && uniforms.feed[0] < 0.5f
		&& !(uniforms.effect[1] > 2.5f && uniforms.effect[1] < 3.5f)
		&& !render_metal_ab_off_for("lean");
}

void render_metal_flush(void) {
	if (tris_len == 0 || !frame_enc) {
		tris_len = 0;
		return;
	}

	NSUInteger bytes = sizeof(tris_t) * tris_len;
	if (vertex_ring_used + bytes > VERTEX_RING_BYTES) {
		// Dropping the batch is the honest failure: growing the ring mid-frame
		// would allocate on the hot path, and silently drawing the first N
		// triangles would look like a content bug. Reported once per frame.
		vertex_ring_overflowed = true;
		tris_len = 0;
		return;
	}

	uint8_t *dst = (uint8_t *)vertex_ring[vertex_ring_slot].contents + vertex_ring_used;
	memcpy(dst, tris_buffer, bytes);

	// THE SMOKE DRAWN LAST: recorded, not encoded (smoke_deferred_encode).
	if (smoke_record) {
		if (smoke_rec_n < SMOKE_REC_MAX) {
			smoke_rec_t *r = &smoke_rec[smoke_rec_n++];
			r->offset = vertex_ring_used;
			r->tris = tris_len;
			r->blend = blend_mode;
			r->dtest = depth_test_enabled;
			r->dwrite = depth_write_enabled;
			r->cull = cull_enabled;
			r->bias = depth_bias_units;
			r->slope = depth_offset;
			uniforms.screen[2] = current_target.x;
			uniforms.screen[3] = current_target.y;
			uniforms.effect[3] = depth_write_enabled ? 1.0f : 0.0f;
			r->u = uniforms;
			vertex_ring_used += bytes;
			running_stats.num_tris += tris_len;
			running_stats.num_draw_calls++;
		}
		tris_len = 0;
		return;
	}

	if (in_depth_prepass) {
		// The G-buffer wants the nearest OPAQUE surface. Anything the game
		// draws with depth writing off - the sky, the particles, the 1995 blob
		// shadows - is not a surface a shadow ray should start on, and the game
		// has already said so by turning depth writes off. So the same flag
		// that keeps them out of the depth buffer keeps them out of here.
		if (!depth_write_enabled) {
			tris_len = 0;
			return;
		}
		[frame_enc setRenderPipelineState:pipeline_gbuffer];
	}
	else {
		bool mv = motion_this_frame && !in_hud_pass;
		bool linear_target = remaster_this_frame && !in_hud_pass;
		bool st = see_through && linear_target && !mv;
		if (st && (!depth_write_enabled || blend_mode == RENDER_BLEND_LIGHTER)) {
			tris_len = 0;
			return;
		}
		[frame_enc setRenderPipelineState:
			in_smoke_half ? (lean_batch() ? pipeline_game_hdr_half_lean[blend_mode] : pipeline_game_hdr_half[blend_mode]) :
			st ? pipeline_see_through_game[blend_mode] :
			(ref_active && linear_target && !mv) ? pipeline_pt_reference[blend_mode] :
			(gi_debug == 3 && linear_target && !mv && !in_hud_pass) ? pipeline_gi_reference :
			(vector_this_frame && linear_target) ? (mv ? pipeline_game_vec_mv[blend_mode] : pipeline_game_vec[blend_mode]) :
			(linear_target && lean_batch()) ? (mv ? pipeline_game_hdr_mv_lean[blend_mode] : pipeline_game_hdr_lean[blend_mode]) :
			linear_target ? (mv ? pipeline_game_hdr_mv[blend_mode] : pipeline_game_hdr[blend_mode])
			              : (mv ? pipeline_game_mv[blend_mode]     : pipeline_game[blend_mode])];
		if (vector_this_frame && linear_target) {
			// The batch's edge masks, beside its vertices, at the same
			// triangle index - so [[primitive_id]] (0 at each draw) reads its
			// own.
			NSUInteger tri0 = vertex_ring_used / sizeof(tris_t);
			memcpy((uint32_t *)edge_ring[vertex_ring_slot].contents + tri0, edge_mask_buffer, sizeof(uint32_t) * tris_len);
			[frame_enc setFragmentBuffer:edge_ring[vertex_ring_slot] offset:tri0 * sizeof(uint32_t) atIndex:25];
		}
	}
	// The upscaled interface art: a HUD batch that reads the second atlas
	// swaps texture 0 and its sampler for the draw, and back after. Only the
	// HUD pass ever sets batch_hi (render_metal_push_tris).
	if (batch_hi != encoder_hi) {
		// Back to the pass's own sampler after a hi batch - the SCENE's texel
		// AA sampler on a photoreal scene pass (bind_game_resources), not the
		// HUD's: restored to the HUD's, the rest of the scene read the atlas
		// through it and every texel in the frame moved a few levels (MEASURED
		// on the first poster capture).
		bool texel_aa = texel_aa_enabled && remaster_this_frame && world_light && !in_hud_pass;
		[frame_enc setFragmentTexture:(batch_hi ? atlas_hi : atlas_texture) atIndex:0];
		[frame_enc setFragmentSamplerState:(batch_hi || texel_aa) ? sampler_atlas_smooth
			: (render_res == RENDER_RES_NATIVE || atlas_linear_always || movie_active()) ? sampler_linear : sampler_nearest atIndex:0];
		encoder_hi = batch_hi;
	}
	// A poster from the second atlas sits at another place in it than its
	// texels do in the first, so the material map - laid over the first -
	// says nothing about it: the batch is drawn with no material lookup (a
	// poster is a lit 1995 texel, which is what no material means).
	//
	// The zero has to be in `uniforms` when encoder_push_uniforms sends them
	// below, and is put back after the draw. It used to be sent here on its
	// own and the value restored at once - and the push below then sent the
	// restored one, so the lookup was never off (1 Nov to 6 Nov): a poster
	// whose copy happened to lie over a marked cell of the first atlas was
	// drawn as that cell's material. The author's Altima frames: the slime board in
	// patches of rock with a lamp's core blazing where its yellow passed the
	// emission mask, and DANGER! with a grey slab over "DAN".
	float material_keep = uniforms.material[3];
	float feed_keep[4];
	memcpy(feed_keep, uniforms.feed_rect, sizeof(feed_keep));
	if (batch_hi && !in_hud_pass) {
		// -1, not 0 (7 Nov): the shader reads the map for the LAMPS too,
		// whatever material.w says, so a poster's copy lying over a lamp cell
		// still emitted where its texels were bright - Altima's TENKA boards
		// "have a super bright white light in the middle top left" (the author).
		// Below -0.5 the map is not read at all for the batch.
		uniforms.material[3] = -1.0f;
		// THE FEED'S RECTANGLE FOLLOWS THE POSTER INTO THE SECOND ATLAS (7 Nov).
		// feed_shade tests the fragment's atlas uv against the poster's
		// rectangle, and a poster drawn from its upscaled copy has its uv in
		// the second atlas, where the copy is four times the size at another
		// place - so against the first atlas's rectangle the test failed, or
		// passed over whatever sliver the two happened to overlap. The author, on
		// Altima: every board "only has about 10% of the billboard acting as
		// a screen, or none". The batch is drawn against the copy's rectangle
		// and the first atlas's is put back after, as the material gate is.
		if (feed_texture >= 0 && feed_texture < (int)textures_len && texture_has_hi[feed_texture]) {
			uniforms.feed_rect[0] = textures_hi[feed_texture].offset.x;
			uniforms.feed_rect[1] = textures_hi[feed_texture].offset.y;
			uniforms.feed_rect[2] = textures_hi[feed_texture].size.x;
			uniforms.feed_rect[3] = textures_hi[feed_texture].size.y;
		}
	}
	[frame_enc setDepthStencilState:(depth_reversed && !in_hud_pass ? (depth_preloaded && !in_depth_prepass ? depth_state_rev_eq : depth_state_rev) : depth_state)
		[(depth_test_enabled ? 2 : 0) | (depth_write_enabled ? 1 : 0)]];
	[frame_enc setCullMode:cull_enabled ? MTLCullModeBack : MTLCullModeNone];
	// GL's glPolygonOffset(offset, 1.0). The 1.0 is in depth-buffer least
	// significant bits - about 6e-8 on the 24-bit buffer GL asks for - which is
	// nothing beside a slope factor of 32, so it is dropped rather than
	// mistranslated into Metal's normalised units.
	// Under reversed-Z "further" is a SMALLER depth, so the offset turns round.
	bool rev = depth_reversed && !in_hud_pass;
	[frame_enc setDepthBias:(rev ? depth_bias_units : -depth_bias_units)
	             slopeScale:(rev ? -depth_offset : depth_offset) clamp:0];
	[frame_enc setVertexBuffer:vertex_ring[vertex_ring_slot] offset:vertex_ring_used atIndex:0];
	encoder_push_uniforms();
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:tris_len * 3];
	uniforms.material[3] = material_keep;
	memcpy(uniforms.feed_rect, feed_keep, sizeof(feed_keep));

	vertex_ring_used += bytes;
	running_stats.num_tris += tris_len;
	running_stats.num_draw_calls++;
	tris_len = 0;
}


// TERRAIN BEYOND THE CIRCUIT (ARRIDOS_POLISH 10). One static buffer, uploaded
// once a race (scene_build_terrain) with its texture's atlas offset applied,
// and drawn with exactly the state render_metal_flush would give it - the
// G-buffer pipeline in the prepass, the scene's own otherwise - plus the
// TERRAIN bit (16) in fade.w, which swaps the far fade for the air extrapolated
// past the aerial table's reach (game_shade). Photoreal frames only.
static id<MTLBuffer> terrain_buf;
static int terrain_tris = 0;
// THE TERRAIN AS A HEIGHTMAP, for the reflection trace (17 Oct). The terrain
// is in no acceleration structure, so a reflected ray that escaped the circuit
// used to show open sky where the hills stand - the horizon band of a wet road
// or of the river. Its triangles are rasterised here once a race into a
// 1024-square map over TERRAIN_HM_HALF either side of its centre: the surface's
// height in METRES (Y-down; float16 holds metres where units would overflow)
// and its linear albedo, which reflect_trace_fs marches when a ray escapes.
#define TERRAIN_HM_SIZE 1024
#define TERRAIN_HM_HALF (4000.0f * 140.0f)
#define TERRAIN_HM_EMPTY 60000.0f   // metres, under everything: a cell with no terrain is never hit
static id<MTLTexture> terrain_hm;
static float terrain_hm_x0 = 0.0f, terrain_hm_z0 = 0.0f;
static bool terrain_enabled = true;   // WIPEOUT_TERRAIN=0, the control
// In the shadow prepass where the terrain is a VALLEY FLOOR beside the track
// (render_metal_set_terrain_prepass): there it lies under bridges and
// causeways, and a floor that receives no shadow reads as lit through them.
static bool terrain_prepass = false;

void render_metal_set_terrain_prepass(bool on) {
	const char *e = getenv("WIPEOUT_TERRAIN_PREPASS");
	terrain_prepass = on && !(e && atoi(e) == 0);
}

// The terrain's early-depth pipeline (game_terrain_fs); WIPEOUT_TERRAIN_EARLY=0
// is the control.
static bool terrain_early_depth(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_TERRAIN_EARLY");
		v = !(e && atoi(e) == 0);
	}
	return v != 0;
}

// Whether the terrain reads the GI volume inside its box (fade.w bit 64).
// WIPEOUT_TERRAIN_GI=0 is the control.
static bool terrain_gi(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_TERRAIN_GI");
		v = !(e && atoi(e) == 0);
	}
	return v != 0;
}

// SURFACE materials keep the 1995 vertex hue (fade.w bit 32) where the pack
// says so (content_pack_t.surface_hue). WIPEOUT_SURFACE_HUE=0 is the control.
static bool surface_hue = false;

void render_metal_set_surface_hue(bool on) {
	const char *e = getenv("WIPEOUT_SURFACE_HUE");
	surface_hue = on && !(e && atoi(e) == 0);
}

// THE BAKED LIGHT (render.h). WIPEOUT_BAKED_LIGHT overrides the pack's.
static float baked_light = 0.0f;

static float baked_keep = 0.0f;

void render_metal_set_baked_light(float k, float keep) {
	baked_keep = getenv("WIPEOUT_BAKED_KEEP") ? (float)atof(getenv("WIPEOUT_BAKED_KEEP")) : keep;
	const char *e = getenv("WIPEOUT_BAKED_LIGHT");
	baked_light = e ? (float)atof(e) : k;
}

// The heightmap (TERRAIN_HM_*): every cell the highest terrain over its centre
// (Y-down, so the least y), the albedo of the triangle that put it there - its
// material's mean or its texture's, under 0.6 of its vertex colour's hue, as
// the terrain is drawn (surface_hue).
static float srgb_to_linear_f(float c);
static void terrain_build_heightmap(const tris_t *tris, int count, const uint16_t *tex_list) {
	terrain_hm = nil;
	if (!tris || count <= 0 || !mtl_device) {
		return;
	}
	double t0 = platform_now();
	// The centre: the terrain is a polar grid round the circuit, so the mean
	// of its vertices is the circuit's middle.
	double cx = 0.0, cz = 0.0;
	for (int i = 0; i < count; i++) {
		for (int k = 0; k < 3; k++) {
			cx += tris[i].vertices[k].pos.x;
			cz += tris[i].vertices[k].pos.z;
		}
	}
	cx /= count * 3.0;
	cz /= count * 3.0;
	const int N = TERRAIN_HM_SIZE;
	float cell = 2.0f * TERRAIN_HM_HALF / N;
	terrain_hm_x0 = (float)cx - TERRAIN_HM_HALF;
	terrain_hm_z0 = (float)cz - TERRAIN_HM_HALF;
	float *h = malloc(sizeof(float) * N * N);
	float *col = malloc(sizeof(float) * 3 * N * N);
	for (int i = 0; i < N * N; i++) {
		h[i] = 1e30f;
		col[i * 3] = col[i * 3 + 1] = col[i * 3 + 2] = 0.2f;
	}
	bool mats = materials_bound && materials_enabled;
	int filled = 0;
	for (int i = 0; i < count; i++) {
		const vertex_t *v = tris[i].vertices;
		float fx[3], fz[3];
		for (int k = 0; k < 3; k++) {
			fx[k] = (v[k].pos.x - terrain_hm_x0) / cell - 0.5f;
			fz[k] = (v[k].pos.z - terrain_hm_z0) / cell - 0.5f;
		}
		int x0 = max(0, (int)floorf(min(fx[0], min(fx[1], fx[2])))), x1 = min(N - 1, (int)ceilf(max(fx[0], max(fx[1], fx[2]))));
		int z0 = max(0, (int)floorf(min(fz[0], min(fz[1], fz[2])))), z1 = min(N - 1, (int)ceilf(max(fz[0], max(fz[1], fz[2]))));
		if (x0 > x1 || z0 > z1) {
			continue;
		}
		// Its albedo.
		uint16_t t = tex_list[i];
		float base[3] = { 0.2f, 0.2f, 0.2f };
		if (t < textures_len) {
			int m = mats ? texture_material[t] : 0;
			for (int k = 0; k < 3; k++) {
				base[k] = m > 0 ? material_mean[m - 1][k] : texture_stats[t].lin[k];
			}
		}
		float b[3] = {
			srgb_to_linear_f(min(1.0f, v[0].color.r / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, v[0].color.g / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, v[0].color.b / 255.0f * 2.0f)),
		};
		float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
		float alb[3];
		for (int k = 0; k < 3; k++) {
			float tint = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
			alb[k] = clamp(base[k] * (0.4f + 0.6f * tint), 0.0f, 0.9f);
		}
		// Each cell centre inside it, its height there by the barycentrics.
		float d = (fz[1] - fz[2]) * (fx[0] - fx[2]) + (fx[2] - fx[1]) * (fz[0] - fz[2]);
		if (fabsf(d) < 1e-9f) {
			continue;
		}
		for (int z = z0; z <= z1; z++) {
			for (int x = x0; x <= x1; x++) {
				float l0 = ((fz[1] - fz[2]) * (x - fx[2]) + (fx[2] - fx[1]) * (z - fz[2])) / d;
				float l1 = ((fz[2] - fz[0]) * (x - fx[2]) + (fx[0] - fx[2]) * (z - fz[2])) / d;
				float l2 = 1.0f - l0 - l1;
				if (l0 < -1e-4f || l1 < -1e-4f || l2 < -1e-4f) {
					continue;
				}
				float y = l0 * v[0].pos.y + l1 * v[1].pos.y + l2 * v[2].pos.y;
				int c = z * N + x;
				if (y < h[c]) {
					filled += h[c] > 1e29f;
					h[c] = y;
					col[c * 3] = alb[0];
					col[c * 3 + 1] = alb[1];
					col[c * 3 + 2] = alb[2];
				}
			}
		}
	}
	__fp16 *px = malloc(sizeof(__fp16) * 4 * N * N);
	for (int i = 0; i < N * N; i++) {
		px[i * 4 + 0] = (__fp16)col[i * 3];
		px[i * 4 + 1] = (__fp16)col[i * 3 + 1];
		px[i * 4 + 2] = (__fp16)col[i * 3 + 2];
		px[i * 4 + 3] = (__fp16)(h[i] > 1e29f ? TERRAIN_HM_EMPTY : h[i] / 140.0f);
	}
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
	                                                                              width:N height:N mipmapped:NO];
	td.usage = MTLTextureUsageShaderRead;
	terrain_hm = [mtl_device newTextureWithDescriptor:td];
	terrain_hm.label = @"terrain heightmap";
	[terrain_hm replaceRegion:MTLRegionMake2D(0, 0, N, N) mipmapLevel:0 withBytes:px bytesPerRow:sizeof(__fp16) * 4 * N];
	free(px);
	free(col);
	free(h);
	printf("terrain: heightmap %d cells of %.1f m, %.0f%% covered, for the reflections, %.0f ms\n",
		N, cell / 140.0f, 100.0f * filled / (N * N), (platform_now() - t0) * 1000.0);
}

static void terrain_into_world(const tris_t *tris, int count, const uint16_t *tex_list);
static id<MTLAccelerationStructure> accel_build(id<MTLBuffer> verts, int tri_count);

void render_metal_set_terrain(const tris_t *tris, int count, const uint16_t *tex_list) {
	terrain_buf = nil;
	terrain_tris = 0;
	terrain_hm = nil;
	if (!tris || count <= 0 || !tex_list) {
		return;
	}
	terrain_buf = [mtl_device newBufferWithLength:sizeof(tris_t) * count options:MTLResourceStorageModeShared];
	tris_t *dst = (tris_t *)terrain_buf.contents;
	for (int i = 0; i < count; i++) {
		error_if(tex_list[i] >= textures_len, "Invalid terrain texture %d", tex_list[i]);
		render_texture_t *t = &textures[tex_list[i]];
		dst[i] = tris[i];
		for (int k = 0; k < 3; k++) {
			dst[i].vertices[k].uv.x += t->offset.x;
			dst[i].vertices[k].uv.y += t->offset.y;
		}
	}
	terrain_buf.label = @"terrain";
	terrain_tris = count;
	// VECTOR LOOK: the terrain's quad diagonals, by the same consecutive-pair
	// rule the push path uses, once.
	terrain_edge_buf = [mtl_device newBufferWithLength:sizeof(uint32_t) * count options:MTLResourceStorageModeShared];
	terrain_edge_buf.label = @"terrain edge masks";
	{
		uint32_t *m = (uint32_t *)terrain_edge_buf.contents;
		memset(m, 0, sizeof(uint32_t) * count);
		for (int i = 1; i < count; i++) {
			int shared_cur = 0, shared_prev = 0, n = 0;
			for (int a = 0; a < 3; a++) {
				for (int b = 0; b < 3; b++) {
					if ((shared_prev & (1 << b)) == 0
					    && tris[i].vertices[a].pos.x == tris[i - 1].vertices[b].pos.x
					    && tris[i].vertices[a].pos.y == tris[i - 1].vertices[b].pos.y
					    && tris[i].vertices[a].pos.z == tris[i - 1].vertices[b].pos.z) {
						shared_cur |= 1 << a;
						shared_prev |= 1 << b;
						n++;
						break;
					}
				}
			}
			if (n == 2) {
				m[i] |= (uint32_t)(7 & ~shared_cur);
				m[i - 1] |= (uint32_t)(7 & ~shared_prev);
			}
		}
	}
	terrain_build_heightmap(tris, count, tex_list);
	terrain_into_world(tris, count, tex_list);
}

// THE HILLS CAST SHADOWS (22 Oct; the author: "terrain shadows"). The terrain was in
// no acceleration structure, so at a low sun a 200 m mountain shaded nothing.
// Rather than a second instance - every shader that reads a hit's instance
// id takes 0 for the world and anything else for a placed ship or pump, and
// the pads' dimming, the AO's ship skip and the mirror's lit hull all key on
// it - the terrain's DRAWN triangles are appended to the WORLD's own
// structure after the bake has handed it over, and the per-triangle surface
// tables (texture, mean colour, no road, the atlas uv, no cut-out, not
// moving) grow with them. So the sun's shadow, the AO, the air's shadow, the
// lamps' shadows, the GI bake's bounce and the mirror all see the hills as
// world, with nothing told apart. The GI volume keeps the soup's bounds (the
// terrain reads none). WIPEOUT_TERRAIN_RAYS=0 leaves it out.
static void terrain_into_world(const tris_t *tris, int count, const uint16_t *tex_list) {
	static int wanted = -1;
	if (wanted < 0) {
		const char *e = getenv("WIPEOUT_TERRAIN_RAYS");
		wanted = !(e && atoi(e) == 0);
	}
	if (!wanted || !device_supports_rt || !world_accel_verts || world_accel_tris <= 0 || count <= 0
	    || !world_surface_tex || world_surface_len != world_accel_tris) {
		return;
	}
	@autoreleasepool {
		double t0 = platform_now();
		int soup = world_accel_tris;
		int total = soup + count;
		// The positions: the soup's as they are, then the terrain's.
		id<MTLBuffer> verts = [mtl_device newBufferWithLength:sizeof(vec3_t) * (NSUInteger)total * 3
		                                              options:MTLResourceStorageModeShared];
		verts.label = @"world triangles (with terrain)";
		memcpy(verts.contents, world_accel_verts.contents, sizeof(vec3_t) * (size_t)soup * 3);
		vec3_t *v = (vec3_t *)verts.contents + (size_t)soup * 3;
		for (int i = 0; i < count; i++) {
			for (int k = 0; k < 3; k++) {
				v[i * 3 + k] = tris[i].vertices[k].pos;
			}
		}
		// The surface tables.
		world_surface_tex = realloc(world_surface_tex, sizeof(uint16_t) * (size_t)total);
		world_surface_col = realloc(world_surface_col, sizeof(rgba_t) * (size_t)total);
		world_surface_road = realloc(world_surface_road, (size_t)total);
		float *uvf = calloc((size_t)total * 6, sizeof(float));
		uint8_t *cut = calloc((size_t)total, 1);
		if (world_uv_buf) {
			memcpy(uvf, world_uv_buf.contents, sizeof(float) * 6 * (size_t)soup);
		}
		if (world_cut_buf) {
			memcpy(cut, world_cut_buf.contents, (size_t)soup);
		}
		for (int i = 0; i < count; i++) {
			const tris_t *t = &tris[i];
			int r = 0, g = 0, b = 0;
			for (int k = 0; k < 3; k++) {
				r += t->vertices[k].color.r;
				g += t->vertices[k].color.g;
				b += t->vertices[k].color.b;
			}
			world_surface_tex[soup + i] = tex_list[i];
			world_surface_col[soup + i] = rgba((uint8_t)(r / 3), (uint8_t)(g / 3), (uint8_t)(b / 3), 255);
			world_surface_road[soup + i] = 0;
			render_texture_t *rt = &textures[tex_list[i]];
			for (int k = 0; k < 3; k++) {
				uvf[(soup + i) * 6 + k * 2 + 0] = t->vertices[k].uv.x + rt->offset.x;
				uvf[(soup + i) * 6 + k * 2 + 1] = t->vertices[k].uv.y + rt->offset.y;
			}
		}
		world_uv_buf = [mtl_device newBufferWithBytes:uvf length:sizeof(float) * 6 * (NSUInteger)total options:MTLResourceStorageModeShared];
		world_uv_buf.label = @"world uv";
		world_cut_buf = [mtl_device newBufferWithBytes:cut length:(NSUInteger)total options:MTLResourceStorageModeShared];
		world_cut_buf.label = @"world cut-outs";
		free(uvf);
		free(cut);
		if (world_moving) {
			id<MTLBuffer> mv = [mtl_device newBufferWithLength:(NSUInteger)total options:MTLResourceStorageModeShared];
			memset(mv.contents, 0, (size_t)total);
			memcpy(mv.contents, world_moving.contents, (size_t)soup);
			world_moving = mv;
		}
		world_surface_len = total;
		world_accel_verts = verts;
		world_accel = accel_build(world_accel_verts, total);
		world_accel.label = @"world (with terrain)";
		world_accel_tris = total;
		gi_tri_albedo_dirty = true;
		gi_dirty = true;
		tlas_ready = false;
		printf("metal: terrain into the world acceleration structure: %d + %d tris in %.0f ms\n",
			soup, count, (platform_now() - t0) * 1000.0);
	}
}

// Whether RAINBOW++'s ripple moves the terrain this frame: then it stays out
// of the prepass, whose depth is reused (a hill moved in the scene pass but not
// the prepass would leave holes). Under every other palette the vector look
// keeps the terrain in the prepass as before the arc - the soft sprites and the
// exhaust heat read it there.
static bool terrain_ripples_now(void) {
	return vector_this_frame && vector_plus_k() > 0.0f && rpp_ripple > 0.0f && !render_metal_ab_off_for("ripple");
}

void render_metal_draw_terrain(void) {
	// NOT in the shadow prepass: kilometres out, the shadow, occlusion and air
	// rays a G-buffer entry buys cannot hit anything worth knowing, and they
	// were most of the terrain's cost (+5.4 ms at noon with them, on a busy
	// machine). A pixel the G-buffer leaves empty reads as lit and open.
	if (!terrain_enabled || (ab_feature_terrain && ab_off) || !terrain_buf || terrain_tris == 0 || !frame_enc || !remaster_this_frame || !world_light
	    || !content_pack || in_hud_pass || (in_depth_prepass && (!terrain_prepass || terrain_ripples_now())) || !depth_write_enabled) {
		return;
	}
	render_metal_flush();
	if (in_depth_prepass) {
		[frame_enc setRenderPipelineState:pipeline_gbuffer];
	}
	else {
		bool mv = motion_this_frame;
		bool terrain_lean = lean_enabled && pipeline_terrain_hdr_lean && uniforms.air[3] <= 0.5f && uniforms.feed[0] < 0.5f
			&& !(uniforms.effect[1] > 2.5f && uniforms.effect[1] < 3.5f) && !render_metal_ab_off_for("lean");
		bool st = see_through && !mv;
		[frame_enc setRenderPipelineState:
			st ? pipeline_see_through_game[blend_mode] :
			(ref_active && !mv) ? pipeline_pt_reference[blend_mode] :
			(gi_debug == 3 && !mv) ? pipeline_gi_reference :
			(vector_this_frame && terrain_early_depth() && blend_mode == RENDER_BLEND_NORMAL) ? (mv ? pipeline_terrain_vec_mv : pipeline_terrain_vec) :
			vector_this_frame ? (mv ? pipeline_game_vec_mv[blend_mode] : pipeline_game_vec[blend_mode]) :
			(terrain_early_depth() && blend_mode == RENDER_BLEND_NORMAL && terrain_lean) ? (mv ? pipeline_terrain_hdr_mv_lean : pipeline_terrain_hdr_lean) :
			(terrain_early_depth() && blend_mode == RENDER_BLEND_NORMAL) ? (mv ? pipeline_terrain_hdr_mv : pipeline_terrain_hdr) :
			terrain_lean ? (mv ? pipeline_game_hdr_mv_lean[blend_mode] : pipeline_game_hdr_lean[blend_mode]) :
			(mv ? pipeline_game_hdr_mv[blend_mode] : pipeline_game_hdr[blend_mode])];
		if (vector_this_frame && terrain_edge_buf) {
			[frame_enc setFragmentBuffer:terrain_edge_buf offset:0 atIndex:25];
		}
		// RAINBOW++'s TERRAIN RIPPLE (Stage 4): the vector terrain's own vertex
		// function heaves the hills with the bass - drawn only; nothing the game
		// reads moves. x the lift in world units, y the wave's phase, z its
		// wavelength, w the distance it starts at. (Out of the vector prepass
		// above, so the moved surface and the prepass depth cannot disagree.)
		if (vector_this_frame) {
			float pk = vector_plus_k();
			float rp[4] = {
				render_metal_ab_off_for("ripple") ? 0.0f : pk * rpp_ripple * (0.35f + 0.65f * rpp_bass) * 18.0f * 140.0f,
				(float)weather_time * 1.6f + vibe_flow * 6.0f,
				260.0f * 140.0f,
				350.0f * 140.0f,
			};
			[frame_enc setVertexBytes:rp length:sizeof(rp) atIndex:2];
		}
	}
	[frame_enc setDepthStencilState:(depth_reversed ? (depth_preloaded && !in_depth_prepass ? depth_state_rev_eq : depth_state_rev) : depth_state)
		[(depth_test_enabled ? 2 : 0) | (depth_write_enabled ? 1 : 0)]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setDepthBias:0 slopeScale:0 clamp:0];
	[frame_enc setVertexBuffer:terrain_buf offset:0 atIndex:0];
	float fw = uniforms.fade[3];
	uniforms.fade[3] = (float)((int)fw | 16 | (terrain_gi() ? 64 : 0));
	encoder_push_uniforms();
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:terrain_tris * 3];
	uniforms.fade[3] = fw;
	encoder_push_uniforms();
	running_stats.num_tris += terrain_tris;
	running_stats.num_draw_calls++;
}


// ---------------------------------------------------------------------------
// buffers

static id<MTLTexture> make_target(MTLPixelFormat fmt, vec2i_t size, MTLTextureUsage usage, NSString *label) {
	MTLTextureDescriptor *d = [MTLTextureDescriptor
		texture2DDescriptorWithPixelFormat:fmt width:size.x height:size.y mipmapped:NO];
	d.usage = usage;
	d.storageMode = MTLStorageModePrivate;
	id<MTLTexture> t = [mtl_device newTextureWithDescriptor:d];
	t.label = label;
	return t;
}

// Build the scalers for exactly this pair of sizes. Called from
// render_metal_set_resolution, which in an ordinary session runs at boot and on
// a window resize and at no other time - PHOTOREAL.md M2 requires that scalers
// and pipelines are never minted mid-race, because creating one re-seeds libc
// rand() (measured 4 of 4 in M1) and costs a visible stall.
// WIPEOUT_MFX_CREATE_AT exists to break that rule ON PURPOSE and prove the
// damage is confined to a stall.
// The scalers, cached by the scene's size (dynamic resolution steps between
// sizes, and minting a scaler is most of a switch's 130-150 ms). Cleared
// whenever the output changes (render_metal_create_backbuffer).
typedef struct {
	vec2i_t in, out;
	MTLPixelFormat fmt;
	id<MTLFXTemporalScaler> temporal, temporal_hdr;
	id<MTLFXSpatialScaler> spatial, spatial_hdr;
} scaler_set_t;
#define SCALER_CACHE_MAX 8
static scaler_set_t scaler_cache[SCALER_CACHE_MAX];
static int scaler_cache_len = 0;
static void render_metal_create_scalers_now(void);

static void render_metal_create_scalers(void) {
	for (int i = 0; i < scaler_cache_len; i++) {
		scaler_set_t *c = &scaler_cache[i];
		// A pre-warmed step has spatial scalers only; it serves unless the
		// temporal scaler is the one wanted (dyn_update then puts the step
		// back to the ceiling, which has both).
		if (c->in.x == scene_size.x && c->in.y == scene_size.y && c->out.x == backbuffer_size.x
		    && c->out.y == backbuffer_size.y && c->fmt == bb_format() && c->spatial_hdr
		    && (c->temporal || dyn_prewarming || recon_wanted != RENDER_RECON_TEMPORAL)) {
			temporal_scaler = c->temporal;
			temporal_scaler_hdr = c->temporal_hdr;
			spatial_scaler = c->spatial;
			spatial_scaler_hdr = c->spatial_hdr;
			return;
		}
	}
	render_metal_create_scalers_now();
	if (scene_size.x <= 0 || backbuffer_size.x <= 0) {
		return;
	}
	scaler_set_t *c = &scaler_cache[scaler_cache_len < SCALER_CACHE_MAX ? scaler_cache_len++ : SCALER_CACHE_MAX - 1];
	c->in = scene_size;
	c->out = backbuffer_size;
	c->fmt = bb_format();
	c->temporal = temporal_scaler;
	c->temporal_hdr = temporal_scaler_hdr;
	c->spatial = spatial_scaler;
	c->spatial_hdr = spatial_scaler_hdr;
}

// The scalers for every dynamic step, made now so a switch never mints one.
static void dyn_prewarm(void) {
	if (dyn_target_fps <= 0 || recon_scale_override > 0.0f || !mtl_device || backbuffer_size.x <= 0) {
		return;
	}
	vec2i_t keep = scene_size;
	int step = dyn_step;
	dyn_prewarming = true;
	double t0 = platform_now();
	for (int i = 0; i < DYN_STEPS; i++) {
		if (i == step) {
			continue;
		}
		if (i < dyn_top() || (i > 0 && dyn_frac_of(i) == dyn_frac_of(i - 1) && i <= DYN_BASE)) {
			continue;
		}
		float frac = dyn_frac_of(i);
		scene_size = vec2i(max(1, (int)(backbuffer_size.x * frac + 0.5f)), max(1, (int)(backbuffer_size.y * frac + 0.5f)));
		render_metal_create_scalers();
	}
	dyn_prewarming = false;
	scene_size = keep;
	render_metal_create_scalers();
	printf("metal: dynamic resolution: scalers for %d steps under %dx%d made in %.0f ms (target %d fps)\n",
		DYN_STEPS, backbuffer_size.x, backbuffer_size.y, (platform_now() - t0) * 1000.0, dyn_target_fps);
}

static void render_metal_create_scalers_now(void) {
	temporal_scaler = nil;
	spatial_scaler = nil;
	temporal_scaler_hdr = nil;
	spatial_scaler_hdr = nil;
	if (scene_size.x <= 0 || backbuffer_size.x <= 0) {
		return;
	}

	if ([MTLFXTemporalScalerDescriptor supportsDevice:mtl_device] && !dyn_prewarming) {
		MTLFXTemporalScalerDescriptor *td = [MTLFXTemporalScalerDescriptor new];
		td.inputWidth = scene_size.x;
		td.inputHeight = scene_size.y;
		td.outputWidth = backbuffer_size.x;
		td.outputHeight = backbuffer_size.y;
		td.colorTextureFormat = bb_format();
		td.depthTextureFormat = MTLPixelFormatDepth32Float;
		td.motionTextureFormat = MTLPixelFormatRGBA16Float;
		td.outputTextureFormat = bb_format();
		// autoExposure off: this scaler is handed the finished, display-encoded
		// frame, so an exposure estimate has nothing to estimate.
		// inputContentProperties off: the scalers are re-minted on any size
		// change, so dynamic resolution would be machinery for a case that
		// cannot arise yet. Synchronous initialisation on: one deterministic
		// cost at boot beats a background compile landing mid-lap.
		td.autoExposureEnabled = NO;
		td.inputContentPropertiesEnabled = NO;
		td.requiresSynchronousInitialization = YES;
		// Declared on every mint, because the descriptor is immutable and the
		// caller decides per FRAME whether to hand over a mask or nil - and nil
		// is the documented way to not use one.
		if (@available(macOS 14.4, *)) {
			td.reactiveMaskTextureEnabled = YES;
			td.reactiveMaskTextureFormat = MTLPixelFormatR8Unorm;
		}
		temporal_scaler = [td newTemporalScalerWithDevice:mtl_device];
	}

	// The same pair again for REMASTER's float buffers. Same settings; only the
	// formats differ.
	if ([MTLFXTemporalScalerDescriptor supportsDevice:mtl_device] && !dyn_prewarming) {
		MTLFXTemporalScalerDescriptor *td = [MTLFXTemporalScalerDescriptor new];
		td.inputWidth = scene_size.x;
		td.inputHeight = scene_size.y;
		td.outputWidth = backbuffer_size.x;
		td.outputHeight = backbuffer_size.y;
		td.colorTextureFormat = MTLPixelFormatRGBA16Float;
		td.depthTextureFormat = MTLPixelFormatDepth32Float;
		td.motionTextureFormat = MTLPixelFormatRGBA16Float;
		td.outputTextureFormat = MTLPixelFormatRGBA16Float;
		// autoExposure ON, unlike the 8-bit scaler. THIS is the difference the
		// placement was for: handed linear pre-tonemap light, the scaler has
		// something real to estimate, where a display-encoded frame gives an
		// exposure estimate nothing to work with.
		td.autoExposureEnabled = YES;
		td.inputContentPropertiesEnabled = NO;
		td.requiresSynchronousInitialization = YES;
		if (@available(macOS 14.4, *)) {
			td.reactiveMaskTextureEnabled = YES;
			td.reactiveMaskTextureFormat = MTLPixelFormatR8Unorm;
		}
		temporal_scaler_hdr = [td newTemporalScalerWithDevice:mtl_device];
	}

	if ([MTLFXSpatialScalerDescriptor supportsDevice:mtl_device]) {
		MTLFXSpatialScalerDescriptor *sd = [MTLFXSpatialScalerDescriptor new];
		sd.inputWidth = scene_size.x;
		sd.inputHeight = scene_size.y;
		sd.outputWidth = backbuffer_size.x;
		sd.outputHeight = backbuffer_size.y;
		sd.colorTextureFormat = MTLPixelFormatRGBA16Float;
		sd.outputTextureFormat = MTLPixelFormatRGBA16Float;
		// LINEAR, not Perceptual: this one is handed light, not a picture.
		sd.colorProcessingMode = MTLFXSpatialScalerColorProcessingModeLinear;
		spatial_scaler_hdr = [sd newSpatialScalerWithDevice:mtl_device];
	}

	if ([MTLFXSpatialScalerDescriptor supportsDevice:mtl_device]) {
		MTLFXSpatialScalerDescriptor *sd = [MTLFXSpatialScalerDescriptor new];
		sd.inputWidth = scene_size.x;
		sd.inputHeight = scene_size.y;
		sd.outputWidth = backbuffer_size.x;
		sd.outputHeight = backbuffer_size.y;
		sd.colorTextureFormat = bb_format();
		sd.outputTextureFormat = bb_format();
		// Perceptual, because what it is handed is display-encoded.
		sd.colorProcessingMode = MTLFXSpatialScalerColorProcessingModePerceptual;
		spatial_scaler = [sd newSpatialScalerWithDevice:mtl_device];
	}

	printf("metal: scalers %dx%d -> %dx%d, temporal %s, spatial %s; hdr temporal %s, hdr spatial %s\n",
		scene_size.x, scene_size.y, backbuffer_size.x, backbuffer_size.y,
		temporal_scaler ? "ready" : "REFUSED", spatial_scaler ? "ready" : "REFUSED",
		temporal_scaler_hdr ? "ready" : "REFUSED", spatial_scaler_hdr ? "ready" : "REFUSED");
	recon_history_reset = true;
}

// Every target sized by the SCENE (the reconstruction size): remade on a
// resolution change and at every dynamic-resolution step.
static void make_scene_targets(void) {
	float frac = recon_scale_override > 0.0f ? recon_scale_override : scene_frac();
	// THE VECTOR LOOK DRAWS AT THE OUTPUT'S SIZE (the author, 24 Oct: "ensure vector
	// mode AA is making a nice picture at 1080p"): MEASURED at 1470x890, the
	// spatial upscale of a 735x445 scene wove every thin line into a braid,
	// and the native scene drew it clean. The look has no materials, lamps,
	// mist or air to pay for, so it can afford its pixels.
	if (vector_on() && recon_scale_override <= 0.0f) {
		frac = 1.0f;
	}
	if (dyn_target_fps > 0 && recon_scale_override <= 0.0f && !vector_on()) {
		frac = dyn_frac_of(dyn_step);
	}
	scene_size = vec2i(
		max(1, (int)(backbuffer_size.x * frac + 0.5f)),
		max(1, (int)(backbuffer_size.y * frac + 0.5f)));
	scene_color = make_target(bb_format(), scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene colour");
	// The depth is READ by the motion pass and by the scaler, so unlike the
	// full-resolution one it cannot be store-DontCare.
	scene_depth = make_target(MTLPixelFormatDepth32Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene depth");
	scene_motion = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene motion");
	// R8: MetalFX reads the reactive value from the first channel of whatever
	// format it is told, so one byte a pixel is the whole cost.
	scene_reactive = make_target(MTLPixelFormatR8Unorm, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene reactive");

	// The shadow prepass's three buffers, all at the internal resolution the
	// scene is drawn at - the filter works in pixels, so it has to be the same
	// grid the shading will sample it on.
	//
	// RGBA32Float for the G-buffer and not a smaller format: xyz is a world
	// position on a track 64,000 units across, and half-float's ulp up there is
	// about 32 units - larger than the bias the ray is lifted by.
	scene_gbuffer = make_target(MTLPixelFormatRGBA32Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow gbuffer");
	spot_tiles_tex = make_target(MTLPixelFormatR32Uint,
		(vec2i_t){ (scene_size.x + 15) / 16, (scene_size.y + 15) / 16 },
		MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead, @"spot tiles");
	scene_shadow = make_target(MTLPixelFormatRG16Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow raw");
	// R the sun's visibility, G the ambient occlusion, B the share of the view
	// ray the sun reaches (shadow_filter_fs).
	scene_shadow_filtered = make_target(MTLPixelFormatRGBA8Unorm, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow filtered");
	{
		vec2i_t hs = vec2i((scene_size.x + 1) / 2, (scene_size.y + 1) / 2);
		scene_shadow_h = make_target(MTLPixelFormatRG16Float, hs,
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow raw (half)");
		scene_shadow_filtered_h = make_target(MTLPixelFormatRGBA8Unorm, hs,
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow filtered (half)");
	}
	// The occlusion is traced at half resolution: it is low frequency, and the
	// filter brings it back up along the surface.
	// The reflection trace at half the scene's size (16 Oct; WIPEOUT_REFLECT_DIV,
	// 1 for every pixel): the wet road reads it along a streak, the hulls as a
	// bilinear of the texels that hit, and a quarter of the rays measured
	// ~0.3 ms less at Altima's night.
	scene_refl = make_target(MTLPixelFormatRGBA16Float,
		vec2i(max(1, (scene_size.x + refl_div - 1) / refl_div), max(1, (scene_size.y + refl_div - 1) / refl_div)),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"reflections");
	scene_ao_raw = make_target(MTLPixelFormatR16Float,
		(vec2i_t){ (scene_size.x + 1) / 2, (scene_size.y + 1) / 2 },
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"ambient occlusion raw");
	// The air's sun visibility, traced at the same half resolution.
	scene_air_raw = make_target(MTLPixelFormatR16Float,
		(vec2i_t){ (scene_size.x + 1) / 2, (scene_size.y + 1) / 2 },
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"air shadow raw");

	// REMASTER's linear buffers. Allocated always, for the same reason the
	// reconstruction buffers are: the mode changes on a key press between
	// frames and allocating then would stall the frame it changed on.
	scene_hdr = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene hdr");
	// The motion blur's own set at the scene's size, for a SPATIAL frame,
	// where it runs before the upscale (mblur_encode).
	mblur_tile_s = max(4, (int)roundf((float)scene_size.y / 45.0f));
	vec2i_t mblur_tsz_s = vec2i((scene_size.x + mblur_tile_s - 1) / mblur_tile_s, (scene_size.y + mblur_tile_s - 1) / mblur_tile_s);
	mblur_tiles_s = make_target(MTLPixelFormatRG16Float, mblur_tsz_s,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur tiles (scene)");
	mblur_neighbours_s = make_target(MTLPixelFormatRG16Float, mblur_tsz_s,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur neighbourhoods (scene)");
	mblur_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur (scene)");
	dof_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"depth of field (scene)");
	distort_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"distortion (scene)");
	aa_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget, @"fxaa (scene)");
	// The mist and the beams for a SPATIAL frame, before the upscale: marched
	// and traced at half the scene's size, laid over it at its own.
	{
		vec2i_t hs = vec2i(max(1, scene_size.x / 2), max(1, scene_size.y / 2));
		mist_half_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half (scene)");
		mist_half_depth_s = make_target(MTLPixelFormatRGBA32Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist depth, half (scene)");
		mist_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist (scene)");
		beams_half_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half (scene)");
		mist_dn_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half, denoised (scene)");
		beams_dn_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half, denoised (scene)");
		beams_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams (scene)");
		vec2i_t ts = vec2i(max(1, scene_size.x / 3), max(1, scene_size.y / 3));
		beams_third_s = make_target(MTLPixelFormatRGBA16Float, ts,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, third (scene)");
		beams_dn_third_s = make_target(MTLPixelFormatRGBA16Float, ts,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, third, denoised (scene)");
	}
}

static void render_metal_create_backbuffer(void) {
	// A new output: no cached scaler fits it, and the dynamic step starts
	// again from the ceiling.
	scaler_cache_len = 0;
	dyn_step = DYN_BASE;
	// The full-resolution target. The temporal scaler writes into it, so it
	// needs ShaderWrite as well: MEASURED on this device, temporal asks for
	// usage 0x7 against spatial's 0x5, and without the bit the encode is
	// REFUSED - silently, in the picture, because the frame then falls back to
	// a correct but unreconstructed path.
	backbuffer_texture = make_target(bb_format(), backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite,
		@"backbuffer");
	aa_ldr = make_target(bb_format(), backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"antialiasing input");
	taa_motion = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"taa motion");
	taa_reactive = make_target(MTLPixelFormatR8Unorm, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"taa reactive");
	for (int i = 0; i < 2; i++) {
		taa_hist[i] = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"taa history");
		persist_tex[i] = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"phosphor history");
	}
	persist_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"phosphor persistence");
	taa_valid = false;
	persist_valid = false;
	distort_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"distortion");
	// The blur's tiles are its longest half-vector: 24 px at 1080p.
	mblur_tile = max(8, (int)roundf((float)backbuffer_size.y / 45.0f));
	vec2i_t mblur_tsz = vec2i((backbuffer_size.x + mblur_tile - 1) / mblur_tile, (backbuffer_size.y + mblur_tile - 1) / mblur_tile);
	mblur_tiles = make_target(MTLPixelFormatRG16Float, mblur_tsz,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur tiles");
	mblur_neighbours = make_target(MTLPixelFormatRG16Float, mblur_tsz,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur neighbourhoods");
	mblur_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur");
	lens_flare_tex = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 4), max(1, backbuffer_size.y / 4)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"lens flare");
	for (int i = 0; i < 2; i++) {
		lens_streak_tex[i] = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 4), max(1, backbuffer_size.y / 2)),
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"lens streak");
	}
	// SUBTLE's streak at a quarter of the height (16 Oct): at its strength a
	// line two pixels tall and one four pixels tall cannot be told apart,
	// and it halves the four passes.
	for (int i = 0; i < 2; i++) {
		lens_streak_q[i] = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 4), max(1, backbuffer_size.y / 4)),
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"lens streak (subtle)");
	}
	beams_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams");
	// The mist at half size (its light and transmittance, and the distance
	// each ray was marched to, for a depth-aware upsample), and the frame
	// with the mist over it.
	mist_half = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 2), max(1, backbuffer_size.y / 2)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half");
	mist_half_depth = make_target(MTLPixelFormatRGBA32Float, vec2i(max(1, backbuffer_size.x / 2), max(1, backbuffer_size.y / 2)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist depth, half");
	mist_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist");
	seal_scratch = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"seal scratch");
	// The beams' own resolution, a divisor of the output's (WIPEOUT_BEAM_DIV;
	// light in dust is soft, so it is the cheapest place to save).
	// A third since 12 Oct: at 1080p against a half, 99.9% of pixels within a
	// level (a few at silhouettes up to 42), and the pass +1.1 ms at 1440p
	// against +2.3.
	int beam_div = getenv("WIPEOUT_BEAM_DIV") ? max(1, atoi(getenv("WIPEOUT_BEAM_DIV"))) : 3;
	beams_half = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / beam_div), max(1, backbuffer_size.y / beam_div)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half");
	mist_dn = make_target(MTLPixelFormatRGBA16Float, vec2i((int)mist_half.width, (int)mist_half.height),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half, denoised");
	beams_dn = make_target(MTLPixelFormatRGBA16Float, vec2i((int)beams_half.width, (int)beams_half.height),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half, denoised");
	// Attached to the HUD pass as well as the scene pass, so one set of
	// pipeline states serves both. A pass without a depth attachment would
	// need its own pipelines built with MTLPixelFormatInvalid.
	backbuffer_depth = make_target(MTLPixelFormatDepth32Float, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"backbuffer depth");

	// The scene's own buffers. Always allocated, because the mode can change on
	// a key press between frames and allocating then would stall the frame it
	// changed on - at 1600x900 the three together are about 14 MB.
	// WIPEOUT_RECON_SCALE overrides the render fraction. 1.0 makes the scene the
	// same size as the output, which turns the temporal scaler into pure
	// antialiasing with no upscale - the device reports a supported input scale
	// range starting at 1.0, so it is a configuration it accepts. That is the
	// control that separates "this scaler is misconfigured" from "this scaler
	// dislikes this content": at 1:1 a working temporal pass has nothing to
	// invent and should land very close to native.
	make_scene_targets();
	hdr_full = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite,
		@"hdr full");
	{
		// Half the output, and as many levels as fit down to a few texels -
		// six at 1440p, the widest about a fifth of the screen.
		int gw = max(1, backbuffer_size.x / 2), gh = max(1, backbuffer_size.y / 2);
		glow_levels = 0;
		for (int w = gw, h = gh; glow_levels < GLOW_LEVELS && w >= 8 && h >= 8; w /= 2, h /= 2) {
			glow_levels++;
		}
		MTLTextureDescriptor *d = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:gw height:gh mipmapped:YES];
		d.mipmapLevelCount = max(glow_levels, 1);
		d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsagePixelFormatView;
		d.storageMode = MTLStorageModePrivate;
		glow_tex = [mtl_device newTextureWithDescriptor:d];
		glow_tex.label = @"glow";
		for (int i = 0; i < glow_levels; i++) {
			glow_level[i] = [glow_tex newTextureViewWithPixelFormat:MTLPixelFormatRGBA16Float
				textureType:MTLTextureType2D levels:NSMakeRange(i, 1) slices:NSMakeRange(0, 1)];
		}
	}

	render_metal_create_scalers();
	vp_prev_valid = false;
	dyn_prewarm();
}

static id<MTLSamplerState> make_sampler(MTLSamplerMinMagFilter min_filter, MTLSamplerMinMagFilter mag_filter,
                                        MTLSamplerMipFilter mip, NSUInteger aniso) {
	MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
	sd.minFilter = min_filter;
	sd.magFilter = mag_filter;
	sd.mipFilter = mip;
	// CLAMP_TO_EDGE on both axes, which is what the GL arm sets on the atlas -
	// the textures carry their own borders and nothing is meant to tile.
	sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
	sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
	sd.maxAnisotropy = aniso;
	return [mtl_device newSamplerStateWithDescriptor:sd];
}

// make_pipeline's blend argument: -1 none, RENDER_BLEND_NORMAL / _LIGHTER as
// the game's, and the three the half-size smoke needs (above).
enum { PIPE_BLEND_PREMUL = 16, PIPE_BLEND_HALF_NORMAL, PIPE_BLEND_HALF_LIGHTER };

static id<MTLRenderPipelineState> make_pipeline(id<MTLLibrary> lib, const char *vs, const char *fs,
                                                MTLPixelFormat color, MTLPixelFormat depth, int blend,
                                                MTLPixelFormat color1, MTLPixelFormat color2) {
	MTLRenderPipelineDescriptor *pd = [[MTLRenderPipelineDescriptor alloc] init];
	pd.vertexFunction = [lib newFunctionWithName:[NSString stringWithUTF8String:vs]];
	pd.fragmentFunction = [lib newFunctionWithName:[NSString stringWithUTF8String:fs]];
	error_if(!pd.vertexFunction || !pd.fragmentFunction, "render_metal: shader function %s/%s missing", vs, fs);
	pd.colorAttachments[0].pixelFormat = color;
	pd.colorAttachments[1].pixelFormat = color1;
	pd.colorAttachments[2].pixelFormat = color2;
	pd.depthAttachmentPixelFormat = depth;

	if (blend >= PIPE_BLEND_PREMUL) {
		// The half-size smoke's blends (see pipeline_game_hdr_half): over
		// black, the target ends up holding premultiplied colour and
		// coverage. PREMUL lays such a target over the scene.
		pd.colorAttachments[0].blendingEnabled = YES;
		pd.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
		pd.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
		if (blend == PIPE_BLEND_PREMUL) {
			pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
			pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
		}
		else if (blend == PIPE_BLEND_HALF_NORMAL) {
			pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
			pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
			pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
		}
		else {
			pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
			pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorZero;
			pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;
		}
	}
	else if (blend >= 0) {
		pd.colorAttachments[0].blendingEnabled = YES;
		pd.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
		pd.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
		pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
		pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
		// RENDER_BLEND_NORMAL is src-alpha over, RENDER_BLEND_LIGHTER is
		// src-alpha added. The same two glBlendFunc calls the GL arm makes.
		pd.colorAttachments[0].destinationRGBBlendFactor =
			(blend == RENDER_BLEND_LIGHTER) ? MTLBlendFactorOne : MTLBlendFactorOneMinusSourceAlpha;
		pd.colorAttachments[0].destinationAlphaBlendFactor =
			(blend == RENDER_BLEND_LIGHTER) ? MTLBlendFactorOne : MTLBlendFactorOneMinusSourceAlpha;
		// Attachment 1 carries a VECTOR, not a colour, and is deliberately left
		// unblended. Blending it would average a triangle's motion with
		// whatever was behind it and produce a direction nothing actually
		// moved in - worst exactly where it matters, on the alpha-blended
		// exhaust and shadows that sit over moving geometry.
	}

	NSError *err = nil;
	id<MTLRenderPipelineState> ps = [mtl_device newRenderPipelineStateWithDescriptor:pd error:&err];
	error_if(!ps, "render_metal: pipeline %s/%s failed: %s", vs, fs,
		err ? err.localizedDescription.UTF8String : "unknown");
	return ps;
}


// ---------------------------------------------------------------------------
// the world, as something a ray can be cast into

// Build a primitive acceleration structure over a flat vertex array. Blocking,
// because it runs at track load where a stall costs nothing and a fence would
// cost a code path that is exercised once per race.
static id<MTLAccelerationStructure> accel_build(id<MTLBuffer> verts, int tri_count) {
	MTLAccelerationStructureTriangleGeometryDescriptor *geo =
		[MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
	geo.vertexBuffer = verts;
	geo.vertexBufferOffset = 0;
	// vec3_t is three tightly packed floats, which is exactly MTLPackedFloat3 -
	// asserted rather than assumed, because a stride that is wrong by padding
	// builds a perfectly valid acceleration structure over the wrong triangles.
	geo.vertexStride = sizeof(vec3_t);
	geo.triangleCount = tri_count;
	geo.opaque = YES;

	MTLPrimitiveAccelerationStructureDescriptor *desc =
		[MTLPrimitiveAccelerationStructureDescriptor descriptor];
	desc.geometryDescriptors = @[geo];

	MTLAccelerationStructureSizes sizes = [mtl_device accelerationStructureSizesWithDescriptor:desc];
	id<MTLAccelerationStructure> as = [mtl_device newAccelerationStructureWithSize:sizes.accelerationStructureSize];
	id<MTLBuffer> scratch = [mtl_device newBufferWithLength:max(sizes.buildScratchBufferSize, (NSUInteger)16)
	                                                options:MTLResourceStorageModePrivate];

	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLAccelerationStructureCommandEncoder> enc = [cb accelerationStructureCommandEncoder];
	[enc buildAccelerationStructure:as descriptor:desc scratchBuffer:scratch scratchBufferOffset:0];
	[enc endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	return as;
}

_Static_assert(sizeof(vec3_t) == 12, "vec3_t must be three packed floats for the acceleration structure's vertex stride");

void render_metal_set_world_geometry(const vec3_t *verts, int tri_count) {
	if (!device_supports_rt || tri_count <= 0) {
		return;
	}
	@autoreleasepool {
		// A new race. The hulls registered for the last one go with it, or the
		// table would collect eight more every time a race started.
		for (int i = 0; i < shadow_models_len; i++) {
			shadow_model_accel[i] = nil;
			shadow_model_verts[i] = nil;
		}
		shadow_models_len = 0;
		ship_surf_len = 0;
		ship_surf_dirty = true;
		shadow_instances_len = 0;
		scene_shadow_instances_len = 0;
		tlas_ready = false;

		NSUInteger bytes = sizeof(vec3_t) * (NSUInteger)tri_count * 3;
		world_accel_verts = [mtl_device newBufferWithBytes:verts length:bytes
		                                           options:MTLResourceStorageModeShared];
		world_accel_verts.label = @"world triangles";
		double t0 = platform_now();
		world_accel = accel_build(world_accel_verts, tri_count);
		world_accel.label = @"world";
		world_accel_tris = tri_count;
		printf("metal: world acceleration structure, %d tris in %.0f ms\n",
			tri_count, (platform_now() - t0) * 1000.0);

		// The irradiance volume, sized to the world with a cell of padding.
		// Over the WHOLE soup rather than the track's band, because the mesas
		// are in the soup and a probe beside one is where bounce light lives.
		vec3_t lo = verts[0], hi = verts[0];
		for (int i = 1; i < tri_count * 3; i++) {
			lo.x = min(lo.x, verts[i].x); lo.y = min(lo.y, verts[i].y); lo.z = min(lo.z, verts[i].z);
			hi.x = max(hi.x, verts[i].x); hi.y = max(hi.y, verts[i].y); hi.z = max(hi.z, verts[i].z);
		}
		gi_origin = vec3(lo.x - gi_cell, lo.y - gi_cell, lo.z - gi_cell);
		gi_dims.x = (int)ceilf((hi.x - lo.x) / gi_cell) + 2;
		gi_dims.y = (int)ceilf((hi.y - lo.y) / gi_cell) + 2;
		gi_dims.z = (int)ceilf((hi.z - lo.z) / gi_cell) + 2;
		for (int i = 0; i < 4; i++) {
			MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
			td.textureType = MTLTextureType3D;
			td.pixelFormat = MTLPixelFormatRGBA16Float;
			td.width = gi_dims.x;
			td.height = gi_dims.y;
			td.depth = gi_dims.z;
			td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
			td.storageMode = MTLStorageModePrivate;
			gi_raw[i] = [mtl_device newTextureWithDescriptor:td];
			gi_raw[i].label = [NSString stringWithFormat:@"gi raw %d", i];
			gi_vol[i] = [mtl_device newTextureWithDescriptor:td];
			gi_vol[i].label = [NSString stringWithFormat:@"gi volume %d", i];
			gi_vol_back[i] = [mtl_device newTextureWithDescriptor:td];
			gi_vol_back[i].label = [NSString stringWithFormat:@"gi volume (back) %d", i];
		}
		gi_vis_buf = [mtl_device newBufferWithLength:(NSUInteger)gi_dims.x * gi_dims.y * gi_dims.z * GI_VIS_BINS
		                                     options:MTLResourceStorageModePrivate];
		gi_vis_buf.label = @"gi visibility";
		gi_vis_dirty = true;
		gi_vis_ready = false;
		gi_ready = false;
		gi_dirty = true;
		memset(&gi_boxes, 0, sizeof(gi_boxes));
		gi_detail_ready = false;
		// The exposure meter's copy of the volume: one float pair per probe,
		// CPU-visible, refilled after every bake.
		meter_probe_buf = [mtl_device newBufferWithLength:sizeof(float) * 2 * (NSUInteger)gi_dims.x * gi_dims.y * gi_dims.z
		                                          options:MTLResourceStorageModeShared];
		meter_probe_buf.label = @"exposure meter probes";
		meter_probes_valid = false;
		meter_dirty = true;
		exposure_snap = true;
		printf("metal: irradiance volume %d x %d x %d probes at %.0f units, %.1f MB\n",
			gi_dims.x, gi_dims.y, gi_dims.z, gi_cell,
			(double)gi_dims.x * gi_dims.y * gi_dims.z * 8 * 8 / 1e6);
	}
}

static float srgb_lut[256];
static bool srgb_lut_ready = false;

static float srgb_to_linear_f(float c) {
	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

// The statistics the bounce albedo needs of one texture, from its pixels, with
// the shader's own formulas (game_shade: the macro factor and the road paint).
// Ignores the road paint's morphological close: that only reaches the thin
// panel lines, a few percent of a tile.
static void texture_measure(uint16_t index, uint32_t tw, uint32_t th, const rgba_t *pixels) {
	double t0 = platform_now();
	if (!srgb_lut_ready) {
		for (int i = 0; i < 256; i++) {
			srgb_lut[i] = srgb_to_linear_f(i / 255.0f);
		}
		srgb_lut_ready = true;
	}
	double lin[3] = {0}, mac[3] = {0}, hsm[3] = {0}, pnt[3] = {0}, emt[3] = {0}, cov = 0;
	int n = 0, holes = 0;
	// Where road paint starts: the 40th percentile of the drawn texels'
	// luminance plus 0.03, from a histogram (road_base_enabled).
	float paint_from = 0.06f;
	if (road_base_enabled && pixels) {
		static uint32_t hist[1024];
		memset(hist, 0, sizeof(hist));
		uint32_t drawn = 0;
		for (uint32_t i = 0; i < tw * th; i++) {
			if (pixels[i].a == 0) {
				continue;
			}
			float l = 0.2126f * srgb_lut[pixels[i].r] + 0.7152f * srgb_lut[pixels[i].g] + 0.0722f * srgb_lut[pixels[i].b];
			hist[min(1023, (int)(l * 1024.0f))]++;
			drawn++;
		}
		uint32_t acc = 0;
		for (int b = 0; b < 1024 && drawn; b++) {
			acc += hist[b];
			if (acc * 10 >= drawn * 4) {
				paint_from = max(0.06f, (b + 0.5f) / 1024.0f + 0.03f);
				break;
			}
		}
	}
	for (uint32_t i = 0; pixels && i < tw * th; i++) {
		holes += pixels[i].a < 128;
		if (pixels[i].a == 0) {
			continue;
		}
		float c[3] = { srgb_lut[pixels[i].r], srgb_lut[pixels[i].g], srgb_lut[pixels[i].b] };
		float ml = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
		float sat = clamp(ml * 1.6f + 0.2f, 0.0f, 1.0f);
		float cv = clamp((ml - paint_from) * 2.5f, 0.0f, 1.0f) * material_road_tint;
		// The lamp mask, as game_shade takes it: a painted lamp's CORE, which
		// on Arridos' lamp head sits at 0.70-0.82 with nothing between 0.50
		// and 0.70 - everything below is the lamp's light painted onto the
		// wall, which the irradiance volume now makes for itself (content.c).
		float lamp = clamp((ml - 0.5f) / 0.15f, 0.0f, 1.0f);
		for (int k = 0; k < 3; k++) {
			emt[k] += c[k] * lamp;
			float hue = ml > 0.002f ? clamp(c[k] / ml, 0.0f, 4.0f) : 1.0f;
			lin[k] += c[k];
			mac[k] += (1.0f - material_macro) + hue * sat * material_macro;
			hsm[k] += hue * sat;
			pnt[k] += c[k] * cv;
		}
		cov += cv;
		n++;
	}
	texture_stats_t *st = &texture_stats[index];
	for (int k = 0; k < 3; k++) {
		st->lin[k] = n ? (float)(lin[k] / n) : 0.0f;
		st->macro[k] = n ? (float)(mac[k] / n) : 1.0f;
		st->hs[k] = n ? (float)(hsm[k] / n) : 1.0f;
		st->paint[k] = n ? (float)(pnt[k] / n) : 0.0f;
		st->emit[k] = n ? (float)(emt[k] / n) : 0.0f;
	}
	st->cov = n ? (float)(cov / n) : 0.0f;
	st->holes = (pixels && tw * th) ? (float)holes / (float)(tw * th) : 0.0f;
	st->paint_from = paint_from;
	texture_material[index] = 0;
	texture_hull_class[index] = 0;
	texture_lamp[index] = 0;
	texture_measure_ms += (platform_now() - t0) * 1000.0;
}

// One float4 per soup triangle, rebuilt whenever what the triangles are drawn
// with changes - a new race, a new material binding - and before the bake
// reads it. Clamped to 0.9 a channel: the 1995 vertex hue can reach 4x on one
// channel, and a bounce that returns more light than it receives would run
// away over two passes.
bool render_metal_headlamps(void);

// Whether any lamp the bake carries comes or goes with the street lamps.
static bool gi_lamps_follow_sun(void) {
	if (gi_point_lamps_night_only && gi_point_lamps_n > 0) {
		return true;
	}
	for (int i = 0; i < lamps_len; i++) {
		if (lamp_by_day[i]) {
			return true;
		}
	}
	return false;
}

// Whether a lamp slot emits now: a by-day slot not while the street lamps
// are lit, a by-night slot only then.
static bool lamp_slot_lit(int slot, bool lamps_lit) {
	return lamp_by_day[slot] == 0 || (lamp_by_day[slot] == 1 && !lamps_lit) || (lamp_by_day[slot] == 2 && lamps_lit);
}

static void gi_build_lamp_grid(const float *ls, int n) {
	gi_lamp_grid_buf = nil;
	if (gi_dims.x <= 0 || getenv("WIPEOUT_GI_LAMP_GRID") && atoi(getenv("WIPEOUT_GI_LAMP_GRID")) == 0) {
		return;
	}
	float cs = gi_cell * GI_LAMP_CELL_PROBES;
	int g[3] = { (gi_dims.x + GI_LAMP_CELL_PROBES - 1) / GI_LAMP_CELL_PROBES + 1,
	             (gi_dims.y + GI_LAMP_CELL_PROBES - 1) / GI_LAMP_CELL_PROBES + 1,
	             (gi_dims.z + GI_LAMP_CELL_PROBES - 1) / GI_LAMP_CELL_PROBES + 1 };
	float org[3] = { gi_origin.x - 0.5f * cs, gi_origin.y - 0.5f * cs, gi_origin.z - 0.5f * cs };
	int cells = g[0] * g[1] * g[2];
	uint32_t *count = calloc((size_t)cells + 1, sizeof(uint32_t));
	for (int pass = 0; pass < 2; pass++) {
		uint32_t *idx = NULL;
		uint32_t *off = NULL;
		uint32_t *buf = NULL;
		size_t total = 0;
		if (pass == 1) {
			for (int c = 0; c < cells; c++) {
				total += count[c];
			}
			buf = calloc(8 + (size_t)cells + 1 + total, sizeof(uint32_t));
			buf[0] = (uint32_t)g[0]; buf[1] = (uint32_t)g[1]; buf[2] = (uint32_t)g[2]; buf[3] = (uint32_t)n;
			memcpy(&buf[4], org, sizeof(org));
			memcpy(&buf[7], &cs, sizeof(cs));
			off = buf + 8;
			idx = off + cells + 1;
			uint32_t run = 0;
			for (int c = 0; c < cells; c++) {
				off[c] = run;
				run += count[c];
				count[c] = 0;
			}
			off[cells] = run;
		}
		for (int l = 0; l < n; l++) {
			const float *L = ls + l * 16;
			float cen[3] = { L[0] + (L[4] + L[8]) / 3.0f, L[1] + (L[5] + L[9]) / 3.0f, L[2] + (L[6] + L[10]) / 3.0f };
			float r = sqrtf(fmaxf(L[3], 0.0f));
			int lo[3], hi[3];
			for (int a = 0; a < 3; a++) {
				lo[a] = clamp((int)floorf((cen[a] - r - org[a]) / cs), 0, g[a] - 1);
				hi[a] = clamp((int)floorf((cen[a] + r - org[a]) / cs), 0, g[a] - 1);
			}
			for (int z = lo[2]; z <= hi[2]; z++) {
				for (int y = lo[1]; y <= hi[1]; y++) {
					for (int x = lo[0]; x <= hi[0]; x++) {
						// The cell's nearest point to the lamp, against its reach.
						float d2 = 0.0f;
						int c3[3] = { x, y, z };
						for (int a = 0; a < 3; a++) {
							float b0 = org[a] + c3[a] * cs, b1 = b0 + cs;
							float d = cen[a] < b0 ? b0 - cen[a] : (cen[a] > b1 ? cen[a] - b1 : 0.0f);
							d2 += d * d;
						}
						if (d2 > L[3]) {
							continue;
						}
						int c = (z * g[1] + y) * g[0] + x;
						if (pass == 1) {
							idx[off[c] + count[c]] = (uint32_t)l;
						}
						count[c]++;
					}
				}
			}
		}
		if (pass == 1) {
			gi_lamp_grid_buf = [mtl_device newBufferWithBytes:buf length:sizeof(uint32_t) * (8 + (size_t)cells + 1 + total)
			                                          options:MTLResourceStorageModeShared];
			gi_lamp_grid_buf.label = @"gi lamps binned";
			printf("gi: %d lamp triangles binned over %d x %d x %d cells, %.1f a cell\n", n, g[0], g[1], g[2], (double)total / cells);
			free(buf);
		}
	}
	free(count);
}

static void gi_build_tri_albedo(void) {
	gi_tri_albedo_dirty = false;
	gi_tri_albedo_ready = false;
	bool lamps = lamps_enabled && lamps_len > 0;
	// Whether the street lamps are lit as this list is made: by-day lamps go
	// out and night-only point lamps come on (gi_lamps_follow_sun).
	bool lamps_lit = render_metal_headlamps();
	gi_lamps_lit_built = lamps_lit;
	if (!(gi_tri_albedo_enabled || lamps) || !world_surface_tex || world_surface_len != world_accel_tris) {
		return;
	}
	bool mats = materials_bound && materials_enabled;
	// Two float4 per triangle: the albedo, and the radiance it emits.
	float *a = calloc((size_t)world_surface_len * 8, sizeof(float));
	float *lamp_k_cpu = calloc((size_t)world_surface_len, sizeof(float));
	double lum[4] = {0};
	int count[4] = {0};   // 0 road material, 1 rock material, 2 a 1995 texture, 3 unknown
	int emitting = 0;
	double emitted_lum = 0;
	for (int i = 0; i < world_surface_len; i++) {
		uint16_t t = world_surface_tex[i];
		float rgb[3];
		int kind;
		// A lamp texture laid on a surface (render_set_lamp_surfaces): on the
		// road it is road and emits nothing; on a wall it is the wall material
		// and emits as before. The shader makes the same split by its normal.
		bool lamp_tex = lamps && t < textures_len && texture_lamp[t];
		bool lamp_mats = lamp_tex && mats && lamp_surfaces_enabled;
		bool lamp_floor = lamp_mats && lamp_floor_material > 0 && world_surface_road[i];
		bool lamp_wall = lamp_mats && !lamp_floor && lamp_wall_material > 0;
		if (lamp_tex && !lamp_floor && lamp_strength[texture_lamp[t] - 1] > 0.0f && lamp_slot_lit(texture_lamp[t] - 1, lamps_lit)) {
			float k = lamp_strength[texture_lamp[t] - 1] * lamp_scale;
			for (int c = 0; c < 3; c++) {
				a[i * 8 + 4 + c] = texture_stats[t].emit[c] * k;
			}
			lamp_k_cpu[i] = k;
			emitting++;
			emitted_lum += 0.2126f * a[i * 8 + 4] + 0.7152f * a[i * 8 + 5] + 0.0722f * a[i * 8 + 6];
		}
		if (!gi_tri_albedo_enabled) {
			// The one constant, as before - only the lamps are per triangle.
			kind = 3;
			rgb[0] = gi_albedo.x; rgb[1] = gi_albedo.y; rgb[2] = gi_albedo.z;
		}
		else if (t >= textures_len) {
			kind = 3;
			rgb[0] = gi_albedo.x; rgb[1] = gi_albedo.y; rgb[2] = gi_albedo.z;
		}
		else {
			texture_stats_t *st = &texture_stats[t];
			int m = mats ? texture_material[t] : 0;
			if (lamp_floor) {
				m = lamp_floor_material;
			}
			if (lamp_wall) {
				kind = 1;
				for (int k = 0; k < 3; k++) {
					rgb[k] = lamp_wall_painted ? st->lin[k] : material_mean[lamp_wall_material - 1][k];
				}
			}
			else if (m > 0 && material_road[m - 1]) {
				kind = 0;
				for (int k = 0; k < 3; k++) {
					rgb[k] = material_mean[m - 1][k] * (1.0f - st->cov) + st->paint[k];
				}
			}
			else if (m > 0) {
				kind = 1;
				for (int k = 0; k < 3; k++) {
					// A material with a macro strength of its own (Korodera's
					// brick keeps its painted windows) - the default keeps the
					// mean as it was measured, to the bit.
					// A PAINTED material (over 1.5) is the 1995 texel times
					// its own grain, which averages to one.
					float mm = material_macro_of[m - 1];
					rgb[k] = mm > 1.5f ? st->lin[k]
					       : material_mean[m - 1][k] * (mm == material_macro ? st->macro[k] : (1.0f - mm) + st->hs[k] * mm);
				}
			}
			else {
				kind = 2;
				// The vertex hue at unit luminance, as the shader's tint.
				rgba_t c = world_surface_col[i];
				float b[3] = {
					srgb_to_linear_f(min(1.0f, c.r / 255.0f * 2.0f)),
					srgb_to_linear_f(min(1.0f, c.g / 255.0f * 2.0f)),
					srgb_to_linear_f(min(1.0f, c.b / 255.0f * 2.0f)),
				};
				float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
				for (int k = 0; k < 3; k++) {
					float tint = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
					rgb[k] = st->lin[k] * tint;
				}
			}
		}
		for (int k = 0; k < 3; k++) {
			a[i * 8 + k] = clamp(rgb[k] * gi_albedo_scale, 0.0f, 0.9f);
		}
		// How the reflection trace lays the hit's own texel on this albedo
		// (reflect_trace_fs), packed into the spare w: mode 1 the texel times
		// a tint, mode 2 a ratio to the texture's mean luminance at a
		// strength, 0 neither. The bake reads only xyz.
		{
			uint32_t code = 0;
			if (gi_tri_albedo_enabled && t < textures_len && !lamp_wall && !lamp_floor) {
				texture_stats_t *st = &texture_stats[t];
				int m = mats ? texture_material[t] : 0;
				float tint[3] = { 1.0f, 1.0f, 1.0f };
				int mode = 0;
				float mm = m > 0 ? material_macro_of[m - 1] : 0.0f;
				if (m == 0) {
					mode = 1;
					rgba_t c = world_surface_col[i];
					float b[3] = {
						srgb_to_linear_f(min(1.0f, c.r / 255.0f * 2.0f)),
						srgb_to_linear_f(min(1.0f, c.g / 255.0f * 2.0f)),
						srgb_to_linear_f(min(1.0f, c.b / 255.0f * 2.0f)),
					};
					float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
					for (int k = 0; k < 3; k++) {
						tint[k] = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
					}
				}
				else if (!material_road[m - 1] && mm > 1.5f) {
					mode = 1;   // PAINTED: the texel is the colour
				}
				else if (!material_road[m - 1]) {
					mode = 2;
				}
				if (mode == 1) {
					code = (1u << 30)
					     | ((uint32_t)lroundf(tint[0] / 4.0f * 1023.0f) << 20)
					     | ((uint32_t)lroundf(tint[1] / 4.0f * 1023.0f) << 10)
					     | (uint32_t)lroundf(tint[2] / 4.0f * 1023.0f);
				}
				else if (mode == 2) {
					float ml = 0.2126f * st->lin[0] + 0.7152f * st->lin[1] + 0.0722f * st->lin[2];
					__fp16 h = (__fp16)max(ml, 1e-3f);
					uint16_t hb;
					memcpy(&hb, &h, sizeof(hb));
					float s = clamp(mm == material_macro ? material_macro : mm, 0.0f, 1.0f);
					code = (2u << 30) | ((uint32_t)lroundf(s * 255.0f) << 16) | hb;
				}
			}
			memcpy(&a[i * 8 + 3], &code, sizeof(code));
		}
		lum[kind] += 0.2126f * a[i * 8 + 0] + 0.7152f * a[i * 8 + 1] + 0.0722f * a[i * 8 + 2];
		count[kind]++;
	}
	// The lamps a probe samples on purpose (gi_lamps_direct): four float4 per
	// lamp triangle - a corner and its reach squared, both edges with the
	// area and the triangle's index, and the radiance it emits. The reach is
	// where a lamp's whole power, Le A / r^2, falls under 1e-5 - a
	// two-thousandth of the Altima tunnel's mean irradiance - and its square
	// also goes into the emission's spare w, so the bake's own rays know which
	// lamps a probe has already sampled and do not count them twice.
	gi_lamps_buf = nil;
	gi_lamps_n = 0;
	if (gi_lamp_nee && (emitting > 0 || gi_point_lamps_n > 0) && world_accel_verts) {
		const vec3_t *vp = (const vec3_t *)world_accel_verts.contents;
		float *ls = calloc((size_t)(emitting + 8 * gi_point_lamps_n) * 16, sizeof(float));
		for (int i = 0; i < world_surface_len; i++) {
			float *e = a + i * 8 + 4;
			float le = 0.2126f * e[0] + 0.7152f * e[1] + 0.0722f * e[2];
			if (le <= 0.0f) {
				continue;
			}
			vec3_t p0 = vp[i * 3 + 0], e1 = vec3_sub(vp[i * 3 + 1], p0), e2 = vec3_sub(vp[i * 3 + 2], p0);
			float area = 0.5f * vec3_len(vec3_cross(e1, e2));
			if (area <= 0.0f) {
				continue;
			}
			float reach2 = le * area / 1e-5f;
			e[3] = reach2;
			float *l = ls + gi_lamps_n * 16;
			l[0] = p0.x; l[1] = p0.y; l[2] = p0.z; l[3] = reach2;
			l[4] = e1.x; l[5] = e1.y; l[6] = e1.z; l[7] = area;
			l[8] = e2.x; l[9] = e2.y; l[10] = e2.z; l[11] = (float)i;
			l[12] = e[0]; l[13] = e[1]; l[14] = e[2]; l[15] = 0.0f;
			if (getenv("WIPEOUT_GI_LAMP_LIST")) {
				printf("gi lamp tri %d: (%.0f, %.0f, %.0f) area %.0f le %.2f tex %d\n", i, p0.x, p0.y, p0.z, area, le, world_surface_tex[i]);
			}
			gi_lamps_n++;
		}
		// A sprite lamp as an octahedron of eight emitting triangles. The
		// sampling counts both sides of every triangle and none occludes
		// another, so a direction through the solid meets it twice: half
		// the radiance per face. And an octahedron's outline is about 1.85
		// R^2 against a sphere's PI R^2, so its radiance is raised by that
		// ratio to send out the sphere's light.
		float r = gi_point_lamp_radius;
		float k = 0.5f * (float)M_PI / 1.85f;
		bool lit = !gi_point_lamps_night_only || lamps_lit;
		for (int p = 0; p < gi_point_lamps_n && lit; p++) {
			vec3_t c = gi_point_lamp_pos[p];
			vec3_t le = vec3_mulf(gi_point_lamp_radiance, k);
			if (gi_point_lamps_tinted) {
				le = vec3(le.x * gi_point_lamp_tint[p].x, le.y * gi_point_lamp_tint[p].y, le.z * gi_point_lamp_tint[p].z);
			}
			float lum = 0.2126f * le.x + 0.7152f * le.y + 0.0722f * le.z;
			for (int o = 0; o < 8; o++) {
				vec3_t p0 = vec3_add(c, vec3((o & 1) ? r : -r, 0, 0));
				vec3_t p1 = vec3_add(c, vec3(0, (o & 2) ? r : -r, 0));
				vec3_t p2 = vec3_add(c, vec3(0, 0, (o & 4) ? r : -r));
				vec3_t e1 = vec3_sub(p1, p0), e2 = vec3_sub(p2, p0);
				float area = 0.5f * vec3_len(vec3_cross(e1, e2));
				float *l = ls + gi_lamps_n * 16;
				l[0] = p0.x; l[1] = p0.y; l[2] = p0.z; l[3] = lum * area / 1e-5f;
				l[4] = e1.x; l[5] = e1.y; l[6] = e1.z; l[7] = area;
				l[8] = e2.x; l[9] = e2.y; l[10] = e2.z; l[11] = -1.0f;
				l[12] = le.x; l[13] = le.y; l[14] = le.z; l[15] = 0.0f;
				gi_lamps_n++;
			}
		}
		// A circuit with very many lamps (Firestar's colony: 3,092) has their
		// reach capped, or every probe sends a shadow ray to nearly every lamp
		// on the circuit. Nothing is lost: a lamp outside a probe's reach is
		// counted by the bake's own rays when they hit it, as before this
		// sampling existed (the emission's w carries the capped reach too).
		// Under GI_LAMP_CAP_FROM lamps nothing changes.
		if (gi_lamps_n > GI_LAMP_CAP_FROM || getenv("WIPEOUT_GI_LAMP_REACH_M")) {
			float cap_m = getenv("WIPEOUT_GI_LAMP_REACH_M") ? (float)atof(getenv("WIPEOUT_GI_LAMP_REACH_M")) : GI_LAMP_CAP_M;
			float cap2 = (cap_m * 140.0f) * (cap_m * 140.0f);
			int capped = 0;
			for (int q = 0; q < gi_lamps_n && cap_m > 0.0f; q++) {
				float *l = ls + q * 16;
				if (l[3] > cap2) {
					l[3] = cap2;
					if (l[11] >= 0.0f) {
						a[(int)l[11] * 8 + 7] = cap2;
					}
					capped++;
				}
			}
			printf("gi: %d of %d lamp triangles' reach capped at %.0f m\n", capped, gi_lamps_n, cap_m);
		}
		if (gi_lamps_n > 0) {
			gi_lamps_buf = [mtl_device newBufferWithBytes:ls length:sizeof(float) * 16 * gi_lamps_n
			                                      options:MTLResourceStorageModeShared];
			gi_lamps_buf.label = @"gi lamps sampled on purpose";
			gi_build_lamp_grid(ls, gi_lamps_n);
		}
		free(ls);
		printf("gi: %d lamp triangles sampled on purpose (%d of them %d sprite lamps)\n", gi_lamps_n, 8 * gi_point_lamps_n, gi_point_lamps_n);
	}
	world_lamp_k_buf = [mtl_device newBufferWithBytes:lamp_k_cpu length:sizeof(float) * (NSUInteger)world_surface_len
	                                          options:MTLResourceStorageModeShared];
	world_lamp_k_buf.label = @"world lamp strengths";
	free(lamp_k_cpu);
	gi_tri_albedo = [mtl_device newBufferWithBytes:a length:sizeof(float) * 8 * world_surface_len
	                                       options:MTLResourceStorageModeShared];
	gi_tri_albedo.label = @"gi per-triangle albedo";
	free(a);
	gi_tri_albedo_ready = true;
	if (lamps) {
		printf("gi: %d triangles are lamps, mean emitted luminance %.4f\n",
			emitting, emitting ? emitted_lum / emitting : 0.0);
	}
	const char *names[4] = { "road material", "rock material", "1995 texture", "the constant" };
	printf("gi: per-triangle albedo over %d triangles -", world_surface_len);
	for (int k = 0; k < 4; k++) {
		if (count[k]) {
			printf(" %s %d (mean luminance %.3f)", names[k], count[k], lum[k] / count[k]);
		}
	}
	printf(", against the old constant's %.3f; textures measured in %.1f ms since boot\n",
		0.2126f * gi_albedo.x + 0.7152f * gi_albedo.y + 0.0722f * gi_albedo.z, texture_measure_ms);
}

void render_metal_set_gi_detail(const vec3_t *mins, const vec3_t *maxs, int count) {
	memset(&gi_boxes, 0, sizeof(gi_boxes));
	for (int i = 0; i < 4; i++) {
		gi_draw[i] = nil;
		gi_dvol[i] = nil;
		gi_dvol_back[i] = nil;
	}
	gi_dvis_buf = nil;
	meter_fine_buf = nil;
	meter_fine_valid = false;
	gi_detail_probes = 0;
	gi_detail_ready = false;
	gi_detail_fresh = false;
	if (!device_supports_rt || !gi_detail_enabled || count <= 0) {
		return;
	}
	float cell = GI_DETAIL_CELL;
	float pad = GI_DETAIL_PAD * cell;
	int ax = 0, ay = 0, az = 0, n = 0;
	for (int i = 0; i < count && n < GI_DETAIL_MAX; i++) {
		// Snapped to one global lattice, so probes in overlapping boxes
		// coincide exactly and choosing between two boxes changes nothing.
		float o[3] = { floorf((mins[i].x - pad) / cell) * cell,
		               floorf((mins[i].y - pad) / cell) * cell,
		               floorf((mins[i].z - pad) / cell) * cell };
		int d[3] = { (int)ceilf((maxs[i].x + pad - o[0]) / cell),
		             (int)ceilf((maxs[i].y + pad - o[1]) / cell),
		             (int)ceilf((maxs[i].z + pad - o[2]) / cell) };
		if (d[0] > 2048 || d[1] > 2048 || az + d[2] > 2048) {
			printf("metal: fine GI box %d does not fit the atlas, left coarse\n", i);
			continue;
		}
		gi_boxes.origin[n][0] = o[0]; gi_boxes.origin[n][1] = o[1]; gi_boxes.origin[n][2] = o[2];
		gi_boxes.origin[n][3] = cell;
		gi_boxes.dims[n][0] = (float)d[0]; gi_boxes.dims[n][1] = (float)d[1]; gi_boxes.dims[n][2] = (float)d[2];
		gi_boxes.dims[n][3] = (float)az;
		ax = max(ax, d[0]);
		ay = max(ay, d[1]);
		az += d[2];
		gi_detail_probes += d[0] * d[1] * d[2];
		n++;
	}
	if (n == 0) {
		return;
	}
	gi_boxes.info[0] = (float)n;
	gi_boxes.info[1] = (float)ax;
	gi_boxes.info[2] = (float)ay;
	gi_boxes.info[3] = (float)az;
	gi_datlas[0] = ax; gi_datlas[1] = ay; gi_datlas[2] = az;
	for (int i = 0; i < 4; i++) {
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRGBA16Float;
		td.width = ax;
		td.height = ay;
		td.depth = az;
		td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
		td.storageMode = MTLStorageModePrivate;
		gi_draw[i] = [mtl_device newTextureWithDescriptor:td];
		gi_draw[i].label = [NSString stringWithFormat:@"gi fine raw %d", i];
		gi_dvol[i] = [mtl_device newTextureWithDescriptor:td];
		gi_dvol[i].label = [NSString stringWithFormat:@"gi fine volume %d", i];
		gi_dvol_back[i] = [mtl_device newTextureWithDescriptor:td];
		gi_dvol_back[i].label = [NSString stringWithFormat:@"gi fine volume (back) %d", i];
	}
	gi_dvis_buf = [mtl_device newBufferWithLength:(NSUInteger)ax * ay * az * GI_VIS_BINS options:MTLResourceStorageModePrivate];
	gi_dvis_buf.label = @"gi fine visibility";
	meter_fine_buf = [mtl_device newBufferWithLength:sizeof(float) * 2 * (NSUInteger)ax * ay * az options:MTLResourceStorageModeShared];
	meter_fine_buf.label = @"exposure meter fine probes";
	gi_detail_fresh = true;
	gi_dirty = true;
	printf("metal: fine GI over %d tunnel boxes, %d probes at %.0f units, atlas %d x %d x %d, %.1f MB\n",
		n, gi_detail_probes, cell, ax, ay, az, (double)ax * ay * az * (8 * 8 + GI_VIS_BINS) / 1e6);
}

void render_metal_set_world_surfaces(const uint16_t *textures, const rgba_t *colors, const uint8_t *road, const vec2_t *uv, int tri_count) {
	free(world_surface_tex);
	free(world_surface_col);
	free(world_surface_road);
	world_surface_tex = NULL;
	world_surface_col = NULL;
	world_surface_road = NULL;
	world_surface_len = 0;
	if (tri_count <= 0 || !textures || !colors) {
		return;
	}
	world_surface_tex = malloc(sizeof(uint16_t) * tri_count);
	world_surface_col = malloc(sizeof(rgba_t) * tri_count);
	world_surface_road = calloc(tri_count, 1);
	memcpy(world_surface_tex, textures, sizeof(uint16_t) * tri_count);
	memcpy(world_surface_col, colors, sizeof(rgba_t) * tri_count);
	if (road) {
		memcpy(world_surface_road, road, tri_count);
	}
	world_surface_len = tri_count;
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
	world_moving = nil;
	world_cutouts_marked = false;
	// The shadow's alpha test: the coordinates, and which triangles want it.
	world_uv_buf = nil;
	world_cut_buf = nil;
	if (mtl_device && device_supports_rt) {
		uint8_t *cut = calloc(tri_count, 1);
		int n = 0;
		for (int i = 0; i < tri_count; i++) {
			uint16_t t = textures[i];
			if (shadow_alpha_enabled && t < textures_len && texture_stats[t].holes > 0.01f) {
				cut[i] = 1;
				n++;
			}
		}
		world_cut_buf = [mtl_device newBufferWithBytes:cut length:(NSUInteger)tri_count options:MTLResourceStorageModeShared];
		world_cut_buf.label = @"world cut-outs";
		free(cut);
		// IN ATLAS TEXELS (7 Nov). The soup's uvs are each texture's own -
		// 0 to its width - as the game pushes them, and render_metal_push_tris
		// adds the texture's place in the atlas at draw time. Stored as they
		// came, every cut-out shadow test and every textured mirror hit read
		// the atlas's top-left corner instead, where the boot-time font sits:
		// The author's "Korean writing" shadows on Karbonis' walls at 06:30, and
		// tunnel lamps whose reflections were "another texture with text on
		// it". The terrain appended later (terrain_into_world) already added
		// its offset; this is the same for the soup.
		float *f = calloc((size_t)tri_count * 6, sizeof(float));
		if (uv) {
			for (int i = 0; i < tri_count * 3; i++) {
				uint16_t t = textures[i / 3];
				float ox = 0.0f, oy = 0.0f;
				if (t < textures_len) {
					ox = (float)textures_atlas_offset_x(t);
					oy = (float)textures_atlas_offset_y(t);
				}
				f[i * 2 + 0] = uv[i].x + ox;
				f[i * 2 + 1] = uv[i].y + oy;
			}
		}
		world_uv_buf = [mtl_device newBufferWithBytes:f length:sizeof(float) * 6 * (NSUInteger)tri_count options:MTLResourceStorageModeShared];
		world_uv_buf.label = @"world uv";
		free(f);
		printf("shadow: %d of %d world triangles are on cut-out textures and take an alpha test\n", n, tri_count);
	}
}

void render_metal_mark_world_moving(int first, int count) {
	if (!mtl_device || world_accel_tris <= 0 || first < 0 || count <= 0 || first + count > world_accel_tris) {
		return;
	}
	if (!world_moving) {
		world_moving = [mtl_device newBufferWithLength:(NSUInteger)world_accel_tris options:MTLResourceStorageModeShared];
		memset(world_moving.contents, 0, (size_t)world_accel_tris);
	}
	memset((uint8_t *)world_moving.contents + first, 1, (size_t)count);
}

// Rebuilds the sky tables if they are stale and then bakes the volume against
// them, in one command buffer of its own, waited on. The tables are encoded
// through frame_cb, so it is pointed at this buffer for the duration.
// THE BAKE OFF THE FRAME (17 Oct): see gi_vol_back. A scrubbed clock's
// rebake is encoded a slab of probes at a time into each frame's own command
// buffer - about GI_SLICE_PROBES a frame, a few milliseconds of GPU, a tunnel
// box's probes counted three times over - into the back set, the dilations
// between passes sliced the same way at five times the probes (in one frame
// each they were 65 ms hitches), and the sets are swapped as the last dilation
// is encoded. A second command queue was tried
// first and did not help: the bake's few huge dispatches held the GPU and the
// frames behind them waited just the same (MEASURED, the settle frame 1,019 and
// 1,101 ms against 1,077-1,319 waited on). If the sun moves again before it is
// done, it is dropped and begins afresh once the clock stands still.
#define GI_SLICE_PROBES 20000
static int gi_slice_probes = GI_SLICE_PROBES;
// THE SLICE FOLLOWS A GPU BUDGET (23 Oct). A fixed 20,000 probes a frame
// cost about 3.5 ms on the laptop when the bake traced the circuit alone,
// and 2.2x that once the hills joined the ray structure - and the
// timedemo's day, a step every six to eight seconds, kept it running
// nearly the whole race (the author: "it can drop from 80's to crawl to 30's").
// The probes a frame are now sized from a MEASUREMENT: the race's first
// bake pass is waited on alone on the GPU, so its time over its probe
// slots is this machine's cost per probe for this circuit and this ray
// structure, and the slice is GI_SLICE_MS of that. Tried first and removed:
// each slab in a command buffer of its own, its GPU span read on
// completion and the next slab steered by it - the span of a small buffer
// is mostly the GPU's overlap with the frame before it (a 2,000-probe slab
// read 6-7 ms), so the controller shrank the slice to its floor and the
// bake took five times as long. WIPEOUT_GI_SLICE_MS sets the target;
// WIPEOUT_GI_SLICE fixes the probes a frame instead.
#define GI_SLICE_MS 3.0f
#define GI_BOUNCE_COST 1.6
static float gi_slice_ms = GI_SLICE_MS;
static double gi_slot_us = 0.0;   // the last waited-on bake: microseconds a probe slot
static struct {
	bool on;
	int pass, grid, z;
	bool dilate;
	metal_gi_params_t gp, gpb[GI_DETAIL_MAX];
	metal_gi_boxes_t boxes_prev;
	int nb;
	unsigned gen;
	float e_open;
	double t0;
	int frames;
} gip;

// One grid's bake for one pass, layers z0 .. z0 + zn of it, into `tv`/`tdv`'s
// raw set (gi_raw / gi_draw), reading the previous pass from tv/tdv.
static void gi_encode_bake(id<MTLCommandBuffer> cb, metal_gi_params_t *grid_p, int b, int pass, int z0, int zn,
                           id<MTLTexture> __strong *tv, id<MTLTexture> __strong *tdv, int nb,
                           const metal_gi_boxes_t *boxes_prev, const metal_gi_params_t *gp) {
	grid_p->dims[3] = (float)pass;
	grid_p->bake[3] = (float)z0;
	id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
	enc.label = (b < 0) ? (pass ? @"gi bake, second bounce" : @"gi bake")
	                    : (pass ? @"gi fine bake, second bounce" : @"gi fine bake");
	[enc setComputePipelineState:pipeline_gi_bake];
	[enc setAccelerationStructure:world_accel atBufferIndex:0];
	[enc setBuffer:world_accel_verts offset:0 atIndex:1];
	[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	[enc setBytes:grid_p length:sizeof(*grid_p) atIndex:3];
	[enc setBuffer:(gi_tri_albedo_ready ? gi_tri_albedo : gi_tri_albedo_placeholder) offset:0 atIndex:4];
	[enc setTexture:sky_view_lut atIndex:0];
	[enc setTexture:sky_transmittance_lut atIndex:1];
	[enc setTexture:sky_irradiance_lut atIndex:2];
	for (int i = 0; i < 4; i++) {
		[enc setTexture:((b < 0) ? gi_raw[i] : gi_draw[i]) atIndex:3 + i];
		[enc setTexture:(pass ? tv[i] : gi_placeholder) atIndex:7 + i];
		[enc setTexture:((pass && nb > 0) ? tdv[i] : gi_placeholder) atIndex:11 + i];
	}
	[enc setBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:5];
	[enc setBuffer:(nb > 0 ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:6];
	[enc setBytes:boxes_prev length:sizeof(*boxes_prev) atIndex:7];
	[enc setBytes:gp length:sizeof(*gp) atIndex:8];
	[enc setBuffer:(gi_lamps_buf ? gi_lamps_buf : gi_tri_albedo_placeholder) offset:0 atIndex:9];
	[enc setBuffer:(gi_lamp_grid_buf ? gi_lamp_grid_buf : gi_tri_albedo_placeholder) offset:0 atIndex:10];
	{
		float has_grid = gi_lamp_grid_buf ? 1.0f : 0.0f;
		[enc setBytes:&has_grid length:sizeof(has_grid) atIndex:11];
	}
	[enc setSamplerState:sampler_lut atIndex:0];
	[enc dispatchThreads:MTLSizeMake((NSUInteger)grid_p->dims[0], (NSUInteger)grid_p->dims[1], (NSUInteger)zn)
	 threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
	[enc endEncoding];
	grid_p->bake[3] = 0.0f;
}

static void gi_encode_dilate(id<MTLCommandBuffer> cb, metal_gi_params_t *grid_p, int b, int z0, int zn,
                             id<MTLTexture> __strong *tv, id<MTLTexture> __strong *tdv) {
	grid_p->bake[3] = (float)z0;
	id<MTLComputeCommandEncoder> den = [cb computeCommandEncoder];
	den.label = (b < 0) ? @"gi dilate" : @"gi fine dilate";
	[den setComputePipelineState:pipeline_gi_dilate];
	[den setBytes:grid_p length:sizeof(*grid_p) atIndex:3];
	for (int i = 0; i < 4; i++) {
		[den setTexture:((b < 0) ? gi_raw[i] : gi_draw[i]) atIndex:i];
		[den setTexture:((b < 0) ? tv[i] : tdv[i]) atIndex:4 + i];
	}
	[den dispatchThreads:MTLSizeMake((NSUInteger)grid_p->dims[0], (NSUInteger)grid_p->dims[1], (NSUInteger)zn)
	 threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
	[den endEncoding];
	grid_p->bake[3] = 0.0f;
}

// The progressive bake's share of this frame, into frame_cb before the scene
// pass opens; the swap as its last dilation is encoded.
static void gi_progress(void) {
	if (!gip.on || !frame_cb) {
		return;
	}
	if (gip.gen != gi_sun_gen) {
		gip.on = false;   // the sun moved: begun again once it stands still
		if (gpu_passes_on) {
			printf("gi: rebake dropped at pass %d%s after %d frames (%.0f ms); %d probes a frame\n",
				gip.pass, gip.dilate ? " (dilating)" : "", gip.frames, (platform_now() - gip.t0) * 1000.0, gi_slice_probes);
		}
		return;
	}
	gip.frames++;
	id<MTLCommandBuffer> cb = frame_cb;
	if (gi_slice_ms > 0.0f && gi_slot_us > 0.0) {
		// A bounce pass reads the volume at every hit, and MEASURED on
		// Altima it costs about 1.6x the first pass's per probe (the first
		// pass's rate held Karbonis at 58-60 fps and let Altima dip to
		// 43-53 in its rebakes).
		double per_slot = gi_slot_us * (gip.pass > 0 ? GI_BOUNCE_COST : 1.0);
		gi_slice_probes = clamp((int)(gi_slice_ms * 1000.0 / per_slot), 2000, 400000);
	}
	int budget = gi_slice_probes;
	while (budget > 0 && gip.on) {
		if (gip.dilate) {
			// A dilation slab costs about a fifth of a bake slab's probes.
			metal_gi_params_t *grid_p = (gip.grid < 0) ? &gip.gp : &gip.gpb[gip.grid];
			int dz = (int)grid_p->dims[2];
			int layer = max(1, (int)grid_p->dims[0] * (int)grid_p->dims[1]);
			int zn = clamp(budget * 5 / layer, 1, dz - gip.z);
			gi_encode_dilate(cb, grid_p, gip.grid, gip.z, zn, gi_vol_back, gi_dvol_back);
			budget -= zn * layer / 5;
			gip.z += zn;
			if (gip.z < dz) {
				continue;
			}
			gip.z = 0;
			gip.grid++;
			if (gip.grid < gip.nb) {
				continue;
			}
			gip.dilate = false;
			gip.pass++;
			gip.grid = -1;
			gip.z = 0;
			if (gip.pass >= gi_passes) {
				for (int i = 0; i < 4; i++) {
					id<MTLTexture> t = gi_vol[i];
					gi_vol[i] = gi_vol_back[i];
					gi_vol_back[i] = t;
					t = gi_dvol[i];
					gi_dvol[i] = gi_dvol_back[i];
					gi_dvol_back[i] = t;
				}
				gip.on = false;
				gi_bake_ms = (platform_now() - gip.t0) * 1000.0;
				gi_ready = true;
				gi_detail_ready = gip.nb > 0;
				if (gip.e_open > 0.0f) {
					gi_bake_e_open = gip.e_open;
				} else {
					gi_meter_after_bake = true;
				}
				meter_dirty = true;
				gi_scrub_pending = false;
				gi_dirty = false;
				printf("gi: baked %d probes and %d fine over %d frames (%.0f ms), swapped in; %d probes a frame\n",
					gi_dims.x * gi_dims.y * gi_dims.z, gi_detail_probes, gip.frames, gi_bake_ms, gi_slice_probes);
			}
			continue;
		}
		metal_gi_params_t *grid_p = (gip.grid < 0) ? &gip.gp : &gip.gpb[gip.grid];
		gip.boxes_prev.info[0] = gip.pass ? (float)gip.nb : 0.0f;
		int dz = (int)grid_p->dims[2];
		// A tunnel box's probe costs about three coarse ones (MEASURED: its
		// slabs ran 30-54 ms a frame at the coarse rate) - every lamp near it
		// is sampled on purpose.
		int weight = gip.grid < 0 ? 1 : 3;
		int layer = max(1, (int)grid_p->dims[0] * (int)grid_p->dims[1]) * weight;
		int zn = clamp(budget / layer, 1, dz - gip.z);
		gi_encode_bake(cb, grid_p, gip.grid, gip.pass, gip.z, zn, gi_vol_back, gi_dvol_back, gip.nb, &gip.boxes_prev, &gip.gp);
		budget -= zn * layer;
		gip.z += zn;
		if (gip.z >= dz) {
			gip.grid++;
			gip.z = 0;
			if (gip.grid >= gip.nb) {
				gip.dilate = true;
				gip.grid = -1;
			}
		}
	}
}

static void gi_bake_now(void) {
	if (!device_supports_rt || !world_accel || !gi_vol[0]) {
		return;
	}
	// Off the frame only for a scrubbed clock's rebake, with a volume to show
	// meanwhile; one bake at a time.
	bool progressive = gi_async_enabled && gi_ready && sun_free && gi_vol_back[0] && frame_cb;
	if (gip.on) {
		return;
	}
	@autoreleasepool {
		id<MTLCommandBuffer> saved = frame_cb;
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		cb.label = @"gi bake";
		frame_cb = cb;
		if (sky_luts_dirty) {
			sky_rebuild_luts();
		}
		frame_cb = saved;

		// Night-only lamps (the corridor's street lamps) come and go with the
		// sun: the list is made again whenever they have changed state.
		if (gi_lamps_follow_sun() && (int)render_metal_headlamps() != gi_lamps_lit_built) {
			gi_tri_albedo_dirty = true;
		}
		if (gi_tri_albedo_dirty) {
			gi_build_tri_albedo();
		}
		bool seen = gi_seen_enabled && (gi_vis_ready || gi_vis_dirty);
		metal_gi_params_t gp = {
			{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			// w: +1 when the per-triangle table is there to be read, +2 when
			// the volume is read only from probes that can see the point.
			{ gi_albedo.x * gi_albedo_scale, gi_albedo.y * gi_albedo_scale, gi_albedo.z * gi_albedo_scale,
			  (gi_tri_albedo_ready ? 1.0f : 0.0f) + (seen ? 2.0f : 0.0f) + (gi_sky_tail ? 0.0f : 8.0f)
			  + (gi_exact_enabled ? 16.0f : 0.0f) },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			{ (float)gi_dirs, gi_sun_cap ? 1.0f : 0.0f, (float)(gi_lamps_buf ? gi_lamps_n : 0), 0.0f },
		};
		MTLSize grid = MTLSizeMake(gi_dims.x, gi_dims.y, gi_dims.z);
		MTLSize tg = MTLSizeMake(8, 4, 4);

		// The tunnel boxes, each its own grid in the fine atlas.
		int nb = (int)gi_boxes.info[0];
		metal_gi_params_t gpb[GI_DETAIL_MAX];
		for (int b = 0; b < nb; b++) {
			gpb[b] = gp;
			memcpy(gpb[b].origin, gi_boxes.origin[b], sizeof(gpb[b].origin));
			gpb[b].dims[0] = gi_boxes.dims[b][0];
			gpb[b].dims[1] = gi_boxes.dims[b][1];
			gpb[b].dims[2] = gi_boxes.dims[b][2];
			gpb[b].atlas[0] = (float)gi_datlas[0];
			gpb[b].atlas[1] = (float)gi_datlas[1];
			gpb[b].atlas[2] = (float)gi_datlas[2];
			gpb[b].atlas[3] = gi_boxes.dims[b][3];
		}
		if (nb > 0 && gi_detail_fresh) {
			// Uninitialised private memory, and texels no box writes: zero it
			// all, or filtering beside them could pull in a NaN.
			for (int set = 0; set < 3; set++) {
				if (set == 2 && !gi_dvol_back[0]) {
					continue;
				}
				id<MTLComputeCommandEncoder> cen = [cb computeCommandEncoder];
				cen.label = @"gi fine atlas clear";
				[cen setComputePipelineState:pipeline_gi_clear];
				for (int i = 0; i < 4; i++) {
					[cen setTexture:(set == 2 ? gi_dvol_back[i] : set ? gi_dvol[i] : gi_draw[i]) atIndex:i];
				}
				[cen dispatchThreads:MTLSizeMake(gi_datlas[0], gi_datlas[1], gi_datlas[2]) threadsPerThreadgroup:tg];
				[cen endEncoding];
			}
			for (int b = 0; b < nb; b++) {
				id<MTLComputeCommandEncoder> ven = [cb computeCommandEncoder];
				ven.label = @"gi fine visibility";
				[ven setComputePipelineState:pipeline_gi_visibility];
				[ven setAccelerationStructure:world_accel atBufferIndex:0];
				[ven setBytes:&gpb[b] length:sizeof(gpb[b]) atIndex:3];
				[ven setBuffer:gi_dvis_buf offset:0 atIndex:4];
				[ven dispatchThreads:MTLSizeMake((NSUInteger)gpb[b].dims[0], (NSUInteger)gpb[b].dims[1], (NSUInteger)gpb[b].dims[2])
				 threadsPerThreadgroup:tg];
				[ven endEncoding];
			}
			gi_detail_fresh = false;
		}

		// The probes' sight lines, once per race, ahead of both passes.
		if (gi_vis_dirty) {
			id<MTLComputeCommandEncoder> ven = [cb computeCommandEncoder];
			ven.label = @"gi visibility";
			[ven setComputePipelineState:pipeline_gi_visibility];
			[ven setAccelerationStructure:world_accel atBufferIndex:0];
			[ven setBytes:&gp length:sizeof(gp) atIndex:3];
			[ven setBuffer:gi_vis_buf offset:0 atIndex:4];
			[ven dispatchThreads:grid threadsPerThreadgroup:tg];
			[ven endEncoding];
			gi_vis_dirty = false;
			gi_vis_ready = true;
		}

		if (progressive) {
			// The sky tables are this sun's once this command buffer has run:
			// commit it now (it holds only them), ahead of the frame's.
			[cb commit];
			gip.on = true;
			gip.pass = 0;
			gip.grid = -1;
			gip.z = 0;
			gip.dilate = false;
			gip.gp = gp;
			memcpy(gip.gpb, gpb, sizeof(gpb));
			gip.boxes_prev = gi_boxes;
			gip.nb = nb;
			gip.gen = gi_sun_gen;
			gip.e_open = meter_e_open_last;
			gip.t0 = platform_now();
			gip.frames = 0;
			gi_dirty = false;
			return;
		}

		// TWO PASSES. The first bounces the sun and the open sky; the second
		// bounces the sun and the FIRST PASS'S VOLUME, read at each hit, so a
		// wall in shadow is lit by the sunlit wall opposite - which is the light
		// a canyon actually has. Each pass is dilated before the next reads it.
		//
		// The coarse volume and every tunnel box are baked in the same pass,
		// all reading the previous pass through gi_scene, and only then
		// dilated - so a box's second bounce reads the coarse volume's FIRST
		// pass and the coarse volume's reads the boxes', never a half-done one.
		metal_gi_boxes_t boxes_prev = gi_boxes;
		bool start_async = gi_start_async && gi_async_enabled && gi_vol_back[0] && frame_cb && gi_passes > 1
			&& (nb == 0 || gi_dvol_back[0]);
		int passes_now = start_async ? 1 : gi_passes;
		// What has been encoded so far - the tables, the clears, the sight
		// lines - goes first in a buffer of its own, so the passes below are
		// timed alone: their time over their probe slots sizes the
		// progressive bake's slice (gi_slot_us).
		[cb commit];
		cb = [mtl_queue commandBuffer];
		cb.label = @"gi bake passes";
		for (int pass = 0; pass < passes_now; pass++) {
			gp.dims[3] = (float)pass;
			// Pass 0 reads no volume; pass 1 reads pass 0's, boxes included.
			boxes_prev.info[0] = pass ? (float)nb : 0.0f;
			for (int b = -1; b < nb; b++) {
				metal_gi_params_t *grid_p = (b < 0) ? &gp : &gpb[b];
				gi_encode_bake(cb, grid_p, b, pass, 0, (int)grid_p->dims[2], gi_vol, gi_dvol, nb, &boxes_prev, &gp);
			}
			for (int b = -1; b < nb; b++) {
				metal_gi_params_t *grid_p = (b < 0) ? &gp : &gpb[b];
				gi_encode_dilate(cb, grid_p, b, 0, (int)grid_p->dims[2], gi_vol, gi_dvol);
			}
		}

		if (start_async) {
			// The first pass, dilated, into the back set too: the bounce
			// passes read it from there while the frames read the front.
			id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
			be.label = @"gi first pass to the back set";
			for (int i = 0; i < 4; i++) {
				[be copyFromTexture:gi_vol[i] toTexture:gi_vol_back[i]];
				if (nb > 0) {
					[be copyFromTexture:gi_dvol[i] toTexture:gi_dvol_back[i]];
				}
			}
			[be endEncoding];
		}
		double t0 = platform_now();
		[cb commit];
		[cb waitUntilCompleted];
		gi_bake_ms = (platform_now() - t0) * 1000.0;
		// The slots those passes cost, as gi_progress counts them: a fine
		// probe three coarse ones, a dilation a fifth of a pass.
		double slots = (double)passes_now * ((double)gi_dims.x * gi_dims.y * gi_dims.z + 3.0 * gi_detail_probes) * 1.2;
		gi_slot_us = gi_bake_ms * 1000.0 / max(slots, 1.0);
		gi_dirty = false;
		gi_ready = true;
		gi_detail_ready = nb > 0;
		// A new volume is new ambient for the meter to read.
		meter_dirty = true;
		gi_meter_after_bake = true;
		gi_scrub_pending = false;
		printf("gi: baked %d probes and %d fine in %.0f ms%s; %.3f us a probe slot\n", gi_dims.x * gi_dims.y * gi_dims.z, gi_detail_probes, gi_bake_ms,
			start_async ? " (the first pass; the bounces follow over the frames)" : "", gi_slot_us);
		if (start_async) {
			gip.on = true;
			gip.pass = 1;
			gip.grid = -1;
			gip.z = 0;
			gip.dilate = false;
			gip.gp = gp;
			memcpy(gip.gpb, gpb, sizeof(gpb));
			gip.boxes_prev = gi_boxes;
			gip.nb = nb;
			gip.gen = gi_sun_gen;
			gip.e_open = 0.0f;   // the meter reads the finished volume at the swap
			gip.t0 = platform_now();
			gip.frames = 0;
		}
	}
}

// The exposure meter's inputs, read back once per sun change or bake: the sun
// and the open sky as a horizontal card sees them, and every probe's up-facing
// irradiance. Its own command buffer, waited on, exactly like the bake - a
// sun change is allowed one longer frame, and waiting is what makes the
// readings exist before the first frame that meters with them. The sky tables
// are rebuilt here first if they are stale, for the same reason gi_bake_now
// does it.
// AT NIGHT THE TUNNEL'S EXPOSURE IS A CEILING, NOT A TARGET (ARRIDOS_POLISH
// 8a, as the plan put it). By day the lamps' EV 2.5 sits within a stop of the
// open air either side, and whatever the light does inside, daylight floods
// the mouths. At night the open air is metered near EV -4 and the only light
// in a tunnel is its lamps - so where a stretch has none, 2.5 exposes it as
// black. MEASURED on the mine's exit (WIPEOUT_EXPOSURE_DEBUG): the light ahead
// fell from EV -0.5 among the lamps to -8.8 over the unlit last stretch while
// the target held 2.5, and nine-tenths of a second of frames were 94-96%
// black before the exit snapped it to -4.4.
//
// So at night 2.5 is only the most a tunnel is exposed at: below it, the
// exposure follows the light the meter reads ahead, offset by
// night_tunnel_offset - the gap between that reading and 2.5 among the
// lamps, generous enough that the lamp-to-lamp dips (to EV -3.3) never move
// it - and never below the night's own mood. Raising the cap instead (the
// tunnel exposed a few stops above the mood throughout) was tried and blew
// the lamp-lit floor out to orange. WIPEOUT_NIGHT_TUNNEL_OFFSET.
// A circuit's day bias darkens its tunnels as well (render_set_exposure_bias):
// at EV 2.5 Korodera's brick tunnels measured median luma 32-39 and p90 91-99
// against stock's 18 and 55 - the circuit is exposed a stop under everywhere.
static float exposure_bias = 0.0f;
static float exposure_bias_night = 0.0f;

static float tunnel_ev_now(float here_ev) {
	if (sun_is_moon()) {
		return clamp(here_ev + night_tunnel_offset, exposure_mood_ev, exposure_tunnel_ev_night);
	}
	return exposure_tunnel_ev + exposure_bias;
}

// The MOOD from the open-ground reading. By day, exposure_compensation of the
// change from the noon pivot. At night a different rule, because the reading
// is 9 stops down: a share of that would leave the night as bright as a dusk,
// and the moon is not a low sun. So the night is exposed night_under stops
// darker than its own incident reading, whatever the moon's scale - the
// photographer's rule, and the one that makes a night look like one.
// And a circuit's own bias on top (render_set_exposure_bias): Korodera's smog
// is an overcast, and an overcast metered as a grey card is a bright one -
// its sky five times the card and clipped white, the sun lost in it. The
// 1995 sky is a dark ochre; the circuit is exposed darker by its pack.
// At night a bias of its own: the smog hides the moon, and the meter, reading
// 1.2 stops less light, opened the exposure until the headlamps blew the road
// and the barrier paint out white (11 Oct). A smoggy night is exposed as a
// clear one would be.

static float exposure_mood_from(float raw) {
	if (sun_is_moon()) {
		return raw + night_under + exposure_bias_night;
	}
	return EXPOSURE_PIVOT_EV + exposure_compensation * (raw - EXPOSURE_PIVOT_EV) + exposure_bias;
}

void render_metal_set_exposure_bias(float day, float night) {
	if (getenv("WIPEOUT_AUTOPILOT") && getenv("WIPEOUT_EXPOSURE_BIAS")) {
		sscanf(getenv("WIPEOUT_EXPOSURE_BIAS"), "%f,%f", &day, &night);
	}
	exposure_bias = day;
	exposure_bias_night = night;
}

// While the clock is scrubbed the meter does not WAIT for its readback (19 Oct:
// in the cinematic timedemo every scrubbed frame stalled 50-70 ms on it - the
// wait drains every frame queued ahead of it). It commits, and the next frame
// reads the result once the GPU has finished: a frame late, under an exposure
// that eases anyway.
static id<MTLCommandBuffer> meter_pending_cb;
static bool meter_pending_probes, meter_pending_fine;
static void meter_read_results(bool probes, bool fine, double ms);

static void meter_measure_now(void) {
	if (meter_pending_cb) {
		if (meter_pending_cb.status < MTLCommandBufferStatusCompleted) {
			return;   // still on the GPU: last reading stands
		}
		meter_pending_cb = nil;
		bool want = meter_dirty;
		meter_read_results(meter_pending_probes, meter_pending_fine, 0.0);
		meter_dirty = want;
		if (!meter_dirty) {
			return;
		}
	}
	@autoreleasepool {
		id<MTLCommandBuffer> saved = frame_cb;
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		cb.label = @"exposure meter";
		frame_cb = cb;
		if (sky_luts_dirty) {
			sky_rebuild_luts();
		}
		frame_cb = saved;

		id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
		enc.label = @"meter sky";
		[enc setComputePipelineState:pipeline_meter_sky];
		[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[enc setBuffer:meter_sky_buf offset:0 atIndex:4];
		[enc setTexture:sky_transmittance_lut atIndex:1];
		[enc setTexture:sky_irradiance_lut atIndex:2];
		[enc setSamplerState:sampler_lut atIndex:0];
		[enc dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
		[enc endEncoding];

		// While the clock is being scrubbed the probes are the last bake's and
		// a readback of them every frame is a stall for nothing: the sky alone.
		bool probes = gi_enabled && gi_ready && meter_probe_buf && !sun_scrubbing();
		if (probes) {
			metal_gi_params_t gp = {
				{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
				{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
				{ 0.0f, 0.0f, 0.0f, 0.0f },
				{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			};
			id<MTLComputeCommandEncoder> pen = [cb computeCommandEncoder];
			pen.label = @"meter probes";
			[pen setComputePipelineState:pipeline_meter_probes];
			[pen setBytes:&gp length:sizeof(gp) atIndex:3];
			[pen setBuffer:meter_probe_buf offset:0 atIndex:4];
			[pen setTexture:gi_vol[0] atIndex:0];
			[pen setTexture:gi_vol[1] atIndex:1];
			[pen dispatchThreads:MTLSizeMake(gi_dims.x, gi_dims.y, gi_dims.z) threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
			[pen endEncoding];
		}
		// The fine atlas whole, as one grid: the CPU lookup finds each box's
		// slab in it the way the shader does.
		bool fine = probes && gi_detail_ready && meter_fine_buf;
		if (fine) {
			metal_gi_params_t fp = {
				{ 0.0f, 0.0f, 0.0f, GI_DETAIL_CELL },
				{ (float)gi_datlas[0], (float)gi_datlas[1], (float)gi_datlas[2], 0.0f },
				{ 0.0f, 0.0f, 0.0f, 0.0f },
				{ (float)gi_datlas[0], (float)gi_datlas[1], (float)gi_datlas[2], 0.0f },
			};
			id<MTLComputeCommandEncoder> fen = [cb computeCommandEncoder];
			fen.label = @"meter fine probes";
			[fen setComputePipelineState:pipeline_meter_probes];
			[fen setBytes:&fp length:sizeof(fp) atIndex:3];
			[fen setBuffer:meter_fine_buf offset:0 atIndex:4];
			[fen setTexture:gi_dvol[0] atIndex:0];
			[fen setTexture:gi_dvol[1] atIndex:1];
			[fen dispatchThreads:MTLSizeMake(gi_datlas[0], gi_datlas[1], gi_datlas[2]) threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
			[fen endEncoding];
		}

		if (sun_scrubbing()) {
			[cb commit];
			meter_pending_cb = cb;
			meter_pending_probes = probes;
			meter_pending_fine = fine;
			return;
		}
		double t0 = platform_now();
		[cb commit];
		[cb waitUntilCompleted];
		meter_read_results(probes, fine, (platform_now() - t0) * 1000.0);
	}
}

static void meter_read_results(bool probes, bool fine, double ms) {
	{
		const float *s = (const float *)meter_sky_buf.contents;
		float sun_lum = 0.2126f * s[0] + 0.7152f * s[1] + 0.0722f * s[2];
		meter_sun_lum = sun_lum * s[3];
		meter_sky_lum = 0.2126f * s[4] + 0.7152f * s[5] + 0.0722f * s[6];
		meter_probes_valid = probes;
		meter_fine_valid = fine;
		meter_valid = true;
		meter_dirty = false;

		// The mood's own reading, printed with the calibration it implies, so
		// "NOON lands at EV 3" is something a run shows rather than asserts.
		float e_open = meter_sun_lum + meter_sky_lum * ambient_scale;
		meter_e_open_last = e_open;
		float raw = log2f(0.18f * e_open * sky_scale / (float)M_PI / exposure_card);
		exposure_mood_ev = exposure_mood_from(raw);
		// The irradiance volume's light against the sun it was baked for.
		if (gi_meter_after_bake || gi_bake_e_open <= 0.0f) {
			gi_bake_e_open = e_open;
			gi_meter_after_bake = false;
		}
		gi_light_scale = (gi_scrub_pending && gi_bake_e_open > 0.0f) ? e_open / gi_bake_e_open : 1.0f;
		if (sun_scrubbing()) {
			return;   // every frame while scrubbing: no line each
		}
		printf("exposure: %s meters EV100 %.2f on open ground, exposed at %.2f (sun %.3f x sin %.3f, open sky %.3f, card %.3f, compensation %.2f)%s, read back in %.1f ms\n",
			sun_presets[sun_preset].name, raw, exposure_mood_ev, sun_lum, s[3], meter_sky_lum, exposure_card, exposure_compensation,
			probes ? (fine ? ", with the irradiance volume and the tunnels' fine probes" : ", with the irradiance volume")
			       : ", no irradiance volume - the open sky stands in", ms);
	}
}

// One grid's trilinear: its local coordinate f (probe centres at integers),
// its probe counts, and where it sits in the buffer it was read back into.
static float meter_trilinear(const float *v, float fx, float fy, float fz, const int dims[3],
                             int ax, int ay, int zoff, float *valid) {
	fx = clamp(fx, 0.0f, (float)(dims[0] - 1));
	fy = clamp(fy, 0.0f, (float)(dims[1] - 1));
	fz = clamp(fz, 0.0f, (float)(dims[2] - 1));
	int x0 = (int)fx, y0 = (int)fy, z0 = (int)fz;
	int x1 = min(x0 + 1, dims[0] - 1), y1 = min(y0 + 1, dims[1] - 1), z1 = min(z0 + 1, dims[2] - 1);
	float tx = fx - x0, ty = fy - y0, tz = fz - z0;
	float e = 0.0f;
	*valid = 0.0f;
	for (int k = 0; k < 8; k++) {
		int xi = (k & 1) ? x1 : x0;
		int yi = (k & 2) ? y1 : y0;
		int zi = (k & 4) ? z1 : z0;
		float w = ((k & 1) ? tx : 1.0f - tx) * ((k & 2) ? ty : 1.0f - ty) * ((k & 4) ? tz : 1.0f - tz);
		size_t i = ((size_t)(zi + zoff) * ay + yi) * ax + xi;
		e += v[i * 2 + 0] * w;
		*valid += v[i * 2 + 1] * w;
	}
	return e;
}

// Trilinear, with the GPU's texel-centre and clamp-to-edge conventions, so the
// meter reads the volume where the game shader would - the coarse volume, and
// inside a tunnel box its fine probes, blended across the box's outer ring as
// gi_scene blends them. Returns the up-facing irradiance's luminance, or a
// negative number where the volume has nothing valid to say - outside it, or
// where the interpolated validity is under a half, the same test the shader
// makes.
static float meter_sample_probes(vec3_t p) {
	if (!meter_probes_valid) {
		return -1.0f;
	}
	float fx = (p.x - gi_origin.x) / gi_cell - 0.5f;
	float fy = (p.y - gi_origin.y) / gi_cell - 0.5f;
	float fz = (p.z - gi_origin.z) / gi_cell - 0.5f;
	if (fx < -0.5f || fy < -0.5f || fz < -0.5f ||
		fx > gi_dims.x - 0.5f || fy > gi_dims.y - 0.5f || fz > gi_dims.z - 0.5f) {
		return -1.0f;
	}
	int cd[3] = { gi_dims.x, gi_dims.y, gi_dims.z };
	float valid;
	float e = meter_trilinear((const float *)meter_probe_buf.contents, fx, fy, fz, cd, gi_dims.x, gi_dims.y, 0, &valid);

	if (meter_fine_valid) {
		int n = (int)gi_boxes.info[0];
		float best = 0.0f;
		int bi = -1;
		float bf[3] = { 0 };
		for (int i = 0; i < n; i++) {
			float cell = gi_boxes.origin[i][3];
			float f[3] = { (p.x - gi_boxes.origin[i][0]) / cell - 0.5f,
			               (p.y - gi_boxes.origin[i][1]) / cell - 0.5f,
			               (p.z - gi_boxes.origin[i][2]) / cell - 0.5f };
			float m = 1e30f;
			for (int a = 0; a < 3; a++) {
				m = min(m, min(f[a], gi_boxes.dims[i][a] - 1.0f - f[a]));
			}
			float w = clamp(m - 1.0f, 0.0f, 1.0f);
			if (w > best) {
				best = w;
				bi = i;
				bf[0] = f[0]; bf[1] = f[1]; bf[2] = f[2];
			}
		}
		if (bi >= 0) {
			int bd[3] = { (int)gi_boxes.dims[bi][0], (int)gi_boxes.dims[bi][1], (int)gi_boxes.dims[bi][2] };
			float dv;
			float ed = meter_trilinear((const float *)meter_fine_buf.contents, bf[0], bf[1], bf[2], bd,
			                           gi_datlas[0], gi_datlas[1], (int)gi_boxes.dims[bi][3], &dv);
			if (dv > 0.5f) {
				e = valid > 0.5f ? e + (ed - e) * best : ed;
				valid = 1.0f;
			}
		}
	}
	return valid > 0.5f ? e : -1.0f;
}

void render_metal_set_exposure_meter(const vec3_t *points, int count, float sun_open, float sun_open_here, float dt) {
	// NOT LEAVING A TUNNEL EARLY AT NIGHT (25 Oct, Phenitia Park). The road
	// ahead is averaged so a portal is anticipated, which by day moves the
	// exposure half a stop; at night it is six stops or more, and on a short
	// lamp-lit tunnel the anticipated EXIT exposed the last of the inside for
	// the moonlit road - Phenitia Park's tunnel read median luma 152 just
	// before its exit, against 39 by day. At night the meter takes the more
	// enclosed of the road ahead and the ship's own section: a mouth is still
	// anticipated, an exit only followed. WIPEOUT_NIGHT_EXIT_HOLD=0 is the old.
	if (sun_is_moon() && night_exit_hold) {
		sun_open = min(sun_open, sun_open_here);
	}
	// Held while a reference accumulates: the world is frozen, dt is zero,
	// and a snap to the target would expose the reference differently from
	// the game frame it is to be compared with.
	if (ref_active) {
		return;
	}
	if (dt <= 0.0f) {
		exposure_snap = true;
	}
	if (!exposure_auto || !meter_valid) {
		return;
	}

	// THE AMBIENT IS READ ALONG THE ROAD AHEAD, NOT AT THE CAMERA, and that is
	// a measurement. Read at the camera, the mine on Arridos pumped the
	// exposure by 1.3 EV and back inside a second at EVENING: the probes are
	// 8 m apart, the tunnel is barely taller, and dilation fills the probes
	// inside the roof from both sides of it - so a chase camera flying near
	// the roof interpolated daylight from above it, a fivefold jump in the
	// reading (0.015 to 0.077) for one stretch of tunnel. At the ship's own
	// flying height, averaged over the same stretch the sun's visibility is,
	// the leak is diluted and the ambient is anticipated along with the sun.
	float amb_open = meter_sky_lum * ambient_scale;
	float sum = 0.0f;
	int valid = 0;
	for (int i = 0; i < count; i++) {
		float probe = meter_sample_probes(points[i]);
		if (probe >= 0.0f) {
			sum += probe;
			valid++;
		}
	}
	float amb_here = valid ? (sum / valid) * ambient_scale : amb_open;
	float sun_vis = clamp(sun_open, 0.0f, 1.0f);
	float e_open = meter_sun_lum + amb_open;
	float e_here = meter_sun_lum * sun_vis + amb_here;

	// EV100 from the card: the exposure at which an 18% card lit by E renders
	// at exposure_card. The world is lit as albedo * E * sky_scale / PI.
	// The MOOD takes exposure_compensation of the change from the pivot; HERE
	// is an offset from the mood's own raw reading, taken whole but bounded,
	// because that part is the eye adapting to a tunnel rather than the time
	// of day.
	float k = 0.18f * sky_scale / (float)M_PI / exposure_card;
	float mood_raw = log2f(max(e_open * k, 1e-6f));
	float here_ev = log2f(max(e_here * k, 1e-6f));
	exposure_mood_ev = exposure_mood_from(mood_raw);
	float range = (sun_is_moon() && exposure_range_night > 0.0f && !exposure_range_forced) ? exposure_range_night : exposure_range;
	exposure_target_ev = exposure_mood_ev + clamp(here_ev - mood_raw, -range, range);
	// Inside a tunnel, the lamps' exposure (exposure_tunnel_ev, above). Zero
	// weight until half the road ahead is tunnel, all of it once none is open.
	float tunnel_w = exposure_tunnel_enabled ? clamp(1.0f - 2.0f * sun_vis, 0.0f, 1.0f) : 0.0f;
	exposure_target_ev += (tunnel_ev_now(here_ev) - exposure_target_ev) * tunnel_w;
	// INDOORS the tunnel's EV everywhere, whatever the mood (render_set_indoor):
	// the hall is lit by its lamps and the moon outside is no measure of it.
	if (indoor) {
		exposure_target_ev = exposure_tunnel_ev + exposure_bias;
	}
	// THE VECTOR LOOK IS EXPOSED FOR THE MOOD ALONE (24 Oct): its light is the
	// moon and the sky table, no volume, so a tunnel is lit as the open road
	// and must be exposed as it - at the tunnel's EV the fill went out.
	if (vector_on()) {
		exposure_target_ev = exposure_mood_ev;
	}

	float before = exposure_ev100;
	if (exposure_snap) {
		exposure_ev100 = exposure_target_ev;
		exposure_snap = false;
	}
	else {
		// Exponential on game time: 90% of any step in exposure_adapt_s,
		// whatever the frame rate, and exactly repeatable at a pinned tick.
		float rate = 1.0f - expf(-dt * 2.302585f / max(exposure_adapt_s, 0.001f));
		exposure_ev100 += (exposure_target_ev - exposure_ev100) * rate;
	}

	if (exposure_debug) {
		printf("exposure: ev %.3f (step %+.4f) target %.3f mood %.3f (raw %.3f) here %.3f  sun_open %.2f tunnel %.2f ambient %.4f from %d of %d points\n",
			exposure_ev100, exposure_ev100 - before, exposure_target_ev, exposure_mood_ev, mood_raw, here_ev,
			sun_vis, tunnel_w, amb_here, valid, count);
	}
}

static float srgb_to_linear_f(float c);
void render_metal_set_shadow_model_surfaces(int model, const uint16_t *tex, const rgba_t *col, int tri_count, int owner) {
	if (model < 0 || model >= shadow_models_len || tri_count <= 0 || !tex || !col) {
		return;
	}
	// The hull's albedo as game_shade lays it: the 1995 texel's mean under
	// the vertex colour's hue, at the hull texel's share (material_params
	// 15.z); a flat polygon its colour.
	float share = ((float *)material_params.contents)[15 * 4 + 2];
	share = share > 0.0f ? share : 1.0f;
	ship_surf_cpu = realloc(ship_surf_cpu, sizeof(float) * 4 * (size_t)(ship_surf_len + tri_count));
	shadow_model_surf_base[model] = ship_surf_len;
	shadow_model_owner[model] = owner;
	// Each triangle's object-space normal, for a reflection that hits this
	// hull (18 Oct): lit as though it faced the ray, the underside a road
	// mirrors caught a low sun or a lamp behind and printed a white hull in
	// the ship's shadow. The registered triangles are the same, in the same
	// order (object_collect_hull_triangles / _surfaces).
	const vec3_t *mv = shadow_model_verts[model]
		&& shadow_model_verts[model].length >= sizeof(vec3_t) * 3 * (NSUInteger)tri_count
		? (const vec3_t *)shadow_model_verts[model].contents : NULL;
	for (int i = 0; i < tri_count; i++) {
		float b[3] = {
			srgb_to_linear_f(min(1.0f, col[i].r / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, col[i].g / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, col[i].b / 255.0f * 2.0f)),
		};
		float *a = ship_surf_cpu + (size_t)(ship_surf_len + i) * 4;
		if (tex[i] < textures_len) {
			float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
			for (int k = 0; k < 3; k++) {
				float tint = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
				a[k] = clamp(texture_stats[tex[i]].lin[k] * tint * share, 0.0f, 0.9f);
			}
		}
		else {
			for (int k = 0; k < 3; k++) {
				a[k] = clamp(b[k] * share, 0.0f, 0.9f);
			}
		}
		// w: the normal octahedron-encoded, 16 bits of x and 15 of y, with
		// bit 31 set to say there is one (a zero-area triangle has none).
		uint32_t bits = 0;
		if (mv) {
			vec3_t e1 = vec3_sub(mv[i * 3 + 1], mv[i * 3]);
			vec3_t e2 = vec3_sub(mv[i * 3 + 2], mv[i * 3]);
			vec3_t c = vec3_cross(e1, e2);
			float cl = vec3_len(c);
			if (cl > 1e-6f) {
				float nx = c.x / cl, ny = c.y / cl, nz = c.z / cl;
				float s = fabsf(nx) + fabsf(ny) + fabsf(nz);
				float ox = nx / s, oy = ny / s;
				if (nz < 0.0f) {
					float tx = (1.0f - fabsf(oy)) * (ox >= 0.0f ? 1.0f : -1.0f);
					float ty = (1.0f - fabsf(ox)) * (oy >= 0.0f ? 1.0f : -1.0f);
					ox = tx;
					oy = ty;
				}
				uint32_t qx = (uint32_t)lroundf(clamp(ox * 0.5f + 0.5f, 0.0f, 1.0f) * 65535.0f);
				uint32_t qy = (uint32_t)lroundf(clamp(oy * 0.5f + 0.5f, 0.0f, 1.0f) * 32767.0f);
				bits = 0x80000000u | (qy << 16) | qx;
			}
		}
		memcpy(&a[3], &bits, sizeof(bits));
	}
	ship_surf_len += tri_count;
	ship_surf_dirty = true;
	frost_edges_dirty = true;
}

int render_metal_register_shadow_model(const vec3_t *verts, int tri_count) {
	if (device_supports_rt && tri_count > 0 && shadow_models_len >= SHADOW_MODELS_MAX) {
		printf("metal: the shadow model table is full (%d): a caster has none\n", SHADOW_MODELS_MAX);
	}
	if (!device_supports_rt || tri_count <= 0 || shadow_models_len >= SHADOW_MODELS_MAX) {
		return -1;
	}
	int id = shadow_models_len++;
	shadow_model_surf_base[id] = -1;
	shadow_model_owner[id] = 0;
	@autoreleasepool {
		NSUInteger bytes = sizeof(vec3_t) * (NSUInteger)tri_count * 3;
		shadow_model_verts[id] = [mtl_device newBufferWithBytes:verts length:bytes
		                                               options:MTLResourceStorageModeShared];
		shadow_model_accel[id] = accel_build(shadow_model_verts[id], tri_count);
		shadow_model_accel[id].label = [NSString stringWithFormat:@"shadow model %d", id];
	}
	return id;
}

void render_metal_set_shadow_instances(const render_shadow_instance_t *instances, int count) {
	shadow_instances_len = 0;
	for (int i = 0; i < count && shadow_instances_len < SHADOW_INSTANCES_MAX; i++) {
		if (instances[i].model >= 0 && instances[i].model < shadow_models_len) {
			shadow_instances[shadow_instances_len++] = instances[i];
		}
	}
}

void render_metal_set_scene_shadow_instances(const render_shadow_instance_t *instances, int count) {
	scene_shadow_instances_len = 0;
	for (int i = 0; i < count && scene_shadow_instances_len < SCENE_SHADOW_INSTANCES_MAX; i++) {
		if (instances[i].model >= 0 && instances[i].model < shadow_models_len) {
			scene_shadow_instances[scene_shadow_instances_len++] = instances[i];
		}
	}
}

// One instance structure over the world and everything moving on it, rebuilt
// each frame. Encoded into the frame's own command buffer BEFORE the scene's
// render encoder opens, which is the same constraint the sky tables have and
// for the same reason - a command buffer cannot have two encoders open at once.
//
// That is also why it is one frame stale: frame_prepare runs before
// game_update, so the transforms it has are the ones the last frame drew with.
static void tlas_rebuild(void) {
	if (!device_supports_rt || !world_accel) {
		return;
	}

	// The world is always instance 0, at identity. Referenced structures are
	// indexed into this array by the instance descriptors.
	NSMutableArray *refs = [NSMutableArray arrayWithObject:world_accel];
	for (int i = 0; i < shadow_models_len; i++) {
		[refs addObject:shadow_model_accel[i]];
	}
	tlas_referenced = refs;

	if (!tlas_instance_buffer) {
		tlas_instance_buffer = [mtl_device
			newBufferWithLength:sizeof(MTLAccelerationStructureInstanceDescriptor)
			                    * (2 * SHADOW_INSTANCES_MAX + SCENE_SHADOW_INSTANCES_MAX + 1)
			            options:MTLResourceStorageModeShared];
		tlas_instance_buffer.label = @"tlas instances";
	}
	MTLAccelerationStructureInstanceDescriptor *d = tlas_instance_buffer.contents;

	memset(&d[0], 0, sizeof(d[0]));
	for (int c = 0; c < 3; c++) {
		d[0].transformationMatrix.columns[c].elements[c] = 1.0f;
	}
	d[0].mask = 0xFF;
	d[0].accelerationStructureIndex = 0;
	tlas_inst_info[0] = 0xffffffffu;
	tlas_inst_info[1] = 0;

	// The ships, then the scene's moving props, after the world. A ship whose
	// shadow is cast from a smoothed height goes in TWICE: its true pose
	// (mask 2), which only its own hull's rays see - so it still shadows
	// itself exactly - and the smoothed one (mask 4), which casts on the
	// world. The shaders' RAY_TRUE / RAY_GROUND pick between them.
	int n = 1;
	for (int i = 0; i < shadow_instances_len + scene_shadow_instances_len; i++) {
		const render_shadow_instance_t *inst = i < shadow_instances_len
			? &shadow_instances[i] : &scene_shadow_instances[i - shadow_instances_len];
		bool split = vec3_len(inst->shadow_offset) > 0.5f || inst->has_shadow_rot;
		for (int copy = 0; copy < (split ? 2 : 1); copy++) {
			MTLAccelerationStructureInstanceDescriptor *e = &d[n++];
			memset(e, 0, sizeof(*e));
			// mat4_t is column-major and MTLPackedFloat4x3 is four columns of
			// three rows, so this is a straight copy of the first three rows of
			// each column - the fourth row of a rigid transform is (0,0,0,1)
			// and the format does not store it.
			const float *m = inst->transform.m;
			for (int c = 0; c < 4; c++) {
				for (int r = 0; r < 3; r++) {
					e->transformationMatrix.columns[c].elements[r] = m[c * 4 + r];
				}
			}
			if (copy == 1) {
				if (inst->has_shadow_rot) {
					for (int c = 0; c < 3; c++) {
						for (int r = 0; r < 3; r++) {
							e->transformationMatrix.columns[c].elements[r] = inst->shadow_rot[c * 4 + r];
						}
					}
				}
				e->transformationMatrix.columns[3].elements[0] += inst->shadow_offset.x;
				e->transformationMatrix.columns[3].elements[1] += inst->shadow_offset.y;
				e->transformationMatrix.columns[3].elements[2] += inst->shadow_offset.z;
			}
			e->mask = split ? (copy == 0 ? 0x02 : 0x04) : 0xFF;
			e->accelerationStructureIndex = (uint32_t)(inst->model + 1);
			if (n - 1 < (int)(sizeof(tlas_inst_info) / sizeof(tlas_inst_info[0]) / 2)) {
				int sb = shadow_model_surf_base[inst->model];
				tlas_inst_info[(n - 1) * 2] = sb >= 0 ? (uint32_t)sb : 0xffffffffu;
				tlas_inst_info[(n - 1) * 2 + 1] = (uint32_t)shadow_model_owner[inst->model];
			}
		}
	}

	MTLInstanceAccelerationStructureDescriptor *desc =
		[MTLInstanceAccelerationStructureDescriptor descriptor];
	desc.instancedAccelerationStructures = tlas_referenced;
	desc.instanceCount = n;
	desc.instanceDescriptorBuffer = tlas_instance_buffer;

	MTLAccelerationStructureSizes sizes = [mtl_device accelerationStructureSizesWithDescriptor:desc];
	if (!scene_tlas || scene_tlas.size < sizes.accelerationStructureSize) {
		scene_tlas = [mtl_device newAccelerationStructureWithSize:sizes.accelerationStructureSize];
		scene_tlas.label = @"scene";
	}
	if (!tlas_scratch || tlas_scratch.length < sizes.buildScratchBufferSize) {
		tlas_scratch = [mtl_device newBufferWithLength:max(sizes.buildScratchBufferSize, (NSUInteger)16)
		                                       options:MTLResourceStorageModePrivate];
	}

	// Once in frame_prepare and again, as drawn, after the prepass.
	id<MTLAccelerationStructureCommandEncoder> enc = gpu_ts_accel(frame_cb, gbuffer_readable ? GPU_PASS_TLAS2 : GPU_PASS_TLAS);
	enc.label = @"scene tlas";
	[enc buildAccelerationStructure:scene_tlas descriptor:desc scratchBuffer:tlas_scratch scratchBufferOffset:0];
	[enc endEncoding];
	tlas_ready = true;
}

// ---------------------------------------------------------------------------
// the sky

// Defined below, with the game pass's other bindings. Declared here because the
// sky pass has to put them all back when it is done.
static void bind_game_resources(id<MTLRenderCommandEncoder> enc);
// THE BILLBOARD DIRECTOR CAM (18 Oct): the world from a TV camera, drawn at
// director_w x director_h before the prepass, for a few billboards to show.
// The target's size and whether the sun's shadow is traced in the pass: the
// billboards take 320x180 without (the rays were most of the pass's cost);
// the replay's picture in picture asks for a third of the screen with
// (render_metal_director_configure).
static int director_w = 320, director_h = 180;
static bool director_shadows = false;
static id<MTLTexture> director_color, director_depth;
static bool director_ready = false;   // the feed holds a frame (last frame's or this one's)
// The billboards' feeds (feed_list_note, render_metal_set_feed).
#define FEED_LIST_MAX 8
typedef struct {
	float rect[FEED_LIST_MAX][4];
	float state[FEED_LIST_MAX][4];
	float info[4];
} feed_list_t;
_Static_assert(sizeof(feed_list_t) == 272, "feed_list must match the shader's");
static feed_list_t feed_list_cur, feed_list_prev;
static bool in_director = false;
// The tonemap pass's uniforms as last filled (tonemap_fs's grade_uniforms),
// for the inset (render_metal_draw_inset).
typedef struct { float p[4]; float g[4]; float c[4]; float lens[4]; float film[4]; float gain[4]; float shade[4]; float wide[4]; } tonemap_gu_t;
static tonemap_gu_t last_gu;
static bool last_gu_valid = false;

// THE CLOUDS' NOISE: 256x256, tiling, made once at boot from an integer hash
// (no rand() - the game's random numbers must not move). R the cumulus base, a
// Worley-and-value blend whose cells read as heaps; G a finer value fBm that
// erodes their edges and streaks the cirrus. Mipmapped, so a layer seen at a
// grazing angle near the horizon filters rather than sparkles.
static uint32_t cloud_hash(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du;
	x ^= x >> 15; x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

static float cloud_lattice(int x, int y, int period, uint32_t seed) {
	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	return (float)(cloud_hash((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ seed) >> 8) * (1.0f / 16777216.0f);
}

static float cloud_value(float x, float y, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y);
	float fx = x - ix, fy = y - iy;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	float a = cloud_lattice(ix, iy, period, seed), b = cloud_lattice(ix + 1, iy, period, seed);
	float c = cloud_lattice(ix, iy + 1, period, seed), d = cloud_lattice(ix + 1, iy + 1, period, seed);
	return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
}

static float cloud_worley(float x, float y, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y);
	float best = 9.0f;
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			int cx = ix + dx, cy = iy + dy;
			float px = cx + cloud_lattice(cx, cy, period, seed);
			float py = cy + cloud_lattice(cx, cy, period, seed ^ 0x9e3779b9u);
			float d = (px - x) * (px - x) + (py - y) * (py - y);
			best = fminf(best, d);
		}
	}
	return sqrtf(best);
}

static void cloud_noise_make(void) {
	const int n = 256;
	uint8_t *px = malloc((size_t)n * n * 4);
	for (int y = 0; y < n; y++) {
		for (int x = 0; x < n; x++) {
			float u = (float)x / n, v = (float)y / n;
			// The base: inverted Worley at 6 cells a tile, softened by a value
			// fBm, so a cell is a heap and not a polygon.
			float w = 1.0f - fminf(cloud_worley(u * 6.0f, v * 6.0f, 6, 11u) * 1.2f, 1.0f);
			float f = 0.0f, amp = 0.5f;
			int period = 4;
			for (int o = 0; o < 4; o++) {
				f += amp * cloud_value(u * period, v * period, period, 23u + o);
				amp *= 0.5f;
				period *= 2;
			}
			float base = fminf(fmaxf(0.55f * w + 0.6f * f - 0.05f, 0.0f), 1.0f);
			float g = 0.0f;
			amp = 0.5f;
			period = 16;
			for (int o = 0; o < 3; o++) {
				g += amp * cloud_value(u * period, v * period, period, 101u + o);
				amp *= 0.5f;
				period *= 2;
			}
			g = fminf(fmaxf(g / 0.875f, 0.0f), 1.0f);
			uint8_t *p = px + ((size_t)y * n + x) * 4;
			p[0] = (uint8_t)(base * 255.0f + 0.5f);
			p[1] = (uint8_t)(g * 255.0f + 0.5f);
			p[2] = 0;
			p[3] = 255;
		}
	}
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
		width:n height:n mipmapped:YES];
	td.usage = MTLTextureUsageShaderRead;
	td.storageMode = MTLStorageModeShared;
	cloud_noise = [mtl_device newTextureWithDescriptor:td];
	cloud_noise.label = @"cloud noise";
	[cloud_noise replaceRegion:MTLRegionMake2D(0, 0, n, n) mipmapLevel:0 withBytes:px bytesPerRow:n * 4];
	free(px);
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
	[be generateMipmapsForTexture:cloud_noise];
	[be endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
}

// 3D tiling value noise and Worley noise for the deck (integer hashes, no
// rand(): the same textures every boot).
static float cloud_lat3(int x, int y, int z, int period, uint32_t seed) {
	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	z = ((z % period) + period) % period;
	return (float)(cloud_hash((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u ^ seed) >> 8) * (1.0f / 16777216.0f);
}

static float cloud_value3(float x, float y, float z, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
	float fx = x - ix, fy = y - iy, fz = z - iz;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	fz = fz * fz * (3.0f - 2.0f * fz);
	float v[2];
	for (int k = 0; k < 2; k++) {
		float a = cloud_lat3(ix, iy, iz + k, period, seed), b = cloud_lat3(ix + 1, iy, iz + k, period, seed);
		float c = cloud_lat3(ix, iy + 1, iz + k, period, seed), d = cloud_lat3(ix + 1, iy + 1, iz + k, period, seed);
		v[k] = (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
	}
	return v[0] * (1 - fz) + v[1] * fz;
}

static float cloud_worley3(float x, float y, float z, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
	float best = 9.0f;
	for (int dz = -1; dz <= 1; dz++) {
		for (int dy = -1; dy <= 1; dy++) {
			for (int dx = -1; dx <= 1; dx++) {
				int cx = ix + dx, cy = iy + dy, cz = iz + dz;
				float px = cx + cloud_lat3(cx, cy, cz, period, seed);
				float py = cy + cloud_lat3(cx, cy, cz, period, seed ^ 0x9e3779b9u);
				float pz = cz + cloud_lat3(cx, cy, cz, period, seed ^ 0x7f4a7c15u);
				float d = (px - x) * (px - x) + (py - y) * (py - y) + (pz - z) * (pz - z);
				best = fminf(best, d);
			}
		}
	}
	return fminf(sqrtf(best), 1.0f);
}

// Worley fBm, inverted (1 at a cell's heart): three octaves at f, 2f, 4f.
static float cloud_wfbm3(float u, float v, float w, int f, uint32_t seed) {
	return 0.625f * (1.0f - cloud_worley3(u * f, v * f, w * f, f, seed))
	     + 0.25f * (1.0f - cloud_worley3(u * f * 2, v * f * 2, w * f * 2, f * 2, seed + 1))
	     + 0.125f * (1.0f - cloud_worley3(u * f * 4, v * f * 4, w * f * 4, f * 4, seed + 2));
}

static id<MTLTexture> cloud_tex3d(int n, MTLPixelFormat fmt, int bpp, const uint8_t *px, NSString *label) {
	MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
	td.textureType = MTLTextureType3D;
	td.pixelFormat = fmt;
	td.width = td.height = td.depth = n;
	td.usage = MTLTextureUsageShaderRead;
	td.storageMode = MTLStorageModeShared;
	id<MTLTexture> t = [mtl_device newTextureWithDescriptor:td];
	t.label = label;
	if (px) {
		[t replaceRegion:MTLRegionMake3D(0, 0, 0, n, n, n) mipmapLevel:0 slice:0
		       withBytes:px bytesPerRow:n * bpp bytesPerImage:n * n * bpp];
	}
	return t;
}

static void cloud_3d_placeholders(void) {
	uint8_t z[4] = { 0, 0, 0, 0 };
	cloud_shape3d = cloud_tex3d(1, MTLPixelFormatRG8Unorm, 2, z, @"cloud shape (placeholder)");
	cloud_detail3d = cloud_tex3d(1, MTLPixelFormatR8Unorm, 1, z, @"cloud detail (placeholder)");
}

static void cloud_3d_make(void) {
	if (cloud_3d_ready) {
		return;
	}
	double t0 = platform_now();
	const int ns = 96, nd = 32;
	uint8_t *sp = malloc((size_t)ns * ns * ns * 2);
	for (int z = 0; z < ns; z++) {
		for (int y = 0; y < ns; y++) {
			for (int x = 0; x < ns; x++) {
				float u = (float)x / ns, v = (float)y / ns, w = (float)z / ns;
				// Perlin-Worley (Schneider 2015): a value fBm, its billows
				// pushed outward by inverted Worley - rounded heaps that
				// still connect.
				float f = 0.0f, amp = 0.5f;
				int period = 4;
				for (int o = 0; o < 4; o++) {
					f += amp * cloud_value3(u * period, v * period, w * period, period, 211u + o);
					amp *= 0.5f;
					period *= 2;
				}
				f /= 0.9375f;
				float wf = cloud_wfbm3(u, v, w, 4, 307u);
				float pw = fminf(fmaxf(f + (wf - 0.5f) * 0.9f + (1.0f - f) * wf * 0.4f, 0.0f), 1.0f);
				float lo = cloud_wfbm3(u, v, w, 8, 401u);
				uint8_t *p = sp + (((size_t)z * ns + y) * ns + x) * 2;
				p[0] = (uint8_t)(pw * 255.0f + 0.5f);
				p[1] = (uint8_t)(lo * 255.0f + 0.5f);
			}
		}
	}
	uint8_t *dp = malloc((size_t)nd * nd * nd);
	for (int z = 0; z < nd; z++) {
		for (int y = 0; y < nd; y++) {
			for (int x = 0; x < nd; x++) {
				float u = (float)x / nd, v = (float)y / nd, w = (float)z / nd;
				dp[((size_t)z * nd + y) * nd + x] = (uint8_t)(cloud_wfbm3(u, v, w, 2, 503u) * 255.0f + 0.5f);
			}
		}
	}
	cloud_shape3d = cloud_tex3d(ns, MTLPixelFormatRG8Unorm, 2, sp, @"cloud shape 96^3");
	cloud_detail3d = cloud_tex3d(nd, MTLPixelFormatR8Unorm, 1, dp, @"cloud detail 32^3");
	free(sp);
	free(dp);
	cloud_3d_ready = true;
	printf("clouds: the deck's 3D noise made in %.0f ms\n", (platform_now() - t0) * 1000.0);
}

// The aerosol tonight: the day's thermals lift the desert's dust and its air
// clears after dark - which is also what keeps the moon's aureole from
// swallowing its own disc and half the sky (measured on the first night
// captures: at the day's haze and dust the disc was a faint ring inside a
// clipped white glow). Both layers by the same share, so their ratio holds.
static float air_haze(void) {
	return sun_is_moon() ? haze * night_dust : haze;
}

static float air_dust(void) {
	return sun_is_moon() ? dust * night_dust : dust;
}

// The aerosol's colour (render_set_aerosol): its single-scattering albedo per
// channel and the ground's albedo. The defaults are what Arridos was
// calibrated with - a grey 0.9, the red desert - so a pack that names neither
// builds exactly the atmosphere it always did.
static float aerosol_ssa[3] = { 0.9f, 0.9f, 0.9f };
static float aerosol_ground[3] = { 0.30f, 0.19f, 0.13f };

static bool aerosol_default = true;
static float aerosol_g = 0.80f;
static float aerosol_scat(int c) {
	return aerosol_default ? 0.003996f : 0.004440f * aerosol_ssa[c];
}

// ANOTHER PLANET'S AIR (Firestar, 12 Oct): the gas's Rayleigh scattering and
// ozone as multiples of Earth's, and the dust's phase g in BLUE (0: one g for
// all three channels). Mars' air is a hundredth as dense and nearly all CO2,
// so the dust does the sky's work: butterscotch overhead, blue round a low sun.
static float planet_rayleigh = 1.0f, planet_ozone = 1.0f, planet_g_blue = 0.0f;

static void sky_set_atmosphere(void);

void render_metal_set_planet(float rayleigh, float ozone, float g_blue) {
	if (rayleigh == planet_rayleigh && ozone == planet_ozone && g_blue == planet_g_blue) {
		return;
	}
	planet_rayleigh = rayleigh;
	planet_ozone = ozone;
	planet_g_blue = g_blue;
	sky_set_atmosphere();
	printf("atmosphere: rayleigh x%.3f, ozone x%.2f, blue dust g %.2f\n", rayleigh, ozone, g_blue);
}

static void sky_set_atmosphere(void) {
	// Per kilometre. Rayleigh is why the sky is blue and sunsets are red; Mie
	// is the forward-scattering haze around the sun; ozone is the tent at 25 km
	// that keeps a low sun's sky blue instead of letting it go grey, and is the
	// term naive implementations leave out.
	atmosphere = (metal_atmosphere_t){
		.rayleigh_scattering = { 0.005802f, 0.013558f, 0.033100f, 0.0f },
		// Extinction is fixed and the scattering is the albedo's share of it;
		// at the default the literal it always was, so Arridos and Altima
		// build the same atmosphere to the bit.
		.mie_scattering      = { aerosol_scat(0) * air_haze(), aerosol_scat(1) * air_haze(), aerosol_scat(2) * air_haze(), aerosol_g },
		.mie_extinction      = { 0.004440f * air_haze(), 0.004440f * air_haze(), 0.004440f * air_haze(),
		                         haze > 0.0f ? air_dust() / air_haze() : 0.0f },
		.ozone_extinction    = { 0.000650f, 0.001881f, 0.000085f, dust_height_km },
		// Arridos is red desert, and the ground bounce is what tints the sky
		// near the horizon on a track surrounded by it.
		.ground_albedo       = { aerosol_ground[0], aerosol_ground[1], aerosol_ground[2], 0.0f },
		.sun_direction       = { 0.0f, 1.0f, 0.0f, 0.00465f },
		.sun_illuminance     = { 1.0f, 1.0f, 1.0f, 0.0f },
		.radii               = { 6360.0f, 6460.0f, 0.0005f, 0.0f },
	};

	if (planet_rayleigh != 1.0f || planet_ozone != 1.0f || planet_g_blue != 0.0f) {
		for (int i = 0; i < 3; i++) {
			atmosphere.rayleigh_scattering[i] *= planet_rayleigh;
			atmosphere.ozone_extinction[i] *= planet_ozone;
		}
		atmosphere.rayleigh_scattering[3] = planet_g_blue;
	}

	const sun_preset_t *p = &sun_presets[sun_preset];
	bool moon = sun_is_moon();
	float el_deg = p->elevation, az_deg = p->azimuth;
	if (sun_free) {
		sun_free_angles(sun_tod, &el_deg, &az_deg);
	}
	float mel = moon_elevation, maz = moon_azimuth;
	if (moon && sun_free) {
		// A SCRUBBED MOON moves (17 Oct, the author: "Can the moon move like the sun
		// does?"): up 90 degrees east of the circuit's moon bearing at 18:00,
		// over it at midnight at the circuit's moon height, down 90 degrees
		// west of it at 06:00 - a full moon's night, opposite the sun. NIGHT
		// is midnight, so the first touch of a trigger starts it exactly where
		// the preset stood.
		float t = fmodf(sun_tod - 18.0f + 24.0f, 24.0f);   // hours since 18:00
		mel = moon_elevation * sinf((float)M_PI * t / 12.0f);
		maz = moon_azimuth - 90.0f + 180.0f * t / 12.0f;
	}
	float el = (moon ? mel : el_deg) * (float)M_PI / 180.0f;
	float az = (moon ? maz : az_deg) * (float)M_PI / 180.0f;
	atmosphere.sun_direction[0] = cosf(el) * sinf(az);
	atmosphere.sun_direction[1] = sinf(el);
	atmosphere.sun_direction[2] = cosf(el) * cosf(az);
	if (moon) {
		// The moon's real angular radius is the sun's to within 4%, so the
		// shadow's penumbra keeps sun_direction.w; the DISC is drawn larger
		// (moon_size) from a radius of its own.
		static const float colours[2][3] = {
			{ 1.00f, 0.95f, 0.87f },   // physical: sunlight off the moon's rock
			{ 0.82f, 0.92f, 1.12f },   // cool silver: the eye's moonlight
		};
		const float *c = colours[clamp(moon_colour_mode, 0, 1)];
		float l = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
		float s = powf(2.0f, -moon_scale_stops) / l;
		for (int i = 0; i < 3; i++) {
			atmosphere.sun_illuminance[i] = c[i] * s;
		}
		atmosphere.night[0] = 1.0f + clamp(moon_phase, 0.0f, 0.95f);
		atmosphere.night[3] = 0.0045f * moon_size;
		atmosphere.night_b[2] = night_sheen;
	}
	atmosphere.clouds[0] = (float)cloud_kind;
	atmosphere.clouds[1] = cloud_cover;
	sky_luts_dirty = true;
	// A new sun is a new mood: meter it again, and cut to it rather than fade,
	// because the light itself just changed in one frame. A scrubbed clock
	// moves a little every frame instead: no cut, and the bake waits until it
	// stands still (TIME OF DAY, SCRUBBED).
	meter_dirty = true;
	gi_sun_gen++;
	if (sun_scrubbing()) {
		gi_scrub_pending = true;
	}
	else {
		gi_dirty = true;
		exposure_snap = true;
	}
}

static void sky_encode_lut(id<MTLRenderPipelineState> pso, id<MTLTexture> dst,
                           id<MTLTexture> t0, id<MTLTexture> t1, NSString *label) {
	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = dst;
	pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;

	id<MTLRenderCommandEncoder> enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	enc.label = label;
	[enc setRenderPipelineState:pso];
	if (t0) { [enc setFragmentTexture:t0 atIndex:0]; }
	if (t1) { [enc setFragmentTexture:t1 atIndex:1]; }
	[enc setFragmentSamplerState:sampler_lut atIndex:0];
	[enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
	[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[enc endEncoding];
}

// Rebuilt only when the sun moves, which is why three raymarched tables are
// affordable. Encoded into the frame's own command buffer rather than a
// separate one, so a sun change costs one slightly longer frame rather than a
// stall with a wait in it.
static void sky_rebuild_luts(void) {
	sky_encode_lut(pipeline_sky_transmittance, sky_transmittance_lut, nil, nil, @"sky transmittance");
	sky_encode_lut(pipeline_sky_multiscatter, sky_multiscatter_lut, sky_transmittance_lut, nil, @"sky multiscatter");
	sky_encode_lut(pipeline_sky_view, sky_view_lut, sky_transmittance_lut, sky_multiscatter_lut, @"sky view");
	// Built from the view table, so it has to follow it. Four raymarched tables
	// still cost nothing per frame: none of them depends on where the camera
	// looks, so all four survive until the sun moves.
	sky_encode_lut(pipeline_sky_irradiance, sky_irradiance_lut, sky_view_lut, nil, @"sky irradiance");
	// The aerial perspective reads the transmittance and multiple-scattering
	// tables, and is built alongside them on the same trigger.
	{
		float params[4] = { aerial_range_units() / WORLD_UNITS_PER_KM, 0.0f, 0.0f, 0.0f };
		id<MTLComputeCommandEncoder> enc = [frame_cb computeCommandEncoder];
		enc.label = @"aerial perspective";
		[enc setComputePipelineState:pipeline_aerial_build];
		[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
		[enc setBytes:params length:sizeof(params) atIndex:2];
		[enc setTexture:sky_transmittance_lut atIndex:0];
		[enc setTexture:sky_multiscatter_lut atIndex:1];
		[enc setTexture:aerial_lut atIndex:2];
		[enc setSamplerState:sampler_lut atIndex:0];
		[enc dispatchThreads:MTLSizeMake(AERIAL_W, AERIAL_H, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
		[enc endEncoding];
	}
	sky_luts_dirty = false;
}

void render_metal_draw_sky(void) {
	// Under the see-through gate the sky is the cleared 2.0 the check reads as
	// "nothing here" - see scene_pass_open.
	if (!remaster_this_frame || !frame_enc || in_depth_prepass || see_through) {
		return;
	}
	render_metal_flush();

	// The inverse of the view ROTATION, which takes a camera-space direction
	// back into the world. The translation is deliberately dropped: a direction
	// has no position, and including it would make the sky slide with the ship.
	mat4_t inv_rot = mat4_identity();
	for (int c = 0; c < 3; c++) {
		for (int r = 0; r < 3; r++) {
			inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
		}
	}

	float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
	struct {
		float inv_view_rot[16];
		float vp_cur[16];
		float vp_prev[16];
		float params[4];
		float size[4];
		float vcol[4];   // the vector look's horizon line colour (the palette's floor)
		float rpp[4];    // RAINBOW++: x the sun, y its bearing (radians, atan2(z, x)), z the beat's pulse, w the horizon's lift
		float rpp2[4];   // RAINBOW++: x the stars' twinkle on the hi-hats
	} su;
	memcpy(su.inv_view_rot, inv_rot.m, sizeof(su.inv_view_rot));
	// The same jitter-free pair the geometry writes its vectors from, applied to
	// a direction rather than a point - the translation drops out on its own.
	memcpy(su.vp_cur, uniforms.vp_cur, sizeof(su.vp_cur));
	memcpy(su.vp_prev, uniforms.vp_prev, sizeof(su.vp_prev));
	su.params[0] = tanf(fov * 0.5f);
	su.params[1] = (float)current_target.x / (float)current_target.y;
	su.params[2] = sky_scale;
	su.params[3] = 0.0f;
	su.size[0] = (float)current_target.x;
	su.size[1] = (float)current_target.y;
	// VECTOR LOOK: z a line's radiance (0 when off) - the sky goes black with
	// the stars and a horizon line - w its half width in the buffer's pixels.
	su.size[2] = vector_this_frame ? uniforms.vector[2] : 0.0f;
	su.size[3] = fmaxf(vector_width * (float)current_target.y / (float)max(backbuffer_size.y, 1), 0.75f);
	{
		const render_vector_palette_t *vp = render_metal_vector_palette();
		su.vcol[0] = vp->floor[0];
		su.vcol[1] = vp->floor[1];
		su.vcol[2] = vp->floor[2];
		su.vcol[3] = 0.0f;
		// RAINBOW++'s SKY (Stage 4): only on a vector frame, faded with it.
		float pk = vector_this_frame ? vector_plus_k() : 0.0f;
		float vk = vector_this_frame ? vector_vibe_k() : 0.0f;
		su.rpp[0] = render_metal_ab_off_for("sun") ? 0.0f : pk * rpp_sun;
		su.rpp[1] = vector_open_bearing * 3.14159265f / 180.0f;
		su.rpp[2] = vibe_pulse * vk;
		su.rpp[3] = render_metal_ab_off_for("horizon") ? 0.0f : pk * rpp_horizon * rpp_bass * 0.035f;
		su.rpp2[0] = pk * rpp_stars * rpp_hats * 1.6f;
		su.rpp2[1] = render_metal_ab_off_for("drop") ? 0.0f : pk * rpp_drop * rpp_breakdown;
		su.rpp2[2] = su.rpp2[3] = 0.0f;
	}

	// Drawn first, behind everything, writing no depth - exactly what the 1995
	// sky dome did, and for the same reason: to a depth pass the sky must be
	// absent (CLAUDE.md).
	// The pipeline has to match the PASS's attachments, not just the format it
	// writes: while temporal reconstruction is on the scene pass carries a
	// motion and a reactive target beside the colour, and a one-target pipeline
	// on that encoder is a validation failure. It is also the chance to write
	// the sky a real motion vector instead of leaving the target cleared.
	[frame_enc setRenderPipelineState:(motion_this_frame && !in_hud_pass) ? pipeline_sky_draw_mv : pipeline_sky_draw];
	[frame_enc setDepthStencilState:depth_state[0]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentTexture:sky_view_lut atIndex:0];
	[frame_enc setFragmentTexture:sky_transmittance_lut atIndex:1];
	[frame_enc setFragmentTexture:cloud_noise atIndex:2];
	if (atmosphere.cloud_cam[1] > 0.0f && !cloud_3d_ready) {
		cloud_3d_make();
	}
	// THE DECK AT HALF SIZE: the scene pass closed, the deck marched into its
	// own target, the pass reopened (its depth loaded as the prepass left it;
	// its colour cleared, which nothing has written yet). Not in the director's
	// pass, and not once anything has been drawn.
	su.params[3] = 0.0f;
	if (atmosphere.cloud_cam[1] > 0.0f && pipeline_deck && !in_director && !vector_this_frame &&
	    running_stats.num_draw_calls == deck_draws_at_open && !render_metal_ab_off_for("deckhalf")) {
		int dw = max(current_target.x / 2, 1), dh = max(current_target.y / 2, 1);
		if (!deck_tex || (int)deck_tex.width != dw || (int)deck_tex.height != dh) {
			deck_tex = make_target(MTLPixelFormatRGBA16Float, vec2i(dw, dh),
				MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"cloud deck");
		}
		[frame_enc endEncoding];
		frame_enc = nil;
		MTLRenderPassDescriptor *dp = [MTLRenderPassDescriptor renderPassDescriptor];
		dp.colorAttachments[0].texture = deck_tex;
		dp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		dp.colorAttachments[0].storeAction = MTLStoreActionStore;
		id<MTLRenderCommandEncoder> de = [frame_cb renderCommandEncoderWithDescriptor:dp];
		de.label = @"cloud deck";
		[de setRenderPipelineState:pipeline_deck];
		[de setFragmentTexture:sky_view_lut atIndex:0];
		[de setFragmentTexture:sky_transmittance_lut atIndex:1];
		[de setFragmentTexture:cloud_noise atIndex:2];
		[de setFragmentTexture:cloud_shape3d atIndex:3];
		[de setFragmentTexture:cloud_detail3d atIndex:4];
		[de setFragmentSamplerState:sampler_lut atIndex:0];
		[de setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
		[de setFragmentBytes:&su length:sizeof(su) atIndex:2];
		// Skip what the prepass found solid (deck_fs), where its G-buffer is
		// readable this frame and the same size as the scene; WIPEOUT_AB=deckskip.
		static int deck_skip = -1;
		if (deck_skip < 0) {
			deck_skip = getenv("WIPEOUT_DECK_SKIP") ? atoi(getenv("WIPEOUT_DECK_SKIP")) != 0 : 1;
		}
		float dskip[4] = { (deck_skip && gbuffer_readable && !render_metal_ab_off_for("deckskip")) ? 1.0f : 0.0f, 0, 0, 0 };
		[de setFragmentTexture:(gbuffer_readable ? scene_gbuffer : sky_view_lut) atIndex:6];
		[de setFragmentBytes:dskip length:sizeof(dskip) atIndex:3];
		[de drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[de endEncoding];
		scene_pass_open(depth_preloaded ? GPU_PASS_SCENE : GPU_PASS_OPEN);
		[frame_enc setRenderPipelineState:(motion_this_frame && !in_hud_pass) ? pipeline_sky_draw_mv : pipeline_sky_draw];
		[frame_enc setDepthStencilState:depth_state[0]];
		[frame_enc setCullMode:MTLCullModeNone];
		[frame_enc setFragmentTexture:sky_view_lut atIndex:0];
		[frame_enc setFragmentTexture:sky_transmittance_lut atIndex:1];
		[frame_enc setFragmentTexture:cloud_noise atIndex:2];
		su.params[3] = 1.0f;
	}
	[frame_enc setFragmentTexture:(deck_tex ? deck_tex : sky_view_lut) atIndex:5];
	[frame_enc setFragmentTexture:cloud_shape3d atIndex:3];
	[frame_enc setFragmentTexture:cloud_detail3d atIndex:4];
	[frame_enc setFragmentSamplerState:sampler_lut atIndex:0];
	[frame_enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
	[frame_enc setFragmentBytes:&su length:sizeof(su) atIndex:2];
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];

	// The next flush sets pipeline, depth state and cull from the mirrored
	// state - but NOT the fragment bindings, which are sticky and which this
	// pass has just overwritten with its own. Every one of them goes back.
	bind_game_resources(frame_enc);
}

// EVERYTHING the game shader reads, in one place.
//
// It is one function rather than five call sites because a Metal encoder's
// bindings are sticky and the flush only restores the two it owns - the vertex
// buffer and the uniforms. Anything else drawn into the same encoder with its
// own pipeline leaves ITS bindings behind for every game draw that follows.
// That is not hypothetical: the sky pass binds its own tables at texture 0 and
// 1, its own sampler at 0 and its own block at buffer 2, and it is drawn FIRST,
// before the track - so the whole frame after it inherited the LUT sampler on
// the atlas, which is not mipmapped and not nearest-magnified, and would have
// read the atmosphere out of the sky's own uniform block.
static void bind_game_resources(id<MTLRenderCommandEncoder> enc) {
	[enc setFragmentTexture:atlas_texture atIndex:0];
	encoder_hi = false;
	// The photoreal scene reads the atlas through a filtered magnifier and snaps
	// its own uv (game_shade: texel-edge antialiasing); the HUD and CLASSIC keep
	// the nearest one the GL arm has.
	bool texel_aa = texel_aa_enabled && remaster_this_frame && world_light && !in_hud_pass;
	[enc setFragmentSamplerState:texel_aa ? sampler_atlas_smooth
		: (render_res == RENDER_RES_NATIVE || atlas_linear_always || movie_active()) ? sampler_linear : sampler_nearest atIndex:0];
	// The atmosphere's two tables and its parameters, so the scene is lit by
	// the same sun the sky was built from. Bound on the HUD's encoder too: the
	// shader declares them, so leaving one unbound is a validation error even
	// where no pixel reaches the branch that samples it.
	[enc setFragmentTexture:sky_irradiance_lut atIndex:2];
	[enc setFragmentTexture:sky_transmittance_lut atIndex:3];
	[enc setFragmentTexture:scene_shadow_filtered atIndex:4];
	// The G-buffer for the explosion's soft edges, or any 2D texture while it
	// cannot be read - the shader only samples it when the prepass ran.
	[enc setFragmentTexture:(gbuffer_readable ? scene_gbuffer : scene_shadow_filtered) atIndex:22];
	[enc setFragmentTexture:(spot_tiles_ready ? spot_tiles_tex : spot_tiles_all) atIndex:23];
	// The reflection trace's result (CINEMATIC 4), or any 2D texture while it
	// is not this frame's - including during the trace itself, which writes it.
	[enc setFragmentTexture:(refl_ready ? scene_refl : scene_shadow_filtered) atIndex:24];
	// The billboard director cam's feed (18 Oct), or any 2D texture while
	// there is none or the director pass is writing it.
	[enc setFragmentTexture:(director_ready && !in_director ? director_color : scene_shadow_filtered) atIndex:26];
	[enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	// The materials, bound whether or not any is in use: the shader declares
	// them, and an unbound texture is a validation error even where the branch
	// that samples it is never taken.
	[enc setFragmentTexture:material_albedo atIndex:5];
	[enc setFragmentTexture:material_normal atIndex:6];
	[enc setFragmentTexture:material_arm atIndex:7];
	[enc setFragmentTexture:material_map atIndex:8];
	[enc setFragmentSamplerState:sampler_material atIndex:2];
	[enc setFragmentSamplerState:sampler_map atIndex:3];
	[enc setFragmentBuffer:material_params offset:0 atIndex:4];
	for (int i = 0; i < 4; i++) {
		[enc setFragmentTexture:(gi_vol[i] ?: gi_placeholder) atIndex:9 + i];
	}
	[enc setFragmentTexture:aerial_lut atIndex:13];
	// The sky itself, for the photoreal far fade (game_shade) as well as the
	// converged reference's paths that escape.
	[enc setFragmentTexture:sky_view_lut atIndex:15];
	[enc setFragmentTexture:cloud_noise atIndex:16];
	[enc setFragmentTexture:frost_tex atIndex:27];
	[enc setFragmentTexture:frost_edge_tex atIndex:28];
	[enc setFragmentBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:8];
	// The tunnels' fine probes, and the table of where they are - with no
	// boxes (or before they are baked) the table says none.
	for (int i = 0; i < 4; i++) {
		[enc setFragmentTexture:((gi_detail_ready && gi_dvol[i]) ? gi_dvol[i] : gi_placeholder) atIndex:18 + i];
	}
	[enc setFragmentBuffer:((gi_detail_ready && gi_dvis_buf) ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:9];
	{
		metal_gi_boxes_t b = gi_boxes;
		if (!gi_detail_ready) {
			b.info[0] = 0.0f;
		}
		[enc setFragmentBytes:&b length:sizeof(b) atIndex:10];
	}
	if (gi_debug == 3 || ref_active) {
		// Only the reference pipelines declare these.
		metal_gi_params_t gp = {
			{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			{ gi_albedo.x * gi_albedo_scale, gi_albedo.y * gi_albedo_scale, gi_albedo.z * gi_albedo_scale,
			  (gi_tri_albedo_ready ? 1.0f : 0.0f) + ((gi_seen_enabled && gi_vis_ready) ? 2.0f : 0.0f) + (gi_ref_l1 ? 4.0f : 0.0f)
			  + (gi_exact_enabled ? 16.0f : 0.0f) },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
		};
		[enc setFragmentBuffer:(gi_tri_albedo_ready ? gi_tri_albedo : gi_tri_albedo_placeholder) offset:0 atIndex:5];
		[enc setFragmentBuffer:(world_accel_verts ?: gi_tri_albedo_placeholder) offset:0 atIndex:6];
		[enc setFragmentBytes:&gp length:sizeof(gp) atIndex:7];
		struct { float info[4]; float terms[4]; } pp = {
			{ (float)ref_frames, (float)ref_paths, (float)ref_bounces, penumbra_scale },
			{ (float)ref_terms, ref_lift, ref_l1 ? 1.0f : 0.0f, 0.0f },
		};
		[enc setFragmentBytes:&pp length:sizeof(pp) atIndex:11];
	}
	[enc setFragmentSamplerState:sampler_lut atIndex:1];
	[enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	// The static world, for the sun shadow. Always something: the placeholder
	// is a zero-area triangle that cannot be hit, so a pass with no world is
	// unshadowed rather than unbound.
	if (device_supports_rt) {
		[enc setFragmentAccelerationStructure:(tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
		// An instance structure only NAMES the structures it instances; the
		// encoder has to be told they are used, or they are not resident when
		// the traversal reaches them.
		for (id<MTLAccelerationStructure> as in (tlas_ready ? tlas_referenced : placeholder_referenced)) {
			[enc useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
	}
}

// The circuit's aerosol, from its content pack. A change rebuilds everything
// that is made of the air - the sky's tables, the aerial perspective, the
// irradiance volume and the meter's readings - exactly as a new sun does.
void render_metal_set_haze(float h) {
	if (haze_forced || h == haze) {
		return;
	}
	haze = h;
	sky_set_atmosphere();
	printf("atmosphere: haze %.1f\n", haze);
}

void render_metal_set_clouds(int kind, float cover, float wind_mps, float wind_deg) {
	if (clouds_forced) {
		return;
	}
	cloud_kind = kind;
	cloud_cover = cover;
	cloud_wind_mps = wind_mps;
	cloud_wind_deg = wind_deg;
	atmosphere.clouds[0] = (float)cloud_kind;
	atmosphere.clouds[1] = cloud_cover;
	printf("atmosphere: clouds %d, cover %.2f, wind %.1f m/s toward %.0f\n", kind, cover, wind_mps, wind_deg);
}

// FROST on the ships' hulls (Silverstream session 2): material_params row 12,
// x the amount (0 none). Set by every race's pack, so it never outlives its
// circuit. WIPEOUT_FROST scales it.
// A circuit's own reach for HERE either side of the mood (Firestar: a colony
// lit by its own panels at dusk, overexposed at the default 1.5).
void render_metal_set_exposure_range(float ev, float night_ev) {
	if (!exposure_range_forced) {
		exposure_range = ev > 0.0f ? ev : 1.5f;
	}
	exposure_range_night = night_ev;
}

void render_metal_set_spot_gain(float gain) {
	spot_gain = gain > 0.0f ? gain : 1.0f;
}

void render_metal_set_night_sky(float stars, float airglow, int moons, float follow) {
	night_moons = moons;
	night_follow = clamp(follow, 0.0f, 1.0f);
	if (getenv("WIPEOUT_NIGHT_FOLLOW")) {
		night_follow = clamp((float)atof(getenv("WIPEOUT_NIGHT_FOLLOW")), 0.0f, 1.0f);
	}
	pack_star_scale = fmaxf(stars, 0.0f);
	airglow_level = airglow;   // negative: an aurora of that strength (13 Nov)
	atmosphere.night_b[3] = 0.0f;
}

void render_metal_set_glow_scale(float scale) {
	glow_scale = scale > 0.0f ? scale : 1.0f;
}

static void frost_tex_make(int n, const uint8_t *px) {
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
		width:n height:n mipmapped:n > 1];
	td.usage = MTLTextureUsageShaderRead;
	td.storageMode = MTLStorageModeShared;
	frost_tex = [mtl_device newTextureWithDescriptor:td];
	frost_tex.label = @"frost crystals";
	[frost_tex replaceRegion:MTLRegionMake2D(0, 0, n, n) mipmapLevel:0 withBytes:px bytesPerRow:n * 4];
	if (n > 1) {
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
		[be generateMipmapsForTexture:frost_tex];
		[be endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
	}
}

void render_metal_set_frost(float amount, float feather) {
	if (!material_params) {
		return;
	}
	if (getenv("WIPEOUT_FROST_FEATHER")) {
		feather = (float)atof(getenv("WIPEOUT_FROST_FEATHER"));
	}
	if (amount > 0.0f && feather != frost_tex_feather) {
		const int n = 512;
		uint8_t *px = malloc(n * n * 4);
		frost_grow(px, n, feather);
		frost_tex_make(n, px);
		free(px);
		frost_tex_feather = feather;
	}
	float *p = (float *)material_params.contents + 12 * 4;
	p[0] = amount * (getenv("WIPEOUT_FROST") ? (float)atof(getenv("WIPEOUT_FROST")) : 1.0f);
	p[1] = 0.0f;
}

// The water's chop and the wind's heading (render.h): material_params 12.z,w.
void render_metal_set_water(float chop, float wind_deg) {
	if (!material_params) {
		return;
	}
	float *p = (float *)material_params.contents + 12 * 4;
	p[2] = max(0.0f, chop * (getenv("WIPEOUT_WATER_CHOP") ? (float)atof(getenv("WIPEOUT_WATER_CHOP")) : 1.0f));
	p[3] = wind_deg * (float)M_PI / 180.0f;
}

static float env_scale(const char *name) {
	return getenv(name) ? (float)atof(getenv(name)) : 1.0f;
}

static void hull_detail_write(void) {
	if (!material_params) {
		return;
	}
	bool on = cinematic_wanted && !(ab_feature_hulldetail && ab_off);
	float all = env_scale("WIPEOUT_HULL_DETAIL");
	float *p = (float *)material_params.contents + 13 * 4;
	p[0] = on ? hull_detail_seams * all * env_scale("WIPEOUT_HULL_SEAMS") : 0.0f;
	p[1] = on ? hull_detail_grime * all * env_scale("WIPEOUT_HULL_GRIME") : 0.0f;
	p[2] = on ? hull_detail_coat * all * env_scale("WIPEOUT_HULL_COAT") : 0.0f;
	p[3] = 0.0f;
	p[4] = hull_detail_dust[0];
	p[5] = hull_detail_dust[1];
	p[6] = hull_detail_dust[2];
	p[7] = 0.0f;
}

void render_metal_set_cinematic(bool enabled) {
	cinematic_wanted = enabled;
	hull_detail_write();
	if (!enabled) {
		point_lights.cinfo[0] = 0.0f;
	}
}

static bool vector_targets_dirty = false;
void render_metal_set_vector_look(int on) {
	if (vector_wanted != (on != 0)) {
		// The scene's size follows the look (make_scene_targets); the
		// targets are remade at the next frame's start, never mid-frame.
		vector_targets_dirty = true;
	}
	vector_wanted = on != 0;
}

static float vector_fade_t(void) {
	if (vector_fade_start < 0.0) {
		return 1.0f;
	}
	double now = system_time();
	float t = (float)((now - vector_fade_start) / VECTOR_FADE_S);
	if (now < vector_fade_start || t >= 1.0f) {
		vector_fade_start = -1.0;   // done, or the clock was reset under it
		return 1.0f;
	}
	t = t < 0.0f ? 0.0f : t;
	return t * t * (3.0f - 2.0f * t);
}

static void vector_palette_rows(int index, int row) {
	const render_vector_palette_t *vp = &vector_palettes[index];
	const float *rows[6] = { vp->floor, vp->barrier, vp->scenery, vp->terrain, vp->hull, vp->jet };
	float *p = (float *)material_params.contents + row * 4;
	for (int r = 0; r < 6; r++) {
		p[r * 4 + 0] = rows[r][0];
		p[r * 4 + 1] = rows[r][1];
		p[r * 4 + 2] = rows[r][2];
		p[r * 4 + 3] = 0.0f;
	}
}

static void vector_palette_write(void) {
	if (!material_params) {
		return;
	}
	vector_palette_rows(vector_palette_index, 19);
	vector_palette_rows(vector_from_index, 92);
	float *p = (float *)material_params.contents + 98 * 4;
	p[0] = vector_fade_t();
	p[1] = (float)vector_palette_mask;
	p[2] = (float)vector_from_mask;
	p[3] = 0.0f;
}

// 0-4 the palettes as before (4 RAINBOW); a mask of rainbow roles in bits 4-5
// on top of 0-3. A change while the look is drawn fades over VECTOR_FADE_S.
void render_metal_set_vector_palette(int value) {
	if (vector_palette_forced >= 0) {
		value = vector_palette_forced;
	}
	int index = value & 15, mask = (value >> 4) & 3;
	bool plus = (value & 128) != 0;
	bool vibe = (value & 64) != 0 || plus;
	if (index >= VECTOR_PALETTE_RAINBOW) {
		index = 0;
		mask = 3;
	}
	index &= 3;
	if (index == vector_palette_index && mask == vector_palette_mask && vibe == vector_vibe && plus == vector_plus) {
		return;
	}
	vector_from_index = vector_palette_index;
	vector_from_mask = vector_palette_mask;
	vector_from_vibe = vector_vibe;
	vector_from_plus = vector_plus;
	vector_vibe = vibe;
	vector_plus = plus;
	vector_palette_index = index;
	vector_palette_mask = mask;
	vector_fade_start = vector_this_frame ? system_time() : -1.0;
	vector_palette_write();
}

// A hue on the rainbow, pastel: the shader's vec_hue, kept in step.
static void vector_hue(float t, float *out) {
	t -= floorf(t);
	float c[3] = { t, t + 2.0f / 3.0f, t + 1.0f / 3.0f };
	for (int i = 0; i < 3; i++) {
		float f = c[i] - floorf(c[i]);
		float v = fabsf(f * 6.0f - 3.0f) - 1.0f;
		v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
		out[i] = v + (1.0f - v) * 0.15f;
	}
}

// One palette as the game sees it: the track's rainbow takes the jets.
static void vector_palette_resolved(int index, int mask, render_vector_palette_t *out) {
	*out = vector_palettes[index];
	if (mask & 1) {
		vector_hue(weather_time * 0.05f + 0.6f, out->jet);
		vector_hue(weather_time * 0.05f, out->floor);
	}
	if (mask == 3) {
		out->name = vector_palettes[VECTOR_PALETTE_RAINBOW].name;
	}
}

const render_vector_palette_t *render_metal_vector_palette(void) {
	render_vector_palette_t from;
	vector_palette_resolved(vector_palette_index, vector_palette_mask, &vector_palette_live);
	float t = vector_fade_t();
	if (t < 1.0f) {
		vector_palette_resolved(vector_from_index, vector_from_mask, &from);
		float *a[6] = { from.floor, from.barrier, from.scenery, from.terrain, from.hull, from.jet };
		float *b[6] = { vector_palette_live.floor, vector_palette_live.barrier, vector_palette_live.scenery,
			vector_palette_live.terrain, vector_palette_live.hull, vector_palette_live.jet };
		for (int r = 0; r < 6; r++) {
			for (int k = 0; k < 3; k++) {
				b[r][k] = a[r][k] + (b[r][k] - a[r][k]) * t;
			}
		}
	}
	vector_palette_live.vibe = vector_vibe_k();
	vector_palette_live.plus = vector_plus_k();
	return &vector_palette_live;
}

bool render_metal_vector_look(void) {
	return vector_this_frame;
}

static uint32_t vector_glow_next = 0;
// RAINBOW++'s MUSIC EDGES (Stage 3), for the next triangle: bits 6-8 the edges
// (bit i the one opposite corner i), 16-23 the level, 24-29 the hue, 30 the
// kind (0 the road's ladder, 1 a tunnel ring).
static uint32_t vector_music_next = 0;

// How much RAINBOW+ moves the picture now, through a fade into or out of it.
static float vector_vibe_k(void) {
	float t = vector_fade_t();
	return ((vector_vibe ? t : 0.0f) + (vector_from_vibe ? 1.0f - t : 0.0f)) * vibe_strength;
}

// How much RAINBOW++ is on now (0-1), through a fade into or out of it. Every
// RAINBOW++ effect is scaled by it, so with another palette chosen it is 0
// and nothing it adds is drawn.
static float vector_plus_k(void) {
	float t = vector_fade_t();
	return (vector_plus ? t : 0.0f) + (vector_from_plus ? 1.0f - t : 0.0f);
}

// RAINBOW++'s TEAM NEON (Stage 1): each ship's colour, rgb 0-1 per ship, the
// player's index, and where each ship's glow falls on the road - xyz, and w
// its strength (0 none). Written into rows 134-157 each frame.
// Rows 134-157 of material_params: each ship's neon and where its glow falls.
// Written when the game hands them over (race_draw, before the world is
// drawn) as well as at the frame's start: written only at the start, the glow
// trailed each ship by a frame - about 3 m at racing speed against a 5 m
// Gaussian - and a race's first frame read the last race's positions.
static void vector_ship_rows_write(void) {
	if (!material_params) {
		return;
	}
	float *rp = (float *)material_params.contents + 133 * 4;
	for (int i = 0; i < 12; i++) {
		float *sc = rp + (1 + i) * 4;
		float *gl = rp + (13 + i) * 4;
		bool have = i < vector_ship_neon_len;
		sc[0] = have ? vector_ship_neon[i * 3 + 0] : 1.0f;
		sc[1] = have ? vector_ship_neon[i * 3 + 1] : 1.0f;
		sc[2] = have ? vector_ship_neon[i * 3 + 2] : 1.0f;
		sc[3] = i == vector_ship_player ? 1.0f : 0.0f;
		for (int c = 0; c < 4; c++) {
			gl[c] = have ? vector_ship_glow[i * 4 + c] : 0.0f;
		}
	}
}

void render_metal_set_vector_ship_colours(const float *rgb, const float *glow, int count, int player) {
	count = count < 0 ? 0 : (count > 12 ? 12 : count);
	memcpy(vector_ship_neon, rgb, sizeof(float) * 3 * count);
	memcpy(vector_ship_glow, glow, sizeof(float) * 4 * count);
	vector_ship_neon_len = count;
	vector_ship_player = player;
	vector_ship_rows_write();
}

// The same for EVERY triangle pushed until it is set to 0 - a landmark's whole
// outline. The shader leaves out a quad's hidden diagonal.
void render_metal_set_vector_music_sticky(float level, float hue) {
	if (!vector_this_frame || level <= 0.0f) {
		vector_music_sticky = 0;
		return;
	}
	uint32_t l = (uint32_t)(fminf(level, 1.0f) * 255.0f + 0.5f);
	float h = hue - floorf(hue);
	uint32_t hq = (uint32_t)(h * 63.0f + 0.5f) & 63;
	vector_music_sticky = (7u << 6) | (l << 16) | (hq << 24) | (1u << 30);
}

// The sky's music from the game, once a frame: the bass and the hi-hats (0-1).
void render_metal_set_vector_sky_music(float bass, float hats) {
	rpp_bass = bass;
	rpp_hats = hats;
}

// THE CLEAN CONTOURS from the game, at each race's load, before its scene
// marks its signs: whether it races under RAINBOW++. A forced palette
// (WIPEOUT_VECTOR_PALETTE) decides instead of the save when there is one.
void render_metal_set_contour_clean(bool on) {
	contour_clean = contour_clean_forced >= 0 ? contour_clean_forced != 0
		: vector_palette_forced >= 0 ? (vector_palette_forced & 128) != 0 : on;
}

// PHOSPHOR TRAILS from the game, once a frame: the menu row. WIPEOUT_RPP_PERSIST
// wins over it when set.
static float rpp_phosphor_row = 0.0f;
static bool rpp_persist_forced = false, rpp_persist_all = false;
void render_metal_set_vector_phosphor(float on) {
	rpp_phosphor_row = on > 1.5f ? 2.0f : on > 0.5f ? 1.0f : 0.0f;   // 1 ships only, 2 everything
}

// RAINBOW++'s breakdown and drop from the game, once a frame (Stage 5).
void render_metal_set_vector_drop(float breakdown, float drop_age) {
	rpp_breakdown = fminf(fmaxf(breakdown, 0.0f), 1.0f);
	rpp_drop_age = drop_age;
}

// RAINBOW++'s tunnel pulses (render.h): rows 160-163 each pulse's centre and
// strength, 164-167 its direction along the road and half thickness, 168-171
// its colour. Written here, because the game hands them over in race_draw,
// after frame_prepare (the underglow's lesson).
void render_metal_set_vector_pulses(const float *rows, int count) {
	if (!material_params) {
		return;
	}
	float *p = (float *)material_params.contents + 160 * 4;
	memset(p, 0, sizeof(float) * 4 * 12);
	if (!vector_this_frame) {
		return;
	}
	for (int i = 0; i < count && i < RENDER_VECTOR_PULSES_MAX; i++) {
		memcpy(p + i * 4, rows + i * 12, sizeof(float) * 4);
		memcpy(p + (4 + i) * 4, rows + i * 12 + 4, sizeof(float) * 4);
		memcpy(p + (8 + i) * 4, rows + i * 12 + 8, sizeof(float) * 4);
	}
}

void render_metal_set_vector_music_next(int edges, float level, float hue, int kind) {
	if (!vector_this_frame || (edges & 7) == 0 || level <= 0.0f) {
		vector_music_next = 0;
		return;
	}
	uint32_t l = (uint32_t)(fminf(level, 1.0f) * 255.0f + 0.5f);
	float h = hue - floorf(hue);
	uint32_t hq = (uint32_t)(h * 63.0f + 0.5f) & 63;
	vector_music_next = ((uint32_t)(edges & 7) << 6) | (l << 16) | (hq << 24) | ((uint32_t)(kind & 1) << 30);
}

void render_metal_set_music_vibe(float pulse, float beat_phase, float energy, float flow) {
	vibe_pulse = pulse;
	vibe_beat_phase = beat_phase;
	vibe_energy = energy;
	vibe_flow = flow;
}

// VECTOR HUD's choice (0 AMBER, 1 GREEN), for the racecam's colour: the other one.
static int vector_hud_choice = 0;
void render_metal_set_vector_hud(int hud) {
	vector_hud_choice = hud;
}

void render_metal_set_vector_glow_next(int edges) {
	vector_glow_next = (uint32_t)(edges & 7);
}

void render_metal_set_vector_class(int cls) {
	cls = cls ? 1 : 0;
	if (cls == vector_class || !vector_this_frame) {
		return;
	}
	render_metal_flush();
	vector_class = cls;
	uniforms.cine[3] = (float)cls;
}

bool render_metal_cinematic(void) {
	return cinematic_wanted && render_metal_photoreal();
}

void render_metal_set_hull_detail(float seams, float grime, float coat, const float *dust_rgb) {
	hull_detail_seams = seams;
	hull_detail_grime = grime;
	hull_detail_coat = coat;
	if (dust_rgb) {
		memcpy(hull_detail_dust, dust_rgb, sizeof(hull_detail_dust));
	}
	else {
		hull_detail_dust[0] = 0.30f;
		hull_detail_dust[1] = 0.26f;
		hull_detail_dust[2] = 0.21f;
	}
	hull_detail_write();
}

void render_metal_set_contact_occluders(const vec3_t *quads, int count) {
	count = min(count, RENDER_CONTACT_MAX);
	bool on = render_metal_cinematic() && contact_strength > 0.0f && !(ab_feature_contact && ab_off);
	point_lights.cinfo[0] = on ? (float)count : 0.0f;
	point_lights.cinfo[1] = contact_strength;
	for (int i = 0; on && i < count; i++) {
		vec3_t c = vec3(0, 0, 0);
		for (int k = 0; k < 4; k++) {
			vec3_t v = quads[i * 4 + k];
			point_lights.cpoly[i * 4 + k][0] = v.x;
			point_lights.cpoly[i * 4 + k][1] = v.y;
			point_lights.cpoly[i * 4 + k][2] = v.z;
			point_lights.cpoly[i * 4 + k][3] = 0.0f;
			c = vec3_add(c, vec3_mulf(v, 0.25f));
		}
		// Beyond about three times its own size a hull's form factor is under
		// a percent: the reach, so a pixel far off pays for nothing.
		float r = 0.0f;
		for (int k = 0; k < 4; k++) {
			r = max(r, vec3_len(vec3_sub(quads[i * 4 + k], c)));
		}
		point_lights.ccen[i][0] = c.x;
		point_lights.ccen[i][1] = c.y;
		point_lights.ccen[i][2] = c.z;
		point_lights.ccen[i][3] = r * 4.0f;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

void render_metal_set_mist(float density, float depth_m, float level_m, float band_m, float band_depth_m) {
	mist_density = mist_pack_over >= 0.0f ? mist_pack_over : density;
	mist_depth_m = mist_depth_over > 0.0f ? mist_depth_over : depth_m;
	mist_level_m = mist_level_over >= 0.0f ? mist_level_over : level_m;
	mist_band_m = band_m;
	mist_band_depth_m = band_depth_m;
}

void render_metal_set_mist_ground(float lowest_road_y) {
	mist_ground_y = lowest_road_y;
	mist_ground_set = true;
}

// The mist's density this frame: the pack's, by the mood, or forced.
static float mist_now(void) {
	// The VECTOR LOOK has no mist (the author, 24 Oct: "reduce glowing mist in
	// vector mode"): lit air on black is a grey veil over the lines.
	if (vector_this_frame) {
		return 0.0f;
	}
	if (mist_forced >= 0.0f) {
		return mist_forced;
	}
	if (!mist_mood_scaled) {
		return mist_density * fog_gate_open;
	}
	// Radiation fog is a morning thing: the sun burns it off by noon and the
	// evening has a little; it forms again under a clear night.
	static const float by_mood[4] = { 1.0f, 0.3f, 0.5f, 0.7f };
	return mist_density * by_mood[sun_mood_index()] * fog_gate_open;
}

// SMOKE AT HALF SIZE (22 Oct). See pipeline_game_hdr_half.
static bool smoke_half_wanted(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_SMOKE_HALF");
		v = !(e && atoi(e) == 0);
	}
	return v != 0;
}

// The half-size smoke pass lights its puffs in the VERTEX function
// (game_smoke_vs), so what the fragment stage reads for the lit-smoke branch
// is bound for the vertex stage as well, at the same indices.
static void bind_smoke_vertex_resources(id<MTLRenderCommandEncoder> enc) {
	[enc setVertexBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	[enc setVertexBuffer:material_params offset:0 atIndex:4];
	[enc setVertexBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:8];
	[enc setVertexBuffer:((gi_detail_ready && gi_dvis_buf) ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:9];
	{
		metal_gi_boxes_t b = gi_boxes;
		if (!gi_detail_ready) {
			b.info[0] = 0.0f;
		}
		[enc setVertexBytes:&b length:sizeof(b) atIndex:10];
	}
	[enc setVertexBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	[enc setVertexTexture:sky_irradiance_lut atIndex:2];
	[enc setVertexTexture:sky_transmittance_lut atIndex:3];
	for (int i = 0; i < 4; i++) {
		[enc setVertexTexture:(gi_vol[i] ?: gi_placeholder) atIndex:9 + i];
		[enc setVertexTexture:((gi_detail_ready && gi_dvol[i]) ? gi_dvol[i] : gi_placeholder) atIndex:18 + i];
	}
	[enc setVertexTexture:aerial_lut atIndex:13];
	[enc setVertexSamplerState:sampler_lut atIndex:1];
	if (device_supports_rt) {
		[enc setVertexAccelerationStructure:(tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in (tlas_ready ? tlas_referenced : placeholder_referenced)) {
			[enc useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageVertex | MTLRenderStageFragment];
		}
	}
}

void render_metal_smoke_half_begin(void) {
	if (in_smoke_half || !frame_enc || !remaster_this_frame || in_director || in_depth_prepass || in_hud_pass
	    || !smoke_half_wanted() || render_metal_ab_off_for("smokehalf") || ref_active || see_through
	    || gi_debug == 3 || taa_this_frame || (recon_this_frame && recon_wanted == RENDER_RECON_TEMPORAL)
	    || !pipeline_smoke_up) {
		return;
	}
	render_metal_flush();
	int hw = max(current_target.x / 2, 1), hh = max(current_target.y / 2, 1);
	if (!smoke_half_tex || (int)smoke_half_tex.width != hw || (int)smoke_half_tex.height != hh) {
		smoke_half_tex = make_target(MTLPixelFormatRGBA16Float, vec2i(hw, hh),
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"smoke half");
		smoke_half_depth = make_target(MTLPixelFormatDepth32Float, vec2i(hw, hh),
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"smoke half depth");
	}
	if (smoke_last && !render_metal_ab_off_for("smokelast")) {
		// Recorded now, encoded once the scene pass has closed (smoke_deferred_encode).
		smoke_half_saved_target = current_target;
		current_target = vec2i(hw, hh);
		in_smoke_half = true;
		smoke_record = true;
		smoke_rec_n = 0;
		return;
	}
	[frame_enc endEncoding];
	frame_enc = nil;

	// The scene's depth at half size: its nearest sample per 2x2.
	MTLRenderPassDescriptor *dp = [MTLRenderPassDescriptor renderPassDescriptor];
	dp.depthAttachment.texture = smoke_half_depth;
	dp.depthAttachment.loadAction = MTLLoadActionDontCare;
	dp.depthAttachment.storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> de = [frame_cb renderCommandEncoderWithDescriptor:dp];
	de.label = @"smoke half depth";
	[de setRenderPipelineState:pipeline_depth_half];
	[de setDepthStencilState:depth_state[1]];   // always, write
	[de setCullMode:MTLCullModeNone];
	[de setFragmentTexture:scene_target_depth atIndex:0];
	float dparams[4] = { depth_reversed ? 1.0f : 0.0f, 0, 0, 0 };
	[de setFragmentBytes:dparams length:sizeof(dparams) atIndex:1];
	[de drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[de endEncoding];

	// The smoke's own pass: over transparent black, the scene's depth loaded.
	MTLRenderPassDescriptor *sp = [MTLRenderPassDescriptor renderPassDescriptor];
	sp.colorAttachments[0].texture = smoke_half_tex;
	sp.colorAttachments[0].loadAction = MTLLoadActionClear;
	sp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
	sp.colorAttachments[0].storeAction = MTLStoreActionStore;
	sp.depthAttachment.texture = smoke_half_depth;
	sp.depthAttachment.loadAction = MTLLoadActionLoad;
	sp.depthAttachment.storeAction = MTLStoreActionDontCare;
	// Timed as "smoke at half size"; the depth downsample before it and the
	// composite after it are small and land on the stages either side.
	gpu_ts_render(sp, GPU_PASS_SMOKE);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:sp];
	frame_enc.label = @"smoke half";
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);
	bind_smoke_vertex_resources(frame_enc);
	smoke_half_saved_target = current_target;
	current_target = vec2i(hw, hh);   // uniforms.screen.zw: the uv the soft edge and the shadow read by
	in_smoke_half = true;
}

// The half-size smoke pass's three encoders: the scene's depth taken down,
// the smoke over transparent black, and the composite over the scene.
// Shared by the 22 Oct path (mid-scene) and the deferred one (after it).
static void smoke_half_encode(void (^draw)(id<MTLRenderCommandEncoder>)) {
	int hw = (int)smoke_half_tex.width, hh = (int)smoke_half_tex.height;
	MTLRenderPassDescriptor *dp = [MTLRenderPassDescriptor renderPassDescriptor];
	dp.depthAttachment.texture = smoke_half_depth;
	dp.depthAttachment.loadAction = MTLLoadActionDontCare;
	dp.depthAttachment.storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> de = [frame_cb renderCommandEncoderWithDescriptor:dp];
	de.label = @"smoke half depth";
	[de setRenderPipelineState:pipeline_depth_half];
	[de setDepthStencilState:depth_state[1]];   // always, write
	[de setCullMode:MTLCullModeNone];
	[de setFragmentTexture:scene_target_depth atIndex:0];
	float dparams[4] = { depth_reversed ? 1.0f : 0.0f, 0, 0, 0 };
	[de setFragmentBytes:dparams length:sizeof(dparams) atIndex:1];
	[de drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[de endEncoding];

	MTLRenderPassDescriptor *sp = [MTLRenderPassDescriptor renderPassDescriptor];
	sp.colorAttachments[0].texture = smoke_half_tex;
	sp.colorAttachments[0].loadAction = MTLLoadActionClear;
	sp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
	sp.colorAttachments[0].storeAction = MTLStoreActionStore;
	sp.depthAttachment.texture = smoke_half_depth;
	sp.depthAttachment.loadAction = MTLLoadActionLoad;
	sp.depthAttachment.storeAction = MTLStoreActionDontCare;
	gpu_ts_render(sp, GPU_PASS_SMOKE);
	id<MTLRenderCommandEncoder> se = [frame_cb renderCommandEncoderWithDescriptor:sp];
	se.label = @"smoke half";
	[se setFrontFacingWinding:MTLWindingCounterClockwise];
	MTLViewport vp = { 0, 0, hw, hh, 0, 1 };
	[se setViewport:vp];
	bind_game_resources(se);
	bind_smoke_vertex_resources(se);
	draw(se);
	[se endEncoding];

	MTLRenderPassDescriptor *up = [MTLRenderPassDescriptor renderPassDescriptor];
	up.colorAttachments[0].texture = scene_target_color;
	up.colorAttachments[0].loadAction = MTLLoadActionLoad;
	up.colorAttachments[0].storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> ue = [frame_cb renderCommandEncoderWithDescriptor:up];
	ue.label = @"smoke up";
	[ue setRenderPipelineState:pipeline_smoke_up];
	[ue setCullMode:MTLCullModeNone];
	[ue setFragmentTexture:smoke_half_tex atIndex:0];
	[ue setFragmentTexture:smoke_half_depth atIndex:1];
	[ue setFragmentTexture:scene_target_depth atIndex:2];
	[ue drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[ue endEncoding];
}

// The recorded smoke, after the scene pass has closed (scene_post).
static void smoke_deferred_encode(void) {
	if (!smoke_pending) {
		return;
	}
	smoke_pending = false;
	if (smoke_rec_n == 0 || !smoke_half_tex) {
		return;
	}
	__typeof__(uniforms) saved_u = uniforms;
	vec2i_t saved_target = current_target;
	id<MTLRenderCommandEncoder> saved_enc = frame_enc;
	smoke_half_encode(^(id<MTLRenderCommandEncoder> se) {
		frame_enc = se;
		current_target = vec2i((int)smoke_half_tex.width, (int)smoke_half_tex.height);
		for (int i = 0; i < smoke_rec_n; i++) {
			const smoke_rec_t *r = &smoke_rec[i];
			[se setRenderPipelineState:pipeline_game_hdr_half[r->blend]];
			[se setDepthStencilState:(depth_reversed ? (depth_preloaded ? depth_state_rev_eq : depth_state_rev) : depth_state)
				[(r->dtest ? 2 : 0) | (r->dwrite ? 1 : 0)]];
			[se setCullMode:r->cull ? MTLCullModeBack : MTLCullModeNone];
			[se setDepthBias:(depth_reversed ? r->bias : -r->bias) slopeScale:(depth_reversed ? -r->slope : r->slope) clamp:0];
			[se setVertexBuffer:vertex_ring[vertex_ring_slot] offset:r->offset atIndex:0];
			uniforms = r->u;
			[se setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
			[se setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
			[se drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:r->tris * 3];
		}
	});
	uniforms = saved_u;
	current_target = saved_target;
	frame_enc = saved_enc;
	smoke_rec_n = 0;
}

void render_metal_smoke_half_end(void) {
	if (!in_smoke_half) {
		return;
	}
	render_metal_flush();
	if (smoke_record) {
		smoke_record = false;
		in_smoke_half = false;
		current_target = smoke_half_saved_target;
		smoke_pending = smoke_rec_n > 0;
		return;
	}
	[frame_enc endEncoding];
	frame_enc = nil;
	in_smoke_half = false;
	current_target = smoke_half_saved_target;

	// Laid over the scene, then the scene pass reopened as it was left.
	MTLRenderPassDescriptor *up = [MTLRenderPassDescriptor renderPassDescriptor];
	up.colorAttachments[0].texture = scene_target_color;
	up.colorAttachments[0].loadAction = MTLLoadActionLoad;
	up.colorAttachments[0].storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> ue = [frame_cb renderCommandEncoderWithDescriptor:up];
	ue.label = @"smoke up";
	[ue setRenderPipelineState:pipeline_smoke_up];
	[ue setCullMode:MTLCullModeNone];
	[ue setFragmentTexture:smoke_half_tex atIndex:0];
	[ue setFragmentTexture:smoke_half_depth atIndex:1];
	[ue setFragmentTexture:scene_target_depth atIndex:2];
	[ue drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[ue endEncoding];

	scene_pass_reopen = true;
	scene_pass_open(GPU_PASS_SCENE2);
	scene_pass_reopen = false;
}

void render_metal_set_focus(float distance, float strength) {
	dof_focus = distance;
	dof_strength = max(strength, 0.0f);
}

// Where this frame's depth of field leaves the picture alone (render.h).
#define DOF_KEEP_MAX 6
static float dof_keep[DOF_KEEP_MAX][4];
static float dof_keep_feather[DOF_KEEP_MAX];
static int dof_keep_n = 0;

void render_metal_set_focus_keepouts(const float *rects, const float *feather, int count) {
	dof_keep_n = rects ? clamp(count, 0, DOF_KEEP_MAX) : 0;
	for (int i = 0; i < dof_keep_n; i++) {
		memcpy(dof_keep[i], rects + i * 4, sizeof(dof_keep[i]));
		dof_keep_feather[i] = feather ? max(feather[i], 0.0f) : 0.0f;
	}
}

// The dof kernel's block: the focus, the circle's scale in pixels and its
// cap, how many keep-outs; then six rectangles; then six feathers (x).
#define DOF_PARAM_ROWS (1 + 2 * DOF_KEEP_MAX)
static void dof_params(float dp[DOF_PARAM_ROWS][4], float focus, float scale, bool keepouts) {
	memset(dp, 0, sizeof(float) * 4 * DOF_PARAM_ROWS);
	dp[0][0] = focus;
	dp[0][1] = scale;
	dp[0][2] = 10.0f;
	dp[0][3] = keepouts ? (float)dof_keep_n : 0.0f;
	for (int i = 0; keepouts && i < dof_keep_n; i++) {
		memcpy(dp[1 + i], dof_keep[i], sizeof(dof_keep[i]));
		dp[1 + DOF_KEEP_MAX + i][0] = dof_keep_feather[i];
	}
}

void render_metal_set_photo(bool on) {
	photo_mode = on;
}

void render_metal_set_heat_sources(const render_heat_t *sources, int count) {
	heat_count = (cinematic_wanted && sources && !render_metal_ab_off_for("haze")) ? clamp(count, 0, RENDER_HEAT_MAX) : 0;
	if (heat_count > 0) {
		memcpy(heat_sources, sources, sizeof(render_heat_t) * (size_t)heat_count);
	}
}

// THE SHIELD'S PANES, for the distortion stage (`distort`, buffer 5): a header
// (x shields, y planes), the planes, then four float4 a shield.
static float shield_gpu[4 + RENDER_SHIELD_PLANES * 4 + RENDER_SHIELD_MAX * 16];
static int shield_n = 0;

void render_metal_set_shield_volumes(const render_shield_t *shields, int count, const float *planes, int plane_count) {
	// No panes under the VECTOR LOOK: the frosting blurred a shielded rival
	// into a white smear beside the road (Altima, 24 Oct). Its shell is
	// drawn as its facets' edges instead (vector_shade).
	shield_n = (cinematic_wanted && shields && planes && !vector_this_frame) ? clamp(count, 0, RENDER_SHIELD_MAX) : 0;
	int np = clamp(plane_count, 0, RENDER_SHIELD_PLANES);
	shield_gpu[0] = (float)shield_n;
	shield_gpu[1] = (float)np;
	if (shield_n == 0) {
		return;
	}
	memcpy(&shield_gpu[4], planes, sizeof(float) * 4 * (size_t)np);
	float *o = &shield_gpu[4 + RENDER_SHIELD_PLANES * 4];
	for (int i = 0; i < shield_n; i++, o += 16) {
		const render_shield_t *sh = &shields[i];
		o[0] = sh->pos.x; o[1] = sh->pos.y; o[2] = sh->pos.z; o[3] = sh->strength;
		o[4] = sh->x.x; o[5] = sh->x.y; o[6] = sh->x.z; o[7] = sh->radius;
		o[8] = sh->y.x; o[9] = sh->y.y; o[10] = sh->y.z; o[11] = 0.0f;
		o[12] = sh->z.x; o[13] = sh->z.y; o[14] = sh->z.z; o[15] = 0.0f;
	}
}

void render_metal_set_heat_shimmer(float strength) {
	if (!shimmer_forced) {
		shimmer = strength;
	}
}

// SKY EVENTS (ARRIDOS_POLISH 7c): set once a race, placed against the camera
// every frame in set_view.
static uint32_t sky_seed = 0;
static float sky_launch_at = RENDER_NO_LAUNCH;
static float sky_pad[2], sky_launch_heading, sky_launch_scale = 1.0f;
static int sky_contrails = 0;
static float sky_centre[2];

void render_metal_set_sky_events(uint32_t seed, float launch_at, float pad_x, float pad_z, float heading_deg, float scale,
                                 int contrails, float centre_x, float centre_z) {
	sky_seed = seed;
	sky_launch_at = launch_at;
	sky_pad[0] = pad_x;
	sky_pad[1] = pad_z;
	sky_launch_heading = heading_deg * (float)M_PI / 180.0f;
	sky_launch_scale = scale;
	sky_contrails = clamp(contrails, 0, 4);
	sky_centre[0] = centre_x;
	sky_centre[1] = centre_z;
}

static float sky_hash01(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
	return (float)(x & 0xffffff) / (float)0x1000000;
}

// The shader's launch_pos, for the plume's bounding cone.
static void sky_launch_pos_at(const float pad[2], float heading, float t, float out[3]) {
	float h = 0.004f * t * t + 0.000006f * t * t * t;
	float tt = fmaxf(t - 20.0f, 0.0f);
	float r = 0.00015f * tt * tt * tt;
	out[0] = pad[0] + cosf(heading) * r;
	out[1] = h;
	out[2] = pad[1] + sinf(heading) * r;
}

static void sky_launch_pos(float t, float out[3]) {
	sky_launch_pos_at(sky_pad, sky_launch_heading, t, out);
}

// A SPACEPORT (Firestar, 12 Oct; the author: "Rockets more regular on this one, and
// launching a lot closer to us"): launches every `period` seconds, give or take
// a quarter, from a cluster of pads `spread` km either side of the first, each
// plume living `plume` seconds. Zero period is the one launch a race may have.
static float spaceport_period = 0.0f, spaceport_plume = 0.0f, spaceport_spread = 0.0f;

void render_metal_set_spaceport(float period_s, float plume_s, float spread_km) {
	spaceport_period = period_s;
	spaceport_plume = plume_s;
	spaceport_spread = spread_km;
}

// One launch into a slot: its pad relative to the camera, its age, its
// heading, and a cone round its whole plume (or none, cos 2).
static void sky_launch_slot(const float pad[2], float heading, float t, float plume, float cam_x, float cam_z,
                            float out[4], float cone[4]) {
	out[0] = pad[0] - cam_x;
	out[1] = pad[1] - cam_z;
	out[2] = (t > 0.0f && t < plume + 170.0f) ? t : -1.0f;
	out[3] = heading;
	cone[0] = cone[1] = cone[2] = 0.0f;
	cone[3] = 2.0f;
	if (out[2] <= 0.0f) {
		return;
	}
	float t0 = fmaxf(0.0f, t - plume);
	float dirs[9][3], mid[3] = {0, 0, 0};
	for (int k = 0; k < 9; k++) {
		float p[3];
		sky_launch_pos_at(pad, heading, t0 + (t - t0) * k / 8.0f, p);
		p[0] -= cam_x;
		p[2] -= cam_z;
		float l = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
		for (int c = 0; c < 3; c++) {
			dirs[k][c] = p[c] / fmaxf(l, 1e-3f);
			mid[c] += dirs[k][c];
		}
	}
	float ml = sqrtf(mid[0] * mid[0] + mid[1] * mid[1] + mid[2] * mid[2]);
	float cosr = 1.0f;
	for (int c = 0; c < 3; c++) {
		mid[c] /= fmaxf(ml, 1e-6f);
	}
	for (int k = 0; k < 9; k++) {
		cosr = fminf(cosr, dirs[k][0] * mid[0] + dirs[k][1] * mid[1] + dirs[k][2] * mid[2]);
	}
	// Margin for the plume's width and the flame's halo - wider for a pad
	// close by, where the column is a broad thing.
	float pd = sqrtf(out[0] * out[0] + out[1] * out[1]);
	float ang = acosf(fmaxf(fminf(cosr, 1.0f), -1.0f)) + 0.12f + fminf(1.5f / fmaxf(pd, 0.5f), 1.0f);
	for (int c = 0; c < 3; c++) {
		cone[c] = mid[c];
	}
	cone[3] = cosf(fminf(ang, 3.1f));
}

static void sky_events_place(float cam_x, float cam_z) {
	// The launch, relative to the camera, and a cone round its whole plume.
	float plume = spaceport_period > 0.0f && spaceport_plume > 0.0f ? spaceport_plume : 300.0f;
	atmosphere.launch_c[0] = spaceport_period > 0.0f ? plume : 0.0f;
	atmosphere.launch_c[1] = spaceport_period > 0.0f ? 1.6f : 0.0f;
	atmosphere.launch_c[2] = spaceport_period > 0.0f ? 0.6f : 0.0f;
	atmosphere.launch_b[0] = sky_launch_scale;
	{
		static int dbg = -1;
		if (dbg < 0) {
			dbg = getenv("WIPEOUT_SKY_DEBUG") ? atoi(getenv("WIPEOUT_SKY_DEBUG")) : 0;
		}
		atmosphere.launch_b[1] = (float)dbg;
		// The sky below the horizon reads the horizon's haze (sky_draw_luminance_behind).
		static int sky_ground = -1;
		if (sky_ground < 0) {
			sky_ground = getenv("WIPEOUT_SKY_GROUND") ? atoi(getenv("WIPEOUT_SKY_GROUND")) != 0 : 1;
		}
		atmosphere.ground_albedo[3] = (float)sky_ground;
	}
	for (int i = 0; i < 3; i++) {
		atmosphere.launch_more[i][2] = -1.0f;
		atmosphere.launch_more_cone[i][3] = 2.0f;
	}
	if (spaceport_period <= 0.0f || sky_launch_at <= RENDER_NO_LAUNCH) {
		float t = sky_launch_at > RENDER_NO_LAUNCH ? weather_time - sky_launch_at : -1.0f;
		sky_launch_slot(sky_pad, sky_launch_heading, t, plume, cam_x, cam_z, atmosphere.launch, atmosphere.launch_cone);
	}
	else {
		// The schedule: launch k at first + k periods, each a quarter early
		// or late by its hash; the four most recent still in the sky take the
		// four slots. Each from its own pad of the cluster, pitching over a
		// little either side of the first's heading.
		float P = spaceport_period;
		int newest = (int)floorf((weather_time - sky_launch_at) / P) + 1;
		int slot = 0;
		for (int k = newest; k >= 0 && k > newest - 10 && slot < 4; k--) {
			float at = sky_launch_at + k * P + (sky_hash01(sky_seed + 7919u * (uint32_t)k) - 0.5f) * 0.5f * P;
			if (k == 0) {
				at = sky_launch_at;
			}
			float t = weather_time - at;
			if (t <= 0.0f || t >= plume + 170.0f) {
				continue;
			}
			float pad[2];
			float side = (sky_hash01(sky_seed * 31u + (uint32_t)k) - 0.5f) * 2.0f * spaceport_spread;
			float back = (sky_hash01(sky_seed * 17u + 3u * (uint32_t)k) - 0.5f) * spaceport_spread;
			float bear = atan2f(sky_pad[1] - sky_centre[1], sky_pad[0] - sky_centre[0]);
			pad[0] = sky_pad[0] - sinf(bear) * side + cosf(bear) * back;
			pad[1] = sky_pad[1] + cosf(bear) * side + sinf(bear) * back;
			float heading = sky_launch_heading + (sky_hash01(sky_seed * 13u + (uint32_t)k) - 0.5f) * 0.8f;
			if (slot == 0) {
				sky_launch_slot(pad, heading, t, plume, cam_x, cam_z, atmosphere.launch, atmosphere.launch_cone);
			}
			else {
				sky_launch_slot(pad, heading, t, plume, cam_x, cam_z, atmosphere.launch_more[slot - 1], atmosphere.launch_more_cone[slot - 1]);
			}
			slot++;
		}
		if (slot == 0) {
			atmosphere.launch[2] = -1.0f;
			atmosphere.launch_cone[3] = 2.0f;
		}
	}
	// The contrails: each aircraft crosses the sky in 200 s, a new one every
	// seven minutes, entering from a ring 25 km round the circuit toward the
	// far side - each a pure function of the seed, its index and its turn.
	for (int i = 0; i < 4; i++) {
		if (i >= sky_contrails) {
			atmosphere.contrail[i][3] = -1.0f;
			continue;
		}
		float period = 420.0f;
		float tau = weather_time + period * sky_hash01(sky_seed ^ (0x9e3779b9u * (uint32_t)(i + 1)));
		uint32_t turn = (uint32_t)floorf(tau / period);
		float tin = tau - turn * period;
		uint32_t h = sky_seed ^ (0x85ebca6bu * (uint32_t)(i + 1)) ^ (0xc2b2ae35u * (turn + 1));
		float a0 = 6.2831853f * sky_hash01(h);
		float cross = (sky_hash01(h * 3u + 1u) - 0.5f) * 1.2f;
		float sx = sky_centre[0] + 25.0f * cosf(a0), sz = sky_centre[1] + 25.0f * sinf(a0);
		atmosphere.contrail[i][0] = sx - cam_x;
		atmosphere.contrail[i][1] = sz - cam_z;
		atmosphere.contrail[i][2] = a0 + 3.14159265f + cross;
		atmosphere.contrail[i][3] = tin;
	}
}

// THE GRADE FOLLOWS ADAPTATION, NOT THE CLOCK. The eye sees with its rods
// only where the light is dim enough; under the mine's lamps it is the cones
// again, and the first captures showed it - the grade turned the lamp-lit
// tunnel grey, darker than the same tunnel at noon. So the strength rides on
// the exposure the meter chose: whole within a stop of the mood (the open
// ground) and gone four stops above it, where a lit tunnel is exposed.
// Calibrated against the tunnels' 2.5 and a night mood near -4.
static float night_grade_now(void) {
	// The VECTOR LOOK keeps its hues: the day-for-night grade pulls the
	// darks toward a desaturated blue, and the lines are the darks.
	if (!sun_is_moon() || vector_this_frame) {
		return 0.0f;
	}
	return night_grade * clamp((exposure_mood_ev + 4.0f - exposure_ev100) / 3.0f, 0.0f, 1.0f);
}

// The night's per-frame numbers (ARRIDOS_POLISH 8a). The stars and the disc
// are set against the MOOD's exposure, so they display at their chosen levels
// on open ground and dim with the rest of the sky inside a tunnel, which is
// exposed for its lamps. The sky pass writes v * sky_scale and the tonemap
// multiplies by 2^-EV, so a level L wants v = L * 2^mood / sky_scale.
static void night_place(void) {
	if (!sun_is_moon()) {
		return;
	}
	float to_sky = powf(2.0f, exposure_mood_ev) / fmaxf(sky_scale, 1e-6f);
	float moon_l = 0.2126f * atmosphere.sun_illuminance[0] + 0.7152f * atmosphere.sun_illuminance[1]
	             + 0.0722f * atmosphere.sun_illuminance[2];
	// The VECTOR LOOK's sky is its stars (the author, 24 Oct: "a starfield seems to
	// work well ... a black sky is not quite as good"): every circuit has
	// them, Korodera's smog included, and half again brighter.
	float stars_k = vector_on() ? fmaxf(pack_star_scale, 1.0f) * 2.5f : pack_star_scale;
	// A circuit exposed for its own lamps (Firestar's colony, eight stops over
	// its moonlit mood) shows no star, moon or glow at the mood's placement:
	// with `follow` they are placed part way toward the frame's own exposure.
	float airglow_to_sky = to_sky;
	to_sky *= powf(2.0f, night_follow * fmaxf(exposure_ev100 - exposure_mood_ev, 0.0f));
	atmosphere.night[1] = (ab_feature_stars && ab_off) ? 0.0f : star_level * stars_k * to_sky;
	// The airglow, a display level like the town's glow; night_b's spare lane.
	atmosphere.night_b[3] = airglow_level * airglow_to_sky;
	atmosphere.night[2] = weather_time;
	atmosphere.storm[3] = night_moons == 1 ? 1.0f : 0.0f;
	atmosphere.night_b[0] = moon_disc * to_sky / fmaxf(moon_l, 1e-12f);
	// The launch's flame is an emitter in the sun's units - by day it rides on
	// sun_illuminance, which is (1, 1, 1). At night that is the moon, so the
	// flame takes its own unit, with 0.7 of the exposure's move taken out as
	// every emissive draw has (render_metal_set_effect).
	atmosphere.night_b[1] = powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV));
	// The town's glow (Altima): a display level of 0.07 at its brightest - a
	// tenth of a bright star - times the pack's; launch_b's two spare lanes.
	// None under the vector look (the author, 13 Nov: "a golden glow in the sky in
	// vector altima races ... remove it"): the look keeps the stars, and the
	// glow rode in with them.
	atmosphere.launch_b[2] = vector_on() ? 0.0f : town_glow_level * 0.07f * to_sky;
	atmosphere.launch_b[3] = town_glow_bearing;
}

// A town's light on the night sky (render.h). Takes effect at the next night
// frame; night_place scales it with the stars.
void render_metal_set_town_glow(float level, float bearing_deg) {
	town_glow_level = fmaxf(level, 0.0f);
	town_glow_bearing = bearing_deg * (float)M_PI / 180.0f;
	atmosphere.launch_b[2] = 0.0f;
}

// The irradiance volume's probe spacing for the next world (render.h),
// unless WIPEOUT_GI_CELL forced it.
void render_metal_set_gi_cell(float units) {
	if (!getenv("WIPEOUT_GI_CELL")) {
		gi_cell = units > 0.0f ? max(200.0f, units) : GI_CELL_DEFAULT;
	}
}

// A tunnel's exposure by day, and its most at night (render.h), unless
// WIPEOUT_TUNNEL_EV forced it.
void render_metal_set_tunnel_ev(float ev, float night_ev) {
	if (!getenv("WIPEOUT_TUNNEL_EV")) {
		exposure_tunnel_ev = ev;
		exposure_tunnel_ev_night = night_ev;
	}
	if (getenv("WIPEOUT_TUNNEL_EV_NIGHT")) {
		exposure_tunnel_ev_night = atof(getenv("WIPEOUT_TUNNEL_EV_NIGHT"));
	}
}

// A tunnel's exposure at night against the light read ahead (render.h).
void render_metal_set_night_tunnel_offset(float stops) {
	if (!night_tunnel_offset_forced) {
		night_tunnel_offset = stops;
	}
}

// Sprite lamps for the bake (render.h): a change rebuilds the lamp list and
// the volume at the next bake.
void render_metal_set_gi_point_lamps(const vec3_t *pos, const vec3_t *tint, int n, float radius, vec3_t radiance, bool night_only) {
	n = clamp(n, 0, GI_POINT_LAMPS_MAX);
	if (n > 0) {
		memcpy(gi_point_lamp_pos, pos, sizeof(vec3_t) * n);
	}
	gi_point_lamps_tinted = tint != NULL && n > 0;
	if (gi_point_lamps_tinted) {
		memcpy(gi_point_lamp_tint, tint, sizeof(vec3_t) * n);
	}
	gi_point_lamps_night_only = night_only;
	gi_point_lamps_n = n;
	gi_point_lamp_radius = radius;
	gi_point_lamp_radiance = radiance;
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
}

// THE STORM's flash this frame (particle.c, storm_update): strength and the
// bolt's bearing from the camera in the plan.
void render_metal_set_storm(float flash, float bx, float bz) {
	atmosphere.storm[0] = flash;
	atmosphere.storm[1] = bx;
	atmosphere.storm[2] = bz;
	atmosphere.storm[3] = night_moons == 1 ? 1.0f : 0.0f;
}

void render_metal_set_weather_time(float seconds) {
	weather_time = seconds;
}

// The ground dust layer (ARRIDOS_POLISH 6): its density at the ground in
// multiples of clean air's aerosol, and its scale height. Like the haze, a
// change rebuilds everything made of the air.
void render_metal_set_dust(float amount, float height_km) {
	if (dust_forced || (amount == dust && height_km == dust_height_km)) {
		return;
	}
	dust = amount;
	dust_height_km = height_km;
	sky_set_atmosphere();
	printf("atmosphere: dust %.1f over %.2f km\n", dust, dust_height_km);
}

// How much of the 1995 texel a SURFACE material keeps as macro variation,
// for one material: Korodera's factory brick keeps its painted windows. A
// WIPEOUT_MAT_MACRO override wins, as it does for every material.
void render_metal_set_material_macro(int material, float macro) {
	if (material < 0 || material >= materials_len || getenv("WIPEOUT_MAT_MACRO")) {
		return;
	}
	material_macro_of[material] = macro;
	((float *)material_params.contents)[material_row(material) * 4 + 2] = macro;
	gi_tri_albedo_dirty = true;
}

void render_metal_set_aerosol(const float *albedo, const float *ground, float g) {
	float a[3] = { 0.9f, 0.9f, 0.9f };
	float gr[3] = { 0.30f, 0.19f, 0.13f };
	for (int i = 0; i < 3; i++) {
		a[i] = albedo ? albedo[i] : a[i];
		gr[i] = ground ? ground[i] : gr[i];
	}
	// WIPEOUT_AEROSOL=r,g,b forces the albedo, for a sweep.
	float f[3];
	const char *ev = getenv("WIPEOUT_AUTOPILOT") ? getenv("WIPEOUT_AEROSOL") : NULL;
	if (ev && sscanf(ev, "%f,%f,%f", &f[0], &f[1], &f[2]) == 3) {
		memcpy(a, f, sizeof(a));
		albedo = a;
	}
	if (getenv("WIPEOUT_AUTOPILOT") && getenv("WIPEOUT_AEROSOL_G")) {
		g = (float)atof(getenv("WIPEOUT_AEROSOL_G"));
	}
	g = g > 0.0f ? g : 0.80f;
	if (!memcmp(a, aerosol_ssa, sizeof(a)) && !memcmp(gr, aerosol_ground, sizeof(gr)) && g == aerosol_g) {
		return;
	}
	memcpy(aerosol_ssa, a, sizeof(a));
	aerosol_default = albedo == NULL;
	aerosol_g = g;
	memcpy(aerosol_ground, gr, sizeof(gr));
	sky_set_atmosphere();
	printf("atmosphere: aerosol albedo %.2f %.2f %.2f, g %.2f, ground %.2f %.2f %.2f\n", a[0], a[1], a[2], g, gr[0], gr[1], gr[2]);
}

// The circuit's most open bearing (race.c, from track_bake_sky_open), as
// atan2(z, x) in degrees - which the atmosphere's azimuth, measured from +z
// toward +x, turns into 90 less it.
void render_metal_set_moon_bearing(float deg) {
	vector_open_bearing = deg;   // RAINBOW++'s synthwave sun stands here too
	if (moon_azimuth_forced) {
		return;
	}
	float az = 90.0f - deg;
	az -= 360.0f * floorf(az / 360.0f);
	if (az == moon_azimuth) {
		return;
	}
	moon_azimuth = az;
	printf("atmosphere: the moon stands at bearing %.0f (azimuth %.0f), %.0f degrees up\n", deg, az, moon_elevation);
	if (sun_is_moon()) {
		sky_set_atmosphere();
	}
}

// The menu's TIME OF DAY, at each race's grid. A run that forced a sun keeps
// it, so a recipe means what it says whatever the save holds; and a preset
// already in force is left alone rather than rebuilt.
void render_metal_set_hdr_compare(bool sdr) {
	hdr_compare = sdr;
}

bool render_metal_hdr_compare(void) {
	return hdr_compare;
}

void render_metal_set_time_of_day(int preset) {
	int n = (int)(sizeof(sun_presets) / sizeof(sun_presets[0]));
	preset = ((preset % n) + n) % n;
	if (sun_forced || (preset == sun_preset && !sun_free)) {
		return;
	}
	render_metal_set_sun_preset(preset);
	printf("sun: %s, the race's time of day\n", sun_presets[sun_preset].name);
}

void render_metal_set_sun_preset(int preset) {
	int n = (int)(sizeof(sun_presets) / sizeof(sun_presets[0]));
	sun_preset = ((preset % n) + n) % n;
	sun_free = false;
	gi_scrub_pending = false;
	sun_scrub_t = -10.0;
	sky_set_atmosphere();
}

// TIME OF DAY, SCRUBBED: move the clock by `hours` (the triggers, race.c).
// Photoreal frames only - the 1995 sky has no sun to move.
void render_metal_scrub_time_of_day(float hours) {
	if (hours == 0.0f || !remaster_wanted || !world_light || !content_pack) {
		return;
	}
	if (!sun_free) {
		static const float tod_of[4] = { 6.83f, 12.0f, 17.58f, 0.0f };
		sun_tod = tod_of[sun_preset & 3];
		sun_free = true;
	}
	sun_tod = fmodf(sun_tod + hours + 48.0f, 24.0f);
	sun_scrub_t = platform_now();
	sky_set_atmosphere();
}

// The scrubbed clock in hours, or -1 while a preset stands.
float render_metal_time_of_day(void) {
	return sun_free ? sun_tod : -1.0f;
}

int render_metal_sun_preset(void) {
	return sun_preset;
}

const char *render_metal_sun_preset_name(void) {
	return sun_presets[sun_preset].name;
}


// ---------------------------------------------------------------------------
// lifecycle

void render_metal_init(vec2i_t size) {
	mtl_device = (__bridge id<MTLDevice>)platform_metal_device();
	mtl_queue = (__bridge id<MTLCommandQueue>)platform_metal_queue();
	error_if(!mtl_device || !mtl_queue, "render_metal_init: platform_metal_init has not run");
	if (getenv("WIPEOUT_GI_ASYNC")) {
		gi_async_enabled = atoi(getenv("WIPEOUT_GI_ASYNC")) != 0;
	}
	if (getenv("WIPEOUT_GI_START_ASYNC")) {
		gi_start_async = atoi(getenv("WIPEOUT_GI_START_ASYNC")) != 0;
	}
	if (getenv("WIPEOUT_GI_SLICE_MS")) {
		gi_slice_ms = (float)atof(getenv("WIPEOUT_GI_SLICE_MS"));
	}
	if (getenv("WIPEOUT_GI_SLICE")) {
		gi_slice_ms = 0.0f;   // a fixed slice, the 17 Oct behaviour
		gi_slice_probes = max(1000, atoi(getenv("WIPEOUT_GI_SLICE")));
	}

	// The library is compiled from source at boot. A failure here is fatal and
	// SAYS WHY: a Metal compile error arrives as an NSError nobody reads, and a
	// nil pipeline draws nothing at all - which is indistinguishable from a
	// working renderer with nothing to draw.
	// SKY_COMMON before BODY: the scene lighting reads the atmosphere's tables,
	// and MSL is declare-before-use. The sky FRAGMENTS stay last, because they
	// take blit_out, which BODY declares.
	// The atlas's size reaches the shaders as a constant written here, so the
	// C defines are the one source of truth (MSL_SOURCE stringifies, so a
	// #define cannot reach them - CLAUDE.md).
	NSString *src = [NSString stringWithFormat:@"%sconstant float2 ATLAS_PX = float2(%d.0, %d.0);\nconstant bool LEAN_SHADE = false;\n%s%s%s%s",
		MSL_PROLOGUE, ATLAS_PIXELS, ATLAS_PIXELS_H, MSL_SKY_COMMON, MSL_BODY, MSL_SKY, MSL_GI];
	// WIPEOUT_GI_NONLINEAR=1: the irradiance volume read through Hazel's
	// non-linear L1 reconstruction (gi_sh_eval) instead of linearly - off by
	// default, because measured it loses by day.
	if (getenv("WIPEOUT_GI_NONLINEAR") && atoi(getenv("WIPEOUT_GI_NONLINEAR")) != 0) {
		NSString *off = @"gi_nonlinear_on = 0.0";
		error_if([src rangeOfString:off].location == NSNotFound, "render_metal: gi_nonlinear_on not found in the shader source");
		src = [src stringByReplacingOccurrencesOfString:off withString:@"gi_nonlinear_on = 1.0"];
	}
	NSError *err = nil;
	double t0 = platform_now();
	// TWO LIBRARIES. The photoreal scene and the prepass must agree on depth
	// to the bit (depth_reuse), so their pipelines come from a library with
	// invariant positions; that changes code generation, and CLASSIC - the
	// parity reference - must not move, so everything else comes from the
	// plain one (measured: CLASSIC off by up to 74 levels on a few pixels with
	// one invariant library for all). About a millisecond each, cached.
	MTLCompileOptions *copt = [[MTLCompileOptions alloc] init];
	copt.preserveInvariance = YES;
	id<MTLLibrary> lib_inv = [mtl_device newLibraryWithSource:src options:copt error:&err];
	error_if(!lib_inv, "render_metal: shader library (invariant) failed to compile:\n%s",
		err ? err.localizedDescription.UTF8String : "unknown");
	// The lean copy (see texture_hull_class), invariant like the scene's own.
	lean_enabled = !getenv_flag_off("WIPEOUT_LEAN");
	id<MTLLibrary> lib_lean = nil;
	if (lean_enabled) {
		error_if([src rangeOfString:@"LEAN_SHADE = false"].location == NSNotFound, "render_metal: LEAN_SHADE not found in the shader source");
		lib_lean = [mtl_device newLibraryWithSource:[src stringByReplacingOccurrencesOfString:@"LEAN_SHADE = false" withString:@"LEAN_SHADE = true"] options:copt error:&err];
		error_if(!lib_lean, "render_metal: shader library (lean) failed to compile:\n%s",
			err ? err.localizedDescription.UTF8String : "unknown");
	}
	src = [src stringByReplacingOccurrencesOfString:@"[[position, invariant]]" withString:@"[[position]]"];
	id<MTLLibrary> lib = [mtl_device newLibraryWithSource:src options:nil error:&err];
	error_if(!lib, "render_metal: shader library failed to compile:\n%s",
		err ? err.localizedDescription.UTF8String : "unknown");
	printf("metal: shader library compiled in %.0f ms\n", (platform_now() - t0) * 1000.0);

	MTLPixelFormat bb = bb_format();
	pipeline_game[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "game_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "game_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_present = make_pipeline(lib, "blit_vs", "blit_fs",
		(MTLPixelFormat)platform_metal_drawable_format(), MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_blit = make_pipeline(lib, "blit_vs", "blit_fs", bb, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// MOVIE EXPORT: into the 8-bit file. An HDR window's backbuffer is
	// half-float display values; the export rolls the curve off to SDR white
	// (hdr_target), so writing it into 8 bits clips nothing that mattered.
	pipeline_movie = make_pipeline(lib, "blit_vs", "blit_fs", MTLPixelFormatBGRA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_blit_hdr = make_pipeline(lib, "blit_vs", "blit_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_atlas_copy = make_pipeline(lib, "blit_vs", "atlas_copy_fs", MTLPixelFormatRGBA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);

	// The same geometry again, writing motion vectors beside the colour. A
	// separate set because a pipeline's attachments must match the pass's, and
	// the HUD pass has no motion target.
	pipeline_game_mv[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "game_mv_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_game_mv[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "game_mv_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);

	// The same two sets again against a float colour target, for REMASTER. The
	// shader is identical - only the attachment format differs, and the space
	// it writes is chosen by a uniform.
	MTLPixelFormat hdr = MTLPixelFormatRGBA16Float;
	pipeline_game_hdr[RENDER_BLEND_NORMAL]     = make_pipeline(lib_inv, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game_hdr[RENDER_BLEND_LIGHTER]    = make_pipeline(lib_inv, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game_hdr_mv[RENDER_BLEND_NORMAL]  = make_pipeline(lib_inv, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_game_hdr_mv[RENDER_BLEND_LIGHTER] = make_pipeline(lib_inv, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_terrain_hdr    = make_pipeline(lib_inv, "game_vs", "game_terrain_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// The half-size smoke pass (render_metal_smoke_half_begin).
	pipeline_game_hdr_half[RENDER_BLEND_NORMAL]  = make_pipeline(lib_inv, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game_hdr_half[RENDER_BLEND_LIGHTER] = make_pipeline(lib_inv, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_depth_half = make_pipeline(lib, "blit_vs", "depth_half_fs", MTLPixelFormatInvalid, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_smoke_up = make_pipeline(lib, "blit_vs", "smoke_up_fs", hdr, MTLPixelFormatInvalid, PIPE_BLEND_PREMUL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_terrain_hdr_mv = make_pipeline(lib_inv, "game_vs", "game_terrain_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	if (lib_lean) {
		pipeline_game_hdr_lean[RENDER_BLEND_NORMAL]     = make_pipeline(lib_lean, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_hdr_lean[RENDER_BLEND_LIGHTER]    = make_pipeline(lib_lean, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_hdr_mv_lean[RENDER_BLEND_NORMAL]  = make_pipeline(lib_lean, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_game_hdr_mv_lean[RENDER_BLEND_LIGHTER] = make_pipeline(lib_lean, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_game_hdr_half_lean[RENDER_BLEND_NORMAL]  = make_pipeline(lib_lean, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_hdr_half_lean[RENDER_BLEND_LIGHTER] = make_pipeline(lib_lean, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_terrain_hdr_lean    = make_pipeline(lib_lean, "game_vs", "game_terrain_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_terrain_hdr_mv_lean = make_pipeline(lib_lean, "game_vs", "game_terrain_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	}
	// VECTOR LOOK: the fragment reads [[barycentric_coord]], which the device
	// has to offer (every Apple GPU since the M1 does). Without it the row is
	// inert and says so.
	vector_supported = mtl_device.supportsShaderBarycentricCoordinates;
	if (vector_supported) {
		pipeline_game_vec[RENDER_BLEND_NORMAL]     = make_pipeline(lib_inv, "game_vs", "game_vec_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_vec[RENDER_BLEND_LIGHTER]    = make_pipeline(lib_inv, "game_vs", "game_vec_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_vec_mv[RENDER_BLEND_NORMAL]  = make_pipeline(lib_inv, "game_vs", "game_vec_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_game_vec_mv[RENDER_BLEND_LIGHTER] = make_pipeline(lib_inv, "game_vs", "game_vec_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_terrain_vec    = make_pipeline(lib_inv, "game_terrain_vec_vs", "game_terrain_vec_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_terrain_vec_mv = make_pipeline(lib_inv, "game_terrain_vec_vs", "game_terrain_vec_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	}
	else {
		printf("metal: no shader barycentrics on this device - VECTOR LOOK is inert\n");
	}
	pipeline_tonemap = make_pipeline(lib, "blit_vs", "tonemap_fs", bb, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_fxaa = make_pipeline(lib, "blit_vs", "fxaa_fs", bb, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_fxaa_hdr = make_pipeline(lib, "blit_vs", "fxaa_hdr_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// The calibration pattern, drawn in the menu's own pass (colour and depth
	// as the game's 2D draws).
	pipeline_calibration = make_pipeline(lib, "blit_vs", "calibration_fs", bb, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// The tonemap again, for the HUD pass (which carries a depth attachment):
	// the replay's picture in picture (render_metal_draw_inset).
	pipeline_tonemap_hud = make_pipeline(lib, "blit_vs", "tonemap_fs", bb, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// Blended like an ordinary draw, so an unlit fragment's alpha 0 leaves
	// the pixel behind it alone.
	pipeline_gi_reference = make_pipeline(lib, "game_vs", "gi_reference_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_pt_reference[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "pt_reference_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_pt_reference[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "pt_reference_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// Built only when asked for: the first is a whole second copy of the game
	// shader, and boot should not pay for an instrument nobody is running.
	see_through = getenv("WIPEOUT_SEE_THROUGH") && atoi(getenv("WIPEOUT_SEE_THROUGH")) != 0;
	// Two hours at 60 Hz, allocated once so the completion handler never
	// writes into memory the main thread is moving.
	frame_log_path = getenv("WIPEOUT_FRAME_LOG");
	if (frame_log_path && frame_log_path[0]) {
		frame_log_cap = 60 * 60 * 60 * 2;
		frame_log = calloc((size_t)frame_log_cap, sizeof(frame_log_row_t));
		frame_log_t0 = platform_now();
	}
	if (see_through) {
		pipeline_see_through_game[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "see_through_game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_see_through_game[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "see_through_game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_see_through_check = make_pipeline(lib, "blit_vs", "see_through_check_fs", hdr, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	}
	{
		NSError *aerr = nil;
		id<MTLFunction> fgd = [lib newFunctionWithName:@"glow_down"];
		id<MTLFunction> fgu = [lib newFunctionWithName:@"glow_up"];
		error_if(!fgd || !fgu, "render_metal: glow kernels missing from the library");
		pipeline_glow_down = [mtl_device newComputePipelineStateWithFunction:fgd error:&aerr];
		error_if(!pipeline_glow_down, "render_metal: glow_down pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_glow_up = [mtl_device newComputePipelineStateWithFunction:fgu error:&aerr];
		error_if(!pipeline_glow_up, "render_metal: glow_up pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fd = [lib newFunctionWithName:@"distort"];
		error_if(!fd, "render_metal: distort kernel missing from the library");
		pipeline_distort = [mtl_device newComputePipelineStateWithFunction:fd error:&aerr];
		error_if(!pipeline_distort, "render_metal: distort pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fdof = [lib newFunctionWithName:@"dof"];
		error_if(!fdof, "render_metal: dof kernel missing from the library");
		pipeline_dof = [mtl_device newComputePipelineStateWithFunction:fdof error:&aerr];
		error_if(!pipeline_dof, "render_metal: dof pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fbt = [lib newFunctionWithName:@"mblur_tiles"];
		id<MTLFunction> fbn = [lib newFunctionWithName:@"mblur_neighbours"];
		id<MTLFunction> fbg = [lib newFunctionWithName:@"mblur_gather"];
		error_if(!fbt || !fbn || !fbg, "render_metal: motion blur kernels missing from the library");
		pipeline_mblur_tiles = [mtl_device newComputePipelineStateWithFunction:fbt error:&aerr];
		error_if(!pipeline_mblur_tiles, "render_metal: mblur_tiles pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_mblur_neighbours = [mtl_device newComputePipelineStateWithFunction:fbn error:&aerr];
		error_if(!pipeline_mblur_neighbours, "render_metal: mblur_neighbours pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_mblur_gather = [mtl_device newComputePipelineStateWithFunction:fbg error:&aerr];
		error_if(!pipeline_mblur_gather, "render_metal: mblur_gather pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> flf = [lib newFunctionWithName:@"lens_flare"];
		id<MTLFunction> fls = [lib newFunctionWithName:@"lens_streak"];
		error_if(!flf || !fls, "render_metal: lens kernels missing from the library");
		pipeline_lens_flare = [mtl_device newComputePipelineStateWithFunction:flf error:&aerr];
		error_if(!pipeline_lens_flare, "render_metal: lens_flare pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_lens_streak = [mtl_device newComputePipelineStateWithFunction:fls error:&aerr];
		error_if(!pipeline_lens_streak, "render_metal: lens_streak pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fmi = [lib newFunctionWithName:@"mist"];
		id<MTLFunction> fma = [lib newFunctionWithName:@"mist_add"];
		error_if(!fmi || !fma, "render_metal: mist kernels missing from the library");
		pipeline_mist = [mtl_device newComputePipelineStateWithFunction:fmi error:&aerr];
		error_if(!pipeline_mist, "render_metal: mist pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fse = [lib newFunctionWithName:@"seal"];
		error_if(!fse, "render_metal: seal kernel missing from the library");
		pipeline_seal = [mtl_device newComputePipelineStateWithFunction:fse error:&aerr];
		error_if(!pipeline_seal, "render_metal: seal pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_mist_add = [mtl_device newComputePipelineStateWithFunction:fma error:&aerr];
		error_if(!pipeline_mist_add, "render_metal: mist_add pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fbm = [lib newFunctionWithName:@"beams"];
		error_if(!fbm, "render_metal: beams kernel missing from the library");
		pipeline_beams = [mtl_device newComputePipelineStateWithFunction:fbm error:&aerr];
		error_if(!pipeline_beams, "render_metal: beams pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fst = [lib newFunctionWithName:@"spot_tiles"];
		error_if(!fst, "render_metal: spot_tiles kernel missing from the library");
		pipeline_spot_tiles = [mtl_device newComputePipelineStateWithFunction:fst error:&aerr];
		error_if(!pipeline_spot_tiles, "render_metal: spot_tiles pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fba = [lib newFunctionWithName:@"beams_add"];
		error_if(!fba, "render_metal: beams_add kernel missing from the library");
		pipeline_beams_add = [mtl_device newComputePipelineStateWithFunction:fba error:&aerr];
		error_if(!pipeline_beams_add, "render_metal: beams_add pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fhd = [lib newFunctionWithName:@"half_denoise"];
		error_if(!fhd, "render_metal: half_denoise kernel missing from the library");
		pipeline_half_denoise = [mtl_device newComputePipelineStateWithFunction:fhd error:&aerr];
		error_if(!pipeline_half_denoise, "render_metal: half_denoise pipeline: %s", aerr.localizedDescription.UTF8String);
		half_denoise_enabled = !(getenv("WIPEOUT_HALF_DENOISE") && atoi(getenv("WIPEOUT_HALF_DENOISE")) == 0);
		id<MTLFunction> fpe = [lib newFunctionWithName:@"persist"];
		error_if(!fpe, "render_metal: persist kernel missing from the library");
		pipeline_persist = [mtl_device newComputePipelineStateWithFunction:fpe error:&aerr];
		error_if(!pipeline_persist, "render_metal: persist pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> ft = [lib newFunctionWithName:@"taa_resolve"];
		error_if(!ft, "render_metal: taa_resolve kernel missing from the library");
		pipeline_taa = [mtl_device newComputePipelineStateWithFunction:ft error:&aerr];
		error_if(!pipeline_taa, "render_metal: taa_resolve pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fa = [lib newFunctionWithName:@"ref_accumulate"];
		error_if(!fa, "render_metal: ref_accumulate kernel missing from the library");
		pipeline_ref_accumulate = [mtl_device newComputePipelineStateWithFunction:fa error:&aerr];
		error_if(!pipeline_ref_accumulate, "render_metal: ref_accumulate pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fc = [lib newFunctionWithName:@"gi_probe_check"];
		error_if(!fc, "render_metal: gi_probe_check kernel missing from the library");
		pipeline_gi_probe_check = [mtl_device newComputePipelineStateWithFunction:fc error:&aerr];
		error_if(!pipeline_gi_probe_check, "render_metal: gi_probe_check pipeline: %s", aerr.localizedDescription.UTF8String);
	}

	// WIPEOUT_REMASTER is applied through save.remaster in autopilot.c, because
	// game_init sets it from the save after this function has run.
	// The sky. Its tables are float and its sampler clamps: the sky-view table
	// wraps in azimuth, but clamping at the seam costs one texel of a 192-wide
	// table directly behind the camera, where a repeat sampler would instead
	// mirror the horizon parameterisation across it.
	MTLPixelFormat lutf = MTLPixelFormatRGBA16Float;
	pipeline_sky_transmittance = make_pipeline(lib, "blit_vs", "sky_transmittance_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_multiscatter  = make_pipeline(lib, "blit_vs", "sky_multiscatter_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_view          = make_pipeline(lib, "blit_vs", "sky_view_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_irradiance    = make_pipeline(lib, "blit_vs", "sky_irradiance_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_gbuffer           = make_pipeline(lib_inv, "game_vs", "gbuffer_fs", MTLPixelFormatRGBA32Float, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_shadow_trace      = make_pipeline(lib, "blit_vs", "shadow_trace_fs", MTLPixelFormatRG16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_shadow_filter     = make_pipeline(lib, "blit_vs", "shadow_filter_fs", MTLPixelFormatRGBA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_shadow_up         = make_pipeline(lib, "blit_vs", "shadow_up_fs", MTLPixelFormatRGBA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_ao_trace          = make_pipeline(lib, "blit_vs", "ao_trace_fs", MTLPixelFormatR16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_air_trace         = make_pipeline(lib, "blit_vs", "air_trace_fs", MTLPixelFormatR16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_reflect_trace     = make_pipeline(lib, "blit_vs", "reflect_trace_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_near_traces       = make_pipeline(lib, "blit_vs", "near_traces_fs", MTLPixelFormatR16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatR16Float, MTLPixelFormatRGBA16Float);
	{
		// The first compute on this arm. A failure says which kernel.
		NSError *cerr = nil;
		id<MTLFunction> fb = [lib newFunctionWithName:@"gi_bake"];
		id<MTLFunction> fd = [lib newFunctionWithName:@"gi_dilate"];
		error_if(!fb || !fd, "render_metal: gi kernels missing from the library");
		pipeline_gi_bake = [mtl_device newComputePipelineStateWithFunction:fb error:&cerr];
		error_if(!pipeline_gi_bake, "render_metal: gi_bake pipeline: %s", cerr.localizedDescription.UTF8String);
		pipeline_gi_dilate = [mtl_device newComputePipelineStateWithFunction:fd error:&cerr];
		error_if(!pipeline_gi_dilate, "render_metal: gi_dilate pipeline: %s", cerr.localizedDescription.UTF8String);

		id<MTLFunction> gc = [lib newFunctionWithName:@"gi_clear"];
		error_if(!gc, "render_metal: gi_clear kernel missing from the library");
		pipeline_gi_clear = [mtl_device newComputePipelineStateWithFunction:gc error:&cerr];
		error_if(!pipeline_gi_clear, "render_metal: gi_clear pipeline: %s", cerr.localizedDescription.UTF8String);

		id<MTLFunction> gv = [lib newFunctionWithName:@"gi_visibility"];
		error_if(!gv, "render_metal: gi_visibility kernel missing from the library");
		pipeline_gi_visibility = [mtl_device newComputePipelineStateWithFunction:gv error:&cerr];
		error_if(!pipeline_gi_visibility, "render_metal: gi_visibility pipeline: %s", cerr.localizedDescription.UTF8String);

		id<MTLFunction> ab = [lib newFunctionWithName:@"aerial_build"];
		error_if(!ab, "render_metal: aerial_build kernel missing from the library");
		pipeline_aerial_build = [mtl_device newComputePipelineStateWithFunction:ab error:&cerr];
		error_if(!pipeline_aerial_build, "render_metal: aerial_build pipeline: %s", cerr.localizedDescription.UTF8String);
		{
			MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
			td.textureType = MTLTextureType3D;
			td.pixelFormat = MTLPixelFormatRGBA16Float;
			td.width = AERIAL_W;
			td.height = AERIAL_H;
			// Two stacks: the whole of the air's light, then the sun's single
			// scattering alone, for the air's shadow (aerial_build).
			td.depth = AERIAL_D * 2;
			td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
			td.storageMode = MTLStorageModePrivate;
			aerial_lut = [mtl_device newTextureWithDescriptor:td];
			aerial_lut.label = @"aerial perspective";
		}

		id<MTLFunction> ms = [lib newFunctionWithName:@"meter_sky"];
		id<MTLFunction> mp = [lib newFunctionWithName:@"meter_probes"];
		error_if(!ms || !mp, "render_metal: exposure meter kernels missing from the library");
		pipeline_meter_sky = [mtl_device newComputePipelineStateWithFunction:ms error:&cerr];
		error_if(!pipeline_meter_sky, "render_metal: meter_sky pipeline: %s", cerr.localizedDescription.UTF8String);
		pipeline_meter_probes = [mtl_device newComputePipelineStateWithFunction:mp error:&cerr];
		error_if(!pipeline_meter_probes, "render_metal: meter_probes pipeline: %s", cerr.localizedDescription.UTF8String);
		meter_sky_buf = [mtl_device newBufferWithLength:sizeof(float) * 8 options:MTLResourceStorageModeShared];
		meter_sky_buf.label = @"exposure meter sky";
		// The bake always binds a per-triangle table, so it needs one before
		// there is a world: a single entry, never read while albedo.w is 0.
		gi_tri_albedo_placeholder = [mtl_device newBufferWithLength:sizeof(float) * 8 options:MTLResourceStorageModeShared];
		gi_tri_albedo_placeholder.label = @"gi per-triangle albedo placeholder";
	}
	// The sky draws into whatever the scene target is, which under REMASTER is
	// always the float one.
	pipeline_sky_draw          = make_pipeline(lib, "blit_vs", "sky_draw_fs", lutf, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_draw_mv       = make_pipeline(lib, "blit_vs", "sky_draw_mv_fs", lutf, MTLPixelFormatDepth32Float, -1, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_deck              = make_pipeline(lib, "blit_vs", "deck_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);

	sky_transmittance_lut = make_target(lutf, vec2i(SKY_TRANSMITTANCE_W, SKY_TRANSMITTANCE_H),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky transmittance");
	sky_multiscatter_lut = make_target(lutf, vec2i(SKY_MULTISCATTER_N, SKY_MULTISCATTER_N),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky multiscatter");
	sky_view_lut = make_target(lutf, vec2i(SKY_VIEW_W, SKY_VIEW_H),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky view");
	cloud_noise_make();
	{
		const uint8_t none[4] = {255, 0, 128, 0};
		frost_tex_make(1, none);
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRG8Unorm;
		td.width = td.height = td.depth = 1;
		td.usage = MTLTextureUsageShaderRead;
		frost_edge_tex = [mtl_device newTextureWithDescriptor:td];
		const uint8_t zero[2] = {0, 0};
		[frost_edge_tex replaceRegion:MTLRegionMake3D(0, 0, 0, 1, 1, 1) mipmapLevel:0 slice:0 withBytes:zero bytesPerRow:2 bytesPerImage:2];
	}
	cloud_3d_placeholders();
	sky_irradiance_lut = make_target(lutf, vec2i(SKY_IRRADIANCE_W, SKY_IRRADIANCE_H),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky irradiance");
	sampler_lut = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterLinear,
		MTLSamplerMipFilterNotMipmapped, 1);

	// The material arrays. A 4x4 PLACEHOLDER at boot - the shader declares
	// them, so something has to be bound on every circuit - and the real
	// 2K arrays only when a pack actually loads one: they are about 270 MB
	// with mips, and a circuit with no pack should not carry that. The albedo
	// array is sRGB so a sample comes back linear without a transfer function
	// in the shader; the normal and ARM arrays are data and stay Unorm.
	material_arrays_alloc(4);
	{
		MTLTextureDescriptor *md = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:MTLPixelFormatRG8Unorm width:MATERIAL_MAP_SIZE height:MATERIAL_MAP_ROWS mipmapped:NO];
		md.usage = MTLTextureUsageShaderRead;
		md.storageMode = MTLStorageModeShared;
		material_map = [mtl_device newTextureWithDescriptor:md];
		material_map.label = @"material map";
		// MATERIAL_PARAM_ROWS entries, not MATERIALS_MAX: the shader's struct is
		// float4 p[13] and reads all of it whatever is bound. 0-3 materials,
		// 4-7 lamps, 8 the hex tiling shared by every surface material, 9 the
		// hulls, 10-11 materials 5 and 6, 12 the hulls' frost, 13-14 the hulls'
		// detail and grime (CINEMATIC 1), 15 the hulls' coat (16 Oct), 16-17
		// the fields and the slope blend, 18 the CROWD's atlas rectangle.
		material_params = [mtl_device newBufferWithLength:sizeof(float) * 4 * MATERIAL_PARAM_ROWS
		                                          options:MTLResourceStorageModeShared];
		material_params.label = @"material params";
		render_metal_materials_clear();
		vector_palette_write();
	}
	{
		// Repeat, trilinear, anisotropic: these DO tile, unlike the atlas, and
		// a road at a grazing angle is exactly what anisotropy is for.
		MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
		sd.minFilter = MTLSamplerMinMagFilterLinear;
		sd.magFilter = MTLSamplerMinMagFilterLinear;
		sd.mipFilter = MTLSamplerMipFilterLinear;
		sd.sAddressMode = MTLSamplerAddressModeRepeat;
		sd.tAddressMode = MTLSamplerAddressModeRepeat;
		sd.maxAnisotropy = getenv("WIPEOUT_MAT_ANISO") ? max(1, atoi(getenv("WIPEOUT_MAT_ANISO"))) : 8;
		sampler_material = [mtl_device newSamplerStateWithDescriptor:sd];
	}
	sampler_map = make_sampler(MTLSamplerMinMagFilterNearest, MTLSamplerMinMagFilterNearest, MTLSamplerMipFilterNotMipmapped, 1);
	{
		// A 1x1x1 volume to bind before any circuit has one; the shader
		// declares four, and an unbound texture is a validation error.
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRGBA16Float;
		td.width = td.height = td.depth = 1;
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModePrivate;
		gi_placeholder = [mtl_device newTextureWithDescriptor:td];
		gi_placeholder.label = @"gi placeholder";
	}
	{
		// Every spot, for a frame with no tile masks (spot_tiles).
		MTLTextureDescriptor *td = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint width:1 height:1 mipmapped:NO];
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModeShared;
		spot_tiles_all = [mtl_device newTextureWithDescriptor:td];
		uint32_t all = 0xffffffffu;
		[spot_tiles_all replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&all bytesPerRow:4];
		spot_tiles_all.label = @"spot tiles: all";
	}

	// Ray tracing, and a PLACEHOLDER so the fragment shader always has an
	// acceleration structure bound. The shader declares one; leaving it unbound
	// on the menus, or before the first track load, is a validation error even
	// where no pixel reaches the trace. A single zero-area triangle cannot be
	// hit, so the placeholder answers "nothing is in the way" without a branch.
	device_supports_rt = [mtl_device supportsRaytracing];
	if (device_supports_rt) {
		// An INSTANCE structure over a single zero-area triangle. The shader
		// takes an instance structure, so the placeholder has to be one too -
		// and a zero-area triangle cannot be hit, so "no world" answers
		// "nothing is in the way" without a branch.
		vec3_t degenerate[3] = { {0, 0, 0}, {0, 0, 0}, {0, 0, 0} };
		id<MTLBuffer> vb = [mtl_device newBufferWithBytes:degenerate length:sizeof(degenerate)
		                                         options:MTLResourceStorageModeShared];
		id<MTLAccelerationStructure> empty_blas = accel_build(vb, 1);

		id<MTLBuffer> ib = [mtl_device newBufferWithLength:sizeof(MTLAccelerationStructureInstanceDescriptor)
		                                           options:MTLResourceStorageModeShared];
		MTLAccelerationStructureInstanceDescriptor *d = ib.contents;
		memset(d, 0, sizeof(*d));
		for (int c = 0; c < 3; c++) {
			d->transformationMatrix.columns[c].elements[c] = 1.0f;
		}
		d->mask = 0xFF;

		MTLInstanceAccelerationStructureDescriptor *desc =
			[MTLInstanceAccelerationStructureDescriptor descriptor];
		desc.instancedAccelerationStructures = @[empty_blas];
		desc.instanceCount = 1;
		desc.instanceDescriptorBuffer = ib;

		MTLAccelerationStructureSizes sizes = [mtl_device accelerationStructureSizesWithDescriptor:desc];
		accel_placeholder = [mtl_device newAccelerationStructureWithSize:sizes.accelerationStructureSize];
		accel_placeholder.label = @"empty world";
		id<MTLBuffer> scratch = [mtl_device newBufferWithLength:max(sizes.buildScratchBufferSize, (NSUInteger)16)
		                                                options:MTLResourceStorageModePrivate];
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		id<MTLAccelerationStructureCommandEncoder> enc = [cb accelerationStructureCommandEncoder];
		[enc buildAccelerationStructure:accel_placeholder descriptor:desc scratchBuffer:scratch scratchBufferOffset:0];
		[enc endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
		// The placeholder instances a structure too, so it has its own residency
		// list - kept separate, because the scene's list is rebuilt per frame.
		placeholder_referenced = @[empty_blas];
	}
	else {
		// Honest rather than silent: the sun shadow is simply absent, and the
		// lighting still runs.
		sun_shadow = false;
		printf("metal: no ray tracing on this device - the sun casts no shadow\n");
	}

	if (getenv("WIPEOUT_SUN")) {
		int n = (int)(sizeof(sun_presets) / sizeof(sun_presets[0]));
		sun_preset = ((atoi(getenv("WIPEOUT_SUN")) % n) + n) % n;
		sun_forced = true;
	}
	if (getenv("WIPEOUT_MOON_SCALE")) {
		moon_scale_stops = atof(getenv("WIPEOUT_MOON_SCALE"));
	}
	if (getenv("WIPEOUT_MOON_EL")) {
		moon_elevation = atof(getenv("WIPEOUT_MOON_EL"));
	}
	if (getenv("WIPEOUT_MOON_AZ")) {
		moon_azimuth = atof(getenv("WIPEOUT_MOON_AZ"));
		moon_azimuth_forced = true;
	}
	if (getenv("WIPEOUT_MOON_COLOUR")) {
		moon_colour_mode = atoi(getenv("WIPEOUT_MOON_COLOUR"));
	}
	if (getenv("WIPEOUT_NIGHT_UNDER")) {
		night_under = atof(getenv("WIPEOUT_NIGHT_UNDER"));
	}
	if (getenv("WIPEOUT_SKY_TRAFFIC")) {
		sky_traffic = atoi(getenv("WIPEOUT_SKY_TRAFFIC")) != 0;
	}
	if (getenv("WIPEOUT_CLOUD_DECK")) {
		cloud_deck = atoi(getenv("WIPEOUT_CLOUD_DECK")) != 0;
	}
	if (getenv("WIPEOUT_CLOUD_DECK_FAIR")) {
		cloud_deck_fair = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_CLOUD_DECK_FAIR")));
	}
	if (getenv("WIPEOUT_NIGHT_FILL")) {
		night_fill = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_NIGHT_FILL")));
	}
	if (getenv("WIPEOUT_NIGHT_LIFT")) {
		night_lift = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_NIGHT_LIFT")));
	}
	if (getenv("WIPEOUT_NIGHT_GRADE")) {
		night_grade = atof(getenv("WIPEOUT_NIGHT_GRADE"));
	}
	if (getenv("WIPEOUT_MOON_SIZE")) {
		moon_size = atof(getenv("WIPEOUT_MOON_SIZE"));
	}
	if (getenv("WIPEOUT_RAIN_LENS")) {
		rain_lens_k = atof(getenv("WIPEOUT_RAIN_LENS"));
	}
	if (getenv("WIPEOUT_RAIN_RINGS")) {
		rain_rings_k = atof(getenv("WIPEOUT_RAIN_RINGS"));
	}
	if (getenv("WIPEOUT_MOON_PHASE")) {
		moon_phase = atof(getenv("WIPEOUT_MOON_PHASE"));
	}
	if (getenv("WIPEOUT_MOON_DISC")) {
		moon_disc = atof(getenv("WIPEOUT_MOON_DISC"));
	}
	if (getenv("WIPEOUT_NIGHT_TUNNEL_OFFSET")) {
		night_tunnel_offset = atof(getenv("WIPEOUT_NIGHT_TUNNEL_OFFSET"));
		night_tunnel_offset_forced = true;
	}
	if (getenv("WIPEOUT_HDR_PEAK")) {
		hdr_peak = atof(getenv("WIPEOUT_HDR_PEAK"));
	}
	if (getenv("WIPEOUT_HDR_COMPARE")) {
		hdr_compare = atoi(getenv("WIPEOUT_HDR_COMPARE")) != 0;
	}
	if (getenv("WIPEOUT_HEADLAMPS")) {
		headlamp_mode = atoi(getenv("WIPEOUT_HEADLAMPS"));
	}
	if (getenv("WIPEOUT_LAMP_SHADOWS")) {
		headlamp_shadows = atoi(getenv("WIPEOUT_LAMP_SHADOWS"));
	}
	if (getenv("WIPEOUT_HEADLAMP_SCALE")) {
		headlamp_scale = atof(getenv("WIPEOUT_HEADLAMP_SCALE"));
	}
	if (getenv("WIPEOUT_TERRAIN")) {
		terrain_enabled = atoi(getenv("WIPEOUT_TERRAIN")) != 0;
	}
	if (getenv("WIPEOUT_LAMP_LIMIT")) {
		lamp_glare_limit = atof(getenv("WIPEOUT_LAMP_LIMIT"));
	}
	if (getenv("WIPEOUT_LAMP_TILES")) {
		spot_tiles_enabled = atoi(getenv("WIPEOUT_LAMP_TILES")) != 0;
	}
	if (getenv("WIPEOUT_BEAMS")) {
		beam_strength = atof(getenv("WIPEOUT_BEAMS"));
	}
	if (getenv("WIPEOUT_LIT_SPRITES")) {
		lit_sprites = atoi(getenv("WIPEOUT_LIT_SPRITES")) != 0;
	}
	if (getenv("WIPEOUT_NIGHT_SHEEN")) {
		night_sheen = atof(getenv("WIPEOUT_NIGHT_SHEEN"));
	}
	if (getenv("WIPEOUT_NIGHT_PAD")) {
		night_pad = atof(getenv("WIPEOUT_NIGHT_PAD"));
	}
	if (getenv("WIPEOUT_NIGHT_GLOW")) {
		night_glow = atof(getenv("WIPEOUT_NIGHT_GLOW"));
	}
	if (getenv("WIPEOUT_NIGHT_DUST")) {
		night_dust = atof(getenv("WIPEOUT_NIGHT_DUST"));
	}
	if (getenv("WIPEOUT_STARS")) {
		star_level = atof(getenv("WIPEOUT_STARS"));
	}
	if (getenv("WIPEOUT_SKY_SCALE")) {
		sky_scale = atof(getenv("WIPEOUT_SKY_SCALE"));
	}
	// Forces the pack gate either way, so the photoreal path can be put on a
	// circuit that has no pack - which is the only way to A/B it against the
	// 1995 content of a track it is not authored for.
	if (getenv("WIPEOUT_PACK")) {
		content_pack_force = atoi(getenv("WIPEOUT_PACK")) != 0;
	}
	if (getenv("WIPEOUT_HAZE")) {
		haze = atof(getenv("WIPEOUT_HAZE"));
		haze_forced = true;
	}
	if (getenv("WIPEOUT_SHIMMER")) {
		shimmer = atof(getenv("WIPEOUT_SHIMMER"));
		shimmer_forced = true;
	}
	shimmer_debug = getenv("WIPEOUT_SHIMMER_DEBUG") && atoi(getenv("WIPEOUT_SHIMMER_DEBUG")) != 0;
	if (getenv("WIPEOUT_MIST")) {
		mist_forced = (float)atof(getenv("WIPEOUT_MIST"));
	}
	if (getenv("WIPEOUT_MIST_PACK")) {
		mist_pack_over = (float)atof(getenv("WIPEOUT_MIST_PACK"));
	}
	if (getenv("WIPEOUT_MIST_LEVEL")) {
		mist_level_over = (float)atof(getenv("WIPEOUT_MIST_LEVEL"));
	}
	if (getenv("WIPEOUT_MIST_DEPTH")) {
		mist_depth_over = (float)atof(getenv("WIPEOUT_MIST_DEPTH"));
	}
	if (getenv("WIPEOUT_SEAL")) {
		seal_enabled = atoi(getenv("WIPEOUT_SEAL")) != 0;
	}
	if (getenv("WIPEOUT_HUD_UPSCALE")) {
		hud_upscale_enabled = atoi(getenv("WIPEOUT_HUD_UPSCALE")) != 0;
	}
	if (getenv("WIPEOUT_ART_UPSCALE")) {
		art_upscale_enabled = atoi(getenv("WIPEOUT_ART_UPSCALE")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_POSTERS")) {
		poster_contours = atoi(getenv("WIPEOUT_VECTOR_POSTERS")) != 0;
	}
	if (getenv("WIPEOUT_MENU_UPSCALE")) {
		menu_upscale_enabled = atoi(getenv("WIPEOUT_MENU_UPSCALE")) != 0;
	}
	if (getenv("WIPEOUT_SPRITE_AIR")) {
		sprite_air_enabled = atoi(getenv("WIPEOUT_SPRITE_AIR")) != 0;
	}
	if (getenv("WIPEOUT_MIST_MOOD")) {
		mist_mood_scaled = atoi(getenv("WIPEOUT_MIST_MOOD")) != 0;
	}
	mist_debug = getenv("WIPEOUT_MIST_DEBUG") ? atoi(getenv("WIPEOUT_MIST_DEBUG")) : 0;
	if (getenv("WIPEOUT_CLOUDS")) {
		cloud_kind = atoi(getenv("WIPEOUT_CLOUDS"));
		cloud_cover = cloud_kind == 2 ? 0.45f : 0.5f;
		cloud_wind_mps = 8.0f;
		cloud_wind_deg = 60.0f;
		clouds_forced = true;
	}
	if (getenv("WIPEOUT_CLOUD_COVER")) {
		cloud_cover = atof(getenv("WIPEOUT_CLOUD_COVER"));
		clouds_forced = true;
	}
	if (getenv("WIPEOUT_DUST")) {
		dust = atof(getenv("WIPEOUT_DUST"));
		dust_forced = true;
	}
	if (getenv("WIPEOUT_DUST_HEIGHT")) {
		dust_height_km = atof(getenv("WIPEOUT_DUST_HEIGHT"));
		dust_forced = true;
	}
	if (getenv("WIPEOUT_WORLD_LIGHT")) {
		world_light = atoi(getenv("WIPEOUT_WORLD_LIGHT")) != 0;
	}
	if (getenv("WIPEOUT_BAKED_STRENGTH")) {
		baked_strength = atof(getenv("WIPEOUT_BAKED_STRENGTH"));
	}
	if (getenv("WIPEOUT_SUN_OCC")) {
		sun_occ_strength = atof(getenv("WIPEOUT_SUN_OCC"));
	}
	if (getenv("WIPEOUT_AMBIENT")) {
		ambient_scale = atof(getenv("WIPEOUT_AMBIENT"));
	}
	if (getenv("WIPEOUT_SUN_SHADOW")) {
		sun_shadow = device_supports_rt && atoi(getenv("WIPEOUT_SUN_SHADOW")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_BIAS")) {
		shadow_bias = atof(getenv("WIPEOUT_SHADOW_BIAS"));
	}
	if (getenv("WIPEOUT_SHADOW_STRENGTH")) {
		shadow_strength = atof(getenv("WIPEOUT_SHADOW_STRENGTH"));
	}
	if (getenv("WIPEOUT_SHADOW_SKIP")) {
		shadow_skip = atof(getenv("WIPEOUT_SHADOW_SKIP"));
	}
	if (getenv("WIPEOUT_SHADOW_FILTER")) {
		shadow_filter_px = atof(getenv("WIPEOUT_SHADOW_FILTER"));
	}
	if (getenv("WIPEOUT_SHADOW_PREPASS")) {
		shadow_prepass = atoi(getenv("WIPEOUT_SHADOW_PREPASS")) != 0;
	}
	if (getenv("WIPEOUT_SOFT_SHADOW")) {
		soft_shadow_k = atof(getenv("WIPEOUT_SOFT_SHADOW"));
	}
	if (getenv("WIPEOUT_PENUMBRA")) {
		penumbra_scale = atof(getenv("WIPEOUT_PENUMBRA"));
	}
	if (getenv("WIPEOUT_MATERIALS")) {
		materials_enabled = atoi(getenv("WIPEOUT_MATERIALS")) != 0;
	}
	if (getenv("WIPEOUT_MAT_BUMP")) {
		material_bump = atof(getenv("WIPEOUT_MAT_BUMP"));
	}
	if (getenv("WIPEOUT_MAT_SPEC")) {
		material_spec = atof(getenv("WIPEOUT_MAT_SPEC"));
	}
	if (getenv("WIPEOUT_ROAD_TINT")) {
		material_road_tint = atof(getenv("WIPEOUT_ROAD_TINT"));
	}
	if (getenv("WIPEOUT_MAT_MACRO")) {
		material_macro = atof(getenv("WIPEOUT_MAT_MACRO"));
	}
	if (getenv("WIPEOUT_AIR_SHADOW")) {
		air_shadow_enabled = atoi(getenv("WIPEOUT_AIR_SHADOW")) != 0;
	}
	if (getenv("WIPEOUT_AIR_POINTS")) {
		air_points = max(1, min(32, atoi(getenv("WIPEOUT_AIR_POINTS"))));
	}
	if (getenv("WIPEOUT_AIR_STRENGTH")) {
		air_strength = atof(getenv("WIPEOUT_AIR_STRENGTH"));
	}
	if (getenv("WIPEOUT_TAA_GAMMA")) {
		taa_gamma = atof(getenv("WIPEOUT_TAA_GAMMA"));
	}
	if (getenv("WIPEOUT_TAA_JITTER")) {
		taa_jitter = atof(getenv("WIPEOUT_TAA_JITTER"));
	}
	if (getenv("WIPEOUT_TAA_ALPHA")) {
		taa_alpha = atof(getenv("WIPEOUT_TAA_ALPHA"));
	}
	if (getenv("WIPEOUT_MBLUR_SHUTTER")) {
		mblur_shutter_override = (float)atof(getenv("WIPEOUT_MBLUR_SHUTTER"));
	}
	mblur_debug = getenv("WIPEOUT_MBLUR_DEBUG") && atoi(getenv("WIPEOUT_MBLUR_DEBUG")) != 0;
	if (getenv("WIPEOUT_AO_SHIPS")) {
		ao_ships = atoi(getenv("WIPEOUT_AO_SHIPS")) != 0;
	}
	if (getenv("WIPEOUT_AO_WEAVE")) {
		ao_weave = atoi(getenv("WIPEOUT_AO_WEAVE")) != 0;
	}
	if (getenv("WIPEOUT_REFLECT_HONEST")) {
		refl_honest = atoi(getenv("WIPEOUT_REFLECT_HONEST")) != 0;
	}
	if (getenv("WIPEOUT_REFLECT_DIV")) {
		refl_div = clamp(atoi(getenv("WIPEOUT_REFLECT_DIV")), 1, 4);
	}
	mblur_full_res = (getenv("WIPEOUT_MBLUR_FULL") && atoi(getenv("WIPEOUT_MBLUR_FULL")) != 0)
		|| (getenv("WIPEOUT_POST_FULL") && atoi(getenv("WIPEOUT_POST_FULL")) != 0);
	grade_split = getenv("WIPEOUT_GRADE_SPLIT") && atoi(getenv("WIPEOUT_GRADE_SPLIT")) != 0;
	if (getenv("WIPEOUT_WET")) {
		wetness_override = (float)atof(getenv("WIPEOUT_WET"));
	}
	if (getenv("WIPEOUT_GRADE_STRENGTH")) {
		grade_strength = (float)atof(getenv("WIPEOUT_GRADE_STRENGTH"));
	}
	if (getenv("WIPEOUT_AB")) {
		ab_feature_air = strcmp(getenv("WIPEOUT_AB"), "air") == 0;
		ab_feature_aa = strcmp(getenv("WIPEOUT_AB"), "aa") == 0;
		ab_feature_weather = strcmp(getenv("WIPEOUT_AB"), "weather") == 0;
		ab_feature_hulls = strcmp(getenv("WIPEOUT_AB"), "hulls") == 0;
		ab_feature_sky = strcmp(getenv("WIPEOUT_AB"), "sky") == 0;
		ab_feature_stars = strcmp(getenv("WIPEOUT_AB"), "stars") == 0;
		ab_feature_lamps = strcmp(getenv("WIPEOUT_AB"), "headlamps") == 0;
		ab_feature_lamp_shadows = strcmp(getenv("WIPEOUT_AB"), "lampshadows") == 0;
		ab_feature_beams = strcmp(getenv("WIPEOUT_AB"), "beams") == 0;
		ab_feature_tiles = strcmp(getenv("WIPEOUT_AB"), "tiles") == 0;
		ab_feature_terrain = strcmp(getenv("WIPEOUT_AB"), "terrain") == 0;
		ab_feature_mist = strcmp(getenv("WIPEOUT_AB"), "mist") == 0;
		ab_feature_hulldetail = strcmp(getenv("WIPEOUT_AB"), "hulldetail") == 0;
		ab_feature_contact = strcmp(getenv("WIPEOUT_AB"), "contact") == 0;
		ab_feature_vector = strcmp(getenv("WIPEOUT_AB"), "vector") == 0;
		ab_feature_vheat = strcmp(getenv("WIPEOUT_AB"), "vheat") == 0;
		ab_feature_name = getenv("WIPEOUT_AB");
		// The hex tiling is the A/B with no name, or with its own. It used
		// to be "every name not on a list", and the list fell behind: the
		// heat haze's cost (CINEMATIC 6) was measured with the hex tiling
		// switching beside it.
		ab_feature_hex = strcmp(ab_feature_name, "hex") == 0;
	}
	// VECTOR LOOK's knobs (VECTREX.md); WIPEOUT_VECTOR itself is the save's row,
	// read by the harness.
	if (getenv("WIPEOUT_VECTOR_LINE")) {
		vector_line = (float)atof(getenv("WIPEOUT_VECTOR_LINE"));
	}
	if (getenv("WIPEOUT_VECTOR_FILL")) {
		vector_fill = (float)atof(getenv("WIPEOUT_VECTOR_FILL"));
	}
	if (getenv("WIPEOUT_VECTOR_WIDTH")) {
		vector_width = (float)atof(getenv("WIPEOUT_VECTOR_WIDTH"));
	}
	if (getenv("WIPEOUT_VECTOR_HEAT")) {
		vector_heat = (float)atof(getenv("WIPEOUT_VECTOR_HEAT"));
	}
	if (getenv("WIPEOUT_VECTOR_GLOW")) {
		vector_glow = (float)atof(getenv("WIPEOUT_VECTOR_GLOW"));
	}
	if (getenv("WIPEOUT_VIBE_STRENGTH")) {
		vibe_strength = (float)atof(getenv("WIPEOUT_VIBE_STRENGTH"));
	}
	if (getenv("WIPEOUT_RPP_TEAM")) {
		rpp_team = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_TEAM")));
	}
	if (getenv("WIPEOUT_RPP_UNDERGLOW")) {
		rpp_underglow = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_UNDERGLOW")));
	}
	if (getenv("WIPEOUT_RPP_TUBE")) {
		rpp_tube = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_TUBE")));
	}
	if (getenv("WIPEOUT_RPP_UV")) {
		rpp_uv = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_UV")));
	}
	if (getenv("WIPEOUT_RPP_FRINGE")) {
		rpp_fringe = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_FRINGE")));
	}
	if (getenv("WIPEOUT_RPP_LADDER")) {
		rpp_ladder = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_LADDER")));
	}
	if (getenv("WIPEOUT_RPP_SUN")) {
		rpp_sun = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_SUN")));
	}
	if (getenv("WIPEOUT_RPP_HORIZON")) {
		rpp_horizon = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_HORIZON")));
	}
	if (getenv("WIPEOUT_RPP_STARS")) {
		rpp_stars = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_STARS")));
	}
	if (getenv("WIPEOUT_VECTOR_CLEAN")) {
		contour_clean_forced = atoi(getenv("WIPEOUT_VECTOR_CLEAN")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_TRACE")) {
		contour_trace = atoi(getenv("WIPEOUT_VECTOR_TRACE")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_CLEAN_BIAS")) {
		contour_clean_bias = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_VECTOR_CLEAN_BIAS")));
	}
	if (getenv("WIPEOUT_RPP_DROP")) {
		rpp_drop = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_DROP")));
	}
	if (getenv("WIPEOUT_RPP_PERSIST")) {
		rpp_persist = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_PERSIST")));
		rpp_persist_forced = true;
		rpp_persist_all = getenv("WIPEOUT_RPP_PERSIST_ALL") && atoi(getenv("WIPEOUT_RPP_PERSIST_ALL")) != 0;
	}
	if (getenv("WIPEOUT_RPP_RIPPLE")) {
		rpp_ripple = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_RIPPLE")));
	}
	if (getenv("WIPEOUT_LADDER")) {
		ladder_force = atoi(getenv("WIPEOUT_LADDER"));
	}
	if (getenv("WIPEOUT_FAR_CHEAP")) {
		far_cheap = atoi(getenv("WIPEOUT_FAR_CHEAP")) != 0;
	}
	if (getenv("WIPEOUT_FAR_M")) {
		far_cheap_m = (float)atof(getenv("WIPEOUT_FAR_M"));
	}
	if (getenv("WIPEOUT_BEAM_THIRD")) {
		beam_third = atoi(getenv("WIPEOUT_BEAM_THIRD")) != 0;
	}
	if (getenv("WIPEOUT_STREAK_SHORT")) {
		streak_short = atoi(getenv("WIPEOUT_STREAK_SHORT")) != 0;
	}
	if (getenv("WIPEOUT_NEAR_MERGE")) {
		near_merge = atoi(getenv("WIPEOUT_NEAR_MERGE")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_HALF")) {
		shadow_half = atoi(getenv("WIPEOUT_SHADOW_HALF")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_UP_EDGE")) {
		shadow_up_edge = (float)atof(getenv("WIPEOUT_SHADOW_UP_EDGE"));
	}
	if (getenv("WIPEOUT_AIR_NIGHT")) {
		air_at_night = atoi(getenv("WIPEOUT_AIR_NIGHT")) != 0;
	}
	if (getenv("WIPEOUT_SMOKE_LAST")) {
		smoke_last = atoi(getenv("WIPEOUT_SMOKE_LAST")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_PALETTE")) {
		vector_palette_forced = atoi(getenv("WIPEOUT_VECTOR_PALETTE"));
	}
	if (getenv("WIPEOUT_CONTACT")) {
		contact_strength = (float)atof(getenv("WIPEOUT_CONTACT"));
	}
	if (getenv("WIPEOUT_HULLS")) {
		hull_mode = atoi(getenv("WIPEOUT_HULLS")) != 0 ? 1 : 0;
	}
	if (getenv("WIPEOUT_HULL_DEBUG") && atoi(getenv("WIPEOUT_HULL_DEBUG")) != 0) {
		hull_mode = 2;
	}
	if (getenv("WIPEOUT_HULL_GLOSS")) {
		hull_paint_rough = atof(getenv("WIPEOUT_HULL_GLOSS"));
	}
	if (getenv("WIPEOUT_HULL_ENV")) {
		hull_env = (float)atof(getenv("WIPEOUT_HULL_ENV"));
	}
	if (getenv("WIPEOUT_HULL_SHEEN")) {
		hull_sheen = (float)atof(getenv("WIPEOUT_HULL_SHEEN"));
	}
	if (getenv("WIPEOUT_HULL_ALBEDO")) {
		hull_albedo = (float)atof(getenv("WIPEOUT_HULL_ALBEDO"));
	}
	hull_params_write(false);
	hull_detail_write();
	if (getenv("WIPEOUT_AB_FRAMES")) {
		ab_frames = max(0, atoi(getenv("WIPEOUT_AB_FRAMES")));
	}
	if (getenv("WIPEOUT_MAT_HEX")) {
		material_hex = atoi(getenv("WIPEOUT_MAT_HEX"));
	}
	if (getenv("WIPEOUT_MAT_HEX_SKIP")) {
		material_hex_skip = atof(getenv("WIPEOUT_MAT_HEX_SKIP"));
	}
	if (getenv("WIPEOUT_MAT_FAR")) {
		material_far_scale = atof(getenv("WIPEOUT_MAT_FAR"));
	}
	if (getenv("WIPEOUT_MAT_FAR_AMOUNT")) {
		material_far_amount = atof(getenv("WIPEOUT_MAT_FAR_AMOUNT"));
	}
	if (getenv("WIPEOUT_LAMP_SURFACES")) {
		lamp_surfaces_enabled = atoi(getenv("WIPEOUT_LAMP_SURFACES")) != 0;
	}
	if (getenv("WIPEOUT_DRAW_DISTANCE")) {
		photoreal_far = max(1000.0f, (float)atof(getenv("WIPEOUT_DRAW_DISTANCE")));
	}
	if (getenv("WIPEOUT_ROAD_BASE")) {
		road_base_enabled = atoi(getenv("WIPEOUT_ROAD_BASE")) != 0;
	}
	if (getenv("WIPEOUT_ROAD_CLOSE")) {
		road_line_close = max(0.0f, (float)atof(getenv("WIPEOUT_ROAD_CLOSE")));
	}
	if (getenv("WIPEOUT_MAT_DEBUG")) {
		material_debug = atoi(getenv("WIPEOUT_MAT_DEBUG"));
	}
	if (getenv("WIPEOUT_GI")) {
		gi_enabled = atoi(getenv("WIPEOUT_GI")) != 0;
	}
	if (getenv("WIPEOUT_GI_CELL")) {
		gi_cell = max(200.0f, (float)atof(getenv("WIPEOUT_GI_CELL")));
	}
	if (getenv("WIPEOUT_GI_ALBEDO")) {
		gi_albedo_scale = atof(getenv("WIPEOUT_GI_ALBEDO"));
	}
	if (getenv("WIPEOUT_GI_OCC")) {
		gi_occ = atof(getenv("WIPEOUT_GI_OCC"));
	}
	if (getenv("WIPEOUT_GI_DEBUG")) {
		gi_debug = atoi(getenv("WIPEOUT_GI_DEBUG"));
	}
	if (getenv("WIPEOUT_AERIAL")) {
		aerial_enabled = atoi(getenv("WIPEOUT_AERIAL")) != 0;
	}
	if (getenv("WIPEOUT_GLOW")) {
		glow_enabled = atoi(getenv("WIPEOUT_GLOW")) != 0;
	}
	if (getenv("WIPEOUT_GLOW_STRENGTH")) {
		glow_strength = atof(getenv("WIPEOUT_GLOW_STRENGTH"));
	}
	if (getenv("WIPEOUT_TEXEL_AA")) {
		texel_aa_enabled = atoi(getenv("WIPEOUT_TEXEL_AA")) != 0;
	}
	if (getenv("WIPEOUT_TEXEL_SMOOTH")) {
		texel_smooth_enabled = atoi(getenv("WIPEOUT_TEXEL_SMOOTH")) != 0;
	}
	if (getenv("WIPEOUT_BUMP_TERMINATOR")) {
		bump_terminator_enabled = atoi(getenv("WIPEOUT_BUMP_TERMINATOR")) != 0;
	}
	if (getenv("WIPEOUT_ATLAS_LINEAR")) {
		atlas_linear_always = atoi(getenv("WIPEOUT_ATLAS_LINEAR")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_ALPHA")) {
		shadow_alpha_enabled = atoi(getenv("WIPEOUT_SHADOW_ALPHA")) != 0;
	}
	if (getenv("WIPEOUT_CUTOUT")) {
		cutout_enabled = atoi(getenv("WIPEOUT_CUTOUT")) != 0;
	}
	if (getenv("WIPEOUT_LAMPS")) {
		lamps_enabled = atoi(getenv("WIPEOUT_LAMPS")) != 0;
	}
	if (getenv("WIPEOUT_LAMP_SCALE")) {
		lamp_scale = max(0.0f, (float)atof(getenv("WIPEOUT_LAMP_SCALE")));
	}
	if (getenv("WIPEOUT_PAD_GLOW")) {
		pad_glow = max(0.0f, (float)atof(getenv("WIPEOUT_PAD_GLOW")));
	}
	if (getenv("WIPEOUT_LAMP_VISIBLE")) {
		lamp_visible = max(0.0f, (float)atof(getenv("WIPEOUT_LAMP_VISIBLE")));
	}
	if (getenv("WIPEOUT_REFERENCE_PATHS")) {
		ref_paths = max(1, atoi(getenv("WIPEOUT_REFERENCE_PATHS")));
	}
	if (getenv("WIPEOUT_GI_SUN_CAP")) {
		gi_sun_cap = atoi(getenv("WIPEOUT_GI_SUN_CAP")) != 0;
	}
	if (getenv("WIPEOUT_GI_DIRS")) {
		gi_dirs = clamp(atoi(getenv("WIPEOUT_GI_DIRS")), 16, 1024);
	}
	if (getenv("WIPEOUT_GI_PASSES")) {
		gi_passes = clamp(atoi(getenv("WIPEOUT_GI_PASSES")), 1, 8);
	}
	if (getenv("WIPEOUT_GI_SKY_TAIL")) {
		gi_sky_tail = atoi(getenv("WIPEOUT_GI_SKY_TAIL")) != 0;
	}
	if (getenv("WIPEOUT_REFERENCE_L1")) {
		ref_l1 = atoi(getenv("WIPEOUT_REFERENCE_L1")) != 0;
	}
	if (getenv("WIPEOUT_REFERENCE_LIFT")) {
		ref_lift = max(20.0f, (float)atof(getenv("WIPEOUT_REFERENCE_LIFT")));
	}
	if (getenv("WIPEOUT_REFERENCE_TERMS")) {
		ref_terms = clamp(atoi(getenv("WIPEOUT_REFERENCE_TERMS")), 1, 3);
	}
	if (getenv("WIPEOUT_REFERENCE_BOUNCES")) {
		ref_bounces = max(1, atoi(getenv("WIPEOUT_REFERENCE_BOUNCES")));
	}
	if (getenv("WIPEOUT_GI_REF_L1")) {
		gi_ref_l1 = atoi(getenv("WIPEOUT_GI_REF_L1")) != 0;
	}
	if (getenv("WIPEOUT_GI_DETAIL")) {
		gi_detail_enabled = atoi(getenv("WIPEOUT_GI_DETAIL")) != 0;
	}
	if (getenv("WIPEOUT_GI_EXACT")) {
		gi_exact_enabled = atoi(getenv("WIPEOUT_GI_EXACT")) != 0;
	}
	if (getenv("WIPEOUT_GI_SEEN")) {
		gi_seen_enabled = atoi(getenv("WIPEOUT_GI_SEEN")) != 0;
	}
	if (getenv("WIPEOUT_GI_TRI_ALBEDO")) {
		gi_tri_albedo_enabled = atoi(getenv("WIPEOUT_GI_TRI_ALBEDO")) != 0;
	}
	if (getenv("WIPEOUT_GI_LAMP_NEE")) {
		gi_lamp_nee = atoi(getenv("WIPEOUT_GI_LAMP_NEE")) != 0;
	}
	sky_set_atmosphere();

	tonemap_enabled = getenv("WIPEOUT_TONEMAP") ? (atoi(getenv("WIPEOUT_TONEMAP")) != 0) : true;
	// The meter, and its manual override. WIPEOUT_EV100 is a manual exposure
	// and switches the meter off, which is what keeps the identity recipe
	// (WIPEOUT_EV100=0) an identity; WIPEOUT_AUTO_EXPOSURE=0 is the A/B
	// control, the fixed EV100 of 3 this arc had before there was a meter.
	if (getenv("WIPEOUT_AUTO_EXPOSURE")) {
		exposure_auto = atoi(getenv("WIPEOUT_AUTO_EXPOSURE")) != 0;
	}
	if (getenv("WIPEOUT_EV100")) {
		exposure_ev100 = atof(getenv("WIPEOUT_EV100"));
		exposure_auto = false;
	}
	if (getenv("WIPEOUT_EXPOSURE_CARD")) {
		exposure_card = max(0.001f, (float)atof(getenv("WIPEOUT_EXPOSURE_CARD")));
	}
	if (getenv("WIPEOUT_EXPOSURE_COMP")) {
		exposure_compensation = clamp((float)atof(getenv("WIPEOUT_EXPOSURE_COMP")), 0.0f, 1.0f);
	}
	if (getenv("WIPEOUT_EXPOSURE_RANGE")) {
		exposure_range = max(0.0f, (float)atof(getenv("WIPEOUT_EXPOSURE_RANGE")));
		exposure_range_forced = true;
	}
	if (getenv("WIPEOUT_EXPOSURE_ADAPT")) {
		exposure_adapt_s = atof(getenv("WIPEOUT_EXPOSURE_ADAPT"));
	}
	if (getenv("WIPEOUT_EXPOSURE_DEBUG")) {
		exposure_debug = atoi(getenv("WIPEOUT_EXPOSURE_DEBUG"));
	}
	if (getenv("WIPEOUT_TONEMAP_TOE")) {
		tonemap_toe = clamp((float)atof(getenv("WIPEOUT_TONEMAP_TOE")), 0.0f, 1.0f);
	}
	if (getenv("WIPEOUT_AO")) {
		ao_enabled = atoi(getenv("WIPEOUT_AO")) != 0;
	}
	if (getenv("WIPEOUT_AO_RADIUS")) {
		ao_radius = max(1.0f, (float)atof(getenv("WIPEOUT_AO_RADIUS")));
	}
	if (getenv("WIPEOUT_AO_RAYS")) {
		ao_rays = clamp(atoi(getenv("WIPEOUT_AO_RAYS")), 2, 256);
	}
	if (getenv("WIPEOUT_AO_STRENGTH")) {
		ao_strength = clamp((float)atof(getenv("WIPEOUT_AO_STRENGTH")), 0.0f, 1.0f);
	}
	if (getenv("WIPEOUT_TUNNEL_EXPOSURE")) {
		exposure_tunnel_enabled = atoi(getenv("WIPEOUT_TUNNEL_EXPOSURE")) != 0;
	}
	if (getenv("WIPEOUT_TUNNEL_EV")) {
		exposure_tunnel_ev = exposure_tunnel_ev_night = atof(getenv("WIPEOUT_TUNNEL_EV"));
	}
	if (getenv("WIPEOUT_NIGHT_EXIT_HOLD")) {
		night_exit_hold = atoi(getenv("WIPEOUT_NIGHT_EXIT_HOLD")) != 0;
	}

	// Multipliers on what is handed to MetalFX, x and y INDEPENDENTLY. Testing
	// them together cannot find a convention where the two axes disagree, which
	// is exactly what a y-axis flip between NDC (up) and texture space (down)
	// would produce - and this renderer already has one of those between GL and
	// Metal. 0 disables the jitter entirely, which is the control that says
	// whether it is helping at all.
	jitter_sign_x = getenv("WIPEOUT_JITTER_X") ? atof(getenv("WIPEOUT_JITTER_X")) : 1.0f;
	jitter_sign_y = getenv("WIPEOUT_JITTER_Y") ? atof(getenv("WIPEOUT_JITTER_Y")) : 1.0f;
	jitter_scale  = getenv("WIPEOUT_JITTER_SCALE") ? atof(getenv("WIPEOUT_JITTER_SCALE")) : 1.0f;
	motion_enabled = getenv("WIPEOUT_MOTION") ? (atoi(getenv("WIPEOUT_MOTION")) != 0) : true;
	reactive_enabled = getenv("WIPEOUT_REACTIVE") ? (atoi(getenv("WIPEOUT_REACTIVE")) != 0) : true;
	mfx_bypass = getenv("WIPEOUT_MFX_BYPASS") && atoi(getenv("WIPEOUT_MFX_BYPASS"));
	recon_scale_override = getenv("WIPEOUT_RECON_SCALE") ? atof(getenv("WIPEOUT_RECON_SCALE")) : 0.0f;
	if (getenv("WIPEOUT_JITTER_FIXED")) {
		jitter_fixed = true;
		sscanf(getenv("WIPEOUT_JITTER_FIXED"), "%f,%f", &jitter_fixed_x, &jitter_fixed_y);
	}
	mfx_reset_always = getenv("WIPEOUT_MFX_RESET") && atoi(getenv("WIPEOUT_MFX_RESET"));
	if (getenv("WIPEOUT_MIP_BIAS")) {
		mip_bias_override = true;
		mip_bias_value = atof(getenv("WIPEOUT_MIP_BIAS"));
	}
	gpu_passes_init();
	{
		if (getenv("WIPEOUT_DEPTH_REUSE")) {
			depth_reuse = atoi(getenv("WIPEOUT_DEPTH_REUSE")) != 0;
		}
		const char *r = getenv("WIPEOUT_RECON");
		if (r) {
			int v = atoi(r);
			recon_wanted = (v > 0 && v < NUM_RENDER_RECON) ? (render_recon_t)v : RENDER_RECON_NATIVE;
			recon_chosen = true;
		}
	}

	for (int i = 0; i < 4; i++) {
		MTLDepthStencilDescriptor *dsd = [[MTLDepthStencilDescriptor alloc] init];
		dsd.depthCompareFunction = (i & 2) ? MTLCompareFunctionLess : MTLCompareFunctionAlways;
		dsd.depthWriteEnabled = (i & 1) ? YES : NO;
		depth_state[i] = [mtl_device newDepthStencilStateWithDescriptor:dsd];
		dsd.depthCompareFunction = (i & 2) ? MTLCompareFunctionGreater : MTLCompareFunctionAlways;
		depth_state_rev[i] = [mtl_device newDepthStencilStateWithDescriptor:dsd];
		dsd.depthCompareFunction = (i & 2) ? MTLCompareFunctionGreaterEqual : MTLCompareFunctionAlways;
		depth_state_rev_eq[i] = [mtl_device newDepthStencilStateWithDescriptor:dsd];
	}

	MTLTextureDescriptor *ad = [MTLTextureDescriptor
		texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
		width:ATLAS_PIXELS height:ATLAS_PIXELS_H mipmapped:YES];
	// A render target too: 2097's live screens are drawn into it.
	ad.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
	// Shared, not Private: replaceRegion() and getBytes() refuse a Private
	// texture outright, and on Apple Silicon "shared" costs nothing because it
	// is the same memory either way.
	ad.storageMode = MTLStorageModeShared;
	atlas_texture = [mtl_device newTextureWithDescriptor:ad];
	atlas_texture.label = @"atlas";
	atlas_hi = [mtl_device newTextureWithDescriptor:ad];
	atlas_hi.label = @"atlas_hi";

	// MAG IS NEAREST, and that is not an oversight to tidy away: the GL arm
	// sets GL_NEAREST magnification on the atlas, so a texel blown up close to
	// the camera stays a hard PSX-era square. Smoothing it would be the single
	// most visible unrequested change this arm could make, and it would show up
	// as "Metal looks different" rather than as a filter choice. Minification
	// is trilinear with full anisotropy, again as GL has it.
	sampler_linear  = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterNearest, MTLSamplerMipFilterLinear, 16);
	sampler_atlas_smooth = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterLinear, MTLSamplerMipFilterLinear, 16);
	sampler_nearest = make_sampler(MTLSamplerMinMagFilterNearest, MTLSamplerMinMagFilterNearest, MTLSamplerMipFilterNotMipmapped, 1);
	// The present blit is a resize of the finished picture, so it filters.
	sampler_clamp   = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterLinear, MTLSamplerMipFilterNotMipmapped, 1);

	for (int i = 0; i < FRAMES_IN_FLIGHT; i++) {
		vertex_ring[i] = [mtl_device newBufferWithLength:VERTEX_RING_BYTES options:MTLResourceStorageModeShared];
		vertex_ring[i].label = @"vertices";
		edge_ring[i] = [mtl_device newBufferWithLength:sizeof(uint32_t) * EDGE_RING_TRIS options:MTLResourceStorageModeShared];
		edge_ring[i].label = @"vector edge masks";
	}
	frame_semaphore = dispatch_semaphore_create(FRAMES_IN_FLIGHT);

	uniforms.fade[0] = RENDER_FADEOUT_NEAR;
	uniforms.fade[1] = RENDER_FADEOUT_FAR;
	uniforms.fade[2] = sky_fade_enabled ? 1.0f : 0.0f;
	uniforms.fade[3] = (cutout_enabled ? 1.0f : 0.0f) + (texel_aa_enabled ? 2.0f : 0.0f)
	                  + (bump_terminator_enabled ? 4.0f : 0.0f) + (texel_smooth_enabled ? 8.0f : 0.0f);
	memcpy(uniforms.view, mat4_identity().m, sizeof(uniforms.view));
	memcpy(uniforms.model, mat4_identity().m, sizeof(uniforms.model));

	// The white texture the push API falls back to. Created here so its index
	// is 0 on both arms - the game stores texture indices in loaded models, and
	// a registry that started one entry apart would silently mis-texture the
	// whole world under a backend switch.
	rgba_t white_pixels[4] = {
		rgba(128,128,128,255), rgba(128,128,128,255),
		rgba(128,128,128,255), rgba(128,128,128,255)
	};
	RENDER_NO_TEXTURE = render_metal_texture_create(2, 2, white_pixels);

	render_res = RENDER_RES_NATIVE;
	render_metal_set_screen_size(size);
}

void render_metal_cleanup(void) {
	// Let every frame still in flight retire before the buffers it is reading
	// go away. Three waits, once, at shutdown.
	for (int i = 0; i < FRAMES_IN_FLIGHT; i++) {
		dispatch_semaphore_wait(frame_semaphore, DISPATCH_TIME_FOREVER);
	}
	// The scene's GPU cost, which is the only frame number from this arm worth
	// quoting - see the note beside gpu_ms_total. Excludes the present blit,
	// which rides its own command buffer.
	os_unfair_lock_lock(&gpu_lock);
	if (gpu_frames) {
		printf("metal: GPU mean %.3f ms, worst %.3f ms over %llu frames\n",
			gpu_ms_total / (double)gpu_frames, gpu_ms_worst, (unsigned long long)gpu_frames);
	}
	gpu_passes_print(gpu_pass_sum, gpu_pass_frames, gpu_pass_frame_sum, "the whole run");
	gpu_passes_print_ab();
	os_unfair_lock_unlock(&gpu_lock);
	if (frame_log && frame_log_path) {
		FILE *f = fopen(frame_log_path, "w");
		if (f) {
			fprintf(f, "t,interval_ms,gpu_ms,race,ab,cpu_ms\n");
			for (int i = 0; i < frame_log_len; i++) {
				fprintf(f, "%.4f,%.3f,%.3f,%d,%d,%.3f\n", frame_log[i].t, frame_log[i].interval_ms,
					frame_log[i].gpu_ms, frame_log[i].race, frame_log[i].ab, frame_log[i].cpu_ms);
			}
			fclose(f);
			printf("metal: frame log of %d frames written to %s\n", frame_log_len, frame_log_path);
		}
	}
	if (see_through_total.frames) {
		double n = (double)see_through_total.frames;
		printf("see-through: %d frames checked. NEAR: %d clusters in %d frames, largest %d px, %.1f px a frame. "
			"FADE BAND: %d clusters in %d frames, largest %d px, %.1f px a frame. Raster in front %.0f px a frame\n",
			see_through_total.frames,
			see_through_total.clusters_near, see_through_total.frames_near, see_through_total.largest_near,
			see_through_total.px_near / n,
			see_through_total.clusters_band, see_through_total.frames_band, see_through_total.largest_band,
			see_through_total.px_band / n, see_through_total.px_front / n);
	}

	frame_enc = nil;
	frame_cb = nil;
	mtl_queue = nil;
	mtl_device = nil;
}

void render_metal_set_screen_size(vec2i_t size) {
	screen_size = size;
	render_metal_set_resolution(render_res);
}

void render_metal_set_resolution(render_resolution_t res) {
	render_res = res;

	if (res == RENDER_RES_NATIVE) {
		backbuffer_size = screen_size;
	}
	else {
		float aspect = (float)screen_size.x / (float)screen_size.y;
		if (res == RENDER_RES_240P) {
			backbuffer_size = vec2i(240.0 * aspect, 240);
		}
		else if (res == RENDER_RES_480P) {
			backbuffer_size = vec2i(480.0 * aspect, 480);
		}
		else if (res == RENDER_RES_SSAA_1_5X) {
			backbuffer_size = vec2i(screen_size.x * 3 / 2, screen_size.y * 3 / 2);
		}
		else if (res == RENDER_RES_SSAA_2X) {
			backbuffer_size = vec2i(screen_size.x * 2, screen_size.y * 2);
		}
		else {
			die("Invalid resolution: %d", res);
		}
	}

	projection_mat_2d = render_setup_2d_projection_mat(backbuffer_size);
	projection_mat_3d = render_setup_3d_projection_mat(backbuffer_size);
	projection_mat_3d_gpu = render_setup_3d_projection_mat_gpu(backbuffer_size);

	if (!mtl_device) {
		return;
	}

	// Both this and set_screen_size are reachable MID-FRAME - the resolution
	// menu row, and system_resize - which on the GL arm meant the rest of the
	// frame was drawn into a scratch buffer until that was fixed. Here the
	// hazard is sharper: the encoder holds a texture that is about to be
	// released. So the frame is ended, the buffers replaced, and a fresh pass
	// opened on the new ones. One frame of the menu is lost and redrawn.
	bool mid_frame = (frame_enc != nil);
	if (mid_frame) {
		render_metal_flush();
		[frame_enc endEncoding];
		frame_enc = nil;
	}
	render_metal_create_backbuffer();
	if (mid_frame) {
		MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = backbuffer_texture;
		pass.colorAttachments[0].loadAction = MTLLoadActionClear;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;
		pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
		pass.depthAttachment.texture = backbuffer_depth;
		pass.depthAttachment.loadAction = MTLLoadActionClear;
		pass.depthAttachment.storeAction = MTLStoreActionDontCare;
		pass.depthAttachment.clearDepth = 1.0;
		frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
		// The replacement pass has no motion attachment, so the rest of this
		// frame draws colour only.
		motion_this_frame = false;
		current_target = backbuffer_size;
		[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
		bind_game_resources(frame_enc);
	}
}

vec2i_t render_metal_size(void) {
	return backbuffer_size;
}


// ---------------------------------------------------------------------------
// the frame

// Every projection in one place, because the jitter has to reach exactly one of
// them. projection_mat_3d stays unjittered and at the OUTPUT size: it is what
// render_transform() hands to race.c and hud.c, and a jittered one would make
// the reticle and the light-shaft source twitch by a pixel every frame for no
// reason. The GPU gets the jittered one, sized to whatever is being rendered
// into.
static void render_metal_rebuild_projections(void) {
	vec2i_t target = recon_this_frame ? scene_size : backbuffer_size;

	projection_mat_2d = render_setup_2d_projection_mat(backbuffer_size);
	projection_mat_3d = render_setup_3d_projection_mat(backbuffer_size);

	mat4_t plain = render_setup_3d_projection_mat_gpu(target);
	projection_mat_3d_gpu = mat4_jittered(plain, jitter_px_x, jitter_px_y, target);

	mat4_mul(&vp_cur_plain, &plain, &view_mat);
	memcpy(uniforms.vp_cur, vp_cur_plain.m, sizeof(uniforms.vp_cur));
	// Before the first frame of a race there is no previous camera. Using this
	// frame's makes every vector zero, which is what "nothing has moved that I
	// can vouch for" should look like - and the reset flag throws the history
	// away on that frame anyway.
	memcpy(uniforms.vp_prev, vp_prev_valid ? vp_prev_plain.m : vp_cur_plain.m, sizeof(uniforms.vp_prev));

	// log2(render / target), zero when nothing is being upscaled. See the note
	// in the shader: without it the scene picks mips sized for the small buffer
	// and no scaler can put back detail that was never sampled.
	uniforms.debug[1] = mip_bias_override ? mip_bias_value
		: (recon_this_frame ? log2f((float)scene_size.y / (float)backbuffer_size.y) : 0.0f);
}

// The scene pass, opened. Factored out of frame_prepare because the shadow
// prepass has to close it and open it again - it needs an encoder of its own
// over the G-buffer, and a command buffer cannot have two open at once.
// The crack seal (the `seal` kernel) runs on photoreal frames, where the depth
// is reversed and the far plane infinite - which is what its hole test reads.
static bool seal_this_frame(void) {
	return seal_enabled && remaster_this_frame && depth_reversed && !see_through && !ref_active && !vector_this_frame;
}

// The mist's or the beams' half-size march, denoised (`half_denoise`) from
// half into dn on the encoder already open; returns what the add should read.
static id<MTLTexture> half_denoise_encode(id<MTLComputeCommandEncoder> e, id<MTLTexture> half, id<MTLTexture> dn, const float cam[4]) {
	if (!half_denoise_enabled || !dn || dn.width != half.width || dn.height != half.height) {
		return half;
	}
	[e setComputePipelineState:pipeline_half_denoise];
	[e setTexture:half atIndex:0];
	[e setTexture:scene_gbuffer atIndex:1];
	[e setTexture:dn atIndex:2];
	[e setBytes:cam length:4 * sizeof(float) atIndex:0];
	[e dispatchThreads:MTLSizeMake(dn.width, dn.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
	return dn;
}

// THE MORNING MIST (`mist` / `mist_add`), from src into out - the output's
// size or the scene's - marched at the size of half. Returns false when there
// is none this frame.
static bool mist_encode(id<MTLTexture> src, id<MTLTexture> half, id<MTLTexture> half_depth, id<MTLTexture> dn, id<MTLTexture> out) {
	// THE MORNING MIST (`mist` / `mist_add`): before the beams, so a
	// headlamp's light in the air lies over it rather than under it. On a
	// photoreal frame with a floor to pool on and a G-buffer to stop each
	// ray at its surface; never under a light debug view, for the gates'
	// masks. Half resolution, brought back over the frame by a depth-aware
	// bilinear so a hill's edge against the misty sky stays sharp.
	float mist_sigma = mist_now();
	if (!(mist_sigma > 0.0f && mist_ground_set && remaster_this_frame && world_light && content_pack
	    && uniforms.debug[0] == 0.0f && !(ab_feature_mist && ab_off)
	    && gbuffer_readable && half && out)) {
		return false;
	}
	{
		mat4_t inv_rot = mat4_identity();
		for (int c = 0; c < 3; c++) {
			for (int r = 0; r < 3; r++) {
				inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
			}
		}
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		// Three kilometres of march at most: a ray into the sky leaves the
		// layer long before, and a floor's rim is well inside it.
		float kp[4] = { tanf(fov * 0.5f), (float)half.width / (float)half.height, sky_scale, 3.0f * WORLD_UNITS_PER_KM };
		float cp[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], weather_time };
		float wind_rad = cloud_wind_deg * 3.14159265f / 180.0f;
		float m0[4] = { mist_sigma / WORLD_UNITS_PER_KM, mist_depth_m * 140.0f, mist_band_m * 140.0f, mist_band_depth_m * 140.0f };
		// The pool's top: up (Y-down, so less y) from the lowest road.
		// y: 1 when the scene's depth was kept this frame (the scene pass
		// stores it for the scaler, the seal or the blur), so the march stops
		// at what was drawn - trees and all - and not at the G-buffer.
		bool depth_kept = recon_this_frame || seal_this_frame() || mblur_this_frame || (photo_mode && dof_strength > 0.0f);
		// z: ask the air in front of a tree about itself (the kernel). Not under
		// the moon, where the air's shadow is not traced at all and reads even.
		float m1[4] = { mist_ground_y - mist_level_m * 140.0f, depth_kept ? 1.0f : 0.0f,
		                (!sun_is_moon() && !getenv_flag_off("WIPEOUT_MIST_TREE_AIR")) ? 1.0f : 0.0f, 0.97f };
		// x: the half-angle (radians) the tree-air rays are spread round the sun.
		static float tree_sun = -1.0f;
		if (tree_sun < 0.0f) {
			const char *e = getenv("WIPEOUT_MIST_TREE_SUN");
			tree_sun = e ? (float)atof(e) : 0.07f;
		}
		float m2[4] = { tree_sun, 0.0f, sinf(wind_rad) * cloud_wind_mps * 140.0f, cosf(wind_rad) * cloud_wind_mps * 140.0f };
		float m3[4] = { ambient_scale, air_shadow_enabled ? 1.0f : 0.0f, 0.55f, mist_band_m > 0.0f ? 1.0f : 0.0f };
		id<MTLComputeCommandEncoder> me = gpu_ts_compute(frame_cb, GPU_PASS_BEAMS);
		me.label = @"mist";
		[me setComputePipelineState:pipeline_mist];
		[me setTexture:scene_gbuffer atIndex:0];
		[me setTexture:cloud_noise atIndex:1];
		[me setTexture:sky_transmittance_lut atIndex:2];
		[me setTexture:sky_irradiance_lut atIndex:3];
		[me setTexture:scene_shadow_filtered atIndex:4];
		[me setTexture:half atIndex:5];
		[me setTexture:half_depth atIndex:6];
		[me setTexture:scene_target_depth atIndex:7];
		[me setSamplerState:sampler_lut atIndex:0];
		[me setSamplerState:sampler_clamp atIndex:1];
		[me setBytes:kp length:sizeof(kp) atIndex:0];
		[me setBytes:cp length:sizeof(cp) atIndex:1];
		[me setBytes:inv_rot.m length:sizeof(inv_rot.m) atIndex:2];
		[me setBytes:m0 length:sizeof(m0) atIndex:3];
		[me setBytes:m1 length:sizeof(m1) atIndex:4];
		[me setBytes:m2 length:sizeof(m2) atIndex:5];
		[me setBytes:m3 length:sizeof(m3) atIndex:6];
		[me setBytes:&atmosphere length:sizeof(atmosphere) atIndex:7];
		[me setAccelerationStructure:world_accel atBufferIndex:8];
		[me dispatchThreads:MTLSizeMake(half.width, half.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		id<MTLTexture> marched = half_denoise_encode(me, half, dn, cp);
		float ap[4] = { (float)mist_debug, depth_kept ? 1.0f : 0.0f, kp[0], (float)out.width / (float)out.height };
		[me setComputePipelineState:pipeline_mist_add];
		[me setTexture:src atIndex:0];
		[me setTexture:marched atIndex:1];
		[me setTexture:half_depth atIndex:2];
		[me setTexture:scene_gbuffer atIndex:3];
		[me setTexture:out atIndex:4];
		[me setTexture:scene_target_depth atIndex:5];
		[me setBytes:ap length:sizeof(ap) atIndex:0];
		[me setBytes:cp length:sizeof(cp) atIndex:1];
		[me dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[me endEncoding];
	}
	return true;
}

// BEAMS IN THE DUST, from src into out, traced at the size of half.
static bool beams_encode(id<MTLTexture> src, id<MTLTexture> half, id<MTLTexture> dn, id<MTLTexture> out) {
	// BEAMS IN THE DUST (ARRIDOS_POLISH 8b; `beams` in the shaders): on a
	// photoreal frame with headlamps lit and a G-buffer to stop each view
	// ray at its surface. Upscaled or not: the scaler has written the full
	// frame into hdr_full by now, and the G-buffer is read by uv. (They
	// were left out under reconstruction until SPATIAL became the default
	// on 12 Oct and took them - and the shimmer - with it.)
	// Not under a light debug view: the clipping gate's masks read surfaces
	// as black there, and beam light laid over them would hide the clips.
	if (!(point_lights.info[1] > 0.5f && beam_strength > 0.0f && !(ab_feature_beams && ab_off) && cine_ladder() < 3 && uniforms.debug[0] == 0.0f
	    && remaster_this_frame && world_light && content_pack
	    && gbuffer_readable && out && half)) {
		return false;
	}
	{
		mat4_t inv_rot = mat4_identity();
		for (int c = 0; c < 3; c++) {
			for (int r = 0; r < 3; r++) {
				inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
			}
		}
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		// Clean air's Mie scattering, times the haze and the ground dust
		// as they are tonight, per kilometre - into per world unit.
		// Held to a little over Arridos' air (15 + 135): Korodera's smog
		// is three times it, and the beams in it lit a grey fog cone
		// across half the frame - the "foggy cone" the author turned down on
		// Arridos (11 Oct). Arridos and Altima sit under the cap.
		float air = air_haze() + air_dust();
		float air_cap = 160.0f * (sun_is_moon() ? night_dust : 1.0f);
		float sigma = 0.003996f * (air > air_cap ? air_cap : air) / WORLD_UNITS_PER_KM;
		float bp[4] = { tanf(fov * 0.5f), (float)half.width / (float)half.height, sigma * beam_strength, sky_scale };
		float cp[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], 0.0f };
		id<MTLComputeCommandEncoder> be = gpu_ts_compute(frame_cb, GPU_PASS_BEAMS);
		be.label = @"beams";
		[be setComputePipelineState:pipeline_beams];
		[be setTexture:scene_gbuffer atIndex:1];
		[be setTexture:half atIndex:2];
		[be setBytes:bp length:sizeof(bp) atIndex:0];
		[be setBytes:cp length:sizeof(cp) atIndex:1];
		[be setBytes:inv_rot.m length:sizeof(inv_rot.m) atIndex:2];
		[be setBytes:&point_lights length:sizeof(point_lights) atIndex:3];
		[be dispatchThreads:MTLSizeMake(half.width, half.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		id<MTLTexture> traced = half_denoise_encode(be, half, dn, cp);
		[be setComputePipelineState:pipeline_beams_add];
		[be setTexture:src atIndex:0];
		[be setTexture:traced atIndex:1];
		[be setTexture:out atIndex:2];
		[be setSamplerState:sampler_clamp atIndex:0];
		[be dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[be endEncoding];
	}
	return true;
}

// The frame's heat sources projected for a screen-space pass: three float4
// a source (the ends in uv; their radii in uv height and distances from the
// eye; strength, phase, kind). Shared by the distortion stage and, under the
// vector look, the tonemap (14 Nov).
static int heat_project(float *heat_gpu) {
	int heat_n = 0;
	if (heat_count > 0 && cinematic_wanted) {
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		float th = tanf(fov * 0.5f);
		for (int i = 0; i < heat_count; i++) {
			const render_heat_t *h = &heat_sources[i];
			if (h->kind == 2) {
				// From inside a shield: the edges of the view, no ends.
				float *o = &heat_gpu[heat_n * 12];
				memset(o, 0, 12 * sizeof(float));
				o[8] = h->strength; o[9] = (float)i * 0.37f; o[10] = 2.0f;
				heat_n++;
				continue;
			}
			vec3_t ends[2] = { h->a, h->b };
			float rad[2] = { h->radius_a, h->radius_b };
			// A jet running past the camera - the player's own, seen from the
			// chase camera behind it - is cut a metre and a half in front of
			// the lens rather than dropped.
			const float *m = vp_cur_plain.m;
			float wa = m[3] * ends[0].x + m[7] * ends[0].y + m[11] * ends[0].z + m[15];
			float wb = m[3] * ends[1].x + m[7] * ends[1].y + m[11] * ends[1].z + m[15];
			const float near_w = 210.0f;
			if (wa < near_w) {
				continue;
			}
			if (wb < near_w) {
				float t = (wa - near_w) / (wa - wb);
				ends[1] = vec3_add(ends[0], vec3_mulf(vec3_sub(ends[1], ends[0]), t));
				rad[1] = rad[0] + (rad[1] - rad[0]) * t;
			}
			float ux[2], uy[2], zr[2], dist[2];
			bool ok = true;
			for (int e = 0; e < 2; e++) {
				vec3_t w = ends[e];
				float cx = m[0] * w.x + m[4] * w.y + m[8] * w.z + m[12];
				float cy = m[1] * w.x + m[5] * w.y + m[9] * w.z + m[13];
				float cw = m[3] * w.x + m[7] * w.y + m[11] * w.z + m[15];
				if (cw < 60.0f) {
					ok = false;
					break;
				}
				ux[e] = cx / cw * 0.5f + 0.5f;
				uy[e] = 0.5f - cy / cw * 0.5f;
				zr[e] = rad[e] / (2.0f * cw * th);
				float dx = w.x - uniforms.camera_pos[0], dy = w.y - uniforms.camera_pos[1], dz = w.z - uniforms.camera_pos[2];
				dist[e] = sqrtf(dx * dx + dy * dy + dz * dz);
			}
			if (!ok) {
				continue;
			}
			float *o = &heat_gpu[heat_n * 12];
			o[0] = ux[0]; o[1] = uy[0]; o[2] = ux[1]; o[3] = uy[1];
			o[4] = zr[0]; o[5] = zr[1]; o[6] = dist[0]; o[7] = dist[1];
			o[8] = h->strength; o[9] = (float)i * 0.37f; o[10] = (float)h->kind; o[11] = 0.0f;
			heat_n++;
		}
	}
	return heat_n;
}

// THE DISTORTION STAGE (`distort`), from src into out, which may be the
// output's size or the scene's - the kernel works in uv. Returns false when
// nothing is to be bent this frame.
static bool distort_encode(id<MTLTexture> src, id<MTLTexture> out) {
	// THE DISTORTION STAGE: heat shimmer today. On a photoreal frame drawn
	// at full size whose prepass wrote the G-buffer it reads.
	// Not at night: the shimmer is the sun-baked ground, and the moon heats
	// nothing.
	// THE EXHAUST HAZE (CINEMATIC 6) runs through the same stage, at any
	// sun: each jet projected here into the uv, radius and distance the
	// kernel tests against, a jet with an end behind the camera left out.
	float heat_gpu[RENDER_HEAT_MAX * 12];
	int heat_n = heat_project(heat_gpu);
	bool shimmer_on = shimmer > 0.0f && !sun_is_moon() && !(ab_feature_weather && ab_off);
	float lens_rain = cinematic_wanted && !vector_on() && rain_on_lens ? rain_amount * rain_lens_k : 0.0f;
	if (!((shimmer_on || heat_n > 0 || shield_n > 0 || lens_rain > 0.0f) && remaster_this_frame && world_light && content_pack
	    && gbuffer_readable)) {
		return false;
	}
	{
		// A low sun heats the ground less: the strength follows the sun's
		// height, full at noon's 66 degrees.
		float sun_y = fmaxf(atmosphere.sun_direction[1], 0.0f);
		float dp[4] = { weather_time, shimmer_on ? shimmer * fminf(sun_y / 0.9135f, 1.0f) : 0.0f,
		                (float)out.width / (float)out.height, shimmer_debug ? 1.0f : 0.0f };
		float cp[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], lens_rain };
		id<MTLComputeCommandEncoder> de = gpu_ts_compute(frame_cb, GPU_PASS_DISTORT);
		de.label = @"distortion";
		[de setComputePipelineState:pipeline_distort];
		[de setTexture:src atIndex:0];
		[de setTexture:scene_gbuffer atIndex:1];
		[de setTexture:cloud_noise atIndex:2];
		[de setTexture:out atIndex:3];
		[de setSamplerState:sampler_clamp atIndex:0];
		[de setBytes:dp length:sizeof(dp) atIndex:0];
		[de setBytes:cp length:sizeof(cp) atIndex:1];
		// The view ray per pixel, as the sky pass makes it (sky_view_ray).
		mat4_t inv_rot = mat4_identity();
		for (int c = 0; c < 3; c++) {
			for (int r = 0; r < 3; r++) {
				inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
			}
		}
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		float kp[4] = { tanf(fov * 0.5f), (float)out.width / (float)out.height, (float)heat_n, rain_speed };
		[de setBytes:inv_rot.m length:sizeof(inv_rot.m) atIndex:2];
		[de setBytes:kp length:sizeof(kp) atIndex:3];
		[de setBytes:heat_gpu length:sizeof(float) * 12 * (size_t)max(heat_n, 1) atIndex:4];
		if (shield_n == 0) {
			shield_gpu[0] = 0.0f;
		}
		[de setBytes:shield_gpu length:sizeof(shield_gpu) atIndex:5];
		[de dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[de endEncoding];
	}
	return true;
}

// MOTION BLUR (CINEMATIC 3): McGuire et al. 2012's reconstruction filter -
// the largest half-vector a tile, the largest of each 3x3 of tiles, then a
// gather along it - from src into out, which may be the output's size or the
// scene's. The shutter in SECONDS over the frame's game time - the motion
// vectors span one frame - so the look is the same at 60 Hz and 240; none on
// a CUT (a view toggle, a rescue), where a frame's vectors are a jump, not a
// motion: the camera stepping much further than it did last frame. Called at
// most once a frame, because the cut test keeps the camera's last step.
static bool mblur_encode(id<MTLTexture> src, id<MTLTexture> mtex, id<MTLTexture> tiles,
                         id<MTLTexture> neighbours, id<MTLTexture> out, int tile) {
	float dx = uniforms.camera_pos[0] - mblur_cam_prev[0];
	float dy = uniforms.camera_pos[1] - mblur_cam_prev[1];
	float dz = uniforms.camera_pos[2] - mblur_cam_prev[2];
	float step = sqrtf(dx * dx + dy * dy + dz * dz);
	bool cut = !mblur_cam_valid || step > 2.5f * mblur_cam_step + 300.0f;
	mblur_cam_step = step;
	memcpy(mblur_cam_prev, uniforms.camera_pos, sizeof(mblur_cam_prev));
	mblur_cam_valid = true;
	float dt = (float)system_tick();
	float shutter = mblur_shutter_override > 0.0f ? mblur_shutter_override
		: (motion_blur_mode == 2 ? 1.0f / 100.0f : 1.0f / 250.0f);
	if (cut || dt <= 1e-5f) {
		return false;
	}
	float mp[4] = { 0.5f * ((float)out.width / (float)mtex.width) * (shutter / dt), (float)tile,
	                0.0f, mblur_debug ? 1.0f : 0.0f };
	float op[4] = { (float)out.width, (float)out.height, 0.0f, 0.0f };
	id<MTLComputeCommandEncoder> me = gpu_ts_compute(frame_cb, GPU_PASS_MBLUR);
	me.label = @"motion blur";
	[me setComputePipelineState:pipeline_mblur_tiles];
	[me setTexture:mtex atIndex:0];
	[me setTexture:tiles atIndex:1];
	[me setBytes:mp length:sizeof(mp) atIndex:0];
	[me setBytes:op length:sizeof(op) atIndex:1];
	[me dispatchThreads:MTLSizeMake(tiles.width, tiles.height, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
	[me setComputePipelineState:pipeline_mblur_neighbours];
	[me setTexture:tiles atIndex:0];
	[me setTexture:neighbours atIndex:1];
	[me dispatchThreads:MTLSizeMake(neighbours.width, neighbours.height, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
	[me setComputePipelineState:pipeline_mblur_gather];
	[me setTexture:src atIndex:0];
	[me setTexture:mtex atIndex:1];
	[me setTexture:scene_target_depth atIndex:2];
	[me setTexture:neighbours atIndex:3];
	[me setTexture:out atIndex:4];
	[me setBytes:mp length:sizeof(mp) atIndex:0];
	[me dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
	[me endEncoding];
	return true;
}

static void scene_pass_open(int stage) {
	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = scene_target_color;
	pass.colorAttachments[0].loadAction = scene_pass_reopen ? MTLLoadActionLoad : MTLLoadActionClear;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.colorAttachments[0].clearColor = (see_through && remaster_this_frame)
		? MTLClearColorMake(2, 0, 0, 1) : MTLClearColorMake(0, 0, 0, 1);
	pass.depthAttachment.texture = scene_target_depth;
	pass.depthAttachment.loadAction = (scene_pass_reopen || (stage == GPU_PASS_SCENE && depth_preloaded)) ? MTLLoadActionLoad : MTLLoadActionClear;
	// Stored when the motion pass and the scaler are going to read it back.
	pass.depthAttachment.storeAction = (recon_this_frame || seal_this_frame() || mblur_this_frame || (photo_mode && dof_strength > 0.0f)) ? MTLStoreActionStore : MTLStoreActionDontCare;
	pass.depthAttachment.clearDepth = depth_reversed ? 0.0 : 1.0;
	if (motion_this_frame) {
		// Cleared, not DontCare: a pixel no geometry covers has no motion, and
		// leaving last frame's vectors there would drag the scaler's history
		// across the gap.
		pass.colorAttachments[1].texture = recon_this_frame ? scene_motion : taa_motion;
		pass.colorAttachments[1].loadAction = scene_pass_reopen ? MTLLoadActionLoad : MTLLoadActionClear;
		pass.colorAttachments[1].clearColor = MTLClearColorMake(0, 0, 0, 0);
		pass.colorAttachments[1].storeAction = MTLStoreActionStore;
		pass.colorAttachments[2].texture = recon_this_frame ? scene_reactive : taa_reactive;
		pass.colorAttachments[2].loadAction = scene_pass_reopen ? MTLLoadActionLoad : MTLLoadActionClear;
		pass.colorAttachments[2].clearColor = MTLClearColorMake(0, 0, 0, 0);
		pass.colorAttachments[2].storeAction = MTLStoreActionStore;
	}

	gpu_ts_render(pass, stage);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"scene";
	deck_draws_at_open = running_stats.num_draw_calls;
	// Metal's DEFAULT is clockwise and GL's is counter-clockwise, so this line
	// is what keeps the two arms culling the same triangles. See the note at
	// the head of this file for why the y flip does not change the answer, and
	// for what getting it wrong actually looks like.
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);
}

// DYNAMIC RESOLUTION's step, decided every half second from the GPU's busy
// time a frame over that window (dyn_busy_sum - not the span, which counts
// the overlap between frames twice and made it hunt; not the wall-clock
// interval, which pins at the refresh under vsync and would step down for
// ever on a 60 Hz panel). Down a step when it is 3% over the budget, up a
// step only once the step above is predicted to fit (its pixel ratio times
// the busy time under 0.92 of the budget) for 2.5 s, longer after an up
// that had to come straight back down. A switch remakes the
// scene-sized targets and takes the step's scalers from the cache.
static void dyn_update(void) {
	if (dyn_target_fps <= 0 || !mtl_device || !backbuffer_texture || recon_scale_override > 0.0f
	    || (ab_feature_name && strcmp(ab_feature_name, "renderscale") == 0)) {
		return;
	}
	if (recon_wanted == RENDER_RECON_TEMPORAL || !seam_crossed_last_frame) {
		dyn_window_t0 = 0.0;
		dyn_up_hold = 2.5;
		// The temporal scaler's history is one size: back to the ceiling,
		// which is the step with a temporal scaler. The menus too.
		if (dyn_step != DYN_BASE && recon_wanted == RENDER_RECON_TEMPORAL) {
			dyn_step = DYN_BASE;
			make_scene_targets();
			render_metal_create_scalers();
		}
		return;
	}
	double now = platform_now();
	double budget = 1000.0 / (double)dyn_target_fps;
	if (dyn_window_t0 <= 0.0) {
		dyn_window_t0 = now;
	}
	// A window of half a second: long enough that one heavy frame (a
	// bake slice, an explosion's first frame) cannot step it, short enough
	// to answer a heavy stretch of track.
	if (now - dyn_window_t0 < 0.5) {
		return;
	}
	os_unfair_lock_lock(&gpu_lock);
	double recent = dyn_busy_frames > 0 ? dyn_busy_sum / dyn_busy_frames : 0.0;
	int frames = dyn_busy_frames;
	dyn_busy_sum = 0.0;
	dyn_busy_frames = 0;
	os_unfair_lock_unlock(&gpu_lock);
	dyn_window_t0 = now;
	if (frames < 8) {
		return;
	}
	int want = dyn_step;
	static double under_since = -1.0;
	if (dyn_debug) {
		printf("metal: dyn: step %d %dx%d busy %.2f ms of %.2f (%d frames)\n", dyn_step, scene_size.x, scene_size.y, recent, budget, frames);
	}
	// The row switched off while above it: back to the row's size.
	if (dyn_step < dyn_top()) {
		want = dyn_top();
	}
	else
	if (recent > budget * 1.03 && dyn_step < DYN_STEPS - 1 && now - dyn_last_switch > 0.5) {
		want = dyn_step + 1;
		under_since = -1.0;
		// A step down soon after a step up: that size does not fit, so wait
		// longer before trying it again (2.5 s, then 5, 10, at most 20).
		if (now - dyn_last_up < 4.0) {
			dyn_up_hold = fmin(dyn_up_hold * 2.0, 20.0);
		}
	}
	else if (dyn_step > dyn_top() && dyn_frac_of(dyn_step - 1) > dyn_frac_of(dyn_step)) {
		// Up only if the step above is PREDICTED to fit, its pixels scaling
		// the whole frame (an overestimate - the output-size passes do not
		// scale - which is the safe side), held for dyn_up_hold.
		float r = dyn_frac_of(dyn_step - 1) / dyn_frac_of(dyn_step);
		bool fits = recent * (double)(r * r) < budget * 0.92;
		if (!fits) {
			under_since = -1.0;
		}
		else if (under_since < 0.0) {
			under_since = now;
		}
		else if (now - under_since > dyn_up_hold && now - dyn_last_switch > dyn_up_hold) {
			want = dyn_step - 1;
			under_since = -1.0;
			dyn_last_up = now;
		}
		// Settled a long while at this size: forgive old failures.
		if (now - dyn_last_switch > 30.0) {
			dyn_up_hold = 2.5;
		}
	}
	if (want == dyn_step) {
		return;
	}
	dyn_step = want;
	dyn_last_switch = now;
	double t0 = platform_now();
	make_scene_targets();
	render_metal_create_scalers();
	// The frames still in flight were drawn at the old size: judge the new
	// one from a fresh window.
	os_unfair_lock_lock(&gpu_lock);
	dyn_busy_sum = 0.0;
	dyn_busy_frames = 0;
	os_unfair_lock_unlock(&gpu_lock);
	dyn_window_t0 = platform_now() + 0.1;
	printf("metal: dynamic resolution step %d: %dx%d (gpu busy %.1f ms, budget %.1f, up hold %.1f s, switch %.1f ms)\n",
		dyn_step, scene_size.x, scene_size.y, recent, budget, dyn_up_hold, (platform_now() - t0) * 1000.0);
}

void render_metal_set_dynamic_resolution(int target_fps) {
	static int env = -1;
	if (env < 0) {
		const char *e = getenv("WIPEOUT_DYNAMIC_RES");
		env = e ? max(atoi(e), 0) : -2;
	}
	if (env >= 0) {
		target_fps = env;
	}
	target_fps = max(target_fps, 0);
	if (target_fps == dyn_target_fps) {
		return;
	}
	dyn_target_fps = target_fps;
	if (mtl_device && backbuffer_texture) {
		if (dyn_step != DYN_BASE) {
			dyn_step = DYN_BASE;
			make_scene_targets();
			render_metal_create_scalers();
		}
		dyn_prewarm();
	}
}

void render_metal_set_dynamic_sharpen(bool on) {
	static int env = -1;
	if (env < 0) {
		const char *e = getenv("WIPEOUT_DYNAMIC_UP");
		env = e ? (atoi(e) != 0) : -2;
		dyn_debug = getenv("WIPEOUT_DYN_DEBUG") && atoi(getenv("WIPEOUT_DYN_DEBUG"));
	}
	if (env >= 0) {
		on = env != 0;
	}
	if (on == dyn_up) {
		return;
	}
	dyn_up = on;
	if (mtl_device && backbuffer_texture && dyn_target_fps > 0) {
		dyn_prewarm();
	}
}

void render_metal_frame_prepare(void) {
	feed_list_prev = feed_list_cur;
	memset(&feed_list_cur, 0, sizeof(feed_list_cur));
	if (!director_ready) {
		feed_list_prev.info[0] = 0.0f;
	}
	gbuffer_readable = false;
	depth_preloaded = false;
	spot_tiles_ready = false;
	// EVERY FRAME'S METAL OBJECTS NEED A POOL TO DIE IN. A render pass
	// descriptor, a command buffer and an encoder are all autoreleased, and a C
	// main loop drains no pool of its own - so without this they accumulate for
	// the life of the process. MEASURED before the fix: a steady 2,064 KB every
	// 25 seconds, never varying, which is what a leak looks like as opposed to
	// noise. The statics this function sets (frame_cb, frame_enc) are strong
	// under ARC and survive the drain.
	@autoreleasepool {
		// Wait for the oldest of the three frames in flight to retire before
		// writing into its vertex buffer again.
		dispatch_semaphore_wait(frame_semaphore, DISPATCH_TIME_FOREVER);
		frame_cpu_t0 = platform_now();
		vertex_ring_slot = (vertex_ring_slot + 1) % FRAMES_IN_FLIGHT;
		vertex_ring_used = 0;
		if (vector_targets_dirty && backbuffer_texture) {
		vector_targets_dirty = false;
		make_scene_targets();
		render_metal_create_scalers();
	}
	dyn_update();
		if (ab_frames > 0) {
			ab_off = ((ab_frame_counter++ / (uint64_t)ab_frames) & 1) != 0;
			if (ab_feature_name && strcmp(ab_feature_name, "renderscale") == 0) {
				// "Off" is WIPEOUT_AB_SCALE (default 2, PERFORMANCE) against
				// the run's own scale; each switch rebuilds the buffers, a
				// stall abcost.py drops with the frames in flight.
				// A fraction ("0.75") is a scale no row offers - the old QUALITY.
				const char *as = getenv("WIPEOUT_AB_SCALE");
				if (as && strchr(as, '.')) {
					float want = ab_off ? (float)atof(as) : 0.0f;
					if (want != recon_scale_override) {
						recon_scale_override = want;
						render_metal_set_resolution(render_res);
					}
				}
				else {
					int alt = as ? atoi(as) : 2;
					int own = render_scale_index;
					render_metal_set_render_scale(ab_off ? alt : own);
					render_scale_index = own;
				}
			}
			else if (ab_feature_hulls) {
				hull_params_write(ab_off);
			}
			else if (ab_feature_hulldetail) {
				hull_detail_write();
			}
			else if (ab_feature_hex) {
				float *hex = (float *)material_params.contents + 8 * 4;
				hex[0] = ab_off ? 0.0f : (float)material_hex;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "smokerays") == 0) {
				// Every lit sprite as a small particle: no sun ray of its own, no
				// headlamp shadow rays (material_params 17.z).
				((float *)material_params.contents)[17 * 4 + 2] = ab_off ? 1.0f : 0.0f;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "smokevtx") == 0) {   // off: smoke lit per pixel, as before 18 Nov
				((float *)material_params.contents)[17 * 4 + 2] = ab_off ? 4.0f : 0.0f;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "smokespots") == 0) {
				((float *)material_params.contents)[17 * 4 + 2] = ab_off ? 2.0f : 0.0f;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "spritegi") == 0) {
				((float *)material_params.contents)[12 * 4 + 1] = ab_off ? 1.0f : 0.0f;
			}
		}
		if (vertex_ring_overflowed) {
			printf("render_metal: the vertex ring overflowed, a batch was dropped last frame\n");
			vertex_ring_overflowed = false;
		}

		running_stats.num_tris = 0;
		running_stats.num_draw_calls = 0;

		frame_cb = [mtl_queue commandBuffer];
		frame_cb.label = @"wipeout frame";
		gpu_ts_frame = (gpu_ts_frame + 1) % 3;
		gpu_ts_used[gpu_ts_frame] = 0;
		if (gpu_passes_on && platform_now() - gpu_pass_last_print >= 10.0) {
			gpu_pass_last_print = platform_now();
			os_unfair_lock_lock(&gpu_lock);
			gpu_passes_print(gpu_pass_win, gpu_pass_win_frames, gpu_pass_frame_win, "the last 10 s");
			memset(gpu_pass_win, 0, sizeof(gpu_pass_win));
			gpu_pass_win_frames = 0;
			gpu_pass_frame_win = 0.0;
			os_unfair_lock_unlock(&gpu_lock);
		}

		// Before the scene pass opens, because a render encoder cannot be
		// created on a command buffer while another is open on it. Costs one
		// slightly longer frame when the sun moves and nothing on any other.
		// A scrubbed clock that has stood still: the bake it is owed.
		if (gi_scrub_pending && !sun_scrubbing() && !gip.on) {
			gi_dirty = true;
			exposure_snap = false;
		}
		((float *)material_params.contents)[15 * 4 + 3] = gi_scrub_pending ? gi_light_scale : 1.0f;
		((float *)material_params.contents)[91 * 4] = sprite_air_enabled ? 0.0f : 1.0f;
		((float *)material_params.contents)[100 * 4] = cinematic_wanted ? rain_amount * rain_rings_k : 0.0f;
		{
			// The vector audit (VECTOR_COMPLETE.md step 0): the flag and the
			// white texture's place in the atlas, in texels.
			static int audit = -1;
			if (audit < 0) {
				audit = getenv("WIPEOUT_VECTOR_AUDIT") ? atoi(getenv("WIPEOUT_VECTOR_AUDIT")) : 0;
			}
			vector_audit = audit != 0 && vector_on();
			float *row = (float *)material_params.contents + 100 * 4;
			row[1] = vector_audit ? 1.0f : 0.0f;
			row[2] = textures[RENDER_NO_TEXTURE].offset.x + 1.0f;
			row[3] = textures[RENDER_NO_TEXTURE].offset.y + 1.0f;
		}
		((float *)material_params.contents)[91 * 4 + 3] = (getenv("WIPEOUT_FEED_HAZE") && atoi(getenv("WIPEOUT_FEED_HAZE")) == 0) ? 1.0f : 0.0f;
		((float *)material_params.contents)[91 * 4 + 2] = getenv("WIPEOUT_SMOKE_LAMP") ? (float)atof(getenv("WIPEOUT_SMOKE_LAMP")) : 0.2f;
		// The per-triangle table (the reflection trace's albedo and lamp
		// strengths, the bake's bounce) the frame the street lamps change,
		// not at the next bake: a scrubbed clock may not stand still long
		// enough for one (the author, 19 Oct: "ensure all items affected by time of
		// day are processed in a timely fashion").
		if (gi_lamps_follow_sun() && gi_tri_albedo_ready && (int)render_metal_headlamps() != gi_lamps_lit_built) {
			gi_build_tri_albedo();
		}
		// A by-day lamp is dark while the street lamps are lit; a by-night one
		// (the city's windows) is dark until they are.
		for (int i = 0; i < lamps_len; i++) {
			if (lamp_by_day[i]) {
				((float *)material_params.contents)[(4 + i) * 4] = lamp_slot_lit(i, render_metal_headlamps()) ? lamp_strength[i] * lamp_scale : 0.0f;
			}
		}
		if (gi_enabled && gi_dirty && remaster_wanted && content_pack && world_accel) {
			// Rebuilds the sky tables itself first, in its own command buffer,
			// so the bake reads the sun it was asked for and not last frame's.
			gi_bake_now();
		}
		// The progressive bake's share of this frame (gi_progress).
		gi_progress();
		// After the bake, which it reads, and before the frame's own table
		// rebuild below: it waits on a command buffer of its own, and tables
		// encoded into frame_cb would not have run yet when it did.
		if (exposure_auto && meter_dirty && remaster_wanted && content_pack) {
			meter_measure_now();
		}
		if (sky_luts_dirty && remaster_wanted) {
			sky_rebuild_luts();
		}
		// Same constraint, same place: the scene's instance structure, over the
		// world and every ship on it.
		// Once a frame (CINEMATIC_FPS.md A5): on a race frame the prepass's end
		// rebuilds it at the poses drawn, before anything traces, so the build
		// here fed nothing but the next menu frame. Kept where no prepass will
		// follow. WIPEOUT_AB=tlasonce puts the frame-start build back.
		bool tlas_later = tlas_ready && seam_crossed_last_frame && !render_metal_ab_off_for("tlasonce");
		if (sun_shadow && remaster_wanted && !vector_on() && !tlas_later) {
			tlas_rebuild();
		}

		// Mipmaps for anything created since the last frame. A blit encoder cannot
		// be open inside a render pass, so this happens here rather than at flush
		// where the GL arm does it - textures are created at load time, between
		// frames, so the two amount to the same thing.
		if (atlas_mipmap_is_dirty || atlas_hi_dirty) {
			id<MTLBlitCommandEncoder> blit = [frame_cb blitCommandEncoder];
			if (atlas_mipmap_is_dirty) {
				[blit generateMipmapsForTexture:atlas_texture];
			}
			if (atlas_hi_dirty) {
				[blit generateMipmapsForTexture:atlas_hi];
			}
			[blit endEncoding];
			atlas_mipmap_is_dirty = false;
			atlas_hi_dirty = false;
		}

		// WHAT THIS FRAME IS DOING, decided once, here.
		//
		// Reconstruction runs only where the scene/HUD seam is crossed - that is,
		// in a race. The menus never call render_scene_post() (CLAUDE.md: one call
		// site in the whole codebase), so there is no point at which their 3D could
		// be reconstructed and their text drawn on top at full size; running them
		// small would upscale the menu text, which is the one thing a temporal
		// scaler is worst at. The signal is one frame stale - whether the LAST
		// frame crossed the seam - which is right, because entering and leaving a
		// race is not a per-frame event and the single transitional frame is not
		// visible.
		in_hud_pass = false;
		recon_this_frame = (recon_wanted != RENDER_RECON_NATIVE)
			&& (recon_chosen || (remaster_wanted && content_pack && world_light))
			&& seam_crossed_last_frame
			&& (recon_wanted == RENDER_RECON_TEMPORAL ? (temporal_scaler != nil) : (spatial_scaler != nil));
		seam_crossed_this_frame = false;

		// The jitter. TEMPORAL only: it is what gives the history a different
		// sub-pixel sample of the same surface every frame, and it is the whole
		// mechanism. SPATIAL has no history to feed, so jittering it would just
		// make the picture wobble.
		// TAA (aa_mode 2): only a photoreal frame drawn at full size - under
		// reconstruction MetalFX temporal is already the antialiasing.
		bool taa_was = taa_this_frame;
		taa_this_frame = aa_mode == 2 && !recon_this_frame && remaster_wanted && content_pack && world_light
			&& seam_crossed_last_frame && !(ab_feature_aa && ab_off) && !ref_active;
		if (!taa_this_frame || !taa_was) {
			taa_valid = false;
		}
		if ((recon_this_frame && recon_wanted == RENDER_RECON_TEMPORAL) || taa_this_frame) {
			jitter_index++;
			if (jitter_fixed) {
				// A constant offset instead of the sequence. The only way to check
				// that the raster really moves by the number of pixels the scaler
				// is being told about: a wrong MAGNITUDE fails for every sign, which
				// is exactly what the sign sweep found.
				jitter_px_x = jitter_fixed_x;
				jitter_px_y = jitter_fixed_y;
			}
			else {
				float js = jitter_scale * (taa_this_frame ? taa_jitter : 1.0f);
				jitter_px_x = (halton(jitter_index, 2) - 0.5f) * js;
				jitter_px_y = (halton(jitter_index, 3) - 0.5f) * js;
			}
		}
		else {
			jitter_px_x = jitter_px_y = 0.0f;
		}

		// MOTION BLUR (CINEMATIC 3) wants the scene's motion vectors on every
		// frame, the default SPATIAL one included, where nothing else asks.
		mblur_this_frame = motion_blur_mode > 0 && cinematic_wanted && remaster_wanted && content_pack && world_light
			&& seam_crossed_last_frame && motion_enabled && !ref_active && !see_through && !vector_frame_wanted()
			&& !render_metal_ab_off_for("mblur");
		motion_this_frame = ((recon_this_frame && recon_wanted == RENDER_RECON_TEMPORAL) || taa_this_frame || mblur_this_frame) && motion_enabled;
		// REMASTER needs somewhere to put the tonemapped result, and the only
		// place is the backbuffer - which is also where the HUD goes. So it
		// needs the scene/HUD seam exactly as reconstruction does, and runs
		// only where the seam is crossed.
		remaster_this_frame = remaster_wanted && seam_crossed_last_frame && content_pack;
		depth_reversed = remaster_this_frame && world_light && photoreal_far > RENDER_FADEOUT_FAR;
		current_target = recon_this_frame ? scene_size : backbuffer_size;
		scene_target_color = remaster_this_frame
			? (recon_this_frame ? scene_hdr : hdr_full)
			: (recon_this_frame ? scene_color : backbuffer_texture);
		scene_target_depth = recon_this_frame ? scene_depth : backbuffer_depth;

		// The space the scene is written in, and the exposure it is metered at.
		// EV100 0 is unity, so the default leaves the picture where CLASSIC has
		// it - which is what makes the two comparable at all.
		uniforms.grade[0] = remaster_this_frame ? 1.0f : 0.0f;
		// CINEMATIC 4: the road's wetness for the whole frame (the shading
		// falls back to the sky where the trace did not run); the trace's own
		// flags are set when it has run.
		refl_ready = false;
		uniforms.cine[0] = 0.0f;
		uniforms.cine[1] = (cinematic_wanted && reflections_mode && remaster_this_frame && world_light && content_pack)
			? (wetness_override >= 0.0f ? wetness_override : road_wetness) : 0.0f;
		uniforms.cine[2] = 0.0f;
		uniforms.cine[3] = 0.0f;
		// VECTOR LOOK: decided once a frame, so every batch of it agrees. The
		// line's radiance is its display level over the exposure, so the
		// lines sit at one brightness at noon and under the moon.
		vector_this_frame = vector_frame_wanted() && remaster_this_frame;
		uniforms.vector[0] = vector_this_frame ? powf(2.0f, -exposure_ev100) : 0.0f;
		uniforms.vector[1] = vector_fill;
		float vk = vector_this_frame ? vector_vibe_k() : 0.0f;
		uniforms.vector[2] = vector_line * powf(2.0f, exposure_ev100) * (1.0f + vk * (1.1f * vibe_pulse + 0.35f * vibe_energy));
		if (material_params) {
			float *vr = (float *)material_params.contents + 99 * 4;
			vr[0] = vibe_beat_phase;
			vr[1] = vibe_pulse * vk;
			vr[2] = vibe_energy;
			vr[3] = vk;
			// RAINBOW++ (RAINBOW_PLUS_PLUS.md): row 133 its amount and the
			// strengths, 134-145 each ship's neon. All 0 off a vector frame.
			float pk = vector_this_frame ? vector_plus_k() : 0.0f;
			float *rp = (float *)material_params.contents + 133 * 4;
			rp[0] = pk;
			rp[1] = render_metal_ab_off_for("rppteam") ? 0.0f : pk * rpp_team;
			rp[2] = render_metal_ab_off_for("underglow") ? 0.0f : pk * rpp_underglow;
			rp[3] = 5.0f * 140.0f;   // the glow's reach: a Gaussian of 5 m
			// Stage 2: the neon tube and the blacklight (row 158).
			float *r2 = (float *)material_params.contents + 158 * 4;
			r2[0] = render_metal_ab_off_for("tube") ? 0.0f : pk * rpp_tube;
			r2[1] = render_metal_ab_off_for("uv") ? 0.0f : pk * rpp_uv;
			r2[2] = render_metal_ab_off_for("ladder") ? 0.0f : pk * rpp_ladder;
			r2[3] = render_metal_ab_off_for("landmarks") ? 0.0f : pk;   // kind 1: the landmarks and the city (their level is the game's)
			// Stage 5: the breakdown, the seconds since the drop, the drop ring.
			float *r3 = (float *)material_params.contents + 159 * 4;
			float dk = render_metal_ab_off_for("drop") ? 0.0f : pk * rpp_drop;
			r3[0] = dk * rpp_breakdown;
			r3[1] = rpp_drop_age;
			r3[2] = dk;
			r3[3] = vector_this_frame && contour_clean ? contour_clean_bias : 0.0f;   // the clean outlines' mip bias (Stage 6)
			vector_ship_rows_write();
		}
		uniforms.vector[3] = vector_width;
		{
			// THE FAR FIELD (B2): row 25, written every frame so the A/B can
			// switch it per block. WIPEOUT_FAR_CHEAP=0 off, WIPEOUT_FAR_M the
			// distance it begins (150 m), whole 50 m on.
			float *fr = (float *)material_params.contents + 25 * 4;
			bool on = far_cheap && !render_metal_ab_off_for("far") && cinematic_wanted && remaster_this_frame;
			fr[0] = on ? far_cheap_m * 140.0f : 0.0f;
			fr[1] = (far_cheap_m + 50.0f) * 140.0f;
			// THE BAKED LIGHT in z: at night only, with 0.7 of the exposure's
			// move given back as every emitter does, so it sits at one display
			// level whatever the moon's exposure.
			fr[2] = (baked_light > 0.0f && sun_is_moon() && remaster_this_frame && !vector_this_frame)
			      ? baked_light * powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 0.0f;
			fr[3] = (remaster_this_frame && !vector_this_frame) ? baked_keep : 0.0f;
		}
		if (vector_this_frame) {
			// No wet road: a mirror in the fill is noise under the lines.
			uniforms.cine[1] = 0.0f;
		}
		// RAINBOW (vector_shade): 1 + the hue's phase in the jet row's w, 0 for
		// a fixed palette. Written every frame, as the grass row is.
		if (material_params) {
			// The jets' colour blended through a fade (the shield reads it), and
			// the fade itself, every frame.
			const render_vector_palette_t *live = render_metal_vector_palette();
			vector_palette_write();
			float *p = (float *)material_params.contents + 24 * 4;
			p[0] = live->jet[0];
			p[1] = live->jet[1];
			p[2] = live->jet[2];
			// The rainbow drifts on the race clock; under RAINBOW+ it steps
			// forward on every beat instead.
			float drift = vector_vibe_k() > 0.0f ? vibe_flow + weather_time * 0.01f : weather_time * 0.05f;
			p[3] = (vector_this_frame && (vector_palette_mask || (vector_from_mask && vector_fade_start >= 0.0)))
				? 1.0f + (drift - floorf(drift)) : 0.0f;
		}
		uniforms.cine[3] = 0.0f;
		vector_class = 0;
		memset(uniforms.feed, 0, sizeof(uniforms.feed));
		// THE MEADOW'S VARIATION (CINEMATIC; game_shade): WIPEOUT_MEADOW_VAR.
		{
			static float mv = -1.0f;
			if (mv < 0.0f) {
				const char *v = getenv("WIPEOUT_MEADOW_VAR");
				mv = v ? fmaxf(0.0f, (float)atof(v)) : 1.0f;
			}
			uniforms.feed_fx[1] = render_metal_cinematic() && !render_metal_ab_off_for("meadow") ? mv : 0.0f;
		}
		// THE CROWD (CINEMATIC; game_shade's crowd_texel): WIPEOUT_CROWD.
		{
			static float cr = -1.0f;
			if (cr < 0.0f) {
				const char *v = getenv("WIPEOUT_CROWD");
				cr = v ? fmaxf(0.0f, (float)atof(v)) : 1.0f;
			}
			uniforms.feed_fx[2] = render_metal_cinematic() && !render_metal_ab_off_for("crowd") ? cr : 0.0f;
			((float *)material_params.contents)[17 * 4 + 3] = render_metal_cinematic() && !render_metal_ab_off_for("grass") ? grass_detail : 0.0f;
			// WIPEOUT_CROWD_T (harness): seconds added to the crowd's clock, so
			// one frame can be shot at several moments of the crowd's motion.
			static float ct = -1e9f;
			if (ct < -1e8f) {
				const char *v = getenv("WIPEOUT_CROWD_T");
				ct = v ? (float)atof(v) : 0.0f;
			}
			uniforms.feed_fx[3] = ct;
		}
		// REFLECTIONS: FULL (1) the wet road at 0.8, SUBTLE (2) 30% under it.
		point_lights.einfo[1] = reflections_mode == 2 ? 0.39f : 0.8f;   // SUBTLE 0.56 until 10 Nov (the author: a further 30% less)
		// The aerial perspective's range, as its reciprocal; 0 turns it off.
		// Only where the atmosphere is what lights the scene.
		uniforms.grade[1] = (aerial_enabled && remaster_this_frame && world_light) ? 1.0f / aerial_range_units() : 0.0f;
		// VECTOR LOOK: no air in front of the lines. The dust's in-scatter
		// laid a tan haze over every far face (the first capture), and a
		// vector scape has no air - what is far is simply dimmer.
		if (vector_this_frame) {
			uniforms.grade[1] = 0.0f;
		}
		uniforms.grade[2] = road_line_close;
		uniforms.grade[3] = (lamps_enabled && lamps_len > 0) ? 1.0f : 0.0f;
		uniforms.light[0] = world_light ? sky_scale : 0.0f;
		uniforms.light[1] = baked_strength;
		uniforms.light[2] = sun_occ_strength;
		uniforms.light[3] = ambient_scale * ((render_metal_cinematic() && sun_is_moon()) ? night_fill : 1.0f);
		uniforms.shadow[0] = (sun_shadow && world_accel) ? 1.0f : 0.0f;
		uniforms.shadow[1] = shadow_bias;
		uniforms.shadow[2] = shadow_strength;
		uniforms.shadow[3] = shadow_skip;
		uniforms.shadow2[0] = shadow_filter_px;
		// The projection's pixels per world unit at one unit of depth: half the
		// buffer's height over tan(half the vertical field of view). The filter
		// divides by each pixel's own distance.
		//
		// scene_size, NOT current_target: the shadow chain always runs in the
		// reconstruction-sized buffers, even when nothing is being
		// reconstructed. A filtered soft shadow is the one thing in the frame
		// that does not need full resolution - it is deliberately low
		// frequency - and the shading samples it by normalised uv, so the two
		// resolutions never have to agree. But the FILTER works in pixels of
		// its own buffer, so this has to be that buffer's height.
		{
			float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
			uniforms.shadow2[1] = (float)scene_size.y * 0.5f / tanf(fov * 0.5f);
		}
		uniforms.shadow2[2] = penumbra_scale;
		// Set by depth_prepass_end when there is a filtered buffer to read.
		uniforms.shadow2[3] = 0.0f;
		// The same for the ambient occlusion in its second channel.
		uniforms.ao[0] = 0.0f;
		uniforms.ao[1] = ao_radius;
		uniforms.ao[2] = ao_strength;
		// Negative: the directions interleaved between neighbouring pixels
		// (ao_trace_fs), half the rays (16 Oct; WIPEOUT_AO_WEAVE=0 for every
		// pixel's full set).
		uniforms.ao[3] = (ao_weave && !render_metal_ab_off_for("aoweave")) ? -(float)ao_rays
			: (float)(render_metal_ab_off_for("aohalf") ? max(2, ao_rays / 2) : ao_rays);
		// And the air's sun visibility in its third.
		uniforms.air[0] = 0.0f;
		uniforms.air[1] = (float)((render_metal_ab_off_for("airhalf") || cine_ladder() >= 1) ? max(1, air_points / 2) : air_points);
		uniforms.air[2] = air_strength;
		uniforms.air[3] = 0.0f;
		uniforms.material[0] = material_bump;
		uniforms.material[1] = material_spec;
		uniforms.material[2] = material_road_tint;
		uniforms.material[3] = (materials_bound && materials_enabled && !render_metal_ab_off_for("materials")) ? (material_debug ? 2.0f : 1.0f) : 0.0f;
		// VECTOR LOOK: no materials - the fill is one phosphor, and the
		// triplanar reads were the shading's biggest cost for nothing.
		if (vector_this_frame) {
			uniforms.material[3] = 0.0f;
		}
		{
			bool gi_on = gi_enabled && gi_ready && !render_metal_ab_off_for("gi");   // WIPEOUT_AB=gi: the volume lookup's cost (CINEMATIC_FPS_2.md, L0)
			uniforms.gi0[0] = gi_origin.x;
			uniforms.gi0[1] = gi_origin.y;
			uniforms.gi0[2] = gi_origin.z;
			// gi_debug 1: the ambient term as shaded; 2: the volume's raw
			// irradiance; 3: the traced reference, which is its own pipeline
			// and needs the volume on as normal.
			uniforms.gi0[3] = gi_on ? ((gi_debug == 1) ? 2.0f : (gi_debug == 2) ? 3.0f : (gi_debug == 4) ? 4.0f : 1.0f) : 0.0f;
			uniforms.gi1[0] = gi_on ? 1.0f / (gi_dims.x * gi_cell) : 0.0f;
			uniforms.gi1[1] = gi_on ? 1.0f / (gi_dims.y * gi_cell) : 0.0f;
			uniforms.gi1[2] = gi_on ? 1.0f / (gi_dims.z * gi_cell) : 0.0f;
			uniforms.gi1[3] = gi_occ;
			uniforms.debug[3] = (gi_on && gi_seen_enabled && gi_vis_ready) ? ((gi_exact_enabled && !render_metal_ab_off_for("giexact")) ? 2.0f : 1.0f) : 0.0f;
		}

		// Its own stage: the prepass closes this one and the scene opens again.
	// Nothing is drawn into it (measured), so the time it reads is not work:
	// it is the OVERLAP with the frame before, whose tail is still shading
	// when this pass's start is stamped (16 Oct - skipping its clears moved
	// the frame interval by 0.1 ms). The work is the other stages.
		scene_pass_open(GPU_PASS_OPEN);

		// The frame opens in 3D with depth on, as the GL arm's frame_prepare does.
		render_metal_rebuild_projections();
		uniforms_set_projection(true);
		memcpy(uniforms.model, mat4_identity().m, sizeof(uniforms.model));
		current_model_mat = mat4_identity();
		uniforms.screen[0] = uniforms.screen[1] = 0;
		depth_test_enabled = true;
		depth_write_enabled = true;
		depth_offset = 0;
		cull_enabled = true;
	}
}

// A plain filtered copy, used only when a reconstructed frame never reached the
// seam. Shares the blit shader; a separate pipeline because it writes an
// offscreen BGRA8 target rather than the drawable, whose format can differ.
static void render_metal_blit(id<MTLCommandBuffer> cb, id<MTLTexture> src, id<MTLTexture> dst) {
	// Autoreleased Metal objects again - see render_metal_frame_prepare.
	@autoreleasepool {
		MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = dst;
		pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;
		id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
		enc.label = @"blit";
		// The pipeline must match the target. Under REMASTER the bypass blits
		// into the float buffer, and the 8-bit pipeline there drew garbage -
		// found when the "plain 900p blit" baseline scored D = 2.1, more detail
		// than the supersampled truth. A validation failure, silent without
		// the layer, in the one mode that is the scaler's control.
		[enc setRenderPipelineState:(dst.pixelFormat == MTLPixelFormatRGBA16Float) ? pipeline_blit_hdr : pipeline_blit];
		[enc setFragmentTexture:src atIndex:0];
		[enc setFragmentSamplerState:sampler_clamp atIndex:0];
		[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[enc endEncoding];
	}
}

// The see-through check, drawn over the finished world inside the scene pass
// so framebuffer fetch can hand it the blended distance. The ray is built
// exactly as the sky's is (render_metal_draw_sky), less the shake the raster
// was offset by.
static void see_through_encode(void) {
	int w = (int)current_target.x, h = (int)current_target.y;
	if (!see_through_mask || w != see_through_w || h != see_through_h) {
		see_through_mask = [mtl_device newBufferWithLength:(NSUInteger)(w * h) options:MTLResourceStorageModeShared];
		see_through_vals = [mtl_device newBufferWithLength:(NSUInteger)(w * h) * 32 options:MTLResourceStorageModeShared];
		if (getenv("WIPEOUT_SEE_THROUGH_AT")) {
			sscanf(getenv("WIPEOUT_SEE_THROUGH_AT"), "%d,%d", &see_through_probe[0], &see_through_probe[1]);
		}
		free(see_through_stack);
		see_through_stack = malloc(sizeof(int) * (size_t)w * (size_t)h);
		see_through_w = w;
		see_through_h = h;
	}

	mat4_t inv_rot = mat4_identity();
	for (int c = 0; c < 3; c++) {
		for (int r = 0; r < 3; r++) {
			inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
		}
	}
	float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
	struct {
		float inv_view_rot[16];
		float cam[4];
		float p[4];
		float screen[4];
	} sp;
	memcpy(sp.inv_view_rot, inv_rot.m, sizeof(sp.inv_view_rot));
	sp.cam[0] = uniforms.camera_pos[0];
	sp.cam[1] = uniforms.camera_pos[1];
	sp.cam[2] = uniforms.camera_pos[2];
	sp.cam[3] = NEAR_PLANE;
	memcpy(see_through_cam, sp.cam, sizeof(see_through_cam));
	sp.p[0] = tanf(fov * 0.5f);
	sp.p[1] = (float)w / (float)h;
	sp.p[2] = uniforms.fade[0];
	sp.p[3] = uniforms.fade[1];
	sp.screen[0] = uniforms.screen[0];
	sp.screen[1] = uniforms.screen[1];
	sp.screen[2] = (float)w;
	sp.screen[3] = (float)h;

	[frame_enc setRenderPipelineState:pipeline_see_through_check];
	[frame_enc setDepthStencilState:depth_state[0]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentAccelerationStructure:world_accel atBufferIndex:0];
	[frame_enc setFragmentBytes:&sp length:sizeof(sp) atIndex:1];
	[frame_enc setFragmentBuffer:see_through_mask offset:0 atIndex:2];
	[frame_enc setFragmentBuffer:see_through_vals offset:0 atIndex:3];
	if (!world_moving) {
		world_moving = [mtl_device newBufferWithLength:(NSUInteger)max(world_accel_tris, 1) options:MTLResourceStorageModeShared];
		memset(world_moving.contents, 0, (size_t)max(world_accel_tris, 1));
	}
	if (!world_cutouts_marked) {
		uint8_t *f = world_moving.contents;
		int cut = 0;
		for (int i = 0; i < world_accel_tris && i < world_surface_len; i++) {
			uint16_t tex = world_surface_tex[i];
			if (tex < textures_len && texture_stats[tex].holes > 0.01f) {
				f[i] |= 2;
				cut++;
			}
		}
		printf("see-through: %d world triangles on cut-out textures are not judged\n", cut);
		world_cutouts_marked = true;
	}
	[frame_enc setFragmentBuffer:world_moving offset:0 atIndex:4];
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	see_through_ran = true;
}

// Clusters of one family of classes. A CLUSTER is something a person could
// see through: 4-connected, and holding at least one solid 2x2 block. The first
// version counted 8-connected runs of four or more, and every one it found was
// a dotted line of single pixels along a face seam - the ray and the
// rasteriser disagreeing by rounding at a T-junction in the 1995 mesh, which
// is not an opening anyone can look through. Visited pixels are marked in the
// mask's top bit, which the next frame's check overwrites whole.
static void see_through_clusters(uint8_t *m, int w, int h, int lo, int hi,
                                 int *px, int *clusters, int *largest, int *lx, int *ly) {
	#define ST_IN(k) ((m[k] & 0x7f) >= lo && (m[k] & 0x7f) <= hi)
	*px = *clusters = *largest = 0;
	for (int i = 0; i < w * h; i++) {
		if (m[i] & 0x80 || !ST_IN(i)) {
			continue;
		}
		int n = 0, sp = 0;
		bool solid = false;
		see_through_stack[sp++] = i;
		m[i] |= 0x80;
		while (sp) {
			int j = see_through_stack[--sp];
			n++;
			int x = j % w, y = j / w;
			if (x + 1 < w && y + 1 < h && ST_IN(j + 1) && ST_IN(j + w) && ST_IN(j + w + 1)) {
				solid = true;
			}
			static const int dx4[4] = { 1, -1, 0, 0 }, dy4[4] = { 0, 0, 1, -1 };
			for (int d = 0; d < 4; d++) {
				int xx = x + dx4[d], yy = y + dy4[d];
				if (xx < 0 || yy < 0 || xx >= w || yy >= h) {
					continue;
				}
				int k = yy * w + xx;
				if (!(m[k] & 0x80) && ST_IN(k)) {
					m[k] |= 0x80;
					see_through_stack[sp++] = k;
				}
			}
		}
		*px += n;
		if (solid) {
			(*clusters)++;
			if (n > *largest) {
				*largest = n;
				*lx = i % w;
				*ly = i / w;
			}
		}
	}
	#undef ST_IN
}

static void see_through_analyse(void) {
	int w = see_through_w, h = see_through_h;
	uint8_t *m = see_through_mask.contents;
	int front = 0;
	for (int i = 0; i < w * h; i++) {
		front += (m[i] == 3);
	}
	int npx, ncl, nlg, nx = 0, ny = 0, bpx, bcl, blg, bx = 0, by = 0;
	// Units: world distance, the check's own numbers times its 64000 scale.
	if (see_through_probe[0] >= 0 && see_through_probe[0] < w && see_through_probe[1] >= 0 && see_through_probe[1] < h) {
		int k = see_through_probe[1] * w + see_through_probe[0];
		float *v = (float *)see_through_vals.contents + k * 8;
		printf("see-through: probe %d,%d  class %d  drawn %.1f  ray %.1f  tolerance %.1f  alpha %.3f  world triangle %d\n",
			see_through_probe[0], see_through_probe[1], m[k] & 0x7f,
			v[0] * uniforms.fade[1], v[1] * uniforms.fade[1], v[2] * uniforms.fade[1], v[3], (int)v[4]);
	}
	see_through_clusters(m, w, h, 1, 2, &npx, &ncl, &nlg, &nx, &ny);
	see_through_clusters(m, w, h, 4, 5, &bpx, &bcl, &blg, &bx, &by);
	see_through_total.frames++;
	see_through_total.frames_near += (ncl > 0);
	see_through_total.frames_band += (bcl > 0);
	see_through_total.clusters_near += ncl;
	see_through_total.clusters_band += bcl;
	see_through_total.largest_near = max(see_through_total.largest_near, nlg);
	see_through_total.largest_band = max(see_through_total.largest_band, blg);
	see_through_total.px_near += npx;
	see_through_total.px_band += bpx;
	see_through_total.px_front += front;
	printf("see-through: frame %d  near %d px, %d clusters, largest %d at %d,%d  |  fade band %d px, %d clusters, largest %d at %d,%d  |  raster in front %d px  cam %.0f %.0f %.0f",
		see_through_total.frames, npx, ncl, nlg, nx, ny, bpx, bcl, blg, bx, by, front,
		see_through_cam[0], see_through_cam[1], see_through_cam[2]);
	// What the largest near cluster is, at the pixel it was found from: the
	// drawn and the traced distance, the blended alpha and the world triangle.
	if (ncl > 0) {
		float *v = (float *)see_through_vals.contents + (ny * w + nx) * 8;
		printf("  |  seed drawn %.0f ray %.0f alpha %.3f triangle %d", v[0] * uniforms.fade[1], v[1] * uniforms.fade[1], v[3], (int)v[4]);
	}
	printf("\n");
}

// 2097'S LIVE SCREENS: the race as it stands, before the HUD goes on (the author, 9
// Nov: the PlayStation's screens had the HUD on them, these do not), into each
// screen texture's place in the atlas, and the mips made again, so the next
// frame shows it. Called with no encoder open.
static void live_screens_copy(void) {
	if (live_screens_len > 0 && pipeline_atlas_copy) {
		for (int i = 0; i < live_screens_len; i++) {
			if (live_screens[i] < 0 || live_screens[i] >= (int)textures_len) {
				continue;
			}
			render_texture_t *t = &textures[live_screens[i]];
			MTLRenderPassDescriptor *lp = [MTLRenderPassDescriptor renderPassDescriptor];
			lp.colorAttachments[0].texture = atlas_texture;
			lp.colorAttachments[0].loadAction = MTLLoadActionLoad;
			lp.colorAttachments[0].storeAction = MTLStoreActionStore;
			id<MTLRenderCommandEncoder> le = [frame_cb renderCommandEncoderWithDescriptor:lp];
			le.label = @"live screen";
			float bx = (float)ATLAS_BORDER, w = (float)t->size.x, h = (float)t->size.y;
			MTLViewport vp = { t->offset.x - bx, t->offset.y - bx, w + 2.0f * bx, h + 2.0f * bx, 0, 1 };
			[le setViewport:vp];
			[le setScissorRect:(MTLScissorRect){ (NSUInteger)(t->offset.x - ATLAS_BORDER), (NSUInteger)(t->offset.y - ATLAS_BORDER),
				(NSUInteger)(t->size.x + 2 * ATLAS_BORDER), (NSUInteger)(t->size.y + 2 * ATLAS_BORDER) }];
			[le setCullMode:MTLCullModeNone];
			[le setRenderPipelineState:pipeline_atlas_copy];
			float r[4] = { (w + 2.0f * bx) / w, (h + 2.0f * bx) / h, -bx / w, -bx / h };
			[le setFragmentBytes:r length:sizeof(r) atIndex:0];
			[le setFragmentTexture:backbuffer_texture atIndex:0];
			[le setFragmentSamplerState:sampler_clamp atIndex:0];
			[le drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[le endEncoding];
		}
		id<MTLBlitCommandEncoder> lb = [frame_cb blitCommandEncoder];
		[lb generateMipmapsForTexture:atlas_texture];
		[lb endEncoding];
	}
}

static void hud_pass_open(void) {
	// The HUD pass, over the reconstructed frame. Load, not Clear - the scaler
	// just wrote the world into it.
	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = backbuffer_texture;
	pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.depthAttachment.texture = backbuffer_depth;
	pass.depthAttachment.loadAction = MTLLoadActionClear;
	pass.depthAttachment.storeAction = MTLStoreActionDontCare;
	pass.depthAttachment.clearDepth = 1.0;

	gpu_ts_render(pass, GPU_PASS_HUD);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"hud";
	in_hud_pass = true;
	current_target = backbuffer_size;
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);

	// The HUD is at the output size and must not be mip-biased for a buffer it
	// is not being drawn into - and it must stop writing LINEAR light, because
	// the tonemap has already run and this pass draws into the finished
	// display-space picture. Missing that second line linearised every glyph
	// into an 8-bit display buffer, which measured as an 82%-within-1 patch
	// exactly the size of the HUD while the road behind it was 99.99%.
	uniforms.debug[1] = 0.0f;
	uniforms.grade[0] = 0.0f;
	// Re-assert the encoder state the new pass does not inherit.
	depth_test_enabled = true;
	depth_write_enabled = true;
	depth_offset = 0;
	cull_enabled = true;
}

void render_metal_scene_post(void) {
	// Autoreleased Metal objects again - see render_metal_frame_prepare.
	@autoreleasepool {
		// THE SCENE/HUD SEAM. Everything drawn before this line is the world;
		// everything after is the HUD. That is what makes reconstruction possible
		// at all: the world can be rendered small and rebuilt here, and the HUD
		// then drawn on top at full resolution, so the text never goes through a
		// scaler.
		//
		// Nothing else composites here yet - with every effect off the GL arm's
		// post chain is a straight copy too. Bloom, SSAO and the colour grade
		// arrive with the lighting in M3.
		render_metal_flush();
		seam_crossed_this_frame = true;

		if (!recon_this_frame && !remaster_this_frame) {
			// CLASSIC draws the HUD in the scene's own pass, so a circuit with
			// live screens closes it here to take the race without the HUD.
			if (live_screens_len > 0 && pipeline_atlas_copy && frame_enc) {
				[frame_enc endEncoding];
				frame_enc = nil;
				live_screens_copy();
				hud_pass_open();
			}
			return;
		}

		if (see_through && remaster_this_frame && !recon_this_frame && world_accel) {
			see_through_encode();
		}

		[frame_enc endEncoding];
		frame_enc = nil;

		// THE SMOKE DRAWN LAST (smoke_last): the recorded half-size smoke,
		// now the scene is complete, laid over it before anything reads it.
		smoke_deferred_encode();

		// SEALING THE CRACKS: one-pixel holes in the drawn scene filled from
		// their neighbours (the `seal` kernel), on the scene's own colour and
		// depth before anything reads them, and blitted back in place.
		if (seal_this_frame()) {
			id<MTLTexture> sc = recon_this_frame ? scene_hdr : hdr_full;
			id<MTLTexture> sd = recon_this_frame ? scene_depth : backbuffer_depth;
			id<MTLComputeCommandEncoder> se = gpu_ts_compute(frame_cb, GPU_PASS_TAA);
			se.label = @"seal";
			[se setComputePipelineState:pipeline_seal];
			[se setTexture:sc atIndex:0];
			[se setTexture:sd atIndex:1];
			[se setTexture:seal_scratch atIndex:2];
			{
				float guard = getenv_flag_off("WIPEOUT_NAN_GUARD") ? 0.0f : 1.0f;
				[se setBytes:&guard length:sizeof(guard) atIndex:0];
			}
			[se dispatchThreads:MTLSizeMake(sc.width, sc.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[se endEncoding];
			id<MTLBlitCommandEncoder> sb = [frame_cb blitCommandEncoder];
			[sb copyFromTexture:seal_scratch sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
			         sourceSize:MTLSizeMake(sc.width, sc.height, 1)
			          toTexture:sc destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
			[sb endEncoding];
		}

		// WHICH BUFFERS THIS FRAME IS WORKING IN. Under REMASTER everything up
		// to the tonemap is linear float; under CLASSIC it is the 8-bit
		// display-space pair, exactly as before.
		id<MTLTexture> src = remaster_this_frame ? scene_hdr : scene_color;
		id<MTLTexture> recon_dst = remaster_this_frame ? hdr_full : backbuffer_texture;
		id<MTLFXTemporalScaler> tscaler = remaster_this_frame ? temporal_scaler_hdr : temporal_scaler;
		id<MTLFXSpatialScaler> sscaler = remaster_this_frame ? spatial_scaler_hdr : spatial_scaler;

		// MOTION BLUR BEFORE THE UPSCALE on a SPATIAL frame (16 Oct): the
		// gather is the costliest stage the CINEMATIC look adds, about 1.1 ms
		// at the 1080p output, and a blur is the last thing that needs the
		// output's pixels - the scaler draws a blurred picture as well as a
		// sharp one. The temporal scaler keeps it after, where its history is
		// not fed a blur; WIPEOUT_MBLUR_FULL=1 puts it back after the upscale.
		// THE POST STAGES BEFORE THE UPSCALE on a SPATIAL frame (16 Oct):
		// the mist, the beams, the distortion and the motion blur work on the
		// scene's own pixels - a quarter of the output's at PERFORMANCE - and
		// the scaler carries their soft light and bent pixels up as well as it
		// carries anything. The author, asked whether REMASTER's pixels may move a
		// little for this: "as long as it looks the same". The temporal scaler
		// keeps them all after, where its history is not fed them;
		// WIPEOUT_POST_FULL=1 (or the older _MBLUR_FULL) puts them back after.
		bool pre_upscale = remaster_this_frame && recon_this_frame && recon_wanted != RENDER_RECON_TEMPORAL && !mblur_full_res;
		bool mist_done = false, beams_done = false;
		if (pre_upscale && !render_metal_ab_off_for("postscene")) {
			if (mist_encode(src, mist_half_s, mist_half_depth_s, mist_dn_s, mist_scene)) {
				src = mist_scene;
			}
			bool third = beam_third && !render_metal_ab_off_for("beamq");
			if (beams_encode(src, third ? beams_third_s : beams_half_s, third ? beams_dn_third_s : beams_dn_s, beams_scene)) {
				src = beams_scene;
			}
			mist_done = beams_done = true;
		}
		bool distort_done = false;
		if (pre_upscale && !vector_this_frame && !render_metal_ab_off_for("distortscene") && !render_metal_ab_off_for("postscene")) {
			if (distort_encode(src, distort_scene)) {
				src = distort_scene;
			}
			distort_done = true;
		}
		bool mblur_done = false;
		if (mblur_this_frame && pre_upscale && !render_metal_ab_off_for("mblurscene") && !render_metal_ab_off_for("postscene")) {
			if (mblur_encode(src, scene_motion, mblur_tiles_s, mblur_neighbours_s, mblur_scene, mblur_tile_s)) {
				src = mblur_scene;
			}
			mblur_done = true;
		}
		// DEPTH OF FIELD (replays under CINEMATIC; render_set_focus), on the
		// scene's pixels, after the blur and before the upscale. The focus
		// eases over a quarter of a second. WIPEOUT_DOF=0 is the control.
		if (dof_strength > 0.0f && pre_upscale && cinematic_wanted && pipeline_dof && dof_scene
		    && !render_metal_ab_off_for("dof") && !getenv_flag_off("WIPEOUT_DOF")) {
			float dt = (float)system_tick();
			dof_focus_now = dof_focus_now > 0.0f ? dof_focus_now + (dof_focus - dof_focus_now) * (1.0f - expf(-dt / 0.25f)) : dof_focus;
			float dp[DOF_PARAM_ROWS][4];
			dof_params(dp, max(dof_focus_now, 100.0f), dof_strength * (float)scene_size.y * 0.006f, true);
			id<MTLComputeCommandEncoder> de = gpu_ts_compute(frame_cb, GPU_PASS_DISTORT);
			de.label = @"depth of field";
			[de setComputePipelineState:pipeline_dof];
			[de setTexture:src atIndex:0];
			[de setTexture:scene_depth atIndex:1];
			[de setTexture:dof_scene atIndex:2];
			[de setSamplerState:sampler_clamp atIndex:0];
			[de setBytes:dp length:sizeof(dp) atIndex:0];
			[de dispatchThreads:MTLSizeMake(dof_scene.width, dof_scene.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[de endEncoding];
			src = dof_scene;
		}
		else {
			dof_focus_now = 0.0f;
		}
		dof_keep_n = 0;   // this frame's keep-outs are spent
		// FXAA BEFORE THE UPSCALE on a SPATIAL frame (19 Oct): the scaler
		// wants an antialiased picture (as FSR1 does), and here the filter has
		// the scene's pixels to do - a quarter of the output's at PERFORMANCE,
		// where it cost 0.65-0.7 ms at 1710x1041. WIPEOUT_AB=aascene is the
		// output-size pass.
		bool aa_scene_done = false;
		if (pre_upscale && aa_mode == 1 && world_light && content_pack && aa_scene && !(ab_feature_aa && ab_off)
		    && !render_metal_ab_off_for("aascene") && !getenv_flag_off("WIPEOUT_AA_SCENE")) {
			MTLRenderPassDescriptor *ap = [MTLRenderPassDescriptor renderPassDescriptor];
			ap.colorAttachments[0].texture = aa_scene;
			ap.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			ap.colorAttachments[0].storeAction = MTLStoreActionStore;
			gpu_ts_render(ap, GPU_PASS_FXAA);
			id<MTLRenderCommandEncoder> ae = [frame_cb renderCommandEncoderWithDescriptor:ap];
			ae.label = @"fxaa (scene)";
			float k = powf(2.0f, -exposure_ev100);
			[ae setRenderPipelineState:pipeline_fxaa_hdr];
			float fxaa_sub = fxaa_subpix();
			[ae setFragmentBytes:&fxaa_sub length:sizeof(fxaa_sub) atIndex:2];
			[ae setFragmentTexture:src atIndex:0];
			[ae setFragmentSamplerState:sampler_clamp atIndex:0];
			[ae setFragmentBytes:&k length:sizeof(k) atIndex:1];
			[ae drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[ae endEncoding];
			src = aa_scene;
			aa_scene_done = true;
		}

		if (ref_active && recon_this_frame && !ref_warned) {
			printf("metal: the converged reference needs WIPEOUT_RECON=0 - nothing is being accumulated\n");
			ref_warned = true;
		}
		if (!recon_this_frame) {
			// REMASTER without reconstruction: the scene was drawn straight
			// into hdr_full at output resolution, so there is nothing to
			// reconstruct and only the tonemap to run.
			if (ref_active && remaster_this_frame) {
				// The reference: this frame joins the running sum, and the
				// average so far replaces it for the tonemap.
				float n[4] = { (float)ref_frames, 0, 0, 0 };
				id<MTLComputeCommandEncoder> aen = [frame_cb computeCommandEncoder];
				aen.label = @"reference accumulate";
				[aen setComputePipelineState:pipeline_ref_accumulate];
				[aen setTexture:hdr_full atIndex:0];
				[aen setTexture:ref_sum atIndex:1];
				[aen setBytes:n length:sizeof(n) atIndex:0];
				[aen dispatchThreads:MTLSizeMake(hdr_full.width, hdr_full.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[aen endEncoding];
				ref_frames++;
			}
			// PHOTO MODE's depth of field, at native size: the reference is
			// native only and the DoF pass above runs on the scene's pixels
			// before an upscale, so a photo takes its own, on the average
			// (never accumulated - each frame's hdr_full is drawn afresh) and
			// written back in place. The depth was kept for it (depth_kept).
			if (photo_mode && dof_strength > 0.0f && remaster_this_frame && pipeline_dof
			    && !getenv_flag_off("WIPEOUT_DOF")) {
				if (!dof_full || dof_full.width != hdr_full.width || dof_full.height != hdr_full.height) {
					dof_full = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
						MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"dof_full");
				}
				float dt = (float)system_tick();
				dof_focus_now = dof_focus_now > 0.0f ? dof_focus_now + (dof_focus - dof_focus_now) * (1.0f - expf(-dt / 0.25f)) : dof_focus;
				float dp[DOF_PARAM_ROWS][4];
				dof_params(dp, max(dof_focus_now, 100.0f), dof_strength * (float)backbuffer_size.y * 0.006f, false);
				id<MTLComputeCommandEncoder> de = gpu_ts_compute(frame_cb, GPU_PASS_DISTORT);
				de.label = @"depth of field (photo)";
				[de setComputePipelineState:pipeline_dof];
				[de setTexture:hdr_full atIndex:0];
				[de setTexture:backbuffer_depth atIndex:1];
				[de setTexture:dof_full atIndex:2];
				[de setSamplerState:sampler_clamp atIndex:0];
				[de setBytes:dp length:sizeof(dp) atIndex:0];
				[de dispatchThreads:MTLSizeMake(dof_full.width, dof_full.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[de endEncoding];
				render_metal_blit(frame_cb, dof_full, hdr_full);
			}
		}
		else if (mfx_bypass || render_metal_ab_off_for("mfx") || (src.width == recon_dst.width && src.height == recon_dst.height)) {
			// The vector look's scene is the output's size: nothing to invent.
			render_metal_blit(frame_cb, src, recon_dst);
		}
		else if (recon_wanted == RENDER_RECON_TEMPORAL) {
			tscaler.colorTexture = src;
			tscaler.depthTexture = scene_depth;
			tscaler.motionTexture = scene_motion;
			if (@available(macOS 14.4, *)) {
				tscaler.reactiveMaskTexture = reactive_enabled ? scene_reactive : nil;
			}
			tscaler.outputTexture = recon_dst;
			tscaler.inputContentWidth = scene_size.x;
			tscaler.inputContentHeight = scene_size.y;
			// THE SIGN OF THIS IS MEASURED, NOT ASSUMED. PHOTOREAL.md records that
			// every earlier probe in the QuakeM5 tree passed it mis-signed, and that
			// correcting it moved static correlation from 0.22 to 0.84 - a
			// permanently blurred picture that looks exactly like a scaler simply
			// being soft. The projection is shifted by mat4_jittered() by
			// +jitter_px; MetalFX is told the offset it must UNDO, which is the
			// same sign, and WIPEOUT_JITTER_SIGN=-1 flips it so the two can be
			// raced against each other on a still camera.
			tscaler.jitterOffsetX = jitter_px_x * jitter_sign_x;
			tscaler.jitterOffsetY = jitter_px_y * jitter_sign_y;
			// The motion pass writes pixels of the input buffer already.
			tscaler.motionVectorScaleX = 1.0f;
			tscaler.motionVectorScaleY = 1.0f;
			// Near maps to 0 and far to 1 (render_setup_3d_projection_mat_gpu) -
			// except on a photoreal frame, which is reversed-Z.
			tscaler.depthReversed = depth_reversed ? YES : NO;
			tscaler.reset = (recon_history_reset || mfx_reset_always) ? YES : NO;
			[tscaler encodeToCommandBuffer:frame_cb];
			recon_history_reset = false;
		}
		else {
			sscaler.colorTexture = src;
			sscaler.outputTexture = recon_dst;
			sscaler.inputContentWidth = scene_size.x;
			sscaler.inputContentHeight = scene_size.y;
			[sscaler encodeToCommandBuffer:frame_cb];
		}

		// THE TONEMAP, between the world and the HUD. This is the reason the
		// scaler runs BEFORE it rather than after: MetalFX temporal is built for
		// linear pre-tonemap light, and PHOTOREAL.md M2 measured what handing it
		// a finished display-encoded frame costs. The HUD is drawn afterwards in
		// display space, so no interface pixel ever goes through either stage.
		// The glow, from the finished linear frame, before the exposure. Only
		// where the atmosphere lights the world: with world light off REMASTER
		// must land on CLASSIC, and it does not glow.
		// TAA: this frame folded into the history, and the history is what the
		// glow and the tonemap read from here on.
		id<MTLTexture> final_hdr = hdr_full;
		if (taa_this_frame && remaster_this_frame && !recon_this_frame) {
			id<MTLTexture> prev = taa_hist[taa_index];
			taa_index ^= 1;
			id<MTLTexture> next = taa_hist[taa_index];
			float tp[4] = { (taa_valid && !recon_history_reset) ? 0.0f : 1.0f, powf(2.0f, -exposure_ev100), taa_gamma, taa_alpha };
			id<MTLComputeCommandEncoder> te = gpu_ts_compute(frame_cb, GPU_PASS_TAA);
			te.label = @"taa";
			[te setComputePipelineState:pipeline_taa];
			[te setTexture:hdr_full atIndex:0];
			[te setTexture:prev atIndex:1];
			[te setTexture:taa_motion atIndex:2];
			[te setTexture:taa_reactive atIndex:3];
			[te setTexture:next atIndex:4];
			[te setSamplerState:sampler_clamp atIndex:0];
			[te setBytes:tp length:sizeof(tp) atIndex:0];
			[te dispatchThreads:MTLSizeMake(next.width, next.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[te endEncoding];
			taa_valid = true;
			recon_history_reset = false;
			final_hdr = next;
		}

		// THE MIST AND THE BEAMS, after the reconstruction - or, on a SPATIAL
		// frame, before it (above).
		if (!mist_done && mist_encode(final_hdr, mist_half, mist_half_depth, mist_dn, mist_out)) {
			final_hdr = mist_out;
		}
		if (!beams_done && beams_encode(final_hdr, beams_half, beams_dn, beams_out)) {
			final_hdr = beams_out;
		}

		// THE DISTORTION STAGE, after the reconstruction - or, under the
		// CINEMATIC look on a SPATIAL frame, before it (above).
		if (!distort_done && !vector_this_frame && distort_encode(final_hdr, distort_out)) {
			final_hdr = distort_out;
		}

		// MOTION BLUR (CINEMATIC 3), after the distortion and before the glow,
		// so a lamp or a pad streaks before it blooms - or, on a SPATIAL frame,
		// before the upscale (above), where it has a quarter of the pixels.
		if (mblur_this_frame && !mblur_done) {
			id<MTLTexture> mtex = recon_this_frame ? scene_motion : taa_motion;
			if (mblur_encode(final_hdr, mtex, mblur_tiles, mblur_neighbours, mblur_out, mblur_tile)) {
				final_hdr = mblur_out;
			}
		}
		else if (!mblur_this_frame) {
			mblur_cam_valid = false;
		}

		// RAINBOW++'s PHOSPHOR PERSISTENCE (RAINBOW_PLUS_PLUS.md Stage 5): the
		// look's lines leave a short afterimage, as a vector monitor's phosphor
		// does - starting at 60% of the line and fading with a 35 ms time
		// constant on the wall clock, so the same at 60 Hz and 240 and in slow
		// motion. Before the glow, so the trail blooms with the line. A history
		// pair, ping-ponged, and the picture written beside it; a frame that is
		// not persisted leaves the history invalid, and the next one starts it
		// afresh.
		{
			double now = platform_now();
			float dt = (float)fmin(fmax(now - persist_last_t, 0.0), 0.1);
			persist_last_t = now;
			// The row: 1 SHIPS (hulls, and what is far brighter than a line), 2
			// ALL. WIPEOUT_RPP_PERSIST forces it on, ships only unless
			// WIPEOUT_RPP_PERSIST_ALL=1.
			float row = rpp_persist_forced ? 1.0f : fminf(rpp_phosphor_row, 1.0f);
			bool ships = rpp_persist_forced ? !rpp_persist_all : rpp_phosphor_row < 1.5f;
			if (ships && !gbuffer_readable) {
				row = 0.0f;
			}
			float k = vector_this_frame && remaster_this_frame && !render_metal_ab_off_for("persist") ? vector_plus_k() * rpp_persist * row : 0.0f;
			if (k > 0.0f && persist_tex[0] && final_hdr.width == persist_tex[0].width && final_hdr.height == persist_tex[0].height) {
				id<MTLTexture> prev = persist_tex[persist_index];
				persist_index ^= 1;
				id<MTLTexture> next = persist_tex[persist_index];
				float pp[4] = { persist_valid ? expf(-dt / (0.035f * k)) : 0.0f, fminf(0.6f * k, 0.9f), ships ? 1.0f : 0.0f, uniforms.vector[2] };
				id<MTLComputeCommandEncoder> pe = gpu_ts_compute(frame_cb, GPU_PASS_PERSIST);
				pe.label = @"phosphor persistence";
				[pe setComputePipelineState:pipeline_persist];
				[pe setTexture:final_hdr atIndex:0];
				[pe setTexture:prev atIndex:1];
				[pe setTexture:next atIndex:2];
				[pe setTexture:persist_out atIndex:3];
				[pe setTexture:(ships ? scene_gbuffer : final_hdr) atIndex:4];
				[pe setBytes:pp length:sizeof(pp) atIndex:0];
				[pe dispatchThreads:MTLSizeMake(next.width, next.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[pe endEncoding];
				persist_valid = true;
				final_hdr = persist_out;
			}
			else {
				persist_valid = false;
			}
		}

		bool glow = remaster_this_frame && world_light && glow_enabled && glow_strength > 0.0f && glow_levels > 1;
		if (glow) {
			id<MTLComputeCommandEncoder> ge = gpu_ts_compute(frame_cb, GPU_PASS_GLOW);
			ge.label = @"glow";
			[ge setSamplerState:sampler_clamp atIndex:0];
			MTLSize tg = MTLSizeMake(16, 16, 1);
			[ge setComputePipelineState:pipeline_glow_down];
			for (int i = 0; i < glow_levels; i++) {
				// VECTOR LOOK: the Karis weight is exactly what stops a thin
				// line blooming, so it is off there.
				float gp[4] = { (i == 0 && !vector_this_frame) ? 1.0f : 0.0f, (i == 0 && !getenv_flag_off("WIPEOUT_NAN_GUARD")) ? 1.0f : 0.0f, 0.0f, 0.0f };
				[ge setTexture:(i == 0 ? final_hdr : glow_level[i - 1]) atIndex:0];
				[ge setTexture:glow_level[i] atIndex:1];
				[ge setBytes:gp length:sizeof(gp) atIndex:0];
				[ge dispatchThreads:MTLSizeMake(glow_level[i].width, glow_level[i].height, 1) threadsPerThreadgroup:tg];
			}
			[ge setComputePipelineState:pipeline_glow_up];
			for (int i = glow_levels - 2; i >= 0; i--) {
				[ge setTexture:glow_level[i + 1] atIndex:0];
				[ge setTexture:glow_level[i] atIndex:1];
				[ge dispatchThreads:MTLSizeMake(glow_level[i].width, glow_level[i].height, 1) threadsPerThreadgroup:tg];
			}
			[ge endEncoding];
		}

		// THE LENS (CINEMATIC 5): a flare from a blurred level of the glow and
		// an anamorphic streak from the frame's bright part, both exposed, both
		// added in the tonemap. Only where the glow ran, since the flare reads
		// it.
		bool cine_look = cinematic_wanted && remaster_this_frame && world_light && content_pack;
		bool lens = cine_look && lens_mode > 0 && glow && glow_levels > 3 && !render_metal_ab_off_for("lens") && cine_ladder() < 3;
		id<MTLTexture> __strong *streak = (lens_mode >= 2 || render_metal_ab_off_for("lensq")) ? lens_streak_tex : lens_streak_q;
		if (lens) {
			float ev = powf(2.0f, -exposure_ev100);
			int fl = 2;
			// Thresholds well past white, exposed: a headlamp's pool on the
			// road is bright and wide and threw ghosts the size of the road;
			// a lens flares from small intense things - lamp cores, the sun.
			// The halo ring is FULL's alone: under SUBTLE it was the one part
			// that read as an effect rather than as the lens (16 Oct).
			// The ceiling on a source (lens_knee): tight under SUBTLE, so the
			// start gantry's lamps cannot outshine a lamp's core; loose under
			// FULL, which keeps its look and loses only the night's floods.
			float cap = lens_mode >= 2 ? 8.0f : 1.5f;
			float fp[8] = { ev / (float)(glow_levels - fl), 3.0f,
			                (float)lens_flare_tex.width / (float)lens_flare_tex.height, lens_mode >= 2 ? 0.3f : 0.0f,
			                cap, 0.0f, 0.0f, 0.0f };
			id<MTLComputeCommandEncoder> le = gpu_ts_compute(frame_cb, GPU_PASS_LENS);
			le.label = @"lens";
			[le setSamplerState:sampler_clamp atIndex:0];
			[le setComputePipelineState:pipeline_lens_flare];
			[le setTexture:glow_level[fl] atIndex:0];
			[le setTexture:lens_flare_tex atIndex:1];
			[le setBytes:fp length:sizeof(fp) atIndex:0];
			[le dispatchThreads:MTLSizeMake(lens_flare_tex.width, lens_flare_tex.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[le setComputePipelineState:pipeline_lens_streak];
			// The first pass reads the frame itself, four of its pixels to a
			// streak texel; then steps of 3, 9 and 27 streak texels.
			float steps[4] = { 4.0f, 3.0f, 9.0f, 27.0f };
			// Under SUBTLE the 27-texel step is dropped (B3): at 0.04 of the
			// frame the streak's far reach was not read, and the step is a
			// pass over the whole streak target.
			int nsteps = (lens_mode >= 2 || !streak_short || render_metal_ab_off_for("streak27")) ? 4 : 3;
			streak_out = streak[(nsteps - 1) & 1];
			for (int i = 0; i < nsteps; i++) {
				float sp[4] = { steps[i], i == 0 ? cap : 0.0f, ev, 2.5f };
				[le setTexture:(i == 0 ? final_hdr : streak[(i - 1) & 1]) atIndex:0];
				[le setTexture:streak[i & 1] atIndex:1];
				[le setBytes:sp length:sizeof(sp) atIndex:0];
				[le dispatchThreads:MTLSizeMake(streak[0].width, streak[0].height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			}
			[le endEncoding];
		}

		// A post filter only on a photoreal frame: CLASSIC, and REMASTER with
		// the world light off (which must land on CLASSIC), never see it.
		bool aa = remaster_this_frame && world_light && content_pack && aa_mode == 1 && !(ab_feature_aa && ab_off) && !aa_scene_done
			&& aa_ldr.width == backbuffer_texture.width && aa_ldr.height == backbuffer_texture.height;
		if (remaster_this_frame) {
			MTLRenderPassDescriptor *tm = [MTLRenderPassDescriptor renderPassDescriptor];
			tm.colorAttachments[0].texture = aa ? aa_ldr : backbuffer_texture;
			tm.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			tm.colorAttachments[0].storeAction = MTLStoreActionStore;

			gpu_ts_render(tm, GPU_PASS_TONEMAP);
			id<MTLRenderCommandEncoder> enc = [frame_cb renderCommandEncoderWithDescriptor:tm];
			enc.label = @"tonemap";
			// THE HEADROOM ONLY COUNTS WHEN EDR IS ACTUALLY BEING ASKED FOR.
			// This display reports 1.20 with nothing asking, so dividing by the
			// reported value regardless darkened every frame by that factor on
			// an ordinary SDR drawable - measured as a mean difference of 19
			// against CLASSIC, which is exactly the "looks like a gamma bug"
			// shape this file's own notes warn about.
			tonemap_gu_t gu = {{
				// THE EXPOSURE, and it lives here rather than in the game
				// shader now that there is light. The sky is drawn by its own
				// pass and never went through the shader's copy of it, so
				// metering the scene used to move the world and leave the sky
				// where it was. One stage, after everything has been written in
				// scene units and before anything is encoded for a display.
				powf(2.0f, -exposure_ev100),
				hdr_target(),
				tonemap_enabled ? 1.0f : 0.0f,
				glow ? (sun_is_moon() ? night_glow : glow_strength * glow_scale) * (vector_this_frame ? vector_glow * (1.0f + 1.6f * vibe_pulse * vector_vibe_k()) : 1.0f) : 0.0f,
			}, { 1.0f / (float)max(glow_levels, 1), tonemap_toe, night_grade_now(), 0.0f }};
			// THE CINEMATIC PAGE (CINEMATIC 5): left all zero, the shader takes
			// none of it - REMASTER's tonemap is the one it was.
			memset(gu.c, 0, sizeof(float) * 4 * 6);
			if (cine_look && night_grade > 0.0f) {
				gu.g[3] = night_lift * night_grade_now() / night_grade;
			}
			if (cine_look) {
				static const float paper_white[4] = { 1.0f, 1.25f, 1.5f, 2.0f };
				// SUBTLE made subtler (16 Oct, the author: "can't the subtle setting
				// be even more subtle"): half the flare and two-thirds of the
				// streak, from sources held to a low ceiling, no halo, a
				// lighter vignette and fringe.
				static const float vignette[3] = { 0.0f, 0.11f, 0.30f };
				static const float aberration[3] = { 0.0f, 0.0009f, 0.004f };
				static const float flare_k[3] = { 0.0f, 0.03f, 0.15f };
				static const float streak_k[3] = { 0.0f, 0.04f, 0.35f };
				static const float grain_k[3] = { 0.0f, 0.016f, 0.034f };
				bool edr = platform_metal_edr_active() && !hdr_compare;
				gu.c[0] = 1.0f;
				gu.c[1] = (float)(tonemap_frame++ & 0xffffu);
				gu.c[2] = bb_format() == MTLPixelFormatBGRA8Unorm ? 1.0f : 0.0f;
				// Never past the display's live headroom: macOS grants less of it
				// than the panel has (1.76 against 4.65 measured on the MSI on 15
				// Oct, the brightness setting and the room's light decide), and a
				// white above the grant clips the whole diffuse range.
				gu.c[3] = edr ? fminf(paper_white[paper_white_index], hdr_target()) : 1.0f;
				gu.lens[0] = vignette[lens_mode];
				gu.lens[1] = aberration[lens_mode];
				// RAINBOW++'s KICK FRINGE (Stage 2): the edge aberration swells
				// on each beat - red out, blue in at the screen's edges - and
				// falls away through the beat (the pulse decays e^-5 over it).
				// No pass of its own; the beat is under 3 Hz.
				if (vector_this_frame && !render_metal_ab_off_for("fringe")) {
					gu.lens[1] += 0.006f * rpp_fringe * vector_plus_k() * vibe_pulse * vector_vibe_k();
				}
				gu.lens[2] = lens ? flare_k[lens_mode] : 0.0f;
				gu.lens[3] = lens ? streak_k[lens_mode] : 0.0f;
				gu.film[0] = grain_k[grain_mode];
				// 1 DEEP, the whole 2.2 curve; 2 SOFT, 0.4 of it (18 Oct: DEEP
				// crushed the shade under every ship to luma 1, the review's
				// "black blob").
				gu.film[1] = deep_blacks_mode == 1 ? 1.0f : deep_blacks_mode == 2 ? 0.4f : 0.0f;
				gu.film[2] = (float)backbuffer_texture.width / (float)backbuffer_texture.height;
				gu.film[3] = grade_split ? 1.0f : 0.0f;
				// WIDE COLOUR (CINEMATIC 5b): only where the window can carry it.
				gu.wide[0] = (wide_mode && edr) ? 1.0f : 0.0f;
				gu.wide[1] = hdr_target();
				// The calibrated black level (CINEMATIC only; 0 reads as 1).
				gu.wide[2] = cal_black_gamma;
				// The grade, scaled about neutral by WIPEOUT_GRADE_STRENGTH.
				const float *gr = sun_is_moon() ? grade_night : grade_day;
				if (grade_mode && gr[3] > 0.0f && !render_metal_ab_off_for("grade")) {
					for (int k = 0; k < 4; k++) {
						gu.gain[k] = 1.0f + (gr[k] - 1.0f) * grade_strength;
						gu.shade[k] = 1.0f + (gr[4 + k] - 1.0f) * grade_strength;
					}
				}
			}
			last_gu = gu;
			last_gu_valid = true;
			[enc setRenderPipelineState:pipeline_tonemap];
			[enc setFragmentTexture:final_hdr atIndex:0];
			[enc setFragmentTexture:(glow ? glow_level[0] : final_hdr) atIndex:1];
			[enc setFragmentTexture:lens_flare_tex atIndex:2];
			[enc setFragmentTexture:(lens && streak_out ? streak_out : streak[1]) atIndex:3];
			[enc setFragmentSamplerState:sampler_clamp atIndex:0];
			[enc setFragmentBytes:&gu length:sizeof(gu) atIndex:1];
			// EXHAUST HEAT UNDER THE VECTOR LOOK (14 Nov; the author: "simulate/
			// replicate the heat shimmer at the exhaust in vector mode"): the
			// distortion stage is off there (a pass at the output's size), so
			// the lines seen through a jet are bent HERE, in the lookup the
			// tonemap makes anyway. A header (count, clock, aspect, strength;
			// the eye), then heat_project's sources. Zero sources otherwise.
			{
				float vh[8 + RENDER_HEAT_MAX * 12];
				memset(vh, 0, 8 * sizeof(float));
				int n = 0;
				if (vector_this_frame && vector_heat > 0.0f && gbuffer_readable && scene_gbuffer && !(ab_feature_vheat && ab_off)) {
					n = heat_project(vh + 8);
				}
				vh[0] = (float)n; vh[1] = weather_time;
				vh[2] = (float)backbuffer_texture.width / (float)backbuffer_texture.height; vh[3] = vector_heat;
				vh[4] = uniforms.camera_pos[0]; vh[5] = uniforms.camera_pos[1]; vh[6] = uniforms.camera_pos[2];
				[enc setFragmentTexture:(n > 0 ? scene_gbuffer : final_hdr) atIndex:4];
				[enc setFragmentTexture:cloud_noise atIndex:5];
				[enc setFragmentBytes:vh length:sizeof(float) * (size_t)(8 + 12 * max(n, 1)) atIndex:2];
			}
			[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[enc endEncoding];
		}
		if (aa) {
			MTLRenderPassDescriptor *fp = [MTLRenderPassDescriptor renderPassDescriptor];
			fp.colorAttachments[0].texture = backbuffer_texture;
			fp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			fp.colorAttachments[0].storeAction = MTLStoreActionStore;
			gpu_ts_render(fp, GPU_PASS_FXAA);
			id<MTLRenderCommandEncoder> fe = [frame_cb renderCommandEncoderWithDescriptor:fp];
			fe.label = @"fxaa";
			[fe setRenderPipelineState:pipeline_fxaa];
			float fxaa_sub = fxaa_subpix();
			[fe setFragmentBytes:&fxaa_sub length:sizeof(fxaa_sub) atIndex:2];
			[fe setFragmentTexture:aa_ldr atIndex:0];
			[fe setFragmentSamplerState:sampler_clamp atIndex:0];
			[fe drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[fe endEncoding];
		}

		live_screens_copy();
		hud_pass_open();
	}
}

void render_metal_frame_end(void) {
	// The pool here used to cover only the present half. See
	// render_metal_frame_prepare for why every frame needs one.
	@autoreleasepool {
	render_metal_flush();
	memcpy(&end_stats, &running_stats, sizeof(render_stats_t));

	if (frame_enc) {
		[frame_enc endEncoding];
		frame_enc = nil;
	}

	// A frame that rendered small and never reached the seam has nothing to
	// upscale it - it can only happen on the frame a race is left - so blit it
	// up rather than presenting a quarter-size picture in the corner.
	if (recon_this_frame && !seam_crossed_this_frame) {
		// Only reachable on the frame a race is left. Under REMASTER the scene
		// is linear, so it goes through the tonemap rather than a raw blit,
		// which would present light as if it were a picture.
		render_metal_blit(frame_cb, remaster_this_frame ? scene_hdr : scene_color, backbuffer_texture);
	}

	// What the next frame's decisions rest on.
	seam_crossed_last_frame = seam_crossed_this_frame || race_loaded_hint;
	race_loaded_hint = false;
	vp_prev_plain = vp_cur_plain;
	vp_prev_valid = true;

	@autoreleasepool {
		// __bridge_transfer takes back the reference platform_metal handed out,
		// so the drawable is released with this pool rather than leaked. A C
		// main loop drains no pool of its own, and one leaked drawable a frame
		// stalls on the layer's three-deep pool within a second.
		// THE SCENE IS COMMITTED BEFORE THE DRAWABLE IS ASKED FOR, and that
		// ordering is the whole performance story of this arm.
		//
		// MEASURED: with the scene still uncommitted while the CPU sat in
		// nextDrawable, that call cost 14-16 ms - one whole refresh period -
		// and the frame rate pinned to exactly 60 even with the layer reporting
		// displaySync 0, maximumDrawableCount 3 and presentsWithTransaction 0.
		// The layer was never the problem: a drawable only comes back to the
		// pool once the compositor is done with it, so the wait is real, and
		// blocking on it with the frame's own GPU work still sitting in an
		// uncommitted buffer means the GPU is IDLE for the whole of it.
		//
		// Committing first hands the GPU the frame, and the wait overlaps with
		// it rather than replacing it. The present is a second, tiny command
		// buffer. Two buffers a frame instead of one is the ordinary Metal
		// shape, and the alternative - taking the drawable in frame_prepare and
		// holding it all frame - is the pattern Apple explicitly warns against,
		// because it drains the pool sooner and moves the same stall earlier.
		__block dispatch_semaphore_t sem = frame_semaphore;
		int log_row = -1;
		if (frame_log && frame_log_len < frame_log_cap) {
			double now = platform_now();
			log_row = frame_log_len;
			frame_log[log_row].t = now - frame_log_t0;
			frame_log[log_row].interval_ms = frame_log_last > 0 ? (float)((now - frame_log_last) * 1000.0) : 0.0f;
			frame_log[log_row].gpu_ms = -1.0f;
			frame_log[log_row].race = seam_crossed_this_frame ? 1 : 0;
			frame_log[log_row].ab = ab_off ? 1 : 0;
			frame_log[log_row].cpu_ms = frame_cpu_t0 > 0 ? (float)((now - frame_cpu_t0) * 1000.0) : 0.0f;
			frame_log_last = now;
			os_unfair_lock_lock(&gpu_lock);
			frame_log_len++;
			os_unfair_lock_unlock(&gpu_lock);
		}
		int ts_set = gpu_ts_frame;
		uint32_t ts_used = gpu_ts_used[gpu_ts_frame];
		int ts_ab = ab_frames > 0 ? (ab_off ? 1 : 0) : -1;
		[frame_cb addCompletedHandler:^(id<MTLCommandBuffer> cb) {
			double ms = (cb.GPUEndTime - cb.GPUStartTime) * 1000.0;
			gpu_passes_collect(ts_set, ts_used, ms, ts_ab);
			if (log_row >= 0) {
				frame_log[log_row].gpu_ms = (float)ms;
			}
			if (ms > 0) {
				os_unfair_lock_lock(&gpu_lock);
				double from = cb.GPUStartTime > dyn_prev_end ? cb.GPUStartTime : dyn_prev_end;
				if (cb.GPUEndTime > from) {
					dyn_busy_sum += (cb.GPUEndTime - from) * 1000.0;
					dyn_busy_frames++;
				}
				if (cb.GPUEndTime > dyn_prev_end) {
					dyn_prev_end = cb.GPUEndTime;
				}
				gpu_ms_total += ms;
				gpu_ms_recent = gpu_ms_recent ? (gpu_ms_recent * 0.9 + ms * 0.1) : ms;
				if (ms > gpu_ms_worst) {
					gpu_ms_worst = ms;
				}
				gpu_frames++;
				os_unfair_lock_unlock(&gpu_lock);
			}
			dispatch_semaphore_signal(sem);
		}];
		id<MTLCommandBuffer> see_through_cb = see_through_ran ? frame_cb : nil;
		// MOVIE EXPORT (movie.h): this frame's finished picture, drawn through
		// the present pass into the movie's pixel buffer at the window's size -
		// so a supersampled backbuffer is filtered down exactly as it is shown.
		id<MTLCommandBuffer> movie_cb = nil;
		id<MTLTexture> movie_tex = movie_frame_texture(mtl_device);
		if (movie_tex && pipeline_movie) {
			MTLRenderPassDescriptor *mp = [MTLRenderPassDescriptor renderPassDescriptor];
			mp.colorAttachments[0].texture = movie_tex;
			mp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			mp.colorAttachments[0].storeAction = MTLStoreActionStore;
			id<MTLRenderCommandEncoder> me = [frame_cb renderCommandEncoderWithDescriptor:mp];
			me.label = @"movie";
			[me setRenderPipelineState:pipeline_movie];
			[me setFragmentTexture:backbuffer_texture atIndex:0];
			[me setFragmentSamplerState:sampler_clamp atIndex:0];
			[me drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[me endEncoding];
			movie_cb = frame_cb;
			// EXPORT MOVIE's progress: a thin amber bar along the bottom of the
			// backbuffer AFTER the movie has its picture, so the screen shows it
			// and the movie never does. A copy from a strip of solid colour.
			float progress = movie_export_progress();
			if (progress >= 0.0f) {
				static id<MTLTexture> bar = nil;
				int bh = backbuffer_size.y / 120 > 4 ? backbuffer_size.y / 120 : 4;
				if (!bar || bar.width != (NSUInteger)backbuffer_size.x || bar.pixelFormat != bb_format()) {
					MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:bb_format()
						width:backbuffer_size.x height:bh mipmapped:NO];
					td.storageMode = MTLStorageModeShared;
					bar = [mtl_device newTextureWithDescriptor:td];
					bool half = bb_format() == MTLPixelFormatRGBA16Float;
					size_t px = (size_t)backbuffer_size.x * bh;
					if (half) {
						__fp16 *d = malloc(px * 8);
						for (size_t i = 0; i < px; i++) {
							d[i * 4 + 0] = 1.0f; d[i * 4 + 1] = 0.55f; d[i * 4 + 2] = 0.08f; d[i * 4 + 3] = 1.0f;
						}
						[bar replaceRegion:MTLRegionMake2D(0, 0, backbuffer_size.x, bh) mipmapLevel:0 withBytes:d bytesPerRow:backbuffer_size.x * 8];
						free(d);
					}
					else {
						uint8_t *d = malloc(px * 4);
						for (size_t i = 0; i < px; i++) {
							d[i * 4 + 0] = 0x14; d[i * 4 + 1] = 0x8c; d[i * 4 + 2] = 0xff; d[i * 4 + 3] = 0xff;
						}
						[bar replaceRegion:MTLRegionMake2D(0, 0, backbuffer_size.x, bh) mipmapLevel:0 withBytes:d bytesPerRow:backbuffer_size.x * 4];
						free(d);
					}
				}
				int bw = (int)(progress * backbuffer_size.x);
				if (bw > 0 && bh <= backbuffer_size.y) {
					id<MTLBlitCommandEncoder> be = [frame_cb blitCommandEncoder];
					[be copyFromTexture:bar sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
						sourceSize:MTLSizeMake(bw < backbuffer_size.x ? bw : backbuffer_size.x, bh, 1)
						toTexture:backbuffer_texture destinationSlice:0 destinationLevel:0
						destinationOrigin:MTLOriginMake(0, backbuffer_size.y - bh, 0)];
					[be endEncoding];
				}
			}
		}
		if (movie_cb) {
			movie_frame_encoded(movie_cb);
		}
		[frame_cb commit];
		frame_cb = nil;
		// The instrument waits for its own frame, because the mask is read on
		// the CPU and the next frame's check would overwrite it. A gate run
		// only; nobody plays with it on.
		if (see_through_cb) {
			[see_through_cb waitUntilCompleted];
			see_through_analyse();
			see_through_ran = false;
		}

		id<CAMetalDrawable> drawable =
			(__bridge_transfer id<CAMetalDrawable>)platform_metal_next_drawable();
		if (!drawable) {
			return;   // occluded or mid-resize; the scene is drawn, nothing shows it
		}

		id<MTLCommandBuffer> pcb = [mtl_queue commandBuffer];
		pcb.label = @"present";

		MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = drawable.texture;
		pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;

		id<MTLRenderCommandEncoder> present = [pcb renderCommandEncoderWithDescriptor:pass];
		present.label = @"present";
		[present setRenderPipelineState:pipeline_present];
		[present setFragmentTexture:backbuffer_texture atIndex:0];
		// Clamped and unmipped: this is a resize of the finished picture, and a
		// repeating sampler would fetch the far edge along every border when
		// the backbuffer and the drawable disagree by a fraction of a texel.
		[present setFragmentSamplerState:sampler_clamp atIndex:0];
		[present drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[present endEncoding];

		if (platform_metal_probing()) {
			[pcb commit];
			[pcb waitUntilCompleted];
			platform_metal_probe_frame((__bridge void *)drawable);
			[drawable present];
		}
		else {
			// FRAME RATE (platform_set_frame_cap): each drawable is held on
			// screen for at least a period, so the queue of three backs up
			// and nextDrawable paces the whole game to the cap.
			float cap = platform_frame_cap();
			if (cap > 0.0f && platform_frame_cap_by_present()) {
				[pcb presentDrawable:drawable afterMinimumDuration:1.0 / cap];
			}
			else {
				[pcb presentDrawable:drawable];
			}
			[pcb commit];
		}
	}
	}
}

const render_stats_t *render_metal_frame_get_stats(void) {
	return &end_stats;
}


// ---------------------------------------------------------------------------
// view and model state
//
// Every setter flushes first, because the batch is drawn with the state that
// is current at flush time. That is the GL arm's contract verbatim.

void render_metal_set_view(vec3_t pos, vec3_t angles) {
	render_metal_flush();
	render_metal_set_depth_write(true);
	render_metal_set_depth_test(true);

	view_mat = mat4_identity();
	mat4_set_translation(&view_mat, vec3(0, 0, 0));
	mat4_set_roll_pitch_yaw(&view_mat, vec3(angles.x, -angles.y + M_PI, angles.z + M_PI));
	mat4_translate(&view_mat, vec3_inv(pos));
	mat4_set_yaw_pitch_roll(&sprite_mat, vec3(-angles.x, angles.y - M_PI, 0));

	// After the view is known, so the motion pass's matrices are this camera's.
	// The fov can move between frames too (the boost widens it), which is why
	// this rebuilds rather than reusing what frame_prepare left.
	render_metal_rebuild_projections();

	render_metal_set_model_mat(&mat4_identity());

	render_metal_flush();
	memcpy(uniforms.view, view_mat.m, sizeof(uniforms.view));
	uniforms_set_projection(true);
	uniforms.camera_pos[0] = pos.x;
	uniforms.camera_pos[1] = pos.y;
	uniforms.camera_pos[2] = pos.z;
	// RAINBOW+'s road-edge ring runs out from the PLAYER'S eye, whichever
	// camera draws it (row 172): measured from the eye, on a billboard it ran
	// from the trackside camera - which looks back at the ship - back down the
	// road, the wrong way (the author, 21 Nov). The billboards' pass leaves it alone.
	if (!in_director && material_params) {
		float *er = (float *)material_params.contents + 172 * 4;
		er[0] = pos.x;
		er[1] = pos.y;
		er[2] = pos.z;
		er[3] = 1.0f;
	}
	// The clouds: where the camera stands on their plane, and how far the wind
	// has carried them by the race's clock. Bound again at once, because the
	// scene pass may already be open with last frame's.
	{
		float wa = cloud_wind_deg * (float)M_PI / 180.0f;
		float km = cloud_wind_mps * 0.001f * weather_time;
		atmosphere.cloud_cam[0] = pos.x / 140000.0f;
		atmosphere.cloud_cam[2] = pos.z / 140000.0f;
		atmosphere.clouds[2] = -sinf(wa) * km;
		atmosphere.clouds[3] = -cosf(wa) * km;
		atmosphere.clouds[0] = (ab_feature_weather && ab_off) ? 0.0f : (float)cloud_kind;
		// THE CUMULUS DECK (CINEMATIC): the cumulus as a volume at its own
		// cover, and under a cirrus circuit's cirrus a sparse fair-weather deck.
		{
			bool deck = render_metal_cinematic() && cloud_deck && !(render_metal_ab_off_for("deck")) && atmosphere.clouds[0] > 0.5f;
			bool cu = cloud_kind == 2;
			atmosphere.cloud_cam[1] = deck ? (cu ? cloud_cover : cloud_deck_fair) : 0.0f;
			atmosphere.cloud_cam[3] = (deck && cu) ? 1.0f : 0.0f;
		}
		atmosphere.traffic[0] = (render_metal_cinematic() && sky_traffic && !render_metal_ab_off_for("traffic")) ? 1.0f : 0.0f;
		atmosphere.traffic[1] = weather_time;
		// WIPEOUT_TRAFFIC_AT=degrees,km (harness): the first taxi that far
		// along that world bearing (as WIPEOUT_LOOK's), the airship beside it
		// at three times the distance - to judge them at all.
		atmosphere.traffic[2] = 0.0f;
		atmosphere.traffic[3] = 0.0f;
		{
			static int checked = 0;
			static float at_b = 0.0f, at_km = 0.0f;
			if (!checked) {
				checked = 1;
				const char *v = getenv("WIPEOUT_TRAFFIC_AT");
				if (v) {
					sscanf(v, "%f,%f", &at_b, &at_km);
				}
			}
			if (at_km > 0.0f) {
				atmosphere.traffic[2] = at_km;
				atmosphere.traffic[3] = at_b * (float)M_PI / 180.0f;
			}
		}
		sky_events_place(pos.x / 140000.0f, pos.z / 140000.0f);
		night_place();
		if (ab_feature_sky && ab_off) {
			atmosphere.launch[2] = -1.0f;
			for (int i = 0; i < 4; i++) {
				atmosphere.contrail[i][3] = -1.0f;
			}
		}
		// WIPEOUT_SKY_DEBUG: where the rocket's head is on screen, once a second.
		static int sky_dbg = -1;
		if (sky_dbg < 0) {
			sky_dbg = getenv("WIPEOUT_SKY_DEBUG") && atoi(getenv("WIPEOUT_SKY_DEBUG")) != 0;
		}
		static float sky_dbg_last = -10.0f;
		if (sky_dbg && atmosphere.launch[2] > 0.0f && weather_time - sky_dbg_last >= 1.0f) {
			sky_dbg_last = weather_time;
			float hp[3];
			sky_launch_pos(atmosphere.launch[2], hp);
			// Into the world (Y-down) as a direction, then through the view.
			vec3_t wdir = vec3(hp[0] - pos.x / 140000.0f, -hp[1], hp[2] - pos.z / 140000.0f);
			float wl = vec3_len(wdir);
			vec3_t v = vec3_transform(vec3_mulf(wdir, 1.0f / wl), &view_mat);
			v = vec3_sub(v, vec3_transform(vec3(0, 0, 0), &view_mat));
			printf("sky: t %.0f s head %.1f km away, %.1f km up, %.1f deg elevation; view dir (%.2f %.2f %.2f)\n",
				atmosphere.launch[2], wl, hp[1], asinf(hp[1] / wl) * 180.0f / (float)M_PI, v.x, v.y, v.z);
		}
		if (frame_enc) {
			[frame_enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		}
	}
	// A photoreal frame fades over the same 1/16 of its draw distance the stock
	// band spans of 64,000 - which on Arridos is past the edge of the world.
	uniforms.fade[0] = depth_reversed ? photoreal_far * (RENDER_FADEOUT_NEAR / RENDER_FADEOUT_FAR) : RENDER_FADEOUT_NEAR;
	uniforms.fade[1] = depth_reversed ? photoreal_far : RENDER_FADEOUT_FAR;
	// VECTOR LOOK: the far fade goes to black (the alpha path), not into a
	// sky that is black anyway and whose luminance would tint the fill.
	uniforms.fade[2] = (sky_fade_enabled && !vector_this_frame) ? 1.0f : 0.0f;
	uniforms.fade[3] = (cutout_enabled ? 1.0f : 0.0f) + (texel_aa_enabled ? 2.0f : 0.0f)
	                  + (bump_terminator_enabled ? 4.0f : 0.0f) + (texel_smooth_enabled ? 8.0f : 0.0f)
	                  + (surface_hue ? 32.0f : 0.0f)
	                  // Foliage under CINEMATIC (game_shade's foliage_alpha): mip-scaled
	                  // cut-outs and the near trees' dithered cross-fade.
	                  + (render_metal_cinematic() && foliage_enabled() ? 128.0f : 0.0f);
}

void render_metal_set_view_2d(void) {
	render_metal_flush();
	render_metal_set_depth_test(false);
	render_metal_set_depth_write(false);

	render_metal_set_model_mat(&mat4_identity());
	uniforms.camera_pos[0] = uniforms.camera_pos[1] = uniforms.camera_pos[2] = 0;
	memcpy(uniforms.view, mat4_identity().m, sizeof(uniforms.view));
	uniforms_set_projection(false);
}

void render_metal_set_model_mat(mat4_t *m) {
	render_metal_flush();
	current_model_mat = *m;
	memcpy(uniforms.model, m->m, sizeof(uniforms.model));
	// Anything drawn without arming a previous matrix is taken not to have
	// moved, which is true of the track, the scenery, the sky and the HUD. The
	// arming is consumed here so it applies to exactly one object.
	memcpy(uniforms.model_prev, prev_model_armed ? prev_model_mat.m : m->m, sizeof(uniforms.model_prev));
	prev_model_armed = false;
}

void render_metal_set_prev_model_mat(mat4_t *m) {
	prev_model_mat = *m;
	prev_model_armed = true;
}

void render_metal_set_remaster(bool enabled) {
	if (enabled == remaster_wanted) {
		return;
	}
	remaster_wanted = enabled;
	// The linear and display-space paths keep separate scaler history, so
	// whatever was accumulated under the old one is meaningless to the new.
	recon_history_reset = true;
}

bool render_metal_remaster(void) {
	return remaster_wanted;
}

void render_metal_set_content_pack(bool present) {
	bool next = content_pack_force >= 0 ? (content_pack_force != 0) : present;
	if (next == content_pack) {
		return;
	}
	content_pack = next;
	// Same reason as the remaster flip: the linear and display-space paths keep
	// separate scaler history, and this changes which one is running.
	recon_history_reset = true;
}

// The world, drawn once more before it is drawn for real - see render.h for why
// a penumbra cannot be had without it. Closes the scene encoder, opens one over
// the G-buffer, and hands the caller back a "yes, draw it again".
// THE BILLBOARD DIRECTOR CAM (18 Oct, the author's wishlist: "a race director cam
// should display on occasional billboards, cycling between this and the usual
// advertising ... a lo-res render of the cinematic view of the race from a
// slightly different angle", as wipEout 2097 did). Before the prepass, the
// scene pass the frame opened is closed - nothing is drawn in it yet - and
// the world is drawn from the director's camera into a small target of its
// own; then the scene pass is opened again. For the pass: the director's
// view in place of the camera's, every screen-space read off or inline (the
// sun's shadow traced per fragment, no AO, air shadow, reflection trace or
// headlamp tiles), the plain pipelines (the target carries no motion), and
// all of it put back after. The game draws the world for it with
// race_draw_world (race.c).
static struct {
	metal_uniforms_t uniforms;
	mat4_t view_mat, sprite_mat;
	vec2i_t current_target;
	bool motion, depth_preloaded, spot_tiles_ready, gbuffer_readable, refl_ready;
	float fov_offset;
} director_saved;

bool render_metal_director_begin(vec3_t pos, vec3_t angles, float fov) {
	if (!remaster_this_frame || !world_light || !content_pack || !frame_enc || in_depth_prepass || in_director || see_through) {
		return false;
	}
	render_metal_flush();
	[frame_enc endEncoding];
	frame_enc = nil;
	if (!director_color || (int)director_color.width != director_w || (int)director_color.height != director_h) {
		director_ready = false;
		director_color = make_target(MTLPixelFormatRGBA16Float, vec2i(director_w, director_h),
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"director feed");
		director_depth = make_target(MTLPixelFormatDepth32Float, vec2i(director_w, director_h),
			MTLTextureUsageRenderTarget, @"director depth");
	}
	director_saved.uniforms = uniforms;
	director_saved.view_mat = view_mat;
	director_saved.sprite_mat = sprite_mat;
	director_saved.current_target = current_target;
	director_saved.motion = motion_this_frame;
	director_saved.depth_preloaded = depth_preloaded;
	director_saved.spot_tiles_ready = spot_tiles_ready;
	director_saved.gbuffer_readable = gbuffer_readable;
	director_saved.refl_ready = refl_ready;
	director_saved.fov_offset = g_camera_fov_offset;

	// The TV camera's lens (vertical, degrees), for the pass - the sky reads
	// the same offset as it draws.
	g_camera_fov_offset = (fov - 73.75f) * (3.14159265f / 180.0f);
	{
		mat4_t p = render_setup_3d_projection_mat_gpu(vec2i(director_w, director_h));
		memcpy(uniforms.projection, p.m, sizeof(uniforms.projection));
	}

	// The view, as render_metal_set_view builds it - without its motion
	// matrices, which are the camera's.
	view_mat = mat4_identity();
	mat4_set_roll_pitch_yaw(&view_mat, vec3(angles.x, -angles.y + M_PI, angles.z + M_PI));
	mat4_translate(&view_mat, vec3_inv(pos));
	mat4_set_yaw_pitch_roll(&sprite_mat, vec3(-angles.x, angles.y - M_PI, 0));
	memcpy(uniforms.view, view_mat.m, sizeof(uniforms.view));
	uniforms.camera_pos[0] = pos.x;
	uniforms.camera_pos[1] = pos.y;
	uniforms.camera_pos[2] = pos.z;
	uniforms.screen[0] = uniforms.screen[1] = 0.0f;
	uniforms.screen[2] = director_w;
	uniforms.screen[3] = director_h;
	uniforms.shadow2[3] = 0.0f;
	uniforms.ao[0] = 0.0f;
	uniforms.air[0] = 0.0f;
	uniforms.cine[0] = 0.0f;
	uniforms.cine[3] = 0.0f;
	// No sun shadow rays: at a fifth of a screen the shadows are not worth
	// a ray per fragment, and they were most of the pass's cost.
	if (!director_shadows) {
		uniforms.shadow[0] = 0.0f;
	}
	memset(uniforms.feed, 0, sizeof(uniforms.feed));
	current_target = vec2i(director_w, director_h);
	motion_this_frame = false;
	depth_preloaded = false;
	spot_tiles_ready = false;
	gbuffer_readable = false;
	refl_ready = false;
	in_director = true;

	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = director_color;
	pass.colorAttachments[0].loadAction = MTLLoadActionClear;
	pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.depthAttachment.texture = director_depth;
	pass.depthAttachment.loadAction = MTLLoadActionClear;
	pass.depthAttachment.clearDepth = depth_reversed ? 0.0 : 1.0;
	pass.depthAttachment.storeAction = MTLStoreActionDontCare;
	gpu_ts_render(pass, GPU_PASS_DIRECTOR);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"billboard director cam";
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	MTLViewport vp = { 0, 0, director_w, director_h, 0, 1 };
	[frame_enc setViewport:vp];
	bind_game_resources(frame_enc);
	return true;
}

void render_metal_director_end(void) {
	if (!in_director) {
		return;
	}
	render_metal_flush();
	[frame_enc endEncoding];
	frame_enc = nil;
	in_director = false;
	uniforms = director_saved.uniforms;
	view_mat = director_saved.view_mat;
	sprite_mat = director_saved.sprite_mat;
	current_target = director_saved.current_target;
	motion_this_frame = director_saved.motion;
	depth_preloaded = director_saved.depth_preloaded;
	spot_tiles_ready = director_saved.spot_tiles_ready;
	gbuffer_readable = director_saved.gbuffer_readable;
	refl_ready = director_saved.refl_ready;
	g_camera_fov_offset = director_saved.fov_offset;
	director_ready = true;
	scene_pass_open(GPU_PASS_OPEN);
}

void render_metal_director_configure(int w, int h, bool shadows) {
	director_w = clamp(w & ~1, 64, 2048);
	director_h = clamp(h & ~1, 36, 2048);
	director_shadows = shadows;
}

// THE REPLAY'S PICTURE IN PICTURE (20 Oct): the director's last frame, drawn
// into the HUD pass at a rectangle of the screen through the SAME tonemap the
// frame just took (its exposure, night grade, circuit grade, paper white,
// blacks, grain and dither - the uniforms the tonemap pass filled, kept in
// last_gu), with the glow and the lens taken out: the inset has neither. The
// fullscreen triangle goes through a viewport the size of the rectangle, so
// its uv covers the feed exactly. Like the calibration screen it needs
// culling OFF (the triangle winds the other way) and the HUD pass's depth
// attachment on its pipeline (pipeline_tonemap_hud).
void render_metal_draw_inset(vec2i_t pos, vec2i_t size) {
	if (!frame_enc || !in_hud_pass || !director_ready || in_director || !pipeline_tonemap_hud || !last_gu_valid) {
		return;
	}
	if (size.x < 4 || size.y < 4) {
		return;
	}
	render_metal_flush();
	tonemap_gu_t gu = last_gu;
	gu.p[3] = 0.0f;                                      // no glow to mix
	gu.lens[2] = gu.lens[3] = 0.0f;                      // no flare, no streak
	gu.film[2] = (float)size.x / (float)size.y;          // the inset's aspect
	gu.film[3] = 0.0f;                                   // no grade split
	MTLViewport vp = { pos.x, pos.y, size.x, size.y, 0, 1 };
	[frame_enc setViewport:vp];
	[frame_enc setRenderPipelineState:pipeline_tonemap_hud];
	[frame_enc setDepthStencilState:depth_state[0]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentTexture:director_color atIndex:0];
	[frame_enc setFragmentTexture:director_color atIndex:1];
	[frame_enc setFragmentTexture:director_color atIndex:2];
	[frame_enc setFragmentTexture:director_color atIndex:3];
	[frame_enc setFragmentSamplerState:sampler_clamp atIndex:0];
	[frame_enc setFragmentBytes:&gu length:sizeof(gu) atIndex:1];
	{
		// The tonemap's vector heat block: none for an inset.
		float vh[20] = { 0 };
		[frame_enc setFragmentTexture:director_color atIndex:4];
		[frame_enc setFragmentTexture:cloud_noise atIndex:5];
		[frame_enc setFragmentBytes:vh length:sizeof(vh) atIndex:2];
	}
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	MTLViewport full = { 0, 0, backbuffer_texture.width, backbuffer_texture.height, 0, 1 };
	[frame_enc setViewport:full];
	[frame_enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
	// The game's own textures and sampler back for the batches that follow.
	bind_game_resources(frame_enc);
}

// The billboards' feeds as each frame draws them, for the next frame's
// reflection trace (shaders' feed_list): the trace runs in the shadow prepass,
// before any billboard has been drawn this frame.

static void feed_list_note(int texture, float gain, float wipe, float white) {
	const float *r = (const float[4]){ textures[texture].offset.x, textures[texture].offset.y,
	                                   textures[texture].size.x, textures[texture].size.y };
	int n = (int)feed_list_cur.info[0], k = 0;
	while (k < n && memcmp(feed_list_cur.rect[k], r, sizeof(float) * 4) != 0) {
		k++;
	}
	if (k == n) {
		if (n >= FEED_LIST_MAX) {
			return;
		}
		feed_list_cur.info[0] = (float)(n + 1);
	}
	memcpy(feed_list_cur.rect[k], r, sizeof(float) * 4);
	feed_list_cur.state[k][0] = gain;
	feed_list_cur.state[k][1] = wipe;
	feed_list_cur.state[k][2] = white;
	feed_list_cur.state[k][3] = 0.0f;
}

// A billboard's poster takes the feed for the draws that follow: `texture`
// the poster's (its rectangle in the atlas is what takes it), `on` whether
// the feed shows now, `wipe` a cut's progress (feed_shade). texture < 0: off.
//
// A SCREEN IS SELF-LIT. The feed is drawn at the frame's own exposure, so
// shown as it is a night picture is as dark as the night round it and reads
// as a poster. So it is shown brighter than the scene by more as the
// exposure opens - 0.35 of the exposure's move below the noon pivot, about
// x6 under the moon - and its black is the faint glow of a lit panel, in
// display units (feed.w is display white in the scene's units, times that
// gain). feed.x is the gain itself, 0 between feeds.
void render_metal_set_feed(int texture, bool on, float wipe, float glitch) {
	render_metal_flush();
	memset(uniforms.feed_rect2, 0, sizeof(uniforms.feed_rect2));
	memset(uniforms.feed_tint, 0, sizeof(uniforms.feed_tint));
	if (texture < 0 || texture >= (int)textures_len || !director_ready || in_director) {
		memset(uniforms.feed, 0, sizeof(uniforms.feed));
		uniforms.feed_fx[0] = 0.0f;
		feed_texture = -1;
		return;
	}
	feed_texture = texture;
	float gain = 1.2f * powf(2.0f, 0.35f * fmaxf(EXPOSURE_PIVOT_EV - exposure_ev100, 0.0f));
	uniforms.feed[0] = on ? gain : 0.0f;
	uniforms.feed[1] = wipe;
	uniforms.feed[2] = weather_time;
	uniforms.feed[3] = gain * powf(2.0f, exposure_ev100);
	uniforms.feed_fx[0] = glitch;
	// Under the vector look the feed is one colour on OLED black (the author, 14
	// Nov: "1 colour, the opposite to the HUD", "racecam billboard should be
	// oled black"): green beside an amber HUD, amber beside a green one.
	static const float amber[3] = { 1.0f, 0.50f, 0.05f }, green[3] = { 0.22f, 1.0f, 0.36f };
	const float *mono = vector_hud_choice == 1 ? amber : green;
	uniforms.feed_mono[0] = mono[0]; uniforms.feed_mono[1] = mono[1]; uniforms.feed_mono[2] = mono[2];
	uniforms.feed_mono[3] = vector_this_frame ? 1.0f : 0.0f;
	uniforms.feed_rect[0] = textures[texture].offset.x;
	uniforms.feed_rect[1] = textures[texture].offset.y;
	uniforms.feed_rect[2] = textures[texture].size.x;
	uniforms.feed_rect[3] = textures[texture].size.y;
	feed_list_note(texture, uniforms.feed[0], wipe, uniforms.feed[3]);
}

void render_metal_set_feed_wall(int texture2, float r, float g, float b, float k) {
	if (feed_texture < 0) {
		return;
	}
	render_metal_flush();
	if (texture2 >= 0 && texture2 < (int)textures_len) {
		uniforms.feed_rect2[0] = textures[texture2].offset.x;
		uniforms.feed_rect2[1] = textures[texture2].offset.y;
		uniforms.feed_rect2[2] = textures[texture2].size.x;
		uniforms.feed_rect2[3] = textures[texture2].size.y;
	}
	uniforms.feed_tint[0] = r;
	uniforms.feed_tint[1] = g;
	uniforms.feed_tint[2] = b;
	uniforms.feed_tint[3] = k;
}

bool render_metal_depth_prepass_begin(void) {
	if (!remaster_this_frame || !render_metal_sun_shadow() || !shadow_prepass || !frame_enc) {
		return false;
	}
	render_metal_flush();
	[frame_enc endEncoding];
	frame_enc = nil;

	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = scene_gbuffer;
	pass.colorAttachments[0].loadAction = MTLLoadActionClear;
	// w = -2 is "no surface here", which the trace and the filter both read as
	// "not worth a ray". The cleared value therefore has to be that, not zero -
	// and below -1, the dot product of a surface turned from the sun, because
	// the ambient occlusion wants that surface and not the empty sky.
	pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, -2);
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.depthAttachment.texture = scene_depth;
	pass.depthAttachment.loadAction = MTLLoadActionClear;
	pass.depthAttachment.clearDepth = depth_reversed ? 0.0 : 1.0;
	// Kept for the scene pass where it draws into the same buffer.
	depth_preloaded = depth_reuse && depth_reversed && scene_target_depth == scene_depth
		&& !render_ab_off_for("depthreuse");
	pass.depthAttachment.storeAction = depth_preloaded ? MTLStoreActionStore : MTLStoreActionDontCare;

	gpu_ts_render(pass, GPU_PASS_PREPASS);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"shadow prepass";
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);
	in_depth_prepass = true;
	return true;
}

static int cine_ladder(void) {
	if (!cinematic_wanted || !remaster_wanted || render_metal_ab_off_for("ladder")) {
		return 0;
	}
	if (ladder_force >= 0) {
		return min(ladder_force, 3);
	}
	static const int by_row[5] = { 1, 0, 2, 3, 3 };   // BALANCED, QUALITY, PERFORMANCE, ARCADE, ARCADE FULL
	if (visuals_tier >= 0) {
		return 3 - visuals_tier;
	}
	return by_row[clamp(render_scale_index, 0, 4)];
}

// The reflection trace's bindings (CINEMATIC 4, 17 Oct), shared by its own
// pass and by the merged near-traces pass. Returns whether the hit is
// textured this frame (refl_tex), for uniforms.cine[3].
static bool reflect_bind(id<MTLRenderCommandEncoder> re) {
	// Placeholders where the world is not there yet: the merged near-traces
	// pass binds these whether or not the mirror runs this frame.
	[re setFragmentBuffer:(gi_tri_albedo ?: gi_tri_albedo_placeholder) offset:0 atIndex:13];
	[re setFragmentBuffer:(world_accel_verts ?: gi_tri_albedo_placeholder) offset:0 atIndex:14];
	// The hit's texel and the cut-out test (17 Oct), where the world's
	// coordinates are there to be read.
	bool refl_tex = refl_honest && !render_metal_ab_off_for("reflhonest") && world_uv_buf && world_cut_buf
	             && world_cut_buf.length == (NSUInteger)world_accel_tris;
	[re setFragmentBuffer:(refl_tex ? world_uv_buf : gi_tri_albedo_placeholder) offset:0 atIndex:17];
	[re setFragmentBuffer:(refl_tex ? world_cut_buf : gi_tri_albedo_placeholder) offset:0 atIndex:18];
	// The terrain's heightmap, for a ray that escaped (terrain_build_heightmap).
	bool with_hm = refl_tex && terrain_hm && terrain_enabled && !render_metal_ab_off_for("reflterrain");
	float hmc[4] = { terrain_hm_x0, terrain_hm_z0, 1.0f / (2.0f * TERRAIN_HM_HALF), with_hm ? 1.0f : 0.0f };
	[re setFragmentTexture:(with_hm ? terrain_hm : scene_shadow_filtered) atIndex:25];
	[re setFragmentBytes:hmc length:sizeof(hmc) atIndex:19];
	// The ships' surfaces, and per instance where its own start and whose
	// it is.
	if (ship_surf_dirty) {
		ship_surf_buf = ship_surf_len > 0
			? [mtl_device newBufferWithBytes:ship_surf_cpu length:sizeof(float) * 4 * (NSUInteger)ship_surf_len
			                         options:MTLResourceStorageModeShared]
			: nil;
		ship_surf_dirty = false;
	}
	[re setFragmentBuffer:(ship_surf_buf ?: gi_tri_albedo_placeholder) offset:0 atIndex:20];
	[re setFragmentBytes:tlas_inst_info length:sizeof(tlas_inst_info) atIndex:21];
	[re setFragmentBuffer:((refl_tex && world_lamp_k_buf) ? world_lamp_k_buf : gi_tri_albedo_placeholder) offset:0 atIndex:22];
	// The road's checkerboard only at full size: at half there is no
	// neighbour left to find a traced pixel in.
	// The ray's reach: the frame's whole draw distance with the honest
	// trace (17 Oct) - at 60,000 a grazing mirror showed the sky where
	// the far canyon walls stand.
	float rp[4] = { 150.0f * 140.0f, uniforms.cine[1] > 0.0f ? 1.0f : 0.0f,
	                (refl_div == 1 && !render_metal_ab_off_for("reflhalf")) ? 2.0f : 1.0f,
	                refl_tex ? render_metal_draw_distance() : 60000.0f };
	// rp2.y: atlas texels across one trace pixel per unit of distance -
	// about a tenth of a texel a unit on the 1995 surfaces, through a
	// pixel's angle (the projection's focal length) - for the hit's mip.
	float px_angle = 2.0f / (max(projection_mat_3d.m[5], 0.1f) * (float)scene_refl.height);
	float rp2[4] = { (float)scene_gbuffer.width / (float)scene_refl.width, 0.1f * px_angle, refl_tex ? 1.0f : 0.0f, 0.0f };
	[re setFragmentBytes:rp length:sizeof(rp) atIndex:15];
	[re setFragmentBytes:rp2 length:sizeof(rp2) atIndex:16];
	[re setFragmentBytes:&feed_list_prev length:sizeof(feed_list_prev) atIndex:23];
	return refl_tex;
}

void render_metal_depth_prepass_end(void) {
	if (!in_depth_prepass) {
		return;
	}
	render_metal_flush();
	in_depth_prepass = false;
	gbuffer_readable = true;
	[frame_enc endEncoding];
	frame_enc = nil;
	// THE VECTOR LOOK TRACES NOTHING (24 Oct; the author: "we need this mode to be
	// 120"): no instance structure, no sun shadow, AO, air or mirror, no
	// filter - vector_light reads none of them. The G-buffer stays readable
	// for the sprites' soft edges and the deck's skip (shadow2.w says the
	// prepass ran; the filtered buffer is never read under the look).
	if (vector_this_frame) {
		scene_pass_open(GPU_PASS_SCENE);
		uniforms.shadow2[3] = 1.0f;
		return;
	}

	// THE SHIPS WHERE THEY ARE DRAWN (2026-10-01). The instance structure
	// frame_prepare built holds the poses the LAST frame drew with, so every
	// ship's shadow - and its ambient occlusion - lay one frame behind its hull:
	// MEASURED with a harness tick of 1/20 s, an AI ship's occlusion printed on
	// the road several metres ahead of the ship being passed (the converged
	// reference, which stops time, had it under the hull), and at 60 Hz a ship
	// at 300 km/h has moved 1.4 m in a frame. ships_draw and scene_draw have
	// handed over THIS frame's poses by now - the prepass draws them - so it is
	// rebuilt here, before anything traces it. The CPU writes the instance
	// buffer the earlier build reads too, and the GPU runs neither until the
	// command buffer is committed, so both see these poses.
	tlas_rebuild();

	// Which headlamps each tile can see, from the G-buffer just written.
	if (point_lights.info[1] > 0.5f && spot_tiles_enabled && spot_tiles_tex && !(ab_feature_tiles && ab_off)) {
		id<MTLComputeCommandEncoder> ce = gpu_ts_compute(frame_cb, GPU_PASS_TILES);
		ce.label = @"spot tiles";
		[ce setComputePipelineState:pipeline_spot_tiles];
		[ce setTexture:scene_gbuffer atIndex:0];
		[ce setTexture:spot_tiles_tex atIndex:1];
		[ce setBytes:&point_lights length:sizeof(point_lights) atIndex:0];
		[ce dispatchThreadgroups:MTLSizeMake(spot_tiles_tex.width, spot_tiles_tex.height, 1)
		   threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[ce endEncoding];
		spot_tiles_ready = true;
	}

	// The trace, then the filter - at half the scene's size (B1) unless the
	// full chain is asked for; the filter's pixel radii follow the buffer.
	// ARCADE FULL keeps the shadow whole: at 540p half of it is 270 lines.
	shadow_half_now = (shadow_half || (cine_ladder() >= 2 && (visuals_tier >= 0 || render_scale_index != 4))) && !render_metal_ab_off_for("shadowhalf");
	id<MTLTexture> shadow_raw_t = shadow_half_now ? scene_shadow_h : scene_shadow;
	id<MTLTexture> shadow_flt_t = shadow_half_now ? scene_shadow_filtered_h : scene_shadow_filtered;
	float chain_p[4] = { shadow_half_now ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	MTLRenderPassDescriptor *tp = [MTLRenderPassDescriptor renderPassDescriptor];
	tp.colorAttachments[0].texture = shadow_raw_t;
	tp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	tp.colorAttachments[0].storeAction = MTLStoreActionStore;
	gpu_ts_render(tp, GPU_PASS_SHADOW);
	id<MTLRenderCommandEncoder> tr = [frame_cb renderCommandEncoderWithDescriptor:tp];
	tr.label = @"shadow trace";
	[tr setRenderPipelineState:pipeline_shadow_trace];
	[tr setFragmentTexture:scene_gbuffer atIndex:0];
	[tr setFragmentSamplerState:sampler_clamp atIndex:0];
	[tr setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
	[tr setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	[tr setFragmentAccelerationStructure:(tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
	for (id<MTLAccelerationStructure> as in (tlas_ready ? tlas_referenced : placeholder_referenced)) {
		[tr useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
	}
	// The cut-outs' alpha test: the world's uvs, its cut-out flags and the
	// atlas. A world with neither bound gets a single zero flag, which no
	// primitive id of the placeholder's one triangle can read past.
	static id<MTLBuffer> no_uv, no_cut;
	if (!no_cut) {
		float z[6] = {0};
		no_uv = [mtl_device newBufferWithBytes:z length:sizeof(z) options:MTLResourceStorageModeShared];
		no_cut = [mtl_device newBufferWithBytes:z length:1 options:MTLResourceStorageModeShared];
	}
	bool with_cut = tlas_ready && world_uv_buf && world_cut_buf && world_cut_buf.length == (NSUInteger)world_accel_tris;
	[tr setFragmentBuffer:(with_cut ? world_uv_buf : no_uv) offset:0 atIndex:4];
	[tr setFragmentBuffer:(with_cut ? world_cut_buf : no_cut) offset:0 atIndex:5];
	[tr setFragmentBytes:chain_p length:sizeof(chain_p) atIndex:6];
	[tr setFragmentTexture:atlas_texture atIndex:1];
	[tr drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[tr endEncoding];

	bool ao_on = ao_enabled && tlas_ready && !render_metal_ab_off_for("ao") && cine_ladder() < 3;
	bool air_night_skip = sun_is_moon() && !air_at_night && !render_metal_ab_off_for("airnight");
	// Not cut at ARCADE (the author, 9 Nov): without it the air in front of a hill is
	// lit by a sun the hill hides, and at a low sun Karbonis' canyon flooded
	// with glow, the trees lost in it.
	bool air_on = air_shadow_enabled && tlas_ready && !(ab_feature_air && ab_off) && uniforms.grade[1] > 0.0f && !air_night_skip;
	bool refl_on = cinematic_wanted && reflections_mode && remaster_this_frame && world_light && content_pack
	    && tlas_ready && gi_tri_albedo_ready && world_accel_verts && !render_metal_ab_off_for("reflect") && cine_ladder() < 3;

	// THE NEAR TRACES IN ONE PASS (A3): the AO, the air and the mirror share
	// one half-size pass with three attachments where their targets are one
	// size (the mirror at half, its default); each writes "nothing" when it
	// is off this frame. WIPEOUT_NEAR_MERGE=0 and WIPEOUT_AB=encoders are the
	// three separate passes below.
	bool merge_now = near_merge && !render_metal_ab_off_for("encoders") && refl_div == 2 && tlas_ready
	    && scene_refl.width == scene_ao_raw.width && scene_refl.height == scene_ao_raw.height
	    && (ao_on || air_on || refl_on);
	if (merge_now) {
		MTLRenderPassDescriptor *np = [MTLRenderPassDescriptor renderPassDescriptor];
		np.colorAttachments[0].texture = scene_ao_raw;
		np.colorAttachments[1].texture = scene_air_raw;
		np.colorAttachments[2].texture = scene_refl;
		for (int i = 0; i < 3; i++) {
			np.colorAttachments[i].loadAction = MTLLoadActionDontCare;
			np.colorAttachments[i].storeAction = MTLStoreActionStore;
		}
		gpu_ts_render(np, GPU_PASS_NEAR);
		id<MTLRenderCommandEncoder> ne = [frame_cb renderCommandEncoderWithDescriptor:np];
		ne.label = @"near traces";
		[ne setRenderPipelineState:pipeline_near_traces];
		bind_game_resources(ne);
		[ne setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[ne setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[ne setFragmentAccelerationStructure:scene_tlas atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in tlas_referenced) {
			[ne useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		[ne setFragmentTexture:scene_gbuffer atIndex:22];
		bool refl_tex = reflect_bind(ne);
		uint32_t skip_ships = (point_lights.cinfo[0] > 0.5f && point_lights.cinfo[1] > 0.0f && !ao_ships) ? 1u : 0u;
		float which[4] = { ao_on ? 1.0f : 0.0f, air_on ? 1.0f : 0.0f, refl_on ? 1.0f : 0.0f, (float)skip_ships };
		[ne setFragmentBytes:which length:sizeof(which) atIndex:24];
		[ne drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[ne endEncoding];
		if (ao_on) {
			uniforms.ao[0] = 1.0f;
		}
		if (air_on) {
			uniforms.air[0] = 1.0f;
		}
		if (refl_on) {
			refl_ready = true;
			uniforms.cine[0] = 1.0f;
			uniforms.cine[2] = 1.0f;
			uniforms.cine[3] = refl_tex ? 1.0f : 0.0f;
		}
	}

	// The ambient occlusion's trace, at half resolution, against the same world
	// and instances. The filter below reads it when uniforms.ao[0] says so.
	if (!merge_now && ao_on) {
		MTLRenderPassDescriptor *ap = [MTLRenderPassDescriptor renderPassDescriptor];
		ap.colorAttachments[0].texture = scene_ao_raw;
		ap.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		ap.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(ap, GPU_PASS_AO);
		id<MTLRenderCommandEncoder> ae = [frame_cb renderCommandEncoderWithDescriptor:ap];
		ae.label = @"ambient occlusion trace";
		[ae setRenderPipelineState:pipeline_ao_trace];
		[ae setFragmentTexture:scene_gbuffer atIndex:0];
		[ae setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[ae setFragmentAccelerationStructure:scene_tlas atBufferIndex:3];
		// Ships left to the contact shading while it is on (ao_trace_fs);
		// WIPEOUT_AO_SHIPS=1 counts them in the AO again, as before 18 Oct.
		uint32_t skip_ships = (point_lights.cinfo[0] > 0.5f && point_lights.cinfo[1] > 0.0f && !ao_ships) ? 1u : 0u;
		[ae setFragmentBytes:&skip_ships length:sizeof(skip_ships) atIndex:4];
		[ae setFragmentBytes:tlas_inst_info length:sizeof(tlas_inst_info) atIndex:21];
		for (id<MTLAccelerationStructure> as in tlas_referenced) {
			[ae useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		[ae drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[ae endEncoding];
		uniforms.ao[0] = 1.0f;
	}

	// The air's sun visibility along each view ray, at half resolution, for the
	// haze (air_trace_fs). The filter below brings it up when uniforms.air[0]
	// says so; WIPEOUT_AB=air switches it per block of frames.
	// Not under the moon (CINEMATIC_FPS.md A4, 24 Oct): the night's aerosol is
	// a quarter of the day's and the moon's shadowed share of it is invisible;
	// the trace cost 0.4 ms. WIPEOUT_AB=airnight gives it back per block.
	if (!merge_now && air_on) {
		MTLRenderPassDescriptor *sp = [MTLRenderPassDescriptor renderPassDescriptor];
		sp.colorAttachments[0].texture = scene_air_raw;
		sp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		sp.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(sp, GPU_PASS_AIR);
		id<MTLRenderCommandEncoder> se = [frame_cb renderCommandEncoderWithDescriptor:sp];
		se.label = @"air shadow trace";
		[se setRenderPipelineState:pipeline_air_trace];
		[se setFragmentTexture:scene_gbuffer atIndex:0];
		[se setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[se setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[se setFragmentAccelerationStructure:scene_tlas atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in tlas_referenced) {
			[se useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		[se drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[se endEncoding];
		uniforms.air[0] = 1.0f;
	}

	// THE REFLECTION TRACE (CINEMATIC 4): the wet road within 150 m and every
	// hull, against the world and the ship instances, bound as the game
	// shader is (the irradiance volume, the sky tables) plus the world's
	// per-triangle albedo and vertices.
	if (!merge_now && refl_on) {
		MTLRenderPassDescriptor *rpd = [MTLRenderPassDescriptor renderPassDescriptor];
		rpd.colorAttachments[0].texture = scene_refl;
		rpd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(rpd, GPU_PASS_REFLECT);
		id<MTLRenderCommandEncoder> re = [frame_cb renderCommandEncoderWithDescriptor:rpd];
		re.label = @"reflection trace";
		[re setRenderPipelineState:pipeline_reflect_trace];
		bind_game_resources(re);
		[re setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		bool refl_tex = reflect_bind(re);
		[re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[re endEncoding];
		refl_ready = true;
		uniforms.cine[0] = 1.0f;
		uniforms.cine[2] = 1.0f;
		uniforms.cine[3] = refl_tex ? 1.0f : 0.0f;
	}

	MTLRenderPassDescriptor *fp = [MTLRenderPassDescriptor renderPassDescriptor];
	fp.colorAttachments[0].texture = shadow_flt_t;
	fp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	fp.colorAttachments[0].storeAction = MTLStoreActionStore;
	gpu_ts_render(fp, GPU_PASS_FILTER);
	id<MTLRenderCommandEncoder> fl = [frame_cb renderCommandEncoderWithDescriptor:fp];
	fl.label = @"shadow filter";
	[fl setRenderPipelineState:pipeline_shadow_filter];
	[fl setFragmentTexture:shadow_raw_t atIndex:0];
	[fl setFragmentTexture:scene_gbuffer atIndex:1];
	[fl setFragmentTexture:scene_ao_raw atIndex:2];
	[fl setFragmentTexture:scene_air_raw atIndex:3];
	[fl setFragmentSamplerState:sampler_clamp atIndex:0];
	// The filter's copy of the uniforms is taken HERE, after the AO and air
	// passes have set the flags it reads (u.ao.x, u.air.x): a copy taken at
	// the trace switched the occlusion off in every frame (the first build).
	// At half the scene its pixel radii are halved and its pixels-per-unit
	// follow the buffer's height.
	__typeof__(uniforms) chain_u = uniforms;
	if (shadow_half_now) {
		chain_u.shadow2[0] = uniforms.shadow2[0] * 0.5f;
		chain_u.shadow2[1] = uniforms.shadow2[1] * ((float)shadow_raw_t.height / (float)scene_size.y);
	}
	[fl setFragmentBytes:&chain_u length:sizeof(chain_u) atIndex:1];
	[fl setFragmentBytes:chain_p length:sizeof(chain_p) atIndex:4];
	[fl setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	{
		float soft[4] = { 0.0f, 0.75f, 1.0f, 0.0f };
		if (cinematic_wanted && remaster_this_frame && world_light && content_pack && soft_shadow_k > 0.0f
			&& !render_metal_ab_off_for("softshadow")) {
			// The light's elevation: atmosphere.sun_direction is in the
			// atmosphere's frame, y up (the moon's too, at night).
			float el = asinf(clamp(atmosphere.sun_direction[1], -1.0f, 1.0f)) * (180.0f / 3.14159265f);
			float t = clamp(el / 35.0f, 0.0f, 1.0f);
			t = t * t * (3.0f - 2.0f * t);
			float widen = soft_shadow_low + (soft_shadow_high - soft_shadow_low) * t;
			soft[0] = 1.0f;
			soft[1] = soft_shadow_min_px;
			soft[2] = 1.0f + (widen - 1.0f) * soft_shadow_k;
			soft[3] = soft_shadow_max_px;
			if (shadow_half_now) {
				// Pixels of the filter's buffer, which is half the scene.
				soft[1] *= 0.5f;
				soft[3] *= 0.5f;
			}
		}
		[fl setFragmentBytes:soft length:sizeof(soft) atIndex:3];
	}
	[fl drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[fl endEncoding];

	// B1: the half-size result brought up to the scene's size with the
	// G-buffer's distances (shadow_up_fs), into the buffer the shading reads.
	if (shadow_half_now) {
		MTLRenderPassDescriptor *up = [MTLRenderPassDescriptor renderPassDescriptor];
		up.colorAttachments[0].texture = scene_shadow_filtered;
		up.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		up.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(up, GPU_PASS_SHADOW_UP);
		id<MTLRenderCommandEncoder> ue = [frame_cb renderCommandEncoderWithDescriptor:up];
		ue.label = @"shadow up";
		[ue setRenderPipelineState:pipeline_shadow_up];
		[ue setCullMode:MTLCullModeNone];
		[ue setFragmentTexture:scene_shadow_filtered_h atIndex:0];
		[ue setFragmentTexture:scene_gbuffer atIndex:1];
		[ue setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[ue setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[ue setFragmentAccelerationStructure:(tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in (tlas_ready ? tlas_referenced : placeholder_referenced)) {
			[ue useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		float edge[4] = { shadow_up_edge, 0.0f, 0.0f, 0.0f };
		[ue setFragmentBytes:edge length:sizeof(edge) atIndex:4];
		[ue drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[ue endEncoding];
	}

	// And back to the scene, on a freshly cleared target. The prepass left the
	// depth buffer filled with exactly the same values this pass will compute -
	// the same vertex shader on the same inputs - but it is cleared again
	// rather than loaded, because relying on two passes agreeing bit for bit is
	// a trap worth avoiding for the sake of one clear.
	scene_pass_open(GPU_PASS_SCENE);
	// The shading reads the filtered buffer now instead of tracing.
	uniforms.shadow2[3] = 1.0f;
}

// ---------------------------------------------------------------------------
// materials

static int material_arrays_size = 0;

static void material_arrays_alloc(int size) {
	if (material_arrays_size == size) {
		return;
	}
	MTLPixelFormat fmts[3] = { MTLPixelFormatRGBA8Unorm_sRGB, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm };
	__strong id<MTLTexture> *outs[3] = { &material_albedo, &material_normal, &material_arm };
	const char *labels[3] = { "material albedo", "material normal", "material arm" };
	for (int i = 0; i < 3; i++) {
		MTLTextureDescriptor *td = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:fmts[i] width:size height:size mipmapped:YES];
		td.textureType = MTLTextureType2DArray;
		td.arrayLength = MATERIALS_MAX;
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModeShared;
		*outs[i] = [mtl_device newTextureWithDescriptor:td];
		(*outs[i]).label = [NSString stringWithUTF8String:labels[i]];
	}
	material_arrays_size = size;
}

// THE CUT-OUT BIT. A texture with holes - over 1% of its texels under half
// coverage, a lattice girder, a fence - has its atlas cells marked in the map,
// and only there does the photoreal shading alpha-test (game_shade); every
// other surface is drawn solid. MEASURED why it cannot be alpha everywhere:
// the Arridos road's own texture has no texel under half coverage, yet 200 m
// away it sampled at alpha 0.92, because a high mip of the atlas is a few
// texels across and its neighbours' transparency bleeds in over the 16-pixel
// border - blended, the sky showed through; tested, the far edges of opaque
// rock faces broke into holes. Bit 64, clear of the material slots (1-127) and
// the lamps (128 and up). Written wherever the map is uploaded, from every
// texture's own measurement (texture_measure).
#define MATERIAL_MAP_CUTOUT 64
static void material_map_upload(void) {
	static uint8_t rg[MATERIAL_MAP_SIZE * MATERIAL_MAP_ROWS * 2];
	for (int i = 0; i < MATERIAL_MAP_SIZE * MATERIAL_MAP_ROWS; i++) {
		rg[i * 2] = material_map_cpu[i];
		rg[i * 2 + 1] = material_map_base_cpu[i];
	}
	[material_map replaceRegion:MTLRegionMake2D(0, 0, MATERIAL_MAP_SIZE, MATERIAL_MAP_ROWS)
	                mipmapLevel:0 withBytes:rg bytesPerRow:MATERIAL_MAP_SIZE * 2];
}

static void material_map_mark_cutouts(void) {
	for (int i = 0; i < textures_len; i++) {
		if (texture_stats[i].holes <= 0.01f) {
			continue;
		}
		render_texture_t *t = &textures[i];
		int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
		int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
		int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
		int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
		for (int y = y0; y < y1; y++) {
			for (int x = x0; x < x1; x++) {
				material_map_cpu[y * MATERIAL_MAP_SIZE + x] |= MATERIAL_MAP_CUTOUT;
			}
		}
	}
}

void render_metal_materials_clear(void) {
	materials_len = 0;
	materials_bound = false;
	gi_albedo_measured = false;
	memset(texture_material, 0, sizeof(texture_material));
	memset(texture_lamp, 0, sizeof(texture_lamp));
	lamps_len = 0;
	lamp_wall_material = 0;
	lamp_floor_material = 0;
	gi_tri_albedo_dirty = true;
	memset(material_map_cpu, 0, sizeof(material_map_cpu));
	memset(material_map_base_cpu, 0, sizeof(material_map_base_cpu));
	memset((float *)material_params.contents + 18 * 4, 0, sizeof(float) * 4);
	material_map_mark_cutouts();
	// Committed even when empty, so a circuit with no pack does not inherit
	// the last one's map.
	material_map_upload();
}

int render_metal_materials_add(const char *name, bool is_road, float units_per_repeat) {
	if (materials_len >= MATERIALS_MAX) {
		return -1;
	}
	int slot = materials_len;
	material_arrays_alloc(MATERIAL_SIZE);
	const char *maps[3] = { "diff", "nor_gl", "arm" };
	id<MTLTexture> arrays[3] = { material_albedo, material_normal, material_arm };
	double t0 = platform_now();
	float mean[3] = {0, 0, 0};
	for (int i = 0; i < 3; i++) {
		char path[512];
		snprintf(path, sizeof(path), "content/materials/%s/%s_%s_4k.jpg", name, name, maps[i]);
		if (!render_metal_content_load_layer(arrays[i], slot, path, MATERIAL_SIZE, i == 0 ? mean : NULL)) {
			return -1;
		}
	}
	// The first SURFACE material's mean albedo is what the irradiance volume
	// bounces light off. Measured from the picture, not guessed: a canyon's
	// bounce is the colour of its rock.
	if (!is_road && !gi_albedo_measured) {
		gi_albedo = vec3(mean[0], mean[1], mean[2]);
		gi_albedo_measured = true;
		gi_dirty = true;
		printf("content: bounce albedo from %s: %.3f %.3f %.3f\n", name, mean[0], mean[1], mean[2]);
	}
	// Every material's mean, for the per-triangle bounce albedo.
	material_mean[slot][0] = mean[0];
	material_mean[slot][1] = mean[1];
	material_mean[slot][2] = mean[2];
	material_road[slot] = is_road;
	gi_tri_albedo_dirty = true;
	float *p = (float *)material_params.contents + material_row(slot) * 4;
	p[0] = units_per_repeat;
	p[1] = is_road ? 1.0f : 0.0f;
	p[2] = material_macro;
	material_macro_of[slot] = material_macro;
	p[3] = 0.2126f * mean[0] + 0.7152f * mean[1] + 0.0722f * mean[2];
	float *hex = (float *)material_params.contents + 8 * 4;
	hex[0] = (float)material_hex;
	hex[1] = material_hex_skip;
	hex[2] = material_far_scale;
	hex[3] = material_far_amount;
	materials_len++;
	printf("content: material %d %s, %d units per repeat, loaded in %.0f ms\n",
		slot, name, (int)units_per_repeat, (platform_now() - t0) * 1000.0);
	return slot;
}

void render_metal_set_texture_material(uint16_t texture_index, int material) {
	if (texture_index >= textures_len || material <= 0 || material > materials_len) {
		return;
	}
	texture_material[texture_index] = (uint8_t)material;
	gi_tri_albedo_dirty = true;
	bool is_road = ((float *)material_params.contents)[material_row(material - 1) * 4 + 1] > 0.5f;
	// The texture's rectangle in the atlas, including its border - the border
	// is copies of its own edges, so it belongs to the same material - written
	// into the map at MATERIAL_MAP_CELL granularity.
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			material_map_cpu[y * MATERIAL_MAP_SIZE + x] = (uint8_t)material;
			material_map_base_cpu[y * MATERIAL_MAP_SIZE + x] = is_road
				? (uint8_t)clamp(texture_stats[texture_index].paint_from * 255.0f + 0.5f, 1.0f, 255.0f) : 0;
		}
	}
}

void render_metal_set_texture_hull(uint16_t texture_index, int hull_class) {
	// Class 4 is WATER (a pack's water_texture; WIPEOUT_WATER=0 leaves it the
	// 1995 texture), 5 CARVED (a pack's finishes), 6 the CROWD - which keeps
	// whatever material the pack bound to it and is found by its RECTANGLE
	// (material_params row 18), not the map.
	if (texture_index >= textures_len || hull_class < 1 || hull_class > 7) {
		return;
	}
	if (hull_class == 6) {
		float *p = (float *)material_params.contents + 18 * 4;
		p[0] = textures[texture_index].offset.x;
		p[1] = textures[texture_index].offset.y;
		p[2] = textures[texture_index].size.x;
		p[3] = textures[texture_index].size.y;
		return;
	}
	if (hull_class == 4 && getenv("WIPEOUT_WATER") && atoi(getenv("WIPEOUT_WATER")) == 0) {
		return;
	}
	texture_hull_class[texture_index] = 1;
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			uint8_t *v = &material_map_cpu[y * MATERIAL_MAP_SIZE + x];
			*v = (uint8_t)((*v & MATERIAL_MAP_CUTOUT) | (HULL_MAP_BASE + hull_class - 1));
		}
	}
}

// The wall's slot in the lamp's row, with a quarter added when it is painted:
// the shader rounds for the slot and reads the fraction for the flag.
static float lamp_wall_param(void) {
	return lamp_surfaces_enabled ? (float)lamp_wall_material + (lamp_wall_painted ? 0.25f : 0.0f) : 0.0f;
}

void render_metal_set_road_tile_keep(float keep) {
	if (getenv("WIPEOUT_ROAD_KEEP")) {
		keep = (float)atof(getenv("WIPEOUT_ROAD_KEEP"));
	}
	((float *)material_params.contents)[91 * 4 + 1] = keep;
}

void render_metal_set_lamp_surfaces(int wall_material, int floor_material, bool wall_painted) {
	lamp_wall_painted = wall_painted && !(getenv("WIPEOUT_LAMP_PAINTED") && atoi(getenv("WIPEOUT_LAMP_PAINTED")) == 0);
	lamp_wall_material = (wall_material > 0 && wall_material <= materials_len) ? wall_material : 0;
	lamp_floor_material = (floor_material > 0 && floor_material <= materials_len) ? floor_material : 0;
	for (int i = 0; i < lamps_len; i++) {
		float *p = (float *)material_params.contents + (4 + i) * 4;
		p[1] = lamp_wall_param();
		p[2] = lamp_surfaces_enabled ? (float)lamp_floor_material : 0.0f;
	}
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
}

static void render_metal_texture_emission_mode(uint16_t texture_index, float strength, uint8_t mode);

void render_metal_set_texture_emission_night(uint16_t texture_index, float strength) {
	render_metal_texture_emission_mode(texture_index, strength, 2);
}

void render_metal_set_texture_emission(uint16_t texture_index, float strength, bool by_day) {
	render_metal_texture_emission_mode(texture_index, strength, by_day ? 1 : 0);
}

static void render_metal_texture_emission_mode(uint16_t texture_index, float strength, uint8_t by_day) {
	// Zero is allowed: a lamp SURFACE that emits nothing - a wall painted with
	// a lamp's light rather than with a lamp (content.c) - which still wants
	// the wall and floor materials the lamps are laid on.
	if (texture_index >= textures_len || strength < 0.0f) {
		return;
	}
	// One slot per distinct strength, so a pack can light several textures
	// the same without spending a slot on each.
	int slot = -1;
	for (int i = 0; i < lamps_len; i++) {
		if (lamp_strength[i] == strength && lamp_by_day[i] == by_day) {
			slot = i;
		}
	}
	if (slot < 0) {
		if (lamps_len >= LAMPS_MAX) {
			printf("render_metal: more than %d lamp strengths, texture %d stays unlit\n", LAMPS_MAX, texture_index);
			return;
		}
		slot = lamps_len++;
		lamp_strength[slot] = strength;
		lamp_by_day[slot] = by_day;
		float *p = (float *)material_params.contents + (4 + slot) * 4;
		p[0] = strength * lamp_scale;
		p[1] = lamp_wall_param();
		p[2] = lamp_surfaces_enabled ? (float)lamp_floor_material : 0.0f;
		p[3] = lamp_visible;
	}
	texture_lamp[texture_index] = (uint8_t)(slot + 1);
	// The same rectangle rule as a material binding.
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			material_map_base_cpu[y * MATERIAL_MAP_SIZE + x] = 0;
			material_map_cpu[y * MATERIAL_MAP_SIZE + x] = (uint8_t)(128 + slot);
		}
	}
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
}

void render_metal_materials_commit(void) {
	// A binding writes its cells whole, so the cut-outs go back on top.
	material_map_mark_cutouts();
	material_map_upload();
	if (materials_len == 0) {
		return;
	}
	// Mipmaps for every array in one go. Between frames, so a blit encoder on
	// its own command buffer is fine, and waited on because the next frame
	// samples them.
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit generateMipmapsForTexture:material_albedo];
	[blit generateMipmapsForTexture:material_normal];
	[blit generateMipmapsForTexture:material_arm];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	materials_bound = true;
	gi_tri_albedo_dirty = true;
}

bool render_metal_sun_shadow(void) {
	return sun_shadow && device_supports_rt && world_accel != nil;
}

// THE PROBE CHECK (harness only, WIPEOUT_GI_PROBE_CHECK=spp): every probe a
// surface near the road could read - the coarse volume within two cells of
// each flight point, and each tunnel box's fine probes within four - gathered
// again from its own position to `spp` samples (gi_probe_check) and compared
// with what the bake stored there, as the irradiance on the six axis normals.
// Grouped by grid and by whether the bake kept the probe or the dilation
// filled it, because either could be where the excess comes from.
typedef struct { double *r; int n, cap; } ratio_list_t;
static void ratio_push(ratio_list_t *l, double v) {
	if (l->n == l->cap) {
		l->cap = l->cap ? l->cap * 2 : 4096;
		l->r = realloc(l->r, sizeof(double) * l->cap);
	}
	l->r[l->n++] = v;
}
static int ratio_cmp(const void *a, const void *b) {
	double x = *(const double *)a, y = *(const double *)b;
	return x < y ? -1 : x > y;
}
static void ratio_print(const char *name, ratio_list_t *l, int probes) {
	if (l->n == 0) {
		printf("gi check: %-26s %6d probes, nothing lit enough to compare\n", name, probes);
		return;
	}
	qsort(l->r, l->n, sizeof(double), ratio_cmp);
	double lg = 0;
	int over = 0, under = 0;
	for (int i = 0; i < l->n; i++) {
		lg += log(l->r[i]);
		over += l->r[i] > 1.5;
		under += l->r[i] < 1.0 / 1.5;
	}
	printf("gi check: %-26s %6d probes, %7d normals: stored/converged geo mean %.3f, median %.3f, p10 %.3f, p90 %.3f, over 1.5x %4.1f%%, under 1/1.5 %4.1f%%\n",
		name, probes, l->n, exp(lg / l->n), l->r[l->n / 2], l->r[l->n / 10], l->r[l->n * 9 / 10],
		100.0 * over / l->n, 100.0 * under / l->n);
}

void render_metal_gi_probe_check(const vec3_t *points, int count, int spp) {
	// How far round each point to take probes, in cells of each grid
	// (WIPEOUT_GI_PROBE_CHECK_REACH=coarse,fine - 2,4 by default).
	int reach_c = 2, reach_f = 4;
	if (getenv("WIPEOUT_GI_PROBE_CHECK_REACH")) {
		sscanf(getenv("WIPEOUT_GI_PROBE_CHECK_REACH"), "%d,%d", &reach_c, &reach_f);
	}
	if (!device_supports_rt || !world_accel || !gi_ready) {
		printf("gi check: nothing baked to check\n");
		return;
	}
	// The probe list, each probe once.
	int cn = gi_dims.x * gi_dims.y * gi_dims.z;
	int nb = gi_detail_ready ? (int)gi_boxes.info[0] : 0;
	int fn = nb ? gi_datlas[0] * gi_datlas[1] * gi_datlas[2] : 0;
	uint8_t *seen = calloc((size_t)cn + fn, 1);
	int cap = 1 << 18, n = 0;
	uint32_t *list = malloc(sizeof(uint32_t) * 4 * cap);
	int *owner = malloc(sizeof(int) * cap);
	int n_coarse = 0;
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < count && n < cap; i++) {
			vec3_t p = points[i];
			if (pass == 0) {
				int cx = (int)floorf((p.x - gi_origin.x) / gi_cell);
				int cy = (int)floorf((p.y - gi_origin.y) / gi_cell);
				int cz = (int)floorf((p.z - gi_origin.z) / gi_cell);
				for (int z = cz - reach_c; z <= cz + reach_c; z++) for (int y = cy - reach_c; y <= cy + reach_c; y++) for (int x = cx - reach_c; x <= cx + reach_c; x++) {
					if (x < 0 || y < 0 || z < 0 || x >= gi_dims.x || y >= gi_dims.y || z >= gi_dims.z || n >= cap) { continue; }
					size_t k = ((size_t)z * gi_dims.y + y) * gi_dims.x + x;
					if (seen[k]) { continue; }
					seen[k] = 1;
					owner[n] = i;
					uint32_t *e = list + 4 * n++;
					e[0] = x; e[1] = y; e[2] = z; e[3] = 0;
				}
			}
			else {
				for (int b = 0; b < nb; b++) {
					float cell = gi_boxes.origin[b][3];
					int bx = (int)floorf((p.x - gi_boxes.origin[b][0]) / cell);
					int by = (int)floorf((p.y - gi_boxes.origin[b][1]) / cell);
					int bz = (int)floorf((p.z - gi_boxes.origin[b][2]) / cell);
					int dx = (int)gi_boxes.dims[b][0], dy = (int)gi_boxes.dims[b][1], dz = (int)gi_boxes.dims[b][2];
					if (bx < 0 || by < 0 || bz < 0 || bx >= dx || by >= dy || bz >= dz) { continue; }
					int zo = (int)gi_boxes.dims[b][3];
					for (int z = bz - reach_f; z <= bz + reach_f; z++) for (int y = by - reach_f; y <= by + reach_f; y++) for (int x = bx - reach_f; x <= bx + reach_f; x++) {
						if (x < 0 || y < 0 || z < 0 || x >= dx || y >= dy || z >= dz || n >= cap) { continue; }
						size_t k = (size_t)cn + ((size_t)(z + zo) * gi_datlas[1] + y) * gi_datlas[0] + x;
						if (seen[k]) { continue; }
						seen[k] = 1;
						owner[n] = i;
						uint32_t *e = list + 4 * n++;
						e[0] = x; e[1] = y; e[2] = z; e[3] = 1 + b;
					}
				}
			}
		}
		if (pass == 0) {
			n_coarse = n;
		}
	}
	free(seen);

	id<MTLBuffer> probes = [mtl_device newBufferWithBytes:list length:sizeof(uint32_t) * 4 * max(n, 1) options:MTLResourceStorageModeShared];
	id<MTLBuffer> acc = [mtl_device newBufferWithLength:sizeof(float) * 4 * 10 * max(n, 1) options:MTLResourceStorageModeShared];
	free(list);
	metal_gi_params_t gp = {
		{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
		{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
		{ gi_albedo.x * gi_albedo_scale, gi_albedo.y * gi_albedo_scale, gi_albedo.z * gi_albedo_scale,
		  (gi_tri_albedo_ready ? 1.0f : 0.0f) },
		{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
	};
	uint32_t un = (uint32_t)n;
	int per = 32;
	int passes = max(1, (spp + per - 1) / per);
	double t0 = platform_now();
	for (int pass = 0; pass < passes; pass++) {
		@autoreleasepool {
			id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
			id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
			enc.label = @"gi probe check";
			[enc setComputePipelineState:pipeline_gi_probe_check];
			[enc setAccelerationStructure:world_accel atBufferIndex:0];
			[enc setBuffer:world_accel_verts offset:0 atIndex:1];
			[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
			[enc setBytes:&gp length:sizeof(gp) atIndex:3];
			[enc setBuffer:(gi_tri_albedo_ready ? gi_tri_albedo : gi_tri_albedo_placeholder) offset:0 atIndex:4];
			[enc setBuffer:probes offset:0 atIndex:5];
			[enc setBuffer:acc offset:0 atIndex:6];
			float pc[4] = { (float)pass, (float)per, 4.0f, atmosphere.sun_direction[3] * penumbra_scale };
			[enc setBytes:pc length:sizeof(pc) atIndex:7];
			[enc setBytes:&un length:sizeof(un) atIndex:8];
			[enc setBytes:&gi_boxes length:sizeof(gi_boxes) atIndex:9];
			[enc setBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:10];
			[enc setBuffer:(nb ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:11];
			float cdims[4] = { (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f };
			[enc setBytes:cdims length:sizeof(cdims) atIndex:12];
			[enc setTexture:sky_view_lut atIndex:0];
			[enc setTexture:sky_transmittance_lut atIndex:1];
			for (int i = 0; i < 4; i++) {
				[enc setTexture:gi_vol[i] atIndex:3 + i];
				[enc setTexture:(nb ? gi_dvol[i] : gi_placeholder) atIndex:8 + i];
			}
			[enc setTexture:gi_raw[0] atIndex:7];
			[enc setTexture:(nb ? gi_draw[0] : gi_placeholder) atIndex:12];
			[enc setSamplerState:sampler_lut atIndex:0];
			[enc dispatchThreads:MTLSizeMake(max(n, 1), 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
			[enc endEncoding];
			[cb commit];
			[cb waitUntilCompleted];
		}
	}
	printf("gi check: %d coarse and %d fine probes near the road, %d samples each, in %.1f s\n",
		n_coarse, n - n_coarse, passes * per, platform_now() - t0);

	// Irradiance on the six axis normals, in the atmosphere frame the
	// coefficients live in - exactly gi_irradiance's evaluation.
	const float *v = (const float *)acc.contents;
	float kk = 4.0f * (float)M_PI / (float)(passes * per);
	const float axes[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
	ratio_list_t lists[4] = {{0}}, up[4] = {{0}};
	int counts[4] = { 0 };
	double e_sum = 0;
	int e_n = 0;
	// And by STRETCH OF ROAD: every probe belongs to the flight point that
	// first claimed it, so a region the fixed directions over- or
	// under-count shows as a run of sections, which a pooled mean hides.
	int stretch = 10;
	int nst = (count + stretch - 1) / stretch;
	double *st_lg = calloc(nst * 2, sizeof(double));
	int *st_n = calloc(nst * 2, sizeof(int));
	for (int i = 0; i < n; i++) {
		const float *q = v + (size_t)i * 40;
		bool fine = i >= n_coarse;
		bool kept = q[32] > 0.5f;
		int grp = (fine ? 2 : 0) + (kept ? 0 : 1);
		counts[grp]++;
		for (int a = 0; a < 6; a++) {
			float el[2];
			for (int w = 0; w < 2; w++) {
				// w 0: the converged sums; w 1: the stored coefficients.
				const float *c0 = q + (w ? 16 : 0), *c1 = q + (w ? 20 : 4), *c2 = q + (w ? 24 : 8), *c3 = q + (w ? 28 : 12);
				float sc0 = w ? 1.0f : kk * 0.28209479f, sc1 = w ? 1.0f : kk * 0.48860251f;
				float rgb[3];
				for (int ch = 0; ch < 3; ch++) {
					float e = (float)M_PI * 0.28209479f * c0[ch] * sc0
					        + 2.0943951f * 0.48860251f * sc1 * (axes[a][1] * c1[ch] + axes[a][2] * c2[ch] + axes[a][0] * c3[ch]);
					rgb[ch] = max(e, 0.0f);
				}
				el[w] = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
			}
			if (el[0] > 1e-4f && el[1] > 1e-6f) {
				ratio_push(&lists[grp], el[1] / el[0]);
				if (kept) {
					int si = (owner[i] / stretch) * 2 + (fine ? 1 : 0);
					st_lg[si] += log(el[1] / el[0]);
					st_n[si]++;
				}
				if (a == 2) {
					ratio_push(&up[grp], el[1] / el[0]);
				}
			}
			e_sum += el[0];
			e_n++;
		}
	}
	// And the kept probes by how close they sit to a surface.
	{
		const float edges[4] = { 0.0f, 0.5f, 1.0f, 2.5f };
		for (int fine = 0; fine < 2; fine++) {
			for (int band = 0; band < 3; band++) {
				ratio_list_t l = {0};
				int np = 0;
				for (int i = fine ? n_coarse : 0; i < (fine ? n : n_coarse); i++) {
					const float *q = v + (size_t)i * 40;
					if (q[32] <= 0.5f || q[33] < edges[band] || q[33] >= edges[band + 1] + (band == 2 ? 1.0f : 0.0f)) {
						continue;
					}
					np++;
					for (int a = 0; a < 6; a++) {
						float el[2];
						for (int w = 0; w < 2; w++) {
							const float *c0 = q + (w ? 16 : 0), *c1 = q + (w ? 20 : 4), *c2 = q + (w ? 24 : 8), *c3 = q + (w ? 28 : 12);
							float sc0 = w ? 1.0f : kk * 0.28209479f, sc1 = w ? 1.0f : kk * 0.48860251f;
							float rgb[3];
							for (int ch = 0; ch < 3; ch++) {
								rgb[ch] = max((float)M_PI * 0.28209479f * c0[ch] * sc0
								        + 2.0943951f * 0.48860251f * sc1 * (axes[a][1] * c1[ch] + axes[a][2] * c2[ch] + axes[a][0] * c3[ch]), 0.0f);
							}
							el[w] = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
						}
						if (el[0] > 1e-4f && el[1] > 1e-6f) {
							ratio_push(&l, el[1] / el[0]);
						}
					}
				}
				char nm[64];
				snprintf(nm, sizeof(nm), "%s, clearance %.1f-%.1f cells", fine ? "fine" : "coarse", edges[band], edges[band + 1]);
				ratio_print(nm, &l, np);
				free(l.r);
			}
		}
	}
	// And by AXIS: a wall reads its probes on one normal, and a bias on that
	// axis alone would vanish into a six-axis pool.
	{
		const char *an[6] = { "+x", "-x", "+y (up)", "-y (down)", "+z", "-z" };
		for (int fine = 0; fine < 2; fine++) {
			for (int a = 0; a < 6; a++) {
				ratio_list_t l = {0};
				for (int i = fine ? n_coarse : 0; i < (fine ? n : n_coarse); i++) {
					const float *q = v + (size_t)i * 40;
					if (q[32] <= 0.5f) {
						continue;
					}
					float el[2];
					for (int w = 0; w < 2; w++) {
						const float *c0 = q + (w ? 16 : 0), *c1 = q + (w ? 20 : 4), *c2 = q + (w ? 24 : 8), *c3 = q + (w ? 28 : 12);
						float sc0 = w ? 1.0f : kk * 0.28209479f, sc1 = w ? 1.0f : kk * 0.48860251f;
						float rgb[3];
						for (int ch = 0; ch < 3; ch++) {
							rgb[ch] = max((float)M_PI * 0.28209479f * c0[ch] * sc0
							        + 2.0943951f * 0.48860251f * sc1 * (axes[a][1] * c1[ch] + axes[a][2] * c2[ch] + axes[a][0] * c3[ch]), 0.0f);
						}
						el[w] = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
					}
					if (el[0] > 1e-4f && el[1] > 1e-6f) {
						ratio_push(&l, el[1] / el[0]);
					}
				}
				char nm[64];
				snprintf(nm, sizeof(nm), "%s, facing %s", fine ? "fine" : "coarse", an[a]);
				ratio_print(nm, &l, 0);
				free(l.r);
			}
		}
	}
	const char *names[4] = { "coarse, kept by the bake", "coarse, filled by dilation", "fine, kept by the bake", "fine, filled by dilation" };
	for (int gidx = 0; gidx < 4; gidx++) {
		ratio_print(names[gidx], &lists[gidx], counts[gidx]);
		char nm[64];
		snprintf(nm, sizeof(nm), "  facing up only");
		ratio_print(nm, &up[gidx], counts[gidx]);
		free(lists[gidx].r);
		free(up[gidx].r);
	}
	printf("gi check: mean converged irradiance %.4f\n", e_n ? e_sum / e_n : 0.0);
	printf("gi check: kept probes by stretch of %d sections, stored/converged geo mean (coarse | fine):\n", stretch);
	for (int i = 0; i < nst; i++) {
		printf("gi check:   sections %4d-%4d  %5.3f", i * stretch, min((i + 1) * stretch, count) - 1,
			st_n[i * 2] ? exp(st_lg[i * 2] / st_n[i * 2]) : 0.0);
		if (st_n[i * 2 + 1]) {
			printf(" | %5.3f", exp(st_lg[i * 2 + 1] / st_n[i * 2 + 1]));
		}
		printf("\n");
	}
	free(st_lg);
	free(st_n);
	free(owner);
}

void render_metal_set_reference(bool on) {
	if (on && (!device_supports_rt || !world_accel)) {
		printf("metal: no ray tracing or no world, so no converged reference\n");
		return;
	}
	ref_active = on;
	ref_frames = 0;
	ref_warned = false;
	if (on && (!ref_sum || ref_sum.width != hdr_full.width || ref_sum.height != hdr_full.height)) {
		MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
			width:hdr_full.width height:hdr_full.height mipmapped:NO];
		td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
		td.storageMode = MTLStorageModePrivate;
		ref_sum = [mtl_device newTextureWithDescriptor:td];
		ref_sum.label = @"reference sum";
	}
}

// Samples a pixel accumulated so far, -1 when no reference is running.
int render_metal_reference_samples(void) {
	return ref_active ? ref_frames * ref_paths : -1;
}

bool render_metal_ab_off_for(const char *feature) {
	return ab_frames > 0 && ab_off && ab_feature_name && strcmp(ab_feature_name, feature) == 0;
}

float render_metal_draw_distance(void) {
	return (render_metal_photoreal() && photoreal_far > RENDER_FADEOUT_FAR) ? photoreal_far : RENDER_FADEOUT_FAR;
}

// AN INDOOR CIRCUIT (render.h); the flag sits with the exposure's state.
void render_metal_set_live_screens(const int16_t *t, int count) {
	live_screens_len = 0;
	for (int i = 0; i < count && i < LIVE_SCREENS_MAX; i++) {
		live_screens[live_screens_len++] = t[i];
	}
}

void render_metal_set_indoor(bool on) {
	indoor = on;
}

bool render_metal_indoor(void) {
	return indoor && render_metal_photoreal();
}

bool render_metal_photoreal(void) {
	// world_light is in here on purpose. The atmosphere IS the light source -
	// the sun's colour and the sky's irradiance are read out of its own tables -
	// so "no photoreal light" and "no analytic sky" are one switch, not two.
	// That is also what makes the linear round trip testable: with
	// WIPEOUT_WORLD_LIGHT=0 the content is 1995's again, including the sky dome,
	// and REMASTER can be held against CLASSIC on the same pixels to prove the
	// space is still an identity before any light is blamed for a difference.
	return remaster_wanted && content_pack && world_light;
}

// A number set by hand is a manual exposure, so it switches the meter off -
// the same as WIPEOUT_EV100 does at boot.
void render_metal_set_exposure_ev100(float ev100) {
	exposure_ev100 = ev100;
	exposure_auto = false;
}

// The explosion's draw state (particle.c): an unlit draw's emissive strength,
// lit smoke, and the soft-edge distance. All zero is the 1995 look.
void render_metal_set_effect(float emissive, float lit, float soft) {
	// THE FIRE IS PARTLY EXPOSURE-RELATIVE. In the sun's units it is right at
	// noon, but the meter opens about three stops for the evening, the same
	// fire shows eight times brighter, and the tonemap bleaches bright orange
	// to peach - measured on the evening captures. So 0.7 of the exposure's
	// move from its noon pivot is taken back out: a dusk explosion still reads
	// a little brighter than a noon one, as it should, without going white.
	// The light pulse is left physical - lighting a dark place is its job.
	emissive *= powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV));
	// 2 is a lit 1995 sprite (object.c); WIPEOUT_LIT_SPRITES=0 draws them at
	// their painted level again, for an A/B.
	if (lit > 1.5f && lit < 2.5f && !lit_sprites) {
		lit = 0.0f;
	}
	if (emissive == uniforms.effect[0] && lit == uniforms.effect[1] && soft == uniforms.effect[2]) {
		return;
	}
	render_metal_flush();
	uniforms.effect[0] = emissive;
	uniforms.effect[1] = lit;
	uniforms.effect[2] = soft;
}

void render_metal_set_visuals(int tier) {
	visuals_tier = clamp(tier, 0, 3);
	if (mtl_device && backbuffer_texture) {
		render_metal_set_resolution(render_res);
	}
}

void render_metal_set_render_scale(int index) {
	visuals_tier = -1;
	// BALANCED 5/8, QUALITY 2/3 (720p at 1080p: 3/4 until 19 Oct, which held
	// only 33-47 fps in CINEMATIC on the Air), PERFORMANCE 1/2.
	// ARCADE (24 Oct): half the scene, and the ladder's cuts (cine_ladder).
	// ARCADE FULL (9 Nov): the scene at the output's own size, for a low
	// resolution played for frame rate - ARCADE's cuts with nothing upscaled,
	// except by DYNAMIC RES on the frames that need it.
	static const float fracs[5] = { 5.0f / 8.0f, 2.0f / 3.0f, 1.0f / 2.0f, 1.0f / 2.0f, 1.0f };
	float f = fracs[clamp(index, 0, 4)];
	// The run's own scale: the renderscale A/B puts it back after each switch.
	render_scale_index = clamp(index, 0, 4);
	if (f == render_scale_frac) {
		return;
	}
	render_scale_frac = f;
	// Every scene-sized buffer and both scalers, through the path the SCREEN
	// RESOLUTION row takes (safe mid-frame). Before the first set_resolution
	// there is nothing to rebuild yet.
	if (mtl_device && backbuffer_texture) {
		render_metal_set_resolution(render_res);
	}
}

void render_metal_set_motion_blur(int mode) {
	motion_blur_mode = clamp(mode, 0, 2);
}

void render_metal_set_wetness(float wetness) {
	road_wetness = fmaxf(wetness, 0.0f);
}

void render_metal_set_rain(float amount, float speed_mps) {
	rain_amount = clamp(amount, 0.0f, 1.5f);
	rain_speed = fmaxf(speed_mps, 0.0f);
	rain_on_lens = speed_mps >= 0.0f;
}

// SLOPE GRASS (material_params row 17): the terrain's rock and grass blended
// by slope per pixel - x the rock's material, y the grass's (1-based, 0 off).
void render_metal_set_slope_grass(int cliff_texture, int grass_texture) {
	float *p = (float *)material_params.contents + 17 * 4;
	int cm = cliff_texture >= 0 && cliff_texture < TEXTURES_MAX ? texture_material[cliff_texture] : 0;
	int gm = grass_texture >= 0 && grass_texture < TEXTURES_MAX ? texture_material[grass_texture] : 0;
	p[0] = (cm > 0 && gm > 0) ? (float)cm : 0.0f;
	p[1] = (float)gm;
	p[2] = 0.0f;
	p[3] = 0.0f;
}

// GRASS ON THE VERGE (material_params row 17's w, written each frame - 0
// unless CINEMATIC).
void render_metal_set_grass_detail(float strength) {
	grass_detail = fmaxf(strength, 0.0f);
}

// FIELDS (material_params row 16): x the strength, y one over a field's mean
// width in world units, z the seed (as bits), w the 1995 ground's material
// (1-based, 0 none) plus 1000 for the debug view.
void render_metal_set_fields(float strength, float size_m, uint32_t seed, int ground_texture) {
	float *p = (float *)material_params.contents + 16 * 4;
	p[0] = fmaxf(strength, 0.0f);
	p[1] = 1.0f / (fmaxf(size_m, 10.0f) * 140.0f);
	memcpy(&p[2], &seed, sizeof(seed));
	int gm = ground_texture >= 0 && ground_texture < TEXTURES_MAX ? texture_material[ground_texture] : 0;
	p[3] = (float)gm + (getenv("WIPEOUT_FIELD_DEBUG") && atoi(getenv("WIPEOUT_FIELD_DEBUG")) != 0 ? 1000.0f : 0.0f);
}

void render_metal_set_cinematic_look(int lens, int grain, int grade, int paper_white, int blacks, int reflections, int wide) {
	reflections_mode = clamp(reflections, 0, 2);   // 0 off, 1 FULL, 2 SUBTLE
	wide_mode = clamp(wide, 0, 1);
	lens_mode = clamp(lens, 0, 2);
	grain_mode = clamp(grain, 0, 2);
	grade_mode = clamp(grade, 0, 1);
	paper_white_index = clamp(paper_white, 0, 3);
	deep_blacks_mode = clamp(blacks, 0, 2);
}

void render_metal_set_grade(const float *day, const float *night) {
	memset(grade_day, 0, sizeof(grade_day));
	memset(grade_night, 0, sizeof(grade_night));
	if (day) {
		memcpy(grade_day, day, sizeof(grade_day));
	}
	if (night) {
		memcpy(grade_night, night, sizeof(grade_night));
	}
}

void render_metal_set_antialiasing(int mode) {
	aa_mode = mode;
}

void render_metal_set_depth_bias(float units) {
	if (units == depth_bias_units) {
		return;
	}
	render_metal_flush();
	depth_bias_units = units;
}

void render_metal_set_point_lights(const render_point_light_t *lights, int count) {
	count = clamp(count, 0, 4);
	if (count == 0 && point_lights.info[0] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.pos, 0, sizeof(point_lights.pos));
	memset(point_lights.col, 0, sizeof(point_lights.col));
	point_lights.info[0] = (float)count;
	// AT NIGHT THE LIGHTS GIVE BACK PART OF THE EXPOSURE TOO (ARRIDOS_POLISH
	// 8a). By day they are left physical - lighting a dark place is their job.
	// At night the meter opens about seven stops, and MEASURED over a lap the
	// sparks' scrape light alone blew the barrier beside it out over up to
	// 3.7% of a frame. So they take the same 0.7 of the exposure's move out as
	// every emissive draw does (render_metal_set_effect): still about four
	// times their daylight reach against the night, not white.
	float ks = sun_is_moon() ? powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 1.0f;
	for (int i = 0; i < count; i++) {
		point_lights.pos[i][0] = lights[i].pos.x;
		point_lights.pos[i][1] = lights[i].pos.y;
		point_lights.pos[i][2] = lights[i].pos.z;
		point_lights.pos[i][3] = lights[i].reach;
		point_lights.col[i][0] = lights[i].color.x * ks;
		point_lights.col[i][1] = lights[i].color.y * ks;
		point_lights.col[i][2] = lights[i].color.z * ks;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

// The wet road's small emitters (render.h). At night they give back the same
// 0.7 of the exposure's move as the point lights and every emissive draw, or
// a flame's streak on the road would be white.
void render_metal_set_glint_emitters(const render_glint_t *emitters, int count) {
	count = render_metal_ab_off_for("glints") ? 0 : clamp(count, 0, RENDER_GLINTS_MAX);
	if (count == 0 && point_lights.einfo[0] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.epos, 0, sizeof(point_lights.epos));
	memset(point_lights.ecol, 0, sizeof(point_lights.ecol));
	point_lights.einfo[0] = (float)count;
	float ks = sun_is_moon() ? powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 1.0f;
	for (int i = 0; i < count; i++) {
		point_lights.epos[i][0] = emitters[i].pos.x;
		point_lights.epos[i][1] = emitters[i].pos.y;
		point_lights.epos[i][2] = emitters[i].pos.z;
		point_lights.epos[i][3] = emitters[i].reach;
		point_lights.ecol[i][0] = emitters[i].intensity.x * ks;
		point_lights.ecol[i][1] = emitters[i].intensity.y * ks;
		point_lights.ecol[i][2] = emitters[i].intensity.z * ks;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

void render_metal_set_calibration(float black_gamma, float peak) {
	cal_black_gamma = clamp(black_gamma, 0.4f, 2.0f);
	cal_peak = fmaxf(peak, 0.0f);
}

// The calibration screen's pattern (render.h), between the menu's batches: the
// flush that follows puts its own pipeline and uniforms back.
void render_metal_draw_calibration(int mode, float paper_white) {
	if (mode <= 0 || !frame_enc || !pipeline_calibration) {
		return;
	}
	render_metal_flush();
	float p[8] = {
		(float)mode, cal_black_gamma, cal_peak > 0.0f ? cal_peak : platform_metal_edr_headroom(),
		fmaxf(paper_white, 1.0f),
		platform_metal_edr_active() ? 1.0f : 0.0f, (float)backbuffer_texture.width, (float)backbuffer_texture.height,
		deep_blacks_mode == 1 ? 1.0f : deep_blacks_mode == 2 ? 0.4f : 0.0f,
	};
	[frame_enc setRenderPipelineState:pipeline_calibration];
	[frame_enc setDepthStencilState:depth_state[0]];
	// The encoder keeps the last batch's culling, and the fullscreen
	// triangle winds the other way: culled, it drew nothing at all.
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentBytes:p length:sizeof(p) atIndex:1];
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[frame_enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
}

// The jets as line lights (render.h). Like every emitter at night they give
// back 0.7 of the exposure's move, or a ship's own jets would light the road
// white under the moon.
void render_metal_set_jet_lights(const render_jet_t *jets, int count) {
	count = render_metal_ab_off_for("jets") ? 0 : clamp(count, 0, RENDER_JETS_MAX);
	if (count == 0 && point_lights.jinfo[0] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.ja, 0, sizeof(point_lights.ja));
	memset(point_lights.jb, 0, sizeof(point_lights.jb));
	memset(point_lights.jcol, 0, sizeof(point_lights.jcol));
	point_lights.jinfo[0] = (float)count;
	float ks = sun_is_moon() ? powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 1.0f;
	for (int i = 0; i < count; i++) {
		point_lights.ja[i][0] = jets[i].a.x;
		point_lights.ja[i][1] = jets[i].a.y;
		point_lights.ja[i][2] = jets[i].a.z;
		point_lights.ja[i][3] = jets[i].reach;
		point_lights.jb[i][0] = jets[i].b.x;
		point_lights.jb[i][1] = jets[i].b.y;
		point_lights.jb[i][2] = jets[i].b.z;
		point_lights.jb[i][3] = (float)jets[i].owner;
		point_lights.jcol[i][0] = jets[i].intensity.x * ks;
		point_lights.jcol[i][1] = jets[i].intensity.y * ks;
		point_lights.jcol[i][2] = jets[i].intensity.z * ks;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

// HEADLAMPS (ARRIDOS_POLISH 8b). Only at night: a headlamp by day is a few
// lux against a hundred thousand, and at this renderer's scale - the moon nine
// stops under the sun, not eighteen - a lamp bright enough to read at night
// would light the road by day to a tenth of the sun's level. WIPEOUT_HEADLAMPS
// 0 off, 2 by day as well (an instrument), 1 the default.
bool render_metal_headlamps(void) {
	// And at dusk on a scrubbed clock: the sun under two degrees.
	// None under the VECTOR LOOK (the author, 24 Oct): the studs glow on their own.
	return headlamp_mode > 0 && remaster_wanted && world_light && content_pack && !vector_on()
	    && (sun_is_moon() || headlamp_mode == 2 || (sun_free && sun_free_elevation() < 2.0f));
}

void render_metal_set_spot_lights(const render_spot_light_t *lights, int count) {
	// By day only the spots lit by day (a corridor's lamps), in their order.
	static render_spot_light_t day[RENDER_SPOTS_MAX];
	bool lamps_on = remaster_wanted && world_light && content_pack && !(ab_feature_lamps && ab_off);
	if (lamps_on && !render_metal_headlamps()) {
		int n = 0;
		for (int i = 0; i < count && n < RENDER_SPOTS_MAX; i++) {
			if (lights[i].by_day) {
				day[n++] = lights[i];
			}
		}
		lights = day;
		count = n;
	}
	count = lamps_on ? clamp(count, 0, RENDER_SPOTS_MAX) : 0;
	if (count == 0 && point_lights.info[1] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.spos, 0, sizeof(point_lights.spos));
	memset(point_lights.sdir, 0, sizeof(point_lights.sdir));
	memset(point_lights.scol, 0, sizeof(point_lights.scol));
	memset(point_lights.sup, 0, sizeof(point_lights.sup));
	memset(point_lights.sown, 0, sizeof(point_lights.sown));
	point_lights.info[1] = (float)count;
	// In scene units: the shading sees light before the tonemap's exposure,
	// so the limit (set as an exposed value) is taken back through it.
	point_lights.info[3] = lamp_glare_limit / fmaxf(powf(2.0f, -exposure_ev100), 1e-12f);
	int shadowed = 0;
	while (shadowed < count && lights[shadowed].shadow) {
		shadowed++;
	}
	// WIPEOUT_AB=chaseshadow: the chasing ship's pair unshadowed (the cap at 2).
	int cap = (render_ab_off_for("chaseshadow") || cine_ladder() >= 2) ? min(headlamp_shadows, 2) : headlamp_shadows;
	if (cine_ladder() >= 3) {
		cap = 0;
	}
	point_lights.info[2] = (ab_feature_lamp_shadows && ab_off) ? 0.0f : (float)min(shadowed, cap);
	for (int i = 0; i < count; i++) {
		const render_spot_light_t *l = &lights[i];
		point_lights.spos[i][0] = l->pos.x;
		point_lights.spos[i][1] = l->pos.y;
		point_lights.spos[i][2] = l->pos.z;
		point_lights.spos[i][3] = l->reach;
		point_lights.sdir[i][0] = l->dir.x;
		point_lights.sdir[i][1] = l->dir.y;
		point_lights.sdir[i][2] = l->dir.z;
		point_lights.sdir[i][3] = l->cos_outer;
		point_lights.scol[i][0] = l->color.x * headlamp_scale * spot_gain;
		point_lights.scol[i][1] = l->color.y * headlamp_scale * spot_gain;
		point_lights.scol[i][2] = l->color.z * headlamp_scale * spot_gain;
		point_lights.scol[i][3] = l->cos_inner;
		point_lights.sup[i][0] = l->up.x;
		point_lights.sup[i][1] = l->up.y;
		point_lights.sup[i][2] = l->up.z;
		point_lights.sup[i][3] = l->cut;
		// THE SEAMS' NIGHT GLINT (CINEMATIC 1): a ship's lamps stand at its
		// wing roots with its nose two or three metres ahead of them, inside
		// the beam and one or two metres off - a hundred times the light the
		// road gets. The flat 1995 nose took it at a grazing angle; the panel
		// grooves' walls face the lamp and lit up as bright green lines. A
		// headlamp lights nothing of its own body, so a hull skips its own.
		// REMASTER kept the fault "by the tier rule" until 1 Nov (a bright
		// green facet at the nose tip at night); the author's 16 Oct rule - REMASTER's
		// pixels may move as long as it looks the same - covers it, so every
		// photoreal frame skips a hull's own lamps now (WISHLIST_24H 0a).
		point_lights.sown[i / 4][i % 4] = (float)max(l->owner, 0);
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

static bool ui_smooth = false;
void render_metal_set_ui_smooth(bool on) { ui_smooth = on; }

// The track's coloured light on each hull: rgb a ship, 0-1 (ship.c), set once a
// frame before the block is bound. WIPEOUT_HULL_TINT scales it.
void render_metal_set_hull_tints(const float *rgb, int n) {
	static float strength = -1.0f;
	if (strength < 0.0f) {
		strength = getenv("WIPEOUT_HULL_TINT") ? atof(getenv("WIPEOUT_HULL_TINT")) : 1.5f;
	}
	float k = strength * powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV));
	for (int i = 0; i < 12; i++) {
		for (int c = 0; c < 3; c++) {
			point_lights.htint[i][c] = i < n ? rgb[i * 3 + c] * k : 0.0f;
		}
		point_lights.htint[i][3] = i < n ? max(rgb[i * 3], max(rgb[i * 3 + 1], rgb[i * 3 + 2])) : 0.0f;
	}
}

// The frost's edges (render_metal_frost.h), once a race, on the first frame the
// ships' triangles and a frost circuit are both known.
static void frost_edges_bake_all(void) {
	frost_edges_dirty = false;
	if (frost_edge_tex.depth != FROST_EDGE_NZ * 12) {
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRG8Unorm;
		td.width = FROST_EDGE_NX; td.height = FROST_EDGE_NY; td.depth = FROST_EDGE_NZ * 12;
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModeShared;
		frost_edge_tex = [mtl_device newTextureWithDescriptor:td];
		frost_edge_tex.label = @"frost edges";
	}
	double t0 = platform_now();
	uint8_t *slab = malloc((size_t)FROST_EDGE_NX * FROST_EDGE_NY * FROST_EDGE_NZ * 2);
	float *p = (float *)material_params.contents + 75 * 4;
	memset(p, 0, sizeof(float) * 4 * 16);
	// GRID_12: ships 9-12, in rows appended after the table.
	float *p_more = (float *)material_params.contents + 125 * 4;
	memset(p_more, 0, sizeof(float) * 4 * 8);
	int done = 0, cvx = 0, ccv = 0;
	for (int m = 0; m < shadow_models_len; m++) {
		int o = shadow_model_owner[m];
		if (o < 1 || o > 12 || !shadow_model_verts[m]) {
			continue;
		}
		float lo[3], ext[3];
		frost_edges_bake((const vec3_t *)shadow_model_verts[m].contents, (int)(shadow_model_verts[m].length / (sizeof(vec3_t) * 3)), slab, lo, ext, &cvx, &ccv);
		[frost_edge_tex replaceRegion:MTLRegionMake3D(0, 0, (o - 1) * FROST_EDGE_NZ, FROST_EDGE_NX, FROST_EDGE_NY, FROST_EDGE_NZ)
		                  mipmapLevel:0 slice:0 withBytes:slab bytesPerRow:FROST_EDGE_NX * 2 bytesPerImage:FROST_EDGE_NX * FROST_EDGE_NY * 2];
		float *b = o <= 8 ? p + (o - 1) * 8 : p_more + (o - 9) * 8;
		b[0] = lo[0]; b[1] = lo[1]; b[2] = lo[2];
		b[4] = 1.0f / ext[0]; b[5] = 1.0f / ext[1]; b[6] = 1.0f / ext[2];
		done++;
	}
	free(slab);
	printf("frost: edges of %d hulls in %.1f ms (the last: %d outward, %d inward)\n", done, (platform_now() - t0) * 1000.0, cvx, ccv);
}

// Each ship's nozzles for the frost's thaw (ship.c, once a frame): six floats a
// nozzle - object-space centre, half width, half height, radius (0 none) - three
// a ship, and the eased burn. The nozzles only change when a race loads its
// hulls, so the shared buffer is written only then.
void render_metal_set_hull_heat(const float *nozzles, const float *burn, int n) {
	static float reach = -1.0f;
	if (reach < 0.0f) {
		reach = getenv("WIPEOUT_FROST_HEAT") ? atof(getenv("WIPEOUT_FROST_HEAT")) : 1.0f;
	}
	for (int i = 0; i < 12; i++) {
		point_lights.hburn[i / 4][i % 4] = i < n ? burn[i] : 0.0f;
	}
	if (!material_params) {
		return;
	}
	if (frost_edges_dirty && ((float *)material_params.contents)[12 * 4] > 0.0f) {
		frost_edges_bake_all();
	}
	float rows[1 + 48][4] = {{0}};
	rows[0][0] = reach;
	rows[0][1] = frost_tex_feather;
	static float sparkle = -1.0f, scatter = 1.0f;
	if (sparkle < 0.0f) {
		sparkle = getenv("WIPEOUT_FROST_SPARKLE") ? atof(getenv("WIPEOUT_FROST_SPARKLE")) : 1.0f;
		scatter = getenv("WIPEOUT_FROST_SCATTER") ? atof(getenv("WIPEOUT_FROST_SCATTER")) : 1.0f;
	}
	rows[0][2] = sparkle;
	rows[0][3] = scatter;
	for (int i = 0; i < 8 && i < n; i++) {
		for (int j = 0; j < 3; j++) {
			const float *v = nozzles + (i * 3 + j) * 6;
			float *a = rows[1 + (i * 3 + j) * 2];
			float *b = rows[2 + (i * 3 + j) * 2];
			a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; a[3] = v[3];
			b[0] = v[4]; b[1] = v[5];
		}
	}
	float *p = (float *)material_params.contents + 26 * 4;
	if (memcmp(p, rows, sizeof(rows)) != 0) {
		memcpy(p, rows, sizeof(rows));
	}
	// GRID_12: ships 9-12, in rows appended after the table (101-124).
	float more[24][4] = {{0}};
	for (int i = 8; i < 12 && i < n; i++) {
		for (int j = 0; j < 3; j++) {
			const float *v = nozzles + (i * 3 + j) * 6;
			float *a = more[((i - 8) * 3 + j) * 2];
			float *b = more[((i - 8) * 3 + j) * 2 + 1];
			a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; a[3] = v[3];
			b[0] = v[4]; b[1] = v[5];
		}
	}
	float *pm = (float *)material_params.contents + 101 * 4;
	if (memcmp(pm, more, sizeof(more)) != 0) {
		memcpy(pm, more, sizeof(more));
	}
}

void render_metal_set_hull_draw(int owner) {
	// The ship's index plus one: every reader tests it against 0.5, and the
	// headlamps compare it with each spot's owner (spot_light_e).
	float v = (float)max(owner, 0);
	if (v == uniforms.air[3]) {
		return;
	}
	render_metal_flush();
	uniforms.air[3] = v;
}

void render_metal_set_reactive(float amount) {
	if (amount == uniforms.debug[2]) {
		return;
	}
	render_metal_flush();
	uniforms.debug[2] = amount;
}

void render_metal_set_depth_write(bool enabled) {
	if (enabled == depth_write_enabled) {
		return;
	}
	render_metal_flush();
	depth_write_enabled = enabled;
}

void render_metal_set_depth_test(bool enabled) {
	if (enabled == depth_test_enabled) {
		return;
	}
	render_metal_flush();
	depth_test_enabled = enabled;
}

void render_metal_set_depth_offset(float offset) {
	if (offset == depth_offset) {
		return;
	}
	render_metal_flush();
	depth_offset = offset;
}

void render_metal_set_screen_position(vec2_t pos) {
	render_metal_flush();
	uniforms.screen[0] = pos.x;
	uniforms.screen[1] = -pos.y;
}

void render_metal_set_blend_mode(render_blend_mode_t new_mode) {
	if (new_mode == blend_mode) {
		return;
	}
	render_metal_flush();
	blend_mode = new_mode;
}

void render_metal_set_cull_backface(bool enabled) {
	if (enabled == cull_enabled) {
		return;
	}
	render_metal_flush();
	cull_enabled = enabled;
}

vec3_t render_metal_transform(vec3_t pos) {
	return vec4_perspective_divide(vec3_transform_perspective(vec3_transform(pos, &view_mat), &projection_mat_3d));
}


// ---------------------------------------------------------------------------
// the push API

void render_metal_push_tris(tris_t tris, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);

	if (tris_len >= RENDER_TRIS_BUFFER_CAPACITY) {
		render_metal_flush();
	}
	// The lean pipelines: does this batch hold a hull class?
	if (tris_len == 0) {
		batch_has_hull_class = false;
	}
	batch_has_hull_class |= texture_hull_class[texture_index] != 0;

	// The vector audit: a textured draw in the HUD pass is a picture, magenta.
	if (vector_audit && in_hud_pass && texture_index != RENDER_NO_TEXTURE) {
		texture_index = RENDER_NO_TEXTURE;
		for (int i = 0; i < 3; i++) {
			tris.vertices[i].color = rgba(128, 0, 128, tris.vertices[i].color.a);
			tris.vertices[i].uv = vec2(1, 1);
		}
	}
	// The upscaled interface art (atlas_hi): a marked texture drawn by the HUD
	// pass on a photoreal frame reads its 4x copy, so the uv is scaled with it.
	// Which batches read the second atlas: the HUD's interface art on a
	// photoreal frame (under WIPEOUT_HUD_UPSCALE); the MENUS' text - a frame
	// that never crossed the seam, under a photoreal tier; and a poster (kind
	// 2) on a photoreal scene frame, never in the prepass (whose G-buffer
	// wants the same texels as the scene's cut-out test).
	bool hi = false;
	if (texture_has_hi[texture_index] && !in_depth_prepass) {
		uint8_t kind = texture_hi_kind[texture_index];
		if (in_hud_pass) {
			hi = remaster_this_frame && (hud_upscale_enabled || ui_smooth) && kind == 1;
		}
		else if (!seam_crossed_last_frame) {
			hi = menu_upscale_enabled && remaster_wanted && kind == 1;
		}
		else {
			// A poster: its upscaled copy (kind 2), or under the vector look
			// its contours (kind 3).
			hi = vector_this_frame ? kind == 3 : remaster_this_frame && art_upscale_enabled && kind == 2;
		}
	}
	if (hi != batch_hi) {
		render_metal_flush();
		batch_hi = hi;
	}
	render_texture_t *t = hi ? &textures_hi[texture_index] : &textures[texture_index];
	// The copy's scale: four times for an xBR copy, twice for a contour copy.
	float s = hi ? (float)textures_hi[texture_index].size.x / (float)max(textures[texture_index].size.x, 1) : 1.0f;
	for (int i = 0; i < 3; i++) {
		tris.vertices[i].uv.x = tris.vertices[i].uv.x * s + t->offset.x;
		tris.vertices[i].uv.y = tris.vertices[i].uv.y * s + t->offset.y;
	}
	// VECTOR LOOK: a quad's diagonal. This triangle against the one pushed
	// before it: where exactly two corners coincide the shared edge is a
	// quad's diagonal (object.c and track.c emit a quad as two triangles in a
	// row), hidden in both. Two true triangles that happen to share an edge
	// consecutively lose it too, which is a line nobody misses.
	edge_mask_buffer[tris_len] = vector_this_frame ? (vector_glow_next << 3) | (vector_music_next ? vector_music_next : vector_music_sticky) : 0;
	vector_glow_next = 0;
	vector_music_next = 0;
	// Only with a triangle not already paired (11 Nov): a road face's second
	// triangle and the bank face drawn after it share the road's edge, and
	// paired again it hid the crease the whole length of every circuit - and
	// the centre line between a section's two road faces with it.
	if (vector_this_frame && !in_hud_pass && !in_depth_prepass && tris_len > 0 && (edge_mask_buffer[tris_len - 1] & 7) == 0) {
		const tris_t *prev = &tris_buffer[tris_len - 1];
		int shared_cur = 0, shared_prev = 0, n = 0;
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				if ((shared_prev & (1 << j)) == 0
				    && tris.vertices[i].pos.x == prev->vertices[j].pos.x
				    && tris.vertices[i].pos.y == prev->vertices[j].pos.y
				    && tris.vertices[i].pos.z == prev->vertices[j].pos.z) {
					shared_cur |= 1 << i;
					shared_prev |= 1 << j;
					n++;
					break;
				}
			}
		}
		if (n == 2) {
			edge_mask_buffer[tris_len] |= (uint32_t)(7 & ~shared_cur);
			edge_mask_buffer[tris_len - 1] |= (uint32_t)(7 & ~shared_prev);
		}
	}
	tris_buffer[tris_len++] = tris;
}

// THE PADS GLOW (2026-10-01). The author's wish list: "glowing pickup and speed-up
// pads". The track pushes exactly the live pads here, face by face, straight
// after drawing each one (track_draw_section: every boost pad, and a pickup pad
// until it is collected and again once it cycles back) - for the GL arm's
// EMISSIVE bloom, which this arm has no stage for. Under photoreal the road
// draws them as asphalt, and a material carries its own colour, so the stock
// blue of a boost pad and the cycling colour of a pickup pad had gone: they
// read as road paint. So each is drawn again over itself, additive, as an
// emissive unlit draw (the explosion's path in game_shade): the 1995 tile is
// the pattern - a chevron, a butterfly, painted as a dotted panel of light
// whose dark ground is some 70x dimmer in linear light - and the face's own
// vertex colour is the colour. The glow pass gives it its halo. No light is
// cast: a pickup changes colour and goes dark when it is collected, which a
// baked volume cannot follow. Outside photoreal the call is dropped, as it was
// on this arm before.
void render_metal_push_emissive(tris_t tris, uint16_t texture_index) {
	if (pad_glow <= 0.0f || !remaster_this_frame || !world_light || !content_pack
	    || in_depth_prepass || in_hud_pass || !frame_enc) {
		return;
	}
	// The face's own draw first, under its own state.
	render_metal_flush();
	render_blend_mode_t blend = blend_mode;
	bool depth_write = depth_write_enabled;
	float offset = depth_offset;
	float effect[3] = { uniforms.effect[0], uniforms.effect[1], uniforms.effect[2] };

	render_metal_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_metal_set_depth_write(false);
	// The same geometry as the face under it, so the same depth, and the
	// scene's test is strict: pulled toward the camera - by a CONSTANT few
	// hundred depth steps, never the 1995 ship shadows' slope factor, which on
	// a pad seen at a grazing angle reached through the rock in front of it.
	// 256 steps of a float depth is under a centimetre at fifty metres; the
	// margin over one step covers two pipelines computing the same vertex.
	render_metal_set_depth_offset(0.0f);
	depth_bias_units = 256.0f;
	// ONE LUMINANCE FOR EVERY PAD, whatever its hue. The emission is the texel
	// times the vertex colour, and MEASURED that made a pickup in its green
	// phase ten times as bright as a pure-blue boost pad at the same strength
	// (green is 72% of luminance, blue 7%) - in the mine, at the tunnel's
	// exposure, it filled the bottom of the frame. So the strength is divided
	// by the colour's own linear luminance, taken as game_shade takes it (the
	// 1995 doubling, then linear), with the boost pad's blue as the unit: a
	// boost pad is unchanged and a pickup keeps its hue at the same brightness.
	float pad_lum;
	{
		rgba_t c = tris.vertices[0].color;
		float rgb[3] = { c.r / 127.5f, c.g / 127.5f, c.b / 127.5f };
		for (int k = 0; k < 3; k++) {
			rgb[k] = rgb[k] <= 0.04045f ? rgb[k] / 12.92f : powf((rgb[k] + 0.055f) / 1.055f, 2.4f);
		}
		pad_lum = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
	}
	// The pure blue of a boost pad, doubled and linearised: 0.0722 x 4.953.
	const float boost_lum = 0.3576f;
	// Soft -1 marks a pad, for its glow to dim under a ship (game_shade).
	// Under the VECTOR LOOK a pad at the night's strength is a white slab
	// over the road's lines (Altima, 24 Oct); a third of it is a glowing panel.
	render_metal_set_effect(pad_glow * boost_lum / max(pad_lum, 0.02f) * (sun_is_moon() ? night_pad : 1.0f) * (vector_this_frame ? 0.15f : 1.0f), 0.0f, -1.0f);
	render_metal_push_tris(tris, texture_index);
	render_metal_flush();
	depth_bias_units = 0.0f;

	render_metal_set_blend_mode(blend);
	render_metal_set_depth_write(depth_write);
	render_metal_set_depth_offset(offset);
	// Raw, because set_effect scales the emissive by the exposure.
	uniforms.effect[0] = effect[0];
	uniforms.effect[1] = effect[1];
	uniforms.effect[2] = effect[2];
}

void render_metal_push_sprite(vec3_t pos, vec2i_t size, rgba_t color, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);

	vec3_t p1 = vec3_add(pos, vec3_transform(vec3(-size.x * 0.5, -size.y * 0.5, 0), &sprite_mat));
	vec3_t p2 = vec3_add(pos, vec3_transform(vec3( size.x * 0.5, -size.y * 0.5, 0), &sprite_mat));
	vec3_t p3 = vec3_add(pos, vec3_transform(vec3(-size.x * 0.5,  size.y * 0.5, 0), &sprite_mat));
	vec3_t p4 = vec3_add(pos, vec3_transform(vec3( size.x * 0.5,  size.y * 0.5, 0), &sprite_mat));

	render_texture_t *t = &textures[texture_index];
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = p1, .uv = {0, 0}, .color = color },
		{ .pos = p2, .uv = {0 + t->size.x, 0}, .color = color },
		{ .pos = p3, .uv = {0, 0 + t->size.y}, .color = color },
	}}, texture_index);
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = p3, .uv = {0, 0 + t->size.y}, .color = color },
		{ .pos = p2, .uv = {0 + t->size.x, 0}, .color = color },
		{ .pos = p4, .uv = {0 + t->size.x, 0 + t->size.y}, .color = color },
	}}, texture_index);
}

void render_metal_push_2d(vec2i_t pos, vec2i_t size, rgba_t color, uint16_t texture_index) {
	render_metal_push_2d_tile(pos, vec2i(0, 0), render_metal_texture_size(texture_index), size, color, texture_index);
}

void render_metal_push_2d_tile(vec2i_t pos, vec2i_t uv_offset, vec2i_t uv_size, vec2i_t size, rgba_t color, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = {pos.x, pos.y + size.y, 0}, .uv = {uv_offset.x, uv_offset.y + uv_size.y}, .color = color },
		{ .pos = {pos.x + size.x, pos.y, 0}, .uv = {uv_offset.x + uv_size.x, uv_offset.y}, .color = color },
		{ .pos = {pos.x, pos.y, 0}, .uv = {uv_offset.x, uv_offset.y}, .color = color },
	}}, texture_index);
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = {pos.x + size.x, pos.y + size.y, 0}, .uv = {uv_offset.x + uv_size.x, uv_offset.y + uv_size.y}, .color = color },
		{ .pos = {pos.x + size.x, pos.y, 0}, .uv = {uv_offset.x + uv_size.x, uv_offset.y}, .color = color },
		{ .pos = {pos.x, pos.y + size.y, 0}, .uv = {uv_offset.x, uv_offset.y + uv_size.y}, .color = color },
	}}, texture_index);
}


// ---------------------------------------------------------------------------
// the texture atlas
//
// The allocator below is render_gl.c's, copied rather than shared. That is
// deliberate: the M2 gate is parity against GL, and factoring this out would
// edit the reference to suit its copy. It also MUST allocate identically -
// two different packings put every texture a border's width apart, and the
// difference shows up as bleed along every edge in the game rather than as
// anything that looks like an allocator bug.

uint16_t render_metal_texture_create(uint32_t tw, uint32_t th, rgba_t *pixels) {
	error_if(textures_len >= TEXTURES_MAX, "TEXTURES_MAX reached");

	uint32_t bw = tw + ATLAS_BORDER * 2;
	uint32_t bh = th + ATLAS_BORDER * 2;

	uint32_t grid_width = (bw + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_height = (bh + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_x = 0;
	uint32_t grid_y = ATLAS_ROWS - grid_height + 1;

	for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
		if (atlas_map[cx] >= grid_y) {
			continue;
		}

		uint32_t cy = atlas_map[cx];
		bool is_best = true;

		for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
			if (atlas_map[bx] >= grid_y) {
				is_best = false;
				cx = bx;
				break;
			}
			if (atlas_map[bx] > cy) {
				cy = atlas_map[bx];
			}
		}
		if (is_best) {
			grid_y = cy;
			grid_x = cx;
		}
	}

	error_if(grid_y + grid_height > ATLAS_ROWS, "Render atlas ran out of space");

	for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
		atlas_map[cx] = grid_y + grid_height;
	}

	rgba_t *pb = mem_temp_alloc(sizeof(rgba_t) * bw * bh);

	if (tw && th) {
		for (int32_t y = 0; y < ATLAS_BORDER; y++) {
			memcpy(pb + bw * y + ATLAS_BORDER, pixels, tw * sizeof(rgba_t));
		}
		for (int32_t y = 0; y < ATLAS_BORDER; y++) {
			memcpy(pb + bw * (bh - ATLAS_BORDER + y) + ATLAS_BORDER, pixels + tw * (th - 1), tw * sizeof(rgba_t));
		}
		for (uint32_t y = 0; y < bh; y++) {
			for (int32_t x = 0; x < ATLAS_BORDER; x++) {
				pb[y * bw + x] = pixels[clamp((int32_t)y - ATLAS_BORDER, 0, (int32_t)th - 1) * tw];
			}
		}
		for (uint32_t y = 0; y < bh; y++) {
			for (int32_t x = 0; x < ATLAS_BORDER; x++) {
				pb[y * bw + x + bw - ATLAS_BORDER] = pixels[tw - 1 + clamp((int32_t)y - ATLAS_BORDER, 0, (int32_t)th - 1) * tw];
			}
		}
		for (uint32_t y = 0; y < th; y++) {
			memcpy(pb + bw * (y + ATLAS_BORDER) + ATLAS_BORDER, pixels + tw * y, tw * sizeof(rgba_t));
		}
	}

	uint32_t x = grid_x * ATLAS_GRID;
	uint32_t y = grid_y * ATLAS_GRID;
	[atlas_texture replaceRegion:MTLRegionMake2D(x, y, bw, bh)
	                 mipmapLevel:0
	                   withBytes:pb
	                 bytesPerRow:bw * sizeof(rgba_t)];
	mem_temp_free(pb);

	atlas_mipmap_is_dirty = RENDER_USE_MIPMAPS;
	uint16_t texture_index = textures_len;
	textures_len++;
	textures[texture_index] = (render_texture_t){ {x + ATLAS_BORDER, y + ATLAS_BORDER}, {tw, th} };
	texture_measure(texture_index, tw, th, pixels);
	return texture_index;
}

void render_metal_texture_mark_cutout(uint16_t texture_index) {
	if (texture_index >= textures_len) {
		return;
	}
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			material_map_cpu[y * MATERIAL_MAP_SIZE + x] |= MATERIAL_MAP_CUTOUT;
		}
	}
	material_map_upload();
}

bool render_metal_load_image(const char *path, uint32_t width, uint32_t height, rgba_t *pixels) {
	return render_metal_content_load_rgba(path, (int)width, (int)height, (uint8_t *)pixels);
}

vec2i_t render_metal_texture_size(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	return textures[texture_index].size;
}

void render_metal_texture_replace_pixels(int16_t texture_index, rgba_t *pixels) {
	error_if(texture_index >= (int16_t)textures_len, "Invalid texture %d", texture_index);
	render_texture_t *t = &textures[texture_index];
	[atlas_texture replaceRegion:MTLRegionMake2D(t->offset.x, t->offset.y, t->size.x, t->size.y)
	                 mipmapLevel:0
	                   withBytes:pixels
	                 bytesPerRow:t->size.x * sizeof(rgba_t)];
}

// THE INTERFACE ART UPSCALED. The texture's texels are read back out of the
// atlas (shared storage, so getBytes is immediate), upscaled 4x by xBR
// (render_metal_xbr.h), given the same replicated border as the first atlas's
// cells, and placed in atlas_hi by a copy of the same allocator. Deterministic
// CPU work at load; nothing in the first atlas moves.
static void render_metal_texture_mark_hi(uint16_t texture_index, uint8_t kind);

void render_metal_texture_mark_ui(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	// Built whatever the two switches say: the place markers read the
	// font's copy through render_set_ui_smooth.
	render_metal_texture_mark_hi(texture_index, 1);
}

void render_metal_texture_mark_art(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	// With the upscale off (the default since 9 Nov) a poster's place in the
	// second atlas holds its CONTOURS instead (kind 3), which only the vector
	// look reads.
	render_metal_texture_mark_hi(texture_index, art_upscale_enabled ? 2 : (poster_contours ? 3 : 0));
}

// POSTERS AND SIGNS AS CONTOUR LINES (14 Nov; the author: "'find edges' vectorised
// billboard art", then of the first version: "a large number of billboards
// ... have not been vectorised. and those that have are in a peach grey
// colour that is unattractive"). Prototyped offline on the decoded archives
// of all three games (the session's proto.py) before it was built here.
//
// A plain edge filter on 64-128 texel 1995 art is speckle, so: the picture
// (already upscaled 4x by xBR, which smooths its stair-steps) is blurred a
// little and every texel given a LABEL - one of three brightness levels, at
// the picture's own 35th and 70th percentiles, times one of seven colour
// classes (grey, or a sixth of the hue wheel). A contour runs wherever the
// label changes across a real step in colour, so a red logo on a blue ground
// of the same brightness has its outline too. Each texel stores its DISTANCE
// to the nearest contour (alpha: 255 on it, 0 at CONTOUR_REACH texels), which
// the shader turns into a line of constant width in screen pixels.
//
// THE COLOUR is each region's own, made vivid: the local hue at full value
// and 0.85 saturation. A grey region takes the picture's dominant hue, and a
// picture with no colour at all one of six neon hues by its texture's number
// - the first version's single averaged hue, mixed toward white, was the
// "peach grey".
#define CONTOUR_REACH 8.0f
static int contour_cmp(const void *a, const void *b) {
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}

// A colour's class: 0 grey or dark, else 1-6 by hue.
static float contour_hue(const float *c) {
	float mx = fmaxf(c[0], fmaxf(c[1], c[2])), mn = fminf(c[0], fminf(c[1], c[2]));
	float d = mx - mn;
	if (d < 1e-5f) {
		return 0.0f;
	}
	float h = mx == c[0] ? fmodf((c[1] - c[2]) / d, 6.0f) : mx == c[1] ? (c[2] - c[0]) / d + 2.0f : (c[0] - c[1]) / d + 4.0f;
	return h < 0.0f ? h + 6.0f : h;   // 0-6
}
static int contour_class(const float *c) {
	float mx = fmaxf(c[0], fmaxf(c[1], c[2])), mn = fminf(c[0], fminf(c[1], c[2]));
	if (mx < 0.15f || (mx - mn) / fmaxf(mx, 1e-6f) < 0.28f) {
		return 0;
	}
	return 1 + ((int)(contour_hue(c) + 0.5f)) % 6;
}
static void contour_vivid(float h, float *out) {
	// hsv(h, 0.85, 1), h in 0-6.
	float x = 1.0f - fabsf(fmodf(h, 2.0f) - 1.0f);
	float r = 0, g = 0, b = 0;
	switch ((int)h % 6) {
		case 0: r = 1; g = x; break;
		case 1: r = x; g = 1; break;
		case 2: g = 1; b = x; break;
		case 3: g = x; b = 1; break;
		case 4: r = x; b = 1; break;
		default: r = 1; b = x; break;
	}
	out[0] = 0.15f + 0.85f * r; out[1] = 0.15f + 0.85f * g; out[2] = 0.15f + 0.85f * b;
}

// The blurred picture (premultiplied rgb, n * 3 floats) of w x h texels.
static float *contour_blurred(const rgba_t *px, uint32_t w, uint32_t h, int passes) {
	size_t n = (size_t)w * h;
	float *img = malloc(sizeof(float) * n * 3), *tmp = malloc(sizeof(float) * n * 3);
	for (size_t i = 0; i < n; i++) {
		float a = px[i].a / 255.0f;
		img[i * 3] = px[i].r / 255.0f * a; img[i * 3 + 1] = px[i].g / 255.0f * a; img[i * 3 + 2] = px[i].b / 255.0f * a;
	}
	for (int pass = 0; pass < passes; pass++) {
		for (uint32_t y = 0; y < h; y++) {
			for (uint32_t x = 0; x < w; x++) {
				float s[3] = { 0, 0, 0 };
				for (int dy = -1; dy <= 1; dy++) {
					for (int dx = -1; dx <= 1; dx++) {
						const float *p = &img[((size_t)clamp((int)y + dy, 0, (int)h - 1) * w + (size_t)clamp((int)x + dx, 0, (int)w - 1)) * 3];
						s[0] += p[0]; s[1] += p[1]; s[2] += p[2];
					}
				}
				float *o = &tmp[((size_t)y * w + x) * 3];
				o[0] = s[0] / 9.0f; o[1] = s[1] / 9.0f; o[2] = s[2] / 9.0f;
			}
		}
		memcpy(img, tmp, sizeof(float) * n * 3);
	}
	free(tmp);
	return img;
}

// The labels and the two thresholds. Returns the picture's contrast (its 95th
// less its 5th percentile of brightness).
static float contour_labels(const float *img, size_t n, uint8_t *label, int levels) {
	float *lum = malloc(sizeof(float) * n);
	for (size_t i = 0; i < n; i++) {
		lum[i] = 0.299f * img[i * 3] + 0.587f * img[i * 3 + 1] + 0.114f * img[i * 3 + 2];
	}
	float *sorted = malloc(sizeof(float) * n);
	memcpy(sorted, lum, sizeof(float) * n);
	qsort(sorted, n, sizeof(float), contour_cmp);
	float p5 = sorted[n / 20], p95 = sorted[n - 1 - n / 20];
	float t1 = sorted[(n * 35) / 100], t2 = sorted[(n * 70) / 100];
	if (t2 - t1 < 0.06f || t1 - p5 < 0.02f || p95 - t2 < 0.02f) {
		t1 = p5 + (p95 - p5) * 0.33f;
		t2 = p5 + (p95 - p5) * 0.66f;
	}
	// THE CLEAN CONTOURS (Stage 6): two brightness levels, at the picture's
	// middle, not three - the shading's noise goes, lettering and logos keep
	// their shapes.
	float tm = sorted[n / 2];
	if (tm - p5 < 0.03f || p95 - tm < 0.03f) {
		tm = 0.5f * (p5 + p95);
	}
	for (size_t i = 0; i < n; i++) {
		label[i] = levels == 2 ? (uint8_t)((lum[i] > tm) * 7 + contour_class(&img[i * 3]))
			: (uint8_t)(((lum[i] > t1) + (lum[i] > t2)) * 7 + contour_class(&img[i * 3]));
	}
	free(sorted);
	free(lum);
	return p95 - p5;
}

static float contour_step_min = 0.10f;   // 0.18 while building a clean copy
static bool contour_step(const float *img, const uint8_t *label, size_t i, size_t j) {
	if (label[i] == label[j]) {
		return false;
	}
	return fabsf(img[i * 3] - img[j * 3]) + fabsf(img[i * 3 + 1] - img[j * 3 + 1]) + fabsf(img[i * 3 + 2] - img[j * 3 + 2]) > contour_step_min;
}

// THE CLEAN CONTOURS (RAINBOW_PLUS_PLUS.md Stage 6, ways 1 and 2): the labels
// smoothed before any contour is drawn - a 3x3 majority filter, twice, then
// every region under min_area texels given the label most of its border has -
// so the speckle and the one-texel islands of 1995 art go, and a line is a
// shape's outline rather than its noise.
static void contour_clean_labels(uint8_t *label, uint32_t w, uint32_t h, int min_area, int passes) {
	size_t n = (size_t)w * h;
	uint8_t *tmp = malloc(n);
	for (int pass = 0; pass < passes; pass++) {
		for (uint32_t y = 0; y < h; y++) {
			for (uint32_t x = 0; x < w; x++) {
				int count[21] = { 0 };
				int best = label[(size_t)y * w + x], bc = 0;
				for (int dy = -1; dy <= 1; dy++) {
					for (int dx = -1; dx <= 1; dx++) {
						int l = label[(size_t)clamp((int)y + dy, 0, (int)h - 1) * w + (size_t)clamp((int)x + dx, 0, (int)w - 1)];
						if (l < 21 && ++count[l] > bc) {
							bc = count[l];
							best = l;
						}
					}
				}
				int own = label[(size_t)y * w + x];
				tmp[(size_t)y * w + x] = (uint8_t)(own < 21 && count[own] >= bc ? own : best);
			}
		}
		memcpy(label, tmp, n);
	}
	// The small regions, by flood fill (4-connected).
	int32_t *stack = malloc(sizeof(int32_t) * n);
	uint8_t *seen = calloc(n, 1);
	int32_t *members = malloc(sizeof(int32_t) * n);
	for (size_t s0 = 0; s0 < n; s0++) {
		if (seen[s0]) {
			continue;
		}
		uint8_t l = label[s0];
		int sp = 0, mc = 0;
		stack[sp++] = (int32_t)s0;
		seen[s0] = 1;
		int border[21] = { 0 };
		while (sp > 0) {
			int32_t i = stack[--sp];
			members[mc++] = i;
			int x = i % (int)w, y = i / (int)w;
			const int nx[4] = { x - 1, x + 1, x, x }, ny[4] = { y, y, y - 1, y + 1 };
			for (int k = 0; k < 4; k++) {
				if (nx[k] < 0 || ny[k] < 0 || nx[k] >= (int)w || ny[k] >= (int)h) {
					continue;
				}
				int32_t j = ny[k] * (int)w + nx[k];
				if (label[j] == l) {
					if (!seen[j]) {
						seen[j] = 1;
						stack[sp++] = j;
					}
				}
				else if (label[j] < 21) {
					border[label[j]]++;
				}
			}
		}
		if (mc < min_area) {
			int best = -1, bc = 0;
			for (int k = 0; k < 21; k++) {
				if (border[k] > bc) {
					bc = border[k];
					best = k;
				}
			}
			if (best >= 0) {
				for (int m = 0; m < mc; m++) {
					label[members[m]] = (uint8_t)best;
				}
			}
		}
	}
	free(members);
	free(seen);
	free(stack);
	free(tmp);
}

// IS IT A SIGN? At the texture's own resolution, from four numbers (the
// thresholds were set on the decoded archives of Altima, Sagarmatha and Porto
// Kora: adverts, logos, distance boards, hazard stripes, windowed walls and
// machinery pass; rock, earth, brick, crowds and flat panels do not):
// contrast, the share of texels that are FLAT (no step to a neighbour), the
// share on a contour, and the mean saturation.
//
// THE PICTURE ALONE CANNOT SAY (14 Nov, the author of Porto Kora and Hi-Fumii, where
// 10 and 11 of 47 were kept: "why rejected? think of a way around this").
// Looked at one by one, half the rejected were signs: container logos and
// stadium strips 32x16 and 64x16 (under the old 24-texel floor), a purple
// advert on blue (strong in colour, weak in brightness), and lettering on
// weathered concrete, which by these numbers is a fence or a factory wall.
// So the caller says what it KNOWS (hint): 2 a texture on the hand-checked
// list, 1 one on an object named as signage (the picture need only have
// something to outline), 0 no idea (the numbers decide).
static bool contour_is_sign(const rgba_t *px, uint32_t w, uint32_t h, int hint) {
	uint32_t shorter = w < h ? w : h;
	if (shorter < (hint >= 2 ? 8u : 16u) || w * h < (hint >= 2 ? 128u : 512u)) {
		if (getenv("WIPEOUT_SIGN_DEBUG")) {
			printf("signstat: %ux%u too small\n", w, h);
		}
		return false;
	}
	if (hint >= 2) {
		return true;
	}
	size_t n = (size_t)w * h;
	float *img = contour_blurred(px, w, h, 1);
	uint8_t *label = malloc(n);
	float contrast = contour_labels(img, n, label, 3);
	size_t flat = 0, edges = 0;
	double sat = 0.0;
	for (uint32_t y = 0; y < h; y++) {
		for (uint32_t x = 0; x < w; x++) {
			size_t i = (size_t)y * w + x;
			size_t nb[2] = { x + 1 < w ? i + 1 : i, y + 1 < h ? i + w : i };
			float g = 0.0f;
			bool e = false;
			for (int k = 0; k < 2; k++) {
				size_t j = nb[k];
				g = fmaxf(g, fabsf(img[i * 3] - img[j * 3]) + fabsf(img[i * 3 + 1] - img[j * 3 + 1]) + fabsf(img[i * 3 + 2] - img[j * 3 + 2]));
				e |= contour_step(img, label, i, j);
			}
			flat += g < 0.045f;
			edges += e;
			float a = px[i].a / 255.0f;
			sat += (fmaxf(px[i].r, fmaxf(px[i].g, px[i].b)) - fminf(px[i].r, fminf(px[i].g, px[i].b))) / 255.0f * a;
		}
	}
	// Contrast in COLOUR: the widest 5th-to-95th spread of any one channel.
	float cc = 0.0f;
	float *chan = malloc(sizeof(float) * n);
	for (int k = 0; k < 3; k++) {
		for (size_t i = 0; i < n; i++) {
			chan[i] = img[i * 3 + k];
		}
		qsort(chan, n, sizeof(float), contour_cmp);
		cc = fmaxf(cc, chan[n - 1 - n / 20] - chan[n / 20]);
	}
	free(chan);
	free(img);
	free(label);
	float f = (float)flat / (float)n, ef = (float)edges / (float)n, st = (float)(sat / (double)n);
	if (getenv("WIPEOUT_SIGN_DEBUG")) {
		printf("signstat: %ux%u sat %.3f contrast %.3f colour %.3f flat %.3f edges %.3f\n", w, h, st, contrast, cc, f, ef);
	}
	if (hint == 1) {
		return ef >= 0.015f && (contrast >= 0.10f || cc >= 0.15f);
	}
	if (f < 0.12f) {
		return false;   // noise from edge to edge
	}
	return (st >= 0.22f && contrast >= 0.2f) || (st >= 0.22f && cc >= 0.25f) || (st >= 0.10f && contrast >= 0.40f && f >= 0.20f)
		|| (contrast >= 0.55f && f >= 0.30f) || (contrast >= 0.35f && f >= 0.35f && ef >= 0.02f && ef <= 0.22f);
}

// THE VECTOR TRACE. The boundaries between a sign's cleaned regions lie on the
// texel lattice: ev marks a unit segment down the lattice line x between two
// texels of a row, eh one along the line y between two of a column. They are
// CHAINED corner to corner into paths (from every end or junction, then the
// loops left over), each path SIMPLIFIED (Douglas-Peucker at 0.85 of a texel,
// which takes a staircase to the straight line it stood for), its corners
// eased (each cut back by a quarter of its shorter side, 0.9 of a texel at most,
// so a circle is round and a letter keeps its corners), scraps dropped (an
// open path under 5 texels, a loop under 9), and the distance field written
// from the strokes themselves - the exact distance from each texel's centre to
// the nearest stroke, within the reach. Sampled bilinearly that is a true
// vector line: straight where the art is straight, smooth where it curves, at
// any magnification. All at load; nothing at draw time changes.
typedef struct { float x, y; } trace_pt_t;

static void trace_stroke(float *dist, uint32_t w, uint32_t h, trace_pt_t a, trace_pt_t b) {
	const float reach = CONTOUR_REACH;
	int x0 = max((int)floorf(fminf(a.x, b.x) - reach), 0), x1 = min((int)ceilf(fmaxf(a.x, b.x) + reach), (int)w - 1);
	int y0 = max((int)floorf(fminf(a.y, b.y) - reach), 0), y1 = min((int)ceilf(fmaxf(a.y, b.y) + reach), (int)h - 1);
	float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
	for (int y = y0; y <= y1; y++) {
		for (int x = x0; x <= x1; x++) {
			// The lattice line x lies half a texel from the centres either
			// side; the stroke is taken through the centres before it (x - 1/2),
			// where the chamfer version marks its contour, so a stroke along
			// the lattice is zero AT a row of samples and can be as thin as
			// the look's own line.
			float px = (float)x + 1.0f - a.x, py = (float)y + 1.0f - a.y;
			float t = l2 > 1e-8f ? clamp((px * dx + py * dy) / l2, 0.0f, 1.0f) : 0.0f;
			float ex = px - t * dx, ey = py - t * dy;
			// Less a quarter of a texel, so a diagonal stroke passing between
			// two centres still reaches zero at a sample and does not thin
			// out when magnified.
			float d = fmaxf(sqrtf(ex * ex + ey * ey) - 0.25f, 0.0f);
			float *o = &dist[(size_t)y * w + x];
			if (d < *o) {
				*o = d;
			}
		}
	}
}

// Douglas-Peucker in place over pts[0..n-1]; returns the count kept.
static int trace_simplify(trace_pt_t *pts, int n, float tol, uint8_t *keep, int *stack) {
	if (n < 3) {
		return n;
	}
	memset(keep, 0, (size_t)n);
	keep[0] = keep[n - 1] = 1;
	int sp = 0;
	stack[sp++] = 0;
	stack[sp++] = n - 1;
	while (sp > 0) {
		int e = stack[--sp], b = stack[--sp];
		float dx = pts[e].x - pts[b].x, dy = pts[e].y - pts[b].y, l2 = dx * dx + dy * dy;
		float worst = 0.0f;
		int wi = -1;
		for (int i = b + 1; i < e; i++) {
			float px = pts[i].x - pts[b].x, py = pts[i].y - pts[b].y;
			float t = l2 > 1e-8f ? clamp((px * dx + py * dy) / l2, 0.0f, 1.0f) : 0.0f;
			float ex = px - t * dx, ey = py - t * dy, d = ex * ex + ey * ey;
			if (d > worst) {
				worst = d;
				wi = i;
			}
		}
		if (wi >= 0 && worst > tol * tol) {
			keep[wi] = 1;
			stack[sp++] = b; stack[sp++] = wi;
			stack[sp++] = wi; stack[sp++] = e;
		}
	}
	int m = 0;
	for (int i = 0; i < n; i++) {
		if (keep[i]) {
			pts[m++] = pts[i];
		}
	}
	return m;
}

// One traced path: simplified, eased at its corners, and written as strokes.
// Returns how many strokes it wrote (0 a scrap, dropped). loose: one of its
// ends is a free end, not a junction.
static int trace_path(float *dist, uint32_t w, uint32_t h, trace_pt_t *pts, int n, bool closed, bool loose, uint8_t *keep, int *stack) {
	float len = 0.0f;
	for (int i = 1; i < n; i++) {
		len += fabsf(pts[i].x - pts[i - 1].x) + fabsf(pts[i].y - pts[i - 1].y);
	}
	// A scrap is a small loop or a short path with a LOOSE end. A short path
	// between two junctions is part of an outline - where three regions meet
	// along a letter's side the boundary is all such pieces, and dropping
	// them took the sides off the letters (the first trace).
	if (closed ? len < 9.0f : (loose && len < 5.0f)) {
		return 0;
	}
	if (closed && n > 4) {
		// A loop is simplified from its two halves, so its start is not a
		// corner the simplifier is forced to keep sharp on both sides.
		int half = n / 2;
		int m0 = trace_simplify(pts, half + 1, 0.85f, keep, stack);
		trace_pt_t *second = pts + half;
		int m1 = trace_simplify(second, n - half, 0.85f, keep, stack);
		memmove(pts + m0, second + 1, sizeof(trace_pt_t) * (size_t)(m1 - 1));
		n = m0 + m1 - 1;
	}
	else {
		n = trace_simplify(pts, n, 0.85f, keep, stack);
	}
	if (n < 2) {
		return 0;
	}
	// Corners eased: every interior corner (and a loop's joint) becomes two
	// points, each a quarter of its side back from it (1.5 texels at most).
	int strokes = 0;
	trace_pt_t prev = pts[0], first = pts[0];
	bool have_first = false;
	int count = closed ? n - 1 : n;   // a loop repeats its first point last
	for (int i = 0; i < count; i++) {
		trace_pt_t c = pts[i];
		bool corner = closed || (i > 0 && i < n - 1);
		if (!corner) {
			if (i > 0) {
				trace_stroke(dist, w, h, prev, c);
				strokes++;
			}
			prev = c;
			continue;
		}
		trace_pt_t a = pts[(i + count - 1) % count], b = pts[(i + 1) % count];
		if (!closed) {
			a = pts[i - 1];
			b = pts[i + 1];
		}
		float la = hypotf(a.x - c.x, a.y - c.y), lb = hypotf(b.x - c.x, b.y - c.y);
		float cut = fminf(fminf(la, lb) * 0.25f, 0.9f);
		trace_pt_t in = { c.x + (a.x - c.x) * (la > 1e-4f ? cut / la : 0.0f), c.y + (a.y - c.y) * (la > 1e-4f ? cut / la : 0.0f) };
		trace_pt_t out = { c.x + (b.x - c.x) * (lb > 1e-4f ? cut / lb : 0.0f), c.y + (b.y - c.y) * (lb > 1e-4f ? cut / lb : 0.0f) };
		if (i > 0 || !closed) {
			trace_stroke(dist, w, h, prev, in);
			strokes++;
		}
		else {
			first = in;
			have_first = true;
		}
		trace_stroke(dist, w, h, in, out);
		strokes++;
		prev = out;
	}
	if (closed && have_first) {
		trace_stroke(dist, w, h, prev, first);
		strokes++;
	}
	return strokes;
}

// Every boundary segment chained into paths and written into dist (which
// arrives holding `far` everywhere). ev is (w + 1) x h, eh is w x (h + 1).
static int trace_contours(float *dist, uint32_t w, uint32_t h, uint8_t *ev, uint8_t *eh) {
	int W = (int)w + 1, H = (int)h + 1;
	size_t cap = (size_t)W * H + 8;
	trace_pt_t *pts = malloc(sizeof(trace_pt_t) * cap);
	uint8_t *keep = malloc(cap);
	int *stack = malloc(sizeof(int) * cap * 2);
	int strokes = 0;
	// A corner's four ways out: 0 right, 1 down, 2 left, 3 up. A segment's
	// flag has bit 0 set if it exists, bit 1 once walked, bit 2 if strong.
	#define TRACE_SEG(cx, cy, d) ((d) == 0 ? ((cx) < (int)w ? &eh[(size_t)(cy) * w + (cx)] : NULL) \
		: (d) == 1 ? ((cy) < (int)h ? &ev[(size_t)(cy) * W + (cx)] : NULL) \
		: (d) == 2 ? ((cx) > 0 ? &eh[(size_t)(cy) * w + (cx) - 1] : NULL) \
		: ((cy) > 0 ? &ev[(size_t)((cy) - 1) * W + (cx)] : NULL))
	static const int ddx[4] = { 1, 0, -1, 0 }, ddy[4] = { 0, 1, 0, -1 };
	for (int pass = 0; pass < 2; pass++) {
		// Pass 0 starts from ends and junctions (a corner with 1, 3 or 4
		// segments), pass 1 takes the loops left over.
		for (int cy = 0; cy < H; cy++) {
			for (int cx = 0; cx < W; cx++) {
				int deg = 0;
				for (int d = 0; d < 4; d++) {
					uint8_t *sg = TRACE_SEG(cx, cy, d);
					deg += sg && (*sg & 1);
				}
				if (deg == 0 || (pass == 0 && deg == 2)) {
					continue;
				}
				for (int d0 = 0; d0 < 4; d0++) {
					uint8_t *sg = TRACE_SEG(cx, cy, d0);
					if (!sg || (*sg & 3) != 1) {
						continue;
					}
					int n = 0, x = cx, y = cy, d = d0;
					pts[n++] = (trace_pt_t){ (float)x, (float)y };
					bool closed = false;
					int end_deg = 0, strong = 0;
					for (;;) {
						uint8_t *cur = TRACE_SEG(x, y, d);
						strong += (*cur & 4) != 0;
						*cur |= 2;
						x += ddx[d];
						y += ddy[d];
						pts[n++] = (trace_pt_t){ (float)x, (float)y };
						if (x == cx && y == cy) {
							closed = true;
							break;
						}
						int nd = 0, next = -1;
						for (int k = 0; k < 4; k++) {
							uint8_t *q = TRACE_SEG(x, y, k);
							if (q && (*q & 1)) {
								nd++;
								if ((*q & 3) == 1) {
									next = k;
								}
							}
						}
						if (nd != 2 || next < 0 || (size_t)n + 2 >= cap) {
							end_deg = nd;
							break;
						}
						d = next;
					}
					// STRONG AND WEAK (18 Nov; Altima's DANGER board came out
					// as dashes): a segment is strong where the colour steps
					// by the full amount, weak where the regions differ but
					// faintly. A path is drawn whole when a quarter of it is
					// strong - so a letter's outline is not broken where its
					// edge softens - and not at all when it is faint
					// throughout, which is the shading's noise.
					if (strong * 4 >= n - 1) {
						strokes += trace_path(dist, w, h, pts, n, closed, deg == 1 || end_deg == 1, keep, stack);
					}
				}
			}
		}
	}
	#undef TRACE_SEG
	free(stack);
	free(keep);
	free(pts);
	return strokes;
}

static void contour_build(rgba_t *px, uint32_t w, uint32_t h, uint32_t salt) {
	size_t n = (size_t)w * h;
	float *img = contour_blurred(px, w, h, 2);
	uint8_t *label = malloc(n);
	// TRACED (18 Nov, after Altima's DANGER board lost its lettering): the
	// picture's full detail - three brightness levels, no majority filter,
	// the original 0.10 step - with only the speckle merged away (regions
	// under n/2400 texels, 6 at least). The two-level, filtered labels of the
	// chamfer's clean mode wiped a dim sign on a dark ground almost bare, and
	// the staircases and doubled lines they were for are the tracer's to
	// remove anyway.
	bool tracing = contour_clean && contour_trace;
	float contrast = contour_labels(img, n, label, contour_clean && !tracing ? 2 : 3);
	if (tracing) {
		contour_clean_labels(label, w, h, max(6, (int)(n / 2400)), 0);
		contour_step_min = 0.10f;
	}
	else if (contour_clean) {
		contour_clean_labels(label, w, h, max(10, (int)(n / 1200)), 2);
		contour_step_min = 0.18f;
	}
	float *dist = malloc(sizeof(float) * n);
	bool flat = contrast < 0.05f;
	const float far = CONTOUR_REACH * 4.0f;
	// The dominant hue: the class holding most colour.
	double hist[7] = { 0 };
	for (size_t i = 0; i < n; i++) {
		const float *c = &img[i * 3];
		int k = contour_class(c);
		if (k) {
			float mx = fmaxf(c[0], fmaxf(c[1], c[2])), mn = fminf(c[0], fminf(c[1], c[2]));
			hist[k] += (mx - mn) * mx;
		}
	}
	int dom = 0;
	for (int k = 1; k < 7; k++) {
		if (hist[k] > 0.01 * (double)n && (dom == 0 || hist[k] > hist[dom])) {
			dom = k;
		}
	}
	static const float neon[6] = { 3.0f, 5.0f, 1.0f, 2.2f, 0.5f, 3.8f };   // cyan, magenta, yellow, green, orange, blue
	float base_h = dom ? (float)((dom - 1) % 6) : neon[salt % 6];
	bool trace = contour_clean && contour_trace;
	uint8_t *ev = trace ? calloc((size_t)(w + 1) * h, 1) : NULL, *eh = trace ? calloc((size_t)w * (h + 1), 1) : NULL;
	for (uint32_t y = 0; y < h; y++) {
		for (uint32_t x = 0; x < w; x++) {
			size_t i = (size_t)y * w + x;
			bool right = false, down = false;
			if (!flat && x + 1 < w) { right |= contour_step(img, label, i, i + 1); }
			if (!flat && y + 1 < h) { down |= contour_step(img, label, i, i + w); }
			// Clean: the picture's own silhouette (its alpha crossing a half)
			// always kept.
			// (Not when tracing: on Altima's distance boards and Mega Mall's
			// shop fronts it drew combs and solid blocks along dithered alpha.)
			if (contour_clean && !trace && x + 1 < w) { right |= (px[i].a >= 128) != (px[i + 1].a >= 128); }
			if (contour_clean && !trace && y + 1 < h) { down |= (px[i].a >= 128) != (px[i + w].a >= 128); }
			dist[i] = (right || down) && !trace ? 0.0f : far;
			if (trace) {
				// Weak: the labels differ and the colour steps a little.
				contour_step_min = 0.03f;
				bool wr = !flat && x + 1 < w && contour_step(img, label, i, i + 1);
				bool wd = !flat && y + 1 < h && contour_step(img, label, i, i + w);
				contour_step_min = 0.10f;
				ev[(size_t)y * (w + 1) + x + 1] = right ? 5 : wr ? 1 : 0;
				eh[(size_t)(y + 1) * w + x] = down ? 5 : wd ? 1 : 0;
			}
		}
	}
	if (trace) {
		trace_contours(dist, w, h, ev, eh);
		free(ev);
		free(eh);
	}
	// A two-pass chamfer distance (the traced field is exact already, and the
	// passes cannot lower it).
	for (uint32_t y = 0; y < h; y++) {
		for (uint32_t x = 0; x < w; x++) {
			size_t i = (size_t)y * w + x;
			float d = dist[i];
			if (x > 0) { d = fminf(d, dist[i - 1] + 1.0f); }
			if (y > 0) { d = fminf(d, dist[i - w] + 1.0f); }
			if (x > 0 && y > 0) { d = fminf(d, dist[i - w - 1] + 1.4142f); }
			if (x + 1 < w && y > 0) { d = fminf(d, dist[i - w + 1] + 1.4142f); }
			dist[i] = d;
		}
	}
	for (uint32_t y = h; y-- > 0;) {
		for (uint32_t x = w; x-- > 0;) {
			size_t i = (size_t)y * w + x;
			float d = dist[i];
			if (x + 1 < w) { d = fminf(d, dist[i + 1] + 1.0f); }
			if (y + 1 < h) { d = fminf(d, dist[i + w] + 1.0f); }
			if (x + 1 < w && y + 1 < h) { d = fminf(d, dist[i + w + 1] + 1.4142f); }
			if (x > 0 && y + 1 < h) { d = fminf(d, dist[i + w - 1] + 1.4142f); }
			dist[i] = d;
		}
	}
	for (size_t i = 0; i < n; i++) {
		float v[3];
		contour_vivid(contour_class(&img[i * 3]) ? contour_hue(&img[i * 3]) : base_h, v);
		px[i] = rgba((uint8_t)(255.0f * v[0]), (uint8_t)(255.0f * v[1]), (uint8_t)(255.0f * v[2]),
			(uint8_t)(255.0f * (1.0f - fminf(dist[i], CONTOUR_REACH) / CONTOUR_REACH)));
	}
	free(dist);
	free(label);
	free(img);
	contour_step_min = 0.10f;
}

// A texture offered as signage (scene.c): kept if its picture reads as one.
bool render_metal_texture_mark_sign(uint16_t texture_index, int hint) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	if (art_upscale_enabled || !poster_contours) {
		return false;
	}
	if (texture_has_hi[texture_index]) {
		return true;
	}
	render_texture_t *t = &textures[texture_index];
	uint32_t sw = t->size.x, sh = t->size.y;
	if (sw == 0 || sh == 0) {
		return false;
	}
	rgba_t *src = malloc(sizeof(rgba_t) * sw * sh);
	[atlas_texture getBytes:src bytesPerRow:sw * sizeof(rgba_t)
	             fromRegion:MTLRegionMake2D(t->offset.x, t->offset.y, sw, sh) mipmapLevel:0];
	bool sign = contour_is_sign(src, sw, sh, hint);
	free(src);
	if (!sign) {
		return false;
	}
	render_metal_texture_mark_hi(texture_index, 3);
	return texture_has_hi[texture_index];
}

static void render_metal_texture_mark_hi(uint16_t texture_index, uint8_t kind) {
	if (texture_has_hi[texture_index] || kind == 0) {
		return;
	}
	texture_hi_kind[texture_index] = kind;
	render_texture_t *src_t = &textures[texture_index];
	uint32_t sw = src_t->size.x, sh = src_t->size.y;
	if (sw == 0 || sh == 0) {
		return;
	}
	rgba_t *src = malloc(sizeof(rgba_t) * sw * sh);
	[atlas_texture getBytes:src
	            bytesPerRow:sw * sizeof(rgba_t)
	             fromRegion:MTLRegionMake2D(src_t->offset.x, src_t->offset.y, sw, sh)
	            mipmapLevel:0];
	uint32_t tw = sw * XBR_SCALE, th = sh * XBR_SCALE;
	rgba_t *pixels = malloc(sizeof(rgba_t) * tw * th);
	xbr_upscale(src, sw, sh, pixels);
	free(src);
	if (kind == 3) {
		// A contour copy is kept at TWICE the texture's size, not four times:
		// a distance field reads well at half the resolution, and at four
		// times Mega Mall's signs overflowed the second atlas (twelve
		// refused). The xBR picture halved, then its contours.
		tw = sw * 2;
		th = sh * 2;
		for (uint32_t y = 0; y < th; y++) {
			for (uint32_t x = 0; x < tw; x++) {
				const rgba_t *q = &pixels[(size_t)(y * 2) * (sw * XBR_SCALE) + x * 2];
				const rgba_t *r = q + sw * XBR_SCALE;
				pixels[(size_t)y * tw + x] = rgba((q[0].r + q[1].r + r[0].r + r[1].r) / 4, (q[0].g + q[1].g + r[0].g + r[1].g) / 4,
					(q[0].b + q[1].b + r[0].b + r[1].b) / 4, (q[0].a + q[1].a + r[0].a + r[1].a) / 4);
			}
		}
		contour_build(pixels, tw, th, texture_index);
	}

	uint32_t bw = tw + ATLAS_BORDER * 2;
	uint32_t bh = th + ATLAS_BORDER * 2;
	uint32_t grid_width = (bw + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_height = (bh + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_x = 0;
	uint32_t grid_y = ATLAS_ROWS - grid_height + 1;
	for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
		if (atlas_hi_map[cx] >= grid_y) {
			continue;
		}
		uint32_t cy = atlas_hi_map[cx];
		bool is_best = true;
		for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
			if (atlas_hi_map[bx] >= grid_y) {
				is_best = false;
				cx = bx;
				break;
			}
			if (atlas_hi_map[bx] > cy) {
				cy = atlas_hi_map[bx];
			}
		}
		if (is_best) {
			grid_y = cy;
			grid_x = cx;
		}
	}
	if (grid_y + grid_height > ATLAS_ROWS) {
		// Out of room: the texture keeps its 1995 texels rather than the game
		// dying over a cosmetic copy.
		printf("render: the interface atlas is full, texture %d keeps its texels\n", texture_index);
		free(pixels);
		return;
	}
	for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
		atlas_hi_map[cx] = grid_y + grid_height;
	}

	rgba_t *pb = malloc(sizeof(rgba_t) * bw * bh);
	for (uint32_t y = 0; y < bh; y++) {
		int32_t sy = clamp((int32_t)y - ATLAS_BORDER, 0, (int32_t)th - 1);
		for (uint32_t x = 0; x < bw; x++) {
			int32_t sx = clamp((int32_t)x - ATLAS_BORDER, 0, (int32_t)tw - 1);
			pb[y * bw + x] = pixels[sy * tw + sx];
		}
	}
	uint32_t x = grid_x * ATLAS_GRID;
	uint32_t y = grid_y * ATLAS_GRID;
	[atlas_hi replaceRegion:MTLRegionMake2D(x, y, bw, bh)
	            mipmapLevel:0
	              withBytes:pb
	            bytesPerRow:bw * sizeof(rgba_t)];
	free(pb);
	free(pixels);

	textures_hi[texture_index] = (render_texture_t){ {x + ATLAS_BORDER, y + ATLAS_BORDER}, {tw, th} };
	texture_has_hi[texture_index] = true;
	atlas_hi_dirty = true;
}

uint16_t render_metal_textures_len(void) {
	return textures_len;
}

int render_metal_scene_lines(void) {
	return recon_this_frame ? scene_size.y : backbuffer_size.y;
}

int render_metal_atlas_free(void) {
	int cells = 0;
	for (int cx = 0; cx < ATLAS_SIZE; cx++) {
		cells += ATLAS_ROWS - (int)min(atlas_map[cx], (uint32_t)ATLAS_ROWS);
	}
	return cells;
}

// Whether the atlas could still take these textures, in this order, after
// what it holds now: the allocator's own search run on a copy of the skyline.
// A count of free cells cannot answer that (render_atlas_free): what is left
// near the end is a band along the top a few rows high, and a 256-texel
// sheet, nine cells square, does not fit in it however many cells it holds.
// `sizes` is n pairs of width and height in texels.
bool render_metal_atlas_fits(const uint16_t *sizes, int n) {
	uint32_t map[ATLAS_SIZE];
	memcpy(map, atlas_map, sizeof(map));
	for (int i = 0; i < n; i++) {
		uint32_t grid_width = (sizes[i * 2] + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (sizes[i * 2 + 1] + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_x = 0;
		uint32_t grid_y = ATLAS_ROWS - grid_height + 1;
		for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
			if (map[cx] >= grid_y) {
				continue;
			}
			uint32_t cy = map[cx];
			bool is_best = true;
			for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
				if (map[bx] >= grid_y) {
					is_best = false;
					cx = bx;
					break;
				}
				if (map[bx] > cy) {
					cy = map[bx];
				}
			}
			if (is_best) {
				grid_y = cy;
				grid_x = cx;
			}
		}
		if (grid_y + grid_height > ATLAS_ROWS) {
			return false;
		}
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			map[cx] = grid_y + grid_height;
		}
	}
	return true;
}

void render_metal_textures_reset(uint16_t len) {
	error_if(len > textures_len, "Invalid texture reset len %d >= %d", len, textures_len);
	render_metal_flush();

	// The upscaled copies of anything dropped go with it, and the second
	// atlas's map is replayed from what survives, as the first one's is below.
	for (uint32_t i = len; i < textures_len; i++) {
		texture_has_hi[i] = false;
	}
	clear(atlas_hi_map);
	for (uint32_t i = 0; i < len; i++) {
		if (!texture_has_hi[i]) {
			continue;
		}
		uint32_t grid_x = (textures_hi[i].offset.x - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_y = (textures_hi[i].offset.y - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_width = (textures_hi[i].size.x + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (textures_hi[i].size.y + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			atlas_hi_map[cx] = grid_y + grid_height;
		}
	}

	textures_len = len;
	clear(atlas_map);

	if (len == 0) {
		rgba_t white_pixels[4] = {
			rgba(128,128,128,255), rgba(128,128,128,255),
			rgba(128,128,128,255), rgba(128,128,128,255)
		};
		RENDER_NO_TEXTURE = render_metal_texture_create(2, 2, white_pixels);
		return;
	}

	// Replay every grid insertion up to the reset length, exactly as the GL arm
	// does: the atlas map is a running high-water line per column and cannot be
	// rebuilt any other way.
	for (uint32_t i = 0; i < textures_len; i++) {
		uint32_t grid_x = (textures[i].offset.x - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_y = (textures[i].offset.y - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_width = (textures[i].size.x + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (textures[i].size.y + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			atlas_map[cx] = grid_y + grid_height;
		}
	}
}

void render_metal_textures_dump(const char *path) {
	rgba_t *pixels = malloc(sizeof(rgba_t) * ATLAS_PIXELS * ATLAS_PIXELS_H);
	[atlas_texture getBytes:pixels
	            bytesPerRow:ATLAS_PIXELS * sizeof(rgba_t)
	             fromRegion:MTLRegionMake2D(0, 0, ATLAS_PIXELS, ATLAS_PIXELS_H)
	            mipmapLevel:0];
	stbi_write_png(path, ATLAS_PIXELS, ATLAS_PIXELS_H, 4, pixels, 0);
	// And the interface art's upscaled atlas beside it, as <path>-hi.png.
	{
		char hi_path[512];
		snprintf(hi_path, sizeof(hi_path), "%s-hi.png", path);
		[atlas_hi getBytes:pixels
		       bytesPerRow:ATLAS_PIXELS * sizeof(rgba_t)
		        fromRegion:MTLRegionMake2D(0, 0, ATLAS_PIXELS, ATLAS_PIXELS_H)
		       mipmapLevel:0];
		stbi_write_png(hi_path, ATLAS_PIXELS, ATLAS_PIXELS_H, 4, pixels, 0);
	}
	free(pixels);

	// The layout beside it - one line per id, "id x y w h" - so a texture the
	// usage histogram names can be found in the picture.
	char layout[512];
	snprintf(layout, sizeof(layout), "%s.txt", path);
	FILE *f = fopen(layout, "w");
	if (f) {
		for (uint32_t i = 0; i < textures_len; i++) {
			fprintf(f, "%u %d %d %d %d\n", i, textures[i].offset.x, textures[i].offset.y, textures[i].size.x, textures[i].size.y);
		}
		fclose(f);
	}
}


// ---------------------------------------------------------------------------
// screenshot
//
// Reads the offscreen backbuffer, not the drawable - the same choice the GL arm
// makes, and the reason the drawable can stay framebufferOnly. NOT row-flipped:
// render_gl_screenshot flips because GL's row 0 is the bottom of the picture,
// and Metal's row 0 is the top.

// WIPEOUT_BLACK_WATCH (harness only, "@watch:<tag>"): the frame just drawn,
// read back and tested for a large block of pure black - a rectangle a screen
// recording catches one frame in thousands of. A block found is saved.
static void render_metal_black_watch(const char *tag) {
	static int found = 0, frame = 0;
	frame++;
	int width = backbuffer_size.x, height = backbuffer_size.y;
	bool half = bb_format() == MTLPixelFormatRGBA16Float;
	NSUInteger stride = width * (half ? 8 : 4);
	static id<MTLBuffer> buf = nil;
	if (!buf || buf.length != stride * height) {
		buf = [mtl_device newBufferWithLength:stride * height options:MTLResourceStorageModeShared];
	}
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:backbuffer_texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
	           sourceSize:MTLSizeMake(width, height, 1) toBuffer:buf destinationOffset:0
	    destinationBytesPerRow:stride destinationBytesPerImage:stride * height];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	enum { W = 64, H = 36 };
	bool black[H][W];
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const uint8_t *p = (const uint8_t *)buf.contents + (size_t)(y * height / H + height / (2 * H)) * stride
				+ (size_t)(x * width / W + width / (2 * W)) * (half ? 8 : 4);
			if (half) {
				const __fp16 *h = (const __fp16 *)p;
				black[y][x] = !(h[0] > 0.004f || h[1] > 0.004f || h[2] > 0.004f);
			}
			else {
				black[y][x] = p[0] <= 1 && p[1] <= 1 && p[2] <= 1;
			}
		}
	}
	// A RECTANGLE: at least eight rows in a row whose black run has the same
	// left and right ends (within a cell), at least a fifth of the width,
	// with something brighter just outside it - a dark tunnel is black too,
	// but its edges wander.
	int best = 0, bx0 = 0, bx1 = 0, by0 = 0, run = 0, rl = -9, rr = -9;
	#define WATCH_LUMA(x, y) ((int)((const uint8_t *)buf.contents + (size_t)((y) * height / H + height / (2 * H)) * stride + (size_t)((x) * width / W + width / (2 * W)) * 4)[1])
	for (int y = 0; y < H; y++) {
		int l = -1, r = -1, bl = -1, br = -1;
		for (int x = 0; x <= W; x++) {
			bool b = x < W && black[y][x];
			if (b && l < 0) { l = x; }
			if (!b && l >= 0) {
				r = x;
				if (r - l > br - bl) { bl = l; br = r; }
				l = -1;
			}
		}
		bool ok = br - bl >= 12 && bl > 0 && br < W && (half || WATCH_LUMA(bl - 1, y) > 12 || WATCH_LUMA(br, y) > 12);
		if (ok && abs(bl - rl) <= 1 && abs(br - rr) <= 1) {
			run++;
		}
		else {
			run = ok ? 1 : 0;
			rl = bl;
			rr = br;
		}
		if (run > best) {
			best = run;
			bx0 = bl;
			bx1 = br;
			by0 = y - run + 1;
		}
	}
	if (best >= 8 && found < 40) {
		found++;
		printf("blackwatch: frame %d block x %d-%d y %d rows %d (of %dx%d cells) race %.3f\n", frame, bx0, bx1, by0, best, W, H, system_time());
		char path[512];
		snprintf(path, sizeof(path), "%s-%05d.png", tag, frame);
		render_metal_screenshot(path);
	}
}

void render_metal_screenshot(const char *path) {
	if (strncmp(path, "@watch:", 7) == 0) {
		render_metal_black_watch(path + 7);
		return;
	}
	int width = backbuffer_size.x;
	int height = backbuffer_size.y;
	bool half = bb_format() == MTLPixelFormatRGBA16Float;
	NSUInteger stride = width * (half ? 8 : sizeof(rgba_t));

	// The backbuffer is Private, so it is blitted into a Shared buffer rather
	// than read directly. One command buffer, waited on: a screenshot is a
	// capture-harness operation and never happens in a measured frame.
	id<MTLBuffer> buf = [mtl_device newBufferWithLength:stride * height options:MTLResourceStorageModeShared];
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:backbuffer_texture sourceSlice:0 sourceLevel:0
	         sourceOrigin:MTLOriginMake(0, 0, 0)
	           sourceSize:MTLSizeMake(width, height, 1)
	             toBuffer:buf destinationOffset:0
	    destinationBytesPerRow:stride destinationBytesPerImage:stride * height];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];

	// The backbuffer is BGRA8Unorm and stbi_write_png wants RGBA, so the two
	// outer channels are swapped on the way out. In an HDR window it is
	// half-float RGBA, display-encoded: the PNG keeps what an SDR screen would
	// show (clipped at white), and WIPEOUT_HDR_STATS reports what lay above it.
	uint8_t *src = (uint8_t *)buf.contents;
	uint8_t *rgba = malloc((size_t)width * height * 4);
	if (half) {
		const __fp16 *h = (const __fp16 *)src;
		int above = 0, wide = 0;
		float top = 0.0f, low = 0.0f;
		for (int i = 0; i < width * height; i++) {
			float m = 0.0f, n = 0.0f;
			for (int k = 0; k < 4; k++) {
				float v = (float)h[i * 4 + k];
				if (k < 3) {
					m = fmaxf(m, v);
					n = fminf(n, v);
				}
				rgba[i * 4 + k] = (uint8_t)(fminf(fmaxf(v, 0.0f), 1.0f) * 255.0f + 0.5f);
			}
			above += m > 1.0f;
			top = fmaxf(top, m);
			// Outside the sRGB gamut (WIDE COLOUR): a component below zero,
			// past the half-float's rounding of a black.
			wide += n < -0.5f / 255.0f;
			low = fminf(low, n);
		}
		printf("hdr: %s - %.3f%% of pixels above SDR white, brightest %.2fx (encoded), headroom %.2f; "
			"%.3f%% outside sRGB, lowest component %.3f (encoded)\n",
			path, 100.0 * above / (double)(width * height), top, platform_metal_edr_headroom(),
			100.0 * wide / (double)(width * height), low);
		stbi_write_png(path, width, height, 4, rgba, 0);
		free(rgba);
		return;
	}
	for (int i = 0; i < width * height; i++) {
		rgba[i * 4 + 0] = src[i * 4 + 2];
		rgba[i * 4 + 1] = src[i * 4 + 1];
		rgba[i * 4 + 2] = src[i * 4 + 0];
		rgba[i * 4 + 3] = src[i * 4 + 3];
	}
	stbi_write_png(path, width, height, 4, rgba, 0);
	free(rgba);
}


// ---------------------------------------------------------------------------
// the effect toggles
//
// Still no-ops. The post chain - bloom, SSAO, the colour grade, the haze, the
// light shafts, the speed smear - reads a depth buffer and a captured sky and
// composites through ping-pong buffers that this arm has no reason to build
// until there is HDR lighting to composite. They arrive in M3.
//
// Deliberately no-ops rather than die(): the game calls them from the menus and
// from race.c whether or not anything is switched on, and the slice's claim is
// that the whole game can be walked through end to end on this arm.
//
// render_metal_set_light_debug is the exception - mode 1, 2 and 3 are wired
// into the shader already, because they are how geometry work is judged at all
// (CLAUDE.md) and the ship lighting they inspect IS live here.

void render_metal_set_post_effect(render_post_effect_t post) { (void)post; }
void render_metal_set_enhanced(bool enabled) { (void)enabled; }
void render_metal_set_bloom(bool enabled) { (void)enabled; }
void render_metal_set_emissive(bool enabled) { (void)enabled; }
void render_metal_set_ssao(bool enabled) { (void)enabled; }
void render_metal_set_fog(bool enabled) { (void)enabled; }
void render_metal_capture_sky(void) {}
void render_metal_set_fog_gate(float open) { fog_gate_open = open; }
// THE LOADING SCREEN (14 Oct). The author: "we see the stock for a second or so, and
// then the remaster kicks in". Two things made that second: the seam signal
// is one frame stale, so a race's FIRST frame was always CLASSIC; and the
// irradiance volume bakes inside the first photoreal frame (gi_bake_now,
// ~0.8 s), so that stock frame sat on the screen for the whole bake. Now
// game.c draws a loading frame before the race loads, race_init ends with
// this, and the first race frame is photoreal - with the bake inside it, so
// the loading frame is what the screen shows until the race's own first
// frame is complete.
void render_metal_race_loaded(void) {
	// Applied at the END of this frame, where the stale signal is written:
	// set here directly it was overwritten there, and the first race frame
	// stayed stock (measured on the first captures).
	race_loaded_hint = true;
}
// The photoreal far fade (game_shade): into the sky, opaque, or - off - the
// stock alpha fade, which is the A/B control and the same switch the GL arm
// reads for the same choice.
void render_metal_set_sky_fade(bool enabled) { sky_fade_enabled = enabled; }
void render_metal_set_sky_blur(float rows) { (void)rows; }
void render_metal_set_speed_fx(bool enabled) { (void)enabled; }
void render_metal_set_speed_override(float amount) { (void)amount; }
void render_metal_set_light_shafts(bool enabled) { (void)enabled; }
void render_metal_set_light_shaft_source(vec2_t screen_uv, float amount) { (void)screen_uv; (void)amount; }
void render_metal_set_shaft_override(float amount) { (void)amount; }
void render_metal_set_ssao_debug(bool enabled) { (void)enabled; }

void render_metal_set_ship_lighting(bool enabled) {
	render_metal_flush();
	uniforms.camera_pos[3] = enabled ? 1.0f : 0.0f;
}

void render_metal_set_light_debug(int mode) {
	render_metal_flush();
	uniforms.debug[0] = (float)mode;
}

void render_metal_set_reconstruction_auto(void) {
	if (recon_chosen) {
		recon_history_reset = true;
	}
	recon_chosen = false;
	recon_wanted = RENDER_RECON_SPATIAL;
}

void render_metal_set_reconstruction(render_recon_t mode) {
	if (mode < 0 || mode >= NUM_RENDER_RECON) {
		return;
	}
	// Refuse a mode whose scaler this device would not mint, rather than
	// accepting it and quietly running NATIVE: the debug key would then cycle
	// through a setting that never engages, and the readout would claim a
	// reconstruction that is not happening.
	if (mode == RENDER_RECON_TEMPORAL && !temporal_scaler) {
		printf("metal: no temporal scaler on this device, staying on %s\n", render_reconstruction_name());
		return;
	}
	if (mode == RENDER_RECON_SPATIAL && !spatial_scaler) {
		printf("metal: no spatial scaler on this device, staying on %s\n", render_reconstruction_name());
		return;
	}
	if (mode != recon_wanted) {
		// A mode change invalidates whatever history was accumulated under the
		// old one, and so does arriving at TEMPORAL fresh.
		recon_history_reset = true;
	}
	recon_chosen = true;
	recon_wanted = mode;
}

void render_metal_debug_remint_scalers(void) {
	// Deliberately against the rule. The gate is that a run which does this
	// mid-race still produces byte-identical standings: the scaler's creation
	// re-seeds libc rand(), and this fork's simulation draws from its own PCG32
	// precisely so that cannot reach the race (CLAUDE.md).
	printf("metal: REMINTING scalers mid-race on purpose (WIPEOUT_MFX_CREATE_AT)\n");
	render_metal_create_scalers();
}

render_recon_t render_metal_reconstruction(void) {
	return recon_wanted;
}

float render_metal_edr_headroom(void) {
	return platform_metal_edr_headroom();
}

float render_metal_gpu_time_ms(void) {
	os_unfair_lock_lock(&gpu_lock);
	double ms = gpu_frames ? gpu_ms_recent : 0.0;
	os_unfair_lock_unlock(&gpu_lock);
	return (float)ms;
}


// ---------------------------------------------------------------------------

// The Metal arm of the render.h interface. Generated from the one list in
// render_api.h, so an entry point added there and not defined here fails to
// compile rather than leaving a NULL to be called mid-frame.
#define RENDER_API_METAL_ENTRY(NAME, RET, PARAMS, ARGS)  .NAME = render_metal_##NAME,
#define RENDER_API_METAL_ENTRY_V(NAME, PARAMS, ARGS)     .NAME = render_metal_##NAME,
const render_api_t render_api_metal = {
	RENDER_API_LIST(RENDER_API_METAL_ENTRY, RENDER_API_METAL_ENTRY_V)
};
#undef RENDER_API_METAL_ENTRY
#undef RENDER_API_METAL_ENTRY_V
