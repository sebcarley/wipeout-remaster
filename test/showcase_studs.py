#!/usr/bin/env python3
"""THE STUDS REEL: WipEout 3 first, a few of 2097, Korodera, the blizzard.

The author, 10 Nov: "a new showreel tending toward wipeout 3, and a few 2097, plus
korodera of course. to show off the new studs and recent work. a nighttime
blizzard replay of silverstream is always nice, as well as rainbow vector
races and replays." At night with NIGHT LIGHTS on BOTH, so each
circuit's own studs glow down the road to the horizon and shine in the
headlamps. In shot: WipEout 3's roads and studs, 2097's plasma exhausts and
lock-on spiral, the live screens without a HUD, the wet road's mirror and
Korodera's spray in the lamps.

	python3 test/showcase_studs.py              the reel, on the MSI
	python3 test/showcase_studs.py --list       the running order and its length
	python3 test/showcase_studs.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_studs.py --only 9     one segment
	python3 test/showcase_studs.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-studs-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, RAINBOW, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	KORODERA, SILVERSTREAM, GARE, ODESSA, VOSTOK, PORTO, MEGAMALL, HIFUMII,
	SAMPA, STANZA, TERMINAL, MANOR, PMAR, SPILSKINANKE,
	MORNING, NOON, EVENING, NIGHT)

ONE_LAP = {'WIPEOUT_REPLAY_AFTER_LAPS': 1}

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env).
SEGMENTS = [
	('Porto Kora',    PORTO,        NIGHT,   PHANTOM, 'weapons', CINE,    WO3, ASSEGAI, WO3, {}),
	('Mega Mall',     MEGAMALL,     NIGHT,   RAPIER,  'replay',  CINE,    WO3, ICARAS,  WO3, ONE_LAP),
	('Hi-Fumii',      HIFUMII,      NIGHT,   PHANTOM, 'weapons', RAINBOW, WO3, PIRANHA, WO3, {}),
	('Korodera',      KORODERA,     NIGHT,   PHANTOM, 'replay',  CINE,    WO1, QIREX,   XL,  dict(ONE_LAP, WIPEOUT_STORM=8)),
	('Sampa Run',     SAMPA,        NIGHT,   PHANTOM, 'replay',  CINE,    WO3, GOTEKI,  WO3, ONE_LAP),
	('Gare d\'Europa', GARE,        NIGHT,   PHANTOM, 'weapons', CINE,    XL,  PIRANHA, XL,  {}),
	('Stanza Inter',  STANZA,       NIGHT,   RAPIER,  'zen',     CINE,    WO3, AG,      WO3, {}),
	('Terminal',      TERMINAL,     NIGHT,   PHANTOM, 'replay',  RAINBOW, WO3, ASSEGAI, WO3, ONE_LAP),
	('Silverstream',  SILVERSTREAM, NIGHT,   RAPIER,  'replay',  CINE,    XL,  PIRANHA, XL,  ONE_LAP),
	('Manor Top',     MANOR,        NIGHT,   PHANTOM, 'weapons', CINE,    WO3, PIRANHA, WO3, {}),
	('Odessa Keys',   ODESSA,       NIGHT,   PHANTOM, 'replay',  CINE,    XL,  QIREX,   XL,  ONE_LAP),
	('P-Mar Project', PMAR,         NIGHT,   PHANTOM, 'zone',    RAINBOW, WO3, ICARAS,  WO3, {}),
	('Korodera',      KORODERA,     NIGHT,   RAPIER,  'weapons', CINE,    XL,  FEISAR,  XL,  dict(WIPEOUT_STORM=8)),
	('Hi-Fumii',      HIFUMII,      NIGHT,   PHANTOM, 'replay',  CINE,    WO3, GOTEKI,  WO3, ONE_LAP),
	('Vostok Island', VOSTOK,       NIGHT,   PHANTOM, 'replay',  RAINBOW, XL,  PIRANHA, XL,  ONE_LAP),
	('Spilskinanke',  SPILSKINANKE, NIGHT,   PHANTOM, 'weapons', CINE,    XL,  AURICOM, XL,  {}),
	('Mega Mall',     MEGAMALL,     NOON,    PHANTOM, 'weapons', RAINBOW, WO3, PIRANHA, WO3, {}),
	('Porto Kora',    PORTO,        NIGHT,   PHANTOM, 'finale',  CINE,    WO3, PIRANHA, WO3, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE STUDS REEL'
m.OUT_PREFIX = 'showcase-studs-'
# 1280x720 at RACE PACE, FXAA, the 240 cap, no dynamic res; the studs lit of
# themselves as well as in the headlamps.
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_NIGHT_LIGHTS': 2}
m.LAPS = 2
m.LIVE_WEAPONS = 95.0
m.LIVE_REPLAY = 45.0
m.LIVE_ZONE = 80.0
m.LIVE_ZEN = 80.0

if __name__ == '__main__':
	m.main()
