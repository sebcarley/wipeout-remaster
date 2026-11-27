#!/usr/bin/env python3
"""THE 22 NOV REEL: what was built since the 21 Nov reel.

The author, 22 Nov: "make a showreel of all this for the MSI, no labels at the top,
races and replays. cinematic and vector, minimal dry runs".

Eleven segments, 1280x720 at a 240 cap on the MSI, fullscreen, VISUALS at
RACE PACE, the ship flown by PILOT+, no captions. CINEMATIC and the vector
look take turns. If LightSwitch is running, the desk lights follow the reel.

	 1  Altima, night: your locked missiles fly the road, the multi-missile's
	    salvo and its three reticles; then the replay, the weapon camera
	    riding them.
	 2  Arridos, vector: the gantry's start lamps with no glow over them,
	    vector mines and a rival's gravity mine on the road ahead, the moon
	    and the stars.
	 3  Terramax, RAINBOW+, race then replay: the equaliser mirrored under
	    the horizon, the replay's text and map glowing and kept out of the
	    depth of field, the billboards' pulse running from you.
	 4  Manor Top: the monitor wall in dark green showing the race, then
	    the replay.
	 5  Arridos at evening in RAIN, then its replay, still raining.
	 6  Porto Kora, vector ZONE run: a zone every 20 s now.
	 7  Sagarmatha, morning: rivals' gravity mines ahead with the stronger
	    pull, and your multi-missiles.
	 8  Gare d'Europa, vector, PHANTOM, race then replay: missiles and
	    salvos under the beam HUD (green), the reticles, the map.
	 9  Altima, RAINBOW++: the drones' WEAVE.
	10  Terramax, RAINBOW++: the drones' KNOTS.
	11  Valparaiso at evening, PHANTOM, FIVE LAPS to the line, fireworks.

	python3 test/showcase_22nov.py              the reel, on the MSI
	python3 test/showcase_22nov.py --list       the running order and its length
	python3 test/showcase_22nov.py --from 4     start at segment 4 (after a stop)
	python3 test/showcase_22nov.py --only 4     one segment
	python3 test/showcase_22nov.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-22nov-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_vectorhud import GREEN
from showcase_mixup import (CINE, STD, RAINBOW_PLUS, RAINBOW_PLUS_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, VALPARAISO, SAGARMATHA, GARE, PORTO, MANOR,
	MORNING, NOON, EVENING, NIGHT)

RPP = RAINBOW_PLUS_PLUS
MISSILE, MULTI, GRAVITY = 2, 16, 17
CHASE = {'WIPEOUT_KEYS': 'go+0.5:view'}     # the chase view, held
MAP = {'WIPEOUT_TRACK_MAP': 1}


def both(*envs):
	out = {}
	for e in envs:
		out.update(e)
	return out


def missiles(live, first=6.0, every=6.0):
	"""A missile and a multi-missile in turn, held fifth so there are ships
	ahead to lock on to."""
	t, out, k = first, [], 0
	while t < live - 3.0:
		out.append('%.1f:%d' % (t, MISSILE if k % 2 == 0 else MULTI))
		t += every
		k += 1
	return both(CHASE, {'WIPEOUT_FIRE_AT': ','.join(out), 'WIPEOUT_HOLD_RANK': 5,
		'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_WEAPON_BANK': 0})


def mines_ahead(live, first=10.0, every=11.0, gravity_only=False):
	"""Mines set on the road ahead: a plain one and a rival's gravity mine in
	turn (negative metres is the rival's gravity mine)."""
	t, out, k = first, [], 0
	while t < live - 5.0:
		out.append('%.1f:%d' % (t, -150 if gravity_only or k % 2 else 130))
		t += every
		k += 1
	return {'WIPEOUT_MINE_AT': ','.join(out)}


def tune(name):
	return {'WIPEOUT_MUSIC': name}


def form(n):
	return {'WIPEOUT_RPP_FORM': n}


SEGMENTS = [
	('Altima VII',     ALTIMA,     NIGHT,   RAPIER,  'replay',  CINE, XL,  QIREX,   XL,  missiles(45)),
	('Arridos IV',     ARRIDOS,    NIGHT,   VENOM,   'weapons', STD,  WO1, FEISAR,  WO1, both(CHASE, mines_ahead(64), {'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_FIRE_AT': ''})),
	('Terramax',       TERRAMAX,   NIGHT,   RAPIER,  'replay',  RAINBOW_PLUS, WO3, GOTEKI, WO3, both(MAP, tune('COLD COMFORT'))),
	('Manor Top',      MANOR,      NIGHT,   RAPIER,  'replay',  CINE, WO3, ICARAS,  WO3, {}),
	('Arridos IV',     ARRIDOS,    EVENING, RAPIER,  'replay',  CINE, WO1, AG,      WO1, {'WIPEOUT_WEATHER': 2}),
	('Porto Kora',     PORTO,      NIGHT,   VENOM,   'zone',    STD,  WO3, ASSEGAI, WO3, {'_live': 90.0}),
	('Sagarmatha',     SAGARMATHA, MORNING, RAPIER,  'weapons', CINE, XL,  PIRANHA, XL,  both(missiles(64, first=8.0, every=11.0), mines_ahead(64, first=12.0, gravity_only=True))),
	("Gare d'Europa",  GARE,       NIGHT,   PHANTOM, 'replay',  STD,  XL,  AURICOM, XL,  both(missiles(45), MAP, GREEN)),
	('Altima VII',     ALTIMA,     NIGHT,   RAPIER,  'weapons', RPP,  XL,  AG,      XL,  both(tune('FIRESTARTER'), form(18))),
	('Terramax',       TERRAMAX,   NIGHT,   VENOM,   'weapons', RPP,  WO1, QIREX,   WO1, both(tune('AFRO RIDE'), form(19))),
	('Valparaiso',     VALPARAISO, EVENING, PHANTOM, 'finale',  CINE, XL,  FEISAR,  XL,  {'WIPEOUT_LAPS': 5}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE 22 NOV REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-22nov-'
m.EXTRA_ENV = {
	# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, no dynamic resolution.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1,
	'WIPEOUT_CAMERA_DEBUG': 1,     # the logs say which replay shots ran
	# The desk follows the reel - but never a dry run on the laptop.
	'WIPEOUT_LIGHTS': 0 if '--laptop' in sys.argv else 1,
}
m.KINDS = dict(m.KINDS, finale='FINALE: five laps to the line, fireworks')
m.LAPS = 0
m.LIVE_WEAPONS = 64.0
m.LIVE_REPLAY = 45.0
# Five laps of Valparaiso in PHANTOM (a lap is about 36 s); it only spaces the
# camera changes and the estimate - the race ends at the line.
m.FINALE_RACE_S = 190.0

if __name__ == '__main__':
	m.main()
