#!/usr/bin/env python3
"""THE RAINBOW++ RACES REEL: whole races and whole replays, mostly PHANTOM.

The author, 23 Nov, after the RAINBOW++ lights reel: "no labels on the top of the
screen, full races and replays. more phantom races. no pause menus." Ten
segments, about 35 minutes: six races run to the line (fireworks and the
podium after each) and four races run to the line and then replayed whole.
Nine of the ten are PHANTOM. All but Korodera's storm are under RAINBOW++,
each to a track chosen for its drops; the desk lights follow throughout
(LightSwitch running, "Let games control the lights" ticked). PLACE MARKERS
on; no captions, no FPS counter, no pauses. 1280x720 at a 240 cap on the MSI, PILOT+ flying.

	python3 test/showcase_rainbowpp_races.py              the reel, on the MSI
	python3 test/showcase_rainbowpp_races.py --list       the running order and its length
	python3 test/showcase_rainbowpp_races.py --from 4     start at segment 4 (after a stop)

Ctrl+C in the Terminal stops it. Logs go to showcase-rainbowpp-races-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_lights as L
from showcase_lights import m, both, live, tune
from showcase_mixup import (CINE, RAINBOW_PLUS_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, QIREX, FEISAR, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, KARBONIS, KORODERA, VALPARAISO, GARE, ODESSA, PORTO, STANZA, MEGAMALL, ASSEGAI, NIGHT)

P = RAINBOW_PLUS_PLUS
# PHANTOM's PILOT+ chases its place harder (the proof reel's setting).
FAST = {'WIPEOUT_PILOT_CHASE': 0.5}
MAYHEM = {'WIPEOUT_MAYHEM': 1}
WIN = {'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_AI_DIFFICULTY': 0}

# A `_live` here is only the race's expected length: it spaces the view
# changes and the estimate. Every race runs to the line.
SEGMENTS = [
	('Valparaiso',    VALPARAISO, NIGHT, PHANTOM, 'replay', P,    XL,  PIRANHA, XL,
		both(FAST, live(115.0), tune('TENTATIVE'))),
	('Karbonis V',    KARBONIS,   NIGHT, PHANTOM, 'finale', P,    WO3, ICARAS,  WO3,
		both(FAST, MAYHEM, live(120.0), tune('WIPEOUT 3 TRACK 5'))),
	("Gare d'Europa", GARE,       NIGHT, PHANTOM, 'replay', P,    WO3, GOTEKI,  XL,
		both(FAST, live(115.0), tune('LANDMASS'))),
	('Arridos IV',    ARRIDOS,    NIGHT, VENOM,   'finale', P,    WO1, FEISAR,  WO1,
		both(live(150.0), tune('COLD COMFORT'))),
	('Stanza Inter',  STANZA,     NIGHT, PHANTOM, 'finale', P,    WO3, GOTEKI,  WO3,
		both(FAST, MAYHEM, live(120.0), tune('TRANCEVAAL'))),
	('Odessa Keys',   ODESSA,     NIGHT, PHANTOM, 'replay', P,    XL,  QIREX,   XL,
		both(FAST, live(115.0), tune('FIRESTARTER'))),
	('Korodera',      KORODERA,   NIGHT, PHANTOM, 'finale', CINE, WO1, AG,      WO1,
		both(FAST, live(120.0), {'WIPEOUT_STORM': 10})),
	('Mega Mall',     MEGAMALL,   NIGHT, PHANTOM, 'finale', P,    WO3, ASSEGAI, WO3,
		both(FAST, live(120.0), tune('WIPEOUT 3 TRACK 6'))),
	('Altima VII',    ALTIMA,     NIGHT, PHANTOM, 'replay', P,    XL,  AG,      XL,
		both(FAST, live(115.0), tune('DOH T'))),
	('Porto Kora',    PORTO,      NIGHT, PHANTOM, 'finale', P,    WO3, PIRANHA, WO3,
		both(FAST, WIN, live(120.0), tune('AFRO RIDE'))),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE RAINBOW++ RACES REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-rainbowpp-races-'
# No FPS counter either: nothing written across the top of the screen.
m.EXTRA_ENV = dict(L.m.EXTRA_ENV, WIPEOUT_PLACE_MARKERS=1, WIPEOUT_DRAW_STATS=0)
m.KINDS = dict(m.KINDS, finale='a whole race to the line, fireworks, the podium',
	replay='a whole race, then its whole replay')
# Replays come after three laps, the whole race; races end at the line.
m.LAPS = 3
m.FINALE_HOLD = 25.0

if __name__ == '__main__':
	m.main()
