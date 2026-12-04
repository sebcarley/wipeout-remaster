#include <stddef.h>
#include <string.h>

#include "../mem.h"
#include "../utils.h"
#include "../system.h"
#include "../platform.h"
#include "../input.h"
#include "../autopilot.h"

#include "game.h"
#include "ship.h"
#include "weapon.h"
#include "droid.h"
#include "object.h"
#include "hud.h"
#include "game.h"
#include "sfx.h"
#include "reverb.h"
#include "ui.h"
#include "particle.h"
#include "race.h"
#include "camera.h"
#include "main_menu.h"
#include "title.h"
#include "intro.h"
#include "lights.h"
#define LIGHTS_IMPLEMENTATION
#include "lights.h"

#define TURN_ACCEL(V) NTSC_ACCELERATION(ANGLE_NORM_TO_RADIAN(FIXED_TO_FLOAT(YAW_VELOCITY(V))))
#define TURN_VEL(V)   NTSC_VELOCITY(ANGLE_NORM_TO_RADIAN(FIXED_TO_FLOAT(YAW_VELOCITY(V))))

const game_def_t def = {
	.race_classes = {
		[RACE_CLASS_VENOM] =  {.name = "VENOM CLASS"},
		[RACE_CLASS_RAPIER] = {.name = "RAPIER CLASS"},
	},

	.race_types = {
		[RACE_TYPE_CHAMPIONSHIP] = {.name = "CHAMPIONSHIP RACE"},
		[RACE_TYPE_SINGLE]       = {.name = "SINGLE RACE"},
		[RACE_TYPE_TIME_TRIAL]   = {.name = "TIME TRIAL"},
		[RACE_TYPE_ZONE]         = {.name = "ZONE"},
	},

	.pilots = {
		[PILOT_JOHN_DEKKA]           = {.name = "JOHN DEKKA",           .portrait = "wipeout/textures/dekka.cmp", .team = 0, .logo_model = 0},
		[PILOT_DANIEL_CHANG]         = {.name = "DANIEL CHANG",         .portrait = "wipeout/textures/chang.cmp", .team = 0, .logo_model = 4},
		[PILOT_ARIAL_TETSUO]         = {.name = "ARIAL TETSUO",         .portrait = "wipeout/textures/arial.cmp", .team = 1, .logo_model = 6},
		[PILOT_ANASTASIA_CHEROVOSKI] = {.name = "ANASTASIA CHEROVOSKI", .portrait = "wipeout/textures/anast.cmp", .team = 1, .logo_model = 7},
		[PILOT_KEL_SOLAAR]           = {.name = "KEL SOLAAR",           .portrait = "wipeout/textures/solar.cmp", .team = 2, .logo_model = 2},
		[PILOT_ARIAN_TETSUO]         = {.name = "ARIAN TETSUO",         .portrait = "wipeout/textures/arian.cmp", .team = 2, .logo_model = 5},
		[PILOT_SOFIA_DE_LA_RENTE]    = {.name = "SOFIA DE LA RENTE",    .portrait = "wipeout/textures/sophi.cmp", .team = 3, .logo_model = 1},
		[PILOT_PAUL_JACKSON]         = {.name = "PAUL JACKSON",         .portrait = "wipeout/textures/paul.cmp",  .team = 3, .logo_model = 3},
#if PHYSIX_RACES
		[PILOT_MAYA_DIRAC]           = {.name = "MAYA DIRAC",           .portrait = "wipeout/textures/dekka.cmp", .team = 4, .logo_model = 0},
		[PILOT_KAI_PLANCK]           = {.name = "KAI PLANCK",           .portrait = "wipeout/textures/chang.cmp", .team = 4, .logo_model = 4},
#endif
		// GRID_12: the third seats. The names are this fork's, invented (the
		// 1995 game has two pilots a team). No portrait or logo of their own:
		// each borrows its team's first pilot's. Under WipEout 3's hulls they fly
		// the paired team's ship and take its name (ship_pilot_name).
		[PILOT_THIRD_AG_SYSTEMS]     = {.name = "KENJI MORI",           .portrait = "wipeout/textures/dekka.cmp", .team = 0, .logo_model = 0},
		[PILOT_THIRD_AURICOM]        = {.name = "DANA WHITLOCK",        .portrait = "wipeout/textures/arial.cmp", .team = 1, .logo_model = 6},
		[PILOT_THIRD_QIREX]          = {.name = "IRINA VOLKOVA",        .portrait = "wipeout/textures/solar.cmp", .team = 2, .logo_model = 2},
		[PILOT_THIRD_FEISAR]         = {.name = "LUC MARCHETTI",        .portrait = "wipeout/textures/sophi.cmp", .team = 3, .logo_model = 1},
	},

#if PHYSIX_RACES
	.ship_model_to_pilot = {6, 4, 7, 1, 5, 2, 3, 0, 8, 9},
	.race_points_for_rank = {9, 7, 5, 3, 2, 1, 0, 0, 0, 0},
#else
	.ship_model_to_pilot = {6, 4, 7, 1, 5, 2, 3, 0},
	.race_points_for_rank = {9, 7, 5, 3, 2, 1, 0, 0},
#endif
	// GRID_12: a 12-ship race pays one place deeper, the podium as before,
	// so a series that mixes 8 and 12-ship rounds is on one scale.
	.race_points_for_rank_12 = {9, 7, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0},

	// SHIP ATTRIBUTES
	//               TEAM 1   TEAM 2   TEAM 3   TEAM 4
	// Acceleration:    ***    *****       **     ****
	//    Top Speed:   ****       **     ****      ***
	//       Armour:  *****      ***     ****       **
	//    Turn Rate:     **     ****      ***    *****

	.teams = {
		[TEAM_AG_SYSTEMS] = {
			.name = "AG SYSTEMS",
			.logo_model = 2,
			.pilots = {0, 1, PILOT_THIRD_AG_SYSTEMS},
			.attributes = {
				[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  790, .resistance = 140, .turn_rate = TURN_ACCEL(160), .turn_rate_max = TURN_VEL(2560), .skid = 12},
				[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1200, .resistance = 140, .turn_rate = TURN_ACCEL(160), .turn_rate_max = TURN_VEL(2560), .skid = 10},
			},
		},
		[TEAM_AURICOM] = {
			.name = "AURICOM",
			.logo_model = 3,
			.pilots = {2, 3, PILOT_THIRD_AURICOM},
			.attributes = {
				[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  850, .resistance = 134, .turn_rate = TURN_ACCEL(140), .turn_rate_max = TURN_VEL(1920), .skid = 20},
				[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1400, .resistance = 140, .turn_rate = TURN_ACCEL(120), .turn_rate_max = TURN_VEL(1920), .skid = 14},
			},
		},
		[TEAM_QIREX] = {
			.name = "QIREX",
			.logo_model = 1,
			.pilots = {4, 5, PILOT_THIRD_QIREX},
			.attributes = {
				[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  850, .resistance = 140, .turn_rate = TURN_ACCEL(120), .turn_rate_max = TURN_VEL(1920), .skid = 24},
				[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1400, .resistance = 130, .turn_rate = TURN_ACCEL(140), .turn_rate_max = TURN_VEL(1920), .skid = 16},
			},
		},
		[TEAM_FEISAR] = {
			.name = "FEISAR",
			.logo_model = 0,
			.pilots = {6, 7, PILOT_THIRD_FEISAR},
			.attributes = {
				[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  790, .resistance = 134, .turn_rate = TURN_ACCEL(180), .turn_rate_max = TURN_VEL(2560), .skid = 12},
				[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1200, .resistance = 130, .turn_rate = TURN_ACCEL(180), .turn_rate_max = TURN_VEL(2560), .skid =  8},
			},
		},
#if PHYSIX_RACES
		[TEAM_PHYSIX] = {
			.name = "PHYSIX",
			.logo_model = 2,
			.pilots = {8, 9},
			.attributes = {
				[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  790, .resistance = 140, .turn_rate = TURN_ACCEL(160), .turn_rate_max = TURN_VEL(2560), .skid = 12},
				[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1200, .resistance = 140, .turn_rate = TURN_ACCEL(160), .turn_rate_max = TURN_VEL(2560), .skid = 10},
			},
		},
#endif
	},

	.ai_settings = {
		[RACE_CLASS_VENOM] = {
			{.thrust_max = 2550, .thrust_magnitude = 44},
			{.thrust_max = 2600, .thrust_magnitude = 45},
			{.thrust_max = 2630, .thrust_magnitude = 45},
			{.thrust_max = 2660, .thrust_magnitude = 46},
			{.thrust_max = 2700, .thrust_magnitude = 47},
			{.thrust_max = 2720, .thrust_magnitude = 48},
			{.thrust_max = 2750, .thrust_magnitude = 49},
#if PHYSIX_RACES
			{.thrust_max = 2770, .thrust_magnitude = 50},
			{.thrust_max = 2790, .thrust_magnitude = 51},
#endif
		},
		[RACE_CLASS_RAPIER] = {
			{.thrust_max = 3750, .thrust_magnitude = 50},
			{.thrust_max = 3780, .thrust_magnitude = 53},
			{.thrust_max = 3800, .thrust_magnitude = 55},
			{.thrust_max = 3850, .thrust_magnitude = 57},
			{.thrust_max = 3900, .thrust_magnitude = 60},
			{.thrust_max = 3950, .thrust_magnitude = 62},
			{.thrust_max = 4000, .thrust_magnitude = 65},
#if PHYSIX_RACES
			{.thrust_max = 4050, .thrust_magnitude = 67},
			{.thrust_max = 4100, .thrust_magnitude = 69},
#endif
		},
	},

	.circuts = {
		[CIRCUT_ALTIMA_VII] = {
			.name = "ALTIMA VII",
			.is_bonus_circut = false,
			// The second photoreal circuit (ALTIMA_REMASTER.md, 9 Oct).
			.has_content_pack = true,
			.settings = {
				[RACE_CLASS_VENOM]  = {.path = "wipeout/track02/", .start_line_pos = 27, .behind_speed = 300, .spread_base = 80, .spread_factor = 20, .sky_y_offset = -2520},
				[RACE_CLASS_RAPIER] = {.path = "wipeout/track03/", .start_line_pos = 27, .behind_speed = 500, .spread_base = 80, .spread_factor = 11, .sky_y_offset = -1930},
			}
		},
		[CIRCUT_KARBONIS_V] = {
			.name = "KARBONIS V",
			.is_bonus_circut = false,
			// The fifth photoreal circuit (KARBONIS_REMASTER.md, 12 Oct).
			.has_content_pack = true,
			.settings = {
				[RACE_CLASS_VENOM]  = {.path = "wipeout/track04/", .start_line_pos = 16, .behind_speed = 200, .spread_base = 10, .spread_factor =  8, .sky_y_offset = -5000},
				[RACE_CLASS_RAPIER] = {.path = "wipeout/track05/", .start_line_pos = 16, .behind_speed = 500, .spread_base = 10, .spread_factor =  8, .sky_y_offset = -5000},
			}
		},
		[CIRCUT_TERRAMAX] = {
			.name = "TERRAMAX",
			.is_bonus_circut = false,
			// The fourth photoreal circuit (TERRAMAX_REMASTER.md, 11 Oct).
			.has_content_pack = true,
			.settings = {
				[RACE_CLASS_VENOM]  = {.path = "wipeout/track01/", .start_line_pos = 27, .behind_speed = 350, .spread_base = 60, .spread_factor = 11, .sky_y_offset =  -820},
				[RACE_CLASS_RAPIER] = {.path = "wipeout/track06/", .start_line_pos = 27, .behind_speed = 500, .spread_base = 10, .spread_factor =  8, .sky_y_offset =     0},
			}
		},
		[CIRCUT_KORODERA] = {
			.name = "KORODERA",
			.is_bonus_circut = false,
			// The third photoreal circuit (KORODERA_REMASTER.md, 11 Oct).
			.has_content_pack = true,
			.settings = {
				[RACE_CLASS_VENOM]  = {.path = "wipeout/track12/", .start_line_pos = 16, .behind_speed = 450, .spread_base = 40, .spread_factor = 11, .sky_y_offset = -2120},
				[RACE_CLASS_RAPIER] = {.path = "wipeout/track07/", .start_line_pos = 16, .behind_speed = 500, .spread_base = 30, .spread_factor = 11, .sky_y_offset = -2260},
			}
		},
		[CIRCUT_ARRIDOS_IV] = {
			.name = "ARRIDOS IV",
			.is_bonus_circut = false,
			// The first circuit with a photoreal pack - PHOTOREAL.md's slice
			// circuit. Circuits without one stay stock under REMASTER.
			.has_content_pack = true,
			.settings = {
				[RACE_CLASS_VENOM]  = {.path = "wipeout/track08/", .start_line_pos = 16, .behind_speed = 350, .spread_base = 80, .spread_factor = 15, .sky_y_offset =   -40},
				[RACE_CLASS_RAPIER] = {.path = "wipeout/track11/", .start_line_pos = 16, .behind_speed = 450, .spread_base = 30, .spread_factor = 11, .sky_y_offset =  -240},
			}
		},
		[CIRCUT_SILVERSTREAM] = {
			.name = "SILVERSTREAM",
			.is_bonus_circut = false,
			.has_content_pack = true,
			.settings = {
				[RACE_CLASS_VENOM]  = {.path = "wipeout/track09/", .start_line_pos = 16, .behind_speed = 150, .spread_base = 10, .spread_factor =  8, .sky_y_offset = -2700},
				[RACE_CLASS_RAPIER] = {.path = "wipeout/track13/", .start_line_pos = 16, .behind_speed = 150, .spread_base = 10, .spread_factor =  8, .sky_y_offset = -2700},
			}
		},
		[CIRCUT_FIRESTAR] = {
			.name = "FIRESTAR",
			.is_bonus_circut = true,
			.has_content_pack = true,
			.settings = {
				[RACE_CLASS_VENOM]  = {.path = "wipeout/track10/", .start_line_pos = 27, .behind_speed = 200, .spread_base = 40, .spread_factor = 11, .sky_y_offset =     0},
				[RACE_CLASS_RAPIER] = {.path = "wipeout/track14/", .start_line_pos = 27, .behind_speed = 500, .spread_base = 40, .spread_factor = 11, .sky_y_offset =     0},
			}
		},
	},
	.music = {
		{.path = "wipeout/music/track01.qoa", .name = "CAIRODROME"},
		{.path = "wipeout/music/track02.qoa", .name = "CARDINAL DANCER"},
		{.path = "wipeout/music/track03.qoa", .name = "COLD COMFORT"},
		{.path = "wipeout/music/track04.qoa", .name = "DOH T"},
		{.path = "wipeout/music/track05.qoa", .name = "MESSIJ"},
		{.path = "wipeout/music/track06.qoa", .name = "OPERATIQUE"},
		{.path = "wipeout/music/track07.qoa", .name = "TENTATIVE"},
		{.path = "wipeout/music/track08.qoa", .name = "TRANCEVAAL"},
		{.path = "wipeout/music/track09.qoa", .name = "AFRO RIDE"},
		{.path = "wipeout/music/track10.qoa", .name = "CHEMICAL BEATS"},
		{.path = "wipeout/music/track11.qoa", .name = "WIPEOUT"},
	},
	.credits = {
		"#MANAGING DIRECTORS",
			"IAN HETHERINGTON",
			"JONATHAN ELLIS",
		"#DIRECTOR OF DEVELOPMENT",
			"JOHN WHITE",
		"#PRODUCERS",
			"DOMINIC MALLINSON",
			"ANDY YELLAND",
		"#PRODUCT MANAGER",
			"SUE CAMPBELL",
		"#GAME DESIGNER",
			"NICK BURCOMBE",
			"",
			"",
		"#PLAYSTATION VERSION",
		"#PROGRAMMERS",
			"DAVE ROSE",
			"ROB SMITH",
			"JASON DENTON",
			"STEWART SOCKETT",
		"#ORIGINAL ARTISTS",
			"NICKY CARUS WESTCOTT",
			"LAURA GRIEVE",
			"LOUISE SMITH",
			"DARREN DOUGLAS",
			"POL SIGERSON",
		"#INTRO SEQUENCE",
			"LEE CARUS WESTCOTT",
		"#CONCEPTUAL ARTIST",
			"JIM BOWERS",
		"#ADDITIONAL GRAPHIC DESIGN",
			"THE DESIGNERS REPUBLIC",
		"#MUSIC",
			"ORBITAL",
			"CHEMICAL BROTHERS",
			"LEFTFIELD",
			"COLD STORAGE",
		"#SOUND EFFECTS",
			"TIM WRIGHT",
		"#MANUAL WRITTEN BY",
			"DAMON FAIRCLOUGH",
			"NICK BURCOMBE",
		"#PACKAGING DESIGN",
			"THE DESIGNERS REPUBLIC",
			"KEITH HOPWOOD",
			"",
			"",
		"#PC VERSION",
		"#PROGRAMMERS",
			"ANDY YELLAND",
			"ANDY SATTERTHWAITE",
			"DAVE SMITH",
			"MARK KELLY",
			"JED ADAMS",
			"STEVE WARD",
			"CHRIS EDEN",
			"SALIM SIWANI",
		"#SOUND PROGRAMMING",
			"ANDY CROWLEY",
		"#MOVIE PROGRAMMING",
			"MIKE ANTHONY",
		"#CONVERSION ARTISTS",
			"JOHN DWYER",
			"GARY BURLEY",
			"",
			"",
		"#ATI 3D RAGE VERSION",
		"#PRODUCER",
			"BILL ALLEN",
		"#DEVELOPED BY",
		"#BROADSWORD INTERACTIVE LTD",
			"STEPHEN ROSE",
			"JOHN JONES STEELE",
			"",
			"",
		"#2023 REWRITE",
			"PHOBOSLAB",
			"DOMINIC SZABLEWSKI",
			"",
			"",
		"#DEVELOPMENT SECRETARY",
			"JENNIFER REES",
			"",
			"",
		"#QUALITY ASSURANCE",
			"STUART ALLEN",
			"CHRIS GRAHAM",
			"THOMAS REES",
			"BRIAN WALSH",
			"CARL BERRY",
			"MARK INMAN",
			"PAUL TWEEDLE",
			"ANTHONY CROSS",
			"EDWARD HAY",
			"ROB WOLFE",
			"",
			"",
		"#SPECIAL THANKS TO",
			"THE HACKERS TEAM MGM",
			"SOFTIMAGE",
			"SGI",
			"GLEN OCONNELL",
			"JOANNE GALVIN",
			"ALL AT PSYGNOSIS",
	},
	.congratulations = {
		.venom = {
			"#WELL DONE",
			"",
			"VENOM CLASS",
			"",
			"COMPETENCE ACHIEVED",
			"",
			"YOU HAVE NOW QUALIFIED",
			"",
			"FOR THE ULTRA FAST",
			"",
			"RAPIER CLASS",
			"",
			"WE RECOMMEND YOU",
			"",
			"SAVE YOUR CURRENT GAME",
		},
		.venom_all_circuts = {
			"#AMAZING",
			"",
			"YOU HAVE COMPLETED THE FULL",
			"",
			"VENOM CLASS CHAMPIONSHIP",
			"",
			"",
			"WELL DONE",
			"",
			"YOU ARE A GREAT PILOT",
			"",
			"",
			"",
			"NOW TAKE ON THE FULL",
			"",
			"RAPIER CLASS CHAMPIONSHIP",
			"",
			"",
			"#KEEP GOING",
		},
		.rapier = {
			"#CONGRATULATIONS",
			"",
			"RAPIER CLASS",
			"",
			"COMPETENCE ACHIEVED",
			"",
			"YOU NOW HAVE ACCESS TO THE",
			"",
			"FULL VENOM AND RAPIER",
			"",
			"CHAMPIONSHIPS WITH THE ",
			"",
			"NEWLY CONSTRUCTED CIRCUIT",
			"",
			"FIRESTAR",
			"",
			"",
			"",
			"WE RECOMMEND YOU",
			"",
			"SAVE",
			"",
			"YOUR CURRENT GAME",
			"",
			"",
			"#GOOD LUCK",
		},
		.rapier_all_circuts = {
			"#AWESOME",
			"",
			"YOU HAVE BEATEN",
			"#WIPEOUT",
			"",
			"YOU ARE A TRULY",
			"",
			"AMAZING PILOT",
			"",
			"",
			"",
			"#CONGRATULATIONS",
			"",
			"",
			"",
			"",
			"#A BIG THANKS",
			"",
			"FROM ALL OF US ON THE TEAM",
			"",
			"LOOK OUT FOR",
			"#WIPEOUT II",
			"",
			"COMING SOON",
		},
	}
};

// save.dat integrity
//
// The loader migrates by prefix, which is what makes appending a field to
// save_t safe - and is also what made a truncated file invisible, because a
// short save and a damaged one look identical. file_store() now writes
// atomically so a tear cannot be produced at all; this footer is the other
// half, so a file damaged some other way is detected rather than half-applied.
//
// It sits at the END of the file, after the struct, so it keeps working
// unchanged as save_t grows - the loader reads the last bytes and works
// backwards. A file without one is a pre-2026-08-19 save and is migrated
// exactly as before; a file with one whose checksum fails is refused.
//
// This is NOT a version number and must not become one: the append-only
// contract on save_t is what keeps old saves loading, and a version gate would
// undo it.
#define SAVE_FOOTER_MAGIC 0x74666173  // 'saft'

typedef struct {
	uint32_t magic;
	uint32_t length;    // bytes of save_t data preceding this footer
	uint32_t checksum;  // FNV-1a over exactly those bytes
} save_footer_t;

static uint32_t save_checksum(const void *bytes, uint32_t len) {
	const uint8_t *p = (const uint8_t *)bytes;
	uint32_t hash = 2166136261u;
	for (uint32_t i = 0; i < len; i++) {
		hash = (hash ^ p[i]) * 16777619u;
	}
	return hash;
}

save_t save = {
	.magic = SAVE_DATA_MAGIC,
	.is_dirty = true,

	.sfx_volume = 0.6,
	.ai_difficulty = 1,  // medium
	.music_volume = 0.5,
	.internal_roll = 0.6,
	.screen_shake = 0.5,
	.ui_scale = 0,
	.draw_stats = DRAW_STATS_OFF,
	.menu_style = 1,
	.menu_style_moved = 1,
	.weapon_cam = 1,
	.fullscreen = false,
	.screen_res = 0,
	.post_effect = 0,
	.enhanced = 0,
	.bloom = 0,
	.ssao = 0,
	.baked_ao = 0,
	.ship_lighting = 0,
	.fog = 0,
	.speed_fx = 0,
	.light_shafts = 0,
	.fixed_step = 0,
	.extra_weapons = 0,
	.ai_weapons = 0,
	.split_times = 0,
	.rivals = 0,
	.emissive = 0,
	.mag_cushion = 0,
	// HDR on by default (the author, 9 Oct). A save that has the field keeps its own
	// choice; one written before the field existed, and a fresh install, take
	// this. On a display with no EDR headroom the picture is the SDR one.
	.hdr_output = 1,
	.desk_lights = 1,
	.vector_light_show = 1,
	.highscores_long = {
		[0 ... PHANTOM_RECORD_TRACKS - 1] = {
			[RACE_CLASS_VENOM] = {
				{.lap_record = 99.99, .entries = {{"AGS", 440.00},{"FEI", 460.00},{"AUR", 480.00},{"QIR", 500.00},{"PIR", 520.00}}},
				{.lap_record = 99.99, .entries = {{"AGS", 550.00},{"FEI", 575.00},{"AUR", 600.00},{"QIR", 625.00},{"PIR", 650.00}}},
			},
			[RACE_CLASS_RAPIER] = {
				{.lap_record = 99.99, .entries = {{"QIR", 360.00},{"AUR", 380.00},{"AGS", 400.00},{"FEI", 420.00},{"PIR", 440.00}}},
				{.lap_record = 99.99, .entries = {{"QIR", 450.00},{"AUR", 475.00},{"AGS", 500.00},{"FEI", 525.00},{"PIR", 550.00}}},
			},
			[RACE_CLASS_PHANTOM] = {
				{.lap_record = 99.99, .entries = {{"PIR", 320.00},{"QIR", 340.00},{"AUR", 360.00},{"AGS", 380.00},{"FEI", 400.00}}},
				{.lap_record = 99.99, .entries = {{"PIR", 400.00},{"QIR", 425.00},{"AUR", 450.00},{"AGS", 475.00},{"FEI", 500.00}}},
			},
		},
	},
	.visuals = 1,
	// The cinematic camera acts under the CINEMATIC look only, so it is on
	// unless turned off there (CINEMATIC.md session 2).
	.camera_style = 1,
	// Motion blur, likewise under CINEMATIC only (CINEMATIC.md session 3).
	.motion_blur = 1,
	// The rest of the CINEMATIC page: the lens subtle and the circuit's
	// grade on; grain, paper white and deep blacks are taste, left neutral.
	.lens = 1,
	.grade = 1,
	.reflections = 2,   // SUBTLE (18 Oct)
	.wide_colour = 1,
	.cal_black = 10,    // neutral (DISPLAY CALIBRATION, 18 Oct)

	.has_rapier_class = true,  // for testing; should be false in prod
	.has_bonus_circuts = true, // for testing; should be false in prod

	.buttons = {
		[A_UP] = {INPUT_KEY_UP, INPUT_GAMEPAD_DPAD_UP},
		[A_DOWN] = {INPUT_KEY_DOWN, INPUT_GAMEPAD_DPAD_DOWN},
		[A_LEFT] = {INPUT_KEY_LEFT, INPUT_GAMEPAD_DPAD_LEFT},
		[A_RIGHT] = {INPUT_KEY_RIGHT, INPUT_GAMEPAD_DPAD_RIGHT},
		// The airbrakes on the pad's TRIGGERS (18 Oct, the author): the shoulders
		// choose weapons from the bank.
		[A_BRAKE_LEFT] = {INPUT_KEY_C, INPUT_GAMEPAD_L_TRIGGER},
		[A_BRAKE_RIGHT] = {INPUT_KEY_V, INPUT_GAMEPAD_R_TRIGGER},
		[A_THRUST] = {INPUT_KEY_X, INPUT_GAMEPAD_A},
		[A_FIRE] = {INPUT_KEY_Z, INPUT_GAMEPAD_X},
		[A_CHANGE_VIEW] = {INPUT_KEY_A, INPUT_GAMEPAD_Y},
	},
	.analog_response = 2, // Exponent for stick turn input

	// The 2097 and WipEout 3 circuits' records start beatable.
	.highscores_ext = {
		[0 ... NUM_RACE_CLASSES - 1] = {
			[0 ... HIGHSCORES_EXT_TRACKS - 1] = {
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 99.99, .entries = {{"AGS", 280.00},{"AUR", 295.00},{"QIR", 310.00},{"FEI", 325.00},{"PIR", 340.00}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 99.99, .entries = {{"FEI", 280.00},{"QIR", 295.00},{"AUR", 310.00},{"AGS", 325.00},{"PIR", 340.00}}},
			},
		},
	},
	.highscores_phantom = {
		[0 ... PHANTOM_RECORD_TRACKS - 1] = {
			[HIGHSCORE_TAB_RACE]       = {.lap_record = 99.99, .entries = {{"PIR", 240.00},{"QIR", 255.00},{"AUR", 270.00},{"AGS", 285.00},{"FEI", 300.00}}},
			[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 99.99, .entries = {{"ICA", 240.00},{"ASG", 255.00},{"G45", 270.00},{"PIR", 285.00},{"QIR", 300.00}}},
		},
	},
	.highscores_fun = {
		[0 ... PHANTOM_RECORD_TRACKS - 1] = {
			[HIGHSCORE_TAB_RACE]       = {.lap_record = 99.99, .entries = {{"ARC", 300.00},{"AGS", 315.00},{"AUR", 330.00},{"QIR", 345.00},{"FEI", 360.00}}},
			[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 99.99, .entries = {{"ARC", 300.00},{"FEI", 315.00},{"QIR", 330.00},{"AUR", 345.00},{"AGS", 360.00}}},
		},
	},
	.highscores_vplus = {
		[0 ... PHANTOM_RECORD_TRACKS - 1] = {
			[HIGHSCORE_TAB_RACE]       = {.lap_record = 99.99, .entries = {{"AGS", 265.00},{"AUR", 280.00},{"QIR", 295.00},{"FEI", 310.00},{"PIR", 325.00}}},
			[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 99.99, .entries = {{"FEI", 265.00},{"QIR", 280.00},{"AUR", 295.00},{"AGS", 310.00},{"PIR", 325.00}}},
		},
	},
	.highscores_long_vplus = {
		[0 ... PHANTOM_RECORD_TRACKS - 1] = {
			{.lap_record = 99.99, .entries = {{"AGS", 400.00},{"FEI", 420.00},{"AUR", 440.00},{"QIR", 460.00},{"PIR", 480.00}}},
			{.lap_record = 99.99, .entries = {{"AGS", 500.00},{"FEI", 525.00},{"AUR", 550.00},{"QIR", 575.00},{"PIR", 600.00}}},
		},
	},
	.highscores_4lap = {
		[0 ... PHANTOM_RECORD_TRACKS - 1] = {
			{.lap_record = 99.99, .entries = {{"QIR", 360.00},{"AUR", 380.00},{"AGS", 400.00},{"FEI", 420.00},{"PIR", 440.00}}},
			{.lap_record = 99.99, .entries = {{"PIR", 320.00},{"QIR", 340.00},{"AUR", 360.00},{"AGS", 380.00},{"FEI", 400.00}}},
		},
	},
	.menu_light = 3,
	.highscores_name = {0,0,0,0},
	.highscores = {
		[RACE_CLASS_VENOM] = {
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 85.83, .entries = {{"WIP", 254.50},{"EOU", 271.17},{"TPC", 289.50},{"NOT", 294.50},{"PSX", 314.50}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 85.83, .entries = {{"MVE", 254.50},{"ALM", 271.17},{"POL", 289.50},{"NIK", 294.50},{"DAR", 314.50}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 55.33, .entries = {{"AJY", 159.33},{"AJS", 172.67},{"DLS", 191.00},{"MAK", 207.67},{"JED", 219.33}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 55.33, .entries = {{"DAR", 159.33},{"STU", 172.67},{"MOC", 191.00},{"DOM", 207.67},{"NIK", 219.33}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 57.5, .entries = {{ "JD", 171.00},{"AJC", 189.33},{"MSA", 202.67},{ "SD", 219.33},{"TIM", 232.67}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 57.5, .entries = {{"PHO", 171.00},{"ENI", 189.33},{ "XR", 202.67},{"ISI", 219.33},{ "NG", 232.67}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 85.17, .entries = {{"POL", 251.33},{"DAR", 263.00},{"JAS", 283.00},{"ROB", 294.67},{"DJR", 314.82}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 85.17, .entries = {{"DOM", 251.33},{"DJR", 263.00},{"MPI", 283.00},{"GOC", 294.67},{"SUE", 314.82}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 80.17, .entries = {{"NIK", 236.17},{"SAL", 253.17},{"DOM", 262.33},{ "LG", 282.67},{"LNK", 298.17}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 80.17, .entries = {{"NIK", 236.17},{"ROB", 253.17},{ "AM", 262.33},{"JAS", 282.67},{"DAR", 298.17}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 61.67, .entries = {{"HAN", 182.33},{"PER", 196.33},{"FEC", 214.83},{"TPI", 228.83},{"ZZA", 244.33}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 61.67, .entries = {{ "FC", 182.33},{"SUE", 196.33},{"ROB", 214.83},{"JEN", 228.83},{ "NT", 244.33}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 63.83, .entries = {{"CAN", 195.40},{"WEH", 209.23},{"AVE", 227.90},{"ABO", 239.90},{"NUS", 240.73}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 63.83, .entries = {{"DJR", 195.40},{"NIK", 209.23},{"JAS", 227.90},{"NCW", 239.90},{"LOU", 240.73}}},
			},
		},
		[RACE_CLASS_RAPIER] = {
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 69.50, .entries = {{"AJY", 200.67},{"DLS", 213.50},{"AJS", 228.67},{"MAK", 247.67},{"JED", 263.00}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 69.50, .entries = {{"NCW", 200.67},{"LEE", 213.50},{"STU", 228.67},{"JAS", 247.67},{"ROB", 263.00}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 47.33, .entries = {{"BOR", 134.58},{"ING", 147.00},{"HIS", 162.25},{"COR", 183.08},{ "ES", 198.25}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 47.33, .entries = {{"NIK", 134.58},{"POL", 147.00},{"DAR", 162.25},{"STU", 183.08},{"ROB", 198.25}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 47.83, .entries = {{"AJS", 142.08},{"DLS", 159.42},{"MAK", 178.08},{"JED", 190.25},{"AJY", 206.58}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 47.83, .entries = {{"POL", 142.08},{"JIM", 159.42},{"TIM", 178.08},{"MOC", 190.25},{ "PC", 206.58}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 76.75, .entries = {{"DLS", 224.17},{"DJR", 237.00},{"LEE", 257.50},{"MOC", 272.83},{"MPI", 285.17}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 76.75, .entries = {{"TIM", 224.17},{"JIM", 237.00},{"NIK", 257.50},{"JAS", 272.83},{ "LG", 285.17}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 65.75, .entries = {{"MAK", 191.00},{"STU", 203.67},{"JAS", 221.83},{"ROB", 239.00},{"DOM", 254.50}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 65.75, .entries = {{ "LG", 191.00},{"LOU", 203.67},{"JIM", 221.83},{"HAN", 239.00},{ "NT", 254.50}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 59.23, .entries = {{"JED", 156.67},{"NCW", 170.33},{"LOU", 188.83},{"DAR", 201.00},{"POL", 221.50}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 59.23, .entries = {{"STU", 156.67},{"DAV", 170.33},{"DOM", 188.83},{"MOR", 201.00},{"GAN", 221.50}}},
			},
			{
				[HIGHSCORE_TAB_RACE]       = {.lap_record = 55.00, .entries = {{ "PC", 162.42},{"POL", 179.58},{"DAR", 194.75},{"DAR", 208.92},{"MSC", 224.58}}},
				[HIGHSCORE_TAB_TIME_TRIAL] = {.lap_record = 55.00, .entries = {{"THA", 162.42},{"NKS", 179.58},{"FOR", 194.75},{"PLA", 208.92},{"YIN", 224.58}}},
			}
		}
	}
};

game_t g = {.laps = 3, .num_pilots = BASE_PILOTS, .champ_pilots = BASE_PILOTS};

// THE OTHER TEAMS (game.h). The hulls are WipEout 3's own (and 2097's
// Piranha); the handling rows are THIS fork's, written in the 1995 teams'
// terms from each team's character in WipEout 3 - nothing was read off the
// disc for them. Top speed goes as thrust_max x resistance (AG 110,600,
// Auricom 113,900, Qirex 119,000, FEISAR 105,860 in Venom), turn_rate is how
// fast the turn builds, turn_rate_max how hard it can turn, and skid how long
// the ship keeps sliding the way it was going.
//   ASSEGAI    the lightest and most agile: turns hardest, grips, slowest flat out
//   GOTEKI 45  the all-rounder, between the four
//   PIRANHA    perfect (the author, 6 Nov: "give piranha perfect stats both 2097 and
//              wipeout 3") - the best of every row here: the fastest, and
//              Assegai's turning and grip. One row serves both its hulls.
//   ICARAS     nearly Piranha's speed and quick to turn, but it slides
static const extra_team_t extra_teams[NUM_EXTRA_TEAMS] = {
	[TEAM_ASSEGAI - NUM_TEAMS] = {
		.name = "ASSEGAI", .slot_team = TEAM_AG_SYSTEMS, .wo3_hull = 2, .xl_hull = -1,
		.attributes = {
			[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  780, .resistance = 132, .turn_rate = TURN_ACCEL(200), .turn_rate_max = TURN_VEL(2720), .skid = 10},
			[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1180, .resistance = 130, .turn_rate = TURN_ACCEL(200), .turn_rate_max = TURN_VEL(2720), .skid =  7},
		},
	},
	[TEAM_GOTEKI - NUM_TEAMS] = {
		.name = "GOTEKI 45", .slot_team = TEAM_AURICOM, .wo3_hull = 1, .xl_hull = -1,
		.attributes = {
			[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  820, .resistance = 138, .turn_rate = TURN_ACCEL(150), .turn_rate_max = TURN_VEL(2240), .skid = 16},
			[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1300, .resistance = 136, .turn_rate = TURN_ACCEL(150), .turn_rate_max = TURN_VEL(2240), .skid = 12},
		},
	},
	[TEAM_PIRANHA - NUM_TEAMS] = {
		.name = "PIRANHA", .slot_team = TEAM_QIREX, .wo3_hull = 3, .xl_hull = XL_HULL_PIRANHA,
		.attributes = {
			[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  880, .resistance = 142, .turn_rate = TURN_ACCEL(200), .turn_rate_max = TURN_VEL(2720), .skid = 10},
			[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1450, .resistance = 142, .turn_rate = TURN_ACCEL(200), .turn_rate_max = TURN_VEL(2720), .skid =  7},
		},
	},
	[TEAM_ICARAS - NUM_TEAMS] = {
		.name = "ICARAS", .slot_team = TEAM_FEISAR, .wo3_hull = 0, .xl_hull = -1,
		.attributes = {
			[RACE_CLASS_VENOM]  = {.mass = 150, .thrust_max =  870, .resistance = 140, .turn_rate = TURN_ACCEL(170), .turn_rate_max = TURN_VEL(2400), .skid = 22},
			[RACE_CLASS_RAPIER] = {.mass = 150, .thrust_max = 1420, .resistance = 134, .turn_rate = TURN_ACCEL(170), .turn_rate_max = TURN_VEL(2400), .skid = 15},
		},
	},
};

static const extra_team_t *extra_team(int ship_team) {
	return (ship_team >= NUM_TEAMS && ship_team < NUM_SHIP_TEAMS) ? &extra_teams[ship_team - NUM_TEAMS] : NULL;
}

const char *team_name(int ship_team) {
	const extra_team_t *e = extra_team(ship_team);
	return e ? e->name : def.teams[clamp(ship_team, 0, NUM_TEAMS - 1)].name;
}

// THE PHANTOM CLASS (6 Nov; the author: "implement phantom speed class"). WipEout
// 2097's and WipEout 3's fastest class, which the 1995 game never had. It has
// no table rows: it races Rapier's variant of each circuit with every pace
// taken PHANTOM_PACE times Rapier's - the player's thrust ceiling, the AI's
// (ship.c, ship_ai.c) and the catch-up (race.c) - so the field keeps Rapier's
// shape. Top speed goes as the thrust ceiling, so this is about a quarter
// faster than Rapier and nearly twice Venom. The steering is a little quicker
// and the grip a little higher (PHANTOM_TURN, PHANTOM_SKID), or a ship
// covering a quarter more road a second cannot make Rapier's corners. The
// numbers are this fork's: nothing was decoded from either disc.
#define PHANTOM_PACE 1.25f
#define PHANTOM_TURN 1.12f
#define PHANTOM_SKID 0.8f

// THE VENOM+ CLASS (27 Nov; the author: "an intermediate speed class - between Venom
// and Rapier. Venom+. Top speed between rapier and venom, but with Rapier
// acceleration/thrust"). Like PHANTOM it has no table rows. The PLAYER's ship
// takes its team's Rapier thrust whole - so it leaves the grid and a corner as
// a Rapier ship does - and a resistance that puts its top speed half way
// between the team's Venom and Rapier top speeds (top speed goes as
// thrust_max x resistance: ship_player.c). Steering and grip are half way
// too. It races VENOM's variant of each circuit; the rivals' rows and the
// circuit's catch-up are Venom's at VENOM_PLUS_PACE, which is the half-way
// top speed over Venom's on the rivals' own rows ((2650 + 3875) / 2 / 2650),
// and their acceleration scaled the same comes out at Rapier's (46 -> 57).
// The numbers are this fork's.
#define VENOM_PLUS_PACE 1.23f
#define VENOM_PLUS_TOP 0.5f   // where between Venom's top speed (0) and Rapier's (1)

int race_class_table(int race_class) {
	return race_class == RACE_CLASS_VENOM_PLUS ? RACE_CLASS_VENOM : clamp(race_class, 0, NUM_RACE_CLASSES - 1);
}

static const int class_order[NUM_SPEED_CLASSES] = {RACE_CLASS_VENOM, RACE_CLASS_VENOM_PLUS, RACE_CLASS_RAPIER, RACE_CLASS_PHANTOM};

int race_class_by_order(int place) {
	return class_order[clamp(place, 0, NUM_SPEED_CLASSES - 1)];
}

int race_class_order(int race_class) {
	for (int i = 0; i < NUM_SPEED_CLASSES; i++) {
		if (class_order[i] == race_class) {
			return i;
		}
	}
	return 0;
}

float race_class_pace(int race_class) {
	if (race_class == RACE_CLASS_VENOM_PLUS) {
		return VENOM_PLUS_PACE;
	}
	if (race_class != RACE_CLASS_PHANTOM) {
		return 1.0f;
	}
	float forced = autopilot_phantom_pace();
	return forced > 0 ? forced : PHANTOM_PACE;
}

const char *race_class_name(int race_class) {
	return race_class == RACE_CLASS_VENOM_PLUS ? "VENOM+ CLASS" : race_class == RACE_CLASS_PHANTOM ? "PHANTOM CLASS" : def.race_classes[race_class_table(race_class)].name;
}

const char *race_class_short(int race_class) {
	return race_class == RACE_CLASS_VENOM_PLUS ? "VENOM+" : race_class == RACE_CLASS_PHANTOM ? "PHANTOM" : race_class == RACE_CLASS_RAPIER ? "RAPIER" : "VENOM";
}

const team_attributes_t *team_attributes(int ship_team, int race_class) {
	const extra_team_t *e = extra_team(ship_team);
	int table = race_class_table(race_class);
	const team_attributes_t *row = e ? &e->attributes[table] : &def.teams[clamp(ship_team, 0, NUM_TEAMS - 1)].attributes[table];
	if (race_class == RACE_CLASS_VENOM_PLUS) {
		// Rapier's thrust, a top speed between the two (THE VENOM+ CLASS).
		const team_attributes_t *v = row;
		const team_attributes_t *r = e ? &e->attributes[RACE_CLASS_RAPIER] : &def.teams[clamp(ship_team, 0, NUM_TEAMS - 1)].attributes[RACE_CLASS_RAPIER];
		static team_attributes_t plus[NUM_SHIP_TEAMS];
		team_attributes_t *p = &plus[clamp(ship_team, 0, NUM_SHIP_TEAMS - 1)];
		float k = VENOM_PLUS_TOP;
		float top = v->thrust_max * v->resistance * (1.0f - k) + r->thrust_max * r->resistance * k;
		*p = *r;
		p->resistance = top / r->thrust_max;
		p->turn_rate = v->turn_rate + (r->turn_rate - v->turn_rate) * k;
		p->turn_rate_max = v->turn_rate_max + (r->turn_rate_max - v->turn_rate_max) * k;
		p->skid = v->skid + (r->skid - v->skid) * k;
		return p;
	}
	if (race_class != RACE_CLASS_PHANTOM) {
		return row;
	}
	// One row a ship team, made from Rapier's each time it is asked for (the
	// harness can change the pace between races).
	static team_attributes_t phantom[NUM_SHIP_TEAMS];
	team_attributes_t *p = &phantom[clamp(ship_team, 0, NUM_SHIP_TEAMS - 1)];
	*p = *row;
	p->thrust_max *= race_class_pace(race_class);
	p->turn_rate *= PHANTOM_TURN;
	p->turn_rate_max *= PHANTOM_TURN;
	p->skid *= PHANTOM_SKID;
	return p;
}

int team_slot(int ship_team) {
	const extra_team_t *e = extra_team(ship_team);
	return e ? e->slot_team : clamp(ship_team, 0, NUM_TEAMS - 1);
}

bool team_has_hull(int ship_team, int game) {
	const extra_team_t *e = extra_team(ship_team);
	if (!e) {
		return ship_team >= 0 && ship_team < NUM_TEAMS;
	}
	return game == 2 || (game == 1 && e->xl_hull >= 0);
}

int team_partner(int grid_team) {
	for (int i = 0; i < NUM_EXTRA_TEAMS; i++) {
		if (extra_teams[i].slot_team == grid_team) {
			return NUM_TEAMS + i;
		}
	}
	return -1;
}

// The hull's place in WipEout 3's archives (ship<n>.prm; the disc's order is
// Icaras, Goteki 45, Assegai, Piranha, Auricom, AG Systems, Qirex, FEISAR)
// and in 2097's terry.prm (-1: the team has no 2097 ship).
int team_wo3_hull(int ship_team) {
	static const int grid[] = {5, 4, 6, 7};
	const extra_team_t *e = extra_team(ship_team);
	return e ? e->wo3_hull : grid[(unsigned)ship_team % len(grid)];
}

int team_xl_hull(int ship_team) {
	static const int grid[] = {XL_HULL_AG, XL_HULL_AURICOM, XL_HULL_QIREX, XL_HULL_FEISAR};
	const extra_team_t *e = extra_team(ship_team);
	return e ? e->xl_hull : grid[(unsigned)ship_team % len(grid)];
}

// DYNAMIC RES's values as frame rates (0 OFF).
int game_dynamic_res_fps(int index) {
	static const int fps[6] = { 0, 60, 90, 120, 180, 240 };
	return fps[clamp(index, 0, 5)];
}



struct {
	void (*init)(void);
	void (*update)(void);
} game_scenes[] = {
	[GAME_SCENE_INTRO] = {intro_init, intro_update},
	[GAME_SCENE_TITLE] = {title_init, title_update},
	[GAME_SCENE_MAIN_MENU] = {main_menu_init, main_menu_update},
	[GAME_SCENE_RACE] = {race_init, race_update},
};

static game_scene_t scene_current = GAME_SCENE_NONE;
static game_scene_t scene_next = GAME_SCENE_NONE;
static int global_textures_len = 0;
static void *global_mem_mark = 0;

// Read save.dat into `save`, or leave the defaults standing.
//
// Split out of game_init() 2026-09-20 so it can run from main() BEFORE the
// window exists: the renderer the save names decides the window's flags and
// which video init runs, and both happen several calls before system_init().
// Everything it touches - path_userdata, temp_path, the static mem hunk,
// stdout - is ready the moment temp_path is bumped in the platform layer.
//
// Idempotent on purpose: the backends that do not call it early (sokol, null)
// still get their save, because game_init() calls it too.
//
// It must NOT do anything else the old block's neighbours did: no render_set_*
// (render_init has not run), no platform_set_fullscreen (no window), no
// seeding (platform_now() has no frequency yet). Those stay in game_init().
static bool save_was_loaded = false;   // a save.dat was read whole (save_load)

void save_load(void) {
	static bool loaded = false;
	if (loaded) {
		return;
	}
	loaded = true;

	uint32_t size;
	uint8_t *save_bytes = platform_load_userdata("save.dat", &size);
	if (save_bytes) {
		save_t *save_file = (save_t *)save_bytes;

		// A valid save carries a footer. That is the whole point: prefix
		// migration means a short file and a damaged one are otherwise
		// indistinguishable, so without a footer "is this file complete?" has
		// no answer and a torn save loads quietly as an older one.
		//
		// The footer is read from the END of the file and worked backwards, so
		// this keeps working unchanged as save_t grows.
		uint32_t payload = 0;
		bool has_footer = false;
		bool verified = false;
		save_footer_t footer = {0};

		if (size > sizeof(save_footer_t)) {
			memcpy(&footer, save_bytes + size - sizeof(save_footer_t), sizeof(footer));
			if (footer.magic == SAVE_FOOTER_MAGIC && footer.length == size - sizeof(save_footer_t)) {
				has_footer = true;
				payload = footer.length;
				verified = (save_checksum(save_bytes, payload) == footer.checksum);
			}
		}

		// Within a verified file, still migrate by PREFIX rather than demanding
		// an exact size match. Adding a field to save_t used to reject the whole
		// file and silently reset highscores, bindings, volumes and unlocks -
		// the GFXperiment branch did that five times over. Copying as far as the
		// file goes keeps everything the player had and leaves only the new
		// field at its default. See the append-only contract on save_t in
		// game.h. The footer answers "is it intact", never "is it current".
		if (!has_footer) {
			printf("save.dat has no integrity footer - it predates 2026-08-19, or it is truncated.\n");
			printf("save.dat: refusing it and starting from defaults. A fresh one is written on the next change.\n");
		}
		else if (!verified) {
			printf("save.dat is CORRUPT: checksum %08x over %d bytes, stored %08x\n",
				save_checksum(save_bytes, payload), payload, footer.checksum);
			printf("save.dat: refusing it and starting from defaults.\n");
		}
		else if (payload >= sizeof(save.magic) && save_file->magic == SAVE_DATA_MAGIC) {
			uint32_t copy = min(payload, (uint32_t)sizeof(save_t));
			memcpy(&save, save_file, copy);
			if (copy < sizeof(save_t)) {
				printf("load save data success (migrated %d of %d bytes)\n", copy, (int)sizeof(save_t));
			}
			else {
				printf("load save data success\n");
			}
			save.is_dirty = false;
			save_was_loaded = true;
			// MODERN menus became the default on 15 Nov: a save from before is
			// moved to them once.
			// (A file that stops short of the flag keeps this build's default
			// for it, which is "moved": such a file has not been.)
			if (copy < offsetof(save_t, menu_style_moved) + sizeof(save.menu_style_moved)) {
				save.menu_style_moved = 0;
			}
			if (!save.menu_style_moved) {
				save.menu_style = 1;
				save.menu_style_moved = 1;
				save.is_dirty = true;
			}
		}
		else {
			printf("unexpected size/magic for save data\n");
		}
		mem_temp_free(save_bytes);
	}

	// THE PORTABLE APP'S FIRST RUN (27 Nov, the author): with no save to load, the
	// app packed by tools/make_portable_app.sh opens on the Metal renderer, the
	// CINEMATIC look and fullscreen - what it is handed to someone to show -
	// where the game's own defaults are OpenGL, STOCK and a window. Only then:
	// once a save exists the choice is the player's, and the bare binary in
	// build-xcode/ keeps the game's defaults.
	if (!save_was_loaded && platform_is_portable()) {
		save.renderer = RENDER_BACKEND_METAL;
		save.remaster = 2;
		save.fullscreen = true;
		printf("portable: no save, starting on Metal, CINEMATIC, fullscreen\n");
	}

	// The backend, and only the backend, is resolved here: the window is created
	// from it, several calls before render_init() exists to be told anything
	// else. Every other save-driven setting waits for game_init().
	int forced = autopilot_renderer();
	if (forced >= 0) {
		save.renderer = forced;
	}
	render_select_backend(save.renderer == RENDER_BACKEND_METAL ? RENDER_BACKEND_METAL : RENDER_BACKEND_GL);
	printf("renderer: %s\n", render_backend_name());
	// HDR is a window property as well, so it is resolved here too.
	platform_set_hdr_output(save.hdr_output != 0);
}

float game_frame_cap_hz(int index) {
	static const float hz[] = { 0.0f, 120.0f, 80.0f, 60.0f, 180.0f, 240.0f };
	return (index > 0 && index < (int)len(hz)) ? hz[index] : 0.0f;
}

// RESOLUTION: the display mode a Metal fullscreen race is played in.
void game_apply_output_res(void) {
	static const int sizes[5][2] = { {0, 0}, {1920, 1080}, {1280, 720}, {1024, 576}, {960, 540} };
	int i = render_backend() == RENDER_BACKEND_METAL ? clamp(save.output_res, 0, 4) : 0;
	// WIPEOUT_OUTPUT_SIZE=WxH (harness): any size a display lists, so the mode
	// switch can be tested on a screen that lacks the menu's.
	int w = sizes[i][0], h = sizes[i][1];
	const char *forced = getenv("WIPEOUT_OUTPUT_SIZE");
	if (forced) {
		sscanf(forced, "%dx%d", &w, &h);
	}
	platform_set_output_resolution(w, h);
}

void game_init(void) {
	save_load();   // already done from main() under SDL2; a no-op there

	// PARKED AND WEEDED (15 Nov; the author: "park the old menus", "upscaler should
	// be auto"): the 1995 menus are no longer a choice, the upscaler is AUTO,
	// and TAA - which needed the NATIVE upscaler - is FXAA. Whatever an older
	// save carries. The harness's own overrides come after (its menu walk and
	// the fast suite still pin the 1995 menus).
	save.menu_style = 1;
	save.upscaler = 0;
	// The second weeding, the same day (the author: "Yes, weed them"): each of these
	// had one value that is simply better or was never changed. COCKPIT ROLL,
	// BAKED SHADING and the Enhanced effect switches keep what the save holds
	// (EFFECTS PRESET still sets the last two).
	save.antialiasing = 1;     // FXAA; the photoreal tiers only ever took it
	save.fixed_step = 1;       // SIMULATION: FIXED 240HZ
	save.hull_fix = 1;         // HULL IN WALLS: FIXED
	save.night_lights = 2;     // NIGHT LIGHTS: BOTH (F5 still cycles in a race)
	save.billboard_cam = 1;    // CINEMATIC only, as before
	save.weapon_cam = 1;
	save.grain = 0;
	save.grade = 1;
	save.wide_colour = 1;
	save.screen_res = 0;       // no SUPERSAMPLING or RETRO PIXELS

	autopilot_apply_save_overrides();

	game_apply_output_res();
	platform_set_fullscreen(save.fullscreen);
	platform_set_frame_cap(game_frame_cap_hz(save.frame_cap));
	render_set_antialiasing(save.antialiasing);
	// The harness keeps the old rows unless a recipe asks for VISUALS, so a
	// reel, a timedemo or the fast suite races what it always raced.
	if (getenv("WIPEOUT_AUTOPILOT") && !getenv("WIPEOUT_VISUALS")) {
		render_set_render_scale(save.render_scale);
	}
	else {
		render_set_visuals(save.visuals);
	}
	render_set_dynamic_sharpen(save.dynamic_sharpen != 0);
	render_set_dynamic_resolution(game_dynamic_res_fps(save.dynamic_res));
	render_set_motion_blur(save.motion_blur);
	render_set_cinematic_look(save.lens, save.grain, save.grade, save.paper_white, save.deep_blacks, save.reflections, save.wide_colour);
	render_set_vector_look(save.vector_look);
	game_apply_calibration();
	// The GRAPHICS page's UPSCALER, unless the harness forced one.
	if (save.upscaler >= 1 && save.upscaler <= 3 && !getenv("WIPEOUT_RECON")) {
		render_set_reconstruction(save.upscaler == 1 ? RENDER_RECON_NATIVE : save.upscaler == 2 ? RENDER_RECON_SPATIAL : RENDER_RECON_TEMPORAL);
	}
	render_set_remaster(save.remaster != 0);
	render_set_cinematic(save.remaster == 2);
	render_set_resolution(save.screen_res);
	render_set_post_effect(save.post_effect);
	render_set_enhanced(save.enhanced);
	render_set_bloom(save.bloom);
	render_set_ssao(save.ssao);
	render_set_ship_lighting(save.ship_lighting);
	render_set_fog(save.fog);
	render_set_speed_fx(save.speed_fx);
	render_set_light_shafts(save.light_shafts);
	render_set_emissive(save.emissive);
	system_set_fixed_step(save.fixed_step);

	// The game's own generator, not libc rand(): the system moves rand() under
	// us (Apple's GL driver on the first glGenerateMipmap, a MetalFX scaler on
	// creation), and the audio thread used to draw from it. See utils.h.
	int seed = autopilot_seed();
	game_rand_seed(seed >= 0 ? (uint32_t)seed : (uint32_t)(platform_now() * 100));
	
	ui_load();
	sfx_load();
	psx_reverb_init(44100.0f);
	hud_load();
	ships_load();
	droid_load();
	particles_load();
	weapons_load();

	global_textures_len = render_textures_len();
	global_mem_mark = mem_mark();

	sfx_music_mode(SFX_MUSIC_PAUSED);
	if (getenv("WIPEOUT_VIBE_SURVEY")) {
		sfx_vibe_survey();
		exit(0);
	}
	sfx_music_play(rand_cosmetic_int(0, sfx_music_count()));


	// System binds; always fixed
	// Keyboard
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_UP, A_MENU_UP);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_DOWN, A_MENU_DOWN);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_LEFT, A_MENU_LEFT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_RIGHT, A_MENU_RIGHT);

	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_W, A_MENU_UP);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_S, A_MENU_DOWN);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_A, A_MENU_LEFT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_D, A_MENU_RIGHT);

	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_K, A_MENU_UP);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_J, A_MENU_DOWN);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_H, A_MENU_LEFT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_L, A_MENU_RIGHT);

	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_BACKSPACE, A_MENU_BACK);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_C, A_MENU_BACK);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_V, A_MENU_BACK);

	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_X, A_MENU_SELECT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_RETURN, A_MENU_START);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_ESCAPE, A_MENU_QUIT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_F2, A_RECONSTRUCTION);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_F1, A_REMASTER);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_F3, A_SUN_PRESET);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_F4, A_HDR_COMPARE);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_F5, A_NIGHT_LIGHTS);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_F6, A_VECTOR_LOOK);
#if !FRAMEGEN_PARKED
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_F7, A_FRAMEGEN);
#endif
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_R, A_REWIND);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_SELECT, A_REWIND);
	// The weapon bank's selection: the shoulders and Q / E. (The triggers
	// were the time of day until 18 Oct; it is the pause menu's now.)
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_L_SHOULDER, A_WEAPON_PREV);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_R_SHOULDER, A_WEAPON_NEXT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_Q, A_WEAPON_PREV);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_E, A_WEAPON_NEXT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_KEY_B, A_LOOK_BACK);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_R_STICK_PRESS, A_LOOK_BACK);

	// Gamepad
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_DPAD_UP, A_MENU_UP);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_DPAD_DOWN, A_MENU_DOWN);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_DPAD_LEFT, A_MENU_LEFT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_DPAD_RIGHT, A_MENU_RIGHT);

	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_L_STICK_UP, A_MENU_UP);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_L_STICK_DOWN, A_MENU_DOWN);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_L_STICK_LEFT, A_MENU_LEFT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_L_STICK_RIGHT, A_MENU_RIGHT);

	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_X, A_MENU_BACK);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_B, A_MENU_BACK);

	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_A, A_MENU_SELECT);
	input_bind(INPUT_LAYER_SYSTEM, INPUT_GAMEPAD_START, A_MENU_START);
	

	// User defined, loaded from the save struct
	game_bind_user_controls();


	if (autopilot_benchmark_boot() >= 0) {
		race_benchmark_start(autopilot_benchmark_boot() != 0);
		return;
	}
	game_set_scene(GAME_SCENE_INTRO);
}

// The player's own bindings (save.buttons), and two things around them
// (18 Oct, the author):
// - THE AIRBRAKES MOVE TO THE TRIGGERS, once: a save from before with them on
//   the pad's shoulders - the old default - has them moved, because the
//   shoulders choose weapons from the bank now.
// - THE STICK AND THE D-PAD BOTH STEER: each steering direction's pad
//   binding brings its companion with it (d-pad left with stick left, and so
//   on), unless the player has put that companion on something else. The
//   input layer lets several buttons drive one action, the first pressed
//   owning it until released, so either can be used live.
// DISPLAY CALIBRATION (VIDEO page, 18 Oct; the author: for an OLED television, "a
// menu item that allows proper setting of the gamma & whitepoint ... where you
// find the point an item is just visible at the top and bottom end").
const float game_cal_peaks[GAME_CAL_PEAKS] = {0.0f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f, 12.0f};

float game_cal_black_gamma(int level) {
	return 1.0f + (10 - clamp(level, 0, 20)) * 0.04f;
}

void game_apply_calibration(void) {
	render_set_calibration(game_cal_black_gamma(save.cal_black), game_cal_peaks[clamp(save.cal_peak, 0, GAME_CAL_PEAKS - 1)]);
}

void game_bind_user_controls(void) {
	if (!save.brakes_on_triggers) {
		if (save.buttons[A_BRAKE_LEFT][1] == INPUT_GAMEPAD_L_SHOULDER) {
			save.buttons[A_BRAKE_LEFT][1] = INPUT_GAMEPAD_L_TRIGGER;
		}
		if (save.buttons[A_BRAKE_RIGHT][1] == INPUT_GAMEPAD_R_SHOULDER) {
			save.buttons[A_BRAKE_RIGHT][1] = INPUT_GAMEPAD_R_TRIGGER;
		}
		save.brakes_on_triggers = 1;
		save.is_dirty = true;
	}
	for (int action = 0; action < len(save.buttons); action++) {
		if (save.buttons[action][0] != INPUT_INVALID) {
			input_bind(INPUT_LAYER_USER, save.buttons[action][0], action);
		}
		if (save.buttons[action][1] != INPUT_INVALID) {
			input_bind(INPUT_LAYER_USER, save.buttons[action][1], action);
		}
	}
	static const struct { button_t dpad, stick; } pairs[] = {
		{ INPUT_GAMEPAD_DPAD_UP, INPUT_GAMEPAD_L_STICK_UP },
		{ INPUT_GAMEPAD_DPAD_DOWN, INPUT_GAMEPAD_L_STICK_DOWN },
		{ INPUT_GAMEPAD_DPAD_LEFT, INPUT_GAMEPAD_L_STICK_LEFT },
		{ INPUT_GAMEPAD_DPAD_RIGHT, INPUT_GAMEPAD_L_STICK_RIGHT },
	};
	const int steer[4] = { A_UP, A_DOWN, A_LEFT, A_RIGHT };
	for (int i = 0; i < 4; i++) {
		button_t b = save.buttons[steer[i]][1];
		for (int p = 0; p < 4; p++) {
			button_t other = b == pairs[p].dpad ? pairs[p].stick : b == pairs[p].stick ? pairs[p].dpad : INPUT_INVALID;
			if (other == INPUT_INVALID) {
				continue;
			}
			bool taken = false;
			for (int a = 0; a < len(save.buttons); a++) {
				taken = taken || (a != steer[i] && save.buttons[a][1] == other);
			}
			if (!taken) {
				input_bind(INPUT_LAYER_USER, other, steer[i]);
			}
		}
	}
}

// RUMBLE (17 Oct; for young players): hits, landings, boost pads,
// wall scrapes, firing, the start - each a burst on the pad's two motors, the
// low one heavy, the high one buzzing. Not during a replay, which nobody is
// driving.
void game_rumble(float low, float high, float seconds) {
	if (!save.rumble || race_replay_playing()) {
		return;
	}
	platform_rumble(low, high, seconds);
}

void game_set_scene(game_scene_t scene) {
	sfx_reset();
	// 2097 TRACK: the game's own hulls and samples back before the scene's
	// memory is reset - a 2097 race's hulls live in it, and the main menu
	// writes into every ship's model (ships_reset_exhaust_plumes). The race
	// that follows asks for 2097's again if it wants them. The music carries
	// on until the main menu, which switches it back.
	ships_set_hulls(NULL, NULL, -1, NULL, 0);
	sfx_use_xl_samples(false);
	sfx_use_wo3_voices(false);
	// Neither of these is reset anywhere else, and both are read outside the
	// race: the menu models are projected with g_camera_fov_offset, and the
	// reverb runs on the final mix whatever scene is up. Leave a race from
	// inside a tunnel on a boost and the menu arrived wide-angled and echoing.
	psx_reverb_set_mix(0.0f, 1.0f);
	psx_reverb_flush();
	camera_reset_boost_fov();
	scene_next = scene;
}

void game_reset_championship(void) {
	g.champ_pilots = BASE_PILOTS;
	for (int i = 0; i < MAX_PILOTS; i++) {
		g.championship_ranks[i].points = 0;
		g.championship_ranks[i].pilot = i;
	}
	g.lives = NUM_LIVES;
}

// The loading screen: black, the circuit's name, LOADING under it.
static void game_draw_loading(const char *name) {
	render_set_view_2d();
	render_push_2d(vec2i(0, 0), render_size(), rgba(0, 0, 0, 255), RENDER_NO_TEXTURE);
	ui_draw_text_centered(name, ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, -8)), UI_SIZE_12, UI_COLOR_DEFAULT);
	ui_draw_text_centered("LOADING", ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, 10)), UI_SIZE_8, UI_COLOR_ACCENT);
}

void game_update(void) {
	double frame_start_time = platform_now();
	ui_clash_frame(autopilot_text_clash());

	// UI SCALE: 0 is AUTO from the window height; any other value is the
	// scale asked for. It used to apply only as a MAXIMUM, so at 1080p, where
	// auto is already 3, choosing 4X did nothing at all.
	int sh = render_size().y;
	int scale = max(1, sh >=  720 ? sh / 360 : sh / 240);
	if (save.ui_scale) {
		scale = save.ui_scale;
	}
	ui_set_scale(scale);


	// THE LOADING SCREEN (14 Oct; render_race_loaded). A photoreal race takes
	// seconds to load - the track and scene, the bakes, the content pack's
	// materials, the crowd loops - and then bakes its irradiance volume in
	// its first frame; the screen used to hold the last menu frame through
	// the load and a single STOCK race frame through the bake (the author: "we see
	// the stock for a second or so, and then the remaster kicks in"). So the
	// switch to a race waits one frame, and that frame draws a discreet
	// loading screen - black, the circuit's name - which stays up until the
	// race's own first frame is complete. Photoreal only: CLASSIC and GL keep
	// the stock behaviour, frame for frame. The race then fades in from
	// black over its first half second (race_draw), under the intro camera
	// and well before the countdown's first call.
	static bool loading_frame_drawn = false;
	int circuit = autopilot_circuit() >= 0 ? autopilot_circuit() : g.circut;
	// Every 2097 circuit has a pack; its name, not its slot's.
	int xl = (autopilot_is_active() && save.xl_track > 0) ? save.xl_track : g.xl_track;
	int wo3 = xl > 0 ? 0 : (autopilot_is_active() && autopilot_wo3_track() > 0) ? autopilot_wo3_track() : g.wo3_track;
	bool loading_screen = scene_next == GAME_SCENE_RACE && render_remaster() && autopilot_loading_screen()
		&& circuit >= 0 && circuit < len(def.circuts) && (xl > 0 || wo3 > 0 || def.circuts[circuit].has_content_pack);
	const char *loading_name = loading_screen ? (xl > 0 ? race_xl_track_title(xl - 1) : wo3 > 0 ? race_wo3_track_title(wo3 - 1) : def.circuts[circuit].name) : NULL;
	if (loading_screen && !loading_frame_drawn) {
		loading_frame_drawn = true;
		game_draw_loading(loading_name);
		return;
	}
	loading_frame_drawn = false;

	if (scene_next != GAME_SCENE_NONE) {
		scene_current = scene_next;
		scene_next = GAME_SCENE_NONE;
		render_textures_reset(global_textures_len);
		// The hashes go with the textures they describe (image.c), and so do
		// the effects' textures, made mid-race (particle.c).
		image_forget_texture_hashes(global_textures_len);
		particles_forget_textures();
		mem_reset(global_mem_mark);
		system_reset_cycle_time();

		if (scene_current != GAME_SCENE_NONE) {
			game_scenes[scene_current].init();
		}
		// The frame the race loaded in was decided by the renderer before
		// the load (frame_prepare runs first), so it would draw the race
		// stock. It draws the loading screen again instead, and the frame
		// after it - the first the player sees - is photoreal, with the
		// irradiance bake inside it (render_race_loaded).
		if (loading_screen) {
			game_draw_loading(loading_name);
			return;
		}
	}

	// F2 cycles reconstruction (PHOTOREAL.md M2). Not a save field and not a
	// menu row: it exists to be flipped mid-lap, and whatever the answer turns
	// out to be becomes a setting afterwards. The GL arm ignores it and keeps
	// answering NATIVE, so the key is inert there rather than lying.
	//
	// BEFORE the scene update, not after, and that is not cosmetic: a race runs
	// its simulation in sub-steps and calls input_clear() between them so an
	// edge counts once per frame, so any press read after that call has already
	// been thrown away. Exactly the defect that made the race-end menus
	// undismissable under the fixed step (CLAUDE.md), met a second time.
	if (input_pressed(A_RECONSTRUCTION)) {
		render_set_reconstruction((render_reconstruction() + 1) % NUM_RENDER_RECON);
		printf("reconstruction: %s\n", render_reconstruction_name());
		// And the GRAPHICS page's UPSCALER with it.
		render_recon_t r = render_reconstruction();
		save.upscaler = r == RENDER_RECON_NATIVE ? 1 : r == RENDER_RECON_SPATIAL ? 2 : 3;
		save.is_dirty = true;
	}

	// F1 flips REMASTER against CLASSIC (PHOTOREAL.md M3). The plan put this on
	// F2, which M2 had already taken for reconstruction - they are separate
	// questions and want separate keys, since the point is to judge one while
	// holding the other still.
	// F3 walks the sun round. The atmosphere's tables are rebuilt on the change
	// and at no other time, so this costs one slightly longer frame and nothing
	// afterwards.
	if (input_pressed(A_SUN_PRESET)) {
		render_set_sun_preset(render_sun_preset() + 1);
		printf("sun: %s\n", render_sun_preset_name());
	}

	// F4: HDR against SDR white in the same window (ARRIDOS_POLISH HDR). Says
	// when it did nothing, for the same reason F1 does.
	if (input_pressed(A_HDR_COMPARE)) {
		render_set_hdr_compare(!render_hdr_compare());
		printf("hdr: %s%s\n", render_hdr_compare() ? "SDR white (compare)" : "the display's headroom",
			platform_hdr_output_active() ? "" : " - but HDR is off (VIDEO > HDR, at restart)");
	}

	// F5: NIGHT LIGHTS - headlamps, powered studs, both - kept like the menu
	// row: they are judged against each other in play.
	if (input_pressed(A_NIGHT_LIGHTS)) {
		save.night_lights = (save.night_lights + 1) % 3;
		save.is_dirty = true;
		static const char *names[3] = { "HEADLAMPS", "POWERED STUDS", "BOTH" };
		printf("night lights: %s%s\n", names[save.night_lights],
			render_headlamps() ? "" : " - but it is not night on a photoreal circuit");
	}

	// F7: FRAME INTERPOLATION (FRAME_INTERP.md) - a made frame between every
	// two, flipped in play so it can be judged against the real frames.
	if (input_pressed(A_FRAMEGEN)) {
		render_set_framegen(!render_framegen());
		printf("frame interpolation: %s\n", render_framegen() ? "ON" : "OFF");
	}

	// F6: VECTOR LOOK (VECTREX.md) - the vector look on the cinematic tier,
	// kept like the menu row so it can be judged in play.
	if (input_pressed(A_VECTOR_LOOK)) {
		save.vector_look = save.vector_look ? 0 : 1;
		render_set_vector_look(save.vector_look);
		save.is_dirty = true;
		printf("vector look: %s%s\n", save.vector_look ? "ON" : "OFF",
			render_cinematic() ? "" : " - but the look is not CINEMATIC on a photoreal circuit");
	}

	// F1 walks the three tiers - STOCK, REMASTER, CINEMATIC - as the VIDEO
	// page's LOOK row does (CINEMATIC.md).
	if (input_pressed(A_REMASTER)) {
		save.remaster = (save.remaster + 1) % 3;
		render_set_remaster(save.remaster != 0);
		render_set_cinematic(save.remaster == 2);
		save.is_dirty = true;
		// Says when the key did nothing and why. REMASTER on a circuit with no
		// content pack is stock by design, and a toggle that silently changes
		// no pixel is indistinguishable from a broken one.
		static const char *tiers[3] = { "CLASSIC", "REMASTER", "CINEMATIC" };
		printf("renderer: %s%s\n", tiers[save.remaster],
			(render_remaster() && !render_photoreal()) ? " (no content pack on this circuit - stock scene)" : "");
	}

	if (scene_current != GAME_SCENE_NONE) {
		game_scenes[scene_current].update();
	}
	// DESK LIGHTS (lights.h): the six lamps mixed and sent, whatever the scene.
	lights_frame(scene_current == GAME_SCENE_RACE);

	// Fullscreen might have been toggled through alt+enter
	bool fullscreen = platform_get_fullscreen();
	if (fullscreen != save.fullscreen) {
		save.fullscreen = fullscreen;
		save.is_dirty = true;
	}

	if (save.is_dirty && !race_replay_look_held()) {
		// FIXME: use a text based format?
		// FIXME: this should probably run async somewhere
		save.is_dirty = false;
		// A capture run forces effect toggles and mutes the audio, none of
		// which the player asked for. It must never write those back - and
		// that has to be gated here, before the temporary file is created, not
		// inside file_store, or a harness run would still leave a save.dat.tmp
		// behind.
		if (!autopilot_blocks_save()) {
			// The struct followed by its footer, written as one buffer so the
			// file is never valid-but-footerless even for an instant.
			uint8_t buffer[sizeof(save_t) + sizeof(save_footer_t)];
			save_footer_t footer = {
				.magic = SAVE_FOOTER_MAGIC,
				.length = sizeof(save_t),
				.checksum = save_checksum(&save, sizeof(save_t)),
			};
			memcpy(buffer, &save, sizeof(save_t));
			memcpy(buffer + sizeof(save_t), &footer, sizeof(footer));

			platform_store_userdata("save.dat", buffer, sizeof(buffer));
			printf("wrote save.dat\n");
		}
	}

	// g.frame_time / g.frame_rate are set in system_update() from the true
	// frame-to-frame period. Timing them here measured only this function's own
	// body, which stops short of render_frame_end() and the buffer swap, so it
	// reported roughly ten times the real frame rate.
	g.update_time = platform_now() - frame_start_time;

	// The only drawing left here should be the post process
}

// Frame-time history. The displayed FPS is a heavily smoothed running average,
// which hides exactly the thing worth seeing when judging the cost of an
// effect: the slow frames. A mean plus the average of the slowest 1% is a far
// more honest pair of numbers, and the capture harness prints them at the end
// of a run so a cost claim can be measured rather than guessed.
#define FRAME_STATS_MAX 4096
static float frame_stats[FRAME_STATS_MAX];
static int frame_stats_len = 0;
static int frame_stats_next = 0;

void game_frame_stats_reset(void) {
	frame_stats_len = 0;
	frame_stats_next = 0;
}

void game_frame_stats_push(float seconds) {
	frame_stats[frame_stats_next] = seconds;
	frame_stats_next = (frame_stats_next + 1) % FRAME_STATS_MAX;
	if (frame_stats_len < FRAME_STATS_MAX) {
		frame_stats_len++;
	}
}

static int frame_stats_cmp(const void *a, const void *b) {
	float fa = *(const float *)a, fb = *(const float *)b;
	return (fa > fb) - (fa < fb);
}

void game_frame_stats(float *mean_ms, float *low1_ms, int *frames) {
	static float sorted[FRAME_STATS_MAX];

	*frames = frame_stats_len;
	*mean_ms = 0;
	*low1_ms = 0;
	if (frame_stats_len == 0) {
		return;
	}

	double sum = 0;
	for (int i = 0; i < frame_stats_len; i++) {
		sorted[i] = frame_stats[i];
		sum += frame_stats[i];
	}
	*mean_ms = (float)(sum / frame_stats_len) * 1000.0;

	// "1% low" as the average of the slowest one per cent of frames, which is
	// the convention players are used to, not the 99th percentile itself.
	qsort(sorted, frame_stats_len, sizeof(float), frame_stats_cmp);
	int worst = max(frame_stats_len / 100, 1);
	double wsum = 0;
	for (int i = frame_stats_len - worst; i < frame_stats_len; i++) {
		wsum += sorted[i];
	}
	*low1_ms = (float)(wsum / worst) * 1000.0;
}

