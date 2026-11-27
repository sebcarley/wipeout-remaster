#!/usr/bin/env python3
"""THE SLICK REEL: CINEMATIC at its new speed, mixed with RAINBOW++.

The author, 19 Nov: "a previous showreel mix of the new rainbow++ and the new
superslick speed we've gained in cinematic. about 60/40 cinematic/rainbow++,
with all the WO2097 and WO3 tracks represented."

Sixteen segments, about 27 minutes, fullscreen at 1920x1080 on the MSI, RACE
PACE, no frame cap, FPS counter on: every 2097 and WipEout 3 circuit once.
Ten under CINEMATIC (the lean scene pipelines, per-puff smoke and the
billboard cam's cull of 18-19 Nov), six under RAINBOW++ with a track chosen
for each. Races with the field armed, and five race-then-replay segments.
Flown by PILOT+.

	python3 test/showcase_slick.py              the reel, on the MSI
	python3 test/showcase_slick.py --list       the running order and its length
	python3 test/showcase_slick.py --from 5     start at segment 5 (after a stop)
	python3 test/showcase_slick.py --only 5     one segment
	python3 test/showcase_slick.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-slick-<date>/.
NOT DRY-RUN: only --list was run.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase import NOON
from showcase_mixup import (CINE, RAINBOW_PLUS_PLUS, XL, WO3, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	TALON, SAGARMATHA, VALPARAISO, PHENITIA, GARE, ODESSA, VOSTOK, SPILSKINANKE,
	PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR, MORNING, EVENING, NIGHT)

P = RAINBOW_PLUS_PLUS
TRAILS = {'WIPEOUT_RPP_PERSIST': 1}


def track(name):
	return {'WIPEOUT_MUSIC': name}


SEGMENTS = [
	('Valparaiso',     VALPARAISO,   NOON,    RAPIER,  'weapons', CINE, XL,  PIRANHA, XL,  {}),
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  'weapons', P,    XL,  FEISAR,  XL,  track('LANDMASS')),
	('Porto Kora',     PORTO,        NOON,    RAPIER,  'replay',  CINE, WO3, ICARAS,  WO3, {}),
	('Sagarmatha',     SAGARMATHA,   MORNING, RAPIER,  'weapons', CINE, XL,  AG,      XL,  {}),
	('Hi-Fumii',       HIFUMII,      NIGHT,   RAPIER,  'weapons', P,    WO3, GOTEKI,  WO3, {**track('WIPEOUT 3 TRACK 10'), **TRAILS}),
	('Phenitia Park',  PHENITIA,     EVENING, PHANTOM, 'replay',  CINE, XL,  QIREX,   XL,  {}),
	('Mega Mall',      MEGAMALL,     NOON,    RAPIER,  'weapons', CINE, WO3, ASSEGAI, WO3, {}),
	('Odessa Keys',    ODESSA,       NIGHT,   PHANTOM, 'weapons', P,    XL,  QIREX,   XL,  track('FIRESTARTER')),
	('Sampa Run',      SAMPA,        NIGHT,   RAPIER,  'replay',  CINE, WO3, AG,      WO3, {}),
	('Vostok Island',  VOSTOK,       NIGHT,   RAPIER,  'weapons', CINE, XL,  AURICOM, XL,  {}),
	('Stanza Inter',   STANZA,       NIGHT,   RAPIER,  'weapons', P,    WO3, GOTEKI,  WO3, track('TRANCEVAAL')),
	('Spilskinanke',   SPILSKINANKE, EVENING, PHANTOM, 'replay',  CINE, XL,  FEISAR,  XL,  {}),
	('Terminal',       TERMINAL,     NOON,    RAPIER,  'weapons', CINE, WO3, PIRANHA, WO3, {}),
	('Manor Top',      MANOR,        NIGHT,   RAPIER,  'weapons', P,    WO3, ICARAS,  WO3, {**track('AFRO RIDE'), **TRAILS}),
	("Talon's Reach",  TALON,        NIGHT,   RAPIER,  'replay',  CINE, XL,  PIRANHA, XL,  {}),
	('P-Mar Project',  PMAR,         NIGHT,   PHANTOM, 'weapons', P,    WO3, ASSEGAI, WO3, track('COLD COMFORT')),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE SLICK REEL'
m.OUT_PREFIX = 'showcase-slick-'
# 1920x1080, RACE PACE, uncapped, the FPS counter on: the speed is the subject.
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 1, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 0, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_PLACE_MARKERS': 1,
	'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_AI_DIFFICULTY': 1}
m.LAPS = 0
m.LIVE_WEAPONS = 75.0
m.LIVE_REPLAY = 45.0

if __name__ == '__main__':
	m.main()
