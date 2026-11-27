#!/usr/bin/env python3
"""THE 21 NOV REEL: what was built from the author's list of that morning.

The author, 21 Nov: "make a showreel of all this for the MSI" - the four Valparaiso
faults, the replay's balance and its new gantry camera, the red X on the
vector map, the reflector's gold mirror, the gravity mine's well and the new
drone forms (PLAN_21NOV.md).

Fifteen segments, 1280x720 at a 240 cap on the MSI, fullscreen, VISUALS at
RACE PACE, the ship flown by PILOT+. Each live stretch says at the top of the
screen what it is there to show.

	VALPARAISO  1-3: a morning lap and a night lap in the chase view with a
	            shield up every eight seconds - the cat's eyes through its
	            panes (the timber gallery's are lit by day too), the trees on
	            the grid in the mist, the cave exit with no tree in it, the
	            gallery's beams - then an evening race and its replay.
	WEAPONS     4-8: two EXHIBITS, parked on the grid with the field gone and
	            the camera off the rear quarter: a reflector taking a missile,
	            a rocket and a missile, twice; a gravity mine eleven metres
	            ahead with a shield up, its well whole until the shield drops
	            and the ship is dragged in; then a second with no shield at
	            all. By day and at night. Then three races, the last under
	            the vector look: every nine seconds you raise a reflector, two
	            rivals' missiles arrive and go back gold, and you lay a gravity
	            mine for the ships behind; a rival's gravity mine
	            stands on the road ahead now and then.
	REPLAYS     3, 7, 9, 10: a race and the director's replay of it - one slow
	            motion in two events where it was seven in ten, the reverse
	            chase cut by a third, the GANTRY camera over the centre line.
	            The director picks the gantry about once a replay (the dry
	            run: one or two in three replays of four), so 9 FORCES the shot
	            order, the gantry every other shot, four seconds each. It
	            takes the shot only where it can see the ship's approach - a
	            straight - and the drone or the chase stands in elsewhere. A gravity mine's hit is
	            ridden with its victim, as a mine's is (7).
	THE MAP     8, 10, 11: the track map under the vector look, your marker a
	            laser-red X in a square. Amber HUD and green.
	DRONES      12-15: RAINBOW++. The director filming a lap of Terramax with
	            the forms as they come; the BRAIDED ROPE held over Altima; the
	            PLAIT held over Arridos; and a finale to the line on Terramax,
	            the forms as they come, the last-lap tunnel and the burst.

	python3 test/showcase_21nov.py              the reel, on the MSI
	python3 test/showcase_21nov.py --list       the running order and its length
	python3 test/showcase_21nov.py --from 4     start at segment 4 (after a stop)
	python3 test/showcase_21nov.py --only 4     one segment
	python3 test/showcase_21nov.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-21nov-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_vectorhud import AMBER, GREEN
from showcase_mixup import (CINE, STD, RAINBOW, RAINBOW_PLUS_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, SILVERSTREAM, VALPARAISO, GARE, PORTO,
	MORNING, NOON, EVENING, NIGHT)

RPP = RAINBOW_PLUS_PLUS
SHIELD, REFLECTOR, GRAVITY, MISSILE, ROCKET, EBOLT = 8, 15, 17, 2, 3, 5
CHASE = {'WIPEOUT_KEYS': 'go+0.5:view'}     # the chase view, held
MAP = {'WIPEOUT_TRACK_MAP': 1}


def cap(text, env=None):
	"""A segment's caption (the HUD's font: capitals, figures, full stop, colon)."""
	return dict(env or {}, WIPEOUT_CAPTION=text, WIPEOUT_CAPTION_PLAIN=1)


def both(*envs):
	out = {}
	for e in envs:
		out.update(e)
	return out


def shields(live, first=4.0, every=8.0):
	"""A shield up for 6.7 s of every `every`, in the chase view."""
	t, out = first, []
	while t < live - 2.0:
		out.append('%.1f:%d' % (t, SHIELD))
		t += every
	return both(CHASE, {'WIPEOUT_FIRE_AT': ','.join(out), 'WIPEOUT_AI_WEAPONS': 0})


def duel(live, first=8.0, every=9.0, mines_ahead=True):
	"""The race for the two weapons: a reflector, two rivals' missiles into it
	(each goes back gold), then a gravity mine laid for the ships behind; every
	other round a rival's gravity mine stands on the road 170 m ahead. Held
	third, so there are ships behind to find the mines. Missiles only: in the
	dry run a rocket or a bolt set off two sections behind met the track at
	any bend before it reached the ship."""
	fire, incoming, ahead, t, k = [], [], [], first, 0
	while t < live - 6.0 and k < 8:
		fire.append('%.1f:%d' % (t, REFLECTOR))
		incoming += ['%.1f:%d' % (t + 1.0, MISSILE), '%.1f:%d' % (t + 2.8, MISSILE)]
		fire.append('%.1f:%d' % (t + 5.2, GRAVITY))
		if mines_ahead and k % 2 == 1:
			ahead.append('%.1f:-170' % (t + 6.5))
		t += every
		k += 1
	env = both(CHASE, {'WIPEOUT_FIRE_AT': ','.join(fire), 'WIPEOUT_INCOMING_AT': ','.join(incoming),
		'WIPEOUT_HOLD_RANK': 3, 'WIPEOUT_WEAPON_CAM': 1, 'WIPEOUT_WEAPON_BANK': 0})
	if ahead:
		env['WIPEOUT_MINE_AT'] = ','.join(ahead)
	return env


# THE EXHIBIT: parked, the field gone, the camera off the rear quarter.
#   5.0  reflector (5 s); a missile, a rocket and a missile into it
#  11.5  reflector again; three rockets (missiles then met the track on
#        Arridos' grid, twice in a dry run; rockets fly straight)
#  18.5  shield, and a rival's gravity mine eleven metres ahead: the well,
#        whole, while the shield lasts - then the shield drops, the ship is
#        dragged in and the mine goes off
#  30.0  another, no shield at all
# (Both reflectors come before any mine: once the ship has been pulled off
# its place a shot set off behind it met the track - two dry runs.)
EXHIBIT = {
	'WIPEOUT_FIRE_AT': '5.0:%d,11.5:%d,18.5:%d' % (REFLECTOR, REFLECTOR, SHIELD),
	'WIPEOUT_INCOMING_AT': '6.0:%d,7.5:%d,9.0:%d,12.5:%d,13.9:%d,15.3:%d' % (MISSILE, ROCKET, MISSILE, ROCKET, ROCKET, ROCKET),
	'WIPEOUT_MINE_AT': '19.0:-11,30.0:-10',
	'WIPEOUT_SHOWCASE': '32,13,10',
	'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_WEAPON_BANK': 0,
}


def tune(name):
	return {'WIPEOUT_MUSIC': name}


def form(n):
	return {'WIPEOUT_RPP_FORM': n}


# A lap of Valparaiso from the grid and the start of the next (the dry run:
# the line at 44 s in RAPIER, 54 s in VENOM).
LAP_RAPIER, LAP_VENOM = 58.0, 68.0
# Segment 9's replay: the gantry every other shot (camera.c's DIR_ numbers).
# It needs a straight to stand over. Dry runs of this cycle, gantry shots
# taken of those asked: Silverstream 4 of 6, Altima 4 of 7, Terramax 6 of 9
# (four of them cut short when the ship went out of sight), Arridos 1 of 7,
# Firestar 0 of 6 - after the gantry was judged on the ship's approach alone
# (camera.c, DIR_GANTRY_APPROACH); before that, Karbonis and Arridos 1 of 11.
GANTRY_CYCLE = {'WIPEOUT_REPLAY_SHOTS': '10,4,10,6,10,3'}

SEGMENTS = [
	# VALPARAISO: where the four faults were.
	('Valparaiso',     VALPARAISO, MORNING, RAPIER,  'weapons', CINE, XL,  FEISAR,  XL,  cap('SHIELD OVER THE STUDS. GRID TREES. CAVE EXIT. BEAMS', both(shields(LAP_RAPIER), {'_live': LAP_RAPIER}))),
	('Valparaiso',     VALPARAISO, NIGHT,   VENOM,   'weapons', CINE, XL,  FEISAR,  XL,  cap('THE SHIELD AT NIGHT: STUDS DIFFUSED NOT COPIED', both(shields(LAP_VENOM), {'_live': LAP_VENOM}))),
	('Valparaiso',     VALPARAISO, EVENING, RAPIER,  'replay',  CINE, XL,  PIRANHA, XL,  cap('RACE THEN REPLAY: LESS SLOW MOTION. GANTRY CAMERA')),
	# THE REFLECTOR AND THE GRAVITY MINE.
	('Arridos IV',     ARRIDOS,    NOON,    RAPIER,  'exhibit', CINE, WO1, FEISAR,  WO1, cap('REFLECTOR THEN GRAVITY MINE: PARKED', EXHIBIT)),
	('Altima VII',     ALTIMA,     NIGHT,   RAPIER,  'exhibit', CINE, WO1, AG,      WO1, cap('REFLECTOR THEN GRAVITY MINE: NIGHT', EXHIBIT)),
	('Arridos IV',     ARRIDOS,    NOON,    RAPIER,  'weapons', CINE, WO1, FEISAR,  WO1, cap('REFLECTOR RETURNS A SHOT IN GOLD. GRAVITY MINES', duel(70))),
	('Altima VII',     ALTIMA,     NIGHT,   RAPIER,  'replay',  CINE, XL,  QIREX,   XL,  cap('REFLECTOR AND GRAVITY MINES: RACE THEN REPLAY', duel(45))),
	("Gare d'Europa",  GARE,       NIGHT,   RAPIER,  'weapons', STD,  XL,  PIRANHA, XL,  cap('VECTOR: REFLECTOR. GRAVITY MINE. RED X ON THE MAP', both(duel(70), MAP, GREEN))),
	# REPLAYS: fewer slow motions, less reverse chase, the gantry.
	('Silverstream',   SILVERSTREAM, NOON,  RAPIER,  'replay',  CINE, WO3, ICARAS,  WO3, cap('RACE THEN REPLAY: THE GANTRY CAMERA EVERY OTHER SHOT', GANTRY_CYCLE)),
	('Porto Kora',     PORTO,      NIGHT,   RAPIER,  'replay',  RAINBOW, WO3, GOTEKI, WO3, cap('VECTOR REPLAY: THE MAP AND ITS RED X', both(MAP, AMBER))),
	# THE MAP MARKER, in a race.
	('Terramax',       TERRAMAX,   NIGHT,   VENOM,   'weapons', STD,  WO1, AURICOM, WO1, cap('THE VECTOR MAP: YOU ARE THE RED X', both(MAP, AMBER))),
	# THE DRONES (RAINBOW++).
	('Terramax',       TERRAMAX,   NIGHT,   VENOM,   'zen',     RPP,  WO1, QIREX,   WO1, tune('CARDINAL DANCER')),
	('Altima VII',     ALTIMA,     NIGHT,   RAPIER,  'weapons', RPP,  XL,  AG,      XL,  cap('DRONES: THE BRAIDED ROPE', both(tune('COLD COMFORT'), form(11)))),
	('Arridos IV',     ARRIDOS,    NIGHT,   RAPIER,  'weapons', RPP,  WO3, ASSEGAI, WO3, cap('DRONES: THE PLAIT', both(tune('FIRESTARTER'), form(12)))),
	('Terramax',       TERRAMAX,   NIGHT,   PHANTOM, 'finale',  RPP,  WO3, PIRANHA, WO3, cap('DRONES: EVERY FORM AS IT COMES', tune('AFRO RIDE'))),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE 21 NOV REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-21nov-'
m.EXTRA_ENV = {
	# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, no dynamic resolution.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1,
	'WIPEOUT_CAMERA_DEBUG': 1,     # the logs say which replay shots ran
}
m.LAPS = 0
m.LIVE_WEAPONS = 70.0
m.LIVE_REPLAY = 45.0
m.LIVE_ZEN = 66.0
m.LIVE_EXHIBIT = 36.0

if __name__ == '__main__':
	m.main()
