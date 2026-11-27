#!/usr/bin/env python3
"""THE DRAMA REEL: all 23 circuits, races that end on a knife edge.

The author, 24 Nov: "a new showreel, no dev labels, ship marker on, fps counter on,
all 23 circuits, mix rapier/phantom. 50/50 vector/cinematic. dry run to ensure
a good blend of exciting climactic racing, inc violent passes, a couple hairs
breadth finishes, last minute rescues. mix full races/replays, and select 1-2
lap segments."

Three kinds of segment:

	RACE     three laps to the line, then the podium.
	REPLAY   three laps to the line, then the director's replay of all of it.
	SPRINT   one or two laps to the line (WIPEOUT_LAPS 1-2, harness only),
	         from the back of the grid: the field carved through in a minute.

and four ROLES, each a way the finish is steered with the rank hold
(WIPEOUT_HOLD_*) and the PILOT+ chase dial - and then a seed searched for that
makes it happen:

	PHOTO    held second, let go over the last sections: first or second by a
	         section or less at the line (a hair's breadth).
	RESCUE   held down the field, let go for the last lap's closing stretch:
	         the race saved at the last minute, places taken late.
	CHARGE   never held, the chase dial high: through the field, contact and
	         weapons on the way (the violent passes).
	LEAD     never held: out front, the pack in the mirrors.

The driver is PILOT+ on the ship's own physics, taking and firing the pads'
weapons (WIPEOUT_PRO_PLAYER); the rivals on MEDIUM or HARD with FULL weapons,
RIVALS and their own fights. Twelve ships, PLACE MARKERS and the FPS counter
on, nothing else written on the screen. 1280x720 at a 240 cap on the MSI.

	python3 test/showcase_drama.py               the reel, on the MSI
	python3 test/showcase_drama.py --list        the running order and its length
	python3 test/showcase_drama.py --from 7      start at segment 7 (after a stop)
	python3 test/showcase_drama.py --only 7      one segment
	python3 test/showcase_drama.py --dry         every segment fast, small and muted on
	                                             the laptop: how each ends, and its drama
	python3 test/showcase_drama.py --dry --search 8    eight seeds a segment, scored

Ctrl+C in the Terminal stops it. Logs go to showcase-drama-<date>/.
"""
import sys, os, re, time, argparse, subprocess
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import harness
from harness import run
from timedemo import BIN, PHOTOREAL
from showcase import MOODS, LOAD_S, view_keys
import showcase_mixup as m
from showcase_mixup import (CINE, RAINBOW, RAINBOW_PLUS, RAINBOW_PLUS_PLUS, WO1, XL, WO3, RAPIER, PHANTOM,
	CLASSES, GAMES, TEAM_NAMES, AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR,
	TALON, SAGARMATHA, VALPARAISO, PHENITIA, GARE, ODESSA, VOSTOK, SPILSKINANKE,
	PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR)
from showcase import MORNING, NOON, EVENING, NIGHT

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MEDIUM, HARD = 1, 2
DIFFS = {0: 'EASY', 1: 'MEDIUM', 2: 'HARD', 3: 'ULTRA'}
VEC = 'vector'   # the vector look by class: PHOSPHOR in Rapier... (palette_of)
RP, RPP = RAINBOW_PLUS, RAINBOW_PLUS_PLUS

RACE, REPLAY, SPRINT1, SPRINT2 = 'race', 'replay', 'sprint 1 lap', 'sprint 2 laps'
PHOTO, RESCUE, CHARGE, LEAD = 'photo', 'rescue', 'charge', 'lead'
# The first search's settings, kept where they gave the better race: a charge
# never held, and a rescue let go from fifth over the last 90 sections.
CHARGE_FREE, RESCUE5 = 'charge*', 'rescue*'
LAPS = {RACE: 3, REPLAY: 3, SPRINT1: 1, SPRINT2: 2}

# How each role is steered. The PILOT+ chase dial (WIPEOUT_PILOT_CHASE) adds
# thrust and grip while the ship is short of where its race wants it; PHANTOM
# takes more (the proof reel's finding: at PHANTOM pace the rivals are quicker
# against the ship).
def role_env(role, cls):
	chase = 0.5 if cls == PHANTOM else 0.3
	if role == PHOTO:
		return {'WIPEOUT_HOLD_RANK': 2, 'WIPEOUT_HOLD_GAP': 2, 'WIPEOUT_HOLD_YIELD': 1,
			'WIPEOUT_HOLD_FINAL': 40, 'WIPEOUT_HOLD_FINAL_GAP': -1, 'WIPEOUT_PILOT_CHASE': chase}
	if role == RESCUE5:
		return {'WIPEOUT_HOLD_RANK': 5, 'WIPEOUT_HOLD_GAP': 3, 'WIPEOUT_HOLD_YIELD': 1,
			'WIPEOUT_HOLD_FINAL': 90, 'WIPEOUT_HOLD_FINAL_GAP': 999, 'WIPEOUT_PILOT_CHASE': chase + 0.3}
	if role == CHARGE_FREE:
		return {'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_PILOT_CHASE': chase}
	if role == RESCUE:
		# Held fourth, let go over the last 120 sections to win by a
		# section. Let go from fifth over the last 90 (the first search), it
		# ran out of road: 2nd-4th, often well back.
		return {'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_HOLD_GAP': 3, 'WIPEOUT_HOLD_YIELD': 1,
			'WIPEOUT_HOLD_FINAL': 120, 'WIPEOUT_HOLD_FINAL_GAP': -1, 'WIPEOUT_PILOT_CHASE': chase + 0.3}
	if role == CHARGE:
		# Through the field to second, on the leader's tail, and past it in
		# the last 30 sections. Never held, a PHANTOM charge won by 25-110
		# sections (the first search): through the field, but no race at the
		# end.
		return {'WIPEOUT_HOLD_RANK': 2, 'WIPEOUT_HOLD_GAP': 1, 'WIPEOUT_HOLD_FINAL': 30,
			'WIPEOUT_HOLD_FINAL_GAP': -1, 'WIPEOUT_PILOT_CHASE': chase}
	return {'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_PILOT_CHASE': chase}
	return {'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_PILOT_CHASE': chase}


def tune(name, env=None):
	return dict(env or {}, WIPEOUT_MUSIC=name)


# (name, circuit, light, class, look, ship game, team, weapons + HUD game,
#  rivals, kind, role, race seconds from the dry run, extra env)
# Each WIPEOUT_SEED is the one the seed search (--dry --search) scored best for
# the segment's role; change anything the simulation reads and search again.
SEGMENTS = [
	('Karbonis V',     KARBONIS,     MORNING, PHANTOM, RPP,  WO3, ICARAS,  WO3, MEDIUM, SPRINT2, CHARGE_FREE, 60, tune('WIPEOUT 3 TRACK 5')),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  CINE, WO1, AG,      WO1, MEDIUM, RACE,    PHOTO,  150, tune('LOOPS OF FURY')),
	('Mega Mall',      MEGAMALL,     NIGHT,   PHANTOM, VEC,  WO3, ASSEGAI, WO3, MEDIUM, SPRINT1, CHARGE, 35, tune('WIPEOUT 3 TRACK 6')),
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  CINE, XL,  PIRANHA, XL,  HARD,   REPLAY, RESCUE5, 125, tune('LANDMASS')),
	('Arridos IV',     ARRIDOS,      EVENING, PHANTOM, RP,   WO1, FEISAR,  WO1, MEDIUM, SPRINT2, RESCUE5, 75, tune('COLD COMFORT')),
	('Sampa Run',      SAMPA,        NIGHT,   RAPIER,  CINE, WO3, GOTEKI,  WO3, MEDIUM, SPRINT2, CHARGE, 70, tune('WIPEOUT 3 TRACK 1')),
	('Valparaiso',     VALPARAISO,   NOON,    PHANTOM, RPP,  XL,  AURICOM, XL,  MEDIUM, RACE, RESCUE5, 115, tune('TENTATIVE')),
	('Terramax',       TERRAMAX,     NIGHT,   RAPIER,  CINE, WO3, PIRANHA, WO1, MEDIUM, SPRINT1, CHARGE, 40, {}),
	('Hi-Fumii',       HIFUMII,      EVENING, PHANTOM, VEC,  WO3, ICARAS,  WO3, HARD,   SPRINT2, PHOTO,  52, {}),
	('Korodera',       KORODERA,     NIGHT,   RAPIER,  CINE, WO1, QIREX,   WO1, MEDIUM, REPLAY,  PHOTO,  150, dict(tune('FIRESTARTER'), WIPEOUT_STORM=10)),
	("Talon's Reach",  TALON,        NIGHT,   PHANTOM, RPP,  XL,  QIREX,   XL,  MEDIUM, SPRINT2, CHARGE, 48, tune('TRANCEVAAL')),
	('Stanza Inter',   STANZA,       EVENING, RAPIER,  CINE, WO3, GOTEKI,  WO3, MEDIUM, SPRINT2, RESCUE5, 70, {}),
	('Firestar',       FIRESTAR,     NIGHT,   PHANTOM, RP,   WO1, AURICOM, WO1, MEDIUM, RACE,    CHARGE, 110, tune('START SIX')),
	('Sagarmatha',     SAGARMATHA,   NOON,    RAPIER,  CINE, XL,  FEISAR,  XL,  MEDIUM, SPRINT1, PHOTO,  35, {}),
	('Terminal',       TERMINAL,     NIGHT,   PHANTOM, VEC,  WO3, ASSEGAI, WO3, MEDIUM, SPRINT2, CHARGE, 60, {}),
	('Odessa Keys',    ODESSA,       NIGHT,   RAPIER,  CINE, XL,  QIREX,   XL,  MEDIUM, RACE, RESCUE5, 125, tune('AFRO RIDE')),
	('Silverstream',   SILVERSTREAM, NIGHT,   PHANTOM, RPP,  WO1, AG,      WO1, MEDIUM, SPRINT1, CHARGE, 35, {}),
	('Phenitia Park',  PHENITIA,     EVENING, RAPIER,  CINE, XL,  AURICOM, XL,  MEDIUM, SPRINT2, PHOTO,  70, {}),
	('Manor Top',      MANOR,        NIGHT,   PHANTOM, RP,   WO3, PIRANHA, WO3, MEDIUM, REPLAY, RESCUE5, 105, tune('DOH T')),
	('Vostok Island',  VOSTOK,       NIGHT,   RAPIER,  CINE, XL,  PIRANHA, XL,  MEDIUM, SPRINT1, CHARGE_FREE, 40, {}),
	('P-Mar Project',  PMAR,         MORNING, PHANTOM, VEC,  WO3, GOTEKI,  WO3, MEDIUM, SPRINT2, RESCUE5, 65, tune('CAIRODROME')),
	('Spilskinanke',   SPILSKINANKE, EVENING, RAPIER,  CINE, XL,  AG,      XL,  HARD,   RACE,    PHOTO,  120, tune('DUST UP BEATS')),
	('Porto Kora',     PORTO,        NIGHT,   PHANTOM, RPP,  WO3, ICARAS,  WO3, MEDIUM, REPLAY,  PHOTO,  100, tune('CARDINAL DANCER')),
]

# The seed each segment races, by segment number: the search's best for its
# role (filled from `--dry --search 8`, 24 Nov). A segment not here races
# 401 + 13 x its index.
SEEDS = {1: 404, 2: 418, 3: 427, 4: 440, 5: 460, 6: 467, 7: 486, 8: 497, 9: 505, 10: 525, 11: 532, 12: 549, 13: 561, 14: 572, 15: 589, 16: 596, 17: 611, 18: 622, 19: 635, 20: 653, 21: 664, 22: 678, 23: 692}

COMMON = {
	# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, as the master reel.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0,
	# On the screen: the place markers and the FPS counter, and nothing that
	# is the harness's (no caption, no AUTOPILOT banner, no track map).
	'WIPEOUT_PLACE_MARKERS': 1, 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_HUD_AUTOPILOT': 0,
	'WIPEOUT_TRACK_MAP': 0,
	# The field: twelve ships, FULL weapons, grudges and their own fights.
	'WIPEOUT_GRID': 12, 'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_EXTRA_WEAPONS': 1, 'WIPEOUT_RIVALS': 1,
	'WIPEOUT_AI_FIGHT': 1.5,
	# The driver: PILOT+, taking and firing the pads' weapons.
	'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_PRO_PLAYER': 1,
	'WIPEOUT_WEAPON_BANK': 0, 'WIPEOUT_WEAPON_CAM': 1,
	# The desk lights (LightSwitch, "Let games control the lights" ticked):
	# a harness run never drives them unless asked (lights.h).
	'WIPEOUT_LIGHTS': 1,
}

HOLD_RACE = 9.0      # seconds on the podium after a race or sprint
HOLD_REPLAY = 6.0    # seconds on the result before its replay


def estimate(seg):
	race = seg[11]
	if seg[9] == REPLAY:
		return LOAD_S + race + HOLD_REPLAY + (race + 8.0) * 1.1 + 2.5
	return LOAD_S + race + HOLD_RACE


def look_name(look):
	return {CINE: 'CINEMATIC', VEC: 'VECTOR', RP: 'VECTOR RAINBOW+', RPP: 'VECTOR RAINBOW++', RAINBOW: 'VECTOR RAINBOW'}[look]


def describe(i, seg):
	name, where, sun, cls, look, sgame, steam, rules, diff, kind, role, race_s, extra = seg
	return '%2d  %-14s %-7s %-7s %-17s %-20s %-6s %-13s %s' % (i + 1, name, CLASSES[cls], MOODS[sun], look_name(look),
		'%s %s' % (GAMES[sgame], TEAM_NAMES[steam]), DIFFS[diff], kind, role)


def env_of(i, seg, mute, dry):
	name, where, sun, cls, look, sgame, steam, rules, diff, kind, role, race_s, extra = seg
	game, index = where
	env = dict(PHOTOREAL)
	env.update({
		'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': sun,
		'WIPEOUT_CIRCUIT': index if game == WO1 else 0,
		'WIPEOUT_XL_TRACK': index if game == XL else 0,
		'WIPEOUT_WO3_TRACK': index if game == WO3 else 0,
		'WIPEOUT_SHIP_GAME': sgame, 'WIPEOUT_SHIP_TEAM': steam, 'WIPEOUT_RULES_GAME': rules,
		'WIPEOUT_FIELD_MIX': 1,
		# Under 2097's and WipEout 3's rules the driver cannot be eliminated
		# (a segment has to reach the line); its rivals can.
		'WIPEOUT_XL_IMMORTAL': 1 if rules != WO1 else 0,
		'WIPEOUT_CLASS': cls, 'WIPEOUT_SEED': SEEDS.get(i + 1, 401 + 13 * i), 'WIPEOUT_RACE_TYPE': 1,
		'WIPEOUT_LAPS': LAPS[kind],
		'WIPEOUT_AI_DIFFICULTY': diff, 'WIPEOUT_MAYHEM': 0,
		'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1,
		'WIPEOUT_MUTE': 1 if (mute or dry) else 0,
		'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_TIMEOUT': 1200, 'WIPEOUT_NO_VSYNC': 1 if dry else 0,
		'SDL_MAC_BACKGROUND_APP': '1' if dry else '0',
		'WIPEOUT_KEYS': view_keys(race_s),
	})
	if look is not CINE:
		env['WIPEOUT_VECTOR'] = 1
		env['WIPEOUT_VECTOR_PALETTE'] = m.palette_of(None if look == VEC else look, cls)
		if look == RPP:
			env['WIPEOUT_VECTOR_PLUS'] = 1
	env.update(COMMON)
	env.update(role_env(role, cls))
	env.update(extra)
	if dry:
		# The race alone, small and fast: its result is the simulation's,
		# which does not depend on the window, the look or the frame rate.
		env['WIPEOUT_QUIT_AT_FINISH'] = 1
		env['WIPEOUT_WINDOW'] = '320x180'
		env['WIPEOUT_LIGHTS'] = 0
		for k in ('WIPEOUT_OUTPUT_RES', 'WIPEOUT_FRAME_CAP', 'WIPEOUT_MUSIC'):
			env.pop(k, None)
	elif kind == REPLAY:
		env['WIPEOUT_REPLAY_AFTER_FINISH'] = HOLD_REPLAY
		env['WIPEOUT_QUIT_AFTER_REPLAY'] = 2.5
	else:
		env['WIPEOUT_QUIT_AT_FINISH'] = int(HOLD_RACE)
	return env


def tag_of(i, seg):
	return '%02d-%s' % (i + 1, seg[0].lower().replace("'", '').replace(' ', '-'))


# THE DRAMA IN A LOG. The player's own events (race.c, `event:` lines under
# WIPEOUT_WEAPON_DEBUG) and the FINISH line:
#  - a VIOLENT pass: a place taken from a ship the player touched or hit in
#    the 1.5 s before;
#  - LATE gains: places net in the last 20% of the race (the rescue);
#  - the MARGIN at the line, in sections either side (a section is ~13 m,
#    under a tenth of a second at PHANTOM pace): 0-1 is a hair's breadth.
def drama_of(out, tag):
	try:
		log = open(os.path.join(out, tag + '.log'), errors='replace').read()
	except OSError:
		return None
	f = re.search(r'FINISH at GO\+([0-9.]+)s, place (\d+) of (\d+), (-?\d+) sections behind the ship ahead, (-?\d+) ahead', log)
	if not f:
		return None
	secs, place, field, ba, ab = float(f.group(1)), int(f.group(2)), int(f.group(3)), int(f.group(4)), int(f.group(5))
	ev = [(float(t), lap, int(pl), kind, int(s), int(o)) for t, lap, pl, kind, s, o in
		re.findall(r'^event: t=([0-9.]+) lap (\d+) of \d+ place (\d+) (\w+) ship p(-?\d+) other p(-?\d+)', log, re.M)]
	# Places flap when two ships run side by side (the rank is taken every
	# step: 254 "passes" and 243 lost in one 93 s sprint), so a pass counts
	# only if the place is still held STICK seconds on.
	STICK = 1.5
	moves = [e for e in ev if e[3] in ('pass', 'passed')]

	def place_at(t):
		p = moves[0][2] + (1 if moves and moves[0][3] == 'pass' else -1) if moves else place
		for e in moves:
			if e[0] > t:
				break
			p = e[2]
		return p
	contact = [e for e in ev if e[3] in ('collision', 'hit')]
	passes, lost, violent = [], [], 0
	for t, lap, pl, kind, s, o in moves:
		if kind == 'pass' and t + STICK <= secs and place_at(t + STICK) <= pl:
			passes.append(t)
			if any(c[0] <= t and t - c[0] <= STICK and (c[4] == o or c[5] == o) for c in contact):
				violent += 1
		elif kind == 'passed' and t + STICK <= secs and place_at(t + STICK) >= pl:
			lost.append(t)
	late_from = secs * 0.8
	late = place_at(late_from) - place
	passes, lost = [0] * len(passes), [0] * len(lost)
	# First: the lead over second. Lower: the closer of the ship ahead and
	# the ship behind.
	margin = ab if place == 1 else min(ba, ab)
	rescues = len(re.findall(r'^rescue: begins', log, re.M))
	return {'secs': secs, 'place': place, 'field': field, 'ba': ba, 'ab': ab, 'margin': margin,
		'passes': len(passes), 'lost': len(lost), 'violent': violent, 'late': late,
		'contact': len(contact), 'rescues': rescues}


def score(role, d):
	"""How well a dry run did its segment's job (higher is better)."""
	role = {CHARGE_FREE: CHARGE, RESCUE5: RESCUE}.get(role, role)
	if d is None:
		return -1e9
	s = 2.0 * d['violent'] + 0.4 * d['passes'] - 5.0 * d['rescues']
	# Every role wants a race at the end, not a procession.
	s += (4.0 if d['margin'] <= 2 else 2.0 if d['margin'] <= 5 else 0.0) - 0.15 * max(d['margin'] - 10, 0)
	podium = d['place'] <= 3
	if role == PHOTO:
		s += (12.0 if d['margin'] <= 1 else 6.0 if d['margin'] <= 2 else 0.0) + (4.0 if d['place'] <= 2 else 0.0)
	elif role == RESCUE:
		s += 5.0 * max(d['late'], 0) + (8.0 if d['place'] == 1 else 4.0 if podium else 0.0) + (4.0 if d['margin'] <= 2 else 0.0)
	elif role == CHARGE:
		s += 1.5 * d['violent'] + (6.0 if d['place'] == 1 and d['margin'] <= 3 else 3.0 if podium else 0.0) + 0.3 * d['contact']
	else:
		s += 6.0 if d['place'] == 1 else 0.0
	return s


def describe_drama(d):
	if d is None:
		return 'NO FINISH'
	return '%2d of %d, -%d / +%d  %6.1f s  passes %2d (violent %d, late %+d), lost %2d, contact %2d%s' % (
		d['place'], d['field'], d['ba'], d['ab'], d['secs'], d['passes'], d['violent'], d['late'], d['lost'], d['contact'],
		', RESCUED %d' % d['rescues'] if d['rescues'] else '')


def dry(plan, out, binary, seeds, jobs):
	"""Every segment with `seeds` seeds from its own on, fast and small."""
	# One seed: the chosen one (the dry run of the reel itself). More: a
	# search from each segment's base seed.
	work = [(i, seg, int(env_of(i, seg, True, True)['WIPEOUT_SEED']) if seeds == 1 else 401 + 13 * i + k)
		for i, seg in plan for k in range(seeds)]
	print('\nDRY RUN: %d races (%d segments x %d seeds), %d at a time, small windows on the laptop.\n'
		% (len(work), len(plan), seeds, jobs), flush=True)

	def one(item):
		i, seg, seed = item
		tag = '%s-seed%d' % (tag_of(i, seg), seed)
		env = env_of(i, seg, True, True)
		env['WIPEOUT_SEED'] = seed
		try:
			run(out, tag, env, [], 0.05, quit_after=900, binary=binary, screen_word='laptop', headless=30)
		except Exception as e:
			print('    %s: %s' % (tag, e), flush=True)
		return i, seg, seed, drama_of(out, tag)

	with ThreadPoolExecutor(jobs) as ex:
		rows = list(ex.map(one, work))
	best = {}
	for i, seg, seed, d in rows:
		sc = score(seg[10], d)
		if i not in best or sc > best[i][0]:
			best[i] = (sc, seed, d)
		print('%2d  %-14s %-13s %-6s seed %-4d %6.1f  %s' % (i + 1, seg[0], seg[9], seg[10], seed, sc, describe_drama(d)), flush=True)
	print('\nBEST SEED A SEGMENT:')
	photo = late = violent = 0
	total = 0.0
	for i, seg in plan:
		sc, seed, d = best[i]
		print('%2d  %-14s %-13s %-6s seed %-4d %6.1f  %s' % (i + 1, seg[0], seg[9], seg[10], seed, sc, describe_drama(d)))
		if d:
			photo += d['margin'] <= 1
			late += d['late'] > 0
			violent += d['violent']
			est = list(seg)
			est[11] = d['secs']
			total += estimate(tuple(est))
	print('\nOver the reel: %d hair\'s-breadth finishes (a section or less), %d late rescues, %d violent passes; about %.0f minutes.'
		% (photo, late, violent, total / 60.0))
	return best


def rescore(out):
	"""The dry run's table again from its logs, with the scoring as it is now."""
	best = {}
	for i, seg in enumerate(SEGMENTS):
		for f in sorted(os.listdir(out)):
			mt = re.match(re.escape(tag_of(i, seg)) + r'-seed(\d+)\.log$', f)
			if not mt:
				continue
			d = drama_of(out, f[:-4])
			sc = score(seg[10], d)
			print('%2d  %-14s %-13s %-6s seed %-4s %6.1f  %s' % (i + 1, seg[0], seg[9], seg[10], mt.group(1), sc, describe_drama(d)))
			if i not in best or sc > best[i][0]:
				best[i] = (sc, int(mt.group(1)), d)
	print('\nBEST SEED A SEGMENT:')
	for i, seg in enumerate(SEGMENTS):
		if i in best:
			sc, seed, d = best[i]
			print('%2d  %-14s %-13s %-6s seed %-4d %6.1f  %s' % (i + 1, seg[0], seg[9], seg[10], seed, sc, describe_drama(d)))
	return best


def main():
	ap = argparse.ArgumentParser(description='The DRAMA reel: all 23 circuits.')
	ap.add_argument('--list', action='store_true', help='print the running order and stop')
	ap.add_argument('--from', dest='start', type=int, default=1, help='start at this segment')
	ap.add_argument('--only', default=None, help='these segments alone (a comma list)')
	ap.add_argument('--mute', action='store_true', help='no sound')
	ap.add_argument('--dry', action='store_true', help='every segment fast, small and muted on the laptop')
	ap.add_argument('--search', type=int, default=1, help='with --dry: this many seeds a segment')
	ap.add_argument('--jobs', type=int, default=7, help='with --dry: games at once (10 at most; 7 by default, as other things run)')
	ap.add_argument('--binary', default=BIN, help='the game binary (a copy, so a rebuild cannot disturb a dry run)')
	ap.add_argument('--rescore', default=None, help='score a dry run\'s logs folder again, without racing')
	ap.add_argument('--out', default=None, help='the logs folder (default showcase-drama-<date>)')
	a = ap.parse_args()

	if a.rescore:
		rescore(a.rescore)
		return
	only = [int(x) for x in a.only.split(',')] if a.only else None
	plan = [(i, s) for i, s in enumerate(SEGMENTS) if (only is None and i + 1 >= a.start) or (only and i + 1 in only)]
	total = sum(estimate(s) for i, s in plan)
	print('THE DRAMA REEL, 1280x720 at 240 Hz - %d segments, about %.0f minutes, on the %s.'
	      % (len(plan), total / 60.0, 'laptop screen (a dry run)' if a.dry else 'MSI, fullscreen'))
	for i, s in plan:
		print('    ' + describe(i, s))
	if a.list:
		return
	if not os.path.exists(BIN):
		sys.exit('\nNo build at %s - build it in Xcode first (Cmd+B).' % BIN)
	for folder, what in (('wipeout3', 'test/extract3.py'), ('wipeout2097', 'test/extract2097.py')):
		if not os.path.isdir(os.path.join(REPO, folder)):
			sys.exit('\nNo ./%s/ - its circuits and ships need the disc data (%s).' % (folder, what))
	out = a.out or os.path.join(REPO, time.strftime('showcase-drama-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	if a.dry:
		# The author, 24 Nov: up to ten games at once for testing.
		harness.MAX_GAMES = min(max(a.jobs, 1), 10)
		dry(plan, out, a.binary, a.search, harness.MAX_GAMES)
		return
	print('\nLogs in %s. Ctrl+C here stops the reel.\n' % out, flush=True)
	t_all = time.time()
	for n, (i, seg) in enumerate(plan):
		tag = tag_of(i, seg)
		print('[%d/%d] %s' % (n + 1, len(plan), describe(i, seg).strip()), flush=True)
		t0 = time.time()
		try:
			run(out, tag, env_of(i, seg, a.mute, False), [], 0.0, quit_after=900, binary=BIN, screen_word='msi')
		except KeyboardInterrupt:
			subprocess.run(['pkill', '-x', 'wipeout'])
			print('\nStopped at segment %d. Resume with: python3 test/showcase_drama.py --from %d' % (i + 1, i + 1))
			return
		d = drama_of(out, tag)
		print('    %.0f s%s' % (time.time() - t0, '' if d is None else ' - ' + describe_drama(d)), flush=True)
	print('\nThe end - %.1f minutes.' % ((time.time() - t_all) / 60.0))


if __name__ == '__main__':
	main()
