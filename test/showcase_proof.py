#!/usr/bin/env python3
"""THE PROOF REEL: whole races to the line, and the replays of some of them.

The author, 16 Nov, of the handling and AI work: "the proof of all this, aside from
play, will be a 40 minute showreel (same composition as usual) a series of
full races and replays, culminating in a mix of our player finishing well
ahead, close 1st, close 2nd at your discretion per race. real weapon pad
selection. dry run as fast as possible to ensure you get the result above."

What is new in it:

	THE DRIVER takes its weapons from the pads (WIPEOUT_PRO_PLAYER): it steers
	for weapon and boost pads, holds what a pad gives it, and fires when there
	is something for it to do - nothing is handed to it and nothing is fired
	on a timer.

	THE FINISH of each race is steered, not left to luck (WIPEOUT_HOLD_RANK,
	WIPEOUT_HOLD_FINAL): AHEAD is let go from the grid and wins clear; WIN
	sits second and is let past over the last sections for a close first;
	SECOND sits second to the line. Each race's result is in SEGMENTS, and
	`--dry` races every one of them at many times real speed in small windows
	on the laptop and checks the result the log reports.

	THE FIELD is on the difficulty and field size each row says, with FULL AI
	weapons and RIVALS: twelve ships under 2097's and WipEout 3's rules.

The driver flies the rivals' model (PRO autopilot), so the reel shows the
RIVALS and the pack - their walls, their spread, their shooting - not the
player's own handling, which only play shows.

	python3 test/showcase_proof.py              the whole reel, on the MSI
	python3 test/showcase_proof.py --list       the running order and its length
	python3 test/showcase_proof.py --from 4     from the fourth race
	python3 test/showcase_proof.py --only 2     one race
	python3 test/showcase_proof.py --mute       no sound
	python3 test/showcase_proof.py --dry        every race, fast, small, muted, on the laptop: results only

Ctrl+C in the Terminal stops it. Logs go to showcase-proof-<date>/.
"""
import sys, os, re, time, argparse, subprocess
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run
from timedemo import BIN, PHOTOREAL
from showcase import MOODS, LOAD_S, view_keys
import showcase_mixup as m
from showcase_mixup import (CINE, RAINBOW_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM, CLASSES, GAMES, TEAM_NAMES,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, KORODERA, SILVERSTREAM, FIRESTAR,
	SAGARMATHA, VALPARAISO, GARE, ODESSA, VOSTOK, PORTO, SAMPA, HIFUMII, MANOR,
	MORNING, NOON, EVENING, NIGHT)
from showcase_vectorhud import AMBER, GREEN

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RP = RAINBOW_PLUS
EASY, MEDIUM, HARD, ULTRA = 0, 1, 2, 3
DIFFS = {0: 'EASY', 1: 'MEDIUM', 2: 'HARD', 3: 'ULTRA'}

# How a race is meant to end, and the harness settings that steer it there.
AHEAD, WIN, SECOND = 'well ahead', 'close 1st', 'close 2nd'
# 18 Nov: PILOT+ (PILOT_PLUS.md) races the rivals at MEDIUM; the seeds below
# were searched again for it. Four races also take a little of the dial
# (WIPEOUT_PILOT_PACE_MULT, 1.1-1.25): the two at PHANTOM pace, Valparaiso's
# "well ahead" in the heavy Auricom, and Porto Kora - no seed of seven ended
# them as wanted without it.
# 17 Nov: the PILOT flies the ship on its own physics, so it races the rivals
# at EASY (a seed search at MEDIUM to ULTRA put it 3rd to 10th: a real ship
# cannot take PRO's margin), and Silverstream is out: at PHANTOM pace the PILOT
# finished 6th or 7th of 8 at EASY on every seed tried, at RAPIER 4th to 6th.
# Firestar has its slot. The pace settings
# below are PRO's (--driver pro) and do nothing to the PILOT.
# The driver is shot at all race, so it has a pace margin to get back to the
# front with (WIPEOUT_PRO_PACE_MULT), and finds more the further it is from
# where its race wants it (WIPEOUT_PRO_CHASE): starting twelfth, it has two
# minutes to reach the front through traffic. Held second, neither shows.
# 18 Nov, PILOT_DIAL.md: no race carries a hand-picked dial any more. The
# PILOT's dial CHASES (WIPEOUT_PILOT_CHASE): up to this much more thrust and
# grip while it is short of where its race wants it, none once it is there.
PILOT_CHASE = 0.3
# At PHANTOM pace the rivals are quicker against the ship: no seed of five
# ended either PHANTOM race in front at 0.3 (2nd, 2-16 sections back).
PHANTOM_CHASE = 0.5
FINISH_ENV = {
	AHEAD:  {'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_PRO_PACE_MULT': 1.08, 'WIPEOUT_PRO_CHASE': 0.3, 'WIPEOUT_PILOT_CHASE': PILOT_CHASE},
	WIN:    {'WIPEOUT_HOLD_RANK': 2, 'WIPEOUT_HOLD_GAP': 3, 'WIPEOUT_HOLD_YIELD': 1, 'WIPEOUT_HOLD_FINAL': 45, 'WIPEOUT_HOLD_FINAL_GAP': -1, 'WIPEOUT_PRO_PACE_MULT': 1.08, 'WIPEOUT_PRO_CHASE': 0.3, 'WIPEOUT_PILOT_CHASE': PILOT_CHASE},
	SECOND: {'WIPEOUT_HOLD_RANK': 2, 'WIPEOUT_HOLD_GAP': 2, 'WIPEOUT_HOLD_YIELD': 1, 'WIPEOUT_PRO_PACE_MULT': 1.08, 'WIPEOUT_PRO_CHASE': 0.3, 'WIPEOUT_PILOT_CHASE': PILOT_CHASE},
}
# What counts, in sections at the line (a section is about 13 m).
CLOSE = 6
CLEAR = 12

DRIVER = 'pilot+'      # main() sets it from --driver
EASIER = 0             # and this from --easier: rivals this many tiers down
HOLD_RACE = 9.0        # seconds on the result after a race with no replay
HOLD_REPLAY = 6.0      # seconds on the result before its replay begins


def tune(name, env=None):
	return dict(env or {}, WIPEOUT_MUSIC=name)


# (name, circuit, light, class, look, ship game, team, weapons + HUD game,
#  rivals, replay?, finish, race seconds from the dry run, extra env)
# Each race's WIPEOUT_SEED is one the seed search (--dry --search) found to end
# as wanted; change anything the simulation reads and search again. Searched
# again 19 Nov for the PILOT's honest pitch (PILOT_PITCH.md), eight seeds a race;
# the race seconds are that search's.
SEGMENTS = [
	('Arridos IV',     ARRIDOS,      NOON,    RAPIER,  CINE, WO1, FEISAR,  WO1, MEDIUM, False, AHEAD,   146, dict(tune('CARDINAL DANCER'), **{'WIPEOUT_SEED': 213})),
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  CINE, XL,  PIRANHA, XL,  MEDIUM,   True,  WIN,     121, dict(tune('LANDMASS', {'WIPEOUT_WEAPON_BANK': 1, 'WIPEOUT_TRACK_MAP': 1}), **{'WIPEOUT_SEED': 228})),
	('Porto Kora',     PORTO,        EVENING, RAPIER,  RP,   WO3, ICARAS,  WO3, MEDIUM,   False, SECOND,  85, dict(tune('CAIRODROME', GREEN), **{'WIPEOUT_SEED': 241})),
	('Karbonis V',     KARBONIS,     MORNING, RAPIER,  CINE, XL,  FEISAR,  XL,  MEDIUM, True,  SECOND,  117, dict(tune('AFRO RIDE'), **{'WIPEOUT_SEED': 258})),
	('Firestar',       FIRESTAR,     NIGHT,   RAPIER,  RP,   WO1, AURICOM, WO1, MEDIUM,   False, WIN,     130, dict(tune('START SIX', AMBER), **{'WIPEOUT_SEED': 255})),
	('Valparaiso',     VALPARAISO,   NOON,    RAPIER,  CINE, XL,  AURICOM, XL,  MEDIUM,  True,  AHEAD,   124, dict(tune('DUST UP BEATS', {'WIPEOUT_WEAPON_BANK': 1}), **{'WIPEOUT_SEED': 268})),
	('Sampa Run',      SAMPA,        NIGHT,   PHANTOM, CINE, WO3, GOTEKI,  WO3, MEDIUM,   False, WIN,     94, dict(tune('WIPEOUT 3 TRACK 1', {}), **{'WIPEOUT_SEED': 288, 'WIPEOUT_PILOT_CHASE': PHANTOM_CHASE})),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  RP,   WO1, AG,      WO1, MEDIUM,  True,  SECOND,  170, dict(tune('LOOPS OF FURY', GREEN), **{'WIPEOUT_SEED': 282})),
	('Terramax',       TERRAMAX,     NIGHT,   PHANTOM, CINE, WO3, ASSEGAI, WO3, MEDIUM,  True,  WIN,     93, dict(tune('WIPEOUT 3 TRACK 13', {'WIPEOUT_WEAPON_BANK': 1, 'WIPEOUT_TRACK_MAP': 1}), **{'WIPEOUT_SEED': 305, 'WIPEOUT_PILOT_CHASE': PHANTOM_CHASE})),
]

COMMON = {
	# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, as the master reel.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1,
	# The rivals: FULL weapons, grudges, their own fights.
	'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_EXTRA_WEAPONS': 1, 'WIPEOUT_RIVALS': 1,
	# The driver: the PILOT autopilot (the player's own ship on its own
	# physics, airbrakes and all; 17 Nov), taking and firing the pads' weapons
	# (WIPEOUT_PRO_PLAYER). --driver pro is the PRO autopilot of 16 Nov.
	'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 2, 'WIPEOUT_PRO_PLAYER': 1,
	'WIPEOUT_HUD_AUTOPILOT': 0, 'WIPEOUT_WEAPON_BANK': 0, 'WIPEOUT_WEAPON_CAM': 1,
}


def estimate(seg):
	race = seg[11]
	if seg[9]:
		return LOAD_S + race + HOLD_REPLAY + (race + 8.0) * 1.1 + 2.5
	return LOAD_S + race + HOLD_RACE


def describe(i, seg):
	name, where, sun, cls, look, sgame, steam, rules, diff, replay, finish, race_s, extra = seg
	lk = 'CINEMATIC' if look is None else 'VECTOR RAINBOW+'
	return '%2d  %-14s %-7s %-7s %-15s %-20s %-6s %-14s %s' % (i + 1, name, CLASSES[cls], MOODS[sun], lk,
		'%s %s' % (GAMES[sgame], TEAM_NAMES[steam]), DIFFS[diff], 'race + replay' if replay else 'race', finish)


def env_of(i, seg, mute, dry):
	name, where, sun, cls, look, sgame, steam, rules, diff, replay, finish, race_s, extra = seg
	game, index = where
	env = dict(PHOTOREAL)
	env.update({
		'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': sun,
		'WIPEOUT_CIRCUIT': index if game == WO1 else 0,
		'WIPEOUT_XL_TRACK': index if game == XL else 0,
		'WIPEOUT_WO3_TRACK': index if game == WO3 else 0,
		'WIPEOUT_SHIP_GAME': sgame, 'WIPEOUT_SHIP_TEAM': steam, 'WIPEOUT_RULES_GAME': rules,
		'WIPEOUT_FIELD_MIX': 1,
		# Under 2097's rules the driver cannot be eliminated (a reel's race
		# has to reach the line); its rivals can.
		'WIPEOUT_XL_IMMORTAL': 1 if rules != WO1 else 0,
		'WIPEOUT_CLASS': cls, 'WIPEOUT_SEED': 211 + 10 * i, 'WIPEOUT_RACE_TYPE': 1,
		'WIPEOUT_AI_DIFFICULTY': max(0, diff - EASIER), 'WIPEOUT_MAYHEM': 0,
		'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1,
		'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_MUTE': 1 if (mute or dry) else 0,
		'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_TIMEOUT': 1200, 'WIPEOUT_NO_VSYNC': 1 if dry else 0,
		'SDL_MAC_BACKGROUND_APP': '1' if dry else '0',
		'WIPEOUT_KEYS': view_keys(race_s),
	})
	if look is not None:
		env['WIPEOUT_VECTOR'] = 1
		env['WIPEOUT_VECTOR_PALETTE'] = m.palette_of(look, cls)
	env.update(COMMON)
	env.update(FINISH_ENV[finish])
	if DRIVER == 'pro':
		env['WIPEOUT_AUTOPILOT_PRO'] = 1
	elif DRIVER == 'pilot+':
		env['WIPEOUT_AUTOPILOT_PRO'] = 3
	env.update(extra)
	if dry:
		# The race alone, small and fast: the result is the simulation's, and
		# the simulation does not depend on the window, the tier's cost or
		# the frame rate (the fixed step).
		env['WIPEOUT_QUIT_AT_FINISH'] = 1
		env['WIPEOUT_WINDOW'] = '320x180'
		env.pop('WIPEOUT_OUTPUT_RES', None)
		env.pop('WIPEOUT_FRAME_CAP', None)
		env.pop('WIPEOUT_MUSIC', None)
	elif replay:
		env['WIPEOUT_REPLAY_AFTER_FINISH'] = HOLD_REPLAY
		env['WIPEOUT_QUIT_AFTER_REPLAY'] = 2.5
	else:
		env['WIPEOUT_QUIT_AT_FINISH'] = int(HOLD_RACE)
	return env


def tag_of(i, seg):
	return '%02d-%s' % (i + 1, seg[0].lower().replace("'", '').replace(' ', '-'))


def result_of(out, tag):
	"""(place, field, sections behind the ship ahead, sections ahead of the ship
	behind, race seconds, weapons fired from pads), or None with no finish."""
	try:
		log = open(os.path.join(out, tag + '.log'), errors='replace').read()
	except OSError:
		return None
	f = re.search(r'FINISH at GO\+([0-9.]+)s, place (\d+) of (\d+), (-?\d+) sections behind the ship ahead, (-?\d+) ahead', log)
	if not f:
		return None
	return (int(f.group(2)), int(f.group(3)), int(f.group(4)), int(f.group(5)), float(f.group(1)),
		len(re.findall(r'^proplayer: .* fires', log, re.M)))


def verdict(finish, r):
	place, field, behind_ahead, ahead_behind, secs, fired = r
	if finish == AHEAD:
		return place == 1 and ahead_behind >= CLEAR
	if finish == WIN:
		return place == 1 and ahead_behind <= CLOSE
	return place == 2 and behind_ahead <= CLOSE


def search(plan, out, count, binary):
	"""Each race with `count` seeds from its own on, to find one that ends as
	wanted: a race's weapons are real, so its result is not certain until it
	has been run."""
	print('\nSEED SEARCH: %d races x %d seeds, four at a time.\n' % (len(plan), count), flush=True)

	def one(item):
		i, seg, seed = item
		tag = '%s-seed%d' % (tag_of(i, seg), seed)
		env = env_of(i, seg, True, True)
		env['WIPEOUT_SEED'] = seed
		try:
			run(out, tag, env, [], 0.05, quit_after=900, binary=binary, screen_word='laptop')
		except Exception as e:
			print('    %s: %s' % (tag, e), flush=True)
		return i, seg, seed, result_of(out, tag)

	jobs = [(i, seg, int(env_of(i, seg, True, True)['WIPEOUT_SEED']) + k) for i, seg in plan for k in range(count)]
	with ThreadPoolExecutor(4) as ex:
		rows = list(ex.map(one, jobs))
	for i, seg, seed, r in rows:
		if r is None:
			print('%2d   %-14s seed %-4d %-10s NO FINISH' % (i + 1, seg[0], seed, seg[10]))
			continue
		print('%2d   %-14s seed %-4d %-10s %d of %d, -%d / +%d  %6.1f s  %s' % (i + 1, seg[0], seed, seg[10], r[0], r[1], r[2], r[3], r[4],
			'ok' if verdict(seg[10], r) else ''))


def dry_run(plan, out, binary, attract=False):
	print('\nDRY RUN: %d races to the line, four at a time, small windows on the laptop.\n' % len(plan), flush=True)

	def one(item):
		i, seg = item
		tag = tag_of(i, seg)
		env = env_of(i, seg, True, True)
		if attract:
			# The game's attract mode plays these (race.c): the replay file
			# carries the driver's settings and decisions with the race.
			env['WIPEOUT_REPLAY_SAVE'] = 'attract-%02d.dat' % (i + 1)
		try:
			run(out, tag, env, [], 0.05, quit_after=900, binary=binary, screen_word='laptop')
		except Exception as e:
			print('    %s: %s' % (tag, e), flush=True)
		return i, seg, result_of(out, tag)

	with ThreadPoolExecutor(4) as ex:
		rows = list(ex.map(one, plan))
	ok = True
	total = 0.0
	print('\n     %-14s %-10s %-22s %7s %7s  %s' % ('race', 'wanted', 'got', 'race s', 'fired', ''))
	for i, seg, r in rows:
		if r is None:
			print('%2d   %-14s %-10s NO FINISH IN THE LOG' % (i + 1, seg[0], seg[10]))
			ok = False
			continue
		place, field, ba, ab, secs, fired = r
		got = '%d of %d, -%d / +%d' % (place, field, ba, ab)
		good = verdict(seg[10], r)
		ok = ok and good
		est = list(seg)
		est[11] = secs
		total += estimate(tuple(est))
		print('%2d   %-14s %-10s %-22s %7.1f %7d  %s' % (i + 1, seg[0], seg[10], got, secs, fired, 'ok' if good else 'MISSED'))
	print('\n%s. By these race times the reel is about %.0f minutes.' % ('Every race ended as wanted' if ok else 'NOT every race ended as wanted', total / 60.0))
	return ok


def main():
	ap = argparse.ArgumentParser(description='The PROOF reel: whole races and replays.')
	ap.add_argument('--list', action='store_true', help='print the running order and stop')
	ap.add_argument('--from', dest='start', type=int, default=1, help='start at this race')
	ap.add_argument('--only', type=int, default=None, help='this race alone')
	ap.add_argument('--mute', action='store_true', help='no sound')
	ap.add_argument('--dry', action='store_true', help='every race fast, small and muted on the laptop; results only')
	ap.add_argument('--attract', action='store_true', help='with --dry: save each race as attract-NN.dat, the title screen\'s demo replays')
	ap.add_argument('--search', type=int, default=0, help='with --dry: try this many seeds a race and list how each ends')
	ap.add_argument('--easier', type=int, default=0, help='the rivals this many difficulty tiers down (a search)')
	ap.add_argument('--driver', default='pilot+', choices=['pilot+', 'pilot', 'pro'], help='PILOT+ and PILOT fly the ship on its own physics (PILOT+ harder, against MEDIUM rivals); PRO rides the rivals\' model')
	ap.add_argument('--binary', default=BIN, help='the game binary (a copy, so a rebuild cannot disturb a dry run)')
	ap.add_argument('--out', default=None, help='the logs folder (default showcase-proof-<date>)')
	a = ap.parse_args()
	global DRIVER, EASIER
	DRIVER = a.driver
	EASIER = a.easier

	plan = [(i, s) for i, s in enumerate(SEGMENTS)
	        if (a.only is None and i + 1 >= a.start) or a.only == i + 1]
	total = sum(estimate(s) for i, s in plan)
	print('THE PROOF REEL, 1280x720 at 240 Hz - %d races, about %.0f minutes, on the %s.'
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
	out = a.out or os.path.join(REPO, time.strftime('showcase-proof-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	if a.dry and a.search:
		search(plan, out, a.search, a.binary)
		return
	if a.dry:
		sys.exit(0 if dry_run(plan, out, a.binary, a.attract) else 1)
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
			print('\nStopped at race %d. Resume with: python3 test/showcase_proof.py --from %d' % (i + 1, i + 1))
			return
		r = result_of(out, tag)
		print('    %.0f s%s' % (time.time() - t0, '' if r is None else ' - finished %d of %d' % (r[0], r[1])), flush=True)
	print('\nThe end - %.1f minutes.' % ((time.time() - t_all) / 60.0))


if __name__ == '__main__':
	main()
