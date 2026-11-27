#!/usr/bin/env python3
"""THE WEATHER AND RIVALS REEL: about 35 minutes of the newest work.

The author, 14 Nov: "Make a 35 minute showreel including ~20% vector tracks with
rainbow+, including aurora, and the rest made up of cinematic races and replays
showing the improved weather, autopilot, and AI (no mayhem, but aggressive
opponents that attack each other as well as us)".

- FOUR VECTOR segments under RAINBOW+ (about a fifth of the running time): the
  spectrum lines on the horizon everywhere, and on Altima and Silverstream the
  music aurora's ribbons above them.
- FIFTEEN CINEMATIC segments, races and races-then-replays, each chosen for its
  weather: Karbonis' blossom and morning mist, Korodera's black rain on the
  lens with puddles and a storm, Silverstream's blizzard under an aurora,
  Altima's aurora and crescent moon, Firestar's blown sand, Sagarmatha's snow.
- THE RIVALS, in every segment: HARD, FULL AI weapons with the extra weapons,
  RIVALS (grudges answered), and their fights with each other at two and a half
  times the usual rate. They take a racing line, see each other, and make the
  odd mistake. No MAYHEM.
- PRO AUTOPILOT flies your ship: in half the segments it is held in fourth so
  the pack stays round you, in the other half it is let through the field, so
  you watch it pick its way past the traffic. You fire a weapon every ten
  seconds.

	python3 test/showcase_weather.py              the reel, on the MSI, at 1280x720
	python3 test/showcase_weather.py --540        the same at 960x540
	python3 test/showcase_weather.py --1080       the same at 1920x1080 (about 50 fps)
	python3 test/showcase_weather.py --list       the running order and its length
	python3 test/showcase_weather.py --from 8     start at a segment
	python3 test/showcase_weather.py --only 3     one segment
	python3 test/showcase_weather.py --laptop --mute   a dry run

Ctrl+C in the Terminal stops it. Logs go to showcase-weather-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, RAINBOW_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR,
	SAGARMATHA, VALPARAISO, PHENITIA, GARE, ODESSA, PORTO, HIFUMII,
	MORNING, NOON, EVENING, NIGHT)

FREE = {'WIPEOUT_HOLD_RANK': 0}       # the autopilot let through the field
STORM = {'WIPEOUT_STORM': 8}

SEGMENTS = [
	('Karbonis V',     KARBONIS,     MORNING, RAPIER,  'replay',  CINE,         WO1, AG,      WO1, {}),
	('Korodera',       KORODERA,     NOON,    RAPIER,  'weapons', CINE,         WO1, QIREX,   WO1, dict(STORM, **FREE)),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  'weapons', RAINBOW_PLUS, WO1, AG,      WO1, {}),
	('Silverstream',   SILVERSTREAM, NIGHT,   RAPIER,  'replay',  CINE,         WO1, FEISAR,  WO1, FREE),
	('Firestar',       FIRESTAR,     NOON,    PHANTOM, 'weapons', CINE,         XL,  PIRANHA, XL,  {}),
	('Altima VII',     ALTIMA,       NIGHT,   VENOM,   'replay',  CINE,         WO3, ASSEGAI, WO3, FREE),
	('Sagarmatha',     SAGARMATHA,   MORNING, RAPIER,  'weapons', CINE,         XL,  FEISAR,  XL,  FREE),
	('Porto Kora',     PORTO,        NIGHT,   PHANTOM, 'weapons', RAINBOW_PLUS, WO3, PIRANHA, WO3, FREE),
	('Arridos IV',     ARRIDOS,      EVENING, RAPIER,  'replay',  CINE,         WO1, AURICOM, WO1, {}),
	('Terramax',       TERRAMAX,     NOON,    PHANTOM, 'weapons', CINE,         WO3, GOTEKI,  WO3, FREE),
	('Korodera',       KORODERA,     NIGHT,   VENOM,   'replay',  CINE,         XL,  QIREX,   XL,  STORM),
	('Valparaiso',     VALPARAISO,   NOON,    RAPIER,  'weapons', CINE,         XL,  AURICOM, XL,  {}),
	('Silverstream',   SILVERSTREAM, NIGHT,   PHANTOM, 'weapons', RAINBOW_PLUS, WO1, FEISAR,  WO1, {}),
	('Porto Kora',     PORTO,        EVENING, RAPIER,  'replay',  CINE,         WO3, ICARAS,  WO3, FREE),
	('Odessa Keys',    ODESSA,       NIGHT,   PHANTOM, 'weapons', CINE,         XL,  PIRANHA, XL,  {}),
	('Karbonis V',     KARBONIS,     NOON,    PHANTOM, 'replay',  CINE,         WO3, ASSEGAI, WO1, FREE),
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  'weapons', CINE,         XL,  AG,      XL,  FREE),
	('Hi-Fumii',       HIFUMII,      NOON,    RAPIER,  'replay',  CINE,         WO3, GOTEKI,  WO3, {}),
	('Terramax',       TERRAMAX,     NIGHT,   PHANTOM, 'replay',  RAINBOW_PLUS, WO1, AG,      WO1, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE WEATHER AND RIVALS REEL'
m.OUT_PREFIX = 'showcase-weather-'
# The rivals: HARD, FULL weapons, grudges, and fights with each other at two
# and a half times the usual rate.
m.EXTRA_ENV = {'WIPEOUT_AI_DIFFICULTY': 2, 'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_EXTRA_WEAPONS': 1,
	'WIPEOUT_RIVALS': 1, 'WIPEOUT_AI_FIGHT': 2.5,
	# PLACE MARKERS over the ships ahead (the author, 14 Nov: "add ship markers").
	'WIPEOUT_PLACE_MARKERS': 1}
# THE OUTPUT'S SIZE (the author, 14 Nov: "reformat the showreel for 720 and 540 p runs
# (for performance reasons). 1080p is ~50 fps"): the display mode itself is
# switched (GRAPHICS > RESOLUTION), 1280x720 unless --540 or --1080 is given.
# VISUALS at RACE PACE sizes the scene from the output and never hands the
# upscaler under 405 lines; FXAA on; no dynamic resolution, so every run of a
# size is the same picture.
RES = {'--1080': (1, '1920x1080'), '--720': (2, '1280x720'), '--540': (4, '960x540')}
res, res_name = RES['--720']
for flag in list(RES):
	if flag in sys.argv:
		res, res_name = RES[flag]
		sys.argv.remove(flag)
m.TITLE = 'THE WEATHER AND RIVALS REEL, %s' % res_name
m.OUT_PREFIX = 'showcase-weather-%s-' % res_name.split('x')[1]
m.EXTRA_ENV.update({'WIPEOUT_OUTPUT_RES': res, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_DYNAMIC_RES': 0})
m.LAPS = 0
m.LIVE_WEAPONS = 80.0
m.LIVE_REPLAY = 48.0

if __name__ == '__main__':
	m.main()
