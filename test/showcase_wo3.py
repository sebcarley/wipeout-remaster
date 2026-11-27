#!/usr/bin/env python3
"""THE WIP3OUT REEL: about half an hour of what arrived after the mixed reel.

The author, 4 Nov: "plan a showreel of the new tracks, weapons, hud. include vector
mode and race replays." The plan is SHOWREEL_WO3.md.

WipEout 3's eight circuits, its HUD beside WipEout's and 2097's, the weapons
in three galleries, the VECTOR LOOK, a ZONE run and seven director replays,
with a finale raced to the line. The same machinery as test/showcase_mixed.py:
CINEMATIC at RENDER SCALE PERFORMANCE, fullscreen on the MSI, sound on, in
real time, PRO autopilot held in fourth - with the AUTOPILOT banner hidden
(WIPEOUT_HUD_AUTOPILOT=0), because the reel is meant to show the HUD under it.

	RACE      the field round you, the view changing every fifteen seconds,
	          YOU firing a weapon every eight
	REPLAY    a stretch of race, then the replay director's cut of it
	HUD       the chase view held, a missile held until the lock, then fired
	WEAPONS   the low chase view held, a weapon every six seconds
	ZONE      a zone run under the vector look, the palette stepping
	FINALE    raced to the line, the fireworks after

	python3 test/showcase_wo3.py              the reel, on the MSI
	python3 test/showcase_wo3.py --list       the running order and its length
	python3 test/showcase_wo3.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_wo3.py --only 9     one segment
	python3 test/showcase_wo3.py --mute       no sound

Ctrl+C in the Terminal stops it. Needs build-xcode/Debug/wipeout,
./wipeout3/ and ./wipeout2097/. Logs go to showcase-wo3-<date>/. Standard
library only.
"""
import sys, os, time, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run
from timedemo import BIN, TEAMS, PILOTS, PHOTOREAL
from showcase import (MORNING, NOON, EVENING, NIGHT, MOODS, VENOM, RAPIER,
	LOAD_S, FINALE_HOLD, view_keys, fires)

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

LIVE_REPLAY = 38.0     # seconds of race before a replay of them
LIVE_RACE = 46.0
LIVE_HUD = 30.0
LIVE_WEAPONS = 60.0
LIVE_ZONE = 60.0
# The finale: three laps of Porto Kora in VENOM, held in second - the line
# at GO+125.6 s in the dry run (4 Nov). The game quits FINALE_HOLD after the
# finish whatever this says; it only times the camera changes and the estimate.
FINALE_RACE_S = 126.0

# Looks: None the cinematic tier; the vector look in the class's own palette
# (phosphor VENOM, amber RAPIER), or RAINBOW.
CINE, STD, RAINBOW = None, 'standard', 'rainbow'

# WipEout 3's circuits by WIPEOUT_WO3_TRACK (race.c's wo3_tracks, its race order).
PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR = range(1, 9)

# The galleries' weapons (weapon.h's types), one every six seconds from GO+6.
# Under 2097's rules (WipEout 3 and 2097 circuits): missile, plasma, the
# road-raising quake, the thunder bomb, rockets, shield, a second missile, mines.
GALLERY_XL = [2, 12, 11, 13, 3, 8, 2, 1]
# WipEout's: rockets, missile, e-bolt, quake, super rocket, mines, shield.
GALLERY_WO1 = [3, 2, 5, 11, 10, 1, 8, 3]
# Gare d'Europa's: every homing shot is fired BACKWARDS (WIPEOUT_REAR_FIRE),
# so the rear lock shows; plasma and the quake go forwards between them.
GALLERY_REAR = [2, 12, 5, 11, 2, 13, 5, 3]

# (name, game, WIPEOUT_CIRCUIT, WIPEOUT_XL_TRACK, WIPEOUT_WO3_TRACK, sun, class,
#  kind, look, extra env). A 2097 or WipEout 3 circuit races in a WipEout slot;
# its WIPEOUT_CIRCUIT is ignored. The vector look is always night (race.c).
SEGMENTS = [
	('Porto Kora',    'WO3',  0, 0, PORTO,    EVENING, VENOM,  'race',    CINE,    {}),
	('Sampa Run',     'WO3',  0, 0, SAMPA,    NIGHT,   VENOM,  'race',    RAINBOW, {}),
	('Mega Mall',     'WO3',  0, 0, MEGAMALL, NOON,    RAPIER, 'replay',  CINE,    {}),
	('Hi-Fumii',      'WO3',  0, 0, HIFUMII,  EVENING, VENOM,  'race',    CINE,    {}),
	('Terminal',      'WO3',  0, 0, TERMINAL, NIGHT,   RAPIER, 'replay',  STD,     {}),
	('Arridos IV',    'WO1',  4, 0, 0,        NOON,    VENOM,  'hud',     CINE,    {}),
	('Valparaiso',    '2097', 0, 3, 0,        NOON,    VENOM,  'hud',     CINE,    {}),
	('Stanza Inter',  'WO3',  0, 0, STANZA,   NOON,    VENOM,  'hud',     CINE,    {}),
	('Manor Top',     'WO3',  0, 0, MANOR,    NIGHT,   VENOM,  'weapons', CINE,    {}),
	('Korodera',      'WO1',  3, 0, 0,        NIGHT,   RAPIER, 'weapons', CINE,    {'WIPEOUT_STORM': 8}),
	('P-Mar Project', 'WO3',  0, 0, PMAR,     NOON,    RAPIER, 'replay',  STD,     {}),
	('Sampa Run',     'WO3',  0, 0, SAMPA,    NIGHT,   VENOM,  'replay',  CINE,    {}),
	('Porto Kora',    'WO3',  0, 0, PORTO,    NIGHT,   VENOM,  'zone',    STD,     {}),
	("Gare d'Europa", '2097', 0, 5, 0,        NIGHT,   RAPIER, 'weapons', CINE,    {'WIPEOUT_REAR_FIRE': 1}),
	('Mega Mall',     'WO3',  0, 0, MEGAMALL, NIGHT,   VENOM,  'race',    RAINBOW, {}),
	('Terminal',      'WO3',  0, 0, TERMINAL, NOON,    VENOM,  'replay',  CINE,    {}),
	('Manor Top',     'WO3',  0, 0, MANOR,    EVENING, RAPIER, 'replay',  CINE,    {}),
	('P-Mar Project', 'WO3',  0, 0, PMAR,     NOON,    VENOM,  'race',    CINE,    {}),
	('Porto Kora',    'WO3',  0, 0, PORTO,    EVENING, VENOM,  'finale',  CINE,    {}),
]

KINDS = {
	'race':    'race, firing weapons',
	'replay':  'race, then its replay',
	'hud':     'the HUD: chase view, a missile locked and fired',
	'weapons': 'weapons gallery, low chase view',
	'zone':    'ZONE run, the palette stepping',
	'finale':  'FINALE: three laps to the line, fireworks',
}


def palette_of(look, cls):
	if look == RAINBOW:
		return 4
	return 1 if cls == RAPIER else 0


def live_of(kind, short):
	live = {'replay': LIVE_REPLAY, 'race': LIVE_RACE, 'hud': LIVE_HUD,
	        'weapons': LIVE_WEAPONS, 'zone': LIVE_ZONE, 'finale': FINALE_RACE_S}[kind]
	return min(live, short) if short else live


def estimate(kind, live):
	if kind == 'replay':
		return LOAD_S + live + (live + 8.0) * 1.1 + 2.5
	if kind == 'finale':
		return LOAD_S + live + FINALE_HOLD
	return LOAD_S + live


def describe(i, seg):
	name, game, c, xl, wo3, sun, cls, kind, look, extra = seg
	if look is None:
		lk = 'CINEMATIC'
	elif look == RAINBOW:
		lk = 'VECTOR RAINBOW'
	elif kind == 'zone':
		lk = 'VECTOR BY ZONE'
	else:
		lk = 'VECTOR %s' % ('AMBER' if cls == RAPIER else 'PHOSPHOR')
	return '%2d  %-14s %-4s %-6s %-7s %-15s %s' % (i + 1, name, game,
		'RAPIER' if cls else 'VENOM', MOODS[sun], lk, KINDS[kind])


def gallery(types, until, first=6.0, every=6.0):
	t, out, k = first, [], 0
	while t < until - 3.0:
		out.append('%.1f:%d' % (t, types[k % len(types)]))
		t += every
		k += 1
	return ','.join(out)


def main():
	ap = argparse.ArgumentParser(description='The WIP3OUT showcase reel.')
	ap.add_argument('--list', action='store_true', help='print the running order and stop')
	ap.add_argument('--from', dest='start', type=int, default=1, help='start at this segment')
	ap.add_argument('--only', type=int, default=None, help='this segment alone')
	ap.add_argument('--mute', action='store_true', help='no sound')
	ap.add_argument('--laptop', action='store_true', help="the laptop's screen, windowed (a dry run)")
	ap.add_argument('--short', type=float, default=None, help='cut every live stretch to this many seconds (a dry run)')
	ap.add_argument('--shots', default='', help='screenshots at these seconds from GO, comma separated (a dry run)')
	ap.add_argument('--out', default=None, help='the logs folder (default showcase-wo3-<date>)')
	a = ap.parse_args()
	shots = [float(t) for t in a.shots.split(',') if t]

	plan = [(i, s) for i, s in enumerate(SEGMENTS)
	        if (a.only is None and i + 1 >= a.start) or a.only == i + 1]
	total = sum(estimate(s[7], live_of(s[7], a.short)) for i, s in plan)
	print('THE WIP3OUT REEL - %d segments, about %.0f minutes, on the %s.'
	      % (len(plan), total / 60.0, 'laptop screen' if a.laptop else 'MSI, fullscreen'))
	for i, s in plan:
		print('    ' + describe(i, s))
	if a.list:
		return
	if not os.path.exists(BIN):
		sys.exit('\nNo build at %s - build it in Xcode first (Cmd+B).' % BIN)
	for folder, what in (('wipeout3', 'test/extract3.py'), ('wipeout2097', 'test/extract2097.py')):
		if not os.path.isdir(os.path.join(REPO, folder)):
			sys.exit('\nNo ./%s/ - its circuits need the disc data (%s).' % (folder, what))
	if not os.path.exists(os.path.join(REPO, 'wipeout3', 'hud', 'font.tim')):
		print('\n(No wipeout3/hud/ - the WipEout 3 circuits will show 2097\'s gauge; test/wo3hud.py makes it.)')
	out = a.out or os.path.join(REPO, time.strftime('showcase-wo3-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	print('\nLogs in %s. Ctrl+C here stops the reel.\n' % out, flush=True)

	t_all = time.time()
	for n, (i, seg) in enumerate(plan):
		name, game, c, xl, wo3, sun, cls, kind, look, extra = seg
		live = live_of(kind, a.short)
		tag = '%02d-%s-%s%s' % (i + 1, name.lower().replace("'", '').replace(' ', '-'), kind,
			'' if look is None else '-' + look)
		pilot = (i * 5 + 2) % 8
		print('[%d/%d] %s   %s (%s)' % (n + 1, len(plan), describe(i, seg).strip(), TEAMS[pilot // 2], PILOTS[pilot]), flush=True)
		rules = xl or wo3     # 2097's rules: energy, the 2097 weapon set
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_RENDER_SCALE': 2, 'WIPEOUT_SUN': sun,
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_XL_TRACK': xl, 'WIPEOUT_WO3_TRACK': wo3,
			'WIPEOUT_XL_IMMORTAL': 1 if rules else 0,
			'WIPEOUT_CLASS': cls, 'WIPEOUT_PILOT': pilot, 'WIPEOUT_SEED': 61 + i,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1,
			# PILOT+ flies every reel (the author, 18 Nov), its dial chasing where the
			# race wants it (PILOT_DIAL.md); a dry run is a tiny window.
			'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_PILOT_CHASE': 0.3,
			**({'WIPEOUT_WINDOW': '320x180'} if a.laptop and a.short else {}),
			'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1,
			'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1, 'WIPEOUT_DYNAMIC_RES': 0,
			'WIPEOUT_HUD_AUTOPILOT': 0,
			'WIPEOUT_DRAW_STATS': 0, 'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_TIMEOUT': 900,
			'WIPEOUT_NO_VSYNC': 0,
			'SDL_MAC_BACKGROUND_APP': '0' if not a.laptop else '1',
		})
		if look is not None:
			env['WIPEOUT_VECTOR'] = 1
			if kind != 'zone':    # a zone run's palette steps by itself
				env['WIPEOUT_VECTOR_PALETTE'] = palette_of(look, cls)
		quit_after = live
		if kind == 'replay':
			env['WIPEOUT_REPLAY_AT'] = '%.1f' % live
			env['WIPEOUT_QUIT_AFTER_REPLAY'] = 2.5
			env['WIPEOUT_KEYS'] = view_keys(live)
			quit_after = 600
		elif kind == 'race':
			env['WIPEOUT_KEYS'] = view_keys(live)
			env['WIPEOUT_FIRE_AT'] = fires(rules, live, first=6.0, every=8.0)
		elif kind == 'hud':
			# The chase view (one press from the cockpit), a missile held from
			# GO+4 so the slot and the lock show, fired at two thirds.
			env['WIPEOUT_KEYS'] = 'go+0.5:view'
			env['WIPEOUT_FIRE_AT'] = '4.0:-2,%.1f:2' % (live * 0.66)
		elif kind == 'weapons':
			# The low chase view (two presses from the cockpit).
			env['WIPEOUT_KEYS'] = 'go+0.5:view,go+1.0:view'
			types = GALLERY_REAR if extra.get('WIPEOUT_REAR_FIRE') else (GALLERY_XL if rules else GALLERY_WO1)
			env['WIPEOUT_FIRE_AT'] = gallery(types, live)
		elif kind == 'zone':
			env['WIPEOUT_RACE_TYPE'] = 3
			env['WIPEOUT_KEYS'] = 'go+0.5:view'
		elif kind == 'finale':
			env['WIPEOUT_HOLD_RANK'] = 2
			env['WIPEOUT_QUIT_AT_FINISH'] = int(FINALE_HOLD)
			env['WIPEOUT_KEYS'] = view_keys(live)
			env['WIPEOUT_FIRE_AT'] = fires(rules, live, first=20.0, every=25.0)
			quit_after = 600 if not a.short else live
		env.update(extra)
		t0 = time.time()
		try:
			run(out, tag, env, shots, 0.0, quit_after=quit_after, binary=BIN,
			    screen_word='laptop' if a.laptop else 'msi')
		except KeyboardInterrupt:
			subprocess.run(['pkill', '-x', 'wipeout'])
			print('\nStopped at segment %d. Resume with: python3 test/showcase_wo3.py --from %d' % (i + 1, i + 1))
			return
		print('    %.0f s' % (time.time() - t0), flush=True)
	print('\nThe end - %.1f minutes.' % ((time.time() - t_all) / 60.0))


if __name__ == '__main__':
	main()
