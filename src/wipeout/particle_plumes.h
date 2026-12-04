// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// SMOKE AND STEAM (KORODERA_REMASTER.md session 2). The author: "Polluted skies".
// The circuit's own chimneys smoke and its cooling towers steam: a column of
// lit puffs from each top, rising and bending away on the pack's wind,
// widening as it goes. Soot from a chimney - dark, absorbing - and white
// steam from a tower, which thins out sooner. Every puff is a pure function
// of the cycle clock and its index: no random numbers, no state, the same
// plume at any frame rate. Found at load from the scene's own objects (the
// top of each, welded within a few metres); photoreal only, drawn with the
// rest of the smoke, far to near.
typedef struct {
	vec3_t top;
	float radius;    // of the stack's mouth
	bool steam;
	float vent;      // a steam VENT indoors: its scale against a tower's plume (0 not one)
} plume_t;
static plume_t plumes[PLUMES_MAX];
static int plumes_len = 0;
static vec3_t plume_wind;    // world direction, scaled to metres a second

void plumes_build(void) {
	plumes_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || (!pack->smoke_object && !pack->steam_object && pack->vents <= 0) || !autopilot_plumes()) {
		return;
	}
	// STEAM VENTS (content.h): at the foot of a wall every `vents`-th roofed
	// section, alternate sides.
	for (int i = 0, n = 0; pack->vents > 0 && i < g.track.section_count && plumes_len < 20; i++) {
		section_t *s = &g.track.sections[i];
		if (!s->next) {
			continue;
		}
		vec3_t o = track_section_flight_point(s);
		if (track_line_hit(o, vec3_add(o, vec3(0, -100.0f * M, 0))) >= 0.99f) {
			continue;
		}
		if (n++ % pack->vents) {
			continue;
		}
		vec3_t fwd = vec3_sub(s->next->center, s->center);
		fwd.y = 0;
		float fl = vec3_len(fwd);
		if (fl < 1.0f) {
			continue;
		}
		float sgn = ((n / pack->vents) & 1) ? -1.0f : 1.0f;
		vec3_t side = vec3_mulf(vec3(fwd.z / fl, 0, -fwd.x / fl), sgn);
		float wall = track_line_hit(o, vec3_add(o, vec3_mulf(side, 80.0f * M))) * 80.0f * M;
		if (wall > 79.0f * M || wall < 5.0f * M) {
			continue;
		}
		vec3_t at = vec3_add(s->center, vec3_mulf(side, wall - 1.2f * M));
		plumes[plumes_len++] = (plume_t){ at, 0.5f * M, true, 0.3f };
	}
	if (!pack->smoke_object && !pack->steam_object) {
		printf("plumes: %d steam vents\n", plumes_len);
		return;
	}
	// The lowest road (Y-down: the greatest y): a tower's top stands well
	// over it. The "cool" pieces include low cooling units 20 m up, whose
	// tops, steaming, read as a fire on the ground (first captures).
	float road_y = -1e30f;
	for (int i = 0; i < g.track.section_count; i++) {
		road_y = max(road_y, g.track.sections[i].center.y);
	}
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	plume_wind = vec3_mulf(vec3(sinf(wa), 0, cosf(wa)), max(pack->wind_mps, 1.0f));
	for (Object *o = scene_get_objects(); o && plumes_len < PLUMES_MAX; o = o->next) {
		bool smoke = pack->smoke_object && strncmp(o->name, pack->smoke_object, strlen(pack->smoke_object)) == 0;
		bool steam = pack->steam_object && strncmp(o->name, pack->steam_object, strlen(pack->steam_object)) == 0;
		if ((!smoke && !steam) || o->vertices_len == 0) {
			continue;
		}
		// The top: the highest vertices (Y-down: the least y), and the ring
		// of them within two metres of it.
		float top_y = 1e30f;
		for (int i = 0; i < o->vertices_len; i++) {
			top_y = min(top_y, o->origin.y + o->vertices[i].y);
		}
		vec3_t c = vec3(0, 0, 0);
		int n = 0;
		for (int i = 0; i < o->vertices_len; i++) {
			vec3_t v = vec3_add(o->origin, o->vertices[i]);
			if (v.y < top_y + 2.0f * M) {
				c = vec3_add(c, v);
				n++;
			}
		}
		c = vec3_mulf(c, 1.0f / n);
		float r = 0.0f;
		for (int i = 0; i < o->vertices_len; i++) {
			vec3_t v = vec3_add(o->origin, o->vertices[i]);
			if (v.y < top_y + 2.0f * M) {
				r = max(r, vec3_len(vec3(v.x - c.x, 0, v.z - c.z)));
			}
		}
		// A stack, not a wall: a top ring narrower than 40 m. And one plume a
		// mouth: tops within a few metres are the same mouth.
		if (r > 40.0f * M || r < 0.5f * M) {
			continue;
		}
		if (steam && road_y - c.y < 50.0f * M) {
			continue;
		}
		bool dup = false;
		for (int k = 0; k < plumes_len; k++) {
			if (vec3_len(vec3_sub(plumes[k].top, c)) < max(r, 4.0f * M)) {
				plumes[k].top.y = min(plumes[k].top.y, c.y);
				plumes[k].radius = max(plumes[k].radius, r);
				dup = true;
			}
		}
		if (!dup) {
			plumes[plumes_len++] = (plume_t){ c, r, steam, 0.0f };
		}
	}
	if (autopilot_trail_debug()) {
		for (int k = 0; k < plumes_len; k++) {
			printf("plumes: %s at (%.0f, %.0f, %.0f) mouth %.1f m\n", plumes[k].steam ? "steam" : "smoke",
				plumes[k].top.x, plumes[k].top.y, plumes[k].top.z, plumes[k].radius / M);
		}
	}
	printf("plumes: %d (smoke and steam)\n", plumes_len);
}

// DUST DEVILS (13 Nov, content_pack_t.devils): columns of dust standing off
// the track, wandering slowly, each a funnel of lit puffs winding up round its
// axis and leaning downwind as it rises. Where each stands is a hash of its
// number: beside a section, 90 to 260 m out. Pure functions of the cycle
// clock, like the plumes they are drawn with.
#define DEVIL_PUFFS 30
#define DEVIL_HEIGHT (55.0f * M)
static int devils_push(int ns, vec3_t eye) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || pack->devils <= 0 || g.track.section_count < 8 || !autopilot_plumes()) {
		return ns;
	}
	float now = (float)system_cycle_time();
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	vec3_t wind = vec3(sinf(wa), 0, cosf(wa));
	for (int dv = 0; dv < pack->devils; dv++) {
		uint32_t seed = 0xd057de1u + (uint32_t)dv * 2654435761u;
		section_t *s = &g.track.sections[(int)(fx_rand(seed, 0, 0) * (g.track.section_count - 2))];
		section_t *nx = s->next ? s->next : s;
		vec3_t along = vec3_sub(nx->center, s->center);
		along.y = 0;
		float al = vec3_len(along);
		if (al < 1.0f) {
			continue;
		}
		vec3_t lat = vec3(-along.z / al, 0, along.x / al);
		float out = (90.0f + 170.0f * fx_rand(seed, 0, 1)) * M * (fx_rand(seed, 0, 2) < 0.5f ? -1.0f : 1.0f);
		// It wanders a few tens of metres over a couple of minutes.
		float wt = now * 0.05f + 6.2831853f * fx_rand(seed, 0, 3);
		vec3_t base = vec3_add(s->center, vec3_mulf(lat, out));
		base = vec3_add(base, vec3(30.0f * M * sinf(wt), 0, 30.0f * M * cosf(0.7f * wt)));
		float de = vec3_len(vec3_sub(base, eye));
		if (autopilot_trail_debug()) {
			static float devil_print[8];
			if (dv < 8 && now - devil_print[dv] > 2.0f) {
				devil_print[dv] = now;
				vec3_t to = vec3_sub(base, eye);
				printf("devil %d: %.0f m off, bearing %.0f, by section %d\n", dv, de / M, atan2f(to.x, to.z) * 57.2958f, s->num);
			}
		}
		if (de > 1500.0f * M) {
			continue;
		}
		float life = 6.0f;
		float girth = 0.7f + 0.6f * fx_rand(seed, 0, 4);
		for (int k = 0; k < DEVIL_PUFFS && ns < FX_SMOKE_MAX; k++) {
			float age = fmodf(now + (k + fx_rand(seed, k + 1, 0)) * life / DEVIL_PUFFS, life);
			float up = powf(age / life, 0.8f);
			float h = DEVIL_HEIGHT * up;
			float ang = 6.2831853f * fx_rand(seed, k + 1, 1) + age * 2.6f;
			float r = (1.2f + 6.0f * up) * M * girth;
			vec3_t pos = vec3(base.x + cosf(ang) * r, base.y - h, base.z + sinf(ang) * r);
			pos = vec3_add(pos, vec3_mulf(wind, 0.3f * h * up));
			float size = (5.0f + 9.0f * up) * M * girth;
			float alpha = 0.34f * clamp(age / 0.5f, 0.0f, 1.0f) * clamp((life - age) / (0.45f * life), 0.0f, 1.0f);
			fx_smoke_t *sp = &fx_smoke[ns];
			sp->pos = pos;
			sp->e1 = vec3(0, 0, 0);
			sp->e2 = vec3(0, 0, 0);
			sp->size = (int)size;
			sp->color = rgba(104, 68, 44, fx_u8(alpha * 255.0f));
			sp->texture = fx_puff[(seed + k) & 3];
			fx_order[ns] = (fx_order_t){ vec3_len(vec3_sub(pos, eye)), (uint16_t)ns };
			ns++;
		}
	}
	return ns;
}

// Each plume's puffs into the smoke list, far to near with the rest.
static int plumes_push(int ns, vec3_t eye) {
	float now = (float)system_cycle_time();
	float far = 2500.0f * M;
	for (int p = 0; p < plumes_len; p++) {
		plume_t *pl = &plumes[p];
		if (vec3_len(vec3_sub(pl->top, eye)) > far) {
			continue;
		}
		float vk = pl->vent > 0.0f ? pl->vent : 1.0f;
		if (pl->vent > 0.0f && vec3_len(vec3_sub(pl->top, eye)) > 220.0f * M) {
			continue;
		}
		float life = pl->vent > 0.0f ? 4.5f : pl->steam ? 9.0f : 16.0f;
		float mouth = pl->vent > 0.0f ? pl->radius : max(pl->radius, 1.0f * M);
		for (int k = 0; k < PLUME_PUFFS && ns < FX_SMOKE_MAX; k++) {
			uint32_t seed = 0x5304eu + (uint32_t)p * 7919u;
			float phase = fx_rand(seed, k, 0);
			float age = fmodf(now + (k + phase) * life / PLUME_PUFFS + 97.0f * p, life);
			// Up out of the mouth, slowing as it cools; carried downwind,
			// faster the higher it is; wandering a little.
			float rise = ((pl->steam ? 4.0f : 6.0f) * 3.0f * (1.0f - expf(-age / 3.0f)) * M + 0.6f * age * M) * (pl->vent > 0.0f ? 0.55f : 1.0f);
			// A vent is under a roof: no wind carries it.
			vec3_t drift = pl->vent > 0.0f ? vec3(0, 0, 0) : vec3_mulf(plume_wind, age * M * (0.5f + 0.5f * clamp(age / 4.0f, 0.0f, 1.0f)));
			vec3_t wander = vec3((fx_rand(seed, k, 1) - 0.5f) * 3.0f * vk * M * sqrtf(age), 0, (fx_rand(seed, k, 2) - 0.5f) * 3.0f * vk * M * sqrtf(age));
			vec3_t pos = vec3_add(vec3_add(pl->top, vec3(0, -rise, 0)), vec3_add(drift, wander));
			float size = mouth * (pl->steam ? 1.3f : 1.6f) + (pl->steam ? 2.2f : 1.4f) * vk * 1.4f * age * M;
			float in = clamp(age / 0.8f, 0.0f, 1.0f);
			float out = clamp((life - age) / (0.5f * life), 0.0f, 1.0f);
			float alpha = (pl->vent > 0.0f ? 0.32f : pl->steam ? 0.55f : 0.7f) * in * out;
			// Albedo at half scale (the shader doubles it): soot near black,
			// greying as it thins; steam white.
			float grey = pl->steam ? 112.0f : 22.0f + 30.0f * clamp(age / life, 0.0f, 1.0f);
			fx_smoke_t *sp = &fx_smoke[ns];
			sp->pos = pos;
			sp->e1 = vec3(0, 0, 0);
			sp->e2 = vec3(0, 0, 0);
			sp->size = (int)size;
			sp->color = pl->steam ? rgba(fx_u8(grey), fx_u8(grey), fx_u8(grey * 0.98f), fx_u8(alpha * 255.0f))
			                      : rgba(fx_u8(grey * 1.06f), fx_u8(grey), fx_u8(grey * 0.9f), fx_u8(alpha * 255.0f));
			sp->texture = fx_puff[(seed + k) & 3];
			fx_order[ns] = (fx_order_t){ vec3_len(vec3_sub(pos, eye)), (uint16_t)ns };
			ns++;
		}
	}
	return ns;
}
