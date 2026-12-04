#include "content.h"
#include "game.h"
#include "particle.h"
#include "image.h"
#include "../render.h"
#include "../utils.h"
#include "../autopilot.h"
#include "race.h"

// FUN'S CARTOON LOOKS (FUN_MODE.md 4.6; the author, 29 Nov: "two or three distinct
// options for this cartoon look", then his picks of which three and a night
// that is "lifted and colourful"). Each is the CINEMATIC tier restyled, by the
// RULES and not by the save: the circuit's own grade multiplied, the finished
// picture treated (render_set_cartoon), the exposure and the glow moved.
//   BOLD   bold and bright: colour pushed hard, shadows opened, a light
//          stepping of the shading.
//   INK    comic ink: the picture in five flat bands with a dark line at
//          every silhouette and crease.
//   TOY    toy / pastel: soft, pale and low in contrast, a little glow.
// The night of all three is exposed two stops over a CINEMATIC night, keeps
// most of its colour (the day-for-night grade at a third) and has half as
// much moonlit fill again. PROVISIONAL numbers: the author picks from the sheets.
// WIPEOUT_FUN_LOOK=1-3 chooses one of those, 5 COMIC (the default); WIPEOUT_FUN_CARTOON=saturation,contrast,
// bands,mix replaces a look's first four numbers.
typedef struct {
	const char *name;
	float saturation, contrast;   // times the circuit's grade's
	float shadow[3];              // times its shadow tint, r g b (over 1 opens the shade)
	float bands, mix, ink, ink_width, pastel;
	float ev_day, ev_night;       // added to the exposure (negative is brighter)
	float glow;                   // times the circuit's glow
	float night_grade, night_fill;
	float day_fill, mip, rim;     // render.h, RENDER_CARTOON_DAY_FILL, _MIP, _RIM
	bool sky;                     // its own sky: clean air and fat cumulus (content_set_fun_look)
} fun_look_t;
#define FUN_LOOKS 6
static const fun_look_t fun_looks[FUN_LOOKS] = {
	{.name = "BOLD", .saturation = 1.70f, .contrast = 1.12f, .shadow = {1.4f, 1.4f, 1.4f}, .bands = 12, .mix = 0.5f,
		.ev_day = -0.45f, .ev_night = -2.0f, .glow = 1.0f, .night_grade = 0.35f, .night_fill = 1.5f},
	{.name = "INK", .saturation = 1.30f, .contrast = 1.05f, .shadow = {1.15f, 1.15f, 1.15f}, .bands = 5, .mix = 1.0f, .ink = 1.0f, .ink_width = 2.0f,
		.ev_day = -0.20f, .ev_night = -2.0f, .glow = 0.8f, .night_grade = 0.35f, .night_fill = 1.5f},
	// (TOY first lifted a fifth toward white at 0.9 saturation and read as
	// fog: a pastel is a BRIGHT colour, so it is brighter and keeps its hue.)
	{.name = "TOY", .saturation = 1.20f, .contrast = 0.84f, .shadow = {1.5f, 1.5f, 1.5f}, .pastel = 0.13f,
		.ev_day = -0.70f, .ev_night = -2.4f, .glow = 1.4f, .night_grade = 0.30f, .night_fill = 1.6f},
	// COMIC (The author's pick from the first sheets, 29 Nov: "a mix of bold and ink
	// ... smoother lines for ink, and not such a heavy obscuring black but i
	// quite like the posterisation ... bold ever so lightly toned down - see
	// how it kills the THEY'RE HERE text on Altima"): BOLD's colour and tone a
	// step back, INK's bands, and the ink as a soft dark line, not a black one.
	// (The ink first came out at 0.62 and one texel: too faint to read at
	// native size. Its reach is in output pixels now.)
	{.name = "COMIC", .saturation = 1.48f, .contrast = 1.08f, .shadow = {1.3f, 1.3f, 1.3f}, .bands = 6, .mix = 0.9f, .ink = 0.85f, .ink_width = 1.6f,
		.ev_day = -0.30f, .ev_night = -1.5f, .glow = 0.9f, .night_grade = 0.35f, .night_fill = 1.5f},
	// POP (the author, 29 Nov, of what a console kart racer's look is made of:
	// coloured shadows, a clean sky with fat clouds, colour before texture, a
	// rim of light on the ships, and "happy to reconsider ink"). COMIC's
	// colour with: the shade opened and turned blue-violet (the grade's
	// shadow tint, and half as much sky light again in the shade), the
	// scene's textures a step and a half softer, a rim of light inside each
	// ship's outline, its own sky, and NO ink line.
	{.name = "POP", .saturation = 1.50f, .contrast = 1.06f, .shadow = {1.25f, 1.40f, 2.00f}, .bands = 8, .mix = 0.7f,
		.ev_day = -0.35f, .ev_night = -1.6f, .glow = 1.1f, .night_grade = 0.35f, .night_fill = 1.6f,
		.day_fill = 1.5f, .mip = 1.5f, .rim = 0.6f, .sky = true},
	// POP INK: POP with COMIC's line at a little over half strength, to judge
	// the two side by side.
	{.name = "POP INK", .saturation = 1.50f, .contrast = 1.06f, .shadow = {1.25f, 1.40f, 2.00f}, .bands = 8, .mix = 0.7f, .ink = 0.5f, .ink_width = 1.6f,
		.ev_day = -0.35f, .ev_night = -1.6f, .glow = 1.1f, .night_grade = 0.35f, .night_fill = 1.6f,
		.day_fill = 1.5f, .mip = 1.5f, .rim = 0.6f, .sky = true},
};
#define FUN_LOOK_DEFAULT 5   // POP INK (the author, 29 Nov, of the POP sheets: "POP with light ink line"); COMIC is 3, POP without ink 4

static const fun_look_t *fun_look_now(void) {
	int index = autopilot_fun_look(FUN_LOOK_DEFAULT);
	return (race_fun_rules() && !save.vector_look && index >= 0) ? &fun_looks[clamp(index, 0, FUN_LOOKS - 1)] : NULL;
}

bool content_fun_cartoon(void) {
	return fun_look_now() != NULL && render_photoreal();
}

// FUN's CARTOON ROAD (FUN_TRACK_SURFACE.md; the author's picks, 30 Nov: a deck
// colour per circuit, the 1995 markings only, painted arrows, kerbs and
// studs in the circuit's colours). Linear albedo, by race_track_id(): the
// deck mid-dark so markings and arrows read on it; the kerb a saturated
// colour and a light one. WIPEOUT_FUN_ROAD=0 keeps the photoreal road.
typedef struct { float deck[3], kerb_a[3], kerb_b[3]; } fun_road_t;
static const fun_road_t fun_roads[23] = {
	// WipEout: Altima, Karbonis, Terramax, Korodera, Arridos, Silverstream, Firestar
	{ {0.085f, 0.105f, 0.165f}, {0.08f, 0.25f, 0.75f}, {0.80f, 0.80f, 0.82f} },   // slate blue; blue and white
	{ {0.110f, 0.120f, 0.100f}, {0.72f, 0.06f, 0.05f}, {0.82f, 0.80f, 0.76f} },   // moss grey; red and white
	{ {0.090f, 0.100f, 0.115f}, {0.10f, 0.55f, 0.15f}, {0.82f, 0.82f, 0.80f} },   // charcoal; green and white
	{ {0.110f, 0.080f, 0.060f}, {0.80f, 0.60f, 0.04f}, {0.05f, 0.05f, 0.05f} },   // soot brown; yellow and black
	{ {0.200f, 0.160f, 0.115f}, {0.75f, 0.10f, 0.05f}, {0.85f, 0.70f, 0.20f} },   // warm sand-grey; red and yellow
	{ {0.150f, 0.180f, 0.230f}, {0.05f, 0.40f, 0.80f}, {0.86f, 0.88f, 0.90f} },   // ice blue-grey; blue and white
	{ {0.170f, 0.085f, 0.060f}, {0.85f, 0.35f, 0.04f}, {0.06f, 0.05f, 0.05f} },   // rust; orange and black
	// 2097: Talon's Reach, Sagarmatha, Valparaiso, Phenitia Park, Gare d'Europa, Odessa Keys, Vostok Island, Spilskinanke
	{ {0.090f, 0.075f, 0.110f}, {0.55f, 0.08f, 0.70f}, {0.82f, 0.80f, 0.84f} },
	{ {0.140f, 0.150f, 0.170f}, {0.06f, 0.45f, 0.55f}, {0.86f, 0.86f, 0.88f} },
	{ {0.120f, 0.105f, 0.075f}, {0.10f, 0.50f, 0.12f}, {0.85f, 0.65f, 0.10f} },
	{ {0.100f, 0.120f, 0.090f}, {0.75f, 0.30f, 0.05f}, {0.84f, 0.82f, 0.78f} },
	{ {0.080f, 0.080f, 0.100f}, {0.75f, 0.05f, 0.10f}, {0.80f, 0.80f, 0.82f} },
	{ {0.095f, 0.085f, 0.080f}, {0.70f, 0.08f, 0.06f}, {0.10f, 0.20f, 0.60f} },
	{ {0.090f, 0.110f, 0.120f}, {0.05f, 0.50f, 0.45f}, {0.84f, 0.84f, 0.86f} },
	{ {0.110f, 0.090f, 0.120f}, {0.80f, 0.40f, 0.05f}, {0.30f, 0.08f, 0.55f} },
	// WipEout 3
	{ {0.090f, 0.110f, 0.140f}, {0.05f, 0.45f, 0.70f}, {0.84f, 0.84f, 0.86f} },
	{ {0.100f, 0.100f, 0.105f}, {0.75f, 0.06f, 0.30f}, {0.84f, 0.82f, 0.84f} },
	{ {0.120f, 0.100f, 0.080f}, {0.80f, 0.55f, 0.04f}, {0.08f, 0.08f, 0.08f} },
	{ {0.085f, 0.095f, 0.120f}, {0.70f, 0.10f, 0.05f}, {0.82f, 0.82f, 0.84f} },
	{ {0.100f, 0.115f, 0.100f}, {0.10f, 0.55f, 0.20f}, {0.84f, 0.84f, 0.80f} },
	{ {0.090f, 0.085f, 0.110f}, {0.45f, 0.10f, 0.75f}, {0.84f, 0.82f, 0.86f} },
	{ {0.110f, 0.100f, 0.090f}, {0.85f, 0.35f, 0.05f}, {0.84f, 0.84f, 0.82f} },
	{ {0.080f, 0.100f, 0.110f}, {0.05f, 0.55f, 0.60f}, {0.06f, 0.06f, 0.08f} },
};

const float *content_fun_road_colour(int which) {
	int id = race_track_id();
	if (id < 0 || id >= 23) {
		id = 0;
	}
	return which == 0 ? fun_roads[id].deck : which == 1 ? fun_roads[id].kerb_a : fun_roads[id].kerb_b;
}

// 140 units per metre (photoreal-world-scale). Rock repeats every three
// metres, which at 2K is a 1.5 mm texel; the road follows PHOTOREAL.md 4's
// 14.6 m repeat, which was authored against a measured 12 mm footprint per
// pixel under the ship.
// The rock is PAINTED WITH STRATA since 16 Oct (macro 2.3; the author: the rocks
// "need to be more contrasty and stripey like stock, they are not interesting
// enough"): the 1995 painting is the colour, pushed away from its own local
// average so its bands read as the PS1's do, and the CC0 stone lends grain,
// relief and roughness. At the old 0.5 the painting was a faint tint over
// pale sandstone and the strata were gone. Sheet arridos-rock-options.png:
// stock, 0.5, 2.0 (painted), 2.15 and 2.3.
static const content_material_t arridos_materials[] = {
	{ "sandstone_cracks", CONTENT_KIND_SURFACE, 3.0f, 2.3f },
	{ "rock_face_03",     CONTENT_KIND_SURFACE, 4.0f, 2.3f },
	{ "asphalt_track",    CONTENT_KIND_ROAD,   14.6f },
};

// Filled from the usage table WIPEOUT_BAKE_DEBUG prints on Arridos - each hash
// is a texture that was LOOKED AT in the atlas dump before it was bound.
static const content_binding_t arridos_bindings[] = {
	// The sandstone family: 5,404 of the scene's 10,530 triangles between
	// them (WIPEOUT_BAKE_DEBUG, 2026-09-22). Layered, red-brown to pale
	// yellow, on the canytlite and grid3 terrain pieces.
	{ 0xf650e94du, 0 },   // 3,200 tris - dark red-brown layered rock
	{ 0xbf4ef95du, 0 },   // 1,148 tris - dark reddish rock
	{ 0xe140cacdu, 0 },   //   896 tris - pale yellow layered sandstone
	{ 0x138dfa25u, 0 },   //   160 tris - yellow sandstone with cave holes
	// The big rock faces (canybigrck): 1,948 triangles of reddish cliff.
	{ 0xb710f015u, 1 },
	// The road deck, keyed on FACE_TRACK_BASE rather than on what a tile looks
	// like: the two most numerous track textures (0xee257b17, 1,700 faces, and
	// 0x98166977, 518) turned out to be the BARRIER WALLS - not one of their
	// faces carries the flag - and were bound as road for an afternoon. These
	// are the textures whose faces are all, or nearly all, road; the
	// checkerboard and the chevrons survive on the asphalt as a tint.
	//
	// RE-KEYED 2026-09-30 to the tiles' OWN hashes. Until then a track tile had
	// none (image.c) and these were whatever the menus had left at its index:
	// they bound the right tiles only because the menus load in a fixed order,
	// and the 80-face one (then 0x6837e0cd) was the billboards' real hash, so
	// the billboards were drawn as road as well. Each new key was checked
	// against the atlas the renderer holds - the same tile, byte for byte.
	// Arridos' Venom and Rapier tracks share one library.cmp, so one set of
	// keys serves both.
	{ 0x253a2875u, 2 },   // 1,350 faces, every one road   (tile  1)
	{ 0x3fd0bd9du, 2 },   //   184                         (tile 12)
	{ 0xc7242da5u, 2 },   //   130                         (tile  9)
	{ 0x88acf59du, 2 },   //    80                         (tile  7)
	{ 0x206e277du, 2 },   //    80                         (tile  6)
	{ 0x9d2d384du, 2 },   //    62                         (tile  3)
	{ 0x79519a8du, 2 },   //    60 of 86                   (tile  2)
	{ 0x37d32a75u, 2 },   //    16                         (tile 17)
	{ 0xaca64dddu, 2 },   //    16                         (tile 16)
	{ 0xc04efb55u, 2 },   //    16                         (tile 13)
};

// THE TUNNEL LAMPS - and only one of the three tunnel textures has one
// (2026-09-30). The author, looking at the mine's walls: "this is not a light". The
// three textures WERE looked at, decoded from the track's own library tiles:
//
//   - tile 18, 294 faces, both tunnels: a dark ribbed wall with BANDS OF LIGHT
//     painted across it, brightest in the middle rows - light falling on a
//     wall, not a source. Linear luminance at most 0.33.
//   - tile  8,  44 faces: the one real fitting - a lamp head at the tile's
//     left edge, three stacked blobs, with its spill painted streaking right.
//     208 texels of core at 0.70-0.82 and NOTHING between 0.50 and 0.70.
//   - tile  5, 172 faces, the mine: a dark wall with a faint dotted pattern,
//     at most 0.06.
//
// Until today every bright texel of all three emitted, at 30x its painting:
// the painted spill became a wall of neon. Now only the lamp head's CORE
// emits - game_shade's and texture_measure's mask starts at 0.50, in that
// gap - and the other two are plain rock on a wall, asphalt on the floor (a
// strength of 0 is a lamp SURFACE with nothing lit), lit by the lamps through
// the irradiance volume. 11 kept the tunnels' total emitted power what it
// was - the core is 0.0097 of the tile's area-weighted mean where tile 8 and
// tile 18 used to give 1.42 between them, a ratio of 5.2 on the old 2.1 - but
// that light had been spread along every banded wall, and from the lamp heads
// alone the mine measured median 3-4 and p90 21-24 against stock's 7 and 30
// (luma, all three suns). 25 is that gap.
static const content_emitter_t arridos_emitters[] = {
	{ 0x1abb2815u, 25.0f },  //  44 faces - the lamp head (tile 8)
	{ 0xf93d49e5u,  0.0f },  // 294 faces - wall with painted light bands (tile 18)
	{ 0x379cb44du,  0.0f },  // 172 faces - dark dotted wall, the mine (tile 5)
};

// THE AIR: light dust, 15x clean air's aerosol - about 50 km visibility. The author's
// choice from ×1 / ×15 / ×45 (2026-09-23). At clean air the far plane is only
// 457 m away and the aerial perspective changed a frame by half a level; dust
// is what makes distance read in a canyon, and it fills the shadows too,
// because a dusty sky is a larger light. ×15 keeps the sky blue and the
// evening sun a sun; ×45 whitened the horizon and left the evening lit mostly
// by the sky.
static const content_pack_t arridos_pack = {
	arridos_materials, len(arridos_materials),
	arridos_bindings, len(arridos_bindings),
	arridos_emitters, len(arridos_emitters),
	15.0f,
	// The ground dust (ARRIDOS_POLISH 6): 135 times clean air's aerosol at the
	// ground over 0.2 km - about 6 km visibility across the circuit, the author's pick
	// of ~50 km (none) / ~15 km / ~6 km on 7 Oct. The zenith stays blue.
	135.0f, 0.2f,
	// Clouds: sparse cirrus at 8 km, half cover, drifting 8 m/s - the author's pick of
	// none / sparse cirrus / scattered cumulus on 7 Oct.
	1, 0.5f, 8.0f, 60.0f,
	// Heat shimmer over the desert floor.
	1.0f,
	// Sky events: a launch one race in three, 35 km out, and three contrails.
	0.34f, 35.0f, 1.0f, 3,
	// THE TUNNEL LAMPS' SURFACES (2026-09-25). The author: the black-and-white strip
	// texture "is ugly - needs a re-think", and on the road it drew as big
	// 1995 texel squares ("minecraft"). Its dark part is a surface, not a
	// colour: on walls and ceilings it is rock_face_03 behind smooth bars of
	// light - both tunnels are cut through the mesa - and on the road it is
	// asphalt with the strips as paint. Since 2026-09-30 only the lamp head's
	// core is light (arridos_emitters): the banded and dotted walls are rock,
	// lit by it.
	2, 3,
	// The terrain beyond the circuit: mesas up to ~200 m over the rim.
	200.0f, 0xa77d05u,
	// The road grime on the ships (CINEMATIC 1).
	.hull_grime_colour = { 176, 128, 82 },
	// The grade (CINEMATIC 5): warm sun, cool shade.
	.grade = { 1.03f, 1.00f, 0.95f, 1.06f,  0.95f, 0.98f, 1.07f, 1.06f },
	.grade_night = { 0.97f, 1.00f, 1.05f, 1.05f,  0.95f, 1.00f, 1.08f, 0.96f },
	// The road dust (CINEMATIC 6): ochre sand.
	.road_dust = 1.0f,
	.road_dust_colour = { 190, 140, 92 },
	// The mine's walls keep their 1995 painting (the author, 9 Nov: "flat brown").
	.lamp_wall_painted = true,
};

// ALTIMA VII (ALTIMA_REMASTER.md, session 1, 2026-10-09): a NIGHT mountain
// circuit - its 1995 sky is a starfield over forested hills with a town's warm
// light along the horizon. Read from WIPEOUT_BAKE_DEBUG's usage table and the
// tiles decoded with test/textures.py (track02 and track03 share one library,
// so one set of keys serves Venom and Rapier). Batch A1 of content/MANIFEST.json
// adds the forest floor and the grey rock; the road reuses Arridos' asphalt.
static const content_material_t altima_materials[] = {
	{ "lichen_rock",      CONTENT_KIND_SURFACE, 4.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 3.0f },
	{ "asphalt_track",    CONTENT_KIND_ROAD,   14.6f },
	// Session 5 (batch A2): a pale stratified cliff. The author's "harsh lines where
	// the scenery starts to be untextured" (session 4) were the pale 1995
	// cut-cliff painting meeting lichen_rock, which at 300 m is a flat dark
	// red-brown; the pale cliff meets it at nearer its own level. Kept
	// lichen_rock in the list so the lamp slots above do not move.
	{ "marble_cliff_04",  CONTENT_KIND_SURFACE, 4.0f },
	// Korodera session 3's PAINTED mode, brought back (the author, 11 Oct: "Yes
	// please, painted mode on Altima"): the cut cliffs keep their 1995
	// painting - pale rock under a grass lip, his pick on 10 Oct - as their
	// colour, and the same pale cliff lends its grain, relief and roughness.
	{ "marble_cliff_04",  CONTENT_KIND_SURFACE, 4.0f, 2.0f },
};

static const content_binding_t altima_bindings[] = {
	// Rock: the tunnel's faces (tunface1-4, 2,191 triangles - a grey veined
	// rock, scene texture 0) and the cut cliffs (780, scene texture 20, a
	// grass overhang above a pale rock face; the grass survives as the
	// 1995 texel's macro tint).
	{ 0x08766d9du, 3 },   // marble_cliff_04 since session 5 (lichen_rock before)
	// The cut cliffs: their 1995 painting - pale rock under a grass lip, what
	// the PS1 shows almost as snow on the hill climb - kept as the colour
	// (The author's pick, 10 Oct), PAINTED over marble_cliff_04 since 11 Oct.
	{ 0x10879d18u, 4 },
	// The ground: 3,510 triangles of grassN, stadgrs and top - a grey mottled
	// texture the vertex colours paint green.
	{ 0x4080e455u, 1 },
	// The road deck, keyed on FACE_TRACK_BASE (usage table, of-which-road):
	// every one of these tiles' faces is road, bar the two half-road ones.
	{ 0x437806f5u, 2 },   // 1,838 faces, every one road   (tile  1)
	{ 0x21ecc5c5u, 2 },   //   138                         (tile 11)
	{ 0x60b81395u, 2 },   //    90                         (tile  4)
	{ 0x161095cdu, 2 },   //    80                         (tile  9)
	{ 0x79519a8du, 2 },   //    52 of 58, the boost pad    (tile  2)
	{ 0x9d2d384du, 2 },   //    34, the pickup pad         (tile  3)
	{ 0x3fd0bd9du, 2 },   //    16                         (tile 14)
	{ 0xc04efb55u, 2 },   //    16                         (tile 15)
	{ 0xaca64dddu, 2 },   //    16                         (tile 19)
	{ 0x37d32a75u, 2 },   //    16                         (tile 20)
	{ 0x7ba7c68du, 2 },   //    56 of 112, the start grid  (tile 18)
	{ 0xd6d0504du, 2 },   //    12 of 24                   (tile 16)
	// Not bound: 0xefbcb2ed (tile 12) is road on 8 of its 64 faces; the
	// barrier walls 0xa7844b5d (1,900 faces) and 0x2ff5723d (344) none.
};

// The tunnel's three textures are Arridos' own - the same hashes, the same
// library art - so they are read the same way: the lamp head's core emits,
// the painted light bands and the dotted wall are surfaces. The cyan globes
// (scene sprite 18, 11 of them on neon3_1 and neon2_1) are lamps too: a core
// at 0.80-0.93 linear with NOTHING between 0.70 and 0.80, so the mask that
// starts at 0.50 takes the globe and its rim. 0.18 is the author's pick of 0.06 /
// 0.18 / 0.6 (10 Oct): each 1995 globe sprite is 6.8 m across, so at the
// strength of a lamp head (and the first try, 6) a globe at night bloomed
// over a quarter of the screen. What a globe casts on the road is separate
// (globe_irradiance).
static const content_emitter_t altima_emitters[] = {
	// 50 (9 Nov): with its walls painted the tunnel read median luma 3-5
	// against stock's 13-19 at 25; 50 gives 8-14, p90 90 against 44-78.
	{ 0x1abb2815u, 50.0f },  //  40 faces - the lamp head (tile 8)
	{ 0xf93d49e5u,  0.0f },  //  94 faces - wall with painted light bands (tile 21)
	{ 0x379cb44du,  0.0f },  // 152 faces - dark dotted wall (tile 5)
	{ 0x2f05699eu,  0.18f }, //  11 sprites - the cyan globes
};

static const uint32_t altima_terrain_unbound[] = { 0x10879d18u };

static const content_pack_t altima_pack = {
	.materials = altima_materials, .materials_len = len(altima_materials),
	.bindings = altima_bindings, .bindings_len = len(altima_bindings),
	.emitters = altima_emitters, .emitters_len = len(altima_emitters),
	// Cold mountain air, but with DEPTH (18 Oct, the author's pick B from
	// altima-haze-*.png: "Altima especially suffers from flat looking terrain"):
	// Karbonis' haze and a thin ground dust, so each ridge steps back paler
	// than the one before - with haze 4 and no dust a hill at 300 m and the
	// range at 5 km read as one backdrop. The night thins it to a quarter.
	.haze = 10.0f,
	.dust = 20.0f, .dust_height_km = 0.4f,
	// And Karbonis' valley mist, deeper: a level pool 25 m over the lowest
	// road, falling off over 20 m - the road climbs out of it - full in the
	// morning, moonlit at night (the mood scales it).
	.mist = 8.0f, .mist_depth_m = 20.0f, .mist_level_m = 25.0f,
	// Cold-country cloud (the author, session 4: "like Arridos - we'll want some
	// clouds in the sky, appropriate for a cold Canada, & contrails"): a thin
	// high veil of cirrus over half the sky on a brisk westerly, and two
	// aircraft crossing. By day they are the weather; at night the moon lights
	// them and the stars show between. No launch: a Canadian valley is not a
	// spaceport.
	.cloud_kind = 1, .cloud_cover = 0.55f, .wind_mps = 14.0f, .wind_deg = 80.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 2,
	// The tunnel is cut through rock, and its floor is the road.
	// The painted pale cliff on the lamp tiles, so the tunnel keeps its 1995
	// ribs and bands under the stone's grain (the author, 9 Nov: "flat brown").
	.lamp_wall_material = 5, .lamp_floor_material = 3, .lamp_wall_painted = true,
	// Rounded forested hills to ~220 m over the valley, as the 1995 sky paints
	// them; the snow-capped range stands far out (terrain_height_mountain).
	.terrain_mesa_m = 220.0f, .terrain_seed = 0xa171a7u,
	// Every mood since session 3 (the author, 10 Oct: "all tracks should have
	// daytime/nighttime modes ideally, like Arridos"); NIGHT, its 1995 sky's
	// mood, stays the circuit's default.
	.moods = 0xf, .default_mood = 3,
	.terrain_kind = 1, .terrain_texture = 0x4080e455u,
	// 22 LAMPARM objects: 20 of LAMPARM_1_2 and 2 of LAMPARM_1_1, 6 grey
	// untextured triangles each - an arm and nothing lit. High-pressure
	// sodium at 0.3 under each head (about five times the moonlit road):
	// The author's picks of low- / high-pressure / the 1995 road's blue-white and of
	// 1/3x / 1x / 3x (10 Oct). Two of the arms are the DANGER! board's
	// floodlights (streetlamp_nearest).
	.lamp_object = "LAMPARM",
	.lamp_irradiance = 0.3f,
	.lamp_colour = { 1.0f, 0.62f, 0.26f },
	.globe_texture = 0x2f05699eu,
	.globe_irradiance = 0.08f,
	.globe_colour = { 0.55f, 0.95f, 1.0f },
	// The town over a ridge: measured from the hairpin at 1, a peak of 7
	// levels - invisible; 4 is a band you notice. Not yet the author's pick.
	.town_glow = 8.0f,
	// The cavern after the DANGER! board, sections 225-260: enclosed at
	// 57 m only in part, whole at 86 m, and nothing else on the circuit
	// changes (the tunnel 546-591 is enclosed at either).
	.enclosure_range_m = 86.0f,
	// The cavern at night, luma median / p90 / crushed against stock's
	// 31 / 89 / 15%: offset 6 12 / 59 / 38%, 4 22 / 90 / 21%, 3 25 / 94 /
	// 16%. The main tunnel is held at 2.5 by its lamps at any of them.
	.night_tunnel_offset = 3.0f,
	// Its valley floor is open to view from the bridges and the causeway.
	.valley_floor = true,
	.drape_object = "hites",
	// Steep terrain is the tunnel's grey veined rock (lichen_rock).
	.terrain_rock_texture = 0x08766d9du,
	// The 1995 vertex colours are the rock's red-brown and the grass's green
	// (The author's pick, 10 Oct, from the PS1).
	.surface_hue = true,
	.terrain_unbound = altima_terrain_unbound, .terrain_unbound_len = 1,
	.shroud_object = "tunface",
	.hill_dome_m = 0.0f, .hill_dome_skirt_m = 120.0f,   // 50 tried by day: a jagged crown over the hook, no gain (11 Oct)
	.piers = true,
	// The scene's own conifer (64x96, 54 sprites on treegroup and tree1_*)
	// and broadleaf (64x64, 57 on treegroup and bush1_*), from the usage
	// table's sprites: lines.
	.forest_conifer = 0x6928032du,
	.forest_broadleaf = 0x297d54c5u,
	// The grade (CINEMATIC 5): pine-green day, blue night.
	.grade = { 1.00f, 1.01f, 0.98f, 1.05f,  0.97f, 1.00f, 1.04f, 1.04f },
	.grade_night = { 0.96f, 1.00f, 1.05f, 1.07f,  0.92f, 1.00f, 1.10f, 1.00f },
	// The road dust (CINEMATIC 6): grey road grit.
	.road_dust = 0.35f,
	.road_dust_colour = { 120, 112, 100 },
	// The road's wetness (CINEMATIC 4): a damp mountain night.
	.wetness = 0.3f,
	// ITS HILLSIDES (18 Oct, the author's pick SFR from altima-hillsides.png): the
	// terrain's rock and grass blended by slope per pixel - the saw-tooth was
	// its per-triangle choice - a patchwork of fields with hedgerows on the
	// open meadow, and outcrops of its own red rock model on the slopes seen
	// from the road.
	.slope_grass = true,
	.fields = 1.0f, .field_size_m = 130.0f,
	.hedgerows = true,
	.rock_object = "redrok", .rocks = 1.5f, .rock_size = 2.4f,
	// Grass beside the road (CINEMATIC, 18 Oct).
	.grass_tufts = 1.0f,
	// The irradiance volume at 10 m, not 8 (26 Oct): 2.8M probes and a
	// 15 s race-start bake at 8 m, which ran past GO.
	.gi_cell_m = 10.0f,
	// An aurora over its Canadian night too (the author, 13 Nov).
	.night_aurora = 1.6f,
};

// KORODERA (KORODERA_REMASTER.md, session 1, 2026-10-11). The author: "an industrial
// polluted smoggy russian track. Old infrastructure, endlessly repainted and
// hanging on. Dirty, and functional. Polluted skies and landscape." Its 1995
// sky is a yellow-brown smog over a painted factory skyline - a DAY circuit,
// under smog. Read from WIPEOUT_BAKE_DEBUG's usage table and the tiles decoded
// with test/textures.py (track12 Venom; track07 Rapier). Batch A3 of
// content/MANIFEST.json: factory brick, white paint over rust, dark ballast.
// The library art is shared again: the road, the barrier walls and the tunnel's
// lamp head and light bands are Altima's and Arridos' own hashes.
static const content_material_t korodera_materials[] = {
	// Poly Haven's real-world sizes: the brick 1.5 m, the metal 1 m, the
	// ballast 2 m. Scene objects stand ~2.7x their real size at 140 units a
	// metre (ALTIMA_REMASTER.md, the scale rule), so each repeats somewhat
	// larger than life, as Arridos' rock does.
	// The brick is PAINTED (macro 2): its 1995 texel stays the colour, the
	// CC0 brick lends grain, relief and roughness. Its windows and courses
	// are painted in, and as macro variation - at half, and at 0.85 - they
	// washed out to plain plaster blocks (first light, 11 Oct). 4 m a repeat,
	// Poly Haven's 1.5 m at the scale rule's 2.7.
	{ "factory_brick",    CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "rusty_metal_02",   CONTENT_KIND_SURFACE, 2.0f },
	{ "terrain_red_01",   CONTENT_KIND_SURFACE, 3.0f },
	{ "asphalt_track",    CONTENT_KIND_ROAD,   14.6f },
	// Session 3, with the renderer's limit raised to six: the barrier walls
	// as the same repainted metal PAINTED - their 1995 chevrons and paint
	// stay, the metal lends its grain, dents and rust relief - and the
	// cooling towers' streaked concrete PAINTED over marble_cliff_04's grain,
	// a pale weathered stone already on disk (batch A2).
	{ "rusty_metal_02",   CONTENT_KIND_SURFACE, 2.0f, 2.0f },
	{ "marble_cliff_04",  CONTENT_KIND_SURFACE, 6.0f, 2.0f },
};

static const content_binding_t korodera_bindings[] = {
	// Brick: the factory walls (factwall1-3, brikbridge) - dark brown brick,
	// three with a barred window painted in, which survives as the texel's
	// macro tint - and the tunnels' own walls, a dark brick arch (track tile
	// 19, 134 faces, none of them road).
	{ 0xe8d7d775u, 0 },   // 765 tris - brick with a window
	{ 0x4c00399du, 0 },   // 258      - brick with a window
	{ 0xc8b0bc9du, 0 },   // 200      - plain brick
	{ 0x5bf78205u, 0 },   //  95      - brick with a window
	{ 0xe2e15b6du, 0 },   // 134 faces - the tunnels' brick arch (tile 19)
	// Iron: the ribbed panels over everything (irontop, ironflat, 1,152), the
	// iron bridges' girders and the chimneys (a grey 64x256 gradient).
	{ 0x1f04184du, 1 },
	{ 0x17f884bdu, 1 },   // 108 - ironbridge1, brikbridge
	{ 0x0b53ffd5u, 1 },   // 168 - ironbridge1
	{ 0xd00c7495u, 1 },   //  84 - ironbridge1
	{ 0x197499f5u, 1 },   // 684 - the chimneys
	// The ground: gravel (face2, gravstrip, gravel - 1,501, a grey noise) and
	// grassred (grassred, stadgrsred - 807, the grey mottled ground Altima's
	// vertex colours paint green and Korodera's paint a dead red-brown).
	{ 0x09e96c95u, 2 },
	{ 0x4080e455u, 2 },
	// The road deck, keyed on FACE_TRACK_BASE (usage table, of-which-road):
	// Altima's tiles, hash for hash.
	{ 0x437806f5u, 3 },   // 1,622 faces, every one road   (tile  1)
	{ 0x21ecc5c5u, 3 },   //   174                         (tile 10)
	{ 0x161095cdu, 3 },   //   116                         (tile  8)
	{ 0x60b81395u, 3 },   //   114                         (tile  4)
	{ 0x79519a8du, 3 },   //    86 of 384, the boost pad   (tile  2)
	{ 0x9d2d384du, 3 },   //    48, the pickup pad         (tile  3)
	{ 0xc04efb55u, 3 },   //    16                         (tile 13)
	{ 0xaca64dddu, 3 },   //    16                         (tile 16)
	{ 0x37d32a75u, 3 },   //    16                         (tile 17)
	{ 0xd6d0504du, 3 },   //    12 of 24                   (tile 14)
	// The barrier walls (1,528 and 594 faces, none road): painted metal.
	{ 0xa7844b5du, 4 },
	{ 0x2ff5723du, 4 },
	// The cooling towers (coolwall, cooler_1 - 686, concrete streaked down).
	{ 0x9f9d380du, 5 },
	// Not bound: 0xefbcb2ed (8 of 64) and the start grid 0x7ba7c68d (0 of 26
	// here).
};

// The tunnels' lamps. Tile 7 is the lamp head Arridos and Altima share (core
// 0.70-0.82 linear, nothing between 0.50 and 0.70); tile 20 is Korodera's own,
// a lamp set in the brick arch, its core at 0.65-0.87 with nothing between
// 0.55 and 0.65 - the shared 0.50 mask takes a ring of glow with it, 48 texels.
// Tile 18, the painted light bands, is a lamp SURFACE (brick on a wall).
// 15, not Arridos' 25 (session 2): measured over both tunnels' interiors
// against stock's luma (median 17 / 16, p90 57 / 54) - at 25, with the day's
// exposure bias, 23 / 29; at 12.5, 20 / 25. The bright tail is the lamp cores
// and the barrier paint, and moves with neither.
static const content_emitter_t korodera_emitters[] = {
	{ 0x1abb2815u, 15.0f },  //  38 faces - the lamp head (tile 7)
	{ 0x99f66addu, 15.0f },  //  20 faces - the lamp in the brick arch (tile 20)
	{ 0xf93d49e5u,  0.0f },  // 124 faces - wall with painted light bands (tile 18)
};

static const content_pack_t korodera_pack = {
	// No stars over a smog-bound factory town at night (the author, 12 Oct: "I dont
	// think you'd ever see the stars at night in Korodera").
	.no_stars = true,
	// TOXIC BLACK RAIN (the author, 12 Oct): the blizzard's fall as soot-dark drops,
	// on the pack's own wind, gusting a little; no spindrift.
	.snowfall = 1.0f, .gust = 0.3f, .rain = true,
	.storm = 5.0f, .storm_near_m = 250.0f, .storm_far_m = 1300.0f,
	.materials = korodera_materials, .materials_len = len(korodera_materials),
	.bindings = korodera_bindings, .bindings_len = len(korodera_bindings),
	.emitters = korodera_emitters, .emitters_len = len(korodera_emitters),
	// SMOG. The author, 11 Oct: "it'll be thick and the sky needs to be full of
	// smog so the sun even at noon is only a dull disc." Soot and brown
	// carbon two kilometres deep over a haze: about 1.4 km visibility at the
	// ground (Koschmieder, 3.9 over 0.00444 x 620 per km) and an optical
	// depth over 5 overhead, so the noon sun comes through at about one per
	// cent - a pale disc in a brown sky. The author's pick of 2.8 / 1.9 / 1.4 km on
	// korodera-smog-options.png (11 Oct). The albedo falls from
	// red to blue (absorbing more blue is what browns it); at 0.86 / 0.74 /
	// 0.52 over 0.35 km it read as an orange dust storm, and at 0.84 grey a
	// bright overcast that clipped white. g 0.6, not the desert dust's 0.8:
	// smaller particles, a tighter glow round the sun. Exposed a stop under
	// the meter (exposure_bias): metered as a grey card an overcast is a
	// bright one, and the 1995 sky is a dark ochre.
	.haze = 20.0f,
	.dust = 600.0f, .dust_height_km = 2.0f,
	.aerosol_albedo = { 0.68f, 0.62f, 0.52f },
	.aerosol_g = 0.6f,
	.exposure_bias = 1.0f,
	// At night 2.2: the smog hides the moon 1.2 stops, and exposed for that
	// the headlamps blew the road and the barrier paint white.
	.exposure_bias_night = 2.2f,
	.ground_albedo = { 0.12f, 0.11f, 0.10f },
	// An overcast of smog does the clouds' work; no shimmer over cold ground,
	// no launch, no contrails seen through it.
	.cloud_kind = 0, .cloud_cover = 0.0f, .wind_mps = 4.0f, .wind_deg = 200.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 0,
	// The tunnels are brick, and their floor is the road.
	.lamp_wall_material = 1, .lamp_floor_material = 4,
	// The landscape beyond: a flat industrial waste under spoil heaps up to
	// ~110 m (terrain_height_industrial).
	.terrain_mesa_m = 110.0f, .terrain_seed = 0x4b0d3au,
	.terrain_kind = 2,
	.terrain_texture = 0x09e96c95u,   // the ground, not the first SURFACE (the brick)
	// THE VALLEY FLOOR, as Altima: sunk out of sight within 350 m of the
	// track (the Arridos rule) the terrain was not drawn there at all, and
	// every gap between the 1995 slabs showed the sky's own ground BELOW THE
	// HORIZON - unhazed dark brown, the author's "black void under the map" (11
	// Oct): 30/25/16 in his frame, 30/24/16 where the terrain is switched off.
	.valley_floor = true,
	.moods = 0xf, .default_mood = 0,
	.catseye_style = 1,
	// "A couple percent": the hash lands 9 of 732 at 0.02, 1.2%.
	.catseye_failing = 0.03f,
	// Mercury green-white, the old street lighting's: The author's pick of sodium /
	// mercury / red-and-white (korodera-catseye-options.png, 11 Oct).
	.catseye_colour = 1,
	// The chimneys smoke and the cooling towers steam (session 2).
	.smoke_object = "chimney",
	.steam_object = "cool",
	// The road grime on the ships (CINEMATIC 1).
	.hull_grime_colour = { 58, 54, 48 },
	// The grade (CINEMATIC 5): sodium-sick, green-shadowed, drained.
	.grade = { 1.02f, 1.00f, 0.92f, 1.08f,  1.00f, 1.04f, 0.95f, 0.90f },
	.grade_night = { 0.98f, 1.02f, 0.96f, 1.08f,  0.96f, 1.04f, 0.98f, 0.90f },
	// The road's wetness (CINEMATIC 4): the toxic rain.
	.wetness = 0.8f,
	// Its video screens are failing (the author, 18 Oct: "suitably glitchy").
	.screen_glitch = 1.0f,
};

// TERRAMAX (TERRAMAX_REMASTER.md, session 1, 2026-10-11). The author: "clean
// european, modern". Its 1995 sky is a clear blue day of fair-weather cumulus
// over rolling green hills - a DAY circuit. Read from WIPEOUT_BAKE_DEBUG's
// usage table and the tiles decoded with test/textures.py (track01 Venom;
// track06 Rapier, whose scene differs in its file but not in one texture
// hash). Its track library is ALTIMA'S, tile for tile, so the road keys and
// the tunnel's lamp tiles are Altima's. Batch A4 of content/MANIFEST.json:
// smooth cast concrete, lawn, clean blue-painted steel.
static const content_material_t terramax_materials[] = {
	// All PAINTED (macro 2): the 1995 texel stays the colour - the concrete's
	// panel lines, the cladding's blues, the grass's green - and the CC0
	// material lends grain, relief and roughness. Poly Haven's real-world
	// sizes: the concrete 2.7 m, the steel 2.5 m, the lawn 2 m.
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "leafy_grass",       CONTENT_KIND_SURFACE, 3.0f, 2.8f },   // PAINTED, mostly the vertex colours' brightness: 2.8 keeps a fifth of their warmth (at 3, "a little too minty" - the author, 12 Oct)
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "marble_cliff_04",   CONTENT_KIND_SURFACE, 6.0f, 2.0f },
};

static const content_binding_t terramax_bindings[] = {
	// Concrete: the blue-grey panelled walls (conwall*, face2, conwhole -
	// 1,392 triangles), their weathered and entrance variants and the
	// conwhole trim.
	{ 0xcafcec15u, 0 },
	{ 0x10692d0du, 0 },
	{ 0x50c4d775u, 0 },
	{ 0x22563f05u, 0 },
	// Cladding: the pale blue corrugated stands and tunnel entrance (280) and
	// the navy panels (230).
	{ 0x25748e85u, 1 },
	{ 0xdaff64adu, 1 },
	// The plank barrier walls (700 faces), low sloping run-offs here: painted
	// concrete, their 1995 stripes kept (the author, session 2: plain concrete read
	// "flat grey"; the 1995 style is the match). The yellow-chevron one
	// (0x2ff5723d, 204 - the ramp onto the bridge) is painted steel.
	{ 0xa7844b5du, 0 },
	{ 0x2ff5723du, 1 },
	// The stands and buildings (session 4), painted - their 1995 colours kept,
	// the steel's grain and relief added: hazard panels (redl, skin6, 272),
	// the dark cube faces (skin10, cube, 240), the plank cladding (jump,
	// fintex, cube1, 108), the window facades (skin4, 124), the finish arch
	// (fintex, 116) and its grille (14), the corrugated stand panels (stad,
	// 120), the diamond panels (redl, condimnd, 120); the checker facade
	// (skin10, 36) in concrete.
	{ 0xa08694e5u, 1 },
	{ 0x6837e0cdu, 1 },
	{ 0x002e24adu, 1 },
	{ 0x57336d2du, 1 },
	{ 0x3368cc23u, 1 },
	{ 0x8cc70765u, 1 },
	{ 0xd7c36835u, 1 },
	{ 0xff1f80ddu, 1 },
	{ 0x08da6a8du, 0 },
	// The tunnel's walls and ceiling (session 4): the ribbed wall with its
	// painted light bands (tile 21, 92 faces) and the dotted wall (tile 6, 96).
	{ 0xf93d49e5u, 1 },
	{ 0x379cb44du, 1 },
	// The rust-brown extrusions (extru*, 170 - the pylons by the bridge): the
	// painted steel keeps their rust as the colour and lends flat panel
	// relief - weathering steel, Cor-ten, as modern European building uses it.
	{ 0x70e88b8du, 1 },
	// Grass: the meadow (pgrass, 2,532) and the green streaked slopes (570).
	{ 0xaf832885u, 2 },
	{ 0x23eb62c5u, 2 },
	// Rock: the grey streaked faces (mat2, mod - 585).
	{ 0x01128225u, 4 },
	// The road deck, Altima's tiles, keyed on FACE_TRACK_BASE.
	{ 0x437806f5u, 3 },   // 812 faces, every one road   (tile  1)
	{ 0x21ecc5c5u, 3 },   //  74                         (tile 11)
	{ 0x60b81395u, 3 },   //  42                         (tile  4)
	{ 0x161095cdu, 3 },   //  48                         (tile  9)
	{ 0x79519a8du, 3 },   //  40 of 54, the boost pad    (tile  2)
	{ 0x9d2d384du, 3 },   //  26, the pickup pad         (tile  3)
	{ 0x3fd0bd9du, 3 },   //  40 of 48                   (tile 14)
	{ 0xc04efb55u, 3 },   //  14                         (tile 15)
	{ 0xaca64dddu, 3 },   //   8                         (tile 19)
	{ 0x37d32a75u, 3 },   //  10                         (tile 20)
	{ 0x84a35535u, 3 },   //   4                         (tile 17)
	{ 0xd6d0504du, 3 },   //   8 of 16                   (tile 16)
};

// The tunnel's lamp head is Altima's and Arridos' own. Its two other tiles -
// the ribbed wall with painted light bands and the dotted wall - are NOT lamp
// surfaces here (session 4, the author: the tunnel "looks a bit flat brown"): a lamp
// surface takes only its material's colour, and the concrete's beige lost the
// 1995 ribs. They are painted steel, in the bindings.
static const content_emitter_t terramax_emitters[] = {
	{ 0x1abb2815u, 75.0f },  // 112 faces - the lamp head (tile 8)
};

// The river (waterenew, 436 triangles) is ground to the valley floor and the
// drape, or the floor - sampled from terrain only - fills over it from the
// grass banks as a flat green slab (session 1, 0:26.9 under the bridge).
static const uint32_t terramax_terrain_unbound[] = { 0x924cdf45u };

static const content_pack_t terramax_pack = {
	.materials = terramax_materials, .materials_len = len(terramax_materials),
	.bindings = terramax_bindings, .bindings_len = len(terramax_bindings),
	.emitters = terramax_emitters, .emitters_len = len(terramax_emitters),
	// Crisp European summer air (The author's pick, 11 Oct: "crisp, ~40 km"): haze
	// 4, Altima's - at 18 the noon sky read pale and grey against the 1995
	// deep blue (session 2, sheet of 18 / 4 / 4 a stop darker); no ground dust;
	// fair-weather cumulus at 60%, as its 1995 sky paints them (The author's pick of
	// 40 / 60 / cirrus / clear, 12 Oct), on a light south-westerly, and the
	// airliners of a busy sky.
	// 18 Oct, the author's pick B from terramax-haze-*.png: haze 7 and a light dust
	// for depth - between the crisp 4 and the grey 18 - and a thin valley mist
	// over the river, 12 m over the lowest road, falling off over 10 m.
	.haze = 7.0f,
	.dust = 10.0f, .dust_height_km = 0.4f,
	.mist = 6.0f, .mist_depth_m = 10.0f, .mist_level_m = 12.0f,
	.cloud_kind = 2, .cloud_cover = 0.6f, .wind_mps = 6.0f, .wind_deg = 60.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 3,
	// Round the lamp head's core the tile keeps its 1995 painting (session 4:
	// as a lamp SURFACE it took the material's own colour - beige concrete,
	// then teal steel, in blotches over the tunnel wall). The floor is road.
	.lamp_wall_material = 0, .lamp_floor_material = 4,
	// Rounded green hills over the valley, as the 1995 sky paints them, and a
	// snow-capped range far out (terrain_height_mountain).
	.terrain_mesa_m = 180.0f, .terrain_seed = 0x7e4a3au,
	.terrain_kind = 1, .terrain_texture = 0xaf832885u,
	.terrain_rock_texture = 0x01128225u,
	.moods = 0xf, .default_mood = 0,
	.valley_floor = true,
	.terrain_unbound = terramax_terrain_unbound, .terrain_unbound_len = 1,
	.surface_hue = false,   // every Terramax material is painted, which ignores it
	.piers = true,
	.forest_conifer = 0x6928032du,
	.forest_broadleaf = 0x297d54c5u,
	// The river under the bridge (waterenew, 436 triangles).
	.water_texture = 0x924cdf45u,
	// The grade (CINEMATIC 5): clean, a touch cool.
	.grade = { 0.99f, 1.00f, 1.02f, 1.05f,  0.97f, 0.99f, 1.04f, 1.04f },
	.grade_night = { 0.97f, 1.00f, 1.04f, 1.06f,  0.95f, 1.00f, 1.06f, 1.00f },
	// The road dust (CINEMATIC 6): a clean road's fine grit.
	.road_dust = 0.25f,
	.road_dust_colour = { 150, 145, 135 },
	// The road's wetness (CINEMATIC 4): a recent shower.
	.wetness = 0.15f,
	// The corridor of tall grey walls before the climb to the line (17 Oct,
	// The author: "lit, but there are no apparent light sources"): the barrier's
	// painted lamp heads on open road go quiet, and coloured street lamps hang
	// from the walls - num 219-291 spans the corridor (lap clock 0:39-0:46)
	// and the climb after it, every other section, alternating sides.
	.quiet_emitter = 0x1abb2815u,
	.corridor_lamps_from = 219, .corridor_lamps_to = 291, .corridor_lamps_every = 2,
	.corridor_lamp_irradiance = 0.35f,
	// The river runs CHOPPY under the south-westerly (17 Oct).
	.water_chop = 1.0f,
	// And the corridor's lamps burn by day too: its floor is in shade at noon.
	.corridor_lamps_by_day = true,
	// Through the spectrum, violet to red, in race order (18 Oct).
	.corridor_rainbow = true,
	// Grass beside the road (CINEMATIC, 18 Oct).
	.grass_tufts = 1.0f,
};

// KARBONIS V (KARBONIS_REMASTER.md, session 1, 2026-10-12). The author's brief:
// Japanese mountains - its 1995 art is pagodas among cedar forest and a Buddha
// under forested peaks and big summer cumulus, a DAY circuit. Read from
// WIPEOUT_BAKE_DEBUG's usage table and the tiles decoded with
// test/textures.py (track04 Venom; track05 Rapier, whose scene trades three
// boards for two). Its track library is ARRIDOS', tile for tile; its meadow is
// Terramax's texture, its canyon cut Altima's. Batch A5: mossy_rock.
static const content_material_t karbonis_materials[] = {
	// PAINTED (macro 2): the 1995 texel stays the colour (Terramax's lesson).
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "leafy_grass",       CONTENT_KIND_SURFACE, 3.0f, 3.0f },   // PAINTED, the vertex colours' brightness only
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	// The canyon cut and the mountains' steep faces: dark mossy rock, with a
	// trace of the 1995 painting (a grass lip over pale rock) - at the default
	// half it was stretched across every mountain face as orange streaks
	// (session 2, behind the pagoda at 0:04.8).
	{ "mossy_rock",        CONTENT_KIND_SURFACE, 4.0f, 0.15f },
};

static const content_binding_t karbonis_bindings[] = {
	// Concrete: the blue panelled walls (grid204-207, 252), the stadium's
	// floor and stair panels (lostad), the plank barrier walls (tiles 0 and 4,
	// 1,044 and 390 faces - painted, the 1995 style, as Terramax's run-offs).
	{ 0xcafcec15u, 0 },
	{ 0xfb5408fbu, 0 },
	{ 0x5deefc06u, 0 },
	{ 0xf403fa8du, 0 },
	{ 0x56bfcce5u, 0 },
	// Steel: the chevron panels (grid, 264), the billboards' backs (newbill,
	// 546), the glazed dome (280), the start gantry (72) and the extrusions.
	{ 0x8e2a85ddu, 1 },
	{ 0x6837e0cdu, 1 },
	{ 0xbed8bd75u, 1 },
	{ 0x70e88b8du, 1 },
	{ 0xd7c36835u, 1 },
	// The tunnel's ribbed and dotted walls, as Terramax's: painted steel, not
	// lamp surfaces.
	{ 0xf93d49e5u, 1 },
	{ 0x379cb44du, 1 },
	// Grass: the meadow (poly1, pgrass, grassy - 4,305).
	{ 0xaf832885u, 2 },
	// The canyon cut (canytst3, 660).
	{ 0x10879d18u, 4 },
	// The road deck, Arridos' tiles, keyed on FACE_TRACK_BASE.
	{ 0x253a2875u, 3 },   // 1,158 faces, every one road
	{ 0xc7242da5u, 3 },   //    82
	{ 0x206e277du, 3 },   //    44
	{ 0x88acf59du, 3 },   //    42
	{ 0x9d2d384du, 3 },   //    28, the pickup pad
	{ 0x79519a8du, 3 },   //    26 of 82, the boost pad
	{ 0xc04efb55u, 3 },   //    16
	{ 0xaca64dddu, 3 },   //    16
	{ 0x37d32a75u, 3 },   //    16
	{ 0xd6d0504du, 3 },   //    12 of 24
};

static const content_emitter_t karbonis_emitters[] = {
	{ 0x1abb2815u, 75.0f },  // 16 faces - the lamp head (tile 8)
};

// The shrines and the pagoda (session 2): red lacquer walls and glazed green
// domes under a clear coat; the jade Buddhas and the pagoda cards CARVED.
static const content_binding_t karbonis_finishes[] = {
	{ 0x8343b335u, 1 },   // sphere2, 36 - the shrine's red lacquered wall
	{ 0x5f6ba87du, 1 },   // sphere2, 68 - its glazed green dome
	{ 0x36b1e125u, 5 },   // sphere2, 4  - the jade Buddha
	{ 0xd31b269cu, 5 },   // extru2, 24  - the pagoda
};

static const int16_t karbonis_fall_runs[] = { 60, 86, 198, 252 };
static const content_pack_t karbonis_pack = {
	.materials = karbonis_materials, .materials_len = len(karbonis_materials),
	.bindings = karbonis_bindings, .bindings_len = len(karbonis_bindings),
	.emitters = karbonis_emitters, .emitters_len = len(karbonis_emitters),
	// Humid Japanese summer: a softer distance than Terramax's, a little ground
	// haze in the valleys, big cumulus heaps as the 1995 sky paints them.
	.haze = 10.0f,
	.dust = 20.0f, .dust_height_km = 0.4f,
	.cloud_kind = 2, .cloud_cover = 0.6f, .wind_mps = 5.0f, .wind_deg = 120.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 1,
	// Round the lamp head the tile keeps its painting; the floor is road.
	.lamp_wall_material = 0, .lamp_floor_material = 4,
	// The long tunnel (sections 88-134) has 16 lamp-head faces; stock lights it
	// with baked vertex colours, photoreal read it ~7 stops under the tunnel
	// exposure - near black.
	// 1.8 matches stock's interior (median 18 against 18; swept 0.6 / 1.8 / 6).
	.tunnel_light_irradiance = 1.8f,
	// Forested peaks over the valley, higher than Altima's, the cedars on them.
	.terrain_mesa_m = 380.0f, .terrain_seed = 0x6b3a11u,
	.terrain_kind = 1, .terrain_texture = 0xaf832885u,
	.terrain_rock_texture = 0x10879d18u,
	.moods = 0xf, .default_mood = 0,
	.valley_floor = true,
	.surface_hue = false,
	.piers = true,
	// The scene's own cedar (253 sprites) and broadleaf (2).
	.forest_conifer = 0x9e8f39f5u,
	.forest_broadleaf = 0x297d54c5u,
	.finishes = karbonis_finishes, .finishes_len = len(karbonis_finishes),
	// Japan's peaks are volcanic: grey, a little green, not Altima's red-brown.
	.terrain_rock_colour = { 96, 102, 94 },
	// Browner green mountainsides, wooded all over (the author, 13 Oct: "sparse,
	// with only a line of trees at the top" - the faces rising from the
	// valley were steeper than the forest's 0.85 and bare).
	.terrain_meadow_colour = { 112, 116, 60 },
	.forest_slope_max = 1.8f, .forest_cover = 0.35f,
	// MORNING MIST (the author, 13 Oct: "lots of hanging mist in the fields and
	// hills" - then "more horizontal, the sort that sits in valleys"): a level
	// pool of radiation fog, its top 10 m over the lowest road, thinning over
	// 12 m above that.
	.mist = 8.0f, .mist_depth_m = 10.0f, .mist_level_m = 14.0f,
	// The grade (CINEMATIC 5): soft, moss in the shade.
	.grade = { 1.02f, 1.00f, 0.98f, 1.03f,  0.97f, 1.02f, 1.03f, 1.02f },
	.grade_night = { 0.97f, 1.00f, 1.04f, 1.05f,  0.94f, 1.00f, 1.07f, 0.98f },
	// The road dust (CINEMATIC 6): mountain road dust.
	.road_dust = 0.4f,
	.road_dust_colour = { 140, 125, 100 },
	// The road's wetness (CINEMATIC 4): mountain dew.
	.wetness = 0.2f,
	// Grass beside the road (CINEMATIC, 18 Oct).
	.grass_tufts = 1.0f,
	// BLOSSOM (13 Nov): petals on the wind, a few hundred in view, some
	// skittering along the road. The snow's machinery, sparse, pink and slow.
	// On two stretches only since 15 Nov (The author's D3: "only near trees - and the
	// same on Karbonis. pick a couple sections of the track only"), thicker
	// there than the whole-lap fall was: where the scenery's tree sprites
	// stand by the road (sprites by section under WIPEOUT_BAKE_DEBUG: 16
	// round sections 84-108, 45 round 198-252).
	.snowfall = 0.26f, .gust = 0.35f, .spindrift = 0.25f, .fall_kind = 2,
	.fall_runs = karbonis_fall_runs, .fall_runs_len = len(karbonis_fall_runs),
};

// SILVERSTREAM (SILVERSTREAM_REMASTER.md, 2026-10-12). The author: "Arctic
// conditions. can you do blizzard for this one??" Its 1995 art: an ICE road and
// ice walls (blue, streaked, cracked), snowfield cliffs, icicle and dead-tree
// sprites, snowy conifers, a wooden-slatted tunnel and an ice cave (sections
// 422-446), under a deep blue sky over a snowfield. Venom track09, Rapier
// track13. Batch A6: snow_02.
static const content_material_t silverstream_materials[] = {
	// PAINTED: the 1995 cliffs' streaks and drifts kept as the colour, the
	// powder's grain and relief laid in.
	{ "snow_02",           CONTENT_KIND_SURFACE, 5.0f, 3.0f },   // the vertex colours paint the cliffs cyan: their brightness only
	{ "marble_cliff_04",   CONTENT_KIND_SURFACE, 6.0f, 2.0f },
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	// THE ICE: the road and its walls keep their 1995 painting - the
	// circuit's identity is an ice road - but drained of half its violet
	// (macro over 3.5), on smooth cast concrete's faint grain - marble's veins
	// read as slate.
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 6.0f, 4.0f },
	// THE ROAD ITSELF drained WHOLE (macro 4.5; the author, 23 Oct, of the half:
	// "the purple track"): grey ice with the painting's streaks for its
	// brightness. The walls keep half their blue.
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 6.0f, 4.5f },
};

static const content_binding_t silverstream_bindings[] = {
	{ 0x46db149du, 5 },   // 1,364 road faces
	{ 0x6c1b3005u, 4 },   // 1,730 wall faces
	{ 0xda3aa7b5u, 4 },   //   550
	{ 0x8f8c219du, 5 },   //   182 road
	{ 0xc2447cedu, 5 },   //   146 road
	{ 0xf5e6abfdu, 5 },   //   142 road
	{ 0x4b1fd76du, 4 },   //    96
	{ 0xf052a24du, 5 },   //    32 road
	// Snow: the cliffs and banks (rebuild, cliff_*, face49 - 2,706, 1,346,
	// 1,428 and 386 triangles).
	{ 0x04aeba85u, 0 },
	{ 0x052d2fd5u, 0 },
	{ 0xf8eaf24du, 0 },
	{ 0x09b1ad55u, 0 },
	// Bare grey rock (cliff_1, cliff_2 - 288).
	{ 0x4080e455u, 1 },
	// Steel: the girders and struts (612, 266, 364), the chevron boards
	// (786, 84), the start gantry and its extrusions.
	{ 0x540cc8e5u, 2 },
	{ 0xc4c249c5u, 2 },
	{ 0x2c0ce305u, 2 },
	{ 0x6837e0cdu, 2 },
	{ 0x334a05c5u, 2 },
	{ 0xa79303e5u, 2 },
	{ 0x70e88b8du, 2 },
	{ 0x25748e85u, 2 },
	// Concrete: the stadium (lostad).
	{ 0x9aa6b405u, 3 },
	{ 0x5deefc06u, 3 },
	{ 0xfb5408fbu, 3 },
};


static const content_pack_t silverstream_pack = {
	.materials = silverstream_materials, .materials_len = len(silverstream_materials),
	.bindings = silverstream_bindings, .bindings_len = len(silverstream_bindings),
	// A BLIZZARD: blowing snow thick near the ground - white, scattering
	// almost everything it meets - under a full overcast, on a hard gusting
	// wind with spindrift streaming over the road.
	.haze = 6.0f,
	.dust = 900.0f, .dust_height_km = 0.6f,
	.aerosol_albedo = { 0.97f, 0.98f, 0.99f }, .aerosol_g = 0.7f,
	.ground_albedo = { 0.80f, 0.84f, 0.90f },
	.cloud_kind = 2, .cloud_cover = 0.95f, .wind_mps = 16.0f, .wind_deg = 250.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 0,
	.snowfall = 1.0f, .gust = 0.6f, .spindrift = 0.8f,
	// No drift banks (the author, 12 Oct: they "don't quite work"); 1 builds them
	// (track_bake_drifts).
	.drifts = 0.0f, .drift_texture = 0x052d2fd5u,
	.frost = 1.0f, .frost_feather = 1.0f,
	// Snowfields and white peaks beyond the circuit, snowy conifers on them.
	.terrain_mesa_m = 420.0f, .terrain_seed = 0x5117e7u,
	.terrain_kind = 1, .terrain_texture = 0x052d2fd5u,
	.terrain_rock_texture = 0x4080e455u,
	.terrain_rock_colour = { 92, 96, 104 },
	.terrain_arctic = true,
	.moods = 0xf, .default_mood = 0,
	.valley_floor = true,
	.piers = true,
	.forest_conifer = 0x617574f4u,
	.forest_broadleaf = 0xf565d0a8u,
	.tunnel_light_irradiance = 1.8f,
	// The road grime on the ships (CINEMATIC 1).
	.hull_grime_colour = { 196, 200, 206 },
	// The grade (CINEMATIC 5): arctic blue.
	.grade = { 0.97f, 1.00f, 1.04f, 1.05f,  0.94f, 0.99f, 1.08f, 0.95f },
	.grade_night = { 0.95f, 1.00f, 1.07f, 1.06f,  0.92f, 1.00f, 1.10f, 0.92f },
	// The road dust (CINEMATIC 6): powder snow.
	.road_dust = 1.2f,
	.road_dust_colour = { 228, 234, 242 },
	// The aurora the 1995 Rapier night had, over the photoreal night.
	.night_aurora = 1.6f,
};

// FIRESTAR (FIRESTAR_REMASTER.md, 2026-10-12). The author: "Mars. Firestar. A race
// through a martian colony. HDR blues and oranges with lots of glow. Rockets
// more regular on this one, and launching a lot closer to us." Its 1995 art:
// a dusk colony - a starry blue-black sky over an orange horizon glow - of
// teal and blue tech walls with rows of LIT panels, airlocks, a tower of lit
// windows, purple track supports, red ground (land) and cliffs, rock spires.
// Venom track10, Rapier track14 (the same scene but for the billboards). Its
// road is Arridos', its barriers Karbonis'. No tunnel encloses (0 of 467).
static const content_material_t firestar_materials[] = {
	// The cliffs, the rock spires and towers: the 1995 red-orange painting
	// kept, a weathered rock's grain and relief laid in.
	{ "terrain_red_01",    CONTENT_KIND_SURFACE, 4.0f, 2.3f },   // strata, as Arridos' rock (14 Nov)
	// The ground: fine red regolith, a trace of the painting's mottling.
	{ "red_sand",          CONTENT_KIND_SURFACE, 4.0f, 0.5f },
	// The colony's panels, trusses and supports: painted steel.
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	// The barriers and the stadium: painted concrete, the 1995 style.
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	// Airlock doors and brown service panels: painted, rusting steel.
	{ "rusty_metal_02",    CONTENT_KIND_SURFACE, 2.0f, 2.0f },
};

static const content_binding_t firestar_bindings[] = {
	// Rock: the cliffs (2,024), the spires and the twisted towers.
	{ 0x99f956bdu, 0 },
	{ 0xb7aac6b5u, 0 },
	{ 0x396896f5u, 0 },
	{ 0x6df0f24du, 0 },
	// The ground (land, 1,140).
	{ 0x2623890du, 1 },
	// Steel: blue-grey panels (techwall1, 789), the corrugated suspension and
	// billboard frames (3,352), the trusses, the purple track supports.
	{ 0x57336d2du, 2 },
	{ 0x5ceaa4bdu, 2 },
	{ 0x2d4261cdu, 2 },
	{ 0x6d4ce08du, 2 },
	{ 0xaf5f6bd5u, 2 },
	{ 0xe603184du, 2 },
	{ 0xdfaafa1du, 2 },
	{ 0x6ceb2295u, 2 },
	{ 0x82abcec5u, 2 },
	{ 0x49b5748du, 2 },
	{ 0xbdab8cadu, 2 },
	{ 0xa79303e5u, 2 },
	{ 0x70e88b8du, 2 },
	{ 0x6837e0cdu, 2 },
	// The road deck, Arridos' tiles, keyed on FACE_TRACK_BASE.
	{ 0x253a2875u, 3 },   // 1,006 faces, every one road
	{ 0x3fd0bd9du, 3 },   //   116
	{ 0xc7242da5u, 3 },   //   150
	{ 0x88acf59du, 3 },   //   108
	{ 0x206e277du, 3 },   //   100
	{ 0x9d2d384du, 3 },   //    62, the pickup pad
	{ 0x79519a8du, 3 },   //   144 of 324, the boost pad
	{ 0x37d32a75u, 3 },
	{ 0xaca64dddu, 3 },
	{ 0xc04efb55u, 3 },
	{ 0xd6d0504du, 3 },
	{ 0x7ba7c68du, 3 },   //   114 of 218
	// Concrete: the barriers (Karbonis' tiles 0 and 4) and the stadium.
	{ 0xf403fa8du, 4 },
	{ 0x56bfcce5u, 4 },
	{ 0x9aa6b405u, 4 },
	{ 0x5deefc06u, 4 },
	// Rusting steel: the brown service panels and the support's.
	{ 0xd05782ddu, 5 },
	{ 0xb544d040u, 5 },
	{ 0x4abb2735u, 5 },
};

// THE COLONY'S LIGHTS: four textures paint lit panels and windows whose cores
// sit at 0.73-0.89 linear with nothing between about 0.6 and 0.7 - lamps, by
// the playbook's test (measured from the decoded tiles).
static const content_emitter_t firestar_emitters[] = {
	{ 0xa481e8cdu, 30.0f },   // techwall rows of lit panels (1,864)
	{ 0xe89514f5u, 30.0f },   // airlocks and platforms (296)
	{ 0xbd3aa10du, 30.0f },   // a tower of lit windows (72)
	{ 0xb642a2a5u, 10.0f },   // the green-and-violet tech wall (864): at 30 it blew out to flat cyan
};

// 2097 TRACK: VALPARAISO (24 Oct), the first of WipEout 2097's circuits
// through the photoreal arc. Its 1995 sky paints a blue day over a jungle
// canopy; its road is orange planking between orange-and-purple barriers, its
// scenery dark cliffs, sandy rock, moss, grass, hedges, plank huts, a carved
// idol and the circuit's own two tree sprites. (Talon's Reach, first in
// 2097's order, is indoors - its "sky" is a hall's ceiling of trusses and
// lamps - so it waits for an indoor sky.) Keys from the 2097 tiles' and
// scene.cmp's own hashes (test/textures.py, the bake's usage table).
static const content_material_t valparaiso_materials[] = {
	{ "mossy_rock",        CONTENT_KIND_SURFACE, 3.5f, 2.0f },   // PAINTED
	{ "rock_face_03",      CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "forest_ground_04",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED
	{ "leafy_grass",       CONTENT_KIND_SURFACE, 3.0f, 2.8f },   // PAINTED, as Terramax's
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "weathered_planks",  CONTENT_KIND_SURFACE, 3.0f, 2.0f },   // PAINTED (batch A8, 25 Oct)
};
static const content_binding_t valparaiso_bindings[] = {
	// The dark cliff rock (2,229 triangles) and the mossy rock (132).
	{ 0x01dd56ddu, 0 },
	{ 0x87d864bdu, 0 },
	// The sandy rock (1,719) and the sandstone strip of the towers (48).
	{ 0x0b69e328u, 1 },
	{ 0x811de6edu, 1 },
	// The mossy ground (602).
	{ 0xa056b425u, 2 },
	// The grass (173) and its edge strip (24).
	{ 0xb6099155u, 3 },
	{ 0x04d41eb5u, 3 },
	// The road, keyed on FACE_TRACK_BASE in the usage table: the orange
	// planking (tile 6, 1,448 faces), its marked tiles (8, 9, 10) and the
	// start grid's checks (tile 1).
	{ 0x3bfe5aadu, 4 },
	{ 0xb4b76975u, 4 },
	{ 0xe44b2315u, 4 },
	{ 0xdec0e67du, 4 },
	{ 0xd6d0504du, 4 },
	// The barrier walls (tile 7, 1,748 faces), orange wood-grain planking with
	// purple chevrons, and the plank huts and fences: painted planks (batch A8,
	// 25 Oct, XL_REMASTER.md D2) - their colours kept, the boards' grain and
	// relief added. The barriers were painted concrete until the wood came.
	{ 0x2965f00du, 5 },
	{ 0x3d1573f5u, 5 },   // the brown boarded blocks (cube8, 880 triangles)
	{ 0xf49b50cdu, 5 },   // the small planks (527)
	{ 0xf4275455u, 5 },   // the plank walls (286)
};
static const content_emitter_t valparaiso_emitters[] = {
	{ 0xa5db4c25u, 2.0f },   // the 3x3 light panel (grid83-86, 20 triangles): all nine squares emit, so it is a fraction of a lamp head's strength - at 8 it blew out at night
};
static const int16_t valparaiso_dark_runs[] = { 118, 208 };
// PROTEST BANNERS (TRACK_ENHANCEMENTS.md 3.6; the author's D6). The fan wiki's
// uncited story: the circuit "cut through vast swathes of jungle" amid
// environmental protests, 2082-84. Three hand-painted banners at the
// trackside, from asset-prep/track-enhancements/make_signage.swift.
static const content_decal_t valparaiso_decals[] = {
	{ "valparaiso-banner-1.png", 256, 96,  22, -1, 1, 4.5f, 8.5f },
	{ "valparaiso-banner-2.png", 256, 96,  60,  1, 1, 4.5f, 8.5f },
	{ "valparaiso-banner-3.png", 256, 96, 226, -1, 1, 4.5f, 8.5f },
};
static const content_pack_t valparaiso_pack = {
	.materials = valparaiso_materials, .materials_len = len(valparaiso_materials),
	.bindings = valparaiso_bindings, .bindings_len = len(valparaiso_bindings),
	.emitters = valparaiso_emitters, .emitters_len = len(valparaiso_emitters),
	// Humid jungle air: some haze and a ground dust of moisture, fair-weather
	// cumulus on a light easterly, and a low morning mist in the valley.
	.haze = 8.0f,
	.dust = 15.0f, .dust_height_km = 0.4f,
	.cloud_kind = 2, .cloud_cover = 0.45f, .wind_mps = 4.0f, .wind_deg = 90.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 1,
	.mist = 6.0f, .mist_depth_m = 10.0f, .mist_level_m = 12.0f,
	.lamp_wall_material = 0, .lamp_floor_material = 4,
	// Its tunnels are lit only by baked vertex colours (black on the lit
	// path); lamps every few sections, through the volume, as Karbonis'.
	.tunnel_light_irradiance = 1.8f,
	// The long timbered tunnel 30-35 s into a lap has its roof over 28.6 m
	// up, so the bake called it open air and at night it was exposed for the
	// moonlit sky - five stops over - and the light panel bloomed into a
	// white disc. At 43 m it is enclosed (51 sections against 44; 57 m swept
	// in 121, open jungle among them). And its walls are dark rock that stock
	// lights through vertex colours: exposed at EV 0.5, two stops over the
	// default, it matches stock by day (median luma 24 against 23, 22 against
	// 26) and at night reads median 11 where it read 3 under a bloom.
	.enclosure_range_m = 43.0f,
	.tunnel_ev = 0.5f,
	// Rounded forested hills over the valley, the circuit's own trees on them.
	.terrain_mesa_m = 320.0f, .terrain_seed = 0x2097u,
	.terrain_kind = 1, .terrain_texture = 0xb6099155u,
	.terrain_rock_texture = 0x01dd56ddu,
	.terrain_rock_colour = { 70, 66, 58 },
	.terrain_meadow_colour = { 70, 110, 50 },
	.moods = 0xf, .default_mood = 0,
	.valley_floor = true,
	.surface_hue = false,   // every material is painted, which ignores it
	.piers = true,
	.forest_conifer = 0x3e06da90u,
	.forest_broadleaf = 0x22fa0b88u,
	.forest_slope_max = 1.8f, .forest_cover = 0.5f,
	// Warm and green.
	.grade = { 1.02f, 1.01f, 0.97f, 1.04f,  0.96f, 1.02f, 1.02f, 1.04f },
	.grade_night = { 0.97f, 1.00f, 1.04f, 1.05f,  0.94f, 1.00f, 1.07f, 0.98f },
	.road_dust = 0.3f,
	.road_dust_colour = { 140, 115, 80 },
	.wetness = 0.25f,
	// THE COVERED STRETCH (15 Nov): from about section 118 to 208 (16-28 s
	// into a lap) the road runs under a rock overhang and a timber gallery
	// open on one side. The enclosure bake calls it open air, so by day it
	// was exposed for sunlight and drew BLACK (median luma 1-8 where stock
	// is 18-33). A dark run: enclosed for the exposure and the tunnel lights.
	.foliage_gain = 1.5f,   // The author's pick of 1.0 / 1.5 / 1.9 (15 Nov)
	.ambience = 1,   // jungle: insects and bird calls under the engines
	.dark_runs = valparaiso_dark_runs, .dark_runs_len = len(valparaiso_dark_runs),
	.decals = valparaiso_decals, .decals_len = len(valparaiso_decals),
};

// 2097 TRACK: SAGARMATHA (25 Oct, XL_REMASTER.md). Its 1995 sky paints an
// overcast Himalaya; its road is teal between teal barriers, its scenery grey
// rock and snowfields with rock-and-snow edge tiles, a steel grate truss, the
// steel cladding shared with Terramax, warning boards, and two snowy conifer
// sprites. The author's D4: a snowfall by default. Keys from the 2097 tiles' and
// scene.cmp's own hashes (test/textures.py, the bake's usage table).
static const content_material_t sagarmatha_materials[] = {
	{ "marble_cliff_04",   CONTENT_KIND_SURFACE, 6.0f, 2.0f },   // PAINTED - the grey Himalayan rock
	{ "snow_02",           CONTENT_KIND_SURFACE, 5.0f, 2.0f },   // PAINTED - the snowfields
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED - the teal barriers
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED - steel
};
static const content_binding_t sagarmatha_bindings[] = {
	// The grey rock (1,631, 1,470, 971 triangles) and the rock-and-snow edge
	// tiles (176, 51, 22, 20) - painted, so their snow stays white.
	{ 0x356b63edu, 0 },
	{ 0xfc719535u, 0 },
	{ 0x32eb2dd5u, 0 },
	{ 0xbf4094edu, 0 },
	{ 0xa23adc9du, 0 },
	{ 0xf641dca5u, 0 },
	{ 0x3c23ed0du, 0 },
	// The dark cracked tiles (234 faces, beside the road).
	{ 0xb079ace5u, 0 },
	// The snowfields (961).
	{ 0xbc5690ddu, 1 },
	// The road, keyed on FACE_TRACK_BASE: the teal deck (732 faces), its
	// marked tiles (188, 136, 30, 30) and the start grid's checks.
	{ 0x976aa6bdu, 2 },
	{ 0xbe988535u, 2 },
	{ 0x466c894du, 2 },
	{ 0x1ea10435u, 2 },
	{ 0x9eb49c55u, 2 },
	{ 0xd6d0504du, 2 },
	// The teal barrier walls (1,156 faces).
	{ 0x26e48d8du, 3 },
	// The steel: the cladding shared with Terramax (744), the grate truss
	// (454), the ribbed panels of the boards and the stand (107).
	{ 0x6837e0cdu, 4 },
	{ 0xac642d85u, 4 },
	{ 0xf6c72225u, 4 },
};
static const content_pack_t sagarmatha_pack = {
	.materials = sagarmatha_materials, .materials_len = len(sagarmatha_materials),
	.bindings = sagarmatha_bindings, .bindings_len = len(sagarmatha_bindings),
	// High mountain air under an overcast, a white snow haze in it - Silverstream's
	// air at a fraction of its blizzard - and a light, steady snowfall.
	.haze = 5.0f,
	.dust = 150.0f, .dust_height_km = 0.6f,
	.aerosol_albedo = { 0.97f, 0.98f, 0.99f }, .aerosol_g = 0.7f,
	.ground_albedo = { 0.80f, 0.84f, 0.90f },
	.cloud_kind = 2, .cloud_cover = 0.85f, .wind_mps = 8.0f, .wind_deg = 250.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 0,
	.snowfall = 0.35f, .gust = 0.25f, .spindrift = 0.3f,
	.frost = 0.6f, .frost_feather = 0.2f,
	// The Himalaya: arctic forested mountains, far taller than Silverstream's.
	.terrain_mesa_m = 700.0f, .terrain_seed = 0x5a6a7au,
	.terrain_kind = 1, .terrain_texture = 0xbc5690ddu,
	.terrain_rock_texture = 0x356b63edu,
	.terrain_rock_colour = { 96, 98, 104 },
	.terrain_arctic = true,
	.moods = 0xf, .default_mood = 0,
	.valley_floor = true,
	.piers = true,
	.forest_conifer = 0xef4ddc55u,
	.forest_broadleaf = 0xb6f4aebdu,   // the tall snowy fir - Sagarmatha has no broadleaf
	.tunnel_light_irradiance = 1.8f,
	.hull_grime_colour = { 196, 200, 206 },
	.grade = { 0.97f, 1.00f, 1.04f, 1.05f,  0.94f, 0.99f, 1.08f, 0.95f },
	.grade_night = { 0.95f, 1.00f, 1.07f, 1.06f,  0.92f, 1.00f, 1.10f, 0.92f },
	.road_dust = 1.0f,
	.road_dust_colour = { 228, 234, 242 },
};

// 2097 TRACK: PHENITIA PARK (25 Oct, XL_REMASTER.md). Its 1995 sky paints a
// sunset; it is parkland in a city - a great lawn, a bridge, dishes, office
// blocks, boards, neon signs (HOTEL, Spandys, Docs), its own tree sprite. Its
// road, barriers, tunnel lamp head and light-band wall are tiles of the library
// Terramax and Altima share, bound as Terramax binds them.
static const content_material_t phenitia_materials[] = {
	{ "leafy_grass",       CONTENT_KIND_SURFACE, 3.0f, 2.8f },   // PAINTED, as Terramax's
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "rock_face_03",      CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
};
static const content_binding_t phenitia_bindings[] = {
	// The lawn (2,650 triangles).
	{ 0x923573cdu, 0 },
	// Concrete: the plank barriers (956 faces, Terramax's), the stone of the
	// dishes and boards (885) and the office facades (1,188, windows painted).
	{ 0xa7844b5du, 1 },
	{ 0xf0a8686du, 1 },
	{ 0xe97411d5u, 1 },
	// Steel: the corrugated bridge and boards (1,541), the ribbed panels
	// (1,070), the grate (92), the cladding shared with Terramax (452), the
	// yellow-chevron barrier (256), the tunnel's light-band wall (108) and the
	// vent panels (88).
	{ 0x1aadab65u, 2 },
	{ 0xf6c72225u, 2 },
	{ 0x6fa5b620u, 2 },
	{ 0x6837e0cdu, 2 },
	{ 0x2ff5723du, 2 },
	{ 0xf93d49e5u, 2 },
	{ 0xc6e2b84du, 2 },
	// The road, keyed on FACE_TRACK_BASE (Terramax's tiles): the deck (1,152
	// faces) and its marked tiles, and the start grid's checks.
	{ 0x437806f5u, 3 },
	{ 0x60b81395u, 3 },
	{ 0x21ecc5c5u, 3 },
	{ 0x161095cdu, 3 },
	{ 0x3fd0bd9du, 3 },
	{ 0xd6d0504du, 3 },
	// The cave's earth (176).
	{ 0xea80afa5u, 4 },
};
static const content_emitter_t phenitia_emitters[] = {
	{ 0x1abb2815u, 25.0f },  // the tunnel lamp head (216 faces): a third of Terramax's 75, which has half as many (see tunnel_ev)
	{ 0x58b193adu, 1.5f },   // the double lamp globes of the tunnels and the cave (278)
	{ 0x9511b9cdu, 2.0f },   // the bulb panel on the boards (82)
	{ 0x1df0e028u, 3.0f },   // neon: HOTEL
	{ 0xfbcdf100u, 3.0f },   // neon: Spandys
	{ 0xf99ad115u, 3.0f },   // neon: Docs
};
static const content_pack_t phenitia_pack = {
	.materials = phenitia_materials, .materials_len = len(phenitia_materials),
	.bindings = phenitia_bindings, .bindings_len = len(phenitia_bindings),
	.emitters = phenitia_emitters, .emitters_len = len(phenitia_emitters),
	// A warm city evening: some haze and a little dust to catch the low sun,
	// scattered cumulus, a light breeze.
	.haze = 7.0f,
	.dust = 25.0f, .dust_height_km = 0.4f,
	.cloud_kind = 2, .cloud_cover = 0.5f, .wind_mps = 5.0f, .wind_deg = 200.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 3,
	.lamp_wall_material = 0, .lamp_floor_material = 3,
	.tunnel_light_irradiance = 1.8f,
	// The tunnel 40-47 s into the lap has twice Terramax's lamp heads at its
	// strength, so lit as brightly as day; at night, seen from the moonlit road
	// outside (exposed at EV -2.7), its mouth and exit blazed white (median
	// luma 150, 1.1% at 255). The heads are a third as bright (25) and the
	// tunnel exposed 1.5 stops more open to keep its inside as it was.
	.tunnel_ev = 1.0f,
	.terrain_mesa_m = 220.0f, .terrain_seed = 0x2020u,
	.terrain_kind = 1, .terrain_texture = 0x923573cdu,
	.terrain_rock_texture = 0xea80afa5u,
	.moods = 0xf, .default_mood = 2,   // EVENING, as its 1995 sunset
	.valley_floor = true,
	.surface_hue = false,
	.piers = true,
	.forest_conifer = 0x7fdb5778u,
	.forest_broadleaf = 0x7fdb5778u,
	.forest_cover = 0.35f,
	.grade = { 1.03f, 1.00f, 0.96f, 1.04f,  0.95f, 1.00f, 1.05f, 1.03f },
	.grade_night = { 0.97f, 1.00f, 1.04f, 1.05f,  0.94f, 1.00f, 1.07f, 0.98f },
	.road_dust = 0.25f,
	.road_dust_colour = { 150, 140, 125 },
	.wetness = 0.1f,
	.grass_tufts = 1.0f,
};

// 2097 TRACK: SPILSKINANKE (25 Oct, XL_REMASTER.md). Its 1995 sky is a city at
// dusk; the circuit is a city's edge - stone pit walls and a temple, grey
// cuttings through the rock (Altima's cut-cliff texture, hash for hash),
// greebled tech panels, girders, glass towers with light bars, and a brick-
// arched tunnel with its own lamp (Korodera's two tiles). No sprites, so no
// trees of its own.
static const content_material_t spilskinanke_materials[] = {
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "rusty_metal_02",    CONTENT_KIND_SURFACE, 2.0f, 2.0f },   // PAINTED
	{ "marble_cliff_04",   CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED, as Altima's cut cliffs
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "factory_brick",     CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED, as Korodera's
};
static const content_binding_t spilskinanke_bindings[] = {
	// Stone and concrete: the dark block pit walls and temple (350 triangles),
	// the grey concrete of the boards and towers (520), and the chevron
	// barrier walls (710 faces, the tile Karbonis and Firestar share).
	{ 0x547bc895u, 0 },
	{ 0xf0a8686du, 0 },
	{ 0x56bfcce5u, 0 },
	// Steel: the greebled panels of the cuttings and section C (1,396), the
	// girders' X-braced panels (2,024), the grilles (540), the ribbed panels
	// and the corrugated columns both earlier packs bind as steel, the rust
	// gradient of the towers (505) and the cross girder.
	{ 0xf79e2915u, 1 },
	{ 0x6fa5b620u, 1 },
	{ 0x7a096775u, 1 },
	{ 0xf6c72225u, 1 },
	{ 0x1aadab65u, 1 },
	{ 0x6f94086fu, 1 },
	{ 0xc23b520du, 1 },
	// The rock cuttings (1,540).
	{ 0x08766d9du, 2 },
	// The road, keyed on FACE_TRACK_BASE: the purple deck (786 faces, all
	// road), its chevron tiles, the start line's band, the variants, the
	// grid's checks and the pads.
	{ 0xd0941b75u, 3 },
	{ 0xbb03a715u, 3 },
	{ 0x7ba7c68du, 3 },
	{ 0x92a5fe6du, 3 },
	{ 0xe92c4405u, 3 },
	{ 0x57bb0eadu, 3 },
	{ 0xefbcb2edu, 3 },
	{ 0xd6d0504du, 3 },
	{ 0x79519a8du, 3 },
	{ 0x9d2d384du, 3 },
	{ 0x9b0de3cdu, 3 },
	// The tunnel's brick arch (544 faces, none road).
	{ 0xe2e15b6du, 4 },
};
// The lamp set in the brick arch, as Korodera's (core 0.65-0.87 linear), and
// the light bars on the towers (core above 0.8, half the texels).
static const content_emitter_t spilskinanke_emitters[] = {
	{ 0x99f66addu, 15.0f },
	{ 0x07c7b045u, 0.3f },
};
static const content_pack_t spilskinanke_pack = {
	.materials = spilskinanke_materials, .materials_len = len(spilskinanke_materials),
	.bindings = spilskinanke_bindings, .bindings_len = len(spilskinanke_bindings),
	.emitters = spilskinanke_emitters, .emitters_len = len(spilskinanke_emitters),
	// A city evening: haze and a little urban dust under scattered cumulus.
	.haze = 8.0f,
	.dust = 30.0f, .dust_height_km = 0.5f,
	.cloud_kind = 2, .cloud_cover = 0.45f, .wind_mps = 6.0f, .wind_deg = 230.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 3,
	// The tunnel's walls are brick, its floor the road.
	.lamp_wall_material = 4, .lamp_floor_material = 3,
	.exposure_range_night = 4.0f,
	// Grey rock hills beyond, the cuttings' own stone on them.
	.terrain_mesa_m = 200.0f, .terrain_seed = 0x5b15u,
	.terrain_kind = 1, .terrain_texture = 0x08766d9du,
	.terrain_rock_texture = 0x08766d9du,
	.terrain_rock_colour = { 92, 90, 88 },
	.terrain_meadow_colour = { 84, 92, 70 },
	.moods = 0xf, .default_mood = 2,   // EVENING, as its 1995 dusk sky
	.valley_floor = true,
	.surface_hue = false,
	.piers = true,
	.grade = { 1.02f, 1.00f, 0.98f, 1.04f,  0.95f, 1.00f, 1.05f, 1.00f },
	.grade_night = { 0.96f, 1.00f, 1.05f, 1.05f,  0.93f, 1.00f, 1.08f, 0.96f },
	.road_dust = 0.2f,
	.road_dust_colour = { 140, 136, 130 },
	.wetness = 0.15f,
	// Its cuttings' tunnel at 20-23 s on the lap had no light at all (the author, 26
	// Oct: "the dark unlit tunnel") - stock shows its walls by their teal
	// vertex colours. Tunnel lights, tinted by each section's 1995 colour, as
	// Gare's. NOT the wider enclosure reach or hall lights Gare and Vostok
	// take: at 100 m an open cutting under an overhang (7.7 s) became a
	// tunnel and went black at night, and a hall at 37.7 s washed orange.
	.tunnel_light_irradiance = 1.8f,
	.tunnel_light_tint = 0.8f,
	// THE CITY (WISHLIST_24H 3): the painted skyline the analytic sky replaced.
	.city = 0.50f, .city_height_m = 180.0f, .city_windows = 2.0f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 3, .edges = false, .chase = false, .colour = { { 128, 84, 14 }, { 128, 84, 14 }, { 128, 84, 14 } } },
};

// 2097 TRACK: ODESSA KEYS (25 Oct, XL_REMASTER.md). A harbour city at night -
// its 1995 sky a red skyline under black - quays of plank barriers, navy and
// grey cladding (Terramax's tiles), hazard-striped blocks, METRO and window
// facades, and long tunnels the 1995 art lights only with red and blue
// vertex colours. Its library is the one the other 2097 circuits share.
static const content_material_t odessa_materials[] = {
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED
	{ "leafy_grass",       CONTENT_KIND_SURFACE, 3.0f, 2.8f },   // PAINTED, as Terramax's
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "weathered_planks",  CONTENT_KIND_SURFACE, 3.0f, 2.0f },   // PAINTED, the quays' planking
};
static const content_binding_t odessa_bindings[] = {
	// Concrete: the grey boards (84) and their dark backs (210).
	{ 0xf0a8686du, 0 },
	{ 0x36f15e4du, 0 },
	// Steel: the navy cladding (2,747 triangles, Terramax's), the grey steel
	// (1,724), the hazard-striped blocks (1,516 and 140), the ribbed iron
	// (254, Korodera's), the pale blue cladding (202), the chevron barrier
	// (226 faces) and the green X-braced panel (94).
	{ 0xdaff64adu, 1 },
	{ 0x6837e0cdu, 1 },
	{ 0xf279e525u, 1 },
	{ 0xcd12c5adu, 1 },
	{ 0x1f04184du, 1 },
	{ 0x25748e85u, 1 },
	{ 0x2ff5723du, 1 },
	{ 0x1b9279e5u, 1 },
	// The grass (366).
	{ 0xaf832885u, 2 },
	// The road, keyed on FACE_TRACK_BASE: the grey deck (1,204 faces), its
	// variants, the start line's band, the grid's checks and the pads.
	{ 0xd45d2f9du, 3 },
	{ 0xb6dffce5u, 3 },
	{ 0x23dcdba5u, 3 },
	{ 0x7ba7c68du, 3 },
	{ 0xefbcb2edu, 3 },
	{ 0xd6d0504du, 3 },
	{ 0x79519a8du, 3 },
	{ 0x9d2d384du, 3 },
	{ 0x9b0de3cdu, 3 },
	// The plank barriers with their orange chevrons (1,096 faces).
	{ 0x59a32de5u, 4 },
};
// The two striped lamp globes (sprites, cores over 0.6 linear).
static const content_emitter_t odessa_emitters[] = {
	{ 0x049fac98u, 0.15f },
	{ 0xa79303e5u, 0.15f },
};
static const content_pack_t odessa_pack = {
	.materials = odessa_materials, .materials_len = len(odessa_materials),
	.bindings = odessa_bindings, .bindings_len = len(odessa_bindings),
	.emitters = odessa_emitters, .emitters_len = len(odessa_emitters),
	// Sea air over a harbour at night: haze and a thin salt mist, scattered
	// cloud on a sea breeze.
	.haze = 8.0f,
	.dust = 20.0f, .dust_height_km = 0.3f,
	.cloud_kind = 2, .cloud_cover = 0.4f, .wind_mps = 9.0f, .wind_deg = 160.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 2,
	// Its tunnels are lit only by red and blue vertex colours. Its long
	// covered spans (num 75-103 and 130-166, 14-30 s into the lap) have their
	// roof far over the bake's 28.6 m and read as moonlit open air - black at
	// night, unlit by day; enclosed from 100 m (test/tunnelcheck.py).
	.tunnel_light_irradiance = 1.8f,
	.enclosure_range_m = 100.0f,
	// Flat ground round the harbour.
	.terrain_mesa_m = 40.0f, .terrain_seed = 0x0de5u,
	.terrain_kind = 2, .terrain_texture = 0xf0a8686du,
	.moods = 0xf, .default_mood = 3,   // NIGHT, as its 1995 sky
	.valley_floor = true,
	.surface_hue = true,
	.piers = true,
	.grade = { 1.00f, 0.99f, 1.01f, 1.04f,  0.94f, 0.98f, 1.06f, 1.02f },
	.grade_night = { 0.98f, 0.98f, 1.04f, 1.05f,  0.93f, 0.97f, 1.08f, 1.00f },
	.road_dust = 0.15f,
	.road_dust_colour = { 130, 130, 135 },
	.wetness = 0.35f,
	// THE BAKED LIGHT: the red and blue its 1995 vertex colours paint, given
	// back as light at night - without it the open road went grey under the
	// moon where stock is red (the author, 25 Oct: "fix the red lighting"). 1 only
	// turned the road orange, 4 matched stock's red by eye and 12 washed it
	// out (odessa-baked-light.png).
	.baked_light = 3.0f,
	// THE CITY (WISHLIST_24H 3): the painted skyline the analytic sky replaced.
	.city = 0.45f, .city_height_m = 160.0f, .city_windows = 2.5f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 2, .edges = true, .chase = false, .colour = { { 128, 18, 14 }, { 128, 18, 14 }, { 128, 18, 14 } } },
};

// 2097 TRACK: GARE D'EUROPA (25 Oct, XL_REMASTER.md). A city at night - its
// 1995 sky a skyline of lit towers - round a great station whose roof panels
// carry rows of lamps, a monorail on seventeen pylons, a zeppelin and camera
// droids (scene.c animates all three as 2097 does). Its road and barriers are
// the library the other 2097 circuits share; its cyan globes are Altima's.
static const content_material_t gare_materials[] = {
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "rock_face_03",      CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
};
static const content_binding_t gare_bindings[] = {
	// Concrete: the grey boards (18) and the purple barrier panels with
	// their striped posts (392 faces).
	{ 0xf0a8686du, 0 },
	{ 0x835bd765u, 0 },
	// Steel: the grey steel of the pylons, the zeppelin and the monorail
	// (1,981), the navy cladding (1,084, Terramax's), the pale blue cladding
	// (577), the dark slotted panels (872), the green X girders (872), the
	// ribbed iron (432), the hazard stripes (371), the ribbed boards (96), the
	// chevron barrier (552 faces) and the monorail's METRO panels.
	{ 0x6837e0cdu, 1 },
	{ 0xdaff64adu, 1 },
	{ 0xdfe8c89du, 1 },
	{ 0x7eb1bc5du, 1 },
	{ 0x6fa5b620u, 1 },
	{ 0x1f04184du, 1 },
	{ 0xf279e525u, 1 },
	{ 0xf6c72225u, 1 },
	{ 0x2ff5723du, 1 },
	{ 0xfe0a1e25u, 1 },
	// The road, keyed on FACE_TRACK_BASE: the purple deck (994 faces), its
	// variants and the yellow-striped tiles, the start line, the grid and the
	// pads.
	{ 0xcd64936du, 2 },
	{ 0x26c98afdu, 2 },
	{ 0xf5137425u, 2 },
	{ 0x10a5bec5u, 2 },
	{ 0x3fd0bd9du, 2 },
	{ 0x7ba7c68du, 2 },
	{ 0xefbcb2edu, 2 },
	{ 0xd6d0504du, 2 },
	{ 0x79519a8du, 2 },
	{ 0x9d2d384du, 2 },
	{ 0x9b0de3cdu, 2 },
	// The brown streaked ground (1,178).
	{ 0xa873b245u, 3 },
};
static const content_emitter_t gare_emitters[] = {
	{ 0x1abb2815u, 6.0f },   // the tunnel lamp head (168 faces); at Phenitia Park's 25 the tunnel 56 s in blew out cream, where stock is dark red
	{ 0x20f8abf5u, 1.0f },   // the lamp panels on the city blocks (3,056 triangles; cores at 0.8-0.87, nothing 0.4-0.8)
	// THREE strengths, not five (15 Nov): the renderer has four emitter slots,
	// one a distinct strength (LAMPS_MAX), and the skyline's lit windows take
	// one. With five here the striped globes and the WHOLE SKYLINE'S WINDOWS
	// stayed unlit ("more than 4 lamp strengths" in the log, since 1 Nov). So
	// the starburst shares the panels' 1.0 (it was 2.0) and the striped globe
	// the cyan globes' 0.18 (0.15).
	{ 0x920a4efdu, 1.0f },   // the starburst lights (80)
	{ 0x2f05699eu, 0.18f },  // Altima's cyan globes (61 sprites)
	{ 0xa79303e5u, 0.18f },  // the striped globe (8), as Odessa Keys'
};
// The ship statues by the start line, polished chrome (8 Nov, the author).
static const content_binding_t gare_finishes[] = {
	{ 0xe09b62d5u, 7 },
	{ 0x920a4efdu, 7 },
};

// THE BACK-STORY ON THE WALLS (TRACK_ENHANCEMENTS.md 3.5; the author's D6). The fan
// wiki's uncited story: a disused Metro, cleared of a criminal underworld by
// the UN and opened as a circuit in 2081. Pictures made by
// asset-prep/track-enhancements/make_signage.swift, copied to content/decals/.
// Few, on tunnel and hall walls, lit only by what lights the wall.
static const content_decal_t gare_decals[] = {
	// High on the tunnel walls, over the banked kerbs: at 1-2 m over the
	// road's centre they were placed and then hidden behind the banks from
	// the chase camera (captured).
	{ "gare-un-cleared.png",    256, 128,  93,  1, 0, 6.0f, 6.5f },
	{ "gare-tunnel-sealed.png", 256,  64, 100, -1, 0, 5.5f, 6.5f },
	{ "gare-tag-1.png",         256,  96, 108,  1, 0, 5.5f, 5.0f },
	{ "gare-metro-sign.png",    256,  64, 244,  1, 0, 6.5f, 7.0f },
	{ "gare-tag-2.png",         256,  96, 252, -1, 0, 5.5f, 5.0f },
	{ "gare-un-cleared.png",    256, 128, 300, -1, 0, 6.0f, 6.5f },
	{ "gare-tag-3.png",         256,  96, 340,  1, 0, 5.5f, 5.0f },
	{ "gare-tunnel-sealed.png", 256,  64, 348, -1, 0, 5.5f, 6.5f },
};
static const content_pack_t gare_pack = {
	.materials = gare_materials, .materials_len = len(gare_materials),
	.bindings = gare_bindings, .bindings_len = len(gare_bindings),
	.emitters = gare_emitters, .emitters_len = len(gare_emitters),
	// City air at night: haze and a little dust over the lights, thin cloud.
	.haze = 8.0f,
	.dust = 20.0f, .dust_height_km = 0.4f,
	.cloud_kind = 2, .cloud_cover = 0.9f, .wind_mps = 6.0f, .wind_deg = 220.0f,
	// THE THUNDERSTORM (TRACK_ENHANCEMENTS.md 3.5, 15 Nov; the fans' first
	// memory of this circuit, and the author's D2): rain outside (the fall stops
	// under a roof), strikes over the skyline, and the thunder he picked -
	// 2097's own sample for the crack, two recorded rolls under it.
	.snowfall = 0.8f, .gust = 0.4f, .rain = true,
	.storm = 4.0f, .storm_near_m = 300.0f, .storm_far_m = 1500.0f, .storm_recorded = true,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 2,
	.lamp_wall_material = 1, .lamp_floor_material = 2, .lamp_wall_painted = true,
	// Its tunnels are lit only by green and red vertex colours: Karbonis'
	// tunnel lights (which take the bake's point lamps, so the globes cast
	// none of their own) and the baked light (Odessa Keys').
	.tunnel_light_irradiance = 1.8f,
	.tunnel_light_tint = 0.8f,
	// Lamps on the long hall's walls and roof (46 s): night median 5 -> 112
	// at 1, against stock's 39; 0.6 keeps it nearer stock's mood.
	.hall_light_irradiance = 0.6f,
	// Its tall tunnels and the station's roof are over the bake's 28.6 m:
	// at 14 and 46 s into the lap they read half open (tunnel 0.45 and 0.61,
	// no light). Enclosed from 86 m (test/tunnelcheck.py: 52 -> 194).
	.enclosure_range_m = 86.0f,
	// Stock's tunnels are dim and coloured (median luma 6-23); at the
	// default EV 2.5 these read 76-111. At 3.5 the red tunnels sat near
	// stock but the long hall 46 s in went black (3 against stock's 39);
	// 3.0 between.
	.tunnel_ev = 3.0f,
	.baked_light = 3.0f,
	// Flat ground round the city.
	.terrain_mesa_m = 40.0f, .terrain_seed = 0x6a7eu,
	.terrain_kind = 2, .terrain_texture = 0xa873b245u,
	.moods = 0xf, .default_mood = 3,   // NIGHT, as its 1995 sky
	.valley_floor = true,
	.surface_hue = true,
	.piers = true,
	.grade = { 1.00f, 0.99f, 1.01f, 1.04f,  0.94f, 0.98f, 1.06f, 1.02f },
	.grade_night = { 0.98f, 0.98f, 1.04f, 1.05f,  0.93f, 0.97f, 1.08f, 1.00f },
	.road_dust = 0.15f,
	.road_dust_colour = { 130, 130, 135 },
	.wetness = 0.6f,
	// THE CITY (WISHLIST_24H 3): the painted skyline the analytic sky replaced.
	.city = 0.55f, .city_height_m = 220.0f, .city_windows = 2.5f,
	.finishes = gare_finishes, .finishes_len = len(gare_finishes),
	.chrome_object = "reduc",
	// Its red tunnels keep the 1995 painting (the author, 9 Nov, beside the PlayStation).
	.baked_keep = 0.6f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 1, .edges = false, .chase = false, .colour = { { 128, 16, 12 }, { 28, 60, 128 }, { 128, 16, 12 } } },
	.decals = gare_decals, .decals_len = len(gare_decals),
};

// 2097 TRACK: VOSTOK ISLAND (25 Oct, XL_REMASTER.md). An island at night - its
// 1995 sky stars over a dark sea - of grey rock, park grass and palms round a
// lion's head, with the most tunnels of any 2097 circuit; their lamp head and
// light-band walls are this game's own tiles (Terramax's and Arridos').
static const content_material_t vostok_materials[] = {
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "rock_face_03",      CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "leafy_grass",       CONTENT_KIND_SURFACE, 3.0f, 2.8f },   // PAINTED, as Terramax's
};
static const content_binding_t vostok_bindings[] = {
	// Concrete: the plank barriers (656 faces), the window facades (160), the
	// grey boards and their backs.
	{ 0x980e25b5u, 0 },
	{ 0x5deefc06u, 0 },
	{ 0xf0a8686du, 0 },
	{ 0x36f15e4du, 0 },
	// Steel: the corrugated track ends and boards (689), the green X girders
	// (1,236), the grey steel of the camera droids and cubes (392), the hazard
	// stripes (180 and 36), the ribbed boards (72), the chevron wall (568
	// faces), and the tunnels' ribbed light-band and dotted walls, as
	// Terramax's - painted steel, not lamp surfaces.
	{ 0x1aadab65u, 1 },
	{ 0x6fa5b620u, 1 },
	{ 0x6837e0cdu, 1 },
	{ 0xf279e525u, 1 },
	{ 0xcd12c5adu, 1 },
	{ 0xf6c72225u, 1 },
	{ 0xf5ec7fcdu, 1 },
	{ 0xf93d49e5u, 1 },
	{ 0x379cb44du, 1 },
	// The road, keyed on FACE_TRACK_BASE: the grey deck (1,168 faces), its
	// variants, the start line, the grid's checks and the pads.
	{ 0xf13871b5u, 2 },
	{ 0xa274fc8du, 2 },
	{ 0xd19f70fdu, 2 },
	{ 0xba58a045u, 2 },
	{ 0x7ba7c68du, 2 },
	{ 0xefbcb2edu, 2 },
	{ 0xd6d0504du, 2 },
	{ 0x79519a8du, 2 },
	{ 0x9d2d384du, 2 },
	{ 0x9b0de3cdu, 2 },
	// Rock: the lion's head and the grey-green outcrops (3,193), the brown
	// earth banks (1,430).
	{ 0x48b20ee5u, 3 },
	{ 0x8d259845u, 3 },
	// The park grass (1,479 and 101 - a grey texture its vertex colours
	// paint green).
	{ 0xa974f57du, 4 },
};
static const content_emitter_t vostok_emitters[] = {
	{ 0x1abb2815u, 25.0f },  // the tunnel lamp head (224 faces)
	{ 0x2f05699eu, 0.18f },  // Altima's cyan globes (136 triangles)
	{ 0xa79303e5u, 0.15f },  // the striped globe (16), as Odessa Keys'
	{ 0x07c7b045u, 0.1f },   // Spilskinanke's light bars (12 - the cave gantry's lamp; at 0.3 a white slab)
};
static const content_pack_t vostok_pack = {
	.materials = vostok_materials, .materials_len = len(vostok_materials),
	.bindings = vostok_bindings, .bindings_len = len(vostok_bindings),
	.emitters = vostok_emitters, .emitters_len = len(vostok_emitters),
	// Clean sea air at night: a little haze, a thin salt mist, scattered cloud.
	.haze = 6.0f,
	.dust = 10.0f, .dust_height_km = 0.3f,
	.cloud_kind = 2, .cloud_cover = 0.3f, .wind_mps = 10.0f, .wind_deg = 200.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 1,
	.lamp_wall_material = 1, .lamp_floor_material = 2,
	// Its cavern and long tunnels are lit by vertex colours more than by
	// fittings: Karbonis' tunnel lights, tinted by each section (Gare
	// d'Europa's). They take the bake's point lamps, so the globes cast none.
	.tunnel_light_irradiance = 1.8f,
	.tunnel_light_tint = 0.8f,
	// Lamps on the cavern's walls and roof (33 s): noon median 19 -> 89
	// against stock's 78, night 14 -> 115.
	.hall_light_irradiance = 1.0f,
	// Its cavern under the gantry (33 s into the lap) has its roof far over
	// the bake's 28.6 m and read as open air - dark by day, unlit at night.
	// Enclosed from 100 m (test/tunnelcheck.py: num 0-18 and 172-209).
	.enclosure_range_m = 100.0f,
	// Low island hills beyond.
	.terrain_mesa_m = 120.0f, .terrain_seed = 0x7057u,
	.terrain_kind = 1, .terrain_texture = 0xa974f57du,
	.terrain_rock_texture = 0x48b20ee5u,
	.terrain_rock_colour = { 90, 90, 92 },
	.terrain_meadow_colour = { 70, 96, 56 },
	.moods = 0xf, .default_mood = 3,   // NIGHT, as its 1995 sky
	.valley_floor = true,
	.surface_hue = true,
	.piers = true,
	.grade = { 0.99f, 1.00f, 1.02f, 1.04f,  0.94f, 0.99f, 1.06f, 1.00f },
	.grade_night = { 0.97f, 0.99f, 1.05f, 1.05f,  0.93f, 0.98f, 1.08f, 0.98f },
	.road_dust = 0.15f,
	.road_dust_colour = { 130, 130, 135 },
	.wetness = 0.2f,
};

// 2097 TRACK: TALON'S REACH (25 Oct, XL_REMASTER.md section 5). INDOORS: a
// vast industrial hall of pipes, trusses and light tubes under a painted
// ceiling of trusses and lamps (its 1995 "sky", kept and lit - the author's D3).
static const content_material_t talon_materials[] = {
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED
	{ "blue_metal_plate",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
};
static const content_binding_t talon_bindings[] = {
	// Concrete: the blue-grey wall panels (2,687 triangles) and the plank
	// barriers with their chevrons (740 faces).
	{ 0xcb961445u, 0 },
	{ 0x59a32de5u, 0 },
	// Steel: the dark and black wall panels (2,040, 1,754, 366), the ribbed
	// panels (214, 344), the pipes (620) and their chrome runs (grid15 and
	// its kin - their highlights are painted, not lamps), the red gantry
	// trusses (714 and the 164-face tile), the hazard poles (84), the fan
	// and camera droids' steel, and the chevron barrier (152).
	{ 0xe2fddb65u, 1 },
	{ 0x1b0091fdu, 1 },
	{ 0x45bfb86du, 1 },
	{ 0x18e79d75u, 1 },
	{ 0xaa4ac37du, 1 },
	{ 0x190eb1cdu, 1 },
	{ 0x8c159bd5u, 1 },
	{ 0xbd40fa7du, 1 },
	{ 0xf4844ffdu, 1 },
	{ 0x17fe3138u, 1 },
	{ 0x8ec08e25u, 1 },
	{ 0x36fa0c35u, 1 },
	{ 0x69062af5u, 1 },
	{ 0x2459ff68u, 1 },
	{ 0xcd5aaa05u, 1 },
	{ 0x6837e0cdu, 1 },
	{ 0xf279e525u, 1 },
	{ 0x56bfcce5u, 1 },
	// The road, keyed on FACE_TRACK_BASE: the purple deck (930 faces), its
	// variants, the start line, the grid's checks and the pads.
	{ 0x18e8c37du, 2 },
	{ 0x80050515u, 2 },
	{ 0xedb198a5u, 2 },
	{ 0x7ba7c68du, 2 },
	{ 0xefbcb2edu, 2 },
	{ 0xd6d0504du, 2 },
	{ 0x79519a8du, 2 },
	{ 0x9d2d384du, 2 },
	{ 0x9b0de3cdu, 2 },
};
// The round lightboxes (146; core 0.78 linear) and the white light tubes
// (64 and 12): a tube's painted core reaches only 0.51, just over the emission
// mask's 0.50, so it emits a fraction of its strength.
static const content_emitter_t talon_emitters[] = {
	{ 0x6942ca35u, 25.0f },
	{ 0xc0f0625du, 25.0f },
	{ 0xee371445u, 25.0f },
};
static const content_pack_t talon_pack = {
	.materials = talon_materials, .materials_len = len(talon_materials),
	.bindings = talon_bindings, .bindings_len = len(talon_bindings),
	.emitters = talon_emitters, .emitters_len = len(talon_emitters),
	// Still air indoors, no weather.
	.haze = 1.0f,
	.cloud_kind = 0, .cloud_cover = 0.0f, .wind_mps = 0.0f, .wind_deg = 0.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 0,
	.lamp_wall_material = 1, .lamp_floor_material = 2,
	// The whole hall: its roof stands 86-100 m over much of the road
	// (test/tunnelcheck.py), so enclosed from 100 m, lit by the tunnel lights
	// over the road and the hall lights on its walls and roof.
	.enclosure_range_m = 100.0f,
	.tunnel_light_irradiance = 1.8f,
	.tunnel_light_tint = 0.8f,
	.hall_light_irradiance = 1.0f,
	// No terrain: nothing outside the hall (terrain_mesa_m 0).
	.moods = 0x8, .default_mood = 3,   // indoors the moon outside is only a dim fill
	.surface_hue = true,
	.piers = false,
	.grade = { 1.00f, 0.99f, 1.01f, 1.04f,  0.95f, 0.98f, 1.05f, 1.00f },
	.grade_night = { 1.00f, 0.99f, 1.01f, 1.04f,  0.95f, 0.98f, 1.05f, 1.00f },
	.wetness = 0.0f,
	.indoor = true,
	.indoor_dome = 1.0f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 4, .edges = false, .chase = false, .colour = { { 30, 118, 128 }, { 30, 118, 128 }, { 30, 118, 128 } } },
};

// The packs for 2097's circuits, in its race order (race.c, xl_tracks).
static const content_pack_t *const xl_packs[XL_TRACKS] = {
	&talon_pack,        // Talon's Reach: indoors
	&sagarmatha_pack,   // Sagarmatha
	&valparaiso_pack,   // Valparaiso
	&phenitia_pack,     // Phenitia Park
	&gare_pack,         // Gare d'Europa
	&odessa_pack,       // Odessa Keys
	&vostok_pack,       // Vostok Island
	&spilskinanke_pack, // Spilskinanke
};

static const content_pack_t firestar_pack = {
	// A deep-blue airglow at night (the author, 12 Oct: "it's black - compare with
	// the 1995 look. want a hint of that blue").
	.night_airglow = 0.4f,
	// 13 Oct, the author: "headlights not apparent at night. Track overall appears
	// overexposed ... the middle needs to be lowered"; the sky "deeper blue
	// almost black". The night is exposed for the colony's own lamps - EV 4
	// against the moon's -4 at the grid, the 8-stop reach pinned - so the
	// headlamps showed at 1/256 of their moonlit strength: x150 lights a pool
	// once out of the lamp-lit stretches (the glare limit caps it, x300 is the
	// same). And the frame a stop and a quarter under the meter at night, half a
	// stop at dusk. The airglow from 1.5 to 0.4: blue-black.
	.spot_gain = 150.0f,
	.exposure_bias = 0.5f, .exposure_bias_night = 1.25f,
	.materials = firestar_materials, .materials_len = len(firestar_materials),
	.bindings = firestar_bindings, .bindings_len = len(firestar_bindings),
	.emitters = firestar_emitters, .emitters_len = len(firestar_emitters),
	// MARS: thin CO2 air that barely scatters, no ozone, and fine red dust
	// doing the sky's work - it absorbs blue and scatters red broadly, but
	// what blue it scatters goes into a tight forward lobe: a butterscotch sky
	// and a BLUE sunset round the sun.
	// 14 Nov, the overhaul toward the film's Mars (the author: "close to Total Recall
	// Mars territory but not quite there yet"): the sky was a flat butterscotch
	// (haze 14, dust 30 over 6 km, albedo 0.95 / 0.80 / 0.60, blue g 0.95).
	// Redder dust and more of it, lower: a saturated red sky and red light on
	// everything. Option C of four on firestar-sky-options-*.png.
	.rayleigh = 0.04f, .no_ozone = true,
	.haze = 18.0f,
	.dust = 70.0f, .dust_height_km = 4.0f,
	.aerosol_albedo = { 1.0f, 0.44f, 0.28f }, .aerosol_g = 0.55f, .aerosol_g_blue = 0.55f,
	.ground_albedo = { 0.50f, 0.14f, 0.08f },
	// A trace of thin water-ice cloud.
	.cloud_kind = 1, .cloud_cover = 0.1f, .wind_mps = 10.0f, .wind_deg = 60.0f,
	.heat_shimmer = 0.0f,
	// THE SPACEPORT: a launch about every 45 s from a cluster of pads 2.5 km
	// out, the first within seconds of the start; plumes living 150 s. At 6 km
	// the mesas hid every lift-off and most of the climb.
	.launch_chance = 1.0f, .launch_km = 2.5f, .launch_scale = 1.4f, .contrails = 0,
	.launch_period_s = 45.0f, .launch_plume_s = 150.0f, .launch_spread_km = 0.8f,
	// "HDR blues and oranges with lots of glow": twice the bloom (three
	// haloed one big lit panel into a white blob).
	.glow = 2.0f,
	// The colony is lit by its own panels, not the dusk (with the lamps off
	// its canyon is near black), and at the default reach of 1.5 EV the
	// exposure stayed the dusk's: the author, "too overexposed, too much white".
	// Swept 1.5 / 3 / 4.5 on the Cold Storage canyon at 0:24.9: median luma
	// 123 / 76 / 44, the last crushing the dark.
	.exposure_range = 3.0f,
	// At night the moonlit mood sits further still below the lit colony.
	.exposure_range_night = 8.0f,
	// Round the lit panels the tiles keep their painting.
	.lamp_wall_material = 0, .lamp_floor_material = 4,
	// Mesas and buttes beyond the colony, the red ground's material.
	.terrain_mesa_m = 260.0f, .terrain_seed = 0x3a75e1u,
	.terrain_texture = 0x2623890du,
	// Dusk is the 1995 sky's: an orange horizon under a starry blue-black.
	.moods = 0xf, .default_mood = 2,
	.valley_floor = true, .floor_pits = true,
	.piers = true,
	// The road grime on the ships (CINEMATIC 1).
	.hull_grime_colour = { 160, 92, 58 },
	// The grade (CINEMATIC 5): rust light, teal shadow.
	// 14 Nov: harder - red light, teal shadow, more contrast and colour.
	.grade = { 1.16f, 0.90f, 0.80f, 1.14f,  0.88f, 1.00f, 1.10f, 1.20f },
	.grade_night = { 1.04f, 0.97f, 0.98f, 1.10f,  0.90f, 1.00f, 1.10f, 1.10f },
	// The road dust (CINEMATIC 6): rust-red Martian dust.
	.road_dust = 1.0f,
	.road_dust_colour = { 170, 96, 60 },
	// BLOWN SAND (13 Nov): sand streaming along the ground and through the
	// air on the wind (the snow's machinery, nothing falling), none under the
	// colony's roofs. The dust devils (devils_push) are built but OFF: none
	// was caught on camera to judge - set .devils to try them.
	.snowfall = 1.0f, .gust = 0.6f, .spindrift = 1.0f, .fall_kind = 3, .devils = 0,
	// THE COLONY BEYOND THE CIRCUIT (14 Nov; the author: "close to Total Recall Mars
	// territory but not quite there yet"): low blocks and pressure domes over
	// the plain, and one pyramid mountain on the skyline. BUILT AND OFF: the
	// circuit runs in a canyon, so from the road neither showed in any capture,
	// and from above the blocks left on level ground are few and lost in the
	// dust. To try the blocks: .city = 0.45f. The pyramid is on since the same
	// evening, nearer, smaller and placed where the lap looks (scene.c).
	.city = 0.0f, .city_height_m = 70.0f, .city_windows = 2.5f,
	.city_domes = 0.4f, .city_beacons = 1.0f, .city_keep_m = 200.0f,
	.terrain_peak_m = 760.0f, .terrain_peak_km = 2.1f,
	// THE NIGHT (14 Nov): Phobos and Deimos for the crescent, and the colony's
	// light on the dust over one ridge.
	.mars_moons = true, .night_sky_follow = 0.85f,
	// LANDMARKS: six, three domes and three towers, where the lap looks.
	.landmarks = 6, .landmark_scale = 1.0f,
	// THE INTERIORS (14 Nov): neon tubes along the walls of every roofed
	// stretch, and steam from vents at the walls' feet.
	.neon = 1.8f, .vents = 6,
	.interior_darken = 1.5f, .interior_darken_night = 2.2f,
	.town_glow = 10.0f,
};

// RANDOM WEATHER (22 Oct; the author's pick). REMASTER SETTINGS > WEATHER: PACK
// (the circuit's own, as before), DRY, RAIN, MIST or RANDOM. A choice other
// than PACK rewrites a COPY of the circuit's pack at the race's load
// (content_set_weather, from race_init before content_apply) and every
// reader of the pack - the air, the clouds, the blizzard, the wet road, the
// mist, the wind in the mixer - takes the copy, so they agree. RAIN is
// Korodera's rain (a steady fall, a wet road, a low overcast, more haze);
// MIST is Karbonis' valley fog, a little wet; DRY is none of those, the
// pack's clouds kept. RANDOM draws ONE cosmetic number: PACK half the time,
// the rest shared. Nothing here touches the simulation.
static content_pack_t weather_pack;
static int weather_pack_circuit = -1;
static int weather_mode_now = 0;

static const content_pack_t *content_pack_base(int circuit);

void content_set_weather(int circuit, int mode, uint32_t roll) {
	weather_pack_circuit = -1;
	weather_mode_now = 0;
	const content_pack_t *base = content_pack_base(circuit);
	if (!base || mode <= 0) {
		return;
	}
	if (mode == 4) {
		int r = (int)(roll % 6u);   // 0-2 the pack, 3 dry, 4 rain, 5 mist
		mode = r < 3 ? 0 : r - 2;
		if (mode == 0) {
			return;
		}
	}
	weather_pack = *base;
	content_pack_t *w = &weather_pack;
	if (mode == 1) {           // DRY
		if (w->rain) {
			w->snowfall = 0.0f;
		}
		w->rain = false;
		w->mist = 0.0f;
		w->wetness = 0.0f;
		w->storm = 0.0f;
	}
	else if (mode == 2) {      // RAIN
		w->rain = true;
		w->snowfall = 1.0f;
		w->gust = 0.3f;
		w->spindrift = 0.0f;
		w->wetness = max(w->wetness, 0.8f);
		w->cloud_kind = 2;
		w->cloud_cover = 0.95f;
		w->haze = max(w->haze * 1.6f, 4.0f);
		w->mist = 0.0f;
		w->heat_shimmer = 0.0f;
		w->road_dust = 0.0f;
	}
	else if (mode == 3) {      // MIST
		if (w->rain) {
			w->snowfall = 0.0f;
			w->rain = false;
		}
		w->mist = 8.0f;
		w->mist_depth_m = 10.0f;
		w->mist_level_m = 14.0f;
		w->wetness = max(w->wetness, 0.3f);
		w->heat_shimmer = 0.0f;
		w->storm = 0.0f;
	}
	weather_pack_circuit = circuit;
	weather_mode_now = mode;
	printf("content: weather %s on circuit %d\n", mode == 1 ? "DRY" : mode == 2 ? "RAIN" : "MIST", circuit);
}

// FUN'S OWN SKY (the author, 29 Nov: "different skies/clouds for the fun version").
// A look that asks for one races a COPY of the circuit's pack, as a weather
// choice does (above), with the air cleaned - a deep clear blue to a pale
// horizon - and fat fair-weather cumulus overhead, which the look's bands
// then flatten. Only a fair-weather circuit: one whose own weather is rain,
// snow, a storm or thick smog keeps its sky, because that weather is the
// circuit. Called from race_init after content_set_weather and before
// content_apply; photoreal only.
void content_set_fun_look(int circuit) {
	const fun_look_t *look = fun_look_now();
	if (!look || !look->sky) {
		return;
	}
	const content_pack_t *now = content_pack_for_circuit(circuit);
	if (!now || now->snowfall > 0.0f || now->rain || now->storm > 0.0f || now->indoor || now->dust > 300.0f) {
		return;
	}
	if (weather_pack_circuit != circuit) {
		weather_pack = *now;
		weather_pack_circuit = circuit;
	}
	content_pack_t *w = &weather_pack;
	w->haze = fminf(w->haze, 3.0f);
	w->dust *= 0.2f;
	w->cloud_kind = 2;
	w->cloud_cover = 0.64f;   // (0.42 left the sky empty from the road: Terramax's own 0.6 shows a few)
	w->mist *= 0.5f;
	printf("content: FUN's own sky on circuit %d\n", circuit);
}

bool content_has_pack(int circuit) {
	return content_pack_base(circuit) != NULL;
}

int content_weather_mode(void) {
	return weather_mode_now;
}

const content_pack_t *content_pack_for_circuit(int circuit) {
	if (weather_pack_circuit == circuit) {
		return &weather_pack;
	}
	return content_pack_base(circuit);
}

// WIPEOUT 3'S DARK STRETCHES (8 Nov; the author: "long dark twisty sections with no
// catseyes, and often with no trackside lighting"). MEASURED from a lap of each
// circuit at noon and at night against stock: runs of road whose frame fell far
// under stock's (first and last section number). Their sections count as
// enclosed - lamps, tunnel exposure, cat's eyes lit of themselves - whether the
// bake found a roof or not; many are canyons and halls it cannot see the top of.
static const int16_t porto_dark_runs[] = { 174, 217, 241, 250 };
static const int16_t megamall_dark_runs[] = { 90, 117, 157, 217, 229, 230, 363, 367 };
static const int16_t sampa_dark_runs[] = { 4, 14, 23, 61, 82, 127, 141, 144, 162, 164, 176, 222, 276, 281, 288, 311, 332, 361 };
static const int16_t hifumii_dark_runs[] = { 35, 81, 217, 232, 244, 264 };
static const int16_t stanza_dark_runs[] = { 12, 40, 55, 231, 240, 270, 277, 280, 287, 331 };
static const int16_t terminal_dark_runs[] = { 11, 29, 38, 104, 114, 168, 175, 179, 186, 216, 224, 307 };
// LOCAL FALLS (TRACK_ENHANCEMENTS.md B3): the stretches the blossom falls on,
// first and last section numbers. P-Mar's trees are scenery models, not
// sprites, so its stretches were read off a look-over lap (15 Nov): trees
// line the road at sections 61 and 110 and again at 255.
static const int16_t pmar_fall_runs[] = { 50, 120, 240, 270 };
static const int16_t manor_dark_runs[] = { 0, 8, 47, 62, 140, 171, 201, 213, 224, 248, 255, 262 };
static const int16_t pmar_dark_runs[] = { 26, 29, 147, 184, 267, 315, 389, 399, 408, 435 };

// WIP3OUT: PORTO KORA (1 Nov 2026, WO3_REMASTER.md). A Portuguese harbour
// town at dusk - its 1995 sky a navy gradient with a warm band at the horizon
// and a skyline strip of a port: quays, cranes, a lighthouse, a cargo ship, a
// railway on a bridge, palms and bushes among tiled houses. Keyed by the
// hashes WIPEOUT_BAKE_DEBUG printed for its tiles and scene.cmp (the track's
// 16 tiles through library.ttf, as track_load composes them).
static const content_material_t porto_materials[] = {
	{ "asphalt_track",     CONTENT_KIND_ROAD,   14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED: walls, tunnels, buildings, barriers
	{ "rock_face_03",      CONTENT_KIND_SURFACE, 4.0f, 2.0f },   // PAINTED: rocks
	{ "forest_ground_04",  CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED: the ground skins and sandbanks
	{ "rusty_metal_02",    CONTENT_KIND_SURFACE, 2.5f, 2.0f },   // PAINTED: cranes, pipes, the train, mooring
	{ "weathered_planks",  CONTENT_KIND_SURFACE, 3.0f, 2.0f },   // PAINTED: jetties, crates, the cargo ship
};
static const content_binding_t porto_bindings[] = {
	// The road, keyed on FACE_TRACK_BASE: the main tile (1,072 faces), the
	// start line's, the pads' and three variants.
	{ 0x7dfd8e9du, 0 }, { 0x465551f5u, 0 }, { 0x7f75c665u, 0 }, { 0xbe9961b5u, 0 }, { 0xac21c405u, 0 },
	// The trackside barriers - the sloped walls beside the road, grey and
	// purple striped (1,248 faces over seven tiles).
	{ 0x89e9ff05u, 1 }, { 0x219edae5u, 1 }, { 0x2cd51f65u, 1 }, { 0x25a96b75u, 1 },
	{ 0x8501103du, 1 }, { 0x8595b0a5u, 1 }, { 0x7605d4edu, 1 },
	// The harbour's walls (WALL_01-04, 1,357 triangles), the tunnels (864),
	// the underpasses, the round building and the cubes, the canopies, the
	// stadium, the grid and the skins the walls share.
	{ 0x54a751b5u, 1 }, { 0xe2ea5c8du, 1 }, { 0x439a2c3du, 1 }, { 0xa2103ef5u, 1 },
	{ 0x0dd94d6du, 1 }, { 0xca085a9du, 1 }, { 0x2d4e4a2du, 1 },
	{ 0x96953655u, 1 }, { 0xe89acae5u, 1 }, { 0x4c54defdu, 1 }, { 0x7327ef2du, 1 },
	{ 0xd4ffadd5u, 1 }, { 0x698b76adu, 1 }, { 0x5afaf645u, 1 }, { 0xfe5619a8u, 1 },
	// The rocks (646) and the river's rocks (350).
	{ 0x373080ddu, 2 }, { 0x9eeae975u, 2 },
	// The ground: the grass and sand skins and the sandbanks.
	{ 0xb5c875d5u, 3 }, { 0xbc5c982du, 3 }, { 0xee7c4d65u, 3 }, { 0x17853985u, 3 },
	{ 0xd0d511ddu, 3 }, { 0xe01d34edu, 3 }, { 0x174a2f9du, 3 },
	// Steel: the cranes, the pipes and the aqueduct, the train and its
	// lights, the lighthouse's ironwork, the mooring posts.
	{ 0x6f6b9abdu, 4 }, { 0xb2d818edu, 4 }, { 0x29e19b2du, 4 }, { 0x44467ffdu, 4 },
	{ 0x358dc2dau, 4 }, { 0x4452751du, 4 }, { 0x94eec84du, 4 }, { 0x90a6c9b5u, 4 },
	{ 0xf87278c5u, 4 }, { 0x44289395u, 4 }, { 0x95ecd185u, 4 }, { 0xcf16de28u, 4 },
	{ 0x38c1c33du, 4 },
	// Timber: the jetties, the crates and the cargo ship's deck.
	{ 0xc9008d9du, 5 }, { 0x132abfc5u, 5 }, { 0x9a3d971du, 5 }, { 0x2a25d6c5u, 5 },
	{ 0xde44b265u, 5 }, { 0x104760d5u, 5 },
};
static const content_emitter_t porto_emitters[] = {
	// The harbour's sphere lamps (SPHERELIGHT_01-03, 120 triangles).
	{ 0xb80eaf8du, 2.0f },
};
static const content_pack_t porto_pack = {
	.materials = porto_materials, .materials_len = len(porto_materials),
	.bindings = porto_bindings, .bindings_len = len(porto_bindings),
	.emitters = porto_emitters, .emitters_len = len(porto_emitters),
	// Sea air at dusk: haze, a little salt mist, scattered cumulus on a
	// westerly off the Atlantic.
	.haze = 8.0f,
	.dust = 20.0f, .dust_height_km = 0.3f,
	.cloud_kind = 2, .cloud_cover = 0.35f, .wind_mps = 7.0f, .wind_deg = 80.0f,
	.heat_shimmer = 0.0f,
	.launch_chance = 0.0f, .launch_km = 35.0f, .launch_scale = 1.0f, .contrails = 2,
	// Its tunnels are lit only by their painting.
	.tunnel_light_irradiance = 0.270f,
	// Flat ground round the harbour, the circuit's own skins on it.
	.terrain_mesa_m = 40.0f, .terrain_seed = 0x3001u,
	.terrain_kind = 2, .terrain_texture = 0xb5c875d5u,
	.moods = 0xf, .default_mood = 2,   // EVENING, as its 1995 sky's warm horizon
	// No valley floor: its verges (walls.bin) stand four metres over the
	// road, and a floor drawn from them crossed the road and shadowed it
	// black (MEASURED at noon, GO+12: the shadow view, then the terrain
	// painted magenta over the road, then clear with the floor off).
	.valley_floor = false,
	.surface_hue = true,
	.piers = true,
	.grade = { 1.03f, 1.00f, 0.96f, 1.04f,  0.97f, 1.00f, 1.03f, 1.03f },
	.grade_night = { 0.98f, 0.99f, 1.05f, 1.05f,  0.94f, 0.97f, 1.07f, 1.00f },
	.road_dust = 0.2f,
	.road_dust_colour = { 150, 140, 125 },
	.wetness = 0.25f,
	// The painted port beyond: low houses, windows lit at night.
	.city = 0.3f, .city_height_m = 60.0f, .city_windows = 2.0f,
	// The gulls on the marina straight, beside the yachts.
	.bird_sections = { 79 }, .birds = 14,
	.dark_runs = porto_dark_runs, .dark_runs_len = len(porto_dark_runs), .tunnel_light_tint = 0.8f, .hall_light_irradiance = 0.150f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 2, .edges = false, .chase = false, .colour = { { 128, 112, 84 }, { 40, 100, 128 }, { 128, 112, 84 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.7f,
};

// WIP3OUT: SAMPA RUN (archive 02): Sao Paulo at night - a city of concrete modules, overboards and lamps; its 1995 sky a dark skyline under a grey-blue gradient
// Bound by object-name rule from a bake-debug race's texture table (1 Nov).
static const content_material_t sampa_materials[] = {
	{ "asphalt_track", CONTENT_KIND_ROAD, 14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "blue_metal_plate", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "factory_brick", CONTENT_KIND_SURFACE, 3.0f, 2.0f },
	{ "rusty_metal_02", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
};
static const content_binding_t sampa_bindings[] = {
	// The road tiles, keyed on FACE_TRACK_BASE, and the bank tiles beside them.
	{ 0xe1db122du, 0 }, { 0xfd7745ddu, 0 }, { 0xca373ccdu, 0 }, { 0x67347205u, 0 },
	{ 0x0e3e020du, 0 },
	{ 0x5f37699du, 1 }, { 0xaa51781du, 1 }, { 0x5a7d73ddu, 1 }, { 0xee026f35u, 1 },
	{ 0xc4d981edu, 1 }, { 0x923cb875u, 1 }, { 0xf08e674du, 1 }, { 0xbb92253du, 1 },
	{ 0xdcb759e5u, 1 }, { 0xda5fea2du, 1 }, { 0x40f72eadu, 1 }, { 0xd5c3cbfdu, 1 },
	{ 0xa5ee619du, 1 },
	// concrete_wall_008
	{ 0xc809f3adu, 1 }, { 0xce455312u, 1 }, { 0x7a6b543du, 1 }, { 0xce527c8du, 1 },
	{ 0x7e04eecdu, 1 }, { 0xad44f5cdu, 1 }, { 0x0590c5f5u, 1 }, { 0x51f997fau, 1 },
	{ 0x24cfe0f0u, 1 }, { 0xeace19f5u, 1 }, { 0x6aa43b0du, 1 }, { 0x184e970du, 1 },
	{ 0xd657ea2du, 1 }, { 0x35cd25d5u, 1 }, { 0x1f4f6a05u, 1 }, { 0x0c2a394du, 1 },
	{ 0x8ca5390du, 1 }, { 0x7e921638u, 1 }, { 0x40db204du, 1 }, { 0xb5be2efdu, 1 },
	{ 0xa6ada938u, 1 }, { 0x7f0e834du, 1 }, { 0xed27178du, 1 }, { 0x2a9a5915u, 1 },
	{ 0x67aec955u, 1 }, { 0x8e48224du, 1 }, { 0x4d123bedu, 1 }, { 0x13a2590du, 1 },
	{ 0x64a442cdu, 1 }, { 0x4ce48f2du, 1 }, { 0x0a13ccedu, 1 }, { 0x3e1a401du, 1 },
	{ 0xfddd3cadu, 1 }, { 0x5a71c74du, 1 },
	// blue_metal_plate
	{ 0x9026a4c5u, 2 }, { 0xd6bf64f3u, 2 },
	// forest_ground_04
	{ 0x4688039au, 3 }, { 0x46b6a42du, 3 },
};
static const content_emitter_t sampa_emitters[] = {
	{ 0x6ebf5b0du, 2.0f },
	{ 0x2e52488du, 2.0f },
};
static const content_pack_t sampa_pack = {
	.materials = sampa_materials, .materials_len = len(sampa_materials),
	.bindings = sampa_bindings, .bindings_len = len(sampa_bindings),
	.emitters = sampa_emitters, .emitters_len = len(sampa_emitters),
	.haze = 14.0f, .dust = 60.0f, .dust_height_km = 0.5f,
	.cloud_kind = 2, .cloud_cover = 0.92f, .wind_mps = 5.0f, .wind_deg = 200.0f,
	// "Permanent industrial rain" (TRACK_ENHANCEMENTS.md 3.2, 15 Nov; the author's D1:
	// heavy): Korodera's fall, a little over its strength, under an overcast.
	.snowfall = 1.2f, .gust = 0.25f, .rain = true,
	.tunnel_light_irradiance = 1.350f,
	// Its twenty LAMP1 street lamps lit, with shafts down through the rain
	// (MANOR_TOP_PS1.md step 5, 16 Nov): heads 22-28 m up over the road's edge.
	// 0.06, not Altima's 0.3: in Sampa Run's heavy rain the drops took the
	// sodium light and washed the whole frame orange (with the shafts off too;
	// The author, 16 Nov: "dim them more"). The shafts dim with it (shaft_k).
	.lamp_object = "LAMP1", .lamp_irradiance = 0.06f, .lamp_colour = { 1.0f, 0.62f, 0.26f },
	.lamp_shaft = 3.0f,
	.terrain_mesa_m = 60.0f, .terrain_seed = 0x3002u, .terrain_kind = 2, .terrain_texture = 0u,
	.moods = 0xf, .default_mood = 3,
	.valley_floor = false, .surface_hue = true, .piers = true,
	.grade = { 1.00f, 1.00f, 1.02f, 1.04f,  0.95f, 0.98f, 1.06f, 1.02f },
	.grade_night = { 0.97f, 0.99f, 1.06f, 1.05f,  0.92f, 0.96f, 1.09f, 1.00f },
	.road_dust = 0.1f, .road_dust_colour = { 120, 120, 125 }, .wetness = 0.8f,
	.city = 0.6f, .city_height_m = 140.0f, .city_windows = 2.5f,
	.dark_runs = sampa_dark_runs, .dark_runs_len = len(sampa_dark_runs), .tunnel_light_tint = 0.8f, .hall_light_irradiance = 0.750f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 3, .edges = false, .chase = false, .colour = { { 40, 128, 60 }, { 128, 112, 20 }, { 40, 128, 60 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.7f,
	// Ultraviolet tunnels (TRACK_ENHANCEMENTS.md 3.2).
	.uv_light = 0.7f,
};

// WIP3OUT: HI-FUMII (archive 03): a factory valley at dusk - tunnels, tanks, gas cylinders, wire fences, a stand; its 1995 sky a dark ridge under a red-brown gradient
// Bound by object-name rule from a bake-debug race's texture table (1 Nov).
static const content_material_t hifumii_materials[] = {
	{ "asphalt_track", CONTENT_KIND_ROAD, 14.6f },
	{ "factory_brick", CONTENT_KIND_SURFACE, 3.0f, 2.0f },
	{ "rusty_metal_02", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "rock_face_03", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
};
static const content_binding_t hifumii_bindings[] = {
	// The road tiles, keyed on FACE_TRACK_BASE, and the bank tiles beside them.
	{ 0x7dfd8e9du, 0 }, { 0x465551f5u, 0 }, { 0x781aecfdu, 0 }, { 0xf286679du, 0 },
	{ 0x7e16ca55u, 0 },
	{ 0x5f37699du, 1 }, { 0x84a1defdu, 1 }, { 0xbc8fc805u, 1 }, { 0x3b2e61ddu, 1 },
	{ 0x128c99cdu, 1 }, { 0x1833eaf5u, 1 }, { 0x9a5d5c45u, 1 }, { 0xb86ac445u, 1 },
	{ 0x219edae5u, 1 },
	// factory_brick
	{ 0x40555455u, 1 }, { 0x354e9ce5u, 1 }, { 0x46b53f8du, 1 }, { 0x774c5535u, 1 },
	{ 0x4592eed5u, 1 }, { 0x7e9ec0e5u, 1 }, { 0x6c80fff2u, 1 }, { 0x6c35a4b5u, 1 },
	{ 0xd287ac10u, 1 }, { 0x44245d1du, 1 },
	// rusty_metal_02
	{ 0xf87278c5u, 2 }, { 0x235bbecdu, 2 }, { 0x7b89e385u, 2 }, { 0x08ca66bdu, 2 },
	{ 0x5215c495u, 2 }, { 0xcac22dbdu, 2 }, { 0x53ee20bdu, 2 }, { 0x0319a422u, 2 },
	{ 0x11e6785du, 2 }, { 0xa9b7b8ddu, 2 }, { 0xb5de4a3du, 2 }, { 0x797b5ffau, 2 },
	{ 0x800be4f5u, 2 }, { 0x33839378u, 2 }, { 0x3d8b1a5au, 2 }, { 0x44289395u, 2 },
	{ 0x81ece40du, 2 }, { 0xb4b775edu, 2 }, { 0x66b23ab5u, 2 }, { 0x1279162du, 2 },
	{ 0xfec187ddu, 2 }, { 0xce9eff50u, 2 }, { 0xedc7df2du, 2 }, { 0x2d4767d0u, 2 },
	{ 0xf909fab5u, 2 },
	// concrete_wall_008
	{ 0x1565ce95u, 3 }, { 0x188849ddu, 3 }, { 0x02027b15u, 3 }, { 0xab3a8085u, 3 },
	{ 0x9cf7795du, 3 }, { 0x1c45ec40u, 3 }, { 0x978d1f9du, 3 }, { 0x91423cadu, 3 },
	{ 0xbb912cadu, 3 }, { 0xe2fbcf6du, 3 }, { 0x9f7d22ddu, 3 }, { 0x56bbafcdu, 3 },
	{ 0x3290b3adu, 3 }, { 0x748053bdu, 3 },
	// forest_ground_04
	{ 0x6ba499bdu, 4 }, { 0x08de7530u, 4 }, { 0xa2c3aa0du, 4 },
};
static const content_emitter_t hifumii_emitters[] = {
	{ 0x94eec84du, 2.0f },
	{ 0x0b5170bdu, 2.0f },
};
static const content_pack_t hifumii_pack = {
	.materials = hifumii_materials, .materials_len = len(hifumii_materials),
	.bindings = hifumii_bindings, .bindings_len = len(hifumii_bindings),
	.emitters = hifumii_emitters, .emitters_len = len(hifumii_emitters),
	.haze = 20.0f, .dust = 120.0f, .dust_height_km = 0.6f,
	.cloud_kind = 2, .cloud_cover = 0.5f, .wind_mps = 4.0f, .wind_deg = 120.0f,
	.contrails = 0,
	.tunnel_light_irradiance = 0.396f,
	// Its fifteen TRI_LIGHT floodlight towers lit and aimed at the road, a
	// shaft each (MANOR_TOP_PS1.md step 5, 16 Nov): heads 24-32 m up, 18-33 m off.
	.lamp_object = "TRI_LIGHT", .lamp_irradiance = 0.3f, .lamp_colour = { 0.92f, 0.96f, 1.0f },
	.lamp_shaft = 3.5f, .lamp_aim_road = true, .lamp_aim_cone = 22.0f,
	.terrain_mesa_m = 220.0f, .terrain_seed = 0x3003u, .terrain_kind = 1, .terrain_texture = 0u,
	.terrain_rock_colour = { 70, 62, 55 }, .terrain_meadow_colour = { 90, 95, 55 },
	.moods = 0xf, .default_mood = 2,
	.valley_floor = false, .surface_hue = true, .piers = true,
	.grade = { 1.04f, 1.00f, 0.95f, 1.04f,  0.98f, 0.97f, 1.02f, 1.02f },
	.grade_night = { 0.99f, 0.98f, 1.03f, 1.05f,  0.94f, 0.97f, 1.07f, 1.00f },
	.road_dust = 0.3f, .road_dust_colour = { 140, 125, 110 }, .wetness = 0.15f,
	.dark_runs = hifumii_dark_runs, .dark_runs_len = len(hifumii_dark_runs), .tunnel_light_tint = 0.8f, .hall_light_irradiance = 0.220f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 2, .edges = false, .chase = false, .colour = { { 124, 126, 128 }, { 128, 20, 16 }, { 124, 126, 128 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.7f,
};

// WIP3OUT: P-MAR PROJECT (archive 04): a seaside development by day - concrete decks, balloons, grass skins; its 1995 sky green hills under a lavender gradient
// Bound by object-name rule from a bake-debug race's texture table (1 Nov).
static const content_material_t pmar_materials[] = {
	{ "asphalt_track", CONTENT_KIND_ROAD, 14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "blue_metal_plate", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "leafy_grass", CONTENT_KIND_SURFACE, 3.0f, 2.8f },
	{ "marble_cliff_04", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
};
static const content_binding_t pmar_bindings[] = {
	// The road tiles, keyed on FACE_TRACK_BASE, and the bank tiles beside them.
	{ 0x7dfd8e9du, 0 }, { 0x465551f5u, 0 }, { 0x7f75c665u, 0 }, { 0xac21c405u, 0 },
	{ 0x10e5799du, 1 }, { 0x5d6e0a4du, 1 }, { 0x43a974cdu, 1 }, { 0xfd1e3325u, 1 },
	{ 0x6eceed5du, 1 }, { 0x9281158du, 1 }, { 0xb6adbe85u, 1 }, { 0x4b160b45u, 1 },
	{ 0xc74c066du, 1 }, { 0x219edae5u, 1 },
	// concrete_wall_008
	{ 0xb15223a5u, 1 }, { 0xa3639b4du, 1 }, { 0x095d28e8u, 1 }, { 0xd843ff65u, 1 },
	{ 0x08ddcbc5u, 1 }, { 0x4581a0cdu, 1 }, { 0x4f91ae95u, 1 }, { 0x292d5435u, 1 },
	{ 0x2a9a4448u, 1 }, { 0x41e9786du, 1 }, { 0x986d23ddu, 1 }, { 0x22a8a675u, 1 },
	{ 0xdbe55acau, 1 }, { 0xfedab625u, 1 }, { 0xa440d4adu, 1 }, { 0x275f62c5u, 1 },
	{ 0x573d37d5u, 1 }, { 0x63425e65u, 1 }, { 0xbf49d4a5u, 1 }, { 0x1ae76e22u, 1 },
	{ 0xda58de5du, 1 }, { 0x593a6b15u, 1 }, { 0xfd0ecaf8u, 1 }, { 0x43cd51cau, 1 },
	{ 0x8be1fbc5u, 1 }, { 0x301184edu, 1 },
	// forest_ground_04
	{ 0x1066171du, 2 }, { 0xf95eb2a5u, 2 }, { 0x8d368070u, 2 }, { 0x45444b58u, 2 },
	{ 0x6871d135u, 2 }, { 0x5d8104bdu, 2 }, { 0xc3f370c5u, 2 }, { 0xb76c4315u, 2 },
	{ 0xb62c5b85u, 2 }, { 0x528b4745u, 2 }, { 0xd83eaf05u, 2 }, { 0x9a7fb88du, 2 },
	{ 0x211e16ddu, 2 }, { 0xed43d93du, 2 },
};
static const content_emitter_t pmar_emitters[] = {
	{ 0u, 0.0f },   // none traced yet
};
static const content_pack_t pmar_pack = {
	.materials = pmar_materials, .materials_len = len(pmar_materials),
	.bindings = pmar_bindings, .bindings_len = len(pmar_bindings),
	.emitters = pmar_emitters, .emitters_len = 0,
	.haze = 6.0f, .dust = 10.0f, .dust_height_km = 0.3f,
	.cloud_kind = 2, .cloud_cover = 0.35f, .wind_mps = 6.0f, .wind_deg = 240.0f,
	.contrails = 2,
	.tunnel_light_irradiance = 0.540f,
	.terrain_mesa_m = 120.0f, .terrain_seed = 0x3004u, .terrain_kind = 1, .terrain_texture = 0u,
	.terrain_meadow_colour = { 80, 120, 55 },
	.moods = 0xf, .default_mood = 1,
	.valley_floor = false, .surface_hue = true, .piers = true,
	.grade = { 1.00f, 1.01f, 1.00f, 1.03f,  0.98f, 1.00f, 1.02f, 1.04f },
	.grade_night = { 0.98f, 0.99f, 1.05f, 1.05f,  0.94f, 0.97f, 1.07f, 1.00f },
	.road_dust = 0.15f, .road_dust_colour = { 150, 145, 130 }, .wetness = 0.2f,
	// A skyline round the park (TRACK_ENHANCEMENTS.md 3.3; the press screenshots
	// show one right across the horizon), kept well back so the park is open.
	.city = 0.5f, .city_height_m = 130.0f, .city_windows = 2.0f, .city_keep_m = 500.0f,
	// BLOSSOM off the trees, on two stretches of the lap only (The author's D3).
	.snowfall = 0.3f, .gust = 0.3f, .spindrift = 0.3f, .fall_kind = 2,
	.fall_runs = pmar_fall_runs, .fall_runs_len = len(pmar_fall_runs),
	.dark_runs = pmar_dark_runs, .dark_runs_len = len(pmar_dark_runs), .tunnel_light_tint = 0.8f, .hall_light_irradiance = 0.300f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 3, .edges = false, .chase = true, .colour = { { 70, 120, 128 }, { 70, 120, 128 }, { 70, 120, 128 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.7f,
};

// WIP3OUT: STANZA INTER (archive 05): a grey city under an overcast - office blocks, a city hall, projects; its 1995 sky a dense skyline under a grey gradient
// Bound by object-name rule from a bake-debug race's texture table (1 Nov).
static const content_material_t stanza_materials[] = {
	{ "asphalt_track", CONTENT_KIND_ROAD, 14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "blue_metal_plate", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "marble_cliff_04", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "factory_brick", CONTENT_KIND_SURFACE, 3.0f, 2.0f },
};
static const content_binding_t stanza_bindings[] = {
	// The road tiles, keyed on FACE_TRACK_BASE, and the bank tiles beside them.
	{ 0x7dfd8e9du, 0 }, { 0x465551f5u, 0 }, { 0x092b6e5du, 0 }, { 0xa60fd6ddu, 0 },
	{ 0x2be50835u, 0 },
	{ 0xa6794455u, 1 }, { 0x1cdb7eddu, 1 }, { 0x25a96b75u, 1 }, { 0xa6ab53bdu, 1 },
	{ 0xba4caa4du, 1 }, { 0x89746365u, 1 }, { 0xb7aae8f5u, 1 }, { 0x219edae5u, 1 },
	// concrete_wall_008
	{ 0x712f0e48u, 1 }, { 0xcd37bf2du, 1 }, { 0x10a31352u, 1 }, { 0x40656f65u, 1 },
	{ 0x67d3e6e5u, 1 }, { 0x757ffcc5u, 1 }, { 0x6ebb5da5u, 1 },
	{ 0x8635a02du, 1 }, { 0x3a3ad54du, 1 }, { 0x7e3f03f5u, 1 }, { 0xe5eddaddu, 1 },
	{ 0x7de0624du, 1 }, { 0x5ba94515u, 1 }, { 0xb9aaee85u, 1 }, { 0x40ca19cdu, 1 },
	{ 0xc0fa82e5u, 1 }, { 0x092b0c05u, 1 }, { 0xd81a47ddu, 1 }, { 0xd69d91a5u, 1 },
	{ 0xa5c02a2du, 1 }, { 0xea740dbdu, 1 }, { 0xfb04708du, 1 }, 
	{ 0xc48f022du, 1 }, { 0xde79a455u, 1 }, { 0x3049ad05u, 1 }, { 0x4dec10adu, 1 },
	{ 0x1a99bf7du, 1 }, { 0xd1bae5fdu, 1 }, { 0x49e5697du, 1 }, { 0xaed1139du, 1 },
	{ 0x68dca3c5u, 1 }, { 0x7508172du, 1 }, { 0x044584f5u, 1 }, { 0x20f8ec4du, 1 },
	{ 0xfbfa5305u, 1 }, { 0x535e9975u, 1 }, { 0x026c87f5u, 1 }, { 0xb15223a5u, 1 },
	{ 0xf138a4f5u, 1 }, { 0x4e93b6ddu, 1 }, { 0xf8d15d75u, 1 }, { 0x1b09fde5u, 1 },
	{ 0x9e2f4d15u, 1 },
	// blue_metal_plate
	{ 0x01c78395u, 2 }, { 0xa00092b5u, 2 }, { 0xf4c77da5u, 2 },
	// marble_cliff_04
	{ 0xf37706adu, 4 }, { 0x25845945u, 4 },
};
static const content_emitter_t stanza_emitters[] = {
	// The quarter's WHITE lights (TRACK_ENHANCEMENTS.md 3.4, 15 Nov): they
	// pass the emitters' near-white mask and cast light. One strength (the
	// renderer has four, the skyline takes one).
	{ 0xc788a4cdu, 0.10f },   // the lit bars over the doors (OBJ69, sections 258-298)
	{ 0x6aaf547du, 0.10f },   // the white sign panels
	{ 0xb2baef45u, 0.10f },   // the round lamp glow
};
// The quarter's NEON (the designer's storyboard: "Adverts + Neon. Red light
// Area?"): coloured lettering, which the emitters' mask never passes, drawn
// again as its own light (content.h, glows). Read off the decoded scene
// archive; tied to objects by the bake debug's scenery lines.
static const content_emitter_t stanza_glows[] = {
	{ 0xa47f5185u, 2.0f },   // DONT WALK (red), on the DONTRUN signs at sections 2, 27 and 244
	{ 0x1f9b60c5u, 2.0f },   // RUN (green), the frame the disc's script swaps in
	{ 0xb2ff49e0u, 1.2f },   // the vertical neon signs (CUBE8-10, a dozen of them)
	{ 0x7904ec15u, 1.5f },   // the red STA sign letters
	{ 0x7d16945du, 1.5f },   // the red NZA sign letters
};
static const content_pack_t stanza_pack = {
	.materials = stanza_materials, .materials_len = len(stanza_materials),
	.bindings = stanza_bindings, .bindings_len = len(stanza_bindings),
	.emitters = stanza_emitters, .emitters_len = len(stanza_emitters),
	.glows = stanza_glows, .glows_len = len(stanza_glows),
	.haze = 12.0f, .dust = 40.0f, .dust_height_km = 0.5f,
	.cloud_kind = 2, .cloud_cover = 0.6f, .wind_mps = 8.0f, .wind_deg = 300.0f,
	.contrails = 1,
	.tunnel_light_irradiance = 3.078f,
	.terrain_mesa_m = 40.0f, .terrain_seed = 0x3005u, .terrain_kind = 2, .terrain_texture = 0u,
	.moods = 0xf, .default_mood = 2,   // DUSK (The author's D4, 15 Nov): the designer's notes are neon under overhead rail
	.valley_floor = false, .surface_hue = true, .piers = true,
	.grade = { 0.99f, 1.00f, 1.02f, 1.02f,  0.97f, 0.98f, 1.03f, 0.96f },
	.grade_night = { 0.98f, 0.99f, 1.05f, 1.05f,  0.94f, 0.97f, 1.07f, 1.00f },
	.road_dust = 0.1f, .road_dust_colour = { 125, 125, 130 }, .wetness = 0.25f,
	.city = 0.7f, .city_height_m = 180.0f, .city_windows = 2.0f,
	.dark_runs = stanza_dark_runs, .dark_runs_len = len(stanza_dark_runs), .tunnel_light_tint = 0.8f, .hall_light_irradiance = 1.710f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 1, .edges = false, .chase = false, .colour = { { 128, 84, 14 }, { 128, 84, 14 }, { 128, 84, 14 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.7f,
};

// WIP3OUT: MEGA MALL (archive 06): a shopping mall by day - a spiral drop, tanks, cylinders, grass skins; its 1995 sky a bright city under a pale cyan gradient
// Bound by object-name rule from a bake-debug race's texture table (1 Nov).
static const content_material_t megamall_materials[] = {
	{ "asphalt_track", CONTENT_KIND_ROAD, 14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "blue_metal_plate", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "marble_cliff_04", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "leafy_grass", CONTENT_KIND_SURFACE, 3.0f, 2.8f },
};
static const content_binding_t megamall_bindings[] = {
	// The road tiles, keyed on FACE_TRACK_BASE, and the bank tiles beside them.
	{ 0xe1db122du, 0 }, { 0xfd7745ddu, 0 }, { 0x5848a085u, 0 }, { 0x6d9da50du, 0 },
	{ 0xa2d70345u, 0 },
	{ 0x84ce992du, 1 }, { 0xe592643du, 1 }, { 0x338862edu, 1 }, { 0x7cb8e67du, 1 },
	{ 0xab7cf42du, 1 }, { 0xccc3fbf5u, 1 }, { 0x327eeba5u, 1 }, { 0x44d2b245u, 1 },
	{ 0xf91658a5u, 1 },
	// concrete_wall_008
	{ 0x56d54b8du, 1 }, { 0xf2b4e4edu, 1 }, { 0xbdd33935u, 1 }, { 0xb703860du, 1 },
	{ 0x6c559cb8u, 1 }, { 0x8401dff2u, 1 }, { 0xe89ffc35u, 1 }, { 0xf9b9854au, 1 },
	{ 0x2f389b75u, 1 }, { 0x3b83feb5u, 1 }, { 0xec695d95u, 1 }, { 0x88a139e5u, 1 },
	{ 0x914f3528u, 1 }, { 0xdeeb06c5u, 1 }, { 0xa180b24au, 1 }, { 0x90c2c63au, 1 },
	{ 0x0fd916d5u, 1 }, { 0xefff84f5u, 1 }, { 0xea7a8b82u, 1 }, { 0x873dffcdu, 1 },
	{ 0xbb01e268u, 1 }, { 0x8715eeddu, 1 }, { 0xfcfd6cf5u, 1 }, { 0xd36d9f3du, 1 },
	{ 0x92423b9du, 1 }, { 0xef5d2f35u, 1 }, { 0x55cca2c5u, 1 }, { 0x99feef5au, 1 },
	// blue_metal_plate
	{ 0x09a43345u, 2 }, { 0xf77a6f85u, 2 }, { 0x5d5478edu, 2 }, { 0x151bbf25u, 2 },
	{ 0x42da3e7du, 2 }, { 0x5397fa9du, 2 }, { 0x00c4c52du, 2 },
	// forest_ground_04
	{ 0x424e39c5u, 3 }, { 0x723ee08du, 3 }, { 0xf95bc65du, 3 }, { 0x33afb5fdu, 3 },
	{ 0x747701b5u, 3 }, { 0x4a499405u, 3 }, { 0xde6adae5u, 3 }, { 0xd58e0f8au, 3 },
	{ 0x0bb0cbfdu, 3 }, { 0x65d2294du, 3 }, { 0x8c14e175u, 3 }, { 0xfa4589edu, 3 },
	{ 0x3f4a2cedu, 3 }, { 0x9c736ca5u, 3 }, { 0xe75663f5u, 3 }, { 0xf64d2c15u, 3 },
};
static const content_emitter_t megamall_emitters[] = {
	{ 0u, 0.0f },   // none traced yet
};
static const content_pack_t megamall_pack = {
	.materials = megamall_materials, .materials_len = len(megamall_materials),
	.bindings = megamall_bindings, .bindings_len = len(megamall_bindings),
	.emitters = megamall_emitters, .emitters_len = 0,
	.haze = 5.0f, .dust = 10.0f, .dust_height_km = 0.3f,
	.cloud_kind = 2, .cloud_cover = 0.3f, .wind_mps = 5.0f, .wind_deg = 60.0f,
	.contrails = 2,
	.tunnel_light_irradiance = 12.240f, .hall_light_irradiance = 6.800f,
	// The mall's halls read as open air at the bake's 28.6 m - the roof is
	// higher - so they took the open road's exposure and no light, and drew
	// near black where stock lights them (4 Nov, the WIP3OUT reel's dry run:
	// p50 luma 0-2 against stock's 46-70). Enclosed from 100 m
	// (test/tunnelcheck.py --wo3 2), lit by hall lights, and exposed a stop
	// under the tunnel default, because the glass-roofed hall the wider
	// reach also takes in is sunlit: p50 within ~15 of stock's at 5-18 s.
	.enclosure_range_m = 100.0f, .tunnel_ev = 3.25f,
	// At night a hall follows the light ahead a stop over it, not six: lit by
	// its hall lights it read as one exposure for the whole mall and its
	// darker courts went black (p50 6 against 69 at GO+5).
	.night_tunnel_offset = 1.0f,
	.terrain_mesa_m = 40.0f, .terrain_seed = 0x3006u, .terrain_kind = 2, .terrain_texture = 0u,
	.moods = 0xf, .default_mood = 1,
	.valley_floor = false, .surface_hue = true, .piers = true,
	.grade = { 1.01f, 1.01f, 1.00f, 1.03f,  0.98f, 1.00f, 1.02f, 1.04f },
	.grade_night = { 0.98f, 0.99f, 1.05f, 1.05f,  0.94f, 0.97f, 1.07f, 1.00f },
	.road_dust = 0.1f, .road_dust_colour = { 135, 135, 135 }, .wetness = 0.15f,
	.city = 0.4f, .city_height_m = 100.0f, .city_windows = 2.0f,
	.dark_runs = megamall_dark_runs, .dark_runs_len = len(megamall_dark_runs), .tunnel_light_tint = 0.8f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 4, .edges = false, .chase = true, .colour = { { 128, 30, 110 }, { 30, 120, 128 }, { 128, 30, 110 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.2f,   // the halls are bright: at 0.7 the teal road clipped to mint
};

// WIP3OUT: MANOR TOP (archive 07): a city of towers at night - cylinders, spheres, a cat, banners; its 1995 sky a neon skyline under black
// Bound by object-name rule from a bake-debug race's texture table (1 Nov).
static const content_material_t manor_materials[] = {
	{ "asphalt_track", CONTENT_KIND_ROAD, 14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "blue_metal_plate", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "factory_brick", CONTENT_KIND_SURFACE, 3.0f, 2.0f },
	{ "rusty_metal_02", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
};
static const content_binding_t manor_bindings[] = {
	// The road tiles, keyed on FACE_TRACK_BASE, and the bank tiles beside them.
	{ 0xe1db122du, 0 }, { 0xfd7745ddu, 0 }, { 0x158398ddu, 0 }, { 0x082ee6ddu, 0 },
	{ 0xbb92253du, 0 },
	{ 0xa9e9929du, 1 }, { 0xd759270du, 1 }, { 0xa420e5edu, 1 }, { 0xdc195a45u, 1 },
	{ 0xdf022505u, 1 }, { 0xbaf031a5u, 1 }, { 0x881d3bc5u, 1 }, { 0x128c99cdu, 1 },
	{ 0x1ceb866du, 1 },
	// concrete_wall_008
	{ 0xfdb1bc48u, 1 }, { 0x0ce69425u, 1 }, { 0x424e39c5u, 1 }, { 0x9796aacdu, 1 },
	{ 0x20b2f145u, 1 }, { 0xc70b6ce5u, 1 }, { 0xd35b1cb5u, 1 }, { 0xf3f02985u, 1 },
	{ 0x6594d60du, 1 }, { 0x31541095u, 1 }, { 0x62f764ddu, 1 }, { 0xe884b2bdu, 1 },
	{ 0x91fd2dddu, 1 }, { 0xd90e7c35u, 1 }, { 0x6b24e0cau, 1 }, { 0xb4a8628du, 1 },
	{ 0x884d76adu, 1 }, { 0x56d0b3edu, 1 }, { 0x09d073fdu, 1 }, { 0x91459d35u, 1 },
	{ 0xba6eb28du, 1 }, { 0x2a86de05u, 1 }, { 0x97c5d18du, 1 }, { 0x62b2df7du, 1 },
	{ 0x87712b75u, 1 }, { 0x36d8e89du, 1 }, { 0xc6add345u, 1 }, { 0x8fcbf755u, 1 },
	{ 0x8e6fb6d5u, 1 }, { 0x5c64ba95u, 1 }, { 0xcac6890du, 1 }, { 0xc43ff61du, 1 },
	{ 0xb83ea6cau, 1 }, { 0xcad41c4au, 1 },
	// blue_metal_plate
	{ 0xef5d2f35u, 2 }, { 0x4ed8d0fdu, 2 }, { 0x2c011d1du, 2 }, { 0x1ce16945u, 2 },
	{ 0xe7155b55u, 2 }, { 0x228f3355u, 2 }, 
	{ 0x1eb29e7du, 2 }, { 0x0aad78bdu, 2 },
	{ 0xe8069625u, 2 }, { 0xa05b018du, 2 }, { 0x1b8fa05du, 2 }, 
	// forest_ground_04
	{ 0x343e9f32u, 3 },
};
static const content_emitter_t manor_emitters[] = {
	// (0x3071c74a, which the name rule listed at 1.0, is on no object of this
	// circuit; dropping it frees one of the renderer's FOUR emitter strengths
	// - LAMPS_MAX, one slot a distinct strength, the skyline's lit windows
	// taking one of their own. With five, the skyline went dark.)
	{ 0x0b5170bdu, 2.0f },
	// NEON THAT LIGHTS THINGS (TRACK_ENHANCEMENTS.md 3.1, 15 Nov). Read off the
	// decoded scene archive (test/textures.py) and tied to objects by
	// WIPEOUT_BAKE_DEBUG's scenery lines. The "MANORTOP" letters stand along
	// sections 66-78: six crisp outline tiles and seven blurred glow tiles.
	// Two strengths only: 0.05 for the letters (at 0.35 and at 0.18 they
	// still lit the road under them near white through the irradiance volume), 0.12 for the
	// panels, windows and signs. At 3 and 1.5 the letters whited out the
	// whole frame at night's exposure and the blue panels flooded their
	// district cyan (captured).
	{ 0x6cd81cddu, 0.05f }, { 0x6c9bada0u, 0.05f }, { 0xf26e5bddu, 0.05f }, { 0xea5bcf30u, 0.05f },
	{ 0xa7407cb0u, 0.05f }, { 0x66e901e0u, 0.05f },
	{ 0xe5a03085u, 0.05f }, { 0x7f11c82du, 0.05f }, { 0x9e6f58bdu, 0.05f }, { 0x79465b0du, 0.05f },
	{ 0x34754845u, 0.05f }, { 0xdc71958du, 0.05f }, { 0xd4067bb5u, 0.05f },
	// The red, green and cyan strip lights on the towers round sections
	// 128-144, and the blue lamp panels (these five were bound as steel).
	{ 0x1651393du, 0.12f }, { 0x7f86858du, 0.12f }, { 0x847864e5u, 0.12f }, { 0xe6171255u, 0.12f },
	// Lit windows, the stained-glass window, the EX-RATED sign.
	{ 0x9ef286ddu, 0.12f }, { 0x38ab9ee5u, 0.12f }, { 0xd2f80155u, 0.12f },
};
// SIGN GLOW (MANOR_TOP_PS1.md F and G, 16 Nov): the yellow lit windows and
// the stained glass, which the emitters' near-white mask passes too little
// of, and the peach banners along sections 281-329 as lit panels.
static const content_emitter_t manor_glows[] = {
	{ 0x9ef286ddu, 0.8f }, { 0x38ab9ee5u, 0.8f },
	{ 0x720b97a5u, 0.35f }, { 0x4552d875u, 0.35f },
};
static const content_pack_t manor_pack = {
	.materials = manor_materials, .materials_len = len(manor_materials),
	.bindings = manor_bindings, .bindings_len = len(manor_bindings),
	.emitters = manor_emitters, .emitters_len = len(manor_emitters),
	.haze = 10.0f, .dust = 40.0f, .dust_height_km = 0.5f,
	.cloud_kind = 2, .cloud_cover = 0.9f, .wind_mps = 5.0f, .wind_deg = 150.0f,
	// Rain on a black sky (TRACK_ENHANCEMENTS.md 3.1, 15 Nov; the author's D1: steady).
	.snowfall = 0.7f, .gust = 0.2f, .rain = true,
	// The board by section 34 carries a painted screenshot of a race: under
	// the billboard cam it shows this one ("I can see myself on that screen").
	.screen_texture = 0x5c64ba95u,
	.screen_texture2 = 0xcac6890du, .screen_tint = { 70, 255, 120 },
	// "A big cat and some fireworks just after turn five": the cat (CAT in the
	// scene) stands by section 106.
	.fireworks_section = 112, .fireworks_shells = 10, .fireworks_palettes = 0x06,
	.contrails = 0,
	.tunnel_light_irradiance = 0.450f,
	.terrain_mesa_m = 40.0f, .terrain_seed = 0x3007u, .terrain_kind = 2, .terrain_texture = 0u,
	.moods = 0xf, .default_mood = 3,
	.valley_floor = false, .surface_hue = true, .piers = true,
	.grade = { 1.00f, 1.00f, 1.03f, 1.04f,  0.95f, 0.98f, 1.06f, 1.02f },
	// The PlayStation's night here is a dark MAROON sky (MANOR_TOP_PS1.md D2):
	// warm in the gain, a wine shadow tint.
	.grade_night = { 1.05f, 0.96f, 0.98f, 1.05f,  1.10f, 0.92f, 0.96f, 1.02f },
	.road_dust = 0.1f, .road_dust_colour = { 120, 120, 125 }, .wetness = 0.65f,
	.city = 0.7f, .city_height_m = 220.0f, .city_windows = 3.0f,
	.dark_runs = manor_dark_runs, .dark_runs_len = len(manor_dark_runs), .tunnel_light_tint = 0.8f, .hall_light_irradiance = 0.250f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 2, .edges = false, .chase = false, .colour = { { 70, 128, 90 }, { 70, 128, 90 }, { 70, 128, 90 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.7f,
	// The searchlights the PlayStation draws as pale cones falling from above
	// (MANOR_TOP_PS1.md C; the author's D3, soft shafts in the rain): ten CONE
	// wedges 44-71 m tall.
	.beam_object = "CONE", .beam_irradiance = 0.6f, .beam_spread = 7.0f,
	.beam_colour = { 0.85f, 0.92f, 1.0f },
	// Eleven ADD_TRANS cards over the covered bend (sections 45-64): a white
	// to black gradient the PlayStation adds to the scene, the lights there.
	.additive_object = "ADD_TRANS", .additive_glow = 1.0f,
	// The cat (by section 106) and the bear (by 275), lit from below as the
	// PlayStation shows the cat.
	.floodlit = { "CATL07", "BEAVERL07" }, .floodlit_irradiance = 0.3f,
	.glows = manor_glows, .glows_len = len(manor_glows),
	// The green bend, the teal dome: coloured light painted into the 1995
	// vertex colours, given back as light at night (MANOR_TOP_PS1.md E, I).
	.baked_light = 2.0f,
};

// WIP3OUT: TERMINAL (archive 08): an airport at dusk - merged blocks, a sub-board, grids; its 1995 sky a lit terminal skyline under a violet-blue gradient
// Bound by object-name rule from a bake-debug race's texture table (1 Nov).
static const content_material_t terminal_materials[] = {
	{ "asphalt_track", CONTENT_KIND_ROAD, 14.6f },
	{ "concrete_wall_008", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "blue_metal_plate", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "forest_ground_04", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
	{ "marble_cliff_04", CONTENT_KIND_SURFACE, 4.0f, 2.0f },
	{ "rusty_metal_02", CONTENT_KIND_SURFACE, 2.5f, 2.0f },
};
static const content_binding_t terminal_bindings[] = {
	// The road tiles, keyed on FACE_TRACK_BASE, and the bank tiles beside them.
	{ 0x7dfd8e9du, 0 }, { 0x465551f5u, 0 }, { 0x2bc47b75u, 0 }, { 0x969288c5u, 0 },
	{ 0x8d08425du, 1 }, { 0xa6794455u, 1 }, { 0x10e5799du, 1 }, { 0x84a1defdu, 1 },
	{ 0xba4caa4du, 1 }, { 0x89746365u, 1 }, { 0x25a96b75u, 1 }, { 0xf86681f5u, 1 },
	{ 0xbc8fc805u, 1 }, { 0x219edae5u, 1 },
	// concrete_wall_008
	{ 0x4b0f3b15u, 1 }, { 0x7c648205u, 1 }, { 0x7a6b543du, 1 }, { 0x9026a4c5u, 1 },
	{ 0xc809f3adu, 1 }, { 0xd6bf64f3u, 1 }, { 0x37e37f95u, 1 }, { 0x3f4ba395u, 1 },
	{ 0x52122b6du, 1 }, { 0xe7ac8a0du, 1 }, { 0xb0c8eacdu, 1 }, { 0x02f8bc15u, 1 },
	{ 0x6cff3f4du, 1 }, { 0x55047592u, 1 }, { 0xf5c73e05u, 1 }, { 0x41aa86c2u, 1 },
	{ 0x9da7f0ddu, 1 }, { 0xd7d09145u, 1 }, { 0xe64a2345u, 1 }, { 0x0eef3f85u, 1 },
	{ 0x576278fdu, 1 }, { 0xb05c8205u, 1 },
	// blue_metal_plate
	{ 0xf9edbc9du, 2 }, { 0xdcd86b75u, 2 }, { 0x54b3a355u, 2 }, { 0xee9c8ab5u, 2 },
	{ 0x0838de05u, 2 }, { 0x3bf74d95u, 2 }, { 0x3d760f15u, 2 }, { 0xbcaff465u, 2 },
	{ 0x3828f865u, 2 }, { 0xb47db005u, 2 }, { 0xee087848u, 2 }, { 0x411b32ddu, 2 },
	{ 0x5347815du, 2 }, { 0x6d208f9du, 2 }, { 0x4939708du, 2 }, { 0xb78549ddu, 2 },
	{ 0xf1b8ce7du, 2 }, { 0x96cc9c15u, 2 },
	// forest_ground_04
	{ 0x9122691fu, 3 }, { 0x69794a65u, 3 }, { 0x8eb5fc55u, 3 }, { 0x6a474bf5u, 3 },
	{ 0xad46de05u, 3 }, { 0xf11e4695u, 3 }, { 0x0e35a205u, 3 }, { 0xc34d7d9du, 3 },
	{ 0xf1a311b5u, 3 }, { 0x34042fe0u, 3 },
};
static const content_emitter_t terminal_emitters[] = {
	{ 0u, 0.0f },   // none traced yet
};
static const content_pack_t terminal_pack = {
	.materials = terminal_materials, .materials_len = len(terminal_materials),
	.bindings = terminal_bindings, .bindings_len = len(terminal_bindings),
	.emitters = terminal_emitters, .emitters_len = 0,
	.haze = 8.0f, .dust = 25.0f, .dust_height_km = 0.4f,
	.cloud_kind = 1, .cloud_cover = 0.4f, .wind_mps = 7.0f, .wind_deg = 20.0f,
	.contrails = 3,
	// Its tunnels are lit (the tunnel lights reach the walls) but their
	// albedo is dark: stock's brightness was the PlayStation's doubled vertex
	// colour on a dark teal texture, which the lit path demotes to occlusion.
	// So eight times Karbonis' tunnel light, which put the tunnels at stock's
	// level (p50 30-34 against 17-41); the covered stretch at sections 63-75
	// reads as open air below 100 m and is a hall, at half its lights (4 Nov).
	.tunnel_light_irradiance = 14.4f, .hall_light_irradiance = 0.5f,
	.enclosure_range_m = 100.0f,
	.terrain_mesa_m = 30.0f, .terrain_seed = 0x3008u, .terrain_kind = 2, .terrain_texture = 0u,
	.moods = 0xf, .default_mood = 3,
	.valley_floor = false, .surface_hue = true, .piers = true,
	.grade = { 1.00f, 1.00f, 1.03f, 1.04f,  0.95f, 0.98f, 1.06f, 1.02f },
	.grade_night = { 0.98f, 0.98f, 1.06f, 1.05f,  0.92f, 0.96f, 1.09f, 1.00f },
	.road_dust = 0.1f, .road_dust_colour = { 125, 125, 130 }, .wetness = 0.3f,
	.city = 0.5f, .city_height_m = 90.0f, .city_windows = 2.5f,
	.dark_runs = terminal_dark_runs, .dark_runs_len = len(terminal_dark_runs), .tunnel_light_tint = 0.8f,
	// The road studs (the author, 9 Nov).
	.stud = { .shape = 4, .edges = false, .chase = false, .colour = { { 128, 62, 10 }, { 128, 62, 10 }, { 128, 62, 10 } } },
	// Its own road tile over the asphalt (the author, 9 Nov).
	.road_tile_keep = 0.7f,
};


// WIP3OUT (1 Nov 2026): the packs for WipEout 3's circuits in its race order
// (race.c, wo3_tracks - which is not the archives' numbering); a circuit
// without one draws stock under every look. The seven after Porto Kora were
// bound by object-name rule from each circuit's texture table and have not
// been looked at in play.
static const content_pack_t *const wo3_packs[WO3_TRACKS] = {
	&porto_pack,     // Porto Kora (archive 01)
	&megamall_pack,  // Mega Mall (06)
	&sampa_pack,     // Sampa Run (02)
	&hifumii_pack,   // Hi-Fumii (03)
	&stanza_pack,    // Stanza Inter (05)
	&terminal_pack,  // Terminal (08)
	&manor_pack,     // Manor Top (07)
	&pmar_pack,      // P-Mar Project (04)
	NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,   // the classics
};

// A PACK'S AIR AND GRADE, SWEPT (14 Nov, the Firestar overhaul): a harness run
// with WIPEOUT_PACK_SET="haze=18,dust=70,aer=1:0.42:0.28,grade=..." races a
// COPY of the circuit's pack with those fields replaced, so an options sheet
// needs no rebuild. Values of a list are separated by colons.
static const content_pack_t *content_pack_base_raw(int circuit);
static content_pack_t swept_pack;

static const content_pack_t *content_pack_base(int circuit) {
	const content_pack_t *base = content_pack_base_raw(circuit);
	const char *set = autopilot_is_active() ? getenv("WIPEOUT_PACK_SET") : NULL;
	if (!base || !set || !set[0]) {
		return base;
	}
	swept_pack = *base;
	content_pack_t *w = &swept_pack;
	char buf[512];
	strncpy(buf, set, sizeof(buf) - 1);
	buf[sizeof(buf) - 1] = 0;
	for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
		char *eq = strchr(tok, '=');
		if (!eq) {
			continue;
		}
		*eq = 0;
		float v[8] = { 0 };
		int n = 0;
		for (char *q = eq + 1; q && n < 8; n++) {
			v[n] = (float)atof(q);
			q = strchr(q, ':');
			if (q) { q++; }
		}
		if (!strcmp(tok, "haze")) { w->haze = v[0]; }
		else if (!strcmp(tok, "dust")) { w->dust = v[0]; }
		else if (!strcmp(tok, "dust_h")) { w->dust_height_km = v[0]; }
		else if (!strcmp(tok, "rayleigh")) { w->rayleigh = v[0]; }
		else if (!strcmp(tok, "aer")) { memcpy(w->aerosol_albedo, v, sizeof(float) * 3); }
		else if (!strcmp(tok, "aer_g")) { w->aerosol_g = v[0]; }
		else if (!strcmp(tok, "aer_gb")) { w->aerosol_g_blue = v[0]; }
		else if (!strcmp(tok, "ground")) { memcpy(w->ground_albedo, v, sizeof(float) * 3); }
		else if (!strcmp(tok, "grade")) { memcpy(w->grade, v, sizeof(float) * 8); }
		else if (!strcmp(tok, "grade_night")) { memcpy(w->grade_night, v, sizeof(float) * 8); }
		else if (!strcmp(tok, "glow")) { w->glow = v[0]; }
		else if (!strcmp(tok, "cloud")) { w->cloud_kind = (int)v[0]; }
		else if (!strcmp(tok, "cover")) { w->cloud_cover = v[0]; }
		else if (!strcmp(tok, "exp")) { w->exposure_bias = v[0]; }
		else if (!strcmp(tok, "exp_night")) { w->exposure_bias_night = v[0]; }
		else if (!strcmp(tok, "airglow")) { w->night_airglow = v[0]; }
		else { printf("content: WIPEOUT_PACK_SET does not know '%s'\n", tok); }
	}
	return w;
}

static const content_pack_t *content_pack_base_raw(int circuit) {
	// 2097 TRACK: a 2097 circuit races in another circuit's slot, and brings
	// its own pack, or none.
	if (race_is_xl()) {
		return xl_packs[race_is_xl() - 1];
	}
	if (race_is_wo3()) {
		return wo3_packs[race_is_wo3() - 1];
	}
	return circuit == CIRCUT_ARRIDOS_IV ? &arridos_pack
	     : circuit == CIRCUT_ALTIMA_VII ? &altima_pack
	     : circuit == CIRCUT_KORODERA ? &korodera_pack
	     : circuit == CIRCUT_TERRAMAX ? &terramax_pack
	     : circuit == CIRCUT_KARBONIS_V ? &karbonis_pack
	     : circuit == CIRCUT_SILVERSTREAM ? &silverstream_pack
	     : circuit == CIRCUT_FIRESTAR ? &firestar_pack : NULL;
}

// THE SHIPS' SURFACES (ARRIDOS_POLISH 7), every circuit alike - the hulls are
// the same everywhere, so this is not part of a pack. Keyed by the 1995
// textures' own hashes, decoded from common/allsh.cmp with test/textures.py:
// the plain livery panels, logos and numbers are PAINT (a clear coat over the
// texel), the 64x64 machinery tiles and the exhaust rings are MACHINERY (metal
// where they are grey), the one window tile is the CANOPY. The flame tile
// (#9, 0x7e941465) is left as it is.
typedef struct {
	uint32_t hash;
	uint8_t hull;
} content_hull_t;

static const content_hull_t ship_hulls[] = {
	// Paint.
	{0xcf045f65, 1}, {0xaa761da5, 1}, {0x9f496e75, 1}, {0x86c48335, 1}, {0x38c122cd, 1},
	{0x2c055315, 1}, {0xf145e435, 1}, {0x1ff3e335, 1}, {0x25f02735, 1}, {0x666ba29d, 1},
	{0xce0adb3d, 1}, {0x672e4e95, 1}, {0x3d56fc55, 1}, {0x0fe325ed, 1}, {0x03ec2065, 1},
	{0x51346215, 1}, {0x9b456d35, 1}, {0xdf94fafd, 1}, {0x93633465, 1}, {0xc7f57555, 1},
	{0x28dbc355, 1}, {0x4e970d7d, 1}, {0x9bc71595, 1}, {0x8e343305, 1}, {0x1041867d, 1},
	{0x7e34f9ed, 1}, {0xd84970d5, 1}, {0xd57b8925, 1}, {0x988c5d2d, 1}, {0xf4387cd5, 1},
	{0x8b4217d5, 1}, {0x091eb2bd, 1}, {0x3fe0f22d, 1}, {0x0d8bef75, 1}, {0x487812ed, 1},
	{0xc3679a25, 1}, {0xc3dadd35, 1}, {0xccf98225, 1}, {0xac15a59d, 1},
	// Machinery and the exhaust rings.
	{0xcfd88835, 2}, {0x60d0d58d, 2}, {0xe08b5405, 2}, {0xb97b2445, 2}, {0xdb5d877d, 2},
	{0xb8665a3d, 2}, {0x8e85e705, 2}, {0x1976f665, 2},
	// The canopy.
	{0x954f5640, 3},

	// 2097 TRACK (25 Oct): WipEout 2097's hulls (common/terry.cmp, decoded
	// with test/textures.py), loaded only for a 2097 race (ships.c). Unkeyed,
	// their whole surface took the clear coat as paint and a sunlit top read
	// pale silver. The canopies are glass; the grey detail tiles - engines,
	// vents, the undersides - machinery (metal where grey, paint where the
	// livery runs into them); everything else is the teams' livery: paint.
	// Canopies.
	{0x195d1f3d, 3}, {0x60356cbd, 3}, {0x901fea5d, 3}, {0x26eecff5, 3},
	// Machinery.
	{0xca25f8c5, 2}, {0x1973ad1d, 2}, {0x807f9d85, 2}, {0xa8224e9d, 2}, {0x5cc44a6d, 2},
	{0x94451a25, 2}, {0x2ed9127d, 2}, {0x0dffd0cd, 2}, {0x03eacd9d, 2}, {0xc600bcdd, 2},
	{0xb5f55335, 2}, {0xc76ccecd, 2}, {0x563d4495, 2}, {0x3e62180d, 2}, {0xe0cfc24d, 2},
	{0x2a11d615, 2}, {0xc89cb1a5, 2},
	// Paint.
	{0x2c7ec635, 1}, {0x1c77c4b5, 1}, {0x6d4d659d, 1}, {0x93ea2cbd, 1}, {0x38fe3bdd, 1},
	{0x380618b5, 1}, {0x4e6fc90d, 1}, {0xaab781c5, 1}, {0x83861745, 1}, {0x43b63965, 1},
	{0x6287cbdd, 1}, {0x55bccdc5, 1}, {0x0f01fb5d, 1}, {0x01826ce5, 1}, {0xcfcfccbd, 1},
	{0x7aed84e5, 1}, {0xebd12bcd, 1}, {0x9c3f6475, 1}, {0x56674e95, 1}, {0x0273f885, 1},
	{0x0ed29a7d, 1}, {0xade90975, 1}, {0x2dff92cd, 1}, {0x0a49cd6d, 1}, {0x7262d115, 1},
	{0x5566ab8d, 1}, {0x7f832a3d, 1}, {0x1fc87615, 1}, {0xe8bdf60d, 1}, {0x88ec7a65, 1},
	{0xc278b66d, 1}, {0x841c4e0d, 1}, {0x3fa6bc0d, 1}, {0xe0dbf1bd, 1}, {0x910725e5, 1},
};

void content_apply(int circuit) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	render_materials_clear();
	// Before the early return, so the air is right whenever the atmosphere is
	// drawn - REMASTER switched on mid-race included. Clean air without a pack.
	render_set_haze(pack ? pack->haze : 1.0f);
	render_set_dust(pack ? pack->dust : 0.0f, pack && pack->dust_height_km > 0.0f ? pack->dust_height_km : 0.2f);
	render_set_clouds(pack ? pack->cloud_kind : 0, pack ? pack->cloud_cover : 0.0f, pack ? pack->wind_mps : 0.0f, pack ? pack->wind_deg : 0.0f);
	render_set_heat_shimmer(pack ? pack->heat_shimmer : 0.0f);
	render_set_mist(pack ? pack->mist : 0.0f, pack && pack->mist_depth_m > 0.0f ? pack->mist_depth_m : 12.0f,
		pack ? pack->mist_level_m : 0.0f,
		pack ? pack->mist_band_m : 0.0f, pack && pack->mist_band_depth_m > 0.0f ? pack->mist_band_depth_m : 30.0f);
	render_set_frost(pack ? pack->frost : 0.0f, pack ? pack->frost_feather : 0.0f);
	render_set_water(pack ? pack->water_chop : 0.0f, pack ? pack->wind_deg : 0.0f);
	{
		const uint8_t *gc = pack ? pack->hull_grime_colour : NULL;
		float dust[3];
		bool own = gc && (gc[0] | gc[1] | gc[2]);
		for (int k = 0; k < 3; k++) {
			dust[k] = powf((own ? gc[k] : (k == 0 ? 150 : k == 1 ? 140 : 126)) / 255.0f, 2.2f);
		}
		render_set_hull_detail(1.0f, 1.0f, 1.0f, dust);
	}
	// FUN'S CARTOON LOOK (fun_looks, above): CARTOON RACE only - VECTRON has
	// none of it, and nor has any other rule set.
	// (WIPEOUT_FUN_LOOK=4, harness only: FUN's race with no look, for a sheet's
	// plain column.)
	const fun_look_t *look_now = fun_look_now();
	bool cartoon = look_now != NULL;
	fun_look_t fl = look_now ? *look_now : fun_looks[0];
	{
		static const float neutral[8] = {1, 1, 1, 1, 1, 1, 1, 1};
		const float *day = pack && pack->grade[3] > 0.0f ? pack->grade : NULL;
		const float *night = pack && pack->grade_night[3] > 0.0f ? pack->grade_night : NULL;
		float fd[8], fn[8];
		float first[4] = {fl.saturation, fl.contrast, fl.bands, fl.mix};
		autopilot_fun_cartoon(first);
		if (cartoon) {
			memcpy(fd, day ? day : neutral, sizeof(fd));
			memcpy(fn, night ? night : neutral, sizeof(fn));
			for (int m = 0; m < 2; m++) {
				float *gr = m ? fn : fd;
				gr[3] *= first[1];
				gr[7] *= first[0];
				for (int k = 4; k < 7; k++) {
					gr[k] *= fl.shadow[k - 4];
				}
			}
			day = fd;
			night = fn;
			float look[RENDER_CARTOON_COUNT] = {
				[RENDER_CARTOON_BANDS] = first[2], [RENDER_CARTOON_MIX] = first[3],
				[RENDER_CARTOON_INK] = fl.ink, [RENDER_CARTOON_INK_WIDTH] = fl.ink_width,
				[RENDER_CARTOON_PASTEL] = fl.pastel,
				[RENDER_CARTOON_NIGHT_GRADE] = fl.night_grade, [RENDER_CARTOON_NIGHT_FILL] = fl.night_fill,
				[RENDER_CARTOON_DAY_FILL] = fl.day_fill, [RENDER_CARTOON_MIP] = fl.mip, [RENDER_CARTOON_RIM] = fl.rim,
			};
			render_set_cartoon(look, RENDER_CARTOON_COUNT);
			if (autopilot_fun_number("WIPEOUT_FUN_ROAD", 1.0f) > 0.0f) {
				render_set_cartoon_road(content_fun_road_colour(0), content_fun_road_colour(1), content_fun_road_colour(2), 1.05f * 140.0f);
			}
			else {
				render_set_cartoon_road(NULL, NULL, NULL, 0.0f);
			}
			// FUN's clouds DRIFT: eight times the circuit's wind (never under
			// 40 m/s), so the cumulus and their shadows visibly cross the
			// road. The clouds' own wind only - rain, snow, smoke and trees
			// keep the pack's.
			if (fl.sky && pack && pack->cloud_kind) {
				render_set_clouds(pack->cloud_kind, pack->cloud_cover, fmaxf(pack->wind_mps * 8.0f, 40.0f), pack->wind_deg);
			}
			printf("fun: the CARTOON look is %s\n", fl.name);
		}
		else {
			render_set_cartoon(NULL, 0);
			render_set_cartoon_road(NULL, NULL, NULL, 0.0f);
		}
		render_set_grade(day, night);
	}
	road_dust_set(pack ? pack->road_dust : 0.0f, pack ? pack->road_dust_colour : NULL);
	render_set_wetness(pack ? pack->wetness : 0.0f);
	render_set_glow_scale((pack && pack->glow > 0.0f ? pack->glow : 1.0f) * (cartoon ? fl.glow : 1.0f));
	// An aurora rides the airglow's lane as a negative level.
	render_set_night_sky(pack && pack->no_stars ? 0.0f : 1.0f,
		pack ? (pack->night_aurora > 0.0f ? -pack->night_aurora : pack->night_airglow) * autopilot_airglow() : 0.0f,
		pack && pack->mars_moons ? 1 : 0, pack ? pack->night_sky_follow : 0.0f);
	render_set_spot_gain((pack && pack->spot_gain > 0.0f ? pack->spot_gain : 1.0f) * autopilot_spot_gain());
	render_set_exposure_range(pack ? pack->exposure_range : 0.0f, pack ? pack->exposure_range_night : 0.0f);
	render_set_planet(pack && pack->rayleigh > 0.0f ? pack->rayleigh : 1.0f,
		pack && pack->no_ozone ? 0.0f : (pack && pack->ozone > 0.0f ? pack->ozone : 1.0f),
		pack ? pack->aerosol_g_blue : 0.0f);
	render_set_spaceport(pack ? pack->launch_period_s : 0.0f, pack ? pack->launch_plume_s : 0.0f, pack ? pack->launch_spread_km : 0.0f);
	render_set_night_tunnel_offset(pack && pack->night_tunnel_offset > 0.0f ? pack->night_tunnel_offset : 6.0f);
	{
		float day = pack && pack->tunnel_ev != 0.0f ? pack->tunnel_ev : 2.5f;
		render_set_tunnel_ev(day, pack && pack->tunnel_ev_night != 0.0f ? pack->tunnel_ev_night : day);
	}
	render_set_gi_cell(pack && pack->gi_cell_m > 0.0f ? pack->gi_cell_m * 140.0f : 0.0f);
	render_set_surface_hue(pack && pack->surface_hue);
	render_set_baked_light(pack ? pack->baked_light : 0.0f, pack ? pack->baked_keep : 0.0f);
	render_set_indoor(pack && pack->indoor);
	render_set_exposure_bias((pack ? pack->exposure_bias : 0.0f) + (cartoon ? fl.ev_day : 0.0f), (pack ? pack->exposure_bias_night : 0.0f) + (cartoon ? fl.ev_night : 0.0f));
	render_set_aerosol(pack && pack->aerosol_albedo[0] > 0.0f ? pack->aerosol_albedo : NULL,
		pack && pack->ground_albedo[0] > 0.0f ? pack->ground_albedo : NULL, pack ? pack->aerosol_g : 0.0f);
	if (!pack || !render_photoreal()) {
		return;
	}
	for (int i = 0; i < pack->materials_len; i++) {
		int slot = render_materials_add(pack->materials[i].name,
			pack->materials[i].kind == CONTENT_KIND_ROAD,
			pack->materials[i].metres_per_repeat * 140.0f);
		if (slot >= 0 && pack->materials[i].macro > 0.0f) {
			render_set_material_macro(slot, pack->materials[i].macro);
		}
	}
	int bound = 0;
	int lamps = 0;
	int n = render_textures_len();
	for (int t = 0; t < n; t++) {
		uint32_t h = image_texture_hash(t);
		// Zero is "never hashed" - a texture registered by a path that does
		// not go through image.c - and must not match anything.
		if (h == 0) {
			continue;
		}
		for (int b = 0; b < pack->bindings_len; b++) {
			if (pack->bindings[b].hash == h) {
				render_set_texture_material(t, pack->bindings[b].material + 1);
				bound++;
			}
		}
		for (int e = 0; e < pack->emitters_len; e++) {
			if (pack->emitters[e].hash == h) {
				float strength = pack->emitters[e].strength;
				if (pack->globe_texture && h == pack->globe_texture) {
					strength *= autopilot_globe_scale();
				}
				render_set_texture_emission(t, strength, false);
				lamps++;
			}
		}
	}
	// The corridor's quiet copy of a lamp tile (track_load): it emits by day
	// as the tile always has, and is dark while the street lamps are lit.
	if (pack->quiet_emitter && g.track.quiet_texture >= 0) {
		for (int e = 0; e < pack->emitters_len; e++) {
			if (pack->emitters[e].hash == pack->quiet_emitter) {
				render_set_texture_emission(texture_from_list(g.track.textures, g.track.quiet_texture), pack->emitters[e].strength, true);
				lamps++;
			}
		}
	}
	render_set_road_tile_keep(pack->road_tile_keep);
	render_set_lamp_surfaces(pack->lamp_wall_material, pack->lamp_floor_material, pack->lamp_wall_painted);
	int hulls = 0;
	for (int t = 0; t < n; t++) {
		uint32_t h = image_texture_hash(t);
		for (int k = 0; h != 0 && k < (int)len(ship_hulls); k++) {
			if (ship_hulls[k].hash == h) {
				render_set_texture_hull(t, ship_hulls[k].hull);
				hulls++;
			}
		}
		if (h != 0 && h == pack->water_texture) {
			render_set_texture_hull(t, 4);
		}
		// THE CROWD (CINEMATIC, 18 Oct): the stands' painting of heads, the
		// same 1995 texture on every circuit.
		if (h == 0x9aa6b405u) {
			render_set_texture_hull(t, 6);
		}
		for (int k = 0; h != 0 && autopilot_finishes() && k < pack->finishes_len; k++) {
			if (pack->finishes[k].hash == h) {
				render_set_texture_hull(t, pack->finishes[k].material);
			}
		}
	}
	render_materials_commit();
	printf("content: %d materials, %d of %d textures bound, %d lamps, %d hull textures\n", pack->materials_len, bound, n, lamps, hulls);
}

int content_terrain_texture(int circuit) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	int n = render_textures_len();
	for (int t = 0; t < n; t++) {
		if (pack && pack->terrain_texture ? image_texture_hash(t) == pack->terrain_texture
		                                  : content_texture_is_terrain(circuit, (uint16_t)t)) {
			return t;
		}
	}
	return -1;
}

// SIGNS BY HAND (14 Nov): textures the vector look draws as contour line art
// whatever their statistics say, and ones it never does, by content hash, for
// every circuit. Read off sheets of what scene_mark_signs rejected and kept
// (WIPEOUT_SIGN_DEBUG=1 with WIPEOUT_ATLAS_DUMP=1): lettering and logos
// painted on walls, towers, trains and containers, which no object name gives
// away and which by the numbers are a fence or a factory wall.
static const uint32_t sign_yes[] = {
	0x0b30f60du,   // wo3-1 STADIUM_7L01_SC 64x16
	0x23b0f3fdu,   // wo3-1 RAILROAD_TRAIN_ 64x32
	0xa49c5dddu,   // wo3-1 RAILROAD_TRAIN_ 32x32
	0x16fdfcb5u,   // wo3-1 RAILROAD_TRAIN_ 32x32
	0xa4d6fb6du,   // wo3-1 RAILROAD_TRAIN_ 32x32
	0xb3c6655du,   // wo3-1 STADIUM_04L01_S 64x16
	0xb5b65885u,   // wo3-1 STADIUM_04L01_S 64x16
	0x0bc2356du,   // wo3-2 SKIN41MEGAMALL_ 64x32
	0xdd21ed15u,   // wo3-2 VMEGA_1MEGAMALL 24x96
	0xd1e55945u,   // wo3-2 OBJ8_3L06_SCENE 64x64
	0xe0b3fbddu,   // wo3-2 CUBE1_1MEGAMALL 64x64
	0x9590f2adu,   // wo3-2 VMEGA_1MEGAMALL 32x32
	0x219c20fdu,   // wo3-2 CATL07_SCENE 32x32
	0x280529edu,   // wo3-3 SKIN34_1_4MODUL 192x64
	0xd3872cc5u,   // wo3-3 VSAMP4L02_SCENE 24x96
	0x6b89adc5u,   // wo3-3 VSAMP3L02_SCENE 24x96
	0xb1161cd5u,   // wo3-4 FACTORY_06L03_S 64x64
	0x134e403du,   // wo3-4 TOWERS_01_02L03 64x64
	0x60856965u,   // wo3-4 TOWERSL03_SCENE 32x64
	0x51eb1b35u,   // wo3-4 GAS_CYLINDER_03 64x64
	0xafe3c4edu,   // wo3-4 FACTORY_ENTRANC 16x64
	0x0786c3e5u,   // wo3-4 BRIDGE_01L03_SC 128x32
	0x1f445b3du,   // wo3-4 RAILROAD_TRAINL 64x32
	0xac398dddu,   // wo3-4 BUILDING_04L03_ 32x32
	0xb2ff49e0u,   // wo3-5 CUBE9STANZA23 64x64
	0x33d098edu,   // wo3-5 CUBE4STANZA_209 64x64
	0x6aaf547du,   // wo3-5 CUBE9STANZA12 64x64
	0xc9b6df05u,   // wo3-5 VSTANBANNAS2 24x128
	0x9792cc1du,   // wo3-5 OBJ98STANZA_3 32x32
	0xa47f5185u,   // wo3-5 DONTRUNSTANZA28 32x32
	0x3d378b15u,   // wo3-6 OBJ2_2VARIOUS9 96x24
	0xe0a35e9du,   // wo3-6 OBJ2_2VARIOUS9 32x32
	0xf8962535u,   // wo3-6 GRID72_1L08_SCE 24x96
	0xe402c635u,   // wo3-6 BMERGE3_3L08_SC 64x32
	0xe028b025u,   // wo3-7 BEAVERL07_SCENE 64x64
	0xea5bcf30u,   // wo3-7 OBJ100_1_1MANOR 32x32
	0x7f11c82du,   // wo3-7 OBJ100_1_1_4_1L 32x32
	0x6c9bada0u,   // wo3-7 OBJ100_1_1MANOR 32x32
	0xa7407cb0u,   // wo3-7 OBJ100_1_9_1L07 32x32
	0xe5a03085u,   // wo3-7 OBJ100_1_9L07_S 32x32
	0xc7d39fd0u,   // wo3-7 OBJ100_1_1MANOR 32x32
	0xf26e5bddu,   // wo3-7 OBJ100_1_1MANOR 32x32
	0xd4067bb5u,   // wo3-7 OBJ100_1L07_SCE 32x32
	0x6cd81cddu,   // wo3-7 OBJ100_1_1MANOR 32x32
	0x9e6f58bdu,   // wo3-7 OBJ100_1_1_3L07 32x32
	0xdc71958du,   // wo3-7 OBJ100_1_1_1_1L 32x32
	0x34754845u,   // wo3-7 OBJ100_1_1_11L0 32x32
	0x3caaf70du,   // wo3-7 PLANEL07_SCENE 32x32
	0x66e901e0u,   // wo3-7 OBJ100_1_17L07_ 32x32
	0x4552d875u,   // wo3-7 VMANOBANNAS9 24x96
	0xd2f80155u,   // wo3-7 OBJ90_1L07_SCEN 64x32
	0x720b97a5u,   // wo3-7 VMANOBANNAS9 32x32
	0x333a2d05u,   // wo3-8 OBJ43_1_1PM_PRO 64x32
	0x29a7ef95u,   // wo3-8 VPALO_1_1BANNAS 24x128
	0x2f76f2fdu,   // wo3-8 VPALO_1_1BANNAS 32x32
	0x0652afa5u,   // w1-1 quirexBB 72x72
	0x2f1f2fd5u,   // w1-3 factwall3_1 64x64
	0xf12019e5u,   // w1-6 face42 96x48
	0xa1134905u,   // xl-4 type_9x3c_5_1 64x64
	0xfe0a1e25u,   // xl-6 cube5 128x128
};
static const uint32_t sign_no[] = {
	0,
};

int content_sign_listed(uint32_t hash) {
	if (hash == 0) {
		return 0;
	}
	for (size_t i = 0; i < sizeof(sign_yes) / sizeof(sign_yes[0]); i++) {
		if (sign_yes[i] == hash) { return 1; }
	}
	for (size_t i = 0; i < sizeof(sign_no) / sizeof(sign_no[0]); i++) {
		if (sign_no[i] == hash) { return -1; }
	}
	return 0;
}

bool content_texture_in_pack(int circuit, uint16_t texture) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	if (!pack || texture >= render_textures_len()) {
		return false;
	}
	uint32_t h = image_texture_hash(texture);
	if (h == 0) {
		return false;
	}
	for (int b = 0; b < pack->bindings_len; b++) {
		if (pack->bindings[b].hash == h) { return true; }
	}
	for (int u = 0; u < pack->terrain_unbound_len; u++) {
		if (pack->terrain_unbound[u] == h) { return true; }
	}
	for (int e = 0; e < pack->emitters_len; e++) {
		if (pack->emitters[e].hash == h) { return true; }
	}
	for (int f = 0; f < pack->finishes_len; f++) {
		if (pack->finishes[f].hash == h) { return true; }
	}
	return h == pack->forest_conifer || h == pack->forest_broadleaf || h == pack->water_texture;
}

bool content_texture_is_terrain(int circuit, uint16_t texture) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	if (!pack || texture >= render_textures_len()) {
		return false;
	}
	uint32_t h = image_texture_hash(texture);
	if (h == 0) {
		return false;
	}
	for (int b = 0; b < pack->bindings_len; b++) {
		if (pack->bindings[b].hash == h) {
			return pack->materials[pack->bindings[b].material].kind == CONTENT_KIND_SURFACE;
		}
	}
	for (int u = 0; u < pack->terrain_unbound_len; u++) {
		if (pack->terrain_unbound[u] == h) {
			return true;
		}
	}
	return false;
}
