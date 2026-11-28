#!/usr/bin/env python3
"""THE SHADOW REEL: the ship's shadow anchored to the road, old against new.

The author, 28 Nov: "make a short showreel of this for the MSI". The ship's shadow
used to stray at speed over bumps and changes in height; its caster is now
held a fixed height over the road the hover reads (CLAUDE.md, THE SHIP'S
SHADOW IS ANCHORED TO THE ROAD).

Eight segments, about six minutes, 1280x720 at a 240 cap on the MSI,
fullscreen, CINEMATIC, RAPIER, flown by PILOT+ in the chase view. Each is
captioned.

	OLD / NEW   1-6: the same ship alone from the same grid, the same flight
	            twice - first with the old smoothed shadow, then the new one -
	            on Odessa Keys at noon, Porto Kora at evening and Arridos at
	            evening (a low sun exaggerates any error).
	RACES       7-8: the new shadow in a field, Altima by morning and Mega
	            Mall at noon.

	python3 test/showcase_shadow.py              the reel, on the MSI
	python3 test/showcase_shadow.py --list       the running order and its length
	python3 test/showcase_shadow.py --from 3     start at segment 3 (after a stop)
	python3 test/showcase_shadow.py --only 2     one segment
	python3 test/showcase_shadow.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-shadow-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, WO1, XL, WO3, RAPIER,
	AG, QIREX, FEISAR, GOTEKI, PIRANHA,
	ALTIMA, ARRIDOS, ODESSA, PORTO, MEGAMALL,
	MORNING, NOON, EVENING)


def cap(text, env=None):
	return dict(env or {}, WIPEOUT_CAPTION=text, WIPEOUT_CAPTION_PLAIN=1)


# Alone from the grid in the chase view, nothing fired, the honest ship: the
# two runs of a pair fly the same path, so only the shadow differs.
SOLO = {'WIPEOUT_RACE_TYPE': 2, 'WIPEOUT_KEYS': 'go+0.5:view', 'WIPEOUT_FIRE_AT': '',
	'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_PILOT_CHASE': 0, '_live': 40.0}
OLD = dict(SOLO, WIPEOUT_SHADOW_SMOOTH=1)
NEW = dict(SOLO, WIPEOUT_SHADOW_SMOOTH=2)
RACE = {'WIPEOUT_KEYS': 'go+0.5:view'}

SEGMENTS = [
	('Odessa Keys',  ODESSA,   NOON,    RAPIER, 'weapons', CINE, XL,  QIREX,   XL,  cap('1 OF 2: THE OLD SHADOW', OLD)),
	('Odessa Keys',  ODESSA,   NOON,    RAPIER, 'weapons', CINE, XL,  QIREX,   XL,  cap('2 OF 2: THE NEW SHADOW. HELD TO THE ROAD', NEW)),
	('Porto Kora',   PORTO,    EVENING, RAPIER, 'weapons', CINE, WO3, GOTEKI,  WO3, cap('1 OF 2: THE OLD SHADOW. LOW SUN', OLD)),
	('Porto Kora',   PORTO,    EVENING, RAPIER, 'weapons', CINE, WO3, GOTEKI,  WO3, cap('2 OF 2: THE NEW SHADOW. LOW SUN', NEW)),
	('Arridos IV',   ARRIDOS,  EVENING, RAPIER, 'weapons', CINE, WO1, FEISAR,  WO1, cap('1 OF 2: THE OLD SHADOW. LOW SUN', OLD)),
	('Arridos IV',   ARRIDOS,  EVENING, RAPIER, 'weapons', CINE, WO1, FEISAR,  WO1, cap('2 OF 2: THE NEW SHADOW. LOW SUN', NEW)),
	('Altima VII',   ALTIMA,   MORNING, RAPIER, 'weapons', CINE, WO1, AG,      WO1, cap('THE NEW SHADOW IN A RACE', RACE)),
	('Mega Mall',    MEGAMALL, NOON,    RAPIER, 'weapons', CINE, WO3, PIRANHA, WO3, cap('THE NEW SHADOW IN A RACE', RACE)),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE SHADOW REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-shadow-'
m.EXTRA_ENV = {
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0,
}
m.LAPS = 0
m.LIVE_WEAPONS = 45.0

if __name__ == '__main__':
	m.main()
