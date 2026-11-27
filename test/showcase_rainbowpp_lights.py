#!/usr/bin/env python3
"""THE RAINBOW++ LIGHTS REEL: races and replays under the vector look, the desk
lit by the game.

The author, 23 Nov: "compose a vector rainbow++ mainly showreel 35 minutes that
demonstrates the new lighting well", then "races and replays, ship markers on".
LightSwitch must be running with "Let games control the lights" ticked. Every
segment but one is RAINBOW++; each plays a track chosen for a drop inside it,
so the light show's breakdown (ultraviolet breath) and drop (the strobe) land
on the desk as well as on the screen. Over the show, the race's own lights mix
in: the countdown and the start, weapons in hand and hits by side, shields,
the 2097 energy and pit lane, wall scrapes, pauses, the replay following the
race, and the podium. One cinematic race (Korodera's storm) is the contrast.

PLACE MARKERS are on (the ships ahead of you carry their place). 1280x720 at a
240 cap on the MSI, fullscreen, PILOT+ flying, sound on.

	python3 test/showcase_rainbowpp_lights.py              the reel, on the MSI
	python3 test/showcase_rainbowpp_lights.py --list       the running order and its length
	python3 test/showcase_rainbowpp_lights.py --from 5     start at segment 5 (after a stop)
	python3 test/showcase_rainbowpp_lights.py --only 5     one segment

Ctrl+C in the Terminal stops it. Logs go to showcase-rainbowpp-lights-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_lights as L
from showcase_lights import (m, cap, calm, both, live, tune, CHASE, WEAPONS, ENERGY, BIG_HITS, SCRAPES,
	SHIELD, REFLECTOR, MISSILE, EBOLT, ROCKET)
from showcase_mixup import (CINE, RAINBOW_PLUS_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, KARBONIS, TERRAMAX, KORODERA, VALPARAISO, SAGARMATHA, GARE, SPILSKINANKE,
	TALON, ODESSA, PORTO, MEGAMALL, HIFUMII, STANZA, SAMPA, NIGHT)

P = RAINBOW_PLUS_PLUS


def menus_first(hold, env):
	"""`hold` seconds in the menus first (the title, then the front page with
	the cursor wandering): the desk's calm teal-to-violet breath."""
	keys = ['1.5:select', '3.0:select']
	t = 6.0
	while t + 4.0 < hold:
		keys += ['%.1f:down' % t, '%.1f:up' % (t + 2.0)]
		t += 5.0
	old = env.get('WIPEOUT_KEYS', CHASE)
	return dict(env, WIPEOUT_ENTER_START=hold, WIPEOUT_ENTERS=5,
		WIPEOUT_KEYS=','.join(keys + [old]))


def paused(env, *pauses):
	"""Pause the race (from, to) seconds after GO: the race colours breathe low."""
	keys = env.get('WIPEOUT_KEYS', CHASE).split(',')
	for a, b in pauses:
		keys += ['go+%.1f:back' % a, 'go+%.1f:back' % b]
	return dict(env, WIPEOUT_KEYS=','.join(keys))


# Shields and a reflector in hand among the show (rival missiles into them).
GUARDED = {
	'WIPEOUT_FIRE_AT': '8:-%d,16:%d,34:%d,52:-%d,58:%d' % (MISSILE, SHIELD, REFLECTOR, ROCKET, ROCKET),
	'WIPEOUT_INCOMING_AT': '18:%d,35.5:%d,44:%d' % (MISSILE, MISSILE, EBOLT),
	'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_HOLD_RANK': 4,
}

SEGMENTS = [
	# 1: the menus breathe, then a boosted start into the show.
	('Terramax',      TERRAMAX,     NIGHT, VENOM,   'weapons', P,    WO1, QIREX,   WO1,
		cap('MENUS BREATHE. THEN THE START: REV METER, BOOST, GREEN SURGE. THEN THE SHOW',
			menus_first(20.0, calm(both(live(95.0), tune('AFRO RIDE')))))),
	# 2: WipEout's weapons over the show; drops near GO+10 and GO+42.
	('Arridos IV',    ARRIDOS,      NIGHT, VENOM,   'weapons', P,    WO1, FEISAR,  WO1,
		cap('WEAPONS OVER THE SHOW: WEAPON ON THE MOUSE. HITS BY SIDE. DROPS AT 10 AND 42 S',
			both(live(85.0), tune('COLD COMFORT')))),
	# 3: 2097's ships, then the replay - the lights follow it.
	('Valparaiso',    VALPARAISO,   NIGHT, RAPIER,  'replay',  P,    XL,  PIRANHA, XL,
		cap('A RACE THEN ITS REPLAY: THE DESK FOLLOWS THE REPLAY',
			both(live(55.0), tune('TENTATIVE')))),
	# 4: indoors; shields, a reflector, a missile closing; a pause.
	("Talon's Reach", TALON,        NIGHT, VENOM,   'weapons', P,    XL,  FEISAR,  XL,
		cap('SHIELD BLUE. REFLECTOR GOLD. SHOTS CLOSING RED. PAUSE AT 24 S: THE COLOURS BREATHE',
			both(paused(dict(GUARDED, WIPEOUT_KEYS=CHASE), (24.0, 32.0)), live(80.0), tune('MESSIJ')))),
	# 5: every ship firing, WipEout 3's ships.
	('Karbonis V',    KARBONIS,     NIGHT, PHANTOM, 'mayhem',  P,    WO3, ICARAS,  WO3,
		cap('EVERY SHIP FIRING: HITS FROM EVERY SIDE OVER THE SHOW',
			both(live(75.0), tune('WIPEOUT 3 TRACK 5')))),
	# 6: 2097's energy and the pit lane.
	('Spilskinanke',  SPILSKINANKE, NIGHT, RAPIER,  'weapons', P,    XL,  FEISAR,  XL,
		cap('ENERGY: THE KEYBOARD REDDENS. HEARTBEAT UNDER A FIFTH. PIT LANE BLUE',
			both(ENERGY, live(90.0), tune('TRANCEVAAL')))),
	# 7: Gare's station in a replay.
	("Gare d'Europa", GARE,         NIGHT, PHANTOM, 'replay',  P,    WO3, GOTEKI,  XL,
		cap('A RACE THEN ITS REPLAY. A DROP NEAR 31 S',
			both(live(50.0), tune('LANDMASS')))),
	# 8: the classic autopilot grinding the walls.
	('Arridos IV',    ARRIDOS,      NIGHT, VENOM,   'weapons', P,    WO1, AURICOM, WO1,
		cap('WALL SCRAPES: THAT SIDE SPARKS ORANGE ON THE SPEAKERS AND THE MOUSE',
			both(SCRAPES, live(50.0), tune('LOOPS OF FURY')))),
	# 9: the mall's halls; weapons.
	('Mega Mall',     MEGAMALL,     NIGHT, RAPIER,  'weapons', P,    WO3, ASSEGAI, WO3,
		cap('WIPEOUT 3 WEAPONS OVER THE SHOW. DROPS NEAR 5 AND 31 S',
			both(live(80.0), tune('WIPEOUT 3 TRACK 6')))),
	# 10: the one cinematic race: lightning on the rears, a pause.
	('Korodera',      KORODERA,     NIGHT, RAPIER,  'weapons', CINE, WO1, AG,      WO1,
		cap('CINEMATIC FOR CONTRAST: LIGHTNING ON THE REARS. PAUSE AT 30 S',
			both(live(60.0), {'WIPEOUT_STORM': 10, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_FIRE_AT': '',
				'WIPEOUT_KEYS': CHASE + ',go+30:back,go+42:back'}))),
	# 11: 2097's big hits.
	('Sagarmatha',    SAGARMATHA,   NIGHT, RAPIER,  'weapons', P,    XL,  PIRANHA, XL,
		cap('THUNDER BOMB: THE DESK WHITE. QUAKE',
			both(BIG_HITS, live(50.0), tune('CARDINAL DANCER')))),
	# 12: the harbour city; weapons, then the replay.
	('Odessa Keys',   ODESSA,       NIGHT, RAPIER,  'replay',  P,    XL,  QIREX,   XL,
		cap('A RACE THEN ITS REPLAY. DROPS NEAR 9 AND 74 S',
			both(live(60.0), tune('FIRESTARTER')))),
	# 13: Stanza's streets, every ship firing.
	('Stanza Inter',  STANZA,       NIGHT, PHANTOM, 'mayhem',  P,    WO3, GOTEKI,  WO3,
		cap('EVERY SHIP FIRING. A DROP NEAR 15 S',
			both(live(70.0), tune('TRANCEVAAL')))),
	# 14: Hi-Fumii in a replay.
	('Hi-Fumii',      HIFUMII,      NIGHT, RAPIER,  'replay',  P,    WO3, ICARAS,  WO3,
		cap('A RACE THEN ITS REPLAY. A DROP NEAR 24 S',
			both(live(50.0), tune('WIPEOUT 3 TRACK 10')))),
	# 15: Sampa Run, then its replay.
	('Sampa Run',     SAMPA,        NIGHT, RAPIER,  'replay',  P,    WO3, AG,      WO3,
		cap('A RACE THEN ITS REPLAY. A DROP NEAR 9 S',
			both(live(60.0), tune('LOOPS OF FURY')))),
	# 16: Altima's cavern drop, then its replay.
	('Altima VII',    ALTIMA,       NIGHT, RAPIER,  'replay',  P,    XL,  AG,      XL,
		cap('A RACE THEN ITS REPLAY. DROPS NEAR 3 AND 66 S',
			both(live(75.0), tune('DOH T')))),
	# 17: to the line to win: fireworks from 5 s before it, then the podium -
	# the keyboard waving and the speakers cycling.
	('Porto Kora',    PORTO,        NIGHT, PHANTOM, 'finale',  P,    WO3, PIRANHA, WO3,
		cap('TO THE LINE TO WIN: FIREWORKS. THEN KEYBOARD WAVE AND SPEAKERS CYCLE',
			both(tune('AFRO RIDE'), {'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_AI_DIFFICULTY': 0,
				'WIPEOUT_QUIT_AT_FINISH': 40, 'WIPEOUT_PILOT_CHASE': 0.5}))),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE RAINBOW++ LIGHTS REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-rainbowpp-lights-'
m.EXTRA_ENV = dict(L.m.EXTRA_ENV, WIPEOUT_PLACE_MARKERS=1)
m.KINDS = dict(m.KINDS, finale='FINALE: three laps to the line, fireworks, the podium')
m.LAPS = 0
m.LIVE_WEAPONS = 70.0
m.LIVE_REPLAY = 55.0
# Three laps in PHANTOM on Porto Kora; it only spaces the camera changes and
# the estimate - the race ends at the line.
m.FINALE_RACE_S = 130.0
m.FINALE_HOLD = 40.0

if __name__ == '__main__':
	m.main()
