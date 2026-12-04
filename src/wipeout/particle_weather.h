// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// THE BLIZZARD (SILVERSTREAM_REMASTER.md, 2026-10-12; the author: "a windy blizzard
// could be amazing"). The first precipitation in the game: snow falling and
// driven on a gusting wind round the camera, and SPINDRIFT - snow lifted off
// the ground and streaming low over the road. Photoreal only, and only where
// the pack has a snowfall.
//
// Nothing is simulated or stored. Each flake is a pure function of its index
// and the race clock (trail_clock, which stops when time does): a fixed place
// in a box, carried by the wind's displacement - the gusts are a sum of slow
// sines, so the displacement is their integral in closed form - falling,
// fluttering, and WRAPPED into a box that travels with the camera. A flake
// leaving one face of the box comes back in at the opposite one, faded over
// the box's outer seventh so nothing pops. Three layers: near flakes, which
// read one by one; a deeper, sparser veil; and the spindrift, a thin box laid
// on the road under the ship.
//
// A flake is LIT like the smoke (the sun through its own ray, the volume's
// ambient, the headlamps at night), white, and drawn as the streak its motion
// RELATIVE TO THE CAMERA makes over a 1/120 s shutter - at racing speed the
// fall streams past the ship, as snow does through headlights. Never thinner
// than a display pixel and a bit, and dimmed by what that minimum spreads it
// over, so a distant fall is a veil and not a wall. Fades out as the road ahead
// goes into a tunnel.
#define SNOW_SHUTTER (1.0f / 120.0f)
typedef struct {
	float box_m;      // the box's side, metres
	float height_m;   // its height (0: a cube)
	int count;
	float size_m;     // a flake's diameter
	float alpha;
	bool drift;       // spindrift: low over the road, streaming with the wind
} snow_layer_t;
static const snow_layer_t snow_layers[] = {
	{ 24.0f,  0.0f, 4800, 0.032f, 1.00f, false },
	{ 80.0f,  0.0f, 2600, 0.030f, 0.80f, false },
	{ 36.0f,  2.0f, 1400, 0.060f, 0.30f, true },
};
static float snow_amount = 0.0f;
static float snow_drift = 0.0f;
static float snow_gust = 0.0f;
static float snow_wind = 0.0f;   // m/s
static vec3_t snow_dir;          // the way it blows, world, horizontal
static float snow_open = 1.0f;   // eased: not in a tunnel
// KORODERA'S TOXIC BLACK RAIN (12 Oct; the author: "Can we have toxic black rain,
// like we have snow in Silverstream"). The same fall as drops: 8-10 m/s,
// straight - no flutter, no swirl, no spindrift - a few millimetres wide, and
// DARK: soot and oil, an albedo near 0.1 with a sickly yellow-green cast, at
// higher opacity than a flake so the streaks read against the smog. The
// wind's sound becomes a hiss and a patter (sfx_set_wind_rain).
static bool snow_rain = false;
// What is falling (content_pack_t.fall_kind, 13 Nov): 0 snow or rain, 2
// blossom petals, 3 sand along the ground.
static int snow_kind = 0;

void snow_build(void) {
	snow_amount = 0.0f;
	snow_kind = 0;
	render_set_rain(0.0f, 0.0f);
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || pack->snowfall <= 0.0f) {
		return;
	}
	snow_amount = pack->snowfall * autopilot_snow();
	snow_rain = pack->rain;
	snow_kind = pack->rain ? 0 : pack->fall_kind;
	snow_drift = pack->spindrift;
	snow_gust = pack->gust;
	snow_wind = autopilot_snow_wind(pack->wind_mps);
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	snow_dir = vec3(sinf(wa), 0, cosf(wa));
	snow_open = 1.0f;
	printf("snow: fall %.2f, wind %.1f m/s toward %.0f deg, gusts %.2f, spindrift %.2f\n",
		snow_amount, snow_wind, pack->wind_deg, snow_gust, snow_drift);
}

// The gusts: the wind's speed as a multiple of its mean, and that multiple's
// integral over time (so a flake's displacement is exact at any frame rate).
static const float snow_gw[3] = { 0.31f, 0.83f, 2.1f };
static const float snow_ga[3] = { 0.55f, 0.30f, 0.15f };
static const float snow_gp[3] = { 1.3f, 0.4f, 2.2f };
static float snow_gust_at(float t) {
	float g0 = 1.0f;
	for (int i = 0; i < 3; i++) {
		g0 += snow_gust * snow_ga[i] * sinf(snow_gw[i] * t + snow_gp[i]);
	}
	return g0;
}
static float snow_gust_integral(float t) {
	float g0 = t;
	for (int i = 0; i < 3; i++) {
		g0 -= snow_gust * snow_ga[i] / snow_gw[i] * (cosf(snow_gw[i] * t + snow_gp[i]) - cosf(snow_gp[i]));
	}
	return g0;
}

static bool snow_active(void) {
	return snow_amount > 0.0f && render_photoreal() && !render_ab_off_for("snow");
}

static void snow_draw(vec3_t eye) {
	float t = trail_clock;
	vec3_t fwd = camera_forward(&g.camera);
	// Fade out under a roof: the openness of the road ahead, eased.
	static float last_t = -1.0f;
	section_t *sec = g.ships[g.pilot].section;
	float open = 1.0f;
	if (sec) {
		section_t *s = sec;
		float sum = 0.0f;
		for (int k = 0; k < 3; k++) {
			sum += clamp((0.85f - s->enclosure) / 0.35f, 0.0f, 1.0f);
			s = s->next ? s->next : s;
		}
		open = sum / 3.0f;
	}
	// Sand blows where there is sky: Firestar's colony halls are roofed far
	// above the enclosure bake's reach, and the sand streamed through them.
	// A ray straight up from the eye into the kept world, 150 m.
	if (snow_kind == 3 && track_line_blocked(vec3(eye.x, eye.y - 1.0f * M, eye.z), vec3(eye.x, eye.y - 150.0f * M, eye.z))) {
		open = 0.0f;
	}
	// A LOCAL FALL (content.h, fall_runs): only on the stretches the pack
	// names, and from eight sections short of one, so the petals are already
	// in the air as the trees arrive. Eased over a second, not a quarter.
	const content_pack_t *fall_pack = content_pack_for_circuit(g.circut);
	bool fall_local = fall_pack && fall_pack->fall_runs_len >= 2 && autopilot_fall_local();
	float local = 1.0f;
	if (fall_local) {
		bool in = false;
		section_t *s = sec;
		for (int k = 0; s && k < 9 && !in; k++) {
			for (int i = 0; i + 1 < fall_pack->fall_runs_len; i += 2) {
				in = in || (s->num >= fall_pack->fall_runs[i] && s->num <= fall_pack->fall_runs[i + 1]);
			}
			s = s->next;
		}
		local = in ? 1.0f : 0.0f;
	}
	// The roof is eased over a quarter of a second, the stretch over a whole
	// one, each on its own: eased together, the petals followed the ship a
	// second into Karbonis' tunnel.
	static float roof_e = 1.0f, local_e = 1.0f;
	float dt = last_t < 0.0f ? 1.0f : clamp(t - last_t, 0.0f, 0.5f);
	if (last_t < 0.0f || t < last_t) {
		roof_e = open;
		local_e = local;
	}
	else if (dt > 0.0f) {
		roof_e += (open - roof_e) * (1.0f - expf(-dt / 0.25f));
		local_e += (local - local_e) * (1.0f - expf(-dt / 1.0f));
	}
	snow_open = roof_e * local_e;
	last_t = t;
	// THE WIND'S SOUND (sfx.c): as loud as the fall, quietened under a roof,
	// howling with the gusts, roaring harder with the ship's speed.
	float speed = clamp(vec3_len(g.ships[g.pilot].velocity) / 25000.0f, 0.0f, 1.0f);
	sfx_set_wind_rain(snow_rain ? 1.0f : 0.0f);
	// Rain on the lens and in the puddles (render_set_rain): none under a
	// roof. About 24,500 of velocity is 300 km/h.
	// The drops on the lens only from the cockpit (the author, 14 Nov: "switch off
	// the rain on lens effect, unless in the cockpit view"): a negative speed
	// says the camera is outside. The puddles' rings are in every view.
	render_set_rain(snow_rain ? min(snow_amount, 1.5f) * snow_open : 0.0f,
		ship_view_internal(&g.ships[g.pilot]) ? vec3_len(g.ships[g.pilot].velocity) * 0.0034f : -1.0f);
	float wind_k = snow_kind == 2 ? 0.0f : snow_kind == 3 ? 0.6f : 1.0f;
	sfx_set_wind(wind_k * min(snow_amount, 1.5f) * (0.15f + 0.85f * snow_open) * autopilot_wind_sound(), snow_gust_at(t), speed);
	if (snow_open < 0.01f) {
		return;
	}
	// The camera's own motion over the frame, as the sparks take it.
	static vec3_t last_eye;
	static float last_clock = -1.0f;
	vec3_t cam_v = g.ships[g.pilot].velocity;
	float fdt = t - last_clock;
	if (last_clock >= 0.0f && fdt > 1e-4f && fdt < 0.1f) {
		vec3_t v = vec3_mulf(vec3_sub(eye, last_eye), 1.0f / fdt);
		if (vec3_len(v) < 2.0f * vec3_len(cam_v) + 30.0f * M) {
			cam_v = v;
		}
	}
	last_eye = eye;
	last_clock = t;

	vec2i_t ss = platform_screen_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	float wind = snow_wind * M;
	float gust = snow_gust_at(t);
	float carried = wind * snow_gust_integral(t);
	vec3_t wind_v = vec3_mulf(snow_dir, wind * gust);
	vec3_t side = vec3(-snow_dir.z, 0, snow_dir.x);
	float road_y = sec ? sec->center.y : eye.y;
	// Whiteout surges ride the gusts.
	// At night the flakes in the headlamps are the only bright things in a
	// dark frame and clip; they are held to a little over half.
	float night_k = render_headlamps() ? 0.55f : 1.0f;
	float surge = 0.7f + 0.3f * clamp((gust - 1.0f) / max(snow_gust, 0.01f) * 0.5f + 0.5f, 0.0f, 1.0f);
	// Once a frame, not once a drop: under the harness it reads the
	// environment, and that was a quarter of the rain's CPU time.
	float rain_floor = autopilot_rain_floor();
	int drawn = 0;
	bool vec = render_vector_look();
	static const float vec_snow[3] = { 0.8f, 0.86f, 1.0f }, vec_rain[3] = { 0.45f, 0.6f, 0.8f };
	static const float vec_petal[3] = { 1.0f, 0.55f, 0.75f }, vec_sand[3] = { 1.0f, 0.55f, 0.3f };
	for (int l = 0; l < (int)len(snow_layers); l++) {
		const snow_layer_t *L = &snow_layers[l];
		// Sand: thicker along the ground.
		// Sand in the air does not fall either: it streams level with the
		// wind, thinner than the layer on the ground.
		float amount = L->drift ? snow_drift * (snow_kind == 3 ? 1.6f : 1.0f) : snow_kind == 3 ? 0.35f : 1.0f;
		int n = (int)(L->count * min(snow_amount, 2.0f) * (L->drift && snow_kind == 3 ? 2.2f : 1.0f));
		// THE VECTOR LOOK (VECTOR_COMPLETE.md E): weather as beam dashes, a
		// quarter of the cinematic count - short for snow and blossom, long
		// and slanted for rain, low streaks for sand.
		if (vec) {
			n = n / 4;
		}
		if (amount <= 0.0f || n <= 0) {
			continue;
		}
		float B = L->box_m * M;
		float H = L->height_m > 0.0f ? L->height_m * M : B;
		vec3_t centre = L->drift ? vec3(eye.x + fwd.x * B * 0.3f, road_y - 0.5f * H, eye.z + fwd.z * B * 0.3f)
		                         : vec3_add(eye, vec3_mulf(fwd, B * 0.3f));
		uint32_t seed = 0x5a0f1u + (uint32_t)l * 0x9e3779b9u;
		for (int i = 0; i < n; i++) {
			float r0 = fx_rand(seed, i, 0), r1 = fx_rand(seed, i, 1), r2 = fx_rand(seed, i, 2);
			float r3 = fx_rand(seed, i, 3), r4 = fx_rand(seed, i, 4), r5 = fx_rand(seed, i, 5);
			// Each flake takes the wind at its own share; the drift streams
			// faster and hops along the surface.
			float share = L->drift ? 1.15f + 0.3f * r3 : snow_kind == 3 ? 1.6f + 0.8f * r3 : 0.8f + 0.35f * r3;
			// Rain falls fast (the author, 13 Oct: "make the drops bigger and fall
			// faster"): 11-14 m/s, past a big drop's terminal speed on purpose -
			// a storm driven down.
			float fall = L->drift || snow_kind == 3 ? 0.0f : (snow_rain ? (11.0f + 3.0f * r4) : snow_kind == 2 ? (0.45f + 0.5f * r4) : (0.7f + 0.9f * r4)) * M;
			float w = 1.8f + 3.5f * r5;
			// A petal tumbles wider than a flake.
			float flut = snow_rain ? 0.0f : L->drift ? 0.15f * M : snow_kind == 2 ? 0.6f * M : 0.35f * M;
			float ph = 6.2831853f * r0;
			vec3_t p = vec3(r0 * B, r1 * H, r2 * B);
			p = vec3_add(p, vec3_mulf(snow_dir, carried * share));
			p.y += fall * t;
			// Flutter across the wind and up and down; a slow swirl as well.
			float fa = sinf(w * t + ph), fb = cosf(0.7f * w * t + 2.0f * ph);
			p = vec3_add(p, vec3_mulf(side, flut * fa + (snow_rain ? 0.0f : 1.2f * M * sinf(0.4f * t + 9.0f * r1))));
			if (L->drift) {
				p.y -= 0.45f * M * fabsf(sinf(1.7f * w * t + ph));
			}
			else {
				p.y += flut * fb;
			}
			// Into the box round the camera.
			vec3_t rel = vec3_sub(p, centre);
			rel.x -= B * floorf(rel.x / B + 0.5f);
			rel.y -= H * floorf(rel.y / H + 0.5f);
			rel.z -= B * floorf(rel.z / B + 0.5f);
			float edge = min(min(0.5f * B - fabsf(rel.x), 0.5f * B - fabsf(rel.z)), L->drift ? 0.5f * B : 0.5f * H - fabsf(rel.y));
			float fe = clamp(edge / (0.14f * B), 0.0f, 1.0f);
			if (L->drift) {
				// The drift thins with height: dense on the surface.
				fe *= clamp(1.0f - (rel.y + 0.5f * H) / H, 0.0f, 1.0f) * 0.7f + 0.3f;
			}
			vec3_t pos = vec3_add(centre, rel);
			vec3_t to = vec3_sub(pos, eye);
			float d = vec3_len(to);
			if (d < 1.5f * M || vec3_dot(to, fwd) < 0.42f * d || fe <= 0.0f) {
				continue;
			}
			// Its velocity, against the camera's, over the shutter.
			vec3_t v = vec3_mulf(wind_v, share);
			v.y += fall + (L->drift ? 0.0f : -flut * 0.7f * w * sinf(0.7f * w * t + 2.0f * ph));
			v = vec3_add(v, vec3_mulf(side, flut * w * cosf(w * t + ph)));
			// At racing speed a streak is the CAMERA's motion, so the rain's
			// shutter is short (1/150 s): at speed a drop is a dash, not a line
			// across the screen, and standing still the fall still reads.
			// A petal is a few centimetres of something solid: a short dash
			// at speed, not a line.
			vec3_t streak = vec3_mulf(vec3_sub(v, cam_v), snow_rain ? 1.0f / 150.0f : snow_kind == 2 ? 1.0f / 400.0f : snow_kind == 3 ? 1.0f / 300.0f : SNOW_SHUTTER);
			float sl = vec3_len(streak);
			if (sl > 1.2f * M) {
				streak = vec3_mulf(streak, 1.2f * M / sl);
				sl = 1.2f * M;
			}
			float size = (snow_rain ? 0.009f : L->size_m) * M * (0.6f + 0.8f * r4);
			float width = max(size, 1.3f * px * d);
			float a = L->alpha * amount * fe * surge * snow_open;
			// A raindrop is millimetres across and would fade to nothing by
			// this rule; it is seen as a streak, so it keeps a floor.
			a *= clamp(size / width, snow_rain ? rain_floor : 0.12f, 1.0f);
			if (!snow_rain) {
				a *= powf(size / (size + sl), 0.3f);
			}
			// Faded in from a metre and a half: the flakes right at the lens,
			// lit by the lamps a metre or two away, were long white bars.
			a *= clamp((d - 1.5f * M) / (2.5f * M), 0.0f, 1.0f) * night_k;
			if (a < 0.01f) {
				continue;
			}
			// Albedo at half scale (the shader doubles it): fresh snow, 0.9;
			// the rain soot-dark with a yellow-green cast, and denser.
			rgba_t col = snow_rain ? rgba(52, 50, 38, fx_u8(min(a, 1.0f) * 255.0f))
			           : snow_kind == 2 ? rgba(126, 92, 104, fx_u8(min(a, 1.0f) * 255.0f))   // cherry blossom
			           : snow_kind == 3 ? rgba(126, 88, 56, fx_u8(min(a, 1.0f) * 255.0f))    // Martian sand
			                            : rgba(112, 116, 120, fx_u8(min(a, 1.0f) * 255.0f));
			if (vec) {
				// A dash along its own motion, never shorter than a few pixels.
				float want = (snow_rain ? 9.0f : snow_kind == 3 ? 7.0f : 3.5f) * px * d;
				vec3_t dir = sl > 1e-3f ? vec3_mulf(streak, 1.0f / sl) : vec3(0, 1, 0);
				const float *vc = snow_rain ? vec_rain : snow_kind == 2 ? vec_petal : snow_kind == 3 ? vec_sand : vec_snow;
				rgba_t lc = vec_rgb(vc, min(a * 1.6f, 0.7f));
				xl_vec_line(vec3_sub(pos, vec3_mulf(dir, max(sl, want))), pos, lc, lc, 1.1f);
				drawn++;
				continue;
			}
			if (sl < 1.5f * width) {
				render_push_sprite(pos, vec2i((int)(width * 1.6f), (int)(width * 1.6f)), col, fx_flash);
			}
			else {
				vec3_t tail = vec3_sub(pos, streak);
				vec3_t c = vec3_mulf(vec3_add(pos, tail), 0.5f);
				vec3_t across = vec3_cross(streak, vec3_sub(c, eye));
				float al = vec3_len(across);
				if (al < 1e-4f) {
					continue;
				}
				across = vec3_mulf(across, width / al);
				fx_push_quad(c, vec3_mulf(streak, 0.5f * 1.15f + 0.5f * width / max(sl, 1e-3f)), across, col, fx_beam);
			}
			drawn++;
		}
	}
	if (autopilot_snow_debug()) {
		static float last_print = -10.0f;
		if (t - last_print >= 1.0f) {
			last_print = t;
			printf("snow: t %.1f drawn %d gust %.2f open %.2f wind %.1f m/s cam %.0f m/s\n",
				t, drawn, gust, snow_open, snow_wind * gust, vec3_len(cam_v) / M);
		}
	}
}
