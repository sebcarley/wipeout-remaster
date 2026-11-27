#!/usr/bin/env python3
"""THE GRAND TOUR: about forty minutes, every circuit, mostly replays.

The author, 14 Nov: "new showreel 40 minutes or so, with all of the tracks, mainly
cinematic, 720p, night and day, with 20% or so vector rainbow+ lots of
replays." All 23 circuits once. Eighteen are CINEMATIC, by night and by day in
turn; five are the VECTOR LOOK under RAINBOW+ (the music's beat - so not with
--mute). Fifteen are a lap of race and then the director's replay of it, two
are time trials the director films live, five are races with the field armed,
and the finale is three laps to the line on Firestar at night, for its new
skyline, moons and neon.

The machinery is test/showcase_mixup.py's (PRO autopilot held in fourth, FPS on
screen, fullscreen on the MSI, sound on, real time), at 1280x720.

	cd path/to/wipeout-rewrite && python3 test/showcase_tour.py
	python3 test/showcase_tour.py --list       the running order and its length
	python3 test/showcase_tour.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_tour.py --only 9     one segment

Ctrl+C in the Terminal stops it. Logs go to showcase-tour-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, RAINBOW_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR,
	TALON, SAGARMATHA, VALPARAISO, PHENITIA, GARE, ODESSA, VOSTOK, SPILSKINANKE,
	PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR,
	MORNING, NOON, EVENING, NIGHT)

RP = RAINBOW_PLUS

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env).
SEGMENTS = [
	('Arridos IV',    ARRIDOS,      NOON,    RAPIER,  'replay',  CINE, WO1, FEISAR,  WO1, {}),
	('Altima VII',    ALTIMA,       NIGHT,   RAPIER,  'replay',  CINE, WO1, AG,      WO1, {}),
	('Porto Kora',    PORTO,        EVENING, RAPIER,  'replay',  CINE, WO3, ICARAS,  WO3, {}),
	('Mega Mall',     MEGAMALL,     NIGHT,   PHANTOM, 'replay',  RP,   WO3, AG,      WO3, {}),
	('Karbonis V',    KARBONIS,     MORNING, RAPIER,  'replay',  CINE, WO1, AURICOM, WO1, {}),
	('Korodera',      KORODERA,     NIGHT,   RAPIER,  'weapons', CINE, XL,  PIRANHA, XL,  {'WIPEOUT_STORM': 8}),
	('Sagarmatha',    SAGARMATHA,   NOON,    RAPIER,  'replay',  CINE, XL,  AG,      XL,  {}),
	("Gare d'Europa", GARE,         NIGHT,   PHANTOM, 'replay',  RP,   XL,  QIREX,   XL,  {}),
	('Terramax',      TERRAMAX,     NIGHT,   RAPIER,  'replay',  CINE, WO3, PIRANHA, WO3, {}),
	('Hi-Fumii',      HIFUMII,      NOON,    PHANTOM, 'zen',     CINE, WO3, GOTEKI,  WO3, {}),
	('Silverstream',  SILVERSTREAM, NIGHT,   RAPIER,  'replay',  CINE, WO1, AURICOM, WO1, {}),
	('Valparaiso',    VALPARAISO,   MORNING, RAPIER,  'replay',  CINE, XL,  FEISAR,  XL,  {}),
	('Sampa Run',     SAMPA,        NIGHT,   PHANTOM, 'weapons', RP,   WO3, ASSEGAI, WO3, {}),
	('Odessa Keys',   ODESSA,       NIGHT,   RAPIER,  'replay',  CINE, XL,  QIREX,   XL,  {}),
	('Phenitia Park', PHENITIA,     EVENING, RAPIER,  'weapons', CINE, WO3, GOTEKI,  WO3, {}),
	('Stanza Inter',  STANZA,       NOON,    PHANTOM, 'replay',  CINE, WO3, ASSEGAI, WO3, {}),
	('Manor Top',     MANOR,        NIGHT,   PHANTOM, 'replay',  RP,   XL,  PIRANHA, WO3, {}),
	('Vostok Island', VOSTOK,       NIGHT,   RAPIER,  'replay',  CINE, XL,  PIRANHA, XL,  {}),
	('P-Mar Project', PMAR,         NOON,    RAPIER,  'weapons', CINE, WO3, AURICOM, WO3, {}),
	("Talon's Reach", TALON,        NIGHT,   PHANTOM, 'zen',     RP,   XL,  FEISAR,  XL,  {}),
	('Spilskinanke',  SPILSKINANKE, EVENING, RAPIER,  'replay',  CINE, XL,  FEISAR,  XL,  {}),
	('Terminal',      TERMINAL,     NIGHT,   RAPIER,  'replay',  CINE, WO3, ICARAS,  WO3, {}),
	('Firestar',      FIRESTAR,     NIGHT,   RAPIER,  'finale',  CINE, WO1, QIREX,   WO1, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE GRAND TOUR'
m.OUT_PREFIX = 'showcase-tour-'
# 1280x720 (RESOLUTION's third row), the ship markers on.
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1}
# Every race runs a full lap; these only space the camera changes and set the
# estimate, because the lap itself ends each race.
m.LAPS = 1
m.LIVE_WEAPONS = 48.0
m.LIVE_REPLAY = 44.0
m.LIVE_ZONE = 38.0
m.LIVE_ZEN = 40.0
m.FINALE_RACE_S = 150.0

if __name__ == '__main__':
	m.main()
