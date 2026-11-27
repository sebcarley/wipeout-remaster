#!/usr/bin/env python3
"""THE VISUALS REEL: the game on its new VISUALS steps (VISUAL_TIERS.md).

The author, 9 Nov: "could i trouble you for a new showcase showreel?" Eighteen
segments, mostly 1280x720 at RACE PACE - the sweet spot of the day's bench -
with SHOWROOM and PHOTO FINISH where a circuit earns it and two at 960x540
FLAT OUT, which no longer doubles 270 lines. The day's fixes are in shot:
Karbonis' morning trees, Silverstream's valley, the original 1995 billboards.

	python3 test/showcase_visuals.py              the reel, on the MSI
	python3 test/showcase_visuals.py --list       the running order and its length
	python3 test/showcase_visuals.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_visuals.py --only 9     one segment
	python3 test/showcase_visuals.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-visuals-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, RAINBOW, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR,
	SAGARMATHA, VALPARAISO, GARE, ODESSA, VOSTOK, PORTO, MEGAMALL, HIFUMII,
	MORNING, NOON, EVENING, NIGHT)

FLAT_OUT, RACE_PACE, SHOWROOM, PHOTO_FINISH = 0, 1, 2, 3
STEP_NAMES = ['FLAT OUT', 'RACE PACE', 'SHOWROOM', 'PHOTO FINISH']
RES_720, RES_540 = 2, 4

ONE_LAP = {'WIPEOUT_REPLAY_AFTER_LAPS': 1}


def step(v, **more):
	return dict({'WIPEOUT_VISUALS': v}, **more)


AT_540 = {'WIPEOUT_VISUALS': FLAT_OUT, 'WIPEOUT_OUTPUT_RES': RES_540}

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env).
SEGMENTS = [
	('Karbonis V',    KARBONIS,     MORNING, PHANTOM, 'weapons', CINE,    WO1, AG,      WO1, {}),
	('Silverstream',  SILVERSTREAM, MORNING, RAPIER,  'replay',  CINE,    XL,  PIRANHA, XL,  ONE_LAP),
	('Altima VII',    ALTIMA,       NIGHT,   PHANTOM, 'replay',  CINE,    WO1, QIREX,   WO1, ONE_LAP),
	('Hi-Fumii',      HIFUMII,      EVENING, VENOM,   'zone',    RAINBOW, WO3, ASSEGAI, WO3, {}),
	('Korodera',      KORODERA,     NOON,    RAPIER,  'weapons', CINE,    XL,  FEISAR,  XL,  dict(AT_540, WIPEOUT_STORM=8)),
	('Sagarmatha',    SAGARMATHA,   EVENING, PHANTOM, 'replay',  CINE,    WO3, ICARAS,  XL,  step(SHOWROOM, **ONE_LAP)),
	('Odessa Keys',   ODESSA,       NIGHT,   PHANTOM, 'replay',  RAINBOW, XL,  PIRANHA, XL,  ONE_LAP),
	('Arridos IV',    ARRIDOS,      EVENING, RAPIER,  'weapons', CINE,    WO1, AURICOM, WO1, step(SHOWROOM)),
	('Terramax',      TERRAMAX,     NOON,    VENOM,   'zen',     CINE,    WO3, GOTEKI,  WO3, step(PHOTO_FINISH)),
	("Gare d'Europa", GARE,         NIGHT,   PHANTOM, 'replay',  CINE,    WO1, QIREX,   XL,  ONE_LAP),
	('Porto Kora',    PORTO,        NOON,    PHANTOM, 'weapons', CINE,    WO3, PIRANHA, WO3, {}),
	('Vostok Island', VOSTOK,       NIGHT,   PHANTOM, 'replay',  STD,     XL,  PIRANHA, XL,  ONE_LAP),
	('Firestar',      FIRESTAR,     EVENING, VENOM,   'weapons', CINE,    XL,  FEISAR,  XL,  dict(AT_540)),
	('Silverstream',  SILVERSTREAM, NIGHT,   RAPIER,  'zen',     CINE,    XL,  PIRANHA, XL,  {}),
	('Mega Mall',     MEGAMALL,     NIGHT,   PHANTOM, 'replay',  RAINBOW, WO3, ICARAS,  WO3, ONE_LAP),
	('Valparaiso',    VALPARAISO,   MORNING, RAPIER,  'weapons', CINE,    XL,  AG,      XL,  step(SHOWROOM)),
	('Karbonis V',    KARBONIS,     EVENING, PHANTOM, 'replay',  CINE,    XL,  PIRANHA, WO1, ONE_LAP),
	('Terramax',      TERRAMAX,     NIGHT,   PHANTOM, 'finale',  CINE,    WO3, PIRANHA, WO3, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE VISUALS REEL'
m.OUT_PREFIX = 'showcase-visuals-'
# 1280x720 at RACE PACE, FXAA, the 240 cap, no dynamic res.
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': RES_720, 'WIPEOUT_VISUALS': RACE_PACE, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0}
m.LAPS = 2
m.LIVE_WEAPONS = 95.0
m.LIVE_REPLAY = 45.0
m.LIVE_ZONE = 80.0
m.LIVE_ZEN = 80.0

_describe = m.describe


def describe(i, seg):
	text = _describe(i, seg)
	if seg[5] is None:
		text += '   ' + STEP_NAMES[seg[9].get('WIPEOUT_VISUALS', RACE_PACE)]
	text += '   540P' if seg[9].get('WIPEOUT_OUTPUT_RES') == RES_540 else '   720P'
	return text


m.describe = describe

if __name__ == '__main__':
	m.main()
