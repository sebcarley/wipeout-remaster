#!/usr/bin/env python3
"""THE MIXUP REEL: about half an hour of the three games shuffled together.

The author, 6 Nov: "a mixup showreel, about 30 minutes, zone races, heavy weapon
usage in races and replays, vector, and cinematic, night, and day, and zenlike
timetrials ... implement phantom speed class, and include that in the
showreel."

Every segment is a mix: a circuit from one game, a ship from another, the
weapons and HUD of a third as often as not, the rivals' hulls from all three.
PHANTOM - the fastest class - is in seven of them. The same machinery as
the other reels: CINEMATIC, fullscreen on the MSI, sound on, in real time,
PRO autopilot - and since 7 Nov at RENDER SCALE BALANCED, uncapped, with the
FPS on screen (the author: "balanced, uncapped fps (showing the FPS) at 1080p 240 Hz").

	WEAPONS   an ordinary race, the field on FULL AI weapons, and YOU firing
	          the weapon set's showpieces every ten seconds, the view changing
	MAYHEM    the same with every ship firing every second or two - two of
	          them only (the author, 7 Nov: "make most less violent")
	REPLAY    a WEAPONS race, then the replay director's cut of it - the
	          forced fires replay (race.c's race_replay_inject)
	ZONE      a zone run: the pace rising every ten seconds; an hour of the
	          clock a zone under CINEMATIC, a palette a zone under VECTOR
	ZEN       a time trial alone on the road, no weapons, no HUD: the replay
	          director films it live under a letterbox (WIPEOUT_ZEN)
	FINALE    PHANTOM, three laps to the line under fire, the fireworks after

	python3 test/showcase_mixup.py              the reel, on the MSI
	python3 test/showcase_mixup.py --list       the running order and its length
	python3 test/showcase_mixup.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_mixup.py --only 9     one segment
	python3 test/showcase_mixup.py --mute       no sound

Ctrl+C in the Terminal stops it. Needs build-xcode/Debug/wipeout,
./wipeout2097/ and ./wipeout3/. Logs go to showcase-mixup-<date>/. Standard
library only.
"""
import sys, os, time, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run
from timedemo import BIN, PHOTOREAL
from showcase import MORNING, NOON, EVENING, NIGHT, MOODS, LOAD_S, FINALE_HOLD, view_keys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Hooks for a reel built on this one (test/showcase_fixes.py).
TITLE = 'THE MIXUP REEL'
OUT_PREFIX = 'showcase-mixup-'
EXTRA_ENV = {}
# Races run to this many completed laps rather than for LIVE_* seconds (the
# LIVE_ figures then only space the camera changes and the estimate).
LAPS = 0

LIVE_WEAPONS = 58.0
LIVE_REPLAY = 40.0     # seconds of race before a replay of them
LIVE_ZONE = 66.0
LIVE_ZEN = 64.0
LIVE_EXHIBIT = 38.0  # parked on the grid, a weapon set off beside the ship
# The finale: three laps of Terramax in PHANTOM, held in second. The game
# quits FINALE_HOLD after the finish whatever this says; it only times the
# camera changes and the estimate. 138.1 s to the line under MAYHEM (6 Nov);
# the finale is a FULL AI weapons race now, and this is the dry run's figure.
FINALE_RACE_S = 138.0

VENOM, RAPIER, PHANTOM, VENOM_PLUS = 0, 1, 2, 3    # the game's class numbers (VENOM+ appended, 27 Nov)
CLASSES = ['VENOM', 'RAPIER', 'PHANTOM', 'VENOM+']
# Looks: None the cinematic tier; the vector look in the class's own palette
# (phosphor VENOM, amber RAPIER, ice PHANTOM), or RAINBOW.
CINE, STD, RAINBOW, RAINBOW_PLUS = None, 'standard', 'rainbow', 'rainbowplus'
RAINBOW_PLUS_PLUS = 'rainbowplusplus'   # RAINBOW++ (RAINBOW_PLUS_PLUS.md)

# The games (WIPEOUT_SHIP_GAME, WIPEOUT_RULES_GAME).
WO1, XL, WO3 = 0, 1, 2
GAMES = ['WIPEOUT', '2097', 'WIPEOUT 3']
# Ship teams (game.h): the grid's four, then THE OTHER TEAMS. WipEout has the
# first four, 2097 those and Piranha, WipEout 3 all eight.
AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS = range(8)
TEAM_NAMES = ['AG Systems', 'Auricom', 'Qirex', 'FEISAR', 'Assegai', 'Goteki 45', 'Piranha', 'Icaras']

# Circuits: (game, index) - WIPEOUT_CIRCUIT, WIPEOUT_XL_TRACK or WIPEOUT_WO3_TRACK.
ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR = [(WO1, n) for n in range(7)]
TALON, SAGARMATHA, VALPARAISO, PHENITIA, GARE, ODESSA, VOSTOK, SPILSKINANKE = [(XL, n) for n in range(1, 9)]
PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR = [(WO3, n) for n in range(1, 9)]

# YOUR weapons in a WEAPONS segment, one every seven seconds from GO+6, on top
# of what the field fires (weapon.h's types). Under 2097's rules (the
# 2097 and WipEout 3 weapon sets): its missile, plasma, the road-raising
# quake, the thunder bomb, rockets, shield, mines.
GALLERY_XL = [2, 12, 11, 13, 3, 8, 1]
# WipEout's: rockets, missile, e-bolt, quake, super rocket, mines, shield.
GALLERY_WO1 = [3, 2, 5, 11, 10, 1, 8]

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env). The vector look is always night (race.c), so its
# segments say NIGHT. A WipEout circuit under another game's rules has no pit
# lane: half the energy bar comes back at the line.
SEGMENTS = [
	('Karbonis V',     KARBONIS,     NIGHT,   VENOM,   'replay',  CINE,    WO1, AG,      WO1, {}),
	('Phenitia Park',  PHENITIA,     EVENING, PHANTOM, 'zen',     CINE,    WO3, PIRANHA, WO3, {}),
	('Sampa Run',      SAMPA,        NIGHT,   VENOM,   'zone',    STD,     WO1, QIREX,   WO1, {}),
	('Korodera',       KORODERA,     NIGHT,   RAPIER,  'mayhem',  CINE,    XL,  PIRANHA, XL,  {'WIPEOUT_STORM': 8}),
	('Stanza Inter',   STANZA,       NOON,    VENOM,   'weapons', CINE,    WO3, ASSEGAI, XL,  {}),
	('Valparaiso',     VALPARAISO,   EVENING, PHANTOM, 'replay',  CINE,    WO3, ICARAS,  WO3, {}),
	('Silverstream',   SILVERSTREAM, NIGHT,   RAPIER,  'zen',     RAINBOW, WO1, AURICOM, WO1, {}),
	('Spilskinanke',   SPILSKINANKE, EVENING, VENOM,   'weapons', CINE,    XL,  FEISAR,  XL,  {}),
	('Altima VII',     ALTIMA,       NOON,    PHANTOM, 'zone',    CINE,    XL,  AG,      XL,  {}),
	('Hi-Fumii',       HIFUMII,      NIGHT,   RAPIER,  'replay',  CINE,    WO3, GOTEKI,  WO3, {}),
	('Arridos IV',     ARRIDOS,      MORNING, VENOM,   'weapons', CINE,    WO1, FEISAR,  WO3, {}),
	("Gare d'Europa",  GARE,         NIGHT,   PHANTOM, 'mayhem',  RAINBOW, WO3, PIRANHA, XL,  {}),
	('Firestar',       FIRESTAR,     NOON,    RAPIER,  'zen',     CINE,    XL,  QIREX,   XL,  {}),
	('P-Mar Project',  PMAR,         EVENING, PHANTOM, 'zone',    CINE,    WO3, ICARAS,  WO3, {}),
	('Odessa Keys',    ODESSA,       NIGHT,   VENOM,   'replay',  CINE,    WO1, QIREX,   XL,  {}),
	('Sagarmatha',     SAGARMATHA,   MORNING, RAPIER,  'weapons', CINE,    WO3, ASSEGAI, WO1, {}),
	('Porto Kora',     PORTO,        NOON,    VENOM,   'zen',     CINE,    WO3, GOTEKI,  WO3, {}),
	("Talon's Reach",  TALON,        NIGHT,   PHANTOM, 'replay',  STD,     XL,  FEISAR,  XL,  {}),
	('Manor Top',      MANOR,        NIGHT,   RAPIER,  'zone',    STD,     XL,  PIRANHA, WO3, {}),
	('Terramax',       TERRAMAX,     NIGHT,   PHANTOM, 'finale',  CINE,    WO3, PIRANHA, WO3, {}),
]

KINDS = {
	'weapons': 'WEAPONS: a race, the field armed',
	'mayhem':  'MAYHEM: every ship firing',
	'replay':  'a race, then the replay',
	'zone':    'ZONE run',
	'zen':     'ZEN time trial, the director filming',
	'finale':  'FINALE: three laps to the line, fireworks',
	'exhibit': 'EXHIBIT: parked, the weapons set off round the ship',
}


def palette_of(look, cls):
	if look == RAINBOW_PLUS_PLUS:
		return 4 | 64 | 128    # RAINBOW++
	if look == RAINBOW_PLUS:
		return 4 | 64    # RAINBOW+: the rainbow to the music's beat
	return 4 if look == RAINBOW else cls     # 0 phosphor, 1 amber, 2 ice, 3 magenta


def live_of(kind, short):
	live = {'weapons': LIVE_WEAPONS, 'mayhem': LIVE_WEAPONS, 'replay': LIVE_REPLAY, 'zone': LIVE_ZONE,
	        'zen': LIVE_ZEN, 'finale': FINALE_RACE_S, 'exhibit': LIVE_EXHIBIT}[kind]
	return min(live, short) if short else live


def seg_live(seg, short):
	"""A segment's live stretch: its kind's, or its own (`_live` in its extra env -
	a key that starts with an underscore is the reel's, never the game's)."""
	live = seg[9].get('_live') or live_of(seg[4], None)
	return min(live, short) if short else live


def estimate(kind, live):
	if kind == 'replay':
		# The replay is the race from the grid again, countdown and all, a
		# little longer than it was for the slow motion.
		return LOAD_S + live + (live + 8.0) * 1.1 + 2.5
	if kind == 'finale':
		return LOAD_S + live + FINALE_HOLD
	return LOAD_S + live


def describe(i, seg):
	name, where, sun, cls, kind, look, sgame, steam, rules, extra = seg
	if look is None:
		lk = 'CINEMATIC'
	elif kind == 'zone':
		lk = 'VECTOR BY ZONE' + (' ++' if look == RAINBOW_PLUS_PLUS else '')
	elif look == RAINBOW_PLUS_PLUS:
		lk = 'VECTOR RAINBOW++'
	elif look == RAINBOW:
		lk = 'VECTOR RAINBOW'
	elif look == RAINBOW_PLUS:
		lk = 'VECTOR RAINBOW+'
	else:
		lk = 'VECTOR ' + ['PHOSPHOR', 'AMBER', 'ICE', 'MAGENTA'][cls]
	return '%2d  %-14s %-7s %-7s %-14s %-22s %s' % (i + 1, name, CLASSES[cls], MOODS[sun], lk,
		'%s %s' % (GAMES[sgame], TEAM_NAMES[steam]), KINDS[kind])


def gallery(types, until, first=6.0, every=7.0):
	t, out, k = first, [], 0
	while t < until - 3.0:
		out.append('%.1f:%d' % (t, types[k % len(types)]))
		t += every
		k += 1
	return ','.join(out)


def main():
	ap = argparse.ArgumentParser(description='The MIXUP showcase reel.')
	ap.add_argument('--list', action='store_true', help='print the running order and stop')
	ap.add_argument('--from', dest='start', type=int, default=1, help='start at this segment')
	ap.add_argument('--only', type=int, default=None, help='this segment alone')
	ap.add_argument('--mute', action='store_true', help='no sound')
	ap.add_argument('--laptop', action='store_true', help="the laptop's screen, windowed (a dry run)")
	ap.add_argument('--short', type=float, default=None, help='cut every live stretch to this many seconds (a dry run)')
	ap.add_argument('--shots', default='', help='screenshots at these seconds from GO, comma separated (a dry run)')
	ap.add_argument('--tick', type=float, default=0.0, help='a pinned tick: faster than real time (a dry run)')
	ap.add_argument('--window', default='320x180', help="a dry run's window (default 320x180)")
	ap.add_argument('--out', default=None, help='the logs folder (default showcase-mixup-<date>)')
	a = ap.parse_args()
	shots = [float(t) for t in a.shots.split(',') if t]

	plan = [(i, s) for i, s in enumerate(SEGMENTS)
	        if (a.only is None and i + 1 >= a.start) or a.only == i + 1]
	total = sum(estimate(s[4], seg_live(s, a.short)) for i, s in plan)
	print('%s - %d segments, about %.0f minutes, on the %s.'
	      % (TITLE, len(plan), total / 60.0, 'laptop screen' if a.laptop else 'MSI, fullscreen'))
	for i, s in plan:
		print('    ' + describe(i, s))
	if a.list:
		return
	if not os.path.exists(BIN):
		sys.exit('\nNo build at %s - build it in Xcode first (Cmd+B).' % BIN)
	for folder, what in (('wipeout3', 'test/extract3.py'), ('wipeout2097', 'test/extract2097.py')):
		if not os.path.isdir(os.path.join(REPO, folder)):
			sys.exit('\nNo ./%s/ - its circuits and ships need the disc data (%s).' % (folder, what))
	out = a.out or os.path.join(REPO, time.strftime(OUT_PREFIX + '%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	print('\nLogs in %s. Ctrl+C here stops the reel.\n' % out, flush=True)

	t_all = time.time()
	for n, (i, seg) in enumerate(plan):
		name, where, sun, cls, kind, look, sgame, steam, rules, extra = seg
		game, index = where
		live = seg_live(seg, a.short)
		tag = '%02d-%s-%s%s' % (i + 1, name.lower().replace("'", '').replace(' ', '-'), kind,
			'' if look is None else '-' + look)
		print('[%d/%d] %s' % (n + 1, len(plan), describe(i, seg).strip()), flush=True)
		energy = rules != WO1 or kind == 'zone'     # 2097's rules, or a zone run
		env = dict(PHOTOREAL)
		env.update({
			# BALANCED, uncapped (vsync at the MSI's 240 Hz), the FPS shown
			# (the author, 7 Nov).
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_RENDER_SCALE': 0, 'WIPEOUT_FRAME_CAP': 0, 'WIPEOUT_SUN': sun,
			'WIPEOUT_CIRCUIT': index if game == WO1 else 0,
			'WIPEOUT_XL_TRACK': index if game == XL else 0,
			'WIPEOUT_WO3_TRACK': index if game == WO3 else 0,
			'WIPEOUT_SHIP_GAME': sgame, 'WIPEOUT_SHIP_TEAM': steam, 'WIPEOUT_RULES_GAME': rules,
			'WIPEOUT_FIELD_MIX': 1,
			# Nobody is eliminated: a MAYHEM race under 2097's rules would
			# empty the track in half a minute.
			'WIPEOUT_XL_IMMORTAL': 2 if energy else 0,
			'WIPEOUT_CLASS': cls, 'WIPEOUT_SEED': 83 + i,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1,
			# PILOT+ flies every reel (the author, 18 Nov), its dial chasing where the
			# race wants it (PILOT_DIAL.md); a dry run is a tiny window.
			'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_PILOT_CHASE': 0.3,
			**({'WIPEOUT_WINDOW': a.window} if a.laptop and (a.short or a.tick) else {}),
			'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1,
			'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1, 'WIPEOUT_DYNAMIC_RES': 0,
			'WIPEOUT_HUD_AUTOPILOT': 0,
			'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_TIMEOUT': 900,
			'WIPEOUT_NO_VSYNC': 0,
			'SDL_MAC_BACKGROUND_APP': '0' if not a.laptop else '1',
		})
		if look is not None:
			env['WIPEOUT_VECTOR'] = 1
			if kind != 'zone':    # a zone run's palette steps by itself
				env['WIPEOUT_VECTOR_PALETTE'] = palette_of(look, cls)
			elif look == RAINBOW_PLUS_PLUS:
				env['WIPEOUT_VECTOR_PLUS'] = 1    # every zone's palette keeps RAINBOW++
		types = GALLERY_WO1 if rules == WO1 else GALLERY_XL
		quit_after = live
		if kind == 'mayhem':
			env['WIPEOUT_MAYHEM'] = 1
			env['WIPEOUT_KEYS'] = view_keys(live)
			env['WIPEOUT_FIRE_AT'] = gallery(types, live)
		elif kind == 'weapons':
			# An ordinary race (the author, 7 Nov: "make most less violent"): the
			# field on FULL AI weapons, YOU firing a showpiece every ten seconds.
			env['WIPEOUT_AI_WEAPONS'] = 1
			env['WIPEOUT_KEYS'] = view_keys(live)
			env['WIPEOUT_FIRE_AT'] = gallery(types, live, every=10.0)
		elif kind == 'replay':
			env['WIPEOUT_AI_WEAPONS'] = 1
			env['WIPEOUT_FIRE_AT'] = gallery(types, live, every=10.0)
			env['WIPEOUT_REPLAY_AT'] = '%.1f' % live
			env['WIPEOUT_QUIT_AFTER_REPLAY'] = 2.5
			env['WIPEOUT_KEYS'] = view_keys(live)
			quit_after = 600
		elif kind == 'zone':
			env['WIPEOUT_RACE_TYPE'] = 3
			env['WIPEOUT_KEYS'] = 'go+0.5:view'
		elif kind == 'zen':
			# Alone: a time trial, nothing fired, the director from GO+4.
			env['WIPEOUT_RACE_TYPE'] = 2
			env['WIPEOUT_EXTRA_WEAPONS'] = 0
			# The chase view for the seconds before the director takes over.
			env['WIPEOUT_KEYS'] = 'go+0.5:view'
			env['WIPEOUT_ZEN'] = 4
		elif kind == 'exhibit':
			# Parked on the grid in the chase view, the field gone: what the
			# segment sets off (its own FIRE_AT, INCOMING_AT, MINE_AT) is all
			# there is to look at.
			env.update({'WIPEOUT_AUTO_DRIVE': 0, 'WIPEOUT_NO_THRUST': 1, 'WIPEOUT_AUTOPILOT_PRO': 0,
				'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_KEYS': 'go+0.5:view'})
		elif kind == 'finale':
			env['WIPEOUT_AI_WEAPONS'] = 1
			env['WIPEOUT_HOLD_RANK'] = 2
			env['WIPEOUT_QUIT_AT_FINISH'] = int(FINALE_HOLD)
			env['WIPEOUT_KEYS'] = view_keys(live)
			env['WIPEOUT_FIRE_AT'] = gallery(types, live, first=10.0, every=12.0)
			quit_after = 600 if not a.short else live
		if LAPS and kind != 'finale' and not a.short:
			if kind == 'replay':
				env.pop('WIPEOUT_REPLAY_AT', None)
				env['WIPEOUT_REPLAY_AFTER_LAPS'] = LAPS
			else:
				env['WIPEOUT_QUIT_AFTER_LAPS'] = LAPS
				quit_after = 300     # a backstop; the lap ends it
		if a.tick:
			env['WIPEOUT_NO_VSYNC'] = 1
		env.update(EXTRA_ENV)
		env.update({k: v for k, v in extra.items() if not k.startswith('_')})
		t0 = time.time()
		try:
			run(out, tag, env, shots, a.tick, quit_after=quit_after, binary=BIN,
			    screen_word='laptop' if a.laptop else 'msi')
		except KeyboardInterrupt:
			subprocess.run(['pkill', '-x', 'wipeout'])
			print('\nStopped at segment %d. Resume with: python3 test/%s --from %d' % (i + 1, os.path.basename(sys.argv[0]), i + 1))
			return
		print('    %.0f s' % (time.time() - t0), flush=True)
	print('\nThe end - %.1f minutes.' % ((time.time() - t_all) / 60.0))


if __name__ == '__main__':
	main()
