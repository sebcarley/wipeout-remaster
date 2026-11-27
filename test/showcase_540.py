#!/usr/bin/env python3
"""THE 540P REEL: the game played for frame rate.

The author, 9 Nov: "arcade through to performance, and vector modes, with plenty of
replays and rainbows. all at the 540p to give us best fps ... couple laps, or
lap and a half". Every segment is 960x540 fullscreen on the MSI: the CINEMATIC
ones alternate RENDER SCALE ARCADE and PERFORMANCE, the rest are the vector
look, mostly RAINBOW. Replays race one lap and then replay it; everything else
races two.

The same machinery as test/showcase_mixup.py (real time, FPS on screen, sound
on, PRO autopilot, the Release binary).

	python3 test/showcase_540.py              the reel, on the MSI
	python3 test/showcase_540.py --list       the running order and its length
	python3 test/showcase_540.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_540.py --only 9     one segment
	python3 test/showcase_540.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-540-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, RAINBOW, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR,
	TALON, GARE, VOSTOK, SPILSKINANKE, VALPARAISO, PORTO, HIFUMII, STANZA, TERMINAL, MANOR,
	MORNING, NOON, EVENING, NIGHT)

ARCADE, PERFORMANCE = 3, 2
SCALE_NAMES = {ARCADE: 'ARCADE', PERFORMANCE: 'PERFORMANCE'}


def scale(row, **more):
	return dict({'WIPEOUT_RENDER_SCALE': row}, **more)


# One lap, then the director's replay of it.
ONE_LAP = {'WIPEOUT_REPLAY_AFTER_LAPS': 1}
A_REPLAY = scale(ARCADE, **ONE_LAP)
P_REPLAY = scale(PERFORMANCE, **ONE_LAP)

# (name, circuit, sun, class, kind, look, ship game, ship team, weapons + HUD
#  game, extra env).
SEGMENTS = [
	('Terramax',      TERRAMAX,     NOON,    PHANTOM, 'replay',  CINE,    WO3, PIRANHA, WO3, A_REPLAY),
	('Valparaiso',    VALPARAISO,   NIGHT,   RAPIER,  'replay',  RAINBOW, WO3, ICARAS,  WO3, ONE_LAP),
	('Karbonis V',    KARBONIS,     MORNING, PHANTOM, 'weapons', CINE,    XL,  PIRANHA, WO1, scale(PERFORMANCE)),
	('Stanza Inter',  STANZA,       NIGHT,   VENOM,   'zone',    STD,     WO3, ASSEGAI, WO3, {}),
	("Gare d'Europa", GARE,         NIGHT,   PHANTOM, 'replay',  CINE,    WO1, QIREX,   XL,  P_REPLAY),
	('Vostok Island', VOSTOK,       NIGHT,   PHANTOM, 'replay',  RAINBOW, XL,  PIRANHA, XL,  ONE_LAP),
	('Silverstream',  SILVERSTREAM, NIGHT,   RAPIER,  'zen',     CINE,    WO1, AURICOM, WO1, scale(ARCADE)),
	('Hi-Fumii',      HIFUMII,      EVENING, PHANTOM, 'mayhem',  RAINBOW, WO3, ICARAS,  WO3, {}),
	('Korodera',      KORODERA,     NIGHT,   RAPIER,  'replay',  CINE,    XL,  PIRANHA, XL,  dict(A_REPLAY, WIPEOUT_STORM=8)),
	('Arridos IV',    ARRIDOS,      NOON,    PHANTOM, 'replay',  STD,     WO1, AG,      WO1, ONE_LAP),
	('Firestar',      FIRESTAR,     EVENING, VENOM,   'weapons', CINE,    XL,  FEISAR,  XL,  scale(PERFORMANCE)),
	('Terminal',      TERMINAL,     NIGHT,   PHANTOM, 'replay',  RAINBOW, WO3, ASSEGAI, XL,  ONE_LAP),
	('Altima VII',    ALTIMA,       NIGHT,   PHANTOM, 'replay',  CINE,    WO1, AG,      WO1, P_REPLAY),
	('Manor Top',     MANOR,        NOON,    RAPIER,  'zone',    CINE,    WO3, GOTEKI,  WO3, scale(ARCADE)),
	("Talon's Reach", TALON,        NIGHT,   PHANTOM, 'weapons', RAINBOW, WO3, PIRANHA, WO3, {}),
	('Spilskinanke',  SPILSKINANKE, EVENING, PHANTOM, 'replay',  CINE,    WO1, QIREX,   XL,  A_REPLAY),
	('Porto Kora',    PORTO,        NIGHT,   PHANTOM, 'replay',  RAINBOW, WO3, PIRANHA, WO3, ONE_LAP),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE 540P REEL'
m.OUT_PREFIX = 'showcase-540-'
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
	return text + ('   ' + SCALE_NAMES[row] if row in SCALE_NAMES else '')


m.describe = describe

if __name__ == '__main__':
	m.main()
