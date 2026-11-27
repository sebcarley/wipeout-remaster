#!/usr/bin/env python3
"""THE VECTOR REEL: fifteen minutes of races and replays under the vector look.

The author, 25 Nov: "publish a vector showreel. no dry runs. 15 minutes races and
replays". Every palette (phosphor, amber, ice, RAINBOW, RAINBOW+, RAINBOW++),
all three games' ships and rules, races with the field armed and races then
their replays; flown by PILOT+ against MEDIUM rivals, at 1280x720 and 240 Hz
on the MSI, sound on, the desk lights on (LightSwitch, "Let games control the
lights") - the MacBook's own keyboard backlight now follows the brightest lamp.

	python3 test/showcase_vector.py              the reel, on the MSI
	python3 test/showcase_vector.py --list       the running order and its length
	python3 test/showcase_vector.py --only 3     one segment

Ctrl+C in the Terminal stops it. Logs go to showcase-vector-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (STD, RAINBOW, RAINBOW_PLUS, RAINBOW_PLUS_PLUS, WO1, XL, WO3,
	VENOM, RAPIER, PHANTOM, AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, SILVERSTREAM, VALPARAISO, GARE, TALON, VOSTOK,
	PORTO, MEGAMALL, MANOR, NIGHT)

SEGMENTS = [
	('Arridos IV',     ARRIDOS,      NIGHT, VENOM,   'weapons', STD,               WO1, FEISAR,  WO1, {}),
	('Valparaiso',     VALPARAISO,   NIGHT, RAPIER,  'replay',  RAINBOW_PLUS_PLUS, XL,  PIRANHA, XL,  {}),
	('Mega Mall',      MEGAMALL,     NIGHT, RAPIER,  'weapons', STD,               WO3, ASSEGAI, WO3, {}),
	('Altima VII',     ALTIMA,       NIGHT, PHANTOM, 'replay',  RAINBOW_PLUS,      WO3, ICARAS,  WO3, {}),
	("Talon's Reach",  TALON,        NIGHT, VENOM,   'weapons', RAINBOW,           XL,  QIREX,   XL,  {}),
	('Karbonis V',     KARBONIS,     NIGHT, PHANTOM, 'replay',  STD,               WO1, AG,      WO1, {}),
	('Vostok Island',  VOSTOK,       NIGHT, RAPIER,  'weapons', RAINBOW_PLUS_PLUS, XL,  AURICOM, XL,  {}),
	('Porto Kora',     PORTO,        NIGHT, VENOM,   'replay',  RAINBOW,           WO3, GOTEKI,  WO3, {}),
	('Silverstream',   SILVERSTREAM, NIGHT, RAPIER,  'weapons', RAINBOW_PLUS,      WO1, AURICOM, WO1, {}),
	('Terramax',       TERRAMAX,     NIGHT, PHANTOM, 'replay',  RAINBOW_PLUS_PLUS, WO3, PIRANHA, WO3, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE VECTOR REEL'
m.OUT_PREFIX = 'showcase-vector-'
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0,
	'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_LIGHTS': 1}
m.LAPS = 2
m.LIVE_WEAPONS = 60.0
m.LIVE_REPLAY = 40.0

if __name__ == '__main__':
	m.main()
