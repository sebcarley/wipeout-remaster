#!/usr/bin/env python3
"""THE PLAYTEST REEL: what was built from the author's play notes of 15 Nov.

The author, 15 Nov: "new showreel demonstrating all this to able effect. 25-30
minutes."

Fifteen segments, about 27 minutes, at 1280x720 and 240 Hz on the MSI - the
mode the new 720P 240 HZ display profile sets - with PLACE MARKERS on.

	REPLAY     ten races of 45 s, each followed by the director's replay with
	           the WEAPON CAM: you fire a missile, rockets, mines and a bolt
	           every six seconds at the ships ahead and behind, the field on
	           HARD with FULL weapons and RIVALS fires back, and where a shot
	           lands on a rival or on you the replay rides behind it to the
	           hit in slow motion (a mine: the camera beside it, watching its
	           victim arrive). Eight under CINEMATIC - day, night, rain, mist,
	           blizzard, Mars - and two under the vector look.
	WEAPONS    five races under the vector look for the HUD's weapon names:
	           three weapons banked, the selection shifted right, right and
	           left, then fired - the selected weapon's name in its frame, a
	           three-letter code under each banked one - in all three games'
	           HUDs, AMBER and GREEN turn about.

WipEout's weapon set has no flare now (segments 1, 2, 5, 7, 10 and 13 race
under its rules with EXTRA WEAPONS on).

	python3 test/showcase_playtest.py              the reel, on the MSI
	python3 test/showcase_playtest.py --list       the running order and its length
	python3 test/showcase_playtest.py --from 5     start at segment 5 (after a stop)
	python3 test/showcase_playtest.py --only 5     one segment
	python3 test/showcase_playtest.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-playtest-<date>/.
NOT DRY-RUN (the author: "plan then publish. no dry run").
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase import NOON
from showcase_vectorhud import bank_script, AMBER, GREEN
from showcase_mixup import (CINE, RAINBOW, RAINBOW_PLUS, WO1, XL, WO3, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, KORODERA, SILVERSTREAM, FIRESTAR, GARE, ODESSA,
	PORTO, SAMPA, HIFUMII, MORNING, EVENING, NIGHT)

LIVE_REPLAY = 45.0
LIVE_WEAPONS = 80.0

# What you fire in a replay segment, in turn (weapon.h): a missile and rockets
# at the ships ahead, mines for the ships behind, a bolt. Each can land, and a
# landed shot is what the weapon cam rides.
SHOTS = {WO1: (2, 3, 1, 5, 10, 3), XL: (2, 3, 1, 12, 3, 2), WO3: (2, 3, 1, 12, 3, 2)}


def replay(rules, hud=None):
	env = {
		'WIPEOUT_FIRE_AT': m.gallery(SHOTS[rules], LIVE_REPLAY, first=5.0, every=6.0),
		# The field fights back, so you are hit as well: HARD, FULL weapons,
		# and RIVALS answering your hits.
		'WIPEOUT_AI_DIFFICULTY': 2, 'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_RIVALS': 1,
		'WIPEOUT_WEAPON_CAM': 1, 'WIPEOUT_WEAPON_BANK': 0,
	}
	env.update(hud or {})
	return env


def bank(rules, hud):
	env = bank_script(rules, LIVE_WEAPONS)
	env['WIPEOUT_WEAPON_BANK'] = 1
	env.update(hud)
	return env


SEGMENTS = [
	('Arridos IV',     ARRIDOS,      NOON,    RAPIER,  'replay',  CINE,         WO1, FEISAR,  WO1, replay(WO1)),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  'weapons', RAINBOW,      WO1, AG,      WO1, bank(WO1, AMBER)),
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  'replay',  CINE,         XL,  PIRANHA, XL,  replay(XL)),
	('Porto Kora',     PORTO,        NIGHT,   RAPIER,  'weapons', RAINBOW,      WO3, ICARAS,  WO3, bank(WO3, GREEN)),
	('Karbonis V',     KARBONIS,     MORNING, RAPIER,  'replay',  CINE,         WO1, QIREX,   WO1, replay(WO1)),
	('Odessa Keys',    ODESSA,       NIGHT,   RAPIER,  'weapons', RAINBOW,      XL,  QIREX,   XL,  bank(XL, GREEN)),
	('Korodera',       KORODERA,     NOON,    RAPIER,  'replay',  CINE,         WO1, AURICOM, WO1, replay(WO1)),
	('Silverstream',   SILVERSTREAM, NIGHT,   RAPIER,  'replay',  RAINBOW,      XL,  FEISAR,  XL,  replay(XL, AMBER)),
	('Sampa Run',      SAMPA,        NOON,    RAPIER,  'replay',  CINE,         WO3, GOTEKI,  WO3, replay(WO3)),
	('Arridos IV',     ARRIDOS,      NIGHT,   PHANTOM, 'weapons', RAINBOW_PLUS, WO1, FEISAR,  WO1, bank(WO1, GREEN)),
	('Firestar',       FIRESTAR,     EVENING, RAPIER,  'replay',  CINE,         XL,  PIRANHA, XL,  replay(XL)),
	('Terramax',       TERRAMAX,     NIGHT,   RAPIER,  'weapons', RAINBOW,      WO3, ASSEGAI, WO3, bank(WO3, AMBER)),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  'replay',  CINE,         WO1, AG,      WO1, replay(WO1)),
	('Hi-Fumii',       HIFUMII,      NIGHT,   RAPIER,  'replay',  RAINBOW,      WO3, ICARAS,  WO3, replay(WO3, GREEN)),
	('Terramax',       TERRAMAX,     NIGHT,   PHANTOM, 'replay',  CINE,         WO3, PIRANHA, WO3, replay(WO3)),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE PLAYTEST REEL'
m.OUT_PREFIX = 'showcase-playtest-'
# 1280x720 at a 240 cap: what DISPLAY PROFILE > 720P 240 HZ sets.
m.EXTRA_ENV = {'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1}
m.LAPS = 0
m.LIVE_WEAPONS = LIVE_WEAPONS
m.LIVE_REPLAY = LIVE_REPLAY

if __name__ == '__main__':
	m.main()
