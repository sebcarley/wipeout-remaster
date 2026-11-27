#!/usr/bin/env python3
"""THE RIVALS REEL: the PILOT and rivals that fly real ships, Venom to Phantom.

The author, 20 Nov: "a race and replay showreel showing off the new pilot and rival
pilot, from venom through to phantom. msi, markers on, cinematic & rainbow++
set for aiming for 100+fps, no dry runs, 30-40 minute reel. no mayhem."

Every race has RIVAL FLYING on PILOT (PILOT_DIFFICULTY.md): the five rivals
nearest you fly real ships on PILOT+ - braking into bends, sliding, now and
then running wide - and the rest ride their paths at the pace their own
flying has earned. Your ship is flown by PILOT+ (its dial chasing where the
race wants it), held in fourth so the field is round it. Most segments are a
race and then the director's replay of it, where the rivals are seen from
outside; two are plain races; the last is a Phantom finale to the line.

Venom at MEDIUM, Rapier at MEDIUM then HARD, Phantom at HARD. CINEMATIC and
RAINBOW++ alternate. Place markers on. 1280x720 at RACE PACE with FXAA - the
setting that measured 131-167 fps on the MSI - and the FPS counter shown.

	python3 test/showcase_rivals.py              the reel, on the MSI
	python3 test/showcase_rivals.py --list       the running order and its length
	python3 test/showcase_rivals.py --from 7     start at segment 7

Ctrl+C in the Terminal stops it. Logs go to showcase-rivals-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (RAINBOW_PLUS_PLUS, CINE, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, KORODERA, VALPARAISO, GARE, ODESSA, VOSTOK,
	SAGARMATHA, TALON, PORTO, MEGAMALL, HIFUMII, STANZA, SAMPA,
	MORNING, NOON, EVENING, NIGHT)

P = RAINBOW_PLUS_PLUS
HARD = {'WIPEOUT_AI_DIFFICULTY': 2}

SEGMENTS = [
	# VENOM, MEDIUM.
	('Arridos IV',     ARRIDOS,      MORNING, VENOM,   'replay',  CINE, WO1, FEISAR,  WO1, {}),
	('Altima VII',     ALTIMA,       NIGHT,   VENOM,   'replay',  P,    WO1, AG,      WO1, {}),
	('Valparaiso',     VALPARAISO,   NOON,    VENOM,   'replay',  CINE, XL,  PIRANHA, XL,  {}),
	('Karbonis V',     KARBONIS,     MORNING, VENOM,   'weapons', CINE, WO3, ASSEGAI, WO1, {}),
	('Terramax',       TERRAMAX,     NIGHT,   VENOM,   'replay',  P,    WO1, QIREX,   WO1, {}),
	# RAPIER, MEDIUM then HARD.
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  'replay',  CINE, XL,  QIREX,   XL,  {}),
	('Hi-Fumii',       HIFUMII,      NIGHT,   RAPIER,  'replay',  P,    WO3, ICARAS,  WO3, {}),
	('Sagarmatha',     SAGARMATHA,   MORNING, RAPIER,  'replay',  CINE, XL,  FEISAR,  XL,  {}),
	('Korodera',       KORODERA,     NOON,    RAPIER,  'replay',  CINE, WO1, AURICOM, WO1, {}),
	('Mega Mall',      MEGAMALL,     NIGHT,   RAPIER,  'weapons', P,    WO3, GOTEKI,  WO3, HARD),
	('Odessa Keys',    ODESSA,       EVENING, RAPIER,  'replay',  CINE, XL,  AG,      XL,  HARD),
	# PHANTOM, HARD.
	('Stanza Inter',   STANZA,       EVENING, PHANTOM, 'replay',  CINE, WO3, PIRANHA, WO3, HARD),
	("Talon's Reach",  TALON,        NIGHT,   PHANTOM, 'replay',  P,    XL,  FEISAR,  XL,  HARD),
	('Vostok Island',  VOSTOK,       NIGHT,   PHANTOM, 'replay',  CINE, XL,  QIREX,   XL,  HARD),
	('Sampa Run',      SAMPA,        NIGHT,   PHANTOM, 'replay',  P,    WO3, AG,      WO3, HARD),
	('Porto Kora',     PORTO,        EVENING, PHANTOM, 'finale',  CINE, WO3, ICARAS,  WO3, HARD),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE RIVALS REEL'
m.OUT_PREFIX = 'showcase-rivals-'
m.EXTRA_ENV = {
	# 1280x720, RACE PACE, FXAA, no dynamic resolution: aimed at 100+ fps.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1, 'WIPEOUT_DYNAMIC_RES': 0,
	# RACE > RIVAL FLYING > PILOT, as the game sets it: the nearest five.
	'WIPEOUT_RIVAL_PILOT': 5,
	'WIPEOUT_PLACE_MARKERS': 1,
}
m.LIVE_WEAPONS = 70.0
m.LIVE_REPLAY = 50.0

if __name__ == '__main__':
	m.main()
