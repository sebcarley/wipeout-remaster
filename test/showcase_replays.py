#!/usr/bin/env python3
"""THE REPLAYS REEL: the studs on the road, and the replay camera kept inside it.

The author, 11 Nov: "a new showreel showing the fixed studs, and the replay, among the
typical mix". Mostly at night with NIGHT LIGHTS on BOTH, so every circuit's own
studs run down the road to the horizon - flat chevrons on Sampa Run, P-Mar
Project and Spilskinanke, flat twin bars on Mega Mall, Terminal and Talon's
Reach, dashes and round lenses that now close with the road's perspective -
and are seen from both ways in the replays' reverse and rear shots. Half the
segments are a race then its replay, on the tight, walled circuits where the
camera used to break through: Terminal, Vostok Island, Gare d'Europa, Firestar,
Talon's Reach, Hi-Fumii. Around them the usual mix: the field armed, a zone
run, a zen time trial, rainbow vector races and a finale.

	python3 test/showcase_replays.py              the reel, on the MSI
	python3 test/showcase_replays.py --list       the running order and its length
	python3 test/showcase_replays.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_replays.py --only 9     one segment
	python3 test/showcase_replays.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-replays-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, RAINBOW, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, KORODERA, FIRESTAR, TALON, GARE, ODESSA, VOSTOK, SPILSKINANKE,
	PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR,
	NOON, EVENING, NIGHT)

ONE_LAP = {'WIPEOUT_REPLAY_AFTER_LAPS': 1}

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env).
SEGMENTS = [
	('Terminal',       TERMINAL,     NIGHT,   PHANTOM, 'replay',  CINE,    WO3, ASSEGAI, WO3, ONE_LAP),
	('Sampa Run',      SAMPA,        NIGHT,   RAPIER,  'weapons', CINE,    WO3, GOTEKI,  WO3, {}),
	('Vostok Island',  VOSTOK,       NIGHT,   PHANTOM, 'replay',  CINE,    XL,  PIRANHA, XL,  ONE_LAP),
	('Mega Mall',      MEGAMALL,     NIGHT,   RAPIER,  'replay',  CINE,    WO3, ICARAS,  WO3, ONE_LAP),
	('Korodera',       KORODERA,     NIGHT,   PHANTOM, 'mayhem',  CINE,    WO1, QIREX,   XL,  {'WIPEOUT_STORM': 8}),
	('Gare d\'Europa', GARE,         NIGHT,   PHANTOM, 'replay',  CINE,    XL,  QIREX,   XL,  ONE_LAP),
	('P-Mar Project',  PMAR,         NIGHT,   PHANTOM, 'zone',    CINE,    WO3, ICARAS,  WO3, {}),
	('Firestar',       FIRESTAR,     NIGHT,   RAPIER,  'replay',  CINE,    WO1, FEISAR,  WO1, ONE_LAP),
	('Hi-Fumii',       HIFUMII,      NIGHT,   PHANTOM, 'weapons', RAINBOW, WO3, PIRANHA, WO3, {}),
	('Talon\'s Reach', TALON,        NIGHT,   RAPIER,  'replay',  CINE,    XL,  AURICOM, XL,  ONE_LAP),
	('Stanza Inter',   STANZA,       NIGHT,   RAPIER,  'zen',     CINE,    WO3, AG,      WO3, {}),
	('Spilskinanke',   SPILSKINANKE, NIGHT,   PHANTOM, 'replay',  CINE,    XL,  PIRANHA, XL,  ONE_LAP),
	('Arridos IV',     ARRIDOS,      NIGHT,   VENOM,   'weapons', CINE,    WO1, AG,      WO1, {}),
	('Hi-Fumii',       HIFUMII,      NIGHT,   PHANTOM, 'replay',  CINE,    WO3, GOTEKI,  WO3, ONE_LAP),
	('Odessa Keys',    ODESSA,       NIGHT,   PHANTOM, 'replay',  RAINBOW, XL,  QIREX,   XL,  ONE_LAP),
	('Manor Top',      MANOR,        NIGHT,   PHANTOM, 'weapons', CINE,    WO3, PIRANHA, WO3, {}),
	('Terminal',       TERMINAL,     NIGHT,   RAPIER,  'replay',  CINE,    XL,  PIRANHA, WO3, ONE_LAP),
	('Porto Kora',     PORTO,        NIGHT,   PHANTOM, 'finale',  CINE,    WO3, PIRANHA, WO3, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE REPLAYS REEL'
m.OUT_PREFIX = 'showcase-replays-'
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
