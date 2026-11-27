#!/usr/bin/env python3
"""THE VECTOR HUD REEL: the beam-drawn HUD and weapon bank of all three games.

The author, 14 Nov: "I'd like to see the HUD inc weapon bank from all three games in
a new showreel of vector rainbow, rainbow+ (inc aurora), zone, and a few
cinematic races all at 720 with ship markers."

Fifteen segments, about 26 minutes, at 1280x720 with PLACE MARKERS on and the
WEAPON BANK on: nine under the vector look and six CINEMATIC (60 / 40), turn
about, each game's weapons and HUD in both.

	RAINBOW    Arridos (WipEout's HUD), Gare d'Europa (2097's), Porto Kora
	           (WipEout 3's)
	RAINBOW+   to the music: Altima and Silverstream with the aurora ribbons
	           over the horizon, Sampa Run
	ZONE       three zone runs under the vector look, a palette a zone
	CINEMATIC  the recent weather and fixes: Korodera's rain (from the cockpit
	           for a stretch, the beads running off the screen), Karbonis'
	           blossom and mist, Silverstream's aurora through the blizzard,
	           Altima's aurora, crescent moon and headlamps, Firestar's blown
	           sand, Terramax's wet road at night

The vector HUD is AMBER (the Vector W8's orange display) or GREEN, turn
about, so each look is seen in both.

In every race the bank is worked on a script: three weapons taken, the
selection shifted right, right and left (the slide and the bump), then the
three fired, every twenty seconds. The view stays in the chase camera so the
place markers over the ships ahead are in shot; you are held in fourth.

	python3 test/showcase_vectorhud.py              the reel, on the MSI
	python3 test/showcase_vectorhud.py --list       the running order and its length
	python3 test/showcase_vectorhud.py --from 5     start at segment 5 (after a stop)
	python3 test/showcase_vectorhud.py --only 5     one segment
	python3 test/showcase_vectorhud.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-vectorhud-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase import NOON
from showcase_mixup import (CINE, RAINBOW, RAINBOW_PLUS, STD, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, KORODERA, SILVERSTREAM, FIRESTAR, GARE, ODESSA, VALPARAISO,
	PORTO, SAMPA, HIFUMII, STANZA, MANOR, MORNING, EVENING, NIGHT)

LIVE = 88.0

# The bank's three for each weapon set (weapon.h): rockets, missile and the
# e-bolt under WipEout's rules; rockets, missile and plasma under 2097's and
# WipEout 3's. Never two of a type, at most two premium.
BANK = {WO1: (3, 2, 5), XL: (3, 2, 12), WO3: (3, 2, 12)}


def bank_script(rules, live, first=4.0, every=20.0):
	"""WIPEOUT_FIRE_AT and WIPEOUT_KEYS for a race: take three, shift, fire three."""
	fires, keys = [], ['go+0.5:view']
	t = first
	a, b, c = BANK[rules]
	while t + 16.0 < live:
		fires += ['%.1f:-%d' % (t, a), '%.1f:-%d' % (t + 0.4, b), '%.1f:-%d' % (t + 0.8, c)]
		keys += ['go+%.1f:wnext' % (t + 4.0), 'go+%.1f:wnext' % (t + 6.0), 'go+%.1f:wprev' % (t + 8.0)]
		# After right, right, left the second is selected: fire it first.
		fires += ['%.1f:%d' % (t + 10.0, b), '%.1f:%d' % (t + 12.5, a), '%.1f:%d' % (t + 15.0, c)]
		t += every
	return {'WIPEOUT_FIRE_AT': ','.join(fires), 'WIPEOUT_KEYS': ','.join(keys)}


# VECTOR HUD (the author, 14 Nov: "sack white hud. add green hud and go 50/50 amber
# green in showreel"): AMBER - the Vector W8's orange display - or GREEN,
# turn about through the vector segments.
AMBER, GREEN = {'WIPEOUT_VECTOR_HUD': 0}, {'WIPEOUT_VECTOR_HUD': 1}


def race(rules, hud=None, cockpit=None, extra=None):
	"""A race's script. cockpit=(from, to): those seconds from the cockpit
	(two presses of the view key - chase, low chase, cockpit - and one back)."""
	env = bank_script(rules, LIVE)
	if cockpit:
		env['WIPEOUT_KEYS'] += ',go+%.1f:view,go+%.1f:view,go+%.1f:view' % (cockpit[0], cockpit[0] + 0.6, cockpit[1])
	env.update(hud or {})
	env.update(extra or {})
	return env


# Nine vector segments and six cinematic: 60 / 40 (the author, 14 Nov). The cinematic
# six are picked for the recent weather and the fixes: rain beading off the
# screen from the cockpit and the puddles' rings (Korodera), blossom and the
# valley mist (Karbonis), the aurora through the blizzard and the hull frost
# (Silverstream), the aurora, the crescent moon and the squared headlamps
# (Altima), blown sand (Firestar), the moon in a wet road and the river
# (Terramax).
SEGMENTS = [
	('Arridos IV',     ARRIDOS,      NIGHT,   RAPIER,  'weapons', RAINBOW,      WO1, FEISAR,  WO1, race(WO1, AMBER)),
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  'weapons', RAINBOW,      XL,  PIRANHA, XL,  race(XL, GREEN)),
	('Korodera',       KORODERA,     NOON,    RAPIER,  'weapons', CINE,         WO1, QIREX,   WO1, race(WO1, cockpit=(24.0, 62.0))),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  'weapons', RAINBOW_PLUS, WO1, AG,      WO1, race(WO1, GREEN)),
	('Terramax',       TERRAMAX,     NIGHT,   RAPIER,  'zone',    STD,          WO1, AURICOM, WO1, GREEN),
	('Karbonis V',     KARBONIS,     MORNING, RAPIER,  'weapons', CINE,         XL,  FEISAR,  XL,  race(XL)),
	('Porto Kora',     PORTO,        NIGHT,   RAPIER,  'weapons', RAINBOW,      WO3, ICARAS,  WO3, race(WO3, AMBER)),
	('Silverstream',   SILVERSTREAM, NIGHT,   RAPIER,  'weapons', CINE,         WO3, ASSEGAI, WO3, race(WO3)),
	('Silverstream',   SILVERSTREAM, NIGHT,   RAPIER,  'weapons', RAINBOW_PLUS, XL,  QIREX,   XL,  race(XL, AMBER)),
	('Odessa Keys',    ODESSA,       NIGHT,   RAPIER,  'zone',    STD,          XL,  PIRANHA, XL,  AMBER),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  'weapons', CINE,         WO1, AURICOM, WO1, race(WO1)),
	('Sampa Run',      SAMPA,        NIGHT,   PHANTOM, 'weapons', RAINBOW_PLUS, WO3, GOTEKI,  WO3, race(WO3, GREEN)),
	('Firestar',       FIRESTAR,     EVENING, RAPIER,  'weapons', CINE,         XL,  PIRANHA, XL,  race(XL)),
	('Stanza Inter',   STANZA,       NIGHT,   RAPIER,  'zone',    STD,          WO3, ASSEGAI, WO3, GREEN),
	('Terramax',       TERRAMAX,     NIGHT,   PHANTOM, 'weapons', CINE,         WO3, PIRANHA, WO3, race(WO3)),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE VECTOR HUD REEL'
m.OUT_PREFIX = 'showcase-vectorhud-'
# 1280x720 (RESOLUTION's third row), the ship markers and the bank on.
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0,
	'WIPEOUT_PLACE_MARKERS': 1, 'WIPEOUT_WEAPON_BANK': 1}
m.LAPS = 0
m.LIVE_WEAPONS = LIVE
m.LIVE_ZONE = 80.0

if __name__ == '__main__':
	m.main()
