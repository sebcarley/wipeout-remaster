#!/usr/bin/env python3
"""THE VENOM+ REEL: the speed class between Venom and Rapier.

The author, 27 Nov: "make a showreel of venom+ for the MSI". VENOM+ has Rapier's
thrust and a top speed half way between Venom's and Rapier's, on Venom's
circuits (CLAUDE.md, THE VENOM+ CLASS).

Thirteen segments, 1280x720 at a 240 cap on the MSI, fullscreen, VISUALS at
RACE PACE, the ship flown by PILOT+. Each live stretch is captioned.

	THE THREE   1-3: the same ship alone from the same grid on Altima, in
	            the chase view, in VENOM, then VENOM+, then RAPIER - watch
	            the launch and the speed figure on the straight.
	RACES       4-12: VENOM+ on circuits of all three games, by day and at
	            night: races under fire, races with the director's replay, a
	            time trial the director films, a zone run, and two under the
	            vector look (BY CLASS gives VENOM+ the MAGENTA palette).
	FINALE      13: three laps of Terramax at night to the line, fireworks.

	python3 test/showcase_venomplus.py              the reel, on the MSI
	python3 test/showcase_venomplus.py --list       the running order and its length
	python3 test/showcase_venomplus.py --from 4     start at segment 4 (after a stop)
	python3 test/showcase_venomplus.py --only 4     one segment
	python3 test/showcase_venomplus.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-venomplus-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, WO1, XL, WO3, VENOM, RAPIER, VENOM_PLUS,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, ARRIDOS, SILVERSTREAM, FIRESTAR, VALPARAISO, GARE, VOSTOK,
	PORTO, MANOR, STANZA,
	MORNING, NOON, EVENING, NIGHT)

VP = VENOM_PLUS


def cap(text, env=None):
	"""A segment's caption (the HUD's font: capitals, figures, full stop, colon, plus)."""
	return dict(env or {}, WIPEOUT_CAPTION=text, WIPEOUT_CAPTION_PLAIN=1)


# THE THREE: alone from the grid in the chase view, nothing fired, 45 s.
SOLO = {'WIPEOUT_RACE_TYPE': 2, 'WIPEOUT_KEYS': 'go+0.5:view', 'WIPEOUT_FIRE_AT': '',
	'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_PILOT_CHASE': 0, '_live': 45.0}

SEGMENTS = [
	# THE THREE CLASSES, the same ship from the same grid.
	('Altima VII',     ALTIMA,       NOON,    VENOM,  'weapons', CINE, WO1, AG,      WO1, cap('1 OF 3: VENOM', SOLO)),
	('Altima VII',     ALTIMA,       NOON,    VP,     'weapons', CINE, WO1, AG,      WO1, cap('2 OF 3: VENOM+. RAPIER THRUST. TOP SPEED BETWEEN', SOLO)),
	('Altima VII',     ALTIMA,       NOON,    RAPIER, 'weapons', CINE, WO1, AG,      WO1, cap('3 OF 3: RAPIER', SOLO)),
	# VENOM+ RACES.
	('Karbonis V',     KARBONIS,     MORNING, VP,     'replay',  CINE, WO1, FEISAR,  WO1, cap('VENOM+: RACE THEN REPLAY')),
	("Gare d'Europa",  GARE,         NIGHT,   VP,     'weapons', STD,  XL,  PIRANHA, XL,  cap('VENOM+ UNDER THE VECTOR LOOK: MAGENTA')),
	('Arridos IV',     ARRIDOS,      EVENING, VP,     'weapons', CINE, WO3, ICARAS,  WO1, cap('VENOM+: A RACE UNDER FIRE')),
	('Porto Kora',     PORTO,        NOON,    VP,     'replay',  CINE, WO3, GOTEKI,  WO3, cap('VENOM+: RACE THEN REPLAY')),
	('Silverstream',   SILVERSTREAM, NIGHT,   VP,     'zen',     CINE, WO1, AURICOM, WO1, {}),
	('Manor Top',      MANOR,        NIGHT,   VP,     'zone',    STD,  WO3, ASSEGAI, WO3, cap('VENOM+: A ZONE RUN')),
	('Valparaiso',     VALPARAISO,   MORNING, VP,     'weapons', CINE, XL,  QIREX,   XL,  cap('VENOM+: A RACE UNDER FIRE')),
	('Firestar',       FIRESTAR,     NOON,    VP,     'replay',  CINE, XL,  FEISAR,  XL,  cap('VENOM+: RACE THEN REPLAY')),
	('Vostok Island',  VOSTOK,       NIGHT,   VP,     'weapons', STD,  XL,  AG,      XL,  cap('VENOM+ UNDER THE VECTOR LOOK: MAGENTA')),
	# THE FINALE.
	('Terramax',       TERRAMAX,     NIGHT,   VP,     'finale',  CINE, WO3, PIRANHA, WO3, cap('VENOM+: THREE LAPS TO THE LINE')),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE VENOM+ REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-venomplus-'
m.EXTRA_ENV = {
	# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, no dynamic resolution.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1,
}
m.LAPS = 0
m.LIVE_WEAPONS = 66.0
m.LIVE_REPLAY = 45.0
m.LIVE_ZONE = 66.0
m.LIVE_ZEN = 66.0
# Three laps of Terramax in VENOM+, held in second (the dry run's figure).
m.FINALE_RACE_S = 110.0

if __name__ == '__main__':
	m.main()
