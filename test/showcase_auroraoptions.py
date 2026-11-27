#!/usr/bin/env python3
"""THE RAINBOW+ AURORA COMPARISON REEL: three skies over the spectrum lines.

The author, 14 Nov: "i'm not sure about the aurora ribbons. can you combine them
nicely with the C lines? just for the tracks that have aurora (altima,
silverstream) and do a comparison showreel". Every segment is RAINBOW+ at
night with the lines on the horizon; only the aurora changes
(WIPEOUT_VIBE_AURORA):

	A  RIBBONS   the three ribbons high in the sky (13 Nov)
	B  NONE      the lines alone
	C  CURTAIN   the aurora growing out of the lines' tops (the new default
	             on Altima and Silverstream)

Each is shown on Altima VII, then on Silverstream, a minute at a time. The
Terminal names the option as each segment starts. Sound on.

	python3 test/showcase_auroraoptions.py              the reel, on the MSI
	python3 test/showcase_auroraoptions.py --list       the running order
	python3 test/showcase_auroraoptions.py --only 3     one segment
	python3 test/showcase_auroraoptions.py --laptop --mute   a dry run

Ctrl+C in the Terminal stops it. Logs go to showcase-auroraoptions-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (RAINBOW_PLUS, WO1, RAPIER, PHANTOM, AG, FEISAR,
	ALTIMA, SILVERSTREAM, NIGHT)

OPTIONS = [('A ribbons', 1), ('B none', 0), ('C curtain', 2)]

SEGMENTS = []
for where, cls, team, place in ((ALTIMA, RAPIER, AG, 'Alt'), (SILVERSTREAM, PHANTOM, FEISAR, 'Silv')):
	for name, mode in OPTIONS:
		SEGMENTS.append(('%s %s' % (name, place), where, NIGHT, cls, 'weapons', RAINBOW_PLUS,
			WO1, team, WO1, {'WIPEOUT_VIBE_AURORA': mode, 'WIPEOUT_VIBE_EQ': 2}))

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE RAINBOW+ AURORA COMPARISON REEL'
m.OUT_PREFIX = 'showcase-auroraoptions-'
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0}
m.LAPS = 0
m.LIVE_WEAPONS = 60.0

if __name__ == '__main__':
	m.main()
