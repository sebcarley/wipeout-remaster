#!/usr/bin/env python3
"""THE RAINBOW++ REEL: the vector look in neon, ultraviolet and music.

The author, 17 Nov: "Suggest beautiful enhancements to Rainbow+ Vector mode. UV
glowing and Neon musical effects FTW", then "let's call it rainbow++ in game"
(RAINBOW_PLUS_PLUS.md). Every segment is under RAINBOW++: the ships in their
teams' neon, each casting its glow on the track; lines as neon tubes over a
blacklight violet; the studs back as a rainbow of their own; the spectrum lit
on the road's rungs ahead; tunnel rings chasing away to the beat; the 2097 and
WipEout 3 ships' trails swelling with the music; on the horizon a synthwave
sun, a murmuration of drones in tubes and spirals over the longest straights,
the landmarks and a city's blocks lit by band and the hills heaving with the
bass; in a breakdown the whole look falls to a dim ultraviolet and the sun
sinks, and on the drop a shockwave runs out down the road. Each segment plays
a track chosen for a drop inside it (the times are where it lands, from the
analysis's survey, a few tenths either way). Valparaiso, Karbonis and Porto
Kora (and Hi-Fumii) have PHOSPHOR TRAILS on at SHIPS (the hulls and weapons only leave an
afterglow) - a menu row of its own, off by default - so it can be judged
against the rest. The ship is flown by the PILOT autopilot, on its own physics. Sound on - the point is whether it
lands on the beat.

	python3 test/showcase_rainbowplusplus.py              the reel, on the MSI
	python3 test/showcase_rainbowplusplus.py --list       the running order and its length
	python3 test/showcase_rainbowplusplus.py --only 3     one segment

Ctrl+C in the Terminal stops it. Logs go to showcase-rainbowplusplus-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (RAINBOW_PLUS_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, VALPARAISO, GARE, ODESSA, PORTO, NIGHT,
	TALON, MEGAMALL, HIFUMII, STANZA, SAMPA)

ONE_LAP = {'WIPEOUT_REPLAY_AFTER_LAPS': 1}
P = RAINBOW_PLUS_PLUS

TRAILS = {'WIPEOUT_RPP_PERSIST': 1}

def track(name):
	return {'WIPEOUT_MUSIC': name}

SEGMENTS = [
	# The mine's rings and the start straight's ladder; WipEout's own ships.
	# Drops near GO+10 and GO+42.
	('Arridos IV',     ARRIDOS,      NIGHT, VENOM,   'weapons', P, WO1, FEISAR,  WO1, track('COLD COMFORT')),
	# 2097's ships: their trails swell with the music. A drop near GO+24,
	# another at GO+41; the phosphor trails on.
	('Valparaiso',     VALPARAISO,   NIGHT, RAPIER,  'replay',  P, XL,  PIRANHA, XL,  {**ONE_LAP, **track('TENTATIVE'), **TRAILS}),
	# WipEout 3's ships, every ship firing, a long tunnel. Drops near GO+40
	# and GO+68; the phosphor trails on.
	('Karbonis V',     KARBONIS,     NIGHT, PHANTOM, 'mayhem',  P, WO3, ICARAS,  WO3, {**track('WIPEOUT 3 TRACK 5'), **TRAILS}),
	# WipEout 3's mall: long halls, its signs traced. Drops near GO+5 and GO+31.
	('Mega Mall',      MEGAMALL,     NIGHT, RAPIER,  'weapons', P, WO3, ASSEGAI, WO3, track('WIPEOUT 3 TRACK 6')),
	# A zone run: the palettes still deal and fade, and every one keeps
	# RAINBOW++. A drop at GO+3 and another near GO+66.
	('Altima VII',     ALTIMA,       NIGHT, RAPIER,  'zone',    P, XL,  AG,      XL,  track('DOH T')),
	# INDOORS: 2097's Talon's Reach, where the drones fly as ribbons under the
	# roof. Drops near GO+8 and GO+40.
	("Talon's Reach",  TALON,        NIGHT, VENOM,   'weapons', P, XL,  FEISAR,  XL,  track('MESSIJ')),
	# The station's tunnels in a replay. A drop near GO+31.
	("Gare d'Europa",  GARE,         NIGHT, PHANTOM, 'replay',  P, WO3, GOTEKI,  XL,  {**ONE_LAP, **track('LANDMASS')}),
	# WipEout 3's Hi-Fumii in a replay. A drop near GO+24.
	('Hi-Fumii',       HIFUMII,      NIGHT, RAPIER,  'replay',  P, WO3, ICARAS,  WO3, {**ONE_LAP, **track('WIPEOUT 3 TRACK 10'), **TRAILS}),
	# A harbour city: its blocks light by band, the sun stands on its most open
	# bearing, and the drones fly over its longest straights. Drops near GO+9
	# and GO+74.
	('Odessa Keys',    ODESSA,       NIGHT, RAPIER,  'weapons', P, XL,  QIREX,   XL,  track('FIRESTARTER')),
	# Stanza Inter's streets, every ship firing. Drops near GO+15 and GO+84.
	('Stanza Inter',   STANZA,       NIGHT, PHANTOM, 'mayhem',  P, WO3, GOTEKI,  WO3, track('TRANCEVAAL')),
	# The director filming: the studs and the ladder from outside the ship.
	# A drop near GO+25.
	('Terramax',       TERRAMAX,     NIGHT, VENOM,   'zen',     P, WO1, QIREX,   WO1, track('CARDINAL DANCER')),
	# Sampa Run, the director filming. A drop near GO+9.
	('Sampa Run',      SAMPA,        NIGHT, RAPIER,  'zen',     P, WO3, AG,      WO3, track('LOOPS OF FURY')),
	# A drop near GO+15; the phosphor trails on.
	('Porto Kora',     PORTO,        NIGHT, PHANTOM, 'finale',  P, WO3, PIRANHA, WO3, {**track('AFRO RIDE'), **TRAILS}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE RAINBOW++ REEL'
m.OUT_PREFIX = 'showcase-rainbowplusplus-'
# Flown by PILOT+ (PILOT_PLUS.md, 18 Nov): the player's own ship on its own
# physics - stick, airbrakes, walls - not the rivals' path, driven hard enough
# to race MEDIUM rivals (the PILOT before it needed EASY).
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0,
	'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_AI_DIFFICULTY': 1}
m.LAPS = 2
m.LIVE_WEAPONS = 80.0
m.LIVE_REPLAY = 45.0
m.LIVE_ZONE = 80.0
m.LIVE_ZEN = 70.0

if __name__ == '__main__':
	m.main()
