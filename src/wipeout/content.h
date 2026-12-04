#ifndef CONTENT_H
#define CONTENT_H

#include "../types.h"

// The photoreal content packs (PHOTOREAL.md 4): what each circuit's 1995
// textures are REPLACED WITH, keyed on the texture's own content hash.
//
// A pack is a list of materials and a list of (texture hash -> material). The
// hash comes from image_texture_hash(), so an entry says "this picture", not
// "the 124th texture loaded", and survives any change to load order. Only
// Arridos IV has a pack so far, and only two families are covered: the
// sandstone (five textures, 70% of the scene's triangles - measured) and the
// road deck (six textures, 80% of the track's faces).

#define CONTENT_MATERIALS_MAX 8

typedef enum {
	CONTENT_KIND_SURFACE,   // replaces the 1995 texture outright
	CONTENT_KIND_ROAD,      // real surface, with the 1995 markings kept as a tint
} content_kind_t;

typedef struct {
	int shape;
	bool edges;
	bool chase;
	uint8_t colour[3][3];
} content_stud_t;

typedef struct {
	const char *name;        // the directory under content/materials/
	content_kind_t kind;
	float metres_per_repeat; // how much world one tile of the texture covers
	float macro;             // the 1995 texel kept as macro variation; 0 is 0.5
} content_material_t;

typedef struct {
	uint32_t hash;
	int material;            // index into the pack's materials[]
} content_binding_t;

// A PICTURE PLACED ON THE CIRCUIT (content_pack_t.decals). `image` is a PNG
// under content/decals/, read at tex_w x tex_h. It goes at section NUMBER
// `section`, on the left (-1) or right (+1) of the road, its centre
// `height_m` above the section's centre, `width_m` wide (its height follows
// the picture's shape). A decal (kind 0) lies on the first surface that side
// within 40 m and is left out if there is none; a banner (kind 1) hangs on
// that surface, or stands on two posts 13 m out where there is none.
typedef struct content_decal {
	const char *image;
	int16_t tex_w, tex_h;
	int16_t section;
	int8_t side;
	uint8_t kind;
	float height_m, width_m;
} content_decal_t;

// A 1995 texture that is a LAMP - the tunnels are lit by lamps painted into
// their textures, and these become real light (render_set_texture_emission).
typedef struct {
	uint32_t hash;
	float strength;          // emitted radiance per unit of linear texel colour
} content_emitter_t;

typedef struct {
	const content_material_t *materials;
	int materials_len;
	const content_binding_t *bindings;
	int bindings_len;
	const content_emitter_t *emitters;
	int emitters_len;
	float haze;              // aerosol in the air, as a multiple of clean air's
	// THE WEATHER (ARRIDOS_POLISH 6). A ground DUST layer: aerosol `dust` times
	// clean air's at the ground over and above the haze, falling off over
	// `dust_height_km` - thick across the circuit, thin overhead.
	float dust;
	float dust_height_km;
	// Clouds: kind 0 none, 1 cirrus, 2 cumulus; cover 0-1; the wind in metres
	// a second and the direction it blows toward, in degrees.
	int cloud_kind;
	float cloud_cover;
	float wind_mps;
	float wind_deg;
	// Heat shimmer over hot ground, 0 none, 1 full (scaled by the sun's height).
	float heat_shimmer;
	// SKY EVENTS (ARRIDOS_POLISH 7c): the chance a race has a rocket launch in
	// the far distance, how far out its pad is (km) and its plume's scale; and
	// how many contrails cross the sky (0-4).
	float launch_chance;
	float launch_km;
	float launch_scale;
	int contrails;
	// What the lamp textures are laid on, as 1-based indices into materials[]
	// (0 keeps the 1995 painting): a wall or ceiling, and the road.
	int lamp_wall_material;
	int lamp_floor_material;
	// TERRAIN BEYOND THE CIRCUIT (ARRIDOS_POLISH 10): how tall its mesas
	// stand, in metres (0, none), and the seed of its shape. Procedural - the
	// circuit's own data says where the track is and how high the rim stands
	// (scene_build_terrain).
	float terrain_mesa_m;
	uint32_t terrain_seed;
	// ALTIMA VII (ALTIMA_REMASTER.md, 2026-10-09). Every field below is zero
	// on Arridos, and zero means "as Arridos was".
	//
	// THE CIRCUIT'S MOODS: a bit per TIME OF DAY value (0 NOON, 1 MORNING, 2
	// EVENING, 3 NIGHT) the circuit is authored for; 0 is all four. A saved
	// TIME OF DAY outside them gives `default_mood`, and RANDOM picks among
	// them - so Altima, a night circuit, opens at NIGHT whatever Arridos is
	// set to.
	uint8_t moods;
	int default_mood;
	// The terrain's character (scene_build_terrain): 0 desert mesas standing
	// on the rim, 1 forested mountains rising from the valley the track runs
	// in. And the texture it borrows its material from, by hash - 0 the first
	// texture bound to a SURFACE material.
	int terrain_kind;
	uint32_t terrain_texture;
	// STREET LAMPS that the 1995 art draws as bare arms, with the pools of
	// their light painted into the road's vertex colours: every scene object
	// whose name starts with `lamp_object` gets a head at the tip of its arm
	// (streetlamps_build), lighting the road below at `lamp_irradiance` - the
	// sun's units, directly under the head - in `lamp_colour`. NULL none.
	const char *lamp_object;
	float lamp_irradiance;
	float lamp_colour[3];
	// Lamp GLOBES drawn as sprites of one texture, which also emits through
	// `emitters`: each casts light of its own, `globe_irradiance` at 2 m.
	uint32_t globe_texture;
	float globe_irradiance;
	float globe_colour[3];
	// A town's light on the sky over one ridge at night, as a multiple of the
	// stars' level; 0 none. It stands on the circuit's second most open
	// bearing (the moon has the first).
	float town_glow;
	// The night sky (render_set_night_sky): no stars at all (Korodera - smog
	// and factory light), and a deep-blue airglow's display level (Firestar).
	bool no_stars;
	float night_airglow;
	// A gain on the headlamps (render_set_spot_gain), 0 = 1.
	float spot_gain;
	// How far, in metres, the enclosure bake looks for a roof (track.c,
	// track_bake_enclosure); 0 is the default 28.6 m. Altima's cave under the
	// hill after the DANGER! board is a cavern far taller than that, so it read
	// as open air - no tunnel exposure, no fine GI probes, no cave reverb - and
	// the night left it black. Data, not a global change, because at the same
	// range Arridos' canyon past the rock arch would read as a tunnel in full
	// sun.
	float enclosure_range_m;
	// How many stops above the light read ahead a tunnel is exposed at night
	// (render_set_night_tunnel_offset); 0 is the default 6, tuned on Arridos'
	// lamp-lit mine. Altima's cavern is lit by globes hanging over the road
	// where the meter reads, so its walls 15-40 m off sit far under that
	// reading, and at 6 the cave read median luma 12 against stock's 31.
	float night_tunnel_offset;
	// THE VALLEY FLOOR (session 3): the terrain near the circuit laid just
	// under the 1995 ground (track_bake_valley_floor) - sampled from the
	// scenery's own terrain, filled smoothly where the 1995 art left nothing,
	// such as under bridges and between grass islands - instead of sunk out of
	// sight. Altima's valley is open and seen from its bridges; Arridos keeps
	// its canyon as it was.
	bool valley_floor;
	// PITS (Firestar, 14 Oct): where the valley floor is only a FILL between
	// known ground and a real 1995 floor lies below it - the halls' sunken
	// pits, techwall tile at the bottom - the fill drops to that floor, so
	// the terrain no longer fills the pit with a plain at the jump's height.
	bool floor_pits;
	// Scenery to drape whatever its texture (track_bake_drape): objects whose
	// name starts with this, hung in the terrain's ground material. Altima's
	// "hites" are 1995 fences with the barrier's art, up to 330 m up the hill
	// climb, with nothing under them (The author's hillclimb, 10 Oct). NULL none.
	const char *drape_object;
	// The texture the terrain's STEEP faces borrow their material from, by
	// hash (scene_build_terrain); 0 keeps one material for the whole terrain.
	uint32_t terrain_rock_texture;
	// SURFACE materials keep the 1995 vertex colour's hue (render_set_surface_
	// hue): where the 1995 art colours its rock and grass by vertex.
	bool surface_hue;
	// Textures that are TERRAIN for the drape, the valley floor and the
	// smoothing crease, though no material is bound to them - their 1995
	// painting is kept, lit (Altima's pale cliffs with grass lips).
	const uint32_t *terrain_unbound;
	int terrain_unbound_len;
	// Scenery to SHROUD (track_bake_shroud): objects whose name starts with
	// this get a rock skin pushed outward from the road inside them, so a
	// tunnel's shell seen from afar reads as rock rather than a tube. NULL
	// none. Altima's "tunface" - the DANGER! cave's shell, the author's "elephant's
	// trunk" (10 Oct).
	const char *shroud_object;
	// THE DOME (session 7): a hill AUTHORED over the shroud object rather
	// than derived from its own top surface - the closing can never stand
	// taller than the shell it closes, and from the straight the cavern's
	// C-shaped hook shows the tube filling its hollow (the author, 11 Oct: "it
	// needs a big hill over it"). The hill is the higher of the closing and
	// a dome standing hill_dome_m above the shell's local top, falling to
	// the ground over hill_dome_skirt_m beyond the shell's footprint. Zero
	// is session 5's closing alone.
	float hill_dome_m;
	float hill_dome_skirt_m;
	// PIERS (session 7): columns under raised open road (track_bake_piers).
	bool piers;
	// THE FOREST (session 4): the 1995 tree sprites planted on the terrain's
	// forest stands (scene_build_forest), by content hash. Zero plants none.
	uint32_t forest_conifer;
	uint32_t forest_broadleaf;
	// WATER (Terramax session 2): a texture drawn as still water - the hulls'
	// dark smooth glass, which reflects the sky with a Fresnel term and is held
	// back where the irradiance volume says the sky is hidden. 0 none.
	uint32_t water_texture;
	// TUNNEL LIGHTS (Karbonis session 1): a circuit whose tunnel the 1995 art
	// lights only by its baked vertex colours, with few or no lamp fittings,
	// gets a lamp every few sections along each fully enclosed run, a few
	// metres over the flying height, lighting through the irradiance volume
	// like Altima's globes - its irradiance at 2 m. 0 none. (Not drawn: the
	// light of a ceiling the 1995 tunnel never modelled.)
	float tunnel_light_irradiance;
	// FINISHES (Karbonis session 2): textures given a surface of the hulls'
	// kind, as (hash, class) with the class in `material`: 1 a clear coat
	// (lacquer, glaze), 5 CARVED - relief read from the painting itself, for
	// 1995 statues and buildings that are flat cards. WIPEOUT_FINISHES=0 none.
	const content_binding_t *finishes;
	int finishes_len;
	const char *chrome_object;   // scenery of this name is a mirror (its texture bound to finish 7)
	// The colour of the mountains' bare steep faces (terrain kind 1), 0-255;
	// all zero is Altima's red-brown 128 / 84 / 62.
	uint8_t terrain_rock_colour[3];
	// Kind-1 mountains (13 Oct, the author of Karbonis: "the mountains need to be
	// browner green", "place trees over the mountainside"): the meadow's base
	// colour (0 = the default green), the steepest slope a tree stands on (0 =
	// 0.85, rise over run) and a base share of trees everywhere beyond the dark
	// stands (0 = the stands and the meadow's scatter only).
	uint8_t terrain_meadow_colour[3];
	float forest_slope_max;
	float forest_cover;
	// KORODERA (KORODERA_REMASTER.md, 2026-10-11). Zero on Arridos and Altima,
	// and zero means "as they were".
	//
	// SMOG: the aerosol's single-scattering albedo per channel, r g b - how
	// much of the light it meets it scatters rather than absorbs. Zero is
	// 0.9 grey, the clean desert dust Arridos was calibrated with. Industrial
	// haze is soot and brown carbon, which absorb blue far more than red: in
	// quantity that is what turns a sky yellow-brown and a sun orange at noon.
	float aerosol_albedo[3];
	// And its phase function's asymmetry: 0 is the desert dust's 0.8, a
	// broad forward glow round the sun. Smog's particles are smaller (0.6),
	// which keeps the sun a disc behind it.
	float aerosol_g;
	// Stops darker than the exposure meter's mood (render_set_exposure_bias),
	// by day and at night.
	float exposure_bias;
	float exposure_bias_night;
	// What the ground under the sky reflects (the sky's horizon tint); zero is
	// Arridos' red desert.
	float ground_albedo[3];
	// THE CAT'S EYES' STYLE (particle.c, catseyes_build): 0 the UK default -
	// red, white and amber dashes, three across - 1 Korodera's: round lenses
	// at the two edges only, POWERED whatever NIGHT LIGHTS says (they are the
	// road's own old electrics), `catseye_failing` of them flickering as if
	// due for replacement.
	int catseye_style;
	float catseye_failing;
	// Their colours (particle.c): in style 1, 0 sodium, 1 mercury
	// green-white, 2 red left and white right.
	int catseye_colour;
	// Stretches of road open to the sky but dark - a canyon, a cutting - as
	// pairs of first and last section numbers: their cat's eyes are lit by
	// themselves, as a tunnel's are.
	const int16_t *dark_runs;
	int dark_runs_len;
	// SMOKE AND STEAM (particle.c, plumes_build): scenery whose name starts
	// with `smoke_object` smokes from its top, and `steam_object` steams -
	// the chimneys and the cooling towers. NULL none.
	const char *smoke_object;
	const char *steam_object;
	// SILVERSTREAM (SILVERSTREAM_REMASTER.md, 2026-10-12). Zero elsewhere.
	//
	// THE BLIZZARD (particle.c, snow_*): falling snow round the camera, 0 none,
	// 1 a heavy fall; it rides the weather block's wind (wind_mps, wind_deg),
	// which gusts by `gust` of itself (0-1), and blows SPINDRIFT low over the
	// road by `spindrift` (0-1).
	float snowfall;
	float gust;
	float spindrift;
	// RAIN instead of snow (Korodera's toxic black rain, 12 Oct): the same
	// fall, as drops - fast, straight, thin, dark - and a hiss for the wind.
	bool rain;
	// THE STORM (particle.c, storm_*; 14 Oct, the author: "a horrific polluted storm
	// that we really shouldn't be allowing people to race in"): lightning at
	// `storm` strikes a minute (0 none), each a bolt from the smog to the
	// ground between storm_near_m and storm_far_m from the camera, a flash
	// over the sky and the ground, and thunder arriving at the speed of sound.
	float storm;
	float storm_near_m;
	float storm_far_m;
	// ARCTIC terrain (scene_build_terrain, kind 1): snow lies everywhere, not
	// only above the snow line, and the forest grows in it.
	bool terrain_arctic;
	// SNOW DRIFTS against the barriers (track.c, track_bake_drifts): their
	// size as a multiple of the default (0 none), in the material of the
	// texture named by hash.
	float drifts;
	uint32_t drift_texture;
	// FROST on the ships' hulls (render_set_frost): 0 none, 1 a full rime on
	// the surfaces facing the sky and into the wind.
	float frost;
	// HULL GRIME (CINEMATIC 1, render_set_hull_detail): the colour the road's
	// dirt takes on a ship's underside and flanks, sRGB; zero for a neutral
	// grey-brown road grime.
	uint8_t hull_grime_colour[3];
	// FIRESTAR (FIRESTAR_REMASTER.md, 2026-10-12). Zero elsewhere.
	//
	// ANOTHER PLANET'S AIR (render_set_planet): Rayleigh scattering and ozone
	// as multiples of Earth's (0 is 1 - Earth), and the dust's phase g in
	// blue (0 the same g for every channel). Mars: a little Rayleigh, no
	// ozone, blue scattered far more tightly forward than red.
	float rayleigh;
	float ozone;
	bool no_ozone;
	float aerosol_g_blue;
	// A SPACEPORT (render_set_spaceport): launches every `launch_period_s`
	// (0 the one a race may have, by launch_chance), plumes living
	// `launch_plume_s`, from pads `launch_spread_km` either side.
	float launch_period_s;
	float launch_plume_s;
	float launch_spread_km;
	// The glow (bloom) as a multiple of the default; 0 is 1.
	float glow;
	// How far the exposure may follow the light read ahead away from the
	// mood, in EV; 0 is the default 1.5.
	float exposure_range;
	float exposure_range_night;   // the same at night; 0 as by day
	// MORNING MIST (KARBONIS_REMASTER.md, 13 Oct; render_set_mist). Radiation
	// fog that SITS IN THE VALLEY with a level top (the author: "the sort that sits
	// in valleys"): full below one world height - `mist_level_m` above the
	// circuit's lowest road - and thinning over `mist_depth_m` above it, laid
	// into banks by noise, so the road climbs out of it and the hills stand
	// clear. `mist` is its extinction per km in the MORNING mood (0 none);
	// thinner by noon and evening, back at night. `mist_band_m` adds a band of
	// hill mist centred that far above the level (0 none), `mist_band_depth_m`
	// its half-thickness.
	float mist;
	float mist_depth_m;
	float mist_level_m;
	float mist_band_m;
	float mist_band_depth_m;
	// THE CIRCUIT'S GRADE (CINEMATIC 5, render_set_grade), by day and at
	// night: a gain per channel and a contrast about mid grey, a shadow tint
	// per channel and a saturation - neutral at all ones. All zero is none.
	float grade[8];
	float grade_night[8];
	// THE ROAD DUST (CINEMATIC 6, road_dust_set): how much a ship flying low
	// and fast throws up behind it (0 none, 1 a desert's), and its colour,
	// sRGB - ochre sand, rust, powder snow.
	float road_dust;
	uint8_t road_dust_colour[3];
	// WET ROADS (CINEMATIC 4, render_set_wetness): 0 dry, 1 soaked - a film
	// everywhere and standing water in patches.
	float wetness;
	// CORRIDOR LAMPS (Terramax, 17 Oct). The author: a corridor bordered by tall grey
	// walls that "at night is lit, but there are no apparent light sources".
	// The light was `quiet_emitter`'s tile - a lamp head painted on the
	// barrier strip, an emitter in the tunnel - lying on road open to the
	// sky, whose glow reached the corridor through the irradiance volume and
	// was then exposed for the night. On a section the enclosure bake calls
	// open (under 0.5) those faces take a copy of the tile that emits nothing
	// (track_load, track_bake_corridor), and coloured street lamps hang from
	// the walls over the road instead: one at every `corridor_lamps_every`th
	// section NUMBER from `corridor_lamps_from` to `_to`, alternating sides,
	// lighting the road under the head at `corridor_lamp_irradiance` (the
	// sun's units, as `lamp_irradiance`). Night only, as every spot is,
	// unless `corridor_lamps_by_day` (at the end of the struct).
	uint32_t quiet_emitter;
	int corridor_lamps_from;
	int corridor_lamps_to;
	int corridor_lamps_every;
	float corridor_lamp_irradiance;
	// THE WATER'S CHOP (17 Oct): 0 the calm drifting ripples, 1 short steep
	// waves driven by the pack's wind, foam on the crests (render_set_water).
	float water_chop;
	// THE CORRIDOR'S LAMPS BURN BY DAY (17 Oct). Terramax's corridor is roofed
	// but for a slot, its floor in shade at noon; its daylight had been the
	// barrier's painted lamp heads glowing unseen in the bake, and once the
	// bake stopped lying it was dark. The author: "you can use the streetlights we
	// put in, if it's too dark" - so they burn day and night, as a covered
	// road's lights do.
	bool corridor_lamps_by_day;
	// THE RAINBOW ROAD (18 Oct): the corridor's lamps through the spectrum in
	// race order, deep violet at the first to red at the last, instead of a
	// repeating cycle of six colours.
	bool corridor_rainbow;
	// FIELDS, HEDGEROWS AND ROCKS (18 Oct; scene.c, scene_build_fields_rocks):
	// a patchwork of fields over a kind-1 terrain's open meadow (strength, 0
	// none; a field's mean width in metres, 0 for 130), hedgerows along their
	// edges, and outcrops of the circuit's own 1995 rock model `rock_object`
	// (by name) on the open ground seen from the road, at `rocks` times the
	// default density (0 none).
	float fields;
	float field_size_m;
	bool hedgerows;
	const char *rock_object;
	float rocks;
	// And SCRUB: low bushes in patches over the open slopes near the road
	// (scene.c), at this density (0 none).
	float scrub;
	// SLOPE GRASS (18 Oct): the terrain's rock and grass blended by slope per
	// pixel; chosen per triangle, the boundary ran along the mesh's 40 m
	// edges as a saw-tooth across the hills.
	bool slope_grass;
	// The rock outcrops' size against the default 9-15 m (0 reads as 1).
	float rock_size;
	// How glitchy the billboards' video screens are (18 Oct, Korodera's
	// "old infrastructure ... hanging on"): torn rows, a slipping vertical
	// hold, colour split, dead blocks and dropouts. 0 a clean panel.
	float screen_glitch;
	// GRASS TUFTS near the road (CINEMATIC, 18 Oct; CINEMATIC_WISHLIST 4): the
	// density of cut-out grass beside the track on the green circuits (0 none).
	float grass_tufts;
	// 2097 TRACK / VALPARAISO (24 Oct): the EV a tunnel is exposed at by day,
	// and the most it is at night (render_set_tunnel_ev); 0 is the default
	// 2.5, set on Arridos' lamp-lit mine. Valparaiso's tunnels are dark rock
	// that stock lights through its vertex colours, which the lit path does
	// not use: at 2.5 its tunnel read median luma 9 against stock's 23.
	float tunnel_ev;
	// PHENITIA PARK (25 Oct): the most a tunnel is exposed at NIGHT, apart
	// from the day's `tunnel_ev`; 0 is the same. At night the night fill (the
	// ambient x1.8, meant for moonlight) lights a lamp-lit tunnel's bounce too,
	// and the exposure arrives still easing up from the dark outside, so the
	// same EV reads several times brighter than by day: Phenitia Park's
	// tunnel mouth read median luma 150 at night against 39 at noon.
	float tunnel_ev_night;
	// ODESSA KEYS (25 Oct): THE BAKED LIGHT (render_set_baked_light) - the
	// coloured part of the 1995 vertex colours given back as light at night,
	// in the sun's units. 0 none.
	float baked_light;
	// A face whose 1995 colour is more saturated than this keeps its painting
	// rather than taking its material (0: every face its material). Gare's red tunnels.
	float baked_keep;
	// GARE D'EUROPA (25 Oct): TUNNEL LIGHTS tinted by their section's 1995
	// vertex colours (particle.c, tunnel_light_tint), 0 warm white, 1 the
	// whole hue.
	float tunnel_light_tint;
	// HALL LIGHTS (25 Oct; the author: "light the big lamp-less halls ... with
	// lights on their walls and roof"): with the tunnel lights, an enclosed
	// section whose roof stands high over the road or whose walls are far
	// off gets lamps under its roof and on its walls (particle.c,
	// hall_lights_place), this their irradiance at 10 m. 0 none.
	float hall_light_irradiance;
	// TALON'S REACH (25 Oct): an INDOOR circuit (render_set_indoor) - the 1995
	// ceiling dome for a sky, drawn as an emitter of `indoor_dome` (the sun's
	// units; 0 is 1), and the tunnel's exposure everywhere.
	bool indoor;
	float indoor_dome;
	// THE IRRADIANCE VOLUME'S PROBE SPACING in metres (26 Oct); 0 is 8. The
	// race-start bake's cost goes with the probe count, and Altima's volume -
	// its road climbs 435 m - was 2.8M probes at 8 m, two and a half times
	// Arridos', and its bake ran 15 s, past GO. WIPEOUT_GI_CELL wins.
	float gi_cell_m;
	// A CITY BEYOND THE CIRCUIT (1 Nov, WISHLIST_24H 3; scene.c, scene_build_city):
	// blocks on a street grid from the pack's seed over the plain outside the
	// circuit, rising toward the town glow's bearing, their windows lit at
	// night. `city` the share of cells built (0 none), `city_height_m` the
	// tallest, `city_windows` the lit windows' emission in the sun's units.
	float city;
	float city_height_m;
	float city_windows;
	// THE GULLS (6 Nov; scene.c, scene_birds_build): up to four flocks of
	// birds resting on the road at these sections (array indices; 0 none),
	// `birds` in each (0 is 12), startled into flight by the player's ship.
	// Porto Kora's is where the author's PlayStation captures show it.
	int bird_sections[4];
	int birds;
	// The frost's crystals (render_metal_frost.h): 0 fine sugar, 1 long ferns.
	float frost_feather;
	// The lamp tiles' wall material keeps the 1995 painting as its colour and
	// lends only grain and relief, as a PAINTED material does; it must be one.
	bool lamp_wall_painted;
	// A circuit's own road studs (the author, 9 Nov). Shape 0 is the default stud,
	// whatever else is set: 1 a dash, 2 round, 3 a chevron down the road, 4 a
	// short pair of bars. Colours left, centre, right; `edges` leaves out the
	// centre line; `chase` runs a slow pulse along the lit studs.
	content_stud_t stud;
	// How much of the 1995 road tile and its vertex colour a road keeps
	// over the asphalt (0 none: the asphalt, with only bright paint on it).
	float road_tile_keep;
	// MORE WEATHER (13 Nov). fall_kind: what `snowfall` is made of - 0 snow
	// (or rain, by `rain`), 2 blossom petals, 3 sand blown along the ground
	// (the spindrift layer only). devils: dust devils standing off the track.
	// night_aurora: an aurora over the night sky (a display level, like the
	// airglow, which it replaces).
	int fall_kind;
	int devils;
	float night_aurora;
	// A COLONY, NOT A CITY (14 Nov, the Firestar overhaul): `city_domes` is
	// the share of the city's blocks built as pressure DOMES - pale panelled
	// hemispheres, glowing from inside at night - and `city_beacons` the
	// strength of a red beacon on every tall block and dome at night (0 none).
	// `terrain_peak_m` raises one square PYRAMID MOUNTAIN that high on the
	// skyline, `terrain_peak_km` out, on the circuit's most open bearing.
	float city_domes;
	float city_keep_m;   // how far outside the circuit's bounds the first block stands (0 is 300)
	float city_beacons;
	float terrain_peak_m;
	float terrain_peak_km;
	// MARS' MOONS at night (Firestar, 14 Nov): Phobos, lumpy and cratered,
	// where the night's light comes from, and little Deimos beside it, in
	// place of the crescent (render_set_night_sky's moons).
	bool mars_moons;
	// How far the stars, moons and town glow follow the frame's exposure away
	// from the moonlit mood (render_set_night_sky): 0 as every circuit before.
	float night_sky_follow;
	// LANDMARKS (Firestar, 14 Nov; scene_build_landmarks): this many huge
	// structures - pressure domes a quarter of a kilometre across, reactor
	// towers with beacons - each placed where the most of the lap LOOKS AT IT
	// with nothing in the way, since a colony scattered over the plain never
	// showed from the road. landmark_m scales them (0 = 1).
	int landmarks;
	float landmark_scale;
	// NEON (Firestar, 14 Nov; particle.c, hall_lights_place): coloured tubes
	// along both walls of every ROOFED stretch (a roof within 100 m overhead,
	// whatever the enclosure bake says), a pair of colours a stretch from a
	// fixed palette, lit through the irradiance volume and drawn as long
	// tubes. The value is each tube's irradiance at 10 m, as hall lights'.
	float neon;
	// STEAM VENTS: one at a wall's foot every this many roofed sections (0
	// none), a small plume that rises a few metres and thins.
	int vents;
	// A LOCAL FALL (TRACK_ENHANCEMENTS.md B3, 15 Nov; the author: blossom "only near
	// trees ... pick a couple sections of the track only for that effect"):
	// pairs of section NUMBERS, first and last, as dark_runs. With any set,
	// `snowfall` falls only while the player is within a run (or a few
	// sections short of one), eased in and out; with none, over the whole lap.
	const int16_t *fall_runs;
	int fall_runs_len;
	// THUNDER FROM RECORDINGS (15 Nov; the author's pick for Gare d'Europa): the
	// storm's strikes play 2097's own thunder sample as the crack and one of
	// two recorded rolls under it (sfx.c, sfx_load_thunder), where those
	// files are on disk; without them, the synthesised thunder.
	bool storm_recorded;
	// A RACE SCREEN (B5, 15 Nov): the 1995 texture of a board that shows a
	// race (Manor Top's carries a painted screenshot). Under the billboard
	// cam its object is a screen whatever its name (scene.c).
	uint32_t screen_texture;
	// PLACED FIREWORKS (B4, 15 Nov; Manor Top's "fireworks just after turn
	// five"): a short show from the road's edges at this section NUMBER (0
	// none) each time the player comes up to it. `fireworks_shells` how many
	// (0 is 10).
	int fireworks_section;
	int fireworks_shells;
	// FOLIAGE GAIN (15 Nov, Valparaiso): tree sprites - the scenery's and the
	// forest's - drawn this much brighter than painted under photoreal (0 is
	// 1). A lit sprite is an upright card, which a high sun barely reaches.
	float foliage_gain;
	// AMBIENCE (15 Nov): a quiet loop under the engines. 0 none, 1 jungle
	// (sfx.c, sfx_synth_jungle; race.c plays it).
	int ambience;
	// ULTRAVIOLET TUNNELS (15 Nov, Sampa Run): how far the tunnel and hall
	// lights' hue is pulled toward a blacklight's violet (0 none, 1 whole).
	// Needs tunnel_light_tint above 0.
	float uv_light;
	// SIGN GLOW (15 Nov, Stanza Inter's neon): 1995 textures that are lit
	// SIGNS - their own colours drawn again over themselves as light (scene.c,
	// scene_draw_glow), each at its strength. For coloured neon, which the
	// emitters cannot do: their mask passes only near-white texels (a lamp
	// head's core), so red and green lettering never emits. A glow casts no
	// light on the world; it is the sign itself that shines.
	const content_emitter_t *glows;
	int glows_len;
	// DECALS AND BANNERS (15 Nov, TRACK_ENHANCEMENTS.md B10; scene.c,
	// scene_build_decals): pictures from content/decals/ placed on the
	// circuit - a stencilled notice or a sign on a wall, a banner at the
	// trackside. Photoreal only, lit by the scene's light.
	const struct content_decal *decals;
	int decals_len;
	// SPOTLIGHT BEAMS (16 Nov, MANOR_TOP_PS1.md step 1; particle.c,
	// streetlamps_build): every scenery object whose name starts with
	// `beam_object` and is a 1995 light cone - four corners, a top vertex
	// over three at the foot, untextured and not black - is a searchlight
	// pointing from its top down its length, lighting the surface below at
	// `beam_irradiance` (the sun's units, as `lamp_irradiance`) in a cone at
	// least `beam_spread` degrees off its axis, in `beam_colour`. Its shaft in
	// the air is the headlamps' beams pass. Night only, as every spot; the
	// 1995 wedge is not drawn under photoreal.
	const char *beam_object;
	float beam_irradiance;
	float beam_spread;
	float beam_colour[3];
	// ADDITIVE SCENERY (16 Nov, MANOR_TOP_PS1.md J): objects whose name
	// starts with `additive_object` - the disc's own name for cards the
	// PlayStation draws added to what is behind them, a glow of light - are
	// drawn so under photoreal, as emission at `additive_glow`, writing no
	// depth and casting nothing. Drawn opaque they are grey cards.
	const char *additive_object;
	float additive_glow;
	// FLOODLIT FIGURES (16 Nov, MANOR_TOP_PS1.md A and B; particle.c,
	// streetlamps_build): each scenery object whose name starts with one of
	// `floodlit` gets a lamp on the ground between it and the road, aimed up
	// at its middle, lighting it at `floodlit_irradiance` (the sun's units).
	// The PlayStation lights Manor Top's cat from below; at night under
	// photoreal it was a black silhouette. Night only, as every spot.
	const char *floodlit[4];
	float floodlit_irradiance;
	// A placed show's colours (fireworks_section): a bit per firework colour
	// (particle.c firework_rgb: 0 gold, 1 red, 2 green, 3 blue, 4 violet,
	// 5 white); 0 any. Manor Top's PlayStation show is green and red.
	unsigned char fireworks_palettes;
	// SHAFTS from the `lamp_object` heads (MANOR_TOP_PS1.md step 5, 16 Nov):
	// the half width at the foot in metres, drawn as Manor Top's searchlight
	// shafts are; 0 none. `lamp_aim_road` aims each head at the nearest road
	// (a floodlight tower) instead of straight down (a street lamp), its cone
	// `lamp_aim_cone` degrees off its axis.
	float lamp_shaft;
	bool lamp_aim_road;
	float lamp_aim_cone;
	// THE RACE SCREEN AS A MONITOR WALL (21 Nov; the author, of Manor Top: "this
	// should be a wall of dark green monitors, showing the race director
	// cam"). `screen_texture2` is the screen's SECOND texture: Manor Top's
	// painted race screenshot is two (LEFT and RIGHT), and the feed is
	// spread across both, its left half on `screen_texture` and its right on
	// this. `screen_tint` (0-255, 0 0 0 none) shows the feed in that colour,
	// as monochrome monitors would, and such a screen shows the feed always:
	// its painting was only ever the placeholder for the live picture.
	uint32_t screen_texture2;
	uint8_t screen_tint[3];
	// DARKER INTERIORS (30 Nov; the author: "Make Firestar's interior sections
	// darker"): stops the exposure is held DOWN by under a roof, by day and
	// at night (race.c measures the roof; render_set_exposure_interior). The
	// meter would otherwise expose a lamp-lit hall as bright as the open air.
	float interior_darken, interior_darken_night;
} content_pack_t;

// The pack for a circuit, or NULL. Circuit indices are game.h's.
const content_pack_t *content_pack_for_circuit(int circuit);
// Whether the circuit (or, in a 2097 race, its 2097 circuit) has a pack at all,
// weather aside.
bool content_has_pack(int circuit);
// RANDOM WEATHER (22 Oct): 0 the pack's, 1 DRY, 2 RAIN, 3 MIST, 4 RANDOM (by
// `roll`); set before content_apply at a race's load.
void content_set_weather(int circuit, int mode, uint32_t roll);
void content_set_fun_look(int circuit);   // FUN's own sky, over the weather's copy (content.c)
int content_weather_mode(void);

// Hand the current circuit's pack to the renderer: load its materials and
// bind every registered texture whose hash the pack names. Called once per
// race after the scene is loaded; a no-op where there is no pack.
void content_apply(int circuit);
// FUN's CARTOON look is in force this race (content.c), and the circuit's
// cartoon road colours: 0 the deck, 1 and 2 the kerb's two (linear albedo).
bool content_fun_cartoon(void);
const float *content_fun_road_colour(int which);

// Whether a registered texture is TERRAIN in the circuit's pack - bound to a
// SURFACE material, which on Arridos is the sandstone and the cliff faces.
// Answered from the texture's hash alone, so it holds whether or not the
// photoreal path is on; false on a circuit with no pack.
bool content_texture_is_terrain(int circuit, uint16_t texture);
// Whether the circuit's pack names the texture at all - a material binding,
// an emitter, a finish, its water or a tree: a surface with a job of its own,
// never signage (scene.c's sign search, 14 Nov).
bool content_texture_in_pack(int circuit, uint16_t texture);
int content_sign_listed(uint32_t hash);
// The first texture this circuit's pack binds to a terrain material, or -1:
// what the terrain beyond the circuit borrows its rock from.
int content_terrain_texture(int circuit);

#endif
