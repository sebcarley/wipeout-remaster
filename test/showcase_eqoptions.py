#!/usr/bin/env python3
"""THE RAINBOW+ HORIZON OPTIONS REEL: four horizons, for the author to pick from.

The author, 13 Nov: "have a rethink on the horizon waveform/eq, and present two or
three tasteful options", then "do an options showreel and i'll pick one or
multiple options for inclusion in release". Every segment is RAINBOW+ at
night; the only thing that changes is the horizon (WIPEOUT_VIBE_EQ):

	A  RACK         the LED rack unit, its peaks rebalanced (red is earned)
	B  RACK + SKY   the rack with its reflection rising into the sky
	C  LINES        spectrum lines in the rainbow, their glow running up
	D  SCOPE        the waveform as one trace round the horizon, mirrored above

Each is shown twice - Altima VII, then Porto Kora - a minute at a time. The
Terminal names the option as each segment starts. Sound on.

	python3 test/showcase_eqoptions.py              the reel, on the MSI
	python3 test/showcase_eqoptions.py --list       the running order
	python3 test/showcase_eqoptions.py --only 3     one segment
	python3 test/showcase_eqoptions.py --laptop --mute   a dry run

Ctrl+C in the Terminal stops it. Logs go to showcase-eqoptions-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (RAINBOW_PLUS, WO1, WO3, PHANTOM, RAPIER,
	AG, PIRANHA, ALTIMA, PORTO, NIGHT)

OPTIONS = [('A rack', 0), ('B rack+sky', 1), ('C lines', 2), ('D scope', 3)]

SEGMENTS = []
for where, cls, game, team, place in ((ALTIMA, RAPIER, WO1, AG, 'Alt'), (PORTO, PHANTOM, WO3, PIRANHA, 'Porto')):
	for name, style in OPTIONS:
		SEGMENTS.append(('%s %s' % (name, place), where, NIGHT, cls, 'weapons', RAINBOW_PLUS,
			game, team, game, {'WIPEOUT_VIBE_EQ': style}))

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE RAINBOW+ HORIZON OPTIONS REEL'
m.OUT_PREFIX = 'showcase-eqoptions-'
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0}
m.LAPS = 0
m.LIVE_WEAPONS = 60.0

if __name__ == '__main__':
	m.main()
