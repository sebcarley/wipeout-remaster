// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// THE FLARE (13 Oct). The author, after the timedemo: "What is the weird (pink?)
// weapon that drops behind us (not the mines)? It leaves a weird pixellated
// white column on the track." It is the decoy (weapon.c, weapon_fire_flare),
// and its whole look was 1995 HALO sprites thrown up the road's normal at 40 a
// second - additive, pinkish, and under photoreal light a column of white
// blocks. Now it burns as a road flare: a blinding magenta-red core (strontium)
// with its own halo (the glow pass cannot halo a small light - the trails),
// sparks spat up and falling back in closed form as the wall sparks do, a thin
// column of lit smoke bending downwind, and a flickering light. Every part is a
// pure function of the flare's seed (one cosmetic draw when it is dropped) and
// its age, so the frame rate cannot change what it looks like. The 1995 sprites
// stay unspawned while this draws (weapon_update_flare); CLASSIC keeps them.
#define FLARE_SPARK_SLOTS 40
#define FLARE_SPARK_PERIOD 1.0f    // seconds between a slot's sparks
#define FLARE_PUFFS 72
#define FLARE_PUFF_LIFE 3.0f

bool flares_wanted(void) {
	return autopilot_flares() && explosions_wanted();
}

// How hard it burns, 0-1: lit over 0.15 s, out over the last 0.8 s, and the
// flicker of a burning compound between.
static float flare_burn(const fx_flare_src_t *f) {
	float ig = clamp(f->age / 0.15f, 0.0f, 1.0f);
	float out = clamp(((float)WEAPON_FLARE_DURATION - f->age) / 0.8f, 0.0f, 1.0f);
	return ig * out * trail_flicker(f->seed, f->age * 1.5f);
}

static void flare_frame(vec3_t up, vec3_t *tu, vec3_t *tv) {
	vec3_t a = fabsf(up.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
	*tu = vec3_normalize(vec3_cross(a, up));
	*tv = vec3_cross(up, *tu);
}

// The pack's wind, metres a second, for the smoke.
static vec3_t flare_wind(void) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack) {
		return vec3(0.6f, 0, 0.8f);
	}
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	return vec3_mulf(vec3(sinf(wa), 0, cosf(wa)), max(pack->wind_mps, 1.0f));
}

// The smoke, into the lit smoke list: a thin column rising and bending
// downwind, pale pink-white, thinning as it climbs.
static int flares_smoke(const fx_flare_src_t *fs, int nf, int ns, vec3_t eye) {
	vec3_t wind = flare_wind();
	for (int i = 0; i < nf; i++) {
		const fx_flare_src_t *f = &fs[i];
		float burn = flare_burn(f);
		for (int k = 0; k < FLARE_PUFFS && ns < FX_SMOKE_MAX; k++) {
			float phase = fx_rand(f->seed, k, 300);
			float a = fmodf(f->age + phase * FLARE_PUFF_LIFE, FLARE_PUFF_LIFE);
			float born = f->age - a;
			if (born < 0.0f || a < 0.02f) {
				continue;
			}
			// Dim while the flare was dim when this puff left it.
			float b0 = born < 0.15f ? born / 0.15f : clamp(((float)WEAPON_FLARE_DURATION - born) / 0.8f, 0.0f, 1.0f);
			// A thin column: up fast at first, then carried off downwind,
			// spreading slowly - a hand's width at the flare, a metre or so
			// three seconds on. The first version's puffs were twice this and
			// read as pink cotton balls.
			float rise = (0.25f + 2.8f * (1.0f - expf(-a / 1.3f))) * M;
			vec3_t drift = vec3_mulf(wind, a * 0.5f * M * (0.3f + 0.7f * clamp(a / 1.5f, 0.0f, 1.0f)));
			vec3_t wander = vec3((fx_rand(f->seed, k, 301) - 0.5f) * 0.45f * M * sqrtf(a), 0, (fx_rand(f->seed, k, 302) - 0.5f) * 0.45f * M * sqrtf(a));
			vec3_t pos = vec3_add(vec3_add(f->pos, vec3_mulf(f->up, rise)), vec3_add(drift, wander));
			float size = (0.2f + 0.5f * a) * M;
			float in = clamp(a / 0.2f, 0.0f, 1.0f);
			float out = clamp((FLARE_PUFF_LIFE - a) / (0.6f * FLARE_PUFF_LIFE), 0.0f, 1.0f);
			float alpha = 0.2f * in * out * (0.4f + 0.6f * b0);
			(void)burn;
			fx_smoke_t *sp = &fx_smoke[ns];
			sp->pos = pos;
			sp->e1 = vec3(0, 0, 0);
			sp->e2 = vec3(0, 0, 0);
			sp->size = (int)size;
			// Whitish, the faintest pink from the flame under it: albedo at
			// half scale (the shader doubles it).
			sp->color = rgba(124, 116, 118, fx_u8(alpha * 255.0f));
			sp->texture = fx_puff[(f->seed + k) & 3];
			fx_order[ns] = (fx_order_t){ vec3_len(vec3_sub(pos, eye)), (uint16_t)ns };
			ns++;
		}
	}
	return ns;
}

// The core, its halo and the sparks - everything that gives light, added.
static void flares_draw(const fx_flare_src_t *fs, int nf, vec3_t eye) {
	float glow = autopilot_explosion_glow_scale();
	for (int i = 0; i < nf; i++) {
		const fx_flare_src_t *f = &fs[i];
		float burn = flare_burn(f);
		if (burn <= 0.001f) {
			continue;
		}
		vec3_t tu, tv;
		flare_frame(f->up, &tu, &tv);
		vec3_t seat = vec3_add(f->pos, vec3_mulf(f->up, 0.12f * M));

		// THE HALO, then the core over it, hotter in its first third of a
		// second as the compound catches.
		float catch_ = f->age < 0.3f ? 1.0f + 2.0f * (1.0f - f->age / 0.3f) : 1.0f;
		int halo = (int)(2.6f * M * (0.9f + 0.2f * burn));
		if (render_vector_look()) {
			// A turning starburst where the compound burns; no halo.
			static const float pink[3] = { 1.0f, 0.3f, 0.55f };
			render_set_effect(3.0f * glow * burn, 0.0f, 0.0f);
			vec_star(seat, 0.45f * M * catch_ * (0.8f + 0.2f * trail_flicker(f->seed, f->age)), 8, f->age * 3.0f, vec_rgb(pink, 1.0f), 1.5f);
		}
		else {
			render_set_effect(0.35f * glow * burn, 0.0f, 0.0f);
			render_push_sprite(seat, vec2i(halo, halo), rgba(128, 28, 58, 255), fx_flash);
			int core = (int)(0.5f * M * catch_);
			render_set_effect(25.0f * glow * burn, 0.0f, 0.0f);
			render_push_sprite(seat, vec2i(core, core), rgba(128, 40, 72, 255), fx_flash);
		}
		// The flame itself, a short tongue up off the core, leaning with the
		// wind and licking with the flicker.
		vec3_t wind = flare_wind();
		float lick = 0.6f + 0.4f * trail_flicker(f->seed ^ 0x9e3779b9u, f->age * 2.3f);
		vec3_t tip = vec3_add(vec3_add(seat, vec3_mulf(f->up, 0.42f * M * lick)), vec3_mulf(wind, 0.02f * M));
		render_set_effect(6.0f * glow * burn, 0.0f, 0.0f);
		zap_beam(seat, tip, 0.11f * M, rgba(128, 48, 70, 255), eye);

		// THE SPARKS: each slot throws one every second, at its own phase,
		// up off the road and a little sideways, slowed by drag and pulled
		// back to the road - the wall sparks' closed form - cooling from
		// white-pink to red, spent at the road.
		render_set_effect(5.0f * glow * burn, 0.0f, 0.0f);
		for (int k = 0; k < FLARE_SPARK_SLOTS; k++) {
			float phase = fx_rand(f->seed, k, 310);
			float a = fmodf(f->age + phase * FLARE_SPARK_PERIOD, FLARE_SPARK_PERIOD);
			float born = f->age - a;
			float life = 0.3f + 0.45f * fx_rand(f->seed, k, 311);
			if (born < 0.05f || a >= life) {
				continue;
			}
			// The throw differs from one of a slot's sparks to the next.
			uint32_t s = fx_hash(f->seed ^ ((uint32_t)k * 2654435761u) ^ ((uint32_t)(born * 16.0f) * 40503u));
			vec3_t v0 = vec3_mulf(f->up, (2.5f + 4.5f * fx_rand(s, 0, 312)) * M);
			v0 = vec3_add(v0, vec3_mulf(tu, (fx_rand(s, 0, 313) - 0.5f) * 3.0f * M));
			v0 = vec3_add(v0, vec3_mulf(tv, (fx_rand(s, 0, 314) - 0.5f) * 3.0f * M));
			vec3_t gv = vec3_mulf(f->up, -9.81f * M);
			vec3_t terminal = vec3_mulf(gv, 1.0f / SPARK_DRAG);
			float e = (1.0f - expf(-SPARK_DRAG * a)) / SPARK_DRAG;
			vec3_t head = vec3_add(seat, vec3_add(vec3_mulf(vec3_sub(v0, terminal), e), vec3_mulf(gv, a / SPARK_DRAG)));
			if (vec3_dot(vec3_sub(head, f->pos), f->up) < 0.0f) {
				continue;
			}
			vec3_t vel = vec3_add(terminal, vec3_mulf(vec3_sub(v0, terminal), expf(-SPARK_DRAG * a)));
			vec3_t tail = vec3_sub(head, vec3_mulf(vel, 0.03f));
			float h = 1.0f - a / life;
			float r = 255, gg = 90 + 140 * h, b = 120 + 100 * h;
			float kk = 0.5f * (0.4f + 0.6f * h);
			zap_beam(tail, head, 0.035f * M, rgba(fx_u8(r * kk), fx_u8(gg * kk), fx_u8(b * kk), 255), eye);
		}
	}
}

// The flares' lights, nearest the camera first, in the slots left.
static int flares_lights(render_point_light_t *lights, int n) {
	if (n >= 4 || !flares_wanted()) {
		return n;
	}
	fx_flare_src_t fs[FLARES_MAX];
	int nf = weapons_flares(fs, FLARES_MAX);
	float d2[FLARES_MAX];
	for (int i = 0; i < nf; i++) {
		vec3_t d = vec3_sub(fs[i].pos, g.camera.position);
		d2[i] = vec3_dot(d, d);
	}
	float glow = autopilot_explosion_light_scale();
	while (n < 4) {
		int best = -1;
		for (int i = 0; i < nf; i++) {
			if (d2[i] >= 0.0f && (best < 0 || d2[i] < d2[best])) {
				best = i;
			}
		}
		if (best < 0) {
			break;
		}
		d2[best] = -1.0f;
		float k = 2.2f * glow * flare_burn(&fs[best]);
		lights[n++] = (render_point_light_t){
			.pos = vec3_add(fs[best].pos, vec3_mulf(fs[best].up, 0.4f * M)),
			.reach = 14.0f * M,
			.color = vec3(1.0f * k, 0.2f * k, 0.42f * k),
		};
	}
	return n;
}

// -----------------------------------------------------------------------------
// THE STORM (Korodera, 14 Oct). The author: "How about lightning storm on Korodera -
// to go with the black rain. A horrific polluted storm - that we really
// shouldn't be allowing people to race in..."
//
// Strikes on a schedule from the pack's rate - every strike a pure function
// of its index and the pack's seed (its moment, bearing, distance, height,
// shape), placed round the camera the frame it begins, so a seeded run sees
// one storm. Each is: a BOLT from the smog's base to the ground, a polyline
// by midpoint displacement with two branches, drawn as the e-bolt's emissive
// beams (a hot core in a soft halo) for the life of its flashes - a main
// stroke and two return strokes over 0.45 s; a FLASH over the whole sky,
// strongest toward the bolt (the sky pass, atmosphere.storm) and a point
// light at the bolt's middle reaching 4 km, so the ground and the ships are
// lit from its side; and THUNDER - the quake's clap, arriving at the speed
// of sound, lower and slower the further away (a far strike is a rumble).
// Photoreal only; CLASSIC never sees one. No random numbers.
#define STORM_MAX   8
#define STORM_LIFE  0.45f
#define STORM_SEGS  16

typedef struct {
	int k;
	float t0;           // when it struck, on the weather clock
	vec3_t foot, top;   // world
	float dist_m;       // from the camera when it struck
	uint32_t seed;
	bool thundered;
} storm_strike_t;

static storm_strike_t storm_strikes[STORM_MAX];
static int storm_count = 0;
static int storm_next_k = 0;
static float storm_last_t = -1.0f;
static bool storm_forced_done = false;

static float storm_rate(void) {
	float r = autopilot_storm_rate();
	if (r >= 0.0f) {
		return r;
	}
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	return pack ? pack->storm : 0.0f;
}

static uint32_t storm_seed_base(void) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	return (pack ? pack->terrain_seed : 0u) ^ 0x57a0b1u;
}

// Strike k's moment: one every 60 / rate seconds, jittered by most of that.
static float storm_strike_time(int k, float rate) {
	float T = 60.0f / rate;
	return 4.0f + k * T + (fx_rand(storm_seed_base(), k, 1) - 0.5f) * 0.9f * T;
}

// The flash's envelope at an age: the main stroke, then two return strokes.
// The strongest strike's light this frame, 0-1, for the desk lights (lights.h).
static float storm_flash_now = 0.0f;
float storm_flash_level(void) {
	return storm_flash_now;
}

static float storm_env(float tau) {
	if (tau < 0.0f || tau > STORM_LIFE) {
		return 0.0f;
	}
	float e = expf(-tau / 0.045f);
	if (tau > 0.11f) {
		e = max(e, 0.7f * expf(-(tau - 0.11f) / 0.035f));
	}
	if (tau > 0.21f) {
		e = max(e, 0.45f * expf(-(tau - 0.21f) / 0.04f));
	}
	return e;
}

static void storm_place(int k, float t, float bearing, float dist_m) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	uint32_t seed = storm_seed_base() + 977u * (uint32_t)(k + 1);
	vec3_t cam = g.camera.position;
	vec3_t foot = vec3(cam.x + sinf(bearing) * dist_m * M, cam.y, cam.z + cosf(bearing) * dist_m * M);
	float gy;
	if (scene_terrain_ground(g.circut, foot.x, foot.z, &gy)) {
		foot.y = gy;
	}
	else {
		// The lowest road, failing a terrain (world Y-down: the largest y).
		float low = cam.y;
		for (int i = 0; i < g.track.section_count; i++) {
			low = max(low, g.track.sections[i].center.y);
		}
		foot.y = low;
	}
	// The smog's base: 450-800 m up, so a bolt's top clears the canyon's
	// walls; the top leaning with the wind and a scatter of its own.
	float cloud_m = 450.0f + 350.0f * fx_rand(seed, k, 2);
	float lean = (0.1f + 0.25f * fx_rand(seed, k, 3)) * cloud_m;
	float lean_dir = pack ? pack->wind_deg * (float)M_PI / 180.0f : 0.0f;
	lean_dir += (fx_rand(seed, k, 4) - 0.5f) * 1.6f;
	vec3_t top = vec3(foot.x + sinf(lean_dir) * lean * M, foot.y - cloud_m * M, foot.z + cosf(lean_dir) * lean * M);
	storm_strike_t *s = &storm_strikes[storm_count < STORM_MAX ? storm_count : STORM_MAX - 1];
	if (storm_count >= STORM_MAX) {
		// The oldest goes.
		int oldest = 0;
		for (int i = 1; i < STORM_MAX; i++) {
			if (storm_strikes[i].t0 < storm_strikes[oldest].t0) {
				oldest = i;
			}
		}
		s = &storm_strikes[oldest];
	}
	else {
		storm_count++;
	}
	*s = (storm_strike_t){ .k = k, .t0 = t, .foot = foot, .top = top, .dist_m = dist_m, .seed = seed, .thundered = false };
	if (autopilot_trail_debug()) {
		printf("storm: strike %d at %.2f s, foot (%.0f %.0f %.0f) top (%.0f %.0f %.0f), %.0f m from the camera (%.0f %.0f %.0f)\n",
			k, t, foot.x, foot.y, foot.z, top.x, top.y, top.z, dist_m, cam.x, cam.y, cam.z);
	}
}

void storm_update(float t) {
	// A new race (the clock went back) forgets the last one's strikes.
	if (t < storm_last_t) {
		storm_count = 0;
		storm_next_k = 0;
		storm_forced_done = false;
	}
	storm_last_t = t;
	float rate = storm_rate();
	float at = autopilot_storm_at();
	if (!render_photoreal() || (rate <= 0.0f && at < 0.0f)) {
		storm_flash_now = 0.0f;
		render_set_storm(0.0f, 0.0f, 0.0f);
		return;
	}
	if (rate > 0.0f) {
		// Catch up to now, but never more than one new strike a frame.
		if (storm_strike_time(storm_next_k, rate) <= t) {
			int k = storm_next_k++;
			const content_pack_t *pack = content_pack_for_circuit(g.circut);
			float near_m = pack && pack->storm_near_m > 0.0f ? pack->storm_near_m : 300.0f;
			float far_m = pack && pack->storm_far_m > 0.0f ? pack->storm_far_m : 1400.0f;
			float u = fx_rand(storm_seed_base(), k, 5);
			float dist = near_m + (far_m - near_m) * powf(u, 1.3f);
			// Three strikes in four land in the camera's forward arc (+-60
			// degrees), where a canyon's walls leave sky to see them in; the
			// fourth anywhere, so the flash comes from behind too.
			vec3_t cf = camera_forward(&g.camera);
			float heading = atan2f(cf.x, cf.z);
			float bearing = fx_rand(storm_seed_base(), k, 7) < 0.75f
				? heading + (fx_rand(storm_seed_base(), k, 6) - 0.5f) * 2.1f
				: fx_rand(storm_seed_base(), k, 6) * 2.0f * (float)M_PI;
			// Only a strike that is still alive is worth placing: a long
			// stall (a load) skips the ones it missed.
			if (t - storm_strike_time(k, rate) < STORM_LIFE) {
				storm_place(k, storm_strike_time(k, rate), bearing, dist);
			}
		}
	}
	// On the harness's GO clock, like its shots.
	if (at >= 0.0f && !storm_forced_done && autopilot_race_seconds() > 0.0 && autopilot_race_seconds() >= at) {
		storm_forced_done = true;
		// Dead ahead of the camera, 600 m out (WIPEOUT_LOOK aims the camera).
		float heading = atan2f(camera_forward(&g.camera).x, camera_forward(&g.camera).z);
		storm_place(100000, t, heading, autopilot_storm_at_m());
	}
	// The flash: the strongest strike alive, and the thunder as it arrives.
	float flash = 0.0f;
	vec3_t dir = vec3(0, 0, 1);
	for (int i = 0; i < storm_count; i++) {
		storm_strike_t *s = &storm_strikes[i];
		float tau = t - s->t0;
		float e = storm_env(tau);
		if (e > flash) {
			flash = e;
			vec3_t d = vec3_sub(s->foot, g.camera.position);
			float l = sqrtf(d.x * d.x + d.z * d.z);
			dir = l > 1e-3f ? vec3(d.x / l, 0, d.z / l) : vec3(0, 0, 1);
		}
		// Thunder, at 340 m/s: within 450 m the near sample with its crack,
		// beyond it the roll alone, lower and quieter the further off. Quiet:
		// the quake's clap in this slot was "a loud noisy crackly sound every
		// 10 seconds" (the author), and a storm is heard under the engines, not over.
		if (!s->thundered && tau >= s->dist_m / 340.0f) {
			s->thundered = true;
			bool near = s->dist_m < 450.0f;
			const content_pack_t *sp = content_pack_for_circuit(g.circut);
			if (sp && sp->storm_recorded && sfx_thunder_recorded() && autopilot_storm_recorded()) {
				// RECORDED THUNDER (The author's pick, 15 Nov): 2097's own crack for a
				// near strike, and under it - or alone, for a far one - one of
				// two recorded rolls, by the strike's own number, so a seeded
				// race hears the same storm.
				float vol = clamp(0.55f - s->dist_m / 3500.0f, 0.12f, 0.55f) * autopilot_storm_volume();
				if (near) {
					sfx_t *c = sfx_play(SFX_THUNDER_CRACK);
					if (c) {
						c->pitch = 1.0f;
						c->volume = vol;
					}
				}
				sfx_t *x = sfx_play((s->k & 1) ? SFX_THUNDER_ROLL_B : SFX_THUNDER_ROLL_A);
				if (x) {
					x->pitch = clamp(1.0f - s->dist_m / 6000.0f, 0.8f, 1.0f);
					x->volume = vol * (near ? 0.8f : 1.0f);
				}
			}
			else {
				sfx_t *x = sfx_play(near ? SFX_THUNDER_NEAR : SFX_THUNDER_FAR);
				if (x) {
					x->pitch = clamp(1.0f - s->dist_m / 4000.0f, 0.65f, 1.0f);
					x->volume = clamp(0.55f - s->dist_m / 3500.0f, 0.12f, 0.55f) * autopilot_storm_volume();
				}
			}
		}
	}
	// 4: at the peak the sky toward the bolt is five times itself.
	storm_flash_now = flash;
	render_set_storm(4.0f * flash, dir.x, dir.z);
}

// A bolt's spine: midpoint displacement from top to foot, four levels, each
// midpoint thrown sideways by a share of its span - the big bends large.
static void storm_bolt_points(vec3_t top, vec3_t foot, uint32_t seed, int salt, vec3_t *pts) {
	pts[0] = top;
	pts[STORM_SEGS] = foot;
	int step = STORM_SEGS;
	int n = 0;
	while (step > 1) {
		int half = step / 2;
		for (int i = 0; i < STORM_SEGS; i += step) {
			vec3_t a = pts[i], b = pts[i + step];
			vec3_t mid = vec3_mulf(vec3_add(a, b), 0.5f);
			vec3_t span = vec3_sub(b, a);
			float len = vec3_len(span);
			vec3_t off = vec3(fx_rand(seed, salt + n, 21) * 2 - 1, (fx_rand(seed, salt + n, 22) * 2 - 1) * 0.35f, fx_rand(seed, salt + n, 23) * 2 - 1);
			n++;
			pts[i + half] = vec3_add(mid, vec3_mulf(off, 0.2f * len));
		}
		step = half;
	}
}

static void storm_draw(vec3_t eye) {
	float t = storm_last_t;
	float glow = autopilot_explosion_glow_scale();
	// WIPEOUT_STORM_DEBUG bits, for a bolt that will not show: 1 depth test
	// off, 2 no emission (the texel lit), 4 eight times the width.
	int sdbg = getenv("WIPEOUT_STORM_DEBUG") ? atoi(getenv("WIPEOUT_STORM_DEBUG")) : 0;
	float wmul = (sdbg & 4) ? 8.0f : 1.0f;
	float emul = (sdbg & 2) ? 0.0f : 1.0f;
	if (sdbg & 1) {
		render_set_depth_test(false);
	}
	if (sdbg & 8) {
		render_set_depth_write(false);
	}
	for (int i = 0; i < storm_count; i++) {
		storm_strike_t *s = &storm_strikes[i];
		float e = storm_env(t - s->t0);
		if (e < 0.06f) {
			continue;
		}
		vec3_t pts[STORM_SEGS + 1];
		storm_bolt_points(s->top, s->foot, s->seed, 0, pts);
		if (autopilot_trail_debug()) {
			printf("storm: drawing strike %d, env %.2f, beam texture %d, first segment (%.0f %.0f %.0f) -> (%.0f %.0f %.0f)\n", s->k, e, fx_beam, pts[0].x, pts[0].y, pts[0].z, pts[1].x, pts[1].y, pts[1].z);
		}
		// The halo first, wide and faint, then the core.
		if (!(sdbg & 16)) {
			render_set_effect(14.0f * glow * e * emul, 0.0f, 0.0f);
			for (int j = 0; j < STORM_SEGS; j++) {
				zap_beam(pts[j], pts[j + 1], 14.0f * M * wmul, rgba(150, 140, 255, 255), eye);
			}
		}
		render_set_effect(300.0f * glow * e * emul, 0.0f, 0.0f);
		for (int j = 0; j < STORM_SEGS; j++) {
			zap_beam(pts[j], pts[j + 1], 2.4f * M * wmul, rgba(225, 220, 255, 255), eye);
		}
		// Two branches, off the spine a third and two thirds of the way down,
		// each half the remaining drop, thinner and dimmer, fading first.
		float eb = max(0.0f, e - 0.25f) / 0.75f;
		if (eb > 0.0f) {
			render_set_effect(120.0f * glow * eb * emul, 0.0f, 0.0f);
			for (int br = 0; br < 2; br++) {
				int node = br == 0 ? 5 : 10;
				vec3_t from = pts[node];
				vec3_t down = vec3_sub(s->foot, from);
				float side = fx_rand(s->seed, br, 31) * 2.0f * (float)M_PI;
				float reach = 0.45f * vec3_len(down);
				vec3_t to = vec3_add(from, vec3(sinf(side) * reach * 0.8f, down.y * 0.45f, cosf(side) * reach * 0.8f));
				vec3_t bp[STORM_SEGS + 1];
				storm_bolt_points(from, to, s->seed, 40 + 20 * br, bp);
				for (int j = 0; j < STORM_SEGS; j += 2) {
					zap_beam(bp[j], bp[j + 2], 1.3f * M, rgba(200, 195, 255, 255), eye);
				}
			}
		}
	}
	if (sdbg & 1) {
		render_set_depth_test(true);
	}
}

// The bolt's light on the world: one point light, at the strongest strike's
// middle, reaching 4 km - about half a sun on the ground a kilometre away.
static int storm_lights(render_point_light_t *lights, int n) {
	if (n >= 4 || storm_count == 0) {
		return n;
	}
	float t = storm_last_t;
	int best = -1;
	float be = 0.0f;
	for (int i = 0; i < storm_count; i++) {
		float e = storm_env(t - storm_strikes[i].t0);
		if (e > be) {
			be = e;
			best = i;
		}
	}
	if (best < 0 || be < 0.02f) {
		return n;
	}
	storm_strike_t *s = &storm_strikes[best];
	float k = 3.0e5f * be * autopilot_explosion_light_scale();
	lights[n++] = (render_point_light_t){
		.pos = vec3_mulf(vec3_add(s->foot, s->top), 0.5f),
		.reach = 4000.0f * M,
		.color = vec3(0.8f * k, 0.85f * k, 1.0f * k),
	};
	return n;
}
