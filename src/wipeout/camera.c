#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "../autopilot.h"
#include "../mem.h"
#include "../utils.h"
#include "../types.h"
#include "../render.h"
#include "../system.h"
#include "../input.h"

#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "droid.h"
#include "camera.h"
#include "game.h"
#include "scene.h"
#include "lights.h"

// Boost FOV mod tuning
#define BOOST_FOV_GAIN       1.3f   // peak radians at speed_excess = 1.0
#define BOOST_FOV_STIFFNESS  80.0f   // spring k (higher = snappier)
#define BOOST_FOV_DAMPING    14.0f   // damping (lower = more overshoot/dive)
// BOOST_FOV_MAX lives in camera.h - the renderer uses it to normalise the same
// signal for the speed effects.

float g_camera_fov_offset = 0.0f;
static float fov_offset_velocity = 0.0f;
// The replay director's lens (radians, added; a long lens is negative).
static float director_fov = 0.0f;
// The spring's own value. What the renderer reads, g_camera_fov_offset, is
// this plus the cinematic camera's boost-pad kick - zero unless CINEMATIC, so
// the classic FOV is exactly what it was.
static float fov_spring = 0.0f;
static float fov_kick = 0.0f;

// FUN's CAMERA (FUN_MODE.md 4.7, session 7): the chase a little closer and
// lower through a wider lens, so the ship is bigger in the picture and the
// road rushes more; and LOOK BACK, held. 1 under the FUN rules (a number
// scales the closeness, WIPEOUT_FUN_CAMERA; 0 is the game's own chase).
#define FUN_CHASE_BACK  0.90f     // of the chase distance
#define FUN_CHASE_UP    0.82f     // of its height
#define FUN_CHASE_FOV   0.07f     // radians wider: 4 degrees
static float camera_fun(void) {
	return race_fun_rules() ? clamp(autopilot_fun_number("WIPEOUT_FUN_CAMERA", 1.0f), 0.0f, 2.0f) : 0.0f;
}

void camera_update_boost_fov(float current_speed, float thrust_max, float dt) {
    if (thrust_max <= 0.0f) return;
    float reference_speed = thrust_max * 30.0f;  // empirical: thrust_max is a force, not a speed
    float excess = (current_speed - reference_speed) / reference_speed;
    if (excess < 0.0f) excess = 0.0f;
    float target = excess * BOOST_FOV_GAIN;

    float spring_force = (target - fov_spring) * BOOST_FOV_STIFFNESS;
    float damping_force = -fov_offset_velocity * BOOST_FOV_DAMPING;
    float accel = spring_force + damping_force;

    fov_offset_velocity += accel * dt;
    fov_spring += fov_offset_velocity * dt;
    if (fov_spring > BOOST_FOV_MAX) fov_spring = BOOST_FOV_MAX;
    if (fov_spring < 0.0f) fov_spring = 0.0f;
    g_camera_fov_offset = fov_spring + fov_kick + director_fov + camera_fun() * FUN_CHASE_FOV;
}

void camera_reset_boost_fov(void) {
	g_camera_fov_offset = 0.0f;
	fov_offset_velocity = 0.0f;
	fov_spring = 0.0f;
	fov_kick = 0.0f;
}

// ---------------------------------------------------------------------------
// THE CINEMATIC CAMERA (CINEMATIC.md session 2; GAMEPLAY > CAMERA, under the
// CINEMATIC look only). The 1995 chase camera is bolted to the ship: 1024
// units behind along its nose, 200 up, looking where the nose looks, never
// rolling - so every twitch of the hull, every bounce of the magnet spring
// moves the whole world on screen and the ship sits pasted in the middle of
// it. This one is the same rig on springs:
//   - LAG: the heading and pitch the camera sits behind follow the ship's on
//     critically damped springs, so it swings out of a corner and the ship is
//     seen turning, and the distance behind stretches as the ship pulls
//     away under acceleration and closes under braking;
//   - RIDE: the ship's height above its road is eased, so the hull bobs on
//     the magnet and the world holds steady;
//   - LEAN: a fraction of the ship's bank, eased;
//   - LOOK-AHEAD: the view turns toward the road a few sections on, into
//     the corner before the ship does;
//   - KICKS: a wall hit or a hard landing shakes the view by a smooth noise
//     of time (no random numbers - the simulation stream must not move and
//     the cosmetic one need not), and a boost pad punches the FOV.
// Every spring runs per system_tick(), so the feel is the same at any frame
// rate and under the fixed step. Nothing in the simulation reads the camera.

// Seconds, radians and units; the WIPEOUT_CAMERA_* scales multiply them.
#define CINE_LAG_YAW       0.11f   // the heading's smoothing time
#define CINE_LAG_PITCH     0.16f   // the pitch's
#define CINE_LAG_YAW_MAX   0.45f   // never further than this behind the ship's heading
#define CINE_LAG_PITCH_MAX 0.30f
#define CINE_BACK          1024.0f // the 1995 distance behind
// The third chase view (SHIP_VIEW_FAR, 16 Oct), a LOW CHASE since 17 Oct
// (the author: "a few steps lower still. a proper low chase cam"): as far back as the
// 1995 chase camera, 90 units over the ship's centre against its 200, tilted
// four degrees down so the ship sits low in the frame with the road ahead
// above it, and the 1995 rig's lift as it pulls toward the centre line cut to
// CHASE_FAR_LIFT of its 0.5. Level at eye height (40 up, 1.2x back) was tried
// first: a ship seen end-on nine metres off is a speck floating 1.8 m over a
// shadow the size of the road. 0.8x back came next, and the author: "needs to be
// further back" - past 1.0 the ship shrinks fast, the rig's pull to the
// centre line adding to the distance.
#define CHASE_FAR_BACK     1.0f
#define CHASE_FAR_UP       90.0f
#define CHASE_FAR_LIFT     0.15f
#define CHASE_FAR_TILT    -0.0698f // radians added to the camera's pitch: 4 down

// The far chase's distance (times the 1995 1024), height and tilt, which
// WIPEOUT_CHASE_FAR=back,up,tilt_degrees overrides for a capture.
static void chase_far(float *back, float *up, float *tilt) {
	static int read = 0;
	static float b = CHASE_FAR_BACK, u = CHASE_FAR_UP, t = CHASE_FAR_TILT;
	if (!read) {
		read = 1;
		const char *v = getenv("WIPEOUT_CHASE_FAR");
		float d = 0.0f;
		if (v && sscanf(v, "%f,%f,%f", &b, &u, &d) >= 2) {
			t = d * (float)M_PI / 180.0f;
		}
	}
	*back = b; *up = u; *tilt = t;
}
#define CINE_STRETCH_MIN  -0.06f   // closing in under the hardest braking...
#define CINE_STRETCH_MAX   0.16f   // ...and pulling away under the strongest boost
#define CINE_ACCEL_REF     60000.0f // the acceleration (units/s/s) that stretches by 1.0
#define CINE_BACK_TIME     0.30f
#define CINE_RIDE          0.75f   // how much of the hull's bounce the camera ignores
#define CINE_RIDE_TIME     0.22f
#define CINE_RIDE_MAX      260.0f
#define CINE_LEAN          0.15f   // of the ship's bank
#define CINE_LEAN_MAX      0.12f
#define CINE_LEAN_TIME     0.22f
#define CINE_LOOK_SECTIONS 5
#define CINE_LOOK_GAIN     0.40f
#define CINE_LOOK_MAX      0.14f
#define CINE_LOOK_TIME     0.40f
#define CINE_SHAKE_DECAY   0.22f   // the shake's time constant
#define CINE_SHAKE_HIT     0.022f  // radians for a full-strength wall hit
#define CINE_SHAKE_LAND    0.030f  // for a landing at CINE_LAND_REF
#define CINE_LAND_REF      16000.0f // closing speed of a hard landing
#define CINE_FOV_KICK      1.60f   // radians a second added on a boost pad
#define CINE_FOV_TIME      0.16f

// The harness's scales on the tuning (WIPEOUT_CAMERA_LAG and the rest), read
// once: lag, lean, look-ahead, shake, kick.
enum { CINE_K_LAG, CINE_K_LEAN, CINE_K_LOOK, CINE_K_SHAKE, CINE_K_KICK, CINE_K_COUNT };
static float cine_env(int which) {
	static float k[CINE_K_COUNT];
	static bool read = false;
	if (!read) {
		static const char *names[CINE_K_COUNT] = {
			"WIPEOUT_CAMERA_LAG", "WIPEOUT_CAMERA_LEAN", "WIPEOUT_CAMERA_LOOK", "WIPEOUT_CAMERA_SHAKE", "WIPEOUT_CAMERA_KICK",
		};
		for (int i = 0; i < CINE_K_COUNT; i++) {
			const char *v = getenv(names[i]);
			k[i] = v ? (float)atof(v) : 1.0f;
		}
		read = true;
	}
	return k[which];
}

bool camera_cinematic(void) {
	return save.camera_style == 1 && render_cinematic();
}

// A critically damped spring toward target over about smooth_time seconds,
// stable at any step (Lowe's SmoothDamp, Game Programming Gems 4).
static float spring(float x, float *v, float target, float smooth_time, float dt) {
	float omega = 2.0f / fmaxf(smooth_time, 1e-4f);
	float k = omega * dt;
	float e = 1.0f / (1.0f + k + 0.48f * k * k + 0.235f * k * k * k);
	float change = x - target;
	float temp = (*v + omega * change) * dt;
	*v = (*v - omega * temp) * e;
	return target + (change + temp) * e;
}

static float wrap_pi(float a) {
	while (a > M_PI) a -= 2.0f * M_PI;
	while (a < -M_PI) a += 2.0f * M_PI;
	return a;
}

// Three sines at frequencies that never line up: smooth, never repeating
// within a shake, and the same at any frame rate.
static float shake_noise(float t, float a, float b, float c) {
	return 0.5f * sinf(t * a) + 0.3f * sinf(t * b + 1.7f) + 0.2f * sinf(t * c + 4.1f);
}

void camera_note_impact(camera_t *camera, float strength) {
	float sk = clamp(strength, 0.0f, 1.0f);
	game_rumble(0.25f + 0.65f * sk, 0.15f + 0.45f * sk, 0.08f + 0.12f * sk);
	if (!camera_cinematic()) {
		return;
	}
	float a = CINE_SHAKE_HIT * clamp(strength, 0.0f, 1.0f) * cine_env(CINE_K_SHAKE);
	camera->cine_shake = fmaxf(camera->cine_shake, a);
}

void camera_note_landing(camera_t *camera, float closing) {
	if (closing > 0.0f) {
		float lk = clamp(closing / CINE_LAND_REF, 0.0f, 1.0f);
		game_rumble(0.35f + 0.65f * lk, 0.1f + 0.3f * lk, 0.12f + 0.15f * lk);
		if (lk > 0.35f) {
			// DESK LIGHTS: a hard landing thumps orange on the fronts.
			lights_pulse(LIGHTS_FRONTS | (1 << LIGHT_KEY), lights_rgb(1.0f * lk, 0.40f * lk, 0.04f * lk), 0.22f);
		}
	}
	if (!camera_cinematic() || closing <= 0.0f) {
		return;
	}
	float k = clamp(closing / CINE_LAND_REF, 0.0f, 1.5f);
	camera->cine_shake = fmaxf(camera->cine_shake, CINE_SHAKE_LAND * k * cine_env(CINE_K_SHAKE));
}

void camera_note_boost(camera_t *camera) {
	if (!camera->cine_on_pad && !camera->cine_pad) {
		game_rumble(0.15f, 0.7f, 0.25f);
		// DESK LIGHTS: a blue streak from the keyboard out to the speakers.
		lights_sweep(lights_rgb(0.05f, 0.45f, 1.0f), true, 0.45f);
	}
	if (!camera_cinematic()) {
		return;
	}
	if (!camera->cine_on_pad && !camera->cine_pad) {
		camera->cine_fov_v += CINE_FOV_KICK * cine_env(CINE_K_KICK);
	}
	camera->cine_pad = true;
}

// The ship's height above the road under it, along the road's own normal
// (into the air, so negative y on level road), against the face of `section`.
static float ride_height(ship_t *ship, section_t *section) {
	track_face_t *face = track_section_get_base_face(section);
	return -vec3_dot(vec3_sub(ship->position, face->tris[0].vertices[0].pos), face->normal);
}

static void camera_update_race_cinematic(camera_t *camera, ship_t *ship) {
	float dt = system_tick();
	static section_t *ride_section = NULL;
	if (!camera->cine_live) {
		// From where the 1995 camera would be, so a view change never swings.
		camera->cine_yaw = ship->angle.y;
		camera->cine_pitch = ship->angle.x;
		camera->cine_back = CINE_BACK;
		camera->cine_roll = camera->cine_look = 0.0f;
		camera->cine_y = ride_height(ship, ship->section);
		camera->cine_yaw_v = camera->cine_pitch_v = camera->cine_back_v = 0.0f;
		camera->cine_roll_v = camera->cine_look_v = camera->cine_y_v = 0.0f;
		camera->cine_accel = 0.0f;
		camera->cine_speed = ship->speed;
		ride_section = ship->section;
		camera->velocity = vec3(0, 0, 0);
	}
	camera->cine_live = true;
	camera->cine_ran = true;
	float lag = cine_env(CINE_K_LAG);
	float lean = cine_env(CINE_K_LEAN);
	float look = cine_env(CINE_K_LOOK);

	if (dt > 0.0f) {
		// LAG: heading and pitch, bounded so the ship is never lost.
		float yaw_t = camera->cine_yaw + wrap_pi(ship->angle.y - camera->cine_yaw);
		camera->cine_yaw = spring(camera->cine_yaw, &camera->cine_yaw_v, yaw_t, CINE_LAG_YAW * lag, dt);
		float dy = wrap_pi(camera->cine_yaw - ship->angle.y);
		if (fabsf(dy) > CINE_LAG_YAW_MAX) {
			camera->cine_yaw = ship->angle.y + copysignf(CINE_LAG_YAW_MAX, dy);
			camera->cine_yaw_v = 0.0f;
		}
		float pitch_t = camera->cine_pitch + wrap_pi(ship->angle.x - camera->cine_pitch);
		camera->cine_pitch = spring(camera->cine_pitch, &camera->cine_pitch_v, pitch_t, CINE_LAG_PITCH * lag, dt);
		float dp = wrap_pi(camera->cine_pitch - ship->angle.x);
		if (fabsf(dp) > CINE_LAG_PITCH_MAX) {
			camera->cine_pitch = ship->angle.x + copysignf(CINE_LAG_PITCH_MAX, dp);
			camera->cine_pitch_v = 0.0f;
		}

		// The distance behind, from the ship's acceleration along its path -
		// smoothed, because a wall contact is a spike of it.
		float a = (ship->speed - camera->cine_speed) / dt;
		camera->cine_speed = ship->speed;
		camera->cine_accel += (a - camera->cine_accel) * (1.0f - expf(-dt / 0.12f));
		float stretch = clamp(camera->cine_accel / CINE_ACCEL_REF * lag, CINE_STRETCH_MIN, CINE_STRETCH_MAX);
		float far_back, far_up, far_tilt;
		chase_far(&far_back, &far_up, &far_tilt);
		float far = flags_is(ship->flags, SHIP_VIEW_FAR) ? far_back : 1.0f;
		camera->cine_back = spring(camera->cine_back, &camera->cine_back_v, CINE_BACK * far * (1.0f + stretch) * (1.0f - (1.0f - FUN_CHASE_BACK) * camera_fun()), CINE_BACK_TIME, dt);

		// RIDE: the height above the road, eased. Each section's road is its
		// own plane and they kink at the joins, so the height steps when the
		// ship crosses one; the step is carried into the eased value, or the
		// camera would jolt at every join.
		if (ride_section != ship->section) {
			if (ride_section) {
				camera->cine_y += ride_height(ship, ship->section) - ride_height(ship, ride_section);
			}
			ride_section = ship->section;
		}
		float h = ride_height(ship, ship->section);
		camera->cine_y = spring(camera->cine_y, &camera->cine_y_v, h, CINE_RIDE_TIME * lag, dt);
		if (fabsf(camera->cine_y - h) > CINE_RIDE_MAX) {
			camera->cine_y = h + copysignf(CINE_RIDE_MAX, camera->cine_y - h);
			camera->cine_y_v = 0.0f;
		}

		// LEAN, a fraction of the bank.
		float roll_t = clamp(ship->angle.z * CINE_LEAN * lean, -CINE_LEAN_MAX, CINE_LEAN_MAX);
		camera->cine_roll = spring(camera->cine_roll, &camera->cine_roll_v, roll_t, CINE_LEAN_TIME, dt);

		// LOOK-AHEAD, toward the road a few sections on.
		section_t *s = ship->section;
		for (int i = 0; i < CINE_LOOK_SECTIONS && s->next; i++) {
			s = s->next;
		}
		vec3_t road = vec3_sub(s->center, ship->section->center);
		float look_t = 0.0f;
		if (road.x * road.x + road.z * road.z > 1.0f) {
			float road_yaw = -atan2f(road.x, road.z);
			look_t = clamp(wrap_pi(road_yaw - camera->cine_yaw) * CINE_LOOK_GAIN * look, -CINE_LOOK_MAX, CINE_LOOK_MAX);
		}
		camera->cine_look = spring(camera->cine_look, &camera->cine_look_v, look_t, CINE_LOOK_TIME, dt);
	}

	// Behind the ship along the LAGGED heading, 200 up; the ride's easing
	// moves the anchor along the road's normal by what the hull bounced.
	float sx = sinf(camera->cine_pitch), cx = cosf(camera->cine_pitch);
	float sy = sinf(camera->cine_yaw), cy = cosf(camera->cine_yaw);
	vec3_t fwd = vec3(-(sy * cx), -sx, (cy * cx));
	vec3_t pos = vec3_sub(ship->position, vec3_mulf(fwd, camera->cine_back));
	float far_back, far_up, far_tilt;
	chase_far(&far_back, &far_up, &far_tilt);
	pos.y -= (flags_is(ship->flags, SHIP_VIEW_FAR) ? far_up : 200) * (1.0f - (1.0f - FUN_CHASE_UP) * camera_fun());
	track_face_t *face = track_section_get_base_face(ship->section);
	float bounce = ride_height(ship, ship->section) - camera->cine_y;
	pos = vec3_sub(pos, vec3_mulf(face->normal, bounce * CINE_RIDE));

	// The 1995 rig's pull toward the track's centre line, as before.
	camera->section = track_nearest_section(pos, vec3(1,1,1), camera->section, NULL);
	section_t *next = camera->section->next;
	vec3_t target = vec3_project_to_ray(pos, next->center, camera->section->center);
	vec3_t diff_from_center = vec3_sub(pos, target);
	vec3_t acc = diff_from_center;
	acc.y += vec3_len(diff_from_center) * (flags_is(ship->flags, SHIP_VIEW_FAR) ? CHASE_FAR_LIFT : 0.5f);
	camera->velocity = vec3_sub(camera->velocity, vec3_mulf(acc, 0.015625 * 30 * dt));
	camera->velocity = vec3_sub(camera->velocity, vec3_mulf(camera->velocity, 0.125 * 30 * dt));
	pos = vec3_add(pos, camera->velocity);

	camera->position = pos;
	camera->angle = vec3(camera->cine_pitch + (flags_is(ship->flags, SHIP_VIEW_FAR) ? far_tilt : 0.0f), camera->cine_yaw + camera->cine_look, camera->cine_roll);

	if (autopilot_camera_debug()) {
		printf("camera: GO+%.3f yaw-lag %+.3f pitch-lag %+.3f back %.0f accel %.0f ride %+.0f roll %+.3f look %+.3f shake %.4f fov %+.3f\n",
			autopilot_race_seconds(), wrap_pi(camera->cine_yaw - ship->angle.y), wrap_pi(camera->cine_pitch - ship->angle.x),
			camera->cine_back, camera->cine_accel, bounce, camera->cine_roll, camera->cine_look, camera->cine_shake, fov_kick);
	}
}

// ---------------------------------------------------------------------------
// THE REPLAY DIRECTOR (CINEMATIC.md session 7; rebuilt 20 Oct from the author's
// notes: "a director 'bot' could quickly audit the race for close overtakes,
// dramatic weapon exchanges, collisions, explosions etc. and focus on these
// ... an occasional backwards facing chase cam ... drone cams, kerb cams -
// take cues from Formula 1 ... each time a replay is played ... a different
// suit of camera angles"). A replay is the race again, so the game's own
// camera logic still runs every step (the view flag it keeps is part of what
// is replayed); the director takes the camera over after it.
//
// THE AUDIT: race.c notes the race's events as it records them (race.h's
// race_event_t - passes, hits, fires, collisions, jumps, wall hits, the
// finish), with the second of race time each fell in. The director knows the
// future: at every cut it looks at the next event and either sets up a shot
// that suits it - a reverse chase for a rival coming past, a kerb for a
// jump, a chase for the player's own rocket - starting a few seconds before
// so the moment lands mid-shot, or fills the gap with a calmer shot that ends
// before it. SLOW MOTION is planned round the event (so it begins BEFORE the
// overtake) and shown on screen (race.c's overlay); the live triggers (a rank
// change, a jump) stand in only for a recording without an audit.
//
// THE SHOTS, all over or beside the road (off it the camera is inside rock on
// the canyon circuits):
//   TRACKSIDE  2.5 m above the road's edge, panning to follow the ship past;
//   KERB       low at the road's edge, wide, the ship fills the frame as it
//              passes;
//   LONG LENS  on the road 14 sections ahead, zoomed on the approaching ship
//              (the F1 head-on compression), cut as it arrives;
//   DRONE      flying along the road ahead of the ship at 4.5 m, falling back
//              so the ship passes it;
//   REVERSE    8 m ahead of the ship looking back at it and whoever is
//              behind it;
//   REAR       on the tail looking back at the pursuers;
//   HELICOPTER high, behind and to a side; CHASE the cinematic chase; BUMPER
//              the nose (both rare - the author wanted fewer of the race's own views).
// Every choice is a hash of the take's SEED, the shot number and a salt - no
// random numbers, and a different mix every take. A PICTURE IN PICTURE goes
// with some shots: an onboard under a trackside or drone main, the rear
// camera under a reverse chase (camera_director_pip, drawn by race.c).
// TUNNELS (17 Oct): the helicopter is not used within DIR_HELI_BEHIND
// sections behind or DIR_HELI_AHEAD ahead of an enclosed one and hands over
// to the chase; a fixed camera is set only where its stretch is all inside a
// tunnel or none of it is.
//   WEAPON     (15 Nov; the author: "if we are lucky enough to take out an enemy with
//              a rocket, or unlucky enough to be hit, an optional slo-mo rocket
//              chase cam shows the lead up to the impact ... mines and other
//              weapons") riding just behind a rocket, missile, bolt or plasma
//              from the audit's RACE_EV_SHOT to its hit, in slow motion, then
//              holding on the struck ship; for a mine, beside the mine, watching
//              its victim arrive. Never picked by weight: it takes over when a
//              shot's flight begins (director_weapon_cam).
//   GANTRY     (21 Nov; the author: "we tend to over-rely on the reverse angle ... Or
//              make a new DIR CAM that will look good?") fixed over the
//              road's centre line six metres up, looking back down the road at
//              the ship coming on, the pursuers behind it; it tilts down to
//              follow the ship in under it and cuts as it passes. The reverse
//              chase's view of the ship's face, from a camera that stands
//              still. After DIR_WEAPON, so no earlier shot's number moved.
enum { DIR_TRACKSIDE, DIR_CHASE, DIR_BUMPER, DIR_HELI, DIR_KERB, DIR_LONGLENS, DIR_DRONE, DIR_REVERSE, DIR_REAR, DIR_WEAPON, DIR_GANTRY, DIR_NUM };
static const char *race_event_names_dir(int kind) {
	static const char *names[RACE_EV_NUM] = {
		"pass", "passed", "jump", "wall", "landing", "collision", "fire", "hit", "explosion", "finish", "shot",
	};
	return kind >= 0 && kind < RACE_EV_NUM ? names[kind] : "?";
}
static const char *dir_names[DIR_NUM] = {
	"trackside", "chase", "bumper", "helicopter", "kerb", "long lens", "drone", "reverse chase", "rear onboard", "weapon cam", "gantry"
};
// Weights by shot (the enum's order) for a filler, and for the shot that
// covers each kind of event (race.h's order).
// 21 Nov (the author: "reduce by ... the same proportion the reverse cam, and replace
// with kerb or overhead cams"): every reverse-chase weight is 0.7 of what it
// was, the difference gone to the kerb, the helicopter and the gantry.
static const int dir_w_filler[DIR_NUM]              = { 22,  9,  3, 11, 17, 14, 16,  5,  2,  0,  8 };
static const int dir_w_event[RACE_EV_NUM][DIR_NUM] = {
	/* pass      */ { 15,  0,  0,  0, 24,  0, 25, 28,  0,  0, 12 },
	/* passed    */ { 30,  0,  0,  5,  0,  0,  0, 35, 20,  0, 14 },
	/* jump      */ { 25,  0,  0, 15, 35,  0, 25,  0,  0,  0,  0 },
	/* wall      */ { 50,  0,  0,  0, 50,  0,  0,  0,  0,  0,  0 },
	/* landing   */ { 40,  0,  0,  0, 40,  0, 20,  0,  0,  0,  0 },
	/* collision */ { 35,  0,  0,  0, 34,  0,  0, 24,  0,  0, 10 },
	/* fire      */ {  0, 50, 20,  0,  0,  0,  0, 21,  0,  0, 10 },
	/* hit       */ { 30, 20,  0, 19,  0,  0, 10, 17,  0,  0,  6 },
	/* explosion */ { 40,  0,  0,  0,  0, 30, 30,  0,  0,  0,  0 },
	/* finish    */ {  0,  0,  0, 50,  0,  0, 50,  0,  0,  0,  0 },
	/* shot      */ {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0 },   // never planned for: the weapon camera takes it
};
// A shot of a RIVAL (8 Nov; the author: "switching to views of other ships as they
// attacked, overtaken", and only where the player is involved): the cameras
// that stand off the ship and see both, never the onboards.
static const int dir_w_rival[DIR_NUM] = { 20,  0,  0,  4, 28,  0, 25, 21,  0,  0,  6 };

// A shot as planned: what a cut commits, or what waits while the ship is out
// of its camera's sight (dir.pend).
typedef struct {
	int mode;
	float len;
	vec3_t pos;
	section_t *anchor;
	int anchor_total;
	float side;
	float drone_from, drone_to;
	int pip_mode, event_kind;
	bool for_event;
	int subject, pair;   // the rival it follows (-1 the player), the other ship it frames
} dir_shot_t;
static struct {
	bool on;
	uint32_t seed;
	int shot, mode, prev_mode;
	float t, len;             // seconds of race time into the shot, its length
	section_t *anchor;
	int anchor_total;
	vec3_t pos;               // a fixed camera's place
	float side;
	int last_rank;
	float slow_t;             // live slow motion left (no audit)
	float slow_from, slow_to; // planned slow motion, race time
	float last_slow_end;
	float speed;
	float fov_target;         // the lens offset the shot wants
	vec3_t sm_pos, sm_at;     // a moving camera's offset and look, smoothed
	float sm_y;               // the ship's eased height under it
	bool sm_live;
	float drone_from, drone_to;   // the drone's offset ahead (units) over the shot
	const race_event_t *events;
	int events_len, next_event;
	int event_kind;           // the event this shot was set up for, or -1
	int pip_mode;             // the second camera's shot, or -1
	float race_t;             // the playback's race time
	float v;                  // the ship's speed, units a second, at the cut
	dir_shot_t pend;          // a shot waiting for the ship to come into its sight
	bool pend_on;
	float pend_wait;
	bool no_fixed_once;       // the next pick avoids the fixed cameras (a candidate just failed)
	bool prev_for_event;      // the shot before this one was an event's
	float hd_yaw, hd_pitch;   // the ship's heading, eased (dir_heading_update)
	bool hd_live;
	float sm_h;               // the ship's ride height, eased (dir_smooth)
	float ang_x, ang_y;       // a moving shot's angles, eased (dir_ease_angles)
	bool ang_live;
	float blocked_t;          // how long the ship has been out of the camera's sight
	float squeezed_t;         // how long the walls have held the camera against the ship
	float vis_acc;            // time since the last sight test
	float dof;                // the depth of field's strength, eased
	vec3_t look_pt;           // where the shot looks this step
	int subject, pair;        // as the shot was planned
	float guard;              // how far along the line from the ship the camera may stand
	// The weapon camera (DIR_WEAPON).
	bool w_kill;              // the shot eliminated its victim
	vec3_t w_at, w_at_prev;   // the action: the weapon, then the struck ship (where it died, for a kill)
	vec3_t w_mine;            // the mine the camera was set beside
	float w_blocked;          // screen seconds the action has been out of the camera's sight
	float w_t0, w_flight;     // when the ride began, and the flight left then
	int next_shot;            // the audit's next RACE_EV_SHOT to look at
	int w_shooter, w_victim, w_type;
	float w_hit_t;            // race time of the hit
	float w_last_end;         // race time the last weapon shot ended
	bool w_live;              // the weapon is still flying
	bool w_set;               // a mine's camera has been placed
	vec3_t w_dir;             // the flight's direction, eased
	vec3_t w_vel;             // what the camera coasts on after the hit
} dir;

#define DIR_ENCLOSED     0.5f   // the fog gate's "shut": a tunnel
#define DIR_HELI_BEHIND  4      // the helicopter hangs a few sections back
#define DIR_HELI_AHEAD   4
#define DIR_SLOW_SPEED   0.38f  // the playback's speed in slow motion
#define DIR_FOV_DEFAULT  1.2872f // 73.75 degrees, the game's vertical field of view
// THE HEADING the moving cameras hang off (27 Oct, the author: "a weird oscillation
// in the camera sometimes, especially when the camera is overflying the ship
// looking down on it ... the cam is not fixed hard to the direction the ship
// is pointing"). It was: the helicopter stood 18 m behind along the hull's own
// forward, so every twitch of the 1995 hull's yaw swung it sideways - a degree
// of hull is 33 cm of camera there - and the reverse chase hung off it too. They
// follow the ship's heading eased over this long now; the onboards keep the
// hull's, as onboards do.
#define DIR_HEADING_TAU  0.45f
// THE LINE OF SIGHT, held for the whole shot (27 Oct, the author: "reduce instances
// where the scenery obscures the ships on track, esp in 2097 tracks"): a shot
// is set up only where the ship stays in sight for this share of the road it
// will cover, and a shot that loses the ship for DIR_BLOCKED_CUT seconds is cut.
#define DIR_PATH_SEEN    0.75f
#define DIR_GANTRY_APPROACH 16   // sections: the stretch a gantry must see the ship over
#define DIR_BLOCKED_CUT  0.45f

// How many of the sections from `back` behind to `ahead` in front of s are
// enclosed, and how many were looked at.
static int director_enclosed(section_t *s, int back, int ahead, int *looked) {
	section_t *a = s;
	for (int i = 0; i < back && a->prev; i++) {
		a = a->prev;
	}
	int n = 0, m = 0;
	for (int i = 0; i <= back + ahead && a; i++, a = a->next) {
		n += a->enclosure >= DIR_ENCLOSED;
		m++;
	}
	if (looked) {
		*looked = m;
	}
	return n;
}

static uint32_t director_hash(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
	return x;
}

// A number for this shot and a salt, 0-1, from the take's seed.
static float dir_rand(uint32_t salt) {
	return (float)(director_hash(dir.seed ^ (uint32_t)dir.shot * 0x85ebca6bu ^ salt * 0x9e3779b9u) & 0xffffff) / 16777216.0f;
}

// A weighted pick, the modes in `mask_out` (bits) excluded.
static int dir_pick(const int *w, uint32_t exclude, uint32_t salt) {
	int total = 0;
	for (int i = 0; i < DIR_NUM; i++) {
		total += (exclude & (1u << i)) ? 0 : w[i];
	}
	if (total <= 0) {
		return DIR_CHASE;
	}
	int r = (int)(dir_rand(salt) * total);
	for (int i = 0; i < DIR_NUM; i++) {
		int wi = (exclude & (1u << i)) ? 0 : w[i];
		if (r < wi) {
			return i;
		}
		r -= wi;
	}
	return DIR_CHASE;
}

static float dir_section_len(section_t *s) {
	return s->next ? vec3_len(vec3_sub(s->next->center, s->center)) : 1.0f;
}

// The section `dist` units down the road from s (a negative dist walks back).
static section_t *dir_section_at(section_t *s, float dist, int *count) {
	int n = 0;
	if (dist >= 0) {
		while (s->next && dist > dir_section_len(s)) {
			dist -= dir_section_len(s);
			s = s->next;
			n++;
		}
	}
	else {
		while (s->prev && -dist > dir_section_len(s->prev)) {
			dist += dir_section_len(s->prev);
			s = s->prev;
			n--;
		}
	}
	if (count) {
		*count = n;
	}
	return s;
}

static section_t *dir_section_ahead(section_t *s, int n) {
	for (int i = 0; i < n && s->next; i++) {
		s = s->next;
	}
	return s;
}

// The road's sideways unit vector and how far the base face reaches that way.
static vec3_t dir_road_side(section_t *s, float sgn, float *reach) {
	track_face_t *f = track_section_get_base_face(s);
	vec3_t along = vec3_sub((s->next ? s->next : s)->center, s->center);
	vec3_t side = vec3_cross(along, vec3(0, -1, 0));
	float sl = vec3_len(side);
	side = sl > 1e-3f ? vec3_mulf(side, 1.0f / sl) : vec3(1, 0, 0);
	float r = 0.0f;
	for (int k = 0; k < 2; k++) {
		for (int v = 0; v < 3; v++) {
			r = max(r, sgn * vec3_dot(vec3_sub(f[k].tris[0].vertices[v].pos, s->center), side));
		}
	}
	*reach = r;
	return side;
}

// Where along the road a distance from `s` lands: the section, and how far
// through it (0 to 1).
static section_t *dir_section_at_frac(section_t *s, float dist, float *frac) {
	while (dist >= 0 && s->next && dist > dir_section_len(s)) {
		dist -= dir_section_len(s);
		s = s->next;
	}
	while (dist < 0 && s->prev) {
		dist += dir_section_len(s->prev);
		s = s->prev;
	}
	float l = dir_section_len(s);
	*frac = l > 1.0f ? clamp(dist / l, 0.0f, 1.0f) : 0.0f;
	return s;
}

// The drone's place over one section: at least 3 m to the side of the ship,
// still over the road. (Passing above a ship on its own side of the road it
// looked straight down, where a look's heading is undefined, and the view
// spun.) `up` is its height there, in metres.
static vec3_t dir_drone_point(section_t *s, ship_t *ship, float *up) {
	float reach;
	vec3_t side = dir_road_side(s, dir.side, &reach);
	*up = s->enclosure >= DIR_ENCLOSED ? 2.2f : 4.5f;
	float lat = dir.side * fminf(3.5f * 140.0f, reach * 0.6f);
	float ship_lat = vec3_dot(vec3_sub(ship->position, s->center), side);
	if (dir.side * (lat - ship_lat) < 3.0f * 140.0f) {
		lat = ship_lat + dir.side * 3.0f * 140.0f;
	}
	if (dir.side * lat > reach * 0.9f) {
		lat = dir.side * reach * 0.9f;
	}
	vec3_t pos = vec3_add(s->center, vec3_mulf(side, lat));
	pos.y -= *up * 140.0f;
	return pos;
}

static bool dir_fixed(int mode) {
	return mode == DIR_TRACKSIDE || mode == DIR_KERB || mode == DIR_LONGLENS || mode == DIR_GANTRY;
}

// Is there a ship within `sections` behind the player?
static bool dir_pursuer(ship_t *ship, int sections) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (o == ship || flags_not(o->flags, SHIP_RACING)) {
			continue;
		}
		int gap = ship->total_section_num - o->total_section_num;
		if (gap >= 0 && gap <= sections) {
			return true;
		}
	}
	return false;
}

// The ship's heading, eased (DIR_HEADING_TAU), and its forward and level right.
static void dir_heading_update(ship_t *ship, float dt) {
	if (!dir.hd_live) {
		dir.hd_yaw = ship->angle.y;
		dir.hd_pitch = ship->angle.x;
		dir.hd_live = true;
		return;
	}
	float k = 1.0f - expf(-dt / DIR_HEADING_TAU);
	dir.hd_yaw = wrap_pi(dir.hd_yaw + wrap_pi(ship->angle.y - dir.hd_yaw) * k);
	dir.hd_pitch += wrap_pi(ship->angle.x - dir.hd_pitch) * k;
}

static vec3_t dir_heading(bool level) {
	float cx = level ? 1.0f : cosf(dir.hd_pitch), sx = level ? 0.0f : sinf(dir.hd_pitch);
	return vec3(-sinf(dir.hd_yaw) * cx, -sx, cosf(dir.hd_yaw) * cx);
}

static vec3_t dir_heading_right(void) {
	return vec3(cosf(dir.hd_yaw), 0.0f, sinf(dir.hd_yaw));
}

// Can a camera at `cam` see the ship at `at`: its hull, or the air two metres
// over it (a barrier's top can hide the hull and leave the ship in the shot).
static bool dir_sight(vec3_t cam, vec3_t at) {
	return !track_line_blocked(cam, vec3_add(at, vec3(0, -150.0f, 0)))
		|| !track_line_blocked(cam, vec3_add(at, vec3(0, -350.0f, 0)));
}

// The helicopter's place from a ship at `at` heading `fwd` (level).
static vec3_t dir_heli_from(vec3_t at, vec3_t fwd, float side) {
	vec3_t right = vec3(fwd.z, 0.0f, -fwd.x);
	vec3_t p = vec3_add(vec3_sub(at, vec3_mulf(fwd, 2600.0f)), vec3_mulf(right, side * 1100.0f));
	p.y -= 1700.0f;
	return p;
}

static vec3_t dir_level(vec3_t v) {
	v.y = 0.0f;
	float l = vec3_len(v);
	return l > 1e-3f ? vec3_mulf(v, 1.0f / l) : vec3(0, 0, 1);
}

// How much of the road the ship covers during a shot stays in that shot's
// sight: up to 30 points along it, from the ship to where the shot ends. Only
// the fixed cameras and the helicopter can lose the ship behind something;
// the rest ride with it.
static float dir_path_seen(const dir_shot_t *c, ship_t *ship) {
	int count;
	if (dir_fixed(c->mode)) {
		count = c->anchor_total - ship->total_section_num + (c->mode == DIR_LONGLENS ? -1 : c->mode == DIR_GANTRY ? 0 : 3);
	}
	else if (c->mode == DIR_HELI) {
		dir_section_at(ship->section, dir.v * c->len, &count);
	}
	else {
		return 1.0f;
	}
	count = clamp(count, 1, 120);
	int stride = max(1, count / 30);
	int seen = 0, total = 0;
	section_t *s = ship->section;
	// THE GANTRY is judged on the ship's APPROACH - the last sixteen sections
	// to the camera, two seconds or so - and waits out of the picture until
	// the ship comes into its sight (the pending shot's rule). Looking back
	// down the road it never sees round the bend before its straight, and
	// judged on the whole of a four-second shot's road it was refused ten
	// times in eleven, on Arridos and Karbonis alike (21 Nov, a reel's dry run).
	if (c->mode == DIR_GANTRY && count > DIR_GANTRY_APPROACH) {
		for (int k = 0; k < count - DIR_GANTRY_APPROACH && s->next; k++) {
			s = s->next;
		}
		count = DIR_GANTRY_APPROACH;
		stride = 1;
	}
	for (int i = 0; i <= count && s; i += stride) {
		vec3_t p = s->center;
		vec3_t cam = c->pos;
		if (c->mode == DIR_HELI) {
			cam = dir_heli_from(p, dir_level(vec3_sub((s->next ? s->next : s)->center, s->center)), c->side);
		}
		seen += dir_sight(cam, p);
		total++;
		for (int k = 0; k < stride && s; k++) {
			s = s->next;
		}
	}
	return total ? (float)seen / (float)total : 1.0f;
}

// A moving shot's angles eased a little, so a ship passing close under a
// camera - a drone over it - whips the view round rather than flipping it.
static void dir_ease_angles(camera_t *camera, float dt) {
	if (!dir.ang_live) {
		dir.ang_x = camera->angle.x;
		dir.ang_y = camera->angle.y;
		dir.ang_live = true;
		return;
	}
	float k = 1.0f - expf(-dt / 0.07f);
	dir.ang_y = wrap_pi(dir.ang_y + wrap_pi(camera->angle.y - dir.ang_y) * k);
	dir.ang_x += (camera->angle.x - dir.ang_x) * k;
	camera->angle.x = dir.ang_x;
	camera->angle.y = dir.ang_y;
}

// A shot that cannot be set where the ship is takes another.
static int dir_resolve(int mode, ship_t *ship) {
	if (mode == DIR_HELI && director_enclosed(ship->section, DIR_HELI_BEHIND, DIR_HELI_AHEAD, NULL) > 0) {
		return DIR_DRONE;
	}
	if (dir_fixed(mode)) {
		int looked = 0;
		int in = director_enclosed(ship->section, 0, mode == DIR_LONGLENS ? 26 : 10, &looked);
		if (in > 0 && in < looked) {
			return DIR_CHASE;
		}
	}
	if (mode == DIR_REAR && !dir_pursuer(ship, 12)) {
		return DIR_REVERSE;
	}
	return mode;
}

// Can this shot's camera see the ship - now, or where it will be 0.4 s on
// (the author: "within ms of coming around a corner")? Fixed cameras and the
// helicopter can be behind a wall or a hill; the rest ride with the ship.
static vec3_t dir_heli_pos(ship_t *ship, float side) {
	return dir_heli_from(ship->position, dir.hd_live ? dir_heading(true) : dir_level(ship->dir_forward), side);
}

static bool dir_shot_sees(const dir_shot_t *c, ship_t *ship) {
	vec3_t cam;
	if (dir_fixed(c->mode)) {
		cam = c->pos;
	}
	else if (c->mode == DIR_HELI) {
		cam = dir_heli_pos(ship, c->side);
	}
	else if (c->mode == DIR_REVERSE) {
		cam = vec3_add(vec3_add(ship->position, vec3_mulf(dir_level(ship->dir_forward), 1150.0f)), vec3(0, -320.0f, 0));
		return dir_sight(cam, ship->position);
	}
	else if (c->mode == DIR_DRONE) {
		section_t *s = dir_section_at(ship->section, c->drone_from, NULL);
		cam = vec3_add(s->center, vec3(0, -4.5f * 140.0f, 0));
		return dir_sight(cam, ship->position);
	}
	else {
		return true;
	}
	// A fixed camera takes over only when it has the hull in sight NOW (11 Nov):
	// let in on where the ship would be, it opened staring at the underside of
	// the road for up to a second. The shot waits (dir.pend) instead.
	if (dir_fixed(c->mode)) {
		return !track_line_blocked(cam, vec3_add(ship->position, vec3(0, -150.0f, 0)));
	}
	// Now, 0.4 s on in a straight line, or 1.2 s on ALONG THE ROAD - a
	// camera set up round a corner sees the ship only as it rounds it, and
	// a straight extrapolation never gets there (the first kerb for a wall
	// hit waited its whole lead and was dropped).
	vec3_t now = ship->position;
	vec3_t soon = vec3_add(now, vec3_mulf(ship->velocity, 0.4f));
	section_t *on = dir_section_at(ship->section, vec3_len(ship->velocity) * 1.2f, NULL);
	vec3_t later = on->center;
	return dir_sight(cam, now) || dir_sight(cam, soon) || dir_sight(cam, later);
}

// `up` above the road's own plane at p, along its normal. The side vector is
// level and the road banks and climbs, so a height added to y alone left a
// kerb camera under the road on the low side of a banked bend (11 Nov).
static vec3_t dir_over_road(section_t *s, vec3_t p, float up) {
	track_face_t *f = track_section_get_base_face(s);
	float h = vec3_dot(vec3_sub(p, f->tris[0].vertices[0].pos), f->normal);
	return vec3_add(p, vec3_mulf(f->normal, up - h));
}

// A fixed camera's place at section s, on `side` of the road.
static void dir_place_fixed(int mode, section_t *s, float side) {
	float reach;
	vec3_t sv = dir_road_side(s, side, &reach);
	if (mode == DIR_TRACKSIDE) {
		// Above the road's edge, four metres up: over the barrier's 3 m bank,
		// so a ship that has just passed is not hidden behind it.
		dir.pos = dir_over_road(s, vec3_add(s->center, vec3_mulf(sv, side * clamp(reach * 0.85f, 300.0f, 1400.0f))), 560.0f);
	}
	else if (mode == DIR_KERB) {
		// On the edge itself, 1.2 m up - the height the rule that keeps every
		// camera off the road lifts it to anyway, and what is checked below.
		dir.pos = dir_over_road(s, vec3_add(s->center, vec3_mulf(sv, side * clamp(reach * 0.92f, 250.0f, 1400.0f))), 170.0f);
	}
	else if (mode == DIR_GANTRY) {
		// Over the centre line, six metres up - or a metre under a roof.
		track_face_t *f = track_section_get_base_face(s);
		float roof = track_line_hit(vec3_add(s->center, vec3_mulf(f->normal, 200.0f)), vec3_add(s->center, vec3_mulf(f->normal, 1400.0f)));
		float h = roof < 1.0f ? fminf(840.0f, 200.0f + roof * 1200.0f - 150.0f) : 840.0f;
		dir.pos = dir_over_road(s, s->center, h);
	}
	else {
		// On the road, a quarter of the way to one edge, 2.1 m up, looking
		// back down the road at the ship coming on.
		dir.pos = dir_over_road(s, vec3_add(s->center, vec3_mulf(sv, side * clamp(reach * 0.25f, 100.0f, 500.0f))), 300.0f);
	}
}

static void dir_commit(const dir_shot_t *c, ship_t *ship, const char *why) {
	dir.shot++;
	dir.prev_mode = dir.mode;
	dir.mode = c->mode;
	dir.len = c->len;
	dir.pos = c->pos;
	dir.anchor = c->anchor;
	dir.anchor_total = c->anchor_total;
	dir.side = c->side;
	dir.drone_from = c->drone_from;
	dir.drone_to = c->drone_to;
	dir.pip_mode = c->pip_mode;
	dir.event_kind = c->event_kind;
	dir.subject = c->subject;
	dir.pair = c->pair;
	dir.guard = 1.0f;
	dir.hd_live = false;
	dir.prev_for_event = c->for_event;
	dir.t = 0.0f;
	dir.sm_live = false;
	dir.ang_live = false;
	dir.blocked_t = 0.0f;
	dir.squeezed_t = 0.0f;
	dir.fov_target = 0.0f;
	dir.pend_on = false;
	dir.dof = -1.0f;   // set, not eased, on the cut
	if (autopilot_camera_debug()) {
		printf("director: shot %d %s%s %.1f s%s%s at section %d, race %.1f s%s%s%s\n", dir.shot, dir_names[dir.mode], c->subject >= 0 ? " (RIVAL)" : "",
			dir.len, c->for_event ? " for " : "", c->for_event ? race_event_names_dir(c->event_kind) : " (filler)",
			ship->section->num, dir.race_t,
			dir.pip_mode >= 0 ? ", pip " : "", dir.pip_mode >= 0 ? dir_names[dir.pip_mode] : "", why);
	}
}

// The chase, from scratch, while a shot waits: a fixed camera the ship has
// passed must not stare at its own bank.
static void dir_hold_chase(camera_t *camera) {
	dir.mode = DIR_CHASE;
	dir.sm_live = false;
	dir.fov_target = 0.0f;
	camera->cine_live = false;
}

static bool dir_ship_filmable(int pilot) {
	return pilot >= 0 && pilot < NUM_PILOTS && pilot != g.pilot
		&& flags_is(g.ships[pilot].flags, SHIP_VISIBLE) && flags_not(g.ships[pilot].flags, SHIP_ELIMINATED);
}

static void director_cut(camera_t *camera, ship_t *ship) {
	dir_shot_t c;
	memset(&c, 0, sizeof(c));
	c.pip_mode = -1;
	c.subject = c.pair = -1;
	ship = &g.ships[g.pilot];   // the planning is from the player, whoever the last shot followed
	c.event_kind = -1;
	dir.v = max(vec3_len(ship->velocity), 2000.0f);
	float now = dir.race_t;

	// The next event there is still time to set up for.
	const race_event_t *ev = NULL;
	while (dir.next_event < dir.events_len && (dir.events[dir.next_event].t < now + 0.4f || dir.events[dir.next_event].kind == RACE_EV_SHOT)) {
		dir.next_event++;
	}
	if (dir.next_event < dir.events_len) {
		ev = &dir.events[dir.next_event];
	}
	float lead = ev ? ev->t - now : 1e9f;
	bool for_event = false;
	float len;
	// LENGTHS (the author, 20 Oct: "cuts are too frequent ... some views can stick
	// for several seconds, although frequent fast cuts are fun, for impact"):
	// fillers 6.5-11 s, event shots a little past the moment, and after a
	// hit, a collision, an explosion or a pass a short IMPACT cut two times
	// in five.
	bool impact = dir.prev_for_event && dir_rand(9) < 0.4f
		&& (dir.event_kind == RACE_EV_HIT || dir.event_kind == RACE_EV_COLLISION || dir.event_kind == RACE_EV_EXPLOSION || dir.event_kind == RACE_EV_PASS);
	if (ev && lead <= 3.6f) {
		for_event = true;
	}
	else if (ev && lead < 9.5f) {
		// A filler that ends 2.8 s before it, if that leaves a shot at all;
		// otherwise the event's shot starts now, early.
		len = lead - 2.8f;
		for_event = len < 4.5f;
	}
	else {
		len = impact ? 2.5f + dir_rand(1) * 1.0f : 6.5f + dir_rand(1) * 4.5f;
		if (ev) {
			len = fminf(len, fmaxf(lead - 2.8f, 4.5f));
		}
	}
	int mode;
	uint32_t exclude = 1u << dir.mode;
	// After a kerb's quick pass the next shot is a long one, never another
	// fixed camera.
	if (dir.mode == DIR_KERB) {
		exclude |= (1u << DIR_TRACKSIDE) | (1u << DIR_LONGLENS);
	}
	if (dir.no_fixed_once) {
		exclude |= (1u << DIR_TRACKSIDE) | (1u << DIR_KERB) | (1u << DIR_LONGLENS) | (1u << DIR_HELI) | (1u << DIR_GANTRY);
		dir.no_fixed_once = false;
	}
	if (for_event) {
		// A rival the player is mixed up with: who it passed or was passed by,
		// who it hit or was hit by, or who it ran into.
		int me = g.pilot, rival = -1;
		float chance = 0.0f;
		if ((ev->kind == RACE_EV_PASS || ev->kind == RACE_EV_PASSED) && ev->other >= 0) {
			rival = ev->other;
			chance = ev->kind == RACE_EV_PASS ? 0.4f : 0.7f;
		}
		else if (ev->kind == RACE_EV_HIT && ev->other == me && ev->ship != me) {
			rival = ev->ship;
			chance = 0.75f;
		}
		else if (ev->kind == RACE_EV_HIT && ev->ship == me && ev->other >= 0) {
			rival = ev->other;
			chance = 0.75f;
		}
		else if (ev->kind == RACE_EV_COLLISION && (ev->ship == me || ev->other == me)) {
			rival = ev->ship == me ? ev->other : ev->ship;
			chance = 0.5f;
		}
		if (dir_ship_filmable(rival)) {
			if (dir_rand(11) < chance) {
				c.subject = rival;
				c.pair = me;
				ship = &g.ships[rival];
				dir.v = max(vec3_len(ship->velocity), 2000.0f);
			}
			else {
				c.pair = rival;
			}
		}
		mode = dir_pick(c.subject >= 0 ? dir_w_rival : dir_w_event[ev->kind], exclude, 2);
		len = lead + 2.4f + dir_rand(3) * 1.2f;
		// Events soon after it are covered by the same shot.
		for (int k = dir.next_event + 1; k < dir.events_len && dir.events[k].t < ev->t + 2.5f; k++) {
			len = fmaxf(len, dir.events[k].t - now + 1.8f);
		}
		c.event_kind = ev->kind;
		// Slow motion round the moment itself - most of the time, never
		// twice within five seconds, never for a fire or the finish.
		bool slow_kind = ev->kind != RACE_EV_FIRE && ev->kind != RACE_EV_FINISH
			&& !(ev->kind == RACE_EV_WALL && ev->strength < 0.6f);
		// 21 Nov (the author: "reduce by 30% the number of slow motion sections in
		// replays"): one event in two, not seven in ten, and not within six
		// and a half seconds of the last (five). The weapon camera's own
		// slow motion is its own and is unchanged.
		if (slow_kind && dir_rand(4) < 0.49f && ev->t - dir.last_slow_end > 6.5f) {
			float pre = ev->kind == RACE_EV_JUMP ? 0.1f : 0.5f;
			float post = ev->kind == RACE_EV_JUMP ? 0.7f : 0.8f;
			dir.slow_from = ev->t - pre;
			dir.slow_to = ev->t + post;
			dir.last_slow_end = dir.slow_to;
		}
	}
	else {
		mode = dir_pick(dir_w_filler, exclude, 2);
		// A long lens cut before the ship arrives shows a dot down the road.
		if (mode == DIR_LONGLENS && len < 5.5f) {
			mode = DIR_TRACKSIDE;
		}
		// So does a gantry: it wants the approach.
		if (mode == DIR_GANTRY && len < 4.5f) {
			mode = DIR_KERB;
		}
	}
	int asked = mode;
	// The harness's forced cycle (a sheet of every shot): no event planning.
	if (autopilot_replay_shot(dir.shot + 1) >= 0) {
		mode = asked = clamp(autopilot_replay_shot(dir.shot + 1), 0, DIR_NUM - 1);
		if (mode == DIR_WEAPON) {
			mode = asked = DIR_CHASE;
		}
		len = 4.0f;
		c.event_kind = -1;
		for_event = false;
		dir.slow_from = dir.slow_to = -1.0f;
	}
	mode = dir_resolve(mode, ship);
	c.mode = mode;
	c.for_event = for_event;
	c.len = fmaxf(len, 2.0f);
	c.side = dir_rand(5) < 0.5f ? 1.0f : -1.0f;
	// A fixed camera stands on the side AWAY from a ship hugging a wall: set
	// on the wall's own side it looked down at the barrier's bank while the
	// ship passed under it, hidden (the first wall-hit capture).
	if (dir_fixed(mode) && ship->section) {
		float reach;
		vec3_t sv = dir_road_side(ship->section, 1.0f, &reach);
		float lat = vec3_dot(vec3_sub(ship->position, ship->section->center), sv);
		if (fabsf(lat) > reach * 0.3f) {
			c.side = lat > 0.0f ? -1.0f : 1.0f;
		}
	}

	// The second camera: an onboard under a wide main, the rear camera under
	// a reverse chase or the chase. About two shots in five.
	bool pip_roll = autopilot_replay_pip() == 2 || dir_rand(6) < 0.4f;
	if (pip_roll) {
		if (mode == DIR_TRACKSIDE || mode == DIR_KERB || mode == DIR_LONGLENS || mode == DIR_HELI || mode == DIR_DRONE || mode == DIR_GANTRY) {
			c.pip_mode = DIR_BUMPER;
		}
		else if (mode == DIR_REVERSE || mode == DIR_CHASE) {
			c.pip_mode = dir_pursuer(ship, 12) ? DIR_REAR : -1;
		}
	}

	if (dir_fixed(mode)) {
		// Where the camera stands: for an event, a section past where the
		// ship will be when it happens; otherwise a few sections on.
		section_t *s;
		int n = 0;
		if (for_event) {
			s = dir_section_at(ship->section, dir.v * lead, &n);
			s = dir_section_ahead(s, mode == DIR_LONGLENS ? 10 : 1);
			n += mode == DIR_LONGLENS ? 10 : 1;
		}
		else if (mode == DIR_KERB) {
			// The kerb is a quick shot by design: the ship fills the frame as
			// it passes, seven sections on.
			n = 7;
			s = dir_section_ahead(ship->section, n);
		}
		else {
			// A trackside or long lens stands as far down the road as the
			// shot is long (the zoom holds the ship meanwhile): placed seven
			// sections ahead it was passed within two seconds whatever length
			// was planned, which is most of what read as frequent cutting.
			s = dir_section_at(ship->section, dir.v * fmaxf(len - 1.2f, 1.0f), &n);
			if (n < 7) {
				s = dir_section_ahead(ship->section, 7 - n);
				n = 7;
			}
			s = dir_section_ahead(s, 1);
			n += 1;
		}
		c.anchor = s;
		c.anchor_total = ship->total_section_num + n;
		// Placed, then checked against the forest: a camera behind a tree
		// saw a tree (Karbonis, measured on a capture). The other side next,
		// then the drone instead.
		bool clear = false;
		for (int attempt = 0; attempt < 2 && !clear; attempt++) {
			if (attempt) {
				c.side = -c.side;
			}
			dir_place_fixed(mode, s, c.side);
			c.pos = dir.pos;
			clear = true;
			section_t *look = s;
			for (int i = 0; i < 6 && look->prev; i++) {
				look = look->prev;
			}
			for (int i = 0; i < 9 && look && clear; i++, look = look->next) {
				clear = !scene_forest_blocks(c.pos, vec3_add(look->center, vec3(0, -250.0f, 0)));
			}
			// And no tree beside the camera: one 8 m off fills a third of the
			// frame whichever way the camera pans (Karbonis section 44).
			if (scene_forest_near(c.pos, 8.0f * 140.0f) > 0) {
				clear = false;
			}
			// And inside the track: on the road's side of every barrier and
			// wall, not against one, and in the open air under no overhang
			// unless it is a tunnel (11 Nov).
			track_face_t *base = track_section_get_base_face(s);
			if (track_line_blocked(vec3_add(s->center, vec3_mulf(base->normal, 200.0f)), c.pos)
				|| track_point_clearance(c.pos, 45.0f, NULL) < 45.0f
				|| (s->enclosure < DIR_ENCLOSED && track_line_hit(c.pos, vec3_add(c.pos, vec3_mulf(base->normal, 4.0f * 140.0f))) < 1.0f)) {
				clear = false;
				if (autopilot_camera_debug()) {
					printf("director: %s on side %+.0f stands outside the track or against it\n", dir_names[mode], c.side);
				}
			}
			// And the ship in its sight over most of the road it will pass
			// along: a camera that sees one bend of it and then a building
			// was the commonest 2097 fault.
			if (clear) {
				float seen = dir_path_seen(&c, ship);
				clear = seen >= DIR_PATH_SEEN;
				if (!clear && autopilot_camera_debug()) {
					printf("director: %s on side %+.0f sees %.0f%% of the ship's road\n", dir_names[mode], c.side, seen * 100.0f);
				}
			}
		}
		if (!clear) {
			// The drone or the reverse chase instead - both ride with the
			// ship - or a 2097 replay, its scenery close round the road, is
			// nothing but drones.
			int instead = dir_rand(10) < 0.72f ? DIR_DRONE : DIR_REVERSE;
			if (autopilot_camera_debug()) {
				printf("director: %s blocked on both sides, %s instead\n", dir_names[mode], dir_names[instead]);
			}
			mode = c.mode = instead;
		}
	}
	if (mode == DIR_HELI) {
		float seen = dir_path_seen(&c, ship);
		if (seen < DIR_PATH_SEEN) {
			c.side = -c.side;
			float other = dir_path_seen(&c, ship);
			if (other < DIR_PATH_SEEN) {
				if (autopilot_camera_debug()) {
					printf("director: helicopter sees %.0f%% / %.0f%% of the ship's road, drone instead\n", seen * 100.0f, other * 100.0f);
				}
				mode = c.mode = DIR_DRONE;
			}
		}
	}
	if (mode == DIR_DRONE) {
		// Ahead of the ship by 45 m, falling back to 12 m behind over the shot
		// - but never faster than 9 m/s against it, so a short shot does not
		// pass: an event's drone of three seconds swept past at 19 m/s, and
		// the look swung through half a turn in a fraction of a second.
		c.drone_from = 45.0f * 140.0f;
		c.drone_to = fmaxf(-12.0f * 140.0f, c.drone_from - 9.0f * 140.0f * c.len);
	}
	if (autopilot_camera_debug() && asked != mode) {
		printf("director: asked %s, resolved %s\n", dir_names[asked], dir_names[mode]);
	}

	// THE LINE OF SIGHT (the author: "some cams are looking at far off ships
	// through walls for a few seconds"): a camera that cannot see the ship,
	// nor where it will be in 0.4 s, does not take over yet. The shot waits
	// (dir.pend) while the current one carries on - the chase, if the current
	// camera is a fixed one the ship has passed - and takes over the moment
	// the ship comes into its sight, or is dropped after 2.5 s.
	if (!dir_shot_sees(&c, ship)) {
		dir.pend = c;
		dir.pend_on = true;
		dir.pend_wait = 0.0f;
		dir.len = dir.t + 3.0f;
		if (dir_fixed(dir.mode) && ship->total_section_num > dir.anchor_total) {
			dir_hold_chase(camera);
		}
		if (autopilot_camera_debug()) {
			printf("director: %s cannot see the ship yet - waiting (race %.1f s)\n", dir_names[c.mode], dir.race_t);
		}
		return;
	}
	dir_commit(&c, ship, "");
}

void camera_director_start(camera_t *camera, uint32_t seed, const race_event_t *events, int events_len) {
	memset(&dir, 0, sizeof(dir));
	dir.on = true;
	dir.seed = seed;
	dir.shot = -1;
	dir.mode = dir.prev_mode = DIR_CHASE;
	dir.speed = 1.0f;
	dir.events = events;
	dir.events_len = events_len;
	dir.slow_from = dir.slow_to = -1.0f;
	dir.last_slow_end = -100.0f;
	dir.w_last_end = -100.0f;
	dir.event_kind = -1;
	dir.pip_mode = -1;
	camera->cine_live = false;
}

void camera_director_stop(camera_t *camera) {
	dir.on = false;
	dir.speed = 1.0f;
	director_fov = 0.0f;
	camera->cine_live = false;
}

float camera_director_speed(void) {
	return dir.on ? dir.speed : 1.0f;
}

bool camera_director_slow(void) {
	return dir.on && dir.speed < 0.85f;
}

float camera_director_dof(void) {
	return dir.on ? fmaxf(dir.dof, 0.0f) : 0.0f;
}

// Whether the director's camera rides with the ship (the chases, the onboards,
// the drone, the helicopter) rather than standing on the ground: a replay's
// render-time lead (race_draw) moves the ones that ride.
bool camera_director_moving(void) {
	return dir.on && !dir_fixed(dir.mode);
}

// Whether the camera in use rides with the player's ship - the director's
// moving shots, or the game's own chase and cockpit views - so the draw lead
// (race_draw) moves it with the drawn hull.
bool camera_rides_with_ship(void) {
	if (dir.on) {
		return !dir_fixed(dir.mode);
	}
	return g.camera.update_func == camera_update_race_external || g.camera.update_func == camera_update_race_internal;
}

int camera_director_mode(void) {
	return dir.on ? dir.mode : -1;
}

bool camera_director_onboard(void) {
	return dir.on && dir.mode == DIR_BUMPER;
}

static void camera_look_at(camera_t *camera, vec3_t at) {
	vec3_t target = vec3_sub(at, camera->position);
	float height = sqrtf(target.x * target.x + target.z * target.z);
	camera->angle.x = -atan2f(target.y, height);
	camera->angle.y = -atan2f(target.x, target.z);
	camera->angle.z = 0.0f;
}

// A moving camera eased toward where it should be - RELATIVE TO THE SHIP.
// Smoothing the world position was measured wrong: a smoother tracking a
// target moving at 25,000 units a second lags by the speed times its time
// constant, 25 m at 0.14 s, which put the "reverse" camera behind the ship
// looking the other way. So the OFFSET from the ship is smoothed (the ship's
// own x and z taken exactly, its height eased a little, so the magnet
// spring's bounce stays out of the picture), and the look is an offset too.
static float road_height_blend(vec3_t p, section_t *near, vec3_t *n);

static void dir_smooth(camera_t *camera, ship_t *ship, vec3_t off, vec3_t at_off, float tau, float tau_at, float dt) {
	if (!dir.sm_live) {
		dir.sm_pos = off;
		dir.sm_at = at_off;
		dir.sm_y = ship->position.y;
		dir.sm_h = road_height_blend(ship->position, ship->section, &(vec3_t){0});
		dir.sm_live = true;
	}
	float k = 1.0f - expf(-dt / tau);
	float ka = 1.0f - expf(-dt / tau_at);
	dir.sm_pos = vec3_add(dir.sm_pos, vec3_mulf(vec3_sub(off, dir.sm_pos), k));
	dir.sm_at = vec3_add(dir.sm_at, vec3_mulf(vec3_sub(at_off, dir.sm_at), ka));
	// The height it rides at follows the ROAD, with the ship's magnet bounce
	// (a metre or so, twice a second) eased out: following the ship's own
	// height the camera bobbed with it, and the whole world with the camera
	// (8 Nov). A jump's height is let through by the clamp.
	vec3_t road_up;
	float h = road_height_blend(ship->position, ship->section, &road_up);
	dir.sm_h += (h - dir.sm_h) * (1.0f - expf(-dt / 0.5f));
	dir.sm_y = ship->position.y + road_up.y * clamp(dir.sm_h - h, -250.0f, 250.0f);
	vec3_t ref = vec3(ship->position.x, dir.sm_y, ship->position.z);
	camera->position = vec3_add(ref, dir.sm_pos);
	dir.look_pt = vec3_add(ref, dir.sm_at);
	camera_look_at(camera, dir.look_pt);
}

// A fixed camera's look, eased a little (the lag is the ship's speed times
// the time constant: 0.05 s is 9 m, under a degree at the long lens's range).
static void dir_look_eased(camera_t *camera, vec3_t at, float tau, float dt) {
	if (!dir.sm_live) {
		dir.sm_at = at;
		dir.sm_live = true;
	}
	dir.sm_at = vec3_add(dir.sm_at, vec3_mulf(vec3_sub(at, dir.sm_at), 1.0f - expf(-dt / tau)));
	dir.look_pt = dir.sm_at;
	camera_look_at(camera, dir.sm_at);
}

// The onboard cameras, shared by the main shot and the picture in picture.
static void dir_bumper(camera_t *camera, ship_t *ship) {
	// 20 ahead of the hull's own nose (7 Nov; a fixed 440 since 18 Oct, when
	// the hulls all reached +420 and the near plane cut the nose and flashed
	// a bar of livery across the shot): WipEout 3's AG Systems reaches +482
	// and Icaras +473, so with them the camera stood inside the nose and the
	// hull swept through the view (the author, in replays). ship_t.hull_nose is
	// measured from each hull as it is loaded.
	camera->position = vec3_sub(vec3_add(ship->position, vec3_mulf(ship->dir_forward, fmaxf(ship->hull_nose, 420.0f) + 20.0f)), vec3_mulf(ship->dir_up, -40.0f));
	camera->angle = vec3(ship->angle.x, ship->angle.y, ship->angle.z * 0.5f);
}

static void dir_rear(camera_t *camera, ship_t *ship) {
	// Over the tail, looking back and a little down at whoever follows.
	camera->position = vec3_add(vec3_sub(ship->position, vec3_mulf(ship->dir_forward, 280.0f)), vec3_mulf(ship->dir_up, 150.0f));
	vec3_t at = vec3_sub(vec3_sub(ship->position, vec3_mulf(ship->dir_forward, 4000.0f)), vec3_mulf(ship->dir_up, 150.0f));
	camera_look_at(camera, at);
	camera->angle.z = ship->angle.z * 0.5f;
}

bool camera_director_pip(camera_t *cam, ship_t *ship, float *fov, const char **label) {
	if (!dir.on || dir.pip_mode < 0 || !ship->section) {
		return false;
	}
	cam->section = ship->section;
	if (dir.pip_mode == DIR_REAR) {
		dir_rear(cam, ship);
		*label = "REAR CAM";
	}
	else {
		dir_bumper(cam, ship);
		*label = "ONBOARD";
	}
	*fov = 73.75f;
	return true;
}

// The camera's height above the road, along the road's normal, BLENDED between
// the planes of the section it is over and its neighbour by where it stands
// along the road (27 Oct). Each section's road is its own plane and on a steep
// drop they meet at sharp kinks: measured against the nearest section's plane
// alone, the height jumped from 2 m under the road to 5 m over it as the
// nearest section changed (Vostok's drop into the tunnel, sections 157-160),
// and the rules that hold a camera in the track pulled it by as much - the
// replay camera swung up and down by twenty metres. `n` is the blended normal.
static float road_height_blend(vec3_t p, section_t *near, vec3_t *n) {
	section_t *a = near, *b = near->next;
	vec3_t seg = vec3_sub(b->center, a->center);
	float sl = vec3_dot(seg, seg);
	float t = sl > 1.0f ? vec3_dot(vec3_sub(p, a->center), seg) / sl : 0.0f;
	if (t < 0.0f && near->prev) {
		a = near->prev;
		b = near;
		seg = vec3_sub(b->center, a->center);
		sl = vec3_dot(seg, seg);
		t = sl > 1.0f ? vec3_dot(vec3_sub(p, a->center), seg) / sl : 1.0f;
	}
	t = clamp(t, 0.0f, 1.0f);
	track_face_t *fa = track_section_get_base_face(a), *fb = track_section_get_base_face(b);
	float ha = vec3_dot(vec3_sub(p, fa->tris[0].vertices[0].pos), fa->normal);
	float hb = vec3_dot(vec3_sub(p, fb->tris[0].vertices[0].pos), fb->normal);
	vec3_t nn = vec3_add(vec3_mulf(fa->normal, 1.0f - t), vec3_mulf(fb->normal, t));
	float nl = vec3_len(nn);
	*n = nl > 1e-4f ? vec3_mulf(nn, 1.0f / nl) : fa->normal;
	return ha + (hb - ha) * t;
}

// The roof over the road under a camera standing h above it (along the
// road's normal n): a ray up from the road into the kept soup; DIR_ROOF_PROBE
// where it meets nothing (27 Oct). A section counts as enclosed by rays out to
// the pack's reach - 100 m on Vostok Island - so a cavern fifteen metres high
// was held to a 2.6 m tunnel's roof, and the drone stood on the floor while
// the ship jumped fifteen metres over it.
#define DIR_ROOF_PROBE (40.0f * 140.0f)

static float dir_roof_over(vec3_t p, float h, vec3_t n) {
	vec3_t road = vec3_sub(p, vec3_mulf(n, h));
	vec3_t a = vec3_add(road, vec3_mulf(n, 0.5f * 140.0f));
	vec3_t b = vec3_add(road, vec3_mulf(n, DIR_ROOF_PROBE));
	return 0.5f * 140.0f + track_line_hit(a, b) * (DIR_ROOF_PROBE - 0.5f * 140.0f);
}

int camera_director_subject(void) {
	return (dir.on && dir_ship_filmable(dir.subject)) ? dir.subject : g.pilot;
}

// NEVER THROUGH THE WORLD (8 and 11 Nov; the author: "on the odd replay it still can
// break through the wall ... usually in tight turns or near jumps"). The last
// word on where a moving camera stands, after every other rule has moved it.
//
// The lens is a sphere of DIR_LENS_R. Its centre stands on the ship's side of
// the first surface on the line from the ship; it is then pushed off whatever
// the sphere touches, which is what a margin along that line cannot do - at a
// grazing angle, the usual one along a wall in a bend, 0.7 m along the line
// was a few centimetres off the wall and the near plane went through it.
// Measured before: the lens within a centimetre of a wall on most circuits,
// and on the far side of one in episodes of up to 0.6 s.
#define DIR_LENS_R (0.6f * 140.0f)
#define DIR_SQUEEZED_M 3.0f
#define DIR_SQUEEZED_CUT 0.18f

static void dir_contain_ref(camera_t *camera, vec3_t ref, float dt);
static void dir_contain(camera_t *camera, ship_t *ship, float dt) {
	if (!ship->section) {
		return;
	}
	// The onboard rides the nose, so there is nowhere to draw it in to: the
	// moment the nose comes up against something the chase takes over.
	if (dir.mode == DIR_BUMPER) {
		if (track_point_clearance(camera->position, 60.0f, NULL) < 60.0f) {
			if (autopilot_camera_debug()) {
				printf("director: shot %d onboard against a wall at race %.1f s - the chase takes over\n", dir.shot, dir.race_t);
			}
			dir_hold_chase(camera);
		}
		return;
	}
	// A fixed camera was checked where it was placed; the roof rule can still
	// have moved it, so it is only pushed off what it now touches.
	if (dir_fixed(dir.mode)) {
		for (int i = 0; i < 3; i++) {
			vec3_t away = vec3(0, 0, 0);
			float clr = track_point_clearance(camera->position, 45.0f, &away);
			if (clr >= 45.0f) {
				break;
			}
			camera->position = vec3_add(camera->position, vec3_mulf(away, 46.0f - clr));
		}
		return;
	}
	vec3_t up = track_section_get_base_face(ship->section)->normal;
	vec3_t ref = vec3_add(ship->position, vec3_mulf(up, 150.0f));
	// The line is measured from inside the track. A hull that has sunk into a
	// bank puts this point behind it, and a camera on the wrong side of the
	// bank then has a clear line to the ship; so it is held to the road's side
	// of the line up from the middle of the ship's own section.
	// Only for a ship near the road: one riding six or nine metres up a wall
	// is out there itself, and a camera held on the road looks at the wall.
	vec3_t mid = vec3_add(ship->section->center, vec3_mulf(up, 200.0f));
	vec3_t road_n;
	float in = road_height_blend(ship->position, ship->section, &road_n) < 3.0f * 140.0f ? track_line_hit(mid, ref) : 1.0f;
	if (in < 1.0f) {
		ref = vec3_add(mid, vec3_mulf(vec3_sub(ref, mid), fmaxf(in - 60.0f / fmaxf(vec3_len(vec3_sub(ref, mid)), 1.0f), 0.0f)));
	}
	dir_contain_ref(camera, ref, dt);
}

// The camera held on `ref`'s side of every surface and off whatever its lens
// touches: `ref` is a point inside the track that the shot is about (over the
// ship; for the weapon camera the weapon, then the struck ship).
static void dir_contain_ref(camera_t *camera, vec3_t ref, float dt) {
	vec3_t want = camera->position;
	vec3_t line = vec3_sub(want, ref);
	float span = fmaxf(vec3_len(line), 1.0f);
	float f = track_line_hit(ref, want);
	float safe = f >= 1.0f ? 1.0f : fmaxf(f - DIR_LENS_R / span, 0.0f);
	if (safe < dir.guard) {
		dir.guard = safe;   // drawn in at once, let back out slowly
	}
	else {
		dir.guard += (safe - dir.guard) * (1.0f - expf(-dt / 0.3f));
	}
	vec3_t p = vec3_add(ref, vec3_mulf(line, fminf(dir.guard, 1.0f)));
	// Pushed off whatever the sphere touches; a few passes for a corner.
	for (int i = 0; i < 4; i++) {
		vec3_t away = vec3(0, 0, 0);
		float clr = track_point_clearance(p, DIR_LENS_R, &away);
		if (clr >= DIR_LENS_R) {
			break;
		}
		p = vec3_add(p, vec3_mulf(away, DIR_LENS_R - clr + 1.0f));
	}
	// A push in a corner can land it past another surface: back along the line
	// to the furthest point that still is on the ship's side.
	if (track_line_blocked(ref, p)) {
		float lo = 0.0f, hi = 1.0f;
		vec3_t d = vec3_sub(p, ref);
		for (int i = 0; i < 7; i++) {
			float mid = 0.5f * (lo + hi);
			if (track_line_blocked(ref, vec3_add(ref, vec3_mulf(d, mid)))) {
				hi = mid;
			}
			else {
				lo = mid;
			}
		}
		lo *= 0.9f;
		// And not left against whatever stopped it.
		for (int i = 0; i < 8 && lo > 0.02f && track_point_clearance(vec3_add(ref, vec3_mulf(d, lo)), 45.0f, NULL) < 45.0f; i++) {
			lo *= 0.8f;
		}
		p = vec3_add(ref, vec3_mulf(d, lo));
	}
	bool moved = vec3_len(vec3_sub(p, want)) > 1.0f;
	if (moved) {
		camera->position = p;
		if (dir.mode != DIR_CHASE && dir.mode != DIR_REAR) {
			camera_look_at(camera, dir.look_pt);
		}
		if (autopilot_camera_trace()) {
			printf("dirguard: %.4f mode %d guard %.2f moved %.0f\n", dir.race_t, dir.mode, dir.guard, vec3_len(vec3_sub(p, want)));
		}
	}
	// Squeezed against the ship by the walls of a bend, a shot that stands off
	// the ship has nothing left to show but the hull: the chase takes over.
	if (dir.mode == DIR_DRONE || dir.mode == DIR_REVERSE || dir.mode == DIR_HELI) {
		bool squeezed = moved && vec3_len(vec3_sub(p, ref)) < DIR_SQUEEZED_M * 140.0f;   // ref stands 1 m over the ship
		dir.squeezed_t = squeezed ? dir.squeezed_t + dt / fmaxf(dir.speed, 0.2f) : 0.0f;
		if (dir.squeezed_t > DIR_SQUEEZED_CUT) {
			dir.squeezed_t = 0.0f;
			if (autopilot_camera_debug()) {
				printf("director: shot %d %s squeezed against the ship at race %.1f s - the chase takes over\n", dir.shot, dir_names[dir.mode], dir.race_t);
			}
			dir_hold_chase(camera);
		}
	}
}

// THE WEAPON CAMERA (15 Nov, rebuilt the same day; the author: "a chase cam from the
// moment the projectile is launched right up to its slow down, then super slo
// mo impact and the chaos it causes. The ultimate will be a chase cam on a
// long range missile or plasma bolt hit, resulting in a kill").
//
// WHICH SHOT. The audit lists every flight that landed with the player on one
// end, every rival's flight of 0.8 s or more, and marks the ones that
// ELIMINATED their victim. A shot is scored - its flight's length, a kill
// far above all, a missile or plasma bolt a little, the player's own a little
// - and one whose flight is beginning is passed over if a better one begins
// before this one's ride and the gap after it would be over. So a long-range
// kill is never lost to a point-blank rocket two seconds before it.
//
// THE RUN, in race time about the hit:
//   launch .. -0.40 s   real time. A long flight (1.6 s and over) opens HIGH
//                       over the weapon, looking down the road at the target,
//                       and comes down behind it over the first half; a short
//                       one is the chase from the start.
//   -0.40 .. hit        the playback slows to a fifth as the weapon closes.
//   hit .. +0.30 s      SUPER SLOW MOTION, a tenth (a kill: to +0.45 s) -
//                       about three seconds of screen for the explosion.
//   .. +1.1 s           slow motion (0.3) for what it does to the ship.
//   .. the end          real time again, held on the struck ship and the
//                       ships round it, the lens a little wider: 2.2 s after
//                       the hit, 3.2 s after a kill.
// While the weapon flies the frame is drawn at the simulation's steps (the
// weapon is not interpolated); after the hit it is interpolated again, which
// is what keeps a tenth-speed playback smooth.
#define DIR_WEAPON_GAP    3.0f
#define DIR_WEAPON_AFTER  2.2f    // race seconds it holds on the struck ship
#define DIR_WEAPON_AFTER_KILL 3.2f
#define DIR_WEAPON_BACK   (4.2f * 140.0f)
#define DIR_WEAPON_UP     (0.7f * 140.0f)
#define DIR_WEAPON_SIDE   (0.55f * 140.0f)
#define DIR_WEAPON_HIGH_BACK (12.0f * 140.0f)   // the opening of a long flight
#define DIR_WEAPON_HIGH_UP   (7.0f * 140.0f)
#define DIR_WEAPON_LONG   1.6f

static vec3_t dir_weapon_up(ship_t *victim) {
	return victim->section ? track_section_get_base_face(victim->section)->normal : vec3(0, -1, 0);
}

static float dir_shot_score(const race_event_t *ev) {
	int type = ev->weapon & 0x3f;
	float s = ev->strength;
	if (ev->weapon & RACE_SHOT_KILL) {
		s += 6.0f;
	}
	if (type == WEAPON_TYPE_MISSILE || type == WEAPON_TYPE_PLASMA) {
		s += 0.3f;
	}
	if (ev->other == g.pilot) {
		s += 0.4f;
	}
	else if (ev->ship == g.pilot) {
		s += 0.2f;
	}
	if (WEAPON_TYPE_IS_LAID(type)) {
		s = fminf(s, 0.6f) + (ev->weapon & RACE_SHOT_KILL ? 6.0f : 0.0f);   // a mine's "flight" is its lead, not a range
	}
	return s;
}

static float smooth01(float x) {
	x = clamp(x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

static bool director_weapon_cam(camera_t *camera) {
	if (!dir.events || !save.weapon_cam) {
		return false;
	}
	while (dir.next_shot < dir.events_len
		&& (dir.events[dir.next_shot].kind != RACE_EV_SHOT || dir.events[dir.next_shot].t + dir.events[dir.next_shot].strength - 0.2f < dir.race_t)) {
		dir.next_shot++;
	}
	if (dir.next_shot >= dir.events_len || dir.mode == DIR_WEAPON) {
		return false;
	}
	const race_event_t *ev = &dir.events[dir.next_shot];
	if (dir.race_t < ev->t || ev->t < dir.w_last_end + DIR_WEAPON_GAP
		|| ev->ship < 0 || ev->ship >= NUM_PILOTS || ev->other < 0 || ev->other >= NUM_PILOTS) {
		return false;
	}
	bool kill = (ev->weapon & RACE_SHOT_KILL) != 0;
	int type = ev->weapon & 0x3f;
	// A better shot on its way that riding this one would lose?
	float busy_to = ev->t + ev->strength + (kill ? DIR_WEAPON_AFTER_KILL : DIR_WEAPON_AFTER) + DIR_WEAPON_GAP;
	float mine = dir_shot_score(ev);
	for (int j = dir.next_shot + 1; j < dir.events_len && dir.events[j].t < busy_to; j++) {
		if (dir.events[j].kind == RACE_EV_SHOT && dir_shot_score(&dir.events[j]) > mine + 0.3f) {
			if (autopilot_camera_debug()) {
				printf("director: weapon cam passes over type %d p%d to p%d (%.2f s) for a better shot at race %.2f s\n",
					type, ev->other, ev->ship, ev->strength, dir.events[j].t);
			}
			dir.next_shot++;
			return false;
		}
	}
	// A mine is ridden for its last 1.3 s only: earlier, "the mine nearest the
	// victim" is often another mine of the string, hundreds of metres from
	// the one it will hit (measured: the camera beside a mine 286 m from the
	// action).
	if (WEAPON_TYPE_IS_LAID(type) && dir.race_t < ev->t + ev->strength - 1.3f) {
		return false;
	}
	vec3_t wp, wv;
	if (!weapons_cam_find(ev->other, type, ev->ship, &wp, &wv)) {
		return false;   // not made yet (a delayed shot): tried again next step
	}
	dir_shot_t c;
	memset(&c, 0, sizeof(c));
	c.mode = DIR_WEAPON;
	c.pip_mode = -1;
	c.subject = c.pair = -1;
	c.event_kind = RACE_EV_SHOT;
	c.for_event = true;
	float after = kill ? DIR_WEAPON_AFTER_KILL : DIR_WEAPON_AFTER;
	c.len = ev->t + ev->strength - dir.race_t + after;
	dir.w_shooter = ev->other;
	dir.w_victim = ev->ship;
	dir.w_type = type;
	dir.w_kill = kill;
	dir.w_t0 = dir.race_t;
	dir.w_hit_t = ev->t + ev->strength;
	dir.w_flight = dir.w_hit_t - dir.race_t;
	dir.w_last_end = dir.w_hit_t + after;
	dir.w_blocked = 0.0f;
	dir.w_at = dir.w_at_prev = g.ships[ev->ship].position;
	// A MINE is ridden WITH ITS VICTIM, from behind it, for the last 1.3 s
	// before it hits: the audit does not say which mine of a string will be
	// the one, and a camera set beside the nearest stood 300 m from the hit
	// when the ship missed that one and found a later (measured, twice).
	dir.w_live = !WEAPON_TYPE_IS_LAID(type);
	dir.w_set = false;
	dir.w_dir = vec3(0, 0, 0);
	dir.w_vel = vec3(0, 0, 0);
	dir.slow_from = dir.w_hit_t - 0.4f;
	dir.slow_to = dir.w_hit_t + 1.1f;
	dir.last_slow_end = dir.slow_to;
	dir.next_shot++;
	dir_commit(&c, &g.ships[g.pilot], "");
	camera->cine_live = false;
	if (autopilot_camera_debug()) {
		printf("director: weapon cam on type %d from p%d to p%d, %.2f s to the hit (race %.2f s)%s%s\n", dir.w_type, dir.w_shooter, dir.w_victim,
			dir.w_flight, dir.race_t, kill ? " KILL" : "", dir.w_flight >= DIR_WEAPON_LONG ? " long: opens high" : "");
	}
	return true;
}

// The playback's speed under the weapon camera (see THE RUN above).
static float dir_weapon_speed(void) {
	float tti = dir.w_hit_t - dir.race_t;
	if (tti > 0.4f) {
		return 1.0f;
	}
	if (tti > 0.0f) {
		return 0.2f + 0.8f * smooth01((tti - 0.06f) / 0.34f);
	}
	float since = -tti;
	if (since < (dir.w_kill ? 0.45f : 0.3f)) {
		return 0.1f;
	}
	if (since < 1.1f) {
		return 0.3f;
	}
	return 1.0f;
}

// Where the weapon camera stands and looks this step.
static void dir_weapon_update(camera_t *camera, float dt) {
	ship_t *victim = &g.ships[dir.w_victim];
	vec3_t up = dir_weapon_up(victim);
	vec3_t wp, wv;
	bool live = dir.w_live && dir.race_t < dir.w_hit_t + 0.05f && weapons_cam_find(dir.w_shooter, dir.w_type, dir.w_victim, &wp, &wv);
	if (live && WEAPON_TYPE_IS_LAID(dir.w_type)) {
		// The mine the camera was set beside is the one it stays with.
		if (dir.w_set) {
			wp = dir.w_mine;
		}
		// Beside the mine, on the far side from the ship coming at it.
		if (!dir.w_set) {
			dir.w_mine = wp;
			vec3_t away = vec3_sub(wp, victim->position);
			float al = vec3_len(away);
			away = al > 1.0f ? vec3_mulf(away, 1.0f / al) : victim->dir_forward;
			vec3_t side = vec3_cross(away, up);
			dir.pos = vec3_add(vec3_add(wp, vec3_mulf(away, 3.2f * 140.0f)), vec3_add(vec3_mulf(up, 1.3f * 140.0f), vec3_mulf(side, 1.6f * 140.0f)));
			dir.w_set = true;
		}
		dir.w_at = dir.w_at_prev = wp;
		dir.look_pt = vec3_mulf(vec3_add(wp, victim->position), 0.5f);
		dir.w_vel = vec3(0, 0, 0);
		// The operator's zoom, as the trackside's: the ship held at a
		// fifth of the frame until it arrives.
		float dist = vec3_len(vec3_sub(victim->position, dir.pos));
		dir.fov_target = clamp(2.0f * atanf(9.0f * 140.0f / fmaxf(dist, 140.0f)), 0.3f, DIR_FOV_DEFAULT) - DIR_FOV_DEFAULT;
	}
	else if (live) {
		float sp = vec3_len(wv);
		vec3_t d = sp > 100.0f ? vec3_mulf(wv, 1.0f / sp) : vec3_normalize(vec3_sub(victim->position, wp));
		if (!dir.w_set) {
			dir.w_dir = d;
			dir.w_set = true;
		}
		else {
			// The flight's direction eased: a homing missile's nose hunts.
			float k = 1.0f - expf(-dt / 0.07f);
			dir.w_dir = vec3_normalize(vec3_add(dir.w_dir, vec3_mulf(vec3_sub(d, dir.w_dir), k)));
		}
		// A long flight opens high over the weapon and comes down behind it
		// over its first half; from there, and for a short flight, the chase.
		float high = 0.0f;
		if (dir.w_flight >= DIR_WEAPON_LONG) {
			float p = (dir.race_t - dir.w_t0) / dir.w_flight;
			high = 1.0f - smooth01((p - 0.12f) / 0.4f);
		}
		// A roof or a wall between the weapon and the high place: come down
		// until the line is clear (a tunnel flight is the chase throughout).
		vec3_t side = vec3_cross(dir.w_dir, up);
		for (int tries = 0; tries < 5; tries++) {
			float back = DIR_WEAPON_BACK + (DIR_WEAPON_HIGH_BACK - DIR_WEAPON_BACK) * high;
			float upd = DIR_WEAPON_UP + (DIR_WEAPON_HIGH_UP - DIR_WEAPON_UP) * high;
			dir.pos = vec3_add(vec3_sub(wp, vec3_mulf(dir.w_dir, back)), vec3_add(vec3_mulf(up, upd), vec3_mulf(side, DIR_WEAPON_SIDE * (1.0f - high))));
			if (high <= 0.0f || !track_line_blocked(wp, dir.pos)) {
				break;
			}
			high = tries == 3 ? 0.0f : high * 0.5f;
		}
		dir.fov_target = 0.08f + 0.1f * high;
		// Past the weapon toward what it is after: the weapon low in the
		// frame, the target beyond it.
		vec3_t ahead = vec3_add(wp, vec3_mulf(dir.w_dir, 25.0f * 140.0f));
		float near = clamp(1.0f - vec3_len(vec3_sub(victim->position, wp)) / (60.0f * 140.0f), 0.0f, 1.0f);
		dir.look_pt = vec3_add(ahead, vec3_mulf(vec3_sub(victim->position, ahead), 0.35f + 0.5f * near));
		dir.w_vel = victim->velocity;
		dir.w_at = wp;
		dir.w_at_prev = victim->position;
	}
	else {
		// The hit, or the weapon gone: the camera coasts on with the struck
		// ship, slowing, and holds on it.
		if (dir.w_live) {
			if (autopilot_camera_debug()) {
				printf("director: weapon cam - the weapon is gone at race %.2f s (hit planned %.2f)\n", dir.race_t, dir.w_hit_t);
			}
			// The run's clock is the hit's: a weapon gone early is the hit.
			dir.w_hit_t = fminf(dir.w_hit_t, dir.race_t);
		}
		dir.w_live = false;
		// THE ACTION STAYS IN THE FRAME (the author, 15 Nov: "several instances where
		// it doesn't keep the action in focus"). The first version coasted to
		// a stop where the hit was while the struck ship flew on at a hundred
		// metres a second, and for a kill looked at a ship parked far under
		// the world. Now it rides on with the struck ship - carried by the
		// ship's own movement and eased to a place behind and beside it - and
		// for a kill it stays with the place the ship died.
		bool gone = flags_is(victim->flags, SHIP_ELIMINATED) || flags_not(victim->flags, SHIP_VISIBLE);
		if (!dir.w_set) {
			dir.pos = vec3_add(vec3_sub(victim->position, vec3_mulf(victim->dir_forward, 6.0f * 140.0f)), vec3_mulf(up, 1.5f * 140.0f));
			dir.w_at_prev = victim->position;
			dir.w_set = true;
		}
		if (gone) {
			if (vec3_len(vec3_sub(dir.w_at, dir.w_at_prev)) > 1.0f) {
				dir.w_at = dir.w_at_prev;   // the last place it was seen
			}
			dir.w_vel = vec3_mulf(dir.w_vel, expf(-dt / 0.35f));
			dir.pos = vec3_add(dir.pos, vec3_mulf(dir.w_vel, dt));
		}
		else {
			vec3_t moved = vec3_sub(victim->position, dir.w_at_prev);
			if (vec3_len(moved) < 60.0f * 140.0f) {
				dir.pos = vec3_add(dir.pos, moved);   // carried with the ship
			}
			dir.w_at = dir.w_at_prev = victim->position;
			vec3_t side = vec3_cross(victim->dir_forward, up);
			vec3_t want = vec3_add(vec3_sub(dir.w_at, vec3_mulf(victim->dir_forward, 7.5f * 140.0f)),
				vec3_add(vec3_mulf(up, 2.4f * 140.0f), vec3_mulf(side, 2.2f * 140.0f)));
			dir.pos = vec3_add(dir.pos, vec3_mulf(vec3_sub(want, dir.pos), 1.0f - expf(-dt / 0.5f)));
		}
		// Never into the struck ship: held 6 m off.
		vec3_t off = vec3_sub(dir.pos, dir.w_at);
		float ol = vec3_len(off);
		if (ol < 6.0f * 140.0f) {
			off = ol > 1.0f ? vec3_mulf(off, 1.0f / ol) : vec3_mulf(victim->dir_forward, -1.0f);
			dir.pos = vec3_add(dir.w_at, vec3_mulf(off, 6.0f * 140.0f));
		}
		dir.look_pt = dir.w_at;
		// A little wider for what the hit does to the ships round it.
		dir.fov_target = dir.w_kill ? 0.16f : 0.1f;
	}
	// The place is the shot's own (dir.pos): the game's camera still runs
	// underneath and leaves the camera wherever its own view stands.
	camera->position = dir.pos;
	camera_look_at(camera, dir.look_pt);
	// THE OTHER REPLAY CAMERAS' RULES (the author: "it can never get stuck outside of
	// the track not looking at anything"): held on the action's side of every
	// surface and off whatever the lens touches, the action being the weapon
	// while it flies and the struck ship after. And a camera that still cannot
	// see the action for DIR_BLOCKED_CUT seconds of the screen's time gives
	// the picture back to the chase.
	vec3_t ref = vec3_add(dir.w_at, vec3_mulf(up, live ? 60.0f : 150.0f));
	dir_contain_ref(camera, ref, dt);
	if (!WEAPON_TYPE_IS_LAID(dir.w_type) || !live) {
		dir.pos = camera->position;   // what follows starts from where it was held
	}
	camera_look_at(camera, dir.look_pt);
	if (track_line_blocked(camera->position, ref)) {
		dir.w_blocked += dt / fmaxf(dir.speed, 0.2f);
	}
	else {
		dir.w_blocked = fmaxf(dir.w_blocked - 2.0f * dt / fmaxf(dir.speed, 0.2f), 0.0f);
	}
	if (dir.w_blocked > DIR_BLOCKED_CUT) {
		if (autopilot_camera_debug()) {
			printf("director: weapon cam lost sight of the action at race %.2f s - the chase takes over\n", dir.race_t);
		}
		dir.slow_from = dir.slow_to = -1.0f;
		dir.w_last_end = dir.race_t;
		dir_hold_chase(camera);
	}
	else if (autopilot_camera_trace()) {
		printf("wcam: %.3f live %d clear %.0f blocked %.2f dist %.0f\n", dir.race_t, live ? 1 : 0,
			track_point_clearance(camera->position, 200.0f, NULL), dir.w_blocked, vec3_len(vec3_sub(camera->position, dir.w_at)));
	}
}

// Whether the camera's place is the weapon's own (race.c draws it at the step,
// as the weapon is drawn, not between steps).
bool camera_director_on_weapon(void) {
	return dir.on && dir.mode == DIR_WEAPON && dir.w_live;
}

bool camera_director_weapon(int *shooter, int *victim) {
	if (!dir.on || dir.mode != DIR_WEAPON) {
		return false;
	}
	*shooter = dir.w_shooter;
	*victim = dir.w_victim;
	return true;
}

static void camera_director_update(camera_t *camera, ship_t *ship) {
	float dt = system_tick();
	dir.race_t = (float)race_replay_time();
	if (dir.shot < 0 || !ship->section) {
		if (!ship->section) {
			return;
		}
		director_cut(camera, ship);
	}
	dir.t += dt;
	// Following a rival; one eliminated since the shot began is parked far
	// under the world, and the shot ends there.
	bool subject_gone = dir.subject >= 0 && !dir_ship_filmable(dir.subject);
	if (dir.subject >= 0 && !subject_gone) {
		ship = &g.ships[dir.subject];
	}
	dir_heading_update(ship, dt);

	// Slow motion: planned from the audit, or - with none - from the step.
	bool slow = dir.race_t >= dir.slow_from && dir.race_t < dir.slow_to;
	if (dir.events_len == 0) {
		if (dir.last_rank > 0 && ship->position_rank != dir.last_rank && flags_is(ship->flags, SHIP_RACING)) {
			dir.slow_t = max(dir.slow_t, 2.2f);
		}
		if (flags_is(ship->flags, SHIP_FLYING) && ship->air_time > 0.2f) {
			dir.slow_t = max(dir.slow_t, 0.5f);
		}
		dir.slow_t = max(dir.slow_t - dt, 0.0f);
		slow = slow || dir.slow_t > 0.0f;
	}
	dir.last_rank = ship->position_rank;
	float target = slow ? DIR_SLOW_SPEED : 1.0f;
	if (dir.mode == DIR_WEAPON) {
		// The weapon camera's own run, followed closely: its slow-down is
		// timed to the hit.
		target = dir_weapon_speed();
		dir.speed += (target - dir.speed) * (1.0f - expf(-dt / 0.04f));
	}
	else {
		dir.speed += (target - dir.speed) * (1.0f - expf(-dt / 0.18f));
	}

	bool over = dir.t > dir.len || subject_gone;
	if (dir.mode == DIR_TRACKSIDE || dir.mode == DIR_KERB) {
		over = ship->total_section_num > dir.anchor_total + 3 || dir.t > fmaxf(dir.len, 9.0f);
	}
	else if (dir.mode == DIR_LONGLENS) {
		over = ship->total_section_num >= dir.anchor_total - 1 || dir.t > fmaxf(dir.len, 12.0f);
	}
	else if (dir.mode == DIR_GANTRY) {
		// It cuts as the ship comes in under it, three metres short: held
		// longer it looked straight down at bare road (the first capture).
		vec3_t grd = dir.anchor && dir.anchor->prev ? dir_level(vec3_sub(dir.anchor->prev->center, dir.anchor->center)) : vec3(0, 0, 1);
		bool under = vec3_dot(vec3_sub(ship->position, dir.pos), grd) < 420.0f && ship->total_section_num >= dir.anchor_total - 2;
		over = under || ship->total_section_num > dir.anchor_total || dir.t > fmaxf(dir.len, 12.0f);
	}
	// A planned slow motion is not cut into - except by a fixed camera the
	// ship has passed, which would stare at its own bank (the wall-hit
	// capture): a cut to a moving shot in slow motion is what broadcasts do.
	if (over && dir.race_t >= dir.slow_from - 0.2f && dir.race_t < dir.slow_to + 0.3f) {
		bool passed = dir_fixed(dir.mode) && ship->total_section_num > dir.anchor_total + 1;
		over = passed;
	}
	// A shot waiting for its line of sight: taken the moment it has one,
	// dropped after 2.5 s (the next pick then avoids the fixed cameras).
	if (dir.pend_on) {
		dir.pend_wait += dt;
		if (dir_shot_sees(&dir.pend, dir.pend.subject >= 0 ? &g.ships[dir.pend.subject] : &g.ships[g.pilot])) {
			dir_commit(&dir.pend, ship, " (waited)");
			over = false;
		}
		else if (dir.pend_wait > 4.0f || (dir_fixed(dir.pend.mode) && ship->total_section_num > dir.pend.anchor_total - 1)) {
			dir.pend_on = false;
			dir.no_fixed_once = true;
			if (autopilot_camera_debug()) {
				printf("director: %s never saw the ship - dropped\n", dir_names[dir.pend.mode]);
			}
			over = true;
		}
		else {
			over = false;
		}
	}
	if (director_weapon_cam(camera)) {
		over = false;
	}
	if (over) {
		director_cut(camera, ship);
	}
	if (dir.mode == DIR_HELI && director_enclosed(ship->section, DIR_HELI_BEHIND, DIR_HELI_AHEAD, NULL) > 0) {
		// Up to a tunnel: the drone takes over, from scratch.
		dir.mode = DIR_DRONE;
		dir.sm_live = false;
		dir.ang_live = false;
		dir.drone_from = dir.drone_to = 20.0f * 140.0f;
		if (autopilot_camera_debug()) {
			printf("director: shot %d helicopter hands over at section %d\n", dir.shot, ship->section->num);
		}
	}
	switch (dir.mode) {
		case DIR_TRACKSIDE:
		case DIR_KERB: {
			camera->position = dir.pos;
			dir.look_pt = vec3_add(ship->position, vec3_mulf(ship->dir_forward, dir.mode == DIR_KERB ? 120.0f : 200.0f));
			camera_look_at(camera, dir.look_pt);
			// The operator's zoom: a camera set up for an event seconds ahead
			// stands hundreds of metres down the road, so it holds the ship
			// at a tenth of the frame's height and pulls out as it arrives -
			// to the kerb's wide lens, or the trackside's plain one.
			float dist = vec3_len(vec3_sub(ship->position, dir.pos));
			float fov = 2.0f * atanf(14.0f * 140.0f / fmaxf(dist, 140.0f));
			float widest = DIR_FOV_DEFAULT + (dir.mode == DIR_KERB ? 0.14f : 0.0f);
			dir.fov_target = clamp(fov, dir.mode == DIR_KERB ? 0.45f : 0.25f, widest) - DIR_FOV_DEFAULT;
			break;
		}
		case DIR_LONGLENS: {
			camera->position = dir.pos;
			dir_look_eased(camera, ship->position, 0.05f, dt);
			// The zoom: 16 m of picture at the ship, between 8 and 45 degrees.
			float dist = vec3_len(vec3_sub(ship->position, dir.pos));
			float fov = 2.0f * atanf(8.0f * 140.0f / fmaxf(dist, 140.0f));
			dir.fov_target = clamp(fov, 0.14f, 0.785f) - DIR_FOV_DEFAULT;
			break;
		}
		case DIR_GANTRY: {
			camera->position = dir.pos;
			// Far off it looks at the ship; as the ship comes in under it the
			// look point is held in the plane down the road from the camera
			// and never nearer than two metres ahead of it, so the camera
			// tilts down to follow and never has to turn round - looking
			// straight down a heading is undefined, which is what spun the
			// drone (27 Oct).
			vec3_t rd = dir.anchor && dir.anchor->prev ? dir_level(vec3_sub(dir.anchor->prev->center, dir.anchor->center)) : dir_level(vec3_sub(ship->position, dir.pos));
			vec3_t rel = vec3_sub(ship->position, dir.pos);
			float along = vec3_dot(rel, rd);
			vec3_t proj = vec3_add(dir.pos, vec3_mulf(rd, fmaxf(along, 280.0f)));
			proj.y = ship->position.y;
			float far_k = clamp((along - 700.0f) / 2000.0f, 0.0f, 1.0f);
			far_k = far_k * far_k * (3.0f - 2.0f * far_k);
			vec3_t at = vec3_add(proj, vec3_mulf(vec3_sub(ship->position, proj), far_k));
			dir_look_eased(camera, at, 0.05f, dt);
			float dist = vec3_len(rel);
			float fov = 2.0f * atanf(13.0f * 140.0f / fmaxf(dist, 140.0f));
			dir.fov_target = clamp(fov, 0.22f, DIR_FOV_DEFAULT + 0.12f) - DIR_FOV_DEFAULT;
			break;
		}
		case DIR_CHASE:
			camera_update_race_cinematic(camera, ship);
			break;
		case DIR_BUMPER:
			dir_bumper(camera, ship);
			break;
		case DIR_REAR:
			dir_rear(camera, ship);
			break;
		case DIR_WEAPON:
			dir_weapon_update(camera, dt);
			break;
		case DIR_REVERSE: {
			vec3_t fwd = dir_heading(false);
			vec3_t off = vec3_add(vec3_mulf(fwd, 1150.0f), vec3(0, -320.0f, 0));
			vec3_t at = vec3_mulf(fwd, -500.0f);
			dir_smooth(camera, ship, off, at, 0.14f, 0.06f, dt);
			break;
		}
		case DIR_DRONE: {
			float f = clamp(dir.t / fmaxf(dir.len, 0.1f), 0.0f, 1.0f);
			float off = dir.drone_from + (dir.drone_to - dir.drone_from) * f;
			// From where the ship is along its own section, not the section's
			// centre, or the drone would step at every join.
			section_t *cur = ship->section;
			vec3_t along = vec3_sub((cur->next ? cur->next : cur)->center, cur->center);
			float al = vec3_len(along);
			float into = al > 1e-3f ? vec3_dot(vec3_sub(ship->position, cur->center), vec3_mulf(along, 1.0f / al)) : 0.0f;
			// Between two sections, not at one: aimed at a section's centre the
			// target stepped 13 m each time a section went by, a sawtooth at
			// 6-13 Hz that shook the camera about a metre (8 Nov; the author's
			// "oscillations" alongside the ship).
			float frac;
			section_t *s = dir_section_at_frac(cur, off + into, &frac);
			float up0, up1;
			vec3_t p0 = dir_drone_point(s, ship, &up0);
			vec3_t p1 = dir_drone_point(s->next ? s->next : s, ship, &up1);
			vec3_t pos = vec3_add(p0, vec3_mulf(vec3_sub(p1, p0), frac));
			float up = up0 + (up1 - up0) * frac;
			// Never below the ship (27 Oct, the author: the Vostok replay "30 seconds
			// through ... side on through the tunnel"): where the road ahead
			// drops away the drone followed it down, 10-12 m under the ship,
			// looked up, and as the ship passed over it the look was nearly
			// vertical and its heading spun. It holds at least 60% of its
			// height above the ship (Y-down: smaller is higher).
			pos.y = fminf(pos.y, ship->position.y - 0.6f * up * 140.0f);
			dir_smooth(camera, ship, vec3_sub(pos, ship->position), vec3(0, 0, 0), 0.3f, 0.04f, dt);
			break;
		}
		case DIR_HELI: {
			// Off the eased heading, smoothed relative to the ship like the
			// other moving shots (it was bolted to the hull's forward).
			vec3_t f = dir_heading(true);
			vec3_t off = vec3_sub(dir_heli_from(ship->position, f, dir.side), ship->position);
			dir_smooth(camera, ship, off, vec3_mulf(f, 900.0f), 0.25f, 0.1f, dt);
			break;
		}
	}
	// Two ships in the shot: it looks between them while they are close.
	if ((dir.mode == DIR_DRONE || dir.mode == DIR_REVERSE) && dir.pair >= 0 && dir.pair < NUM_PILOTS) {
		ship_t *o = &g.ships[dir.pair];
		if (flags_is(o->flags, SHIP_VISIBLE) && vec3_len(vec3_sub(o->position, ship->position)) < 35.0f * 140.0f) {
			dir.look_pt = vec3_mulf(vec3_add(ship->position, o->position), 0.5f);
			camera_look_at(camera, dir.look_pt);
		}
	}
	// KEPT IN THE TRACK (the author: "ensure the cam cannot bounce below or outside
	// of the track, especially in tunnels and steep drops or climbs"): a
	// camera that rides near the road is held at least 1.2 m above the plane
	// of the nearest section's road - on a climb the reverse chase's point
	// 8 m ahead lay inside the rising road - and under a tunnel's roof at
	// most 2.6 m above it.
	if (dir.mode != DIR_HELI && dir.mode != DIR_BUMPER) {
		// Searched from where this shot's camera belongs (11 Nov): from the
		// section the LAST shot's camera was over, the search stopped at the
		// wrong road for the first frames after a cut, and a kerb camera was
		// pushed along the wrong normal - under the road - until it caught up.
		section_t *hint = dir_fixed(dir.mode) && dir.anchor ? dir.anchor : dir.mode == DIR_WEAPON && g.ships[dir.w_victim].section ? g.ships[dir.w_victim].section : ship->section;
		section_t *near = track_nearest_section(camera->position, vec3(1, 1, 1), hint, NULL);
		if (near) {
			camera->section = near;
			vec3_t n;   // into the air
			float h = road_height_blend(camera->position, near, &n);
			float lo = 1.2f * 140.0f, hi = 1e30f;
			if (near->enclosure >= DIR_ENCLOSED) {
				// Under the roof actually there, a metre below it - never
				// lower than a tight tunnel's 2.6 m.
				hi = fmaxf(2.6f * 140.0f, dir_roof_over(camera->position, h, n) - 1.0f * 140.0f);
			}
			if ((h < lo || h > hi) && autopilot_camera_trace()) {
				printf("dirclamp: %.4f mode %d h %.0f lo %.0f hi %.0f near %d ship %d\n", dir.race_t, dir.mode, h, lo, hi, near->num, ship->section->num);
			}
			if (h < lo) {
				camera->position = vec3_add(camera->position, vec3_mulf(n, lo - h));
			}
			else if (h > hi) {
				camera->position = vec3_sub(camera->position, vec3_mulf(n, h - hi));
			}
			// Re-aimed at the shot's own look point: the reverse chase used to
			// be re-aimed at the ship itself, five metres from its own, so a
			// camera riding the 1.2 m line flicked between the two.
			if ((h < lo || h > hi) && dir.mode != DIR_CHASE) {
				camera_look_at(camera, dir.mode == DIR_REAR ? vec3_sub(ship->position, vec3_mulf(ship->dir_forward, 4000.0f)) : dir.look_pt);
			}
		}
	}
	// Looking UP at the ship more steeply than 45 degrees from more than 5 m
	// under it - an airborne ship passing over a drone or a reverse chase the
	// roof holds down - the look turns toward the vertical, where its heading
	// spins. The chase takes over for the rest of the shot.
	if (dir.mode == DIR_DRONE || dir.mode == DIR_REVERSE) {
		vec3_t d = vec3_sub(camera->position, ship->position);
		float below = d.y;   // Y-down: positive is under the ship
		if (below > 5.0f * 140.0f && below > sqrtf(d.x * d.x + d.z * d.z)) {
			if (autopilot_camera_debug()) {
				printf("director: shot %d %s %.0f m under the ship at race %.1f s - the chase takes over\n", dir.shot, dir_names[dir.mode], below / 140.0f, dir.race_t);
			}
			dir_hold_chase(camera);
			camera_update_race_cinematic(camera, ship);
		}
	}
	if (dir.mode != DIR_WEAPON) {
		dir_contain(camera, ship, dt);
	}
	if (dir.mode == DIR_HELI || dir.mode == DIR_DRONE || dir.mode == DIR_REVERSE) {
		dir_ease_angles(camera, dt);
	}
	else {
		dir.ang_live = false;
	}
	// The lens eases to what the shot wants (the long lens's zoom, the
	// kerb's wide angle); nothing else moves the field of view here.
	director_fov += (dir.fov_target - director_fov) * (1.0f - expf(-dt / 0.25f));

	// DEPTH OF FIELD by shot (27 Oct, the author: "over-used ... should not always be
	// used with the chase cam/reverse cam. Works well for kerb cam etc."): the
	// fixed cameras whole, as a broadcast's long lens shows it; the drone and
	// the helicopter a little; the chases and onboards none - except in slow
	// motion, where a moving shot takes some.
	float dof = dir_fixed(dir.mode) ? 1.0f : dir.mode == DIR_DRONE ? 0.45f : dir.mode == DIR_HELI ? 0.3f : 0.0f;
	if (slow && dir.mode != DIR_BUMPER && dir.mode != DIR_REAR && dir.mode != DIR_WEAPON) {
		dof = fmaxf(dof, 0.6f);
	}
	dir.dof = dir.dof < 0.0f ? dof : dir.dof + (dof - dir.dof) * (1.0f - expf(-dt / fmaxf(dir.speed, 0.2f) / 0.3f));

	// THE SHIP OUT OF SIGHT mid-shot: tested about sixty times a second of
	// playback; a camera that has lost it for DIR_BLOCKED_CUT seconds of the
	// screen's time is cut (the onboards and the chase sit on the ship and
	// are not tested).
	if (dir.mode != DIR_CHASE && dir.mode != DIR_BUMPER && dir.mode != DIR_REAR && dir.mode != DIR_WEAPON && !dir.pend_on) {
		dir.vis_acc += dt;
		if (dir.vis_acc >= 1.0f / 60.0f) {
			float wall = dir.vis_acc / fmaxf(dir.speed, 0.2f);
			dir.vis_acc = 0.0f;
			if (dir_sight(camera->position, ship->position)) {
				dir.blocked_t = fmaxf(dir.blocked_t - 2.0f * wall, 0.0f);
			}
			else {
				dir.blocked_t += wall;
			}
		}
		if (dir.blocked_t > DIR_BLOCKED_CUT) {
			if (autopilot_camera_debug()) {
				printf("director: shot %d %s lost the ship behind scenery at race %.1f s - cut\n", dir.shot, dir_names[dir.mode], dir.race_t);
			}
			dir.blocked_t = 0.0f;
			dir.no_fixed_once = true;
			director_cut(camera, ship);
			if (dir.pend_on) {
				dir_hold_chase(camera);
			}
		}
	}
	if (autopilot_camera_debug()) {
		// Where the camera stands in the ship's frame, twice a second, and
		// the slow motion's edges.
		static float last_print = -1.0f;
		static bool was_slow = false;
		if (slow != was_slow) {
			printf("director: slow motion %s at race %.2f s\n", slow ? "ON" : "off", dir.race_t);
			was_slow = slow;
		}
		if (dir.t - last_print > 0.5f || dir.t < last_print) {
			last_print = dir.t;
			vec3_t d = vec3_sub(camera->position, ship->position);
			vec3_t to = vec3_sub(ship->position, camera->position);
			float cosang = vec3_dot(vec3_normalize(to), camera_forward(camera));
			printf("director: shot %d %s t %.1f cam at fwd %+.0f right %+.0f up %+.0f (units), ship %.0f deg off the lens axis, lens %+.2f\n",
				dir.shot, dir_names[dir.mode], dir.t, vec3_dot(d, ship->dir_forward), vec3_dot(d, ship->dir_right),
				vec3_dot(d, ship->dir_up), acosf(clamp(cosang, -1.0f, 1.0f)) * 180.0f / (float)M_PI, director_fov);
		}
	}
	camera->section = track_nearest_section(camera->position, vec3(1, 1, 1), camera->section, NULL);
	if (autopilot_camera_trace() && ship->section) {
		// CONTAINMENT, as drawn: how close the lens is to the world (the near
		// plane's corners reach about 30 units), whether the line back to the
		// ship or to the road under the camera crosses a surface.
		vec3_t up = track_section_get_base_face(ship->section)->normal;
		vec3_t ref = vec3_add(ship->position, vec3_mulf(up, 150.0f));
		section_t *ns = camera->section;
		vec3_t rc = ns ? vec3_add(ns->center, vec3_mulf(track_section_get_base_face(ns)->normal, 200.0f)) : ref;
		float clr = track_point_clearance(camera->position, 280.0f, NULL);
		bool bs = track_line_blocked(ref, camera->position), bc = track_line_blocked(rc, camera->position);
		if (clr < 60.0f || bs || bc) {
			printf("dirleak: %.4f mode %d clr %.0f bship %d bcentre %d sec %d ship %d air %d cam %.0f %.0f %.0f\n", dir.race_t, dir.mode, clr, bs, bc, ns ? ns->num : -1, ship->section->num, flags_is(ship->flags, SHIP_FLYING) ? 1 : 0, camera->position.x, camera->position.y, camera->position.z);
		}
	}
	if (autopilot_camera_trace()) {
		// Every frame, for measuring a wobble: the camera's angles and where
		// it stands against the ship, and whether the ship is in its sight.
		vec3_t d = vec3_sub(camera->position, ship->position);
		vec3_t rn;
		section_t *cs = track_nearest_section(camera->position, vec3(1, 1, 1), camera->section ? camera->section : ship->section, NULL);
		printf("dircam: %.4f %d %.5f %.5f %.1f %.1f %.1f %d %.3f %.1f %.1f %.1f %.1f %d %.1f %.1f\n", dir.race_t, dir.mode, camera->angle.x, camera->angle.y,
			d.x, d.y, d.z, track_line_blocked(camera->position, vec3_add(ship->position, vec3(0, -150.0f, 0))) ? 1 : 0, dt,
			camera->position.x, camera->position.y, camera->position.z, ship->position.y, ship->section->num,
			cs ? road_height_blend(camera->position, cs, &rn) : 0.0f, road_height_blend(ship->position, ship->section, &rn));
	}
}

// The kicks, after whichever race camera ran: the shake rides on top of its
// angles (both views - in the cockpit too), and the boost pad's FOV punch.
static void camera_update_cinematic_kicks(camera_t *camera, ship_t *ship) {
	float dt = system_tick();
	if (dt > 0.0f) {
		camera->cine_shake *= expf(-dt / CINE_SHAKE_DECAY);
		camera->cine_shake_t += dt;
		fov_kick = spring(fov_kick, &camera->cine_fov_v, 0.0f, CINE_FOV_TIME, dt);
	}
	float sh = camera->cine_shake * save.screen_shake * 2.0f;
	if (sh > 0.0f) {
		float t = camera->cine_shake_t;
		camera->angle.x += sh * shake_noise(t, 47.0f, 71.0f, 113.0f);
		camera->angle.y += sh * 0.6f * shake_noise(t, 53.0f, 83.0f, 127.0f);
		camera->angle.z += sh * 0.8f * shake_noise(t, 41.0f, 67.0f, 103.0f);
	}
	// A pad is entered once: the kick fires on the first step on it.
	camera->cine_on_pad = camera->cine_pad;
	camera->cine_pad = false;
}

void camera_init(camera_t *camera, section_t *section) {
	camera_reset_boost_fov();
	camera->section = section;
	for (int i = 0; i < 10; i++) {
		camera->section = camera->section->next;
	}

	camera->position = camera->section->center;
	camera->velocity = vec3(0, 0, 0);
	camera->angle = vec3(0, 0, 0);
	camera->angular_velocity = vec3(0, 0, 0);
	camera->has_initial_section = false;
}

vec3_t camera_forward(camera_t *camera) {
	float sx = sin(camera->angle.x);
	float cx = cos(camera->angle.x);
	float sy = sin(camera->angle.y);
	float cy = cos(camera->angle.y);
	return vec3(-(sy * cx), -sx, (cy * cx));
}

// THE SHOWCASE CAMERA (harness only, WIPEOUT_SHOWCASE=azimuth,elevation,metres):
// held at a bearing from the ship's own heading - 0 behind, 90 its right, 180
// ahead - at a height and a distance, looking at it. For judging a hull, which
// the chase camera only ever sees end-on from behind.
static void camera_update_showcase(camera_t *camera, ship_t *ship, float az, float el, float dist) {
	camera->section = ship->section;
	vec3_t fwd = vec3(ship->dir_forward.x, 0, ship->dir_forward.z);
	float fl = vec3_len(fwd);
	fwd = fl > 1e-3f ? vec3_mulf(fwd, 1.0f / fl) : vec3(0, 0, 1);
	vec3_t right = vec3(fwd.z, 0, -fwd.x);
	if (vec3_dot(right, ship->dir_right) < 0) {
		right = vec3_mulf(right, -1.0f);
	}
	float a = az * (M_PI / 180.0f), e = el * (M_PI / 180.0f), d = dist * 140.0f;
	vec3_t off = vec3_add(vec3_mulf(fwd, -cosf(a) * cosf(e) * d), vec3_mulf(right, sinf(a) * cosf(e) * d));
	off.y -= sinf(e) * d;
	camera->position = vec3_add(ship->position, off);
	vec3_t target = vec3_sub(ship->position, camera->position);
	float height = sqrt(target.x * target.x + target.z * target.z);
	camera->angle.x = -atan2(target.y, height);
	camera->angle.y = -atan2(target.x, target.z);
	camera->angle.z = 0;
}

void camera_set_showcase(camera_t *camera, ship_t *ship, float az, float el, float dist) {
	camera_update_showcase(camera, ship, az, el, dist);
	camera->last_position = camera->position;
	camera->real_velocity = vec3(0, 0, 0);
}

// THE CAMERA KEPT ABOVE THE ROAD (27 Oct; the author: "Camera can still bounce
// beneath the track when we land hard in replay and in play. make the 'mag
// cushion' prevent that"). Under MAG CUSHION a race camera behind or on the
// ship - the chase views, and in a replay the bumper and the chase - stands at
// least CAM_ROAD_MIN above the plane of the nearest section's road. A camera
// far below that plane (CAM_ROAD_LEVEL) is over another level of the circuit,
// not through this road, and is left alone. WIPEOUT_CAMERA_DEBUG prints every
// step a camera would have gone under the line, cushion or not.
#define CAM_ROAD_MIN (0.8f * 140.0f)
#define CAM_ROAD_LEVEL (8.0f * 140.0f)

static void camera_keep_above_road(camera_t *camera, ship_t *ship) {
	section_t *near = track_nearest_section(camera->position, vec3(1, 1, 1), camera->section ? camera->section : ship->section, NULL);
	if (!near) {
		return;
	}
	vec3_t n;   // into the air
	float h = road_height_blend(camera->position, near, &n);
	if (h >= CAM_ROAD_MIN || h < -CAM_ROAD_LEVEL) {
		return;
	}
	if (autopilot_camera_debug()) {
		printf("camroad: GO+%.3f %.2f m above the road at section %d%s\n", autopilot_race_seconds(), h / 140.0f, near->num,
			save.mag_cushion ? ", lifted" : "");
	}
	if (save.mag_cushion) {
		camera->position = vec3_add(camera->position, vec3_mulf(n, CAM_ROAD_MIN - h));
	}
}

void camera_update(camera_t *camera, ship_t *ship, droid_t *droid) {
	camera->last_position = camera->position;
	float az, el, dist, lb, le;
	if (autopilot_look(&lb, &le) && flags_is(ship->flags, SHIP_RACING)) {
		// WIPEOUT_LOOK=bearing,elevation: from just above the ship toward a
		// fixed WORLD bearing (atan2 of z over x, as race.c lays the sky out)
		// and elevation - for judging something in the sky.
		float b = lb * (float)M_PI / 180.0f, e = le * (float)M_PI / 180.0f;
		vec3_t dir = vec3(cosf(b) * cosf(e), -sinf(e), sinf(b) * cosf(e));
		camera->section = ship->section;
		camera->position = vec3_add(ship->position, vec3(0, -300, 0));
		float horiz = sqrtf(dir.x * dir.x + dir.z * dir.z);
		camera->angle.x = -atan2(dir.y, horiz);
		camera->angle.y = -atan2(dir.x, dir.z);
		camera->angle.z = 0;
	}
	else if (autopilot_showcase(&az, &el, &dist) && flags_is(ship->flags, SHIP_RACING)) {
		camera_update_showcase(camera, ship, az, el, dist);
	}
	else {
		camera->cine_ran = false;
		(camera->update_func)(camera, ship, droid);
		// A replay's director after the game's own camera (CINEMATIC 7).
		if (dir.on && camera->update_func != camera_update_rescue) {
			camera_director_update(camera, ship);
		}
		if (!camera->cine_ran) {
			camera->cine_live = false;
		}
		bool behind = dir.on ? (dir.mode == DIR_CHASE || dir.mode == DIR_BUMPER)
		                     : camera->update_func == camera_update_race_external;
		if (behind && flags_is(ship->flags, SHIP_RACING) && ship->section) {
			camera_keep_above_road(camera, ship);
		}
		bool race_view = camera->update_func == camera_update_race_external || camera->update_func == camera_update_race_internal;
		if (camera_cinematic() && race_view && flags_is(ship->flags, SHIP_RACING)) {
			camera_update_cinematic_kicks(camera, ship);
		}
		else {
			camera->cine_shake = 0.0f;
			camera->cine_fov_v = 0.0f;
			fov_kick = 0.0f;
		}
		// FUN's LOOK BACK, held: from just behind the tail, back down the
		// road at whoever is chasing. The view only; nothing the race reads.
		if (race_fun_rules() && race_view && !dir.on && flags_is(ship->flags, SHIP_RACING) && ship->section &&
			(input_state(A_LOOK_BACK) > 0.5f || autopilot_fun_number("WIPEOUT_FUN_LOOK_BACK", 0.0f) > 0.0f)) {
			vec3_t up = track_section_get_base_face(ship->section)->normal;
			vec3_t d = vec3_mulf(ship->dir_forward, -1.0f);
			camera->position = vec3_add(vec3_add(ship->position, vec3_mulf(d, 420.0f)), vec3_mulf(up, 170.0f));
			camera->angle = vec3(-atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z)), -atan2f(d.x, d.z), 0.0f);
		}
	}
	camera->real_velocity = vec3_mulf(vec3_sub(camera->position, camera->last_position), 1.0/system_tick());
	camera_update_shake(camera);

	// The boost FOV spring is ticked here rather than inside the player's race
	// update, so it keeps relaxing toward zero whenever the player is not
	// actually racing - in a rescue, after the finish line, in attract mode.
	// It used to freeze at whatever it last was the moment that update stopped
	// running, and nothing reset it between races.
	bool racing = flags_is(ship->flags, SHIP_RACING) && flags_not(ship->flags, SHIP_IN_RESCUE);
	camera_update_boost_fov(racing ? ship->speed : 0.0f, ship->thrust_max, system_tick());
}

void camera_update_race_external(camera_t *camera, ship_t *ship, droid_t *droid) {
	if (camera_cinematic()) {
		camera_update_race_cinematic(camera, ship);
		return;
	}
	bool far = flags_is(ship->flags, SHIP_VIEW_FAR);
	float far_back, far_up, far_tilt;
	chase_far(&far_back, &far_up, &far_tilt);
	vec3_t pos = vec3_sub(ship->position, vec3_mulf(ship->dir_forward, far ? 1024 * far_back : 1024));
	pos.y -= far ? far_up : 200;
	camera->section = track_nearest_section(pos, vec3(1,1,1), camera->section, NULL);
	section_t *next = camera->section->next;

	vec3_t target = vec3_project_to_ray(pos, next->center, camera->section->center);

	vec3_t diff_from_center = vec3_sub(pos, target);
	vec3_t acc = diff_from_center;
	acc.y += vec3_len(diff_from_center) * (flags_is(ship->flags, SHIP_VIEW_FAR) ? CHASE_FAR_LIFT : 0.5f);
	
	camera->velocity = vec3_sub(camera->velocity, vec3_mulf(acc, 0.015625 * 30 * system_tick()));
	camera->velocity = vec3_sub(camera->velocity, vec3_mulf(camera->velocity, 0.125 * 30 * system_tick()));
	pos = vec3_add(pos, camera->velocity);

	camera->position = pos;
	camera->angle = vec3(ship->angle.x + (far ? far_tilt : 0.0f), ship->angle.y, 0);
}

// The cockpit camera a few inches ahead of the cockpit point (18 Oct, the author:
// "brought forward a few inches"). The camera only: ship_cockpit() is also
// where weapons leave and the shield is centred, and those must not move.
// WIPEOUT_COCKPIT_EYE overrides it (0 the 1995 eye, for an identity run).
#define COCKPIT_EYE_FORWARD 14.0f

static float cockpit_eye_forward(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_COCKPIT_EYE");
		v = e ? fmaxf((float)atof(e), 0.0f) : COCKPIT_EYE_FORWARD;
	}
	return v;
}

void camera_update_race_internal(camera_t *camera, ship_t *ship, droid_t *droid) {
	camera->section = ship->section;
	camera->position = vec3_add(ship_cockpit(ship), vec3_mulf(ship->dir_forward, cockpit_eye_forward()));
	camera->angle = vec3(ship->angle.x, ship->angle.y, ship->angle.z * save.internal_roll);
}

// THE GRID INTRO (1 Nov, WISHLIST_24H 8), under the photoreal tiers in a
// race (not attract mode): the 3.3 s before THREE, which the 1995 camera
// spends swinging about the ship, are two shots - a flyover down the straight
// toward the grid, falling back to the player's ship, then a close pass along
// its side while race.c draws the team, pilot and circuit cards - and the cut
// to the chosen view at THREE is the 1995 one. The camera is set from the
// ship's own countdown clock, so a fixed step and a replay agree.
static bool grid_intro_on(ship_t *ship) {
	return render_photoreal() && autopilot_grid_intro() && !g.is_attract_mode && !race_replay_playing() && ship->pilot == g.pilot;
}

float camera_grid_intro_t(void) {
	ship_t *ship = &g.ships[g.pilot];
	if (!grid_intro_on(ship) || ship->update_timer <= UPDATE_TIME_RACE_VIEW || g.camera.update_func != camera_update_race_intro) {
		return -1.0f;
	}
	return (float)(UPDATE_TIME_INITIAL - ship->update_timer);
}

void camera_update_race_intro(camera_t *camera, ship_t *ship, droid_t *droid) {
	if (grid_intro_on(ship)) {
		float t = (float)(UPDATE_TIME_INITIAL - ship->update_timer);   // 0 at the race's first step
		const float total = (float)(UPDATE_TIME_INITIAL - UPDATE_TIME_RACE_VIEW);
		float k = clamp(t / total, 0.0f, 1.0f);
		vec3_t fwd = vec3(ship->dir_forward.x, 0, ship->dir_forward.z);
		float fl = vec3_len(fwd);
		fwd = fl > 1e-3f ? vec3_mulf(fwd, 1.0f / fl) : vec3(0, 0, 1);
		vec3_t right = vec3(fwd.z, 0, -fwd.x);
		if (vec3_dot(right, ship->dir_right) < 0) {
			right = vec3_mulf(right, -1.0f);
		}
		vec3_t pos;
		if (k < 0.5f) {
			// The flyover: 45 m down the straight ahead and 7 m up, falling
			// back toward the ship, eased.
			float u = k / 0.5f;
			float e = u * u * (3.0f - 2.0f * u);
			float ahead = (45.0f - 37.0f * e) * 140.0f;
			float up = (7.0f - 4.5f * e) * 140.0f;
			pos = vec3_add(ship->position, vec3_mulf(fwd, ahead));
			pos = vec3_add(pos, vec3_mulf(right, (1.0f - e) * 3.0f * 140.0f));
			pos.y -= up;
		}
		else {
			// The pass: along the ship's side from ahead of the nose to the
			// tail, 6 m out, low.
			float u = (k - 0.5f) / 0.5f;
			float along = (5.0f - 11.0f * u) * 140.0f;
			pos = vec3_add(ship->position, vec3_mulf(fwd, along));
			pos = vec3_add(pos, vec3_mulf(right, 6.0f * 140.0f));
			pos.y -= 1.6f * 140.0f;
		}
		camera->section = ship->section;
		camera->position = pos;
		vec3_t target = vec3_sub(ship->position, pos);
		float height = sqrtf(target.x * target.x + target.z * target.z);
		camera->angle.x = -atan2f(target.y, height);
		camera->angle.y = -atan2f(target.x, target.z);
		camera->angle.z = 0;
		if (ship->update_timer <= UPDATE_TIME_RACE_VIEW) {
			flags_add(ship->flags, SHIP_VIEW_INTERNAL);
			camera->update_func = camera_update_race_internal;
		}
		return;
	}
	// Set to final position
	vec3_t pos = vec3_sub(ship->position, vec3_mulf(ship->dir_forward, 0.25 * 4096));

	pos.x += sin(( (ship->update_timer - UPDATE_TIME_RACE_VIEW) * 30 * 3.0 * M_PI * 2) / 4096.0) * 4096;
	pos.y -= (2 *  (ship->update_timer - UPDATE_TIME_RACE_VIEW) * 30) + 200;
	pos.z += sin(( (ship->update_timer - UPDATE_TIME_RACE_VIEW) * 30 * 3.0 * M_PI * 2) / 4096.0) * 4096;

	if (!camera->has_initial_section) {
		camera->section = ship->section;
		camera->has_initial_section = true;
	}
	else {
		camera->section = track_nearest_section(pos, vec3(1,1,1), camera->section, NULL);
	}

	camera->position = pos;
	camera->angle.z = 0;
	camera->angle.x = ship->angle.x * 0.5;
	vec3_t target = vec3_sub(ship->position, pos);

	camera->angle.y = -atan2(target.x, target.z);

	if (ship->update_timer <= UPDATE_TIME_RACE_VIEW) {
		flags_add(ship->flags, SHIP_VIEW_INTERNAL);
		camera->update_func = camera_update_race_internal;
	}
}

void camera_update_attract_circle(camera_t *camera, ship_t *ship, droid_t *droid) {
	camera->update_timer -= system_tick();
	if (camera->update_timer <= 0) {
		camera->update_func = camera_update_attract_random;
	}
	// FIXME: not exactly sure what I'm doing here. The PSX version behaves
	// differently.
	camera->section = ship->section;

	camera->position.x = ship->position.x + sin(ship->angle.y) * 512;
	camera->position.y = ship->position.y + ((ship->angle.x * 512 / (M_PI * 2)) - 200);
	camera->position.z = ship->position.z - cos(ship->angle.y) * 512;

	camera->position.x += sin(camera->update_timer * 0.25) * 512;
	camera->position.y -= 400;
	camera->position.z += cos(camera->update_timer * 0.25) * 512;
	camera->position = vec3_sub(camera->position, vec3_mulf(ship->dir_up, 256));

	vec3_t target = vec3_sub(ship->position, camera->position);
	float height = sqrt(target.x * target.x + target.z * target.z);
	camera->angle.x = -atan2(target.y, height);
	camera->angle.y = -atan2(target.x, target.z);
}

void camera_update_rescue(camera_t *camera, ship_t *ship, droid_t *droid) {
	camera->position = vec3_add(camera->section->center, vec3(300, -1500, 300));

	vec3_t target = vec3_sub(droid->position, camera->position);
	float height = sqrt(target.x * target.x + target.z * target.z);
	camera->angle.x = -atan2(target.y, height);
	camera->angle.y = -atan2(target.x, target.z);
}


void camera_update_attract_internal(camera_t *camera, ship_t *ship, droid_t *droid) {
	camera->update_timer -= system_tick();
	if (camera->update_timer <= 0) {
		camera->update_func = camera_update_attract_random;
	}

	camera->section = ship->section;
	camera->position = ship_cockpit(ship);
	camera->angle = vec3(ship->angle.x, ship->angle.y, 0); // No roll
}

void camera_update_static_follow(camera_t *camera, ship_t *ship, droid_t *droid) {
	camera->update_timer -= system_tick();
	if (camera->update_timer <= 0) {
		camera->update_func = camera_update_attract_random;
	}

	vec3_t target = vec3_sub(ship->position, camera->position);
	float height = sqrt(target.x * target.x + target.z * target.z);
	camera->angle.x = -atan2(target.y, height);
	camera->angle.y = -atan2(target.x, target.z);
}

void camera_update_attract_random(camera_t *camera, ship_t *ship, droid_t *droid) {
	flags_rm(ship->flags, SHIP_VIEW_INTERNAL);

	if (rand_cosmetic_int(0, 2)) {
		camera->update_func = camera_update_attract_circle;
		camera->update_timer = 5;
	}
	else {
		camera->update_func = camera_update_static_follow;
		camera->update_timer = 5;
		section_t *section = ship->section->next;
		for (int i = 0; i < 10; i++) {
			section = section->next;
		}

		camera->section = section;
		camera->position = section->center;
		camera->position.y -= 500;
	}

	(camera->update_func)(camera, ship, droid);
}

void camera_set_shake(camera_t *camera, float duration) {
	camera->shake_timer = duration;
	// Only ever the player being hit (weapon.c, ship_player.c).
	game_rumble(1.0f, 0.7f, fminf(0.15f + duration * 0.5f, 0.6f));
}

void camera_update_shake(camera_t *camera) {
	if (camera->shake_timer > 0.0f) {
		float s = 0.25 * save.screen_shake * camera->shake_timer;
		camera->shake.x = rand_cosmetic_float(-s, s);
		camera->shake.y = rand_cosmetic_float(-s, s);
		camera->shake_timer -= system_tick();
	}
	else {
		camera->shake.x = camera->shake.y = camera->shake_timer = 0.0f;
	}
}
