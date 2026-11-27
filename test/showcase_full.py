#!/usr/bin/env python3
"""THE FULL TOUR: about half an hour of the whole game.

The author, 8 Nov: "another 30 minute showreel, demonstrating not just fixes but all
the game ... ensure we have at least one full lap". Every one of the 23
circuits, each race run to the end of a full lap - the finale all three - with
all three games' ships, weapons, HUDs and announcers, every class, all four
times of day and a day going by in one lap, the blizzard, the storm, rain,
Mars, ZONE, time trials the director films, the vector look and replays.

The same machinery as test/showcase_mixup.py (CINEMATIC at BALANCED, uncapped,
FPS on screen, fullscreen on the MSI, sound on, real time, PRO autopilot).

	python3 test/showcase_full.py              the reel, on the MSI
	python3 test/showcase_full.py --list       the running order and its length
	python3 test/showcase_full.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_full.py --only 9     one segment
	python3 test/showcase_full.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-full-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, RAINBOW, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR,
	TALON, SAGARMATHA, VALPARAISO, PHENITIA, GARE, ODESSA, VOSTOK, SPILSKINANKE,
	PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR,
	MORNING, NOON, EVENING, NIGHT, gallery)

# Hunting: plasma is fatal unless shielded, rivals can be finished off (the
# player's energy is still held), for "contender eliminated".
HUNT = {'WIPEOUT_XL_IMMORTAL': 1, 'WIPEOUT_FIRE_AT': gallery([12, 2, 12, 3, 12, 11], 60.0, first=8.0, every=8.0)}
# A day going by: from noon, three hours forward every 8 s, five times - dusk,
# then the moon, the headlamps and the street lamps coming on.
A_DAY = {'WIPEOUT_TOD_SCRUB': '6:1:1.5:8:5'}

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env).
SEGMENTS = [
	# The three games in turn, each in its own ships, weapons, HUD and voice.
	('Arridos IV',    ARRIDOS,      NOON,    VENOM,   'weapons', CINE,    WO1, FEISAR,  WO1, {}),
	('Sagarmatha',    SAGARMATHA,   MORNING, RAPIER,  'weapons', CINE,    XL,  AG,      XL,  {}),
	('Porto Kora',    PORTO,        EVENING, RAPIER,  'weapons', CINE,    WO3, ICARAS,  WO3, {}),
	# Weather and the director.
	('Silverstream',  SILVERSTREAM, NIGHT,   PHANTOM, 'zen',     CINE,    WO1, AURICOM, WO1, {}),
	("Gare d'Europa", GARE,         NOON,    PHANTOM, 'replay',  CINE,    WO1, QIREX,   XL,  {}),
	('Sampa Run',     SAMPA,        NIGHT,   RAPIER,  'mayhem',  STD,     XL,  PIRANHA, XL,  {}),
	('Korodera',      KORODERA,     NIGHT,   RAPIER,  'weapons', CINE,    XL,  PIRANHA, XL,  {'WIPEOUT_STORM': 8}),
	('Mega Mall',     MEGAMALL,     NOON,    PHANTOM, 'zone',    CINE,    WO3, AG,      WO3, {}),
	('Karbonis V',    KARBONIS,     MORNING, PHANTOM, 'replay',  CINE,    WO3, PIRANHA, WO1, {}),
	("Talon's Reach", TALON,        NIGHT,   RAPIER,  'weapons', CINE,    XL,  FEISAR,  XL,  {}),
	('Terminal',      TERMINAL,     NIGHT,   PHANTOM, 'zen',     CINE,    WO3, ASSEGAI, WO3, {}),
	('Firestar',      FIRESTAR,     EVENING, RAPIER,  'weapons', CINE,    XL,  QIREX,   XL,  {}),
	('Phenitia Park', PHENITIA,     EVENING, PHANTOM, 'weapons', CINE,    WO3, GOTEKI,  WO3, {}),
	('Stanza Inter',  STANZA,       NOON,    PHANTOM, 'zone',    STD,     WO3, ASSEGAI, XL,  {}),
	('Odessa Keys',   ODESSA,       NIGHT,   PHANTOM, 'replay',  CINE,    WO1, QIREX,   XL,  {}),
	('Altima VII',    ALTIMA,       NIGHT,   PHANTOM, 'weapons', CINE,    WO1, AG,      WO1, {}),
	('Manor Top',     MANOR,        NIGHT,   PHANTOM, 'weapons', CINE,    XL,  PIRANHA, WO3, HUNT),
	('Valparaiso',    VALPARAISO,   NIGHT,   RAPIER,  'weapons', RAINBOW, WO3, ICARAS,  WO3, {}),
	('Spilskinanke',  SPILSKINANKE, EVENING, PHANTOM, 'zen',     CINE,    XL,  FEISAR,  XL,  {}),
	('P-Mar Project', PMAR,         NOON,    VENOM,   'weapons', CINE,    WO3, AURICOM, WO1, {'WIPEOUT_WEATHER': 2}),
	('Vostok Island', VOSTOK,       NIGHT,   PHANTOM, 'replay',  STD,     XL,  PIRANHA, XL,  {}),
	('Terramax',      TERRAMAX,     NOON,    PHANTOM, 'weapons', CINE,    WO3, PIRANHA, WO3, A_DAY),
	('Hi-Fumii',      HIFUMII,      NIGHT,   PHANTOM, 'finale',  CINE,    WO3, PIRANHA, WO3, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE FULL TOUR'
m.OUT_PREFIX = 'showcase-full-'
m.EXTRA_ENV = {'WIPEOUT_PLACE_MARKERS': 1, 'WIPEOUT_FIRE_ANNOUNCE': 1}
m.LAPS = 1
# The laps as measured on the dry run; they only space the camera changes and
# set the estimate, because the lap itself ends each race.
m.LIVE_WEAPONS = 48.0
m.LIVE_REPLAY = 41.0
m.LIVE_ZONE = 38.0
m.LIVE_ZEN = 38.0
m.FINALE_RACE_S = 95.0

if __name__ == '__main__':
	m.main()
