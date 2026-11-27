#!/usr/bin/env python3
"""THE MIXED REEL: about half an hour, cinematic and vector shuffled together.

The author, 29 Oct: "prepare an even more mixed up showreel, with more vector
(standard and rainbow) about 30 minutes. races and replays".

The same machinery as test/showcase.py - CINEMATIC at RENDER SCALE
PERFORMANCE, fullscreen on the MSI, sound on, in real time - but shorter
segments and the looks alternating all the way through: every other segment
is under the VECTOR LOOK, in its STANDARD palette (by class: phosphor for
VENOM, amber for RAPIER) or RAINBOW. The vector segments race and replay as
the cinematic ones do, weapons included. Different lights, classes and seeds
from the first reel, so the two do not repeat each other.

	RACE      the field round you (PRO autopilot, held in fourth), the view
	          changing every fifteen seconds, YOU firing a weapon every ten
	REPLAY    a stretch of race, then the replay director's cut of it
	FINALE    Terramax raced to the line in RAINBOW, the fireworks after

	python3 test/showcase_mixed.py              the reel, on the MSI
	python3 test/showcase_mixed.py --list       the running order and its length
	python3 test/showcase_mixed.py --from 7     start at segment 7 (after a stop)
	python3 test/showcase_mixed.py --only 7     one segment
	python3 test/showcase_mixed.py --mute       no sound

Ctrl+C in the Terminal stops it. Needs build-xcode/Debug/wipeout and
./wipeout2097/. Logs go to showcase-mixed-<date>/. Standard library only.
"""
import sys, os, time, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run
from timedemo import BIN, TEAMS, PILOTS, PHOTOREAL
from showcase import (MORNING, NOON, EVENING, NIGHT, MOODS, VENOM, RAPIER,
	LOAD_S, FINALE_HOLD, FINALE_RACE_S, view_keys, fires)

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

LIVE_REPLAY = 38.0     # seconds of race before a replay of them
LIVE_RACE = 46.0

# The looks: None is the cinematic tier; STD the vector look in the class's
# own palette (WIPEOUT_VECTOR_PALETTE 0 phosphor, 1 amber - set outright, so a
# palette left in the save cannot stand in); RAINBOW palette 4.
CINE, STD, RAINBOW = None, 'standard', 'rainbow'

# (circuit name, WIPEOUT_CIRCUIT, WIPEOUT_XL_TRACK, sun, class, kind, look, extra)
# The vector look is always night (race.c), so its segments say NIGHT.
SEGMENTS = [
	('Arridos IV',     4, 0, EVENING, RAPIER, 'race',   CINE,    {'WIPEOUT_LAUNCH_AT': 6}),
	('Valparaiso',     0, 3, NIGHT,   VENOM,  'race',   RAINBOW, {}),
	('Terramax',       2, 0, NOON,    VENOM,  'replay', CINE,    {}),
	('Korodera',       3, 0, NIGHT,   RAPIER, 'replay', STD,     {}),
	('Sagarmatha',     0, 2, NIGHT,   VENOM,  'race',   CINE,    {}),
	('Firestar',       6, 0, NIGHT,   RAPIER, 'race',   RAINBOW, {}),
	("Gare d'Europa",  0, 5, NOON,    VENOM,  'replay', CINE,    {}),
	('Silverstream',   5, 0, NIGHT,   VENOM,  'race',   STD,     {}),
	('Phenitia Park',  0, 4, MORNING, RAPIER, 'replay', CINE,    {}),
	('Karbonis V',     1, 0, NIGHT,   VENOM,  'replay', RAINBOW, {}),
	('Spilskinanke',   0, 8, NIGHT,   RAPIER, 'race',   CINE,    {}),
	('Altima VII',     0, 0, NIGHT,   RAPIER, 'race',   STD,     {}),
	('Odessa Keys',    0, 6, EVENING, VENOM,  'replay', CINE,    {}),
	('Vostok Island',  0, 7, NIGHT,   RAPIER, 'race',   RAINBOW, {}),
	('Arridos IV',     4, 0, NIGHT,   VENOM,  'replay', CINE,    {}),
	("Talon's Reach",  0, 1, NIGHT,   VENOM,  'race',   STD,     {}),
	('Korodera',       3, 0, NOON,    RAPIER, 'race',   CINE,    {'WIPEOUT_STORM': 8}),
	('Gare d\'Europa', 0, 5, NIGHT,   RAPIER, 'race',   RAINBOW, {}),
	('Karbonis V',     1, 0, MORNING, RAPIER, 'race',   CINE,    {}),
	('Sagarmatha',     0, 2, NIGHT,   RAPIER, 'replay', STD,     {}),
	('Terramax',       2, 0, NIGHT,   VENOM,  'finale', RAINBOW, {}),
]


def palette_of(look, cls):
	if look == RAINBOW:
		return 4
	return 1 if cls == RAPIER else 0


def estimate(kind, live):
	if kind == 'replay':
		return LOAD_S + live + (live + 8.0) * 1.1 + 2.5
	if kind == 'finale':
		return LOAD_S + FINALE_RACE_S + FINALE_HOLD
	return LOAD_S + live


def live_of(kind, short):
	live = {'replay': LIVE_REPLAY, 'race': LIVE_RACE, 'finale': FINALE_RACE_S}[kind]
	return min(live, short) if short else live


def describe(i, seg):
	name, c, xl, sun, cls, kind, look, extra = seg
	if look is None:
		lk = 'CINEMATIC'
	elif look == RAINBOW:
		lk = 'VECTOR RAINBOW'
	else:
		lk = 'VECTOR %s' % ('AMBER' if cls == RAPIER else 'PHOSPHOR')
	what = {'replay': 'race, then its replay', 'race': 'race, firing weapons',
	        'finale': 'FINALE: three laps to the line, fireworks'}[kind]
	return '%2d  %-14s %-4s %-6s %-7s %-16s %s' % (i + 1, name, '2097' if xl else 'WO1',
		'RAPIER' if cls else 'VENOM', MOODS[sun], lk, what)


def main():
	ap = argparse.ArgumentParser(description='The mixed showcase reel.')
	ap.add_argument('--list', action='store_true', help='print the running order and stop')
	ap.add_argument('--from', dest='start', type=int, default=1, help='start at this segment')
	ap.add_argument('--only', type=int, default=None, help='this segment alone')
	ap.add_argument('--mute', action='store_true', help='no sound')
	ap.add_argument('--laptop', action='store_true', help="the laptop's screen, windowed (a dry run)")
	ap.add_argument('--short', type=float, default=None, help='cut every live stretch to this many seconds (a dry run)')
	ap.add_argument('--shots', default='', help='screenshots at these seconds from GO, comma separated (a dry run)')
	a = ap.parse_args()
	shots = [float(t) for t in a.shots.split(',') if t]

	plan = [(i, s) for i, s in enumerate(SEGMENTS)
	        if (a.only is None and i + 1 >= a.start) or a.only == i + 1]
	total = sum(estimate(s[5], live_of(s[5], a.short)) for i, s in plan)
	nvec = sum(1 for i, s in plan if s[6] is not None)
	print('THE MIXED REEL - %d segments (%d vector), about %.0f minutes, on the %s.'
	      % (len(plan), nvec, total / 60.0, 'laptop screen' if a.laptop else 'MSI, fullscreen'))
	for i, s in plan:
		print('    ' + describe(i, s))
	if a.list:
		return
	if not os.path.exists(BIN):
		sys.exit('\nNo build at %s - build it in Xcode first (Cmd+B).' % BIN)
	if not os.path.isdir(os.path.join(REPO, 'wipeout2097')):
		sys.exit('\nNo ./wipeout2097/ - the 2097 circuits need the disc data (test/extract2097.py).')
	out = os.path.join(REPO, time.strftime('showcase-mixed-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	print('\nLogs in %s. Ctrl+C here stops the reel.\n' % out, flush=True)

	t_all = time.time()
	for n, (i, seg) in enumerate(plan):
		name, c, xl, sun, cls, kind, look, extra = seg
		live = live_of(kind, a.short)
		tag = '%02d-%s-%s%s' % (i + 1, name.lower().replace("'", '').replace(' ', '-'), kind,
			'' if look is None else '-' + look)
		# A different pilot from the first reel's for the same segment number.
		pilot = (i * 3 + 1) % 8
		print('[%d/%d] %s   %s (%s)' % (n + 1, len(plan), describe(i, seg).strip(), TEAMS[pilot // 2], PILOTS[pilot]), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_RENDER_SCALE': 2, 'WIPEOUT_SUN': sun,
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_XL_TRACK': xl, 'WIPEOUT_XL_IMMORTAL': 1 if xl else 0,
			'WIPEOUT_CLASS': cls, 'WIPEOUT_PILOT': pilot, 'WIPEOUT_SEED': 41 + i,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1,
			# PILOT+ flies every reel (the author, 18 Nov), its dial chasing where the
			# race wants it (PILOT_DIAL.md); a dry run is a tiny window.
			'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_PILOT_CHASE': 0.3,
			**({'WIPEOUT_WINDOW': '320x180'} if a.laptop and a.short else {}),
			'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1,
			'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1, 'WIPEOUT_DYNAMIC_RES': 0,
			'WIPEOUT_DRAW_STATS': 0, 'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_TIMEOUT': 900,
			'WIPEOUT_NO_VSYNC': 0,
			'SDL_MAC_BACKGROUND_APP': '0' if not a.laptop else '1',
		})
		if look is not None:
			env['WIPEOUT_VECTOR'] = 1
			env['WIPEOUT_VECTOR_PALETTE'] = palette_of(look, cls)
		quit_after = live
		if kind == 'replay':
			env['WIPEOUT_REPLAY_AT'] = '%.1f' % live
			env['WIPEOUT_QUIT_AFTER_REPLAY'] = 2.5
			env['WIPEOUT_KEYS'] = view_keys(live)
			quit_after = 600
		elif kind == 'race':
			env['WIPEOUT_KEYS'] = view_keys(live)
			env['WIPEOUT_FIRE_AT'] = fires(xl, live, first=6.0, every=8.0)
		elif kind == 'finale':
			env['WIPEOUT_HOLD_RANK'] = 2
			env['WIPEOUT_QUIT_AT_FINISH'] = int(FINALE_HOLD)
			env['WIPEOUT_KEYS'] = view_keys(FINALE_RACE_S)
			env['WIPEOUT_FIRE_AT'] = fires(xl, FINALE_RACE_S, first=20.0, every=25.0)
			quit_after = 600 if not a.short else live
		env.update(extra)
		t0 = time.time()
		try:
			run(out, tag, env, shots, 0.0, quit_after=quit_after, binary=BIN,
			    screen_word='laptop' if a.laptop else 'msi')
		except KeyboardInterrupt:
			subprocess.run(['pkill', '-x', 'wipeout'])
			print('\nStopped at segment %d. Resume with: python3 test/showcase_mixed.py --from %d' % (i + 1, i + 1))
			return
		print('    %.0f s' % (time.time() - t0), flush=True)
	print('\nThe end - %.1f minutes.' % ((time.time() - t_all) / 60.0))


if __name__ == '__main__':
	main()
