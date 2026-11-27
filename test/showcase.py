#!/usr/bin/env python3
"""THE SHOWCASE REEL: about forty minutes of the game at its best, to sit back
and watch on the MSI.

The author, 27 Oct: "prepare a showcase reel I can run from terminal, showing off all
the tracks, vector and cinematic, replay cams, and actual races. about 40
minutes, performance setting to run on the MSI".

Every one of the fifteen circuits - the seven WipEout tracks and the eight
2097 ones, taken in turn - under CINEMATIC at RENDER SCALE PERFORMANCE,
fullscreen on the MSI with HDR and the sound on, IN REAL TIME (vsync on, the
clock the wall's, not the timedemos' fast-forward). Three kinds of segment:

	RACE + REPLAY  fifty seconds of race in the field (PRO autopilot, held in
	               fourth, so the rivals fight round you and fire at you), then
	               the replay director's cut of those fifty seconds - drone,
	               kerb, long lens, reverse chase, slow motion, picture in
	               picture - then on to the next circuit
	RACE           seventy seconds of race, chase / low chase / cockpit every
	               fifteen seconds, and YOU fire a weapon every ten seconds:
	               rockets, missiles, the quake (2097's raises the road), the
	               e-bolt, plasma, the thunder bomb, the shield
	VECTOR         the VECTOR LOOK on five circuits at night, one palette each:
	               phosphor, amber, ice, magenta and rainbow

and a FINALE: Terramax at night raced to the line, three laps, with the
fireworks over the finish.

Each circuit in its own light (Karbonis' morning mist, Korodera's storm at
night, Silverstream's blizzard, Firestar's blue Martian dusk, Gare d'Europa's
monorail, Vostok Island's live screens...). The loading screen names each
circuit; the terminal prints the running order as it goes.

	python3 test/showcase.py              the reel, on the MSI
	python3 test/showcase.py --list       the running order and its length
	python3 test/showcase.py --from 7     start at segment 7 (after a stop)
	python3 test/showcase.py --only 7     one segment
	python3 test/showcase.py --mute       no sound

To stop it: press Ctrl+C in the Terminal (the game window closes with it).
The segment's game window can also be closed with Cmd+Q, and the reel moves on
to the next one.

Needs build-xcode/Debug/wipeout and ./wipeout2097/. Logs go to
showcase-<date>/. Standard library only.
"""
import sys, os, time, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run
from timedemo import BIN, TEAMS, PILOTS, PHOTOREAL, VIEW_EVERY

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# WIPEOUT_SUN: 0 morning, 1 noon, 2 evening, 3 night.
MORNING, NOON, EVENING, NIGHT = 0, 1, 2, 3
MOODS = {MORNING: 'morning', NOON: 'noon', EVENING: 'evening', NIGHT: 'night'}
VENOM, RAPIER = 0, 1
PALETTES = ['PHOSPHOR', 'AMBER', 'ICE', 'MAGENTA', 'RAINBOW']

# The player's weapons in a RACE segment, one every ten seconds from GO+10
# (weapon.h's types). WipEout: rocket, missile, quake, e-bolt, super rocket,
# shield. 2097: its missile (the blue star), plasma, the road-raising quake,
# the thunder bomb, rockets, shield.
FIRES_WO1 = [3, 2, 11, 5, 10, 8]
FIRES_XL = [2, 12, 11, 13, 3, 8]

LIVE_REPLAY = 50.0     # seconds of race before a replay of them
LIVE_RACE = 70.0
LIVE_VECTOR = 65.0
LOAD_S = 20.0          # boot, the load, the bake and the countdown, roughly
FINALE_HOLD = 15.0     # the finish line and the fireworks

# (circuit name, WIPEOUT_CIRCUIT, WIPEOUT_XL_TRACK, sun, class, kind, extra env)
# A 2097 circuit races in a WipEout slot (race.c's race_xl_slot); its
# WIPEOUT_CIRCUIT is ignored.
SEGMENTS = [
	('Arridos IV',     4, 0, NOON,    VENOM,  'replay', {'WIPEOUT_LAUNCH_AT': 6}),
	("Talon's Reach",  0, 1, NIGHT,   VENOM,  'race',   {}),
	('Karbonis V',     1, 0, MORNING, VENOM,  'replay', {}),
	('Sagarmatha',     0, 2, NOON,    RAPIER, 'race',   {}),
	('Altima VII',     0, 0, NIGHT,   VENOM,  'replay', {}),
	('Valparaiso',     0, 3, NOON,    VENOM,  'replay', {}),
	('Korodera',       3, 0, NIGHT,   VENOM,  'replay', {'WIPEOUT_STORM': 10}),
	('Phenitia Park',  0, 4, EVENING, RAPIER, 'race',   {}),
	('Silverstream',   5, 0, NOON,    RAPIER, 'replay', {}),
	('Vostok Island',  0, 7, NIGHT,   VENOM,  'replay', {}),
	('Firestar',       6, 0, EVENING, RAPIER, 'replay', {}),
	("Gare d'Europa",  0, 5, NIGHT,   VENOM,  'race',   {}),
	('Odessa Keys',    0, 6, NIGHT,   RAPIER, 'replay', {}),
	('Spilskinanke',   0, 8, EVENING, VENOM,  'race',   {}),
	('Karbonis V',     1, 0, NIGHT,   VENOM,  'vector', {'WIPEOUT_VECTOR_PALETTE': 0}),
	("Gare d'Europa",  0, 5, NIGHT,   RAPIER, 'vector', {'WIPEOUT_VECTOR_PALETTE': 1}),
	('Silverstream',   5, 0, NIGHT,   VENOM,  'vector', {'WIPEOUT_VECTOR_PALETTE': 2}),
	('Phenitia Park',  0, 4, NIGHT,   RAPIER, 'vector', {'WIPEOUT_VECTOR_PALETTE': 3}),
	('Altima VII',     0, 0, NIGHT,   VENOM,  'vector', {'WIPEOUT_VECTOR_PALETTE': 4}),
	('Terramax',       2, 0, NIGHT,   VENOM,  'finale', {}),
]
# A three-lap VENOM race on Terramax from GO (timedemo.py's RACE_S).
FINALE_RACE_S = 133.0


def estimate(kind, live):
	if kind == 'replay':
		# The replay is the race from the grid again, countdown and all, a
		# little longer than it was for the slow motion.
		return LOAD_S + live + (live + 8.0) * 1.1 + 2.5
	if kind == 'finale':
		return LOAD_S + FINALE_RACE_S + FINALE_HOLD
	return LOAD_S + live


def live_of(kind, short):
	live = {'replay': LIVE_REPLAY, 'race': LIVE_RACE, 'vector': LIVE_VECTOR, 'finale': FINALE_RACE_S}[kind]
	return min(live, short) if short else live


def describe(i, seg):
	name, c, xl, sun, cls, kind, extra = seg
	what = {
		'replay': 'race, then its replay',
		'race': 'race, firing weapons',
		'vector': 'VECTOR LOOK, %s' % PALETTES[extra.get('WIPEOUT_VECTOR_PALETTE', 0)],
		'finale': 'FINALE: three laps to the line, fireworks',
	}[kind]
	return '%2d  %-14s %-4s %-6s %-7s %s' % (i + 1, name, '2097' if xl else 'WO1',
		'RAPIER' if cls else 'VENOM', MOODS[sun], what)


def view_keys(until):
	"""Chase at GO+0.5, then the view key every 15 s - low chase, cockpit,
	chase - while the race is live (a key during a replay is not the
	player's)."""
	t, keys = 0.5, []
	while t < until - 2.0 and len(keys) < 32:
		keys.append('go+%.1f:view' % t)
		t += VIEW_EVERY
	return ','.join(keys)


def fires(xl, until, first=10.0, every=10.0):
	types = FIRES_XL if xl else FIRES_WO1
	t, out, k = first, [], 0
	while t < until - 3.0:
		out.append('%.1f:%d' % (t, types[k % len(types)]))
		t += every
		k += 1
	return ','.join(out)


def main():
	ap = argparse.ArgumentParser(description='The showcase reel.')
	ap.add_argument('--list', action='store_true', help='print the running order and stop')
	ap.add_argument('--from', dest='start', type=int, default=1, help='start at this segment')
	ap.add_argument('--only', type=int, default=None, help='this segment alone')
	ap.add_argument('--mute', action='store_true', help='no sound')
	ap.add_argument('--laptop', action='store_true', help="the laptop's screen, windowed (a dry run)")
	ap.add_argument('--short', type=float, default=None, help='cut every live stretch to this many seconds (a dry run)')
	a = ap.parse_args()

	plan = [(i, s) for i, s in enumerate(SEGMENTS)
	        if (a.only is None and i + 1 >= a.start) or a.only == i + 1]
	total = sum(estimate(s[5], live_of(s[5], a.short)) for i, s in plan)
	print('THE SHOWCASE REEL - %d segments, about %.0f minutes, CINEMATIC at PERFORMANCE, on the %s.'
	      % (len(plan), total / 60.0, 'laptop screen' if a.laptop else 'MSI, fullscreen'))
	for i, s in plan:
		print('    ' + describe(i, s))
	if a.list:
		return
	if not os.path.exists(BIN):
		sys.exit('\nNo build at %s - build it in Xcode first (Cmd+B).' % BIN)
	if not os.path.isdir(os.path.join(REPO, 'wipeout2097')):
		sys.exit('\nNo ./wipeout2097/ - the 2097 circuits need the disc data (test/extract2097.py).')
	out = os.path.join(REPO, time.strftime('showcase-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	print('\nLogs in %s. Ctrl+C here stops the reel.\n' % out, flush=True)

	t_all = time.time()
	for n, (i, seg) in enumerate(plan):
		name, c, xl, sun, cls, kind, extra = seg
		live = live_of(kind, a.short)
		tag = '%02d-%s-%s' % (i + 1, name.lower().replace("'", '').replace(' ', '-'), kind)
		pilot = (i % 4) * 2 + (i // 4) % 2
		print('[%d/%d] %s   %s (%s)' % (n + 1, len(plan), describe(i, seg).strip(), TEAMS[pilot // 2], PILOTS[pilot]), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_RENDER_SCALE': 2, 'WIPEOUT_SUN': sun,
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_XL_TRACK': xl, 'WIPEOUT_XL_IMMORTAL': 1 if xl else 0,
			'WIPEOUT_CLASS': cls, 'WIPEOUT_PILOT': pilot, 'WIPEOUT_SEED': 11 + i,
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
			# Real time: the wall's clock (no fixed tick, below) and vsync on.
			'WIPEOUT_NO_VSYNC': 0,
			# In front, so the reel is what is on the screen.
			'SDL_MAC_BACKGROUND_APP': '0' if not a.laptop else '1',
		})
		quit_after = live
		if kind == 'replay':
			env['WIPEOUT_REPLAY_AT'] = '%.1f' % live
			env['WIPEOUT_QUIT_AFTER_REPLAY'] = 2.5
			env['WIPEOUT_KEYS'] = view_keys(live)
			quit_after = 600
		elif kind == 'race':
			env['WIPEOUT_KEYS'] = view_keys(live)
			env['WIPEOUT_FIRE_AT'] = fires(xl, live)
		elif kind == 'vector':
			env['WIPEOUT_VECTOR'] = 1
			env['WIPEOUT_KEYS'] = view_keys(live)
		elif kind == 'finale':
			env['WIPEOUT_HOLD_RANK'] = 2
			env['WIPEOUT_QUIT_AT_FINISH'] = int(FINALE_HOLD)
			env['WIPEOUT_KEYS'] = view_keys(FINALE_RACE_S)
			env['WIPEOUT_FIRE_AT'] = fires(xl, FINALE_RACE_S, first=20.0, every=25.0)
			quit_after = 600 if not a.short else live
		env.update(extra)
		t0 = time.time()
		try:
			run(out, tag, env, [], 0.0, quit_after=quit_after, binary=BIN,
			    screen_word='laptop' if a.laptop else 'msi')
		except KeyboardInterrupt:
			subprocess.run(['pkill', '-x', 'wipeout'])
			print('\nStopped at segment %d. Resume with: python3 test/showcase.py --from %d' % (i + 1, i + 1))
			return
		print('    %.0f s' % (time.time() - t0), flush=True)
	print('\nThe end - %.1f minutes.' % ((time.time() - t_all) / 60.0))


if __name__ == '__main__':
	main()
