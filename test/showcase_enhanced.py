#!/usr/bin/env python3
"""THE ENHANCED TRACKS REEL: the six circuits of TRACK_ENHANCEMENTS.md.

The author, 15 Nov: "make a showreel of the six enhanced tracks. a mixup of races and
their replays, make the weapon usage realistic. so our ship only fires weapons
that appear in its hud. a mix of wo97, 1 & 3 Hud and ships, cinematic and
rainbow+. at least 12 runs, 25 minutes or so."

Fourteen segments, about 25 minutes, 1280x720 at a 240 cap, fullscreen on the
MSI: Manor Top (rain, neon, the race screen, fireworks past the cat), Sampa
Run (heavy rain, ultraviolet tunnels), P-Mar Project (blossom, the skyline),
Stanza Inter (dusk, neon signs), Gare d'Europa (the thunderstorm, wall signs)
and Valparaiso (waterfall, birds, banners), each two or three times. Eight
are a race and then its replay, six a longer race; nine CINEMATIC, five
RAINBOW+; WipEout's, 2097's and WipEout 3's ships and HUDs turn about.

REALISTIC WEAPONS: no MAYHEM and nothing fired from nowhere. Every weapon of
yours is first HELD - it shows in the HUD's slot, as a pickup would - and
fired three and a half seconds later, one every nine seconds, from the set the
HUD's own game has. The field races on MEDIUM with its ordinary weapons.

	python3 test/showcase_enhanced.py            the whole reel
	python3 test/showcase_enhanced.py --from 6   from segment 6
	python3 test/showcase_enhanced.py --only 3   one segment
	python3 test/showcase_enhanced.py --list     the running order and its length
	python3 test/showcase_enhanced.py --mute     no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-enhanced-<date>/.
DRY RUN (15 Nov, a 320x180 window at a 0.1 tick, muted): all fourteen ran, no
rescues or errors, every replay played; four weapons held and fired in each
replay segment's race, eight in each longer race.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_vectorhud import AMBER, GREEN
from showcase_mixup import (CINE, RAINBOW_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	VALPARAISO, GARE, SAMPA, STANZA, MANOR, PMAR,
	MORNING, NOON, EVENING, NIGHT)

RP = RAINBOW_PLUS
LIVE_RACE = 75.0
LIVE_REPLAY = 45.0

# What each game's HUD can hold (weapon.h's types): WipEout's rockets, missile,
# e-bolt, mines, shield, quake; 2097's and WipEout 3's rockets, missile,
# plasma, mines, quake, shield, thunder bomb.
SETS = {
	WO1: (3, 2, 5, 1, 2, 8, 3, 11),
	XL:  (3, 2, 12, 1, 2, 11, 8, 13),
	WO3: (2, 3, 12, 2, 1, 11, 8, 13),
}


def armed(rules, live, hud=None, first=5.0, every=9.0, held=3.5):
	"""Held in the HUD, then fired: the only way a weapon of yours leaves."""
	fires, t, k = [], first, 0
	while t + held < live - 3.0:
		w = SETS[rules][k % len(SETS[rules])]
		fires += ['%.1f:-%d' % (t, w), '%.1f:%d' % (t + held, w)]
		t += every
		k += 1
	env = {'WIPEOUT_FIRE_AT': ','.join(fires), 'WIPEOUT_WEAPON_BANK': 0}
	env.update(hud or {})
	return env


def race(rules, hud=None):
	return armed(rules, LIVE_RACE, hud)


def replay(rules, hud=None):
	return armed(rules, LIVE_REPLAY, hud)


SEGMENTS = [
	('Manor Top',      MANOR,      NIGHT,   RAPIER,  'replay',  CINE, WO3, ICARAS,  WO3, replay(WO3)),
	('Valparaiso',     VALPARAISO, NOON,    VENOM,   'weapons', CINE, XL,  FEISAR,  XL,  race(XL)),
	("Gare d'Europa",  GARE,       NIGHT,   RAPIER,  'replay',  RP,   WO1, QIREX,   WO1, replay(WO1, AMBER)),
	('Stanza Inter',   STANZA,     EVENING, RAPIER,  'weapons', CINE, WO3, GOTEKI,  WO3, race(WO3)),
	('Sampa Run',      SAMPA,      NIGHT,   RAPIER,  'replay',  CINE, XL,  PIRANHA, XL,  replay(XL)),
	('P-Mar Project',  PMAR,       NOON,    VENOM,   'replay',  CINE, WO1, AG,      WO1, replay(WO1)),
	('Manor Top',      MANOR,      NIGHT,   PHANTOM, 'weapons', RP,   XL,  AURICOM, XL,  race(XL, GREEN)),
	("Gare d'Europa",  GARE,       NIGHT,   RAPIER,  'replay',  CINE, XL,  PIRANHA, XL,  replay(XL)),
	('Valparaiso',     VALPARAISO, NIGHT,   RAPIER,  'replay',  RP,   WO3, ASSEGAI, WO3, replay(WO3, AMBER)),
	('Stanza Inter',   STANZA,     NIGHT,   RAPIER,  'replay',  CINE, WO1, FEISAR,  WO1, replay(WO1)),
	('Sampa Run',      SAMPA,      NIGHT,   PHANTOM, 'weapons', RP,   WO3, ICARAS,  WO3, race(WO3, GREEN)),
	('P-Mar Project',  PMAR,       EVENING, RAPIER,  'weapons', CINE, WO3, GOTEKI,  XL,  race(XL)),
	('Valparaiso',     VALPARAISO, MORNING, RAPIER,  'replay',  CINE, WO1, AURICOM, WO3, replay(WO3)),
	('Manor Top',      MANOR,      NIGHT,   RAPIER,  'weapons', RP,   WO3, PIRANHA, WO3, race(WO3, AMBER)),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE ENHANCED TRACKS REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-enhanced-'
m.EXTRA_ENV = {
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1,
	# An ordinary race: MEDIUM rivals with their STANDARD weapons, grudges on.
	'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_RIVALS': 1,
	'WIPEOUT_WEAPON_CAM': 1,
}
m.LAPS = 0
m.LIVE_WEAPONS = LIVE_RACE
m.LIVE_REPLAY = LIVE_REPLAY

if __name__ == '__main__':
	m.main()
