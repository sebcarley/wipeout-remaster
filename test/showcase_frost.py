#!/usr/bin/env python3
"""THE FROST REEL: the 540p reel with the new hull frost worked in.

The author, 9 Nov: "blend it into a new 540 showreel, with a few tracks at 720 for
fun". Silverstream and Sagarmatha appear three times each, in different light
and on different hulls, between the CINEMATIC and vector segments of the 540p
reel. Most segments are 960x540; four are 1280x720.

	python3 test/showcase_frost.py              the reel, on the MSI
	python3 test/showcase_frost.py --list       the running order and its length
	python3 test/showcase_frost.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_frost.py --only 9     one segment
	python3 test/showcase_frost.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-frost-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, RAINBOW, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, KORODERA, SILVERSTREAM, FIRESTAR,
	TALON, SAGARMATHA, GARE, ODESSA, VOSTOK, PORTO, MEGAMALL, HIFUMII, TERMINAL,
	MORNING, NOON, EVENING, NIGHT)

ARCADE, PERFORMANCE = 3, 2
SCALE_NAMES = {ARCADE: 'ARCADE', PERFORMANCE: 'PERFORMANCE'}
RES_720 = 2


def scale(row, **more):
	return dict({'WIPEOUT_RENDER_SCALE': row}, **more)


# One lap, then the director's replay of it.
ONE_LAP = {'WIPEOUT_REPLAY_AFTER_LAPS': 1}
A_REPLAY = scale(ARCADE, **ONE_LAP)
P_REPLAY = scale(PERFORMANCE, **ONE_LAP)
AT_720 = {'WIPEOUT_OUTPUT_RES': RES_720}

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env).
SEGMENTS = [
	('Silverstream',  SILVERSTREAM, EVENING, PHANTOM, 'replay',  CINE,    WO1, AG,      WO1, A_REPLAY),
	('Odessa Keys',   ODESSA,       NIGHT,   PHANTOM, 'replay',  RAINBOW, XL,  PIRANHA, XL,  ONE_LAP),
	('Sagarmatha',    SAGARMATHA,   MORNING, RAPIER,  'weapons', CINE,    XL,  QIREX,   XL,  scale(PERFORMANCE, **AT_720)),
	('Hi-Fumii',      HIFUMII,      EVENING, VENOM,   'zone',    RAINBOW, WO3, ASSEGAI, WO3, {}),
	('Karbonis V',    KARBONIS,     MORNING, PHANTOM, 'weapons', CINE,    XL,  PIRANHA, WO1, scale(PERFORMANCE, **AT_720)),
	('Silverstream',  SILVERSTREAM, NIGHT,   RAPIER,  'zen',     CINE,    XL,  PIRANHA, XL,  scale(ARCADE)),
	('Mega Mall',     MEGAMALL,     NIGHT,   PHANTOM, 'replay',  RAINBOW, WO3, ICARAS,  WO3, ONE_LAP),
	('Sagarmatha',    SAGARMATHA,   EVENING, PHANTOM, 'replay',  CINE,    WO3, ICARAS,  XL,  P_REPLAY),
	('Korodera',      KORODERA,     NIGHT,   RAPIER,  'replay',  CINE,    XL,  PIRANHA, XL,  dict(A_REPLAY, WIPEOUT_STORM=8)),
	('Vostok Island', VOSTOK,       NIGHT,   PHANTOM, 'replay',  RAINBOW, XL,  PIRANHA, XL,  ONE_LAP),
	("Gare d'Europa", GARE,         NIGHT,   PHANTOM, 'replay',  CINE,    WO1, QIREX,   XL,  dict(P_REPLAY, **AT_720)),
	('Firestar',      FIRESTAR,     EVENING, VENOM,   'weapons', CINE,    XL,  FEISAR,  XL,  scale(PERFORMANCE)),
	('Silverstream',  SILVERSTREAM, NOON,    PHANTOM, 'weapons', CINE,    WO3, GOTEKI,  WO3, scale(ARCADE)),
	('Terminal',      TERMINAL,     NIGHT,   PHANTOM, 'replay',  RAINBOW, WO3, ASSEGAI, XL,  ONE_LAP),
	('Altima VII',    ALTIMA,       NIGHT,   PHANTOM, 'replay',  CINE,    WO1, AG,      WO1, dict(P_REPLAY, **AT_720)),
	("Talon's Reach", TALON,        NIGHT,   PHANTOM, 'weapons', RAINBOW, WO3, PIRANHA, WO3, {}),
	('Sagarmatha',    SAGARMATHA,   NOON,    RAPIER,  'zone',    CINE,    WO1, AURICOM, WO1, scale(ARCADE)),
	('Porto Kora',    PORTO,        NIGHT,   PHANTOM, 'replay',  RAINBOW, WO3, PIRANHA, WO3, ONE_LAP),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE FROST REEL'
m.OUT_PREFIX = 'showcase-frost-'
# 960x540 at 240 Hz, FXAA, no dynamic res: the 240 HZ OLED profile.
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 4, 'WIPEOUT_RENDER_SCALE': ARCADE, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0}
m.LAPS = 2
# The laps as a guess; they only space the camera changes and set the estimate.
m.LIVE_WEAPONS = 95.0
m.LIVE_REPLAY = 45.0
m.LIVE_ZONE = 80.0
m.LIVE_ZEN = 80.0

_describe = m.describe


def describe(i, seg):
	text = _describe(i, seg)
	row = seg[9].get('WIPEOUT_RENDER_SCALE')
	if row in SCALE_NAMES:
		text += '   ' + SCALE_NAMES[row]
	if seg[9].get('WIPEOUT_OUTPUT_RES') == RES_720:
		text += '   720P'
	return text


m.describe = describe

if __name__ == '__main__':
	m.main()
