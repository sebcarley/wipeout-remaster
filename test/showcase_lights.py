#!/usr/bin/env python3
"""THE DESK LIGHTS REEL: every thing the game does to the lights, one at a time.

The author, 22 Nov: "make a showreel to test the lights on the MSI, about 25
minutes". LightSwitch must be running with "Let games control the lights"
ticked. Each segment says at the top of the screen what the desk should be
doing. Fourteen segments, 1280x720 at a 240 cap on the MSI, fullscreen, the
ship flown by PILOT+ unless a segment says otherwise.

	MENUS       between every segment: the keyboard and the speakers breathe
	            slowly on their own, teal to violet, while the menus are up.
	THE START   1-3: the countdown lamps coming on near to far (red on TWO,
	            amber on ONE), the mouse's three LEDs a REV METER on the grid,
	            and GO - a BOOST (white flash, green surge running away), a
	            CLEAN start (green and the surge), a STALL (the desk sputters
	            red and orange, then the green runs late).
	WEAPONS     4: a weapon in hand on the mouse, a lock rippling across its
	            LEDs, the shield's blue halo and the reflector's gold, a
	            homing shot closing (red on the rears), an e-bolt (blue-white
	            flicker), a rival's gravity mine ahead (violet breath), hits by
	            the side they came from.
	STORM/PAUSE 5: Korodera's lightning on the rears; a pause - the race's
	            colours breathing low - and the race again.
	ENERGY      6: 2097's rules: the keyboard reddening as the energy goes, a
	            heartbeat under a fifth, the pit lane's blue fill.
	ELIMINATED  7: everything goes out over a second and stays out.
	BIG HITS    8: 2097's thunder bomb (the desk white) and quake.
	SCRAPES     9: the classic autopilot grinding the walls - that side's
	            speakers (front and rear) and mouse LED sparking orange, a
	            flash as each contact begins.
	THE SHOW    10-12: the vector look's light show to the music - the
	            speakers' patterns every eight bars, the mouse's LEDs with
	            them, the keyboard's own wave, breath and colour cycle a
	            phrase, a breakdown's ultraviolet breath and a drop's strobe;
	            12 is a race and its replay (the lights follow the replay).
	THE PODIUM  13-14: three laps to the line - fireworks from 5 s before
	            it - then, after a
	            win, the keyboard waving and the speakers cycling (13); after
	            fourth place, the race's colours breathing (14).

	python3 test/showcase_lights.py              the reel, on the MSI
	python3 test/showcase_lights.py --list       the running order and its length
	python3 test/showcase_lights.py --from 4     start at segment 4 (after a stop)
	python3 test/showcase_lights.py --only 4     one segment
	python3 test/showcase_lights.py --mute       no sound (the show still follows the music)

Ctrl+C in the Terminal stops it. Logs go to showcase-lights-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, RAINBOW_PLUS, RAINBOW_PLUS_PLUS, WO1, XL, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, PIRANHA,
	ARRIDOS, ALTIMA, KARBONIS, TERRAMAX, KORODERA, VALPARAISO, SAGARMATHA, GARE, SPILSKINANKE,
	MORNING, NOON, EVENING, NIGHT)

RPP = RAINBOW_PLUS_PLUS
MISSILE, ROCKET, EBOLT, SHIELD, QUAKE, THUNDER, REFLECTOR = 2, 3, 5, 8, 11, 13, 15
CHASE = 'go+0.5:view'


def cap(text, env=None):
	"""A segment's caption (the HUD's font: capitals, figures, full stop, colon)."""
	return dict(env or {}, WIPEOUT_CAPTION=text, WIPEOUT_CAPTION_PLAIN=1)


def calm(env=None):
	"""No weapons from anyone: the start alone on the desk."""
	return dict({'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_FIRE_AT': '', 'WIPEOUT_KEYS': CHASE}, **(env or {}))


# 4: weapons, one thing at a time, each about eight seconds apart.
#   5  a missile held (on the mouse; a lock ripples across it)
#  13  a shield up (blue halo on the rears)
#  15  a rival's missile closing (red on the rears) - into the shield
#  22  a reflector (gold), a rival's missile into it and back
#  31  a rival's e-bolt (blue-white flicker)
#  40  a rival's gravity mine on the road ahead (violet, quicker as you near it)
#  50  a rocket held, then fired
#  and the field's own shots, hitting from the side they come from
WEAPONS = {
	'WIPEOUT_FIRE_AT': '5:-%d,13:%d,22:%d,50:-%d,56:%d' % (MISSILE, SHIELD, REFLECTOR, ROCKET, ROCKET),
	'WIPEOUT_INCOMING_AT': '15:%d,23.5:%d,31:%d,62:%d' % (MISSILE, MISSILE, EBOLT, MISSILE),
	'WIPEOUT_MINE_AT': '40:-150',
	'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_WEAPON_BANK': 0, 'WIPEOUT_KEYS': CHASE,
}

# 6: 2097's energy, by the harness's own hits (pilot 0 is you), to under a
# fifth; then the pit lane (the PRO autopilot takes every branch).
ENERGY = {
	'WIPEOUT_XL_IMMORTAL': 0, 'WIPEOUT_XL_HIT': '8:0:30,16:0:25,24:0:27',
	'WIPEOUT_AUTOPILOT_PRO': 1, 'WIPEOUT_JUNCTION': 1, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_FIRE_AT': '',
	'WIPEOUT_KEYS': CHASE,
}

# 7: the same, past empty.
ELIMINATED = dict(ENERGY, WIPEOUT_XL_HIT='8:0:45,16:0:40,24:0:40', WIPEOUT_JUNCTION=0)

# 8: 2097's thunder bomb and quake, in turn.
BIG_HITS = {
	'WIPEOUT_FIRE_AT': '8:%d,17:%d,27:%d,36:%d' % (THUNDER, QUAKE, THUNDER, QUAKE),
	'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_HOLD_RANK': 3, 'WIPEOUT_KEYS': CHASE,
}

# 9: the classic autopilot rides the walls.
SCRAPES = {'WIPEOUT_AUTOPILOT_PRO': 0, 'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_AI_WEAPONS': 0,
	'WIPEOUT_FIRE_AT': '', 'WIPEOUT_KEYS': CHASE}


def tune(name):
	return {'WIPEOUT_MUSIC': name}


def live(s):
	return {'_live': s}


def both(*envs):
	out = {}
	for e in envs:
		out.update(e)
	return out


SEGMENTS = [
	# THE START.
	('Arridos IV',   ARRIDOS,      NOON,    RAPIER,  'weapons', CINE, WO1, AG,      WO1,
		cap('START: BOOST. REV METER ON THE MOUSE GOES GREEN. GO: WHITE FLASH, GREEN SURGE', calm(live(30.0)))),
	('Altima VII',   ALTIMA,       NIGHT,   RAPIER,  'weapons', CINE, WO1, AG,      WO1,
		cap('START: CLEAN. GO: GREEN AND THE SURGE', calm(both(live(30.0), {'WIPEOUT_EARLY_THRUST': 0.25})))),
	('Terramax',     TERRAMAX,     NOON,    RAPIER,  'weapons', CINE, WO1, AG,      WO1,
		cap('START: STALL. METER RED. GO: THE DESK SPUTTERS, THEN GREEN LATE', calm(both(live(35.0), {'WIPEOUT_EARLY_THRUST': 3.0})))),
	# WEAPONS, STORM AND PAUSE.
	('Karbonis V',   KARBONIS,     MORNING, RAPIER,  'weapons', CINE, WO1, AG,      WO1,
		cap('WEAPON ON THE MOUSE. SHIELD BLUE. REFLECTOR GOLD. SHOTS CLOSING RED. EBOLT. GRAVITY VIOLET', both(WEAPONS, live(85.0)))),
	('Korodera',     KORODERA,     NIGHT,   RAPIER,  'weapons', CINE, WO1, AG,      WO1,
		cap('LIGHTNING ON THE REARS. PAUSE AT 30 S: THE RACE COLOURS BREATHE', both(live(62.0), {'WIPEOUT_STORM': 10, 'WIPEOUT_AI_WEAPONS': 0,
			'WIPEOUT_FIRE_AT': '', 'WIPEOUT_KEYS': CHASE + ',go+30:back,go+44:back'}))),
	# 2097'S RULES.
	('Spilskinanke', SPILSKINANKE, EVENING, RAPIER,  'weapons', CINE, XL,  FEISAR,  XL,
		cap('ENERGY: KEYBOARD REDDENS. HEARTBEAT UNDER A FIFTH. PIT LANE BLUE', both(ENERGY, live(90.0)))),
	("Gare d'Europa", GARE,        NIGHT,   RAPIER,  'weapons', CINE, XL,  QIREX,   XL,
		cap('ELIMINATED: EVERYTHING GOES OUT', both(ELIMINATED, live(34.0)))),
	('Sagarmatha',   SAGARMATHA,   MORNING, RAPIER,  'weapons', CINE, XL,  PIRANHA, XL,
		cap('THUNDER BOMB: THE DESK WHITE. QUAKE', both(BIG_HITS, live(44.0)))),
	('Arridos IV',   ARRIDOS,      NOON,    VENOM,   'weapons', CINE, WO1, AURICOM, WO1,
		cap('WALL SCRAPES: THAT SIDE FLICKERS ORANGE', both(SCRAPES, live(42.0)))),
	# THE VECTOR LOOK'S LIGHT SHOW.
	('Terramax',     TERRAMAX,     NIGHT,   VENOM,   'weapons', RAINBOW_PLUS, WO1, QIREX, WO1,
		cap('LIGHT SHOW: SPEAKER PATTERNS EVERY 8 BARS. KEYBOARD WAVE BREATHE CYCLE', both(calm(live(110.0)), tune('AFRO RIDE')))),
	('Altima VII',   ALTIMA,       NIGHT,   RAPIER,  'weapons', RPP,  XL,  AG,      XL,
		cap('LIGHT SHOW: BREAKDOWN ULTRAVIOLET. THE DROP STROBES', both(calm(live(95.0)), tune('COLD COMFORT')))),
	('Arridos IV',   ARRIDOS,      NIGHT,   VENOM,   'replay',  STD,  WO1, FEISAR,  WO1,
		cap('LIGHT SHOW WITH WEAPONS. THEN THE REPLAY', both(tune('FIRESTARTER'), {'WIPEOUT_HOLD_RANK': 4}))),
	# THE PODIUM.
	('Valparaiso',   VALPARAISO,   EVENING, PHANTOM, 'finale',  CINE, XL,  PIRANHA, XL,
		cap('TO THE LINE TO WIN: FIREWORKS. THEN KEYBOARD WAVE AND SPEAKERS CYCLE',
			{'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_AI_DIFFICULTY': 0, 'WIPEOUT_QUIT_AT_FINISH': 40, 'WIPEOUT_PILOT_CHASE': 0.5})),
	('Terramax',     TERRAMAX,     NOON,    PHANTOM, 'finale',  CINE, WO1, AG,      WO1,
		cap('TO THE LINE IN FOURTH: FIREWORKS. THEN THE RACE COLOURS BREATHE',
			{'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_QUIT_AT_FINISH': 40})),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE DESK LIGHTS REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-lights-'
m.EXTRA_ENV = {
	# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, no dynamic resolution.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0,
	# The desk follows the reel; a dry run on the laptop prints the lines it
	# would send instead, and sends nothing.
	'WIPEOUT_LIGHTS': 2 if '--laptop' in sys.argv else 1,
}
m.KINDS = dict(m.KINDS, finale='FINALE: three laps to the line, fireworks, the podium')
m.LAPS = 0
m.LIVE_WEAPONS = 60.0
m.LIVE_REPLAY = 60.0
# Three laps in PHANTOM (Valparaiso about 36 s a lap); it only spaces the
# camera changes and the estimate - the race ends at the line.
m.FINALE_RACE_S = 125.0
m.FINALE_HOLD = 40.0

if __name__ == '__main__':
	m.main()
