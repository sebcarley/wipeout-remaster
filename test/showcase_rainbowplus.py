#!/usr/bin/env python3
"""THE RAINBOW+ REEL: the vector look moving to the music.

The author, 11 Nov: "Can a rainbow mode+ vibe to the music? colours and glow pulsing
to the bps and waveform ... after a psychedelic techno experience". Every
segment is under RAINBOW+: the glow swells on each beat, the rainbow's bands
step forward along the track, the road's edges flash a ring of light down the
road, and the waveform being heard runs across the sky. Sound on - the point
is whether it lands dead on the beat. Open circuits, so the sky shows, and a
zone run, whose palettes now fade and deal RAINBOW+ in at zones 4 and 10.

	python3 test/showcase_rainbowplus.py              the reel, on the MSI
	python3 test/showcase_rainbowplus.py --list       the running order and its length
	python3 test/showcase_rainbowplus.py --only 3     one segment

Ctrl+C in the Terminal stops it. Logs go to showcase-rainbowplus-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (RAINBOW_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, SAGARMATHA, ODESSA, VOSTOK,
	PORTO, SAMPA, HIFUMII, STANZA, PMAR, NIGHT)

ONE_LAP = {'WIPEOUT_REPLAY_AFTER_LAPS': 1}

SEGMENTS = [
	('Terramax',       TERRAMAX,     NIGHT, PHANTOM, 'weapons', RAINBOW_PLUS, WO1, AG,      WO1, {}),
	('Porto Kora',     PORTO,        NIGHT, PHANTOM, 'replay',  RAINBOW_PLUS, WO3, PIRANHA, WO3, ONE_LAP),
	('Altima VII',     ALTIMA,       NIGHT, RAPIER,  'mayhem',  RAINBOW_PLUS, XL,  PIRANHA, XL,  {}),
	('Sampa Run',      SAMPA,        NIGHT, PHANTOM, 'zone',    RAINBOW_PLUS, WO3, GOTEKI,  WO3, {}),
	('Sagarmatha',     SAGARMATHA,   NIGHT, PHANTOM, 'replay',  RAINBOW_PLUS, XL,  QIREX,   XL,  ONE_LAP),
	('Stanza Inter',   STANZA,       NIGHT, RAPIER,  'zen',     RAINBOW_PLUS, WO3, ASSEGAI, WO3, {}),
	('Odessa Keys',    ODESSA,       NIGHT, PHANTOM, 'weapons', RAINBOW_PLUS, XL,  PIRANHA, XL,  {}),
	('Karbonis V',     KARBONIS,     NIGHT, PHANTOM, 'replay',  RAINBOW_PLUS, WO1, FEISAR,  WO1, ONE_LAP),
	('Porto Kora',     PORTO,        NIGHT, PHANTOM, 'finale',  RAINBOW_PLUS, WO3, PIRANHA, WO3, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE RAINBOW+ REEL'
m.OUT_PREFIX = 'showcase-rainbowplus-'
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0}
m.LAPS = 2
m.LIVE_WEAPONS = 80.0
m.LIVE_REPLAY = 45.0
m.LIVE_ZONE = 80.0
m.LIVE_ZEN = 70.0

if __name__ == '__main__':
	m.main()
