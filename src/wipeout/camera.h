#ifndef CAMERA_H
#define CAMERA_H

#include "../types.h"
#include "droid.h"
#include "race.h"

#define CAMERA_SHAKE_LONG (20.0f * (1.0f / 30.0f))
#define CAMERA_SHAKE_SHORT (2.0f * (1.0f / 30.0f))

typedef struct camera_t {
	vec3_t position;
	vec3_t velocity;
	vec3_t angle;
	vec3_t angular_velocity;
	vec3_t last_position;
	vec3_t real_velocity;
	section_t *section;
	bool has_initial_section;
	float update_timer;
	void (*update_func)(struct camera_t *, ship_t *, droid_t *);
	vec2_t shake;
	float shake_timer;

	// THE CINEMATIC CAMERA (CINEMATIC.md session 2), carried between steps:
	// the chase camera's lagged heading and pitch, its distance behind, the
	// eased lean, look-ahead and ride height, and the kicks. Each value with
	// its spring's velocity beside it.
	bool cine_live;         // state taken from the ship last step
	bool cine_ran;          // the chase camera ran this step
	float cine_yaw, cine_yaw_v;
	float cine_pitch, cine_pitch_v;
	float cine_back, cine_back_v;
	float cine_roll, cine_roll_v;
	float cine_look, cine_look_v;
	float cine_y, cine_y_v;  // the ship's eased height
	float cine_accel;        // the ship's smoothed acceleration along its path
	float cine_speed;        // its speed last step
	float cine_shake;        // the shake's amplitude, radians
	float cine_shake_t;      // the shake's own clock
	float cine_fov_v;
	bool cine_on_pad;        // on a boost pad last step
	bool cine_pad;           // ...and this one (camera_note_boost)
} camera_t;

void camera_init(camera_t *camera, section_t *section);
vec3_t camera_forward(camera_t *camera);
void camera_update(camera_t *camera, ship_t *ship, droid_t *droid);
void camera_update_race_external(camera_t *, ship_t *camShip, droid_t *);
void camera_update_race_internal(camera_t *, ship_t *camShip, droid_t *);
void camera_update_race_intro(camera_t *, ship_t *camShip, droid_t *);
void camera_update_attract_circle(camera_t *, ship_t *camShip, droid_t *);
void camera_update_attract_internal(camera_t *, ship_t *camShip, droid_t *);
void camera_update_static_follow(camera_t *, ship_t *camShip, droid_t *);
void camera_update_attract_random(camera_t *, ship_t *camShip, droid_t *);
void camera_update_rescue(camera_t *, ship_t *camShip, droid_t *);
void camera_set_shake(camera_t *, float duration);
void camera_update_shake(camera_t *);

// THE CINEMATIC CAMERA (GAMEPLAY > CAMERA, acting under the CINEMATIC look
// only): whether it is on, and the events that kick it - called by the
// player's physics, read by nothing else in the simulation.
bool camera_cinematic(void);
// THE REPLAY DIRECTOR (CINEMATIC 7): owns the camera while a replay plays -
// trackside, chase, bumper and helicopter shots cut on time and as the ship
// passes - and slows the playback for an overtake or a jump.
// Since 20 Oct it works from the race's AUDIT (race.h's events) and a seed
// that changes every take, picks from a library of broadcast shots (trackside,
// kerb, long lens, drone, reverse chase, rear onboard, helicopter, chase,
// bumper) and may give a shot a second camera for the picture in picture.
bool camera_director_on_weapon(void);
// Whether the weapon camera has the picture (flight or aftermath), and whose shot it is.
bool camera_director_weapon(int *shooter, int *victim);
void camera_director_start(camera_t *camera, uint32_t seed, const race_event_t *events, int events_len);
void camera_director_stop(camera_t *camera);
float camera_director_speed(void);
int camera_director_subject(void);   // the pilot the shot is following
bool camera_director_slow(void);   // the playback is slowed on purpose
float camera_director_dof(void);   // the depth of field the shot wants, 0-1
bool camera_director_moving(void); // the shot rides with the ship (not a fixed camera)
bool camera_rides_with_ship(void); // the camera in use rides with the player's ship (director or the game's own)
int camera_director_mode(void);    // the shot's DIR_* number, -1 when the director is off
bool camera_director_onboard(void); // the shot is the onboard (bumper) camera on its subject
// The current shot's second camera, if it has one: `cam` is filled from the
// ship (position, angle, section), `fov` is its lens in degrees (vertical).
bool camera_director_pip(camera_t *cam, ship_t *ship, float *fov, const char **label);
void camera_note_impact(camera_t *camera, float strength);  // a wall hit, 0..1
void camera_note_landing(camera_t *camera, float closing);  // touchdown speed
void camera_note_boost(camera_t *camera);                   // on a boost pad this step

// Boost FOV mod. The offset is a damped spring in radians, zero at or below the
// ship's reference speed, so it doubles as the renderer's overspeed signal -
// dividing by the ceiling gives a 0..1 "how far past normal am I".
#define BOOST_FOV_MAX 0.25f  // hard ceiling in radians (~14 degrees)
extern float g_camera_fov_offset;
void camera_update_boost_fov(float current_speed, float thrust_max, float dt);
// PHOTO MODE (race.c): the camera at a bearing from the ship's heading (0
// behind, 90 its right), an elevation and a distance in metres, looking at it -
// the harness's showcase camera, set directly while the race is paused.
void camera_set_showcase(camera_t *camera, ship_t *ship, float az, float el, float dist);
// THE GRID INTRO: seconds into it while it plays, else -1 (race.c's cards).
float camera_grid_intro_t(void);
// Spring back to rest. Called per race from camera_init() and on every scene
// change, because the menus project through the same offset.
void camera_reset_boost_fov(void);

#endif
